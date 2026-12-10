#pragma once

#include "Settings.hpp"

#include <cstddef>
#include <cstdint>
#include <string>

namespace evenbetter {

class Diagnostics;

using SwordAxeRead = bool (*)(void*, std::uintptr_t, std::size_t) noexcept;

void setSwordAxeEnabled(bool enabled) noexcept;
void applySwordAxeSettings(const Settings& settings) noexcept;
bool installSwordAxeHooks(Diagnostics& diagnostics, bool verifiedImage,
                          std::uintptr_t base, SwordAxeRead read) noexcept;
void registerSwordAxeButton(const std::string& moduleId, const std::string& modId);
void shutdownSwordAxeSwap() noexcept;

}
