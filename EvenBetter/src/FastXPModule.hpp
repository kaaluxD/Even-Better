#pragma once

#include <cstddef>
#include <cstdint>

namespace evenbetter {

class Diagnostics;

using FastXPRead = bool (*)(void*, std::uintptr_t, std::size_t) noexcept;

void setFastXPEnabled(bool enabled) noexcept;
bool installFastXPHooks(Diagnostics& diagnostics, bool verifiedImage,
                        std::uintptr_t base, FastXPRead read) noexcept;
void shutdownFastXP() noexcept;

}
