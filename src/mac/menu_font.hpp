#pragma once
#include <algorithm>
#include <cstdint>
#include <span>
#include <vector>

namespace mac {
inline constexpr unsigned latinFont = 2283, chineseFont = 1020;

// The 1.0.0 Chinese face also supplies Latin letters and digits to native
// widgets. Supply Gunplay outlines and advances before the game measures
// the text. This also covers pending resolutions, key bindings and pagers.
// Keep the DAT header and every glyph index and file offset intact.
inline std::vector<uint8_t> withLatinGlyphs(std::span<const uint8_t> zh, std::span<const uint8_t> latin) {
    auto u16 = [](std::span<const uint8_t> b, size_t p) { return (uint32_t(b[p]) << 8) | b[p + 1]; };
    auto u32 = [&](std::span<const uint8_t> b, size_t p) { return (u16(b, p) << 16) | u16(b, p + 2); };
    // Only the two original subsets have these head.checkSumAdjustment
    // values, cmap ranges, loca formats and horizontal metrics.
    constexpr size_t zhHead = 332, latinHead = 220;
    if (zh.size() != 931500 || latin.size() != 38004 || u32(zh, zhHead + 8) != 0x61ad7b97 ||
        u32(latin, latinHead + 8) != 0xcbc169e1 || u32(zh, 0) != 0x01030304 || u32(latin, 0) != 0x01030304)
        return {};

    // Both Unicode cmaps use format 4 with direct deltas. Walk the sorted
    // ranges once. Only match letters, digits and punctuation shared by
    // the two subsets. Gunplay also contains a few CJK language names.
    auto lookup = [&](std::span<const uint8_t> font, size_t cmap, size_t segments) {
        return [&, font, cmap, segments, i = size_t{}](unsigned code) mutable -> unsigned {
            const auto ends = cmap + 14, starts = ends + segments * 2 + 2, deltas = starts + segments * 2;
            while (i < segments && code > u16(font, ends + i * 2))
                ++i;
            if (i == segments || code < u16(font, starts + i * 2) || u16(font, deltas + (segments + i) * 2))
                return 0;
            return (code + u16(font, deltas + i * 2)) & 0xffff;
        };
    };
    auto source = lookup(latin, 1368, 37), target = lookup(zh, 4696, 1356);
    std::vector<uint8_t> result(zh.begin(), zh.end());
    constexpr size_t zhLoca = 16204, zhGlyf = 23584, zhMetrics = 552;
    constexpr size_t latinLoca = 2204, latinGlyf = 2664, latinMetrics = 440;
    for (unsigned ch = '!'; ch < 0x3000; ++ch) {
        const unsigned src = source(ch), dst = target(ch);
        if (!src || !dst)
            continue;
        // Only copy simple outlines with explicit horizontal metrics.
        if (src >= 220 || dst >= 214)
            return {};
        const auto start = 2 * u16(latin, latinLoca + src * 2);
        const auto end = 2 * u16(latin, latinLoca + (src + 1) * 2);
        const auto first = u32(zh, zhLoca + dst * 4), last = u32(zh, zhLoca + (dst + 1) * 4);
        if (start + 10 > end || end > 20300 || first >= last || last > 880848 || end - start > last - first ||
            u16(latin, latinGlyf + start) == 0xffff)
            return {};
        auto out = result.data() + zhGlyf + first;
        std::copy_n(latin.data() + latinGlyf + start, end - start, out);
        std::fill(out + (end - start), result.data() + zhGlyf + last, uint8_t{});
        std::copy_n(latin.data() + latinMetrics + src * 4, 4, result.data() + zhMetrics + dst * 4);
    }

    // Each changed table contributes twice to the TrueType checksum, once
    // in its own data and once in the directory. head is summed with zero
    // adjustment. The pack's four-byte prefix is restored by the game.
    auto write = [&](size_t p, uint32_t n) {
        for (unsigned i = 0; i < 4; ++i)
            result[p + i] = uint8_t(n >> (24 - i * 8));
    };
    auto adjustment = u32(zh, zhHead + 8);
    for (size_t record : {156u, 204u}) { // glyf, hmtx
        const auto offset = u32(zh, record + 8), size = u32(zh, record + 12);
        if (offset >= zh.size() || size > zh.size() - offset || size % 4)
            return {};
        uint32_t sum = 0;
        for (unsigned i = 0; i < size; i += 4)
            sum += u32(result, offset + i);
        adjustment -= 2 * (sum - u32(zh, record + 4));
        write(record + 4, sum);
    }
    write(zhHead + 8, adjustment);
    return result;
}
} // namespace mac
