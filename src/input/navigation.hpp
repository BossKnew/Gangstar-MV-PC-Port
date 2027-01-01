#pragma once
#include "input/settings.hpp"
#include <string_view>

namespace input {
enum class Page { main, settings, info, confirm, dialogue, other };

// The IPC phase only moves forward. After a game has started, the pause map
// and the rebuilt front end both run in the story phase. The shared IGMenu
// sidebar cannot distinguish them, but the native panel widgets can.
struct MenuState {
    Page page = Page::main;
    bool frontEnd = false, confirmYes = false;

    void observe(std::string_view name, Settings& settings) {
        using Panel = Settings::Panel;
        if (name == "widgetMainMenu.btnMain%d" || name == "widgetMapLegend.btnLegend") {
            frontEnd = name == "widgetMainMenu.btnMain%d";
            page = Page::main;
            settings.show(Panel::none);
            return;
        }
        if (name == "widgetAchievements.content.anim.btnScroll.entry%d.txtTitle") {
            page = Page::info;
            settings.show(Panel::none);
            return;
        }
        if (name == "widgetConfirm") {
            page = Page::confirm;
            return;
        }
        if (page == Page::confirm && (name == "widgetConfirm.btnYes" || name == "widgetConfirm.btnNo")) {
            // The game may rebuild Main before terminate: reads the answer.
            confirmYes = name == "widgetConfirm.btnYes";
            if (!confirmYes)
                page = Page::main;
            return;
        }
        // A panel can arrive before the shared sidebar, or immediately
        // after a confirmation. Controls opens its own two-tab submenu.
        if (name == "widgetVolumes.txtSFX" || name == "widgetVolumes.txtMusic")
            settings.show(Panel::sound);
        else if (name == "widgetScreenResolution.txtTitle" ||
                 name == "widgetScreenResolution.txtTitleFullScrean")
            settings.show(Panel::video);
        else if (name == "widgetLanguage.txtTitle" || name == "widgetGameSetting.txtTitle")
            settings.show(Panel::general);
        else if (name == "widgetActionKeyTitle.titleAction" || name == "widgetMouseSencitivity.Title")
            settings.show(Panel::controls);
        else
            return;
        page = Page::settings;
    }
};

// Check the page and the button state at dispatch time, since the queue can
// outlive a page transition. Positions are on the 1280 x 720 menu canvas.
inline wire::Input mainMenuPointer(wire::Input e, bool leftDown, bool rightDown) {
    using Kind = wire::InputKind;
    const bool live = e.x >= 1120 && e.y < 144;
    const bool moreGames = e.x >= 1040 && e.y >= 496;
    // A press on an offline link never reaches the game. Swallow its matching
    // release even if the pointer has moved over a different button.
    if ((e.kind == Kind::release && !leftDown) || (e.kind == Kind::rightRelease && !rightDown))
        e.kind = Kind::motion;
    if (live || moreGames) {
        if (e.kind == Kind::press || e.kind == Kind::rightPress)
            e.kind = Kind::motion;
        // Finish a drag that began elsewhere over the inert menu background.
        // Dropping the release would leave the original mouse button held.
        if (leftDown || rightDown) {
            e.x = 640;
            e.y = 360;
        }
    }
    return e;
}

// This build has a software pointer but no keyboard focus traversal. Mirror
// the 1280x720 layout. Original Cocoa controls still perform hit testing.
class Navigation {
    using Kind = wire::InputKind;
    unsigned row = 0, confirm = 0, cx = 0, cy = 0;
    Page current = Page::main;

