#pragma once
#include <windows.h>
#include <Xinput.h>
#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

namespace input {
// The Mac game reads two sticks, twelve buttons (including the triggers)
// and a single SDL hat. Keep all reads between updates on the same sample.
struct JoystickState {
    std::array<int32_t, 4> axes{};
    std::array<bool, 12> buttons{};
    uint32_t hat = 0;

    static JoystickState from(const XINPUT_GAMEPAD& pad) {
        auto axis = [](int value, int deadzone) {
            if (value >= -deadzone && value <= deadzone)
                return 0;
            // SDL positive Y points down. Negating SHRT_MIN in int gives 32768.
            return value > INT16_MAX ? INT16_MAX : value;
        };
        auto down = [&](WORD mask) { return (pad.wButtons & mask) != 0; };
        JoystickState state;
        state.axes = {axis(pad.sThumbLX, XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE),
                      axis(-pad.sThumbLY, XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE),
                      axis(pad.sThumbRX, XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE),
                      axis(-pad.sThumbRY, XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE)};
        state.buttons = {down(XINPUT_GAMEPAD_X),
                         down(XINPUT_GAMEPAD_A),
                         down(XINPUT_GAMEPAD_B),
                         down(XINPUT_GAMEPAD_Y),
                         down(XINPUT_GAMEPAD_LEFT_SHOULDER),
                         down(XINPUT_GAMEPAD_RIGHT_SHOULDER),
                         pad.bLeftTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD,
                         pad.bRightTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD,
                         down(XINPUT_GAMEPAD_BACK),
                         down(XINPUT_GAMEPAD_START),
                         down(XINPUT_GAMEPAD_LEFT_THUMB),
                         down(XINPUT_GAMEPAD_RIGHT_THUMB)};
        state.hat = (down(XINPUT_GAMEPAD_DPAD_UP) ? 1u : 0u) | (down(XINPUT_GAMEPAD_DPAD_RIGHT) ? 2u : 0u) |
                    (down(XINPUT_GAMEPAD_DPAD_DOWN) ? 4u : 0u) | (down(XINPUT_GAMEPAD_DPAD_LEFT) ? 8u : 0u);
        return state;
    }
};

class Joysticks {
    struct Device {
        DWORD slot = 0;
        uint32_t handle = 0, references = 0;
        JoystickState state;
    };
    std::array<Device, XUSER_MAX_COUNT> devices{};
    uint32_t count = 0;

    Device* find(uint32_t handle) {
        if (handle)
            for (auto& device : devices)
                if (device.handle == handle)
                    return &device;
        return nullptr;
    }

  public:
    // SDL device indices are contiguous even when XInput slots are not.
    Joysticks() {
        for (DWORD slot = 0; slot < XUSER_MAX_COUNT; ++slot) {
            XINPUT_STATE sample{};
            if (XInputGetState(slot, &sample) == ERROR_SUCCESS)
                devices[count++] = {slot, 0, 0, JoystickState::from(sample.Gamepad)};
        }
    }
    uint32_t size() const { return count; }
    bool opened(uint32_t index) const { return index < count && devices[index].handle; }
    uint32_t open(uint32_t index, auto allocate) {
        if (index >= count)
            return 0;
        auto& device = devices[index];
        if (!device.handle)
            device.handle = allocate();
        ++device.references;
        return device.handle;
    }
    // Only the last close releases the guest allocation.
    bool close(uint32_t handle) {
        auto* device = find(handle);
        if (!device || --device->references != 0)
            return false;
        device->handle = 0;
        device->state = {};
        return true;
    }
    void releaseAll(auto release) {
        for (auto& device : devices) {
            if (device.handle) {
                release(device.handle);
                device = {};
            }
        }
        count = 0;
    }
    void update() {
        for (auto& device : devices) {
            if (!device.handle)
                continue;
            XINPUT_STATE sample{};
            device.state = XInputGetState(device.slot, &sample) == ERROR_SUCCESS
                               ? JoystickState::from(sample.Gamepad)
                               : JoystickState{};
        }
    }
    // Unknown imports still need to reach the guest diagnostic. Known queries
    // on a closed handle or an out-of-range control return a neutral value.
    std::optional<uint32_t> read(std::string_view name, uint32_t handle, uint32_t index = 0) {
        const auto* device = find(handle);
        const auto* state = device ? &device->state : nullptr;
        if (name == "_SDL_JoystickNumAxes")
            return state ? static_cast<uint32_t>(state->axes.size()) : 0;
        if (name == "_SDL_JoystickNumButtons")
            return state ? static_cast<uint32_t>(state->buttons.size()) : 0;
        if (name == "_SDL_JoystickNumHats")
            return state ? 1 : 0;
        if (name == "_SDL_JoystickGetAxis")
            return state && index < state->axes.size() ? static_cast<uint32_t>(state->axes[index]) : 0;
        if (name == "_SDL_JoystickGetButton")
            return state && index < state->buttons.size() && state->buttons[index];
        if (name == "_SDL_JoystickGetHat")
            return state && index == 0 ? state->hat : 0;
        return std::nullopt;
    }
};
} // namespace input
