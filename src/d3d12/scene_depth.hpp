#pragma once
#include "d3d12/renderer.hpp"
#include "d3d12/resources.hpp"

namespace gpu {
struct WaterView;
// A second color attachment keeps scene depth independent of the game's
// D24S8 test, depth range changes, late clears and the overlay pass.
class SceneDepth {
    template <class T> using Ptr = Microsoft::WRL::ComPtr<T>;
    static constexpr auto sampled =
        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    Ptr<ID3D12DescriptorHeap> targets, sources;
    D3D12_CPU_DESCRIPTOR_HANDLE sceneRtv{}, motionRtv{}, resolvedRtv{}, previewRtv{}, reactiveRtv{};
    D3D12_GPU_DESCRIPTOR_HANDLE sceneSrv{}, resolvedSrv{}, waterSrv{}, nullSrv{};
    Ptr<ID3D12RootSignature> root;
    Ptr<ID3D12PipelineState> resolve, nearest, motion, visualize;
    Resource scene, measured, resolved, velocity, preview, reactive;
    UINT displayWidth{}, displayHeight{}, sampleCount{};
    UINT width{}, height{};
    bool ready = false, initialized = false, depthOnly = false;
    struct Panel;
    std::unique_ptr<Panel> panel;
    void fullscreen(ID3D12GraphicsCommandList* list, ID3D12PipelineState* state, const SceneFrame& frame,
                    DepthView mode, const WaterView* water = nullptr);

  public:
    explicit SceneDepth(ID3D12Device* device);
    ~SceneDepth();
    void resize(ID3D12Device* device, UINT w, UINT h, UINT samples, UINT dw, UINT dh, bool upscale);
    void setReflectionMask(ID3D12Device* device, ID3D12Resource* mask);
    D3D12_CPU_DESCRIPTOR_HANDLE reactiveTarget() const { return reactiveRtv; }
    ID3D12Resource* reactiveTexture() const { return reactive.Get(); }
    D3D12_CPU_DESCRIPTOR_HANDLE motionTarget() const { return motionRtv; }
    D3D12_CPU_DESCRIPTOR_HANDLE begin(ID3D12GraphicsCommandList* list, bool onlyDepth);
    void clear(ID3D12GraphicsCommandList* list);
    void finish(ID3D12GraphicsCommandList* list, const SceneFrame& frame, const WaterView* water);
    // Single-sample reverse-Z in shader-readable state after finish().
    ID3D12Resource* texture() const { return resolved.Get(); }
    // For single-sample scenes the raw R32 depth is already the final depth.
    ID3D12Resource* effectDepth() const { return sampleCount == 1 ? scene.Get() : resolved.Get(); }
    ID3D12Resource* motionTexture() const { return velocity.Get(); }
    ID3D12Resource* visualizeDepth(ID3D12Device* device, ID3D12GraphicsCommandList* list, DepthView mode,
                                   const SceneFrame& frame);
    void copyDepth(ID3D12GraphicsCommandList* list, D3D12_TEXTURE_COPY_LOCATION dst, bool vectors);
};
} // namespace gpu
