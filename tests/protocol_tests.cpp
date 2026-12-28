#include "gl/fixture.hpp"
#include "gl/format.hpp"
#include "gl/indices.hpp"
#include "gl/city_vertices.hpp"
#include <array>
#include <limits>

static bool testCityVertices() {
    using Vec = std::array<float, 4>;
    auto transform = [](const wire::Matrix4& m, Vec v) {
        Vec out{};
        for (unsigned col = 0; col < 4; ++col)
            for (unsigned row = 0; row < 4; ++row)
                out[row] += m[4 * col + row] * v[col];
        return out;
    };
    const wire::Matrix4 model{.6f, .8f, 0, 0, -.8f, .6f, 0, 0, 0, 0, 1, 0, -4732.5f, 152.3f, 61, 1};
    const wire::Matrix4 projection{1.1f, 0, 0, 0, 0, 1.7f, 0, 0, 0, 0, 1.001f, 1, 0, 0, -2.01f, 0};
    const wire::Matrix4 texture{.003f, .001f, 0, 0, -.02f, .004f, 0, 0, 0, 0, 1, 0, .25f, -.5f, 0, 1};
    struct Vertex {
        float xyz[3];
        int16_t uv[2];
        uint32_t color, pad;
    };
    static_assert(sizeof(Vertex) == 24);
    const Vertex data[] = {{{35.5f, 6789, -80}, {-32768, 32767}, 0xff113355, 0},
                           {{-1, -9.5f, 2.25f}, {1999, -3000}, 0x80123456, 0},
                           {{2701.1f, 17, 3984.3f}, {0, 32767}, 0x12345678, 0}};
    const uint16_t indices[]{2, 0, 1, 2};
    const auto base = reinterpret_cast<const uint8_t*>(data);
    for (bool reverse : {false, true}) {
        wire::ClipVertex out[std::size(indices)]{};
        gl::cityVertices(out, indices, base, base + offsetof(Vertex, uv), base + offsetof(Vertex, color),
                         model, projection, texture, reverse);
        struct Distant {
            float xyz[3], normal[3], uv[2];
            uint32_t color;
        };
        Distant distant[std::size(data)]{};
        for (size_t j = 0; j < std::size(data); ++j) {
            std::copy_n(data[j].xyz, 3, distant[j].xyz);
            distant[j].uv[0] = data[j].uv[0] + .25f;
            distant[j].uv[1] = data[j].uv[1] - .75f;
            distant[j].color = data[j].color;
        }
        const auto* farBase = reinterpret_cast<const uint8_t*>(distant);
        wire::ClipVertex farOut[std::size(indices)]{};
        gl::cityVertices<36, float>(farOut, indices, farBase, farBase + offsetof(Distant, uv),
                                    farBase + offsetof(Distant, color), model, projection, texture, reverse);
        for (size_t i = 0; i < std::size(indices); ++i) {
            const auto& v = data[indices[i]];
            const auto p = transform(projection, transform(model, {v.xyz[0], v.xyz[1], v.xyz[2], 1}));
            const auto uv = transform(texture, {float(v.uv[0]), float(v.uv[1]), 0, 1});
            const auto z = (reverse ? p[3] - p[2] : p[3] + p[2]) * .5f;
            const auto& r = out[i];
            const auto& f = farOut[i];
            const auto st = transform(texture, {v.uv[0] + .25f, v.uv[1] - .75f, 0, 1});
            if (f.x != r.x || f.y != r.y || f.z != r.z || f.w != r.w || f.u != st[0] ||
                f.v != st[1] || f.color != v.color)
                return false;
            if (r.x != p[0] || r.y != p[1] || r.z != z || r.w != p[3] || r.u != uv[0] ||
                r.v != uv[1] || r.color != v.color)
                return false;
        }
    }
    return true;
}

