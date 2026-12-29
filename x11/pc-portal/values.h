// pc-portal's plain logic: no bus, no bridge.
#pragma once

#include <string>
#include <vector>

namespace pcportal {

// The desktop file id of the bundle's "Android" entry (share/applications/capivaos-android.desktop): it
// hands links and files to Android through xdg-open.
constexpr char kAndroidAppId[] = "capivaos-android";

struct Rgb {
    double r, g, b;
};

// "#rrggbb" as the Settings portal's accent-color, each part from 0 to 1.
bool parseAccent(const std::string& hex, Rgb& out);

// A JSON array of strings, as Android sends paths ("[\"/home/u/a\"]"); empty when it is not one.
std::vector<std::string> parseStringList(const std::string& json);

// The other way: a JSON array of strings, for a line to Android.
std::string writeStringList(const std::vector<std::string>& values);

// file:// URI of an absolute path, every byte but unreserved ones and '/' escaped.
std::string fileUriOf(const std::string& path);

// The absolute path of a file:// URI with its %XX escapes undone; empty for another scheme, a host other than
// localhost, or a broken escape.
std::string pathOfFileUri(const std::string& uri);

// The Settings portal's namespace filter: none or "" takes all, "a.b.*" takes a prefix, else exact names.
bool isNamespaceWanted(const std::vector<std::string>& wanted, const std::string& space);

// The Name of a desktop file's [Desktop Entry]: Name[<locale>], Name[<language>], then Name; empty when it has none.
// `locale` is POSIX's ("pt_BR.UTF-8", "pt_BR@euro", "pt", or empty).
std::string parseDesktopName(const std::string& text, const std::string& locale);

// The AppChooser answer when Android cannot be asked: Android's entry when offered (or nothing is), else the first.
std::string chooseApplication(const std::vector<std::string>& choices);

}  // namespace pcportal
