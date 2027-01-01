#include "input/keyboard.hpp"
#include "input/queue.hpp"
#include "input/navigation.hpp"
#include <utility>

int main() {
    using Kind = wire::InputKind;
    input::Queue q;
    if (q.take().kind != Kind::none)
        return 1;
    for (unsigned i = 0; i < 2000; ++i)
        q.pointer(Kind::motion, 0, 0, 640, 360);
    q.pointer(Kind::motion, 110, 182, 640, 360);
    q.pointer(Kind::press, 110, 182, 640, 360);
    q.pointer(Kind::motion, -30, 500, 640, 360);
    q.pointer(Kind::release, 70, 82, 640, 360);
    const auto move = q.take(), press = q.take(), drag = q.take(), up = q.take();
    if (move.kind != Kind::motion || move.x != 220 || move.y != 364 || press.kind != Kind::press ||
        press.x != 220 || press.y != 364 || drag.kind != Kind::motion || drag.x || drag.y != 719 ||
        up.kind != Kind::release || up.x != 140 || up.y != 164 || q.down || q.take().kind != Kind::none)
        return 2;
    for (unsigned vk = 0; vk < 256; vk++) {
        const auto scan = input::scancode(vk);
        if (!scan)
            continue;
        q.key(scan, true);
        q.key(scan, false);
        auto a = q.take(), b = q.take();
        if (!a.valid() || !b.valid() || a.kind != Kind::keyDown || b.kind != Kind::keyUp ||
            input::keyName(input::symbol(a.code)).empty() || b.code != scan)
            return 3;
        auto down = input::keyboard(scan, true), released = input::keyboard(scan, false);
        if (down[0] != 768 || released[0] != 769 || down[2] != 1 || released[2] || down[3] != scan ||
            !down[4] || down[4] != released[4] || released[6])
            return 4;
    }
    if (input::symbol(input::scancode(0x26)) != 0x40000052 || input::symbol(40) != 13 ||
        input::symbol(41) != 27 || input::symbol(44) != 32)
        return 5;
    q.key(40, true);
    q.pointer(Kind::press, 0, 0, 1280, 720);
    q.reset();
    q.pointer(Kind::release, 0, 0, 1280, 720);
    if (q.down || q.take().kind != Kind::reset || q.take().kind != Kind::none)
        return 6;
    for (int i = 0; i < 65; i++)
        q.key(40, i % 2 == 0);
    if (q.take().kind != Kind::reset || q.take().kind != Kind::none)
        return 7;
    wire::Packet p;
    wire::begin(p, wire::Op::swap, 4);
    p.swap.phase = wire::Phase::menu;
    for (auto e : {wire::Input{Kind::press, 1280, 0}, wire::Input{Kind::motion, 0, 720},
                   wire::Input{Kind::keyDown, 0, 0, 90}, wire::Input{Kind::keyUp, 1, 0, 44},
                   wire::Input{Kind::none, 0, 1}, wire::Input{static_cast<Kind>(999)}}) {
        p.swap.input = e;
        if (wire::valid(p, wire::Op::swap, 4))
            return 8;
    }
    p.swap.input = {Kind::press, 220, 365};
    if (!wire::valid(p, wire::Op::swap, 4))
        return 9;
    p.swap.stop = 1;
    if (wire::valid(p, wire::Op::swap, 4))
        return 10;
    p.swap.stop = 0;
    p.swap.phase = wire::Phase::loading;
    if (wire::valid(p, wire::Op::swap, 4))
        return 11;
    input::Navigation nav;
    using Page = input::Page;
    auto key = [&](unsigned scan, bool down = true) {
        return nav.translate({down ? Kind::keyDown : Kind::keyUp, 0, 0, scan}, Page::main);
    };
    if (key(81).y != 450 || key(81, false).kind != Kind::none || key(82).y != 365)
        return 12;
    if (key(82).y != 620 || key(81).y != 365 || key(40).kind != Kind::press ||
        nav.translate({Kind::keyUp, 0, 0, 40}, Page::other).kind != Kind::release)
        return 13;
    if (nav.translate({Kind::keyDown, 0, 0, 81}, Page::other).kind != Kind::keyDown)
        return 14;
    if (nav.translate({Kind::keyDown, 0, 0, 40}, Page::dialogue).x != 1218)
        return 15;
    nav.cancel();
    if (key(40, false).kind != Kind::none)
        return 16;
    if (nav.translate({Kind::keyDown, 0, 0, 41}, Page::settings).x != 54)
        return 17;
    if (nav.translate({Kind::keyUp, 0, 0, 41}, Page::main).kind != Kind::release)
        return 18;
    if (nav.translate({Kind::keyDown, 0, 0, 40}, Page::confirm).x != 745)
        return 19;
    // Losing focus between down and up must not accept an old confirmation.
    nav.translate({Kind::reset}, Page::confirm);
    if (nav.translate({Kind::keyUp, 0, 0, 40}, Page::confirm).kind != Kind::none ||
        nav.translate({Kind::keyDown, 0, 0, 80}, Page::confirm).x != 530 ||
        nav.translate({Kind::keyDown, 0, 0, 41}, Page::confirm).x != 745 ||
        nav.translate({Kind::keyUp, 0, 0, 41}, Page::main).kind != Kind::release)
        return 20;
    // Continue from the hovered row when changing devices. A second key
    // while Space is held must not generate another click.
    nav.translate({Kind::motion, 203, 535}, Page::main);
    if (key(input::scancode('W')).y != 450 || key(input::scancode('S')).y != 535 || key(43).y != 620 ||
        key(43).y != 365 || key(44).y != 365 || key(40).kind != Kind::none ||
        key(44, false).kind != Kind::release)
        return 21;
    q.pointer(Kind::motion, 853, 479, 854, 480);
    auto corner = q.take();
    if (corner.x != 1279 || corner.y != 719)
        return 22;
    constexpr wire::Display display{1920, 1080, 1};
    q.pointer(Kind::motion, 640, 384, 1280, 768);
    auto center = q.take();
    if (display.mouseX(center.x) != 960.f || display.mouseY(center.y) != 540.f ||
        display.mouseY(0) != 1080.f || display.mouseX(0) != 0.f)
        return 23;
    // A high-rate mouse must not fill the transition queue. Motion is
    // delivered on the same swap as a button/key, then consumed once.
    for (int i = 0; i < 1000; ++i)
        q.relative(2, -3);
    q.key(26, true);
    q.relative(-9, 13);
    auto look = q.take();
    if (look.kind != Kind::keyDown || look.look.dx != 1991 || look.look.dy != -2987 || !q.take().look.empty())
        return 24;
    p.swap = {wire::Phase::story, 0, look, 1};
    if (!wire::valid(p, wire::Op::swap, 4))
        return 25;
    p.swap.camera = 0;
    if (wire::valid(p, wire::Op::swap, 4))
        return 26;
    p.swap.camera = 1;
    p.swap.phase = wire::Phase::menu;
    if (wire::valid(p, wire::Op::swap, 4))
        return 27;
    p.swap.phase = wire::Phase::story;
    p.swap.input.look.dx = INT32_MIN;
    if (wire::valid(p, wire::Op::swap, 4))
        return 28;
    q.relative(5, -10);
    q.relative(INT32_MAX, INT32_MIN);
    auto capped = q.take();
    if (!capped.valid() || capped.look.dx != wire::Look::limit || capped.look.dy != -wire::Look::limit)
        return 29;
    q.relative(120, 130);
    q.reset();
    if (!q.take().look.empty() || !q.take().look.empty())
        return 30;
    q.relative(30, 40);
    q.clearLook();
    if (!q.take().look.empty())
        return 31;
    q.relative(28000, -40000);
    q.relative(37000, -21000);
    const auto flick = q.take();
    if (!flick.valid() || flick.look.dx != 65000 || flick.look.dy != -61000 || !q.take().look.empty())
        return 32;
    if (input::scancode(0x10, 0x2a0000) != 225 || input::scancode(0x10, 0x360000) != 229 ||
        input::scancode(0x11) != 224 || input::scancode(0x11, 1u << 24) != 228)
        return 33;
    input::KeyState state;
    for (unsigned code : {224u, 225u}) {
        if (state.change(code + 4, true) != code || state.change(code, true) ||
            state.change(code + 4, false) || state.change(code, false) != code)
            return 34;
    }
    for (unsigned code : {223u, 226u, 227u, 230u, 231u}) {
        if (wire::Input{Kind::keyDown, 0, 0, code}.valid())
            return 35;
    }
    q.pointer(Kind::press, 12, 3, 1280, 720);
    q.pointer(Kind::rightPress, 18, 9, 1280, 720);
    q.pointer(Kind::release, 18, 9, 1280, 720);
    if (q.down || !q.rightDown || q.take().kind != Kind::press || q.take().kind != Kind::rightPress ||
        q.take().kind != Kind::release)
        return 36;
    q.pointer(Kind::rightRelease, 18, 9, 1280, 720);
    auto right = q.take();
    if (q.rightDown || right.kind != Kind::rightRelease || !right.valid() ||
        nav.translate(right, Page::other).kind != Kind::rightRelease)
        return 37;
    q.pointer(Kind::rightPress, 1, 1, 1280, 720);
    q.reset();
    q.pointer(Kind::rightRelease, 1, 1, 1280, 720);
    if (q.down || q.rightDown || q.take().kind != Kind::reset || q.take().kind != Kind::none)
        return 38;
    input::Navigation saved;
    if (saved.translate({Kind::keyDown, 0, 0, 40}, Page::main, true).y != 280 ||
        saved.translate({Kind::keyUp, 0, 0, 40}, Page::main, true).y != 280 ||
        saved.translate({Kind::keyDown, 0, 0, 81}, Page::main, true).y != 365 ||
        saved.translate({Kind::keyDown, 0, 0, 26}, Page::other, true).kind != Kind::keyDown)
        return 39;
    q.advanceTitle();
    p.swap = {wire::Phase::title, 0, q.take()};
    if (p.swap.input.kind != Kind::advanceTitle || !wire::valid(p, wire::Op::swap, 4))
        return 40;
    for (auto phase : {wire::Phase::loading, wire::Phase::menu, wire::Phase::story}) {
        p.swap.phase = phase;
        if (wire::valid(p, wire::Op::swap, 4))
            return 41;
    }
    p.swap = {wire::Phase::title, 0, {Kind::keyDown, 0, 0, 40}};
    if (wire::valid(p, wire::Op::swap, 4))
        return 42;
    // An existing profile keeps its own values and cycling order.
    input::Settings panel{wire::Graphics{}};
    input::MenuState menu;
    auto observe = [&](std::string_view name) { menu.observe(name, panel); };
    input::Navigation tabs;
    using Sound = input::Settings::Sound;
    auto sound = Sound::none;
    bool unexpectedSound = false;
    auto send = [&](wire::Input e) {
        auto action = tabs.translate(e, Page::settings, false, panel);
        const auto kind = action.kind;
        sound = panel.handle(action);
        if (sound != Sound::none && (!panel.graphics || kind != Kind::release || action.kind != Kind::motion))
            unexpectedSound = true;
        return action;
    };
    auto tap = [&](unsigned code) {
        auto down = send({Kind::keyDown, 0, 0, code});
        send({Kind::keyUp, 0, 0, code});
        return down;
    };
    auto click = [&](unsigned x, unsigned y) {
        auto down = send({Kind::press, x, y});
        auto release = send({Kind::release, x, y});
        return down.kind == Kind::motion && release.kind == Kind::motion;
    };
    observe("widgetVolumes.txtSFX");
    if (tap(82).y != 508 || tap(40).kind != Kind::motion || !panel.graphics || sound != Sound::tab)
        return 43;
    using AA = wire::AntiAliasing;
    using Layout = input::Settings;
    constexpr auto& rows = Layout::rowY;
    static_assert(Layout::maxRows == 4 && Layout::pageCount == 4);
    constexpr auto pager = Layout::pagerY;
    // With no providers, Down skips the entire first page. Focus stays on the pager across pages.
    if (panel.page != Layout::upscaling || tap(81).y != pager || tap(79).y != pager ||
        sound != Sound::arrow || panel.page != Layout::effects || tap(82).y != rows[3])
        return 68;
    if (panel.options.aa != AA::smaa || !click(1082, rows[0]) || sound != Sound::arrow ||
        panel.options.aa != AA::off || !click(1082, rows[0]) || panel.options.aa != AA::msaa ||
        !click(1082, rows[0]) || panel.options.aa != AA::smaa || tap(80).kind != Kind::motion ||
        panel.options.aa != AA::msaa || !click(752, rows[0]) || sound != Sound::arrow ||
        panel.options.aa != AA::off || tap(80).kind != Kind::motion || sound != Sound::arrow ||
        panel.options.aa != AA::smaa)
        return 44;
    if (tap(81).y != rows[1] || tap(80).kind != Kind::motion ||
        panel.options.anisotropy != wire::Graphics::afOff || tap(80).kind != Kind::motion ||
        panel.options.anisotropy != 16)
        return 45;
    if (!click(1082, rows[1]) || panel.options.anisotropy != wire::Graphics::afOff || !click(1082, rows[1]) ||
        panel.options.anisotropy != 4 || !click(1082, rows[1]) || panel.options.anisotropy != 8)
        return 46;
    const auto before = panel.options;
    const auto& extra = panel.options.enhancements;
    if (tap(81).y != rows[2] || tap(79).y != rows[2] || !extra.reflections || !click(752, rows[3]) ||
        !extra.dynamicShadows || extra.bloom || tap(81).y != pager || tap(40).kind != Kind::motion ||
        panel.page != Layout::world)
        return 47;
    if (tap(82).y != rows[3] || tap(40).y != rows[3] || !extra.dayNightLighting || tap(82).y != rows[2] ||
        tap(80).y != rows[2] || !extra.fog || extra != wire::Enhancements{1, 1, 0, 1, 1, 1, 0, 1})
        return 69;
    for (float value : {4.f, 3.f, 2.f, 1.f})
        if (!click(752, rows[0]) || extra.npcDensity != value || extra.npcFade() != (value > 1) ||
            extra.extendedSea() || !panel.options.valid())
            return 70;
    for (float value : {2.f, 3.f, 4.f, 1.f})
        if (!click(1082, rows[1]) || extra.drawDistance != value || extra.extendedSea() != (value > 1) ||
            extra.npcFade() || !panel.options.valid())
            return 71;
    if (!click(1082, rows[2]) || extra.fog || !click(752, rows[3]) || extra.dayNightLighting ||
        !click(Layout::pagerLeft, pager) || panel.page != Layout::effects || !click(1082, rows[3]) ||
        !click(752, rows[2]) || panel.options != before || !click(Layout::pagerLeft, pager))
        return 72;
    if (!click(Layout::pagerLeft, pager) || sound != Sound::arrow || panel.page != Layout::post ||
        panel.active(2) || panel.active(3) || !click(1082, rows[2]) || sound != Sound::none ||
        !click(752, rows[3]) || sound != Sound::none || panel.options != before)
        return 85;
    panel.options.aa = AA::msaa;
    if (panel.enabled(2) || !click(752, rows[2]) || extra != before.enhancements ||
        panel.options.samples() != 4)
        return 86;
    panel.options.sr = wire::XeSS;
    if (panel.enabled(3) || panel.options.samples() != 1)
        return 87;
    panel.options.sr = wire::Off;
    if (panel.options.samples() != 4 || !click(Layout::pagerRight, pager))
        return 88;
    panel.options.aa = before.aa;
    if (panel.page != Layout::upscaling || tap(80).y != pager || panel.page != Layout::post ||
        tap(82).y != rows[1] || tap(40).y != rows[1] || !extra.ssao || extra.bloom || tap(82).y != rows[0] ||
        tap(79).y != rows[0] || !extra.bloom || !extra.ssao || tap(81).y != rows[1] || tap(80).y != rows[1] ||
        extra.ssao || !extra.bloom || tap(81).y != pager || !click(752, rows[0]) || extra.bloom ||
        tap(81).y != rows[1] || tap(81).y != pager || tap(79).y != pager || panel.page != Layout::upscaling ||
        panel.options != before)
        return 54;
    for (auto x : {752u, 1082u})
        for (auto y : rows)
            if (!click(x, y) || sound != Sound::none || panel.page != Layout::upscaling ||
                panel.options != before)
                return 48;
    panel.caps.bits = 1u << wire::FSR;
    if (tap(82).y != rows[0] || tap(79).y != rows[0] || !panel.options.sr || tap(81).y != rows[1] ||
        tap(80).y != rows[1] || panel.options.quality != 3 || !click(752, rows[1]) ||
        panel.options.quality != 2 || !click(1082, rows[1]) || !click(1082, rows[1]) ||
        panel.options.quality != 1 || !click(752, rows[2]) || !click(1082, rows[3]))
        return 60;
    if (!click(Layout::pagerRight, pager) || panel.page != Layout::effects || !click(1082, rows[0]) ||
        sound != Sound::none || panel.options.aa != before.aa || panel.options.activeAA() != AA::off ||
        !click(Layout::pagerLeft, pager) || !click(752, rows[0]) || panel.options != before ||
        tap(81).y != pager)
        return 61;
    // Only expose methods reported on this adapter, including when SR is off.
    panel.caps.bits = (1u << wire::FSR) | (1u << wire::XeSS) | (2u << 4) | (4u << 12);
    if (!click(1082, rows[0]) || panel.options.sr != wire::FSR || !click(1082, rows[0]) ||
        panel.options.sr != wire::XeSS || !click(752, rows[1]) || panel.options.upscale() != wire::XeSS ||
        panel.options.quality != 3 || panel.options.activeAA() != AA::off || !click(1082, rows[1]) ||
        !click(1082, rows[0]) || panel.options != before)
        return 62;
    // Disabling SR grays the saved preset without replacing it.
    if (!click(1082, rows[0]) || !click(1082, rows[1]) || panel.options.quality != 2 ||
        !click(752, rows[0]) || panel.active(1) || !click(1082, rows[1]) || panel.options.quality != 2 ||
        !click(1082, rows[0]) || panel.options.quality != 2 || !click(752, rows[1]) || !click(752, rows[0]) ||
        panel.options != before)
        return 73;
    if (panel.active(3) || !click(1082, rows[2]) || panel.options.fg != wire::FSR || !panel.active(3) ||
        panel.enabled(3) || tap(81).y != pager || !click(752, rows[3]) || !click(1082, rows[3]) ||
        sound != Sound::none || panel.options.multiplier != 2)
        return 64;
    if (!click(1082, rows[2]) || !panel.active(3) || tap(81).y != rows[3] || panel.options.fg != wire::XeSS ||
        !panel.enabled(3) || !click(752, rows[3]) || panel.options.multiplier != 4 || !click(1082, rows[3]) ||
        panel.options.multiplier != 2 || tap(79).y != rows[3] || panel.options.multiplier != 3 ||
        !click(1082, rows[2]) || panel.active(3) || panel.options != before)
        return 63;
    if (!click(Layout::pagerLeft, pager) || panel.page != Layout::post || !click(Layout::pagerLeft, pager) ||
        panel.page != Layout::world)
        return 49;
    if (!click(1082, rows[3]) || !extra.dayNightLighting || !click(752, rows[3]) || panel.options != before ||
        click(200, 417) || panel.graphics || panel.page != Layout::upscaling)
        return 58;
    constexpr auto footer = input::Settings::footerY;
    observe("widgetScreenResolution.txtTitle");
    send({Kind::motion, 752, rows[2]});
    if (tap(79).y != rows[2] || tap(81).y != rows[3] || tap(79).kind != Kind::motion ||
        panel.pendingFps != 30 || panel.options.fpsLimit != 60 || tap(81).y != footer ||
        tap(82).y != rows[3] || tap(82).y != rows[2] || tap(82).y != rows[1] || tap(82).y != rows[0])
        return 55;
    for (auto x : {752u, 1082u}) {
        for (int dy : {-20, 0, 20})
            if (panel.videoPointerY(x, rows[1] + dy) != 256u + dy ||
                panel.videoPointerY(x, rows[2] + dy) != 396u + dy)
                return 56;
    }
    if (panel.videoPointerY(914, footer) != 513 || panel.videoPointerY(200, 417) != 417 ||
        panel.within(panel.videoPointerY(752, 256), 256, 28) ||
        panel.within(panel.videoPointerY(914, 513), 513, 23))
        return 57;
    if (!click(752, rows[0]) || panel.pendingSync || !panel.options.vsync || click(914, footer) ||
        panel.options.vsync || panel.options.fpsLimit != 30 || !click(1082, rows[3]) ||
        panel.pendingFps != 60 || panel.options.fpsLimit != 30)
        return 50;
    send({Kind::press, 1082, rows[0]});
    send({Kind::reset});
    send({Kind::release, 1082, rows[0]});
    if (panel.pendingSync || !click(190, 508) || sound != Sound::tab || !panel.graphics ||
        panel.pendingFps != 30)
        return 51;
    if (panel.page != Layout::upscaling || !click(Layout::pagerRight, pager) || sound != Sound::arrow)
        return 73;
    send({Kind::press, 1082, rows[1]});
    send({Kind::release, 752, rows[1]});
    if (sound != Sound::none || panel.options.anisotropy != 8 || tap(41).x != 54)
        return 52;
    send({Kind::press, 1082, rows[1]});
    send({Kind::reset});
    send({Kind::release, 1082, rows[1]});
    if (sound != Sound::none || panel.options.anisotropy != 8)
        return 89;
    observe("widgetActionKeyTitle.titleAction");
    if (panel.visible() || panel.graphics || click(190, 508))
        return 53;
    // Pause OPTIONS builds Sound before its shared sidebar. On return,
    // the same fifth slot is the map's Main Menu button.
    observe("widgetVolumes.txtSFX");
    observe("widgetIGMenu.groupBoutons.btnMenu%d");
    if (!click(190, 508) || sound != Sound::tab || !click(Layout::pagerLeft, pager) ||
        sound != Sound::arrow || panel.page != Layout::post || !click(1082, rows[0]) || !extra.bloom ||
        !click(1082, rows[1]) || !extra.ssao || !click(Layout::pagerLeft, pager) ||
        panel.page != Layout::world || !click(1082, rows[3]) || !extra.dayNightLighting || !extra.bloom ||
        !extra.ssao)
        return 65;
    const auto applied = panel.options;
    observe("widgetIGMenu.groupBoutons.btnMenu%d");
    observe("widgetMapLegend.btnLegend");
    if (panel.visible() || panel.graphics || panel.page != Layout::upscaling || click(190, 508) ||
        panel.options != applied)
        return 66;
    observe("widgetVolumes.txtSFX");
    if (!panel.visible() || panel.graphics || panel.options != applied)
        return 67;
    // Returning to Main from a paused game leaves the IPC phase at story.
    // Repeat through both sidebar orders, including a cancelled prompt.
    using Action = Layout::Action;
    for (bool sidebarFirst : {false, true}) {
        observe("widgetMapLegend.btnLegend");
        observe("widgetConfirm");
        observe("widgetConfirm.btnNo");
        if (menu.page != Page::main || menu.frontEnd || menu.confirmYes || panel.visible())
            return 91;
        observe("widgetConfirm");
        observe("widgetConfirm.btnYes");
        observe("widgetMainMenu.btnMain%d");
        if (!menu.frontEnd || !menu.confirmYes || menu.page != Page::main)
            return 92;
        observe("widgetIGMenu.groupBoutons.btnMenu%d");
        observe("widgetAchievements.content.anim.btnScroll.entry%d.txtTitle");
        if (menu.page != Page::info || panel.visible())
            return 93;
        observe("widgetMainMenu.btnMain%d");
        if (sidebarFirst)
            observe("widgetIGMenu.groupBoutons.btnMenu%d");
        observe("widgetVolumes.txtMusic");
        if (!sidebarFirst)
            observe("widgetIGMenu.groupBoutons.btnMenu%d");
        if (menu.page != Page::settings || !panel.visible() || panel.hit(190, 508) != Action::graphics)
            return 94;
        observe("widgetMouseSencitivity.Title");
        if (panel.visible() || panel.hit(190, 508) != Action::none)
            return 95;
        observe("widgetVolumes.txtSFX");
        observe("widgetScreenResolution.txtTitleFullScrean");
        if (!panel.video() || panel.hit(1082, rows[0]) != Action::vsync ||
            panel.hit(1082, rows[3]) != Action::fps || !click(190, 508))
            return 96;
        observe("widgetScreenResolution.txtTitle");
        if (!panel.graphics || panel.options != applied || !click(Layout::pagerRight, pager))
            return 97;
        send({Kind::press, 1082, rows[0]});
        observe("widgetMapLegend.btnLegend");
        if (panel.visible() || panel.graphics || panel.pressed != Action::none || menu.frontEnd)
            return 98;
    }
    input::Settings fresh;
    if (fresh.options != input::defaultGraphics || !fresh.pendingSync || fresh.pendingFps != 60)
        return 99;
    if (unexpectedSound)
        return 90;
    for (auto [x, y] : {std::pair{1220, 50}, {1160, 103}, {1218, 691}, {1114, 535}, {1279, 719}}) {
        q.pointer(Kind::press, x * 2, y * 2, 2560, 1440);
        q.pointer(Kind::release, x * 2, y * 2, 2560, 1440);
        for (int i = 0; i < 2; ++i) {
            auto e = input::mainMenuPointer(q.take(), false, false);
            if (e.kind != Kind::motion || e.x != unsigned(x) || e.y != unsigned(y))
                return 59;
        }
    }
    if (input::mainMenuPointer({Kind::rightPress, 1210, 45}, false, false).kind != Kind::motion ||
        input::mainMenuPointer({Kind::rightRelease, 190, 450}, false, false).kind != Kind::motion ||
        input::mainMenuPointer({Kind::release, 210, 365}, false, false).kind != Kind::motion)
        return 60;
    auto cancelled = input::mainMenuPointer({Kind::release, 1220, 660}, true, false);
    if (cancelled.kind != Kind::release || cancelled.x != 640 || cancelled.y != 360 ||
        input::mainMenuPointer({Kind::press, 190, 450}, false, false).kind != Kind::press ||
        input::mainMenuPointer({Kind::release, 190, 450}, true, false).kind != Kind::release)
        return 61;
    return 0;
}
