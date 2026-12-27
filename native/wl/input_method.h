// zwp_input_method_manager_v2 (with zwp_input_popup_surface_v2 and zwp_input_method_keyboard_grab_v2): a Wayland
// input method running next to the apps (Fcitx5, IBus' Wayland frontend) serves the text fields of the focused
// window instead of Android's keyboard. While one is bound the text input of the focused surface is relayed to it
// (activate, surrounding text, content type, done) and what it commits goes back to the text input as preedit,
// commit and delete events. Without one nothing here runs and wl/text_input.cc keeps talking to Android.
// One input method at a time: a second one gets `unavailable`. Its keyboard grab takes the seat's keys; keys it
// does not compose come back through zwp_virtual_keyboard_v1 (wl/virtual_keyboard.cc). Its popup surface (the
// candidate window) shows next to the text cursor in the window of the focused surface, without taking focus.
#pragma once

#include <wayland-server-core.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "core/region.h"
#include "core/scale.h"
#include "core/text_input_state.h"
#include "wl/scene.h"

namespace pcwl {

class Seat;
class Surface;

// Where an input popup goes in the window tree: [x], [y] relative to the node of its parent surface.
struct InputPopupPlacement {
    Surface* surface = nullptr;
    int32_t x = 0;
    int32_t y = 0;
    bool isVisible = false;
};

class InputMethod {
public:
    explicit InputMethod(Seat& seat);
    ~InputMethod();

    // An input method is bound: the text input serves it and Android's keyboard stays out of it.
    bool isAvailable() const;

    // From TextInput: the enabled field of [focus] (in [window]) changed; disabled fields (and no field) deactivate.
    void onField(Surface* focus, WindowId window, const TextInputFields& fields, bool isNewField);

    // The keyboard grab: true when it took the key (it goes nowhere else).
    bool sendGrabKey(uint32_t timeMs, uint32_t evdevCode, uint32_t state, bool hasModifiersChanged);
    void onKeymapChanged();

    // The input popups that go under [parent] ([parentX], [parentY]: its place in a window of [windowSize]).
    std::vector<InputPopupPlacement> placePopups(const Surface& parent, Size windowSize, int32_t parentX,
                                                 int32_t parentY) const;

    // Bookkeeping for the objects (see input_method.cc).
    struct Method;
    struct Popup;
    void onMethodBound(Method* method);
    void onMethodGone(Method* method);
    void onCommit(Method& method);
    void onPopupCommitted();
    void addPopup(Popup* popup);
    void removePopup(Popup* popup);
    void onGrabCreated(wl_resource* grab);
    void onGrabGone(wl_resource* grab);
    Seat& seat() const { return seat_; }
    WindowId activeWindow() const;

private:
    void deactivate();
    void sendState(const TextInputFields& fields);
    void updatePopups();
    void refreshWindow();
    std::optional<Rect> placeOf(const Popup& popup, Size windowSize, int32_t parentX, int32_t parentY) const;

    Seat& seat_;
    Method* method_ = nullptr;
    std::vector<Popup*> popups_;
    wl_resource* grab_ = nullptr;
    Surface* focus_ = nullptr;  // the surface of the active field
    WindowId window_ = 0;
    std::optional<Rect> cursor_;  // its cursor rectangle, surface coordinates
};

}  // namespace pcwl
