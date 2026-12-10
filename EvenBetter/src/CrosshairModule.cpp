#include "CrosshairModule.hpp"

#include "Core.hpp"
#include "ExactEngineSites.hpp"
#include "VerifiedSites.hpp"

#include <pl/memory/Hook.hpp>
#include <pl/memory/Signature.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace evenbetter::crosshair {

namespace {

constexpr char asciiLower(char c) noexcept {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c + ('a' - 'A')) : c;
}

constexpr bool asciiEqualsIgnoreCase(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (asciiLower(a[i]) != b[i]) return false;
    }
    return true;
}

constexpr bool asciiEndsWithIgnoreCase(std::string_view text, std::string_view suffixLower) noexcept {
    if (text.size() < suffixLower.size()) return false;
    return asciiEqualsIgnoreCase(text.substr(text.size() - suffixLower.size()), suffixLower);
}

constexpr bool asciiContainsIgnoreCase(std::string_view text, std::string_view needleLower) noexcept {
    if (needleLower.empty()) return true;
    if (text.size() < needleLower.size()) return false;
    const std::size_t limit = text.size() - needleLower.size();
    for (std::size_t i = 0; i <= limit; ++i) {
        if (asciiEqualsIgnoreCase(text.substr(i, needleLower.size()), needleLower)) return true;
    }
    return false;
}

struct PixelCoord {
    std::uint8_t x = 0;
    std::uint8_t y = 0;
};

struct PixelGrid15 {
    static constexpr int kSize = 15;
    std::array<std::uint16_t, kSize> rows{};

    constexpr void set(int x, int y) noexcept {
        if (x >= 0 && x < kSize && y >= 0 && y < kSize) {
            rows[static_cast<std::size_t>(y)] |= static_cast<std::uint16_t>(1U << x);
        }
    }

    [[nodiscard]] constexpr bool get(int x, int y) const noexcept {
        if (x < 0 || x >= kSize || y < 0 || y >= kSize) {
            return false;
        }
        return (rows[static_cast<std::size_t>(y)] & static_cast<std::uint16_t>(1U << x)) != 0U;
    }

    [[nodiscard]] constexpr std::size_t activePixelCount() const noexcept {
        std::size_t count = 0;
        for (int y = 0; y < kSize; ++y) {
            for (int x = 0; x < kSize; ++x) {
                if (get(x, y)) {
                    ++count;
                }
            }
        }
        return count;
    }
};

constexpr PixelGrid15 makeGrid(std::initializer_list<PixelCoord> pts) noexcept {
    PixelGrid15 grid{};
    for (const auto& pt : pts) {
        grid.set(pt.x, pt.y);
    }
    return grid;
}

constexpr PixelGrid15 kEntityIndicator = makeGrid({
    {4, 4}, {5, 4}, {9, 4}, {10, 4},
    {4, 5}, {10, 5},
    {4, 9}, {10, 9},
    {4, 10}, {5, 10}, {9, 10}, {10, 10},
});

constexpr PixelGrid15 kHitmarker = makeGrid({
    {3, 3}, {11, 3},
    {4, 4}, {10, 4},
    {5, 5}, {9, 5},
    {5, 9}, {9, 9},
    {4, 10}, {10, 10},
    {3, 11}, {11, 11},
});

constexpr PixelGrid15 kElytra = makeGrid({
    {1, 4}, {1, 5}, {1, 6}, {1, 7},
    {2, 3}, {2, 8}, {2, 9},
    {3, 3}, {3, 10}, {3, 11},
    {4, 2}, {4, 11},
    {5, 2}, {5, 10},
    {6, 2}, {6, 3}, {6, 4}, {6, 5}, {6, 6}, {6, 7}, {6, 8}, {6, 9},
    {7, 2}, {7, 3},
    {8, 2}, {8, 3}, {8, 4}, {8, 5}, {8, 6}, {8, 7}, {8, 8}, {8, 9},
    {9, 2}, {9, 10},
    {10, 2}, {10, 11},
    {11, 3}, {11, 10}, {11, 11},
    {12, 3}, {12, 8}, {12, 9},
    {13, 4}, {13, 5}, {13, 6}, {13, 7},
});

constexpr PixelGrid15 kRocket = makeGrid({
    {12, 5},
    {2, 6}, {3, 6}, {4, 6}, {5, 6}, {6, 6}, {7, 6}, {8, 6}, {9, 6}, {10, 6}, {11, 6}, {12, 6}, {13, 6},
    {1, 7}, {2, 7}, {3, 7}, {4, 7}, {5, 7}, {6, 7}, {7, 7}, {8, 7}, {9, 7}, {10, 7}, {11, 7}, {12, 7}, {13, 7},
    {1, 8}, {12, 8},
    {2, 9},
    {2, 10},
});

constexpr PixelGrid15 kShieldIndicator = makeGrid({
    {4, 5}, {5, 5}, {6, 5}, {7, 5}, {8, 5}, {9, 5}, {10, 5},
    {4, 6}, {10, 6},
    {4, 7}, {10, 7},
    {4, 8}, {10, 8},
    {4, 9}, {10, 9},
    {4, 10}, {10, 10},
    {5, 11}, {9, 11},
    {6, 12}, {7, 12}, {8, 12},
});

constexpr std::array<PixelGrid15, 5> kShieldBreakFrames = {
    kShieldIndicator,
    makeGrid({
        {3, 5}, {4, 5}, {5, 5}, {9, 5}, {10, 5}, {11, 5},
        {3, 6}, {11, 6},
        {3, 7}, {11, 7},
        {3, 8}, {11, 8},
        {3, 9}, {11, 9},
        {3, 10}, {11, 10},
        {4, 11}, {10, 11},
        {5, 12}, {9, 12}, {6, 12}, {8, 12},
    }),
    makeGrid({
        {2, 5}, {4, 5}, {10, 5}, {11, 5},
        {2, 6}, {12, 6},
        {2, 7}, {12, 7},
        {12, 8},
        {2, 9}, {12, 9},
        {2, 10}, {12, 10},
        {3, 11},
        {10, 12},
    }),
    makeGrid({
        {1, 5}, {3, 5}, {11, 5},
        {1, 7}, {13, 7},
        {1, 9}, {13, 9},
        {13, 10},
        {2, 11},
        {10, 12},
    }),
    makeGrid({
        {2, 5},
        {0, 7}, {14, 7},
        {14, 9},
        {1, 11},
        {12, 12},
    }),
};

[[maybe_unused]] PixelGrid15 cropHorizontalProgress(const PixelGrid15& frame, float progress) noexcept {
    int minX = PixelGrid15::kSize;
    int maxX = -1;
    for (int y = 0; y < PixelGrid15::kSize; ++y) {
        for (int x = 0; x < PixelGrid15::kSize; ++x) {
            if (frame.get(x, y)) {
                minX = std::min(minX, x);
                maxX = std::max(maxX, x);
            }
        }
    }
    if (maxX < 0) {
        return PixelGrid15{};
    }
    const int span = maxX - minX + 1;
    const float clamped = std::clamp(progress, 0.0f, 1.0f);
    const int columns = std::max(1, static_cast<int>(std::ceil(clamped * static_cast<float>(span))));
    if (columns >= span) {
        return frame;
    }
    const int cutoff = minX + columns;
    const auto mask = static_cast<std::uint16_t>((1U << cutoff) - 1U);
    PixelGrid15 cropped{};
    for (int y = 0; y < PixelGrid15::kSize; ++y) {
        cropped.rows[static_cast<std::size_t>(y)] =
            static_cast<std::uint16_t>(frame.rows[static_cast<std::size_t>(y)] & mask);
    }
    return cropped;
}

float computeAxisDelta(float physPixels, int vanillaGuiOrigin, float guiScale) noexcept {
    if (guiScale <= 0.0f || physPixels <= 0.0f) {
        return 0.0f;
    }
    constexpr double kCrosshairSize = 15.0;
    const double scale = static_cast<double>(guiScale);
    const double vanillaStartPx = static_cast<double>(vanillaGuiOrigin) * scale;
    const double centeredStartPx = (static_cast<double>(physPixels) - kCrosshairSize * scale) * 0.5;
    return static_cast<float>(std::round(centeredStartPx - vanillaStartPx) / scale);
}

struct CrosshairPlacement {
    float centerDeltaX = 0.0f;
    float centerDeltaY = 0.0f;
};

[[maybe_unused]] CrosshairPlacement computeCrosshairPlacement(
    float physWidth,
    float physHeight,
    float guiWidth,
    float guiHeight,
    float guiScale,
    bool centerCrosshair) noexcept {
    const int vanillaX = static_cast<int>(guiWidth * 0.5f - 8.0f);
    const int vanillaY = static_cast<int>(guiHeight * 0.5f - 8.0f);
    CrosshairPlacement out{};
    if (centerCrosshair && guiScale > 0.0f) {
        out.centerDeltaX = computeAxisDelta(physWidth, vanillaX, guiScale);
        out.centerDeltaY = computeAxisDelta(physHeight, vanillaY, guiScale);
    }
    return out;
}

struct RuntimeConfig {
    bool enabled = false;
    bool entityIndicator = true;
    bool playersOnly = false;
    bool hitmarker = true;
    bool meleeHitmarker = false;
    bool elytraIndicator = true;
    bool rocketIndicator = true;
    bool shieldIndicator = true;
    bool centerCrosshair = true;
    bool dynamicColor = true;
    std::uint32_t color = 0xffffffffu;
    float scale = 1.0f;
    int offsetX = 0;
    int offsetY = 0;

    static constexpr float kShieldOffsetY = 8.5f;
    static constexpr float kElytraOffsetY = 11.0f;
    static constexpr float kRocketOffsetY = 19.0f;
    static constexpr int kHitmarkerTicks = 15;
    static constexpr int kShieldBreakTicksPerFrame = 3;
};

class AddonStateMachine {
public:
    void reset() noexcept { *this = AddonStateMachine{}; }

