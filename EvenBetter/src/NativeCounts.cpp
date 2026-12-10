#include "NativeCounts.hpp"

#include <charconv>

namespace evenbetter {
#ifdef __ANDROID__
static_assert(sizeof(std::string) == 24);
#endif
namespace {

constexpr std::size_t StackBytes = 0x98;
using Stack = std::array<unsigned char, StackBytes>;

template<class T>
T field(const Stack& stack, std::size_t offset) noexcept {
    T value{};
    std::memcpy(&value, stack.data() + offset, sizeof(value));
    return value;
}

struct OwnedModel {
    std::array<std::uintptr_t, 2> reference{};
    NativeCountApi::ReleaseOwner release{};
    ~OwnedModel() { if (reference[1]) release(reference.data()); }
};

class Capture {
public:
    Capture(const NativeCountApi& api, NativeRead read) : api(api), read(read) {}

    template<class T>
    bool load(std::uintptr_t object, std::size_t offset, T& value) const noexcept {
        return object && object <= std::numeric_limits<std::uintptr_t>::max() - offset - sizeof(T)
            && read(&value, object + offset, sizeof(T));
    }

    bool type(std::uintptr_t object, std::uintptr_t rva) const noexcept {
        std::uintptr_t table{};
        return load(object, 0, table) && table == api.base + rva;
    }

    bool stack(std::uintptr_t address, Stack& bytes, bool nested = false) const noexcept {
        if (!address) return false;
        const std::size_t readLen = nested ? 0x80 : StackBytes;
        if (!read(bytes.data(), address, readLen)) return false;
        if (nested) std::memset(bytes.data() + 0x80, 0, StackBytes - 0x80);
        return field<std::uintptr_t>(bytes, 0) == api.base + (nested ? 0x13e74bf0 : 0x13e76ac0);
    }

    std::optional<std::uintptr_t> item(const Stack& value) const noexcept {
        if (!value[0x22]) return std::uintptr_t{};
        if (!value[0x23]) return std::nullopt;
        const auto counter = field<std::uintptr_t>(value, 8);
        for (std::size_t i = 0; i < itemCacheSize; ++i)
            if (itemCache[i][0] == counter) return itemCache[i][1];
        std::uintptr_t result{};
        if (!load(counter, 0, result) || !result) return std::nullopt;
        if (itemCacheSize < itemCache.size()) itemCache[itemCacheSize++] = {counter, result};
        return result;
    }

    std::optional<bool> vectorEqual(const Stack& a, const Stack& b, std::size_t offset) const noexcept {
        const auto firstA = field<std::uintptr_t>(a, offset);
        const auto lastA = field<std::uintptr_t>(a, offset + 8);
        const auto capA = field<std::uintptr_t>(a, offset + 16);
        const auto firstB = field<std::uintptr_t>(b, offset);
        const auto lastB = field<std::uintptr_t>(b, offset + 8);
        const auto capB = field<std::uintptr_t>(b, offset + 16);
        const auto valid = [](auto first, auto last, auto capacity) {
            return first <= last && last <= capacity && (last - first) % 8 == 0
                && (capacity - first) % 8 == 0 && last - first <= 2048 && (!last || first)
                && (first || !capacity);
        };
        if (!valid(firstA, lastA, capA) || !valid(firstB, lastB, capB)) return std::nullopt;
        const auto length = lastA - firstA;
        if (length != lastB - firstB) return false;
        if (!length) return true;
        std::array<unsigned char, 2048> left, right;
        if (!read(left.data(), firstA, length) || !read(right.data(), firstB, length)) return std::nullopt;
        return std::memcmp(left.data(), right.data(), length) == 0;
    }

    std::optional<bool> tagsEqual(std::uintptr_t a, std::uintptr_t b) const {
        if (!a && !b) return true;
        std::array<std::uintptr_t, 4> left{}, right{};
        if (a && (!load(a, 0, left) || left[0] != api.base + 0x13f8b978)) return std::nullopt;
        if (b && (!load(b, 0, right) || right[0] != api.base + 0x13f8b978)) return std::nullopt;
        if (!a || !b) return (a ? left[3] : right[3]) == 0;
        if (a == b) return true;
        return api.equalTags(reinterpret_cast<const void*>(a), reinterpret_cast<const void*>(b));
    }

