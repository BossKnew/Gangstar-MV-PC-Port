#include "guest/settings_overlay.hpp"
#include "mac/menu_font.hpp"
#include <objidl.h>
#include <gdiplus.h>
#include <vector>

namespace guest {
namespace {
using Settings = input::Settings;
using Batch = wire::UiBatch;
using Vertex = wire::ClipVertex;

// All positions, outlines and hit boxes stay on the 1280 x 720 logical grid.
enum Label {
    tab,
    selected,
    vsync,
    resolution,
    on,
    off,
    syncEnglish,
    fpsLimit,
    fps30,
    fps60,
    onEnglish,
    offEnglish,
    aa,
    msaa,
    smaa,
    af,
    x4,
    x8,
    x16,
    disabledAA,
    sr,
    activeSr,
    fsr,
    upscalingQuality,
    activeQuality,
    xess,
    quality,
    balanced,
    performance,
    activeFG,
    activeMultiplier,
    x2,
    x3,
    x5,
    x6,
    fg,
    frameMultiplier,
    reflections,
    dynamicShadows,
    bloom,
    ssao,
    dayNightLighting,
    npcDensity,
    drawDistance,
    fog,
    original,
    one,
    two,
    three,
    four,
    orange,
    gray,
    count
};
constexpr Label methods[]{offEnglish, fsr, offEnglish, xess};
static_assert(std::size(methods) == std::size(wire::providerNames));
constexpr unsigned cellW = 344, cellH = 52;
// Two columns keep a 3x sheet within both the texture and the IPC limits.
constexpr unsigned columns = 2, rows = (count + columns - 1) / columns;
constexpr unsigned atlasW = columns * cellW, atlasH = rows * cellH;
static_assert(atlasW * TextScale::maximum <= 4096 && atlasH * TextScale::maximum <= 4096);
static_assert(atlasW * atlasH * 4 * TextScale::maximum * TextScale::maximum <= wire::imageCapacity);
constexpr unsigned atlasId = UINT32_MAX - 1; // UINT32_MAX is the guest's untextured draw.

// Each pack entry contains one TrueType face. Keep the data private to this
// collection and alive until the last outline has been rasterized. Several
// language subsets have the same family name, so load them separately.
struct MenuFont {
    std::vector<uint8_t> bytes;
    Gdiplus::PrivateFontCollection collection;
    Gdiplus::FontFamily face;

