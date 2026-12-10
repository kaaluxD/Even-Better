#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace evenbetter {
namespace smoothswap {

inline constexpr std::size_t MaxInventorySlots = 36;
inline constexpr std::size_t StackStride = 0x98;
inline constexpr std::size_t SlotCacheSize = 40;
inline constexpr std::size_t MaxAnimations = 6;
inline constexpr int MinDurationMs = 80;
inline constexpr int MaxDurationMs = 900;
inline constexpr int DefaultDurationMs = 300;
inline constexpr std::size_t StackKeyBytes = 0x28;

enum class Curve : int { Linear = 0, Smooth = 1, EaseOutCubic = 2, EaseInOutCubic = 3 };

inline Curve curveFromInt(int value) noexcept {
    switch (value) {
    case 0: return Curve::Linear;
    case 2: return Curve::EaseOutCubic;
    case 3: return Curve::EaseInOutCubic;
    case 1:
    default: return Curve::Smooth;
    }
}

inline float curveFactor(Curve curve, float t) noexcept {
    const float clamped = std::clamp(t, 0.0f, 1.0f);
    switch (curve) {
    case Curve::Linear:
        return clamped;
    case Curve::EaseOutCubic: {
        const float inverse = 1.0f - clamped;
        return 1.0f - inverse * inverse * inverse;
    }
    case Curve::EaseInOutCubic: {
        if (clamped < 0.5f) return 4.0f * clamped * clamped * clamped;
        const float f = -2.0f * clamped + 2.0f;
        return 1.0f - (f * f * f) * 0.5f;
    }
    case Curve::Smooth:
    default:
        return clamped * clamped * (3.0f - 2.0f * clamped);
    }
}

inline int clampDurationMs(int value) noexcept {
    return std::clamp(value, MinDurationMs, MaxDurationMs);
}

struct SlotKey {
    std::uint64_t item{};
    std::uint16_t count{};
    bool occupied{};

    bool operator==(const SlotKey& other) const noexcept {
        return occupied == other.occupied && item == other.item && count == other.count;
    }
};

inline SlotKey slotKeyFromStack(const unsigned char* stack) noexcept {
    SlotKey key{};
    if (!stack) return key;
    std::uint64_t table{};
    std::uint64_t counter{};
    std::memcpy(&table, stack, sizeof(table));
    std::memcpy(&counter, stack + 8, sizeof(counter));
    if (!table || !counter) return key;
    const unsigned char count = stack[0x22];
    const unsigned char valid = stack[0x23];
    if (!valid || !count) return key;
    key.item = counter;
    key.count = count;
    key.occupied = true;
    return key;
}

struct SlotDraw {
    std::uintptr_t stack{};
    float x{};
    float y{};
    std::uint64_t frame{};
    bool valid{};
};

struct MoveAnimation {
    std::uintptr_t stack{};
    float fromX{};
    float fromY{};
    float toX{};
    float toY{};
    std::uint64_t startNs{};
    std::uint64_t durationNs{};
    bool active{};
};

struct KeyDraw {
    SlotKey key{};
    float x{};
    float y{};
    std::uint64_t frame{};
    bool valid{};
};

struct KeyAnimation {
    SlotKey key{};
    float fromX{};
    float fromY{};
    /* Locked destination. A slide must only affect the draw arriving   */
    /* at this position; identical stacks elsewhere are not the mover.  */
    float toX{};
    float toY{};
    bool hasTarget{};
    std::uint64_t startNs{};
    std::uint64_t durationNs{};
    bool active{};
};

struct MoveEvent {
    std::size_t fromSlot{};
    std::size_t toSlot{};
};

class Animator {
public:
    void configure(int durationMs, Curve curve) noexcept {
        mDurationNs = static_cast<std::uint64_t>(clampDurationMs(durationMs)) * 1000000ull;
        mCurve = curve;
    }

    int durationMs() const noexcept {
        return static_cast<int>(mDurationNs / 1000000ull);
    }

    Curve curve() const noexcept { return mCurve; }

    void setInventoryRange(std::uintptr_t slotsBase) noexcept {
        mSlotsBase = slotsBase;
    }

    std::uintptr_t slotsBase() const noexcept { return mSlotsBase; }

    void clear() noexcept {
        for (auto& draw : mKeyDraws) draw = KeyDraw{};
        for (auto& animation : mKeyAnimations) animation = KeyAnimation{};
        for (auto& draw : mDraws) draw = SlotDraw{};
        for (auto& animation : mAnimations) animation = MoveAnimation{};
        for (auto& key : mSlots) key = SlotKey{};
        mHaveSlots = false;
        mFrame = 0;
    }

    void beginFrame() noexcept { ++mFrame; }

