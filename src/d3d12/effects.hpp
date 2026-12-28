#pragma once
#include "d3d12/renderer.hpp"
#include "d3d12/resources.hpp"
#include "ipc/user_data.hpp"
#include <dxgi1_6.h>
#include <cstring>
#include <vector>

namespace gpu {
using SwapChain = Microsoft::WRL::ComPtr<IDXGISwapChain3>;
constexpr auto sampledState =
    D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;

struct Library {
    HMODULE handle{};
    Library() = default;
    Library(const Library&) = delete;
    ~Library() {
        if (handle)
            FreeLibrary(handle);
    }
    bool load(const wchar_t* name) {
        const auto file = win::executableDirectory() / name;
        handle = LoadLibraryExW(file.c_str(), nullptr,
                                LOAD_LIBRARY_SEARCH_SYSTEM32 | LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR);
        return handle != nullptr;
    }
    template <class T> bool get(T*& ptr, const char* name) const {
        auto fn = GetProcAddress(handle, name);
        static_assert(sizeof(ptr) == sizeof(fn));
        std::memcpy(&ptr, &fn, sizeof(fn));
        return ptr != nullptr;
    }
};
struct ChainSetup {
    IDXGIFactory4* factory;
    ID3D12Device* device;
    ID3D12CommandQueue* queue;
    HWND window;
    DXGI_SWAP_CHAIN_DESC1 desc;
};
struct Inputs {
    const SceneFrame& frame;
    ID3D12GraphicsCommandList* list;
    ID3D12Resource* depth;
    ID3D12Resource* motion;
    ID3D12Resource* mask;
    ID3D12Resource* hudless;
    UINT width, height, slot;
    const wire::Graphics& options;
};
enum class Marker { SimulationStart, Input, SimulationEnd, SubmitStart, SubmitEnd, PresentStart, PresentEnd };
struct Backend {
    std::string version;
    unsigned maximum{};
    uint64_t generated{};
    virtual ~Backend() = default;
    virtual bool setup(ID3D12Device*, UINT, UINT, const wire::Graphics&, UINT&, UINT&) = 0;
    virtual void release() = 0;
    virtual bool upscale(const Inputs&, ID3D12Resource*, ID3D12Resource*) = 0;
    virtual bool create(ChainSetup, SwapChain&) = 0;
    virtual void stop(SwapChain& chain) { chain.Reset(); }
    virtual bool prepare(const Inputs&, bool) = 0;
    virtual void wait() {}
    virtual void begin(UINT) {}
    virtual void mark(Marker) {}
    virtual void end() {}
};
std::unique_ptr<Backend> amdBackend(ID3D12Device*);
std::unique_ptr<Backend> intelBackend(ID3D12Device*);

class Effects {
    struct Transfer;
    std::unique_ptr<Transfer> transfer;
    std::array<std::unique_ptr<Backend>, 4> sdk;
    Backend *sr{}, *fg{};
    Resource hudless;
    uint32_t serial{}, index{}, phases{};
    bool started{}, submitting{}, active{};
    bool windowed{};
    void start();
    void mark(Marker);

  public:
    Effects(ID3D12Device*, bool window);
    ~Effects();
    wire::Capabilities caps() const;
    std::string version(UINT id) const;
    uint64_t generated(UINT id) const;
    bool create(ChainSetup, SwapChain&, UINT id);
    void stop(SwapChain&);
    void wait();
    void input();
    void submit();
    void submitted();
    void presenting();
    void presented();
    void release();
    bool configure(ID3D12Device*, UINT, UINT, const wire::Graphics&, UINT&, UINT&);
    void jitter(float&, float&) const;
    bool render(ID3D12Device*, const Inputs&, ID3D12Resource*, D3D12_CPU_DESCRIPTOR_HANDLE);
    void snapshot(ID3D12GraphicsCommandList*, ID3D12Resource*);
    bool prepare(Inputs, bool);
};
} // namespace gpu
