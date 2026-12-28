#include "d3d12/renderer.hpp"
#include "desktop/frame_pacer.hpp"
#include <windows.h>
#include <imm.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace {
void expect(bool pass, const char* message) {
    if (!pass)
        throw std::runtime_error(message);
}

void depthTest() {
    gpu::Renderer gpu(true, false, false, gpu::Renderer::Mode::movie);
    expect(gpu.windowActivity() == gpu::WindowActivity::foreground, "Headless renderer should not throttle");
    wire::UiBatch b{};
    b.layer = wire::Layer::scene;
    b.texture = b.revision = b.w = b.h = b.dataBytes = 1;
    b.mode = 5;
    b.vertexCount = b.indexCount = 4;
    b.indices = {0, 1, 2, 3};
    b.writeMask = 15;
    b.blend = b.depthWrite = 1;
    b.depthFunc = 2; // LESS
    b.x1 = 1280;
    b.y1 = 720;
    const uint8_t white[] = {255};
    auto quad = [&](wire::DepthRange range, float z, uint32_t color) {
        b.depthRange = range;
        for (unsigned i = 0; i < 4; ++i)
            b.vertices[i] = {i & 1 ? 1.f : -1.f, i & 2 ? -1.f : 1.f, z, 1, 0, 0, color};
        gpu.drawUi(b, {white, b.dataBytes});
        b.dataBytes = 0;
    };
    std::vector<uint32_t> pixels(size_t(b.x1) * b.y1);
    // Same pipeline, different depth intervals. Raw clip Z alone would
    // incorrectly put the distant red plane ahead of the green one.
    for (bool reverseOrder : {false, true}) {
        gpu.clear({0x4100, 0, 1, {}}, false);
        auto nearPlane = [&] { quad({0, 0.4997221f}, 0.99f, 0xff00ff00); };
        auto farPlane = [&] { quad({0.4997221f, 1}, 0.01f, 0xff0000ff); };
        if (reverseOrder)
            nearPlane();
        farPlane();
        if (!reverseOrder)
            nearPlane();
        // This is outside the clip volume even though mapping the range
        // prematurely would make the blue plane visible.
        quad({0.2f, 0.4f}, -0.1f, 0xffff0000);
        gpu.finishUI(pixels);
        expect(pixels[360 * b.x1 + 640] == 0xff00ff00, "Incorrect depth ordering or clipping");
    }
}

