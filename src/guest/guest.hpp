#pragma once
#include "mac/image.hpp"
#include "mac/dat.hpp"
#include "ipc/wire.hpp"
#include <filesystem>
#include <functional>
namespace guest {
using Query = std::function<bool(const wire::Format&)>;
using PlayIntro = std::function<bool(uint32_t, uint32_t, bool)>;
using DrawUi = std::function<void(const wire::UiBatch&, std::span<const uint8_t>)>;
using PlayAudio = std::function<uint32_t(const wire::Audio&)>;
using Submit = std::function<wire::Swap(wire::Op, const wire::Clear&, const wire::Swap&)>;
std::string run(const mac::Image&, std::span<const uint8_t>, const Query&, const PlayIntro&, const Submit&,
                const mac::DatReader&, const DrawUi&, const PlayAudio&, const std::filesystem::path& saves);
} // namespace guest
