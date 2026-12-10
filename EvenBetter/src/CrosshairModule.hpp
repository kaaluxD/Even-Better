#pragma once

#include "Diagnostics.hpp"
#include "Settings.hpp"

namespace evenbetter::crosshair {

bool installHooks(Diagnostics& diagnostics) noexcept;
void applySettings(bool moduleEnabled, const CrosshairSettings& settings) noexcept;
bool isInstalled() noexcept;

// Pure state-machine & grid helpers exposed for host unit tests
enum class SoundTriggerKind {
    None,
    ArrowHitConfirm,
    ShieldBreakDirect,
    ItemBreakGeneric,
};

[[nodiscard]] SoundTriggerKind classifyWorldSound(
    std::string_view soundName,
    float volume,
    float pitch) noexcept;

[[nodiscard]] bool isAxeIdentifier(std::string_view itemName) noexcept;

} // namespace evenbetter::crosshair
