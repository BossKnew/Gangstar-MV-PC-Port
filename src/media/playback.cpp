#include "media/playback.hpp"
#include "media/audio.hpp"
#include "media/movie.hpp"
#include <algorithm>
#include <chrono>
#include <stdexcept>
#include <thread>
#include <vector>

namespace media {
namespace {
// Independent CPU reference from the decoded NV12 planes. Use the luma
// and chroma weights in double precision, then round to a UNORM8 texel.
void verify(const Sample& sample, const std::vector<uint32_t>& pixels) {
    unsigned maxError = 0;
    const auto& src = sample.nv12;
    for (unsigned i = 0; i < lumaSize; i++) {
        const auto uv = lumaSize + ((i / width) / 2) * width + ((i % width) & ~1u);
        const double y = (src[i] - 16.) / 219., cb = (src[uv] - 128.) / 224.,
                     cr = (src[uv + 1] - 128.) / 224.;
        const double r = y + 2 * (1. - .2126) * cr, b = y + 2 * (1. - .0722) * cb;
        const double g = (y - .2126 * r - .0722 * b) / .7152;
        const auto actual = pixels[i];
        auto delta = [&](double expected, unsigned shift) {
            const int want = static_cast<int>(std::clamp(expected, 0., 1.) * 255 + .5);
            return static_cast<unsigned>(std::abs(static_cast<int>((actual >> shift) & 255) - want));
        };
        maxError = std::max({maxError, delta(r, 0), delta(g, 8), delta(b, 16)});
        if (maxError > 1 || (actual >> 24) != 255)
            throw std::runtime_error("Unexpected GPU movie pixel at " + std::to_string(i % width) + "," +
                                     std::to_string(i / width));
    }
}
} // namespace
uint32_t play(HANDLE verifiedMovie, gpu::Renderer& renderer, bool window, bool muted) {
    using Clock = std::chrono::steady_clock;
    Movie movie(verifiedMovie);
    const auto& track = movie.soundtrack();
    AudioOutput audio(window && !muted && !track.empty(), movieRate);
    Sample sample;
    std::vector<uint32_t> pixels(lumaSize);
    uint32_t frames = 0, firstVisible = 0, checkedFrames = 0;
    Clock::time_point start;
    // A synchronous request has a bounded duration. An unfamiliar edit or
    // timestamp cannot make the launcher sleep for an arbitrary interval.
    while (movie.read(sample)) {
        if (sample.pts < 0 || sample.pts > 80000000 || frames >= 220)
            throw std::runtime_error("Unexpected movie timing or frame count");
        const bool first = !firstVisible && std::any_of(sample.nv12.begin(), sample.nv12.begin() + lumaSize,
                                                        [](auto y) { return y > 32; });
        if (first) {
            firstVisible = frames + 1;
        }
        const bool middle = frames == 119;
        const bool readback = first || middle || !frames || frames == 219;
        renderer.video(sample.nv12, readback ? std::span<uint32_t>(pixels) : std::span<uint32_t>{});
        if (readback) {
            verify(sample, pixels);
            ++checkedFrames;
        }
        if (!frames) {
            audio.startMovie(track);
            start = Clock::now();
        }
        if (window)
            std::this_thread::sleep_until(start + std::chrono::nanoseconds(sample.pts * 100));
        renderer.present();
        if (!frames) {
            renderer.preloadEffects();
        }
        ++frames;
    }
    if (frames != 220 || firstVisible != 7 || checkedFrames != 4)
        throw std::runtime_error("Movie frame validation failed");
    audio.finishMovie();
    return frames;
}
} // namespace media
