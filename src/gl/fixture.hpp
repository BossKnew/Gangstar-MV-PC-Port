#pragma once
#include "ipc/wire.hpp"
#include <algorithm>

namespace fixture {
// Three indexed quads. A far quad must fail depth, the front one blends white.
inline void build(wire::Frame& f, uint32_t serial) {
    f.w = wire::width;
    f.h = wire::height;
    f.epoch = serial;
    f.resource = 1;
    f.texture[0] = 0xff0000ff;
    f.texture[1] = 0xff00ff00;
    f.texture[2] = 0xffff0000;
    f.texture[3] = 0xffffffff;
    if ((serial & 1) == 0)
        std::swap(f.texture[0], f.texture[2]);
    const uint16_t corners[] = {0, 1, 2, 0, 2, 3};
    for (int layer = 0; layer < 3; layer++) {
        const float r = layer == 2 ? 0.5f : 1.f;
        const float z = layer == 0 ? 0.5f : layer == 1 ? 0.75f : 0.25f;
        const uint32_t tint = layer == 0 ? 0xffffffff : layer == 1 ? 0xff000000 : 0x80ffffff;
        for (int k = 0; k < 4; k++) {
            const float x = k == 1 || k == 2 ? 1.f : 0.f, y = k >= 2 ? 1.f : 0.f;
            f.vertices[4 * layer + k] = {(2 * x - 1) * r,   (1 - 2 * y) * r,   z,
                                         layer ? 0.75f : x, layer ? 0.75f : y, tint};
        }
        for (int k = 0; k < 6; k++)
            f.indices[layer * 6 + k] = static_cast<uint16_t>(4 * layer + corners[k]);
    }
}

struct Mismatch {
    uint32_t x, y, expected, actual;
};
inline bool matches(const wire::Packet& p, Mismatch* difference = nullptr) {
    const auto w = wire::width, h = wire::height;
    for (uint32_t y = 0; y < h; y++)
        for (uint32_t x = 0; x < w; x++) {
            auto color = p.frame.texture[(y >= h / 2) * 2 + (x >= w / 2)];
            if (x >= w / 4 && x < 3 * w / 4 && y >= h / 4 && y < 3 * h / 4)
                color |= 0x00808080;
            if (p.rgba[y * w + x] != color) {
                if (difference)
                    *difference = {x, y, color, p.rgba[y * w + x]};
                return false;
            }
        }
    return true;
}
} // namespace fixture