  public:
    void cancel() { confirm = 0; }
    wire::Input translate(wire::Input e, Page page, bool canContinue = false,
                          const Settings& settings = Settings{}) {
        if (e.kind == Kind::reset) {
            cancel();
            return e;
        }
        if (current != page) {
            current = page;
            row = page == Page::confirm ? 1u : 0u; // Default to No.
        }
        if (e.kind == Kind::none)
            return e;
        const bool main = page == Page::main, dialog = page == Page::dialogue;
        const bool panel = page == Page::settings || page == Page::info;
        const bool prompt = page == Page::confirm;
        const bool options = page == Page::settings;
        const unsigned base = main ? (canContinue ? 280u : 365u) : options ? Settings::sidebarY : 165u;
        const unsigned spacing = main ? 85u : Settings::spacing;
        const unsigned tabs = options               ? (settings.panel == Settings::Panel::controls ? 2u : 5u)
                              : prompt              ? 2u
                              : main && canContinue ? 5u
                                                    : 4u;
        const bool graphics = options && settings.graphics;
        const bool video = options && settings.video();
        // Keep the pager in a fixed focus slot and skip locked controls.
        const unsigned count = tabs + (graphics || video ? Settings::maxRows + 1 : 0u);
        auto disabled = [&] {
            return graphics && row >= tabs && row < count - 1 && !settings.enabled(row - tabs);
        };
        if (row >= count || disabled())
            row = count - 1;
        auto focus = [&](Kind kind, bool right = true) -> wire::Input {
            if ((video || graphics) && row >= tabs) {
                if (row == count - 1) {
                    if (video)
                        return {kind, Settings::center, Settings::footerY};
                    return {kind, right ? Settings::pagerRight : Settings::pagerLeft, Settings::pagerY};
                }
                return {kind, right ? Settings::right : Settings::left, Settings::rowY[row - tabs]};
            }
            return {kind, prompt ? (row ? 745u : 530u) : 156u, prompt ? 401u : base + row * spacing};
        };
        if (e.kind == Kind::rightPress || e.kind == Kind::rightRelease)
            return e;
        if (e.kind == Kind::motion || e.kind == Kind::press || e.kind == Kind::release) {
            if ((main || panel) && e.x < (options ? 365u : 295u) && e.y + spacing / 2 >= base) {
                unsigned index = (e.y + spacing / 2 - base) / spacing;
                if (index < tabs)
                    row = index;
            }
            if (graphics) {
                const auto target = settings.hit(e.x, e.y);
                if (target == Settings::Action::page)
                    row = count - 1;
                else if (target != Settings::Action::none)
                    for (unsigned i = 0; i < Settings::maxRows; ++i)
                        if (target == settings.rowAction(i))
                            row = tabs + i;
            } else if (video) {
                if (settings.hit(e.x, e.y) == Settings::Action::apply)
                    row = count - 1;
                else if (Settings::within(e.x, Settings::left, 28) ||
                         Settings::within(e.x, Settings::right, 28)) {
                    for (unsigned i = 0; i < count - tabs - 1; ++i)
                        if (Settings::within(e.y, Settings::rowY[i], 28))
                            row = tabs + i;
                }
            }
            if (prompt && e.y >= 380 && e.y <= 429 && e.x >= 425 && e.x < 850)
                row = e.x < 640 ? 0u : 1u;
            return e;
        }
        const bool down = e.kind == Kind::keyDown;
        if (!down && confirm && e.code == confirm) {
            confirm = 0;
            return {Kind::release, cx, cy};
        }
        if (page == Page::other)
            return e;
        const bool back = (e.code == 41 || e.code == 42);
        const bool prev = e.code == 82 || e.code == 26 || (prompt && e.code == 80);
        const bool next = e.code == 81 || e.code == 22 || e.code == 43 || (prompt && e.code == 79);
        if (!dialog && (next || prev)) {
            if (!down || confirm)
                return {};
            do {
                row = (row + (prev ? count - 1 : 1)) % count;
            } while (disabled());
            return focus(Kind::motion);
        }
        const bool adjust = (graphics || video) && (e.code == 79 || e.code == 80);
        if (e.code == 40 || e.code == 44 || (back && (panel || prompt)) || adjust) {
            if (!down || confirm)
                return {};
            if (adjust && video && row == count - 1)
                return {};
            confirm = e.code;
            if (adjust && row < tabs) {
                row = tabs;
                while (disabled())
                    ++row;
            }
            const auto pos = focus(Kind::press, e.code != 80);
            cx = prompt && back ? 745u : dialog ? 1218u : back ? 54u : pos.x;
            cy = dialog ? 691u : back && !prompt ? 689u : pos.y;
            return {Kind::press, cx, cy};
        }
        return e;
    }
};
} // namespace input
