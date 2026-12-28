#pragma once
#include "d3d12/renderer.hpp"
#include "d3d12/resources.hpp"
#include <array>

namespace gpu {
// A separate scene result prevents UI-only presents from accumulating the effects.
class PostProcess {
    template <class T> using Ptr = Microsoft::WRL::ComPtr<T>;
    struct Surface {
        Resource texture;
        D3D12_CPU_DESCRIPTOR_HANDLE rtv{};
        D3D12_GPU_DESCRIPTOR_HANDLE srv{};
        UINT w{}, h{};
    };
    static constexpr unsigned levels = 5;
    Surface rawAO, filteredAO, shaded, lit, glow[levels], output;
    Resource shadowMap;
    Ptr<ID3D12DescriptorHeap> shadowDepth;
    Ptr<ID3D12PipelineState> caster, lighting;
    D3D12_GPU_DESCRIPTOR_HANDLE shadowView{};
    Ptr<ID3D12DescriptorHeap> views, targets;
    Ptr<ID3D12RootSignature> root;
    Ptr<ID3D12PipelineState> occlusion, denoise, shade, highlights, reduce, expand, combine;
    D3D12_CPU_DESCRIPTOR_HANDLE sceneViews[2]{};
    D3D12_GPU_DESCRIPTOR_HANDLE inputs[2]{}, depthView{};

    uint64_t shadowFrame{};
    std::array<float, 4> shadowLight{};
    std::array<double, 2> shadowPhase{};
    struct Constants;
    Constants sceneConstants(const SceneFrame& frame);

  public:
    struct ShadowDraw {
        D3D12_VERTEX_BUFFER_VIEW vertices;
        D3D12_INDEX_BUFFER_VIEW indices;
        D3D_PRIMITIVE_TOPOLOGY topology;
        UINT count;
        float opacity = 1;
    };
    PostProcess(ID3D12Device* device, UINT w, UINT h, ID3D12Resource* depth,
                const wire::Enhancements& options);
    ID3D12Resource* render(ID3D12Device* device, ID3D12GraphicsCommandList* list, ID3D12Resource* scene,
                           const SceneFrame& frame, std::span<const ShadowDraw> casters, UINT slot);
};
} // namespace gpu
