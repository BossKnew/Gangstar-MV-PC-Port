#include "mac/dat.hpp"
#include "mac/menu_font.hpp"
#include <cstdio>

int wmain(int argc, wchar_t** argv) {
    if (argc != 2)
        return 1;
    win::Handle file(CreateFileW(argv[1], GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr));
    mac::DatReader pack(file.checked("Open game bundle"));
    const auto zh = pack.read(mac::chineseFont).value(), latin = pack.read(mac::latinFont).value();
    const auto merged = mac::withLatinGlyphs(zh.bytes, latin.bytes);
    if (merged.empty() || merged.size() != zh.bytes.size()) {
        std::fputs("Could not load the original 1.0.0 menu fonts\n", stderr);
        return 2;
    }
    if (!mac::withLatinGlyphs(zh.bytes.first(32), latin.bytes).empty() ||
        !mac::withLatinGlyphs(zh.bytes, zh.bytes).empty())
        return 3;

    // Check the actual outlines and horizontal advances independently of
    // the cmap walk. ASCII glyphs start at IDs 2 and 7 in these subsets.
    auto u32 = [](std::span<const uint8_t> data, size_t offset) {
        uint32_t n = 0;
        for (unsigned i = 0; i < 4; ++i)
            n = n * 256 + data[offset + i];
        return n;
    };
    auto matches = [&](unsigned src, unsigned dst) {
        const auto loc = u32(latin.bytes, 2204 + src * 2);
        const auto start = 2664 + 2 * (loc >> 16), end = 2664 + 2 * (loc & 0xffff);
        const auto dest = 23584 + u32(zh.bytes, 16204 + dst * 4);
        return std::equal(latin.bytes.begin() + start, latin.bytes.begin() + end, merged.begin() + dest) &&
               u32(latin.bytes, 440 + src * 4) == u32(merged, 552 + dst * 4);
    };
    for (unsigned id = 2; id <= 94; ++id)
        if (!matches(id, id + 5))
            return 4;
    if (!matches(144, 156) || !matches(162, 174)) // × and é
        return 5;
    // The first CJK punctuation and all later glyphs must stay untouched.
    const auto cjk = 23584 + u32(zh.bytes, 16204 + 213 * 4);
    if (!std::equal(merged.begin() + cjk, merged.end(), zh.bytes.begin() + cjk))
        return 6;
    uint32_t checksum = 0x00010000; // Unpacked TrueType header.
    for (size_t i = 4; i < merged.size(); i += 4)
        checksum += u32(merged, i);
    return checksum == 0xb1b0afba ? 0 : 7;
}
