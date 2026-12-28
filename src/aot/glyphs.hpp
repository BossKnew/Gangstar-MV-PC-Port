#pragma once
#include "aot/backend.hpp"
#include "guest/text_scale.hpp"
#include <vector>

namespace guest {
// A mirror of the 1.0.0 R8 glyph cache. The logical atlas and its UVs remain
// owned by the game. Keep the high density masks so a live resize doesn't
// need to flush game-owned text objects or recover their font pointers.
class GlyphCache {
    static constexpr unsigned side = 1024, scratch = 0x19000000;
    static_assert(side * side * TextScale::maximum * TextScale::maximum <= wire::textureCapacity);
    struct Mask {
        unsigned x{}, y{}, w{}, h{}, inkW{}, inkH{}, highW{}, highH{};
        std::vector<uint8_t> coverage;
    };
    std::vector<Mask> masks;
    std::vector<uint8_t> atlas;
    TextScale scale{};
    unsigned page = 0, frame = 0;
    bool high = false;
    Mask pending;

    // Fit the new coverage to exactly the original ink rectangle, including
    // outlines and shadows. Integrate source texels over each output pixel
    // to avoid losing thin strokes, especially at 1.5x. Never rescale a
    // previously filtered mask. This runs only for new glyphs and resizes.
    void paint(const Mask& m) {
        const unsigned stride = scale.extent(side);
        auto* dst = atlas.data() + scale.extent(m.y) * stride + scale.extent(m.x);
        for (unsigned y = 0; y < scale.extent(m.h); ++y)
            std::memset(dst + y * stride, 0, scale.extent(m.w));
        if (m.coverage.empty() || !m.inkW || !m.inkH)
            return;
        if (scale.factor() * m.inkW == m.highW && scale.factor() * m.inkH == m.highH) {
            for (unsigned y = 0; y < m.highH; ++y)
                std::memcpy(dst + y * stride, m.coverage.data() + y * m.highW, m.highW);
            return;
        }
        const float dx = m.highW / (scale.factor() * m.inkW);
        const float dy = m.highH / (scale.factor() * m.inkH);
        for (unsigned y = 0; y < scale.extent(m.inkH); ++y) {
            const float top = y * dy, bottom = std::min((y + 1) * dy, float(m.highH));
            for (unsigned x = 0; x < scale.extent(m.inkW); ++x) {
                const float left = x * dx, right = std::min((x + 1) * dx, float(m.highW));
                float sum = 0;
                for (unsigned j = unsigned(top); j < bottom; ++j) {
                    const float row = std::min(bottom, float(j + 1)) - std::max(top, float(j));
                    for (unsigned i = unsigned(left); i < right; ++i) {
                        const float col = std::min(right, float(i + 1)) - std::max(left, float(i));
                        sum += m.coverage[j * m.highW + i] * row * col;
                    }
                }
                dst[x] = uint8_t(std::clamp(sum / (dx * dy) + .5f, 0.f, 255.f));
            }
            dst += stride;
        }
    }
    static unsigned word(const Backend& cpu, unsigned addr) {
        unsigned n;
        cpu.read(addr, &n, sizeof n);
        return n;
    }
    static void set(Backend& cpu, unsigned addr, unsigned value) { cpu.write(addr, &value, 4); }
    void commit(const Backend& cpu, unsigned fp) {
        const auto base = word(cpu, fp - 0x1bc), dest = word(cpu, fp - 0x1ac);
        if (word(cpu, fp - 0x1a8) != side || dest - base >= side * side)
            return;
        auto& m = pending;
        m.x = (dest - base) % side;
        m.y = (dest - base) / side;
        m.w = word(cpu, fp - 0x1c);
        m.h = word(cpu, fp - 0x20);
        if (!m.w || !m.h || ((m.x | m.y | m.w | m.h) % TextScale::tile) || m.w > side - m.x ||
            m.h > side - m.y || m.inkW > m.w || m.inkH > m.h)
            return;
        if (page != base) {
            masks.clear();
            atlas.clear();
            page = base;
        }
        // A larger allocation can replace several expired cells.
        std::erase_if(masks, [&](const Mask& old) {
            return old.x < m.x + m.w && m.x < old.x + old.w && old.y < m.y + m.h && m.y < old.y + old.h;
        });
        if (m.coverage.empty() && m.inkW && m.inkH) {
            // Retain the original for unsupported sizes or a failed high pass.
            m.highW = m.inkW;
            m.highH = m.inkH;
            m.coverage.resize(m.highW * m.highH);
            for (unsigned y = 0; y < m.highH; ++y)
                cpu.read(dest + y * side, m.coverage.data() + y * m.highW, m.highW);
        }
        if (!atlas.empty())
            paint(m);
        masks.push_back(std::move(m));
    }

