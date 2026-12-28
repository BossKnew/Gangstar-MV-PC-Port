#pragma once
#include "d3d12/renderer.hpp"
#include "d3d12/resources.hpp"

namespace gpu {
// Matches WaterView in water.hlsli. Both passes use the same camera and
// the same visibility rules for gaps in the original sea mesh.
struct WaterView {
    float focalX, focalY, seconds, seaCoverage;
    float axes[3][4];
};
static_assert(sizeof(WaterView) == 16 * sizeof(float));

// The additional target follows the original depth/alpha tests. A separate
// result keeps UI-only swaps and partial redraws from reflecting a reflection.
class Reflections {
    template <class T> using Ptr = Microsoft::WRL::ComPtr<T>;
    Ptr<ID3D12DescriptorHeap> targets, sources;
    Ptr<ID3D12RootSignature> root;
    Ptr<ID3D12PipelineState> pipeline;
    D3D12_CPU_DESCRIPTOR_HANDLE maskView{}, resultView{};
    D3D12_CPU_DESCRIPTOR_HANDLE sceneViews[2]{}, tileViews[2]{};
    D3D12_GPU_DESCRIPTOR_HANDLE tables[2]{};
    Resource mask, result, resolvedMask;
    // The original ocean is culled by sector. Retain its material, never
    // last frame's screen colour. Keep in-flight SRVs alive per allocator.
    Resource candidate, tile, submitted[2];
    wire::ClipVertex first{}, last{};
    float span = 0;
    std::array<float, 4> mapping{};
    float seconds = 0;

  public:
    static constexpr auto format = DXGI_FORMAT_R8G8B8A8_UNORM;
    Reflections(ID3D12Device* device, UINT w, UINT h, UINT samples, ID3D12Resource* depth);
    D3D12_CPU_DESCRIPTOR_HANDLE target() const { return maskView; }
    ID3D12Resource* material() const { return resolvedMask ? resolvedMask.Get() : mask.Get(); }
    void clear(ID3D12GraphicsCommandList* list);
    void observeSea(const wire::UiBatch& batch, ID3D12Resource* texture);
    WaterView prepare(ID3D12GraphicsCommandList* list, const SceneFrame& frame, bool fillSea, bool extended);
    ID3D12Resource* render(ID3D12Device* device, ID3D12GraphicsCommandList* list, ID3D12Resource* scene,
                           const SceneFrame& frame, UINT slot, const WaterView& view, bool upscale);
};
} // namespace gpu
