// zwp_text_input_manager_v3 2: Android's input method types into Linux apps. The text-input focus follows
// the keyboard focus; the enabled text input of the focused surface is reported to the scene (its kind,
// its surrounding text, its cursor rectangle in window pixels), and what the input method does comes
// back as one batch of preedit, commit, delete and action events closed by done. One text input is
// served at a time (an input method on the seat, when there is one, takes the field instead of Android: wl/input_method.cc): an enable while another is enabled is ignored, as the protocol asks.
#pragma once

#include <wayland-server-core.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "core/text_input_state.h"
#include "wl/scene.h"

namespace pcwl {

class Seat;
class Surface;

struct Preedit {
    std::string text;  // UTF-8
    int32_t cursorBegin = 0;  // bytes in text; both -1 hides the cursor
    int32_t cursorEnd = 0;
};

// One step of the input method, applied by the client in the protocol's order: the old preedit goes,
// the surrounding bytes are deleted, the commit is inserted, the new preedit is shown, then the action.
struct ImeEdit {
    std::optional<Preedit> preedit;
    std::string commit;
    uint32_t deleteBefore = 0;  // bytes
    uint32_t deleteAfter = 0;
    bool isSubmit = false;
};

class TextInput {
public:
    explicit TextInput(Seat& seat);
    ~TextInput();

    // The keyboard focus moved ([surface] null: nowhere). Called after wl_keyboard.enter.
    void setFocus(Surface* surface, WindowId window);
    void onSurfaceGone(Surface& surface);
    // From Android: dropped unless [window] has the enabled text input.
    void sendEdit(WindowId window, const ImeEdit& edit);

    // A Wayland input method (wl/input_method.cc) appeared or went away: the enabled field moves between it and
    // Android's keyboard. What the input method commits is applied like what Android's does.
    void onInputMethodChanged();
    void applyInputMethodEdit(const ImeEdit& edit) { sendEdit(window_, edit); }

    // Bookkeeping for bound resources (Binding is one zwp_text_input_v3).
    struct Binding;
    void addBinding(Binding* binding);
    void removeBinding(Binding* binding);
    void onCommitted(Binding& binding, bool isChanged);
    void onInputPanel(Binding& binding, bool isShown);

private:
    void enter(Binding& binding);
    void report(const TextInputFields& fields, bool isNewField = false);
    void reportToAndroid(const TextInputFields& fields, bool isNewField);
    std::optional<Rect> cursorInWindow(const TextInputFields& fields) const;

    Seat& seat_;
    std::vector<Binding*> bindings_;
    Surface* focus_ = nullptr;
    WindowId window_ = 0;
    Binding* active_ = nullptr;  // the enabled text input of the focused surface
};

}  // namespace pcwl