    void advanceByMilliseconds(double dtMs) noexcept {
        if (!std::isfinite(dtMs) || dtMs < 0.0) {
            return;
        }
        const double clampedDt = std::min(dtMs, 250.0);
        mNowMs += clampedDt;
        mTickAccumMs += clampedDt;

        recomputeRocketProgress();

        while (mTickAccumMs >= kTickMs) {
            mTickAccumMs -= kTickMs;
            if (mHitmarkerTicksRemaining > 0) {
                --mHitmarkerTicksRemaining;
            }
            if (mShieldBreakActive) {
                ++mShieldBreakElapsedTicks;
                if (mShieldBreakElapsedTicks >= RuntimeConfig::kShieldBreakTicksPerFrame * 5) {
                    mShieldBreakActive = false;
                    mShieldBreakElapsedTicks = 0;
                }
            }
        }
    }

    void onLocalProjectileHitEntity(bool targetIsLiving, const RuntimeConfig& cfg) noexcept {
        if (!cfg.enabled || !targetIsLiving) {
            return;
        }
        triggerHitmarker(cfg);
    }

    void onLocalAttackEntity(
        std::int64_t targetUniqueId,
        bool targetIsPlayer,
        bool targetIsMob,
        bool targetWasBlocking,
        bool localUsedAxe,
        const RuntimeConfig& cfg) noexcept {
        if (!cfg.enabled) {
            return;
        }
        if (cfg.meleeHitmarker && (targetIsPlayer || targetIsMob)) {
            mHitmarkerTicksRemaining = RuntimeConfig::kHitmarkerTicks;
        }
        if (targetIsPlayer && targetUniqueId != 0) {
            mLastAttackTargetId = targetUniqueId;
            mLastAttackTimeMs = mNowMs;
            mLastAttackTargetWasBlocking = targetWasBlocking;
            mLastAttackUsedAxe = localUsedAxe;
        }
    }

    void onWorldSound(
        std::string_view soundName,
        float volume,
        float pitch,
        const RuntimeConfig& cfg) noexcept {
        if (!cfg.enabled) {
            return;
        }
        switch (classifyWorldSound(soundName, volume, pitch)) {
            case SoundTriggerKind::ArrowHitConfirm:
                triggerHitmarker(cfg);
                break;
            case SoundTriggerKind::ShieldBreakDirect:
                triggerShieldBreak(cfg);
                break;
            case SoundTriggerKind::ItemBreakGeneric:
                if (mLastAttackTargetWasBlocking &&
                    (mNowMs - mLastAttackTimeMs) <= kAttackShieldWindowMs) {
                    triggerShieldBreak(cfg);
                    mLastAttackTargetWasBlocking = false;
                }
                break;
            case SoundTriggerKind::None:
                break;
        }
    }

    void observePlayerShieldFlags(
        std::int64_t playerUniqueId,
        bool isBlockingNow,
        bool hasBlockedDamagedShieldFlag,
        const RuntimeConfig& cfg) noexcept {
        if (!cfg.enabled || playerUniqueId == 0) {
            return;
        }
        if (playerUniqueId != mObservedPlayerId) {
            mObservedPlayerId = playerUniqueId;
            mObservedPrevBlocking = isBlockingNow;
            mObservedPrevDamagedFlag = hasBlockedDamagedShieldFlag;
            return;
        }
        if (hasBlockedDamagedShieldFlag && !mObservedPrevDamagedFlag) {
            triggerShieldBreak(cfg);
            mLastAttackTargetWasBlocking = false;
        } else if (
            mObservedPrevBlocking &&
            !isBlockingNow &&
            playerUniqueId == mLastAttackTargetId &&
            mLastAttackTargetWasBlocking &&
            mLastAttackUsedAxe &&
            (mNowMs - mLastAttackTimeMs) <= kAttackShieldWindowMs) {
            triggerShieldBreak(cfg);
            mLastAttackTargetWasBlocking = false;
        }
        mObservedPrevBlocking = isBlockingNow;
        mObservedPrevDamagedFlag = hasBlockedDamagedShieldFlag;
    }

    void onRocketBoostTick(
        std::uint64_t rocketKey,
        int life,
        float totalLifetimeTicks,
        bool exactServerLifetime) noexcept {
        if (totalLifetimeTicks <= 1.0f) {
            totalLifetimeTicks = 15.5f;
        }
        if (life < 0) {
            return;
        }
        if (exactServerLifetime) {
            mLastExactServerRocketMs = mNowMs;
        }
        if (static_cast<float>(life) >= totalLifetimeTicks) {
            for (auto& slot : mRocketSlots) {
                if (slot.occupied && slot.key == rocketKey) {
                    slot.occupied = false;
                }
            }
            recomputeRocketProgress();
            return;
        }
        RocketSlot* target = nullptr;
        for (auto& slot : mRocketSlots) {
            if (slot.occupied && slot.key == rocketKey) {
                target = &slot;
                break;
            }
        }
        if (target == nullptr) {
            for (auto& slot : mRocketSlots) {
                if (!slot.occupied) {
                    target = &slot;
                    break;
                }
            }
        }
        if (target == nullptr) {
            target = &mRocketSlots[0];
            for (auto& slot : mRocketSlots) {
                if (slot.sampleTimeMs < target->sampleTimeMs) {
                    target = &slot;
                }
            }
        }
        target->key = rocketKey;
        target->life = life;
        target->totalTicks = totalLifetimeTicks;
        target->sampleTimeMs = mNowMs;
        target->exactServer = exactServerLifetime;
        target->occupied = true;
        recomputeRocketProgress();
    }

    [[nodiscard]] bool isHitmarkerActive() const noexcept { return mHitmarkerTicksRemaining > 0; }
    [[nodiscard]] bool isShieldBreakActive() const noexcept { return mShieldBreakActive; }
    [[nodiscard]] int currentShieldBreakFrame() const noexcept {
        if (!mShieldBreakActive) return 0;
        return std::clamp(mShieldBreakElapsedTicks / RuntimeConfig::kShieldBreakTicksPerFrame, 0, 4);
    }
    [[nodiscard]] bool isRocketBoostActive() const noexcept {
        return mRocketActive && mRocketProgress > 0.0f;
    }
    [[nodiscard]] float rocketBoostProgress() const noexcept {
        return mRocketActive ? mRocketProgress : 0.0f;
    }

private:
    static constexpr double kTickMs = 50.0;
    static constexpr double kRocketStaleTimeoutMs = 120.0;
    static constexpr double kAttackShieldWindowMs = 600.0;
    static constexpr double kShieldBreakDebounceMs = 250.0;

    struct RocketSlot {
        std::uint64_t key = 0;
        int life = 0;
        float totalTicks = 20.0f;
        double sampleTimeMs = 0.0;
        bool exactServer = false;
        bool occupied = false;
    };

    void triggerHitmarker(const RuntimeConfig& cfg) noexcept {
        if (!cfg.enabled || !cfg.hitmarker) return;
        mHitmarkerTicksRemaining = RuntimeConfig::kHitmarkerTicks;
    }

    void triggerShieldBreak(const RuntimeConfig& cfg) noexcept {
        if (!cfg.enabled || !cfg.shieldIndicator) return;
        if ((mNowMs - mLastShieldBreakTriggerMs) < kShieldBreakDebounceMs) return;
        mLastShieldBreakTriggerMs = mNowMs;
        mShieldBreakActive = true;
        mShieldBreakElapsedTicks = 0;
    }

    void recomputeRocketProgress() noexcept {
        const bool preferExactServer = (mNowMs - mLastExactServerRocketMs) <= 400.0;
        for (auto& slot : mRocketSlots) {
            if (slot.occupied && (mNowMs - slot.sampleTimeMs) > kRocketStaleTimeoutMs) {
                slot.occupied = false;
            }
        }
        float bestProgress = 0.0f;
        bool anyActive = false;
        for (auto& slot : mRocketSlots) {
            if (!slot.occupied) continue;
            if (preferExactServer && !slot.exactServer) continue;
            const double ageMs = std::max(0.0, mNowMs - slot.sampleTimeMs);
            const float subTick = static_cast<float>(std::min(1.0, ageMs / kTickMs));
            const float interpLife = static_cast<float>(slot.life) + subTick;
            if (interpLife >= slot.totalTicks) {
                slot.occupied = false;
                continue;
            }
            const float prog = std::clamp(
                (slot.totalTicks - interpLife) / slot.totalTicks, 0.0f, 1.0f);
            if (prog > 0.0f) {
                bestProgress = std::max(bestProgress, prog);
                anyActive = true;
            }
        }
        mRocketActive = anyActive;
        mRocketProgress = anyActive ? bestProgress : 0.0f;
    }

    double mNowMs = 0.0;
    double mTickAccumMs = 0.0;
    int mHitmarkerTicksRemaining = 0;
    bool mShieldBreakActive = false;
    int mShieldBreakElapsedTicks = 0;
    double mLastShieldBreakTriggerMs = -10000.0;
    std::int64_t mLastAttackTargetId = 0;
    double mLastAttackTimeMs = -10000.0;
    bool mLastAttackTargetWasBlocking = false;
    bool mLastAttackUsedAxe = false;
    std::int64_t mObservedPlayerId = 0;
    bool mObservedPrevBlocking = false;
    bool mObservedPrevDamagedFlag = false;
    std::array<RocketSlot, 8> mRocketSlots{};
    double mLastExactServerRocketMs = -10000.0;
    bool mRocketActive = false;
    float mRocketProgress = 0.0f;
};

#if defined(__aarch64__)

inline constexpr const char* kMinecraftModule = "libminecraftpe.so";

struct RvaSigSpec {
    const char* label;
    std::uintptr_t rva;
    std::string_view sig;
};

