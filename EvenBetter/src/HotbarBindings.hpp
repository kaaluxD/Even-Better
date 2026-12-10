#pragma once

#include "Core.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace evenbetter {

constexpr std::uint32_t uiBindingHash(std::string_view value) noexcept {
    std::uint32_t hash = 0x811c9dc5U;
    for (const unsigned char ch : value) hash = (hash ^ ch) * 16777619U;
    return hash;
}

static_assert(uiBindingHash("hotbar_items") == 0x3f1e6356U);
static_assert(uiBindingHash("#inventory_stack_count") == 0x3de8e445U);
static_assert(uiBindingHash("#stack_count_visible") == 0xd033af97U);
static_assert(uiBindingHash("inventory_items") == 0xc587d1b4U);

enum class HotbarBindingKind { Text, Visibility };

inline constexpr std::optional<HotbarBindingKind> classifyCountBinding(std::uint32_t bindingHash) noexcept {
    if (bindingHash == uiBindingHash("#inventory_stack_count")) return HotbarBindingKind::Text;
    if (bindingHash == uiBindingHash("#stack_count_visible")) return HotbarBindingKind::Visibility;
    return std::nullopt;
}

struct NativeBindingWriters {
    using WriteText = void (*)(void*, const char*, std::size_t, const std::string*);
    using WriteBool = void (*)(void*, const char*, std::size_t, const bool*);
    WriteText text{};
    WriteBool boolean{};
};

}
