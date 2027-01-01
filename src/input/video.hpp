#pragma once
#include "ipc/wire.hpp"

namespace input {
// These are render resolutions. Windows scales the window or borderless
// output to the monitor, so the list is independent of driver refresh modes.
inline constexpr std::array resolutions{wire::Display{1280, 720}, wire::Display{1920, 1080},
                                        wire::Display{2560, 1440}, wire::Display{3840, 2160}};
constexpr wire::Display defaultDisplay(uint32_t monitorHeight) {
    return monitorHeight >= 1440 ? resolutions[2] : resolutions[0];
}
constexpr bool selectable(wire::Display display) {
    return std::ranges::any_of(
        resolutions, [display](wire::Display mode) { return mode.w == display.w && mode.h == display.h; });
}

// Keep the renderer's neutral settings and the defaults for missing fields
// in older graphics.bin formats separate from a new player's preset.
inline constexpr wire::Graphics defaultGraphics{.aa = wire::AntiAliasing::msaa,
                                                .anisotropy = 16,
                                                .vsync = 1,
                                                .sr = wire::Off,
                                                .quality = 1,
                                                .fg = wire::Off,
                                                .fpsLimit = 60,
                                                .enhancements = {.reflections = 1,
                                                                 .dynamicShadows = 1,
                                                                 .bloom = 1,
                                                                 .npcDensity = 2,
                                                                 .drawDistance = 2,
                                                                 .fog = 1,
                                                                 .ssao = 1,
                                                                 .dayNightLighting = 1}};
} // namespace input
