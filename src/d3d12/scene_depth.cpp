#include "d3d12/scene_depth.hpp"
#include "d3d12/reflections.hpp"
#include "d3d12/temporal.hpp"
#include "depth_motion.h"
#include "depth_nearest.h"
#include "depth_resolve.h"
#include "depth_view.h"
#include "movie_vs.h"
#include <numbers>

namespace gpu {
namespace {
constexpr auto colorFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
constexpr auto depthFormat = DXGI_FORMAT_R32_FLOAT;
constexpr auto motionFormat = DXGI_FORMAT_R16G16_FLOAT;
constexpr float emptyDepth[4]{};
} // namespace

// Only the optional inspector needs text. Rasterize its small fixed-size
// panel in system memory, without reading any pixels back from the GPU.
struct SceneDepth::Panel {
    HDC dc = CreateCompatibleDC(nullptr);
    HFONT font = nullptr;
    HBITMAP bitmap = nullptr;
    void* bits = nullptr;
    UINT width{}, height{}, pad{}, line{}, pitch{};
    Resource upload;

    ~Panel() {
        if (dc)
            DeleteDC(dc);
        if (bitmap)
            DeleteObject(bitmap);
        if (font)
            DeleteObject(font);
    }
    void create(ID3D12Device* device, UINT w, UINT h) {
        pad = std::clamp(std::min(w / 80, h / 45), 12u, 32u);
        font = CreateFontW(-int(pad), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                           OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY,
                           FIXED_PITCH | FF_MODERN, L"Consolas");
        TEXTMETRICW metrics{};
        if (!dc || !font || !SelectObject(dc, font) || !GetTextMetricsW(dc, &metrics))
            throw std::runtime_error("Camera inspector font unavailable");
        line = metrics.tmHeight + 1;
        width = std::min(w - 2 * pad, 40 * UINT(metrics.tmAveCharWidth) + 2 * pad);
        height = std::min(h - 2 * pad, 15 * line + 2 * pad);
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = LONG(width);
        info.bmiHeader.biHeight = -LONG(height);
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (!bitmap || !SelectObject(dc, bitmap))
            throw std::runtime_error("Camera inspector bitmap unavailable");
        SetBkMode(dc, TRANSPARENT);
        pitch = (width * 4 + 255u) & ~255u;
        upload = createResource(device, buffer(UINT64(pitch) * height), D3D12_HEAP_TYPE_UPLOAD,
                                D3D12_RESOURCE_STATE_GENERIC_READ);
    }
    void draw(ID3D12GraphicsCommandList* list, ID3D12Resource* dst, const SceneFrame& frame) {
        constexpr COLORREF teal = RGB(73, 222, 217), white = RGB(235, 242, 251), muted = RGB(157, 180, 208),
                           amber = RGB(255, 168, 88);
        RECT bounds{0, 0, LONG(width), LONG(height)};
        SetDCBrushColor(dc, RGB(12, 19, 32));
        FillRect(dc, &bounds, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
        bounds.right = LONG(std::max(2u, pad / 5));
        SetDCBrushColor(dc, teal);
        FillRect(dc, &bounds, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
        auto text = [&](int row, COLORREF tint, const char* format, auto... values) {
            char label[128];
            const int len = std::snprintf(label, sizeof label, format, values...);
            SetTextColor(dc, tint);
            if (len > 0 && len < int(sizeof label))
                TextOutA(dc, pad, pad + row * line, label, len);
        };
        const auto& c = frame.current;
        text(0, teal, "SCENE DEPTH    /    %ux%u    [F6]", frame.width, frame.height);
        text(1, muted, "Frame %-6llu    Base view %u/%u", frame.number, c.viewDraws, c.sceneDraws);
        if (c.available()) {
            const auto eye = c.eye();
            text(2, white, "Eye    %9.1f %9.1f %9.1f", eye[0], eye[1], eye[2]);
            text(3, white, "FOV Y  %6.2f deg     History  %s", c.verticalFov() * 180 / std::numbers::pi,
                 frame.previous.available() ? "ready" : "reset");
            text(4, teal, "VIEW    /    WORLD TO CAMERA");
            text(9, teal, "PROJECTION    /    REVERSE Z");
            const auto p = c.unifiedProjection();
            for (int i = 0; i < 4; ++i) {
                text(5 + i, white, "%8.4f %8.4f %8.4f %11.2f", c.view[i], c.view[4 + i], c.view[8 + i],
                     c.view[12 + i]);
                text(10 + i, white, "%8.4f %8.4f %8.4f %11.4f", p[i], p[4 + i], p[8 + i], p[12 + i]);
            }
        } else {
            text(3, amber, "No verified camera for this frame");
        }
        text(14, muted, "32            LOG SCALE           131072");
        GdiFlush();
        void* mapped = nullptr;
        const D3D12_RANGE none{};
        check(upload->Map(0, &none, &mapped), "Map camera inspector");
        auto src = static_cast<const uint32_t*>(bits);
        for (UINT y = 0; y < height; ++y) {
            auto row = reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(mapped) + pitch * y);
            for (UINT x = 0; x < width; ++x) {
                const auto bgr = *src++;
                row[x] = 0xff000000u | ((bgr & 255u) << 16) | (bgr & 0xff00u) | ((bgr >> 16) & 255u);
            }
        }
        upload->Unmap(0, nullptr);
        D3D12_TEXTURE_COPY_LOCATION source{}, destination{};
        source.pResource = upload.Get();
        source.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        source.PlacedFootprint.Footprint = {colorFormat, width, height, 1, pitch};
        destination.pResource = dst;
        destination.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        list->CopyTextureRegion(&destination, pad, pad, 0, &source, nullptr);
    }
};

SceneDepth::~SceneDepth() = default;

SceneDepth::SceneDepth(ID3D12Device* device) {
    D3D12_DESCRIPTOR_HEAP_DESC heap{};
    heap.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    heap.NumDescriptors = 6;
    check(device->CreateDescriptorHeap(&heap, IID_PPV_ARGS(&targets)), "Scene depth targets");
    sceneRtv = targets->GetCPUDescriptorHandleForHeapStart();
    const UINT stride = device->GetDescriptorHandleIncrementSize(heap.Type);
    motionRtv = {sceneRtv.ptr + stride};
    resolvedRtv = {motionRtv.ptr + stride};
    previewRtv = {resolvedRtv.ptr + 2 * stride};
    reactiveRtv = {previewRtv.ptr + stride};
    heap.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    heap.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    heap.NumDescriptors = 6;
    check(device->CreateDescriptorHeap(&heap, IID_PPV_ARGS(&sources)), "Scene depth views");
    sceneSrv = sources->GetGPUDescriptorHandleForHeapStart();
    const auto srvStride = device->GetDescriptorHandleIncrementSize(heap.Type);
    resolvedSrv = {sceneSrv.ptr + 2 * srvStride};
    waterSrv = {sceneSrv.ptr + 4 * srvStride};
    nullSrv = {sceneSrv.ptr + 5 * srvStride};

    D3D12_DESCRIPTOR_RANGE range{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 2, 0, 0, 0};
    D3D12_DESCRIPTOR_RANGE material{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 2, 0, 0};
    D3D12_ROOT_PARAMETER params[3]{};
    params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[0].DescriptorTable = {1, &range};
    params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    params[1].Constants = {0, 0, 40};
    params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[2].DescriptorTable = {1, &material};
    for (auto& param : params)
        param.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_ROOT_SIGNATURE_DESC desc{3, params, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_NONE};
    Ptr<ID3DBlob> blob, errors;
    check(D3D12SerializeRootSignature(&desc, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &errors),
          "Serialize scene depth signature");
    check(
        device->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&root)),
        "Scene depth signature");
    D3D12_GRAPHICS_PIPELINE_STATE_DESC state{};
    state.pRootSignature = root.Get();
    state.VS = {g_movie_vs, sizeof g_movie_vs};
    state.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    state.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    state.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    state.RasterizerState.DepthClipEnable = TRUE;
    state.SampleMask = UINT_MAX;
    state.SampleDesc.Count = 1;
    state.NumRenderTargets = 2;
    state.RTVFormats[1] = motionFormat;
    state.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    state.RTVFormats[0] = depthFormat;
    state.PS = {g_depth_resolve, sizeof g_depth_resolve};
    check(device->CreateGraphicsPipelineState(&state, IID_PPV_ARGS(&resolve)), "Scene depth resolve");
    state.PS = {g_depth_motion, sizeof g_depth_motion};
    check(device->CreateGraphicsPipelineState(&state, IID_PPV_ARGS(&motion)), "Scene motion resolve");
    state.NumRenderTargets = 1;
    state.RTVFormats[1] = DXGI_FORMAT_UNKNOWN;
    state.PS = {g_depth_nearest, sizeof g_depth_nearest};
    check(device->CreateGraphicsPipelineState(&state, IID_PPV_ARGS(&nearest)), "MSAA scene depth only");
    state.RTVFormats[0] = colorFormat;
    state.PS = {g_depth_view, sizeof g_depth_view};
    check(device->CreateGraphicsPipelineState(&state, IID_PPV_ARGS(&visualize)), "Scene depth view");
}

