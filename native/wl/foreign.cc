#include "wl/foreign.h"

#include <algorithm>
#include <cstdio>

#include "wl/server.h"
#include "wl/surface.h"
#include "wl/xdg.h"
#include "xdg-foreign-unstable-v2-server-protocol.h"

namespace pcwl {

constexpr uint32_t kForeignVersion = 1;

// One exported toplevel: its handle lives until the client destroys the zxdg_exported_v2 or the toplevel goes.
struct Foreign::Export {
    Foreign* foreign = nullptr;
    std::string handle;
    XdgToplevel* toplevel = nullptr;  // null once revoked
    wl_resource* resource = nullptr;
    wl_listener toplevelGone{};
};

// The toplevels one zxdg_imported_v2 made children, so a revoked handle lets them go.
struct ChildLink {
    wl_listener childGone{};
    Foreign::Import* imported = nullptr;
    XdgToplevel* child = nullptr;
};

struct Foreign::Import {
    Foreign* foreign = nullptr;
    Export* source = nullptr;  // null once the handle is invalid
    wl_resource* resource = nullptr;
    std::vector<std::unique_ptr<ChildLink>> children;
};

namespace {

Foreign& foreignOf(wl_resource* r) { return *static_cast<Foreign*>(wl_resource_get_user_data(r)); }

void destroyRequest(wl_client*, wl_resource* r) { wl_resource_destroy(r); }

// The toplevel of a wl_surface that has the xdg_toplevel role; null for any other surface.
XdgToplevel* toplevelOfSurface(wl_resource* surfaceResource) {
    Surface* surface = Surface::from(surfaceResource);
    if (!surface || surface->roleName() != "xdg_toplevel") return nullptr;
    return static_cast<XdgSurface*>(surface->role())->toplevel();
}

// ---- zxdg_exported_v2 ----

Foreign::Export* exportOf(wl_resource* r) { return static_cast<Foreign::Export*>(wl_resource_get_user_data(r)); }

const struct zxdg_exported_v2_interface kExportedImpl = {destroyRequest};

// ---- zxdg_imported_v2 ----

Foreign::Import* importOf(wl_resource* r) { return static_cast<Foreign::Import*>(wl_resource_get_user_data(r)); }

void releaseChild(ChildLink& link) { wl_list_remove(&link.childGone.link); }

void importedSetParentOf(wl_client*, wl_resource* r, wl_resource* surfaceResource) {
    Foreign::Import* imported = importOf(r);
    XdgToplevel* child = toplevelOfSurface(surfaceResource);
    if (!child) {
        wl_resource_post_error(r, ZXDG_IMPORTED_V2_ERROR_INVALID_SURFACE, "the surface is not an xdg_toplevel");
        return;
    }
    if (!imported || !imported->source || !imported->source->toplevel) return;
    if (!child->setParentToplevel(imported->source->toplevel)) return;
    auto known = std::find_if(imported->children.begin(), imported->children.end(),
                              [child](const std::unique_ptr<ChildLink>& link) { return link->child == child; });
    if (known != imported->children.end()) return;
    auto link = std::make_unique<ChildLink>();
    link->imported = imported;
    link->child = child;
    link->childGone.notify = [](wl_listener* l, void*) {
        ChildLink* gone = wl_container_of(l, gone, childGone);
        releaseChild(*gone);
        std::erase_if(gone->imported->children, [gone](const std::unique_ptr<ChildLink>& c) { return c.get() == gone; });
    };
    wl_resource_add_destroy_listener(child->resource(), &link->childGone);
    imported->children.push_back(std::move(link));
}

const struct zxdg_imported_v2_interface kImportedImpl = {destroyRequest, importedSetParentOf};

void onImportedDestroyed(wl_resource* r) {
    Foreign::Import* imported = importOf(r);
    for (auto& link : imported->children) releaseChild(*link);
    imported->foreign->removeImport(imported);
    delete imported;
}

// ---- zxdg_importer_v2 ----

void importToplevel(wl_client* client, wl_resource* r, uint32_t id, const char* handle) {
    Foreign& foreign = foreignOf(r);
    wl_resource* resource = wl_resource_create(client, &zxdg_imported_v2_interface, wl_resource_get_version(r), id);
    if (!resource) {
        wl_client_post_no_memory(client);
        return;
    }
    auto* imported = new Foreign::Import();
    imported->foreign = &foreign;
    imported->source = foreign.findExport(handle);
    imported->resource = resource;
    wl_resource_set_implementation(resource, &kImportedImpl, imported, onImportedDestroyed);
    foreign.addImport(imported);
    if (!imported->source) zxdg_imported_v2_send_destroyed(resource);
}

const struct zxdg_importer_v2_interface kImporterImpl = {destroyRequest, importToplevel};

void bindImporter(wl_client* client, void* data, uint32_t version, uint32_t id) {
    wl_resource* resource = wl_resource_create(client, &zxdg_importer_v2_interface, int(version), id);
    if (!resource) {
        wl_client_post_no_memory(client);
        return;
    }
    wl_resource_set_implementation(resource, &kImporterImpl, data, nullptr);
}

// ---- zxdg_exporter_v2 ----

void onExportedDestroyed(wl_resource* r) {
    Foreign::Export* exported = exportOf(r);
    exported->foreign->removeExport(*exported);
}

void exportToplevel(wl_client* client, wl_resource* r, uint32_t id, wl_resource* surfaceResource) {
    Foreign& foreign = foreignOf(r);
    XdgToplevel* toplevel = toplevelOfSurface(surfaceResource);
    if (!toplevel) {
        wl_resource_post_error(r, ZXDG_EXPORTER_V2_ERROR_INVALID_SURFACE, "the surface is not an xdg_toplevel");
        return;
    }
    wl_resource* resource = wl_resource_create(client, &zxdg_exported_v2_interface, wl_resource_get_version(r), id);
    if (!resource) {
        wl_client_post_no_memory(client);
        return;
    }
    Foreign::Export* exported = foreign.addExport(*toplevel, resource);
    wl_resource_set_implementation(resource, &kExportedImpl, exported, onExportedDestroyed);
    zxdg_exported_v2_send_handle(resource, exported->handle.c_str());
}

const struct zxdg_exporter_v2_interface kExporterImpl = {destroyRequest, exportToplevel};

void bindExporter(wl_client* client, void* data, uint32_t version, uint32_t id) {
    wl_resource* resource = wl_resource_create(client, &zxdg_exporter_v2_interface, int(version), id);
    if (!resource) {
        wl_client_post_no_memory(client);
        return;
    }
    wl_resource_set_implementation(resource, &kExporterImpl, data, nullptr);
}

}  // namespace

Foreign::Foreign(Server& server) {
    std::random_device device;
    std::seed_seq seed{device(), device(), device(), device()};
    random_.seed(seed);
    wl_global_create(server.display(), &zxdg_exporter_v2_interface, kForeignVersion, this, bindExporter);
    wl_global_create(server.display(), &zxdg_importer_v2_interface, kForeignVersion, this, bindImporter);
}

Foreign::~Foreign() = default;

std::string Foreign::makeHandle() {
    char text[33];
    std::snprintf(text, sizeof text, "%016llx%016llx", static_cast<unsigned long long>(random_()),
                  static_cast<unsigned long long>(random_()));
    return text;
}

Foreign::Export* Foreign::findExport(const std::string& handle) const {
    auto found = std::find_if(exports_.begin(), exports_.end(),
                              [&](const std::unique_ptr<Export>& e) { return e->toplevel && e->handle == handle; });
    return found == exports_.end() ? nullptr : found->get();
}

WindowId Foreign::windowOf(const std::string& handle) const {
    Export* exported = findExport(handle);
    Window* window = exported ? exported->toplevel->window() : nullptr;
    return window ? window->id() : 0;
}

Foreign::Export* Foreign::addExport(XdgToplevel& toplevel, wl_resource* resource) {
    auto exported = std::make_unique<Export>();
    exported->foreign = this;
    exported->handle = makeHandle();
    exported->toplevel = &toplevel;
    exported->resource = resource;
    exported->toplevelGone.notify = [](wl_listener* l, void*) {
        Export* gone = wl_container_of(l, gone, toplevelGone);
        gone->foreign->revoke(*gone);
    };
    wl_resource_add_destroy_listener(toplevel.resource(), &exported->toplevelGone);
    exports_.push_back(std::move(exported));
    return exports_.back().get();
}

// The handle stops naming anything: its importers hear destroyed and the children they made are free again.
void Foreign::revoke(Export& exported) {
    XdgToplevel* toplevel = exported.toplevel;
    if (!toplevel) return;
    exported.toplevel = nullptr;
    wl_list_remove(&exported.toplevelGone.link);
    for (Import* imported : imports_) {
        if (imported->source != &exported) continue;
        imported->source = nullptr;
        for (auto& link : imported->children) {
            if (link->child->parent() == toplevel) link->child->setParentToplevel(nullptr);
            releaseChild(*link);
        }
        imported->children.clear();
        zxdg_imported_v2_send_destroyed(imported->resource);
    }
}

// The zxdg_exported_v2 is gone (the client destroyed it or left): the handle goes with it. The record may have
// outlived the toplevel until now.
void Foreign::removeExport(Export& exported) {
    revoke(exported);
    std::erase_if(exports_, [&](const std::unique_ptr<Export>& e) { return e.get() == &exported; });
}

}  // namespace pcwl
