#pragma once

#include "NativeUiString.hpp"

namespace evenbetter {

template<std::size_t Size, std::uintptr_t Table>
inline std::optional<NativeUiString> readNativeStackName(
    std::uintptr_t stack, std::uintptr_t base, NativeRead read) noexcept {
    if (!stack || !base || !read || base > std::numeric_limits<std::uintptr_t>::max() - Table
        || stack > std::numeric_limits<std::uintptr_t>::max() - Size) return std::nullopt;
    std::array<unsigned char, Size> before{}, after{};
    std::uintptr_t table{}, counter{}, item{}, current{};
    if (!read(before.data(), stack, before.size()) || !before[0x22] || !before[0x23]) return std::nullopt;
    std::memcpy(&table, before.data(), 8);
    std::memcpy(&counter, before.data() + 8, 8);
    if (table != base + Table || !counter || !read(&item, counter, 8) || !item
        || item > std::numeric_limits<std::uintptr_t>::max() - 0x110) return std::nullopt;
    const auto raw = readNativeUiString(item + 0xb0, read);
    const auto space = readNativeUiString(item + 0xd8, read);
    const auto full = readNativeUiString(item + 0xf8, read);
    if (!raw || !space || !full || raw->view().empty() || space->view().empty()
        || full->length != raw->length + space->length + 1 || full->length > NativeUiString::Capacity
        || full->view().substr(0, space->length) != space->view()
        || full->bytes[space->length] != ':'
        || full->view().substr(space->length + 1) != raw->view()
        || raw->view().find(':') != std::string_view::npos || space->view().find(':') != std::string_view::npos) return std::nullopt;
    const auto rawAgain = readNativeUiString(item + 0xb0, read);
    const auto spaceAgain = readNativeUiString(item + 0xd8, read);
    const auto fullAgain = readNativeUiString(item + 0xf8, read);
    if (!rawAgain || !spaceAgain || !fullAgain || rawAgain->view() != raw->view()
        || spaceAgain->view() != space->view() || fullAgain->view() != full->view()
        || !read(&current, counter, 8) || current != item
        || !read(after.data(), stack, after.size()) || before != after) return std::nullopt;
    return full;
}

inline std::optional<NativeUiString> readNativeItemName(
    std::uintptr_t stack, std::uintptr_t base, NativeRead read) noexcept {
    return readNativeStackName<0x98, 0x13e76ac0>(stack, base, read);
}

}