inline constexpr RvaSigSpec kSpecs[] = {
    {"HudCursorRenderer::render", 0x8d4068cU,
     "E9 23 B9 6D FD 7B 01 A9 FC 6F 02 A9 FA 67 03 A9 F8 5F 04 A9 F6 57 05 A9 F4 4F 06 A9 FD 43 00 91 FF 43 12 D1 5C D0 3B D5 F4 03 00 AA 00 40 00 91 88 17 40 F9 F6 03 03 AA F3 03 02 AA F5 03 01 AA"},
    {"ScreenRenderer::fill", 0x8ca61e8U,
     "FF 03 02 D1 EB 2B 03 6D E9 23 04 6D FD 7B 05 A9 F5 33 00 F9 F4 4F 07 A9 FD 43 01 91 55 D0 3B D5 F3 03 01 AA 68 40 20 1E A8 16 40 F9 49 40 20 1E 2A 40 20 1E 0B 40 20 1E E8 17 00 F9 20 18 40 F9"},
    {"MinecraftUIRenderContext::getScreenContext", 0xacc984cU,
     "00 08 40 F9 C0 03 5F D6 FF 43 03 D1 EB 2B 05 6D E9 23 06 6D FD 7B 07 A9 FC 6F 08 A9 FA 67 09 A9 F8 5F 0A A9 F6 57 0B A9 F4 4F 0C A9 FD C3 01 91 48 D0 3B D5 F9 03 06 2A F7 03 05 AA E8 17 00 F9"},
    {"Tessellator::begin", 0xa1c7f54U,
     "E4 03 03 2A E3 03 02 2A 22 00 80 52 ? ? ? ? 00 10 2E 1E 22 00 40 BD E1 03 22 1E 01 10 2E 1E 50 20 20 1E 6D 01 00 54 22 04 40 BD 50 20 20 1E CD 01 00 54 08 50 46 39 01 8C 01 BD 28 02 00 36"},
    {"Tessellator::vertex", 0xa1c8590U,
     "FF C3 02 D1 EA 1B 00 FD E9 23 04 6D FD 7B 05 A9 FC 6F 06 A9 FA 67 07 A9 F8 5F 08 A9 F6 57 09 A9 F4 4F 0A A9 FD 43 01 91 5B D0 3B D5 68 17 40 F9 E8 17 00 F9 08 90 42 B9 09 94 42 B9 1F 01 09 6B"},
    {"MeshHelpers::renderMeshImmediately", 0xad0bca8U,
     "FD 7B BC A9 FC 5F 01 A9 F6 57 02 A9 F4 4F 03 A9 FD 03 00 91 FF C3 09 D1 57 D0 3B D5 F6 03 00 AA E0 03 01 AA E8 16 40 F9 F4 03 03 AA F5 03 02 AA F3 03 01 AA A8 83 1F F8 ? ? ? ? C0 02 00 37"},
    {"HitResult::getEntity", 0x10a296e4U,
     "FF 43 01 D1 FD 7B 03 A9 F3 23 00 F9 FD C3 00 91 53 D0 3B D5 E8 03 00 AA E0 23 00 91 69 16 40 F9 01 E1 00 91 A9 83 1F F8 ? ? ? ? E0 23 00 91 ? ? ? ? A0 00 00 36 E0 23 00 91 21 00 80 52"},
    {"Actor::getLevel", 0xf55f42cU,
     "00 F8 40 F9 C0 03 5F D6 FF 43 02 D1 FD 7B 06 A9 F6 57 07 A9 F4 4F 08 A9 FD 83 01 91 55 D0 3B D5 F3 03 00 AA A8 16 40 F9 A8 83 1F F8 00 40 41 F9 60 00 00 B4 ? ? ? ? 00 0F 00 37 60 6A 41 F9"},
    {"Actor::getUniqueID", 0xf566558U,
     "FD 7B BE A9 F3 0B 00 F9 FD 03 00 91 09 08 40 F9 EA F5 8A 52 2A 1F A3 72 28 41 40 B9 2B 1D 40 F9 08 01 0B 4B 08 7D 03 53 08 05 00 51 0C 01 0A 8A 08 18 40 B9 6B 0D 0C 8B 2C 29 40 F9 6B 01 40 F9"},
    {"Actor::hasType", 0xf565524U,
     "FD 7B BF A9 FD 03 00 91 09 08 40 F9 2A 83 94 52 2D 1C 00 12 6A ED A9 72 2B A1 43 A9 08 01 0B CB 08 FD 43 D3 08 05 00 51 0C 01 0A 8A 08 18 40 B9 6B 0D 0C 8B 2C 29 40 F9 0D 05 00 34 6B 01 40 F9"},
    {"Actor::getStatusFlag", 0xf568d88U,
     "00 20 00 91 ? ? ? ? 09 08 40 F9 EA 7C 8F 52 AA 9D B8 72 2B A1 43 A9 08 01 0B CB 08 FD 43 D3 08 05 00 51 0C 01 0A 8A 08 18 40 B9 6B 0D 0C 8B 2C 29 40 F9 6B 01 40 F9 7F 05 00 B1 80 04 00 54"},
    {"Actor::getArmor", 0xf5780e4U,
     "FD 7B BE A9 F3 0B 00 F9 FD 03 00 91 00 20 00 91 F3 03 01 2A ? ? ? ? 08 00 40 F9 E1 03 13 2A 02 21 40 F9 F3 0B 40 F9 FD 7B C2 A8 40 00 1F D6 00 00 80 12 C0 03 5F D6 00 00 80 12 C0 03 5F D6"},
    {"Actor::getOffhandSlot", 0xf578904U,
     "FD 7B BF A9 FD 03 00 91 00 20 00 91 ? ? ? ? 08 00 40 F9 02 21 40 F9 21 00 80 52 FD 7B C1 A8 40 00 1F D6 28 1C 00 72 00 01 00 54 1F 05 00 71 61 01 00 54 08 4F 80 52 09 00 40 F9 E1 03 02 AA"},
    {"Player::isBlocking", 0xfc04e0cU,
     "FF 03 01 D1 FD 7B 01 A9 F5 13 00 F9 F4 4F 03 A9 FD 43 00 91 55 D0 3B D5 01 09 80 52 F3 03 00 AA A8 16 40 F9 E8 07 00 F9 ? ? ? ? 40 04 00 36 E0 03 13 AA ? ? ? ? 08 00 40 F9 08 BD 42 F9"},
    {"Mob::updateGliding", 0xf2b04ecU,
     "E0 03 13 AA 01 04 80 52 ? ? ? ? 60 07 00 36 E0 03 13 AA 21 00 80 52 ? ? ? ? 08 00 40 F9 F4 03 00 AA 08 19 40 F9 00 01 3F D6 60 06 00 36 ? ? ? ? 21 E0 37 91 E0 03 14 AA E2 03 1F 2A"},
    {"ItemStackBase::isInstance", 0xffcd07cU,
     "E2 01 00 36 FD 7B BE A9 F3 0B 00 F9 FD 03 00 91 F3 03 00 AA E0 03 01 AA ? ? ? ? E2 03 00 AA E3 03 01 AA E0 03 13 AA E1 03 02 AA E2 03 03 AA F3 0B 40 F9 FD 7B C2 A8 ? ? ? ? 08 04 40 F9"},
    {"ItemStackBase::getItem", 0xffc78f8U,
     "08 04 40 F9 68 00 00 B4 00 01 40 F9 C0 03 5F D6 E0 03 1F AA C0 03 5F D6 08 04 40 F9 E8 00 00 B4 08 01 40 F9 A8 00 00 B4 08 A5 40 F9 1F 01 00 F1 E0 07 9F 1A C0 03 5F D6 E0 03 1F 2A C0 03 5F D6"},
    {"SynchedActorData::getInt64", 0xf2b7cf8U,
     "FD 7B BE A9 F3 0B 00 F9 FD 03 00 91 08 00 40 F9 28 03 00 B4 09 09 40 B9 08 01 40 F9 29 01 08 4B 29 49 03 53 3F 21 21 6B E9 01 00 54 29 3C 40 92 13 79 69 F8 93 01 00 B4 68 02 40 F9 E0 03 13 AA 08 0D 40 F9 00 01 3F D6 08 1C 00 12 1F 1D 00 71"},
    {"SynchedActorData::getCompoundTag", 0xf2bd5c4U,
     "FD 7B BE A9 F3 0B 00 F9 FD 03 00 91 08 00 40 F9 C8 03 00 B4 09 09 40 B9 08 01 40 F9 29 01 08 4B 29 49 03 53 3F 21 21 6B E9 01 00 54 29 3C 40 92 13 79 69 F8 93 01 00 B4 68 02 40 F9 E0 03 13 AA"},
    {"CompoundTag::getByte", 0x11b2e280U,
     "FF 03 01 D1 FD 7B 02 A9 F4 4F 03 A9 FD 83 00 91 54 D0 3B D5 F3 03 00 AA 00 20 00 91 88 16 40 F9 A8 83 1F F8 E1 8B 00 A9 E1 23 00 91 ? ? ? ? 68 42 00 91 1F 01 00 EB C0 00 00 54 08 60 40 B9 1F 05 00 71 61 00 00 54"},
    {"FireworksRocketActor::tick", 0xfb26b9cU,
     "FF 83 05 D1 EA 73 00 FD E9 23 0F 6D FD 7B 10 A9 FC 6F 11 A9 FA 67 12 A9 F8 5F 13 A9 F6 57 14 A9 F4 4F 15 A9 FD 03 04 91 5B D0 3B D5 F3 03 00 AA 00 00 05 91 68 17 40 F9 41 02 80 52 A8 03 1D F8"},
    {"ProjectileComponent::onHit", 0xba3da70U,
     "EC 0F 17 FC EB 2B 01 6D E9 23 02 6D FD 7B 03 A9 FC 6F 04 A9 FA 67 05 A9 F8 5F 06 A9 F6 57 07 A9 F4 4F 08 A9 FD C3 00 91 FF 83 07 D1 5B D0 3B D5 F3 03 00 AA E0 03 02 AA 68 17 40 F9 F7 03 02 AA"},
    {"GameMode::attack", 0xf99c554U,
     "FF 43 07 D1 FD 7B 18 A9 FC CB 00 F9 F8 5F 1A A9 F6 57 1B A9 F4 4F 1C A9 FD 03 06 91 58 D0 3B D5 F3 03 00 AA F4 03 03 AA 08 17 40 F9 F5 03 02 2A F6 03 01 AA A8 83 1F F8 00 04 40 F9 ? ? ? ?"},
    {"LevelRendererPlayer::playSound", 0xad63918U,
     "E9 23 B9 6D FD 7B 01 A9 FC 6F 02 A9 FA 67 03 A9 F8 5F 04 A9 F6 57 05 A9 F4 4F 06 A9 FD 43 00 91 FF 43 0A D1 57 D0 3B D5 F4 03 01 AA F6 03 00 AA E8 16 40 F9 E1 03 02 AA F5 03 03 2A 29 40 20 1E"},
};

