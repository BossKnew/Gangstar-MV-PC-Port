#include "d3d12/effects.hpp"
#include "movie_vs.h"
#include "transfer_ps.h"

namespace gpu {
// All providers consume the same linear FP16 scene. The transfer back to the
// original display encoding happens before the native-resolution HUD.
struct Effects::Transfer {
    UINT width{}, height{};
    Resource input, output;
    Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> srv, rtv;
    Microsoft::WRL::ComPtr<ID3D12RootSignature> root;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> decode, encode;
    static constexpr auto linear = DXGI_FORMAT_R16G16B16A16_FLOAT;
    static constexpr auto sampled =
        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;

    void createTransfer(ID3D12Device* device) {
        if (root)
            return;
        D3D12_DESCRIPTOR_HEAP_DESC heap{};
        heap.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        heap.NumDescriptors = 1;
        check(device->CreateDescriptorHeap(&heap, IID_PPV_ARGS(&rtv)), "SR input target");
        heap.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        // Slot zero always samples the FP16 output. The scene source may
        // change per frame (e.g. reflections) while the GPU reads the last one.
        heap.NumDescriptors = 3;
        heap.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        check(device->CreateDescriptorHeap(&heap, IID_PPV_ARGS(&srv)), "SR color sources");
        D3D12_DESCRIPTOR_RANGE range{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0, 0};
        D3D12_ROOT_PARAMETER params[2]{};
        params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        params[0].DescriptorTable = {1, &range};
        params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        params[1].Constants = {0, 0, 3};
        params[0].ShaderVisibility = params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_STATIC_SAMPLER_DESC sampler{};
        sampler.Filter = D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT;
        sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        sampler.ComparisonFunc = D3D12_COMPARISON_FUNC_ALWAYS;
        sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_ROOT_SIGNATURE_DESC desc{2, params, 1, &sampler, D3D12_ROOT_SIGNATURE_FLAG_NONE};
        Microsoft::WRL::ComPtr<ID3DBlob> blob, errors;
        check(D3D12SerializeRootSignature(&desc, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &errors),
              "Serialize SR transfer");
        check(device->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(),
                                          IID_PPV_ARGS(&root)),
              "SR transfer signature");
        D3D12_GRAPHICS_PIPELINE_STATE_DESC state{};
        state.pRootSignature = root.Get();
        state.VS = {g_movie_vs, sizeof g_movie_vs};
        state.PS = {g_transfer_ps, sizeof g_transfer_ps};
        state.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        state.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
        state.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        state.RasterizerState.DepthClipEnable = TRUE;
        state.SampleMask = UINT_MAX;
        state.SampleDesc.Count = state.NumRenderTargets = 1;
        state.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
        state.RTVFormats[0] = linear;
        check(device->CreateGraphicsPipelineState(&state, IID_PPV_ARGS(&decode)), "SR decode pipeline");
        state.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
        check(device->CreateGraphicsPipelineState(&state, IID_PPV_ARGS(&encode)), "SR encode pipeline");
    }

