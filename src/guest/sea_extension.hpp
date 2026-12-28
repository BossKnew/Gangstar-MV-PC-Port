#pragma once
#include "ipc/wire.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <span>

namespace guest {
// Extend only the world-space, tiled sea found at the edge of Mac 1.0.0.
// The four outside strips share edges but never cover the playable map.
// Bounds based on the PC port's sea_beyond. In D3D12 the homogeneous
// clipper and perspective interpolation can render each strip as a quad.
struct SeaExtension {
    static constexpr float west = -120719, east = 119609, south = -110358, north = 146129;
    using Point = std::array<float, 4>;

    template <class Transform>
    static bool build(wire::UiBatch& batch, std::span<const Point> points, const wire::Matrix4& view,
                      const wire::Matrix4& proj, bool reversed, Transform transform) {
        if (points.size() < 3 || points.size() != batch.vertexCount || batch.layer != wire::Layer::scene ||
            batch.depthWrite || !batch.depthFunc || batch.blend || !(batch.writeMask & 7))
            return false;
        size_t edge = points.size();
        for (size_t i = 0; i < points.size(); ++i) {
            const auto& v = points[i];
            if (!(std::abs(v[2]) <= 1))
                return false;
            if (std::abs(v[0] - west) < 2 || std::abs(v[0] - east) < 2 || std::abs(v[1] - south) < 2 ||
                std::abs(v[1] - north) < 2)
                edge = i;
        }
        if (edge == points.size())
            return false;

        // Pick a well-conditioned triangle and recover the current texture
        // transform (including animated offsets) from the actual draw.
        auto dx = [&](size_t i) { return double(points[i][0]) - points[edge][0]; };
        auto dy = [&](size_t i) { return double(points[i][1]) - points[edge][1]; };
        size_t b = edge, c = edge;
        auto squared = [&](size_t i) { return dx(i) * dx(i) + dy(i) * dy(i); };
        for (size_t i = 0; i < points.size(); ++i)
            if (squared(i) > squared(b))
                b = i;
        auto area = [&](size_t i) { return dx(b) * dy(i) - dy(b) * dx(i); };
        for (size_t i = 0; i < points.size(); ++i)
            if (std::abs(area(i)) > std::abs(area(c)))
                c = i;
        const auto det = area(c);
        if (!(std::abs(det) >= 1.e6))
            return false;
        const auto anchor = batch.vertices[edge];
        const auto second = batch.vertices[b], third = batch.vertices[c];
        auto sample = [&](float x, float y) {
            const double u = double(x) - points[edge][0], v = double(y) - points[edge][1];
            const double i = (u * dy(c) - v * dx(c)) / det, j = (v * dx(b) - u * dy(b)) / det;
            return std::array{float(anchor.u + i * (second.u - anchor.u) + j * (third.u - anchor.u)),
                              float(anchor.v + i * (second.v - anchor.v) + j * (third.v - anchor.v))};
        };
        for (size_t i = 0; i < points.size(); ++i) {
            const auto uv = sample(points[i][0], points[i][1]);
            if (std::abs(uv[0] - batch.vertices[i].u) > .01f || std::abs(uv[1] - batch.vertices[i].v) > .01f)
                return false;
        }
        const float radius = 1.5f * std::abs(proj[14] / (std::abs(proj[10]) - 1));
        if (!(radius > 0 && radius <= 2.e6f))
            return false;
        auto camera = [&](int axis) {
            return -(view[axis] * view[12] + view[axis + 1] * view[13] + view[axis + 2] * view[14]);
        };
        const float l = camera(0) - radius, r = camera(0) + radius;
        const float d = camera(4) - radius, t = camera(4) + radius;
        batch.vertexCount = batch.indexCount = batch.dataBytes = batch.cull = 0;
        batch.mode = 4;
        auto vertex = [&](float x, float y) {
            const auto p = transform(&proj, transform(&view, Point{x, y, points[edge][2], 1}));
            const auto uv = sample(x, y);
            batch.vertices[batch.vertexCount++] = {
                p[0], p[1], .5f * (reversed ? p[3] - p[2] : p[3] + p[2]), p[3], uv[0], uv[1], anchor.color};
        };
        auto quad = [&](float x0, float x1, float y0, float y1) {
            if (x0 >= x1 || y0 >= y1)
                return;
            const auto base = batch.vertexCount;
            vertex(x0, y0);
            vertex(x1, y0);
            vertex(x1, y1);
            vertex(x0, y1);
            for (unsigned i : {0u, 1u, 2u, 0u, 2u, 3u})
                batch.indices[batch.indexCount++] = uint16_t(base + i);
        };
        quad(l, std::min(west, r), d, t);
        quad(std::max(east, l), r, d, t);
        quad(std::max(l, west), std::min(r, east), d, std::min(south, t));
        quad(std::max(l, west), std::min(r, east), std::max(north, d), t);
        return batch.indexCount != 0;
    }
};
} // namespace guest
