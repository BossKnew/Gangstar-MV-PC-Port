#include "d3d12/post_process.hpp"
#include "movie_vs.h"
#include "castShadow.h"
#include "fadeShadow.h"
#include "illuminate.h"
#include "post_occlusion.h"
#include "post_denoise.h"
#include "post_shade.h"
#include "post_highlights.h"
#include "post_reduce.h"
#include "post_expand.h"
#include "post_combine.h"

namespace gpu {
namespace {
constexpr auto sampled = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
constexpr auto rendering = D3D12_RESOURCE_STATE_RENDER_TARGET;
constexpr auto rgba = DXGI_FORMAT_R8G8B8A8_UNORM;
constexpr auto aoFormat = DXGI_FORMAT_R16G16_FLOAT;
constexpr auto glowFormat = DXGI_FORMAT_R11G11B10_FLOAT;
constexpr UINT resolution = 2048;
} // namespace

struct PostProcess::Constants {
    float width, height, jitterX, jitterY;
    float focalX, focalY, targetW, targetH;
    using Axis = std::array<float, 4>;
    Axis x{}, y{}, z{}, up{}, fog{}, shadow{};
};

PostProcess::Constants PostProcess::sceneConstants(const SceneFrame& frame) {
    static_assert(sizeof(Constants) == 32 * sizeof(float));
    const auto& camera = frame.current;
    Constants result{float(frame.width),   float(frame.height),  frame.jitterX,      frame.jitterY,
                     camera.projection[0], camera.projection[5], float(frame.width), float(frame.height)};
    if (!frame.shadows && !frame.fog)
        return result;
    const auto& v = camera.view;
    const auto eye = camera.eye();
    result.up = {v[8], v[9], v[10], eye[2] * .01f};

    // Approximate a continuous key light from the game's own clock. Keep
    // grazing sun/moon angles high enough to avoid very long silhouettes.
    const float angle = (camera.timeMs / 86400000.f - .25f) * 6.283185307f;
    const float sx = std::cos(angle), sy = std::sin(angle);
    const float day = std::clamp(.5f + sy * 2.8f, 0.f, 1.f);
    const float dusk = std::clamp(1.55f - std::abs(sy) * 3.f, 0.f, 1.f) * day;
    if (frame.fog) {
        result.fog = {.19f + .55f * day + .19f * dusk, .26f + .57f * day + .025f * dusk,
                      .36f + .55f * day - .08f * dusk, .00285f + .0004f * dusk};
    }
    if (!frame.shadows)
        return result;

    // The sky rig advances in steps of about ten game seconds. Smooth only
    // small changes of the same light, never caster geometry or shadow pixels.
    const auto& previous = frame.previous;
    const auto elapsed = (camera.timeMs + 86400000u - previous.timeMs) % 86400000u;
    auto light = frame.sky ? camera.celestial : Constants::Axis{};
    const float alignment = light[0] * shadowLight[0] + light[1] * shadowLight[1] + light[2] * shadowLight[2];
    const bool continuous = previous.available() && shadowFrame + 1 == frame.number && elapsed < 120000 &&
                            light[3] == shadowLight[3] && (!frame.sky || alignment > .999f);
    if (continuous && frame.sky) {
        const float blend = 1.f - std::exp(-frame.deltaMs / 85.f);
        for (unsigned i = 0; i < 3; ++i)
            light[i] = std::lerp(shadowLight[i], light[i], blend);
    }
    shadowFrame = frame.number;
    shadowLight = light;

    // Follow the visible sky rig's azimuth. At the horizon keep a
    // minimum elevation so silhouettes stay within the local map.
    float azimuthX = sx, azimuthY = -sy;
    float elevation = .51f + .75f * std::abs(sy);
    if (frame.sky) {
        const auto length = std::hypot(light[0], light[1]);
        if (length > .0001f) {
            azimuthX = light[0] / length;
            azimuthY = light[1] / length;
        }
        elevation = std::max(.43f, std::atan2(light[2], length));
    }
    const float horizontal = std::cos(elevation), vertical = std::sin(elevation);

    // Transport the sub-texel position of a point near the player. Rotating
    // the grid about world zero instead would sweep it across a stationary
    // player hundreds of metres away. Camera motion still cancels in world space.
    constexpr double pivot = 4.5; // metres ahead of the third-person camera
    const auto oldEye = previous.eye();
    std::array<double, 3> travel{};
    for (unsigned i = 0; i < 3; ++i) {
        const unsigned forward = 4 * i + 2;
        travel[i] = .01 * eye[i] + pivot * v[forward];
        if (continuous)
            travel[i] -= .01 * oldEye[i] + pivot * previous.view[forward];
    }
    constexpr float radius = 36.f, reach = 80.f, texel = 2 * radius / resolution;
    constexpr float depthPerMetre = .5f / reach;
    auto viewAxis = [&](float x, float y, float z) {
        Constants::Axis a{};
        for (unsigned i = 0; i < 3; ++i)
            a[i] = x * v[i] + y * v[i + 4] + z * v[i + 8];
        return a;
    };
    auto gridAxis = [&](float x, float y, float z, double& phase) {
        auto a = viewAxis(x, y, z);
        const double delta = x * travel[0] + y * travel[1] + z * travel[2];
        phase = std::remainder((continuous ? phase : 0.) + delta, texel);
        // Keep the original 18 m look-ahead, moving the map by whole texels.
        const float origin = float(phase - pivot * a[2]);
        a[3] = origin - texel * std::round((origin + 18.f * a[2]) / texel);
        for (auto& coordinate : a)
            coordinate /= radius;
        return a;
    };
    result.x = gridAxis(-azimuthY, azimuthX, 0, shadowPhase[0]);
    result.y = gridAxis(-vertical * azimuthX, -vertical * azimuthY, horizontal, shadowPhase[1]);
    result.z = viewAxis(horizontal * azimuthX, horizontal * azimuthY, vertical);
    for (unsigned i = 0; i < 3; ++i)
        result.z[i] *= -depthPerMetre;
    result.z[3] = .5f;
    // Undo the light X/Y axes' 1/radius scale and convert one texel to light depth.
    result.shadow = {.30f + .18f * day, 1.f / resolution, depthPerMetre, radius * texel * depthPerMetre};
    return result;
}

namespace {
void makeView(ID3D12Device* device, ID3D12Resource* texture, DXGI_FORMAT format,
              D3D12_CPU_DESCRIPTOR_HANDLE handle) {
    D3D12_SHADER_RESOURCE_VIEW_DESC view{};
    view.Format = format;
    view.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    view.Texture2D.MipLevels = 1;
    view.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    device->CreateShaderResourceView(texture, &view, handle);
}
} // namespace

PostProcess::PostProcess(ID3D12Device* device, UINT w, UINT h, ID3D12Resource* depth,
                         const wire::Enhancements& options) {
    D3D12_DESCRIPTOR_HEAP_DESC heap{};
    heap.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    heap.NumDescriptors = levels + 5;
    check(device->CreateDescriptorHeap(&heap, IID_PPV_ARGS(&targets)), "Post-process targets");
    auto rtv = targets->GetCPUDescriptorHandleForHeapStart();
    const auto rtvStride = device->GetDescriptorHandleIncrementSize(heap.Type);
    heap.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    heap.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    heap.NumDescriptors += 4; // two scene inputs, depth and the shadow map
    check(device->CreateDescriptorHeap(&heap, IID_PPV_ARGS(&views)), "Post-process inputs");
    auto cpu = views->GetCPUDescriptorHandleForHeapStart();
    auto gpu = views->GetGPUDescriptorHandleForHeapStart();
    const auto stride = device->GetDescriptorHandleIncrementSize(heap.Type);
    auto next = [&] {
        cpu.ptr += stride;
        gpu.ptr += stride;
    };
    for (UINT i = 0; i < 2; ++i) {
        sceneViews[i] = cpu;
        inputs[i] = gpu;
        next();
    }
    depthView = gpu;
    device->CreateShaderResourceView(depth, nullptr, cpu);
    auto surface = [&](Surface& s, UINT width, UINT height, DXGI_FORMAT format) {
        next();
        const auto storage = format == rgba ? DXGI_FORMAT_R8G8B8A8_TYPELESS : format;
        const auto desc = tex(width, height, storage, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
        s.texture =
            createResource(device, desc, D3D12_HEAP_TYPE_DEFAULT, &s == &output ? rendering : sampled);
        s.w = width;
        s.h = height;
        s.rtv = rtv;
        s.srv = gpu;
        D3D12_RENDER_TARGET_VIEW_DESC view{};
        view.Format = format;
        view.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
        device->CreateRenderTargetView(s.texture.Get(), &view, rtv);
        rtv.ptr += rtvStride;
        makeView(device, s.texture.Get(), format, cpu);
    };

    // Independent views for the pass source, reverse Z and a second color or AO input.
    D3D12_DESCRIPTOR_RANGE ranges[3]{};
    D3D12_ROOT_PARAMETER params[4]{};
    for (UINT i = 0; i < 3; ++i) {
        ranges[i] = {D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, i, 0, 0};
        params[i].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        params[i].DescriptorTable = {1, &ranges[i]};
        params[i].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    }
    params[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    params[3].Constants = {0, 0, sizeof(Constants) / 4};
    params[3].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    D3D12_STATIC_SAMPLER_DESC sampler{};
    sampler.Filter = D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT;
    sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.MaxAnisotropy = 1;
    sampler.ComparisonFunc = D3D12_COMPARISON_FUNC_ALWAYS;
    sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_ROOT_SIGNATURE_DESC signature{4, params, 1, &sampler,
                                        D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
    Ptr<ID3DBlob> blob, errors;
    check(D3D12SerializeRootSignature(&signature, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &errors),
          "Serialize post-process signature");
    check(
        device->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&root)),
        "Post-process signature");
    auto pipeline = [&](Ptr<ID3D12PipelineState>& p, D3D12_SHADER_BYTECODE ps, DXGI_FORMAT format,
                        bool add = false) {
        D3D12_GRAPHICS_PIPELINE_STATE_DESC state{};
        state.pRootSignature = root.Get();
        state.VS = {g_movie_vs, sizeof g_movie_vs};
        state.PS = ps;
        state.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        state.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
        state.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        state.RasterizerState.DepthClipEnable = TRUE;
        state.SampleMask = UINT_MAX;
        state.SampleDesc.Count = 1;
        state.NumRenderTargets = 1;
        state.RTVFormats[0] = format;
        auto& blend = state.BlendState.RenderTarget[0];
        blend.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
        if (add) {
            blend.BlendEnable = TRUE;
            blend.SrcBlend = blend.DestBlend = D3D12_BLEND_ONE;
            blend.SrcBlendAlpha = blend.DestBlendAlpha = D3D12_BLEND_ONE;
            blend.BlendOp = blend.BlendOpAlpha = D3D12_BLEND_OP_ADD;
        }
        check(device->CreateGraphicsPipelineState(&state, IID_PPV_ARGS(&p)), "Post-process pipeline");
    };
    surface(output, w, h, rgba);
    if (options.dynamicShadows) {
        const D3D12_DESCRIPTOR_HEAP_DESC dsv{D3D12_DESCRIPTOR_HEAP_TYPE_DSV, 1};
        check(device->CreateDescriptorHeap(&dsv, IID_PPV_ARGS(&shadowDepth)), "Shadow DSV");
        D3D12_CLEAR_VALUE clear{};
        clear.Format = DXGI_FORMAT_D32_FLOAT;
        clear.DepthStencil.Depth = 1;
        const auto desc =
            tex(resolution, resolution, DXGI_FORMAT_R32_TYPELESS, D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL);
        shadowMap = createResource(device, desc, D3D12_HEAP_TYPE_DEFAULT, sampled, &clear);
        D3D12_DEPTH_STENCIL_VIEW_DESC view{};
        view.Format = clear.Format;
        view.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
        device->CreateDepthStencilView(shadowMap.Get(), &view,
                                       shadowDepth->GetCPUDescriptorHandleForHeapStart());
        next();
        shadowView = gpu;
        makeView(device, shadowMap.Get(), DXGI_FORMAT_R32_FLOAT, cpu);

        constexpr D3D12_INPUT_ELEMENT_DESC position{"POSITION", 0, DXGI_FORMAT_R32G32B32A32_FLOAT,
                                                    0,          0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,
                                                    0};
        D3D12_GRAPHICS_PIPELINE_STATE_DESC state{};
        state.pRootSignature = root.Get();
        state.VS = {g_castShadow, sizeof g_castShadow};
        state.PS = {g_fadeShadow, sizeof g_fadeShadow};
        state.InputLayout = {&position, 1};
        state.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        state.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
        state.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        state.RasterizerState.DepthClipEnable = TRUE;
        state.SampleMask = UINT_MAX;
        state.SampleDesc.Count = 1;
        state.DSVFormat = clear.Format;
        state.DepthStencilState.DepthEnable = TRUE;
        state.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
        state.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS;
        check(device->CreateGraphicsPipelineState(&state, IID_PPV_ARGS(&caster)), "Shadow pipeline");
    }
    if (options.dynamicShadows || options.fog) {
        pipeline(lighting, {g_illuminate, sizeof g_illuminate}, rgba);
        if (options.bloom)
            surface(lit, w, h, rgba);
    }
    if (options.ssao) {
        surface(rawAO, (w + 1) / 2, (h + 1) / 2, aoFormat);
        surface(filteredAO, rawAO.w, rawAO.h, aoFormat);
        if (options.bloom || lighting)
            surface(shaded, w, h, rgba);
        pipeline(occlusion, {g_post_occlusion, sizeof g_post_occlusion}, aoFormat);
        pipeline(denoise, {g_post_denoise, sizeof g_post_denoise}, aoFormat);
        pipeline(shade, {g_post_shade, sizeof g_post_shade}, rgba);
    }
    if (options.bloom) {
        for (auto& level : glow) {
            w = (w + 1) / 2;
            h = (h + 1) / 2;
            surface(level, w, h, glowFormat);
        }
        pipeline(highlights, {g_post_highlights, sizeof g_post_highlights}, glowFormat);
        pipeline(reduce, {g_post_reduce, sizeof g_post_reduce}, glowFormat);
        pipeline(expand, {g_post_expand, sizeof g_post_expand}, glowFormat, true);
        pipeline(combine, {g_post_combine, sizeof g_post_combine}, rgba);
    }
}

ID3D12Resource* PostProcess::render(ID3D12Device* device, ID3D12GraphicsCommandList* list,
                                    ID3D12Resource* scene, const SceneFrame& frame,
                                    std::span<const ShadowDraw> casters, UINT slot) {
    // The incoming resource can change per frame (reflections, MSAA or raw scene).
    transition(list, scene, rendering, sampled);
    makeView(device, scene, rgba, sceneViews[slot]);
    const auto inputView = inputs[slot];
    ID3D12DescriptorHeap* heaps[]{views.Get()};
    list->SetDescriptorHeaps(1, heaps);
    list->SetGraphicsRootSignature(root.Get());
    list->SetGraphicsRootDescriptorTable(1, depthView);
    auto data = sceneConstants(frame);
    if (frame.shadows) {
        const auto dsv = shadowDepth->GetCPUDescriptorHandleForHeapStart();
        transition(list, shadowMap.Get(), sampled, D3D12_RESOURCE_STATE_DEPTH_WRITE);
        list->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 1, 0, 0, nullptr);
        list->OMSetRenderTargets(0, nullptr, FALSE, &dsv);
        const D3D12_VIEWPORT vp{0, 0, float(resolution), float(resolution), 0, 1};
        const D3D12_RECT rect{0, 0, LONG(resolution), LONG(resolution)};
        list->RSSetViewports(1, &vp);
        list->RSSetScissorRects(1, &rect);
        list->SetPipelineState(caster.Get());
        list->SetGraphicsRoot32BitConstants(3, sizeof data / 4, &data, 0);
        for (const auto& draw : casters) {
            // destination.x is unused during the shadow pass and reset for lighting.
            list->SetGraphicsRoot32BitConstants(3, 1, &draw.opacity, 6);
            list->IASetPrimitiveTopology(draw.topology);
            list->IASetVertexBuffers(0, 1, &draw.vertices);
            list->IASetIndexBuffer(&draw.indices);
            list->DrawIndexedInstanced(draw.count, 1, 0, 0, 0);
        }
        list->OMSetRenderTargets(0, nullptr, FALSE, nullptr);
        transition(list, shadowMap.Get(), D3D12_RESOURCE_STATE_DEPTH_WRITE, sampled);
    }
    list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    auto pass = [&](const Ptr<ID3D12PipelineState>& pipeline, const Surface& dst,
                    D3D12_GPU_DESCRIPTOR_HANDLE src, D3D12_GPU_DESCRIPTOR_HANDLE detail = {}) {
        if (&dst != &output)
            transition(list, dst.texture.Get(), sampled, rendering);
        list->SetPipelineState(pipeline.Get());
        list->SetGraphicsRootDescriptorTable(0, src);
        list->SetGraphicsRootDescriptorTable(2, detail.ptr ? detail : src);
        data.targetW = float(dst.w);
        data.targetH = float(dst.h);
        list->SetGraphicsRoot32BitConstants(3, sizeof data / 4, &data, 0);
        list->OMSetRenderTargets(1, &dst.rtv, FALSE, nullptr);
        const D3D12_VIEWPORT vp{0, 0, data.targetW, data.targetH, 0, 1};
        const D3D12_RECT rect{0, 0, LONG(dst.w), LONG(dst.h)};
        list->RSSetViewports(1, &vp);
        list->RSSetScissorRects(1, &rect);
        list->DrawInstanced(3, 1, 0, 0);
        if (&dst != &output)
            transition(list, dst.texture.Get(), rendering, sampled);
    };
    auto color = inputView;
    const bool illuminate = frame.shadows || frame.fog;
    if (frame.ssao) {
        pass(occlusion, rawAO, inputView);
        pass(denoise, filteredAO, rawAO.srv);
        pass(shade, (frame.bloom || illuminate) ? shaded : output, inputView, filteredAO.srv);
        color = shaded.srv;
    }
    if (illuminate) {
        pass(lighting, frame.bloom ? lit : output, color, frame.shadows ? shadowView : depthView);
        color = lit.srv;
    }
    if (frame.bloom) {
        pass(highlights, glow[0], color);
        for (unsigned i = 1; i < levels; ++i)
            pass(reduce, glow[i], glow[i - 1].srv);
        for (unsigned i = levels - 1; i > 0; --i)
            pass(expand, glow[i - 1], glow[i].srv);
        pass(combine, output, glow[0].srv, color);
    }
    transition(list, scene, sampled, rendering);
    return output.texture.Get();
}
} // namespace gpu
