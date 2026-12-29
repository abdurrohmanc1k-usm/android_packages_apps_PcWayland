// zwp_idle_inhibit_manager_v1 1: a player or a presentation keeps the screen from blanking while one of its
// surfaces is shown. A window holds the inhibition while a surface of its tree has an inhibitor and the window is
// mapped; Android keeps that window's screen on (Scene::onWindowIdleInhibit).
#pragma once

#include <wayland-server-core.h>

#include <cstdint>
#include <set>
#include <vector>

#include "wl/scene.h"

namespace pcwl {

class Server;
class Surface;

class IdleInhibit {
public:
    explicit IdleInhibit(Server& server);

    struct Inhibitor {
        wl_resource* resource = nullptr;
        Surface* surface = nullptr;  // null once the surface is gone
        IdleInhibit* owner = nullptr;
    };

    void add(Inhibitor* inhibitor);
    void remove(Inhibitor* inhibitor);
    // The surface is going away: its inhibitors stop counting.
    void onSurfaceGone(Surface& surface);
    // The window is gone for Android already: nothing to tell it.
    void onWindowGone(WindowId window);
    // Tells the scene which windows are inhibited now, those that changed only.
    void refresh();

private:
    std::set<WindowId> windowsHeld() const;

    Server& server_;
    std::vector<Inhibitor*> inhibitors_;
    std::set<WindowId> reported_;
};

}  // namespace pcwl
