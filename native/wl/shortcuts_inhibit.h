// zwp_keyboard_shortcuts_inhibit_manager_v1 1: a virtual machine, remote desktop or game stream window asks to
// keep the shortcuts the system would take (Alt+Tab, Meta, Ctrl+Alt). An inhibitor is active while its surface's
// window has the keyboard; the window then asks Android for keyboard capture (Scene::onKeyboardCapture). When the
// system takes the capture back (the user held Esc), the inhibitor goes inactive until the window gets the keyboard
// again.
#pragma once

#include <wayland-server-core.h>

#include <set>
#include <vector>

#include "wl/scene.h"

namespace pcwl {

class Server;
class Surface;

class ShortcutsInhibit {
public:
    explicit ShortcutsInhibit(Server& server);

    // The keyboard moved (focus, a window gone, an inhibitor added or removed): sends active and inactive where
    // they changed, and the capture to the windows whose state changed.
    void refresh();
    // Android's capture of [window] ended without the client asking.
    void onCaptureEnded(WindowId window);

    struct Inhibitor {
        wl_resource* resource = nullptr;
        Surface* surface = nullptr;
        bool isActive = false;
        bool isBroken = false;  // the system took the capture; stays until the window loses the keyboard
        wl_listener surfaceDestroyed{};
    };

    void add(Inhibitor* inhibitor);
    void remove(Inhibitor* inhibitor);
    bool isInhibited(const Surface* surface) const;
    Server& server() const { return server_; }

private:
    bool isWanted(const Inhibitor& inhibitor) const;
    WindowId windowOf(const Inhibitor& inhibitor) const;

    Server& server_;
    std::vector<Inhibitor*> inhibitors_;
    std::set<WindowId> captured_;  // the windows Android was told to capture
};

}  // namespace pcwl
