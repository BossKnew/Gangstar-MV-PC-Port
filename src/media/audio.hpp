#pragma once
#include "ipc/wire.hpp"
#include <memory>
#include <span>

namespace media {
// One stereo PCM stream on the default Windows output. Offline checks
// exercise the same decode and mixing paths without opening a device.
class AudioOutput {
    struct Impl;
    std::unique_ptr<Impl> impl;

  public:
    AudioOutput(bool enabled, uint32_t rate);
    ~AudioOutput();
    uint32_t queue(const wire::Audio& block);
    void startMovie(std::span<const int16_t> track);
    void finishMovie();
    uint64_t played() const;
};
} // namespace media
