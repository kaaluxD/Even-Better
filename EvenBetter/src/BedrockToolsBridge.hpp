#pragma once

#include <cstdint>

namespace evenbetter::bedrocktools {

// Dual-mode BedrockTools overlay bridge.
//
// BedrockTools (QYCottage/BedrockTools 1.5.12) is a LeviLauncher mod that
// exports a public runtime API from libBedrockTools.so:
//   extern "C" const ApiV1* BedrockTools_GetApi(uint32_t version)
// (include/bedrocktools/Api.hpp, ABI version 1). Through it another native
// mod can let BedrockTools resolve game addresses with its own signature
// scanner and subscribe to its typed events, instead of scanning and
// hooking the same functions as a competing peer.
//
// EvenBetter stays fully standalone: when the API is not found this bridge
// reports "not present" and every caller falls back to EvenBetter's own
// verified-site path. All dlopen/dlsym failures are fail-open.

// True once libBedrockTools.so is loaded in this process and exports a
// compatible (ABI v1) API table. Cached after the first probe.
bool present() noexcept;

// Ask BedrockTools to resolve one of its SignatureId entries to an
// absolute address in the game image. Returns 0 when BedrockTools is
// absent or the id is unknown to it.
std::uintptr_t resolveSignature(std::uint16_t signatureId) noexcept;

// BedrockTools 1.5.12 SignatureId values (include/bedrocktools/memory/
// Signatures.hpp, declaration order). Only the ids EvenBetter maps are
// listed; callers must cross-check the returned offset against the site
// they expect before trusting it.
inline constexpr std::uint16_t kSigGuiDataAddMessage = 114;
inline constexpr std::uint16_t kSigActorGetNameTag = 69;
inline constexpr std::uint16_t kSigItemRendererRenderGuiItemNew = 89;
inline constexpr std::uint16_t kSigChatScreenOpen = 31;
inline constexpr std::uint16_t kSigGameModeStartDestroyBlock = 42;

} // namespace evenbetter::bedrocktools
