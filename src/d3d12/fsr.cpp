#include "d3d12/effects.hpp"
#ifdef GMV_FFX
#include <api/include/ffx_api_loader.h>
#include <api/include/dx12/ffx_api_dx12.h>
#include <upscalers/include/ffx_upscale.h>
#include <framegeneration/include/ffx_framegeneration.h>
#include <framegeneration/include/dx12/ffx_api_framegeneration_dx12.h>
#include <amd/antilag2/ffx_antilag2_dx12.h>
#include <cfloat>
#include <atomic>
namespace gpu {
namespace {
namespace al = AMD::AntiLag2DX12;
struct Fidelity final : Backend {
    Library library;
    ffxFunctions api{};
    ffxContext context{}, swap{}, generation{};
    uint64_t id{}, frameId{};
    al::Context lag{};
    bool antiLag{}, running{};
    std::atomic<uint64_t> interpolated{};
    IDXGISwapChain4* proxy{};
    explicit Fidelity(ID3D12Device* device) {
        if (!library.load(L"amd_fidelityfx_loader_dx12.dll"))
            return;
        ffxLoadFunctions(&api, library.handle);
        if (!api.Query || !api.Configure || !api.CreateContext || !api.DestroyContext || !api.Dispatch)
            return;
        const auto dir = win::executableDirectory();
        auto find = [&](uint64_t type, bool upscaler) {
            uint64_t count = 16, ids[16]{};
            const char* names[16]{};
            ffxQueryDescGetVersions q{
                {FFX_API_QUERY_DESC_TYPE_GET_VERSIONS}, type, device, &count, ids, names};
            if (api.Query(nullptr, &q.header))
                return;
            for (unsigned i = 0; i < count && i < std::size(ids); ++i) {
                if (!names[i])
                    continue;
                if (!upscaler) {
                    maximum = 2;
                    return;
                }
                if (std::string_view(names[i]).starts_with("3.1.")) {
                    version = names[i];
                    id = ids[i];
                    return;
                }
            }
        };
        if (GetFileAttributesW((dir / L"amd_fidelityfx_upscaler_dx12.dll").c_str()) !=
            INVALID_FILE_ATTRIBUTES)
            find(FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE, true);
        if (GetFileAttributesW((dir / L"amd_fidelityfx_framegeneration_dx12.dll").c_str()) !=
            INVALID_FILE_ATTRIBUTES)
            find(FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION, false);
    }
    void release() override {
        if (context)
            api.DestroyContext(&context, nullptr);
        context = nullptr;
    }
    ~Fidelity() override { release(); }
    bool setup(ID3D12Device* device, UINT w, UINT h, const wire::Graphics& settings, UINT& rw,
               UINT& rh) override {
        const UINT quality = settings.quality;
        ffxCreateBackendDX12Desc dx{{FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_DX12}, device};
        ffxCreateContextDescUpscaleVersion apiVersion{
            {FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE_VERSION, &dx.header}, FFX_UPSCALER_VERSION};
        ffxOverrideVersion select{{FFX_API_DESC_TYPE_OVERRIDE_VERSION, &apiVersion.header}, id};
        ffxCreateContextDescUpscale desc{{FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE, &select.header},
                                         FFX_UPSCALE_ENABLE_DEPTH_INVERTED |
                                             FFX_UPSCALE_ENABLE_DEPTH_INFINITE |
                                             FFX_UPSCALE_ENABLE_AUTO_EXPOSURE,
                                         {w, h},
                                         {w, h},
                                         nullptr};
        if (api.CreateContext(&context, &desc.header, nullptr))
            return false;
        ffxQueryGetProviderVersion actual{{FFX_API_QUERY_DESC_TYPE_GET_PROVIDER_VERSION}};
        if (api.Query(&context, &actual.header) || actual.versionId != id)
            return false;
        ffxQueryDescUpscaleGetRenderResolutionFromQualityMode size{
            {FFX_API_QUERY_DESC_TYPE_UPSCALE_GETRENDERRESOLUTIONFROMQUALITYMODE}, w, h, quality, &rw, &rh};
        if (api.Query(&context, &size.header) || !rw || !rh || rw > w || rh > h)
            return false;

        return rw == settings.scaled(w) && rh == settings.scaled(h);
    }
    bool upscale(const Inputs& in, ID3D12Resource* input, ID3D12Resource* output) override {
        const auto& frame = in.frame;
        ffxDispatchDescUpscale args{};
        args.header.type = FFX_API_DISPATCH_DESC_TYPE_UPSCALE;
        args.commandList = in.list;
        args.color = ffxApiGetResourceDX12(input, FFX_API_RESOURCE_STATE_PIXEL_COMPUTE_READ);
        args.depth = ffxApiGetResourceDX12(in.depth, FFX_API_RESOURCE_STATE_PIXEL_COMPUTE_READ);
        args.motionVectors = ffxApiGetResourceDX12(in.motion, FFX_API_RESOURCE_STATE_PIXEL_COMPUTE_READ);
        args.reactive = ffxApiGetResourceDX12(in.mask, FFX_API_RESOURCE_STATE_PIXEL_COMPUTE_READ);
        args.output = ffxApiGetResourceDX12(output, FFX_API_RESOURCE_STATE_UNORDERED_ACCESS);
        args.jitterOffset = {frame.jitterX, frame.jitterY};
        args.motionVectorScale = {1, 1};
        args.renderSize = {frame.width, frame.height};
        args.upscaleSize = {in.width, in.height};
        args.preExposure = 1;
        args.frameTimeDelta = frame.deltaMs;
        args.reset = !frame.previous.available();
        args.cameraNear = FLT_MAX;
        args.cameraFar = 1;
        args.cameraFovAngleVertical = frame.current.verticalFov();
        args.viewSpaceToMetersFactor = .01f; // Approximate guest centimeters.

        return !api.Dispatch(&context, &args.header);
    }

