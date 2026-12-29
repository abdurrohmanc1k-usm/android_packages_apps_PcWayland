// pc-screencast: the producer of one screen cast. pc-portal's ScreenCast starts it (through the bundle's launcher,
// which points libpipewire at the bundle's modules, plugins and client.conf) with its end of the cast socket as
// its first argument (the word "metadata" after it: the pointer comes as SPA_META_Cursor), once Android agreed to share the screen. It publishes Android's frames as a PipeWire
// Video/Source node in the container's PipeWire, prints "node <id>" on stdout for pc-portal, and ends with the
// cast: when Android closes the socket (its Stop), on SIGTERM (the portal session closed), or on a PipeWire error.
#include <fcntl.h>
#include <signal.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "producer.h"

int main(int argc, char** argv) {
    int socket = argc >= 2 ? std::atoi(argv[1]) : -1;
    if (socket < 0 || argc > 3 || fcntl(socket, F_SETFD, FD_CLOEXEC) < 0) {
        std::fprintf(stderr, "usage: pc-screencast <fd of the cast socket> [metadata]\n");
        return 2;
    }
    bool isCursorMetadata = argc == 3 && std::strcmp(argv[2], "metadata") == 0;
    signal(SIGPIPE, SIG_IGN);
    pw_init(&argc, &argv);
    pw_main_loop* loop = pw_main_loop_new(nullptr);
    if (!loop) {
        std::fprintf(stderr, "pc-screencast: no PipeWire loop\n");
        return 1;
    }
    int code = 0;
    {
        pccast::Producer producer(loop, socket, isCursorMetadata);
        if (!producer.exitCode()) pw_main_loop_run(loop);
        code = producer.exitCode();
    }
    pw_main_loop_destroy(loop);
    pw_deinit();
    return code;
}
