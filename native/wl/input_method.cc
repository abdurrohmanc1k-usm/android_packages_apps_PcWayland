#include "wl/input_method.h"

#include <algorithm>

#include "input-method-unstable-v2-server-protocol.h"
#include "wl/seat.h"
#include "wl/server.h"
#include "wl/surface.h"
#include "wl/text_input.h"
#include "wl/xdg.h"

namespace pcwl {

constexpr const char* kPopupRole = "zwp_input_popup_surface_v2";

// One zwp_input_method_v2. An inert one (a second input method on the seat) only got `unavailable`.
struct InputMethod::Method {
    InputMethod* owner = nullptr;
    wl_resource* resource = nullptr;
    bool isInert = false;
    bool isActive = false;
    uint32_t doneCount = 0;
    // Double-buffered by commit_string, set_preedit_string and delete_surrounding_text.
    std::optional<Preedit> preedit;
    std::string commit;
    uint32_t deleteBefore = 0;
    uint32_t deleteAfter = 0;

    void resetPending() {
        preedit.reset();
        commit.clear();
        deleteBefore = 0;
        deleteAfter = 0;
    }
};

// One zwp_input_popup_surface_v2: the role of the candidate window's surface.
struct InputMethod::Popup : SurfaceRole {
    InputMethod* owner = nullptr;
    wl_resource* resource = nullptr;
    Surface* surface = nullptr;
    std::optional<Rect> lastRectangle;  // what text_input_rectangle last said