void aaModesTest(bool hardware) {
    // Exercise real DXGI back-buffer copies and ResizeBuffers on hardware.
    // Keep the test window hidden by skipping Present.
    gpu::Renderer gpu(!hardware, hardware, hardware, gpu::Renderer::Mode::movie);
    wire::UiBatch b{};
    b.texture = b.revision = b.w = b.h = b.dataBytes = 1;
    b.mode = 5;
    b.vertexCount = b.indexCount = 4;
    b.indices = {0, 1, 2, 3};
    b.writeMask = 15;
    b.blend = 1;
    const uint8_t white[] = {255};
    for (wire::Display mode :
         {wire::Display{}, wire::Display{641, 481}, wire::Display{3840, 2160, 1}, wire::Display{1280, 720}}) {
        if (!hardware && mode.w > 1280)
            continue;
        b.x1 = mode.w;
        b.y1 = mode.h;
        b.layer = wire::Layer::scene;
        gpu.clear({0x4100, 0, 1, {0, 0, 0, 1}, mode}, false);
        auto vertex = [&](unsigned x, unsigned y, unsigned gray) {
            return wire::ClipVertex{2.f * x / mode.w - 1.f,        1.f - 2.f * y / mode.h, 0.5f, 1, 0, 0,
                                    0xff000000 | (gray * 0x010101)};
        };
        auto point = [&](unsigned x, unsigned gray) {
            for (unsigned i = 0; i < 4; ++i)
                b.vertices[i] = vertex(x + (i & 1), 48 + (i >> 1), gray);
            gpu.drawUi(b, {white, b.dataBytes});
            b.dataBytes = 0;
        };
        const auto start = gpu.smaaFrames();
        point(32, 255);
        // An overlay submitted between world draws must stay pixel-exact.
        b.layer = wire::Layer::overlay;
        point(128, 255);
        gpu.clear({0x100, 0, 1, {}, mode}, false);
        b.layer = wire::Layer::scene;
        point(128, 0);
        auto triangle = [&] {
            b.vertices[0] = vertex(64, 96, 255);
            b.vertices[1] = vertex(448, 96, 255);
            b.vertices[2] = b.vertices[3] = vertex(64, 224, 255);
            gpu.drawUi(b, {});
        };
        triangle();
        b.layer = wire::Layer::overlay;
        point(160, 16);
        std::vector<uint32_t> image(size_t(mode.w) * mode.h), repeated(image.size());
        gpu.finishUI(image);
        auto gray = [&](unsigned x, unsigned y) { return image[y * mode.w + x] & 255; };
        unsigned blended = 0;
        for (unsigned y = 100; y < 220; ++y)
            for (unsigned x = 70; x < 448; ++x)
                if (gray(x, y) > 0 && gray(x, y) < 255)
                    ++blended;
        const auto isolated = gray(32, 48);
        expect(isolated > 0 && blended >= 120 && gray(128, 128) == 255 && gray(400, 192) == 0,
               "Default SMAA lost isolated detail or diagonal");
        expect(gray(128, 48) == 255 && gray(160, 48) == 16, "Overlay filtered or drawn behind the scene");
        const auto filtered = gpu.smaaFrames();
        expect(filtered == start + 1, "Expected one SMAA pass per scene");
        gpu.finishUI({});
        gpu.finishUI(repeated);
        expect(repeated == image && gpu.smaaFrames() == filtered, "Repeated swap filtered again");
        // A partial scene update must never feed the previous HUD into SMAA.
        b.layer = wire::Layer::scene;
        point(192, 255);
        b.layer = wire::Layer::overlay;
        b.blend = 0;
        for (unsigned i = 0; i < 4; ++i)
            b.vertices[i].color = 0x80000000;
        gpu.drawUi(b, {});
        b.blend = 1;
        gpu.finishUI({});
        expect(gpu.smaaFrames() == filtered + 1, "SMAA skipped a scene without readback");
        gpu.finishUI(image);
        expect(gray(128, 48) == 0 && gray(160, 48) == 0 && gray(32, 48) == isolated,
               "Partial update contaminated by previous presentation");
        // The same white point under a half-transparent black overlay.
        expect(std::abs(int(gray(192, 48)) * 2 - int(isolated)) <= 2, "Alpha blend must follow SMAA");
        gpu.clear({0x4000, 0, 1, {0, 0, 0, 1}, mode}, false);
        // Update a glyph atlas between queued draws. Each must sample its own revision.
        b.blend = 0;
        point(128, 255);
        const uint8_t transparent[] = {0};
        for (unsigned i = 0; i < 4; ++i)
            b.vertices[i] = vertex(160 + (i & 1), 48 + (i >> 1), 255);
        b.dataBytes = 1;
        ++b.revision;
        gpu.drawUi(b, transparent);
        ++b.revision;
        point(192, 255);
        gpu.finishUI(image);
        expect(gray(128, 48) == 255 && gray(160, 48) == 0 && gray(192, 48) == 255,
               "Deferred overlay texture revision");
        expect(gpu.smaaFrames() == filtered + 1, "Filtered a pure UI frame");
        b.blend = 1;
        point(128, 0);
        b.layer = wire::Layer::scene;
        point(192, 0);
        gpu.clear({0x4000, 0, 1, {1, 1, 1, 1}, mode}, false);
        gpu.finishUI(repeated);
        expect(gpu.smaaFrames() == filtered + 1, "Filtered a discarded scene");
        expect(std::all_of(repeated.begin(), repeated.end(), [](uint32_t c) { return c == 0xffffffffu; }),
               "SMAA changed a flat frame");

        const auto msaa = gpu.msaaFrames();
        wire::Graphics settings{wire::AntiAliasing::msaa, 4, 0};
        for (auto af : wire::Graphics::afLevels) {
            settings.anisotropy = af;
            settings.vsync ^= 1;
            gpu.clear({0x4100, 0, 1, {0, 0, 0, 1}, mode, settings}, false);
            expect(gpu.graphicsMode() == settings, "Did not apply graphics mode");
            b.linear = 1;
            b.layer = wire::Layer::scene;
            triangle();
            b.layer = wire::Layer::overlay;
            point(32, 255);
            gpu.finishUI(image);
            unsigned partial = 0, quarters = 0;
            for (unsigned y = 100; y < 220; ++y)
                for (unsigned x = 70; x < 448; ++x) {
                    const int c = static_cast<int>(gray(x, y));
                    if (c && c < 255) {
                        // The diagonal lies on x + 3y = 736. A covered pixel
                        // must intersect it. A hardware UNORM resolve can
                        // differ from WARP by one code value at 4K.
                        expect(x + 3 * y >= 732 && x + 3 * y <= 736, "MSAA coverage outside the edge");
                        const bool quarter = std::abs(c - 64) <= 1 || std::abs(c - 191) <= 1;
                        expect(quarter || std::abs(c - 128) <= 1, "Invalid 4x MSAA coverage");
                        quarters += quarter;
                        ++partial;
                    }
                }
            std::printf("MSAA %ux%u AF %ux: diagonal=%u quarters=%u\n", mode.w, mode.h, af, partial,
                        quarters);
            expect(partial >= 120 && quarters > 0 && gray(32, 48) == 255, "MSAA edge or overlay missing");
            gpu.finishUI(repeated);
            expect(repeated == image, "Repeated MSAA swap changed image");
        }
        const auto off = gpu.aaOffFrames();
        settings = {wire::AntiAliasing::off, wire::Graphics::afOff, 0};
        gpu.clear({0x4100, 0, 1, {0, 0, 0, 1}, mode, settings}, false);
        b.layer = wire::Layer::scene;
        triangle();
        point(32, 255);
        // With AF off, sample halfway between two texels using the game's linear filter.
        auto sample = b;
        sample.texture = 2;
        sample.w = 2;
        sample.format = wire::ImageFormat::rgba;
        sample.dataBytes = 8;
        const uint8_t ramp[] = {0, 0, 0, 255, 255, 255, 255, 255};
        for (unsigned i = 0; i < 4; ++i) {
            sample.vertices[i] = vertex(64 + (i & 1), 48 + (i >> 1), 255);
            sample.vertices[i].u = .5f;
        }
        gpu.drawUi(sample, ramp);
        b.layer = wire::Layer::overlay;
        point(128, 255);
        gpu.finishUI(image);
        expect(gray(32, 48) == 255 && gray(128, 48) == 255 && gray(128, 128) == 255 && gray(400, 192) == 0,
               "AA OFF lost scene detail or HUD");
        expect(gray(64, 48) >= 127 && gray(64, 48) <= 128, "AF OFF did not preserve linear filtering");
        for (unsigned y = 100; y < 220; ++y)
            for (unsigned x = 70; x < 448; ++x)
                expect(gray(x, y) == 0 || gray(x, y) == 255, "AA OFF still smoothed the diagonal");
        gpu.finishUI(repeated);
        expect(repeated == image && gpu.aaOffFrames() == off + 1, "Repeated AA OFF swap changed image");
        expect(gpu.smaaFrames() == filtered + 1 && gpu.msaaFrames() == msaa + wire::Graphics::afLevels.size(),
               "Mixed AA passes");
        b.linear = 0;
        gpu.clear({0x4100, 0, 1, {0, 0, 0, 1}, mode}, false);
        b.layer = wire::Layer::scene;
        point(32, 255);
        gpu.finishUI(image);
        expect(gray(32, 48) == isolated && gpu.smaaFrames() == filtered + 2,
               "SMAA was not restored after OFF");
    }
}

