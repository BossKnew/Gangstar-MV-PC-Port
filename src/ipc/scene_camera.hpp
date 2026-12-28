#pragma once
#include <array>
#include <cmath>
#include <cstdint>

namespace wire {
inline constexpr uint32_t maxFrameDraws = 2048;
using Matrix4 = std::array<float, 16>;

// Column-major matrices, column vectors. The original camera looks along +Z.
// Only the guest's depth mapping changes between the near and skyline passes.
struct SceneCamera {
    Matrix4 view{}, projection{}; // world -> eye, eye -> original GL clip (near pass)
    uint32_t sceneDraws{}, viewDraws{};
    uint32_t timeMs = 12 * 3600000; // In-game time since midnight.

    // Unit vector from the game's sky rig. W selects the sun (+1) or
    // moon (-1). Leave all four components zero when the rig is absent.
    std::array<float, 4> celestial{};

    bool available() const { return viewDraws != 0; }

    static bool perspective(const Matrix4& p) {
        return p[0] > 0 && p[0] < 1000 && p[5] > 0 && p[5] < 1000 && p[10] >= 1 && std::isfinite(p[10]) &&
               p[14] < 0 && std::isfinite(p[14]) && p[11] == 1 && p[15] == 0 && p[1] == 0 && p[2] == 0 &&
               p[3] == 0 && p[4] == 0 && p[6] == 0 && p[7] == 0 && p[8] == 0 && p[9] == 0 && p[12] == 0 &&
               p[13] == 0;
    }
    static bool rigid(const Matrix4& v) {
        for (float f : v)
            if (!std::isfinite(f) || std::abs(f) > 16777216.f)
                return false;
        if (v[3] != 0 || v[7] != 0 || v[11] != 0 || v[15] != 1)
            return false;
        for (unsigned a = 0; a < 3; ++a)
            for (unsigned b = a; b < 3; ++b) {
                const float dot = v[a] * v[b] + v[a + 4] * v[b + 4] + v[a + 8] * v[b + 8];
                if (std::abs(dot - (a == b ? 1.f : 0.f)) > 0.002f)
                    return false;
            }
        return true;
    }
    bool valid() const {
        if (sceneDraws > maxFrameDraws || viewDraws > sceneDraws || timeMs >= 86400000)
            return false;
        if (celestial != std::array<float, 4>{}) {
            const auto [x, y, z, kind] = celestial;
            if (!available() || !(z > 0) || std::abs(kind) != 1 ||
                !(std::abs(x * x + y * y + z * z - 1) < .001f))
                return false;
        }
        if (!available())
            return view == Matrix4{} && projection == Matrix4{};
        return rigid(view) && perspective(projection);
    }

    // Match the independent R32_FLOAT attachment. D3D reverse Z, near = 1
    // game unit, infinite far. Raw GL depth and viewport splits do not enter it.
    Matrix4 unifiedProjection() const {
        if (!available())
            return {};
        Matrix4 p = projection;
        p[10] = 0;
        p[14] = 1;
        return p;
    }
    std::array<float, 3> eye() const {
        // Invert the rigid world->view transform: eye = -transpose(R) * t.
        std::array<float, 3> xyz{};
        for (unsigned i = 0; i < 3; ++i)
            xyz[i] = -(view[i * 4] * view[12] + view[i * 4 + 1] * view[13] + view[i * 4 + 2] * view[14]);
        return xyz;
    }
    float verticalFov() const { return available() ? 2.f * std::atan(1.f / projection[5]) : 0.f; }
};
} // namespace wire