    std::uint64_t frame() const noexcept { return mFrame; }

    bool inInventoryRange(std::uintptr_t stack) const noexcept {
        if (!mSlotsBase || !stack || stack < mSlotsBase) return false;
        return stack - mSlotsBase < MaxInventorySlots * StackStride;
    }

    void recordDraw(std::uintptr_t stack, float x, float y) noexcept {
        if (!inInventoryRange(stack) || !std::isfinite(x) || !std::isfinite(y)) return;
        std::size_t target = SlotCacheSize;
        std::size_t oldest = SlotCacheSize;
        std::uint64_t oldestFrame = ~std::uint64_t{0};
        for (std::size_t i = 0; i < mDraws.size(); ++i) {
            if (mDraws[i].valid && mDraws[i].stack == stack) {
                target = i;
                break;
            }
            if (mDraws[i].valid && mDraws[i].frame < oldestFrame) {
                oldestFrame = mDraws[i].frame;
                oldest = i;
            } else if (!mDraws[i].valid && target == SlotCacheSize) {
                target = i;
            }
        }
        if (target == SlotCacheSize) target = oldest;
        if (target == SlotCacheSize) return;
        mDraws[target] = SlotDraw{stack, x, y, mFrame, true};
    }

    bool lookupDraw(std::uintptr_t stack, float& x, float& y) const noexcept {
        if (!inInventoryRange(stack)) return false;
        for (const auto& draw : mDraws) {
            if (!draw.valid || draw.stack != stack) continue;
            if (mFrame > draw.frame && mFrame - draw.frame > 90) continue;
            x = draw.x;
            y = draw.y;
            return true;
        }
        return false;
    }

    bool startMove(std::size_t fromSlot, std::size_t toSlot, std::uint64_t nowNs) noexcept {
        if (!mSlotsBase || fromSlot >= MaxInventorySlots || toSlot >= MaxInventorySlots
            || fromSlot == toSlot || !mDurationNs)
            return false;
        const std::uintptr_t fromStack = mSlotsBase + fromSlot * StackStride;
        const std::uintptr_t toStack = mSlotsBase + toSlot * StackStride;
        float fromX{};
        float fromY{};
        float toX{};
        float toY{};
        if (!lookupDraw(fromStack, fromX, fromY) || !lookupDraw(toStack, toX, toY))
            return false;
        if (std::fabs(toX - fromX) < 0.5f && std::fabs(toY - fromY) < 0.5f) return false;
        std::size_t target = mAnimations.size();
        for (std::size_t i = 0; i < mAnimations.size(); ++i) {
            if (!mAnimations[i].active) {
                target = i;
                break;
            }
            if (mAnimations[i].stack == toStack) {
                target = i;
                break;
            }
        }
        if (target == mAnimations.size()) target = 0;
        mAnimations[target] = MoveAnimation{toStack, fromX, fromY, toX, toY, nowNs,
                                            mDurationNs, true};
        return true;
    }

    std::size_t activeCount(std::uint64_t nowNs) const noexcept {
        std::size_t count{};
        for (const auto& animation : mAnimations)
            if (running(animation, nowNs)) ++count;
        return count;
    }

    bool anyActive(std::uint64_t nowNs) const noexcept { return activeCount(nowNs) > 0; }

    bool adjust(std::uintptr_t stack, float inX, float inY, float& outX, float& outY,
                std::uint64_t nowNs) noexcept {
        outX = inX;
        outY = inY;
        if (!stack) return false;
        bool applied = false;
        for (auto& animation : mAnimations) {
            if (!animation.active || animation.stack != stack) continue;
            if (!running(animation, nowNs)) {
                animation.active = false;
                continue;
            }
            const auto elapsed = static_cast<double>(nowNs - animation.startNs);
            const auto total = static_cast<double>(animation.durationNs);
            const float t = total > 0.0 ? static_cast<float>(elapsed / total) : 1.0f;
            const float factor = curveFactor(mCurve, t);
            outX = animation.fromX + (animation.toX - animation.fromX) * factor;
            outY = animation.fromY + (animation.toY - animation.fromY) * factor;
            applied = true;
        }
        return applied;
    }

