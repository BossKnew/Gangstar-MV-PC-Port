#pragma once
#include "ipc/wire.hpp"

namespace gl {
// City sectors use packed short UVs. Distant meshes and the tiled sea
// also use float UVs. All streams have been checked up to the largest index.
template <unsigned stride = 24, class UV = int16_t>
inline void cityVertices(std::span<wire::ClipVertex> out, const uint16_t* source,
                         const uint8_t* positions, const uint8_t* coords, const uint8_t* colors,
                         const wire::Matrix4& model, const wire::Matrix4& projection,
                         const wire::Matrix4& texture, bool reverseDepth) {
    const auto mx = _mm_loadu_ps(&model[0]), my = _mm_loadu_ps(&model[4]);
    const auto mz = _mm_loadu_ps(&model[8]), mt = _mm_loadu_ps(&model[12]);
    // SceneCamera::perspective guarantees (sx*x, sy*y, a*z + b*w, z).
    const auto scale = _mm_setr_ps(projection[0], projection[5], projection[10], 1.f);
    const auto offset = _mm_setr_ps(0, 0, projection[14], 0);
    const auto sign = _mm_setr_ps(0, 0, reverseDepth ? -0.f : 0.f, 0);
    for (auto& v : out) {
        const auto i = stride * *source++;
        float p[3];
        UV uv[2];
        std::memcpy(p, positions + i, sizeof p);
        std::memcpy(uv, coords + i, sizeof uv);
        // Retain model-space rounding and the original GL column order.
        auto eye = _mm_add_ps(_mm_mul_ps(mx, _mm_set1_ps(p[0])), _mm_mul_ps(my, _mm_set1_ps(p[1])));
        eye = _mm_add_ps(eye, _mm_mul_ps(mz, _mm_set1_ps(p[2])));
        eye = _mm_add_ps(eye, mt);
        const auto xyzz = _mm_shuffle_ps(eye, eye, _MM_SHUFFLE(2, 2, 1, 0));
        const auto w = _mm_shuffle_ps(eye, eye, _MM_SHUFFLE(3, 3, 3, 3));
        auto clip = _mm_add_ps(_mm_mul_ps(xyzz, scale), _mm_mul_ps(w, offset));
        clip = _mm_xor_ps(clip, sign);
        std::memcpy(&v, &clip, sizeof clip);
        v.z = (v.w + v.z) * .5f;
        v.u = (texture[0] * uv[0] + texture[4] * uv[1]) + texture[12];
        v.v = (texture[1] * uv[0] + texture[5] * uv[1]) + texture[13];
        std::memcpy(&v.color, colors + i, sizeof v.color);
    }
}
} // namespace gl