void smaaTest(bool hardware) {
    gpu::Renderer gpu(!hardware, hardware, hardware, gpu::Renderer::Mode::movie);
    const wire::Graphics settings{wire::AntiAliasing::smaa, 8, 1};
    wire::UiBatch b{};
    b.texture = b.revision = b.w = b.h = b.dataBytes = 1;
    b.mode = 4;
    b.vertexCount = b.indexCount = 3;
    b.indices = {0, 1, 2};
    b.writeMask = 15;
    b.blend = b.linear = 1;
    const uint8_t white[] = {255};
    for (wire::Display mode :
         {wire::Display{}, wire::Display{641, 481}, wire::Display{3840, 2160}, wire::Display{1280, 720}}) {
        if (!hardware && mode.w > 1280)
            continue;
        b.x1 = mode.w;
        b.y1 = mode.h;
        auto triangle = [&](wire::Layer layer, unsigned dy) {
            b.layer = layer;
            auto vertex = [&](unsigned x, unsigned y) {
                return wire::ClipVertex{
                    2.f * x / mode.w - 1.f, 1.f - 2.f * (y + dy) / mode.h, .5f, 1, 0, 0, 0xffffffff};
            };
            b.vertices[0] = vertex(64, 96);
            b.vertices[1] = vertex(448, 96);
            b.vertices[2] = vertex(64, 224);
            gpu.drawUi(b, {white, b.dataBytes});
            b.dataBytes = 0;
        };
        const auto start = gpu.smaaFrames();
        std::vector<uint32_t> image(size_t(mode.w) * mode.h), again(image.size());
        auto gray = [&](unsigned x, unsigned y) { return image[y * mode.w + x] & 255; };
        gpu.clear({0x4100, 0, 1, {0, 0, 0, 1}, mode, settings}, false);
        // Two identical diagonals, only the scene may be smoothed.
        triangle(wire::Layer::overlay, 200);
        triangle(wire::Layer::scene, 0);
        gpu.finishUI(image);
        unsigned partial = 0;
        for (unsigned y = 100; y < 220; ++y)
            for (unsigned x = 70; x < 448; ++x) {
                const auto c = gray(x, y);
                if (c && c < 255) {
                    expect(x + 3 * y >= 730 && x + 3 * y <= 738, "SMAA spread outside the edge");
                    ++partial;
                }
                const auto hud = gray(x, y + 200);
                expect(hud == 0 || hud == 255, "SMAA filtered the HUD");
            }
        std::printf("SMAA 1x %ux%u: diagonal=%u\n", mode.w, mode.h, partial);
        expect(partial >= 120 && gray(128, 128) == 255 && gray(128, 328) == 255 && gray(400, 192) == 0 &&
                   gray(400, 392) == 0,
               "SMAA scene or overlay missing");
        gpu.finishUI(again);
        expect(again == image && gpu.smaaFrames() == start + 1, "Repeated swap applied SMAA twice");
        // Keep the original scene intact for a redraw without a full clear.
        triangle(wire::Layer::scene, 0);
        gpu.finishUI({});
        gpu.finishUI(again);
        expect(again[328 * mode.w + 128] == 0xff000000 && gpu.smaaFrames() == start + 2 &&
                   std::equal(image.begin(), image.begin() + 240 * mode.w, again.begin()),
               "SMAA accumulated smoothing or reused HUD pixels");
        gpu.clear({0x4100, 0, 1, {1, 1, 1, 1}, mode, settings}, false);
        triangle(wire::Layer::scene, 0);
        gpu.finishUI(image);
        expect(std::all_of(image.begin(), image.end(), [](auto c) { return c == 0xffffffff; }),
               "SMAA lost the replacement scene attachment");
        gpu.clear({0x4100, 0, 1, {0, 0, 0, 1}, mode, settings}, false);
        triangle(wire::Layer::overlay, 0);
        gpu.finishUI(image);
        expect(gray(128, 128) == 255 && gpu.smaaFrames() == start + 3, "Filtered a UI-only frame");
    }
    expect(!gpu.msaaFrames() && !gpu.aaOffFrames(), "Mixed SMAA with other modes");
}

