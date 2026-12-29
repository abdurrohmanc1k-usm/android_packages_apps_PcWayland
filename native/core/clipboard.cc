#include "core/clipboard.h"

#include <algorithm>
#include <cctype>
#include <iterator>
#include <map>

namespace pcwl {
namespace {

constexpr size_t kMaxTextBytes = 256 * 1024;
constexpr size_t kMaxImageBytes = 16 * 1024 * 1024;
constexpr size_t kMaxFilesBytes = 256 * 1024;
constexpr size_t kMaxHtmlBytes = 512 * 1024;
constexpr const char* kHtmlMime = "text/html";
constexpr const char* kGnomeCopiedFiles = "x-special/gnome-copied-files";

}  // namespace

const std::vector<ClipFormat>& readableFormats() {
    static const std::vector<ClipFormat> formats = {
        {"text/uri-list", ClipKind::Files},
        {"text/plain;charset=utf-8", ClipKind::Text},
        {"UTF8_STRING", ClipKind::Text},
        {"text/plain", ClipKind::Text},
        {"TEXT", ClipKind::Text},
        {"STRING", ClipKind::Text},
        {"image/png", ClipKind::Image},
        {"image/jpeg", ClipKind::ImageJpeg},
        {"image/webp", ClipKind::ImageWebp},
        {"image/gif", ClipKind::ImageGif},
        {kHtmlMime, ClipKind::Html},
    };
    return formats;
}

const std::vector<const char*>& offeredMimes(ClipKind kind) {
    static const std::map<ClipKind, std::vector<const char*>> table = {
        {ClipKind::Text, {"text/plain;charset=utf-8", "text/plain", "UTF8_STRING", "TEXT", "STRING"}},
        {ClipKind::Image, {"image/png"}},
        {ClipKind::ImageJpeg, {"image/jpeg"}},
        {ClipKind::ImageWebp, {"image/webp"}},
        {ClipKind::ImageGif, {"image/gif"}},
        {ClipKind::Html, {"text/plain;charset=utf-8", "text/plain", "UTF8_STRING", "TEXT", "STRING", kHtmlMime}},
        {ClipKind::Files, {"text/uri-list", "x-special/gnome-copied-files"}},
    };
    return table.at(kind);
}

namespace {

bool isOffered(const std::vector<std::string>& offered, const std::string& mime) {
    return std::find(offered.begin(), offered.end(), mime) != offered.end();
}

std::optional<ClipFormat> pickFirst(const std::vector<std::string>& offered, ClipKind only, bool isOnly) {
    for (const ClipFormat& format : readableFormats()) {
        if (isOnly && format.kind != only) continue;
        if (isOffered(offered, format.mime)) return format;
    }
    return std::nullopt;
}

}  // namespace

std::optional<ClipFormat> pickReadableFormat(const std::vector<std::string>& offered) {
    std::optional<ClipFormat> first = pickFirst(offered, ClipKind::Text, false);
    bool isRichText = first && first->kind == ClipKind::Text && isOffered(offered, kHtmlMime);
    if (isRichText) return ClipFormat{kHtmlMime, ClipKind::Html};
    return first;
}

std::optional<ClipFormat> pickTextFormat(const std::vector<std::string>& offered) {
    return pickFirst(offered, ClipKind::Text, true);
}

size_t maxClipBytes(ClipKind kind) {
    static const std::map<ClipKind, size_t> limits = {
        {ClipKind::Text, kMaxTextBytes},
        {ClipKind::Image, kMaxImageBytes},
        {ClipKind::Files, kMaxFilesBytes},
        {ClipKind::Html, kMaxHtmlBytes},
        {ClipKind::ImageJpeg, kMaxImageBytes},
        {ClipKind::ImageWebp, kMaxImageBytes},
        {ClipKind::ImageGif, kMaxImageBytes},
    };
    return limits.at(kind);
}

std::vector<uint8_t> packHtml(const std::string& plain, const std::string& html) {
    std::vector<uint8_t> out;
    out.reserve(4 + plain.size() + html.size());
    for (int shift = 24; shift >= 0; shift -= 8) out.push_back(uint8_t(plain.size() >> shift));
    out.insert(out.end(), plain.begin(), plain.end());
    out.insert(out.end(), html.begin(), html.end());
    return out;
}

bool unpackHtml(const std::vector<uint8_t>& bytes, std::string& plain, std::string& html) {
    if (bytes.size() < 4) return false;
    size_t plainSize = 0;
    for (int i = 0; i < 4; ++i) plainSize = (plainSize << 8) | bytes[i];
    if (plainSize > bytes.size() - 4) return false;
    plain.assign(bytes.begin() + 4, bytes.begin() + 4 + long(plainSize));
    html.assign(bytes.begin() + 4 + long(plainSize), bytes.end());
    return true;
}

namespace {

// Tags that end a line of text.
bool isBlockTag(const std::string& name) {
    static const char* const kBlocks[] = {"br", "p", "div", "li", "tr", "h1", "h2", "h3", "h4", "h5", "h6", "pre"};
    return std::find(std::begin(kBlocks), std::end(kBlocks), name) != std::end(kBlocks);
}

std::string decodeEntity(const std::string& name) {
    static const std::map<std::string, std::string> table = {
        {"amp", "&"}, {"lt", "<"}, {"gt", ">"}, {"quot", "\""}, {"apos", "'"}, {"nbsp", " "}, {"#39", "'"}};
    auto found = table.find(name);
    return found == table.end() ? "&" + name + ";" : found->second;
}

// The name of the tag that starts at [open] (a '<'), lowercase, without the slash; [isClosing] says it had one.
std::string tagNameAt(const std::string& html, size_t open, bool& isClosing) {
    size_t i = open + 1;
    isClosing = i < html.size() && html[i] == '/';
    if (isClosing) ++i;
    std::string name;
    while (i < html.size() && isalnum(static_cast<unsigned char>(html[i]))) name.push_back(char(tolower(html[i++])));
    return name;
}

}  // namespace

std::string stripHtml(const std::string& html) {
    std::string out;
    auto endLine = [&] {
        while (!out.empty() && out.back() == ' ') out.pop_back();
        if (!out.empty() && out.back() != '\n') out.push_back('\n');
    };
    for (size_t i = 0; i < html.size();) {
        char c = html[i];
        if (c == '<') {
            bool isClosing = false;
            std::string name = tagNameAt(html, i, isClosing);
            size_t close = html.find('>', i);
            if (close == std::string::npos) break;
            bool isHidden = !isClosing && (name == "script" || name == "style");
            size_t skip = isHidden ? html.find("</" + name, close) : std::string::npos;
            i = skip == std::string::npos ? close + 1 : skip;
            if (isBlockTag(name)) endLine();
            continue;
        }
        if (c == '&') {
            size_t semi = html.find(';', i);
            bool isEntity = semi != std::string::npos && semi - i <= 6;
            if (isEntity) {
                out += decodeEntity(html.substr(i + 1, semi - i - 1));
                i = semi + 1;
                continue;
            }
        }
        ++i;
        bool isSpace = c == ' ' || c == '\t' || c == '\n' || c == '\r';
        if (!isSpace) out.push_back(c);
        else if (!out.empty() && out.back() != ' ' && out.back() != '\n') out.push_back(' ');
    }
    while (!out.empty() && (out.back() == ' ' || out.back() == '\n')) out.pop_back();
    return out;
}

std::vector<uint8_t> encodeClip(ClipKind kind, const std::vector<uint8_t>& bytes, const std::string& mime) {
    if (kind == ClipKind::Html) {
        std::string plain, html;
        if (!unpackHtml(bytes, plain, html)) return {};
        if (mime == kHtmlMime) return std::vector<uint8_t>(html.begin(), html.end());
        if (plain.empty()) plain = stripHtml(html);
        return std::vector<uint8_t>(plain.begin(), plain.end());
    }
    if (kind != ClipKind::Files || mime != kGnomeCopiedFiles) return bytes;
    // "copy", then the URIs one per line, no CR and no final newline.
    std::string out = "copy";
    std::string line;
    for (uint8_t c : bytes) {
        if (c == '\r') continue;
        if (c != '\n') {
            line.push_back(char(c));
            continue;
        }
        if (!line.empty()) out += "\n" + line;
        line.clear();
    }
    if (!line.empty()) out += "\n" + line;
    return std::vector<uint8_t>(out.begin(), out.end());
}

}  // namespace pcwl