void SceneDepth::resize(ID3D12Device* device, UINT w, UINT h, UINT samples, UINT dw, UINT dh, bool upscale) {
    width = w;
    height = h;
    displayWidth = dw;
    displayHeight = dh;
    sampleCount = samples;
    preview.Reset();
    panel.reset();
    ready = initialized = depthOnly = false;
    auto rtv = sceneRtv;
    auto srv = sources->GetCPUDescriptorHandleForHeapStart();
    auto create = [&](Resource& dst, DXGI_FORMAT format, bool raw, const wchar_t* name) {
        auto desc = tex(w, h, format, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
        desc.SampleDesc.Count = raw ? samples : 1;
        D3D12_CLEAR_VALUE black{};
        black.Format = format;
        dst = createResource(device, desc, D3D12_HEAP_TYPE_DEFAULT,
                             raw ? D3D12_RESOURCE_STATE_RENDER_TARGET : sampled, raw ? &black : nullptr);
        dst->SetName(name);
        device->CreateRenderTargetView(dst.Get(), nullptr, rtv);
        device->CreateShaderResourceView(dst.Get(), nullptr, srv);
        rtv.ptr += device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        srv.ptr += device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    };
    create(scene, depthFormat, true, L"GMV Scene reverse Z");
    create(measured, motionFormat, true, L"GMV Mesh motion");
    create(resolved, depthFormat, false, L"GMV Resolved scene reverse Z");
    create(velocity, motionFormat, false, L"GMV Final motion in render pixels");
    reactive.Reset();
    if (upscale) {
        D3D12_CLEAR_VALUE black{};
        black.Format = DXGI_FORMAT_R8_UNORM;
        const auto mask = tex(w, h, black.Format, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
        reactive =
            createResource(device, mask, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_RENDER_TARGET, &black);
        reactive->SetName(L"GMV Transparency reactive mask");
        device->CreateRenderTargetView(reactive.Get(), nullptr, reactiveRtv);
    }
}

void SceneDepth::setReflectionMask(ID3D12Device* device, ID3D12Resource* mask) {
    // On frames without reflections the material stays in render-target
    // state. Bind a null SRV even when the feature is enabled in settings.
    auto srv = sources->GetCPUDescriptorHandleForHeapStart();
    const auto stride = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    D3D12_SHADER_RESOURCE_VIEW_DESC desc{};
    desc.Format = Reflections::format;
    desc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    desc.Texture2D.MipLevels = 1;
    desc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srv.ptr += 4 * stride;
    device->CreateShaderResourceView(mask, &desc, srv);
    srv.ptr += stride;
    device->CreateShaderResourceView(nullptr, &desc, srv);
}

D3D12_CPU_DESCRIPTOR_HANDLE SceneDepth::begin(ID3D12GraphicsCommandList* list, bool onlyDepth) {
    if (ready) {
        transition(list, scene.Get(), sampled, D3D12_RESOURCE_STATE_RENDER_TARGET);
        if (!depthOnly)
            transition(list, measured.Get(), sampled, D3D12_RESOURCE_STATE_RENDER_TARGET);
        if (reactive)
            transition(list, reactive.Get(), sampled, D3D12_RESOURCE_STATE_RENDER_TARGET);
        ready = false;
    }
    const bool resumeMotion = depthOnly && !onlyDepth;
    depthOnly = onlyDepth;
    if (!initialized)
        clear(list);
    else if (resumeMotion)
        list->ClearRenderTargetView(motionRtv, emptyDepth, 0, nullptr);
    return sceneRtv;
}

void SceneDepth::clear(ID3D12GraphicsCommandList* list) {
    list->ClearRenderTargetView(sceneRtv, emptyDepth, 0, nullptr);
    if (!depthOnly)
        list->ClearRenderTargetView(motionRtv, emptyDepth, 0, nullptr);
    if (reactive)
        list->ClearRenderTargetView(reactiveRtv, emptyDepth, 0, nullptr);
    initialized = true;
}

void SceneDepth::fullscreen(ID3D12GraphicsCommandList* list, ID3D12PipelineState* state,
                            const SceneFrame& frame, DepthView mode, const WaterView* water) {
    const bool view = mode != DepthView::off;
    const bool inspector = mode == DepthView::camera;
    const auto src = view ? resolvedSrv : sceneSrv;
    list->OMSetRenderTargets(view || depthOnly ? 1 : 2, view ? &previewRtv : &resolvedRtv, TRUE, nullptr);
    const UINT w = view ? displayWidth : width, h = view ? displayHeight : height;
    const D3D12_VIEWPORT vp{0, 0, float(w), float(h), 0, 1};
    const D3D12_RECT rect{0, 0, LONG(w), LONG(h)};
    list->RSSetViewports(1, &vp);
    list->RSSetScissorRects(1, &rect);
    ID3D12DescriptorHeap* heaps[]{sources.Get()};
    list->SetDescriptorHeaps(1, heaps);
    list->SetGraphicsRootSignature(root.Get());
    list->SetGraphicsRootDescriptorTable(0, src);
    list->SetGraphicsRootDescriptorTable(2, water ? waterSrv : nullSrv);
    const struct {
        Reprojection rows;
        float w, h, jx, jy, dw, dh;
        UINT history, mode, pad, panelWidth, panelHeight, reprojectWater;
        WaterView view;
    } constants{reproject(frame.current, frame.previous),
                float(width),
                float(height),
                frame.jitterX,
                frame.jitterY,
                float(displayWidth),
                float(displayHeight),
                frame.previous.available(),
                UINT(mode),
                inspector ? panel->pad : 0,
                inspector ? panel->width : 0,
                inspector ? panel->height : 0,
                water != nullptr,
                water ? *water : WaterView{}};
    static_assert(sizeof(constants) == 40 * sizeof(UINT));
    list->SetGraphicsRoot32BitConstants(1, 40, &constants, 0);
    list->SetPipelineState(state);
    list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    list->DrawInstanced(3, 1, 0, 0);
}

void SceneDepth::finish(ID3D12GraphicsCommandList* list, const SceneFrame& frame, const WaterView* water) {
    transition(list, scene.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, sampled);
    if (depthOnly) {
        if (sampleCount > 1) {
            transition(list, resolved.Get(), sampled, D3D12_RESOURCE_STATE_RENDER_TARGET);
            fullscreen(list, nearest.Get(), frame, DepthView::off);
            transition(list, resolved.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, sampled);
        }
        ready = true;
        return;
    }
    transition(list, measured.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, sampled);
    if (reactive)
        transition(list, reactive.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, sampled);
    transition(list, resolved.Get(), sampled, D3D12_RESOURCE_STATE_RENDER_TARGET);
    transition(list, velocity.Get(), sampled, D3D12_RESOURCE_STATE_RENDER_TARGET);
    fullscreen(list, sampleCount > 1 ? resolve.Get() : motion.Get(), frame, DepthView::off, water);
    transition(list, resolved.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, sampled);
    transition(list, velocity.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, sampled);
    ready = true;
}

ID3D12Resource* SceneDepth::visualizeDepth(ID3D12Device* device, ID3D12GraphicsCommandList* list,
                                           DepthView mode, const SceneFrame& frame) {
    if (!ready || depthOnly || mode == DepthView::off)
        throw std::runtime_error("No scene depth visualization");
    if (!preview) {
        auto desc = tex(displayWidth, displayHeight, colorFormat, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
        preview = createResource(device, desc, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COPY_SOURCE);
        device->CreateRenderTargetView(preview.Get(), nullptr, previewRtv);
    }
    const bool inspector = mode == DepthView::camera;
    if (inspector && !panel) {
        panel = std::make_unique<Panel>();
        panel->create(device, displayWidth, displayHeight);
    }
    transition(list, preview.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
    fullscreen(list, visualize.Get(), frame, mode);
    if (inspector) {
        transition(list, preview.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_DEST);
        panel->draw(list, preview.Get(), frame);
        transition(list, preview.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COPY_SOURCE);
    } else {
        transition(list, preview.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
    }
    return preview.Get();
}

void SceneDepth::copyDepth(ID3D12GraphicsCommandList* list, D3D12_TEXTURE_COPY_LOCATION dst, bool vectors) {
    if (!ready || (depthOnly && vectors))
        throw std::runtime_error("No scene depth");
    // Same four-byte footprint and row pitch as the RGBA8 readback.
    auto* target = vectors ? motionTexture() : (depthOnly ? effectDepth() : texture());
    dst.PlacedFootprint.Footprint.Format = vectors ? motionFormat : depthFormat;
    dst.PlacedFootprint.Footprint.Width = width;
    dst.PlacedFootprint.Footprint.Height = height;
    D3D12_TEXTURE_COPY_LOCATION src{};
    src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    src.pResource = target;
    transition(list, target, sampled, D3D12_RESOURCE_STATE_COPY_SOURCE);
    list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
    transition(list, target, D3D12_RESOURCE_STATE_COPY_SOURCE, sampled);
}
} // namespace gpu
