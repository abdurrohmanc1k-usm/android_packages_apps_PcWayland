// What the clipboard and the primary selection hold when a Linux app owns them: the MIME types it offered
// and the way to ask it for one. wl_data_source, zwp_primary_selection_source_v1 and the data-control
// sources all stand behind it, so the selections do not care which protocol the app used.
#pragma once

#include <wayland-server-core.h>

#include <string>
#include <vector>

namespace pcwl {

class DataSource {
public:
    virtual ~DataSource() = default;
    // The client that owns the source.
    virtual wl_client* client() const = 0;
    virtual const std::vector<std::string>& offered() const = 0;
    // Asks the app to write [mime] into [fd]. The caller closes its own copy of the descriptor.
    virtual void requestSend(const char* mime, int fd) = 0;
    // Tells the app that something else took the selection.
    virtual void cancel() = 0;
};

}  // namespace pcwl
