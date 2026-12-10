#pragma once


#include <cstdint>

namespace fastxpbottle {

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

inline constexpr std::int64_t kVanillaStampThresholdNs = 100000000LL;
inline constexpr std::int64_t kBuildBackdateNs = 1000000000LL;

inline constexpr bool deadlineWasVanillaStamped(std::int64_t beforeNs,
                                                std::int64_t afterNs,
                                                std::int64_t nowNs) {
    return afterNs > beforeNs && afterNs > nowNs + kVanillaStampThresholdNs;
}

}
