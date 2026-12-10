#pragma once

#include "Diagnostics.hpp"

namespace evenbetter::visiblebarriers {

bool installHooks(Diagnostics& diagnostics) noexcept;
void setEnabled(bool enabled) noexcept;
bool isInstalled() noexcept;

} // namespace evenbetter::visiblebarriers