    void onCommit(Surface&) override {
        if (owner) owner->onPopupCommitted();
    }
    Window* windowOf() override;
    void onSurfaceDestroyed() override { surface = nullptr; }
};

Window* InputMethod::Popup::windowOf() {
    if (!owner) return nullptr;
    return owner->seat().server().findWindow(owner->activeWindow());
}

namespace {

constexpr uint32_t kInputMethodVersion = 1;

InputMethod::Method* methodOf(wl_resource* r) {
    return static_cast<InputMethod::Method*>(wl_resource_get_user_data(r));
}

void destroyRequest(wl_client*, wl_resource* r) { wl_resource_destroy(r); }

void commitString(wl_client*, wl_resource* r, const char* text) {
    InputMethod::Method* method = methodOf(r);
    if (!method->isInert) method->commit = text;
}

void setPreeditString(wl_client*, wl_resource* r, const char* text, int32_t begin, int32_t end) {
    InputMethod::Method* method = methodOf(r);
    if (!method->isInert) method->preedit = Preedit{text, begin, end};
}

void deleteSurroundingText(wl_client*, wl_resource* r, uint32_t before, uint32_t after) {
    InputMethod::Method* method = methodOf(r);
    if (method->isInert) return;
    method->deleteBefore = before;
    method->deleteAfter = after;
}

void commitRequest(wl_client*, wl_resource* r, uint32_t) {
    InputMethod::Method* method = methodOf(r);
    if (!method->isInert) method->owner->onCommit(*method);
}

// Popup and grab objects of an inert input method (and of one that went away) are only there to be destroyed.
void destroyPopup(wl_resource* r);
const struct zwp_input_popup_surface_v2_interface kPopupImpl = {destroyRequest};

void getInputPopupSurface(wl_client* client, wl_resource* r, uint32_t id, wl_resource* surfaceResource) {
    InputMethod::Method* method = methodOf(r);
    wl_resource* resource = wl_resource_create(client, &zwp_input_popup_surface_v2_interface, wl_resource_get_version(r), id);
    if (!resource) {
        wl_client_post_no_memory(client);
        return;
    }
    if (method->isInert) {
        wl_resource_set_implementation(resource, &kPopupImpl, nullptr, nullptr);
        return;
    }
    auto* popup = new InputMethod::Popup();
    popup->owner = method->owner;
    popup->resource = resource;
    popup->surface = Surface::from(surfaceResource);
    wl_resource_set_implementation(resource, &kPopupImpl, popup, destroyPopup);
    if (!popup->surface->assignRole(kPopupRole, popup, r, ZWP_INPUT_METHOD_V2_ERROR_ROLE)) {
        popup->surface = nullptr;
        return;
    }
    method->owner->addPopup(popup);
}

void destroyPopup(wl_resource* r) {
    auto* popup = static_cast<InputMethod::Popup*>(wl_resource_get_user_data(r));
    if (!popup) return;
    if (popup->surface) popup->surface->clearRole(popup);
    if (popup->owner) popup->owner->removePopup(popup);
    delete popup;
}

void grabRelease(wl_client*, wl_resource* r) { wl_resource_destroy(r); }
const struct zwp_input_method_keyboard_grab_v2_interface kGrabImpl = {grabRelease};

void destroyGrab(wl_resource* r) {
    auto* owner = static_cast<InputMethod*>(wl_resource_get_user_data(r));
    if (owner) owner->onGrabGone(r);
}

void grabKeyboard(wl_client* client, wl_resource* r, uint32_t id) {
    InputMethod::Method* method = methodOf(r);
    wl_resource* resource = wl_resource_create(client, &zwp_input_method_keyboard_grab_v2_interface, wl_resource_get_version(r), id);
    if (!resource) {
        wl_client_post_no_memory(client);
        return;
    }
    if (method->isInert) {
        wl_resource_set_implementation(resource, &kGrabImpl, nullptr, nullptr);
        return;
    }
    wl_resource_set_implementation(resource, &kGrabImpl, method->owner, destroyGrab);
    method->owner->onGrabCreated(resource);
}

const struct zwp_input_method_v2_interface kMethodImpl = {commitString, setPreeditString, deleteSurroundingText,
                                                           commitRequest, getInputPopupSurface, grabKeyboard,
                                                           destroyRequest};

void destroyMethod(wl_resource* r) {
    InputMethod::Method* method = methodOf(r);
    if (method->owner && !method->isInert) method->owner->onMethodGone(method);
    delete method;
}

void getInputMethod(wl_client* client, wl_resource* manager, wl_resource*, uint32_t id) {
    wl_resource* resource = wl_resource_create(client, &zwp_input_method_v2_interface, wl_resource_get_version(manager), id);
    if (!resource) {
        wl_client_post_no_memory(client);
        return;
    }
    auto* method = new InputMethod::Method();
    method->owner = static_cast<InputMethod*>(wl_resource_get_user_data(manager));
    method->resource = resource;
    wl_resource_set_implementation(resource, &kMethodImpl, method, destroyMethod);
    method->owner->onMethodBound(method);
}

const struct zwp_input_method_manager_v2_interface kManagerImpl = {getInputMethod, destroyRequest};

void bindManager(wl_client* client, void* data, uint32_t version, uint32_t id) {
    wl_resource* resource = wl_resource_create(client, &zwp_input_method_manager_v2_interface, int(version), id);
    if (!resource) {
        wl_client_post_no_memory(client);
        return;
    }
    wl_resource_set_implementation(resource, &kManagerImpl, data, nullptr);
}

}  // namespace

InputMethod::InputMethod(Seat& seat) : seat_(seat) {
    wl_global_create(seat.server().display(), &zwp_input_method_manager_v2_interface, kInputMethodVersion, this,
                     bindManager);
}

InputMethod::~InputMethod() {
    if (method_) method_->owner = nullptr;
    for (Popup* popup : popups_) popup->owner = nullptr;
}

bool InputMethod::isAvailable() const { return method_ != nullptr; }

WindowId InputMethod::activeWindow() const { return method_ && method_->isActive ? window_ : 0; }

void InputMethod::onMethodBound(Method* method) {
    if (method_) {
        method->isInert = true;
        zwp_input_method_v2_send_unavailable(method->resource);
        return;
    }
    method_ = method;
    seat_.textInput().onInputMethodChanged();
}

void InputMethod::onMethodGone(Method* method) {
    if (method_ != method) return;
    for (Popup* popup : std::vector<Popup*>(popups_)) wl_resource_destroy(popup->resource);
    if (grab_) wl_resource_destroy(grab_);
    method_ = nullptr;
    refreshWindow();
    focus_ = nullptr;
    window_ = 0;
    cursor_.reset();
    seat_.restoreKeymap();
    seat_.textInput().onInputMethodChanged();
}

void InputMethod::addPopup(Popup* popup) { popups_.push_back(popup); }

void InputMethod::removePopup(Popup* popup) {
    std::erase(popups_, popup);
    refreshWindow();
}

void InputMethod::onPopupCommitted() { updatePopups(); }

void InputMethod::refreshWindow() {
    Window* window = seat_.server().findWindow(window_);
    if (window) seat_.server().schedulePresent(*window);
}

void InputMethod::onGrabCreated(wl_resource* grab) {
    if (grab_) wl_resource_destroy(grab_);
    grab_ = grab;
    zwp_input_method_keyboard_grab_v2_send_keymap(grab, WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1, seat_.keymapFd(), seat_.keymapSize());
    zwp_input_method_keyboard_grab_v2_send_repeat_info(grab, seat_.server().config().repeatRate,
                                                       seat_.server().config().repeatDelayMs);
    const uint32_t* mods = seat_.modifiers();
    zwp_input_method_keyboard_grab_v2_send_modifiers(grab, seat_.server().nextSerial(), mods[0], mods[1], mods[2], mods[3]);
}

void InputMethod::onGrabGone(wl_resource* grab) {
    if (grab_ != grab) return;
    grab_ = nullptr;
    seat_.restoreKeymap();
}

void InputMethod::onKeymapChanged() {
    if (!grab_) return;
    zwp_input_method_keyboard_grab_v2_send_keymap(grab_, WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1, seat_.keymapFd(), seat_.keymapSize());
}

bool InputMethod::sendGrabKey(uint32_t timeMs, uint32_t evdevCode, uint32_t state, bool hasModifiersChanged) {
    if (!grab_) return false;
    zwp_input_method_keyboard_grab_v2_send_key(grab_, seat_.server().nextSerial(), timeMs, evdevCode, state);
    if (!hasModifiersChanged) return true;
    const uint32_t* mods = seat_.modifiers();
    zwp_input_method_keyboard_grab_v2_send_modifiers(grab_, seat_.server().nextSerial(), mods[0], mods[1], mods[2], mods[3]);
    return true;
}

void InputMethod::sendState(const TextInputFields& fields) {
    wl_resource* r = method_->resource;
    if (fields.surrounding) {
        zwp_input_method_v2_send_surrounding_text(r, fields.surrounding->text.c_str(), uint32_t(fields.surrounding->cursor),
                                                  uint32_t(fields.surrounding->anchor));
    }
    zwp_input_method_v2_send_text_change_cause(r, fields.changeCause);
    zwp_input_method_v2_send_content_type(r, fields.hint, fields.purpose);
    zwp_input_method_v2_send_done(r);
    method_->doneCount++;
}

void InputMethod::deactivate() {
    if (!method_ || !method_->isActive) return;
    method_->isActive = false;
    method_->resetPending();
    zwp_input_method_v2_send_deactivate(method_->resource);
    zwp_input_method_v2_send_done(method_->resource);
    method_->doneCount++;
    refreshWindow();
    focus_ = nullptr;
    window_ = 0;
    cursor_.reset();
}

void InputMethod::onField(Surface* focus, WindowId window, const TextInputFields& fields, bool isNewField) {
    if (!method_) return;
    if (!fields.isEnabled || !focus) return deactivate();
    // Another field while one is active: the input method starts over, as for a new activation.
    if (method_->isActive && isNewField) deactivate();
    if (!method_->isActive) {
        method_->isActive = true;
        method_->resetPending();
        zwp_input_method_v2_send_activate(method_->resource);
    }
    focus_ = focus;
    window_ = window;
    cursor_ = fields.cursorRectangle;
    sendState(fields);
    updatePopups();
    refreshWindow();
}

void InputMethod::onCommit(Method& method) {
    ImeEdit edit;
    edit.preedit = method.preedit;
    edit.commit = method.commit;
    edit.deleteBefore = method.deleteBefore;
    edit.deleteAfter = method.deleteAfter;
    bool isActive = method.isActive;
    method.resetPending();
    if (isActive) seat_.textInput().applyInputMethodEdit(edit);
}

// Below the text cursor, or above it when the popup would leave the window; kept inside it sideways.
std::optional<Rect> InputMethod::placeOf(const Popup& popup, Size windowSize, int32_t parentX, int32_t parentY) const {
    if (!popup.surface || !cursor_) return std::nullopt;
    Size size = popup.surface->size();
    int32_t x = cursor_->x;
    int32_t y = cursor_->y + cursor_->h;
    if (windowSize.height > 0 && parentY + y + size.height > windowSize.height && parentY + cursor_->y - size.height >= 0) {
        y = cursor_->y - size.height;
    }
    if (windowSize.width > 0 && parentX + x + size.width > windowSize.width) x = std::max(-parentX, windowSize.width - parentX - size.width);
    return Rect{x, y, size.width, size.height};
}

std::vector<InputPopupPlacement> InputMethod::placePopups(const Surface& parent, Size windowSize, int32_t parentX,
                                                          int32_t parentY) const {
    std::vector<InputPopupPlacement> placed;
    if (!method_ || &parent != focus_) return placed;
    for (Popup* popup : popups_) {
        std::optional<Rect> at = placeOf(*popup, windowSize, parentX, parentY);
        if (!at) continue;
        placed.push_back({popup->surface, at->x, at->y, method_->isActive});
    }
    return placed;
}

// Tells each popup where the text is, in its own coordinates.
void InputMethod::updatePopups() {
    Window* window = seat_.server().findWindow(window_);
    if (!window || !focus_ || !cursor_ || !method_ || !method_->isActive) return;
    std::vector<TreeEntry> tree = window->tree();
    auto entry = std::find_if(tree.begin(), tree.end(), [this](const TreeEntry& e) { return e.surface == focus_; });
    if (entry == tree.end()) return;
    for (Popup* popup : popups_) {
        std::optional<Rect> at = placeOf(*popup, window->logicalSize(), entry->windowX, entry->windowY);
        if (!at) continue;
        Rect text{cursor_->x - at->x, cursor_->y - at->y, cursor_->w, cursor_->h};
        if (popup->lastRectangle && popup->lastRectangle->x == text.x && popup->lastRectangle->y == text.y &&
            popup->lastRectangle->w == text.w && popup->lastRectangle->h == text.h) {
            continue;
        }
        popup->lastRectangle = text;
        zwp_input_popup_surface_v2_send_text_input_rectangle(popup->resource, text.x, text.y, text.w, text.h);
    }
}

}  // namespace pcwl
