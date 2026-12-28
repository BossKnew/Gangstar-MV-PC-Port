#pragma once
#include "ipc/wire.hpp"
#include <array>
#include <string>

namespace input {
// SDL 1.3 as used by the supplied i386 build. There is no timestamp
// between type and window ID in this layout.
constexpr uint32_t symbol(uint32_t scan) {
    if (scan >= 4 && scan <= 29)
        return 'a' + scan - 4;
    if (scan >= 30 && scan <= 38)
        return '1' + scan - 30;
    switch (scan) {
    case 39:
        return '0';
    case 40:
        return 13;
    case 41:
        return 27;
    case 42:
        return 8;
    case 43:
        return 9;
    case 44:
        return 32;
    case 79:
    case 80:
    case 81:
    case 82:
    case 224:
    case 225:
    case 228:
    case 229:
        return 0x40000000u | scan;
    default:
        return 0;
    }
}
inline std::string keyName(uint32_t sym) {
    switch (sym) {
    case 13:
        return "Return";
    case 27:
        return "Escape";
    case 8:
        return "Backspace";
    case 9:
        return "Tab";
    case 32:
        return "Space";
    case symbol(79):
        return "Right";
    case symbol(80):
        return "Left";
    case symbol(81):
        return "Down";
    case symbol(82):
        return "Up";
    case symbol(224):
        return "Left Ctrl";
    case symbol(225):
        return "Left Shift";
    case symbol(228):
        return "Right Ctrl";
    case symbol(229):
        return "Right Shift";
    }
    if (sym >= 'a' && sym <= 'z')
        sym -= 'a' - 'A';
    return sym >= 33 && sym <= 126 ? std::string(1, static_cast<char>(sym)) : "";
}
inline std::array<uint32_t, 7> keyboard(uint32_t scan, bool down) {
    auto sym = symbol(scan);
    return {down ? 0x300u : 0x301u, 1u, down ? 1u : 0u, scan, sym, 0u, down && sym < 128u ? sym : 0u};
}
// The game binds actions to the left modifier. Track both physical keys
// so releasing one while the other is held does not interrupt the action.
struct KeyState {
    std::array<bool, 230> held{};
    uint32_t change(uint32_t scan, bool down) {
        held.at(scan) = down;
        if (scan < 224)
            return scan;
        return held.at(scan ^ 4u) ? 0u : scan & ~4u;
    }
};
} // namespace input
