#pragma once
#include "ipc/scene_camera.hpp"
#include <algorithm>
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <cmath>
#include <type_traits>
#include <array>
#include <span>
#if defined(_M_X64)
#include <emmintrin.h>
#endif

// A session has a single outstanding request. Ownership transfers only on the
// request/reply events. Everything on the wire is fixed-width and little-endian.
namespace wire {
constexpr uint32_t magic = 0x31564d47, version = 29, width = 60, height = 44;
constexpr uint32_t maxInputLeadUs = 6000;
constexpr uint32_t pixels = width * height;
enum class Op : uint32_t {
    hello = 0,
    probe = 1,
    draw = 2,
    done = 3,
    present = 4,
    format = 5,
    intro = 6,
    clear = 7,
    swap = 8,
    ui = 9,
    audio = 10
};
// One render callback, interleaved signed 16-bit PCM. The reply reports
// outstanding buffers. Zero means an offline run or no output device.
struct Audio {
    static constexpr uint32_t rate = 44100, frames = 1024, channels = 2, capacity = 6;
    std::array<int16_t, frames * channels> pcm;
    uint32_t queued;
};
struct Display {
    // The menu canvas and input coordinates stay fixed across display modes.
    static constexpr uint32_t logicalWidth = 1280, logicalHeight = 720;
    uint32_t w = logicalWidth, h = logicalHeight, fullscreen = 0;
    static constexpr uint32_t maxPixels = 4096 * 2160;
    bool valid() const {
        return w >= 640 && h >= 480 && w <= 4096 && h <= 4096 && w * h <= maxPixels && fullscreen <= 1;
    }
    bool operator==(const Display&) const = default;
    float mouseX(uint32_t x) const { return x * float(w) / logicalWidth; }
    float mouseY(uint32_t y) const { return (logicalHeight - y) * float(h) / logicalHeight; }
};
// These values are also stored in graphics.bin. Keep the original IDs.
// Keep persisted mode numbers stable. Zero is accepted only when importing old profiles.
enum class AntiAliasing : uint32_t { msaa = 1, off = 2, smaa = 3 };
// Provider 2 is retired. Preserve the XeSS ID in existing graphics.bin files.
enum Provider : uint32_t { Off = 0, FSR = 1, XeSS = 3 };
inline constexpr std::array providers{FSR, XeSS};
inline constexpr const char* providerNames[]{"OFF", "FSR 3", "", "XeSS"};
inline constexpr bool provider(uint32_t id) { return id == FSR || id == XeSS; }
// SR support in low bits, then a four-bit maximum display multiplier per FG backend.
struct Capabilities {
    uint32_t bits{};
    static constexpr uint32_t srMask = (1u << FSR) | (1u << XeSS);
    static constexpr uint32_t fgMask = (15u << (FSR * 4)) | (15u << (XeSS * 4));
    bool anySR() const { return (bits & srMask) != 0; }
    bool anyFG() const { return (bits & fgMask) != 0; }
    bool sr(uint32_t method) const { return !method || (provider(method) && (bits & (1u << method))); }
    uint32_t maximum(uint32_t method) const {
        return provider(method) ? (bits >> (4 * method)) & 15u : 0;
    }
    bool valid() const {
        if (bits & ~(srMask | fgMask))
            return false;
        for (auto m : providers)
            if (maximum(m) == 1 || maximum(m) > 6)
                return false;
        return true;
    }
};
// Keep existing graphics.bin fields in order. New switches go at the end.
struct Enhancements {
    static constexpr std::array scaleLevels{1.f, 2.f, 3.f, 4.f};
    uint32_t reflections = 0, dynamicShadows = 0, bloom = 0;
    float npcDensity = 1, drawDistance = 1;
    uint32_t fog = 0, ssao = 0, dayNightLighting = 0;
    // Retain the 80-byte graphics.bin layout. Only the profile adapter
    // reads/writes these mirrors. IPC and runtime settings keep them zero.
    uint32_t legacyNightLights = 0, legacyNpcFade = 0, legacyExtendedSea = 0, reserved = 0;
    bool npcFade() const { return npcDensity > 1; }
    bool extendedSea() const { return drawDistance > 1; }
    bool valid() const {
        return !reserved && !legacyNightLights && !legacyNpcFade && !legacyExtendedSea && reflections <= 1 &&
               dynamicShadows <= 1 && bloom <= 1 && fog <= 1 && ssao <= 1 && dayNightLighting <= 1 &&
               std::ranges::find(scaleLevels, npcDensity) != scaleLevels.end() &&
               std::ranges::find(scaleLevels, drawDistance) != scaleLevels.end();
    }
    bool operator==(const Enhancements&) const = default;
};
struct Graphics {
    static constexpr uint32_t afOff = 1; // Native 1:1 limit with the game's original sampler.
    static constexpr std::array aaModes{AntiAliasing::off, AntiAliasing::msaa, AntiAliasing::smaa};
    static constexpr std::array afLevels{afOff, 4u, 8u, 16u};
    AntiAliasing aa = AntiAliasing::smaa;
    uint32_t anisotropy = 4, vsync = 1;
    static constexpr std::array qualityModes{1u, 2u, 3u};
    uint32_t sr = Off, quality = 1, fg = Off, multiplier = 2;
    uint32_t fpsLimit = 60;
    Enhancements enhancements{};
    uint32_t upscale() const { return sr; }
    uint32_t scaled(uint32_t extent) const {
        constexpr uint32_t tenths[]{10, 15, 17, 20};
        return upscale() ? extent * 10 / tenths[quality] : extent;
    }
    void constrain(Capabilities caps) {
        if (!caps.sr(sr))
            sr = Off;
        if (!caps.maximum(fg))
            fg = Off;
        multiplier = fg ? std::min(multiplier, caps.maximum(fg)) : 2;
    }
    AntiAliasing activeAA() const { return upscale() ? AntiAliasing::off : aa; }
    bool valid() const {
        return (!sr || provider(sr)) && (!fg || provider(fg)) && multiplier >= 2 && multiplier <= 6 && quality >= 1 &&
               quality <= qualityModes.size() && std::ranges::find(aaModes, aa) != aaModes.end() &&
               std::ranges::find(afLevels, anisotropy) != afLevels.end() && vsync <= 1 &&
               (fpsLimit == 30 || fpsLimit == 60) && enhancements.valid();
    }
    bool operator==(const Graphics&) const = default;
    uint32_t samples() const { return activeAA() == AntiAliasing::msaa ? 4u : 1u; }
};
static_assert(sizeof(Graphics) == 80);
struct Clear {
    uint32_t mask, stencil;
    float depth;
    std::array<float, 4> color;
    Display display{};
    Graphics graphics{};
    bool valid() const {
        if (!display.valid() || !graphics.valid() || !mask || (mask & ~0x4500u) || !std::isfinite(depth) ||
            depth < 0 || depth > 1)
            return false;
        for (auto c : color)
            if (!std::isfinite(c) || c < 0 || c > 1)
                return false;
        return true;
    }
};
struct Intro {
    uint32_t width, height;
    uint32_t completedFrames;
    uint32_t muted = 0;
};
struct Format {
    enum Flags : uint32_t { hardware = 1, noRecovery = 2, doubleBuffer = 4, multisample = 8 };
    uint32_t flags, color, alpha, depth, stencil, sampleBuffers, samples, w, h;
    bool valid() const {
        return !(flags & ~15u) && color <= 64 && alpha <= 16 && depth <= 32 && stencil <= 8 &&
               sampleBuffers <= 1 && samples <= 16 && ((w == 0) == (h == 0)) && w <= 8192 && h <= 8192;
    }
};
constexpr uint32_t testFrames = 3;
constexpr uint32_t frameNumber(uint32_t seq) {
    return seq / 2 + 1;
}
constexpr Op requestAt(bool inspect, uint32_t seq) {
    if (!seq)
        return Op::hello;
    if (inspect)
        return seq == 1 ? Op::probe : Op::done;
    if (seq > 2 * testFrames)
        return Op::done;
    return seq % 2 ? Op::draw : Op::present;
}
struct Vertex {
    float x, y, z, u, v;
    uint32_t color;
};
// A bounded, pointer-free copy in the tail of the shared section.
enum class ImageFormat : uint32_t { alpha, rgba, bgra, bc1, bc2, bc3 };
constexpr uint32_t imageCapacity = Display::maxPixels * 4;
constexpr uint32_t textureCapacity = 16u * 1024 * 1024;
// The section tail contains either a single draw followed by its texture
// upload, or an ordered sequence of draws using already cached textures.
constexpr uint32_t maxUiDraws = 64;
struct ClipVertex {
    float x, y, z, w, u, v;
    uint32_t color;
};
struct DepthRange {
    float minZ = 0.f, maxZ = 1.f;
    bool valid() const { return 0.f <= minZ && minZ <= maxZ && maxZ <= 1.f; }
    bool operator==(const DepthRange&) const = default;
};
enum class Layer : uint32_t { overlay, scene };
enum class Caster : uint32_t { none, person, vehicle };
enum class CityLight : uint32_t { none, facade, lamp };
enum class Reflector : uint32_t { none, vehicle, sea };
struct GlossVertex {
    uint32_t normal; // Eye-space XYZ mapped to R10G10B10A2_UNORM.
    uint16_t u, v;   // Transformed second texture coordinates, binary16.
};
struct Environment {
    // BC3 level zero follows any base texture upload in the same packet.
    uint32_t texture{}, revision{}, w{}, h{}, dataBytes{};
    bool operator==(const Environment&) const = default;
    bool valid() const {
        return texture && revision && w > 64 && w <= 4096 && h && h <= 4096 && !((w | h) & 3) &&
               (!dataBytes || dataBytes == w * h);
    }
};
struct UiBatch {
    Layer layer = Layer::overlay;
    uint32_t mode, vertexCount, indexCount, texture, w, h, writeMask, linear;
    ImageFormat format;
    uint32_t revision, dataBytes, blend;
    uint32_t depthFunc, depthWrite, cull, repeat;
    uint32_t alphaFunc;
    float alphaRef;
    DepthRange depthRange{};
    uint32_t x0, y0, x1, y1;
    // Opaque 32-bit guest identifiers. Never dereferenced by the desktop.
    uint32_t instance{}, vertexStream{}, indexStream{}, firstVertex{};
    std::array<ClipVertex, 512> vertices;
    std::array<uint16_t, 1536> indices;
    CityLight cityLight{};
    float night{};
    float opacity = 1;
    Caster caster{};
    Reflector reflector{};
    Environment environment{};
    std::array<GlossVertex, 512> gloss;
    // Only depth-writing world cutouts. Keep the original alpha comparison
    // in the pixel shader, including its threshold, even with 4x MSAA.
    bool coverageCandidate() const {
        return layer == Layer::scene && mode >= 4 && texture != UINT32_MAX && depthFunc && depthWrite &&
               blend == 1 && (writeMask & 7) && caster == Caster::none && reflector == Reflector::none &&
               cityLight == CityLight::none &&
               (alphaFunc == 5 || alphaFunc == 7 || (alphaFunc == 6 && alphaRef == 0));
    }
    bool menuLayer() const {
        return format == ImageFormat::bgra && w == Display::logicalWidth && h == Display::logicalHeight;
    }
    uint32_t rows() const { return format >= ImageFormat::bc1 ? (h + 3) / 4 : h; }
    uint32_t pitch() const {
        switch (format) {
        case ImageFormat::alpha:
            return w;
        case ImageFormat::rgba:
        case ImageFormat::bgra:
            return 4 * w;
        case ImageFormat::bc1:
            return (w + 3) / 4 * 8;
        case ImageFormat::bc2:
        case ImageFormat::bc3:
            return (w + 3) / 4 * 16;
        default:
            return 0;
        }
    }
    bool valid(uint32_t draws = 1, Display target = {}) const {
        if ((layer != Layer::overlay && layer != Layer::scene) || !draws || draws > maxUiDraws ||
            (draws != 1 && dataBytes) || (mode != 1 && mode != 3 && mode != 4 && mode != 5) || !vertexCount ||
            vertexCount > vertices.size() || indexCount < (mode < 4 ? 2u : 3u) ||
            (mode == 1 && indexCount % 2) || indexCount > indices.size() || (mode == 4 && indexCount % 3) ||
            !texture || !w || !h || w > 4096 || h > 4096 || writeMask > 15 || linear > 1 || blend > 5 ||
            !revision || depthFunc > 8 || depthWrite > 1 || cull > 2 || repeat > 3 || alphaFunc > 8 ||
            !depthRange.valid() || !std::isfinite(alphaRef) || alphaRef < 0 || alphaRef > 1 ||
            !target.valid() || x0 > x1 || x1 > target.w || y0 > y1 || y1 > target.h || !pitch() ||
            pitch() * rows() > (format == ImageFormat::bgra ? imageCapacity : textureCapacity) ||
            (format >= ImageFormat::bc1 && ((w | h) & 3)) || dataBytes > imageCapacity ||
            dataBytes < environment.dataBytes ||
            (dataBytes != environment.dataBytes && dataBytes - environment.dataBytes != pitch() * rows()))
            return false;
        if (!(night >= 0 && night <= 1) || cityLight > CityLight::lamp ||
            ((cityLight == CityLight::none) != (night == 0)))
            return false;
        if (cityLight != CityLight::none &&
            (layer != Layer::scene || !depthFunc || mode != 4 || caster != Caster::none ||
             reflector != Reflector::none ||
             (cityLight == CityLight::facade ? (!depthWrite || blend != 1) : (depthWrite || blend != 3))))
            return false;
        if (!(opacity >= 0 && opacity <= 1) || (opacity < 1 && layer != Layer::scene))
            return false;
        if (caster != Caster::none && (caster > Caster::vehicle || layer != Layer::scene || mode < 4 ||
                                       !depthFunc || !depthWrite || blend != 1 || !(writeMask & 7)))
            return false;
        if (reflector != Reflector::none && (layer != Layer::scene || !depthFunc || mode < 4 ||
                                             !(writeMask & 7) || reflector > Reflector::sea))
            return false;
        if (reflector == Reflector::vehicle) {
            if (!depthWrite || blend != 1 || !environment.valid() || texture == environment.texture)
                return false;
            for (unsigned j = 0; j < vertexCount; ++j)
                if ((gloss[j].u & 0x7c00) == 0x7c00 || (gloss[j].v & 0x7c00) == 0x7c00)
                    return false;
        } else if (environment != Environment{} || (reflector == Reflector::sea && (depthWrite || blend)))
            return false;
        unsigned i = 0;
#if defined(_M_X64)
        // Keep all bounds checks on both sides of the IPC boundary. Saturated
        // unsigned subtraction catches even indices with their high bit set.
        const auto maximum = _mm_set1_epi16(static_cast<short>(vertexCount - 1));
        for (; i + 8 <= indexCount; i += 8) {
            const auto ids = _mm_loadu_si128(reinterpret_cast<const __m128i*>(indices.data() + i));
            const auto excess = _mm_subs_epu16(ids, maximum);
            if (_mm_movemask_epi8(_mm_cmpeq_epi16(excess, _mm_setzero_si128())) != 0xffff)
                return false;
        }
#endif
        for (; i < indexCount; ++i)
            if (indices[i] >= vertexCount)
                return false;
        i = 0;
#if defined(_M_X64)
        // Check two vertices per branch, including both UV pairs. Ordered
        // comparisons reject infinities and NaNs before combining the masks.
        const auto sign = _mm_set1_ps(-0.f);
        const auto limit = _mm_set1_ps(16777216.f);
        for (; i + 2 <= vertexCount; i += 2) {
            const auto& a = vertices[i];
            const auto& b = vertices[i + 1];
            const auto p = _mm_andnot_ps(sign, _mm_loadu_ps(&a.x));
            const auto q = _mm_andnot_ps(sign, _mm_loadu_ps(&b.x));
            const auto st = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(&a.u));
            const auto pq = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(&b.u));
            const auto uv = _mm_andnot_ps(sign, _mm_castsi128_ps(_mm_unpacklo_epi64(st, pq)));
            const auto xyzw = _mm_and_ps(_mm_cmple_ps(p, limit), _mm_cmple_ps(q, limit));
            if (_mm_movemask_ps(_mm_and_ps(xyzw, _mm_cmple_ps(uv, _mm_set1_ps(65536.f)))) != 15)
                return false;
        }
#endif
        for (; i < vertexCount; ++i) {
            const auto& v = vertices[i];
            if (!(std::abs(v.x) <= 16777216.f && std::abs(v.y) <= 16777216.f &&
                  std::abs(v.z) <= 16777216.f && std::abs(v.w) <= 16777216.f))
                return false;
            if (!(std::abs(v.u) <= 65536.f && std::abs(v.v) <= 65536.f))
                return false;
        }
        return true;
    }
};
static_assert(sizeof(UiBatch) == 21660 && std::is_trivially_copyable_v<UiBatch> &&
              std::is_standard_layout_v<UiBatch>);

