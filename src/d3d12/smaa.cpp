#include "d3d12/smaa.hpp"
#include "movie_vs.h" // Shared fullscreen triangle, SV_VertexID only.
#include "smaa_detect.h"
#include "smaa_calculate.h"
#include "smaa_blend.h"
#include "Textures/AreaTex.h"
#include "Textures/SearchTex.h"
#include <cstring>

namespace gpu {
namespace {
constexpr auto rgba = DXGI_FORMAT_R8G8B8A8_UNORM;
constexpr auto srgb = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
constexpr auto rg = DXGI_FORMAT_R8G8_UNORM;
constexpr auto sampled = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
constexpr auto render = D3D12_RESOURCE_STATE_RENDER_TARGET;
constexpr auto copy = D3D12_RESOURCE_STATE_COPY_SOURCE;
static_assert(sizeof(areaTexBytes) == AREATEX_SIZE && sizeof(searchTexBytes) == SEARCHTEX_SIZE);

Resource lookup(ID3D12Device* device, ID3D12GraphicsCommandList* list, std::vector<Resource>& inFlight,
                DXGI_FORMAT format, UINT w, UINT h, UINT pitch, const unsigned char* bytes) {
    const auto desc = tex(w, h, format, D3D12_RESOURCE_FLAG_NONE);
    auto image = createResource(device, desc, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COPY_DEST);
    D3D12_TEXTURE_COPY_LOCATION src{}, dst{};
    UINT64 size = 0;
    device->GetCopyableFootprints(&desc, 0, 1, 0, &src.PlacedFootprint, nullptr, nullptr, &size);
    auto staging =
        createResource(device, buffer(size), D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ);
    void* ptr = nullptr;
    const D3D12_RANGE none{};
    check(staging->Map(0, &none, &ptr), "Map SMAA lookup texture");
    for (UINT y = 0; y < h; ++y)
        std::memcpy(static_cast<unsigned char*>(ptr) + y * src.PlacedFootprint.Footprint.RowPitch,
                    bytes + y * pitch, pitch);
    staging->Unmap(0, nullptr);
    src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    src.pResource = staging.Get();
    dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    dst.pResource = image.Get();
    list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
    transition(list, image.Get(), D3D12_RESOURCE_STATE_COPY_DEST, sampled);
    inFlight.push_back(std::move(staging));
    return image;
}
} // namespace

Smaa::Smaa(ID3D12Device* device) {
    auto heap = [&](auto& dest, auto& handles, D3D12_DESCRIPTOR_HEAP_TYPE type) {
        D3D12_DESCRIPTOR_HEAP_DESC desc{};
        desc.Type = type;
        desc.NumDescriptors = static_cast<UINT>(handles.size());
        if (type == D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV)
            desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        check(device->CreateDescriptorHeap(&desc, IID_PPV_ARGS(&dest)), "Create SMAA descriptor heap");
        auto handle = dest->GetCPUDescriptorHandleForHeapStart();
        for (auto& entry : handles) {
            entry = handle;
            handle.ptr += device->GetDescriptorHandleIncrementSize(type);
        }
    };
    heap(views, srv, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    tables[0] = views->GetGPUDescriptorHandleForHeapStart();
    tables[1] = {tables[0].ptr + viewCount * device->GetDescriptorHandleIncrementSize(
                                                 D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV)};
    heap(targets, rtv, D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    D3D12_DESCRIPTOR_RANGE range{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, viewCount, 0, 0, 0};
    D3D12_ROOT_PARAMETER params[2]{};
    params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[0].DescriptorTable = {1, &range};
    params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    params[1].Constants = {0, 0, 4};
    params[0].ShaderVisibility = params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_STATIC_SAMPLER_DESC samplers[2]{};
    for (UINT i = 0; i < 2; ++i) {
        auto& s = samplers[i];
        s.ShaderRegister = i;
        s.Filter = i == 0 ? D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT : D3D12_FILTER_MIN_MAG_MIP_POINT;
        s.AddressU = s.AddressV = s.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        s.MaxAnisotropy = 1;
        s.ComparisonFunc = D3D12_COMPARISON_FUNC_ALWAYS;
        s.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    }
    D3D12_ROOT_SIGNATURE_DESC layout{2, params, 2, samplers, D3D12_ROOT_SIGNATURE_FLAG_NONE};
    Ptr<ID3DBlob> blob, errors;
    check(D3D12SerializeRootSignature(&layout, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &errors),
          "Serialize SMAA root signature");
    check(
        device->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&root)),
        "Create SMAA root signature");
    D3D12_GRAPHICS_PIPELINE_STATE_DESC state{};
    state.pRootSignature = root.Get();
    state.VS = {g_movie_vs, sizeof g_movie_vs};
    state.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    state.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    state.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    state.RasterizerState.DepthClipEnable = TRUE;
    state.SampleMask = UINT_MAX;
    state.SampleDesc.Count = state.NumRenderTargets = 1;
    state.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    auto pipeline = [&](Pass pass, DXGI_FORMAT format, const auto& ps) {
        state.RTVFormats[0] = format;
        state.PS = {ps, sizeof ps};
        check(device->CreateGraphicsPipelineState(&state, IID_PPV_ARGS(&pipelines[pass])),
              "Create SMAA pipeline");
    };
    pipeline(detect, rg, g_smaa_detect);
    pipeline(calculate, rgba, g_smaa_calculate);
    pipeline(blend, srgb, g_smaa_blend);
}

void Smaa::resize(ID3D12Device* device, UINT w, UINT h) {
    width = w;
    height = h;
    for (auto pass : {detect, calculate, blend}) {
        const auto format = pass == detect ? rg : pass == calculate ? rgba : DXGI_FORMAT_R8G8B8A8_TYPELESS;
        D3D12_CLEAR_VALUE zero{};
        zero.Format = format;
        auto& image = surfaces[pass];
        image = createResource(device, tex(w, h, format, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET),
                               D3D12_HEAP_TYPE_DEFAULT, pass == blend ? copy : sampled,
                               pass == blend ? nullptr : &zero);
        D3D12_RENDER_TARGET_VIEW_DESC view{};
        view.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
        view.Format = pass == blend ? srgb : format;
        device->CreateRenderTargetView(image.Get(), &view, rtv[pass]);
        if (pass != blend)
            for (UINT slot = 0; slot < 2; ++slot)
                device->CreateShaderResourceView(image.Get(), nullptr,
                                                 srv[slot * viewCount + (pass == detect ? edges : weights)]);
    }
}

void Smaa::filter(ID3D12Device* device, ID3D12GraphicsCommandList* list, ID3D12Resource* input,
                  std::vector<Resource>& inFlight, UINT slot) {
    if (!areaTex) {
        areaTex =
            lookup(device, list, inFlight, rg, AREATEX_WIDTH, AREATEX_HEIGHT, AREATEX_PITCH, areaTexBytes);
        searchTex = lookup(device, list, inFlight, DXGI_FORMAT_R8_UNORM, SEARCHTEX_WIDTH, SEARCHTEX_HEIGHT,
                           SEARCHTEX_PITCH, searchTexBytes);
        for (UINT i = 0; i < 2; ++i) {
            device->CreateShaderResourceView(areaTex.Get(), nullptr, srv[i * viewCount + area]);
            device->CreateShaderResourceView(searchTex.Get(), nullptr, srv[i * viewCount + search]);
        }
    }
    // A change of clear color can replace the scene attachment between frames.
    // Detect edges in display space, then interpolate decoded RGB in the final pass.
    D3D12_SHADER_RESOURCE_VIEW_DESC view{};
    view.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    view.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    view.Texture2D.MipLevels = 1;
    view.Format = rgba;
    device->CreateShaderResourceView(input, &view, srv[slot * viewCount + scene]);
    view.Format = srgb;
    device->CreateShaderResourceView(input, &view, srv[slot * viewCount + sceneSrgb]);

    const float metrics[] = {1.f / width, 1.f / height, float(width), float(height)};
    const D3D12_VIEWPORT viewport{0, 0, float(width), float(height), 0, 1};
    const D3D12_RECT rect{0, 0, LONG(width), LONG(height)};
    ID3D12DescriptorHeap* heaps[] = {views.Get()};
    list->SetDescriptorHeaps(1, heaps);
    list->SetGraphicsRootSignature(root.Get());
    list->SetGraphicsRootDescriptorTable(0, tables[slot]);
    list->SetGraphicsRoot32BitConstants(1, 4, metrics, 0);
    list->RSSetViewports(1, &viewport);
    list->RSSetScissorRects(1, &rect);
    list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    for (auto pass : {detect, calculate, blend}) {
        auto* image = surfaces[pass].Get();
        const auto state = pass == blend ? copy : sampled;
        transition(list, image, state, render);
        list->OMSetRenderTargets(1, &rtv[pass], FALSE, nullptr);
        if (pass != blend) {
            constexpr float zero[4]{};
            list->ClearRenderTargetView(rtv[pass], zero, 0, nullptr);
        }
        list->SetPipelineState(pipelines[pass].Get());
        list->DrawInstanced(3, 1, 0, 0);
        transition(list, image, render, state);
    }
}
} // namespace gpu