    bool create(ChainSetup s, SwapChain& chain) override {
        const auto& d = s.desc;
        const auto format = ffxApiGetSurfaceFormatDX12(d.Format);
        ffxCreateContextDescFrameGenerationHudless hud{
            {FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION_HUDLESS}, format};
        ffxCreateContextDescFrameGenerationVersion v{
            {FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION_VERSION, &hud.header},
            FFX_FRAMEGENERATION_VERSION};
        ffxCreateBackendDX12Desc dx{{FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_DX12, &v.header}, s.device};
        ffxCreateContextDescFrameGeneration fg{{FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION, &dx.header},
                                               FFX_FRAMEGENERATION_ENABLE_DEPTH_INVERTED |
                                                   FFX_FRAMEGENERATION_ENABLE_DEPTH_INFINITE,
                                               {d.Width, d.Height},
                                               {d.Width, d.Height},
                                               format};
        if (auto error = api.CreateContext(&generation, &fg.header, nullptr)) {
            std::fprintf(stderr, "%s FG context error %u\n", wire::providerNames[wire::FSR], unsigned(error));
            return false;
        }
        ffxCreateContextDescFrameGenerationSwapChainVersionDX12 sv{
            {FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATIONSWAPCHAIN_VERSION_DX12},
            FFX_FRAMEGENERATION_SWAPCHAIN_DX12_VERSION};
        DXGI_SWAP_CHAIN_FULLSCREEN_DESC full{};
        full.Windowed = TRUE;
        ffxCreateContextDescFrameGenerationSwapChainForHwndDX12 desc{
            {FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATIONSWAPCHAIN_FOR_HWND_DX12, &sv.header},
            &proxy,
            s.window,
            &s.desc,
            &full,
            s.factory,
            s.queue};
        if (auto error = api.CreateContext(&swap, &desc.header, nullptr); error || !proxy) {
            std::fprintf(stderr, "%s interpolation swap chain error %u\n", wire::providerNames[wire::FSR],
                         unsigned(error));
            return false;
        }
        chain.Attach(proxy);
        antiLag = al::Initialize(&lag, s.device) == S_OK;
        return true;
    }
    void begin(UINT) override {
        if (antiLag)
            al::Update(&lag, true, 0);
    }
    void mark(Marker m) override {
        if (antiLag && m == Marker::SubmitEnd)
            al::MarkEndOfFrameRendering(&lag);
    }
    void wait() override {
        if (!swap)
            return;
        ffxDispatchDescFrameGenerationSwapChainWaitForPresentsDX12 w{
            {FFX_API_DISPATCH_DESC_TYPE_FRAMEGENERATIONSWAPCHAIN_WAIT_FOR_PRESENTS_DX12}};
        api.Dispatch(&swap, &w.header);
        generated = interpolated.load();
    }
    void end() override { generated = interpolated.load(); }
    bool disable() {
        if (!running)
            return true;
        wait();
        ffxConfigureDescFrameGeneration cfg{{FFX_API_CONFIGURE_DESC_TYPE_FRAMEGENERATION}};
        cfg.swapChain = proxy;
        cfg.frameID = ++frameId;
        const auto rc = api.Configure(&generation, &cfg.header);
        running = false;
        return !rc;
    }
    void stop(SwapChain& chain) override {
        disable();
        wait();
        if (generation)
            api.DestroyContext(&generation, nullptr);
        if (swap)
            api.DestroyContext(&swap, nullptr);
        generation = swap = nullptr;
        chain.Reset();
        proxy = nullptr;
        if (antiLag)
            al::DeInitialize(&lag);
        antiLag = false;
    }
    bool prepare(const Inputs& in, bool enable) override {
        if (!enable)
            return disable();
        const auto& f = in.frame;
        ffxConfigureDescFrameGeneration cfg{{FFX_API_CONFIGURE_DESC_TYPE_FRAMEGENERATION}};
        cfg.swapChain = proxy;
        cfg.frameGenerationEnabled = true;
        cfg.frameGenerationCallback = [](ffxDispatchDescFrameGeneration* args, void* user) {
            auto& self = *static_cast<Fidelity*>(user);
            const auto result = self.api.Dispatch(&self.generation, &args->header);
            if (!result)
                self.interpolated += args->numGeneratedFrames;
            else
                std::fprintf(stderr, "%s interpolation failed %u\n", wire::providerNames[wire::FSR],
                             unsigned(result));
            return result;
        };
        cfg.frameGenerationCallbackUserContext = this;
        cfg.generationRect.width = in.width;
        cfg.generationRect.height = in.height;
        cfg.HUDLessColor = ffxApiGetResourceDX12(in.hudless, FFX_API_RESOURCE_STATE_PIXEL_COMPUTE_READ);
        cfg.frameID = ++frameId;
        if (api.Configure(&generation, &cfg.header))
            return false;
        ffxDispatchDescFrameGenerationPrepareV2 p{{FFX_API_DISPATCH_DESC_TYPE_FRAMEGENERATION_PREPARE_V2}};
        p.frameID = frameId;
        p.commandList = in.list;
        p.renderSize = {f.width, f.height};
        p.jitterOffset = {f.jitterX, f.jitterY};
        p.motionVectorScale = {1, 1};
        p.frameTimeDelta = f.deltaMs;
        p.reset = !running;
        p.cameraNear = FLT_MAX;
        p.cameraFar = 1;
        p.cameraFovAngleVertical = f.current.verticalFov();
        p.viewSpaceToMetersFactor = .01f;
        p.depth = ffxApiGetResourceDX12(in.depth, FFX_API_RESOURCE_STATE_PIXEL_COMPUTE_READ);
        p.motionVectors = ffxApiGetResourceDX12(in.motion, FFX_API_RESOURCE_STATE_PIXEL_COMPUTE_READ);
        auto pos = f.current.eye();
        for (int i = 0; i < 3; ++i) {
            p.cameraPosition[i] = pos[i];
            p.cameraRight[i] = f.current.view[i * 4];
            p.cameraUp[i] = f.current.view[i * 4 + 1];
            p.cameraForward[i] = f.current.view[i * 4 + 2];
        }
        running = true;
        return !api.Dispatch(&generation, &p.header);
    }
};
} // namespace
std::unique_ptr<Backend> amdBackend(ID3D12Device* device) {
    return std::make_unique<Fidelity>(device);
}
} // namespace gpu
#else
namespace gpu {
std::unique_ptr<Backend> amdBackend(ID3D12Device*) {
    return {};
}
} // namespace gpu
#endif
