#include "FastXPModule.hpp"

#include "BurstPolicy.hpp"
#include "Diagnostics.hpp"
#include "Signatures.hpp"
#include "VerifiedSites.hpp"

#include <pl/memory/Hook.hpp>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string_view>

namespace evenbetter {
namespace {

// 1.26.70 file VAs (image base 0) used to derive the runtime base and
// read-only consistency anchors before installing hooks.
constexpr uintptr_t kUseItemVA = 0xf99f958;
constexpr uintptr_t kUseItemAsAttackVA = 0xf99fea8;
constexpr uintptr_t kUseItemOnVA = 0xf99eac8;
constexpr uintptr_t kLocalPlayerNormalTickVA = 0xa4d327c;
constexpr uintptr_t kBasicTimerResetIntervalVA = 0x13602d44;
constexpr uintptr_t kLocalPlayerVtableVA = 0x13ba10b8;
constexpr uintptr_t kBaiExecutorVA = 0x8e91b94;
constexpr uintptr_t kContinueBuildBlockVA = 0xf99e0c0;
constexpr uintptr_t kApplyCooldownVA = 0xfc05174;
constexpr uintptr_t kIsOnCooldownVA = 0xfc1975c;
// PLT stub for std::__ndk1::chrono::steady_clock::now() in 1.26.70.
constexpr uintptr_t kGameSteadyClockNowVA = 0x137b43e0;
// GameMode vtable (1.26.70) and LocalPlayer::getCarriedItem body, used
// as read-only consistency anchors before anything is hooked/called.
constexpr uintptr_t kGameModeVtableVA = 0x13e1eca0;
constexpr uintptr_t kLocalPlayerGetCarriedItemVA = 0xfc1134c;

// Target ItemStack fields: count byte at +0x22, valid byte at +0x23,
// ItemStack+0x8 -> item counter, then +0 -> Item*.
constexpr std::size_t kItemStackItemCounter = 0x8;
constexpr std::size_t kItemStackCount = 0x22;
constexpr std::size_t kItemStackValid = 0x23;
constexpr std::size_t kItemGetDescriptionIdVtableIndex = 5;

// Target Player::getCarriedItem is slot 78.
constexpr std::size_t kPlayerGetCarriedItemVtableIndex = 78;
// Concrete ExperiencePotionItem vtable point in 1.26.70.
constexpr uintptr_t kExperiencePotionItemVtableVA = 0x13e6b768;
// ClientInstance's local-player virtual is slot 14.
constexpr std::size_t kClientInstanceGetLocalPlayerVtableIndex = 14;
constexpr std::size_t kPlayerInventoryProxy = 0x5a8;
constexpr std::size_t kInventoryProxyEmptyFlag = 0xb0;
constexpr std::size_t kInventoryProxyContainer = 0xb8;
constexpr std::size_t kContainerGetItemVtableIndex = 8;  // +0x40
// Direct selected-slot fallback: selected index at proxy+0x10;
// vector begin/end at container+0x140/+0x148 and ItemStack stride 0x98.
constexpr std::size_t kInventoryProxySelectedSlot = 0x10;
constexpr std::size_t kFillingContainerItemsBegin = 0x140;
constexpr std::size_t kFillingContainerItemsEnd = 0x148;
constexpr std::size_t kItemStackStride = 0x98;
constexpr int kMaxInventorySlotsForDetection = 64;

// Android (libc++) ButtonRepeater hash-node layout in InputHandler::tick.
constexpr std::size_t kButtonTrackerTimerFromNode = 0x20;
constexpr std::size_t kButtonTrackerButtonId = 0x10;
constexpr std::size_t kButtonTrackerState = 0x60;
constexpr std::size_t kButtonTrackerEvent = 0x64;
constexpr std::size_t kInputEventType = 0x0;
constexpr std::size_t kInputEventButtonId = 0x4;
constexpr std::size_t kInputEventButtonState = 0x8;
constexpr std::size_t kInputEventRepeatInterval = 0xc;
constexpr std::uint8_t kButtonStateDown = 1;
constexpr std::int64_t kHeldXpFreshnessMs = 250;

constexpr std::size_t kGameModePlayer = 0x8;
constexpr std::size_t kClientNextActionDeadline = 0x300;
constexpr std::size_t kGameModeLastBuildTime = 0x88;

std::atomic_bool g_featureEnabled{true};
std::atomic_bool g_normalTickHookInstalled{false};
std::atomic_bool g_basicTimerResetHookInstalled{false};
std::atomic_bool g_applyCooldownHookInstalled{false};
std::atomic_bool g_onCooldownHookInstalled{false};
std::atomic_bool g_baiExecutorHookInstalled{false};
std::atomic_bool g_continueBuildHookInstalled{false};
std::atomic<uintptr_t> g_localPlayerVtable{0};
std::atomic<uintptr_t> g_xpBottleItemVtable{0};
std::atomic<void*> g_localPlayer{nullptr};
std::atomic_bool g_localPlayerHoldingXpBottle{false};
std::atomic<std::int64_t> g_localPlayerHoldingXpBottleSeenMs{0};
std::atomic<uintptr_t> g_gameSteadyNowAddr{0};
std::atomic_bool g_targetBuildVerified{false};
std::mutex g_installMutex;
uintptr_t g_gameBase = 0;
FastXPRead g_readFn = nullptr;
uintptr_t g_normalTickTarget = 0;
uintptr_t g_basicTimerResetTarget = 0;
uintptr_t g_applyCooldownTarget = 0;
uintptr_t g_onCooldownTarget = 0;
uintptr_t g_baiExecutorTarget = 0;
uintptr_t g_continueBuildTarget = 0;

void setDerivedGameAddresses(uintptr_t gameBase) {
    if (!gameBase) return;
    g_localPlayerVtable.store(gameBase + kLocalPlayerVtableVA,
                              std::memory_order_relaxed);
    g_xpBottleItemVtable.store(gameBase + kExperiencePotionItemVtableVA,
                               std::memory_order_relaxed);
    g_gameSteadyNowAddr.store(gameBase + kGameSteadyClockNowVA,
                              std::memory_order_relaxed);
}

template <class T>
T readField(const void* obj, std::size_t offset) {
    return *reinterpret_cast<const T*>(static_cast<const std::byte*>(obj) + offset);
}

template <class T>
void writeField(void* obj, std::size_t offset, T value) {
    *reinterpret_cast<T*>(static_cast<std::byte*>(obj) + offset) = value;
}

std::int64_t gameNowNs() {
    if (!g_targetBuildVerified.load(std::memory_order_relaxed)) return 0;
    const uintptr_t addr = g_gameSteadyNowAddr.load(std::memory_order_relaxed);
    if (addr) {
        using SteadyNowFn = std::int64_t (*)();
        return reinterpret_cast<SteadyNowFn>(addr)();
    }
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

bool asciiViewContains(const char* data, std::size_t size,
                       std::string_view needle) {
    if (!data || size > 512 || size < needle.size()) return false;
    for (std::size_t i = 0; i < size; ++i) {
        const unsigned char c = static_cast<unsigned char>(data[i]);
        if (c < 32 || c > 126) return false;
    }
    const std::string_view hay(data, size);
    return hay.find(needle) != std::string_view::npos;
}

bool stdStringContainsClassic(const void* stdStringObj,
                              std::string_view needle) {
    if (!stdStringObj || needle.empty()) return false;
    const auto* base = static_cast<const std::byte*>(stdStringObj);
    const unsigned char first = readField<unsigned char>(stdStringObj, 0);
    const char* data = nullptr;
    std::size_t size = 0;
    if ((first & 1u) == 0) {
        size = first >> 1;
        data = reinterpret_cast<const char*>(base + 1);
    } else {
        size = readField<std::size_t>(stdStringObj, 8);
        data = readField<const char*>(stdStringObj, 16);
    }
    return asciiViewContains(data, size, needle);
}

bool stdStringContainsAlternate(const void* stdStringObj,
                                std::string_view needle) {
    const auto* base = static_cast<const std::byte*>(stdStringObj);
    const unsigned char last = readField<unsigned char>(stdStringObj, 23);
    const char* data = nullptr;
    std::size_t size = 0;
    if ((last & 1u) == 0) {
        size = last >> 1;
        if (size > 23) return false;
        data = reinterpret_cast<const char*>(base);
    } else {
        data = readField<const char*>(stdStringObj, 0);
        size = readField<std::size_t>(stdStringObj, 8);
    }
    return asciiViewContains(data, size, needle);
}

bool stdStringContains(const void* stdStringObj, std::string_view needle) {
    if (!stdStringObj || needle.empty()) return false;
    return stdStringContainsClassic(stdStringObj, needle) ||
           stdStringContainsAlternate(stdStringObj, needle);
}

bool itemIsXpBottle(const void* item) {
    if (!item) return false;
    const uintptr_t xpItemVtable =
        g_xpBottleItemVtable.load(std::memory_order_relaxed);
    if (xpItemVtable &&
        readField<uintptr_t>(item, 0) == xpItemVtable) {
        return true;
    }
    const auto* vtable = readField<const uintptr_t*>(item, 0);
    if (!vtable || !vtable[kItemGetDescriptionIdVtableIndex]) return false;
    using GetDescriptionIdFn = const void* (*)(const void*);
    const void* identifier =
        reinterpret_cast<GetDescriptionIdFn>(vtable[kItemGetDescriptionIdVtableIndex])(item);
    return stdStringContains(identifier, "experience_bottle");
}

int classifyXpBottleStack(const void* stack, int* stageOut) {
    auto fail = [stageOut](int stage) {
        if (stageOut) *stageOut = stage;
        return -1;
    };
    if (!stack) return fail(6);
    if (!readField<std::uint8_t>(stack, kItemStackValid)) return fail(6);
    const auto count = readField<std::uint8_t>(stack, kItemStackCount);
    if (count == 0) return fail(6);
    const void* counter = readField<const void*>(stack, kItemStackItemCounter);
    const void* item = counter ? readField<const void*>(counter, 0) : nullptr;
    if (!item) return fail(7);
    if (!itemIsXpBottle(item)) return fail(8);
    if (stageOut) *stageOut = 1;
    return count;
}

bool playerIsKnownLocalPlayer(const void* player) {
    if (!player) return false;
    if (player == g_localPlayer.load(std::memory_order_relaxed)) return true;
    const uintptr_t localVtable =
        g_localPlayerVtable.load(std::memory_order_relaxed);
    return localVtable && readField<uintptr_t>(player, 0) == localVtable;
}

std::int64_t nowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

const void* selectedInventoryStack(const void* player) {
    if (!player) return nullptr;
    const void* inventoryProxy =
        readField<const void*>(player, kPlayerInventoryProxy);
    if (!inventoryProxy) return nullptr;
    const std::int32_t selected = readField<std::int32_t>(
        inventoryProxy, kInventoryProxySelectedSlot);
    if (selected < 0 || selected >= kMaxInventorySlotsForDetection) {
        return nullptr;
    }
    const void* container =
        readField<const void*>(inventoryProxy, kInventoryProxyContainer);
    if (!container) return nullptr;
    const uintptr_t begin = readField<uintptr_t>(
        container, kFillingContainerItemsBegin);
    const uintptr_t end = readField<uintptr_t>(
        container, kFillingContainerItemsEnd);
    if (!begin || end < begin) return nullptr;
    const uintptr_t bytes = end - begin;
    if (bytes % kItemStackStride != 0) return nullptr;
    const uintptr_t slots = bytes / kItemStackStride;
    if (slots == 0 || slots > kMaxInventorySlotsForDetection ||
        static_cast<uintptr_t>(selected) >= slots) {
        return nullptr;
    }
    return reinterpret_cast<const void*>(
        begin + static_cast<uintptr_t>(selected) * kItemStackStride);
}

bool playerHoldingXpBottleDirect(const void* player, int* stageOut) {
    int stage = 2;
    auto finish = [stageOut](bool holding, int resultStage) {
        if (stageOut) *stageOut = resultStage;
        return holding;
    };
    if (!player) return finish(false, stage);

    const auto* vtable = readField<const uintptr_t*>(player, 0);
    if (!vtable || !vtable[kPlayerGetCarriedItemVtableIndex]) {
        stage = 3;
    } else {
        const void* inventoryProxy =
            readField<const void*>(player, kPlayerInventoryProxy);
        if (!inventoryProxy) {
            stage = 4;
        } else {
            bool canCallCarriedItem = true;
            if (!readField<std::uint8_t>(inventoryProxy,
                                          kInventoryProxyEmptyFlag)) {
                const void* container = readField<const void*>(
                    inventoryProxy, kInventoryProxyContainer);
                const auto* containerVtable =
                    container ? readField<const uintptr_t*>(container, 0)
                              : nullptr;
                if (!containerVtable ||
                    !containerVtable[kContainerGetItemVtableIndex]) {
                    stage = 5;
                    canCallCarriedItem = false;
                }
            }
            if (canCallCarriedItem) {
                using GetCarriedItemFn = const void* (*)(const void*);
                const void* carried = reinterpret_cast<GetCarriedItemFn>(
                    vtable[kPlayerGetCarriedItemVtableIndex])(player);
                int carriedStage = 6;
                if (classifyXpBottleStack(carried, &carriedStage) > 0) {
                    return finish(true, 1);
                }
                stage = carriedStage;
            }
        }
    }

    int selectedStage = 5;
    const void* selectedStack = selectedInventoryStack(player);
    if (classifyXpBottleStack(selectedStack, &selectedStage) > 0) {
        return finish(true, 9);
    }
    return finish(false, stage != 2 ? stage : selectedStage);
}

bool localPlayerHoldingXpBottle(const void* player) {
    if (!playerIsKnownLocalPlayer(player)) return false;
    return playerHoldingXpBottleDirect(player, nullptr);
}

void refreshLocalPlayerHoldingXpBottle(const void* player) {
    if (player) {
        g_localPlayer.store(const_cast<void*>(player),
                            std::memory_order_relaxed);
    }
    const bool holding = playerHoldingXpBottleDirect(player, nullptr);
    g_localPlayerHoldingXpBottle.store(holding, std::memory_order_relaxed);
    g_localPlayerHoldingXpBottleSeenMs.store(holding ? nowMs() : 0,
                                               std::memory_order_relaxed);
}

void refreshLocalPlayerFromClient(void* client) {
    if (!client) return;
    const auto* vtable = readField<const uintptr_t*>(client, 0);
    if (!vtable || !vtable[kClientInstanceGetLocalPlayerVtableIndex]) return;
    using GetLocalPlayerFn = const void* (*)(const void*);
    const void* player = reinterpret_cast<GetLocalPlayerFn>(
        vtable[kClientInstanceGetLocalPlayerVtableIndex])(client);
    if (player) refreshLocalPlayerHoldingXpBottle(player);
}

bool localPlayerFreshlyHoldingXpBottle() {
    if (!g_localPlayerHoldingXpBottle.load(std::memory_order_relaxed)) return false;
    const std::int64_t seen =
        g_localPlayerHoldingXpBottleSeenMs.load(std::memory_order_relaxed);
    if (seen <= 0) return false;
    const std::int64_t age = nowMs() - seen;
    return age >= 0 && age <= kHeldXpFreshnessMs;
}

std::uint32_t useButtonForRepeatTimer(const void* timer, double vanillaInterval) {
    if (!timer || !std::isfinite(vanillaInterval) || vanillaInterval <= 0.0) {
        return 0;
    }
    const auto timerAddress = reinterpret_cast<uintptr_t>(timer);
    if (timerAddress < kButtonTrackerTimerFromNode + 0x1000) return 0;

    const auto* node = static_cast<const std::byte*>(timer) -
                       kButtonTrackerTimerFromNode;
    const auto buttonId = readField<std::uint32_t>(node, kButtonTrackerButtonId);
    if (!fastxpbottle::isUseFamilyButton(buttonId)) return 0;

    const auto* event = node + kButtonTrackerEvent;
    if (readField<std::uint8_t>(event, kInputEventType) != 0) return 0;
    if (readField<std::uint32_t>(event, kInputEventButtonId) != buttonId) return 0;
    if (readField<std::uint8_t>(node, kButtonTrackerState) !=
            kButtonStateDown ||
        readField<std::uint8_t>(event, kInputEventButtonState) !=
            kButtonStateDown) {
        return 0;
    }
    const float storedInterval =
        readField<float>(event, kInputEventRepeatInterval);
    if (!std::isfinite(storedInterval) ||
        std::fabs(static_cast<double>(storedInterval) - vanillaInterval) > 0.0001) {
        return 0;
    }
    return buttonId;
}

using NormalTickFn = void (*)(void* localPlayer);
using BasicTimerResetFn = void (*)(void* timer, double intervalSeconds);
using BaiExecutorFn = bool (*)(void* client, void* buildActionIntention,
                               const void* solidHit, const void* liquidHit);
using ContinueBuildBlockFn = std::uint8_t (*)(
    void* gameMode,
    const void* blockPos,
    std::uint8_t face,
    int handSlot,
    float buildDelayScale);
using ApplyCooldownFn = void (*)(void* player, const void* item, int flag);
using IsOnCooldownFn = bool (*)(void* player, const void* item);

NormalTickFn g_normalTickOriginal = nullptr;
BasicTimerResetFn g_basicTimerResetOriginal = nullptr;
BaiExecutorFn g_baiExecutorOriginal = nullptr;
ContinueBuildBlockFn g_continueBuildOriginal = nullptr;
ApplyCooldownFn g_applyCooldownOriginal = nullptr;
IsOnCooldownFn g_onCooldownOriginal = nullptr;

void localPlayerNormalTickDetour(void* localPlayer) {
    refreshLocalPlayerHoldingXpBottle(localPlayer);
    if (g_normalTickOriginal) g_normalTickOriginal(localPlayer);
}

bool baiExecutorDetour(void* client, void* buildActionIntention,
                       const void* solidHit, const void* liquidHit) {
    if (!g_baiExecutorOriginal) return false;
    if (!client || !buildActionIntention ||
        !g_featureEnabled.load(std::memory_order_relaxed)) {
        return g_baiExecutorOriginal(client, buildActionIntention, solidHit,
                                     liquidHit);
    }
    if (!localPlayerFreshlyHoldingXpBottle()) {
        refreshLocalPlayerFromClient(client);
    }
    if (!localPlayerFreshlyHoldingXpBottle()) {
        return g_baiExecutorOriginal(client, buildActionIntention, solidHit,
                                     liquidHit);
    }
    constexpr std::int64_t kGentleStampNs = 100000000LL;
    const std::int64_t now = gameNowNs();
    const std::int64_t deadlineBefore =
        readField<std::int64_t>(client, kClientNextActionDeadline);
    const bool result =
        g_baiExecutorOriginal(client, buildActionIntention, solidHit, liquidHit);
    const std::int64_t deadlineAfter =
        readField<std::int64_t>(client, kClientNextActionDeadline);
    if (fastxpbottle::deadlineWasVanillaStamped(deadlineBefore, deadlineAfter,
                                                now)) {
        const std::int64_t trimmed = gameNowNs() + kGentleStampNs;
        writeField<std::int64_t>(client, kClientNextActionDeadline, trimmed);
    }
    return result;
}

std::uint8_t continueBuildBlockDetour(void* gameMode, const void* blockPos,
                                      std::uint8_t face, int handSlot,
                                      float buildDelayScale) {
    if (!g_continueBuildOriginal) return 0;
    const void* player =
        gameMode ? readField<const void*>(gameMode, kGameModePlayer) : nullptr;
    if (g_featureEnabled.load(std::memory_order_relaxed) &&
        localPlayerHoldingXpBottle(player)) {
        writeField<std::int64_t>(gameMode, kGameModeLastBuildTime,
                                 gameNowNs() - fastxpbottle::kBuildBackdateNs);
    }
    return g_continueBuildOriginal(gameMode, blockPos, face, handSlot,
                                   buildDelayScale);
}

void basicTimerResetDetour(void* timer, double vanillaInterval) {
    if (!g_basicTimerResetOriginal) return;

    double appliedInterval = vanillaInterval;
    if (g_featureEnabled.load(std::memory_order_relaxed) &&
        std::isfinite(vanillaInterval) && vanillaInterval > 0.0 &&
        localPlayerFreshlyHoldingXpBottle() &&
        useButtonForRepeatTimer(timer, vanillaInterval) != 0) {
        appliedInterval = 0.0;
    }
    g_basicTimerResetOriginal(timer, appliedInterval);
}

void applyCooldownDetour(void* player, const void* item, int flag) {
    if (g_featureEnabled.load(std::memory_order_relaxed) && itemIsXpBottle(item)) {
        return;
    }
    if (g_applyCooldownOriginal) g_applyCooldownOriginal(player, item, flag);
}

bool isOnCooldownDetour(void* player, const void* item) {
    if (g_featureEnabled.load(std::memory_order_relaxed) && itemIsXpBottle(item)) {
        return false;
    }
    return g_onCooldownOriginal ? g_onCooldownOriginal(player, item) : false;
}

bool verifyHardcodedAnchors(uintptr_t base) {
    auto slot = [base](uintptr_t vtableVa, std::size_t offset) {
        return *reinterpret_cast<const uintptr_t*>(base + vtableVa + offset);
    };
    if (slot(kGameModeVtableVA, 0x40) != base + kContinueBuildBlockVA) {
        return false;
    }
    if (slot(kGameModeVtableVA, 0x60) != base + kUseItemVA) return false;
    if (slot(kGameModeVtableVA, 0x68) != base + kUseItemAsAttackVA) {
        return false;
    }
    if (slot(kGameModeVtableVA, 0x70) != base + kUseItemOnVA) return false;
    if (slot(kLocalPlayerVtableVA, kPlayerGetCarriedItemVtableIndex * 8) !=
        base + kLocalPlayerGetCarriedItemVA) {
        return false;
    }
    const auto* stub =
        reinterpret_cast<const std::uint32_t*>(base + kGameSteadyClockNowVA);
    if ((stub[0] & 0x9f00001fu) != 0x90000010u) return false;  // adrp x16
    if ((stub[1] & 0xffc003ffu) != 0xf9400211u) return false;  // ldr x17,[x16,#..]
    if ((stub[2] & 0xffc003ffu) != 0x91000210u) return false;  // add x16,x16,#..
    if (stub[3] != 0xd61f0220u) return false;                  // br x17
    return true;
}

template <class Fn>
bool tryHook(uintptr_t rva, const char* pattern, void* detour,
             Fn* originalOut, uintptr_t* targetOut,
             std::atomic_bool& installedFlag) {
    if (installedFlag.load()) return true;
    if (!g_gameBase || !g_readFn) return false;
    const uintptr_t target = g_gameBase + rva;
    if (!matchesVerifiedSignature(target, pattern, g_readFn)) {
        return false;
    }
    if (pl::memory::hook(reinterpret_cast<void*>(target), detour,
                         reinterpret_cast<void**>(originalOut)) != 0) {
        return false;
    }
    *targetOut = target;
    installedFlag.store(true);
    return true;
}

void installNow() {
    std::lock_guard lock(g_installMutex);
    if (!g_gameBase || !verifyHardcodedAnchors(g_gameBase)) return;
    const uintptr_t base = g_gameBase;
    setDerivedGameAddresses(base);
    g_targetBuildVerified.store(true, std::memory_order_release);

    tryHook(kLocalPlayerNormalTickVA, fastxpbottle::sigs::LocalPlayerNormalTick,
            reinterpret_cast<void*>(localPlayerNormalTickDetour),
            &g_normalTickOriginal, &g_normalTickTarget,
            g_normalTickHookInstalled);
    tryHook(kBaiExecutorVA, fastxpbottle::sigs::ClientBaiExecutor,
            reinterpret_cast<void*>(baiExecutorDetour),
            &g_baiExecutorOriginal, &g_baiExecutorTarget,
            g_baiExecutorHookInstalled);
    tryHook(kContinueBuildBlockVA, fastxpbottle::sigs::GameModeContinueBuildBlock,
            reinterpret_cast<void*>(continueBuildBlockDetour),
            &g_continueBuildOriginal, &g_continueBuildTarget,
            g_continueBuildHookInstalled);
    tryHook(kBasicTimerResetIntervalVA,
            fastxpbottle::sigs::BasicTimerResetInterval,
            reinterpret_cast<void*>(basicTimerResetDetour),
            &g_basicTimerResetOriginal, &g_basicTimerResetTarget,
            g_basicTimerResetHookInstalled);
    tryHook(kApplyCooldownVA, fastxpbottle::sigs::PlayerApplyItemCooldown,
            reinterpret_cast<void*>(applyCooldownDetour),
            &g_applyCooldownOriginal, &g_applyCooldownTarget,
            g_applyCooldownHookInstalled);
    tryHook(kIsOnCooldownVA, fastxpbottle::sigs::PlayerIsItemOnCooldown,
            reinterpret_cast<void*>(isOnCooldownDetour),
            &g_onCooldownOriginal, &g_onCooldownTarget,
            g_onCooldownHookInstalled);
}

} /* anonymous namespace */

void setFastXPEnabled(bool enabled) noexcept {
    try {
        g_featureEnabled.store(enabled, std::memory_order_relaxed);
        if (!enabled) {
            g_localPlayerHoldingXpBottle.store(false, std::memory_order_relaxed);
            g_localPlayerHoldingXpBottleSeenMs.store(0, std::memory_order_relaxed);
        }
    } catch (...) {
    }
}

bool installFastXPHooks(Diagnostics& diagnostics, bool verifiedImage,
                        std::uintptr_t base, FastXPRead read) noexcept {
    if (!verifiedImage || !base || !read) {
        diagnostics.record(Severity::Error, "FASTXP_IMAGE_REJECTED",
            "Fast XP Bottle hooks refused: verified 1.26.70 image unavailable.");
        return false;
    }
    g_gameBase = base;
    g_readFn = read;
    try {
        installNow();
    } catch (...) {
        return false;
    }
    const bool any = g_normalTickHookInstalled.load(std::memory_order_relaxed)
            || g_basicTimerResetHookInstalled.load(std::memory_order_relaxed)
            || g_baiExecutorHookInstalled.load(std::memory_order_relaxed)
            || g_continueBuildHookInstalled.load(std::memory_order_relaxed)
            || g_applyCooldownHookInstalled.load(std::memory_order_relaxed)
            || g_onCooldownHookInstalled.load(std::memory_order_relaxed);
    if (any) {
        diagnostics.record(Severity::Info, "FASTXP_HOOKS_ATTACHED",
            "Fast XP Bottle verified 1.26.70 sites attached.");
    } else {
        diagnostics.record(Severity::Info, "FASTXP_HOOKS_SKIPPED",
            "Fast XP Bottle sites did not attach; module stays inactive, game unchanged.");
    }
    return any;
}

void shutdownFastXP() noexcept {
    setFastXPEnabled(false);
}

} /* namespace evenbetter */
