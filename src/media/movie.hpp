#pragma once
#include <windows.h>
#include <cstdint>
#include <memory>
#include <vector>

namespace media {
constexpr unsigned width = 1280, height = 720;
constexpr uint32_t movieRate = 48000;
constexpr size_t lumaSize = width * height, frameSize = lumaSize * 3 / 2;
struct Sample {
    std::vector<uint8_t> nv12;
    int64_t pts = 0; // 100 ns
};
class Movie {
    struct Impl;
    std::unique_ptr<Impl> impl;

  public:
    explicit Movie(HANDLE validatedMovie);
    ~Movie();
    bool read(Sample&);
    const std::vector<int16_t>& soundtrack() const;
};
} // namespace media