int main() {
    if (!testCityVertices())
        return 106;
    wire::Packet p{};
    wire::begin(p, wire::Op::draw, 1);
    fixture::build(p.frame, 1);
    auto good = [](auto& item) { return wire::valid(item, wire::Op::draw, 1); };
    if (!good(p) || fixture::matches(p) || wire::valid(p, wire::Op::draw, 2))
        return 1;
    auto b = p;
    b.bytes--;
    if (good(b))
        return 2;
    b = p;
    b.frame.indices[17] = 12;
    if (good(b))
        return 3;
    b = p;
    b.frame.epoch = 0;
    if (good(b))
        return 4;
    b = p;
    b.revision++;
    if (good(b))
        return 5;
    b = p;
    b.payload = 0xffffffff;
    if (good(b))
        return 6;
    b = p;
    b.frame.vertices[0].x = std::numeric_limits<float>::quiet_NaN();
    if (good(b))
        return 7;
    b = p;
    b.op = wire::Op::probe;
    if (good(b))
        return 8;
    wire::begin(b, wire::Op::hello, 0);
    if (!wire::valid(b, wire::Op::hello, 0) || wire::valid(b, wire::Op::present, 0))
        return 9;
    wire::begin(b, wire::Op::present, 2);
    if (!wire::valid(b, wire::requestAt(false, 2), 2) || wire::valid(b, wire::Op::draw, 2))
        return 10;
    wire::begin(b, wire::Op::draw, 3);
    fixture::build(b.frame, 1);
    if (wire::valid(b, wire::Op::draw, 3))
        return 11;
    fixture::build(b.frame, 2);
    if (!wire::valid(b, wire::Op::draw, 3))
        return 12;
    fixture::Mismatch bad{};
    if (fixture::matches(b, &bad) || bad.x || bad.y || bad.actual || bad.expected != 0xffff0000)
        return 13;
    wire::begin(b, wire::Op::format, 1);
    constexpr std::array<uint32_t, 16> attrs{8, 32, 13, 0, 12, 24, 55, 1, 56, 4, 59, 5, 72, 73, 0, 77};
    b.format = gl::parseFormat([&](uint32_t i) { return attrs.at(i); });
    if (!wire::valid(b, wire::Op::format, 1) || b.format.flags != 15 || b.format.samples != 4 ||
        b.format.depth != 24 || b.format.stencil || b.format.color != 32)
        return 14;
    b.format.w = 1280;
    if (wire::valid(b, wire::Op::format, 1))
        return 15;
    b.format.h = 720;
    b.supported = 1;
    if (!wire::valid(b, wire::Op::format, 1))
        return 16;
    b.supported = 2;
    if (wire::valid(b, wire::Op::format, 1))
        return 17;
    for (const auto attr : {5u, 0xffffffffu}) {
        try {
            gl::parseFormat([&](uint32_t) { return attr; });
            return 18;
        } catch (const std::runtime_error&) {
        }
    }
    wire::begin(b, wire::Op::intro, 2);
    b.intro = {1280, 720, 0};
    if (!wire::valid(b, wire::Op::intro, 2))
        return 19;
    b.intro.completedFrames = 219;
    if (wire::valid(b, wire::Op::intro, 2))
        return 20;
    b.intro = {1280, 720, 220};
    if (!wire::valid(b, wire::Op::intro, 2))
        return 21;
    b.intro.muted = 2;
    if (wire::valid(b, wire::Op::intro, 2))
        return 65;
    b.intro.muted = 0;
    b.intro.height = 721;
    if (wire::valid(b, wire::Op::intro, 2))
        return 22;
    wire::begin(b, wire::Op::clear, 3);
    b.clear = {0x4500, 0, 1, {0, 0, 0, 1}};
    if (!wire::valid(b, wire::Op::clear, 3))
        return 23;
    for (auto mode : {wire::Display{1280, 768}, wire::Display{1920, 1080, 1}, wire::Display{3840, 2160}}) {
        b.clear.display = mode;
        if (!wire::valid(b, wire::Op::clear, 3))
            return 66;
    }
    for (auto mode : {wire::Display{0, 768}, wire::Display{1280, 0}, wire::Display{UINT32_MAX, 1080},
                      wire::Display{4096, 4096}, wire::Display{1280, 720, 2}}) {
        b.clear.display = mode;
        if (wire::valid(b, wire::Op::clear, 3))
            return 67;
    }
    b.clear.display = {};
    b.clear.graphics = {wire::AntiAliasing::off, wire::Graphics::afOff, 1};
    if (!wire::valid(b, wire::Op::clear, 3) || b.clear.graphics.samples() != 1)
        return 90;
    b.clear.graphics = {wire::AntiAliasing::smaa, 16, 1};
    if (!wire::valid(b, wire::Op::clear, 3) || b.clear.graphics.samples() != 1)
        return 91;
    for (auto options :
         {wire::Graphics{wire::AntiAliasing::msaa, 2, 1}, wire::Graphics{wire::AntiAliasing::smaa, 16, 2},
          wire::Graphics{wire::AntiAliasing::off, 0, 1}, wire::Graphics{wire::AntiAliasing::msaa, 4, 1, 4, 0},
          wire::Graphics{wire::AntiAliasing::off, 4, 1, wire::FSR, 0},
          wire::Graphics{wire::AntiAliasing::off, 4, 1, 2, 1},
          wire::Graphics{wire::AntiAliasing::off, 4, 1, 0, 1, 2},
          wire::Graphics{wire::AntiAliasing::off, 4, 1, 0, 4},
          wire::Graphics{wire::AntiAliasing::off, 4, 1, 0, 1, 4},
          wire::Graphics{wire::AntiAliasing::off, 4, 1, 0, 1, 1, 7},
          wire::Graphics{wire::AntiAliasing::msaa, 16, 0, 0, 1, 0, 2, 0},
          wire::Graphics{wire::AntiAliasing::msaa, 16, 0, 0, 1, 0, 2, 45},
          wire::Graphics{static_cast<wire::AntiAliasing>(0), 4, 1},
          wire::Graphics{static_cast<wire::AntiAliasing>(4), 4, 1}}) {
        b.clear.graphics = options;
        if (wire::valid(b, wire::Op::clear, 3))
            return 80;
    }
    if (wire::Capabilities{1}.valid() || wire::Capabilities{1u << 4}.valid() ||
        wire::Capabilities{1u << 2}.valid() || wire::Capabilities{2u << 8}.valid() ||
        wire::Capabilities{7u << 8}.valid() || wire::Capabilities{1u << 16}.valid())
        return 92;
    for (auto invalid : {wire::Enhancements{2}, wire::Enhancements{0, 2}, wire::Enhancements{0, 0, 2},
                         wire::Enhancements{0, 0, 0, 0.f}, wire::Enhancements{0, 0, 0, 1, 2.5f},
                         wire::Enhancements{0, 0, 0, -.5f}, wire::Enhancements{0, 0, 0, 1.25f},
                         wire::Enhancements{0, 0, 0, 4.5f}, wire::Enhancements{0, 0, 0, 1, .5f},
                         wire::Enhancements{0, 0, 0, 1, 5}, wire::Enhancements{0, 0, 0, 1, 1, 2},
                         wire::Enhancements{0, 0, 0, 1, 1, 0, 2}, wire::Enhancements{0, 0, 0, 1, 1, 0, 0, 2},
                         wire::Enhancements{0, 0, 0, 1, 1, 0, 0, 0, 1},
                         wire::Enhancements{0, 0, 0, 1, std::numeric_limits<float>::quiet_NaN()}}) {
        b.clear.graphics = {};
        b.clear.graphics.enhancements = invalid;
        if (wire::valid(b, wire::Op::clear, 3))
            return 94;
    }
    wire::Graphics choice{wire::AntiAliasing::msaa, 4, 1, wire::FSR, 2, wire::XeSS, 6};
    choice.constrain({(1u << wire::XeSS) | (2u << 12)});
    if (choice.sr || choice.samples() != 4 || choice.fg != wire::XeSS || choice.multiplier != 2)
        return 93;
    b.clear.graphics = {};
    b.clear.color[0] = std::numeric_limits<float>::quiet_NaN();
    if (wire::valid(b, wire::Op::clear, 3))
        return 24;
    b.clear = {0x4501, 0, 1, {0, 0, 0, 1}};
    if (wire::valid(b, wire::Op::clear, 3))
        return 25;
    wire::begin(b, wire::Op::audio, 3);
    b.audio.pcm.front() = -32768;
    b.audio.pcm.back() = 32767;
    b.audio.queued = wire::Audio::capacity;
    if (!wire::valid(b, wire::Op::audio, 3))
        return 68;
    ++b.audio.queued;
    if (wire::valid(b, wire::Op::audio, 3))
        return 69;
    b.audio.queued = 0;
    --b.payload;
    if (wire::valid(b, wire::Op::audio, 3))
        return 70;
    wire::begin(b, wire::Op::swap, 3);
    if (wire::valid(b, wire::Op::swap, 3))
        return 26;
    wire::begin(b, wire::Op::swap, 4);
    b.swap = {wire::Phase::menu, 1};
    if (!wire::valid(b, wire::Op::swap, 4))
        return 51;
    b.swap.stop = 2;
    if (wire::valid(b, wire::Op::swap, 4))
        return 52;
    b.swap = {static_cast<wire::Phase>(7), 0};
    if (wire::valid(b, wire::Op::swap, 4))
        return 53;
    b.swap = {wire::Phase::story, 0};
    b.swap.inputLeadUs = wire::maxInputLeadUs;
    if (wire::valid(b, wire::Op::swap, 4))
        return 131;
    b.swap.camera = 1;
    if (!wire::valid(b, wire::Op::swap, 4))
        return 132;
    ++b.swap.inputLeadUs;
    if (wire::valid(b, wire::Op::swap, 4))
        return 133;
    b.swap.inputLeadUs = 1;
    b.swap.stop = 1;
    if (wire::valid(b, wire::Op::swap, 4))
        return 134;
    wire::begin(b, wire::Op::ui, 4);
    if (!wire::valid(b, wire::Op::ui, 4))
        return 27;
    --b.payload;
    if (wire::valid(b, wire::Op::ui, 4))
        return 28;
    b.payload = 0;
    if (wire::valid(b, wire::Op::ui, 4))
        return 62;
    b.payload = wire::maxUiDraws * sizeof(wire::UiBatch);
    if (!wire::valid(b, wire::Op::ui, 4))
        return 63;
    b.payload += sizeof(wire::UiBatch);
    if (wire::valid(b, wire::Op::ui, 4))
        return 64;
    static wire::UiBatch batch{};
    batch.mode = 5;
    batch.texture = 1;
    batch.revision = 1;
    batch.indexCount = 4;
    batch.vertexCount = 4;
    batch.w = 1024;
    batch.h = 1024;
    batch.writeMask = 7;
    batch.linear = 1;
    batch.indices = {0, 1, 2, 3};
    if (!batch.valid())
        return 29;
    {
        std::array<uint8_t, sizeof(wire::UiBatch)> shared{};
        auto sent = batch;
        wire::UiBatch received{};
        sent.vertices[3].x = 7;
        sent.vertices[4].x = 9;
        sent.gloss[0].normal = 123;
        if (!wire::writeDraw(shared.data(), sent) || !wire::readDraw(received, shared.data()) ||
            !received.valid() || received.vertices[3].x != 7 || received.indices[3] != 3 ||
            received.vertices[4].x != 0 || received.gloss[0].normal != 0)
            return 151;
        sent.reflector = wire::Reflector::vehicle;
        if (!wire::writeDraw(shared.data(), sent) || !wire::readDraw(received, shared.data()) ||
            received.gloss[0].normal != 123 || received.reflector != sent.reflector)
            return 152;
        for (auto offset : {offsetof(wire::UiBatch, vertexCount), offsetof(wire::UiBatch, indexCount)}) {
            if (!wire::writeDraw(shared.data(), sent))
                return 153;
            std::memset(shared.data() + offset, 0xff, sizeof(uint32_t));
            if (wire::readDraw(received, shared.data()))
                return 154;
        }
    }
    {
        auto solid = batch;
        solid.opacity = .5f;
        if (solid.valid())
            return 145;
        solid.layer = wire::Layer::scene;
        if (!solid.valid())
            return 146;
        solid.opacity = 1.1f;
        if (solid.valid())
            return 147;
        wire::Enhancements invalidWorld{};
        invalidWorld.legacyNpcFade = 1;
        if (invalidWorld.valid())
            return 148;
        invalidWorld = {};
        invalidWorld.legacyExtendedSea = 1;
        if (invalidWorld.valid())
            return 149;
        invalidWorld = {};
        invalidWorld.reserved = 1;
        if (invalidWorld.valid())
            return 150;
        solid = batch;
        solid.blend = solid.depthWrite = 1;
        solid.depthFunc = 2;
        solid.caster = wire::Caster::person;
        if (solid.valid())
            return 116;
        solid.layer = wire::Layer::scene;
        if (!solid.valid())
            return 117;
        solid.caster = wire::Caster::vehicle;
        if (!solid.valid())
            return 118;
        solid.blend = 0;
        if (solid.valid())
            return 119;
        solid.blend = 1;
        solid.caster = static_cast<wire::Caster>(3);
        if (solid.valid())
            return 120;
        wire::SceneCamera invalid{};
        invalid.timeMs = 86400000;
        if (invalid.valid())
            return 121;
    }
    {
        auto surface = batch;
        surface.reflector = wire::Reflector::sea;
        surface.depthFunc = 2;
        if (surface.valid())
            return 106; // No reflection tags in HUD batches.
        surface.layer = wire::Layer::scene;
        if (!surface.valid())
            return 107;
        surface.depthWrite = 1;
        if (surface.valid())
            return 108;
        surface.blend = 1;
        surface.reflector = wire::Reflector::vehicle;
        surface.environment = {2, 1, 256, 256, 65536};
        if (surface.valid())
            return 109;
        surface.dataBytes = surface.environment.dataBytes;
        if (!surface.valid() || surface.valid(2))
            return 110;
        surface.dataBytes += surface.pitch() * surface.rows();
        if (!surface.valid())
            return 111;
        --surface.dataBytes;
        if (surface.valid())
            return 112;
        surface.dataBytes = surface.environment.dataBytes = 0;
        if (!surface.valid(2))
            return 113;
        surface.gloss[1].v = 0x7c00;
        if (surface.valid())
            return 114;
        surface.gloss[1].v = 0;
        surface.environment.texture = surface.texture;
        if (surface.valid())
            return 115;
    }
    batch.indexCount = 9;
    batch.indices[7] = 65535;
    if (batch.valid())
        return 101;
    batch.indices[7] = 0;
    batch.indices[8] = static_cast<uint16_t>(batch.vertexCount);
    if (batch.valid())
        return 102;
    batch.indices[8] = 0;
    batch.indexCount = 4;
    batch.layer = static_cast<wire::Layer>(2);
    if (batch.valid())
        return 81;
    batch.layer = wire::Layer::scene;
    if (!batch.valid())
        return 82;
    if (batch.depthRange != wire::DepthRange{0.f, 1.f})
        return 72;
    for (const auto range :
         {wire::DepthRange{0, 0.4997221f}, wire::DepthRange{0.4997221f, 1}, wire::DepthRange{1, 1}}) {
        batch.depthRange = range;
        if (!batch.valid())
            return 73;
    }
    for (const auto range : {wire::DepthRange{-1, 1}, wire::DepthRange{0.8f, 0.4f}, wire::DepthRange{0, 2},
                             wire::DepthRange{std::numeric_limits<float>::quiet_NaN(), 1},
                             wire::DepthRange{0, std::numeric_limits<float>::infinity()}}) {
        batch.depthRange = range;
        if (batch.valid())
            return 74;
    }
    batch.depthRange = {};
    batch.mode = 3;
    batch.indexCount = 2;
    if (!batch.valid())
        return 54;
    batch.indexCount = 1;
    if (batch.valid())
        return 55;
    batch.mode = 1;
    batch.indexCount = 3;
    if (batch.valid())
        return 56;
    batch.mode = 5;
    batch.indexCount = 4;
    batch.indices[3] = 4;
    if (batch.valid())
        return 30;
    batch.indices[3] = 3;
    batch.w = 4097;
    if (batch.valid())
        return 31;
    batch.w = 2;
    batch.mode = 4;
    if (batch.valid())
        return 32;
    batch.indexCount = 3;
    if (!batch.valid())
        return 33;
    batch.vertices[1].u = std::numeric_limits<float>::infinity();
    if (batch.valid())
        return 34;
    batch.vertices[1].u = 0;
    batch.vertices[2].w = std::numeric_limits<float>::quiet_NaN();
    if (batch.valid())
        return 103;
    batch.vertices[2].w = 0;
    batch.w = 4096;
    batch.h = 2048;
    batch.format = wire::ImageFormat::bc3;
    batch.dataBytes = 8 * 1024 * 1024;
    if (!batch.valid() || batch.valid(2) || batch.pitch() != 16384 || batch.rows() != 512)
        return 35;
    --batch.dataBytes;
    if (batch.valid())
        return 36;
    batch.dataBytes = 0; // Cached texture
    if (!batch.valid(wire::maxUiDraws))
        return 37;
    batch.w = 4095;
    if (batch.valid())
        return 38;
    batch.format = wire::ImageFormat::rgba;
    if (batch.valid())
        return 39;
    batch.w = 2048;
    if (!batch.valid())
        return 40;
    batch.format = static_cast<wire::ImageFormat>(42);
    if (batch.valid())
        return 41;
    batch.format = wire::ImageFormat::alpha;
    batch.revision = 0;
    if (batch.valid())
        return 42;
    batch.revision = 1;
    batch.blend = 6;
    if (batch.valid())
        return 43;
    batch.blend = 0;
    batch.cull = 2;
    batch.depthWrite = 1;
    batch.depthFunc = 2;
    batch.writeMask = 0;
    if (!batch.valid())
        return 44;
    batch.cull = 3;
    if (batch.valid())
        return 45;
    batch.cull = 1;
    batch.depthWrite = 2;
    if (batch.valid())
        return 46;
    batch.depthWrite = 0;
    batch.depthFunc = 9;
    if (batch.valid())
        return 47;
    batch.depthFunc = 8;
    batch.vertices[0].w = std::numeric_limits<float>::quiet_NaN();
    if (batch.valid())
        return 48;
    batch.vertices[0].w = -59600.f;
    batch.vertices[0].y = -193006.f;
    batch.repeat = 3;
    if (!batch.valid())
        return 49;
    batch.repeat = 4;
    if (batch.valid())
        return 50;
    batch.repeat = 1;
    batch.alphaFunc = 8;
    batch.alphaRef = 1;
    batch.x1 = 1280;
    batch.y1 = 720;
    if (!batch.valid())
        return 54;
    auto large = batch;
    large.format = wire::ImageFormat::bgra;
    large.x1 = large.w = 3840;
    large.y1 = large.h = 2160;
    large.dataBytes = large.w * large.h * 4;
    if (large.valid() || !large.valid(1, {3840, 2160}) || large.valid(1, {3840, 2159}) ||
        large.valid(2, {3840, 2160}))
        return 71;
    batch.x1++;
    if (batch.valid())
        return 55;
    batch.x1 = 0;
    batch.x0 = 1;
    if (batch.valid())
        return 56;
    batch.x0 = 0;
    batch.alphaFunc = 9;
    if (batch.valid())
        return 57;
    batch.alphaFunc = 0;
    batch.alphaRef = std::numeric_limits<float>::quiet_NaN();
    if (batch.valid())
        return 58;
    gl::VertexRemap remap;
    std::array<uint16_t, 3> source{};
    std::array<uint16_t, 6> indices{65535, 42, 0, 0, 42, 65535};
    if (remap.compact(indices, source, 4).vertices != 3 || source != std::array<uint16_t, 3>{65535, 42, 0} ||
        indices != std::array<uint16_t, 6>{0, 1, 2, 2, 1, 0})
        return 59;
    indices = {0, 42, 0, 65535, 42, 65535};
    if (remap.compact(indices, source, 4).vertices != 3 || source != std::array<uint16_t, 3>{0, 42, 65535} ||
        indices != std::array<uint16_t, 6>{0, 1, 0, 2, 1, 2})
        return 60;
    indices = {1, 2, 3, 4, 1, 2};
    const auto part = remap.compact(indices, source, 4);
    if (part.indices != 3 || part.vertices != 3)
        return 61;
    // A capacity hit midway through a triangle must drop the unused vertex.
    indices = {1, 2, 1, 3, 4, 5};
    const auto cut = remap.compact(indices, source, 4);
    if (cut.indices != 3 || cut.vertices != 2 || cut.lastIndex != 2)
        return 103;
    // A streaming buffer can change at the same address. Compare cold and
    // warm lookups with the scalar remap, including a split mid-triangle.
    {
        std::array<uint16_t, 1536> raw{};
        for (unsigned i = 0; i < raw.size(); ++i)
            raw[i] = static_cast<uint16_t>(i / 2);
        auto check = [&](unsigned mode, unsigned count) {
            auto baseline = raw;
            std::array<uint16_t, 512> expected{};
            const auto ref = remap.compact(std::span(baseline).first(count), expected, mode);
            for (int repeat = 0; repeat < 2; ++repeat) {
                auto copy = raw;
                std::array<uint16_t, 512> actual{};
                const auto got = remap.indexed(0x1200, std::span(copy).first(count), actual, mode);
                if (got.indices != ref.indices || got.vertices != ref.vertices ||
                    got.lastIndex != *std::max_element(expected.begin(), expected.begin() + ref.vertices) ||
                    !std::equal(copy.begin(), copy.begin() + ref.indices, baseline.begin()) ||
                    !std::equal(actual.begin(), actual.begin() + ref.vertices, expected.begin()))
                    return false;
            }
            return true;
        };
        if (!check(4, 1536) || !check(5, 1536) || !check(5, 768))
            return 120;
        raw[763] = 65535;
        if (!check(5, 768))
            return 121;
    }
    // Reassemble both list and strip modes across the index and vertex
    // limits, including duplicated indices, and check winding at each seam.
    for (unsigned mode : {1u, 3u, 4u, 5u}) {
        std::array<uint16_t, 4608> input{};
        for (unsigned i = 0; i < input.size(); ++i)
            input[i] = static_cast<uint16_t>(i < 1536 ? i % 386 : i);
        for (unsigned offset = 0; offset < input.size();) {
            const auto n = std::min<unsigned>(1536, static_cast<unsigned>(input.size()) - offset);
            std::copy_n(input.data() + offset, n, batch.indices.data());
            std::array<uint16_t, 512> gathered{};
            const auto chunk = remap.compact(std::span(batch.indices).first(n), gathered, mode);
            if (!chunk.vertices || chunk.vertices > 512 || chunk.indices > n ||
                (!offset && chunk.indices != 1536) || (mode == 5 && offset % 2) ||
                (mode == 4 && chunk.indices % 3) || (mode == 1 && chunk.indices % 2))
                return 104;
            for (unsigned i = 0; i < chunk.indices; ++i)
                if (batch.indices[i] >= chunk.vertices || gathered[batch.indices[i]] != input[offset + i])
                    return 105;
            if (offset + chunk.indices == input.size())
                break;
            offset += chunk.advance(mode);
        }
    }
}
