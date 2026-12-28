#include "mac/image.hpp"
#include <algorithm>
#include <cstring>
#include <stdexcept>

namespace mac {
namespace {
using Bytes = std::span<const uint8_t>;
void require(bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}
uint32_t word(Bytes data, size_t offset) {
    require(offset <= data.size() && data.size() - offset >= 4, "truncated Mach-O field");
    uint32_t value;
    std::memcpy(&value, data.data() + offset, sizeof value);
    return value;
}
std::string name(Bytes data, size_t offset) {
    const char* start = reinterpret_cast<const char*>(data.data() + offset);
    return std::string(start, std::find(start, start + 16, '\0'));
}
bool contains(uint32_t base, uint32_t length, uint32_t at, uint32_t n) {
    return at >= base && at - base <= length && n <= length - (at - base);
}

// Mach-O dyld_info bind streams. Weak exports and threaded binds are outside
// the i386 profile. Fail closed for a binding type we do not understand.
void bindings(Bytes stream, Image& image, bool lazy) {
    auto byte = [&]() {
        require(!stream.empty(), "truncated bind stream");
        uint8_t b = stream.front();
        stream = stream.subspan(1);
        return b;
    };
    auto uleb = [&]() {
        uint64_t n = 0;
        for (unsigned shift = 0; shift <= 63; shift += 7) {
            uint8_t b = byte();
            require(shift != 63 || b <= 1, "binding integer overflow");
            n |= uint64_t(b & 127) << shift;
            if (!(b & 128))
                return n;
        }
        throw std::runtime_error("binding integer too long");
    };
    std::string symbol;
    uint32_t segment = UINT32_MAX, type = 1;
    int32_t addend = 0;
    uint64_t offset = 0;
    auto bind = [&]() {
        require(!symbol.empty() && segment < image.segments.size() && type == 1, "bad bind state");
        auto& s = image.segments[segment];
        require(offset <= s.size && s.size - offset >= 4 && image.imports.size() < 65536,
                "invalid import slot");
        image.imports.push_back({s.address + uint32_t(offset), addend, symbol});
        offset += 4;
    };
    while (!stream.empty()) {
        const auto op = byte();
        const uint32_t imm = op & 15;
        switch (op & 0xf0) {
        case 0x00:
            if (!lazy)
                return;
            symbol.clear();
            segment = UINT32_MAX;
            type = 1;
            addend = 0;
            break;
        case 0x10:
        case 0x30:
            break;
        case 0x20:
            uleb();
            break;
        case 0x40:
            symbol.clear();
            while (auto ch = byte()) {
                require(symbol.size() < 4096, "import name too long");
                symbol.push_back(static_cast<char>(ch));
            }
            break;
        case 0x50:
            type = imm;
            break;
        case 0x60: {
            uint64_t value = 0;
            unsigned bits = 0;
            uint8_t part;
            do {
                require(bits < 32, "import addend overflow");
                part = byte();
                value |= uint64_t(part & 127) << bits;
                bits += 7;
            } while (part & 128);
            if (part & 64)
                value |= UINT64_MAX << bits;
            const auto signedValue = static_cast<int64_t>(value);
            require(signedValue >= INT32_MIN && signedValue <= INT32_MAX, "bad import addend");
            addend = static_cast<int32_t>(signedValue);
            break;
        }
        case 0x70:
            segment = imm;
            offset = uleb();
            break;
        // dyld uses modular 64-bit ULEB deltas for backward moves in this build.
        case 0x80:
            offset += uleb();
            break;
        case 0x90:
            bind();
            break;
        case 0xa0:
            bind();
            offset += uleb();
            break;
        case 0xb0:
            bind();
            offset += imm * 4;
            break;
        case 0xc0: {
            const auto n = uleb(), skip = uleb();
            require(n <= 65536, "excessive binding count");
            for (uint64_t j = 0; j < n; j++) {
                bind();
                offset += skip;
            }
            break;
        }
        default:
            throw std::runtime_error("unsupported binding opcode");
        }
    }
}
} // namespace
std::span<const uint8_t> Image::fileBytes(Bytes file, uint32_t va, uint32_t n) const {
    for (const auto& s : segments) {
        if (!contains(s.address, s.fileSize, va, n))
            continue;
        const uint64_t start = uint64_t(s.fileOffset) + (va - s.address);
        require(start + n <= file.size(), "guest range outside file");
        return file.subspan(static_cast<size_t>(start), n);
    }
    throw std::runtime_error("unbacked guest address");
}

Image parse(Bytes file) {
    require(file.size() >= 28 && word(file, 0) == 0xfeedface && word(file, 4) == 7 && word(file, 12) == 2,
            "expected 32-bit i386 MH_EXECUTE");
    const uint32_t count = word(file, 16), size = word(file, 20);
    require(size <= file.size() - 28 && count <= size / 8, "bad load command range");
    auto commands = file.subspan(28, size);
    Image image;
    Bytes normal{}, lazy{};
    image.pie = (word(file, 24) & 0x200000) != 0;
    for (uint32_t i = 0; i < count; ++i) {
        const auto type = word(commands, 0), length = word(commands, 4);
        require(length >= 8 && length % 4 == 0 && length <= commands.size(), "bad command size");
        const auto c = commands.first(length);
        commands = commands.subspan(length);
        switch (type) {
        case 1: { // LC_SEGMENT, 32-bit
            require(length >= 56 && (length - 56) / 68 == word(c, 48) && (length - 56) % 68 == 0,
                    "invalid segment sections");
            Segment s{name(c, 8), word(c, 24), word(c, 28), word(c, 32), word(c, 36), word(c, 44)};
            require(uint64_t(s.address) + s.size <= 0x100000000ull && s.fileSize <= s.size &&
                        uint64_t(s.fileOffset) + s.fileSize <= file.size(),
                    "segment out of bounds");
            for (auto& other : image.segments)
                require(uint64_t(s.address) + s.size <= other.address ||
                            uint64_t(other.address) + other.size <= s.address,
                        "overlapping segments");
            for (size_t j = 56; j < length; j += 68) {
                const auto a = word(c, j + 32), n = word(c, j + 36);
                require(contains(s.address, s.size, a, n), "section outside segment");
                const auto section = name(c, j);
                if (s.name == "__TEXT" && section == "__text")
                    image.text = a;
                if (s.name == "__OBJC" && section == "__class") {
                    require(n % 48 == 0 && n / 48 <= 1024 && contains(s.address, s.fileSize, a, n),
                            "bad legacy Objective-C class list");
                    image.classes = a;
                    image.classCount = n / 48;
                }
                if (section == "__mod_init_func") {
                    require(n % 4 == 0 && contains(s.address, s.fileSize, a, n), "bad initializer section");
                    require(n / 4 <= 65536, "initializer count out of range");
                    const auto start = s.fileOffset + (a - s.address);
                    for (uint32_t k = 0; k < n; k += 4)
                        image.initFunctions.push_back(word(file, start + k));
                    image.initializers += n / 4;
                }
            }
            image.segments.push_back(s);
            break;
        }
        case 5: // LC_UNIXTHREAD, x86_THREAD_STATE32
            require(length >= 80 && word(c, 8) == 1 && word(c, 12) == 16 && !image.entry, "bad thread state");
            image.entry = word(c, 56);
            break;
        case 0xc:
            ++image.libraries;
            break;
        case 0x22:
        case 0x80000022: {
            auto slice = [&](size_t pos) {
                const auto off = word(c, pos), len = word(c, pos + 4);
                require(uint64_t(off) + len <= file.size(), "invalid bind range");
                return file.subspan(off, len);
            };
            image.rebaseBytes = word(c, 12);
            normal = slice(16);
            lazy = slice(32);
            break;
        }
        case 0xb:
            image.localRelocs = word(c, 76);
            break;
        default:
            break;
        }
    }
    require(commands.empty() && image.entry && image.text, "missing entry or text");
    require(std::any_of(image.segments.begin(), image.segments.end(),
                        [&](auto& s) {
                            return (s.protection & 4) && contains(s.address, s.fileSize, image.entry, 1) &&
                                   contains(s.address, s.fileSize, image.text, 1);
                        }),
            "entry outside executable data");
    bindings(normal, image, false);
    bindings(lazy, image, true);
    return image;
}
} // namespace mac
