#pragma once
#include "ipc/wire.hpp"
#include <memory>
#include <string>
#include <span>

namespace gpu {
enum class WindowActivity { foreground, background, minimized };
enum class DepthView { off, grayscale, camera, motion, objects };
struct SceneFrame {
    uint64_t number = 0;
    bool hasDepth = false;
    wire::SceneCamera current{}, previous{};
    unsigned width{}, height{}, matched{}, tracked{};
    float jitterX{}, jitterY{}, deltaMs{};
    bool upscaled{}, reflected{}, ssao{}, bloom{}, shadows{}, fog{};
    uint32_t provider{};
    bool sky{}, disc{}, lamps{}, windows{};
};
class Renderer {
    struct Impl;
    std::unique_ptr<Impl> impl;

  public:
    enum class Mode { fixture, movie, hiddenMovie };
    explicit Renderer(bool warp, bool debug, bool window = false, Mode mode = Mode::fixture,
                      wire::Display initialDisplay = {});
    ~Renderer();
    bool supportsFormat(const wire::Format& request) const;
    void preloadEffects();
    std::wstring adapter() const;
    wire::Capabilities capabilities() const;
    std::string providerVersion(uint32_t method) const;
    uint64_t upscaledFrames(uint32_t method) const;
    uint64_t generatedFrames(uint32_t method) const;
    uint64_t historyResets() const;
    void beginInput();
    uint64_t smaaFrames() const;
    uint64_t msaaFrames() const;
    uint64_t coverageBatches() const;
    uint64_t aaOffFrames() const;
    wire::Graphics graphicsMode() const;
    WindowActivity windowActivity() const;
    void render(const wire::Frame& frame, uint32_t* result);
    void video(std::span<const uint8_t> nv12, std::span<uint32_t> output);
    uint32_t clear(const wire::Clear&, bool verify = true);
    void drawUi(const wire::UiBatch&, std::span<const uint8_t> bytes, std::span<uint32_t> output = {});
    void finishUI(std::span<uint32_t> pixels, const wire::Swap& swap = {});
    const SceneFrame& sceneFrame() const;
    DepthView depthView() const;
    void readSceneMotion(std::span<uint32_t> rg16f);
    void readSceneDepth(std::span<float> pixels);
    void readDepthView(DepthView mode, std::span<uint32_t> pixels);
    wire::Display displayMode() const;
    void loading(bool menu = false, bool captureDepth = true);
    void waitForTitleKey();
    void enterMenu(bool interactive);
    void cameraMode(bool enabled);
    wire::Input nextInput();
    bool closeRequested() const;
    void waitForPresentSlot(unsigned budgetMs);
    void present(bool inputSent = false);
};
} // namespace gpu