inline constexpr std::uintptr_t kClientVtGetLocalPlayer = 0x070U;
inline constexpr std::uintptr_t kClientVtIsShowingMenu = 0x3F0U;
inline constexpr std::uintptr_t kClientVtGetCameraOptions = 0x4A8U;
inline constexpr std::uintptr_t kCameraOptionsVtIsThirdPerson = 0x2F0U;
inline constexpr std::uintptr_t kClientVtIsHudHidden = 0x5C0U;
inline constexpr std::uintptr_t kClientVtGetGuiData = 0x5F0U;
inline constexpr std::uintptr_t kClientDefaultGuiDataOffset = 0x668U;

inline constexpr std::uintptr_t kGuiDataPhysSizeOffset = 0x40U;
inline constexpr std::uintptr_t kGuiDataScaledSizeOffset = 0x50U;
inline constexpr std::uintptr_t kGuiDataScaleOffset = 0x5CU;
inline constexpr std::uintptr_t kGuiDataInvertMatOffset = 0xA58U;

inline constexpr std::uintptr_t kScreenCtxShaderColorOffset = 0x30U;
inline constexpr std::uintptr_t kScreenCtxTessellatorOffset = 0xB0U;

inline constexpr std::uintptr_t kLevelVtIsClientSide = 0x9F0U;
inline constexpr std::uintptr_t kLevelVtGetHitResult = 0xA80U;
inline constexpr std::uintptr_t kHitResultTypeOffset = 0x18U;
inline constexpr std::int32_t kHitResultTypeEntity = 1;

inline constexpr std::uintptr_t kActorVtGetCarriedItem = 0x270U;
inline constexpr std::uintptr_t kActorSynchedDataOffset = 0x140U;
inline constexpr std::uint16_t kDataOwnerId = 0x05U;
inline constexpr std::uint16_t kDataDisplayItemCompound = 0x10U;
inline constexpr std::uint16_t kDataAttachedToTarget = 0x12U;
inline constexpr std::uintptr_t kRocketLifeOffset = 0x3C0U;
inline constexpr std::uintptr_t kRocketLifeTimeOffset = 0x3C4U;
inline constexpr std::uintptr_t kProjectileCompOwnerIdOffset = 0x08U;
inline constexpr std::uintptr_t kGameModePlayerOffset = 0x08U;
inline constexpr std::uintptr_t kItemFullNameStrOffset = 0xF8U;

inline constexpr std::int32_t kActorTypeMob = 0x100;
inline constexpr std::int32_t kActorTypePlayer = 0x13F;
inline constexpr std::int32_t kActorFlagBlocking = 0x48;
inline constexpr std::int32_t kActorFlagBlockedDamagedShield = 0x4A;
inline constexpr std::int32_t kArmorSlotTorso = 1;

using HudCursorRenderFn = void (*)(void*, void*, void*, void*, std::uint64_t);
using TessellatorBeginFn = void (*)(void* tess, int unusedFormat, int maxVertices, bool buildFaceData);
using TessellatorVertexFn = void (*)(void* tess, float x, float y, float z);
using RenderMeshImmediatelyFn = void (*)(void* screenCtx, void* tess, const void* materialPtr, const void* emptyVariant);
using GetScreenContextFn = void* (*)(void* uiRenderCtx);
using HitResultGetEntityFn = void* (*)(const void* hitResult);
using ActorGetLevelFn = void* (*)(const void* actor);
using ActorGetUniqueIdFn = const std::int64_t* (*)(const void* actor);
using ActorHasTypeFn = bool (*)(const void* actor, std::int32_t actorType);
using ActorGetStatusFlagFn = bool (*)(const void* actor, std::int32_t flag);
using ActorGetArmorFn = const void* (*)(const void* actor, std::int32_t slot);
using ActorGetOffhandFn = const void* (*)(const void* actor);
using PlayerIsBlockingFn = bool (*)(const void* player);
using ItemStackIsInstanceFn = bool (*)(const void* stack, const void* hashedName, bool checkAlias);
using ItemStackGetItemFn = const void* (*)(const void* stack);
using SynchedGetInt64Fn = std::int64_t (*)(const void* wrapper, std::uint16_t dataId);
using SynchedGetCompoundFn = const void* (*)(const void* wrapper, std::uint16_t dataId);
using CompoundGetCompoundFn = const void* (*)(const void* tag, const char* key, std::size_t keyLen);
using CompoundGetByteFn = std::uint8_t (*)(const void* tag, const char* key, std::size_t keyLen);
using FireworksRocketTickFn = void (*)(void* rocketActor);
using ProjectileOnHitFn = void (*)(void* projComp, void* projectileActor, const void* hitResult);
using GameModeAttackFn = bool (*)(void* gameMode, void* targetActor, std::uint64_t a3, void* a4);
using PlaySoundFn = void (*)(void* levelRendererPlayer, const std::string* soundName, const void* posVec3, std::uint64_t unkFlag, float volume, float pitch);

struct ShaderColorLayout {
    float r = 1.0f;
    float g = 1.0f;
    float b = 1.0f;
    float a = 1.0f;
    std::uint8_t dirty = 1;
};

struct alignas(8) EmptyMeshVariant {
    std::array<std::uint8_t, 24> storage{};
    std::uint32_t index = 0;
    std::uint32_t pad = 0;
};

struct ResolvedSymbols {
    pl::memory::FuncPtr hudCursorRender = nullptr;
    pl::memory::FuncPtr tessellatorVertex = nullptr;
    pl::memory::FuncPtr fireworksRocketTick = nullptr;
    pl::memory::FuncPtr projectileOnHit = nullptr;
    pl::memory::FuncPtr gameModeAttack = nullptr;
    pl::memory::FuncPtr playSound = nullptr;

    GetScreenContextFn getScreenContext = nullptr;
    TessellatorBeginFn tessellatorBegin = nullptr;
    RenderMeshImmediatelyFn renderMeshImmediately = nullptr;
    HitResultGetEntityFn hitResultGetEntity = nullptr;
    ActorGetLevelFn actorGetLevel = nullptr;
    ActorGetUniqueIdFn actorGetUniqueId = nullptr;
    ActorHasTypeFn actorHasType = nullptr;
    ActorGetStatusFlagFn actorGetStatusFlag = nullptr;
    ActorGetArmorFn actorGetArmor = nullptr;
    ActorGetOffhandFn actorGetOffhand = nullptr;
    PlayerIsBlockingFn playerIsBlocking = nullptr;
    ItemStackIsInstanceFn itemStackIsInstance = nullptr;
    ItemStackGetItemFn itemStackGetItem = nullptr;
    SynchedGetInt64Fn synchedGetInt64 = nullptr;
    SynchedGetCompoundFn synchedGetCompound = nullptr;
    CompoundGetCompoundFn compoundGetCompound = nullptr;
    CompoundGetByteFn compoundGetByte = nullptr;

    const void* uiFillColorMaterial = nullptr;
    const void* vanillaElytraName = nullptr;
    const void* vanillaShieldName = nullptr;
};

std::mutex g_installMutex;
std::mutex g_stateMutex;

ResolvedSymbols g_sym{};
AddonStateMachine g_state{};
RuntimeConfig g_config{};
std::atomic<bool> g_effectiveEnabled{false};
std::atomic<bool> g_installed{false};
std::atomic<std::int64_t> g_cachedLocalPlayerUniqueId{0};

bool g_hasPrevFrameTimestamp = false;
std::chrono::steady_clock::time_point g_prevFrameTimestamp{};

pl::memory::HookHandle g_hookHudCursorRender;
pl::memory::HookHandle g_hookTessellatorVertex;
pl::memory::HookHandle g_hookFireworksRocketTick;
pl::memory::HookHandle g_hookProjectileOnHit;
pl::memory::HookHandle g_hookGameModeAttack;
pl::memory::HookHandle g_hookPlaySound;

HudCursorRenderFn g_origHudCursorRender = nullptr;
TessellatorVertexFn g_origTessellatorVertex = nullptr;
FireworksRocketTickFn g_origFireworksRocketTick = nullptr;
ProjectileOnHitFn g_origProjectileOnHit = nullptr;
GameModeAttackFn g_origGameModeAttack = nullptr;
PlaySoundFn g_origPlaySound = nullptr;

struct TlsCursorPassState {
    bool active = false;
    float dx = 0.0f;
    float dy = 0.0f;
    int capturedVertices = 0;
    float minX = 0.0f;
    float minY = 0.0f;
    float maxX = 0.0f;
    float maxY = 0.0f;
};

thread_local TlsCursorPassState g_tlsCursor{};

bool isPlausiblePtr(const void* p) noexcept {
    const auto v = reinterpret_cast<std::uintptr_t>(p);
    return v >= 0x10000U && (v & 0x3U) == 0U;
}

template <typename Fn>
Fn readVtableSlot(const void* obj, std::uintptr_t byteOffset) noexcept {
    if (!isPlausiblePtr(obj)) return nullptr;
    const auto* vtable = *reinterpret_cast<const std::uintptr_t* const*>(obj);
    if (!isPlausiblePtr(vtable)) return nullptr;
    const std::uintptr_t fnAddr = vtable[byteOffset / sizeof(std::uintptr_t)];
    if (fnAddr < 0x10000U) return nullptr;
    return reinterpret_cast<Fn>(fnAddr);
}

