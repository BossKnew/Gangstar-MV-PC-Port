#include "d3d12/reflections.hpp"
#include "movie_vs.h"
#include "reflections_ps.h"

namespace gpu {
namespace {
constexpr auto sampled = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
constexpr auto rendering = D3D12_RESOURCE_STATE_RENDER_TARGET;
struct Constants {
    float width, height, jitterX, jitterY;
    WaterView view;
    UINT upscale;
    float daylight;
    float pad[2];
    std::array<float, 4> mapping;
};
static_assert(sizeof(Constants) == 28 * sizeof(UINT));
} // namespace

Reflections::Reflections(ID3D12Device* device, UINT w, UINT h, UINT samples, ID3D12Resource* depth) {
    D3D12_DESCRIPTOR_HEAP_DESC heap{};
    heap.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    heap.NumDescriptors = 2;
    check(device->CreateDescriptorHeap(&heap, IID_PPV_ARGS(&targets)), "Reflection targets");
    maskView = targets->GetCPUDescriptorHandleForHeapStart();
    resultView = {maskView.ptr + device->GetDescriptorHandleIncrementSize(heap.Type)};
    heap.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    heap.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    heap.NumDescriptors = 2 * 4;
    check(device->CreateDescriptorHeap(&heap, IID_PPV_ARGS(&sources)), "Reflection inputs");

    auto surface = tex(w, h, format, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
    surface.SampleDesc.Count = samples;
    D3D12_CLEAR_VALUE black{};
    black.Format = format;
    mask = createResource(device, surface, D3D12_HEAP_TYPE_DEFAULT, rendering, &black);
    device->CreateRenderTargetView(mask.Get(), nullptr, maskView);
    auto desc = tex(w, h, DXGI_FORMAT_R8G8B8A8_TYPELESS, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
    result = createResource(device, desc, D3D12_HEAP_TYPE_DEFAULT, rendering);
    D3D12_RENDER_TARGET_VIEW_DESC view{};
    view.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
    view.Format = format;
    device->CreateRenderTargetView(result.Get(), &view, resultView);
    if (samples > 1) {
        const auto single = tex(w, h, format, D3D12_RESOURCE_FLAG_NONE);
        resolvedMask = createResource(device, single, D3D12_HEAP_TYPE_DEFAULT, sampled);
    }
    auto srv = sources->GetCPUDescriptorHandleForHeapStart();
    const auto stride = device->GetDescriptorHandleIncrementSize(heap.Type);
    const auto base = sources->GetGPUDescriptorHandleForHeapStart();
    for (UINT i = 0; i < 2; ++i) {
        sceneViews[i] = srv;
        tables[i] = {base.ptr + i * 4 * stride};
        srv.ptr += stride;
        device->CreateShaderResourceView(depth, nullptr, srv);
        srv.ptr += stride;
        device->CreateShaderResourceView(material(), nullptr, srv);
        srv.ptr += stride;
        tileViews[i] = srv;
        srv.ptr += stride;
    }

    D3D12_DESCRIPTOR_RANGE range{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 4, 0, 0, 0};
    D3D12_ROOT_PARAMETER params[2]{};
    params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[0].DescriptorTable = {1, &range};
    params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    params[1].Constants = {0, 0, sizeof(Constants) / 4};
    params[0].ShaderVisibility = params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_STATIC_SAMPLER_DESC sampler{};
    sampler.Filter = D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT;
    sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.ComparisonFunc = D3D12_COMPARISON_FUNC_ALWAYS;
    sampler.MaxAnisotropy = 1;
    sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_STATIC_SAMPLER_DESC samplers[]{sampler, sampler};
    samplers[1].ShaderRegister = 1;
    samplers[1].AddressU = samplers[1].AddressV = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
    D3D12_ROOT_SIGNATURE_DESC signature{2, params, 2, samplers, D3D12_ROOT_SIGNATURE_FLAG_NONE};
    Ptr<ID3DBlob> blob, errors;
    check(D3D12SerializeRootSignature(&signature, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &errors),
          "Serialize reflection signature");
    check(
        device->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&root)),
        "Reflection signature");
    D3D12_GRAPHICS_PIPELINE_STATE_DESC state{};
    state.pRootSignature = root.Get();
    state.VS = {g_movie_vs, sizeof g_movie_vs};
    state.PS = {g_reflections_ps, sizeof g_reflections_ps};
    state.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    state.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    state.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    state.RasterizerState.DepthClipEnable = TRUE;
    state.SampleMask = UINT_MAX;
    state.SampleDesc.Count = 1;
    state.NumRenderTargets = 1;
    state.RTVFormats[0] = format;
    state.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    check(device->CreateGraphicsPipelineState(&state, IID_PPV_ARGS(&pipeline)), "Reflection pipeline");
}

void Reflections::clear(ID3D12GraphicsCommandList* list) {
    span = 0;
    candidate.Reset();
    constexpr float zero[4]{};
    list->ClearRenderTargetView(maskView, zero, 0, nullptr);
}

void Reflections::observeSea(const wire::UiBatch& batch, ID3D12Resource* texture) {
    // Exclude foam strips and shoreline decals. Select a long baseline
    // across the level's repeating BC3 sea, independent of batch order.
    if (batch.format != wire::ImageFormat::bc3 || batch.w != 512 || batch.h != 512 || batch.repeat != 3)
        return;
    const auto& a = batch.vertices[0];
    for (UINT i = 1; i < batch.vertexCount; ++i) {
        const auto& b = batch.vertices[i];
        const float u = b.u - a.u, v = b.v - a.v;
        const float length2 = u * u + v * v;
        if (length2 > std::max(span, 1.f)) {
            first = a;
            last = b;
            span = length2;
            candidate = texture;
        }
    }
}

WaterView Reflections::prepare(ID3D12GraphicsCommandList* list, const SceneFrame& frame, bool fillSea,
                               bool extended) {
    if (resolvedMask) {
        transition(list, mask.Get(), rendering, D3D12_RESOURCE_STATE_RESOLVE_SOURCE);
        transition(list, resolvedMask.Get(), sampled, D3D12_RESOURCE_STATE_RESOLVE_DEST);
        list->ResolveSubresource(resolvedMask.Get(), 0, mask.Get(), 0, format);
        transition(list, resolvedMask.Get(), D3D12_RESOURCE_STATE_RESOLVE_DEST, sampled);
        transition(list, mask.Get(), D3D12_RESOURCE_STATE_RESOLVE_SOURCE, rendering);
    } else
        transition(list, mask.Get(), rendering, sampled);
    const auto& camera = frame.current;
    seconds += frame.deltaMs * .001f;
    WaterView view{camera.projection[0], camera.projection[5], seconds,
                   fillSea ? (extended ? 2.f : 1.f) : 0.f, {}};
    const auto eye = camera.eye();
    for (unsigned i = 0; i < 3; ++i) {
        for (unsigned j = 0; j < 3; ++j)
            view.axes[i][j] = camera.view[4 * i + j];
        view.axes[i][3] = eye[i];
    }
    if (candidate) {
        // XY texture axes on this map are orthogonal, equally scaled and
        // mirrored. Undo clip XY using W, even for vertices behind the eye.
        auto world = [&](const wire::ClipVertex& p, unsigned axis) {
            const auto& c = view.axes[axis];
            return c[3] + c[0] * p.x / view.focalX + c[1] * p.y / view.focalY + c[2] * p.w;
        };
        const float x = world(first, 0), y = world(first, 1);
        const float dx = world(last, 0) - x, dy = world(last, 1) - y;
        const float du = last.u - first.u, dv = last.v - first.v;
        const float d2 = dx * dx + dy * dy;
        // One ocean tile spans about 47 m. Reject local mesh UVs.
        if (d2 > span * 4000.f * 4000.f && d2 < span * 5500.f * 5500.f && std::abs(world(first, 2)) < 51 &&
            std::abs(world(last, 2)) < 51) {
            const float a = (dx * du - dy * dv) / d2, b = (dy * du + dx * dv) / d2;
            mapping = {a, b, first.u - x * a - y * b, first.v - x * b + y * a};
            tile = candidate;
        }
    }
    return view;
}

ID3D12Resource* Reflections::render(ID3D12Device* device, ID3D12GraphicsCommandList* list,
                                    ID3D12Resource* scene, const SceneFrame& frame, UINT slot,
                                    const WaterView& view, bool upscale) {
    transition(list, scene, rendering, sampled);
    // A clear color change may replace the scene resource without a resize.
    D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
    srv.Format = format;
    srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    srv.Texture2D.MipLevels = 1;
    srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    device->CreateShaderResourceView(scene, &srv, sceneViews[slot]);
    submitted[slot] = tile;
    device->CreateShaderResourceView(tile.Get(), tile ? nullptr : &srv, tileViews[slot]);
    const float hours = frame.current.timeMs / 3600000.f;
    const float day = std::clamp((7.25f - std::abs(hours - 12.f)) / 1.5f, 0.f, 1.f);
    const Constants data{float(frame.width),
                         float(frame.height),
                         frame.jitterX,
                         frame.jitterY,
                         view,
                         UINT(upscale),
                         day * day * (3 - 2 * day),
                         {},
                         mapping};
    ID3D12DescriptorHeap* heaps[]{sources.Get()};
    list->SetDescriptorHeaps(1, heaps);
    list->SetGraphicsRootSignature(root.Get());
    list->SetPipelineState(pipeline.Get());
    list->SetGraphicsRootDescriptorTable(0, tables[slot]);
    list->SetGraphicsRoot32BitConstants(1, sizeof data / 4, &data, 0);
    list->OMSetRenderTargets(1, &resultView, FALSE, nullptr);
    const D3D12_VIEWPORT vp{0, 0, data.width, data.height, 0, 1};
    const D3D12_RECT rect{0, 0, LONG(frame.width), LONG(frame.height)};
    list->RSSetViewports(1, &vp);
    list->RSSetScissorRects(1, &rect);
    list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    list->DrawInstanced(3, 1, 0, 0);
    transition(list, scene, sampled, rendering);
    if (!resolvedMask)
        transition(list, mask.Get(), sampled, rendering);
    return result.Get();
}
} // namespace gpu
