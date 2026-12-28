#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <span>
#include <vector>

namespace gl {
// A dense table for the 16-bit client indices. A slot left by an older
// batch is valid only if this batch has already put that index there.
class VertexRemap {
    std::vector<uint16_t> slots;

  public:
    struct Block {
        uint32_t indices, vertices, lastIndex;
        // Line and triangle strips need the last one or two indices again.
        uint32_t advance(uint32_t mode) const { return indices - (mode == 5 ? 2u : mode == 3 ? 1u : 0u); }
    };

  private:
    // Large street meshes repeatedly submit the same index stream. Cache
    // only its partition and remap, never positions or other vertex data.
    struct Tag {
        uint32_t address{}, mode{}, count{};
        uint64_t used{};
    };
    struct Entry {
        Block block;
        std::array<uint16_t, 1536> original, remapped;
        std::array<uint16_t, 512> source;
    };
    static constexpr unsigned setBits = 8, ways = 4;
    std::array<std::array<Tag, ways>, 1u << setBits> tags{};
    uint64_t serial = 0;
    std::vector<Entry> cache;

  public:
    VertexRemap() : slots(65536), cache(tags.size() * ways) {}
    Block indexed(uint32_t address, std::span<uint16_t> indices, std::span<uint16_t> source, uint32_t mode) {
        if (mode < 4 || indices.size() < 256 || indices.size() > 1536 || source.size() != 512)
            return compact(indices, source, mode);
        // Keep colliding city chunks resident during turns. Probe small tags
        // before touching the 7 KiB streams. Addresses are only hints: a
        // buffer can be rewritten or freed and reused between draws.
        const auto set = (address * 0x9e3779b9u) >> (32 - setBits);
        auto& group = tags[set];
        unsigned way = 0;
        for (unsigned i = 0; i < ways; ++i) {
            const auto& tag = group[i];
            if (tag.address == address && tag.mode == mode && tag.count == indices.size()) {
                way = i;
                break;
            }
            if (tag.used < group[way].used)
                way = i;
        }
        auto& tag = group[way];
        auto& entry = cache[set * ways + way];
        tag.used = ++serial;
        if (tag.address == address && tag.mode == mode && tag.count == indices.size() &&
            !std::memcmp(entry.original.data(), indices.data(), indices.size_bytes())) {
            std::copy_n(entry.remapped.data(), entry.block.indices, indices.data());
            std::copy_n(entry.source.data(), entry.block.vertices, source.data());
            return entry.block;
        }
        tag.address = address;
        tag.mode = mode;
        tag.count = static_cast<uint32_t>(indices.size());
        std::memcpy(entry.original.data(), indices.data(), indices.size_bytes());
        entry.block = compact(indices, source, mode);
        std::copy_n(indices.data(), entry.block.indices, entry.remapped.data());
        std::copy_n(source.data(), entry.block.vertices, entry.source.data());
        return entry.block;
    }

    Block compact(std::span<uint16_t> indices, std::span<uint16_t> source, uint32_t mode) {
        uint32_t used = 0;
        auto finish = [&](uint32_t n) -> Block {
            // Exclude a discarded partial triangle from the span check too.
            return {n, used, used ? *std::max_element(source.begin(), source.begin() + used) : 0u};
        };
        for (auto& index : indices) {
            auto& slot = slots[index];
            if (slot >= used || source[slot] != index) {
                if (used == source.size()) {
                    // End at a complete primitive. Split triangle strips on
                    // even boundaries to preserve their alternating winding.
                    const auto n = static_cast<uint32_t>(&index - indices.data());
                    const auto align = mode == 4 ? 3u : mode == 3 ? 1u : 2u;
                    const auto count = n - n % align;
                    if (count < (mode < 4 ? 2u : 3u))
                        return {};
                    if (count != n)
                        used = 1u + *std::max_element(indices.begin(), indices.begin() + count);
                    return finish(count);
                }
                slot = static_cast<uint16_t>(used);
                source[used++] = index;
            }
            index = slot;
        }
        return finish(static_cast<uint32_t>(indices.size()));
    }
};
} // namespace gl