std::optional<std::uintptr_t> decodeAdrpAdd(
    std::uintptr_t adrpPc,
    std::uint32_t adrpWord,
    std::uint32_t addWord) noexcept {
    if ((adrpWord & 0x9F000000U) != 0x90000000U) return std::nullopt;
    if ((addWord & 0xFFC00000U) != 0x91000000U) return std::nullopt;
    if ((adrpWord & 0x1FU) != ((addWord >> 5U) & 0x1FU)) return std::nullopt;
    const std::uint32_t immlo = (adrpWord >> 29U) & 0x3U;
    const std::uint32_t immhi = (adrpWord >> 5U) & 0x7FFFFU;
    std::int64_t pageImm = static_cast<std::int64_t>((immhi << 2U) | immlo);
    if ((pageImm & (1LL << 20U)) != 0) pageImm -= (1LL << 21U);
    const std::uintptr_t basePage = adrpPc & ~static_cast<std::uintptr_t>(0xFFFU);
    const std::int64_t targetPage = static_cast<std::int64_t>(basePage) + (pageImm * 4096LL);
    const std::uint32_t imm12 = (addWord >> 10U) & 0xFFFU;
    return static_cast<std::uintptr_t>(targetPage) + static_cast<std::uintptr_t>(imm12);
}

std::optional<std::uintptr_t> decodeBl(std::uintptr_t blPc, std::uint32_t blWord) noexcept {
    if ((blWord & 0xFC000000U) != 0x94000000U) return std::nullopt;
    std::int64_t imm26 = static_cast<std::int64_t>(blWord & 0x03FFFFFFU);
    if ((imm26 & (1LL << 25U)) != 0) imm26 -= (1LL << 26U);
    const std::int64_t dest = static_cast<std::int64_t>(blPc) + (imm26 * 4LL);
    if (dest <= 0) return std::nullopt;
    return static_cast<std::uintptr_t>(dest);
}

const void* decodeAdrpAddAt(std::uintptr_t fnAddr, std::uintptr_t adrpOffsetBytes) noexcept {
    if (fnAddr < 0x10000U) return nullptr;
    const std::uintptr_t pc = fnAddr + adrpOffsetBytes;
    const auto* insns = reinterpret_cast<const std::uint32_t*>(pc);
    const auto decoded = decodeAdrpAdd(pc, insns[0], insns[1]);
    if (!decoded.has_value() || *decoded < 0x10000U) return nullptr;
    return reinterpret_cast<const void*>(*decoded);
}

std::uintptr_t decodeBlAt(std::uintptr_t fnAddr, std::uintptr_t blOffsetBytes) noexcept {
    if (fnAddr < 0x10000U) return 0U;
    const std::uintptr_t pc = fnAddr + blOffsetBytes;
    const std::uint32_t word = *reinterpret_cast<const std::uint32_t*>(pc);
    return decodeBl(pc, word).value_or(0U);
}

std::uintptr_t resolveGuiDataMemberOffset(const void* clientInstance) noexcept {
    const auto fnPtr = readVtableSlot<const std::uint32_t*>(clientInstance, kClientVtGetGuiData);
    if (!isPlausiblePtr(fnPtr)) return kClientDefaultGuiDataOffset;
    for (int i = 0; i < 8; ++i) {
        const std::uint32_t insn = fnPtr[i];
        if ((insn & 0xFFC003E0U) == 0xF9400000U) {
            const std::uint32_t imm12 = (insn >> 10U) & 0xFFFU;
            const std::uintptr_t byteOff = static_cast<std::uintptr_t>(imm12) * 8U;
            if (byteOff >= 0x100U && byteOff <= 0x2000U) return byteOff;
        }
    }
    return kClientDefaultGuiDataOffset;
}

void* getClientGuiData(const void* clientInstance) noexcept {
    if (!isPlausiblePtr(clientInstance)) return nullptr;
    const std::uintptr_t off = resolveGuiDataMemberOffset(clientInstance);
    void* ptr = *reinterpret_cast<void* const*>(
        reinterpret_cast<std::uintptr_t>(clientInstance) + off);
    return isPlausiblePtr(ptr) ? ptr : nullptr;
}

bool callClientBoolSlot(const void* clientInstance, std::uintptr_t vtOff) noexcept {
    using BoolFn = bool (*)(const void*);
    const auto fn = readVtableSlot<BoolFn>(clientInstance, vtOff);
    return fn ? fn(clientInstance) : false;
}

bool isClientInThirdPerson(const void* clientInstance) noexcept {
    using GetObjFn = const void* (*)(const void*);
    using IsThirdFn = bool (*)(const void*);
    const auto getOpts = readVtableSlot<GetObjFn>(clientInstance, kClientVtGetCameraOptions);
    if (!getOpts) return false;
    const void* camOpts = getOpts(clientInstance);
    const auto isThird = readVtableSlot<IsThirdFn>(camOpts, kCameraOptionsVtIsThirdPerson);
    return isThird ? isThird(camOpts) : false;
}

void* getClientLocalPlayer(const void* clientInstance) noexcept {
    using GetPlayerFn = void* (*)(const void*);
    const auto fn = readVtableSlot<GetPlayerFn>(clientInstance, kClientVtGetLocalPlayer);
    if (!fn) return nullptr;
    void* p = fn(clientInstance);
    return isPlausiblePtr(p) ? p : nullptr;
}

std::int64_t readActorUniqueId(const void* actor) noexcept {
    if (!isPlausiblePtr(actor) || !g_sym.actorGetUniqueId) return 0;
    const std::int64_t* idPtr = g_sym.actorGetUniqueId(actor);
    return isPlausiblePtr(idPtr) ? *idPtr : 0;
}

bool isActorLevelClientSide(const void* actor) noexcept {
    if (!isPlausiblePtr(actor) || !g_sym.actorGetLevel) return true;
    void* level = g_sym.actorGetLevel(actor);
    if (!isPlausiblePtr(level)) return true;
    using IsClientSideFn = bool (*)(const void*);
    const auto fn = readVtableSlot<IsClientSideFn>(level, kLevelVtIsClientSide);
    return fn ? fn(level) : true;
}

std::int64_t readProjectileOwnerId(const void* projComp, const void* projectileActor) noexcept {
    if (isPlausiblePtr(projectileActor) && g_sym.synchedGetInt64) {
        const void* synchedWrapper = reinterpret_cast<const void*>(
            reinterpret_cast<std::uintptr_t>(projectileActor) + kActorSynchedDataOffset);
        const std::int64_t syncedOwner = g_sym.synchedGetInt64(synchedWrapper, kDataOwnerId);
        if (syncedOwner != 0 && syncedOwner != -1) return syncedOwner;
    }
    if (isPlausiblePtr(projComp)) {
        const std::int64_t compOwner = *reinterpret_cast<const std::int64_t*>(
            reinterpret_cast<std::uintptr_t>(projComp) + kProjectileCompOwnerIdOffset);
        if (compOwner != 0 && compOwner != -1) return compOwner;
    }
    return 0;
}

bool isPlayerHoldingShield(const void* player) noexcept {
    if (!isPlausiblePtr(player) || !g_sym.itemStackIsInstance || !g_sym.vanillaShieldName) {
        return false;
    }
    if (g_sym.actorGetOffhand) {
        const void* off = g_sym.actorGetOffhand(player);
        if (isPlausiblePtr(off) && g_sym.itemStackIsInstance(off, g_sym.vanillaShieldName, false)) {
            return true;
        }
    }
    using GetCarriedFn = const void* (*)(const void*);
    const auto getCarried = readVtableSlot<GetCarriedFn>(player, kActorVtGetCarriedItem);
    if (getCarried) {
        const void* mainStack = getCarried(player);
        if (isPlausiblePtr(mainStack) &&
            g_sym.itemStackIsInstance(mainStack, g_sym.vanillaShieldName, false)) {
            return true;
        }
    }
    return false;
}

bool isTargetPlayerUsingShield(const void* targetPlayer) noexcept {
    if (!isPlausiblePtr(targetPlayer) || !g_sym.actorGetStatusFlag) return false;
    if (!g_sym.actorGetStatusFlag(targetPlayer, kActorFlagBlocking)) return false;
    if (g_sym.playerIsBlocking && g_sym.playerIsBlocking(targetPlayer)) return true;
    return isPlayerHoldingShield(targetPlayer);
}

bool isPlayerMainhandAxe(const void* player) noexcept {
    if (!isPlausiblePtr(player) || !g_sym.itemStackGetItem) return false;
    using GetCarriedFn = const void* (*)(const void*);
    const auto getCarried = readVtableSlot<GetCarriedFn>(player, kActorVtGetCarriedItem);
    if (!getCarried) return false;
    const void* mainStack = getCarried(player);
    if (!isPlausiblePtr(mainStack)) return false;
    const void* item = g_sym.itemStackGetItem(mainStack);
    if (!isPlausiblePtr(item)) return false;
    const auto* fullName = reinterpret_cast<const std::string*>(
        reinterpret_cast<std::uintptr_t>(item) + kItemFullNameStrOffset);
    if (fullName->size() > 128U) return false;
    return isAxeIdentifier(*fullName);
}

bool isWearingElytra(const void* localPlayer) noexcept {
    if (!isPlausiblePtr(localPlayer) || !g_sym.actorGetArmor ||
        !g_sym.itemStackIsInstance || !g_sym.vanillaElytraName) {
        return false;
    }
    const void* chest = g_sym.actorGetArmor(localPlayer, kArmorSlotTorso);
    if (!isPlausiblePtr(chest)) return false;
    return g_sym.itemStackIsInstance(chest, g_sym.vanillaElytraName, false);
}

void* getCrosshairTargetEntity(const void* localPlayer) noexcept {
    if (!isPlausiblePtr(localPlayer) || !g_sym.actorGetLevel || !g_sym.hitResultGetEntity) {
        return nullptr;
    }
    void* level = g_sym.actorGetLevel(localPlayer);
    if (!isPlausiblePtr(level)) return nullptr;
    using GetHitResultFn = const void* (*)(void*);
    const auto getHitResult = readVtableSlot<GetHitResultFn>(level, kLevelVtGetHitResult);
    if (!getHitResult) return nullptr;
    const void* hr = getHitResult(level);
    if (!isPlausiblePtr(hr)) return nullptr;
    const std::int32_t hitType = *reinterpret_cast<const std::int32_t*>(
        reinterpret_cast<std::uintptr_t>(hr) + kHitResultTypeOffset);
    if (hitType != kHitResultTypeEntity) return nullptr;
    void* entity = g_sym.hitResultGetEntity(hr);
    if (!isPlausiblePtr(entity) || entity == localPlayer) return nullptr;
    return entity;
}

