// A file:// URI as a path, shared by the pieces that read a picture a Linux app names (the notifications'
// image-path, the media players' mpris:artUrl). Header only.
#pragma once

#include <string>

namespace pcnotify {

constexpr char kFileScheme[] = "file://";

inline int hexValue(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

// file:///home/u/a%20b.png is /home/u/a b.png; a URI with a host other than the local one is no path.
inline std::string pathOfUri(const std::string& uri) {
    std::string rest = uri.substr(sizeof kFileScheme - 1);
    if (rest.rfind("localhost/", 0) == 0) rest.erase(0, sizeof "localhost" - 1);
    if (rest.empty() || rest[0] != '/') return {};
    std::string path;
    for (size_t i = 0; i < rest.size(); i++) {
        bool isEscape = rest[i] == '%' && i + 2 < rest.size() && hexValue(rest[i + 1]) >= 0 && hexValue(rest[i + 2]) >= 0;
        if (!isEscape) {
            path += rest[i];
            continue;
        }
        path += char(hexValue(rest[i + 1]) * 16 + hexValue(rest[i + 2]));
        i += 2;
    }
    return path;
}

}  // namespace pcnotify
