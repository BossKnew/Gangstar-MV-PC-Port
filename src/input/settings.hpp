#pragma once
#include "ipc/wire.hpp"
#include <string_view>

namespace input {
// All coordinates are on the original 1280 x 720 menu canvas, before DPI
// scaling. The renderer, mouse hit testing and keyboard share these anchors.
struct Settings {
    enum class Panel { none, sound, controls, general, video };
    enum class Sound { none, tab, arrow };
    enum class Action {
        none,
        block,
        graphics,
        vsync,
        fps,
        aa,
        af,
        sr,
        quality,
        fg,
        multiplier,
        reflections,
        dynamicShadows,
        bloom,
        npcDensity,
        drawDistance,
        fog,
        ssao,
        dayNightLighting,
        page,
        apply,
        tab
    };
    static constexpr unsigned upscaling = 0, effects = 1, world = 2, post = 3;
    static constexpr Action pages[][4] = {
        {Action::sr, Action::quality, Action::fg, Action::multiplier},
        {Action::aa, Action::af, Action::reflections, Action::dynamicShadows},
        {Action::npcDensity, Action::drawDistance, Action::fog, Action::dayNightLighting},
        {Action::bloom, Action::ssao},
    };
    static constexpr unsigned pageCount = std::size(pages), maxRows = std::size(pages[0]);
    static constexpr unsigned sidebarY = 148, spacing = 90, graphicsY = sidebarY + 4 * spacing;
    static constexpr unsigned left = 752, right = 1082, center = 916;
    // VIDEO and every GRAPHICS page share the original four row positions.
    static constexpr unsigned firstY = 196, pitch = 108, titleGap = 48;
    static constexpr unsigned rowY[] = {firstY, firstY + pitch, firstY + 2 * pitch, firstY + 3 * pitch};
    static_assert(std::size(rowY) == maxRows);
    static constexpr unsigned footerY = rowY[3] + 76;
    // The keyboard controls pager has its own anchors, independent of VIDEO's OK button.
    static constexpr unsigned pagerLeft = 856, pagerCenter = 932, pagerRight = 1010, pagerY = 600;
    // Resolution, Full Screen and OK still belong to the game's original widgets.
    struct VideoWidget {
        unsigned nativeY, displayY;
    };
    static constexpr VideoWidget videoWidgets[] = {{256, rowY[1]}, {396, rowY[2]}, {513, footerY}};
    Panel panel = Panel::none;
    wire::Graphics options{};
    bool graphics = false;
    unsigned page = upscaling;
    wire::Capabilities caps{};
    Action rowAction(unsigned index) const { return pages[page][index]; }
    bool active(unsigned index) const {
        switch (rowAction(index)) {
        case Action::none:
            return false;
        case Action::aa:
            return !options.upscale();
        case Action::sr:
            return caps.anySR();
        case Action::quality:
            return options.sr != 0;
        case Action::fg:
            return caps.anyFG();
        case Action::multiplier:
            return caps.maximum(options.fg) >= 2;
        default:
            return true;
        }
    }
    // A fixed 2x multiplier is in use, but has no other value to select.
    bool enabled(unsigned index) const {
        if (rowAction(index) == Action::multiplier)
            return caps.maximum(options.fg) > 2;
        return active(index);
    }
    bool pendingSync = true;
    unsigned pendingFps = 60;
    Action pressed = Action::none;
    bool forward = false;