    void recordKeyDraw(const SlotKey& key, float x, float y) noexcept {
        if (!key.occupied || !std::isfinite(x) || !std::isfinite(y)) return;
        /* Several stacks can share one key (same item and count), so a    */
        /* key owns one record per recently drawn position, not just one. */
        for (auto& draw : mKeyDraws) {
            if (draw.valid && draw.key == key
                && std::fabs(draw.x - x) < 3.0f && std::fabs(draw.y - y) < 3.0f) {
                draw.x = x;
                draw.y = y;
                draw.frame = mFrame;
                return;
            }
        }
        std::size_t oldest = 0;
        std::uint64_t oldestFrame = ~std::uint64_t{0};
        for (std::size_t i = 0; i < mKeyDraws.size(); ++i) {
            if (!mKeyDraws[i].valid) {
                mKeyDraws[i] = KeyDraw{key, x, y, mFrame, true};
                return;
            }
            if (mKeyDraws[i].frame < oldestFrame) {
                oldestFrame = mKeyDraws[i].frame;
                oldest = i;
            }
        }
        mKeyDraws[oldest] = KeyDraw{key, x, y, mFrame, true};
    }

    /* Render-side move detection: when a stack identity is suddenly      */
    /* drawn at a clearly different position than last frame, slide it    */
    /* in from where it was. This needs no inventory memory layout, so    */
    /* it works in every container screen (inventory, chest, ...),        */
    /* matching the reference behaviour. Returns true when a slide began. */
    /* How many different positions this identity occupied last frame.  */
    /* Two identical stacks (same item and count) cannot be told apart  */
    /* by identity at all, so a key seen in 2+ slots is ambiguous: it   */
    /* must never be animated, or one stack inherits the other's slide. */
    std::size_t lastFramePositions(const SlotKey& key) const noexcept {
        std::size_t count = 0;
        for (const auto& draw : mKeyDraws) {
            if (!draw.valid || !(draw.key == key)) continue;
            if (mFrame == 0 || draw.frame != mFrame - 1) continue;
            ++count;
        }
        return count;
    }

    void cancelKeyAnimations(const SlotKey& key) noexcept {
        for (auto& animation : mKeyAnimations)
            if (animation.active && animation.key == key) animation.active = false;
    }

    bool observeKeyDraw(const SlotKey& key, float x, float y,
                        std::uint64_t nowNs) noexcept {
        if (!key.occupied || !std::isfinite(x) || !std::isfinite(y)) return false;
        /* Ambiguous identity: several identical stacks are on screen.   */
        /* Do not guess which one moved — leave them exactly as the game */
        /* draws them (no slide, but also no glitch).                     */
        if (lastFramePositions(key) >= 2) {
            cancelKeyAnimations(key);
            recordKeyDraw(key, x, y);
            return false;
        }
        /* Same position as a recent draw of this identity: just refresh. */
        for (auto& draw : mKeyDraws) {
            if (draw.valid && draw.key == key
                && std::fabs(draw.x - x) < 3.0f && std::fabs(draw.y - y) < 3.0f) {
                draw.x = x;
                draw.y = y;
                draw.frame = mFrame;
                return false;
            }
        }
        /* Nearest other recent position of this identity is the source. */
        KeyDraw* source = nullptr;
        float bestDistance = 0.0f;
        for (auto& draw : mKeyDraws) {
            if (!draw.valid || !(draw.key == key)) continue;
            /* A record from THIS frame is a sibling draw (two slots     */
            /* showing the same stack during a swap), not a source:      */
            /* treating it as one made downward/sideways swaps flicker.  */
            if (draw.frame >= mFrame) continue;
            if (mFrame > draw.frame && mFrame - draw.frame > 90) continue;
            const float dx = draw.x - x;
            const float dy = draw.y - y;
            const float distance = std::sqrt(dx * dx + dy * dy);
            if (distance < 16.0f) continue;
            if (!source || distance < bestDistance) {
                source = &draw;
                bestDistance = distance;
            }
        }
        if (!source) {
            recordKeyDraw(key, x, y);
            return false;
        }
        const float fromX = source->x;
        const float fromY = source->y;
        source->x = x;
        source->y = y;
        source->frame = mFrame;
        if (!mDurationNs) return false;
        /* One simple slide: fixed start, fixed destination, no restart  */
        /* and no stealing another animation's slot. If every slot is    */
        /* busy the item simply appears (vanilla) instead of glitching.  */
        for (auto& animation : mKeyAnimations) {
            if (animation.active && animation.key == key
                && runningKey(animation, nowNs))
                return false; /* already sliding; never restart it */
        }
        for (auto& animation : mKeyAnimations) {
            if (!animation.active) {
                animation = KeyAnimation{key, fromX, fromY, x, y, true,
                                         nowNs, mDurationNs, true};
                return true;
            }
        }
        return false;
    }

    bool lookupKeyDraw(const SlotKey& key, float& x, float& y) const noexcept {
        for (const auto& draw : mKeyDraws) {
            if (!draw.valid || !(draw.key == key)) continue;
            if (mFrame > draw.frame && mFrame - draw.frame > 90) continue;
            x = draw.x;
            y = draw.y;
            return true;
        }
        return false;
    }