bool matchesEntityIndicatorFilter(const void* entity, const RuntimeConfig& cfg) noexcept {
    if (!isPlausiblePtr(entity) || !g_sym.actorHasType) return false;
    if (g_sym.actorHasType(entity, kActorTypePlayer)) return true;
    if (!cfg.playersOnly && g_sym.actorHasType(entity, kActorTypeMob)) return true;
    return false;
}

float estimateClientRocketLifetimeTicks(const void* synchedWrapper) noexcept {
    if (!isPlausiblePtr(synchedWrapper) ||
        !g_sym.synchedGetCompound || !g_sym.compoundGetCompound || !g_sym.compoundGetByte) {
        return 15.5f;
    }
    const void* rootTag = g_sym.synchedGetCompound(synchedWrapper, kDataDisplayItemCompound);
    if (!isPlausiblePtr(rootTag)) return 15.5f;
    const void* fwTag = g_sym.compoundGetCompound(rootTag, "Fireworks", 9U);
    if (!isPlausiblePtr(fwTag)) return 15.5f;
    const auto flightSigned = static_cast<std::int8_t>(g_sym.compoundGetByte(fwTag, "Flight", 6U));
    const int clampedFlight = std::clamp(static_cast<int>(flightSigned), 0, 5);
    return 10.0f + 10.0f * static_cast<float>(clampedFlight) + 5.5f;
}

void renderPixelGridMesh(
    void* screenCtx,
    void* guiData,
    const PixelGrid15& grid,
    float baseX,
    float baseY,
    float cellW,
    float cellH,
    const RuntimeConfig& cfg) noexcept {
    if (!isPlausiblePtr(screenCtx) || !isPlausiblePtr(guiData) ||
        !g_sym.tessellatorBegin || !g_origTessellatorVertex || !g_sym.renderMeshImmediately) {
        return;
    }
    const std::size_t pixelCount = grid.activePixelCount();
    if (pixelCount == 0U) return;

    void* tess = *reinterpret_cast<void**>(
        reinterpret_cast<std::uintptr_t>(screenCtx) + kScreenCtxTessellatorOffset);
    if (!isPlausiblePtr(tess)) return;

    const void* material = cfg.dynamicColor
        ? reinterpret_cast<const void*>(
              reinterpret_cast<std::uintptr_t>(guiData) + kGuiDataInvertMatOffset)
        : g_sym.uiFillColorMaterial;
    if (!isPlausiblePtr(material)) return;

    auto* shaderColor = *reinterpret_cast<ShaderColorLayout**>(
        reinterpret_cast<std::uintptr_t>(screenCtx) + kScreenCtxShaderColorOffset);
    if (!isPlausiblePtr(shaderColor)) return;

    const ShaderColorLayout savedColor = *shaderColor;
    if (cfg.dynamicColor) {
        shaderColor->r = 1.0f;
        shaderColor->g = 1.0f;
        shaderColor->b = 1.0f;
        shaderColor->a = 1.0f;
    } else {
        shaderColor->r = static_cast<float>((cfg.color >> 16U) & 0xFFU) / 255.0f;
        shaderColor->g = static_cast<float>((cfg.color >> 8U) & 0xFFU) / 255.0f;
        shaderColor->b = static_cast<float>(cfg.color & 0xFFU) / 255.0f;
        shaderColor->a = static_cast<float>((cfg.color >> 24U) & 0xFFU) / 255.0f;
    }
    shaderColor->dirty = 1;

    g_sym.tessellatorBegin(tess, 0, static_cast<int>(pixelCount * 4U), false);
    for (int py = 0; py < PixelGrid15::kSize; ++py) {
        const std::uint16_t rowBits = grid.rows[static_cast<std::size_t>(py)];
        if (rowBits == 0U) continue;
        const float y0 = baseY + static_cast<float>(py) * cellH;
        const float y1 = y0 + cellH;
        for (int px = 0; px < PixelGrid15::kSize; ++px) {
            if ((rowBits & static_cast<std::uint16_t>(1U << px)) == 0U) continue;
            const float x0 = baseX + static_cast<float>(px) * cellW;
            const float x1 = x0 + cellW;
            g_origTessellatorVertex(tess, x0, y1, 0.0f);
            g_origTessellatorVertex(tess, x1, y1, 0.0f);
            g_origTessellatorVertex(tess, x1, y0, 0.0f);
            g_origTessellatorVertex(tess, x0, y0, 0.0f);
        }
    }

    EmptyMeshVariant emptyVar{};
    g_sym.renderMeshImmediately(screenCtx, tess, material, &emptyVar);

    *shaderColor = savedColor;
    shaderColor->dirty = 1;
}

void detourTessellatorVertex(void* tess, float x, float y, float z) {
    if (g_tlsCursor.active) {
        x += g_tlsCursor.dx;
        y += g_tlsCursor.dy;
        if (g_tlsCursor.capturedVertices < 4) {
            if (g_tlsCursor.capturedVertices == 0) {
                g_tlsCursor.minX = x;
                g_tlsCursor.maxX = x;
                g_tlsCursor.minY = y;
                g_tlsCursor.maxY = y;
            } else {
                g_tlsCursor.minX = std::min(g_tlsCursor.minX, x);
                g_tlsCursor.maxX = std::max(g_tlsCursor.maxX, x);
                g_tlsCursor.minY = std::min(g_tlsCursor.minY, y);
                g_tlsCursor.maxY = std::max(g_tlsCursor.maxY, y);
            }
            ++g_tlsCursor.capturedVertices;
        }
    }
    g_origTessellatorVertex(tess, x, y, z);
}

void detourFireworksRocketTick(void* rocketActor) {
    g_origFireworksRocketTick(rocketActor);

    if (!g_effectiveEnabled.load(std::memory_order_relaxed) || !isPlausiblePtr(rocketActor) ||
        !g_sym.synchedGetInt64) {
        return;
    }
    const std::int64_t localId = g_cachedLocalPlayerUniqueId.load(std::memory_order_relaxed);
    if (localId == 0) return;

    const void* synchedWrapper = reinterpret_cast<const void*>(
        reinterpret_cast<std::uintptr_t>(rocketActor) + kActorSynchedDataOffset);
    const std::int64_t attachedId = g_sym.synchedGetInt64(synchedWrapper, kDataAttachedToTarget);
    if (attachedId != localId) return;

    const int life = *reinterpret_cast<const std::int32_t*>(
        reinterpret_cast<std::uintptr_t>(rocketActor) + kRocketLifeOffset);
    const int serverLifeTime = *reinterpret_cast<const std::int32_t*>(
        reinterpret_cast<std::uintptr_t>(rocketActor) + kRocketLifeTimeOffset);

    const bool isClientSide = isActorLevelClientSide(rocketActor);
    const bool exactServer = !isClientSide && (serverLifeTime > 0);
    const float totalLifetime = exactServer
        ? static_cast<float>(serverLifeTime + 1)
        : estimateClientRocketLifetimeTicks(synchedWrapper);

    const std::int64_t rocketUid = readActorUniqueId(rocketActor);
    const std::uint64_t rocketKey = (rocketUid != 0)
        ? ((static_cast<std::uint64_t>(rocketUid) << 1U) | (isClientSide ? 1ULL : 0ULL))
        : ((static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(rocketActor)) << 1U) |
           (isClientSide ? 1ULL : 0ULL));

    std::lock_guard<std::mutex> lock(g_stateMutex);
    g_state.onRocketBoostTick(rocketKey, life, totalLifetime, exactServer);
}

void detourProjectileOnHit(void* projComp, void* projectileActor, const void* hitResult) {
    bool shouldTriggerHitmarker = false;
    if (g_effectiveEnabled.load(std::memory_order_relaxed) &&
        isPlausiblePtr(projComp) && isPlausiblePtr(projectileActor) &&
        isPlausiblePtr(hitResult) && g_sym.hitResultGetEntity && g_sym.actorHasType) {
        const std::int64_t localId = g_cachedLocalPlayerUniqueId.load(std::memory_order_relaxed);
        if (localId != 0) {
            const std::int32_t hitType = *reinterpret_cast<const std::int32_t*>(
                reinterpret_cast<std::uintptr_t>(hitResult) + kHitResultTypeOffset);
            if (hitType == kHitResultTypeEntity) {
                void* hitEntity = g_sym.hitResultGetEntity(hitResult);
                if (isPlausiblePtr(hitEntity) && hitEntity != projectileActor) {
                    const std::int64_t hitId = readActorUniqueId(hitEntity);
                    if (hitId != localId &&
                        readProjectileOwnerId(projComp, projectileActor) == localId) {
                        shouldTriggerHitmarker =
                            g_sym.actorHasType(hitEntity, kActorTypeMob) ||
                            g_sym.actorHasType(hitEntity, kActorTypePlayer);
                    }
                }
            }
        }
    }

    g_origProjectileOnHit(projComp, projectileActor, hitResult);

    if (shouldTriggerHitmarker) {
        std::lock_guard<std::mutex> lock(g_stateMutex);
        g_state.onLocalProjectileHitEntity(true, g_config);
    }
}

bool detourGameModeAttack(void* gameMode, void* targetActor, std::uint64_t a3, void* a4) {
    bool targetIsPlayer = false;
    bool targetIsMob = false;
    bool targetWasBlocking = false;
    bool usedAxe = false;
    std::int64_t targetId = 0;
    bool isLocalAttacker = false;

    if (g_effectiveEnabled.load(std::memory_order_relaxed) &&
        isPlausiblePtr(gameMode) && isPlausiblePtr(targetActor)) {
        const std::int64_t localId = g_cachedLocalPlayerUniqueId.load(std::memory_order_relaxed);
        const void* gmPlayer = *reinterpret_cast<const void* const*>(
            reinterpret_cast<std::uintptr_t>(gameMode) + kGameModePlayerOffset);
        if (localId != 0 && isPlausiblePtr(gmPlayer) && readActorUniqueId(gmPlayer) == localId) {
            isLocalAttacker = true;
            if (g_sym.actorHasType) {
                targetIsPlayer = g_sym.actorHasType(targetActor, kActorTypePlayer);
                targetIsMob = g_sym.actorHasType(targetActor, kActorTypeMob);
            }
            if (targetIsPlayer) {
                targetId = readActorUniqueId(targetActor);
                targetWasBlocking = isTargetPlayerUsingShield(targetActor);
                usedAxe = isPlayerMainhandAxe(gmPlayer);
            }
        }
    }

    const bool res = g_origGameModeAttack(gameMode, targetActor, a3, a4);

    if (isLocalAttacker) {
        std::lock_guard<std::mutex> lock(g_stateMutex);
        g_state.onLocalAttackEntity(
            targetId, targetIsPlayer, targetIsMob, targetWasBlocking, usedAxe, g_config);
    }
    return res;
}

