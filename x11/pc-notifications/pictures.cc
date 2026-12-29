// The pictures of a notification, read here because Android cannot see the container's files: the app's
// icon (app_icon) and the image (image-data, else image-path), each a theme name, a path or a file:// URI.
#include <cstdlib>

#include "file_uri.h"
#include "icon_files.h"
#include "notifications.h"

namespace pcnotify {
namespace {

std::string nameOrPathOf(const std::string& nameOrUri) {
    if (nameOrUri.rfind(kFileScheme, 0) == 0) return pathOfUri(nameOrUri);
    return nameOrUri;
}

}  // namespace

Icon iconOf(const std::string& nameOrUri) {
    std::string name = nameOrPathOf(nameOrUri);
    if (name.empty()) return Icon{};
    std::string path = pctray::findIconFile(name, "");
    return path.empty() ? Icon{} : pctray::readIconFile(path);
}

// The spec's order: image-data, then image-path (app_icon is the app's icon, sent apart).
Icon imageOf(const Notification& n) {
    if (n.image.format != pctray::kIconNone) return n.image;
    return iconOf(n.imagePath);
}

const char* formatNameOf(const Icon& icon) {
    static const std::map<uint32_t, const char*> kNames = {
        {pctray::kIconPng, "png"}, {pctray::kIconSvg, "svg"}, {pctray::kIconArgb32, "argb32"}};
    auto name = kNames.find(icon.format);
    return name == kNames.end() ? nullptr : name->second;
}

}  // namespace pcnotify
