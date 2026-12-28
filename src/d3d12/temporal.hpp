#pragma once
#include "ipc/wire.hpp"
#include <cstring>
#include <map>
#include <vector>

namespace gpu {
using ClipXYW = std::array<float, 3>;
using Reprojection = std::array<std::array<float, 4>, 3>;

// Project (NDC.x, NDC.y, 1, reverseZ) into previous homogeneous XYW.
// Use a real inverse in double precision. Even a tiny non-orthogonality of
// the original float view becomes visible at the game's large world offsets.
inline Reprojection reproject(const wire::SceneCamera& now, const wire::SceneCamera& old) {
    Reprojection result{};
    if (!now.available() || !old.available())
        return result;
    const auto& a = now.view;
    const auto& b = old.view;
    double inv[3][3]{};
    for (int i = 0; i < 3; ++i) {
        int p = (i + 1) % 3, q = (i + 2) % 3;
        for (int j = 0; j < 3; ++j) {
            int u = (j + 1) % 3, v = (j + 2) % 3;
            inv[i][j] = double(a[4 * p + u]) * a[4 * q + v] - double(a[4 * p + v]) * a[4 * q + u];
        }
    }
    const double det = a[0] * inv[0][0] + a[4] * inv[1][0] + a[8] * inv[2][0];
    if (std::abs(det) < .99)
        return {};
    for (int i = 0; i < 3; ++i) {
        double t = b[12 + i];
        const double scale = i == 2 ? 1. : old.projection[5 * i];
        for (int j = 0; j < 3; ++j) {
            double r = 0;
            for (int k = 0; k < 3; ++k)
                r += b[4 * k + i] * inv[k][j];
            r /= det;
            t -= r * a[12 + j];
            result[i][j] = float(scale * r / (j == 2 ? 1. : now.projection[5 * j]));
        }
        result[i][3] = float(scale * t);
    }
    return result;
}

inline bool cameraCut(const wire::SceneCamera& now, const wire::SceneCamera& old) {
    if (!now.available() || !old.available() || std::abs(now.verticalFov() - old.verticalFov()) > .15f)
        return true;
    const auto a = now.eye(), b = old.eye();
    float distance = 0;
    for (int i = 0; i < 3; ++i) {
        distance += (a[i] - b[i]) * (a[i] - b[i]);
        float dot = 0;
        for (int j = i; j < 12; j += 4)
            dot += now.view[j] * old.view[j];
        if (dot < .8f)
            return true;
    }
    return distance > 1000.f * 1000.f;
}

// The guest already skins its vertices on the CPU. Retain the exact clip
// coordinates of each draw, including rigid transforms and deformation.
// Only one completed frame is eligible, independent of draw order.
class MeshHistory {
    using Key = std::array<uint32_t, 9>;
    struct Mesh {
        size_t offset;
        bool unique;
        // Only used while the current command list is being recorded.
        void* matchedUpload = nullptr;
    };
    struct Frame {
        std::map<Key, Mesh> draws;
        std::vector<ClipXYW> vertices;
        size_t used = 0;
        void clear() {
            draws.clear();
            used = 0;
        }
    } previous, pending;

  public:
    unsigned matched{}, tracked{};
    void discard() {
        pending.clear();
        matched = tracked = 0;
    }
    void commit(bool valid) {
        std::swap(pending, previous);
        if (!valid)
            previous.clear();
        discard();
    }
    void append(const wire::UiBatch& b, void* output) {
        const size_t bytes = sizeof(ClipXYW) * b.vertexCount;
        // A zero W requests camera-only reprojection in the resolve pass.
        if (!b.instance || !b.depthFunc || !b.depthWrite) {
            std::memset(output, 0, bytes);
            return;
        }
        ++tracked;
        uint32_t topology = 0;
        for (unsigned i = 0; i < b.indexCount; ++i)
            topology = topology * 16777619u ^ b.indices[i];
        const Key key{b.instance, b.vertexStream, b.indexStream, b.firstVertex, b.texture,
                      b.mode,     b.vertexCount,  b.indexCount,  topology};
        auto [entry, inserted] = pending.draws.try_emplace(key, pending.used, true);
        if (inserted) {
            // Overwrite a contiguous range. Keep both frames' high-water
            // marks so there is no per-vertex growth check or zero fill.
            pending.used += b.vertexCount;
            if (pending.vertices.size() < pending.used)
                pending.vertices.resize(pending.used);
            auto* dest = pending.vertices.data() + entry->second.offset;
            for (unsigned i = 0; i < b.vertexCount; ++i) {
                const auto& v = b.vertices[i];
                dest[i] = {v.x, v.y, v.w};
            }
            if (auto it = previous.draws.find(key); it != previous.draws.end() && it->second.unique) {
                ++matched;
                entry->second.matchedUpload = output;
                std::memcpy(output, previous.vertices.data() + it->second.offset, bytes);
                return;
            }
        } else {
            // Ambiguous within this frame. Revoke the first draw's match as
            // well, while both upload slots are still owned by the recorder.
            auto& first = entry->second;
            if (first.matchedUpload) {
                std::memset(first.matchedUpload, 0, bytes);
                first.matchedUpload = nullptr;
                --matched;
            }
            first.unique = false;
        }
        std::memset(output, 0, bytes);
    }
};
} // namespace gpu