    void resize(ID3D12Device* device, UINT w, UINT h, UINT rw, UINT rh) {
        width = w;
        height = h;
        createTransfer(device);
        input = createResource(device, tex(rw, rh, linear, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET),
                               D3D12_HEAP_TYPE_DEFAULT, sampled);
        output = createResource(device, tex(w, h, linear, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS),
                                D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        device->CreateRenderTargetView(input.Get(), nullptr, rtv->GetCPUDescriptorHandleForHeapStart());
        device->CreateShaderResourceView(output.Get(), nullptr, srv->GetCPUDescriptorHandleForHeapStart());
    }
    bool draw(Backend& backend, ID3D12Device* device, const Inputs& in, ID3D12Resource* color,
              D3D12_CPU_DESCRIPTOR_HANDLE target) {
        auto* list = in.list;
        const auto& frame = in.frame;
        const auto stride = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        D3D12_SHADER_RESOURCE_VIEW_DESC view{};
        view.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        view.Format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        view.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        view.Texture2D.MipLevels = 1;
        const auto offset = (1 + in.slot) * stride;
        auto source = srv->GetCPUDescriptorHandleForHeapStart();
        source.ptr += offset;
        device->CreateShaderResourceView(color, &view, source);
        auto convert = [&](UINT w, UINT h, bool final, bool upscaled, D3D12_CPU_DESCRIPTOR_HANDLE dst) {
            auto handle = srv->GetGPUDescriptorHandleForHeapStart();
            if (!upscaled)
                handle.ptr += offset;
            ID3D12DescriptorHeap* heaps[]{srv.Get()};
            list->SetDescriptorHeaps(1, heaps);
            list->SetGraphicsRootSignature(root.Get());
            list->SetGraphicsRootDescriptorTable(0, handle);
            const float pixelSize[]{1.f / w, 1.f / h};
            list->SetGraphicsRoot32BitConstants(1, 2, pixelSize, 0);
            list->SetGraphicsRoot32BitConstant(1, final, 2);
            const D3D12_VIEWPORT vp{0, 0, float(w), float(h), 0, 1};
            const D3D12_RECT rect{0, 0, LONG(w), LONG(h)};
            list->RSSetViewports(1, &vp);
            list->RSSetScissorRects(1, &rect);
            list->OMSetRenderTargets(1, &dst, FALSE, nullptr);
            list->SetPipelineState(final ? encode.Get() : decode.Get());
            list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            list->DrawInstanced(3, 1, 0, 0);
        };
        if (!frame.current.available()) {
            convert(width, height, true, false, target);
            return false;
        }
        transition(list, input.Get(), sampled, D3D12_RESOURCE_STATE_RENDER_TARGET);
        convert(frame.width, frame.height, false, false, rtv->GetCPUDescriptorHandleForHeapStart());
        transition(list, input.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, sampled);
        transition(list, output.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                   D3D12_RESOURCE_STATE_UNORDERED_ACCESS);

        const bool ok = backend.upscale(in, input.Get(), output.Get());
        // Discard SDK compute bindings before any graphics pass reuses its UAVs.
        list->ClearState(nullptr);
        transition(list, output.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                   D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        convert(width, height, true, ok, target);
        if (!ok) {
            std::fprintf(stderr, "%s dispatch failed, restoring native rendering\n", backend.version.c_str());
            backend.version.clear();
        }
        return ok;
    }
};
Effects::Effects(ID3D12Device* device, bool window) : windowed(window) {
    sdk[wire::XeSS] = intelBackend(device);
    sdk[wire::FSR] = amdBackend(device);
}
Effects::~Effects() {
    release();
}
wire::Capabilities Effects::caps() const {
    wire::Capabilities c;
    for (auto m : wire::providers)
        if (sdk[m]) {
            if (!sdk[m]->version.empty())
                c.bits |= 1u << m;
            if (windowed)
                c.bits |= sdk[m]->maximum << (4 * m);
        }
    return c;
}
std::string Effects::version(UINT id) const {
    return id < sdk.size() && sdk[id] ? sdk[id]->version : std::string{};
}
uint64_t Effects::generated(UINT id) const {
    return id < sdk.size() && sdk[id] ? sdk[id]->generated : 0;
}
void Effects::release() {
    if (sr)
        sr->release();
    sr = nullptr;
    transfer.reset();
    index = phases = 0;
}
bool Effects::configure(ID3D12Device* device, UINT w, UINT h, const wire::Graphics& g, UINT& rw, UINT& rh) {
    sr = sdk[g.upscale()].get();
    if (!sr)
        return false;
    rw = g.scaled(w);
    rh = g.scaled(h);
    if (!sr->setup(device, w, h, g, rw, rh)) {
        std::fprintf(stderr, "%s setup failed at %ux%u\n", sr->version.c_str(), w, h);
        sr->version.clear();
        release();
        return false;
    }
    phases = std::max(8u, UINT(8.0 * w * w / (double(rw) * rw)));
    transfer = std::make_unique<Transfer>();
    transfer->resize(device, w, h, rw, rh);
    return true;
}
void Effects::jitter(float& x, float& y) const {
    auto halton = [](UINT n, UINT base) {
        float value = 0, k = 1;
        for (; n; n /= base) {
            k /= base;
            value += k * (n % base);
        }
        return value - .5f;
    };
    x = halton(index + 1, 2);
    y = halton(index + 1, 3);
}
bool Effects::render(ID3D12Device* device, const Inputs& in, ID3D12Resource* color,
                     D3D12_CPU_DESCRIPTOR_HANDLE dst) {
    const bool ok = transfer->draw(*sr, device, in, color, dst);
    index = ok ? (index + 1) % phases : 0;
    return ok;
}
bool Effects::create(ChainSetup setup, SwapChain& chain, UINT id) {
    fg = sdk[id].get();
    if (!fg || !fg->create(setup, chain)) {
        std::fprintf(stderr, "Failed to create %s frame generation swap chain\n", wire::providerNames[id]);
        if (fg)
            fg->maximum = 0;
        stop(chain);
        return false;
    }
    const auto& d = setup.desc;
    hudless = createResource(setup.device, tex(d.Width, d.Height, d.Format, D3D12_RESOURCE_FLAG_NONE),
                             D3D12_HEAP_TYPE_DEFAULT, sampledState);
    hudless->SetName(L"GMV scene before HUD");
    return true;
}
void Effects::wait() {
    if (fg)
        fg->wait();
}
void Effects::stop(SwapChain& chain) {
    wait();
    if (fg)
        fg->stop(chain);
    else
        chain.Reset();
    fg = nullptr;
    hudless.Reset();
    active = started = submitting = false;
}
void Effects::mark(Marker m) {
    if (fg)
        fg->mark(m);
}
void Effects::start() {
    if (started)
        return;
    started = true;
    ++serial;
    if (fg)
        fg->begin(serial);
    mark(Marker::SimulationStart);
    mark(Marker::Input);
}
void Effects::input() {
    start();
}
void Effects::submit() {
    start();
    if (!submitting) {
        mark(Marker::SimulationEnd);
        mark(Marker::SubmitStart);
        submitting = true;
    }
}
void Effects::submitted() {
    if (submitting)
        mark(Marker::SubmitEnd);
    submitting = false;
    if (!windowed)
        started = false;
}
void Effects::presenting() {
    if (started)
        mark(Marker::PresentStart);
}
void Effects::presented() {
    if (started)
        mark(Marker::PresentEnd);
    if (fg && active)
        fg->end();
    started = false;
}
void Effects::snapshot(ID3D12GraphicsCommandList* list, ID3D12Resource* scene) {
    if (!fg)
        return;
    transition(list, hudless.Get(), sampledState, D3D12_RESOURCE_STATE_COPY_DEST);
    list->CopyResource(hudless.Get(), scene);
    transition(list, hudless.Get(), D3D12_RESOURCE_STATE_COPY_DEST, sampledState);
}
bool Effects::prepare(Inputs in, bool enable) {
    if (!fg)
        return false;
    in.hudless = hudless.Get();
    if (!fg->prepare(in, enable)) {
        std::fprintf(stderr, "Disabling unavailable %s frame generation\n",
                     wire::providerNames[in.options.fg]);
        fg->maximum = 0;
        fg->prepare(in, false);
        enable = false;
    }
    active = enable;
    return active;
}
} // namespace gpu
