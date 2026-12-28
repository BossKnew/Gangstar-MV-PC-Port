#pragma once
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace mac {
struct Segment {
    std::string name;
    uint32_t address, size, fileOffset, fileSize, protection;
};
struct Import {
    uint32_t slot;
    int32_t addend;
    std::string name;
};
struct Image {
    uint32_t entry{}, text{}, initializers{}, libraries{}, rebaseBytes{}, localRelocs{};
    uint32_t classes{}, classCount{};
    bool pie{};
    std::vector<Segment> segments;
    std::vector<Import> imports;
    std::vector<uint32_t> initFunctions;

    // Translate guest addresses for inspection. Never return a native executable pointer.
    std::span<const uint8_t> fileBytes(std::span<const uint8_t> file, uint32_t va, uint32_t n) const;
};
Image parse(std::span<const uint8_t> file);
} // namespace mac