  public:
    void initialize(Backend& cpu) { cpu.map(scratch, side * side, readable | writable); }
    bool owns(unsigned addr, unsigned w, unsigned h) const {
        return page && page == addr && w == side && h == side;
    }
    std::span<const uint8_t> pixels(TextScale next) {
        if (scale != next || atlas.empty()) {
            scale = next;
            atlas.assign(scale.extent(side) * scale.extent(side), 0);
            for (const auto& m : masks)
                paint(m);
        }
        return atlas;
    }

    // These three return PCs are verified in image.rs. On cache misses only,
    // first run the existing font/outline rasterizer into a private tile,
    // then run its original size, allocation and blit unmodified. Running
    // the logical pass last also restores the face's metrics and glyph slot.
    unsigned dispatch(Backend& cpu, bool mainThread) {
        const auto sp = cpu.reg(Reg::esp), fp = cpu.reg(Reg::ebp);
        switch (word(cpu, sp)) {
        case 0x285dcf: { // Set pixel size
            const auto size = word(cpu, sp + 12);
            if (!mainThread || frame || word(cpu, word(cpu, fp + 8) + 0x38) != 1)
                return 0x1f0630;
            frame = fp;
            pending = {};
            high = size && size <= 256 && word(cpu, fp - 0x1fc) == 0x3f800000;
            if (high) {
                const float factor = float(TextScale::maximum);
                cpu.write(fp - 0x1fc, &factor, 4);
                set(cpu, sp + 12, size * TextScale::maximum);
            }
            return 0x1f0630;
        }
        case 0x285eaa: { // Unrounded mask dimensions include a one-texel gutter.
            if (frame != fp)
                return 0x30ce30;
            const auto w = word(cpu, fp - 0x1c), h = word(cpu, fp - 0x20);
            if (!high) {
                pending.inkW = w - 1;
                pending.inkH = h - 1;
                return 0x30ce30;
            }
            cpu.set(Reg::esp, sp + 4);
            if (!w || !h || w > side || h > side)
                return 0x286d8b; // Release any temporary monochrome bitmap.
            pending.highW = w - 1;
            pending.highH = h - 1;
            // Skip all cache bookkeeping for this pass. The original
            // rasterizer clears the cell and then draws into this buffer.
            set(cpu, fp - 0x1b0, 1);
            set(cpu, fp - 0x1ac, scratch);
            set(cpu, fp - 0x1a8, side);
            constexpr unsigned pad = TextScale::tile - 1;
            set(cpu, fp - 0x1c, (w + pad) & ~pad);
            set(cpu, fp - 0x20, (h + pad) & ~pad);
            return 0x286869;
        }
        case 0x286bd0: { // Epilogue after releasing temporary bitmaps
            const bool ok = cpu.reg(Reg::eax) != 0;
            if (frame == fp) {
                if (high) {
                    if (ok && pending.highW && pending.highH) {
                        pending.coverage.resize(pending.highW * pending.highH);
                        for (unsigned y = 0; y < pending.highH; ++y)
                            cpu.read(scratch + y * side, pending.coverage.data() + y * pending.highW,
                                     pending.highW);
                    }
                    high = false;
                    set(cpu, fp - 0x1fc, 0x3f800000);
                    cpu.set(Reg::esp, sp + 4);
                    return 0x285da4;
                }
                if (ok)
                    commit(cpu, fp);
                frame = 0;
            }
            cpu.set(Reg::esp, sp + 4 + 0x23c);
            return 0x286bd0;
        }
        default:
            throw std::runtime_error("Unknown glyph rasterizer call");
        }
    }
};
} // namespace guest
