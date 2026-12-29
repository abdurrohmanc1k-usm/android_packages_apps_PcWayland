// ext_data_control_manager_v1 and zwlr_data_control_manager_v1: clipboard access without a window. wl-copy
// and wl-paste, CopyQ and cliphist use them, since they cannot take the keyboard focus the other
// data-device protocols ask for. The two protocols are the same one under two names (the wlr one is the
// older), so one implementation serves both through a table of the generated calls (data_control.cc).
//
// A data-control device sees the clipboard and the primary selection whoever has the focus. What it sets
// goes through Selection and PrimarySelection like any other Linux app's selection, so it reaches Android's
// clipboard and the other apps. When either selection changes (a Linux app, an Android copy, another
// data-control client), Selection and PrimarySelection tell it here.
#pragma once

#include <wayland-server-core.h>

#include <cstdint>
#include <vector>

namespace pcwl {

class Server;

class DataControl {
public:
    explicit DataControl(Server& server);
    ~DataControl();
    DataControl(const DataControl&) = delete;
    DataControl& operator=(const DataControl&) = delete;

    // From Selection and PrimarySelection: what they hold changed. Every device is told.
    void onSelectionChanged();
    void onPrimaryChanged();

    // Bookkeeping for the bound resources (called from the protocol handlers).
    void addDevice(wl_resource* device);
    void removeDevice(wl_resource* device);
    Server& server() const { return server_; }

private:
    Server& server_;
    std::vector<wl_resource*> devices_;
};

}  // namespace pcwl
