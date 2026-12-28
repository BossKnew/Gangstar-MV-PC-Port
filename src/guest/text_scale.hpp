#pragma once
#include "ipc/wire.hpp"

namespace guest {
// The game allocates glyphs in 16-pixel tiles. Quantize upwards so their
// corners stay on texel boundaries even at fractional display scales.
struct TextScale {
    static constexpr unsigned tile = 16, maximum = 3;
    unsigned pixels = tile;
    static TextScale forDisplay(wire::Display display) {
        auto scaled = [](unsigned n, unsigned base) { return (n * tile + base - 1) / base; };
        return {std::clamp(std::max(scaled(display.w, wire::Display::logicalWidth),
                                    scaled(display.h, wire::Display::logicalHeight)),
                           tile, tile * maximum)};
    }
    float factor() const { return float(pixels) / tile; }
    unsigned extent(unsigned n) const { return (n * pixels + tile - 1) / tile; }
    bool operator==(const TextScale&) const = default;
};
} // namespace guest
