// xdg_toplevel_icon_v1 1: a client names its window's icon, or hands over pixels (shm, square). The compositor keeps
// the name and the largest buffer, copied when it is added (the client may free the buffer), and the icon becomes the
// window's task icon on the next commit of the toplevel (XdgToplevel::setIcon).
#pragma once

namespace pcwl {

class Server;

class ToplevelIcons {
public:
    explicit ToplevelIcons(Server& server);
};

}  // namespace pcwl