void detourPlaySound(
    void* levelRendererPlayer,
    const std::string* soundName,
    const void* posVec3,
    std::uint64_t unkFlag,
    float volume,
    float pitch) {
    g_origPlaySound(levelRendererPlayer, soundName, posVec3, unkFlag, volume, pitch);

    if (!g_effectiveEnabled.load(std::memory_order_relaxed) || !isPlausiblePtr(soundName)) {
        return;
    }
    if (soundName->size() > 128U) return;

    std::lock_guard<std::mutex> lock(g_stateMutex);
    g_state.onWorldSound(*soundName, volume, pitch, g_config);
}

void detourHudCursorRender(
    void* self,
    void* uiRenderCtx,
    void* clientInstance,
    void* uiControl,
    std::uint64_t pass) {
    if (!g_effectiveEnabled.load(std::memory_order_relaxed) ||
        !isPlausiblePtr(uiRenderCtx) || !isPlausiblePtr(clientInstance)) {
        g_origHudCursorRender(self, uiRenderCtx, clientInstance, uiControl, pass);
        return;
    }

    void* localPlayer = getClientLocalPlayer(clientInstance);
    const std::int64_t localUniqueId = readActorUniqueId(localPlayer);
    if (localUniqueId != 0) {
        g_cachedLocalPlayerUniqueId.store(localUniqueId, std::memory_order_relaxed);
    }

    void* guiData = getClientGuiData(clientInstance);

    RuntimeConfig cfgSnapshot{};
    const auto now = std::chrono::steady_clock::now();
    {
        std::lock_guard<std::mutex> lock(g_stateMutex);
        cfgSnapshot = g_config;
        double dtMs = 0.0;
        if (g_hasPrevFrameTimestamp) {
            dtMs = std::chrono::duration<double, std::milli>(now - g_prevFrameTimestamp).count();
        }
        g_prevFrameTimestamp = now;
        g_hasPrevFrameTimestamp = true;
        g_state.advanceByMilliseconds(dtMs);
    }

    if (!cfgSnapshot.enabled || !isPlausiblePtr(guiData) || !isPlausiblePtr(localPlayer)) {
        g_origHudCursorRender(self, uiRenderCtx, clientInstance, uiControl, pass);
        return;
    }

    const float* physVec = reinterpret_cast<const float*>(
        reinterpret_cast<std::uintptr_t>(guiData) + kGuiDataPhysSizeOffset);
    const float* guiVec = reinterpret_cast<const float*>(
        reinterpret_cast<std::uintptr_t>(guiData) + kGuiDataScaledSizeOffset);
    const float guiScale = *reinterpret_cast<const float*>(
        reinterpret_cast<std::uintptr_t>(guiData) + kGuiDataScaleOffset);

    const CrosshairPlacement placement = computeCrosshairPlacement(
        physVec[0], physVec[1], guiVec[0], guiVec[1], guiScale, cfgSnapshot.centerCrosshair);

    const bool inMenuOrHidden =
        callClientBoolSlot(clientInstance, kClientVtIsShowingMenu) ||
        callClientBoolSlot(clientInstance, kClientVtIsHudHidden);
    const bool thirdPerson = isClientInThirdPerson(clientInstance);
    const bool allowAddons = !inMenuOrHidden && !thirdPerson;

    bool showEntityIndicator = false;
    bool showShieldIndicator = false;
    bool showElytra = false;
    bool hitmarkerNow = false;
    bool shieldBreakNow = false;
    int shieldBreakFrame = 0;
    bool rocketNow = false;
    float rocketProg = 0.0f;

    if (allowAddons) {
        void* targetEntity = getCrosshairTargetEntity(localPlayer);
        if (isPlausiblePtr(targetEntity)) {
            if (cfgSnapshot.entityIndicator &&
                matchesEntityIndicatorFilter(targetEntity, cfgSnapshot)) {
                showEntityIndicator = true;
            }
            if (g_sym.actorHasType && g_sym.actorHasType(targetEntity, kActorTypePlayer)) {
                const bool blockingNow = isTargetPlayerUsingShield(targetEntity);
                const bool damagedFlag = g_sym.actorGetStatusFlag
                    ? g_sym.actorGetStatusFlag(targetEntity, kActorFlagBlockedDamagedShield)
                    : false;
                const std::int64_t targetUid = readActorUniqueId(targetEntity);
                {
                    std::lock_guard<std::mutex> lock(g_stateMutex);
                    g_state.observePlayerShieldFlags(targetUid, blockingNow, damagedFlag, cfgSnapshot);
                }
                if (cfgSnapshot.shieldIndicator && blockingNow) {
                    showShieldIndicator = true;
                }
            }
        }

        const bool wearingElytra = isWearingElytra(localPlayer);
        showElytra = cfgSnapshot.elytraIndicator && wearingElytra;

        {
            std::lock_guard<std::mutex> lock(g_stateMutex);
            hitmarkerNow =
                (cfgSnapshot.hitmarker || cfgSnapshot.meleeHitmarker) && g_state.isHitmarkerActive();
            shieldBreakNow = cfgSnapshot.shieldIndicator && g_state.isShieldBreakActive();
            shieldBreakFrame = g_state.currentShieldBreakFrame();
            rocketNow = cfgSnapshot.rocketIndicator && wearingElytra && g_state.isRocketBoostActive();
            rocketProg = g_state.rocketBoostProgress();
        }
    }

    g_tlsCursor = TlsCursorPassState{};
    g_tlsCursor.active = true;
    g_tlsCursor.dx = cfgSnapshot.centerCrosshair ? placement.centerDeltaX : 0.0f;
    g_tlsCursor.dy = cfgSnapshot.centerCrosshair ? placement.centerDeltaY : 0.0f;

    g_origHudCursorRender(self, uiRenderCtx, clientInstance, uiControl, pass);
    g_tlsCursor.active = false;

    if (!allowAddons || g_tlsCursor.capturedVertices < 4) {
        return;
    }

    void* screenCtx = g_sym.getScreenContext ? g_sym.getScreenContext(uiRenderCtx) : nullptr;
    if (!isPlausiblePtr(screenCtx)) return;

    const float quadW = g_tlsCursor.maxX - g_tlsCursor.minX;
    const float quadH = g_tlsCursor.maxY - g_tlsCursor.minY;
    const float baseCellW = (quadW >= 4.0f && quadW <= 64.0f) ? (quadW / 16.0f) : 1.0f;
    const float baseCellH = (quadH >= 4.0f && quadH <= 64.0f) ? (quadH / 16.0f) : 1.0f;
    const float userScale = std::clamp(cfgSnapshot.scale, 0.5f, 4.0f);
    const float cellW = baseCellW * userScale;
    const float cellH = baseCellH * userScale;
    const float centerX = g_tlsCursor.minX + 7.5f * baseCellW;
    const float centerY = g_tlsCursor.minY + 7.5f * baseCellH;
    const float gx = centerX - 7.5f * cellW + static_cast<float>(cfgSnapshot.offsetX);
    const float gy = centerY - 7.5f * cellH + static_cast<float>(cfgSnapshot.offsetY);

    if (showEntityIndicator) {
        renderPixelGridMesh(screenCtx, guiData, kEntityIndicator, gx, gy, cellW, cellH, cfgSnapshot);
    }
    if (hitmarkerNow) {
        renderPixelGridMesh(screenCtx, guiData, kHitmarker, gx, gy, cellW, cellH, cfgSnapshot);
    }
    if (showElytra) {
        renderPixelGridMesh(
            screenCtx, guiData, kElytra,
            gx, gy + RuntimeConfig::kElytraOffsetY * cellH, cellW, cellH, cfgSnapshot);
    }
    if (rocketNow) {
        const PixelGrid15 croppedRocket = cropHorizontalProgress(kRocket, rocketProg);
        renderPixelGridMesh(
            screenCtx, guiData, croppedRocket,
            gx, gy + RuntimeConfig::kRocketOffsetY * cellH, cellW, cellH, cfgSnapshot);
    }
    if (shieldBreakNow) {
        const auto idx = static_cast<std::size_t>(std::clamp(shieldBreakFrame, 0, 4));
        renderPixelGridMesh(
            screenCtx, guiData, kShieldBreakFrames[idx],
            gx, gy + RuntimeConfig::kShieldOffsetY * cellH, cellW, cellH, cfgSnapshot);
    } else if (showShieldIndicator) {
        renderPixelGridMesh(
            screenCtx, guiData, kShieldIndicator,
            gx, gy + RuntimeConfig::kShieldOffsetY * cellH, cellW, cellH, cfgSnapshot);
    }
}

void rollbackHooks() noexcept {
    g_hookPlaySound.reset();
    g_hookGameModeAttack.reset();
    g_hookProjectileOnHit.reset();
    g_hookFireworksRocketTick.reset();
    g_hookTessellatorVertex.reset();
    g_hookHudCursorRender.reset();
}

#endif // defined(__aarch64__)

} // namespace

