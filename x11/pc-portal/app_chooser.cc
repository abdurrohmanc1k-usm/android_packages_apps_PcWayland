// org.freedesktop.impl.portal.AppChooser, which xdg-desktop-portal's OpenURI asks when no app is the
// default for a link or file (or the app asks to choose). Android shows the apps offered by name and the
// person picks one ("portal.choose_app"); the bundle's "Android" entry (share/applications/
// capivaos-android.desktop, xdg-open) is one of them when it is offered, so a link or file can open in Android.
// Without Android to ask, or with nothing offered, the answer is Android's entry, else the first app.
#include <cstdlib>
#include <fstream>
#include <sstream>

#include "portal.h"

namespace pcportal {
namespace {

constexpr char kInterface[] = "org.freedesktop.impl.portal.AppChooser";

std::vector<std::string> applicationFolders() {
    std::vector<std::string> folders;
    const char* dataHome = std::getenv("XDG_DATA_HOME");
    const char* home = std::getenv("HOME");
    if (dataHome && *dataHome) folders.push_back(dataHome);
    else if (home && *home) folders.push_back(std::string(home) + "/.local/share");
    const char* dataDirs = std::getenv("XDG_DATA_DIRS");
    std::stringstream dirs(dataDirs && *dataDirs ? dataDirs : "/usr/local/share:/usr/share");
    for (std::string dir; std::getline(dirs, dir, ':');) {
        if (!dir.empty()) folders.push_back(dir);
    }
    folders.push_back("/var/lib/flatpak/exports/share");
    if (home && *home) folders.push_back(std::string(home) + "/.local/share/flatpak/exports/share");
    for (std::string& folder : folders) folder += "/applications/";
    return folders;
}

// What the person reads for an app: its desktop file's Name, the id itself when there is none.
std::string nameOf(const std::string& appId, const std::vector<std::string>& folders) {
    const char* locale = std::getenv("LANG");
    for (const std::string& folder : folders) {
        std::ifstream file(folder + appId + ".desktop");
        if (!file) continue;
        std::stringstream text;
        text << file.rdbuf();
        std::string name = parseDesktopName(text.str(), locale ? locale : "");
        if (!name.empty()) return name;
    }
    return appId;
}

std::vector<std::string> readChoices(sd_bus_message* m) {
    char** offered = nullptr;
    if (sd_bus_message_read_strv(m, &offered) < 0) return {};
    std::vector<std::string> choices;
    for (char** c = offered; c && *c; c++) {
        choices.emplace_back(*c);
        free(*c);
    }
    free(offered);
    return choices;
}

int writeChoice(sd_bus_message* reply, const Fields& answer) {
    std::string choice = textOf(answer, "choice");
    return appendEntry(reply, "choice", "s", choice.c_str());
}

int onChooseApplication(sd_bus_message* m, void* userdata, sd_bus_error*) {
    auto& portal = *static_cast<Portal*>(userdata);
    const char *handle = nullptr, *appId = nullptr, *parent = nullptr, *lastChoice = "", *uri = "";
    int r = sd_bus_message_read(m, "oss", &handle, &appId, &parent);
    std::vector<std::string> choices;
    if (r >= 0) choices = readChoices(m);
    if (r >= 0) r = readOptions(m, {
        {"last_choice", [&](sd_bus_message* v) { return readVariant(v, 's', &lastChoice); }},
        {"uri", [&](sd_bus_message* v) { return readVariant(v, 's', &uri); }},
    });
    if (r < 0) return r;
    if (choices.empty() || !portal.isAndroidReady()) {
        std::string choice = chooseApplication(choices);
        return Portal::replyNow(m, kResponseOk, [&choice](sd_bus_message* reply, const Fields&) {
            return appendEntry(reply, "choice", "s", choice.c_str());
        });
    }
    std::vector<std::string> folders = applicationFolders();
    std::vector<std::string> names;
    for (const std::string& choice : choices) names.push_back(nameOf(choice, folders));
    uint64_t id = portal.nextId();
    JsonObject line;
    line.text("type", "portal.choose_app").number("id", int64_t(id)).text("app_id", appId).text("uri", uri);
    line.raw("choices", writeStringList(choices)).raw("names", writeStringList(names)).text("last_choice", lastChoice);
    line.text("parent_window", parent);
    return portal.ask(m, handle, id, line, writeChoice);
}

int onUpdateChoices(sd_bus_message* m, void*, sd_bus_error*) { return sd_bus_reply_method_return(m, ""); }

const sd_bus_vtable kVtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("ChooseApplication", "ossasa{sv}", "ua{sv}", onChooseApplication, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("UpdateChoices", "oas", "", onUpdateChoices, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_VTABLE_END,
};

}  // namespace

int addAppChooser(Portal& portal) { return portal.addInterface(kInterface, kVtable, &portal); }

}  // namespace pcportal