    /* Start sliding an item from wherever it was last drawn. Keyed by item */
    /* identity, so it works even when the game draws a copy of the stack.  */
    bool startKeyMove(const SlotKey& key, std::uint64_t nowNs) noexcept {
        if (!key.occupied || !mDurationNs) return false;
        for (const auto& animation : mKeyAnimations)
            if (animation.active && animation.key == key
                && runningKey(animation, nowNs))
                return true;
        float fromX{};
        float fromY{};
        if (!lookupKeyDraw(key, fromX, fromY)) return false;
        for (auto& animation : mKeyAnimations) {
            if (!animation.active) {
                animation = KeyAnimation{key, fromX, fromY, 0.0f, 0.0f, false,
                                         nowNs, mDurationNs, true};
                return true;
            }
        }
        mKeyAnimations[0] = KeyAnimation{key, fromX, fromY, 0.0f, 0.0f, false,
                                         nowNs, mDurationNs, true};
        return true;
    }

    bool adjustKey(const SlotKey& key, float inX, float inY, float& outX, float& outY,
                   std::uint64_t nowNs) noexcept {
        outX = inX;
        outY = inY;
        if (!key.occupied) return false;
        /* Same-item rule: identical stacks on screen are never offset. */
        if (lastFramePositions(key) >= 2) {
            cancelKeyAnimations(key);
            return false;
        }
        for (auto& animation : mKeyAnimations) {
            if (!animation.active || !(animation.key == key)) continue;
            if (!runningKey(animation, nowNs)) {
                animation.active = false;
                continue;
            }
            if (!animation.hasTarget) {
                animation.toX = inX;
                animation.toY = inY;
                animation.hasTarget = true;
            }
            const auto elapsed = static_cast<double>(nowNs - animation.startNs);
            const auto total = static_cast<double>(animation.durationNs);
            const float t = total > 0.0 ? static_cast<float>(elapsed / total) : 1.0f;
            const float factor = curveFactor(mCurve, t);
            outX = animation.fromX + (inX - animation.fromX) * factor;
            outY = animation.fromY + (inY - animation.fromY) * factor;
            return true;
        }
        return false;
    }

    bool anyKeyActive(std::uint64_t nowNs) const noexcept {
        for (const auto& animation : mKeyAnimations)
            if (runningKey(animation, nowNs)) return true;
        return false;
    }

    /* When false, the inventory scan only tracks the snapshot and never */
    /* starts slides of its own: draw-time detection is the single       */
    /* source of animations, so the two can never fight and flicker.     */
    void setScanTriggersEnabled(bool enabled) noexcept { mScanTriggers = enabled; }

    bool updateSlots(const std::array<SlotKey, MaxInventorySlots>& keys,
                     std::uint64_t nowNs, MoveEvent& event) noexcept {
        bool moved = false;
        if (mHaveSlots && mScanTriggers) {
            for (std::size_t to = 0; to < keys.size(); ++to) {
                if (!keys[to].occupied || keys[to] == mSlots[to]) continue;
                for (std::size_t from = 0; from < mSlots.size(); ++from) {
                    if (from == to || !mSlots[from].occupied) continue;
                    if (!(mSlots[from] == keys[to])) continue;
                    if (startMove(from, to, nowNs) || startKeyMove(keys[to], nowNs)) {
                        event.fromSlot = from;
                        event.toSlot = to;
                        moved = true;
                        break;
                    }
                }
                if (moved) break;
            }
        }
        mSlots = keys;
        mHaveSlots = true;
        return moved;
    }

    bool haveSlots() const noexcept { return mHaveSlots; }

private:
    static bool running(const MoveAnimation& animation, std::uint64_t nowNs) noexcept {
        return animation.active && animation.durationNs
            && nowNs >= animation.startNs
            && nowNs - animation.startNs < animation.durationNs;
    }

    static bool runningKey(const KeyAnimation& animation, std::uint64_t nowNs) noexcept {
        return animation.active && animation.durationNs
            && nowNs >= animation.startNs
            && nowNs - animation.startNs < animation.durationNs;
    }

    std::array<KeyDraw, SlotCacheSize> mKeyDraws{};
    std::array<KeyAnimation, MaxAnimations> mKeyAnimations{};
    std::array<SlotDraw, SlotCacheSize> mDraws{};
    std::array<MoveAnimation, MaxAnimations> mAnimations{};
    std::array<SlotKey, MaxInventorySlots> mSlots{};
    bool mHaveSlots{};
    bool mScanTriggers{true};
    std::uintptr_t mSlotsBase{};
    std::uint64_t mFrame{};
    std::uint64_t mDurationNs{static_cast<std::uint64_t>(DefaultDurationMs) * 1000000ull};
    Curve mCurve{Curve::Smooth};
};

}
}
