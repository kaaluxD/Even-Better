#pragma once

// Pure button-filter and downstream-limiter helpers for FastXP (kept
// dependency-free so they can be host-tested).

#include <cstdint>

namespace fastxpbottle {

// InputHandler button IDs are FNV-1a-32 hashes of their action names.
// Only use/build/interact-family buttons are eligible for a shorter repeat
// interval; the pure destroy/attack button is deliberately excluded.
inline constexpr std::uint32_t kButtonBuildOrInteract = 0x8a5001fcu;
inline constexpr std::uint32_t kButtonDestroyOrInteract = 0x8393f8b2u;
inline constexpr std::uint32_t kButtonBuildOrAttack = 0x3f346fe6u;
inline constexpr std::uint32_t kButtonBuildOrAttackOrBlockSelect = 0x67f226a5u;
inline constexpr std::uint32_t kButtonTurnInteract = 0x5e20be4du;
inline constexpr std::uint32_t kButtonInteract = 0x850aad17u;

inline constexpr bool isUseFamilyButton(std::uint32_t buttonId) {
    return buttonId == kButtonBuildOrInteract ||
           buttonId == kButtonDestroyOrInteract ||
           buttonId == kButtonBuildOrAttack ||
           buttonId == kButtonBuildOrAttackOrBlockSelect ||
           buttonId == kButtonTurnInteract || buttonId == kButtonInteract;
}

// Vanilla stamps "next build action" at now+200ms; anything more than
// 100ms in the future is unmistakably that vanilla stamp.
inline constexpr std::int64_t kVanillaStampThresholdNs = 100000000LL;
// The continueBuildBlock path can delay up to 900ms; back-date by 1s so
// every vanilla branch is safely elapsed.
inline constexpr std::int64_t kBuildBackdateNs = 1000000000LL;

// True when the BAI executor replaced the deadline with its vanilla
// ~200ms stamp during a call (i.e. it actually performed an action).
inline constexpr bool deadlineWasVanillaStamped(std::int64_t beforeNs,
                                                std::int64_t afterNs,
                                                std::int64_t nowNs) {
    return afterNs > beforeNs && afterNs > nowNs + kVanillaStampThresholdNs;
}

}  // namespace fastxpbottle
