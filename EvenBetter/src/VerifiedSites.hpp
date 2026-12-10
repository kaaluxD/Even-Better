#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <cstring>
#include <cstdio>

namespace evenbetter {

constexpr int hexNibble(char value) noexcept {
    if (value >= '0' && value <= '9') return value - '0';
    if (value >= 'a' && value <= 'f') return value - 'a' + 10;
    if (value >= 'A' && value <= 'F') return value - 'A' + 10;
    return -1;
}

template <typename Read>
bool matchesVerifiedSignature(std::uintptr_t address, std::string_view signature,
                              Read read) noexcept {
    std::array<unsigned char, 256> expected{};
    std::array<unsigned char, 256> fixed{};
    std::array<unsigned char, 256> actual{};
    std::size_t count{};
    std::size_t position{};
    while (position < signature.size()) {
        while (position < signature.size() && signature[position] == ' ') ++position;
        if (position >= signature.size()) break;
        const std::size_t start = position;
        while (position < signature.size() && signature[position] != ' ') ++position;
        const auto token = signature.substr(start, position - start);
        if (count >= expected.size()) return false;
        if (token == "?" || token == "??") {
            fixed[count] = 0;
        } else if (token.size() == 2) {
            const int high = hexNibble(token[0]);
            const int low = hexNibble(token[1]);
            if (high < 0 || low < 0) return false;
            expected[count] = static_cast<unsigned char>((high << 4) | low);
            fixed[count] = 1;
        } else {
            return false;
        }
        ++count;
    }
    if (!count || !read(actual.data(), address, count)) return false;
    // Co-installed mods (e.g. BedrockTools) hook through the same preloader;
    // whoever installs first replaces the function prologue with a GlossHook
    // absolute trampoline (LDR xT,#8 / BR xT / .quad target = 16 bytes; the
    // register is build-dependent -- x18 in the shipped libGlossHook.a,
    // verified by disassembly -- or a single relative B). Skip the
    // trampoline prefix and verify the remaining pattern bytes, which
    // still pin the exact game build.
    std::size_t prefix = 0;
    if (count >= 8) {
        std::uint32_t w0{}, w1{};
        std::memcpy(&w0, actual.data(), 4);
        std::memcpy(&w1, actual.data() + 4, 4);
        if ((w0 & 0xFF000000u) == 0x58000000u && (w1 & 0xFFFFFC00u) == 0xD61F0000u
            && (w0 & 0x1Fu) == ((w1 >> 5) & 0x1Fu)) prefix = 16;
        else if ((w0 & 0xFC000000u) == 0x14000000u) prefix = 4;
    }
    auto beyondPrefix = [&](std::size_t skip) {
        std::size_t compared = 0;
        for (std::size_t i = skip; i < count; ++i)
            if (fixed[i]) ++compared;
        if (compared < 8) return false;
        for (std::size_t i = skip; i < count; ++i)
            if (fixed[i] && actual[i] != expected[i]) return false;
        return true;
    };
    if (prefix) return beyondPrefix(prefix);
    for (std::size_t i = 0; i < count; ++i)
        if (fixed[i] && actual[i] != expected[i]) {
            // Unknown prologue patcher (any hook engine's trampoline is at
            // most 16 bytes): accept when the pattern still verifies
            // exactly from offset 16 with enough fixed anchors.
            if (count > 16) return beyondPrefix(16);
            return false;
        }
    return true;
}

// True when a preloader (GlossHook) trampoline already sits at `address`:
// LDR xT,#8 / BR xT, or a single relative B. Used to order co-installation:
// EvenBetter deliberately installs its hooks on functions that BedrockTools
// also resolves only after BedrockTools' own hooks are present, so both
// mods' signature scans and chains succeed regardless of mod load order.
template <typename Read>
bool hookTrampolinePresent(std::uintptr_t address, Read read) noexcept {
    std::array<unsigned char, 8> actual{};
    if (!read(actual.data(), address, actual.size())) return false;
    std::uint32_t w0{}, w1{};
    std::memcpy(&w0, actual.data(), 4);
    std::memcpy(&w1, actual.data() + 4, 4);
    if ((w0 & 0xFF000000u) == 0x58000000u && (w1 & 0xFFFFFC00u) == 0xD61F0000u
        && (w0 & 0x1Fu) == ((w1 >> 5) & 0x1Fu)) return true;
    return (w0 & 0xFC000000u) == 0x14000000u;
}

struct VerifiedSite {
    std::string_view id;
    std::string_view signature;
    std::uintptr_t expected;
    std::string_view provenance;
};

inline constexpr std::size_t VerifiedSiteCount = 8;
inline constexpr std::array<VerifiedSite, VerifiedSiteCount> VerifiedSites{{
    {"GuiDataAddMessage",
     "FD 7B BC A9 F8 5F 01 A9 F6 57 02 A9 F4 4F 03 A9 FD 03 00 91 08 24 57 A9 F4 03 02 2A F3 03 00 AA 1F 01 09 EB E2 07 00 54 29 00 40 B9 09 01 00 B9",
     0x8ce1b88,
     "Exact 1.26.70 arm64-v8a; GuiData::addMessage; 48 bytes; 1 match"},
    {"ActorGetNameTag",
     "FF C3 01 D1 FD 7B 04 A9 F5 2B 00 F9 F4 4F 06 A9 FD 03 01 91 55 D0 3B D5 F3 03 08 AA F4 03 00 AA A8 16 40 F9 A8 83 1F F8 E8 03 00 91 ? ? ? ?",
     0xf581550,
     "Exact 1.26.70 arm64-v8a; Actor::getNameTag; 48 bytes; 1 match"},
    {"ActorGetHealthWrapper",
     "00 20 00 91 ? ? ? ? FF 83 03 D1 E9 23 07 6D FD 7B 08 A9 FC 6F 09 A9 FA 67 0A A9 F8 5F 0B A9 F6 57 0C A9 F4 4F 0D A9 FD 03 02 91 57 D0 3B D5",
     0xf572a8c,
     "Exact 1.26.70 arm64-v8a; query.health expression getter wrapper; 48 bytes; 1 match"},
    {"ActorQueryHurtTime",
     "00 00 05 91 61 01 80 52 ? ? ? ? FD 7B BD A9 F5 0B 00 F9 F4 4F 02 A9 FD 03 00 91 00 00 05 91 F4 03 01 2A ? ? ? ? 81 01 80 52 F3 03 00 AA",
     0xf58f5e4,
     "Exact 1.26.70 arm64-v8a; query.hurt_time expression getter; 48 bytes; 1 match"},
    {"ItemRendererRenderGuiItemNew",
     "FF C3 05 D1 EC 73 00 FD EB 2B 0F 6D E9 23 10 6D FD 7B 11 A9 FC 6F 12 A9 FA 67 13 A9 F8 5F 14 A9 F6 57 15 A9 F4 4F 16 A9 FD 43 04 91 5B D0 3B D5",
     0xa0706b4,
     "Exact 1.26.70 arm64-v8a; ItemRenderer::renderGuiItemNew; 48 bytes; 1 match"},
    {"ChatScreenOpen",
     "FF 43 03 D1 FD 7B 0A A9 F6 57 0B A9 F4 4F 0C A9 FD 83 02 91 56 D0 3B D5 F3 03 00 AA C8 16 40 F9 A8 83 1F F8 14 6C 44 F9 ? ? ? ? F5 03 00 AA ? ? ? ? 21 30 32 91 E0 C3 00 91 A2 03 80 52",
     0x91e24d4,
     "Exact 1.26.70 arm64-v8a; ChatScreenController::open; 64 bytes; 1 match"},
    {"GameModeStartDestroyBlock",
     "FF 83 01 D1 FD 7B 01 A9 F9 13 00 F9 F8 5F 03 A9 F6 57 04 A9 F4 4F 05 A9 FD 43 00 91 59 D0 3B D5 F4 03 00 AA F5 03 03 AA 28 17 40 F9 F6 03 02 2A",
     0xf99c8ec,
     "Exact 1.26.70 arm64-v8a; GameMode::startDestroyBlock; 48 bytes; 1 match"},
    {"GameModeContinueDestroyBlock",
     "FF 83 03 D1 E9 23 07 6D FD 7B 08 A9 FC 6F 09 A9 FA 67 0A A9 F8 5F 0B A9 F6 57 0C A9 F4 4F 0D A9 FD 03 02 91 48 D0 3B D5 F3 03 00 AA F6 03 04 AA E8 0B 00 F9 F9 03 03 AA F7 03 02 2A 08 15 40 F9",
     0xf99d210,
     "Exact 1.26.70 arm64-v8a; GameMode::continueDestroyBlock; 64 bytes; 1 match"}
}};

}
