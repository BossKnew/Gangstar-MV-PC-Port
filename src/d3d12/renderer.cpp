#include "d3d12/renderer.hpp"
#include "d3d12/smaa.hpp"
#include "d3d12/scene_depth.hpp"
#include "d3d12/reflections.hpp"
#include "d3d12/post_process.hpp"
#include "d3d12/effects.hpp"
#include "d3d12/window_resource.h"
#include <algorithm>
#include "ipc/win.hpp"
#include "input/queue.hpp"
#include <imm.h>
#include <windowsx.h>
#include <wrl/client.h>
#include <dxgi1_6.h>
#include <d3d12.h>
#include <d3d12sdklayers.h>
#include <cstdio>
#include <vector>
#include "vs.h"
#include "ps.h"
#include "movie_vs.h"
#include "movie_ps.h"
#include "ui_ps.h"
#include "scene_ps.h"
#include "native_ps.h"
#include "native_material_ps.h"
#include "native_paint_vs.h"
#include "native_paint_ps.h"
#include "reactive_ps.h"
#include "material_ps.h"
#include "material_reactive_ps.h"
#include "paint_vs.h"
#include "paint_ps.h"
#include "paint_reactive_ps.h"
#include "scene_vs.h"
#include "d3d12/temporal.hpp"
#include <chrono>
#include <future>
#include <optional>
#include "ui_vs.h"
#include <unordered_map>
#include "media/movie.hpp"

using Microsoft::WRL::ComPtr;
namespace gpu {
namespace {
constexpr auto rgba = DXGI_FORMAT_R8G8B8A8_UNORM;
constexpr auto depthFmt = DXGI_FORMAT_D32_FLOAT;
struct TestWindow {
    static constexpr DWORD gameStyle = WS_OVERLAPPEDWINDOW & ~(WS_THICKFRAME | WS_MAXIMIZEBOX);
    HWND window = nullptr;
    wire::Display mode{};
    bool gameWindow = false;
    bool running = false, closed = false, waitingForKey = false, interactive = false;
    input::Queue inputEvents;
    DepthView depthView = DepthView::off;
    bool camera = false, locked = false, alt = false, moving = false;
    RECT cameraClip{};
    WindowActivity activity() const {
        if (IsIconic(window))
            return WindowActivity::minimized;
        if (!closed && GetForegroundWindow() == window && GetFocus() == window && IsWindowVisible(window))
            return WindowActivity::foreground;
        return WindowActivity::background;
    }
    bool foreground() const { return activity() == WindowActivity::foreground; }
    void unlock() {
        inputEvents.clearLook();
        if (locked) {
            locked = false;
            ClipCursor(nullptr);
            SetCursor(camera || !foreground() ? LoadCursorW(nullptr, IDC_ARROW) : nullptr);
        }
    }
    // Acquire only when the prompt appears. Later window moves may update
    // an existing clip, but returning to the game must not grab the mouse.
    void clipTitleCursor() {
        RECT client{};
        POINT origin{}, pointer{};
        if (!foreground() || !GetClientRect(window, &client) || IsRectEmpty(&client) ||
            !ClientToScreen(window, &origin) || !GetCursorPos(&pointer))
            return unlock();
        const LONG width = client.right, height = client.bottom;
        OffsetRect(&client, origin.x, origin.y);
        if (!ClipCursor(&client))
            return unlock();
        locked = true;
        // Keep the current position inside the window. From outside, avoid
        // leaving the software pointer almost invisible on the bottom/right edge.
        if (!PtInRect(&client, pointer) && foreground())
            SetCursorPos(origin.x + width / 2, origin.y + height / 2);
        if (!foreground() || !GetCursorPos(&pointer))
            return unlock();
        SetCursor(nullptr);
        // Clipping an already stationary mouse need not generate WM_MOUSEMOVE.
        inputEvents.pointer(wire::InputKind::motion, pointer.x - origin.x, pointer.y - origin.y, width, height);
    }
    void syncCamera(bool reposition = false) {
        if (!camera || alt || moving || !foreground()) {
            if (locked)
                unlock();
            return;
        }
        if (locked && !reposition) {
            // ClipCursor is shared desktop state. Windows can discard the
            // clip without delivering a focus or capture change to this HWND.
            RECT actual{};
            if (GetClipCursor(&actual) && EqualRect(&actual, &cameraClip))
                return;
        }
        RECT client{};
        if (!GetClientRect(window, &client) || IsRectEmpty(&client))
            return unlock();
        POINT p{client.right / 2, client.bottom / 2};
        if (!ClientToScreen(window, &p))
            return unlock();
        // Raw input remains relative at the edge. Confine only while this
        // game window has focus, without feeding cursor warps to the camera.
        const RECT center{p.x, p.y, p.x + 1, p.y + 1};
        if (!ClipCursor(&center))
            return unlock();
        cameraClip = center;
        locked = true;
        SetCursor(nullptr);
    }
    void resumeMovement() {
        // A reset releases the guest's keys. A movement key held through
        // the transition will only produce repeats, which the UI ignores.
        if (camera && foreground() && !alt)
            for (auto key : {'W', 'A', 'S', 'D'})
                if (GetKeyState(key) & 0x8000)
                    inputEvents.key(input::scancode(key), true);
    }
    void setCamera(bool enabled) {
        if (!interactive || camera == enabled)
            return;
        camera = enabled;
        if (GetCapture() == window)
            ReleaseCapture();
        inputEvents.reset();
        syncCamera();
        resumeMovement();
    }
    bool handle(HWND hwnd, UINT message, WPARAM w, LPARAM l) {
        using Kind = wire::InputKind;
        // Local diagnostics never enter the original input queue.
        if (w == VK_F7 && (message == WM_KEYDOWN || message == WM_KEYUP)) {
            if (message == WM_KEYDOWN && !(l & (1u << 30)))
                depthView = depthView == DepthView::motion    ? DepthView::objects
                            : depthView == DepthView::objects ? DepthView::off
                                                              : DepthView::motion;
            return true;
        }
        if (w == VK_F6 && (message == WM_KEYDOWN || message == WM_KEYUP)) {
            if (message == WM_KEYDOWN && !(l & (1u << 30)))
                depthView = depthView == DepthView::off || depthView >= DepthView::motion
                                ? DepthView::grayscale
                            : depthView == DepthView::grayscale ? DepthView::camera
                                                                : DepthView::off;
            return true;
        }
        switch (message) {
        case WM_INPUT:
            if (locked && GET_RAWINPUT_CODE_WPARAM(w) == RIM_INPUT) {
                RAWINPUT data{};
                UINT bytes = sizeof data;
                if (GetRawInputData(reinterpret_cast<HRAWINPUT>(l), RID_INPUT, &data, &bytes,
                                    sizeof(RAWINPUTHEADER)) == sizeof data &&
                    data.header.dwType == RIM_TYPEMOUSE && !(data.data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE))
                    inputEvents.relative(data.data.mouse.lLastX, data.data.mouse.lLastY);
            }
            break; // DefWindowProc cleans up foreground raw input.
        case WM_MOUSEMOVE:
        case WM_LBUTTONDOWN:
        case WM_LBUTTONUP:
        case WM_RBUTTONDOWN:
        case WM_RBUTTONUP: {
            const auto kind = message == WM_LBUTTONDOWN   ? Kind::press
                              : message == WM_LBUTTONUP   ? Kind::release
                              : message == WM_RBUTTONDOWN ? Kind::rightPress
                              : message == WM_RBUTTONUP   ? Kind::rightRelease
                                                          : Kind::motion;
            if (camera) {
                if (locked && message != WM_MOUSEMOVE)
                    inputEvents.pointer(kind, 640, 360, 1280, 720);
                return true;
            }
            RECT client{};
            if (!GetClientRect(hwnd, &client) || IsRectEmpty(&client))
                return false;
            // Track real drags outside the client. A queued click can outlive
            // the physical button, in which case a late capture would generate
            // a spurious move at the current desktop cursor position.
            if ((message == WM_LBUTTONDOWN && (GetKeyState(VK_LBUTTON) & 0x8000)) ||
                (message == WM_RBUTTONDOWN && (GetKeyState(VK_RBUTTON) & 0x8000)))
                SetCapture(hwnd);
            if (message == WM_MOUSEMOVE &&
                ((inputEvents.down && !(w & MK_LBUTTON)) || (inputEvents.rightDown && !(w & MK_RBUTTON))))
                return true;
            inputEvents.pointer(kind, GET_X_LPARAM(l), GET_Y_LPARAM(l), client.right, client.bottom);
            if ((message == WM_LBUTTONUP || message == WM_RBUTTONUP) && !inputEvents.down &&
                !inputEvents.rightDown && GetCapture() == hwnd)
                ReleaseCapture();
            return true;
        }
        case WM_SYSKEYDOWN:
        case WM_SYSKEYUP:
        case WM_KEYDOWN:
        case WM_KEYUP: {
            if (w == VK_MENU) {
                alt = message == WM_SYSKEYDOWN || message == WM_KEYDOWN;
                if (camera && alt && inputEvents.down)
                    inputEvents.pointer(Kind::release, 640, 360, 1280, 720);
                if (camera && alt && inputEvents.rightDown)
                    inputEvents.pointer(Kind::rightRelease, 640, 360, 1280, 720);
                syncCamera();
                return true;
            }
            auto scan = input::scancode(static_cast<unsigned>(w), static_cast<unsigned>(l));
            if (message == WM_SYSKEYDOWN || message == WM_SYSKEYUP) {
                // A movement key pressed before Alt may be released while
                // Alt is down. Still let Windows process its own shortcuts.
                if (camera && message == WM_SYSKEYUP && scan)
                    inputEvents.key(scan, false);
                break;
            }
            if (!scan)
                return false;
            if (message == WM_KEYUP || !(l & (1u << 30)))
                inputEvents.key(scan, message == WM_KEYDOWN);
            return true;
        }
        case WM_SETFOCUS:
            alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
            syncCamera();
            resumeMovement();
            break;
        case WM_ENTERSIZEMOVE:
            moving = true;
            unlock();
            break;
        case WM_EXITSIZEMOVE:
            moving = false;
            syncCamera();
            break;
        case WM_MOVE:
        case WM_SIZE:
            syncCamera(true);
            break;
        case WM_KILLFOCUS:
        case WM_CANCELMODE:
        case WM_DESTROY:
            moving = false;
            unlock();
            inputEvents.reset();
            if (GetCapture() == hwnd)
                ReleaseCapture();
            break;
        case WM_CAPTURECHANGED:
            if (inputEvents.down || inputEvents.rightDown)
                inputEvents.reset();
            break;
        }
        return false;
    }
    ~TestWindow() {
        unlock();
        if (window && IsWindow(window))
            DestroyWindow(window);
    }
    void create(bool film, wire::Display initialDisplay) {
        gameWindow = film;
        WNDCLASSEXW cls{};
        cls.cbSize = sizeof cls;
        cls.lpfnWndProc = [](HWND hwnd, UINT message, WPARAM w, LPARAM l) -> LRESULT {
            auto* display = reinterpret_cast<TestWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
            if (message == WM_NCCREATE) {
                display = static_cast<TestWindow*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
                SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(display));
            }
            if (display && display->gameWindow && message == WM_DPICHANGED) {
                // Keep the selected pixel size when the non-client DPI changes.
                const auto& suggested = *reinterpret_cast<const RECT*>(l);
                RECT area{};
                if (display->bounds(MonitorFromRect(&suggested, MONITOR_DEFAULTTONEAREST), HIWORD(w), area))
                    SetWindowPos(hwnd, nullptr, area.left, area.top, area.right - area.left,
                                 area.bottom - area.top, SWP_NOACTIVATE | SWP_NOZORDER);
                return 0;
            }
            if (display && display->running) {
                if (message == WM_CLOSE) {
                    display->closed = true;
                    display->unlock();
                    ShowWindow(hwnd, SW_HIDE);
                    return 0;
                }
                // Accept an initial key press only. A held key from the intro,
                // its release and system shortcuts must not dismiss the title.
                if (display->waitingForKey &&
                    (message == WM_LBUTTONDOWN || (message == WM_KEYDOWN && !(l & (1u << 30))))) {
                    display->unlock();
                    display->waitingForKey = false;
                    display->inputEvents.advanceTitle();
                    return 0;
                }
                if (display->waitingForKey) {
                    switch (message) {
                    case WM_MOUSEMOVE:
                        if (display->foreground() && display->handle(hwnd, message, w, l))
                            return 0;
                        break;
                    case WM_MOVE:
                    case WM_SIZE:
                        if (display->locked)
                            display->clipTitleCursor();
                        break;
                    case WM_ENTERSIZEMOVE:
                    case WM_KILLFOCUS:
                    case WM_CANCELMODE:
                    case WM_DESTROY:
                        display->unlock();
                        display->inputEvents = {};
                        break;
                    }
                }
                if (message == WM_SETCURSOR && LOWORD(l) == HTCLIENT &&
                    (display->interactive || (display->waitingForKey && display->foreground()))) {
                    SetCursor(display->camera && !display->locked ? LoadCursorW(nullptr, IDC_ARROW)
                                                                  : nullptr);
                    return TRUE;
                }
                if (display->interactive && display->handle(hwnd, message, w, l))
                    return 0;
            }
            return DefWindowProcW(hwnd, message, w, l);
        };
        cls.hInstance = GetModuleHandleW(nullptr);
        cls.lpszClassName = L"GMV-DXGI-Probe";
        cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        auto icon = [&](int width, int height) {
            return static_cast<HICON>(LoadImageW(cls.hInstance, MAKEINTRESOURCEW(IDI_GANGSTARMV), IMAGE_ICON,
                                                 GetSystemMetrics(width), GetSystemMetrics(height),
                                                 LR_SHARED));
        };
        cls.hIcon = icon(SM_CXICON, SM_CYICON);
        cls.hIconSm = icon(SM_CXSMICON, SM_CYSMICON);
        if (!RegisterClassExW(&cls) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
            win::fail("RegisterClassEx");
        const DWORD style = film ? gameStyle : WS_OVERLAPPEDWINDOW;
        const auto title =
            film ? L"Gangstar: Miami Vindication | Direct3D 12" : L"GMV   /   D3D12 合成画面测试";
        window = CreateWindowExW(0, cls.lpszClassName, title, style, CW_USEDEFAULT, CW_USEDEFAULT, 640, 510,
                                 nullptr, nullptr, cls.hInstance, this);
        if (!window)
            win::fail("CreateWindow");
        if (film) {
            // This window has game controls only. An active IME otherwise
            // consumes letter keys for composition before WM_KEYDOWN.
            ImmAssociateContext(window, nullptr);
            resize(initialDisplay);
        }
    }
    bool bounds(HMONITOR monitor, UINT dpi, RECT& area) const {
        MONITORINFO info{sizeof info};
        if (!GetMonitorInfoW(monitor, &info))
            return false;
        // Borderless fullscreen never changes Windows' display mode. Keep
        // large windowed modes inside the work area, at the same aspect ratio.
        area = mode.fullscreen ? info.rcMonitor : info.rcWork;
        if (!mode.fullscreen) {
            RECT border{};
            if (!AdjustWindowRectExForDpi(&border, gameStyle, FALSE, 0, dpi))
                return false;
            const auto dx = border.right - border.left, dy = border.bottom - border.top;
            const auto w = area.right - area.left, h = area.bottom - area.top;
            const double scale = std::min({1., double(w - dx) / mode.w, double(h - dy) / mode.h});
            const auto cx = LONG(mode.w * scale) + dx, cy = LONG(mode.h * scale) + dy;
            area.left += (w - cx) / 2;
            area.top += (h - cy) / 2;
            area.right = area.left + cx;
            area.bottom = area.top + cy;
        }
        return true;
    }
    void resize(wire::Display requested) {
        if (!window || closed)
            return;
        mode = requested;
        RECT area{};
        if (!bounds(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), GetDpiForWindow(window), area))
            win::fail("Game window bounds");
        const auto style =
            (mode.fullscreen ? WS_POPUP : gameStyle) | (IsWindowVisible(window) ? WS_VISIBLE : 0);
        if (!SetWindowLongPtrW(window, GWL_STYLE, style) ||
            !SetWindowPos(window, nullptr, area.left, area.top, area.right - area.left,
                          area.bottom - area.top, SWP_FRAMECHANGED | SWP_NOACTIVATE | SWP_NOZORDER))
            win::fail("Resize game window");
    }
    void pump() {
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (!IsWindow(window))
            throw std::runtime_error("Test window closed");
        if (camera) {
            // Alt+Tab may send the release to another window.
            if (alt && foreground() && !(GetAsyncKeyState(VK_MENU) & 0x8000))
                alt = false;
            syncCamera();
        } else if (waitingForKey && locked && !foreground())
            unlock();
    }
};
void createDevice(bool warp, ComPtr<IDXGIFactory4>& factory, ComPtr<ID3D12Device>& device,
                  std::wstring& adapterName) {
    check(CreateDXGIFactory2(0, IID_PPV_ARGS(&factory)), "CreateDXGIFactory2");
    ComPtr<IDXGIAdapter1> adapter;
    if (warp)
        check(factory->EnumWarpAdapter(IID_PPV_ARGS(&adapter)), "EnumWarpAdapter");
    else {
        for (UINT i = 0;; i++) {
            ComPtr<IDXGIAdapter1> a;
            const HRESULT hr = factory->EnumAdapters1(i, &a);
            if (hr == DXGI_ERROR_NOT_FOUND)
                break;
            check(hr, "EnumAdapters1");
            DXGI_ADAPTER_DESC1 desc{};
            check(a->GetDesc1(&desc), "GetDesc1");
            if (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)
                continue;
            if (SUCCEEDED(
                    D3D12CreateDevice(a.Get(), D3D_FEATURE_LEVEL_11_0, __uuidof(ID3D12Device), nullptr))) {
                adapter = a;
                break;
            }
        }
        if (!adapter)
            throw std::runtime_error("No D3D12 hardware adapter. Try --self-test --warp.");
    }
    DXGI_ADAPTER_DESC1 info{};
    check(adapter->GetDesc1(&info), "GetDesc1");
    adapterName = info.Description;
    check(D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device)),
          "D3D12CreateDevice");
}
} // namespace

