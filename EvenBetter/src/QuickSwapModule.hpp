#pragma once

#include "Settings.hpp"

#include <cstddef>
#include <cstdint>
#include <string>

namespace evenbetter {

class Diagnostics;

using QuickSwapRead = bool (*)(void*, std::uintptr_t, std::size_t) noexcept;

void setQuickSwapEnabled(bool enabled) noexcept;
void applyQuickSwapSettings(const Settings& settings) noexcept;
bool installQuickSwapHooks(Diagnostics& diagnostics, bool verifiedImage,
                           std::uintptr_t base, QuickSwapRead read) noexcept;
void registerQuickSwapButton(const std::string& moduleId, const std::string& modId);
void shutdownQuickSwap() noexcept;

}
