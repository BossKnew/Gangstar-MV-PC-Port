#pragma once
#include "ipc/wire.hpp"
#include <stdexcept>

namespace gl {
// Darwin i386 NSOpenGLPixelFormat attributes are u32 tokens. A zero in
// value position (e.g. stencil size) is not the end of the list.
template <class Read> wire::Format parseFormat(Read read) {
    using F = wire::Format;
    F f{};
    uint32_t i = 0;
    auto next = [&]() {
        if (i >= 48)
            throw std::runtime_error("missing pixel format terminator");
        return read(i++);
    };
    for (;;) {
        const auto attr = next();
        switch (attr) {
        case 0:
            if (!f.valid())
                throw std::runtime_error("invalid pixel format attributes");
            return f;
        case 5:
            f.flags |= F::doubleBuffer;
            break;
        case 8:
            f.color = next();
            break;
        case 11:
            f.alpha = next();
            break;
        case 12:
            f.depth = next();
            break;
        case 13:
            f.stencil = next();
            break;
        case 55:
            f.sampleBuffers = next();
            break;
        case 56:
            f.samples = next();
            break;
        case 59:
            f.flags |= F::multisample;
            break;
        case 72:
            f.flags |= F::noRecovery;
            break;
        case 73:
            f.flags |= F::hardware;
            break;
        default:
            throw std::runtime_error("unrecognized pixel format attribute");
        }
    }
}
} // namespace gl