// Keep the fixed IPC stride, but transfer just the populated vertex streams.
// All sizes and the material selector come from the private copy of the header.
// In particular, never re-read a shared count after checking its bounds.
namespace detail {
inline void copyDrawHeader(uint8_t* dst, const uint8_t* src) {
    constexpr auto material = offsetof(UiBatch, cityLight);
    std::memcpy(dst, src, offsetof(UiBatch, vertices));
    std::memcpy(dst + material, src + material, offsetof(UiBatch, gloss) - material);
}
inline bool copyDrawStreams(uint8_t* dst, const uint8_t* src, const UiBatch& local) {
    const auto vertices = local.vertexCount, indices = local.indexCount;
    if (vertices > local.vertices.size() || indices > local.indices.size())
        return false;
    auto copy = [&](size_t offset, size_t bytes) { std::memcpy(dst + offset, src + offset, bytes); };
    copy(offsetof(UiBatch, vertices), vertices * sizeof(ClipVertex));
    copy(offsetof(UiBatch, indices), indices * sizeof(uint16_t));
    if (local.reflector == Reflector::vehicle)
        copy(offsetof(UiBatch, gloss), vertices * sizeof(GlossVertex));
    return true;
}
} // namespace detail
// Reuse storage between draws. Each live stream is populated before use.
inline void resetDraw(UiBatch& batch) {
    static constexpr UiBatch blank{};
    detail::copyDrawHeader(reinterpret_cast<uint8_t*>(&batch), reinterpret_cast<const uint8_t*>(&blank));
}
inline bool writeDraw(uint8_t* shared, const UiBatch& local) {
    const auto* src = reinterpret_cast<const uint8_t*>(&local);
    detail::copyDrawHeader(shared, src);
    return detail::copyDrawStreams(shared, src, local);
}
inline bool readDraw(UiBatch& local, const uint8_t* shared) {
    auto* dst = reinterpret_cast<uint8_t*>(&local);
    detail::copyDrawHeader(dst, shared);
    return detail::copyDrawStreams(dst, shared, local);
}
struct Frame {
    uint32_t w, h, epoch, resource;
    uint32_t texture[4];
    Vertex vertices[12];
    uint16_t indices[18];
};
struct Probe {
    uint32_t reserved[11]; // Preserve the v29 layout used by existing hosts.
    char guest[1024];
};
enum class Phase : uint32_t { startup, loading, title, menu, chapter, story };
// Replies carry one transition and accumulated camera motion. No OS message,
// HWND, guest pointer or host key state crosses the process boundary.
enum class InputKind : uint32_t {
    none,
    motion,
    press,
    release,
    rightPress,
    rightRelease,
    keyDown,
    keyUp,
    reset,
    advanceTitle
};
struct Look {
    // Raw Input and CGGetLastMouseDelta both use signed 32-bit counts.
    // Leave arithmetic headroom for the guest's 8x sensitivity conversion.
    static constexpr int32_t limit = INT32_MAX / 16;
    int32_t dx{}, dy{};
    bool empty() const { return !dx && !dy; }
    bool valid() const { return dx >= -limit && dx <= limit && dy >= -limit && dy <= limit; }
    void accumulate(int32_t x, int32_t y) {
        auto add = [](int32_t a, int32_t b) {
            return int32_t(std::clamp<int64_t>(int64_t(a) + b, -limit, limit));
        };
        dx = add(dx, x);
        dy = add(dy, y);
    }
};
struct Input {
    InputKind kind{};
    uint32_t x{}, y{}, code{};
    Look look{};
    bool valid() const {
        if (!look.valid() || (kind == InputKind::reset && !look.empty()))
            return false;
        switch (kind) {
        case InputKind::none:
        case InputKind::reset:
        case InputKind::advanceTitle:
            return !x && !y && !code;
        case InputKind::motion:
        case InputKind::press:
        case InputKind::release:
        case InputKind::rightPress:
        case InputKind::rightRelease:
            return x < Display::logicalWidth && y < Display::logicalHeight && !code;
        case InputKind::keyDown:
        case InputKind::keyUp:
            return !x && !y &&
                   ((code >= 4 && code <= 44) || (code >= 79 && code <= 82) || code == 224 || code == 225 ||
                    code == 228 || code == 229);
        default:
            return false;
        }
    }
};
// Live diagnostics, in game units. These never enter the player's save.
struct WorldStats {
    uint32_t full{}, distant{}, cars{}, people{}, parked{}, pool{}, proxies{}, spawned{}, removed{}, sea{};
    uint32_t steer{}, traffic{}, yields{}, reversals{}, blocked{}, recycled{};
    uint32_t physicsSteps{};
};
struct Swap {
    Phase phase;
    uint32_t stop;
    Input input{};
    uint32_t camera{};
    SceneCamera sceneCamera{};
    Capabilities capabilities{}; // desktop reply
    WorldStats world{};
    uint32_t inputLeadUs{}; // desktop reply, time remaining before Present
};
struct Packet {
    uint32_t signature, revision, bytes, sequence;
    Op op;
    uint32_t payload;
    Format format;
    Intro intro;
    Clear clear;
    Swap swap;
    uint32_t supported;
    Probe probe;
    Frame frame;
    Audio audio;
    uint32_t rgba[pixels];
};
static_assert(sizeof(Vertex) == 24 && sizeof(Frame) == 356 && sizeof(Probe) == 1068);
static_assert(sizeof(Format) == 36);
static_assert(sizeof(SceneCamera) == 156);
static_assert(std::is_trivially_copyable_v<Packet> && sizeof(Packet) == 16552);
constexpr uint32_t sectionBytes = sizeof(Packet) + sizeof(UiBatch) + imageCapacity;
static_assert(sizeof(Packet) + maxUiDraws * sizeof(UiBatch) <= sectionBytes);