    std::optional<bool> same(const Stack& a, const Stack& b, unsigned depth = 0) const {
        const auto itemA = item(a), itemB = item(b);
        if (!itemA || !itemB) return std::nullopt;
        if (*itemA != *itemB || field<std::uint16_t>(a, 0x20) != field<std::uint16_t>(b, 0x20)
            || field<std::uintptr_t>(a, 0x18) != field<std::uintptr_t>(b, 0x18)) return false;
        for (const auto offset : {0x30U, 0x50U}) {
            const auto equal = vectorEqual(a, b, offset);
            if (!equal || !*equal) return equal;
        }
        const auto tags = tagsEqual(field<std::uintptr_t>(a, 0x10), field<std::uintptr_t>(b, 0x10));
        if (!tags || !*tags) return tags;
        const auto chargedA = field<std::uintptr_t>(a, 0x78), chargedB = field<std::uintptr_t>(b, 0x78);
        if (!chargedA || !chargedB) return chargedA == chargedB;
        if (depth >= 4) return std::nullopt;
        Stack nestedA{}, nestedB{};
        if (!stack(chargedA, nestedA, true) || !stack(chargedB, nestedB, true)) return std::nullopt;
        if (nestedA[0x22] != nestedB[0x22]) return false;
        return same(nestedA, nestedB, depth + 1);
    }