SoundTriggerKind classifyWorldSound(
    std::string_view soundName,
    float volume,
    float pitch) noexcept {
    (void)pitch;
    if (soundName.empty()) return SoundTriggerKind::None;
    if (asciiEqualsIgnoreCase(soundName, "random.orb")) {
        return (volume >= 0.20f) ? SoundTriggerKind::ArrowHitConfirm : SoundTriggerKind::None;
    }
    if (asciiEqualsIgnoreCase(soundName, "random.break") ||
        asciiEqualsIgnoreCase(soundName, "item.break")) {
        return SoundTriggerKind::ItemBreakGeneric;
    }
    if (asciiEqualsIgnoreCase(soundName, "random.successful_hit") ||
        asciiEqualsIgnoreCase(soundName, "entity.arrow.hit_player") ||
        asciiContainsIgnoreCase(soundName, "successful_hit") ||
        asciiContainsIgnoreCase(soundName, "arrow.hit_player")) {
        return SoundTriggerKind::ArrowHitConfirm;
    }
    if (asciiEqualsIgnoreCase(soundName, "item.shield.break") ||
        asciiEqualsIgnoreCase(soundName, "entity.shield.break") ||
        asciiContainsIgnoreCase(soundName, "shield.break")) {
        return SoundTriggerKind::ShieldBreakDirect;
    }
    return SoundTriggerKind::None;
}

bool isAxeIdentifier(std::string_view itemName) noexcept {
    if (itemName.empty()) return false;
    if (asciiContainsIgnoreCase(itemName, "pickaxe")) return false;
    return asciiEqualsIgnoreCase(itemName, "axe") ||
           asciiEndsWithIgnoreCase(itemName, "_axe") ||
           asciiEndsWithIgnoreCase(itemName, ":axe");
}

bool installHooks(Diagnostics& diagnostics) noexcept {
#if !defined(__aarch64__)
    (void)diagnostics;
    return false;
#else
    std::lock_guard<std::mutex> lock(g_installMutex);
    if (g_installed.load(std::memory_order_acquire)) {
        return true;
    }

    try {
        const auto base = exactEngineBase();
        const auto read = exactEngineRead();

        constexpr std::size_t kCount = sizeof(kSpecs) / sizeof(kSpecs[0]);
        std::array<std::uintptr_t, kCount> addrs{};
        std::vector<std::string> fallbackPatterns;
        std::vector<std::size_t> fallbackIndices;

        for (std::size_t i = 0; i < kCount; ++i) {
            if (base && read && matchesVerifiedSignature(base + kSpecs[i].rva, kSpecs[i].sig, read)) {
                addrs[i] = base + kSpecs[i].rva;
            } else {
                fallbackPatterns.emplace_back(kSpecs[i].sig);
                fallbackIndices.push_back(i);
            }
        }

        if (!fallbackPatterns.empty()) {
            const auto resolved = pl::memory::resolveSignatures(fallbackPatterns, kMinecraftModule);
            for (std::size_t idx : fallbackIndices) {
                const auto it = resolved.find(std::string(kSpecs[idx].sig));
                if (it != resolved.end()) {
                    addrs[idx] = it->second;
                }
            }
        }

        for (std::size_t i = 0; i < kCount; ++i) {
            if (!addrs[i]) {
                diagnostics.record(Severity::Error, "CROSSHAIR_SIG_MISSING",
                    std::string("Aim Indicator missing symbol: ") + kSpecs[i].label);
                return false;
            }
        }

        const void* fillMat = decodeAdrpAddAt(addrs[1], 0xB0U);
        const void* elytraName = decodeAdrpAddAt(addrs[14], 0x30U);
        const void* shieldName = decodeAdrpAddAt(addrs[13], 0x58U);
        const std::uintptr_t addrCompoundGetCompound = decodeBlAt(addrs[20], 0x2B0U);

        if (!fillMat || !elytraName || !shieldName || !addrCompoundGetCompound) {
            diagnostics.record(Severity::Error, "CROSSHAIR_DECODE_FAILED",
                "Aim Indicator instruction decode failed on current engine image.");
            return false;
        }

        g_sym.hudCursorRender = reinterpret_cast<pl::memory::FuncPtr>(addrs[0]);
        g_sym.tessellatorVertex = reinterpret_cast<pl::memory::FuncPtr>(addrs[4]);
        g_sym.fireworksRocketTick = reinterpret_cast<pl::memory::FuncPtr>(addrs[20]);
        g_sym.projectileOnHit = reinterpret_cast<pl::memory::FuncPtr>(addrs[21]);
        g_sym.gameModeAttack = reinterpret_cast<pl::memory::FuncPtr>(addrs[22]);
        g_sym.playSound = reinterpret_cast<pl::memory::FuncPtr>(addrs[23]);

        g_sym.getScreenContext = reinterpret_cast<GetScreenContextFn>(addrs[2]);
        g_sym.tessellatorBegin = reinterpret_cast<TessellatorBeginFn>(addrs[3]);
        g_sym.renderMeshImmediately = reinterpret_cast<RenderMeshImmediatelyFn>(addrs[5]);
        g_sym.hitResultGetEntity = reinterpret_cast<HitResultGetEntityFn>(addrs[6]);
        g_sym.actorGetLevel = reinterpret_cast<ActorGetLevelFn>(addrs[7]);
        g_sym.actorGetUniqueId = reinterpret_cast<ActorGetUniqueIdFn>(addrs[8]);
        g_sym.actorHasType = reinterpret_cast<ActorHasTypeFn>(addrs[9]);
        g_sym.actorGetStatusFlag = reinterpret_cast<ActorGetStatusFlagFn>(addrs[10]);
        g_sym.actorGetArmor = reinterpret_cast<ActorGetArmorFn>(addrs[11]);
        g_sym.actorGetOffhand = reinterpret_cast<ActorGetOffhandFn>(addrs[12]);
        g_sym.playerIsBlocking = reinterpret_cast<PlayerIsBlockingFn>(addrs[13]);
        g_sym.itemStackIsInstance = reinterpret_cast<ItemStackIsInstanceFn>(addrs[15]);
        g_sym.itemStackGetItem = reinterpret_cast<ItemStackGetItemFn>(addrs[16]);
        g_sym.synchedGetInt64 = reinterpret_cast<SynchedGetInt64Fn>(addrs[17]);
        g_sym.synchedGetCompound = reinterpret_cast<SynchedGetCompoundFn>(addrs[18]);
        g_sym.compoundGetCompound = reinterpret_cast<CompoundGetCompoundFn>(addrCompoundGetCompound);
        g_sym.compoundGetByte = reinterpret_cast<CompoundGetByteFn>(addrs[19]);

        g_sym.uiFillColorMaterial = fillMat;
        g_sym.vanillaElytraName = elytraName;
        g_sym.vanillaShieldName = shieldName;

        auto installOne = [&](pl::memory::FuncPtr target, pl::memory::FuncPtr detour,
                              void** outOrig, pl::memory::HookHandle& outHandle) -> bool {
            pl::memory::FuncPtr orig = nullptr;
            pl::memory::HookHandle handle(target, detour, &orig, pl::memory::HookPriority::Normal);
            if (!handle.installed() || orig == nullptr) return false;
            *outOrig = reinterpret_cast<void*>(orig);
            outHandle = std::move(handle);
            return true;
        };

        if (!installOne(g_sym.tessellatorVertex,
                reinterpret_cast<pl::memory::FuncPtr>(&detourTessellatorVertex),
                reinterpret_cast<void**>(&g_origTessellatorVertex), g_hookTessellatorVertex) ||
            !installOne(g_sym.fireworksRocketTick,
                reinterpret_cast<pl::memory::FuncPtr>(&detourFireworksRocketTick),
                reinterpret_cast<void**>(&g_origFireworksRocketTick), g_hookFireworksRocketTick) ||
            !installOne(g_sym.projectileOnHit,
                reinterpret_cast<pl::memory::FuncPtr>(&detourProjectileOnHit),
                reinterpret_cast<void**>(&g_origProjectileOnHit), g_hookProjectileOnHit) ||
            !installOne(g_sym.gameModeAttack,
                reinterpret_cast<pl::memory::FuncPtr>(&detourGameModeAttack),
                reinterpret_cast<void**>(&g_origGameModeAttack), g_hookGameModeAttack) ||
            !installOne(g_sym.playSound,
                reinterpret_cast<pl::memory::FuncPtr>(&detourPlaySound),
                reinterpret_cast<void**>(&g_origPlaySound), g_hookPlaySound) ||
            !installOne(g_sym.hudCursorRender,
                reinterpret_cast<pl::memory::FuncPtr>(&detourHudCursorRender),
                reinterpret_cast<void**>(&g_origHudCursorRender), g_hookHudCursorRender)) {
            rollbackHooks();
            diagnostics.record(Severity::Error, "CROSSHAIR_HOOK_FAILED",
                "Aim Indicator failed to install one or more native hooks.");
            return false;
        }

        g_installed.store(true, std::memory_order_release);
        diagnostics.record(Severity::Info, "CROSSHAIR_HOOKS_ATTACHED",
            "Aim Indicator (Crosshair Addons) hooks attached cleanly.");
        return true;
    } catch (...) {
        rollbackHooks();
        diagnostics.record(Severity::Error, "CROSSHAIR_HOOK_EXCEPTION",
            "Aim Indicator caught an exception while attaching hooks.");
        return false;
    }
#endif
}

void applySettings(bool moduleEnabled, const CrosshairSettings& settings) noexcept {
#if !defined(__aarch64__)
    (void)moduleEnabled;
    (void)settings;
#else
    RuntimeConfig next{};
    next.enabled = moduleEnabled;
    next.entityIndicator = settings.entityIndicator;
    next.playersOnly = settings.playersOnly;
    next.hitmarker = settings.hitmarker;
    next.meleeHitmarker = settings.meleeHitmarker;
    next.elytraIndicator = settings.elytraIndicator;
    next.rocketIndicator = settings.rocketIndicator;
    next.shieldIndicator = settings.shieldIndicator;
    next.centerCrosshair = settings.centerCrosshair;
    next.dynamicColor = settings.dynamicColor;
    next.color = settings.color;
    next.scale = std::clamp(settings.scale, 0.5f, 4.0f);
    next.offsetX = std::clamp(settings.offsetX, -64, 64);
    next.offsetY = std::clamp(settings.offsetY, -64, 64);
    {
        std::lock_guard<std::mutex> lock(g_stateMutex);
        g_config = next;
    }
    g_effectiveEnabled.store(moduleEnabled, std::memory_order_release);
#endif
}

bool isInstalled() noexcept {
#if !defined(__aarch64__)
    return false;
#else
    return g_installed.load(std::memory_order_acquire);
#endif
}

} // namespace evenbetter::crosshair