inline void begin(Packet& p, Op op, uint32_t seq) {
    std::memset(&p, 0, sizeof p);
    p.signature = magic;
    p.revision = version;
    p.bytes = sizeof p;
    p.sequence = seq;
    p.op = op;
    p.payload = op == Op::draw     ? sizeof(Frame)
                : op == Op::probe  ? sizeof(Probe)
                : op == Op::format ? sizeof(Format)
                : op == Op::intro  ? sizeof(Intro)
                : op == Op::audio  ? sizeof(Audio)
                : op == Op::clear  ? sizeof(Clear)
                : op == Op::ui     ? sizeof(UiBatch)
                : op == Op::swap   ? sizeof(Swap)
                                   : 0;
}
inline bool valid(const Packet& p, Op expected, uint32_t seq) {
    if (p.signature != magic || p.revision != version || p.bytes != sizeof p || p.sequence != seq ||
        p.op != expected)
        return false;
    if (expected == Op::hello)
        return seq == 0 && p.payload == 0;
    if (!seq)
        return false;
    if (expected == Op::audio)
        return seq >= 3 && p.payload == sizeof(Audio) && p.audio.queued <= Audio::capacity;
    if (expected == Op::clear)
        return seq >= 3 && p.payload == sizeof(Clear) && p.clear.valid();
    if (expected == Op::ui)
        return seq >= 4 && p.payload && p.payload <= maxUiDraws * sizeof(UiBatch) &&
               p.payload % sizeof(UiBatch) == 0;
    if (expected == Op::swap)
        return seq >= 4 && p.payload == sizeof(Swap) && p.swap.phase <= Phase::story && p.swap.stop <= 1 &&
               p.swap.input.valid() && p.swap.camera <= 1 && p.swap.sceneCamera.valid() &&
               p.swap.capabilities.valid() && (!p.swap.camera || p.swap.phase == Phase::story) &&
               p.swap.inputLeadUs <= maxInputLeadUs && (!p.swap.inputLeadUs || (p.swap.camera && !p.swap.stop)) &&
               (p.swap.input.look.empty() || (p.swap.camera && !p.swap.stop)) &&
               (p.swap.input.kind == InputKind::none ||
                (!p.swap.stop &&
                 (p.swap.input.kind == InputKind::advanceTitle
                      ? p.swap.phase == Phase::title
                      : p.swap.phase >= Phase::menu ||
                            (p.swap.phase == Phase::title && p.swap.input.kind == InputKind::motion))));
    if (expected == Op::intro)
        return seq == 2 && p.payload == sizeof(Intro) && p.intro.width == 1280 && p.intro.height == 720 &&
               p.intro.muted <= 1 && (p.intro.completedFrames == 0 || p.intro.completedFrames == 220);
    if (expected == Op::probe)
        return p.payload == sizeof(Probe);
    if (expected == Op::format)
        return p.payload == sizeof(Format) && p.format.valid() && p.supported <= 1;
    if (expected == Op::done || expected == Op::present)
        return p.payload == 0;
    auto& f = p.frame;
    if (expected != Op::draw || p.payload != sizeof(Frame) || f.w != width || f.h != height || !f.resource ||
        f.epoch != frameNumber(seq))
        return false;
    for (auto index : f.indices)
        if (index >= 12)
            return false;
    for (auto& v : f.vertices) {
        if (!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.z) || !std::isfinite(v.u) ||
            !std::isfinite(v.v))
            return false;
    }
    return true;
}
} // namespace wire