static bool checkFormat(ID3D12Device* device, const wire::Format& f) {
    using F = wire::Format;
    // The game always requests four samples, even when using post-process AA.
    if (!f.valid() || f.flags != (F::doubleBuffer | F::multisample | F::hardware | F::noRecovery) ||
        f.color != 32 || f.depth != 24 || f.stencil || f.alpha || f.sampleBuffers != 1 || f.samples != 4 ||
        uint64_t(f.w) * f.h > 16777216)
        return false;
    // D24S8 provides a 24-bit depth plane. The stencil plane is unused.
    constexpr auto z = DXGI_FORMAT_D24_UNORM_S8_UINT;
    Resource colorTarget, depthTarget, reverseZ, velocity;
    auto test = [&](DXGI_FORMAT fmt, bool depth, Resource& target) {
        D3D12_FEATURE_DATA_FORMAT_SUPPORT support{};
        support.Format = fmt;
        const auto use = depth ? D3D12_FORMAT_SUPPORT1_DEPTH_STENCIL : D3D12_FORMAT_SUPPORT1_RENDER_TARGET;
        if (FAILED(device->CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT, &support, sizeof support)) ||
            !(support.Support1 & use))
            return false;
        D3D12_FEATURE_DATA_MULTISAMPLE_QUALITY_LEVELS levels{fmt, f.samples};
        if (FAILED(device->CheckFeatureSupport(D3D12_FEATURE_MULTISAMPLE_QUALITY_LEVELS, &levels,
                                               sizeof levels)) ||
            !levels.NumQualityLevels)
            return false;
        if (!f.w)
            return true; // No client area yet. Only answer the capabilities query.
        auto desc =
            tex(f.w, f.h, fmt,
                depth ? D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL : D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
        const auto state = depth ? D3D12_RESOURCE_STATE_DEPTH_WRITE : D3D12_RESOURCE_STATE_RENDER_TARGET;
        target = createResource(device, desc, D3D12_HEAP_TYPE_DEFAULT, state);
        return true;
    };
    return test(rgba, false, colorTarget) && test(z, true, depthTarget) &&
           test(DXGI_FORMAT_R32_FLOAT, false, reverseZ) && test(DXGI_FORMAT_R16G16_FLOAT, false, velocity);
}

struct Renderer::Impl {
    const bool film;
    UINT width, height;
    bool fullscreen = false, hidden = false;
    wire::Graphics graphics{};
    UINT swapFlags = 0;
    TestWindow display;
    std::wstring adapterName;
    ComPtr<ID3D12Device> device;
    ComPtr<ID3D12CommandQueue> queue;
    ComPtr<IDXGIFactory4> factory;
    SwapChain chain;
    Resource backBuffers[3];
    UINT bufferCount = 2;
    std::optional<win::Handle> frameReady;
    ComPtr<ID3D12CommandAllocator> allocator, spare;
    ComPtr<ID3D12GraphicsCommandList> list;
    ComPtr<ID3D12RootSignature> root;
    ComPtr<ID3D12PipelineState> pipeline;
    ComPtr<ID3D12DescriptorHeap> rtv, dsv, srv, compositeRtv, overlayDsv;
    ComPtr<ID3D12Fence> fence;
    ComPtr<ID3D12InfoQueue> diagnostics;
    win::Handle completed{CreateEventW(nullptr, FALSE, FALSE, nullptr)};
    UINT64 frameId = 0;
    UINT64 pendingFence = 0;
    Resource upload, color, depth, texture, readback, presentation, overlayDepth;
    std::unique_ptr<Smaa> smaa;
    std::unique_ptr<SceneDepth> sceneDepth;
    std::unique_ptr<Reflections> reflections;
    std::unique_ptr<PostProcess> postProcess;
    Resource resolvedScene;
    bool hasReflectors = false, skyBackground = false;
    SceneFrame sceneFrame{};
    UINT renderWidth = width, renderHeight = height;
    MeshHistory meshes;
    std::unique_ptr<Effects> effects;
    bool probeEffects = false;
    std::future<std::unique_ptr<Effects>> preparing;
    std::array<uint64_t, 4> upscaledFrames{};
    uint64_t resetFrames{};
    std::chrono::steady_clock::time_point lastScene{};
    float jitterX{}, jitterY{};
    wire::Phase lastPhase{};
    WindowActivity lastActivity = WindowActivity::foreground;
    bool lastGameCamera = false;
    uint64_t coveredCutouts = 0;
    uint64_t smaaFrameCount = 0, multisampledFrames = 0, unfilteredFrames = 0;
    static constexpr UINT uiLimit = wire::maxFrameDraws + 1; // reserve one slot for the sky billboard
    struct CachedTexture {
        uint32_t revision;
        wire::ImageFormat format;
        uint64_t size;
        Resource texture;
        UINT w, h;
        UINT64 descriptorFrame = UINT64_MAX;
        D3D12_GPU_DESCRIPTOR_HANDLE descriptor{};
    };
    std::unordered_map<uint32_t, CachedTexture> cache;
    std::unordered_map<UINT, std::pair<ComPtr<ID3D12RootSignature>, ComPtr<ID3D12PipelineState>>> states;
    Resource geometry;
    // Each allocator owns a small reusable area for newly streamed
    // textures. Excess uploads use the original dedicated staging path.
    static constexpr UINT64 stagingSize = 2ull << 20;
    Resource textureStaging;
    uint8_t* stagingData = nullptr;
    UINT64 stagingUsed = 0;
    uint8_t* geometryData = nullptr;
    D3D12_GPU_VIRTUAL_ADDRESS geometryAddress = 0;
    UINT boundState = UINT_MAX;
    struct Draw {
        UINT state, indexCount, alphaFunc, blend;
        float alphaRef;
        wire::DepthRange depthRange;
        D3D12_RECT scissor;
        D3D_PRIMITIVE_TOPOLOGY topology;
        D3D12_GPU_DESCRIPTOR_HANDLE texture;
        D3D12_VERTEX_BUFFER_VIEW vertices, previous;
        D3D12_INDEX_BUFFER_VIEW indices;
        D3D12_VERTEX_BUFFER_VIEW gloss{};
        UINT surface = 0;
        UINT light = 0;
        float night = 0, opacity = 1;
        UINT skyline = 0;
        float texelsX = 0, texelsY = 0;
    };
    // Pinned in the current geometry upload arena, like the previous
    // positions. The final camera is known at swap, before queue submission.
    uint8_t* skyVertices = nullptr;
    bool lamps = false, windows = false;
    std::vector<Draw> overlays;
    std::vector<PostProcess::ShadowDraw> casters;
    bool hasScene = false, composited = false;
    bool captureDepth = true, auxiliary = true, depthOnly = false;
    std::vector<Resource> inFlight, previousUploads;
    UINT slotBase = 0;
    // Shader-visible scene descriptors retire behind the same fence as
    // the current allocator, geometry arena and texture descriptors.
    UINT frameSlot() const { return slotBase / uiLimit; }
    uint64_t cachedBytes = 0;
    UINT slots = 0, geometryUsed = 0;
    bool recording = false;
    std::array<float, 4> optimizedClear{};
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT readLayout{}, textureLayout{};
    static constexpr UINT indexOffset = sizeof(wire::Vertex) * 12;
    static constexpr UINT textureOffset = D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT;
    static_assert(indexOffset + sizeof(wire::Frame::indices) <= textureOffset);