    const NativeCountApi& api;
    NativeRead read;
    mutable std::array<std::array<std::uintptr_t, 2>, 64> itemCache{};
    mutable std::size_t itemCacheSize{};
};

}

NativeCountResult applyNativeCount(const NativeCountRequest& query, const NativeCountApi& api, NativeRead read) {
    NativeCountResult result;
    if (!read || !api.base || !api.find || !api.stack || !api.equalTags || !api.lockOwner || !api.releaseOwner
        || !api.writers.text || !api.writers.boolean || !query.output) return result;
    const bool hotbarSource = query.collectionHash == uiBindingHash("hotbar_items");
    const bool inventorySource = query.collectionHash == uiBindingHash("inventory_items");
    if (!hotbarSource && !inventorySource) return result;
    if (hotbarSource ? (query.slot < 0 || query.slot >= static_cast<int>(HotbarSlots))
                     : (query.slot < 0 || query.slot >= static_cast<int>(InventorySlots - HotbarSlots))) return result;
    if (query.bindingHash != uiBindingHash("#inventory_stack_count")
        && query.bindingHash != uiBindingHash("#stack_count_visible")) return result;
    Capture capture(api, read);
    const auto controller = reinterpret_cast<std::uintptr_t>(query.controller);
    if (!capture.type(controller, 0x13b656d0)) return result;
    const auto collection = readNativeUiString(reinterpret_cast<std::uintptr_t>(query.collection), read);
    const auto binding = readNativeUiString(reinterpret_cast<std::uintptr_t>(query.binding), read);
    const auto property = readNativeUiString(reinterpret_cast<std::uintptr_t>(query.property), read);
    if (!collection || !binding || !property || property->view().empty()) return result;
    const std::string_view expectedCollection = hotbarSource ? "hotbar_items" : "inventory_items";
    if (collection->view() != expectedCollection || binding->view().empty()) return result;
    const auto kind = classifyCountBinding(query.bindingHash);
    if (!kind) return result;
    unsigned char hiding{};
    std::uintptr_t manager{}, node{}, view{}, model{}, player{}, proxy{}, inventory{};
    if (!capture.load(controller, 0xac9, hiding) || (hiding & 1U)
        || !capture.load(controller, 0xa98, manager) || !capture.type(manager, 0x13e2db10)) return result;
    std::array<std::uintptr_t, 5> mapHeader{};
    if (!capture.load(manager, 0x28, mapHeader) || !mapHeader[0] || !mapHeader[1]
        || !mapHeader[3] || mapHeader[3] > 128) return result;
    node = api.find(reinterpret_cast<const void*>(manager + 0x28), query.collection);
    if (node > std::numeric_limits<std::uintptr_t>::max() - 0x40) return result;
    const auto nodeKey = readNativeUiString(node ? node + 0x10 : 0, read);
    std::array<std::uintptr_t, 2> weak{};
    if (!nodeKey || nodeKey->view() != expectedCollection
        || !capture.load(node, 0x28, view) || !capture.load(view, 8, weak)
        || !capture.type(weak[1], 0x13e2ce58)) return result;
    OwnedModel owned{{weak[0], reinterpret_cast<std::uintptr_t>(api.lockOwner(reinterpret_cast<void*>(weak[1])))}, api.releaseOwner};
    if (!owned.reference[1] || owned.reference[1] != weak[1]) return result;
    std::array<std::uintptr_t, 2> currentWeak{};
    if (!capture.load(view, 8, currentWeak) || currentWeak != weak) return result;
    model = owned.reference[0];
    if (!capture.type(model, 0x13e2c5a8)
        || !capture.load(model, 0xf0, player) || !capture.type(player, 0x13ba10b8)
        || !capture.load(player, 0x5a8, proxy) || !capture.type(proxy, 0x13e34ee8)
        || !capture.load(proxy, 0xb8, inventory) || !capture.type(inventory, 0x13e39490)) return result;
    std::array<std::uintptr_t, 3> vector{};
    if (!capture.load(inventory, 0x140, vector) || !vector[0] || vector[1] < vector[0]
        || vector[1] - vector[0] != InventorySlots * StackBytes || vector[2] < vector[1]
        || vector[0] % 8 != 0) return result;
    Stack target;
    const auto targetAddress = reinterpret_cast<std::uintptr_t>(api.stack(
        reinterpret_cast<const void*>(manager), query.collection, query.slot));
    if (!capture.stack(targetAddress, target)) return result;
    const auto targetItem = capture.item(target);
    if (!targetItem || !*targetItem) return result;
    std::array<Stack, InventorySlots> slots;
    if (!read(slots.data(), vector[0], sizeof(slots))) return result;
    std::uint32_t total{};
    for (std::size_t index = 0; index < slots.size(); ++index) {
        if (field<std::uintptr_t>(slots[index], 0) != api.base + 0x13e76ac0) return result;
        if (index < HotbarSlots) continue;
        const auto item = capture.item(slots[index]);
        if (!item) return result;
        if (!*item || *item != *targetItem) continue;
        const auto equal = capture.same(target, slots[index]);
        if (!equal) return result;
        if (*equal) total += slots[index][0x22];
    }
    if (hotbarSource) total += target[0x22];
    if (!total) return result;
    std::array<std::uintptr_t, 3> currentVector{};
    Stack current;
    std::uintptr_t currentManager{}, currentPlayer{}, currentProxy{}, currentInventory{}, currentView{};
    if (!capture.load(inventory, 0x140, currentVector) || vector != currentVector
        || !capture.load(controller, 0xa98, currentManager) || manager != currentManager
        || !capture.load(model, 0xf0, currentPlayer) || player != currentPlayer
        || !capture.load(player, 0x5a8, currentProxy) || proxy != currentProxy
        || !capture.load(proxy, 0xb8, currentInventory) || inventory != currentInventory
        || !capture.load(controller, 0xac9, hiding) || (hiding & 1U)
        || !capture.stack(targetAddress, current) || target != current) return result;
    std::array<Stack, InventorySlots> currentSlots;
    if (!read(currentSlots.data(), vector[0], sizeof(currentSlots)) || slots != currentSlots
        || !capture.load(inventory, 0x140, currentVector) || vector != currentVector
        || !capture.load(controller, 0xa98, currentManager) || manager != currentManager
        || !capture.load(model, 0xf0, currentPlayer) || player != currentPlayer
        || !capture.load(player, 0x5a8, currentProxy) || proxy != currentProxy
        || !capture.load(proxy, 0xb8, currentInventory) || inventory != currentInventory
        || !capture.load(node, 0x28, currentView) || view != currentView
        || !capture.load(view, 8, currentWeak) || weak != currentWeak
        || !capture.load(controller, 0xac9, hiding) || (hiding & 1U)) return result;
    std::array<unsigned char, 32> outputHeader{};
    if (!capture.load(reinterpret_cast<std::uintptr_t>(query.output), 0, outputHeader)) return result;
    if (*kind == HotbarBindingKind::Text) {
        std::array<char, 11> text{};
        const auto converted = std::to_chars(text.data(), text.data() + 10, total);
        if (converted.ec != std::errc{}) return result;
        const std::string value = total > 1 ? std::string(text.data(), converted.ptr) : std::string{};
        api.writers.text(query.output, property->bytes.data(), property->length, &value);
    } else {
        const bool visible = total > 1;
        api.writers.boolean(query.output, property->bytes.data(), property->length, &visible);
    }
    result.total = total;
    result.written = true;
    return result;
}

}
