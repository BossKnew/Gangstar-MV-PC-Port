#include "input/joystick.hpp"

namespace {
std::array<std::optional<XINPUT_GAMEPAD>, XUSER_MAX_COUNT> slots;
std::array<unsigned, XUSER_MAX_COUNT> polls{};
} // namespace

// This test links a deterministic XInput provider instead of xinput.lib.
extern "C" DWORD WINAPI XInputGetState(DWORD slot, XINPUT_STATE* sample) WIN_NOEXCEPT {
    ++polls.at(slot);
    if (!slots[slot])
        return ERROR_DEVICE_NOT_CONNECTED;
    sample->Gamepad = *slots[slot];
    return ERROR_SUCCESS;
}

int main() {
    uint32_t next = 0x200002d0;
    auto allocate = [&] {
        const auto address = next;
        next += 16;
        return address;
    };
    input::Joysticks empty;
    if (empty.size() || empty.open(0, allocate) || empty.opened(0))
        return 1;

    // An XInput pad in a nonzero slot was enough to stop startup at NumAxes.
    slots[1].emplace();
    slots[3].emplace();
    input::Joysticks pads;
    if (pads.size() != 2 || pads.opened(0) || pads.open(2, allocate) || pads.open(UINT32_MAX, allocate))
        return 2;
    const auto first = pads.open(0, allocate);
    if (first != 0x200002d0 || !pads.opened(0) || pads.open(0, allocate) != first ||
        pads.read("_SDL_JoystickNumAxes", first) != 4u ||
        pads.read("_SDL_JoystickNumButtons", first) != 12u || pads.read("_SDL_JoystickNumHats", first) != 1u)
        return 3;

    polls = {};
    auto& pad = *slots[1];
    pad.sThumbLX = -20000;
    pad.sThumbLY = INT16_MIN;
    pad.sThumbRX = XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE;
    pad.sThumbRY = 15000;
    pad.wButtons = XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_DPAD_UP | XINPUT_GAMEPAD_DPAD_RIGHT;
    pad.bLeftTrigger = XINPUT_GAMEPAD_TRIGGER_THRESHOLD;
    pad.bRightTrigger = XINPUT_GAMEPAD_TRIGGER_THRESHOLD + 1;
    pads.update();
    if (pads.read("_SDL_JoystickGetAxis", first, 0) != uint32_t(-20000) ||
        pads.read("_SDL_JoystickGetAxis", first, 1) != uint32_t(INT16_MAX) ||
        pads.read("_SDL_JoystickGetAxis", first, 2) != 0u ||
        pads.read("_SDL_JoystickGetAxis", first, 3) != uint32_t(-15000))
        return 4;
    if (pads.read("_SDL_JoystickGetButton", first, 1) != 1u ||
        pads.read("_SDL_JoystickGetButton", first, 6) != 0u ||
        pads.read("_SDL_JoystickGetButton", first, 7) != 1u ||
        pads.read("_SDL_JoystickGetHat", first) != 3u || polls != std::array<unsigned, 4>{0, 1, 0, 0})
        return 5;
    if (pads.read("_SDL_JoystickGetAxis", first, UINT32_MAX) != 0u ||
        pads.read("_SDL_JoystickGetButton", first, 12) != 0u ||
        pads.read("_SDL_JoystickGetHat", first, 1) != 0u || pads.read("_SDL_JoystickNumAxes", 0) != 0u ||
        pads.read("_SDL_JoystickGetAxis", 123, 0) != 0u || pads.read("_SDL_JoystickUnknown", first))
        return 6;

    const auto second = pads.open(1, allocate);
    slots[1].reset();
    slots[3]->wButtons = XINPUT_GAMEPAD_DPAD_DOWN | XINPUT_GAMEPAD_DPAD_LEFT;
    pads.update();
    if (!second || second == first || pads.read("_SDL_JoystickGetHat", second) != 12u ||
        pads.read("_SDL_JoystickGetAxis", first, 0) != 0u || pads.read("_SDL_JoystickGetHat", first) != 0u ||
        pads.read("_SDL_JoystickGetButton", first, 1) != 0u)
        return 7;
    slots[1].emplace().sThumbLX = 18000;
    pads.update();
    if (pads.read("_SDL_JoystickGetAxis", first) != 18000u || pads.close(first) || !pads.opened(0) ||
        !pads.close(first) || pads.opened(0) || pads.close(first) || pads.close(0) ||
        pads.read("_SDL_JoystickNumAxes", first) != 0u)
        return 8;
    uint32_t released = 0;
    pads.releaseAll([&](uint32_t address) { released = address; });
    if (released != second || pads.size() || pads.read("_SDL_JoystickGetHat", second) != 0u)
        return 9;
    return 0;
}
