// One zwp_text_input_v3's double-buffered state: requests change the pending state, commit makes it current
// and counts toward the serial the done events carry. No Wayland here (wl/text_input.cc sends the events).
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "core/region.h"

namespace pcwl {

constexpr uint32_t kTextInputActionSubmit = 1;  // zwp_text_input_v3.action.submit

// zwp_text_input_v1's content_hint when the client sets no content type (completion, correction, capitalization).
constexpr uint32_t kTextInputV1DefaultHint = 0x7;

// v1's content_purpose to v3's: the hints are the same bits, but v3 has `pin` at 9, which shifts date, time,
// datetime and terminal up by one.
uint32_t textInputPurposeFromV1(uint32_t purpose);

struct SurroundingText {
    std::string text;  // UTF-8, at most 4000 bytes
    int32_t cursor = 0;  // byte offsets in text
    int32_t anchor = 0;
    bool operator==(const SurroundingText&) const = default;
};

struct TextInputFields {
    bool isEnabled = false;
    std::optional<SurroundingText> surrounding;
    uint32_t changeCause = 0;  // 0 input_method, 1 other
    uint32_t hint = 0;         // content_hint bits
    uint32_t purpose = 0;      // content_purpose
    std::optional<Rect> cursorRectangle;  // surface coordinates
    std::vector<uint32_t> actions;

    bool canSubmit() const;
    bool operator==(const TextInputFields&) const = default;
};

class TextInputState {
public:
    void enable();
    // text-input v1's activate: enables and keeps what the client already set.
    void activate();
    void disable();
    void setSurroundingText(std::string text, int32_t cursor, int32_t anchor);
    void setTextChangeCause(uint32_t cause);
    void setContentType(uint32_t hint, uint32_t purpose);
    void setCursorRectangle(Rect rectangle);
    // False for a list with `none` or an action twice (a protocol error).
    bool setAvailableActions(const std::vector<uint32_t>& actions);
    // Applies the pending state; true when the current state changed (Android must hear of it).
    bool commit();
    // Leave: the client sends everything again after the next enter. The serial keeps counting.
    void reset();

    const TextInputFields& current() const { return current_; }
    // The last commit applied an enable: another text field (or the same one again) got the focus.
    bool isNewField() const { return isNewField_; }
    uint32_t serial() const { return serial_; }

private:
    TextInputFields pending_;
    TextInputFields current_;
    uint32_t serial_ = 0;
    bool hasEnable_ = false;  // pending
    bool isNewField_ = false;
};

}  // namespace pcwl
