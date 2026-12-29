// pc-cups-backend: CUPS's "android" backend, so apps that print through CUPS (LibreOffice, Qt, GTK without the
// portal) print with Android's print dialog. The X11 bundle has it at /run/pc-x11/lib/cups/backend/android;
// pc-containerd's session copies it to the distro's CUPS backend folder and makes the "Android" queue
// (android:/), whose description hands the job's PDF over unchanged (PcTerminal's README, "Printing").
//
// With no arguments it lists its device, as every CUPS backend does. With `job user title copies options [file]`
// it reads the PDF (the file, else stdin) into a memfd and sends it the way pc-portal's Print does: a
// "portal.print" line on PcWayland's bridge (packages/apps/PcWayland/BRIDGE.md, service "portal"). Android shows
// its print dialog, where the person picks the printer, the pages and the copies. Exit status: 0 once Android
// took the job (also when the person cancelled the dialog), 1 when Android does not answer or refuses the file.
#include <fcntl.h>
#include <poll.h>
#include <sys/mman.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <string>

#include "bridge.h"
#include "json.h"

namespace {

using pcnotify::Bridge;
using pcnotify::Fields;
using pcnotify::JsonObject;

// CUPS's backend exit codes (backend(7)).
constexpr int kBackendOk = 0;
constexpr int kBackendFailed = 1;

constexpr char kDevice[] = "direct android \"Android\" \"Android printing\"\n";
// Android answers hello at once when PcWayland runs.
constexpr int kHelloWaitMs = 10000;
// The print dialog stays open while the person picks the printer: Android has the PDF by then, so a dialog left
// open for longer only ends the job here.
constexpr int kAnswerWaitMs = 60 * 60 * 1000;
// PcWayland's limit for a print request (LinuxPortal's MAX_PRINT_BYTES).
constexpr size_t kMaxPdfBytes = size_t(512) << 20;
constexpr int64_t kRequestId = 1;
constexpr unsigned long kResponseFailed = 2;
constexpr size_t kJobArgs = 6;  // the program, job, user, title, copies and options

struct Exchange {
    bool isReady = false;     // Android took the "portal" service
    bool isAnswered = false;  // Android answered the print request
    unsigned long response = kResponseFailed;
};

enum class Wait { Done, TimedOut, Lost };

std::string helloLine() {
    return JsonObject().text("type", "hello").number("version", 1).raw("services", "[\"portal\"]").line();
}

std::string textOf(const Fields& fields, const char* key) {
    auto value = fields.find(key);
    return value == fields.end() ? std::string() : value->second;
}

void onLine(Exchange& exchange, const Fields& fields) {
    std::string type = textOf(fields, "type");
    if (type == "hello") {
        exchange.isReady = textOf(fields, "services").find("\"portal\"") != std::string::npos;
        return;
    }
    if (type != "portal.response" || std::strtoll(textOf(fields, "id").c_str(), nullptr, 10) != kRequestId) return;
    exchange.isAnswered = true;
    exchange.response = std::strtoul(textOf(fields, "response").c_str(), nullptr, 10);
}

// The whole job in a memfd (Android reads it with pread from offset 0); -1 when it is empty, too large or unreadable.
int copyToMemfd(int in) {
    int out = memfd_create("pc-cups-job", MFD_CLOEXEC);
    if (out < 0) return -1;
    char buffer[65536];
    size_t total = 0;
    for (;;) {
        ssize_t n = read(in, buffer, sizeof buffer);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0 || total + size_t(n) > kMaxPdfBytes) {
            if (n == 0 && total > 0) return out;
            close(out);
            return -1;
        }
        for (ssize_t done = 0; done < n;) {
            ssize_t written = write(out, buffer + done, size_t(n - done));
            if (written < 0 && errno == EINTR) continue;
            if (written <= 0) {
                close(out);
                return -1;
            }
            done += written;
        }
        total += size_t(n);
    }
}

// Reads the bridge until `done` is set, the connection ends or `timeoutMs` passes.
Wait waitFor(Bridge& bridge, const bool& done, int timeoutMs) {
    uint64_t deadline = pcnotify::nowMs() + uint64_t(timeoutMs);
    while (!done) {
        if (!bridge.isConnected()) return Wait::Lost;
        uint64_t now = pcnotify::nowMs();
        if (now >= deadline) return Wait::TimedOut;
        pollfd fd = {bridge.fd(), POLLIN, 0};
        int ready = poll(&fd, 1, int(deadline - now));
        if (ready < 0 && errno != EINTR) return Wait::Lost;
        if (ready > 0) bridge.onEvents(fd.revents);
    }
    return Wait::Done;
}

int openJob(int argc, char** argv) {
    return size_t(argc) > kJobArgs ? open(argv[kJobArgs], O_RDONLY | O_CLOEXEC) : dup(STDIN_FILENO);
}

int fail(const char* message) {
    std::fprintf(stderr, "ERROR: %s\n", message);
    return kBackendFailed;
}

// Android has the PDF once it answers; a dialog still open at the end of the wait keeps it.
int sendJob(Bridge& bridge, Exchange& exchange, int pdf, const char* title) {
    if (waitFor(bridge, exchange.isReady, kHelloWaitMs) != Wait::Done) return fail("Android is not answering");
    std::string line = JsonObject()
                           .text("type", "portal.print")
                           .number("id", kRequestId)
                           .text("title", title)
                           .number("fd", 0)
                           .number("fds", 1)
                           .line();
    if (!bridge.send(line, {pdf})) return fail("Android is not answering");
    std::fprintf(stderr, "INFO: Sent to Android's print dialog\n");
    Wait answer = waitFor(bridge, exchange.isAnswered, kAnswerWaitMs);
    if (answer == Wait::Lost) return fail("Android stopped answering");
    if (answer == Wait::TimedOut) return kBackendOk;
    if (exchange.response == kResponseFailed) return fail("Android could not print this file");
    return kBackendOk;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc == 1) {
        std::fputs(kDevice, stdout);
        return kBackendOk;
    }
    if (size_t(argc) < kJobArgs || size_t(argc) > kJobArgs + 1) {
        std::fprintf(stderr, "Usage: %s job-id user title copies options [file]\n", argv[0]);
        return kBackendFailed;
    }
    int in = openJob(argc, argv);
    if (in < 0) return fail("Cannot read the job");
    int pdf = copyToMemfd(in);
    close(in);
    if (pdf < 0) return fail("The job is empty or larger than 512 MB");
    Exchange exchange;
    Bridge bridge([&exchange](const Fields& fields) { onLine(exchange, fields); });
    bridge.keepConnected(helloLine());
    int status = bridge.isConnected() ? sendJob(bridge, exchange, pdf, argv[3]) : fail("Android is not answering");
    close(pdf);
    return status;
}
