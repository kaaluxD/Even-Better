#pragma once

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <optional>
#include <string_view>

namespace evenbetter {

static_assert(sizeof(std::uintptr_t) == 8 && std::endian::native == std::endian::little);

using NativeRead = bool (*)(void*, std::uintptr_t, std::size_t) noexcept;

struct NativeUiString {
    static constexpr std::size_t Capacity = 128;
    std::array<char, Capacity> bytes{};
    std::size_t length{};

    std::string_view view() const noexcept { return {bytes.data(), length}; }
};

inline std::optional<NativeUiString> readNativeUiString(
    std::uintptr_t address, NativeRead read) noexcept {
    if (!read || !address || address > std::numeric_limits<std::uintptr_t>::max() - 24)
        return std::nullopt;
    std::array<unsigned char, 24> header{};
    if (!read(header.data(), address, header.size())) return std::nullopt;
    NativeUiString result;
    if ((header[0] & 1U) == 0) {
        result.length = header[0] >> 1U;
        if (result.length > 22 || header[result.length + 1] != 0) return std::nullopt;
        std::memcpy(result.bytes.data(), header.data() + 1, result.length);
    } else {
        std::uint64_t capacity{}, length{}, pointer{};
        std::memcpy(&capacity, header.data(), 8);
        std::memcpy(&length, header.data() + 8, 8);
        std::memcpy(&pointer, header.data() + 16, 8);
        const auto allocated = capacity & ~std::uint64_t{1};
        if (allocated < 24 || length >= allocated || length > result.Capacity
            || !pointer || pointer > std::numeric_limits<std::uintptr_t>::max() - length - 1)
            return std::nullopt;
        result.length = static_cast<std::size_t>(length);
        std::array<char, NativeUiString::Capacity + 1> payload{};
        if (!read(payload.data(), static_cast<std::uintptr_t>(pointer), result.length + 1)
            || payload[result.length] != 0) return std::nullopt;
        std::memcpy(result.bytes.data(), payload.data(), result.length);
    }
    if (std::memchr(result.bytes.data(), 0, result.length)) return std::nullopt;
    std::array<unsigned char, 24> current{};
    if (!read(current.data(), address, current.size()) || header != current) return std::nullopt;
    return result;
}

}
