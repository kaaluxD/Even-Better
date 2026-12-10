#include <pl/Mod.hpp>
#include <pl/ModMenu.hpp>
#include <pl/memory/Hook.hpp>

#include <android/log.h>
#include <dlfcn.h>

#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <limits>
#include <functional>
#include <mutex>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>

#include "Icons.hpp"

#include "ModuleRuntime.hpp"
#include "Core.hpp"
#include "ExactEngineSites.hpp"
#include "VerifiedSites.hpp"

namespace evenbetter::chestplate {
namespace {

constexpr const char* kButtonId = "chestplate_swapper.button";
constexpr const char* kLogTag = "ChestplateSwapper";

using GetInventoryFn = void* (*)(void*);
using GetArmorFn = const void* (*)(void*, int);
using CopyItemStackFn = void (*)(void*, const void*);
using DestroyItemStackFn = void (*)(void*);
using GetTypeNameFn = std::string (*)(const void*);
using MatchesItemFn = bool (*)(const void*, const void*);
using UpdateTransactionsFn = void (*)(void*);
using AddInventoryActionFn = void (*)(void*, const void*, bool);
using DestroyInventoryActionFn = void (*)(void*);
using GetDamageValueFn = int (*)(const void*);

GetInventoryFn g_getInventory = nullptr;
GetArmorFn g_getArmor = nullptr;
CopyItemStackFn g_copyItemStack = nullptr;
DestroyItemStackFn g_destroyItemStack = nullptr;
GetTypeNameFn g_getTypeName = nullptr;
MatchesItemFn g_matchesItem = nullptr;
UpdateTransactionsFn g_updateTransactions = nullptr;
AddInventoryActionFn g_addInventoryAction = nullptr;
DestroyInventoryActionFn g_destroyInventoryAction = nullptr;
CopyItemStackFn g_copyItemStackBase = nullptr;
GetDamageValueFn g_getDamageValue = nullptr;

struct LegacyRequestScope {
    std::function<void()> action;
    bool invoke;

    LegacyRequestScope() = delete;
    LegacyRequestScope(const LegacyRequestScope&) = delete;
    LegacyRequestScope& operator=(const LegacyRequestScope&) = delete;
    LegacyRequestScope(LegacyRequestScope&&) = delete;
    LegacyRequestScope& operator=(LegacyRequestScope&&) = delete;

    ~LegacyRequestScope() {
        if (invoke) action();
    }
};

static_assert(sizeof(std::function<void()>) == 48);
static_assert(offsetof(LegacyRequestScope, invoke) == 48);
static_assert(sizeof(LegacyRequestScope) == 64);
static_assert(alignof(LegacyRequestScope) == 16);

using BeginLegacyRequestFn = LegacyRequestScope (*)(void*);
BeginLegacyRequestFn g_beginLegacyRequest = nullptr;

struct ItemStack {
    alignas(8) std::byte storage[152];

    explicit ItemStack(const void* source) { g_copyItemStack(this, source); }
    ItemStack(const ItemStack& other) : ItemStack(other.storage) {}
    ItemStack& operator=(const ItemStack&) = delete;
    ItemStack(ItemStack&&) = delete;
    ItemStack& operator=(ItemStack&&) = delete;
    ~ItemStack() { g_destroyItemStack(this); }
};

static_assert(sizeof(ItemStack) == 152);
static_assert(alignof(ItemStack) == 8);

struct InventoryAction {
    alignas(16) std::byte storage[0x1e0];

    InventoryAction(int slot, const ItemStack& oldStack, const ItemStack& newStack) {
        std::memset(storage, 0, 16);
        storage[4] = static_cast<std::byte>(120);
        std::memcpy(storage + 12, &slot, sizeof(slot));
        g_copyItemStackBase(storage + 0x10, &oldStack);
        g_copyItemStackBase(storage + 0x60, &newStack);
        g_copyItemStack(storage + 0xb0, &oldStack);
        g_copyItemStack(storage + 0x148, &newStack);
    }

