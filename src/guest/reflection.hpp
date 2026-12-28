#pragma once
#include "ipc/wire.hpp"
#include <DirectXPackedVector.h>

namespace guest {
// The original world uses centimetres, Z up. Reject small flat props and
// translucent effects even when their blend and depth state matches the sea.
struct SeaBounds {
    float left = 1e30f, right = -1e30f, bottom = 1e30f, top = -1e30f;
    bool include(const std::array<float, 3>& p) {
        if (!std::isfinite(p[0]) || !std::isfinite(p[1]) || !(std::abs(p[2]) <= 50.f))
            return false;
        left = std::min(left, p[0]);
        right = std::max(right, p[0]);
        bottom = std::min(bottom, p[1]);
        top = std::max(top, p[1]);
        return true;
    }
    bool large() const { return right - left >= 5000.f || top - bottom >= 5000.f; }
};

// Cofactor matrix of the model-view linear part. The determinant magnitude
// cancels when normalizing, including on meshes with nonuniform scale.
struct NormalTransform {
    float c[3][3]{};
    float sign = 0;
    explicit NormalTransform(const wire::Matrix4& m) {
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) {
                const int a = (i + 1) % 3, b = (i + 2) % 3;
                const int u = 4 * ((j + 1) % 3), v = 4 * ((j + 2) % 3);
                c[i][j] = m[u + a] * m[v + b] - m[v + a] * m[u + b];
            }
        const float det = m[0] * c[0][0] + m[1] * c[1][0] + m[2] * c[2][0];
        if (std::isfinite(det) && std::abs(det) > 1.e-15f)
            sign = std::copysign(1.f, det);
    }
    bool encode(const std::array<float, 4>& n, const std::array<float, 4>& uv, wire::GlossVertex& out) const {
        if (!sign || !(std::abs(uv[3]) > 1.e-6f) || !std::isfinite(uv[3]))
            return false;
        const float u = uv[0] / uv[3], v = uv[1] / uv[3];
        if (!(std::abs(u) <= 65504.f && std::abs(v) <= 65504.f))
            return false;
        float eye[3]{}, length2 = 0;
        for (int i = 0; i < 3; ++i) {
            eye[i] = c[i][0] * n[0] + c[i][1] * n[1] + c[i][2] * n[2];
            length2 += eye[i] * eye[i];
        }
        if (!std::isfinite(length2) || length2 < 1.e-20f)
            return false;
        const float scale = sign / std::sqrt(length2);
        auto pack = [&](float x) { return uint32_t(std::clamp(x * scale, -1.f, 1.f) * 511.5f + 512.f); };
        out.normal = pack(eye[0]) | (pack(eye[1]) << 10) | (pack(eye[2]) << 20);
        out.u = DirectX::PackedVector::XMConvertFloatToHalf(u);
        out.v = DirectX::PackedVector::XMConvertFloatToHalf(v);
        return true;
    }
};
} // namespace guest
