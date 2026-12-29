// xdg_wm_dialog_v1 (xdg-dialog-v1): a toplevel with a parent is a dialog, and set_modal says it must be answered
// first. While a modal dialog is mapped its parent gets no input (Server::modalOf), and focusing the parent
// brings the dialog forward.
#pragma once

namespace pcwl {

class Server;

void registerDialogs(Server& server);

}  // namespace pcwl
