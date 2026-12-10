#include "SmoothHudModule.hpp"

#include "Core.hpp"
#include "ExactEngineSites.hpp"
#include "VerifiedSites.hpp"

#include <pl/memory/Hook.hpp>
#include <pl/memory/Signature.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <string_view>

namespace evenbetter::smoothhud {

void HotbarAnimator::reset() noexcept {
    mInitialized = false;
    mAnchorId = 0;
    mAnchorX = 0.0f;
    mAnchorW = 0.0f;
    mCurrentX = 0.0f;
}

float HotbarAnimator::step(
    float targetX,
    std::uintptr_t layoutAnchorId,
    float anchorX,
    float anchorW,
    float dtSec,
    int speed) noexcept {
    if (!std::isfinite(targetX) || !std::isfinite(anchorX) || !std::isfinite(anchorW)) {
        reset();
        return targetX;
    }

    const bool layoutChanged =
        !mInitialized ||
        (layoutAnchorId != mAnchorId) ||
        (std::fabs(anchorX - mAnchorX) > kLayoutToleranceUi) ||
        (std::fabs(anchorW - mAnchorW) > kLayoutToleranceUi) ||
        (!std::isfinite(dtSec)) ||
        (dtSec > kHudGapResetSec);

    mAnchorId = layoutAnchorId;
    mAnchorX = anchorX;
    mAnchorW = anchorW;

    if (layoutChanged) {
        mInitialized = true;
        mCurrentX = targetX;
        return mCurrentX;
    }

    const float clampedDt = std::clamp(dtSec, 0.0f, kMaxFrameStepSec);
    const int clampedSpeed = std::clamp(speed, kMinSpeed, kMaxSpeed);
    const float deltaX = targetX - mCurrentX;

    if (std::fabs(deltaX) <= kSnapThresholdUi) {
        mCurrentX = targetX;
        return mCurrentX;
    }

    const float alpha = std::clamp(
        1.0f - std::exp(-static_cast<float>(clampedSpeed) * clampedDt),
        0.0f,
        1.0f);
    mCurrentX += deltaX * alpha;

    if (std::fabs(targetX - mCurrentX) <= kSnapThresholdUi) {
        mCurrentX = targetX;
    }
    return mCurrentX;
}

namespace {

#if defined(__aarch64__)

inline constexpr const char* kMinecraftModule = "libminecraftpe.so";

inline constexpr std::uintptr_t kRvaSpriteRender = 0x8d70f8cU;
inline constexpr std::string_view kSigSpriteRender =
    "EF 3B B6 6D ED 33 01 6D EB 2B 02 6D E9 23 03 6D FD 7B 04 A9 FC 6F 05 A9 FA 67 06 A9 F8 5F 07 A9 F6 57 08 A9 F4 4F 09 A9 FD 03 01 91 FF 43 09 D1 57 D0 3B D5 F4 03 00 AA F3 03 01 AA E8 16 40 F9";

inline constexpr std::uintptr_t kRvaUiSetCachedPos = 0x8d87838U;
inline constexpr std::string_view kSigUiSetCachedPos =
    "FF 83 01 D1 E9 23 02 6D FD 7B 03 A9 F6 57 04 A9 F4 4F 05 A9 FD C3 00 91 56 D0 3B D5 08 E4 00 2F F3 03 00 AA C8 16 40 F9 E8 0F 00 F9 00 44 40 F9 20 03 00 B4 ? ? ? ? 09 E4 00 2F E0 0B 00 F9";

constexpr std::size_t kSpriteOwnerOff = 0x08;
constexpr std::size_t kUiCachedPosOff = 0x10;
constexpr std::size_t kUiFlagsOff = 0x18;
constexpr std::size_t kUiNameOff = 0x20;
constexpr std::size_t kUiParentRelPosOff = 0x38;
constexpr std::size_t kUiSizeOff = 0x40;
constexpr std::size_t kUiParentWeakOff = 0x80;

inline constexpr std::string_view kSelectorControlName = "hotbar_slot_selected_image";
static_assert(kSelectorControlName.size() == 26);

struct UiVec2 {
    float x;
    float y;
};
static_assert(sizeof(UiVec2) == 8);

using HookSpriteRenderFn = void (*)(void* self, void* uiRenderCtx);
using FnUiSetCachedPosition = void (*)(void* uiControl);

std::mutex g_lifecycleMutex;
std::atomic<bool> g_installed{false};
std::atomic<bool> g_effectiveEnabled{false};
std::atomic<int> g_speed{HotbarAnimator::kDefaultSpeed};

pl::memory::HookHandle g_spriteHook;
HookSpriteRenderFn g_origSpriteRender = nullptr;
FnUiSetCachedPosition g_fnSetCachedPosition = nullptr;

std::mutex g_animMutex;
HotbarAnimator g_animator{};
bool g_hasLastTime = false;
std::chrono::steady_clock::time_point g_lastFrameTp{};

inline bool isHotbarSelectorControl(const void* control) noexcept {
    if (control == nullptr) return false;
    const auto* strBytes = static_cast<const std::uint8_t*>(control) + kUiNameOff;
    if ((strBytes[0] & 1U) == 0U) return false;
    const std::uint64_t len = *reinterpret_cast<const std::uint64_t*>(strBytes + 8);
    if (len != kSelectorControlName.size()) return false;
    const char* data = *reinterpret_cast<const char* const*>(strBytes + 16);
    if (data == nullptr) return false;
    return std::memcmp(data, kSelectorControlName.data(), kSelectorControlName.size()) == 0;
}

inline void* parentControlOf(const void* control) noexcept {
    if (control == nullptr) return nullptr;
    const auto* bytes = static_cast<const std::uint8_t*>(control);
    const void* weakCtrlBlock = *reinterpret_cast<const void* const*>(bytes + kUiParentWeakOff + 8);
    if (weakCtrlBlock == nullptr) return nullptr;
    return *reinterpret_cast<void* const*>(bytes + kUiParentWeakOff);
}

inline UiVec2 ensureCleanPosition(void* control) noexcept {
    auto* bytes = static_cast<std::uint8_t*>(control);
    const std::uint16_t flags = *reinterpret_cast<const std::uint16_t*>(bytes + kUiFlagsOff);
    if ((flags & 1U) != 0U && g_fnSetCachedPosition != nullptr) {
        g_fnSetCachedPosition(control);
    }
    return *reinterpret_cast<const UiVec2*>(bytes + kUiCachedPosOff);
}

class ScopedSelectorPositionOverride {
public:
    ScopedSelectorPositionOverride(void* selectorControl, float vanillaX, float renderedX) noexcept
        : mControl(static_cast<std::uint8_t*>(selectorControl)) {
        auto* cachedPos = reinterpret_cast<UiVec2*>(mControl + kUiCachedPosOff);
        auto* relPos = reinterpret_cast<UiVec2*>(mControl + kUiParentRelPosOff);
        auto* flags = reinterpret_cast<std::uint16_t*>(mControl + kUiFlagsOff);

        mOrigCachedX = vanillaX;
        mOrigRelX = relPos->x;

        const float offsetX = renderedX - vanillaX;
        cachedPos->x = renderedX;
        relPos->x = mOrigRelX + offsetX;
        *flags = static_cast<std::uint16_t>(*flags & static_cast<std::uint16_t>(~1U));
    }

