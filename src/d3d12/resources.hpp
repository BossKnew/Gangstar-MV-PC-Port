#pragma once
#include <windows.h>
#include <wrl/client.h>
#include <d3d12.h>
#include <cstdio>
#include <stdexcept>

namespace gpu {
using Resource = Microsoft::WRL::ComPtr<ID3D12Resource>;
inline void check(HRESULT r, const char* call) {
    if (FAILED(r)) {
        char message[180]{};
        std::snprintf(message, sizeof message, "%s (HRESULT 0x%08lx)", call, static_cast<unsigned long>(r));
        throw std::runtime_error(message);
    }
}
inline D3D12_RESOURCE_DESC tex(UINT w, UINT h, DXGI_FORMAT format, D3D12_RESOURCE_FLAGS flags) {
    D3D12_RESOURCE_DESC d{};
    d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    d.Width = w;
    d.Height = h;
    d.DepthOrArraySize = 1;
    d.MipLevels = 1;
    d.Format = format;
    d.SampleDesc.Count = 1;
    d.Flags = flags;
    return d;
}
inline D3D12_RESOURCE_DESC buffer(UINT64 bytes) {
    auto d = tex(1, 1, DXGI_FORMAT_UNKNOWN, D3D12_RESOURCE_FLAG_NONE);
    d.Width = bytes;
    d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    return d;
}
inline Resource createResource(ID3D12Device* device, const D3D12_RESOURCE_DESC& desc, D3D12_HEAP_TYPE type,
                               D3D12_RESOURCE_STATES state, const D3D12_CLEAR_VALUE* clear = nullptr) {
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = type;
    heap.CreationNodeMask = heap.VisibleNodeMask = 1;
    Resource r;
    check(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, state, clear, IID_PPV_ARGS(&r)),
          "CreateCommittedResource");
    return r;
}
inline void transition(ID3D12GraphicsCommandList* list, ID3D12Resource* res, D3D12_RESOURCE_STATES from,
                       D3D12_RESOURCE_STATES to) {
    D3D12_RESOURCE_BARRIER b{};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition = {res, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, from, to};
    list->ResourceBarrier(1, &b);
}

} // namespace gpu
