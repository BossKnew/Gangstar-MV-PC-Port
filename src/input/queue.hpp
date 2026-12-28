#pragma once
#include "ipc/wire.hpp"
#include <algorithm>
#include <array>

namespace input {
// USB usage values used by the Mac SDL 1.3 keyboard ABI.
constexpr uint32_t scancode(unsigned vk, unsigned flags = 0) noexcept {
    if (vk >= 'A' && vk <= 'Z')
        return 4 + (vk - 'A');
    if (vk >= '1' && vk <= '9')
        return 30 + (vk - '1');
    switch (vk) {
    case 0x10: // WM_KEYDOWN encodes the Shift side in the hardware scan code.
        return ((flags >> 16) & 255) == 0x36 ? 229 : 225;
    case 0x11:
        return flags & (1u << 24) ? 228 : 224;
    case 0xa0:
        return 225;
    case 0xa1:
        return 229;
    case 0xa2:
        return 224;
    case 0xa3:
        return 228;
    case '0':
        return 39;
    case 0x0d:
        return 40; // Enter
    case 0x1b:
        return 41;
    case 0x08:
        return 42;
    case 0x09:
        return 43;
    case 0x20:
        return 44;
    case 0x27:
        return 79;
    case 0x25:
        return 80;
    case 0x28:
        return 81;
    case 0x26:
        return 82;
    default:
        return 0;
    }
}

// The producer and consumer run on the same desktop thread. Coalesce moves,
// never merge a press with a release, and drop stale input on focus loss.
class Queue {
    using Kind = wire::InputKind;
    std::array<wire::Input, 64> events{};
    wire::Look look{};
    unsigned head = 0, count = 0;
    void put(wire::Input event) noexcept {
        if (count && event.kind == Kind::motion) {
            auto& prev = events[(head + count - 1) % events.size()];
            if (prev.kind == Kind::motion) {
                prev = event;
                return;
            }
        }
        if (count == events.size()) {
            reset();
            return;
        }
        events[(head + count++) % events.size()] = event;
    }

  public:
    bool down = false, rightDown = false;
    void advanceTitle() noexcept { put({Kind::advanceTitle}); }
    void reset() noexcept {
        down = rightDown = false;
        look = {};
        head = 0;
        count = 1;
        events[0] = {Kind::reset};
    }
    void pointer(Kind kind, int x, int y, int width, int height) noexcept {
        if (width <= 0 || height <= 0) {
            reset();
            return;
        }
        bool& held = kind == Kind::rightPress || kind == Kind::rightRelease ? rightDown : down;
        const bool up = kind == Kind::release || kind == Kind::rightRelease;
        if (up && !held)
            return;
        if (up || kind == Kind::press || kind == Kind::rightPress)
            held = !up;
        const auto scale = [](int value, int limit, unsigned target) {
            if (value >= limit - 1 && value > 0)
                return target - 1;
            return uint32_t(uint64_t(std::max(value, 0)) * target / limit);
        };
        put({kind, scale(x, width, wire::Display::logicalWidth),
             scale(y, height, wire::Display::logicalHeight)});
    }
    void key(uint32_t scan, bool pressed) noexcept {
        const wire::Input e{pressed ? Kind::keyDown : Kind::keyUp, 0, 0, scan};
        if (e.valid())
            put(e);
    }
    // Relative motion must not compete with buttons for the single event
    // slot, or high polling rates would delay both keyboard and mouse input.
    void relative(int dx, int dy) noexcept { look.accumulate(dx, dy); }
    void clearLook() noexcept { look = {}; }
    wire::Input take() noexcept {
        wire::Input event{};
        if (count) {
            event = events[head];
            head = (head + 1) % events.size();
            --count;
        }
        if (event.kind != Kind::reset) {
            event.look = look;
            clearLook();
        }
        return event;
    }
};
} // namespace input