    InventoryAction(const InventoryAction&) = delete;
    InventoryAction& operator=(const InventoryAction&) = delete;
    ~InventoryAction() { g_destroyInventoryAction(this); }
};

static_assert(sizeof(InventoryAction) == 0x1e0);
static_assert(sizeof(int) == 4);

std::atomic<bool> g_enabled{false};
std::atomic<bool> g_ready{false};
std::atomic<bool> g_swapRequested{false};
std::atomic<bool> g_showButton{true};
std::mutex g_tickMutex;
std::mutex g_menuMutex;
void* g_player = nullptr;
std::optional<ItemStack> g_returnStack;
int g_returnSlot = -1;
std::atomic<bool> g_tickArrivalLogged{false};
int g_exceptionLogCount = 0;
int g_armorLogCount = 0;
const char* g_runtimeStage = "idle";
std::string g_lastArmorName;

struct Settings {
    bool enabled = true;
    bool showButton = true;
    bool liveArmorIcon = true;
    int keybind = 0;
};

using LocalSettings = Settings;
std::string g_menuModuleId{"evenbetter.chestplate"};
std::string g_menuDisplayName{"Utilities Swap"};
std::atomic<bool> g_shutdownRequested{false};
std::uintptr_t g_tickTarget{};

std::filesystem::path g_runtimeErrorPath;
std::mutex g_runtimeMutex;
std::atomic<bool> g_configuredEnabled{true};
std::atomic<bool> g_liveArmorIcon{true};
std::atomic<int> g_swapKeybind{0};
constexpr std::size_t kRuntimeLogCap = 64 * 1024;

std::string g_modId;
bool g_buttonRegistered = false;
bool g_buttonErrorLogged = false;
icons::Kind g_iconKind = icons::Kind::Empty;
icons::Kind g_armorIconKind = icons::Kind::Empty;

void logMessage(int priority, const char* format, ...) {
    char message[512];
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(message, sizeof(message), format, arguments);
    va_end(arguments);
    __android_log_print(priority, kLogTag, "%s", message);
    if (g_runtimeErrorPath.empty()) return;
    std::lock_guard lock(g_runtimeMutex);
    std::error_code error;
    const auto size = std::filesystem::exists(g_runtimeErrorPath, error)
            ? std::filesystem::file_size(g_runtimeErrorPath, error)
            : 0;
    if (!error && size >= kRuntimeLogCap) return;
    std::ofstream out(g_runtimeErrorPath, std::ios::app);
    if (out) out << message << '\n';
}

void resetRuntimeLog() {
    std::lock_guard lock(g_runtimeMutex);
    if (g_runtimeErrorPath.empty()) return;
    std::ofstream out(g_runtimeErrorPath, std::ios::trunc);
    if (out) out << "Utilities Swap runtime diagnostics\n";
}

void logError(const char* message) {
    logMessage(ANDROID_LOG_ERROR, "Runtime error: %s", message);
}

void applyRuntime(const LocalSettings& settings) {
    g_configuredEnabled.store(settings.enabled, std::memory_order_release);
    g_enabled.store(settings.enabled, std::memory_order_release);
    g_showButton.store(settings.showButton, std::memory_order_release);
    g_liveArmorIcon.store(settings.liveArmorIcon, std::memory_order_release);
    g_swapKeybind.store(settings.keybind, std::memory_order_release);
    if (!settings.enabled) g_swapRequested.store(false, std::memory_order_release);
}

std::byte* bytes(void* pointer) {
    return static_cast<std::byte*>(pointer);
}

void* stackItem(const void* stack) {
    if (!stack) return nullptr;
    auto* counter = *reinterpret_cast<void* const*>(static_cast<const std::byte*>(stack) + 8);
    return counter ? *reinterpret_cast<void**>(counter) : nullptr;
}

std::string_view baseItemName(const std::string& name) {
    const auto separator = name.rfind(':');
    return separator == std::string::npos
            ? std::string_view(name)
            : std::string_view(name).substr(separator + 1);
}

bool isElytraName(const std::string& name) {
    return baseItemName(name) == "elytra";
}

bool isChestplateName(const std::string& name) {
    return baseItemName(name).ends_with("_chestplate");
}

const void* inventoryItem(void* inventory, int slot) {
    using Fn = const void* (*)(const void*, int);
    auto* vtable = *reinterpret_cast<void***>(inventory);
    return reinterpret_cast<Fn>(vtable[8])(inventory, slot);
}

void setInventoryItem(void* inventory, int slot, const void* stack) {
    using Fn = void (*)(void*, int, const void*);
    auto* vtable = *reinterpret_cast<void***>(inventory);
    reinterpret_cast<Fn>(vtable[13])(inventory, slot, stack);
}

void setArmor(void* player, int slot, const void* stack) {
    using Fn = void (*)(void*, int, const void*);
    auto* vtable = *reinterpret_cast<void***>(player);
    reinterpret_cast<Fn>(vtable[72])(player, slot, stack);
}

bool netManagerEnabled(void* manager) {
    using Fn = bool (*)(void*);
    auto* vtable = *reinterpret_cast<void***>(manager);
    return reinterpret_cast<Fn>(vtable[2])(manager);
}

bool netManagerAllowsTransactions(void* manager) {
    using Fn = bool (*)(void*);
    auto* vtable = *reinterpret_cast<void***>(manager);
    return reinterpret_cast<Fn>(vtable[5])(manager);
}

void*& currentTransaction(void* player) {
    return *reinterpret_cast<void**>(bytes(player) + 0x9f8);
}

std::string typeName(const void* stack) {
    return stack ? g_getTypeName(stack) : std::string();
}

bool stackHasItem(const void* stack) {
    if (!stack) return false;
    const auto* raw = static_cast<const unsigned char*>(stack);
    return raw[0x23] != 0 && raw[0x22] != 0 && stackItem(stack) != nullptr;
}

bool isElytra(const void* stack) {
    return stackHasItem(stack) && isElytraName(typeName(stack));
}

bool isChestplate(const void* stack) {
    return stackHasItem(stack) && isChestplateName(typeName(stack));
}

bool isBrokenElytra(const void* stack) {
    if (!stackHasItem(stack) || !g_getDamageValue) return false;
    void* item = stackItem(stack);
    if (!item) return false;
    auto* vtable = *reinterpret_cast<void***>(item);
    if (!vtable || !vtable[36]) return false;
    using GetMaxDamageFn = int (*)(void*);
    const int maximum = reinterpret_cast<GetMaxDamageFn>(vtable[36])(item);
    if (maximum <= 0 || maximum >= 1000000) return false;
    const int damage = g_getDamageValue(stack);
    return damage >= 0 && damage >= maximum;
}

icons::Kind iconFor(const void* chest, const std::string& name) {
    const std::string_view id = baseItemName(name);
    if (id == "elytra") {
        return isBrokenElytra(chest) ? icons::Kind::BrokenElytra : icons::Kind::Elytra;
    }
    if (id == "leather_chestplate") return icons::Kind::Leather;
    if (id == "chainmail_chestplate") return icons::Kind::Chainmail;
    if (id == "copper_chestplate") return icons::Kind::Copper;
    if (id == "iron_chestplate") return icons::Kind::Iron;
    if (id == "golden_chestplate") return icons::Kind::Golden;
    if (id == "diamond_chestplate") return icons::Kind::Diamond;
    if (id == "netherite_chestplate") return icons::Kind::Netherite;
    return icons::Kind::Empty;
}

void requestSwap(const char* source) {
    if (!g_enabled.load(std::memory_order_acquire)) {
        logMessage(ANDROID_LOG_WARN, "%s requested while the module is disabled", source);
        return;
    }
    if (!g_ready.load(std::memory_order_acquire)) {
        logMessage(ANDROID_LOG_WARN, "%s requested before attachment finished", source);
        return;
    }
    g_swapRequested.store(true, std::memory_order_release);
    logMessage(ANDROID_LOG_INFO, "Swap queued from %s", source);
}

pl::modmenu::ButtonInfo makeButton(icons::Kind kind) {
    pl::modmenu::ButtonInfo info;
    info.buttonId = kButtonId;
    info.moduleId = g_menuModuleId;
    info.displayName = g_menuDisplayName;
    info.modId = g_modId;
    info.behavior = pl::modmenu::ButtonBehavior::Hold;
    info.defaultVisible = g_showButton.load(std::memory_order_acquire);
    info.normalBgColor = 1;
    info.activeBgColor = 1;
    info.borderColor = 1;
    info.widthScale = 1.0f;
    info.heightScale = 1.0f;
    info.iconFormat = pl::modmenu::ButtonIconFormat::Png;
    info.hideLabelWhenIconPresent = true;
    const auto data = icons::data(kind);
    info.iconData.assign(data.begin(), data.end());
    info.onEvent = [](std::string_view, pl::modmenu::ButtonEvent event, float) {
        if (event == pl::modmenu::ButtonEvent::Down ||
            event == pl::modmenu::ButtonEvent::Click) {
            requestSwap("button");
        }
    };
    return info;
}

bool registerButton(icons::Kind kind) {
    const auto info = makeButton(kind);
    if (!pl::modmenu::registerButton(info)) return false;
    g_buttonRegistered = true;
    g_iconKind = kind;
    g_buttonErrorLogged = false;
    return true;
}

void refreshButton(icons::Kind kind) {
    g_armorIconKind = kind;
    const icons::Kind displayedKind =
            g_liveArmorIcon.load(std::memory_order_acquire) ? kind : icons::Kind::Swap;
    if (!g_showButton.load(std::memory_order_acquire)) {
        if (g_buttonRegistered) {
            pl::modmenu::unregisterButton(kButtonId);
            g_buttonRegistered = false;
        }
        return;
    }
    if (g_buttonRegistered && g_iconKind == displayedKind) return;
    if (g_buttonRegistered) {
        pl::modmenu::unregisterButton(kButtonId);
        g_buttonRegistered = false;
    }
    if (!registerButton(displayedKind) && !g_buttonErrorLogged) {
        g_buttonErrorLogged = true;
        logError("Could not refresh the on-screen button");
    }
}

void addArmorAction(void* player, int slot, const ItemStack& oldStack,
                    const ItemStack& newStack) {
    InventoryAction action(slot, oldStack, newStack);
    g_addInventoryAction(bytes(player) + 0x9f0, &action, false);
}

bool movePair(void* player, int inventorySlot, const ItemStack& newArmor,
              const ItemStack& newInventory) {
    g_runtimeStage = "validate inventory transaction";
    auto* manager = *reinterpret_cast<void**>(bytes(player) + 0xa38);
    if (!manager) {
        logError("Swap blocked: item stack net manager is unavailable");
        return false;
    }
    if (!netManagerEnabled(manager)) {
        logError("Swap blocked: item stack net manager is disabled");
        return false;
    }
    if (currentTransaction(player)) {
        logError("Swap blocked: another inventory transaction is active");
        return false;
    }
    if (*reinterpret_cast<void**>(bytes(manager) + 0x60)) {
        logError("Swap blocked: another item stack request is active");
        return false;
    }

    void* inventory = g_getInventory(player);
    if (!inventory) {
        logError("Swap blocked: player inventory is unavailable");
        return false;
    }

    g_runtimeStage = "copy equipped armor";
    ItemStack previousArmor(g_getArmor(player, 1));
    auto* legacyRequestId = reinterpret_cast<std::int32_t*>(bytes(manager) + 0x50);
    const std::int32_t previousRequestId = *legacyRequestId;
    g_runtimeStage = "begin legacy request";
    auto scope = g_beginLegacyRequest(player);
    if (*legacyRequestId == 0 || *legacyRequestId == previousRequestId) {
        logMessage(ANDROID_LOG_ERROR,
                   "Swap blocked: legacy request did not start (old=%d new=%d)",
                   previousRequestId, *legacyRequestId);
        return false;
    }
    if (!netManagerAllowsTransactions(manager)) {
        logError("Swap blocked: legacy transaction manager is not allowed");
        return false;
    }

    g_runtimeStage = "set chest armor";
    setArmor(player, 1, &newArmor);
    g_runtimeStage = "record armor action";
    addArmorAction(player, 1, previousArmor, newArmor);
    g_runtimeStage = "set inventory stack";
    setInventoryItem(inventory, inventorySlot, &newInventory);
    g_runtimeStage = "flush inventory transaction";
    if (currentTransaction(player)) g_updateTransactions(player);
    g_runtimeStage = "verify inventory transaction";
    if (currentTransaction(player)) {
        logError("Swap failed: transaction remained unbalanced after flushing");
        return false;
    }
    logMessage(ANDROID_LOG_INFO, "Balanced inventory transaction completed");
    return true;
}

void putOnElytra(void* player) {
    g_runtimeStage = "check equipped chestplate";
    const void* chest = g_getArmor(player, 1);
    if (!isChestplate(chest)) {
        logMessage(ANDROID_LOG_INFO, "Swap ignored: no chestplate is equipped");
        return;
    }
    void* inventory = g_getInventory(player);
    if (!inventory) {
        logError("Swap ignored: player inventory is unavailable");
        return;
    }

    g_runtimeStage = "scan inventory for elytra";
    int slot = -1;
    for (int candidate = 0; candidate < 36; ++candidate) {
        if (isElytra(inventoryItem(inventory, candidate))) {
            slot = candidate;
            break;
        }
    }
    if (slot < 0) {
        logMessage(ANDROID_LOG_INFO, "Swap ignored: no elytra is in inventory");
        return;
    }

    g_runtimeStage = "copy elytra swap stacks";
    ItemStack elytra(inventoryItem(inventory, slot));
    ItemStack originalChest(chest);
    if (!movePair(player, slot, elytra, originalChest)) return;
    g_runtimeStage = "verify elytra swap";
    if (!isElytra(g_getArmor(player, 1)) ||
        !g_matchesItem(inventoryItem(inventory, slot), &originalChest)) {
        logError("Swap failed: elytra postcondition did not match");
        return;
    }
    g_returnStack.emplace(originalChest);
    g_returnSlot = slot;
    logMessage(ANDROID_LOG_INFO, "Equipped elytra from inventory slot %d", slot);
}

void takeOffElytra(void* player) {
    g_runtimeStage = "check remembered chestplate";
    if (!g_returnStack || g_returnSlot < 0 || g_returnSlot >= 36) {
        logMessage(ANDROID_LOG_INFO, "Swap ignored: no remembered chestplate");
        return;
    }
    const void* chest = g_getArmor(player, 1);
    if (!isElytra(chest)) return;
    void* inventory = g_getInventory(player);
    if (!inventory) {
        logError("Swap ignored: player inventory is unavailable");
        return;
    }
    if (!g_matchesItem(inventoryItem(inventory, g_returnSlot), &*g_returnStack)) {
        logMessage(ANDROID_LOG_INFO,
                   "Swap ignored: remembered chestplate is not in slot %d", g_returnSlot);
        return;
    }

    g_runtimeStage = "copy chestplate return stacks";
    ItemStack elytra(chest);
    if (!movePair(player, g_returnSlot, *g_returnStack, elytra)) return;
    g_runtimeStage = "verify chestplate return";
    if (!g_matchesItem(g_getArmor(player, 1), &*g_returnStack) ||
        !isElytra(inventoryItem(inventory, g_returnSlot))) {
        logError("Swap failed: chestplate postcondition did not match");
        return;
    }
    const int returnedSlot = g_returnSlot;
    g_returnStack.reset();
    g_returnSlot = -1;
    logMessage(ANDROID_LOG_INFO, "Returned remembered chestplate to slot %d", returnedSlot);
}

void trackArmorState(const void* chest, const std::string& name) {
    if (name == g_lastArmorName) return;
    g_lastArmorName = name;
    if (g_armorLogCount >= 16) return;
    ++g_armorLogCount;
    logMessage(ANDROID_LOG_INFO, "Runtime armor state: id='%s' item=%p",
               name.empty() ? "<empty>" : name.c_str(), stackItem(chest));
}

void* g_cachedChestItem = nullptr;
bool g_cachedChestKnown = false;
bool g_cachedIsElytra = false;
bool g_cachedBrokenElytra = false;

void gameTick(void* player) {
    if (!player) return;
    if (g_player != player) {
        g_player = player;
        g_returnStack.reset();
        g_returnSlot = -1;
        g_lastArmorName.clear();
        g_cachedChestItem = nullptr;
        g_cachedChestKnown = false;
        g_cachedIsElytra = false;
        g_cachedBrokenElytra = false;
    }

    g_runtimeStage = "read chest armor";
    const void* chest = g_getArmor(player, 1);
    const bool swapPending = g_swapRequested.exchange(false, std::memory_order_acq_rel);
    void* currentItem = stackHasItem(chest) ? stackItem(chest) : nullptr;

    if (!swapPending && g_cachedChestKnown && currentItem == g_cachedChestItem) {
        if (!g_cachedIsElytra) {
            g_runtimeStage = "idle";
            return;
        }
        const bool brokenNow = isBrokenElytra(chest);
        if (brokenNow == g_cachedBrokenElytra) {
            g_runtimeStage = "idle";
            return;
        }
        g_cachedBrokenElytra = brokenNow;
        const icons::Kind kind = brokenNow ? icons::Kind::BrokenElytra : icons::Kind::Elytra;
        g_runtimeStage = "refresh button";
        std::lock_guard lock(g_menuMutex);
        refreshButton(kind);
        g_runtimeStage = "idle";
        return;
    }

    std::string chestName = typeName(chest);
    trackArmorState(chest, chestName);
    bool elytra = isElytraName(chestName);
    if (!elytra && g_returnStack) {
        g_returnStack.reset();
        g_returnSlot = -1;
    }

    if (swapPending) {
        if (elytra) {
            takeOffElytra(player);
        } else {
            putOnElytra(player);
        }
        g_runtimeStage = "read armor after swap";
        chest = g_getArmor(player, 1);
        currentItem = stackHasItem(chest) ? stackItem(chest) : nullptr;
        chestName = typeName(chest);
        trackArmorState(chest, chestName);
        elytra = isElytraName(chestName);
    }
    g_runtimeStage = "classify armor icon";
    const icons::Kind kind = iconFor(chest, chestName);
    g_cachedChestItem = currentItem;
    g_cachedChestKnown = true;
    g_cachedIsElytra = elytra;
    g_cachedBrokenElytra = (kind == icons::Kind::BrokenElytra);
    g_runtimeStage = "refresh button";
    std::lock_guard lock(g_menuMutex);
    refreshButton(kind);
    g_runtimeStage = "idle";
}

void tickCallback(void* player) {
    if (!g_tickArrivalLogged.exchange(true, std::memory_order_acq_rel)) {
        logMessage(ANDROID_LOG_INFO,
                   "Runtime NormalTick arrival: player=%p enabled=%d ready=%d", player,
                   static_cast<int>(g_enabled.load(std::memory_order_acquire)),
                   static_cast<int>(g_ready.load(std::memory_order_acquire)));
    }
    std::lock_guard lock(g_tickMutex);
    if (g_shutdownRequested.exchange(false, std::memory_order_acq_rel)) {
        g_returnStack.reset();
        g_returnSlot = -1;
        g_player = nullptr;
        g_lastArmorName.clear();
        g_runtimeStage = "idle";
    }
    if (!g_enabled.load(std::memory_order_acquire) ||
        !g_ready.load(std::memory_order_acquire)) {
        return;
    }
    g_runtimeStage = "game tick";
    try {
        gameTick(player);
    } catch (const std::exception& error) {
        g_swapRequested.store(false, std::memory_order_release);
        if (g_exceptionLogCount < 8) {
            ++g_exceptionLogCount;
            logMessage(ANDROID_LOG_ERROR, "Runtime error during %s: %s", g_runtimeStage,
                       error.what());
        }
    } catch (...) {
        g_swapRequested.store(false, std::memory_order_release);
        if (g_exceptionLogCount < 8) {
            ++g_exceptionLogCount;
            logMessage(ANDROID_LOG_ERROR, "Runtime error during %s: unknown exception",
                       g_runtimeStage);
        }
    }
}

struct Addresses {
    uintptr_t tick{};
    uintptr_t getInventory{};
    uintptr_t getArmor{};
    uintptr_t copyItemStack{};
    uintptr_t destroyItemStack{};
    uintptr_t getTypeName{};
    uintptr_t matchesItem{};
    uintptr_t beginLegacyRequest{};
    uintptr_t updateTransactions{};
    uintptr_t addInventoryAction{};
    uintptr_t destroyInventoryAction{};
    uintptr_t copyItemStackBase{};
    uintptr_t getDamageValue{};
};

bool resolveAddresses(Addresses& addresses) {
    const auto base = exactEngineBase();
    const auto read = exactEngineRead();
    if (!base || !read) {
        logMessage(ANDROID_LOG_ERROR, "Runtime error: exact engine image unavailable");
        return false;
    }
    const auto exact = [&](std::size_t index) -> std::uintptr_t {
        const auto& site = ChestplateExactSites[index];
        if (site.rva > std::numeric_limits<std::uintptr_t>::max() - base) return std::uintptr_t{};
        const auto address = base + site.rva;
        return matchesVerifiedSignature(address, site.signature, read) ? address : std::uintptr_t{};
    };
    addresses.tick = exact(0);
    addresses.getInventory = exact(1);
    addresses.getArmor = exact(2);
    addresses.copyItemStack = exact(3);
    addresses.destroyItemStack = exact(4);
    addresses.getTypeName = exact(5);
    addresses.matchesItem = exact(6);
    addresses.beginLegacyRequest = exact(7);
    addresses.updateTransactions = exact(8);
    addresses.addInventoryAction = exact(9);
    addresses.destroyInventoryAction = exact(10);
    addresses.copyItemStackBase = exact(11);
    addresses.getDamageValue = exact(12);
    bool coreResolved = true;
    const auto require = [&](uintptr_t address, const char* name) {
        if (address) return;
        coreResolved = false;
        logMessage(ANDROID_LOG_ERROR, "Runtime error: exact %s site did not match", name);
    };
    require(addresses.tick, "NormalTick");
    require(addresses.getInventory, "GetInventory");
    require(addresses.getArmor, "GetArmor");
    require(addresses.copyItemStack, "CopyItemStack");
    require(addresses.destroyItemStack, "DestroyItemStack");
    require(addresses.getTypeName, "GetTypeName");
    require(addresses.matchesItem, "MatchesItem");
    require(addresses.beginLegacyRequest, "BeginLegacyRequest");
    require(addresses.updateTransactions, "UpdateTransactions");
    require(addresses.addInventoryAction, "AddInventoryAction");
    require(addresses.destroyInventoryAction, "DestroyInventoryAction");
    require(addresses.copyItemStackBase, "CopyItemStackBase");
    if (!addresses.getDamageValue) {
        logMessage(ANDROID_LOG_WARN,
                   "Damage getter did not match; using the normal elytra icon");
    }
    return coreResolved;
}

bool resolveAndBind() {
    Addresses addresses{};
    if (!resolveAddresses(addresses)) return false;
    g_getInventory = reinterpret_cast<GetInventoryFn>(addresses.getInventory);
    g_getArmor = reinterpret_cast<GetArmorFn>(addresses.getArmor);
    g_copyItemStack = reinterpret_cast<CopyItemStackFn>(addresses.copyItemStack);
    g_destroyItemStack = reinterpret_cast<DestroyItemStackFn>(addresses.destroyItemStack);
    g_getTypeName = reinterpret_cast<GetTypeNameFn>(addresses.getTypeName);
    g_matchesItem = reinterpret_cast<MatchesItemFn>(addresses.matchesItem);
    g_beginLegacyRequest = reinterpret_cast<BeginLegacyRequestFn>(addresses.beginLegacyRequest);
    g_updateTransactions = reinterpret_cast<UpdateTransactionsFn>(addresses.updateTransactions);
    g_addInventoryAction = reinterpret_cast<AddInventoryActionFn>(addresses.addInventoryAction);
    g_destroyInventoryAction = reinterpret_cast<DestroyInventoryActionFn>(addresses.destroyInventoryAction);
    g_copyItemStackBase = reinterpret_cast<CopyItemStackFn>(addresses.copyItemStackBase);
    g_getDamageValue = reinterpret_cast<GetDamageValueFn>(addresses.getDamageValue);
    g_tickTarget = addresses.tick;
    return addresses.tick != 0;
}

}


void setRuntimeLogPath(const std::filesystem::path& path) {
    try {
        {
            std::lock_guard lock(g_runtimeMutex);
            g_runtimeErrorPath = path;
        }
        resetRuntimeLog();
    } catch (...) {
    }
}

void setMenuIdentity(std::string modId, std::string moduleId, std::string_view displayName) {
    try {
        std::lock_guard lock(g_menuMutex);
        g_modId = std::move(modId);
        g_menuModuleId = std::move(moduleId);
        g_menuDisplayName = std::string(displayName);
    } catch (...) {
    }
}

void applySettings(bool enabled, const evenbetter::ChestplateSettings& settings) {
    applyRuntime(LocalSettings{enabled, settings.showButton, settings.liveArmorIcon,
                               settings.swapKeybind});
    registerMenuButton();
}

void setEnabled(bool enabled) {
    g_configuredEnabled.store(enabled, std::memory_order_release);
    g_enabled.store(enabled, std::memory_order_release);
    if (!enabled) g_swapRequested.store(false, std::memory_order_release);
}

void setReady(bool ready) {
    g_ready.store(ready, std::memory_order_release);
    if (ready) {
        g_shutdownRequested.store(false, std::memory_order_release);
    } else {
        g_swapRequested.store(false, std::memory_order_release);
        g_shutdownRequested.store(true, std::memory_order_release);
    }
}

void queueSwap() { requestSwap("menu"); }

void registerMenuButton() {
    std::lock_guard lock(g_menuMutex);
    refreshButton(g_armorIconKind);
}

void unregisterMenuButton() {
    std::lock_guard lock(g_menuMutex);
    if (g_buttonRegistered) {
        pl::modmenu::unregisterButton(kButtonId);
        g_buttonRegistered = false;
    }
    g_iconKind = icons::Kind::Empty;
    g_buttonErrorLogged = false;
}

void onTick(void* actor) { tickCallback(actor); }

bool attach() { return resolveAndBind(); }

std::uintptr_t tickTarget() { return g_tickTarget; }

void shutdownRuntime() { setReady(false); }

}
