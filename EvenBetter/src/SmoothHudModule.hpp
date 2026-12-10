#pragma once

#include "Diagnostics.hpp"
#include "Settings.hpp"

#include <cstdint>

namespace evenbetter::smoothhud {

bool installHooks(Diagnostics& diagnostics) noexcept;
void applySettings(bool moduleEnabled, const SmoothInventorySettings& settings) noexcept;
bool isInstalled() noexcept;

// Pure animator exposed for host unit tests
class HotbarAnimator {
public:
    static constexpr float kMaxFrameStepSec = 0.10f;
    static constexpr float kHudGapResetSec = 0.25f;
    static constexpr float kSnapThresholdUi = 0.05f;
    static constexpr float kLayoutToleranceUi = 0.50f;
    static constexpr int kMinSpeed = 2;
    static constexpr int kMaxSpeed = 40;
    static constexpr int kDefaultSpeed = 25;

    void reset() noexcept;

    [[nodiscard]] float step(
        float targetX,
        std::uintptr_t layoutAnchorId,
        float anchorX,
        float anchorW,
        float dtSec,
        int speed) noexcept;

private:
    bool mInitialized = false;
    std::uintptr_t mAnchorId = 0;
    float mAnchorX = 0.0f;
    float mAnchorW = 0.0f;
    float mCurrentX = 0.0f;
};

} // namespace evenbetter::smoothhud