void pacingTest() {
    using Activity = gpu::WindowActivity;
    using Clock = std::chrono::steady_clock;
    const int initialPriority = GetThreadPriority(GetCurrentThread());
    {
        desktop::FrameThread thread;
        thread.update(GetCurrentThread(), true);
        thread.update(GetCurrentThread(), true);
        thread.update(GetCurrentThread(), false);
        expect(GetThreadPriority(GetCurrentThread()) == initialPriority, "Priority leaked into background");
        thread.update(GetCurrentThread(), true);
    }
    expect(GetThreadPriority(GetCurrentThread()) == initialPriority, "Priority leaked after play");
    {
        desktop::FrameThread renderer(THREAD_PRIORITY_HIGHEST);
        renderer.update(GetCurrentThread(), true);
    }
    expect(GetThreadPriority(GetCurrentThread()) == initialPriority, "Presentation priority leaked after play");
    desktop::FramePacer pacer;
    expect(!pacer.queueBudget(60), "Unexpected initial swap-chain delay");
    expect(!pacer.prepareInput(60), "Unexpected overlap on first frame");
    pacer.wait(60, Activity::foreground);
    expect(pacer.queueBudget(60) <= 4, "Unbounded wait for swap chain");
    auto sample = [&](unsigned selected, Activity activity, unsigned expected) {
        expect(pacer.limit(selected, activity) == expected, "Incorrect window frame limit");
        constexpr unsigned frames = 6;
        const auto start = Clock::now();
        for (unsigned i = 0; i < frames; ++i) {
            if (activity == Activity::foreground)
                expect(pacer.prepareInput(selected) <= wire::maxInputLeadUs, "Unbounded input lead");
            pacer.wait(selected, activity);
        }
        const auto elapsed = std::chrono::duration<double>(Clock::now() - start).count();
        std::printf("Selected %u, limit %u, measured %.2f fps\n", selected, expected, frames / elapsed);
        expect(elapsed >= .95 * frames / expected, "Inactive frame wait ended too early");
    };
    sample(60, Activity::foreground, 60);
    sample(60, Activity::background, 30);
    sample(60, Activity::minimized, 10);
    sample(60, Activity::foreground, 60);
    sample(30, Activity::background, 30);
    sample(30, Activity::foreground, 30);
}

