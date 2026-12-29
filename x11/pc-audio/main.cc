// pc-audio: every Android output and input as a PipeWire sink or source of the container, and (when the person
// turned it on) an Android player of its own for each Linux app. pc-portal starts it with the session, through the
// bundle's launcher, which points libpipewire at the bundle's modules, plugins and client.conf; its messages go to
// pc-portal's log. One runs per container: a second one finds the lock taken and ends. It waits for PipeWire and for
// Android whenever they are not there.
#include <fcntl.h>
#include <signal.h>
#include <sys/file.h>
#include <unistd.h>

#include <cstdio>
#include <string>

#include "audio.h"

namespace {

// In the container's own /tmp: each container has one pc-audio, whatever starts it.
bool takeLock() {
    std::string path = "/tmp/.pc-audio-" + std::to_string(getuid()) + ".lock";
    int fd = open(path.c_str(), O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600);
    return fd >= 0 && flock(fd, LOCK_EX | LOCK_NB) == 0;  // held until the process ends
}

}  // namespace

int main(int argc, char** argv) {
    signal(SIGPIPE, SIG_IGN);
    if (!takeLock()) return 0;
    pw_init(&argc, &argv);
    {
        pcaudio::Audio audio;
        audio.run();
    }
    pw_deinit();
    std::fprintf(stderr, "pc-audio: stopped\n");
    return 1;
}