    void descriptors(ComPtr<ID3D12DescriptorHeap>& dest, D3D12_DESCRIPTOR_HEAP_TYPE type) {
        D3D12_DESCRIPTOR_HEAP_DESC d{};
        d.Type = type;
        // Two frame slots, each with a base and an optional environment SRV per draw.
        d.NumDescriptors = type == D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV && film ? 4 * uiLimit : 1;
        if (type == D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV)
            d.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        check(device->CreateDescriptorHeap(&d, IID_PPV_ARGS(&dest)), "CreateDescriptorHeap");
    }
    Impl(bool warp, bool debug, bool window, Mode mode, wire::Display initialDisplay)
        : film(mode != Mode::fixture), width(film ? media::width : wire::width),
          height(film ? media::height : wire::height) {
        hidden = mode == Mode::hiddenMovie;
        if (hidden) {
            mode = Mode::movie;
            window = true;
        }
        completed.checked("create fence event");
        if (debug) {
            ComPtr<ID3D12Debug> layer;
            check(D3D12GetDebugInterface(IID_PPV_ARGS(&layer)), "D3D12 debug layer unavailable");
            layer->EnableDebugLayer();
        }
        createDevice(warp, factory, device, adapterName);
        if (debug) {
            check(device.As(&diagnostics), "D3D12InfoQueue");
            ComPtr<ID3D12InfoQueue1> callbackQueue;
            if (SUCCEEDED(device.As(&callbackQueue))) {
                DWORD cookie = 0;
                check(callbackQueue->RegisterMessageCallback(
                          [](D3D12_MESSAGE_CATEGORY, D3D12_MESSAGE_SEVERITY severity, D3D12_MESSAGE_ID id,
                             LPCSTR info, void*) {
                              if (severity <= D3D12_MESSAGE_SEVERITY_WARNING) {
                                  std::fprintf(stderr, "D3D12 [%d] %s\n", int(id), info);
                                  std::fflush(stderr);
                              }
                          },
                          D3D12_MESSAGE_CALLBACK_FLAG_NONE, nullptr, &cookie),
                      "RegisterMessageCallback");
            }
        }
        D3D12_COMMAND_QUEUE_DESC q{};
        check(device->CreateCommandQueue(&q, IID_PPV_ARGS(&queue)), "CreateCommandQueue");
        probeEffects = !warp && mode == Mode::movie;
        if (window) {
            // DXGI stretches the native movie buffer to the saved window bounds.
            display.create(film, initialDisplay);
            makeChain();
            if (!film)
                ShowWindow(display.window, SW_SHOWNOACTIVATE);
        }
        check(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator)),
              "CreateCommandAllocator");
        if (mode == Mode::movie)
            check(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&spare)),
                  "Create second frame allocator");
        check(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator.Get(), nullptr,
                                        IID_PPV_ARGS(&list)),
              "CreateCommandList");
        check(list->Close(), "initial Close");
        check(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)), "CreateFence");
        descriptors(rtv, D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        descriptors(dsv, D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
        descriptors(srv, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        if (mode == Mode::movie)
            descriptors(compositeRtv, D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        createTargets();
        auto input = film ? tex(width, height * 3 / 2, DXGI_FORMAT_R8_UNORM, D3D12_RESOURCE_FLAG_NONE)
                            : tex(2, 2, rgba, D3D12_RESOURCE_FLAG_NONE);
        texture =
            createResource(device.Get(), input, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COPY_DEST);
        device->CreateShaderResourceView(texture.Get(), nullptr, srv->GetCPUDescriptorHandleForHeapStart());
        device->GetCopyableFootprints(&input, 0, 1, textureOffset, &textureLayout, nullptr, nullptr, nullptr);
        upload =
            createResource(device.Get(),
                           buffer(textureLayout.Offset + uint64_t(input.Height) *
                                                             textureLayout.Footprint.RowPitch),
                           D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ);
        makePipeline();
    }
    void makeChain() {
        frameReady.reset();
        swapFlags = 0;
        DXGI_SWAP_CHAIN_DESC1 d{};
        d.Width = width;
        d.Height = height;
        d.Format = rgba;
        d.SampleDesc.Count = 1;
        d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        d.BufferCount = 2;
        d.Scaling = DXGI_SCALING_STRETCH;
        d.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        ComPtr<IDXGIFactory5> caps;
        BOOL tearing = FALSE;
        if (film && SUCCEEDED(factory.As(&caps)) &&
            SUCCEEDED(
                caps->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &tearing, sizeof tearing)) &&
            tearing)
            swapFlags = DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING;
        d.Flags = swapFlags;
        bufferCount = d.BufferCount;
        if (!graphics.fg || !effects->create({factory.Get(), device.Get(), queue.Get(), display.window, d},
                                             chain, graphics.fg)) {
            graphics.fg = wire::Off;
            ComPtr<IDXGISwapChain1> swap;
            // Keep a free destination when the compositor is still reading
            // the last flip. FG providers keep their own two-buffer contract.
            if (film) {
                d.BufferCount = 3;
                d.Flags |= DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;
            }
            auto create = [&] {
                return factory->CreateSwapChainForHwnd(queue.Get(), display.window, &d, nullptr, nullptr,
                                                       swap.ReleaseAndGetAddressOf());
            };
            auto hr = create();
            if (FAILED(hr) && d.BufferCount != bufferCount) {
                d.BufferCount = bufferCount;
                d.Flags = swapFlags;
                hr = create();
            }
            check(hr, "CreateSwapChainForHwnd");
            check(swap.As(&chain), "IDXGISwapChain3");
            bufferCount = d.BufferCount;
            swapFlags = d.Flags;
            if ((swapFlags & DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT) &&
                SUCCEEDED(chain->SetMaximumFrameLatency(2)))
                if (auto h = chain->GetFrameLatencyWaitableObject())
                    frameReady.emplace(h);
        }
        acquireBuffers();
    }
    void acquireBuffers() {
        for (UINT i = 0; i < bufferCount; i++) {
            check(chain->GetBuffer(i, IID_PPV_ARGS(&backBuffers[i])), "GetBuffer");
            backBuffers[i]->SetName(i == 2 ? L"GMV Back 2" : i ? L"GMV Back 1" : L"GMV Back 0");
        }
    }
    void createColor() {
        // The game writes UNORM. SMAA and temporal upscalers read it through an sRGB view.
        const auto format = graphics.upscale() || graphics.activeAA() == wire::AntiAliasing::smaa
                                ? DXGI_FORMAT_R8G8B8A8_TYPELESS
                                : rgba;
        D3D12_CLEAR_VALUE black{};
        black.Format = rgba;
        std::copy(optimizedClear.begin(), optimizedClear.end(), black.Color);
        auto output = tex(renderWidth, renderHeight, format, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
        output.SampleDesc.Count = graphics.samples();
        color = createResource(device.Get(), output, D3D12_HEAP_TYPE_DEFAULT,
                               D3D12_RESOURCE_STATE_RENDER_TARGET, &black);
        D3D12_RENDER_TARGET_VIEW_DESC view{};
        view.Format = rgba;
        view.ViewDimension =
            graphics.samples() > 1 ? D3D12_RTV_DIMENSION_TEXTURE2DMS : D3D12_RTV_DIMENSION_TEXTURE2D;
        device->CreateRenderTargetView(color.Get(), &view, rtv->GetCPUDescriptorHandleForHeapStart());
        if (graphics.upscale()) {
            // UI-only startup clears also need the exact optimized clear value
            // on their full-resolution destination.
            const auto dst = tex(width, height, rgba, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
            presentation = createResource(device.Get(), dst, D3D12_HEAP_TYPE_DEFAULT,
                                          D3D12_RESOURCE_STATE_COPY_SOURCE, &black);
            device->CreateRenderTargetView(presentation.Get(), &view,
                                           compositeRtv->GetCPUDescriptorHandleForHeapStart());
        }
    }
    void createTargets() {
        presentation.Reset();
        createColor();
        D3D12_CLEAR_VALUE farPlane{};
        farPlane.Format = film ? DXGI_FORMAT_D24_UNORM_S8_UINT : depthFmt;
        farPlane.DepthStencil.Depth = 1.f;
        auto z = tex(renderWidth, renderHeight, farPlane.Format, D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL);
        z.SampleDesc.Count = graphics.samples();
        depth = createResource(device.Get(), z, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_DEPTH_WRITE,
                               &farPlane);
        device->CreateDepthStencilView(depth.Get(), nullptr, dsv->GetCPUDescriptorHandleForHeapStart());
        const auto output = tex(width, height, rgba, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
        UINT64 bytes = 0;
        device->GetCopyableFootprints(&output, 0, 1, 0, &readLayout, nullptr, nullptr, &bytes);
        readback = createResource(device.Get(), buffer(bytes), D3D12_HEAP_TYPE_READBACK,
                                  D3D12_RESOURCE_STATE_COPY_DEST);
        if (compositeRtv) {
            if (!sceneDepth)
                sceneDepth = std::make_unique<SceneDepth>(device.Get());
            sceneDepth->resize(device.Get(), renderWidth, renderHeight, graphics.samples(), width, height,
                               graphics.upscale() != 0);
            reflections.reset();
            if (graphics.enhancements.reflections)
                reflections = std::make_unique<Reflections>(device.Get(), renderWidth, renderHeight,
                                                            graphics.samples(), sceneDepth->effectDepth());
            auto* mask = graphics.upscale() && reflections ? reflections->material() : nullptr;
            sceneDepth->setReflectionMask(device.Get(), mask);
            postProcess.reset();
            if (graphics.enhancements.ssao || graphics.enhancements.bloom ||
                graphics.enhancements.dynamicShadows || graphics.enhancements.fog)
                postProcess = std::make_unique<PostProcess>(device.Get(), renderWidth, renderHeight,
                                                            sceneDepth->effectDepth(), graphics.enhancements);
            resolvedScene.Reset();
            if (graphics.samples() > 1 && (reflections || postProcess)) {
                auto single = tex(renderWidth, renderHeight, rgba, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
                resolvedScene = createResource(device.Get(), single, D3D12_HEAP_TYPE_DEFAULT,
                                               D3D12_RESOURCE_STATE_RENDER_TARGET);
            }
            // The HUD is drawn after scene AA on a single-sample surface.
            if (graphics.activeAA() == wire::AntiAliasing::smaa) {
                if (!smaa)
                    smaa = std::make_unique<Smaa>(device.Get());
                smaa->resize(device.Get(), width, height);
                presentation = smaa->surface();
            } else {
                smaa.reset();
                if (!graphics.upscale())
                    presentation = createResource(device.Get(), output, D3D12_HEAP_TYPE_DEFAULT,
                                                  D3D12_RESOURCE_STATE_COPY_SOURCE);
            }
            // HUD depth must match both the samples and dimensions of the output.
            if (graphics.samples() > 1 || graphics.upscale()) {
                z.Width = width;
                z.Height = height;
                if (!overlayDsv)
                    descriptors(overlayDsv, D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
                z.SampleDesc.Count = 1;
                overlayDepth = createResource(device.Get(), z, D3D12_HEAP_TYPE_DEFAULT,
                                              D3D12_RESOURCE_STATE_DEPTH_WRITE, &farPlane);
                device->CreateDepthStencilView(overlayDepth.Get(), nullptr,
                                               overlayDsv->GetCPUDescriptorHandleForHeapStart());
            } else
                overlayDepth.Reset();
            if (!graphics.upscale()) {
                D3D12_RENDER_TARGET_VIEW_DESC view{};
                view.Format = rgba;
                view.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
                device->CreateRenderTargetView(presentation.Get(), &view,
                                               compositeRtv->GetCPUDescriptorHandleForHeapStart());
            }
            composited = false;
        }
    }
    void resize(wire::Display mode, wire::Graphics next) {
        next.constrain(effects ? effects->caps() : wire::Capabilities{});
        const bool sizeChanged = width != mode.w || height != mode.h;
        const bool replaceChain = graphics.fg != next.fg || (sizeChanged && next.fg);
        const bool targetChanged = replaceChain || sizeChanged || graphics.activeAA() != next.activeAA() ||
                                   graphics.enhancements.reflections != next.enhancements.reflections ||
                                   graphics.enhancements.dynamicShadows != next.enhancements.dynamicShadows ||
                                   graphics.enhancements.fog != next.enhancements.fog ||
                                   graphics.enhancements.ssao != next.enhancements.ssao ||
                                   graphics.enhancements.bloom != next.enhancements.bloom ||
                                   graphics.upscale() != next.upscale() ||
                                   (next.upscale() && graphics.quality != next.quality);
        if (targetChanged || fullscreen != bool(mode.fullscreen))
            sceneFrame = {sceneFrame.number};
        graphics = next;
        if (!targetChanged && fullscreen == bool(mode.fullscreen) &&
            (!display.window || display.mode == mode))
            return;
        if (recording) {
            flush();
            retireUI();
        }
        if (targetChanged) {
            drain();
            if (effects)
                effects->wait();
            width = mode.w;
            height = mode.h;
            renderWidth = width;
            renderHeight = height;
            meshes.commit(false);
            if ((replaceChain || sizeChanged) && chain) {
                for (auto& b : backBuffers)
                    b.Reset();
                if (replaceChain) {
                    effects->stop(chain);
                    makeChain();
                } else {
                    check(chain->ResizeBuffers(bufferCount, width, height, rgba, swapFlags), "ResizeBuffers");
                    acquireBuffers();
                }
            }
            color.Reset();
            depth.Reset();
            readback.Reset();
            if (effects)
                effects->release();
            if (graphics.upscale() &&
                !effects->configure(device.Get(), width, height, graphics, renderWidth, renderHeight)) {
                graphics.sr = wire::Off;
                renderWidth = width;
                renderHeight = height;
            }
            createTargets();
        }
        fullscreen = mode.fullscreen != 0;
        if (display.mode != mode)
            display.resize(mode);
    }

    void makePipeline(const wire::UiBatch* ui = nullptr, bool coverage = false) {
        root.Reset();
        pipeline.Reset();
        const bool paint = reflections && ui && ui->reflector == wire::Reflector::vehicle;
        D3D12_DESCRIPTOR_RANGE range{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, paint ? 2u : 1u, 0, 0, 0};
        D3D12_ROOT_PARAMETER params[2]{};
        auto& param = params[0];
        params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        params[1].Constants = {0, 0, 14};
        params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
        param.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        param.DescriptorTable = {1, &range};
        param.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_STATIC_SAMPLER_DESC samplers[2]{};
        auto& sampler = samplers[0];
        sampler.Filter =
            ui && ui->linear ? D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT : D3D12_FILTER_MIN_MAG_MIP_POINT;
        sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        if (ui && (ui->repeat & 1))
            sampler.AddressU = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
        if (ui && (ui->repeat & 2))
            sampler.AddressV = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
        sampler.ComparisonFunc = D3D12_COMPARISON_FUNC_ALWAYS;
        const bool scene = ui && ui->layer == wire::Layer::scene;
        sampler.MaxAnisotropy = 1;
        if (scene && ui->linear && graphics.anisotropy != wire::Graphics::afOff) {
            sampler.Filter = D3D12_FILTER_ANISOTROPIC;
            sampler.MaxAnisotropy = graphics.anisotropy;
        }
        sampler.MaxLOD = D3D12_FLOAT32_MAX;
        sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        if (paint) {
            samplers[1] = sampler;
            samplers[1].ShaderRegister = 1;
            samplers[1].Filter = D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT;
            samplers[1].AddressU = samplers[1].AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        }
        D3D12_ROOT_SIGNATURE_DESC desc{ui ? 2u : 1u, params, paint ? 2u : 1u, samplers,
                                       D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
        ComPtr<ID3DBlob> blob, errors;
        check(D3D12SerializeRootSignature(&desc, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &errors),
              "SerializeRootSignature");
        check(device->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(),
                                          IID_PPV_ARGS(&root)),
              "CreateRootSignature");
        const D3D12_INPUT_ELEMENT_DESC elements[] = {
            {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
            {"COLOR", 0, rgba, 0, 20, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0}};
        D3D12_GRAPHICS_PIPELINE_STATE_DESC state{};
        state.pRootSignature = root.Get();
        state.VS = {g_vs, sizeof g_vs};
        state.PS = {g_ps, sizeof g_ps};
        state.InputLayout = {elements, 3};
        state.SampleMask = UINT_MAX;
        state.SampleDesc.Count = scene ? graphics.samples() : 1;
        state.RasterizerState.MultisampleEnable = state.SampleDesc.Count > 1;
        state.BlendState.AlphaToCoverageEnable = coverage;
        state.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
        state.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        state.RasterizerState.DepthClipEnable = TRUE;
        state.DepthStencilState.DepthEnable = TRUE;
        state.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
        state.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS;
        auto& blend = state.BlendState.RenderTarget[0];
        blend.BlendEnable = TRUE;
        blend.SrcBlend = D3D12_BLEND_SRC_ALPHA;
        blend.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
        blend.BlendOp = blend.BlendOpAlpha = D3D12_BLEND_OP_ADD;
        blend.SrcBlendAlpha = D3D12_BLEND_ONE;
        blend.DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
        blend.LogicOp = D3D12_LOGIC_OP_NOOP;
        blend.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
        state.NumRenderTargets = 1;
        state.RTVFormats[0] = rgba;
        state.DSVFormat = depthFmt;
        if (film) {
            state.VS = {g_movie_vs, sizeof g_movie_vs};
            state.PS = {g_movie_ps, sizeof g_movie_ps};
            state.InputLayout = {};
            state.DSVFormat = DXGI_FORMAT_D24_UNORM_S8_UINT;
            state.DepthStencilState.DepthEnable = FALSE;
            blend.BlendEnable = FALSE;
        }
        const D3D12_INPUT_ELEMENT_DESC uiElements[] = {
            {"POSITION", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,
             0},
            {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 16, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
            {"COLOR", 0, rgba, 0, 24, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
            {"PREVIOUS", 0, DXGI_FORMAT_R32G32B32_FLOAT, 1, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,
             0},
            {"NORMAL", 0, DXGI_FORMAT_R10G10B10A2_UNORM, 2, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 1, DXGI_FORMAT_R16G16_FLOAT, 2, 4, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0}};
        const D3D12_INPUT_ELEMENT_DESC nativePaint[]{uiElements[0], uiElements[1], uiElements[2],
                                                     uiElements[4], uiElements[5]};
        if (ui) {
            state.RasterizerState.FrontCounterClockwise = TRUE;
            state.RasterizerState.CullMode = ui->cull == 1   ? D3D12_CULL_MODE_BACK
                                             : ui->cull == 2 ? D3D12_CULL_MODE_FRONT
                                                             : D3D12_CULL_MODE_NONE;
            state.DepthStencilState.DepthEnable = ui->depthFunc != 0;
            state.DepthStencilState.DepthFunc = ui->depthFunc
                                                    ? static_cast<D3D12_COMPARISON_FUNC>(ui->depthFunc)
                                                    : D3D12_COMPARISON_FUNC_ALWAYS;
            state.DepthStencilState.DepthWriteMask =
                ui->depthWrite ? D3D12_DEPTH_WRITE_MASK_ALL : D3D12_DEPTH_WRITE_MASK_ZERO;
            state.InputLayout = {uiElements, 3};
            state.VS = {g_ui_vs, sizeof g_ui_vs};
            state.PS = {g_ui_ps, sizeof g_ui_ps};
            blend.BlendEnable = ui->blend != 1;
            blend.SrcBlendAlpha = blend.SrcBlend;
            if (ui->blend == 2 || ui->blend == 3)
                blend.DestBlend = blend.DestBlendAlpha = D3D12_BLEND_ONE;
            if (ui->blend == 3 || ui->blend == 4)
                blend.SrcBlend = blend.SrcBlendAlpha = D3D12_BLEND_ONE;
            if (ui->blend == 5) {
                blend.SrcBlend = D3D12_BLEND_DEST_COLOR;
                blend.SrcBlendAlpha = D3D12_BLEND_DEST_ALPHA;
                blend.DestBlend = blend.DestBlendAlpha = D3D12_BLEND_ZERO;
            }
            blend.RenderTargetWriteMask = static_cast<UINT8>(ui->writeMask);
            if (scene && auxiliary) {
                state.NumRenderTargets = 2;
                state.RTVFormats[1] = DXGI_FORMAT_R32_FLOAT;
                state.PS = {g_native_ps, sizeof g_native_ps};
                state.BlendState.IndependentBlendEnable = TRUE;
                auto& z = state.BlendState.RenderTarget[1];
                z = blend;
                z.BlendEnable = FALSE;
                z.RenderTargetWriteMask = ui->depthFunc && ui->depthWrite ? D3D12_COLOR_WRITE_ENABLE_RED : 0;
                if (!depthOnly) {
                    state.NumRenderTargets = 3;
                    state.InputLayout.NumElements = 4;
                    state.VS = {g_scene_vs, sizeof g_scene_vs};
                    state.PS = {g_scene_ps, sizeof g_scene_ps};
                    state.RTVFormats[2] = DXGI_FORMAT_R16G16_FLOAT;
                    auto& mv = state.BlendState.RenderTarget[2];
                    mv = z;
                    if (z.RenderTargetWriteMask)
                        mv.RenderTargetWriteMask =
                            D3D12_COLOR_WRITE_ENABLE_RED | D3D12_COLOR_WRITE_ENABLE_GREEN;
                }
                if (graphics.upscale()) {
                    state.NumRenderTargets = 4;
                    state.RTVFormats[3] = DXGI_FORMAT_R8_UNORM;
                    state.PS = {g_reactive_ps, sizeof g_reactive_ps};
                    auto& mask = state.BlendState.RenderTarget[3];
                    mask = z;
                    mask.RenderTargetWriteMask = (ui->writeMask & 7) ? D3D12_COLOR_WRITE_ENABLE_RED : 0;
                    // Water has its own temporal surface. Discard the response
                    // of the background, but keep later translucent effects.
                    const bool water = reflections && ui->reflector == wire::Reflector::sea;
                    mask.BlendEnable = ui->blend != 1 && !water;
                    mask.SrcBlend = mask.DestBlend = D3D12_BLEND_ONE;
                    mask.BlendOp = D3D12_BLEND_OP_MAX;
                }
                if (reflections) {
                    if (depthOnly && paint) {
                        state.InputLayout = {nativePaint, std::size(nativePaint)};
                        state.VS = {g_native_paint_vs, sizeof g_native_paint_vs};
                        state.PS = {g_native_paint_ps, sizeof g_native_paint_ps};
                    } else if (depthOnly) {
                        state.PS = {g_native_material_ps, sizeof g_native_material_ps};
                    } else if (paint) {
                        state.InputLayout.NumElements = std::size(uiElements);
                        state.VS = {g_paint_vs, sizeof g_paint_vs};
                        state.PS = {g_paint_ps, sizeof g_paint_ps};
                        if (graphics.upscale())
                            state.PS = {g_paint_reactive_ps, sizeof g_paint_reactive_ps};
                    } else {
                        state.PS = {g_material_ps, sizeof g_material_ps};
                        if (graphics.upscale())
                            state.PS = {g_material_reactive_ps, sizeof g_material_reactive_ps};
                    }
                    const auto slot = state.NumRenderTargets++;
                    state.RTVFormats[slot] = Reflections::format;
                    auto& surface = state.BlendState.RenderTarget[slot];
                    surface = z;
                    const bool fade =
                        !ui->depthWrite && ui->blend == 0 && ui->reflector == wire::Reflector::none;
                    surface.RenderTargetWriteMask =
                        (ui->writeMask & 7) &&
                                (ui->depthWrite || ui->reflector == wire::Reflector::sea || fade)
                            ? D3D12_COLOR_WRITE_ENABLE_ALL
                            : 0;
                    if (fade) {
                        // A later alpha-blended foreground layer reduces both
                        // coverage and its premultiplied normal at that pixel.
                        surface.BlendEnable = TRUE;
                        surface.SrcBlend = surface.SrcBlendAlpha = D3D12_BLEND_ZERO;
                        surface.DestBlend = surface.DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
                    }
                }
            }
        }
        state.PrimitiveTopologyType =
            ui && ui->mode < 4 ? D3D12_PRIMITIVE_TOPOLOGY_TYPE_LINE : D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        check(device->CreateGraphicsPipelineState(&state, IID_PPV_ARGS(&pipeline)),
              "CreateGraphicsPipelineState");
    }

    void flush(bool submit = false, bool overlap = false) {
        check(list->Close(), "Close");
        ID3D12CommandList* lists[] = {list.Get()};
        queue->ExecuteCommandLists(1, lists);
        if (submit && effects)
            effects->submitted();
        if (!overlap) {
            drain();
            return;
        }
        // The direct queue orders access to the render targets. Upload
        // memory, SRVs and command allocator storage must remain disjoint
        // until the GPU has consumed them. Keep at most one prior frame.
        check(queue->Signal(fence.Get(), ++frameId), "Signal submitted frame");
        if (pendingFence)
            waitFor(pendingFence);
        pendingFence = frameId;
        previousUploads.clear();
        previousUploads.swap(inFlight);
        allocator.Swap(spare);
        slotBase ^= uiLimit;
    }

    void drain() {
        check(queue->Signal(fence.Get(), ++frameId), "Signal");
        waitFor(frameId);
        pendingFence = 0;
        previousUploads.clear();
    }
    void waitFor(UINT64 target) {
        if (fence->GetCompletedValue() < target) {
            check(fence->SetEventOnCompletion(target, completed.get()), "SetEventOnCompletion");
            if (WaitForSingleObject(completed.get(), 15000) != WAIT_OBJECT_0)
                throw std::runtime_error("GPU fence timeout");
        }
        check(device->GetDeviceRemovedReason(), "device removed");
        if (diagnostics) {
            auto n = diagnostics->GetNumStoredMessagesAllowedByRetrievalFilter();
            for (UINT64 i = 0; i < n; ++i) {
                SIZE_T size = 0;
                check(diagnostics->GetMessage(i, nullptr, &size), "debug message size");
                std::vector<uint8_t> bytes(size);
                auto m = reinterpret_cast<D3D12_MESSAGE*>(bytes.data());
                check(diagnostics->GetMessage(i, m, &size), "debug message");
                if (m->Severity <= D3D12_MESSAGE_SEVERITY_ERROR)
                    throw std::runtime_error(m->pDescription);
            }
            diagnostics->ClearStoredMessages();
        }
    }

    void draw(const wire::Frame* frame, uint32_t* dst, std::span<const uint8_t> dataBytes = {}) {
        if (film != (frame == nullptr) || (film && dataBytes.size() != media::frameSize))
            throw std::runtime_error("Incorrect D3D12 frame type or size");
        check(allocator->Reset(), "Reset allocator");
        check(list->Reset(allocator.Get(), pipeline.Get()), "Reset list");
        void* p = nullptr;
        const D3D12_RANGE none{0, 0};
        check(upload->Map(0, &none, &p), "Map upload");
        auto data = static_cast<uint8_t*>(p);
        if (frame) {
            std::memcpy(data, frame->vertices, sizeof frame->vertices);
            std::memcpy(data + indexOffset, frame->indices, sizeof frame->indices);
        }
        const UINT pitch = film ? width : 8;
        auto src = film ? dataBytes.data() : reinterpret_cast<const uint8_t*>(frame->texture);
        for (UINT y = 0; y < textureLayout.Footprint.Height; ++y)
            std::memcpy(data + textureLayout.Offset + textureLayout.Footprint.RowPitch * y, src + y * pitch,
                        pitch);
        upload->Unmap(0, nullptr);

        D3D12_TEXTURE_COPY_LOCATION in{}, out{};
        in.pResource = upload.Get();
        in.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        in.PlacedFootprint = textureLayout;
        out.pResource = texture.Get();
        out.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        list->CopyTextureRegion(&out, 0, 0, 0, &in, nullptr);
        transition(list.Get(), texture.Get(), D3D12_RESOURCE_STATE_COPY_DEST,
                   D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        const auto target = rtv->GetCPUDescriptorHandleForHeapStart(),
                   z = dsv->GetCPUDescriptorHandleForHeapStart();
        list->OMSetRenderTargets(1, &target, FALSE, &z);
        constexpr float black[4] = {};
        list->ClearRenderTargetView(target, black, 0, nullptr);
        list->ClearDepthStencilView(z, D3D12_CLEAR_FLAG_DEPTH, 1, 0, 0, nullptr);
        list->SetGraphicsRootSignature(root.Get());
        ID3D12DescriptorHeap* heaps[] = {srv.Get()};
        list->SetDescriptorHeaps(1, heaps);
        list->SetGraphicsRootDescriptorTable(0, srv->GetGPUDescriptorHandleForHeapStart());
        const D3D12_VIEWPORT vp{0, 0, float(width), float(height), 0, 1};
        const D3D12_RECT scissor{0, 0, static_cast<LONG>(width), static_cast<LONG>(height)};
        list->RSSetViewports(1, &vp);
        list->RSSetScissorRects(1, &scissor);
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        if (film) {
            list->DrawInstanced(3, 1, 0, 0);
        } else {
            const auto base = upload->GetGPUVirtualAddress();
            const D3D12_VERTEX_BUFFER_VIEW v{base, sizeof frame->vertices, sizeof(wire::Vertex)};
            const D3D12_INDEX_BUFFER_VIEW i{base + indexOffset, sizeof frame->indices, DXGI_FORMAT_R16_UINT};
            list->IASetVertexBuffers(0, 1, &v);
            list->IASetIndexBuffer(&i);
            list->DrawIndexedInstanced(18, 1, 0, 0, 0);
        }
        transition(list.Get(), texture.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                   D3D12_RESOURCE_STATE_COPY_DEST);
        // Movie, BC3 preview and the pixel-exact diagnostic fixture.
        composited = false;
        copyOutput(dst);
    }
    ~Impl() {
        if (pendingFence) {
            try {
                drain();
            } catch (...) {
                // Device loss during shutdown cannot be reported by a destructor.
            }
        }
        if (effects) {
            for (auto& b : backBuffers)
                b.Reset();
            effects->stop(chain);
            effects.reset();
        }
        if (geometryData)
            geometry->Unmap(0, nullptr);
        if (stagingData)
            textureStaging->Unmap(0, nullptr);
    }

    wire::DepthRange activeDepth{};
    // Post-processing binds its own descriptor heap and pipeline. Restore graphics
    // state for the first overlay, even if its state key matches the last mesh.
    void bindTarget(ID3D12DescriptorHeap* targetHeap) {
        D3D12_CPU_DESCRIPTOR_HANDLE targets[5]{targetHeap->GetCPUDescriptorHandleForHeapStart()};
        UINT count = 1;
        const bool scene = targetHeap == rtv.Get();
        if (scene && auxiliary) {
            targets[count++] = sceneDepth->begin(list.Get(), depthOnly);
            if (!depthOnly)
                targets[count++] = sceneDepth->motionTarget();
            if (graphics.upscale())
                targets[count++] = sceneDepth->reactiveTarget();
            if (reflections)
                targets[count++] = reflections->target();
        }
        auto z = (overlayDepth && targetHeap == compositeRtv.Get() ? overlayDsv : dsv)
                     ->GetCPUDescriptorHandleForHeapStart();
        list->OMSetRenderTargets(count, targets, FALSE, &z);
        ID3D12DescriptorHeap* heaps[] = {srv.Get()};
        list->SetDescriptorHeaps(1, heaps);
        boundState = UINT_MAX;
    }
    void beginUI() {
        if (recording)
            return;
        // Native color rendering uses the normal D24S8 visibility buffer.
        // The additional float depth and velocity buffers only have consumers
        // during capture, depth inspection, scene effects, upscaling or frame generation.
        const bool motion =
            captureDepth || graphics.upscale() || graphics.fg || display.depthView != DepthView::off;
        // Bloom also samples depth to suppress the horizon.
        auxiliary = motion || reflections || postProcess;
        // Native effects need reverse Z but no mesh history or motion MRT.
        // MSAA still resolves the nearest covered depth sample.
        depthOnly = auxiliary && !motion;
        if (effects) {
            effects->wait();
            effects->submit();
        }
        check(allocator->Reset(), "UI allocator");
        check(list->Reset(allocator.Get(), nullptr), "UI list");
        jitterX = jitterY = 0;
        if (graphics.upscale())
            effects->jitter(jitterX, jitterY);
        bindTarget(rtv.Get());
        recording = true;
    }
    bool placeDisc(const wire::SceneCamera& camera) {
        const auto [x, y, z, sun] = camera.celestial;
        if (!skyVertices || !camera.available() || !sun)
            return false;
        const auto& m = camera.view;
        auto eye = [&](unsigned row) { return x * m[row] + y * m[row + 4] + z * m[row + 8]; };
        const float forward = eye(2);
        if (forward <= .05f)
            return false;
        // Project a camera-facing disc of constant angular size. The quad
        // includes the soft halo and uses the same jitter as the sky.
        const float sx = camera.projection[0] / forward, sy = camera.projection[5] / forward;
        const float cx = eye(0) * sx, cy = eye(1) * sy;
        const float radius = sun > 0 ? .025f : .031f;
        constexpr float halo = 7.f;
        if (std::abs(cx) > 1 + sx * radius * halo || std::abs(cy) > 1 + sy * radius * halo)
            return false;
        const auto fade = unsigned(std::clamp(z * 25, 0.f, 1.f) * 255 + .5f);
        const auto tint = (fade << 24) | (sun > 0 ? 255u : 0u) | (unsigned(std::min(1.f, z * 2) * 255) << 8);
        wire::ClipVertex vertices[4];
        for (int i = 0; i < 4; ++i) {
            const float u = (i & 1) ? halo : -halo, v = (i & 2) ? halo : -halo;
            vertices[i] = {cx + sx * radius * u, cy + sy * radius * v, .5f, 1.f, u, v, tint};
        }
        std::memcpy(skyVertices, vertices, sizeof vertices);
        return true;
    }

    void finishUI(std::span<uint32_t> pixels, const wire::Swap& swap = {}) {
        if (!film || (!pixels.empty() && pixels.size() != width * height))
            throw std::runtime_error("Invalid UI output");
        beginUI();
        // A fence counter can advance several times per frame. Only a fresh
        // scene has a new camera, and an overlay-only swap breaks continuity.
        const auto& camera = swap.sceneCamera;
        const auto now = std::chrono::steady_clock::now();
        const auto elapsed = std::chrono::duration<float, std::milli>(now - lastScene).count();
        // Discard the old temporal sample once when the window changes pace.
        const auto activity = display.interactive ? display.activity() : WindowActivity::foreground;
        const bool continuous = hasScene && sceneFrame.hasDepth && elapsed < 500 &&
                                activity == lastActivity && !cameraCut(camera, sceneFrame.current) &&
                                swap.phase == lastPhase && bool(swap.camera) == lastGameCamera;
        sceneFrame.previous = continuous ? sceneFrame.current : wire::SceneCamera{};
        sceneFrame.current = hasScene ? camera : wire::SceneCamera{};
        sceneFrame.hasDepth = hasScene && auxiliary;
        sceneFrame.width = renderWidth;
        sceneFrame.height = renderHeight;
        sceneFrame.jitterX = jitterX;
        sceneFrame.jitterY = jitterY;
        sceneFrame.deltaMs = continuous ? std::clamp(elapsed, 1.f, 250.f) : 16.67f;
        sceneFrame.matched = continuous ? meshes.matched : 0;
        sceneFrame.tracked = meshes.tracked;
        sceneFrame.sky = skyVertices && camera.available() && camera.celestial[3] != 0;
        sceneFrame.disc = placeDisc(camera);
        sceneFrame.lamps = lamps;
        sceneFrame.windows = windows;
        sceneFrame.upscaled = false;
        sceneFrame.provider = wire::Off;
        meshes.commit(sceneFrame.hasDepth && camera.available());
        if (hasScene) {
            ++sceneFrame.number;
            lastScene = now;
        }
        lastPhase = swap.phase;
        lastActivity = activity;
        lastGameCamera = swap.camera != 0;
        copyOutput(pixels.empty() ? nullptr : pixels.data(), true);
        retireUI();
    }
    void retireUI() {
        recording = false;
        meshes.discard();
        slots = geometryUsed = 0;
        stagingUsed = 0;
        skyVertices = nullptr;
        lamps = windows = false;
        overlays.clear();
        casters.clear();
        hasScene = false;
        hasReflectors = false;
        inFlight.clear();
    }
    void emit(const Draw& draw) {
        const bool temporal = draw.previous.BufferLocation != 0;
        const auto w = temporal ? renderWidth : width, h = temporal ? renderHeight : height;
        // The skyline and nearby geometry use separate depth intervals.
        if (boundState == UINT_MAX || activeDepth != draw.depthRange) {
            activeDepth = draw.depthRange;
            const D3D12_VIEWPORT vp{0, 0, float(w), float(h), activeDepth.minZ, activeDepth.maxZ};
            list->RSSetViewports(1, &vp);
        }
        if (draw.state != boundState) {
            const auto& state = states.at(draw.state);
            list->SetPipelineState(state.second.Get());
            list->SetGraphicsRootSignature(state.first.Get());
            boundState = draw.state;
        }
        list->SetGraphicsRootDescriptorTable(0, draw.texture);
        // DrawConstants in ui.hlsl. Submit the complete block in one call.
        const struct {
            UINT comparison;
            float reference, jitterX, jitterY, halfWidth, halfHeight;
            UINT blend, surface, light;
            float night, opacity;
            UINT skyline;
            float texelsX, texelsY;
        } constants{draw.alphaFunc, draw.alphaRef, jitterX,    jitterY,    .5f * w,     -.5f * h,
                    draw.blend,     draw.surface,  draw.light, draw.night, draw.opacity, draw.skyline,
                    draw.texelsX,   draw.texelsY};
        static_assert(sizeof(constants) == 14 * sizeof(UINT));
        list->SetGraphicsRoot32BitConstants(1, sizeof(constants) / sizeof(UINT), &constants, 0);
        if (draw.gloss.BufferLocation)
            list->IASetVertexBuffers(2, 1, &draw.gloss);
        auto rect = draw.scissor;
        if (temporal && graphics.upscale()) {
            rect = {LONG(rect.left * w / width), LONG(rect.top * h / height),
                    LONG((rect.right * w + width - 1) / width),
                    LONG((rect.bottom * h + height - 1) / height)};
        }
        if (temporal)
            list->IASetVertexBuffers(1, 1, &draw.previous);
        list->RSSetScissorRects(1, &rect);
        list->IASetPrimitiveTopology(draw.topology);
        list->IASetVertexBuffers(0, 1, &draw.vertices);
        list->IASetIndexBuffer(&draw.indices);
        list->DrawIndexedInstanced(draw.indexCount, 1, 0, 0, 0);
    }
    D3D12_GPU_DESCRIPTOR_HANDLE bindTexture(UINT id, UINT revision, wire::ImageFormat format, UINT w, UINT h,
                                            std::span<const uint8_t> bytes, D3D12_CPU_DESCRIPTOR_HANDLE cpu,
                                            D3D12_GPU_DESCRIPTOR_HANDLE gpu, bool paired) {
        constexpr DXGI_FORMAT formats[] = {DXGI_FORMAT_R8_UNORM,       rgba,
                                           DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_FORMAT_BC1_UNORM,
                                           DXGI_FORMAT_BC2_UNORM,      DXGI_FORMAT_BC3_UNORM};
        const auto fmt = formats[static_cast<uint32_t>(format)];
        auto& entry = cache[id];
        if (!bytes.empty()) {
            const auto source = tex(w, h, fmt, D3D12_RESOURCE_FLAG_NONE);
            const auto footprint = device->GetResourceAllocationInfo(0, 1, &source);
            constexpr uint64_t budget = 256ull * 1024 * 1024;
            if (cache.size() > 1024 || footprint.SizeInBytes > budget ||
                cachedBytes + footprint.SizeInBytes > budget)
                throw std::runtime_error("UI texture budget exceeded");
            D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout{};
            UINT rows = 0;
            UINT64 rowBytes = 0, total = 0;
            device->GetCopyableFootprints(&source, 0, 1, 0, &layout, &rows, &rowBytes, &total);
            if (rowBytes * rows != bytes.size())
                throw std::runtime_error("Texture layout mismatch");
            Resource dedicated;
            void* data = nullptr;
            const D3D12_RANGE none{};
            constexpr UINT64 align = D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT;
            const auto offset = (stagingUsed + align - 1) & ~(align - 1);
            if (total <= stagingSize - offset) {
                if (!textureStaging) {
                    textureStaging = createResource(device.Get(), buffer(2 * stagingSize), D3D12_HEAP_TYPE_UPLOAD,
                                                    D3D12_RESOURCE_STATE_GENERIC_READ);
                    check(textureStaging->Map(0, &none, &data), "Map UI texture arena");
                    stagingData = static_cast<uint8_t*>(data);
                }
                data = stagingData;
                layout.Offset += frameSlot() * stagingSize + offset;
                stagingUsed = offset + total;
            } else {
                dedicated = createResource(device.Get(), buffer(total), D3D12_HEAP_TYPE_UPLOAD,
                                           D3D12_RESOURCE_STATE_GENERIC_READ);
                check(dedicated->Map(0, &none, &data), "Map UI texture");
            }
            for (UINT y = 0; y < rows; ++y)
                std::memcpy(static_cast<uint8_t*>(data) + layout.Offset + y * layout.Footprint.RowPitch,
                            bytes.data() + y * size_t(rowBytes), size_t(rowBytes));
            if (dedicated)
                dedicated->Unmap(0, nullptr);
            cachedBytes = cachedBytes - entry.size + footprint.SizeInBytes;
            if (entry.texture)
                inFlight.push_back(std::move(entry.texture));
            entry = {
                revision,
                format,
                footprint.SizeInBytes,
                createResource(device.Get(), source, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COPY_DEST),
                w,
                h};
            D3D12_TEXTURE_COPY_LOCATION from{}, to{};
            from.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            from.PlacedFootprint = layout;
            from.pResource = dedicated ? dedicated.Get() : textureStaging.Get();
            to.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            to.pResource = entry.texture.Get();
            list->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
            transition(list.Get(), entry.texture.Get(), D3D12_RESOURCE_STATE_COPY_DEST,
                       D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            if (dedicated)
                inFlight.push_back(std::move(dedicated));
        } else if (!entry.texture || entry.revision != revision || entry.format != format || entry.w != w ||
                   entry.h != h)
            throw std::runtime_error("Unavailable UI texture revision");
        // A single-texture draw can reuse a view recorded for this exact
        // revision in this submission. Paint requires two contiguous SRVs.
        if (!paired && entry.descriptorFrame == frameId)
            return entry.descriptor;
        D3D12_SHADER_RESOURCE_VIEW_DESC view{};
        view.Format = fmt;
        view.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        view.Texture2D.MipLevels = 1;
        // Legacy alpha textures sample (1,1,1,A).
        constexpr auto one = D3D12_SHADER_COMPONENT_MAPPING_FORCE_VALUE_1;
        view.Shader4ComponentMapping =
            format == wire::ImageFormat::alpha
                ? D3D12_ENCODE_SHADER_4_COMPONENT_MAPPING(
                      one, one, one, D3D12_SHADER_COMPONENT_MAPPING_FROM_MEMORY_COMPONENT_0)
                : D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        device->CreateShaderResourceView(entry.texture.Get(), &view, cpu);
        entry.descriptorFrame = frameId;
        entry.descriptor = gpu;
        return gpu;
    }
    void drawUi(const wire::UiBatch& ui, std::span<const uint8_t> bytes, std::span<uint32_t> pixels,
                bool celestial = false) {
        if (!film || !ui.valid(1, {width, height}) || ui.dataBytes != bytes.size() ||
            slots >= uiLimit)
            throw std::runtime_error("Invalid D3D12 UI batch");
        beginUI();
        // The static sampler and sample count are baked into each scene PSO.
        const UINT sceneKey =
            ui.layer == wire::Layer::scene
                ? (UINT(reflections != nullptr) << 31) |
                      (UINT(reflections && ui.reflector == wire::Reflector::vehicle) << 15) |
                      (UINT(reflections && ui.reflector == wire::Reflector::sea) << 9) |
                      (UINT(auxiliary) << 30) | (UINT(graphics.upscale() != 0) << 29) |
                      (UINT(depthOnly) << 28) | ((graphics.samples() > 1 ? 2u : 1u) << 26) |
                      (ui.linear ? graphics.anisotropy << 21 : 0)
                : 0;
        // Blend modes 0..5 occupy bits 4..6. Keep coverage PSOs distinct even
        // for adjacent draws with identical blend/depth/sampler state.
        const bool coverage = graphics.samples() > 1 && ui.coverageCandidate();
        coveredCutouts += coverage;
        const UINT key = sceneKey | (UINT(coverage) << 7) | (ui.mode < 4 ? 1u << 20 : 0u) |
                         (ui.repeat << 18) | (ui.cull << 16) | (ui.depthWrite << 14) | (ui.depthFunc << 10) |
                         (ui.linear << 8) | (ui.blend << 4) | ui.writeMask;
        if (key != boundState && !states.contains(key)) {
            makePipeline(&ui, coverage);
            states.emplace(key, std::make_pair(root, pipeline));
        }
        auto cpu = srv->GetCPUDescriptorHandleForHeapStart();
        auto gpu = srv->GetGPUDescriptorHandleForHeapStart();
        const auto stride = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        cpu.ptr += (slotBase + slots) * 2 * stride;
        gpu.ptr += (slotBase + slots) * 2 * stride;
        const auto& env = ui.environment;
        const auto baseBytes = bytes.size() - env.dataBytes;
        const bool paint = ui.reflector == wire::Reflector::vehicle;
        gpu = bindTexture(ui.texture, ui.revision, ui.format, ui.w, ui.h, bytes.first(baseBytes), cpu, gpu,
                          paint);
        if (paint) {
            cpu.ptr += stride;
            bindTexture(env.texture, env.revision, wire::ImageFormat::bc3, env.w, env.h,
                        bytes.subspan(baseBytes), cpu, {gpu.ptr + stride}, true);
        }
        // Reserve the worst case but pack the streams actually used by this
        // draw. Small draws then share upload pages instead of skipping 27 KiB.
        constexpr UINT slotSize = sizeof(ui.vertices) + sizeof(ui.indices) +
                                  sizeof(ClipXYW) * std::tuple_size_v<decltype(ui.vertices)> +
                                  sizeof(ui.gloss);
        static_assert(slotSize % 16 == 0);
        if (!geometry) {
            geometry = createResource(device.Get(), buffer(slotSize * uiLimit * 2), D3D12_HEAP_TYPE_UPLOAD,
                                      D3D12_RESOURCE_STATE_GENERIC_READ);
            void* data = nullptr;
            const D3D12_RANGE none{};
            check(geometry->Map(0, &none, &data), "Map UI geometry");
            geometryData = static_cast<uint8_t*>(data);
            geometryAddress = geometry->GetGPUVirtualAddress();
        }
        const UINT vbBytes = ui.vertexCount * sizeof(wire::ClipVertex),
                   ibBytes = ui.indexCount * sizeof(uint16_t);
        const bool motion = auxiliary && !depthOnly && ui.layer == wire::Layer::scene;
        const UINT previousOffset = (vbBytes + ibBytes + 3) & ~3u;
        const UINT glossOffset = previousOffset + (motion ? ui.vertexCount * sizeof(ClipXYW) : 0);
        const auto offset = slotBase * slotSize + geometryUsed;
        geometryUsed += (glossOffset + (paint ? ui.vertexCount * sizeof(wire::GlossVertex) : 0) + 15) & ~15u;
        ++slots;
        auto ptr = geometryData + offset;
        std::memcpy(ptr, ui.vertices.data(), vbBytes);
        std::memcpy(ptr + vbBytes, ui.indices.data(), ibBytes);
        const auto va = geometryAddress + offset;
        const auto topology = ui.mode == 1   ? D3D_PRIMITIVE_TOPOLOGY_LINELIST
                              : ui.mode == 3 ? D3D_PRIMITIVE_TOPOLOGY_LINESTRIP
                              : ui.mode == 4 ? D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST
                                             : D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP;
        Draw draw{key,
                  ui.indexCount,
                  ui.alphaFunc,
                  ui.blend,
                  ui.alphaRef,
                  ui.depthRange,
                  {LONG(ui.x0), LONG(ui.y0), LONG(ui.x1), LONG(ui.y1)},
                  topology,
                  gpu,
                  {va, vbBytes, sizeof(wire::ClipVertex)},
                  {},
                  {va + vbBytes, ibBytes, DXGI_FORMAT_R16_UINT}};
        // Upload in guest order to pin this draw's exact texture revision.
        // Defer only the small draw record, never a pointer into the IPC packet.
        if (ui.layer == wire::Layer::scene) {
            // Mac 1.0.0 draws this depth-writing gradient behind the world.
            // Preserve a separate mask for gaps in its view-culled sea mesh,
            // even when day/night lighting is disabled.
            const bool backdrop = !celestial && ui.texture == UINT32_MAX && ui.vertexCount == 20 &&
                                  ui.mode == 4 && ui.depthWrite && ui.depthFunc == 2 && ui.blend == 1 &&
                                  ui.format == wire::ImageFormat::alpha && ui.w == 1 && ui.h == 1;
            draw.opacity = ui.opacity;
            if (graphics.upscale() && ui.linear) {
                draw.texelsX = float(ui.w);
                draw.texelsY = float(ui.h);
                // The far panorama is a large, blended BC3 texture drawn
                // over the sky with LEQUAL and depth writes switched off.
                draw.skyline = ui.depthRange.minZ >= .25f && ui.depthFunc == 4 && !ui.depthWrite &&
                               !ui.blend && ui.reflector == wire::Reflector::none &&
                               ui.format == wire::ImageFormat::bc3 && ui.w >= 1024 && ui.h >= 1024;
            }
            if (celestial) {
                skyVertices = ptr;
                draw.light = 3;
            } else if (graphics.enhancements.dayNightLighting && ui.cityLight != wire::CityLight::none) {
                draw.light = UINT(ui.cityLight);
                draw.night = ui.night;
                lamps |= ui.cityLight == wire::CityLight::lamp;
                windows |= ui.cityLight == wire::CityLight::facade;
            }
            if (motion) {
                // The gradient mesh follows the camera, but the panorama
                // blended over it rotates with the world. A zero previous W
                // requests camera reprojection instead of screen-locked motion.
                if (backdrop && graphics.upscale())
                    std::memset(ptr + previousOffset, 0, ui.vertexCount * sizeof(ClipXYW));
                else
                    meshes.append(ui, ptr + previousOffset);
                draw.previous = {va + previousOffset, UINT(ui.vertexCount * sizeof(ClipXYW)), sizeof(ClipXYW)};
            }
            if (reflections) {
                draw.surface = UINT(ui.reflector);
                if (backdrop) {
                    draw.surface = 4;
                    skyBackground = true;
                } else if (ui.reflector == wire::Reflector::sea) {
                    reflections->observeSea(ui, cache.at(ui.texture).texture.Get());
                } else if (ui.reflector == wire::Reflector::vehicle) {
                    const UINT size = ui.vertexCount * sizeof(wire::GlossVertex);
                    std::memcpy(ptr + glossOffset, ui.gloss.data(), size);
                    draw.gloss = {va + glossOffset, size, sizeof(wire::GlossVertex)};
                } else if (ui.reflector == wire::Reflector::none && !ui.depthWrite && !ui.blend)
                    draw.surface = 3;
                hasReflectors |= ui.reflector != wire::Reflector::none;
            }
            // The upload arena is pinned until the scene and its shadow map retire together.
            if (graphics.enhancements.dynamicShadows && ui.caster != wire::Caster::none)
                casters.push_back(
                    {draw.vertices, draw.indices, draw.topology, draw.indexCount, draw.opacity});
            emit(draw);
            hasScene = true;
            // Mac 1.0.0 draws a 20-vertex untextured sky gradient first.
            // Insert the disc here, behind the alpha-blended distant skyline,
            // clouds, world, markers and HUD. It never writes scene depth.
            if (graphics.enhancements.dayNightLighting && !skyVertices && backdrop) {
                wire::UiBatch disc{};
                disc.layer = wire::Layer::scene;
                disc.texture = ui.texture;
                disc.revision = ui.revision;
                disc.w = disc.h = 1;
                disc.mode = 5;
                disc.vertexCount = disc.indexCount = 4;
                disc.indices = {0, 1, 2, 3};
                disc.writeMask = 7;
                disc.blend = 0; // SRC_ALPHA, ONE_MINUS_SRC_ALPHA
                disc.x0 = ui.x0;
                disc.x1 = ui.x1;
                disc.y0 = ui.y0;
                disc.y1 = ui.y1;
                // Start degenerate. A missing or off-screen anchor leaves it invisible.
                for (unsigned i = 0; i < 4; ++i)
                    disc.vertices[i].w = 1;
                drawUi(disc, {}, {}, true);
            }
        } else
            overlays.push_back(draw);
        if (!pixels.empty())
            finishUI(pixels);
    }
    uint32_t clear(const wire::Clear& c, bool verify) {
        if (!film || !c.valid())
            throw std::runtime_error("Invalid graphics clear");
        resize(c.display, c.graphics);
        // A full color clear discards earlier samples. Wait before replacing
        // attachments referenced by the preceding command list.
        if ((c.mask & 0x4000) && optimizedClear != c.color) {
            if (recording) {
                flush();
                retireUI();
            }
            if (pendingFence)
                drain();
            optimizedClear = c.color;
            createColor();
        }
        beginUI();
        if (c.mask & 0x4000) {
            skyVertices = nullptr;
            lamps = windows = false;
            overlays.clear();
            casters.clear();
            meshes.discard();
            hasScene = composited = false;
            // The subsequent depth-only clear is for the HUD. Retain all
            // visible scene surfaces until their color is discarded.
            if (auxiliary)
                sceneDepth->clear(list.Get());
            hasReflectors = skyBackground = false;
            if (reflections)
                reflections->clear(list.Get());
            list->ClearRenderTargetView(rtv->GetCPUDescriptorHandleForHeapStart(), c.color.data(), 0,
                                        nullptr);
        }
        if (c.mask & 0x500) {
            const auto flags =
                static_cast<D3D12_CLEAR_FLAGS>(((c.mask & 0x100) ? 1 : 0) | ((c.mask & 0x400) ? 2 : 0));
            list->ClearDepthStencilView(dsv->GetCPUDescriptorHandleForHeapStart(), flags, c.depth,
                                        static_cast<UINT8>(c.stencil), 0, nullptr);
            if (overlayDepth)
                list->ClearDepthStencilView(overlayDsv->GetCPUDescriptorHandleForHeapStart(), flags, c.depth,
                                            static_cast<UINT8>(c.stencil), 0, nullptr);
        }
        if (!verify)
            return 0;
        std::vector<uint32_t> pixels(width * height);
        // The clear check reads the actual attachment, before post-processing.
        copyOutput(pixels.data(), !(c.mask & 0x4000));
        retireUI();
        if (c.mask & 0x4000) {
            for (unsigned j = 0; j < 4; ++j)
                if (std::abs(static_cast<int>((pixels[0] >> (j * 8)) & 255) - c.color[j] * 255.f) > 0.51f)
                    throw std::runtime_error("Incorrect GL clear color");
            if (!std::all_of(pixels.begin(), pixels.end(), [&](auto pixel) { return pixel == pixels[0]; }))
                throw std::runtime_error("Incomplete GL clear");
        }
        return pixels[0];
    }
    Inputs inputs() const {
        return {sceneFrame,
                list.Get(),
                sceneDepth->texture(),
                sceneDepth->motionTexture(),
                sceneDepth->reactiveTexture(),
                nullptr,
                width,
                height,
                frameSlot(),
                graphics};
    }
    ID3D12Resource* composite(bool engine, ID3D12Resource* scene) {
        // Keep the unfiltered 3D target free of UI, even on partial redraws.
        // Swaps without a new scene reuse the last finished presentation.
        auto* result = presentation.Get();
        const bool msaa = graphics.samples() > 1 && scene == color.Get();
        if (graphics.upscale()) {
            if (hasScene || !composited) {
                transition(list.Get(), result, D3D12_RESOURCE_STATE_COPY_SOURCE,
                           D3D12_RESOURCE_STATE_RENDER_TARGET);
                const auto dst = compositeRtv->GetCPUDescriptorHandleForHeapStart();
                if (engine && hasScene) {
                    sceneFrame.upscaled = effects->render(device.Get(), inputs(), scene, dst);
                    if (sceneFrame.upscaled)
                        sceneFrame.provider = graphics.upscale();
                } else {
                    // An overlay-only frame after a full clear has no history input.
                    list->ClearRenderTargetView(dst, optimizedClear.data(), 0, nullptr);
                }
                transition(list.Get(), result, D3D12_RESOURCE_STATE_RENDER_TARGET,
                           D3D12_RESOURCE_STATE_COPY_SOURCE);
                composited = true;
            }
        } else if (msaa && (hasScene || !composited || !engine)) {
            transition(list.Get(), color.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET,
                       D3D12_RESOURCE_STATE_RESOLVE_SOURCE);
            transition(list.Get(), result, D3D12_RESOURCE_STATE_COPY_SOURCE,
                       D3D12_RESOURCE_STATE_RESOLVE_DEST);
            list->ResolveSubresource(result, 0, color.Get(), 0, rgba);
            transition(list.Get(), result, D3D12_RESOURCE_STATE_RESOLVE_DEST,
                       D3D12_RESOURCE_STATE_COPY_SOURCE);
            transition(list.Get(), color.Get(), D3D12_RESOURCE_STATE_RESOLVE_SOURCE,
                       D3D12_RESOURCE_STATE_RENDER_TARGET);
            composited = true;
        } else if (smaa && engine && hasScene) {
            smaa->filter(device.Get(), list.Get(), scene, inFlight, frameSlot());
            composited = true;
        } else if (!msaa && engine && (hasScene || (!composited && !overlays.empty()))) {
            transition(list.Get(), result, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_COPY_DEST);
            list->CopyResource(result, scene);
            transition(list.Get(), result, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COPY_SOURCE);
            composited = true;
        }
        if (!composited)
            return scene;
        if (graphics.fg && engine && hasScene)
            effects->snapshot(list.Get(), result);
        if (engine && !overlays.empty()) {
            transition(list.Get(), result, D3D12_RESOURCE_STATE_COPY_SOURCE,
                       D3D12_RESOURCE_STATE_RENDER_TARGET);
            bindTarget(compositeRtv.Get());
            for (const auto& overlay : overlays)
                emit(overlay);
            transition(list.Get(), result, D3D12_RESOURCE_STATE_RENDER_TARGET,
                       D3D12_RESOURCE_STATE_COPY_SOURCE);
        }
        return result;
    }
    void copyOutput(uint32_t* dst, bool engine = false) {
        const auto readState = (smaa || graphics.upscale()) && engine && hasScene
                                   ? D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE
                                   : D3D12_RESOURCE_STATE_COPY_SOURCE;
        const bool camera = engine && hasScene && sceneFrame.current.available();
        const bool fillSea = skyBackground && lastPhase == wire::Phase::story;
        sceneFrame.reflected = camera && reflections && (hasReflectors || fillSea);
        WaterView water{};
        if (sceneFrame.reflected)
            water = reflections->prepare(list.Get(), sceneFrame, fillSea,
                                         graphics.enhancements.extendedSea());
        if (engine && hasScene && auxiliary) {
            const bool reprojectWater = sceneFrame.reflected && graphics.upscale();
            sceneDepth->finish(list.Get(), sceneFrame, reprojectWater ? &water : nullptr);
        }
        sceneFrame.shadows = camera && graphics.enhancements.dynamicShadows && !casters.empty();
        sceneFrame.fog = camera && graphics.enhancements.fog;
        sceneFrame.ssao = camera && graphics.enhancements.ssao;
        sceneFrame.bloom = engine && hasScene && graphics.enhancements.bloom;
        auto* scene = color.Get();
        const bool post = sceneFrame.shadows || sceneFrame.fog || sceneFrame.ssao || sceneFrame.bloom;
        // Resolve color once for all scene effects. Keep the source untouched
        // so an overlay swap cannot reprocess a finished scene.
        if (resolvedScene && (sceneFrame.reflected || post)) {
            constexpr auto rt = D3D12_RESOURCE_STATE_RENDER_TARGET;
            transition(list.Get(), scene, rt, D3D12_RESOURCE_STATE_RESOLVE_SOURCE);
            transition(list.Get(), resolvedScene.Get(), rt, D3D12_RESOURCE_STATE_RESOLVE_DEST);
            list->ResolveSubresource(resolvedScene.Get(), 0, scene, 0, rgba);
            transition(list.Get(), scene, D3D12_RESOURCE_STATE_RESOLVE_SOURCE, rt);
            scene = resolvedScene.Get();
            transition(list.Get(), scene, D3D12_RESOURCE_STATE_RESOLVE_DEST, rt);
        }
        if (sceneFrame.reflected)
            scene = reflections->render(device.Get(), list.Get(), scene, sceneFrame, frameSlot(), water,
                                        graphics.upscale() != 0);
        if (post)
            scene = postProcess->render(device.Get(), list.Get(), scene, sceneFrame, casters, frameSlot());
        const bool single = graphics.samples() == 1 || scene != color.Get();
        if (single)
            transition(list.Get(), scene, D3D12_RESOURCE_STATE_RENDER_TARGET, readState);
        auto* source = composite(engine, scene);
        if (dst)
            copyToReadback(source);
        Resource back;
        if (chain) {
            display.pump();
            if (graphics.fg)
                effects->prepare(inputs(), engine && hasScene && sceneFrame.previous.available() &&
                                               lastGameCamera && lastPhase == wire::Phase::story &&
                                               display.depthView == DepthView::off &&
                                               (!display.interactive || display.foreground()));
            // The ordinary output, HUD and pixel-based playback checks keep
            // using the true game image. Replace only the window's copy.
            if (engine && hasScene && auxiliary && !depthOnly && display.depthView != DepthView::off)
                source = sceneDepth->visualizeDepth(device.Get(), list.Get(), display.depthView, sceneFrame);
            back = backBuffers[chain->GetCurrentBackBufferIndex()];
            transition(list.Get(), back.Get(), D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_COPY_DEST);
            list->CopyResource(back.Get(), source);
            transition(list.Get(), back.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PRESENT);
        }
        if (single)
            transition(list.Get(), scene, readState, D3D12_RESOURCE_STATE_RENDER_TARGET);
        // SR and its history run on the same ordered direct queue. Its mutable
        // scene SRV retires with this frame's allocator. Frame generation can
        // consume resources on other queues and still needs the sync path.
        const bool overlap =
            engine && !dst && !captureDepth && display.depthView == DepthView::off && !graphics.fg;
        flush(engine, overlap);
        if (engine && hasScene) {
            if (sceneFrame.upscaled) {
                ++upscaledFrames[sceneFrame.provider];
                resetFrames += !sceneFrame.previous.available();
            } else if (graphics.activeAA() == wire::AntiAliasing::msaa)
                ++multisampledFrames;
            else if (graphics.activeAA() == wire::AntiAliasing::smaa)
                ++smaaFrameCount;
            else
                ++unfilteredFrames;
        }
        if (dst)
            readPixels(dst);
    }
    void copyToReadback(ID3D12Resource* source, bool vectors = false) {
        D3D12_TEXTURE_COPY_LOCATION in{}, out{};
        in.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        in.pResource = readback.Get();
        in.PlacedFootprint = readLayout;
        if (!source) {
            sceneDepth->copyDepth(list.Get(), in, vectors);
            return;
        }
        out.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        out.pResource = source;
        list->CopyTextureRegion(&in, 0, 0, 0, &out, nullptr);
    }
    void readDepth(DepthView mode, void* dst, size_t count, bool vectors = false) {
        const bool raw = mode == DepthView::off;
        if (recording || !sceneFrame.hasDepth || !dst ||
            count != (raw ? size_t(renderWidth) * renderHeight : size_t(width) * height))
            throw std::runtime_error("No matching completed depth frame");
        check(allocator->Reset(), "Depth readback allocator");
        check(list->Reset(allocator.Get(), nullptr), "Depth readback list");
        copyToReadback(mode == DepthView::off
                           ? nullptr
                           : sceneDepth->visualizeDepth(device.Get(), list.Get(), mode, sceneFrame),
                       vectors);
        flush();
        readPixels(dst, raw);
    }
    void readPixels(void* dst, bool raw = false) {
        const auto w = raw ? renderWidth : width, h = raw ? renderHeight : height;
        void* p = nullptr;
        check(readback->Map(0, nullptr, &p), "Map readback");
        auto pixels = static_cast<const uint8_t*>(p) + readLayout.Offset;
        for (UINT row = 0; row < h; row++)
            std::memcpy(static_cast<uint8_t*>(dst) + row * w * 4,
                        pixels + row * readLayout.Footprint.RowPitch, w * 4);
        const D3D12_RANGE written{0, 0};
        readback->Unmap(0, &written);
    }
    void present(bool inputSent) {
        if (chain) {
            if (!hidden && film && frameId == 1)
                ShowWindow(display.window, SW_SHOW);
            const UINT sync = graphics.vsync;
            const UINT flags = !sync && (swapFlags & DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING)
                                   ? DXGI_PRESENT_ALLOW_TEARING
                                   : 0;
            if (effects)
                effects->presenting();
            const auto hr = chain->Present(sync, flags);
            if (effects)
                effects->presented();
            // DXGI owns its queued buffers until the next acquisition. Only
            // synchronous paths need to wait here for work added by Present.
            if (!pendingFence)
                drain();
            check(hr, "Present");
            if (film) {
                // Submission already pumped the window. During overlapped play
                // the next input is on its way, so a second dispatch here only
                // stalls the waiting game. The next submission collects events
                // before taking the next sample. Keep both for synchronous UI.
                if (inputSent)
                    return;
                display.pump();
                return;
            }
            if (frameId == 2)
                SetWindowPos(display.window, nullptr, 0, 0, 520, 420,
                             SWP_NOACTIVATE | SWP_NOMOVE | SWP_NOZORDER);
            for (int tick = 0; tick < 20; tick++) {
                display.pump();
                Sleep(15);
            }
        }
    }
};
Renderer::Renderer(bool warp, bool debug, bool window, Mode mode, wire::Display initialDisplay)
    : impl(std::make_unique<Impl>(warp, debug, window, mode, initialDisplay)) {
}
Renderer::~Renderer() = default;
bool Renderer::supportsFormat(const wire::Format& request) const {
    return checkFormat(impl->device.Get(), request);
}
void Renderer::preloadEffects() {
    if (!impl->probeEffects || impl->preparing.valid() || impl->effects)
        return;
    // The worker owns its device reference and private SDK contexts. Only
    // the window thread ever touches the swap chain, command list and HWND.
    impl->preparing = std::async(std::launch::async, [device = impl->device, window = !!impl->chain] {
        return std::make_unique<Effects>(device.Get(), window);
    });
}
wire::Display Renderer::displayMode() const {
    return {impl->width, impl->height, impl->fullscreen};
}
void Renderer::finishUI(std::span<uint32_t> pixels, const wire::Swap& swap) {
    impl->finishUI(pixels, swap);
}
wire::Capabilities Renderer::capabilities() const {
    return impl->effects ? impl->effects->caps() : wire::Capabilities{};
}
std::string Renderer::providerVersion(uint32_t method) const {
    return impl->effects ? impl->effects->version(method) : std::string{};
}
uint64_t Renderer::upscaledFrames(uint32_t method) const {
    return impl->upscaledFrames.at(method);
}
uint64_t Renderer::generatedFrames(uint32_t method) const {
    return impl->effects ? impl->effects->generated(method) : 0;
}
void Renderer::beginInput() {
    if (impl->effects)
        impl->effects->input();
}
uint64_t Renderer::historyResets() const {
    return impl->resetFrames;
}
const SceneFrame& Renderer::sceneFrame() const {
    return impl->sceneFrame;
}
DepthView Renderer::depthView() const {
    return impl->display.depthView;
}
void Renderer::readSceneMotion(std::span<uint32_t> rg16f) {
    impl->readDepth(DepthView::off, rg16f.data(), rg16f.size(), true);
}
void Renderer::readSceneDepth(std::span<float> pixels) {
    impl->readDepth(DepthView::off, pixels.data(), pixels.size());
}
void Renderer::readDepthView(DepthView mode, std::span<uint32_t> pixels) {
    if (mode == DepthView::off)
        throw std::runtime_error("Choose a depth view");
    impl->readDepth(mode, pixels.data(), pixels.size());
}
void Renderer::drawUi(const wire::UiBatch& batch, std::span<const uint8_t> bytes,
                      std::span<uint32_t> pixels) {
    impl->drawUi(batch, bytes, pixels);
}
wire::Input Renderer::nextInput() {
    return impl->display.inputEvents.take();
}
void Renderer::waitForTitleKey() {
    impl->display.waitingForKey = true;
    impl->display.clipTitleCursor();
}
void Renderer::enterMenu(bool interactive) {
    if (impl->display.waitingForKey)
        impl->display.unlock();
    impl->display.waitingForKey = false;
    impl->display.interactive = interactive;
    if (interactive) {
        const RAWINPUTDEVICE mouse{1, 2, 0, impl->display.window};
        if (!RegisterRawInputDevices(&mouse, 1, sizeof mouse))
            win::fail("Register raw mouse");
        impl->display.alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
    }
}
void Renderer::cameraMode(bool enabled) {
    impl->display.setCamera(enabled);
}
bool Renderer::closeRequested() const {
    return impl->chain && impl->display.closed;
}
void Renderer::loading(bool menu, bool captureDepth) {
    // Direct renderer tests can enter gameplay without playing a movie.
    if (impl->preparing.valid()) {
        if (impl->chain)
            while (impl->preparing.wait_for(std::chrono::milliseconds(12)) == std::future_status::timeout)
                impl->display.pump();
        impl->effects = impl->preparing.get();
    } else if (impl->probeEffects && !impl->effects)
        impl->effects = std::make_unique<Effects>(impl->device.Get(), !!impl->chain);
    impl->captureDepth = captureDepth;
    if (menu && impl->chain)
        impl->display.running = true;
}
void Renderer::waitForPresentSlot(unsigned budgetMs) {
    if (!impl->frameReady || !impl->pendingFence)
        return;
    const auto ready = impl->frameReady->get();
    if (WaitForSingleObject(ready, 0) == WAIT_TIMEOUT && budgetMs)
        WaitForSingleObject(ready, budgetMs);
}
void Renderer::present(bool inputSent) {
    impl->present(inputSent);
}
std::wstring Renderer::adapter() const {
    return impl->adapterName;
}
uint64_t Renderer::smaaFrames() const {
    return impl->smaaFrameCount;
}
uint64_t Renderer::msaaFrames() const {
    return impl->multisampledFrames;
}
uint64_t Renderer::coverageBatches() const {
    return impl->coveredCutouts;
}
uint64_t Renderer::aaOffFrames() const {
    return impl->unfilteredFrames;
}
wire::Graphics Renderer::graphicsMode() const {
    return impl->graphics;
}
WindowActivity Renderer::windowActivity() const {
    return impl->chain && !impl->hidden ? impl->display.activity() : WindowActivity::foreground;
}
void Renderer::render(const wire::Frame& frame, uint32_t* result) {
    impl->draw(&frame, result);
}
void Renderer::video(std::span<const uint8_t> nv12, std::span<uint32_t> output) {
    if (!output.empty() && output.size() != media::lumaSize)
        throw std::runtime_error("Invalid video readback size");
    impl->draw(nullptr, output.empty() ? nullptr : output.data(), nv12);
}
uint32_t Renderer::clear(const wire::Clear& c, bool verify) {
    return impl->clear(c, verify);
}
} // namespace gpu
