// org.freedesktop.impl.portal.Email: the app's draft (addresses, subject, body, attachments) opens in an
// Android mail app ("portal.email"): Android's chooser for ACTION_SEND or ACTION_SENDTO, the attachments as
// content URIs. The answer says the draft was handed over; Android cannot tell whether it was sent. The bridge
// carries 4 files a line: a draft with more attachments is refused, never cut.
#include <unistd.h>

#include <climits>

#include "portal.h"

namespace pcportal {
namespace {

constexpr char kInterface[] = "org.freedesktop.impl.portal.Email";
constexpr size_t kMaxAttachments = 4;
// The bridge's line is 64 KiB: the body is cut well under it, on a character.
constexpr size_t kMaxBodyBytes = 24 * 1024;
constexpr size_t kMaxSubjectBytes = 1024;

std::string cutAtCharacter(std::string text, size_t limit) {
    if (text.size() <= limit) return text;
    size_t end = limit;
    while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xc0) == 0x80) end--;
    return text.substr(0, end);
}

// The attachments' file descriptors (ah): they belong to the message and stay open while it is.
int readFds(sd_bus_message* m, std::vector<int>& fds) {
    int r = sd_bus_message_enter_container(m, 'v', "ah");
    if (r >= 0) r = sd_bus_message_enter_container(m, 'a', "h");
    if (r < 0) return r;
    int fd = -1;
    while ((r = sd_bus_message_read(m, "h", &fd)) > 0) fds.push_back(fd);
    if (r < 0) return r;
    if ((r = sd_bus_message_exit_container(m)) < 0) return r;
    return sd_bus_message_exit_container(m);
}

// What the file is called when the app gave a path (the document portal's /run/user/.../doc/<id>/<name>), else "".
std::string nameOfFd(int fd) {
    char path[PATH_MAX];
    ssize_t size = readlink(("/proc/self/fd/" + std::to_string(fd)).c_str(), path, sizeof path - 1);
    if (size <= 0 || path[0] != '/') return "";
    std::string full(path, size_t(size));
    if (full.size() > 10 && full.compare(full.size() - 10, 10, " (deleted)") == 0) full.resize(full.size() - 10);
    return full.substr(full.rfind('/') + 1);
}

int onComposeEmail(sd_bus_message* m, void* userdata, sd_bus_error*) {
    auto& portal = *static_cast<Portal*>(userdata);
    const char *handle = nullptr, *appId = nullptr, *parent = nullptr, *subject = "", *body = "";
    std::vector<std::string> addresses, cc, bcc;
    std::vector<int> fds;
    int r = sd_bus_message_read(m, "oss", &handle, &appId, &parent);
    if (r >= 0) r = readOptions(m, {
        {"addresses", [&](sd_bus_message* v) { return readStringArrayVariant(v, addresses); }},
        {"cc", [&](sd_bus_message* v) { return readStringArrayVariant(v, cc); }},
        {"bcc", [&](sd_bus_message* v) { return readStringArrayVariant(v, bcc); }},
        {"subject", [&](sd_bus_message* v) { return readVariant(v, 's', &subject); }},
        {"body", [&](sd_bus_message* v) { return readVariant(v, 's', &body); }},
        {"attachment_fds", [&](sd_bus_message* v) { return readFds(v, fds); }},
    });
    if (r < 0) return r;
    if (fds.size() > kMaxAttachments) return Portal::replyNow(m, kResponseFailed);
    std::vector<std::string> names;
    for (int fd : fds) names.push_back(nameOfFd(fd));
    uint64_t id = portal.nextId();
    JsonObject line;
    line.text("type", "portal.email").number("id", int64_t(id)).text("app_id", appId);
    line.raw("addresses", writeStringList(addresses)).raw("cc", writeStringList(cc)).raw("bcc", writeStringList(bcc));
    line.text("subject", cutAtCharacter(subject, kMaxSubjectBytes)).text("body", cutAtCharacter(body, kMaxBodyBytes));
    line.raw("names", writeStringList(names)).number("fds", int64_t(fds.size()));
    return portal.askWithFiles(m, handle, id, line, nullptr, fds);
}

const sd_bus_vtable kVtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("ComposeEmail", "ossa{sv}", "ua{sv}", onComposeEmail, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_VTABLE_END,
};

}  // namespace

int addEmail(Portal& portal) { return portal.addInterface(kInterface, kVtable, &portal); }

}  // namespace pcportal
