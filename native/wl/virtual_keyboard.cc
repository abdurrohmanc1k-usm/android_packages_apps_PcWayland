#include "wl/virtual_keyboard.h"

#include <unistd.h>

#include <algorithm>
#include <vector>

#include "virtual-keyboard-unstable-v1-server-protocol.h"
#include "wl/seat.h"
#include "wl/server.h"

namespace pcwl {

namespace {

constexpr uint32_t kVirtualKeyboardVersion = 1;

// One zwp_virtual_keyboard_v1: its keymap (the client's file descriptor) and the keys it holds down.
struct VirtualKeyboard {
    Seat* seat = nullptr;
    wl_resource* resource = nullptr;
    int fd = -1;
    uint32_t size = 0;
    std::vector<uint32_t> pressed;

    ~VirtualKeyboard() {
        if (fd >= 0) close(fd);
    }
    bool hasKeymap() const { return fd >= 0; }
};

VirtualKeyboard* keyboardOf(wl_resource* r) { return static_cast<VirtualKeyboard*>(wl_resource_get_user_data(r)); }

void setKeymap(wl_client*, wl_resource* r, uint32_t format, int32_t fd, uint32_t size) {
    VirtualKeyboard* keyboard = keyboardOf(r);
    if (format != WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1 || size == 0) {
        close(fd);
        return;
    }
    if (keyboard->fd >= 0) close(keyboard->fd);
    keyboard->fd = fd;
    keyboard->size = size;
    keyboard->seat->virtualKeymapChanged(keyboard, fd, size);
}

void sendKey(wl_client*, wl_resource* r, uint32_t timeMs, uint32_t key, uint32_t state) {
    VirtualKeyboard* keyboard = keyboardOf(r);
    if (!keyboard->hasKeymap()) {
        wl_resource_post_error(r, ZWP_VIRTUAL_KEYBOARD_V1_ERROR_NO_KEYMAP, "no keymap was set");
        return;
    }
    bool isPressed = state == WL_KEYBOARD_KEY_STATE_PRESSED;
    auto held = std::find(keyboard->pressed.begin(), keyboard->pressed.end(), key);
    if (isPressed && held == keyboard->pressed.end()) keyboard->pressed.push_back(key);
    if (!isPressed && held != keyboard->pressed.end()) keyboard->pressed.erase(held);
    keyboard->seat->virtualKey(keyboard, keyboard->fd, keyboard->size, timeMs, key, state);
}

void sendModifiers(wl_client*, wl_resource* r, uint32_t depressed, uint32_t latched, uint32_t locked, uint32_t group) {
    VirtualKeyboard* keyboard = keyboardOf(r);
    if (!keyboard->hasKeymap()) {
        wl_resource_post_error(r, ZWP_VIRTUAL_KEYBOARD_V1_ERROR_NO_KEYMAP, "no keymap was set");
        return;
    }
    keyboard->seat->virtualModifiers(keyboard, keyboard->fd, keyboard->size, depressed, latched, locked, group);
}

void destroyRequest(wl_client*, wl_resource* r) { wl_resource_destroy(r); }

const struct zwp_virtual_keyboard_v1_interface kKeyboardImpl = {setKeymap, sendKey, sendModifiers, destroyRequest};

// Nothing stays down after the keyboard: its keys are released to the focused client.
void destroyKeyboard(wl_resource* r) {
    VirtualKeyboard* keyboard = keyboardOf(r);
    for (uint32_t key : keyboard->pressed) {
        keyboard->seat->virtualKey(keyboard, keyboard->fd, keyboard->size, keyboard->seat->server().nowMs(), key,
                                   WL_KEYBOARD_KEY_STATE_RELEASED);
    }
    keyboard->seat->releaseVirtualKeyboard(keyboard);
    delete keyboard;
}

void createVirtualKeyboard(wl_client* client, wl_resource* manager, wl_resource*, uint32_t id) {
    wl_resource* resource = wl_resource_create(client, &zwp_virtual_keyboard_v1_interface, wl_resource_get_version(manager), id);
    if (!resource) {
        wl_client_post_no_memory(client);
        return;
    }
    auto* keyboard = new VirtualKeyboard();
    keyboard->seat = static_cast<Seat*>(wl_resource_get_user_data(manager));
    keyboard->resource = resource;
    wl_resource_set_implementation(resource, &kKeyboardImpl, keyboard, destroyKeyboard);
}

const struct zwp_virtual_keyboard_manager_v1_interface kManagerImpl = {createVirtualKeyboard};

void bindManager(wl_client* client, void* data, uint32_t version, uint32_t id) {
    wl_resource* resource = wl_resource_create(client, &zwp_virtual_keyboard_manager_v1_interface, int(version), id);
    if (!resource) {
        wl_client_post_no_memory(client);
        return;
    }
    wl_resource_set_implementation(resource, &kManagerImpl, data, nullptr);
}

}  // namespace

void registerVirtualKeyboard(Seat& seat) {
    wl_global_create(seat.server().display(), &zwp_virtual_keyboard_manager_v1_interface, kVirtualKeyboardVersion, &seat,
                     bindManager);
}

}  // namespace pcwl
