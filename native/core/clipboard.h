// What the clipboard carries between Android and the Linux apps, and which MIME types stand for it.
// Plain text, HTML, PNG/JPEG/WebP/GIF images and file lists (text/uri-list); everything else a Linux app offers is
// left out.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace pcwl {

// The codes are shared with NativeCompositor.kt (ClipKind).
// Image is PNG; the other types have a kind each, so the bytes keep their type on the way to Android's clip.
// Html carries the plain text and the HTML in one buffer (packHtml).
enum class ClipKind : int32_t { Text = 0, Image = 1, Files = 2, Html = 3, ImageJpeg = 4, ImageWebp = 5, ImageGif = 6 };

struct ClipFormat {
    const char* mime;
    ClipKind kind;
};

// What a Linux app's selection is read as, best first (text before image: copying a picture in a
// browser offers no text, copying text never offers a picture; HTML last, its own pick is below).
const std::vector<ClipFormat>& readableFormats();

// The bytes a Linux app gets for [mime] out of a clip of [kind] (what Android pushed, or what the last Linux
// source left). Files are kept as text/uri-list; the file managers of GTK also read them as
// x-special/gnome-copied-files ("copy" and one URI per line).
std::vector<uint8_t> encodeClip(ClipKind kind, const std::vector<uint8_t>& bytes, const std::string& mime);

// The plain text and the HTML of a rich text clip as one buffer: a 4-byte big-endian length of the plain text,
// the plain text, then the HTML. The plain text is empty when the Linux app offered none.
std::vector<uint8_t> packHtml(const std::string& plain, const std::string& html);
bool unpackHtml(const std::vector<uint8_t>& bytes, std::string& plain, std::string& html);

// The text of an HTML document: tags dropped, entities decoded, blocks as lines.
std::string stripHtml(const std::string& html);

// What Android's clip is offered as to the Linux apps.
const std::vector<const char*>& offeredMimes(ClipKind kind);

// The first readable format the source offers, if any. Rich text (HTML) wins over its own plain text but not
// over a picture: a browser's "copy image" offers HTML with the picture and no text.
std::optional<ClipFormat> pickReadableFormat(const std::vector<std::string>& offered);

// The plain text format a source offers, if any: the second read of a rich text copy.
std::optional<ClipFormat> pickTextFormat(const std::vector<std::string>& offered);

// Android's binder carries the text (as UTF-16), images travel by a file: the limits differ.
size_t maxClipBytes(ClipKind kind);

}  // namespace pcwl
