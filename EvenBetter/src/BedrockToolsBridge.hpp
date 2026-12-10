#pragma once

#include <cstdint>

namespace evenbetter::bedrocktools {


bool present() noexcept;

std::uintptr_t resolveSignature(std::uint16_t signatureId) noexcept;

inline constexpr std::uint16_t kSigGuiDataAddMessage = 114;
inline constexpr std::uint16_t kSigActorGetNameTag = 69;
inline constexpr std::uint16_t kSigItemRendererRenderGuiItemNew = 89;
inline constexpr std::uint16_t kSigChatScreenOpen = 31;
inline constexpr std::uint16_t kSigGameModeStartDestroyBlock = 42;

}