    MenuFont(const mac::DatReader& pack, unsigned id) {
        auto entry = pack.read(id);
        if (!entry || entry->bytes.size() < 12 || entry->bytes[0] != 1 || entry->bytes[1] != 3 ||
            entry->bytes[2] != 3 || entry->bytes[3] != 4)
            throw std::runtime_error("Missing original menu font " + std::to_string(id));
        bytes.assign(entry->bytes.begin(), entry->bytes.end());
        // The pack adds 1, 2, 3, 4 to the first four bytes of each resource.
        for (unsigned i = 0; i != 4; ++i)
            bytes[i] -= static_cast<uint8_t>(i + 1);
        int n = 0;
        if (collection.AddMemoryFont(bytes.data(), static_cast<int>(bytes.size())) != Gdiplus::Ok ||
            collection.GetFamilies(1, &face, &n) != Gdiplus::Ok || n != 1)
            throw std::runtime_error("Cannot load original menu font " + std::to_string(id));
    }
};

std::vector<uint8_t> makeAtlas(const mac::DatReader& pack, bool chinese, TextScale density) {
    using namespace Gdiplus;
    struct Runtime {
        ULONG_PTR token{};
        Runtime() {
            GdiplusStartupInput input;
            if (GdiplusStartup(&token, &input, nullptr) != Ok)
                throw std::runtime_error("Settings font initialization failed");
        }
        ~Runtime() { GdiplusShutdown(token); }
    } runtime;
    const auto width = density.extent(atlasW), height = density.extent(atlasH);
    std::vector<uint8_t> pixels(size_t(width) * height * 4);
    Bitmap surface(width, height, width * 4, PixelFormat32bppPARGB, pixels.data());
    Graphics g(&surface);
    if (g.ScaleTransform(float(width) / atlasW, float(height) / atlasH) != Ok)
        throw std::runtime_error("Settings atlas transform failed");
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    const MenuFont latin(pack, mac::latinFont);
    constexpr ARGB white = 0xffffffff, cyan = 0xff45d9f3, muted = 0xffbebebe, black = 0xff080808;
    auto centerX = [](Label slot) { return cellW * (float(slot % columns) + .5f); };
    auto centerY = [](Label slot) { return cellH * (float(slot / columns) + .5f); };
    auto text = [&](Label slot, const wchar_t* value, ARGB ink, ARGB edge = 0, const MenuFont* font = nullptr,
                    float dx = 0) {
        GraphicsPath path;
        const auto& face = font ? font->face : latin.face;
        if (path.AddString(value, -1, &face, FontStyleRegular, 27.f, PointF{},
                           StringFormat::GenericTypographic()) != Ok)
            throw std::runtime_error("Settings label unavailable");
        RectF bounds;
        path.GetBounds(&bounds);
        Matrix m;
        m.Translate(centerX(slot) + dx - bounds.X - bounds.Width / 2,
                    centerY(slot) - bounds.Y - bounds.Height / 2);
        path.Transform(&m);
        if (edge) {
            Pen pen(Color(edge), 4.f);
            pen.SetLineJoin(LineJoinRound);
            g.DrawPath(&pen, &path);
        }
        SolidBrush brush{Color(ink)};
        g.FillPath(&brush, &path);
    };
    text(tab, L"GRAPHICS", white);
    text(selected, L"GRAPHICS", white, 0xff032d43);
    text(syncEnglish, L"Vertical Sync", cyan, black);
    text(fpsLimit, L"FPS Limit", cyan, black);
    text(fps30, L"30", white);
    text(fps60, L"60", white);
    text(onEnglish, L"ON", white);
    for (const auto i : {wire::Off, wire::FSR, wire::XeSS}) {
        const std::string_view name = wire::providerNames[i];
        text(methods[i], std::wstring(name.begin(), name.end()).c_str(), white);
    }
    if (chinese) {
        // The Chinese subset lacks three characters. Use the corresponding
        // CJK glyphs from the same app's Japanese and Unifont resources.
        const MenuFont zh(pack, mac::chineseFont), jp(pack, 2366), unifont(pack, 893);
        text(vsync, L"垂", cyan, black, &jp, -40.5f);
        text(vsync, L"直同步", cyan, black, &zh, 13.5f);
        text(resolution, L"屏幕分", cyan, black, &zh, -27);
        text(resolution, L"辨", cyan, black, &unifont, 27);
        text(resolution, L"率", cyan, black, &jp, 54);
        text(on, L"开", white, 0, &zh);
        text(off, L"关", white, 0, &zh);
    }
    text(aa, L"Anti-Aliasing", cyan, black);
    text(msaa, L"MSAA", white);
    text(smaa, L"SMAA", white);
    text(af, L"Anisotropic Filtering", cyan, black);
    text(x4, L"4×", white);
    text(x8, L"8×", white);
    text(x16, L"16×", white);
    text(disabledAA, L"Anti-Aliasing", muted, black);
    text(sr, L"Super Resolution", muted, black);
    text(activeSr, L"Super Resolution", cyan, black);
    text(activeQuality, L"Upscaling Quality", cyan, black);
    text(quality, L"Quality", white);
    text(balanced, L"Balanced", white);
    text(performance, L"Performance", white);
    text(activeFG, L"Frame Generation", cyan, black);
    text(activeMultiplier, L"Frame Multiplier", cyan, black);
    text(x2, L"2×", white);
    text(x3, L"3×", white);
    text(x5, L"5×", white);
    text(x6, L"6×", white);
    text(upscalingQuality, L"Upscaling Quality", muted, black);
    text(fg, L"Frame Generation", muted, black);
    text(frameMultiplier, L"Frame Multiplier", muted, black);
    text(reflections, L"Enhanced Reflections", cyan, black);
    text(dynamicShadows, L"Dynamic Shadows", cyan, black);
    text(bloom, L"Bloom", cyan, black);
    text(ssao, L"SSAO", cyan, black);
    text(dayNightLighting, L"Day & Night Lighting", cyan, black);
    text(npcDensity, L"NPC Density", cyan, black);
    text(drawDistance, L"Draw Distance", cyan, black);
    text(fog, L"Fog Effects", cyan, black);
    text(original, L"Original", white);
    text(one, L"1/4", white, 0xff000000);
    text(two, L"2/4", white, 0xff000000);
    text(three, L"3/4", white, 0xff000000);
    text(four, L"4/4", white, 0xff000000);
    for (auto slot : {orange, gray}) {
        const float cx = centerX(slot), y = centerY(slot);
        const PointF points[] = {
            {cx - 120, y - 21}, {cx + 131, y - 21}, {cx + 121, y + 21}, {cx - 130, y + 21}};
        LinearGradientBrush fill(PointF(cx - 126, y), PointF(cx + 126, y),
                                 Color(slot == orange ? 0xffc53200 : 0xff383838),
                                 Color(slot == orange ? 0xffff6900 : 0xff616161));
        Pen rim(Color(slot == orange ? white : 0xff929292), 3.5f);
        rim.SetLineJoin(LineJoinRound);
        g.FillPolygon(&fill, points, 4);
        g.DrawPolygon(&rim, points, 4);
    }
    g.Flush(FlushIntentionSync);
    return pixels;
}

float screenX(const Vertex& v) {
    return 640.f * (1.f + v.x / v.w);
}
float screenY(const Vertex& v) {
    return 360.f * (1.f - v.y / v.w);
}

void quad(Batch& b, float x, float y, float w, float h, float u0, float v0, float u1, float v1,
          uint32_t color = 0xffffffff) {
    const auto base = b.vertexCount;
    for (unsigned i = 0; i < 4; ++i) {
        const float px = x + (i & 1 ? w : 0), py = y + (i & 2 ? h : 0);
        b.vertices.at(b.vertexCount++) = {px / 640.f - 1,  1 - py / 360.f,  0,    1,
                                          i & 1 ? u1 : u0, i & 2 ? v1 : v0, color};
    }
    for (unsigned i : {0u, 1u, 2u, 2u, 1u, 3u})
        b.indices.at(b.indexCount++) = static_cast<uint16_t>(base + i);
}

Batch layer(const Batch& src, unsigned id, unsigned revision, unsigned width, unsigned height) {
    Batch out{};
    out.mode = 4;
    out.texture = id;
    out.revision = revision;
    out.w = width;
    out.h = height;
    out.x1 = src.x1;
    out.y1 = src.y1;
    out.format = wire::ImageFormat::bgra;
    out.writeMask = 15;
    out.linear = 1;
    return out;
}
void labelQuad(Batch& labels, Label item, float y, float x = Settings::center, uint32_t color = 0xffffffff) {
    const unsigned col = item % columns, row = item / columns;
    quad(labels, x - cellW / 2.f, y - cellH / 2.f, cellW, cellH, float(col) / columns, float(row) / rows,
         float(col + 1) / columns, float(row + 1) / rows, color);
}

// In the original Simplified Chinese resolution heading, the final two
// glyphs are missing. Recognize the three full-width characters followed by
// two tiny fallback boxes, leaving other language layouts untouched.
bool brokenHeading(const Batch& b) {
    if (b.vertexCount < 40 || std::abs(screenY(b.vertices[0]) - 187) > 3)
        return false;
    for (unsigned i = 0; i < 5; ++i) {
        const auto& v = b.vertices[i * 4];
        const float width = screenX(b.vertices[i * 4 + 1]) - screenX(v);
        if (std::abs(width - (i < 3 ? 32.f : 11.f)) > 1 || std::abs(screenY(v) - 187) > 5)
            return false;
    }
    return true;
}

void shiftY(std::span<Vertex> vertices, float pixels) {
    for (auto& v : vertices)
        v.y -= pixels * v.w / 360.f;
}

void positionVideoWidgets(Batch& b, bool font) {
    // Each native frame, gradient, shadow or pair of arrows has its own
    // strip. Text shares batches with other rows, the sidebar and Back.
    if (!font && b.mode != 5)
        return;
    const unsigned stride = font ? 4 : b.vertexCount;
    for (unsigned i = 0; i + stride <= b.vertexCount; i += stride) {
        const auto& first = b.vertices[i];
        if (screenX(first) <= 500)
            continue;
        const float y = font ? (screenY(first) + screenY(b.vertices[i + 2])) * .5f : screenY(first);
        for (auto [nativeY, displayY] : Settings::videoWidgets) {
            constexpr float nativeTitleGap = 55;
            const bool heading = font && std::abs(y - (nativeY - nativeTitleGap)) <= 18;
            if (!heading && std::abs(y - nativeY) > 36)
                continue;
            const float dy = float(displayY) - nativeY + (heading ? nativeTitleGap - Settings::titleGap : 0);
            shiftY(std::span(b.vertices).subspan(i, stride), dy);
            break;
        }
    }
}
} // namespace

void SettingsOverlay::alignSlider(Batch& b) {
    using Format = wire::ImageFormat;
    const auto& first = b.vertices[0];
    const bool solid = b.format == Format::alpha && b.w == 4 && b.h == 4;
    // The 1.0.0 volume and sensitivity widgets draw two 20px end caps,
    // then a shorter white strip. Use the cap centers for both layers and
    // snap to the logical grid before the renderer scales to the display.
    if (solid && b.mode == 5 && b.vertexCount == 23 && first.color == 0xffffffff &&
        std::abs(screenX(b.vertices[1]) - screenX(first) - 436.f) < 1 &&
        std::abs(screenY(b.vertices[20]) - screenY(first) - 17.15f) < .5f) {
        sliderLeft = screenX(first);
        sliderY = std::round(screenY(first)) + 10;
        thumbShift = 0;
        const float width = screenX(b.vertices[1]) - sliderLeft;
        b.mode = 4;
        b.vertexCount = b.indexCount = 0;
        quad(b, sliderLeft, sliderY - 10, width, 20, 0, 0, 0, 0);
        return;
    }
    if (!sliderY)
        return;
    if (b.mode == 5 && b.format == Format::bgra && b.w == 512 && b.h == 512 && b.vertexCount == 9 &&
        std::abs(screenY(first) - sliderY) < 10 && std::abs(first.v - .0238f) < .001f) {
        // The original stretches the left curve with the volume. Keep a
        // constant inset while retaining its gradient and live fill extent.
        const float end = screenX(b.vertices[1]);
        const float u0 = b.vertices[2].u, u1 = b.vertices[1].u;
        const float v0 = first.v, v1 = b.vertices[7].v;
        const auto color = first.color;
        constexpr int radius = 7;
        b.vertexCount = b.indexCount = 0;
        for (int i = -radius; i <= radius; ++i) {
            const float dy = float(i);
            const float x = sliderLeft - std::sqrt(radius * radius - dy * dy);
            const float v = std::lerp(v0, v1, (dy + radius) / (2 * radius));
            for (bool right : {false, true}) {
                b.indices[b.indexCount++] = static_cast<uint16_t>(b.vertexCount);
                b.vertices[b.vertexCount++] = {
                    (right ? end : x) / 640 - 1, 1 - (sliderY + dy) / 360, 0, 1, right ? u1 : u0, v, color};
            }
        }
    } else if (solid && b.mode == 3 && (b.vertexCount == 13 || b.vertexCount == 7 || b.vertexCount == 21) &&
               std::abs(screenX(first) - sliderLeft) < 4 && std::abs(screenY(first) - sliderY) < 12) {
        // The two shadow strokes and thin outline otherwise cross the fill.
        b.writeMask = 0;
    } else if (b.mode == 5 && b.format == Format::bgra && b.w == 64 && b.h == 64 &&
               std::abs(screenY(first) - sliderY) < 24 && (b.vertexCount == 5 || b.vertexCount == 51)) {
        // Translate the thumb and its shading together. Leave X to the game.
        if (b.vertexCount == 5)
            thumbShift = sliderY - (screenY(first) + screenY(b.vertices[2])) * .5f;
        shiftY(std::span(b.vertices).first(b.vertexCount), thumbShift);
        if (b.vertexCount == 51)
            sliderY = 0;
    } else {
        sliderY = 0;
    }
}

void SettingsOverlay::controls(const Batch& sheet, const Settings& s, bool chinese, TextScale next,
                               const DrawUi& submit) {
    const bool upload = !atlasRevision || next != density || (chinese && !chineseReady);
    density = next;
    if (upload)
        ++atlasRevision;
    auto labels = layer(sheet, atlasId, atlasRevision, density.extent(atlasW), density.extent(atlasH));
    labels.blend = 4; // ONE, ONE_MINUS_SRC_ALPHA
    auto arrows = layer(sheet, arrowTexture, arrowRevision, 1024, 1024);
    auto label = [&](Label item, float y, float x = Settings::center) { labelQuad(labels, item, y, x); };
    // These are the two glyphs used by the original video and controls
    // panels, on the same 1024-square sheet as the sidebar's shadow.
    auto row = [&](unsigned index, Label title, Label value) {
        const float y = float(Settings::rowY[index]);
        const bool active = !s.graphics || s.active(index);
        label(title, y - Settings::titleGap);
        label(active ? orange : gray, y);
        labelQuad(labels, value, y - 2, Settings::center, active ? 0xffffffff : 0xffbebebe);
        const auto tint = s.graphics && !s.enabled(index) ? 0xce969696u : 0xffffffffu;
        quad(arrows, Settings::left - 17.25f, y - 25.7f, 34.5f, 51.4f, .519f, .652f, .561f, .714f, tint);
        quad(arrows, Settings::right - 15.f, y - 25.7f, 40.3f, 51.4f, .561f, .652f, .610f, .714f, tint);
    };
    const bool highlight = s.graphics || s.pressed == Settings::Action::graphics;
    label(highlight ? selected : tab, std::round(tabY + motionY),
          std::round(tabX - (highlight ? 94.f : 116.f) + motionX));
    if (s.video()) {
        if (chinese) {
            label(resolution, float(Settings::rowY[1] - Settings::titleGap));
            row(0, vsync, s.pendingSync ? on : off);
        } else
            row(0, syncEnglish, s.pendingSync ? onEnglish : offEnglish);
        row(3, fpsLimit, s.pendingFps == 30 ? fps30 : fps60);
    }
    if (s.graphics) {
        const auto& enhancements = s.options.enhancements;
        if (s.page == Settings::upscaling) {
            static constexpr Label presets[]{quality, balanced, performance};
            static constexpr Label multiples[]{x2, x3, x4, x5, x6};
            static_assert(std::size(presets) == wire::Graphics::qualityModes.size());
            row(0, s.active(0) ? activeSr : sr, methods[s.options.sr]);
            row(1, s.active(1) ? activeQuality : upscalingQuality, presets[s.options.quality - 1]);
            row(2, s.active(2) ? activeFG : fg, methods[s.options.fg]);
            row(3, s.active(3) ? activeMultiplier : frameMultiplier,
                s.active(3) ? multiples[s.options.multiplier - 2] : offEnglish);
        } else if (s.page == Settings::effects) {
            using AA = wire::AntiAliasing;
            const auto mode = s.options.aa;
            const auto level = s.options.anisotropy;
            const auto method = mode == AA::msaa ? msaa : smaa;
            row(0, s.active(0) ? aa : disabledAA,
                s.active(0) ? (mode == AA::off ? offEnglish : method) : methods[s.options.upscale()]);
            const auto multiplier = level == 4 ? x4 : level == 8 ? x8 : x16;
            row(1, af, level == wire::Graphics::afOff ? offEnglish : multiplier);
            row(2, reflections, enhancements.reflections ? onEnglish : offEnglish);
            row(3, dynamicShadows, enhancements.dynamicShadows ? onEnglish : offEnglish);
        } else if (s.page == Settings::world) {
            static constexpr Label scales[]{original, x2, x3, x4};
            static_assert(std::size(scales) == wire::Enhancements::scaleLevels.size());
            row(0, npcDensity, scales[unsigned(enhancements.npcDensity - 1)]);
            row(1, drawDistance, scales[unsigned(enhancements.drawDistance - 1)]);
            row(2, fog, enhancements.fog ? onEnglish : offEnglish);
            row(3, dayNightLighting, enhancements.dayNightLighting ? onEnglish : offEnglish);
        } else if (s.page == Settings::post) {
            row(0, bloom, enhancements.bloom ? onEnglish : offEnglish);
            row(1, ssao, enhancements.ssao ? onEnglish : offEnglish);
        }
        // Match the native keyboard page selector, including the asymmetric
        // drop shadows in its two atlas rectangles.
        constexpr float y = Settings::pagerY;
        constexpr float v0 = 667.323f / 1024, v1 = 731.511f / 1024, split = 574.696f / 1024;
        quad(arrows, Settings::pagerLeft - 11.107f, y - 16.440f, 22.490f, 33.377f, 531.446f / 1024, v0, split,
             v1);
        quad(arrows, Settings::pagerRight - 12.638f, y - 15.935f, 26.195f, 33.377f, split, v0,
             625.072f / 1024, v1);
        static constexpr Label numbers[]{one, two, three, four};
        static_assert(std::size(numbers) == Settings::pageCount);
        label(numbers[s.page], y - 1, Settings::pagerCenter);
    }
    if (arrows.indexCount)
        submit(arrows, {});
    if (upload) {
        const auto pixels = makeAtlas(pack, chinese, density);
        labels.dataBytes = static_cast<uint32_t>(pixels.size());
        submit(labels, pixels);
        chineseReady = chinese;
    } else
        submit(labels, {});
}

void SettingsOverlay::draw(Batch& b, std::span<const uint8_t> bytes, const Settings& s, float cursorOffset,
                           wire::Display display, const DrawUi& submit) {
    using Format = wire::ImageFormat;
    // The 1.0.0 sidebar emits a shadow, fill and rim per tab. Repeat the
    // fourth tab one row below, aligned with the sloping left-hand stack.
    const auto& first = b.vertices[0];
    const float y = screenY(first);
    const bool strip = b.mode == 5 && b.format == Format::bgra;
    const auto shadowCorner = [](const Vertex& v) {
        return std::abs(v.u - .549f) < .002f && std::abs(v.v - .936f) < .002f;
    };
    const bool tabShadow = strip && b.w == 1024 && b.vertexCount == 5 && shadowCorner(first);
    // Controls opens a different menu, so its tab never remains selected in
    // this stack. Its live X carries the entire OPTIONS entry animation,
    // independent of the extra travel on the active Sound/General/Video tab.
    if (tabShadow && std::abs(y - 210) < 3)
        sidebarX = screenX(b.vertices[1]);
    const bool shadow = tabShadow && std::abs(y - 389) < 3;
    const bool fill = strip && b.w == 512 && std::abs(y - 381) < 3 && b.vertexCount == 45;
    const bool rim = strip && b.w == 1024 && std::abs(y - 381) < 3 && b.vertexCount == 203;
    const bool duplicate = shadow || fill || rim;
    const bool font = b.format == Format::alpha && b.w >= 512 && b.mode == 4;
    // The pause map is also a four-vertex BGRA triangle list. Only the
    // pointer sprite on the sidebar sheet needs the VIDEO hit-test offset.
    const bool cursor = b.format == Format::bgra && b.mode == 4 && b.vertexCount == 4 &&
                        b.texture == arrowTexture && b.revision == arrowRevision &&
                        std::abs(first.u - .344f) < .002f && std::abs(first.v - .832f) < .002f;
    if (s.visible())
        activePanel = s.graphics ? s.panel : Settings::Panel::none;
    if (activePanel != Settings::Panel::none) {
        // Only the native panel's center controls are covered. Keep shared
        // uploads, the torn-paper backdrop, Back, title and software pointer.
        float minX = 1280, maxX = 0;
        for (unsigned i = 0; i < b.vertexCount; ++i) {
            const float x = screenX(b.vertices[i]);
            minX = std::min(minX, x);
            maxX = std::max(maxX, x);
        }
        if (s.graphics && minX > 500 && !cursor) {
            if (bytes.empty())
                return;
            b.writeMask = 0; // Retain the texture revision for later native draws.
        }
        const float activeY = activePanel == Settings::Panel::sound     ? 148.f
                              : activePanel == Settings::Panel::general ? 328.f
                                                                        : 418.f;
        // The first shadow shares a strip with Back and, during the exit,
        // the panel border. Only its last six vertices belong to the tab.
        const unsigned tail = b.vertexCount > 6 ? b.vertexCount - 6 : 0;
        const bool firstTab = strip && activeY == 148 && tail && shadowCorner(b.vertices[tail]) &&
                              std::abs(screenY(b.vertices[tail]) - 119.f) < 3;
        const bool selectedStrip = strip && maxX < 460 && std::abs(y - activeY) < 42;
        if (selectedStrip || firstTab) {
            for (unsigned i = firstTab ? tail : 0u; i < b.vertexCount; ++i)
                b.vertices[i].x -= 61.5f * b.vertices[i].w / 640.f;
        }
        if (s.graphics && font) {
            // The selected text drifts a few pixels in the original menu.
            // Transfer that motion to GRAPHICS and return the old caption
            // to its idle anchor. Labels can span multiple font batches.
            float rightEdge = 0, top = 720, bottom = 0;
            auto activeGlyph = [&](unsigned i) {
                const float cy = (screenY(b.vertices[i]) + screenY(b.vertices[i + 2])) * .5f;
                return screenX(b.vertices[i]) < 500 && std::abs(cy - activeY) < 30;
            };
            for (unsigned i = 0; i + 3 < b.vertexCount; i += 4) {
                if (!activeGlyph(i) || (b.vertices[i].color & 0xffffff) != 0xffffff)
                    continue;
                top = std::min(top, screenY(b.vertices[i]));
                bottom = std::max(bottom, screenY(b.vertices[i + 2]));
                rightEdge = std::max(rightEdge, screenX(b.vertices[i + 1]));
            }
            if (rightEdge > 0) {
                const float rowX = activeY == 148 ? 17.5f : activeY == 328 ? -17.5f : -35.f;
                const float idleRight = sidebarX + rowX - (bottom - top > 24 ? 54 : 52);
                motionX = std::clamp(std::round(rightEdge - idleRight - 83), 0.f, 5.f);
                motionY = std::clamp(std::round((top + bottom) * .5f - activeY + 2), 0.f, 5.f);
            }
            for (unsigned i = 0; i + 3 < b.vertexCount; i += 4) {
                const bool right = screenX(b.vertices[i]) > 500;
                const bool active = activeGlyph(i);
                for (unsigned j = i; j < i + 4; ++j) {
                    auto& v = b.vertices[j];
                    if (right || (active && (v.color & 0xffffff) != 0xffffff))
                        v.color = 0;
                    else if (active) {
                        v.x -= (83.f + motionX) * v.w / 640.f;
                        v.y += motionY * v.w / 360.f;
                    }
                }
            }
        }
    } else {
        motionX = motionY = 0;
    }
    if (pendingLabels && s.visible() && (font || cursor)) {
        pendingLabels = false;
        const bool chinese = s.video() && font && brokenHeading(b);
        if (chinese)
            for (unsigned i = 0; i < 40; ++i)
                b.vertices[i].color = 0;
        controls(b, s, chinese, TextScale::forDisplay(display), submit);
    }
    // Recognize the original localized heading before moving any glyphs.
    if (cursor && cursorOffset)
        shiftY(std::span(b.vertices).first(b.vertexCount), cursorOffset);
    else if (s.video())
        positionVideoWidgets(b, font);
    submit(b, bytes);
    if (!duplicate)
        return;
    if (shadow) {
        sawTab = true;
        // The fourth tab is present. Queue its labels once even if the
        // renderer batches the final rim differently during a transition.
        pendingLabels = s.visible();
        const bool highlight =
            activePanel != Settings::Panel::none || s.pressed == Settings::Action::graphics;
        selection = highlight ? (selection == 0 ? .25f : 1.f) : 0.f;
        tabX = sidebarX - 52.5f + 61.5f * selection;
        tabY = y + Settings::spacing + 26.6f;
        tabOffset = tabX - screenX(b.vertices[1]);
        arrowTexture = b.texture;
        arrowRevision = b.revision;
    }
    b.dataBytes = 0;
    for (unsigned i = 0; i < b.vertexCount; ++i) {
        auto& v = b.vertices[i];
        v.x += tabOffset * v.w / 640.f;
        v.y -= Settings::spacing * v.w / 360.f;
    }
    submit(b, {});
}
} // namespace guest
