// xdg-foreign v2 (zxdg_exporter_v2, zxdg_importer_v2): a client exports a toplevel as a handle (a random string) and
// another client, or the portals through the bridge, imports it and makes its own window a child of it. The child
// takes the path xdg_toplevel.set_parent takes (XdgToplevel::setParentToplevel), so Android opens it over the
// parent's Activity. Portals name the parent as "wayland:<handle>" (parent_window): Server::windowOfHandle.
#pragma once

#include <wayland-server-core.h>

#include <memory>
#include <random>
#include <string>
#include <vector>

#include "wl/scene.h"

namespace pcwl {

class Server;
class XdgToplevel;

class Foreign {
public:
    struct Export;
    struct Import;

    explicit Foreign(Server& server);
    ~Foreign();

    // The window an exported handle names (0: unknown or revoked).
    WindowId windowOf(const std::string& handle) const;

    Export* findExport(const std::string& handle) const;
    Export* addExport(XdgToplevel& toplevel, wl_resource* resource);
    void revoke(Export& exported);
    void removeExport(Export& exported);
    void addImport(Import* imported) { imports_.push_back(imported); }
    void removeImport(Import* imported) { std::erase(imports_, imported); }

private:
    std::string makeHandle();

    std::vector<std::unique_ptr<Export>> exports_;
    std::vector<Import*> imports_;
    std::mt19937_64 random_;
};

}  // namespace pcwl
