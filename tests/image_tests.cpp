#include "mac/image.hpp"
#include <cstring>
#include <exception>
#include <iostream>
#include <stdexcept>

int main() {
    std::vector<uint8_t> data(512);
    auto put = [&](size_t i, uint32_t v) { std::memcpy(data.data() + i, &v, 4); };
    put(0, 0xfeedface);
    put(4, 7);
    put(12, 2);
    put(16, 2);
    put(20, 204);
    const int s = 28, t = s + 124;
    put(s, 1);
    put(s + 4, 124);
    std::memcpy(data.data() + s + 8, "__TEXT", 6);
    put(s + 24, 0x1000);
    put(s + 28, 4096);
    put(s + 36, 512);
    put(s + 44, 5);
    put(s + 48, 1);
    std::memcpy(data.data() + s + 56, "__text", 6);
    put(s + 88, 0x1100);
    put(s + 92, 16);
    put(t, 5);
    put(t + 4, 80);
    put(t + 8, 1);
    put(t + 12, 16);
    put(t + 56, 0x1100);
    data[256] = 0x5a;
    auto image = mac::parse(data);
    if (image.entry != 0x1100 || image.fileBytes(data, image.entry, 1)[0] != 0x5a)
        return 1;
    try {
        image.fileBytes(data, 0x11ff, 2);
        return 2;
    } catch (const std::runtime_error&) {
    }
    for (size_t n = 0; n < data.size(); n++) {
        try {
            mac::parse(std::span(data).first(n));
            return 3;
        } catch (const std::runtime_error&) {
        }
    }
    auto reject = [&](int index, uint32_t v) {
        auto original = data;
        put(index, v);
        try {
            mac::parse(data);
            throw std::logic_error("bad input accepted");
        } catch (const std::runtime_error&) {
        }
        data = original;
    };
    reject(0, 0xfeedfacf);
    reject(4, 12);
    reject(s + 4, 0);
    reject(s + 24, 0xffffffff);
    reject(s + 32, 0xfffffff0);
    reject(s + 48, 0xffffffff);
    reject(t + 56, 0x1300);
    // Ordinary dyld binding, followed by a modular backward delta of eight bytes.
    constexpr int dyld = t + 80;
    put(16, 3);
    put(20, 204 + 48);
    put(dyld, 0x80000022);
    put(dyld + 4, 48);
    put(dyld + 16, 300);
    const uint8_t stream[] = {0x70, 8,    0x40, 'x',  0,    0x90, 0x80, 0xf8, 0xff, 0xff,
                              0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 1,    0x90, 0};
    put(dyld + 20, sizeof stream);
    std::memcpy(data.data() + 300, stream, sizeof stream);
    const auto binds = mac::parse(data).imports;
    if (binds.size() != 2 || binds[0].slot != 0x1008 || binds[1].slot != 0x1004 || binds[1].name != "x")
        return 4;
    reject(dyld + 16, 511);
    reject(dyld + 20, 4);  // truncated name
    reject(dyld + 20, 12); // truncated ULEB
    reject(300, 0xd0);
    reject(300, 0x78400871); // segment index one does not exist
    reject(316, 0x9002);     // 65-bit ULEB
    std::cout << "Mach-O metadata and low-address guest reads OK\n";
}