// Opt in on an interactive desktop. Only message this test's own window.
void windowTest() {
    gpu::Renderer gpu(false, false, true, gpu::Renderer::Mode::movie);
    gpu.loading(true);
    auto draw = [&](wire::Display mode) {
        gpu.clear({0x4100, 0, 1, {}, mode}, false);
        gpu.finishUI({});
        gpu.present();
    };
    draw({});
    HWND hwnd = nullptr;
    EnumThreadWindows(
        GetCurrentThreadId(),
        [](HWND w, LPARAM arg) -> BOOL {
            wchar_t name[80]{};
            if (!GetClassNameW(w, name, 80) || std::wstring_view(name) != L"GMV-DXGI-Probe")
                return TRUE;
            *reinterpret_cast<HWND*>(arg) = w;
            return FALSE;
        },
        reinterpret_cast<LPARAM>(&hwnd));
    expect(hwnd, "Missing renderer test window");
    auto checkBranding = [&] {
        wchar_t title[128]{};
        GetWindowTextW(hwnd, title, 128);
        expect(std::wstring_view(title) == L"Gangstar: Miami Vindication | Direct3D 12", "Game window title");
        expect(GetClassLongPtrW(hwnd, GCLP_HICON) && GetClassLongPtrW(hwnd, GCLP_HICONSM),
               "Game window icons");
    };
    checkBranding();
    auto checkSize = [&](LONG w, LONG h) {
        RECT r{};
        expect(GetClientRect(hwnd, &r) && r.right == w && r.bottom == h, "Scaled client area");
        std::printf("Physical client %ldx%ld at %u DPI\n", r.right, r.bottom, GetDpiForWindow(hwnd));
    };
    expect(AreDpiAwarenessContextsEqual(GetWindowDpiAwarenessContext(hwnd),
                                        DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2),
           "DPI manifest");
    checkSize(1280, 720);
    RECT area{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &area, 0);
    if (area.right - area.left >= 2600 && area.bottom - area.top >= 1540) {
        draw({2560, 1440});
        checkSize(2560, 1440);
    }
    ShowWindow(hwnd, SW_SHOW);
    const bool requested = SetForegroundWindow(hwnd) != FALSE;
    SetFocus(hwnd);
    // Foreground activation and keyboard focus can arrive on different
    // messages. Wait for both without injecting any global mouse/key input.
    const auto deadline = GetTickCount64() + 30000;
    while (!gpu.closeRequested() && (GetForegroundWindow() != hwnd || GetFocus() != hwnd) &&
           GetTickCount64() < deadline) {
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
            DispatchMessageW(&msg);
        Sleep(10);
    }
    std::printf("Visible=%d requested=%d active=%d foreground=%d focus=%d\n", IsWindowVisible(hwnd),
                requested, GetActiveWindow() == hwnd, GetForegroundWindow() == hwnd, GetFocus() == hwnd);
    expect(GetForegroundWindow() == hwnd && GetFocus() == hwnd, "Test window needs foreground focus");
    if (const auto ime = ImmGetContext(hwnd)) {
        ImmReleaseContext(hwnd, ime);
        throw std::runtime_error("Game letter keys can be intercepted by IME composition");
    }
    auto clipRect = [] {
        RECT r{};
        expect(GetClipCursor(&r), "GetClipCursor");
        return r;
    };
    const RECT desktop = clipRect();
    auto released = [&] {
        const RECT r = clipRect();
        return EqualRect(&r, &desktop);
    };
    using Kind = wire::InputKind;
    // Switch to another test window while the game is still loading.
    SendMessageW(hwnd, WM_KEYDOWN, VK_RETURN, 1);
    HWND other = CreateWindowW(L"STATIC", L"GMV focus test", WS_POPUP | WS_VISIBLE, 0, 0, 80, 40, nullptr,
                               nullptr, GetModuleHandleW(nullptr), nullptr);
    expect(other && GetForegroundWindow() == other, "Unable to background test window");
    expect(gpu.windowActivity() == gpu::WindowActivity::background, "Missed window focus loss");
    gpu.waitForTitleKey();
    checkBranding();
    SendMessageW(hwnd, WM_MOUSEMOVE, 0, MAKELPARAM(10, 12));
    expect(released() && GetForegroundWindow() == other && gpu.nextInput().kind == Kind::none,
           "Background title grabbed mouse or consumed motion");
    DestroyWindow(other);
    SetActiveWindow(hwnd);
    SetFocus(hwnd);
    SendMessageW(hwnd, WM_SIZE, SIZE_RESTORED, 0);
    expect(GetForegroundWindow() == hwnd && released(), "Delayed grab after background loading");
    SendMessageW(hwnd, WM_KEYDOWN, VK_RETURN, 0x40000001);
    SendMessageW(hwnd, WM_KEYUP, VK_RETURN, 0);
    expect(gpu.nextInput().kind == Kind::none, "Held key dismissed title");
    SendMessageW(hwnd, WM_KEYDOWN, VK_F2, 1);
    SendMessageW(hwnd, WM_KEYDOWN, VK_SPACE, 1);
    expect(gpu.nextInput().kind == Kind::advanceTitle && gpu.nextInput().kind == Kind::none,
           "Title should consume a single fresh press");

    RECT client{};
    POINT origin{};
    expect(GetClientRect(hwnd, &client) && ClientToScreen(hwnd, &origin), "Missing client bounds");
    const auto w = client.right, h = client.bottom;
    OffsetRect(&client, origin.x, origin.y);
    gpu.waitForTitleKey();
    const RECT titleClip = clipRect();
    expect(EqualRect(&titleClip, &client) && !GetCursor() && gpu.nextInput().kind == Kind::motion,
           "Foreground title did not confine and initialize its software pointer");
    SendMessageW(hwnd, WM_MOUSEMOVE, 0, MAKELPARAM(w / 4, h / 2));
    const auto motion = gpu.nextInput();
    expect(motion.kind == Kind::motion && motion.x == 320 && motion.y == 360,
           "Title pointer did not follow scaled client coordinates");
    SetFocus(nullptr);
    expect(released(), "Unfocused title kept cursor");
    SetFocus(hwnd);
    expect(released(), "Title reclaimed cursor on focus");
    SendMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, 0);
    gpu.enterMenu(true);
    checkBranding();
    SendMessageW(hwnd, WM_LBUTTONUP, 0, 0);
    expect(gpu.nextInput().kind == Kind::advanceTitle && gpu.nextInput().kind == Kind::none,
           "Title click leaked into menu");
    std::puts("Foreground and background title, pointer and click passed");
    auto clipped = [&] {
        const RECT r = clipRect();
        const LONG x = origin.x + w / 2, y = origin.y + h / 2;
        return r.left == x && r.right == x + 1 && r.top == y && r.bottom == y + 1;
    };
    expect(!clipped(), "Menu grabbed cursor");
    const auto selected = gpu.graphicsMode().fpsLimit;
    ShowWindow(hwnd, SW_MINIMIZE);
    draw(gpu.displayMode());
    expect(gpu.windowActivity() == gpu::WindowActivity::minimized, "Minimized window reported as background");
    ShowWindow(hwnd, SW_RESTORE);
    SetFocus(hwnd);
    draw(gpu.displayMode());
    expect(gpu.windowActivity() == gpu::WindowActivity::foreground && gpu.graphicsMode().fpsLimit == selected,
           "Restore did not preserve the foreground frame limit");
    gpu.cameraMode(true);
    checkBranding();
    expect(clipped(), "Camera did not grab cursor");
    expect(gpu.nextInput().kind == wire::InputKind::reset, "Stale UI input at camera entry");
    SendMessageW(hwnd, WM_KEYDOWN, 'W', 0);
    expect(ClipCursor(nullptr) && released(), "Could not simulate losing the camera clip");
    draw(gpu.displayMode());
    expect(clipped() && !GetCursor(), "Lost camera clip was not restored on the next frame");
    SendMessageW(hwnd, WM_SYSKEYDOWN, VK_MENU, 0);
    expect(!clipped() && GetCursor(), "Alt did not release cursor");
    SendMessageW(hwnd, WM_MOUSEMOVE, 0, MAKELPARAM(1, 1));
    SendMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(1, 1));
    SendMessageW(hwnd, WM_LBUTTONUP, 0, MAKELPARAM(1, 1));
    SendMessageW(hwnd, WM_SYSKEYUP, 'W', 0);
    expect(gpu.nextInput().kind == wire::InputKind::keyDown &&
               gpu.nextInput().kind == wire::InputKind::keyUp &&
               gpu.nextInput().kind == wire::InputKind::none,
           "Movement key stuck or unlocked click sent to game");
    SendMessageW(hwnd, WM_SYSKEYUP, VK_MENU, 0);
    expect(clipped(), "Alt release did not resume camera");
    SetFocus(nullptr);
    draw(gpu.displayMode());
    expect(released(), "Unfocused window kept cursor");
    SetFocus(hwnd);
    expect(clipped(), "Camera did not resume on focus");
    SendMessageW(hwnd, WM_ENTERSIZEMOVE, 0, 0);
    expect(released(), "Window move kept cursor");
    SendMessageW(hwnd, WM_CANCELMODE, 0, 0);
    draw(gpu.displayMode());
    expect(clipped(), "Interrupted window move did not resume camera");
    gpu.cameraMode(false);
    checkBranding();
    expect(released(), "UI kept cursor");
    // SetKeyboardState affects only this test thread's input queue.
    BYTE original[256]{}, held[256]{};
    expect(GetKeyboardState(original) && GetKeyboardState(held), "Missing keyboard state");
    for (const auto key : {'W', 'S'}) {
        held[key] |= 0x80;
        expect(SetKeyboardState(held), "Could not hold movement key");
        gpu.cameraMode(true);
        expect(SetKeyboardState(original), "Could not restore keyboard state");
        held[key] = original[key];
        expect(gpu.nextInput().kind == Kind::reset, "Missing camera entry reset");
        const auto down = gpu.nextInput();
        expect(down.kind == Kind::keyDown && down.code == (key == 'W' ? 26u : 22u),
               "Movement held across the menu transition was lost");
        SendMessageW(hwnd, WM_KEYDOWN, key, 0x40000001);
        SendMessageW(hwnd, WM_KEYUP, key, 0);
        const auto up = gpu.nextInput();
        expect(up.kind == Kind::keyUp && up.code == down.code && gpu.nextInput().kind == Kind::none,
               "Held movement was repeated or left pressed");
        gpu.cameraMode(false);
    }
    gpu.cameraMode(true);
    SendMessageW(hwnd, WM_CLOSE, 0, 0);
    expect(!clipped(), "Closed window kept cursor");
    std::puts("Camera, Alt, focus, menu and close transitions passed");
}
} // namespace

int main(int argc, char** argv) {
    try {
        if (argc == 2 && std::string_view(argv[1]) == "--window")
            windowTest();
        else if (argc == 2 && std::string_view(argv[1]) == "--pacing")
            pacingTest();
        else if (argc == 2 && std::string_view(argv[1]) == "--aa-modes")
            aaModesTest(false);
        else if (argc == 2 && std::string_view(argv[1]) == "--aa-modes-debug")
            aaModesTest(true);
        else if (argc == 2 && std::string_view(argv[1]) == "--smaa")
            smaaTest(false);
        else if (argc == 2 && std::string_view(argv[1]) == "--smaa-debug")
            smaaTest(true);
        else if (argc == 1)
            depthTest();
        else
            throw std::runtime_error("Unknown renderer test");
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s\n", e.what());
        return 1;
    }
}
