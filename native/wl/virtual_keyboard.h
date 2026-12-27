// zwp_virtual_keyboard_manager_v1: a client (an input method forwarding the keys it did not compose, a remote
// desktop tool) types into the focused window with a keymap of its own. The keys reach the focused client as
// wl_keyboard events, after the client got the virtual keyboard's keymap; the next physical key brings the
// seat's keymap back. Any client may create one: the apps of a container are one trust domain.
#pragma once

namespace pcwl {

class Seat;

void registerVirtualKeyboard(Seat& seat);

}  // namespace pcwl
