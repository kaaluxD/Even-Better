#pragma once

#include "Diagnostics.hpp"

namespace evenbetter {

void startNativeHotbarProbe(Diagnostics& diagnostics);
void stopNativeHotbarProbe();
bool nativeHotbarProbeResident() noexcept;
void setNativeCountsEnabled(bool enabled) noexcept;

}