    ~ScopedSelectorPositionOverride() noexcept {
        auto* cachedPos = reinterpret_cast<UiVec2*>(mControl + kUiCachedPosOff);
        auto* relPos = reinterpret_cast<UiVec2*>(mControl + kUiParentRelPosOff);
        relPos->x = mOrigRelX;
        cachedPos->x = mOrigCachedX;
    }

    ScopedSelectorPositionOverride(const ScopedSelectorPositionOverride&) = delete;
    ScopedSelectorPositionOverride& operator=(const ScopedSelectorPositionOverride&) = delete;

private:
    std::uint8_t* mControl;
    float mOrigCachedX;
    float mOrigRelX;
};

void detourSpriteRender(void* self, void* uiRenderCtx) {
    if (self == nullptr || !g_effectiveEnabled.load(std::memory_order_relaxed)) {
        g_origSpriteRender(self, uiRenderCtx);
        return;
    }

    void* owner = *reinterpret_cast<void* const*>(static_cast<const std::uint8_t*>(self) + kSpriteOwnerOff);
    if (!isHotbarSelectorControl(owner)) {
        g_origSpriteRender(self, uiRenderCtx);
        return;
    }

    void* slotControl = parentControlOf(owner);
    if (slotControl == nullptr) {
        g_origSpriteRender(self, uiRenderCtx);
        return;
    }

    void* gridControl = parentControlOf(slotControl);
    void* layoutAnchor = (gridControl != nullptr) ? gridControl : slotControl;

    const UiVec2 anchorPos = ensureCleanPosition(layoutAnchor);
    const UiVec2 anchorSize = *reinterpret_cast<const UiVec2*>(
        static_cast<const std::uint8_t*>(layoutAnchor) + kUiSizeOff);
    const UiVec2 vanillaPos = ensureCleanPosition(owner);

    float renderedX = vanillaPos.x;
    {
        std::lock_guard<std::mutex> lock(g_animMutex);
        const auto now = std::chrono::steady_clock::now();
        float dtSec = 0.0f;
        if (!g_hasLastTime) {
            g_hasLastTime = true;
            g_lastFrameTp = now;
        } else {
            dtSec = std::chrono::duration<float>(now - g_lastFrameTp).count();
            g_lastFrameTp = now;
        }
        const int speed = g_speed.load(std::memory_order_relaxed);
        renderedX = g_animator.step(
            vanillaPos.x,
            reinterpret_cast<std::uintptr_t>(layoutAnchor),
            anchorPos.x,
            anchorSize.x,
            dtSec,
            speed);
    }

    if (std::fabs(renderedX - vanillaPos.x) < 1e-4f) {
        g_origSpriteRender(self, uiRenderCtx);
        return;
    }

    ScopedSelectorPositionOverride guard(owner, vanillaPos.x, renderedX);
    g_origSpriteRender(self, uiRenderCtx);
}

#endif // defined(__aarch64__)

} // namespace

bool installHooks(Diagnostics& diagnostics) noexcept {
#if !defined(__aarch64__)
    (void)diagnostics;
    return false;
#else
    std::lock_guard<std::mutex> lock(g_lifecycleMutex);
    if (g_installed.load(std::memory_order_acquire)) {
        return true;
    }

    try {
        const auto base = exactEngineBase();
        const auto read = exactEngineRead();

        std::uintptr_t addrSprite = 0;
        std::uintptr_t addrSetCached = 0;

        if (base && read && matchesVerifiedSignature(base + kRvaSpriteRender, kSigSpriteRender, read)) {
            addrSprite = base + kRvaSpriteRender;
        } else {
            addrSprite = pl::memory::resolveSignature(std::string(kSigSpriteRender), kMinecraftModule);
        }

        if (base && read && matchesVerifiedSignature(base + kRvaUiSetCachedPos, kSigUiSetCachedPos, read)) {
            addrSetCached = base + kRvaUiSetCachedPos;
        } else {
            addrSetCached = pl::memory::resolveSignature(std::string(kSigUiSetCachedPos), kMinecraftModule);
        }

        if (!addrSprite || !addrSetCached) {
            diagnostics.record(Severity::Error, "SMOOTHHUD_SIG_MISSING",
                "Smooth HUD signatures did not resolve on this engine image.");
            return false;
        }

        g_fnSetCachedPosition = reinterpret_cast<FnUiSetCachedPosition>(addrSetCached);
        pl::memory::FuncPtr orig = nullptr;
        pl::memory::HookHandle handle(
            reinterpret_cast<pl::memory::FuncPtr>(addrSprite),
            reinterpret_cast<pl::memory::FuncPtr>(&detourSpriteRender),
            &orig,
            pl::memory::HookPriority::Normal);

        if (!handle.installed() || orig == nullptr) {
            g_fnSetCachedPosition = nullptr;
            diagnostics.record(Severity::Error, "SMOOTHHUD_HOOK_FAILED",
                "Smooth HUD failed to hook SpriteComponent::render.");
            return false;
        }

        g_origSpriteRender = reinterpret_cast<HookSpriteRenderFn>(orig);
        g_spriteHook = std::move(handle);
        g_installed.store(true, std::memory_order_release);
        diagnostics.record(Severity::Info, "SMOOTHHUD_HOOKS_ATTACHED",
            "Smooth HUD hotbar selector hook attached cleanly.");
        return true;
    } catch (...) {
        g_spriteHook.reset();
        g_origSpriteRender = nullptr;
        g_fnSetCachedPosition = nullptr;
        diagnostics.record(Severity::Error, "SMOOTHHUD_HOOK_EXCEPTION",
            "Smooth HUD caught an exception while attaching hooks.");
        return false;
    }
#endif
}

void applySettings(bool moduleEnabled, const SmoothInventorySettings& settings) noexcept {
#if !defined(__aarch64__)
    (void)moduleEnabled;
    (void)settings;
#else
    const bool wantActive = moduleEnabled && settings.smoothHotbar;
    const bool prevActive = g_effectiveEnabled.exchange(wantActive, std::memory_order_acq_rel);
    g_speed.store(
        std::clamp(settings.hotbarSpeed, HotbarAnimator::kMinSpeed, HotbarAnimator::kMaxSpeed),
        std::memory_order_release);
    if (!wantActive || !prevActive) {
        std::lock_guard<std::mutex> animLock(g_animMutex);
        g_animator.reset();
        g_hasLastTime = false;
    }
#endif
}

bool isInstalled() noexcept {
#if !defined(__aarch64__)
    return false;
#else
    return g_installed.load(std::memory_order_acquire);
#endif
}

} // namespace evenbetter::smoothhud
