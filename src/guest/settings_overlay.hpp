#pragma once
#include "guest/guest.hpp"
#include "guest/text_scale.hpp"
#include "input/settings.hpp"

namespace guest {
// Extend the supplied game's settings draws before its own cursor is emitted.
class SettingsOverlay {
    const mac::DatReader& pack;
    bool pendingLabels = false, chineseReady = false;
    bool sawTab = false, priorFrame = false;
    input::Settings::Panel activePanel = input::Settings::Panel::none;
    float sidebarX = 0, tabX = 0, tabY = 0, tabOffset = 0, selection = 0;
    float motionX = 0, motionY = 0;
    float sliderLeft = 0, sliderY = 0, thumbShift = 0;
    uint32_t arrowTexture = 0, arrowRevision = 0, atlasRevision = 0;
    TextScale density{};
    void controls(const wire::UiBatch& sheet, const input::Settings& settings, bool chinese, TextScale next,
                  const DrawUi& submit);

  public:
    explicit SettingsOverlay(const mac::DatReader& resources) : pack(resources) {}
    // The sound and mouse sliders also appear in the in-game pause menu.
    void alignSlider(wire::UiBatch& batch);
    // The game switches input back to the main menu before the old bars
    // have left the screen. Follow them only while it still draws them.
    bool slidingOut() const { return priorFrame; }
    void endFrame() {
        sliderY = 0;
        priorFrame = sawTab;
        sawTab = pendingLabels = false;
    }
    void draw(wire::UiBatch& batch, std::span<const uint8_t> bytes, const input::Settings& settings,
              float cursorOffset, wire::Display display, const DrawUi& submit);
};
} // namespace guest
