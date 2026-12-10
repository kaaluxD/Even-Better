#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace evenbetter {

inline constexpr std::string_view Version = "1.4.1";
inline constexpr std::size_t InventorySlots = 36;
inline constexpr std::size_t HotbarSlots = 9;

using ExactRead = bool (*)(void*, std::uintptr_t, std::size_t) noexcept;

namespace detail {
inline std::atomic<std::uintptr_t> exactEngineBase{};
inline std::atomic<ExactRead> exactEngineRead{nullptr};
}

inline void setExactEngineImage(std::uintptr_t base, ExactRead read) noexcept {
    detail::exactEngineBase.store(base, std::memory_order_release);
    detail::exactEngineRead.store(read, std::memory_order_release);
}

inline std::uintptr_t exactEngineBase() noexcept {
    return detail::exactEngineBase.load(std::memory_order_acquire);
}

inline ExactRead exactEngineRead() noexcept {
    return detail::exactEngineRead.load(std::memory_order_acquire);
}

}
