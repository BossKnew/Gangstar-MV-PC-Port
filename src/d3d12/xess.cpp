#include "d3d12/effects.hpp"
#ifdef GMV_XESS
#include <xess/xess_d3d12.h>
#include <xell/xell_d3d12.h>
#include <xess_fg/xefg_swapchain_d3d12.h>
namespace gpu {
namespace {
struct Intel final : Backend {
    Library srLib, llLib, fgLib;
    xess_context_handle_t sr{};
    xefg_swapchain_handle_t fg{};
    xell_context_handle_t ll{};
    UINT serial{}, multiple{};
    bool enabled{}, failed{};
    decltype(&::xessD3D12CreateContext) xessD3D12CreateContext{};
    decltype(&::xessForceLegacyScaleFactors) xessForceLegacyScaleFactors{};
    decltype(&::xessGetOptimalInputResolution) xessGetOptimalInputResolution{};
    decltype(&::xessD3D12Init) xessD3D12Init{};
    decltype(&::xessD3D12Execute) xessD3D12Execute{};
    decltype(&::xessDestroyContext) xessDestroyContext{};
    decltype(&::xessGetVersion) xessGetVersion{};
    decltype(&::xellD3D12CreateContext) xellD3D12CreateContext{};
    decltype(&::xellSleep) xellSleep{};
    decltype(&::xellAddMarkerData) xellAddMarkerData{};
    decltype(&::xellGetVersion) xellGetVersion{};
    decltype(&::xellSetSleepMode) xellSetSleepMode{};
    decltype(&::xellDestroyContext) xellDestroyContext{};
    decltype(&::xefgSwapChainD3D12CreateContext) xefgSwapChainD3D12CreateContext{};
    decltype(&::xefgSwapChainSetLatencyReduction) xefgSwapChainSetLatencyReduction{};
    decltype(&::xefgSwapChainGetProperties) xefgSwapChainGetProperties{};
    decltype(&::xefgSwapChainD3D12InitFromSwapChainDesc) xefgSwapChainD3D12InitFromSwapChainDesc{};
    decltype(&::xefgSwapChainD3D12GetSwapChainPtr) xefgSwapChainD3D12GetSwapChainPtr{};
    decltype(&::xefgSwapChainSetNumInterpolatedFrames) xefgSwapChainSetNumInterpolatedFrames{};
    decltype(&::xefgSwapChainSetEnabled) xefgSwapChainSetEnabled{};
    decltype(&::xefgSwapChainD3D12TagFrameResource) xefgSwapChainD3D12TagFrameResource{};
    decltype(&::xefgSwapChainTagFrameConstants) xefgSwapChainTagFrameConstants{};
    decltype(&::xefgSwapChainSetPresentId) xefgSwapChainSetPresentId{};
    decltype(&::xefgSwapChainGetLastPresentStatus) xefgSwapChainGetLastPresentStatus{};
    decltype(&::xefgSwapChainDestroy) xefgSwapChainDestroy{};
    explicit Intel(ID3D12Device* device) {
        xess_version_t v{};
        if (srLib.load(L"libxess.dll") && srLib.get(xessD3D12CreateContext, "xessD3D12CreateContext") &&
            srLib.get(xessForceLegacyScaleFactors, "xessForceLegacyScaleFactors") &&
            srLib.get(xessGetOptimalInputResolution, "xessGetOptimalInputResolution") &&
            srLib.get(xessD3D12Init, "xessD3D12Init") && srLib.get(xessD3D12Execute, "xessD3D12Execute") &&
            srLib.get(xessDestroyContext, "xessDestroyContext") &&
            srLib.get(xessGetVersion, "xessGetVersion") && xessGetVersion(&v) >= 0 &&
            xessD3D12CreateContext(device, &sr) >= 0) {
            version = std::to_string(v.major) + "." + std::to_string(v.minor) + "." + std::to_string(v.patch);
            release();
        }
        xell_version_t l{};
        if (!llLib.load(L"libxell.dll") || !fgLib.load(L"libxess_fg.dll") ||
            !(llLib.get(xellD3D12CreateContext, "xellD3D12CreateContext") &&
              llLib.get(xellSleep, "xellSleep") && llLib.get(xellAddMarkerData, "xellAddMarkerData") &&
              llLib.get(xellGetVersion, "xellGetVersion") &&
              llLib.get(xellSetSleepMode, "xellSetSleepMode") &&
              llLib.get(xellDestroyContext, "xellDestroyContext") &&
              fgLib.get(xefgSwapChainD3D12CreateContext, "xefgSwapChainD3D12CreateContext") &&
              fgLib.get(xefgSwapChainSetLatencyReduction, "xefgSwapChainSetLatencyReduction") &&
              fgLib.get(xefgSwapChainGetProperties, "xefgSwapChainGetProperties") &&
              fgLib.get(xefgSwapChainD3D12InitFromSwapChainDesc, "xefgSwapChainD3D12InitFromSwapChainDesc") &&
              fgLib.get(xefgSwapChainD3D12GetSwapChainPtr, "xefgSwapChainD3D12GetSwapChainPtr") &&
              fgLib.get(xefgSwapChainSetNumInterpolatedFrames, "xefgSwapChainSetNumInterpolatedFrames") &&
              fgLib.get(xefgSwapChainSetEnabled, "xefgSwapChainSetEnabled") &&
              fgLib.get(xefgSwapChainD3D12TagFrameResource, "xefgSwapChainD3D12TagFrameResource") &&
              fgLib.get(xefgSwapChainTagFrameConstants, "xefgSwapChainTagFrameConstants") &&
              fgLib.get(xefgSwapChainSetPresentId, "xefgSwapChainSetPresentId") &&
              fgLib.get(xefgSwapChainGetLastPresentStatus, "xefgSwapChainGetLastPresentStatus") &&
              fgLib.get(xefgSwapChainDestroy, "xefgSwapChainDestroy")) ||
            xellGetVersion(&l) < 0 || (l.major == 1 && l.minor < 3))
            return;
        xefg_swapchain_properties_t props{};
        if (context(device) && xefgSwapChainGetProperties(fg, &props) >= 0 &&
            props.maxSupportedInterpolations)
            maximum = std::min(6u, 1u + props.maxSupportedInterpolations);
        destroy();
    }
    bool context(ID3D12Device* device) {
        return xellD3D12CreateContext(device, &ll) >= 0 &&
               xefgSwapChainD3D12CreateContext(device, &fg) >= 0 &&
               xefgSwapChainSetLatencyReduction(fg, ll) >= 0;
    }
    void destroy() {
        if (fg)
            xefgSwapChainDestroy(fg);
        if (ll)
            xellDestroyContext(ll);
        fg = nullptr;
        ll = nullptr;
        multiple = 0;
        enabled = failed = false;
    }
    void release() override {
        if (sr)
            xessDestroyContext(sr);
        sr = nullptr;
    }
    ~Intel() override {
        release();
        destroy();
    }
    bool setup(ID3D12Device* device, UINT w, UINT h, const wire::Graphics& g, UINT& rw, UINT& rh) override {
        constexpr xess_quality_settings_t modes[]{XESS_QUALITY_SETTING_QUALITY, XESS_QUALITY_SETTING_BALANCED,
                                                  XESS_QUALITY_SETTING_PERFORMANCE};
        xess_d3d12_init_params_t desc{};
        desc.outputResolution = {w, h};
        desc.qualitySetting = modes[g.quality - 1];
        desc.initFlags = XESS_INIT_FLAG_INVERTED_DEPTH | XESS_INIT_FLAG_RESPONSIVE_PIXEL_MASK |
                         XESS_INIT_FLAG_ENABLE_AUTOEXPOSURE;
        // XeSS 1.3+ has a different default table. Request the game's
        // exact 1.5, 1.7 and 2.0 ratios and validate the legal extent.
        xess_2d_t optimal{}, lo{}, hi{};
        if (xessD3D12CreateContext(device, &sr) < 0 || xessForceLegacyScaleFactors(sr, true) < 0 ||
            xessGetOptimalInputResolution(sr, &desc.outputResolution, desc.qualitySetting, &optimal, &lo,
                                          &hi) < 0 ||
            xessD3D12Init(sr, &desc) < 0)
            return false;
        if (rw < lo.x || rh < lo.y || rw > hi.x || rh > hi.y) {
            // Fixed-size XeSS kernels can require nearest-integer rounding.
            if (std::abs(int(optimal.x) - int(rw)) > 1 || std::abs(int(optimal.y) - int(rh)) > 1)
                return false;
            rw = optimal.x;
            rh = optimal.y;
        }
        return rw && rh && rw <= w && rh <= h;
    }
    bool upscale(const Inputs& in, ID3D12Resource* color, ID3D12Resource* output) override {
        const auto& f = in.frame;
        xess_d3d12_execute_params_t args{};
        args.pColorTexture = color;
        args.pVelocityTexture = in.motion;
        args.pDepthTexture = in.depth;
        args.pResponsivePixelMaskTexture = in.mask;
        args.pOutputTexture = output;
        args.jitterOffsetX = f.jitterX;
        args.jitterOffsetY = f.jitterY;
        args.exposureScale = 1;
        args.resetHistory = !f.previous.available();
        args.inputWidth = f.width;
        args.inputHeight = f.height;
        return xessD3D12Execute(sr, in.list, &args) >= 0;
    }
    bool create(ChainSetup s, SwapChain& chain) override {
        if (!context(s.device))
            return false;
        xefg_swapchain_d3d12_init_params_t desc{};
        desc.initFlags = XEFG_SWAPCHAIN_INIT_FLAG_INVERTED_DEPTH;
        desc.maxInterpolatedFrames = maximum - 1;
        desc.uiMode = XEFG_SWAPCHAIN_UI_MODE_BACKBUFFER_HUDLESS;
        xell_sleep_params_t params{};
        params.bLowLatencyMode = 1;
        return xellSetSleepMode(ll, &params) >= 0 &&
               xefgSwapChainD3D12InitFromSwapChainDesc(fg, s.window, &s.desc, nullptr, s.queue, s.factory,
                                                       &desc) >= 0 &&
               xefgSwapChainD3D12GetSwapChainPtr(fg, IID_PPV_ARGS(&chain)) >= 0 &&
               xefgSwapChainSetEnabled(fg, false) >= 0;
    }
    void stop(SwapChain& chain) override {
        if (enabled)
            xefgSwapChainSetEnabled(fg, false);
        chain.Reset();
        destroy();
    }
    void begin(UINT id) override {
        serial = id;
        failed |= xellSleep(ll, id) < 0;
    }
    void mark(Marker m) override {
        constexpr xell_latency_marker_type_t markers[]{
            XELL_SIMULATION_START, XELL_INPUT_SAMPLE,  XELL_SIMULATION_END, XELL_RENDERSUBMIT_START,
            XELL_RENDERSUBMIT_END, XELL_PRESENT_START, XELL_PRESENT_END};
        failed |= xellAddMarkerData(ll, serial, markers[UINT(m)]) < 0;
    }
    bool prepare(const Inputs& in, bool enable) override {
        if (failed && enable)
            return false;
        if (enabled != enable && xefgSwapChainSetEnabled(fg, enable) < 0)
            return false;
        const bool reset = !enabled;
        enabled = enable;
        if (!enable)
            return true;
        if (in.options.multiplier != multiple) {
            if (xefgSwapChainSetNumInterpolatedFrames(fg, in.options.multiplier - 1) < 0)
                return false;
            multiple = in.options.multiplier;
        }
        auto tag = [&](ID3D12Resource* r, xefg_swapchain_resource_type_t type) {
            xefg_swapchain_d3d12_resource_data_t t{};
            t.type = type;
            t.validity = XEFG_SWAPCHAIN_RV_UNTIL_NEXT_PRESENT;
            t.resourceSize = {UINT(r->GetDesc().Width), r->GetDesc().Height};
            t.pResource = r;
            t.incomingState = sampledState;
            return xefgSwapChainD3D12TagFrameResource(fg, in.list, serial, &t) >= 0;
        };
        const auto& f = in.frame;
        xefg_swapchain_frame_constant_data_t c{};
        // Column-vector GL matrices stored by column have exactly the
        // layout of the transposed DirectX row-vector matrices.
        const auto proj = f.current.unifiedProjection();
        std::copy(proj.begin(), proj.end(), c.projectionMatrix);
        std::copy(f.current.view.begin(), f.current.view.end(), c.viewMatrix);
        c.jitterOffsetX = f.jitterX;
        c.jitterOffsetY = f.jitterY;
        c.motionVectorScaleX = c.motionVectorScaleY = 1;
        c.frameRenderTime = f.deltaMs;
        c.resetHistory = reset;
        return tag(in.hudless, XEFG_SWAPCHAIN_RES_HUDLESS_COLOR) && tag(in.depth, XEFG_SWAPCHAIN_RES_DEPTH) &&
               tag(in.motion, XEFG_SWAPCHAIN_RES_MOTION_VECTOR) &&
               xefgSwapChainTagFrameConstants(fg, serial, &c) >= 0 &&
               xefgSwapChainSetPresentId(fg, serial) >= 0;
    }
    void end() override {
        xefg_swapchain_present_status_t result{};
        if (xefgSwapChainGetLastPresentStatus(fg, &result) < 0 || result.frameGenResult < 0) {
            std::fprintf(stderr, "XeSS-FG present error %d\n", int(result.frameGenResult));
            failed = true;
        } else if (result.isFrameGenEnabled && result.framesPresented > 1)
            generated += result.framesPresented - 1;
    }
};
} // namespace
std::unique_ptr<Backend> intelBackend(ID3D12Device* device) {
    return std::make_unique<Intel>(device);
}
} // namespace gpu
#else
namespace gpu {
std::unique_ptr<Backend> intelBackend(ID3D12Device*) {
    return {};
}
} // namespace gpu
#endif