    explicit Settings(wire::Graphics saved = {}) : options(saved) { resetVideo(); }
    void resetVideo() {
        pendingSync = options.vsync != 0;
        pendingFps = options.fpsLimit;
    }
    bool visible() const { return panel != Panel::none && panel != Panel::controls; }
    bool video() const { return !graphics && panel == Panel::video; }
    void leave() {
        graphics = false;
        page = upscaling;
        pressed = Action::none;
        resetVideo();
    }
    // The Controls button opens its own two-tab submenu. Observe the actual
    // widget being built, including when Back returns from that submenu.
    void observe(std::string_view name) {
        Panel next = panel;
        if (name == "widgetVolumes.txtSFX")
            next = Panel::sound;
        else if (name == "widgetScreenResolution.txtTitle")
            next = Panel::video;
        else if (name == "widgetLanguage.txtTitle" || name == "widgetGameSetting.txtTitle")
            next = Panel::general;
        else if (name == "widgetActionKeyTitle.titleAction" || name == "widgetMouseSencitivity.Title")
            next = Panel::controls;
        else if (name == "widgetMainMenu.btnMain%d" || name == "widgetMapLegend.btnLegend")
            next = Panel::none;
        if (next != panel) {
            leave();
            panel = next;
        }
    }
    static bool within(unsigned a, unsigned b, unsigned radius) { return a + radius >= b && a <= b + radius; }
    static unsigned videoPointerY(unsigned x, unsigned y) {
        if (x <= 500)
            return y;
        // Preserve the local position within each widget. Keep the gaps clear
        // of the original hit boxes even where a control used to be.
        constexpr unsigned radius = 36;
        for (auto [nativeY, displayY] : videoWidgets) {
            if (y < displayY - radius)
                return std::min(y, nativeY - radius);
            if (y <= displayY + radius)
                return y + nativeY - displayY;
        }
        return y;
    }
    Action hit(unsigned x, unsigned y) const {
        if (!visible())
            return Action::none;
        if (x <= (graphics ? 346u : 276u) && within(y, graphicsY, 25))
            return Action::graphics;
        if (graphics) {
            for (unsigned i = 0; i < 4; ++i)
                if (x <= 356 - i * 20 && within(y, sidebarY + spacing * i, 25))
                    return Action::tab;
            if (within(y, pagerY, 24) && (within(x, pagerLeft, 24) || within(x, pagerRight, 24)))
                return Action::page;
            if (within(x, left, 28) || within(x, right, 28)) {
                for (unsigned i = 0; i < maxRows; ++i)
                    if (enabled(i) && within(y, rowY[i], 28))
                        return rowAction(i);
            }
            // The native settings panel is still alive behind this tab.
            // Only its sidebar and Back button may receive clicks.
            if (x > 380)
                return Action::block;
        } else if (video()) {
            if (within(y, rowY[0], 28) && (within(x, left, 28) || within(x, right, 28)))
                return Action::vsync;
            if (within(y, rowY[3], 28) && (within(x, left, 28) || within(x, right, 28)))
                return Action::fps;
            if (within(x, center, 106) && within(y, footerY, 23))
                return Action::apply;
        }
        return Action::none;
    }
    Sound activate(Action action) {
        auto cycle = [&](auto& value, const auto& choices) {
            const auto index = std::ranges::find(choices, value) - choices.begin();
            value = choices[(index + (forward ? 1 : choices.size() - 1)) % choices.size()];
        };
        auto& enhancements = options.enhancements;
        switch (action) {
        case Action::graphics:
            graphics = true;
            page = upscaling;
            resetVideo();
            return Sound::tab;
        case Action::vsync:
            pendingSync = !pendingSync;
            break;
        case Action::fps:
            pendingFps = pendingFps == 60 ? 30 : 60;
            break;
        case Action::apply:
            options.vsync = pendingSync;
            options.fpsLimit = pendingFps;
            break;
        case Action::aa:
            cycle(options.aa, wire::Graphics::aaModes);
            break;
        case Action::af:
            cycle(options.anisotropy, wire::Graphics::afLevels);
            break;
        case Action::sr:
            do {
                options.sr = (options.sr + (forward ? 1 : 3)) % 4;
            } while (!caps.sr(options.sr));
            break;
        case Action::fg:
            do {
                options.fg = (options.fg + (forward ? 1 : 3)) % 4;
            } while (options.fg && !caps.maximum(options.fg));
            options.multiplier = 2;
            break;
        case Action::multiplier: {
            if (!enabled(3))
                return Sound::none;
            const auto n = caps.maximum(options.fg) - 1;
            options.multiplier = 2 + (options.multiplier - 2 + (forward ? 1 : n - 1)) % n;
        } break;
        case Action::quality:
            if (!options.sr)
                return Sound::none;
            cycle(options.quality, wire::Graphics::qualityModes);
            break;
        case Action::reflections:
            enhancements.reflections ^= 1;
            break;
        case Action::dynamicShadows:
            enhancements.dynamicShadows ^= 1;
            break;
        case Action::bloom:
            enhancements.bloom ^= 1;
            break;
        case Action::dayNightLighting:
            enhancements.dayNightLighting ^= 1;
            break;
        case Action::ssao:
            enhancements.ssao ^= 1;
            break;
        case Action::npcDensity:
            cycle(enhancements.npcDensity, wire::Enhancements::scaleLevels);
            break;
        case Action::drawDistance:
            cycle(enhancements.drawDistance, wire::Enhancements::scaleLevels);
            break;
        case Action::fog:
            enhancements.fog ^= 1;
            break;
        case Action::page:
            page = (page + (forward ? 1 : pageCount - 1)) % pageCount;
            break;
        case Action::tab:
            leave();
            return Sound::none;
        default:
            return Sound::none;
        }
        return graphics ? Sound::arrow : Sound::none;
    }
    // Native widgets receive their own clicks and play their own sounds.
    // Only report a sound for a completed GRAPHICS action.
    Sound handle(wire::Input& e) {
        using K = wire::InputKind;
        if (e.kind == K::reset)
            pressed = Action::none;
        if (e.kind != K::press && e.kind != K::release)
            return Sound::none;
        const auto target = hit(e.x, e.y);
        if (e.kind == K::press) {
            pressed = target;
            forward = e.x > center;
        }
        const auto action = pressed;
        auto sound = Sound::none;
        if (e.kind == K::release) {
            if (action == target && (forward == (e.x > center) || action == Action::apply))
                sound = activate(action);
            pressed = Action::none;
        }
        // Keep the game's software cursor in sync, even for a disabled row.
        if (action != Action::none && action != Action::tab && action != Action::apply)
            e.kind = K::motion;
        return sound;
    }
};
} // namespace input
