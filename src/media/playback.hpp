#pragma once
#include "d3d12/renderer.hpp"
#include <windows.h>

namespace media {
uint32_t play(HANDLE verifiedMovie, gpu::Renderer& renderer, bool window, bool muted);
} // namespace media
