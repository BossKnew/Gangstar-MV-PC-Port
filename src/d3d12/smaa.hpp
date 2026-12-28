#pragma once
#include "d3d12/resources.hpp"
#include <array>
#include <vector>

namespace gpu {
// SMAA 1x works on the current frame only. Keep the lookup textures across
// resizes and rebuild just the two intermediate targets and final surface.
class Smaa {
    template <typename T> using Ptr = Microsoft::WRL::ComPtr<T>;
    enum Pass : UINT { detect, calculate, blend, passCount };
    enum View : UINT { scene, edges, area, search, sceneSrgb, weights, viewCount };
    Ptr<ID3D12RootSignature> root;
    Ptr<ID3D12DescriptorHeap> views, targets;
    std::array<Ptr<ID3D12PipelineState>, passCount> pipelines;
    std::array<D3D12_CPU_DESCRIPTOR_HANDLE, 2 * viewCount> srv{};
    D3D12_GPU_DESCRIPTOR_HANDLE tables[2]{};
    std::array<D3D12_CPU_DESCRIPTOR_HANDLE, passCount> rtv{};
    std::array<Resource, passCount> surfaces;
    Resource areaTex, searchTex;
    UINT width = 0, height = 0;

  public:
    explicit Smaa(ID3D12Device* device);
    void resize(ID3D12Device* device, UINT w, UINT h);
    ID3D12Resource* surface() const { return surfaces[blend].Get(); }
    // Input is the unmodified scene in PIXEL_SHADER_RESOURCE. Output enters
    // and leaves in COPY_SOURCE, ready to receive the separate UI draws.
    void filter(ID3D12Device* device, ID3D12GraphicsCommandList* list, ID3D12Resource* input,
                std::vector<Resource>& inFlight, UINT slot);
};
} // namespace gpu
