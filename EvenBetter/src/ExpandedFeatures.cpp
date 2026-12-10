#include "ExpandedFeatures.hpp"
#include "PetModule.hpp"
#include "particleinteractions/ParticleInteractionsModule.hpp"
#include "particleinteractions/ProbeLog.hpp"

#include "BedrockToolsBridge.hpp"
#include "Diagnostics.hpp"
#include "ItemRarity.hpp"
#include "ModuleRuntime.hpp"
#include "NativeItemName.hpp"
#include "NativeUiString.hpp"
#include "NotificationAudio.hpp"
#include "SmoothSwap.hpp"
#include "VerifiedSites.hpp"
#include "generated/ReferenceAssets.hpp"

#include <pl/Mod.hpp>
#include <pl/ModMenu.hpp>
#include <pl/memory/Hook.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace evenbetter {
namespace {

constexpr std::uintptr_t kItemActorVtable = 0x13e45698;
constexpr std::uintptr_t kItemActorStack = 0x3c0;
constexpr std::uintptr_t kGuiMessageFullString = 0x70;
constexpr std::uintptr_t kPlayerInventoryOffset = 0x5a8;
constexpr std::uintptr_t kInventoryVtableRva = 0x13e34ee8;
constexpr std::uintptr_t kInventorySelectedSlot = 0x10;
constexpr std::uintptr_t kInventoryContainer = 0xb8;
constexpr std::uintptr_t kContainerVtableRva = 0x13e39490;
constexpr std::uintptr_t kContainerItems = 0x140;
constexpr std::uintptr_t kItemStackVtableRva = 0x13e76ac0;
constexpr std::size_t kInventorySlotStride = 0x98;
constexpr std::size_t kInventorySlotCount = 36;
constexpr std::size_t kInventoryByteCount = kInventorySlotCount * kInventorySlotStride;
constexpr std::uint64_t kSwapScanIntervalNs = 200000000ull;

using GuiDataAddMessageFn = void (*)(void*, void*, std::int32_t);
using ActorGetHealthFn = int (*)(void*);
using ActorHurtTimeFn = int (*)(void*);
using ActorGetNameTagFn = std::string (*)(void*);
using RenderGuiItemFn = std::uint64_t (*)(void*, void*, void*, unsigned int, unsigned char,
                                          std::uint64_t, float, float, float, float, float);
using ScreenFn = void* (*)(void*, void*, void*, void*, void*, void*, void*, void*);

struct TriggerSnapshot {
    std::array<char, 65> chars{};
    std::size_t length{};
};

std::array<std::atomic<bool>, FeatureCount> g_enabled{};
std::atomic<int> g_maxHealth{20};
std::atomic<float> g_threshold{0.5f};
std::atomic<float> g_intensity{0.7f};
std::atomic<std::uint32_t> g_vignetteColor{0xffff0000u};
std::atomic<int> g_lootRange{24};
std::atomic<int> g_maxMarkers{8};
std::atomic<float> g_beamOpacity{0.85f};
std::atomic<int> g_health{20};
std::atomic<int> g_lastHurtTime{};
std::atomic<float> g_vignetteStrength{};
std::atomic<std::uint64_t> g_chatPingAt{};
/* Unread-mention badge on the chat button. Latched by the GuiData::addMessage */
/* detour, cleared once the player has seen the ping. */
std::atomic<bool> g_chatBadgePending{false};
std::atomic<bool> g_notifySoundEnabled{true};
std::atomic<float> g_notifySoundVolume{0.8f};
/* smooth inventory toggle */
std::atomic<bool> g_smoothSwapEnabled{true};
std::atomic<bool> g_noBreakDelayOption{true};
std::atomic<std::uint64_t> g_damagePulseAt{};
std::atomic<std::uintptr_t> g_localPlayer{};
std::atomic<std::uintptr_t> g_base{};
std::atomic<ExpandedRead> g_read{nullptr};
std::atomic<ActorGetHealthFn> g_healthFn{nullptr};
std::atomic<ActorHurtTimeFn> g_hurtFn{nullptr};
std::atomic<ActorGetNameTagFn> g_nameTagFn{nullptr};
std::atomic<bool> g_dispatchEnabled{};
std::atomic<bool> g_hookInstalled{};
std::atomic<bool> g_idsReady{};
std::atomic<int> g_activeDetours{};
std::mutex g_installMutex;
std::mutex g_stateMutex;
pl::memory::HookHandle g_guiHook;
void* g_guiOriginal{};
std::array<std::string, FeatureCount> g_moduleIds{};
std::array<char, 65> g_triggerChars{};
std::size_t g_triggerLength{};
std::atomic<int> g_swapDurationMs{smoothswap::DefaultDurationMs};
std::atomic<int> g_swapCurve{1};
std::mutex g_inventoryMutex;
smoothswap::Animator g_swapAnimator;
std::atomic<std::uint64_t> g_swapScanAt{};
std::atomic<bool> g_swapDrawActive{};
pl::memory::HookHandle g_swapHook;
void* g_swapOriginal{};
pl::memory::HookHandle g_chatScreenHook;
void* g_chatScreenOriginal{};
pl::memory::HookHandle g_startDestroyHook;
void* g_startDestroyOriginal{};
pl::memory::HookHandle g_continueDestroyHook;
void* g_continueDestroyOriginal{};

std::array<char, 65> g_localNameChars{};
std::size_t g_localNameLength{};
std::uintptr_t g_lastNamedPlayer{};
unsigned int g_localNameTickCounter{};
std::atomic<bool> g_petOverlayActive{false};
std::atomic<bool> g_chatOverlayActive{false};
std::atomic<bool> g_vignetteOverlayActive{false};
std::atomic<std::uint64_t> g_vignetteCacheKey{0};

std::uint64_t nowNs() noexcept {
    return static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(
                    std::chrono::steady_clock::now().time_since_epoch())
                    .count());
}

float pulseAlpha(std::uint64_t at, std::uint64_t now, double seconds) noexcept {
    if (!at || now <= at) return 0.0f;
    const double age = static_cast<double>(now - at) / 1000000000.0;
    if (age >= seconds) return 0.0f;
    return static_cast<float>(1.0 - age / seconds);
}

TriggerSnapshot snapshotTrigger() noexcept {
    std::lock_guard lock(g_stateMutex);
    TriggerSnapshot result;
    result.chars = g_triggerChars;
    result.length = g_triggerLength;
    return result;
}

bool validTriggerText(const std::string& value) noexcept {
    if (value.empty() || value.size() > 64) return false;
    bool anyNonSpace{};
    for (const unsigned char ch : value) {
        if (ch < 0x20 || ch == 0x7f) return false;
        if (ch != ' ') anyNonSpace = true;
    }
    return anyNonSpace;
}

bool findMatch(std::string_view haystack, std::string_view needle,
               std::size_t& offset) noexcept {
    if (needle.empty() || needle.size() > haystack.size()) return false;
    for (std::size_t i = 0; i + needle.size() <= haystack.size(); ++i) {
        if (haystack.substr(i, needle.size()) == needle) {
            offset = i;
            return true;
        }
    }
    return false;
}

/* Round-7 fix: packet-built chat strings have capacity == length, so an   */
/* in-place rewrite needing spare bytes silently failed. Assign a freshly */
/* built string over the message string instead (same libc++ ABI).        */
void highlightMatchInMessage(void* guiMessage, std::size_t offset,
                             std::size_t length) noexcept {
    try {
        if (!guiMessage || !length) return;
        auto* message = reinterpret_cast<std::string*>(
                reinterpret_cast<unsigned char*>(guiMessage) + kGuiMessageFullString);
        if (offset > message->size() || length > message->size() - offset) return;
        std::string highlighted;
        highlighted.reserve(message->size() + 6);
        highlighted.append(*message, 0, offset);
        highlighted += "\xc2\xa7" "e";
        highlighted.append(*message, offset, length);
        highlighted += "\xc2\xa7" "r";
        highlighted.append(*message, offset + length, std::string::npos);
        message->assign(highlighted);
    } catch (...) {
    }
}

std::uint32_t withAlpha(std::uint32_t color, float alpha) noexcept {
    const auto scaled = static_cast<std::uint32_t>(
            std::clamp(alpha, 0.0f, 1.0f) * 255.0f + 0.5f);
    return (color & 0x00ffffffu) | (scaled << 24);
}

void appendRect(std::vector<pl::modmenu::DrawCommand>& commands, float x, float y,
                float width, float height, std::uint32_t color, float corner = 0.0f) {
    pl::modmenu::DrawCommand command;
    command.type = pl::modmenu::DrawCommandType::RectFilled;
    command.x = x;
    command.y = y;
    command.w = width;
    command.h = height;
    command.color = color;
    command.size = corner;
    commands.push_back(std::move(command));
}

void appendText(std::vector<pl::modmenu::DrawCommand>& commands,
                std::string_view text, float x, float y, float size,
                std::uint32_t color) {
    pl::modmenu::DrawCommand command;
    command.type = pl::modmenu::DrawCommandType::Text;
    command.x = x;
    command.y = y;
    command.size = size;
    command.color = color;
    command.text = std::string(text);
    commands.push_back(std::move(command));
}

void appendRadialVignette(std::vector<pl::modmenu::DrawCommand>& commands,
                          float width, float height, std::uint32_t color,
                          float strength) {
    if (width <= 1.0f || height <= 1.0f || strength <= 0.02f) return;
    constexpr std::size_t kRings = 32;
    const float maxRadius = std::sqrt(width * width + height * height) * 0.5f;
    const float maxDimension = std::sqrt(width * width + height * height);
    const float centerX = width * 0.5f;
    const float centerY = height * 0.5f;
    const float stepX = maxRadius / static_cast<float>(kRings) * width / maxDimension;
    const float stepY = maxRadius / static_cast<float>(kRings) * height / maxDimension;
    for (std::size_t ring = kRings; ring > 0; --ring) {
        const std::size_t index = ring - 1;
        const float radius = maxRadius * static_cast<float>(ring) / static_cast<float>(kRings);
        const float rx = radius * width / maxDimension;
        const float ry = radius * height / maxDimension;
        const float profile = static_cast<float>(
                evenbetter::assets::VignetteProfile[std::min<std::size_t>(index * 2 + 1, 63)]) / 255.0f;
        const float alpha = std::clamp(profile * strength * 0.78f, 0.0f, 0.78f);
        if (alpha <= 0.003f || rx <= stepX || ry <= stepY) continue;
        const auto tint = withAlpha(color, alpha);
        const float left = centerX - rx;
        const float right = centerX + rx - stepX;
        const float top = centerY - ry;
        const float bottom = centerY + ry - stepY;
        appendRect(commands, left, top, rx * 2.0f, stepY, tint);
        appendRect(commands, left, bottom, rx * 2.0f, stepY, tint);
        appendRect(commands, left, top + stepY, stepX, ry * 2.0f - stepY * 2.0f, tint);
        appendRect(commands, right, top + stepY, stepX, ry * 2.0f - stepY * 2.0f, tint);
    }
}

void submit(std::string_view id, const std::vector<pl::modmenu::DrawCommand>& commands) noexcept {
    try {
        if (id.empty()) return;
        pl::modmenu::submitDrawCommands(id, commands);
    } catch (...) {
    }
}

struct ActorPosition {
    WorldVec3 base{};
    bool valid{};
};

/* Actor state-vector component: pointer at actor + 0x230, Vec3 at target */
/* (the same component CombatHitboxCore reads for the local player).      */
ActorPosition readActorPosition(void* actor, ExpandedRead read) noexcept {
    ActorPosition result;
    if (!actor || !read) return result;
    const auto address = reinterpret_cast<std::uintptr_t>(actor);
    std::uintptr_t stateVector{};
    if (!read(&stateVector, address + 0x230, sizeof(stateVector)) || !stateVector)
        return result;
    float floats[3]{};
    if (!read(floats, stateVector, sizeof(floats))) return result;
    if (!std::isfinite(floats[0]) || !std::isfinite(floats[1])
        || !std::isfinite(floats[2]))
        return result;
    result.base = WorldVec3{floats[0], floats[1], floats[2]};
    result.valid = true;
    return result;
}

bool isItemActor(void* actor, std::uintptr_t base, ExpandedRead read) noexcept {
    if (!actor || !base || !read) return false;
    std::uintptr_t table{};
    if (!read(&table, reinterpret_cast<std::uintptr_t>(actor), sizeof(table)))
        return false;
    return table == base + kItemActorVtable;
}

std::string cleanPlayerName(std::string_view input) {
    std::string output;
    output.reserve(std::min<std::size_t>(input.size(), 128));
    for (std::size_t i = 0; i < input.size();) {
        const auto byte = static_cast<unsigned char>(input[i]);
        if (byte == 0xc2 && i + 1 < input.size()
            && static_cast<unsigned char>(input[i + 1]) == 0xa7) {
            i += 2;
            if (i < input.size()) ++i;
            continue;
        }
        if (byte == 0xa7) {
            i += std::min<std::size_t>(2, input.size() - i);
            continue;
        }
        if (byte >= 0x20 && byte != 0x7f) output.push_back(static_cast<char>(byte));
        ++i;
    }
    const auto first = output.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return {};
    const auto last = output.find_last_not_of(" \t\r\n");
    output = output.substr(first, last - first + 1);
    if (output.size() > 128) output.resize(128);
    return output;
}

void refreshLocalName(void* localPlayer) noexcept {
    try {
        const auto nameTagFn = g_nameTagFn.load(std::memory_order_acquire);
        if (!nameTagFn || !localPlayer) return;
        const std::string cleaned = cleanPlayerName(nameTagFn(localPlayer));
        std::lock_guard lock(g_stateMutex);
        g_localNameChars.fill(0);
        g_localNameLength = std::min(cleaned.size(), g_localNameChars.size());
        std::memcpy(g_localNameChars.data(), cleaned.data(), g_localNameLength);
    } catch (...) {
    }
}

std::string localNameSnapshot() {
    std::lock_guard lock(g_stateMutex);
    return std::string(g_localNameChars.data(), g_localNameLength);
}

struct InventoryFrame {
    std::array<unsigned char, kInventoryByteCount> stacks{};
    std::uintptr_t slotsBase{};
    int selected{-1};
    bool valid{};
};

bool readInventoryFrame(void* localPlayer, std::uintptr_t base, ExpandedRead read,
                        InventoryFrame& frame) noexcept {
    frame = InventoryFrame{};
    if (!localPlayer || !base || !read) return false;
    const auto actor = reinterpret_cast<std::uintptr_t>(localPlayer);
    std::uintptr_t proxy{};
    if (!read(&proxy, actor + kPlayerInventoryOffset, sizeof(proxy)) || !proxy)
        return false;
    std::uintptr_t table{};
    if (!read(&table, proxy, sizeof(table)) || table != base + kInventoryVtableRva)
        return false;
    std::uintptr_t container{};
    if (!read(&container, proxy + kInventoryContainer, sizeof(container)) || !container)
        return false;
    if (!read(&table, container, sizeof(table)) || table != base + kContainerVtableRva)
        return false;
    std::uintptr_t slots[2]{};
    if (!read(slots, container + kContainerItems, sizeof(slots)) || !slots[0]
        || slots[1] < slots[0] || slots[1] - slots[0] != kInventoryByteCount)
        return false;
    int selected{};
    if (!read(&selected, proxy + kInventorySelectedSlot, sizeof(selected)))
        return false;
    if (!read(frame.stacks.data(), slots[0], frame.stacks.size())) return false;
    frame.slotsBase = slots[0];
    frame.selected = selected;
    frame.valid = true;
    return true;
}

bool stackTableMatches(const unsigned char* stack, std::uintptr_t stackTable) noexcept {
    std::uintptr_t observed{};
    std::memcpy(&observed, stack, sizeof(observed));
    return observed == stackTable;
}

void clearSwapAnimation() noexcept {
    g_swapDrawActive.store(false, std::memory_order_release);
    g_swapScanAt.store(0, std::memory_order_release);
    try {
        std::lock_guard lock(g_inventoryMutex);
        g_swapAnimator.clear();
    } catch (...) {
    }
}

void refreshSwapAnimation(void* localPlayer) noexcept {
    try {
        if (!g_enabled[static_cast<std::size_t>(Feature::SmoothInventory)].load(
                    std::memory_order_acquire)
            || !g_smoothSwapEnabled.load(std::memory_order_acquire)) {
            if (g_swapDrawActive.load(std::memory_order_relaxed))
                clearSwapAnimation();
            return;
        }
        const auto now = nowNs();
        const auto last = g_swapScanAt.load(std::memory_order_acquire);
        if (last && now > last && now - last < kSwapScanIntervalNs) return;
        g_swapScanAt.store(now, std::memory_order_release);
        const auto base = g_base.load(std::memory_order_acquire);
        const auto read = g_read.load(std::memory_order_acquire);
        InventoryFrame frame;
        if (!readInventoryFrame(localPlayer, base, read, frame)) {
            std::lock_guard lock(g_inventoryMutex);
            g_swapAnimator.clear();
            return;
        }
        const std::uintptr_t stackTable = base + kItemStackVtableRva;
        std::array<smoothswap::SlotKey, smoothswap::MaxInventorySlots> keys{};
        for (std::size_t i = 0; i < keys.size(); ++i) {
            const auto* stack = frame.stacks.data() + i * kInventorySlotStride;
            if (!stackTableMatches(stack, stackTable)) continue;
            keys[i] = smoothswap::slotKeyFromStack(stack);
        }
        std::lock_guard lock(g_inventoryMutex);
        g_swapAnimator.configure(g_swapDurationMs.load(std::memory_order_acquire),
                                 smoothswap::curveFromInt(g_swapCurve.load(
                                         std::memory_order_acquire)));
        g_swapAnimator.setScanTriggersEnabled(false);
        g_swapAnimator.setInventoryRange(frame.slotsBase);
        smoothswap::MoveEvent event{};
        g_swapAnimator.updateSlots(keys, now, event);
        g_swapDrawActive.store(true, std::memory_order_release);
    } catch (...) {
    }
}

std::uint64_t renderGuiItemDetour(void* renderer, void* renderContext, void* stack,
                                  unsigned int animationFrame, unsigned char layer,
                                  std::uint64_t flags, float x, float y, float scaleX,
                                  float scaleY, float scaleZ) noexcept {
    float drawX = x;
    float drawY = y;
    try {
        const bool swapActive = g_enabled[static_cast<std::size_t>(
                    Feature::SmoothInventory)].load(std::memory_order_acquire)
                && g_smoothSwapEnabled.load(std::memory_order_acquire);
        if (swapActive) {
            const auto stackAddress = reinterpret_cast<std::uintptr_t>(stack);
            std::unique_lock lock(g_inventoryMutex, std::try_to_lock);
            if (!lock.owns_lock()) {
                const auto originalSkip = __atomic_load_n(&g_swapOriginal, __ATOMIC_ACQUIRE);
                if (!originalSkip) return 0;
                return reinterpret_cast<RenderGuiItemFn>(originalSkip)(
                        renderer, renderContext, stack, animationFrame, layer, flags,
                        x, y, scaleX, scaleY, scaleZ);
            }
            g_swapAnimator.recordDraw(stackAddress, x, y);
            g_swapAnimator.adjust(stackAddress, x, y, drawX, drawY, nowNs());
            const auto read = g_read.load(std::memory_order_acquire);
            if (read && stackAddress >= 0x1000) {
                std::array<unsigned char, smoothswap::StackKeyBytes> bytes{};
                if (read(bytes.data(), stackAddress, bytes.size())) {
                    const auto key = smoothswap::slotKeyFromStack(bytes.data());
                    g_swapAnimator.observeKeyDraw(key, x, y, nowNs());
                    float keyX = x;
                    float keyY = y;
                    if (g_swapAnimator.adjustKey(key, x, y, keyX, keyY, nowNs())) {
                        drawX = keyX;
                        drawY = keyY;
                    }
                }
            }
        }
    } catch (...) {
    }
    const auto original = __atomic_load_n(&g_swapOriginal, __ATOMIC_ACQUIRE);
    if (!original) return 0;
    return reinterpret_cast<RenderGuiItemFn>(original)(renderer, renderContext, stack,
            animationFrame, layer, flags, drawX, drawY, scaleX, scaleY, scaleZ);
}

struct GuiDetourScope {
    explicit GuiDetourScope(bool counted) noexcept : mCounted(counted) {
        if (mCounted) g_activeDetours.fetch_add(1, std::memory_order_acq_rel);
    }

    ~GuiDetourScope() {
        if (mCounted) g_activeDetours.fetch_sub(1, std::memory_order_release);
    }

    GuiDetourScope(const GuiDetourScope&) = delete;
    GuiDetourScope& operator=(const GuiDetourScope&) = delete;

    bool mCounted;
};

using StartDestroyFn = bool (*)(void*, const void*, std::uint32_t, void*);
using ContinueDestroyFn = bool (*)(void*, const void*, std::uint32_t, const void*, void*);

/* No Break Delay: GameMode+0xA0 is the post-break destroy cooldown in    */
/* milliseconds (250 by default, verified in the 1.26.70 constructor),    */
/* and GameMode+0x90 is the "next destroy allowed" timestamp it produces. */
/* Zeroing both before AND after startDestroyBlock / continueDestroyBlock */
/* removes the post-break wait completely (including same-timestamp >=    */
/* checks at 0xf99d6c4) without altering mining speed.                    */
bool isKnownLocalOwner(const void* owner) noexcept {
    if (!owner) return false;
    const auto ownerAddr = reinterpret_cast<std::uintptr_t>(owner);
    if (ownerAddr < 0x1000) return false;
    const auto local = g_localPlayer.load(std::memory_order_acquire);
    if (local && ownerAddr == local) return true;
    const auto base = g_base.load(std::memory_order_acquire);
    const auto read = g_read.load(std::memory_order_acquire);
    if (!base || !read) return false;
    std::uintptr_t vtable{};
    if (!read(&vtable, ownerAddr, sizeof(vtable))) return false;
    return vtable == base + 0x13ba10b8;
}

void clearDestroyCooldown(void* gameMode) noexcept {
    if (!gameMode) return;
    auto* bytes = static_cast<unsigned char*>(gameMode);
    void* owner{};
    std::memcpy(&owner, bytes + 0x8, sizeof(owner));
    if (!isKnownLocalOwner(owner)) return;
    if (g_enabled[static_cast<std::size_t>(Feature::NoBreakDelay)].load(
                std::memory_order_acquire)
            && g_noBreakDelayOption.load(std::memory_order_acquire)) {
        __atomic_store_n(reinterpret_cast<std::uint64_t*>(bytes + 0x90), 0, __ATOMIC_RELEASE);
        __atomic_store_n(reinterpret_cast<std::uint64_t*>(bytes + 0xa0), 0, __ATOMIC_RELEASE);
    } else {
        /* Turning the module off restores the vanilla 250 ms cooldown    */
        /* (the value the 1.26.70 GameMode constructor writes at +0xA0),  */
        /* instead of leaving the zeroed field behind until rejoin.       */
        __atomic_store_n(reinterpret_cast<std::uint64_t*>(bytes + 0xa0), 250, __ATOMIC_RELEASE);
    }
}

bool startDestroyDetour(void* gameMode, const void* pos, std::uint32_t face,
                        void* result) noexcept {
    try { clearDestroyCooldown(gameMode); } catch (...) {}
    const auto original = __atomic_load_n(&g_startDestroyOriginal, __ATOMIC_ACQUIRE);
    if (!original) return false;
    const bool out = reinterpret_cast<StartDestroyFn>(original)(gameMode, pos, face, result);
    try { clearDestroyCooldown(gameMode); } catch (...) {}
    return out;
}

bool continueDestroyDetour(void* gameMode, const void* pos, std::uint32_t face,
                           const void* hit, void* result) noexcept {
    try { clearDestroyCooldown(gameMode); } catch (...) {}
    const auto original = __atomic_load_n(&g_continueDestroyOriginal, __ATOMIC_ACQUIRE);
    if (!original) return false;
    const bool out = reinterpret_cast<ContinueDestroyFn>(original)(gameMode, pos, face, hit, result);
    try { clearDestroyCooldown(gameMode); } catch (...) {}
    return out;
}

void* chatScreenOpenDetour(void* a0, void* a1, void* a2, void* a3, void* a4, void* a5,
                           void* a6, void* a7) noexcept {
    /* Opening chat means the mention has been seen. */
    g_chatBadgePending.store(false, std::memory_order_release);
    g_chatPingAt.store(0, std::memory_order_release);
    const auto original = __atomic_load_n(&g_chatScreenOriginal, __ATOMIC_ACQUIRE);
    if (!original) return nullptr;
    return reinterpret_cast<ScreenFn>(original)(a0, a1, a2, a3, a4, a5, a6, a7);
}

void guiDataAddMessageDetour(void* guiData, void* guiMessage,
                             std::int32_t profanityFilterContext) noexcept {
    try {
        GuiDetourScope scope(g_dispatchEnabled.load(std::memory_order_acquire));
        bool matched{};
        std::size_t matchOffset{};
        std::size_t matchLength{};
        const bool active = g_dispatchEnabled.load(std::memory_order_acquire)
                && g_enabled[static_cast<std::size_t>(Feature::ChatNotify)].load(
                        std::memory_order_acquire)
                && guiMessage;
        if (active) {
            const auto read = g_read.load(std::memory_order_acquire);
            const auto address = reinterpret_cast<std::uintptr_t>(guiMessage)
                    + kGuiMessageFullString;
            const auto message = readNativeUiString(address, read);
            if (message) {
                const auto trigger = snapshotTrigger();
                const std::string_view triggerText(trigger.chars.data(), trigger.length);
                const std::string localName = localNameSnapshot();
                std::size_t offset{};
                if (!triggerText.empty()
                    && findMatch(message->view(), triggerText, offset)) {
                    matched = true;
                    matchOffset = offset;
                    matchLength = triggerText.size();
                } else if (!localName.empty()) {
                    std::string mention{"@"};
                    mention.append(localName);
                    std::string quotedMention{"@\""};
                    quotedMention.append(localName);
                    quotedMention.push_back('"');
                    if (findMatch(message->view(), mention, offset)) {
                        matched = true;
                        matchOffset = offset;
                        matchLength = mention.size();
                    } else if (findMatch(message->view(), quotedMention, offset)) {
                        matched = true;
                        matchOffset = offset;
                        matchLength = quotedMention.size();
                    }
                }
            }
            if (matched) highlightMatchInMessage(guiMessage, matchOffset, matchLength);
        }
        const auto original = __atomic_load_n(&g_guiOriginal, __ATOMIC_ACQUIRE);
        if (original) {
            try {
                reinterpret_cast<GuiDataAddMessageFn>(original)(
                        guiData, guiMessage, profanityFilterContext);
            } catch (...) {
            }
        }
        if (matched) {
            g_chatPingAt.store(nowNs(), std::memory_order_release);
            g_chatBadgePending.store(true, std::memory_order_release);
            if (g_notifySoundEnabled.load(std::memory_order_acquire))
                NotificationAudio::instance().play();
        }
    } catch (...) {
    }
}



} /* anonymous namespace */

void initializeExpandedFeatures(pl::mod::ModContext& context, const Settings& settings,
                                Diagnostics& diagnostics) {
    static_cast<void>(diagnostics);
    try {
        const std::string& id = context.id();
        {
            std::lock_guard lock(g_stateMutex);
            for (std::size_t i = FirstExpandedFeature; i < FeatureCount; ++i)
                g_moduleIds[i] = id + "." + std::string(FeatureKeys[i]);
        }
        g_idsReady.store(!id.empty(), std::memory_order_release);
        applyExpandedSettings(settings);
    } catch (...) {
    }
}

void applyExpandedSettings(const Settings& settings) noexcept {
    try {
        g_maxHealth.store(std::clamp(settings.vignette.maxHealth, 1, 100),
                          std::memory_order_release);
        g_threshold.store(std::clamp(settings.vignette.threshold, 0.1f, 1.0f),
                          std::memory_order_release);
        g_intensity.store(std::clamp(settings.vignette.intensity, 0.05f, 1.0f),
                          std::memory_order_release);
        g_vignetteColor.store(settings.vignette.color, std::memory_order_release);
        g_lootRange.store(std::clamp(settings.lootBeams.range, 4, 64),
                          std::memory_order_release);
        /* Beam count is fixed internally at 64; no user slider. */
        g_maxMarkers.store(64, std::memory_order_release);
        g_beamOpacity.store(std::clamp(settings.lootBeams.opacity, 10, 100) / 100.0f,
                            std::memory_order_release);
        /* Duration is user-adjustable (ms slider); the easing stays an   */
        /* internal ease-out so the slide never drags in the middle.      */
        g_swapDurationMs.store(smoothswap::clampDurationMs(
                settings.smoothInventory.durationMs), std::memory_order_release);
        g_swapCurve.store(static_cast<int>(smoothswap::Curve::EaseOutCubic),
                          std::memory_order_release);
        g_notifySoundEnabled.store(settings.chatNotify.sound, std::memory_order_release);
        g_notifySoundVolume.store(std::clamp(settings.chatNotify.soundVolume, 0, 100) / 100.0f,
                                  std::memory_order_release);
        NotificationAudio::instance().setVolume(g_notifySoundVolume.load(std::memory_order_relaxed));
        g_smoothSwapEnabled.store(settings.smoothInventory.smoothSwap, std::memory_order_release);
        pet::setPetSettings(settings.pet.opacity, settings.pet.sizePercent,
                            settings.pet.speedPercent, settings.pet.smoothFrames);
        if (settings.features[static_cast<std::size_t>(Feature::ParticleInteractions)].enabled) {
            particles::start();
            particles::setEnabled(true);
        }
        particles::setEffect(0, settings.particles.placement);
        particles::setEffect(1, settings.particles.breaking);
        g_noBreakDelayOption.store(settings.noDelay.noBreakDelay, std::memory_order_release);
        std::string trigger(settings.chatNotify.trigger);
        if (!validTriggerText(trigger)) trigger = "arrow";
        std::lock_guard lock(g_stateMutex);
        g_triggerChars.fill(0);
        g_triggerLength = std::min(trigger.size(), g_triggerChars.size());
        std::memcpy(g_triggerChars.data(), trigger.data(), g_triggerLength);
    } catch (...) {
    }
}

void setExpandedFeatureEnabled(std::size_t index, bool enabled) noexcept {
    if (index < FeatureCount)
        g_enabled[index].store(enabled, std::memory_order_release);
    if (index == static_cast<std::size_t>(Feature::ParticleInteractions)) {
        if (enabled) particles::start();
        particles::setEnabled(enabled);
    }
}

bool applyExpandedConfig(Settings& settings, std::size_t index, std::string_view key,
                         std::string_view value, std::string& error) noexcept {
    try {
        if (index == static_cast<std::size_t>(Feature::Pet)) {
            int parsed{};
            if (key == "opacity") {
                if (!parseRangedIntValue(value, 10, 100, parsed)) {
                    error = "Pet opacity must be between 10 and 100.";
                    return false;
                }
                settings.pet.opacity = parsed;
                return true;
            }
            if (key == "sizePercent") {
                if (!parseRangedIntValue(value, 50, 200, parsed)) {
                    error = "Pet size must be between 50 and 200.";
                    return false;
                }
                settings.pet.sizePercent = parsed;
                return true;
            }
            if (key == "speedPercent") {
                if (!parseRangedIntValue(value, 25, 200, parsed)) {
                    error = "Pet speed must be between 25 and 200.";
                    return false;
                }
                settings.pet.speedPercent = parsed;
                return true;
            }
            if (key == "smoothFrames") {
                if (value != "true" && value != "false") {
                    error = "Frame smoothness must be true or false.";
                    return false;
                }
                settings.pet.smoothFrames = value == "true";
                return true;
            }
        }
        if (index == static_cast<std::size_t>(Feature::ChatNotify)) {
            if (key == "trigger" || key == "trigger_draft") {
                std::string text(value);
                if (!validTriggerText(text)) {
                    error = "Trigger must be 1 to 64 printable characters and not whitespace-only.";
                    return false;
                }
                settings.chatNotify.trigger = std::move(text);
                return true;
            }
            if (key == "sound") {
                if (value != "true" && value != "false") {
                    error = "Notification sound must be true or false.";
                    return false;
                }
                settings.chatNotify.sound = value == "true";
                return true;
            }
            if (key == "soundVolume") {
                int parsed{};
                if (!parseRangedIntValue(value, 0, 100, parsed)) {
                    error = "Sound volume must be between 0 and 100.";
                    return false;
                }
                settings.chatNotify.soundVolume = parsed;
                return true;
            }
        }
        if (index == static_cast<std::size_t>(Feature::DamageVignette)) {
            if (key == "maxHealth") {
                int parsed{};
                if (!parseVignetteMaxHealthValue(value, parsed)) {
                    error = "Max health is invalid.";
                    return false;
                }
                settings.vignette.maxHealth = parsed;
                return true;
            }
            if (key == "threshold") {
                float parsed{};
                if (!parseVignetteThresholdValue(value, parsed)) {
                    error = "Threshold is invalid.";
                    return false;
                }
                settings.vignette.threshold = parsed;
                return true;
            }
            if (key == "intensity") {
                float parsed{};
                if (!parseVignetteIntensityValue(value, parsed)) {
                    error = "Intensity is invalid.";
                    return false;
                }
                settings.vignette.intensity = parsed;
                return true;
            }
            if (key == "color") {
                std::uint32_t parsed{};
                if (!parseColorValue(value, parsed)) {
                    error = "Color is invalid.";
                    return false;
                }
                settings.vignette.color = parsed;
                return true;
            }
        }
        if (index == static_cast<std::size_t>(Feature::LootBeams)) {
            if (key == "range") {
                int parsed{};
                if (!parseLootRangeValue(value, parsed)) {
                    error = "Range must be between 4 and 64.";
                    return false;
                }
                settings.lootBeams.range = parsed;
                return true;
            }
        }
        if (index == static_cast<std::size_t>(Feature::NoBreakDelay)) {
            if (key == "noBreakDelay" || key == "noXpBottleDelay") {
                if (value != "true" && value != "false") {
                    error = "No Delay options must be true or false.";
                    return false;
                }
                if (key == "noBreakDelay")
                    settings.noDelay.noBreakDelay = value == "true";
                else
                    settings.noDelay.noXpBottleDelay = value == "true";
                return true;
            }
        }
        if (index == static_cast<std::size_t>(Feature::SmoothInventory)) {
            if (key == "durationMs") {
                int parsed{};
                if (!parseSwapDurationValue(value, parsed)) {
                    error = "Animation length must be between 80 and 900 milliseconds.";
                    return false;
                }
                settings.smoothInventory.durationMs = parsed;
                return true;
            }
            if (key == "smoothSwap") {
                if (value != "true" && value != "false") {
                    error = "Smooth swap must be true or false.";
                    return false;
                }
                settings.smoothInventory.smoothSwap = value == "true";
                return true;
            }
            if (key == "smoothHotbar") {
                if (value != "true" && value != "false") {
                    error = "Smooth hotbar must be true or false.";
                    return false;
                }
                settings.smoothInventory.smoothHotbar = value == "true";
                return true;
            }
            if (key == "hotbarSpeed") {
                int parsed{};
                if (!parseHotbarSpeedValue(value, parsed)) {
                    error = "Hotbar speed must be between 2 and 40.";
                    return false;
                }
                settings.smoothInventory.hotbarSpeed = parsed;
                return true;
            }
        }
        if (index == static_cast<std::size_t>(Feature::ParticleInteractions)) {
            if (key == "placement" || key == "breaking") {
                if (value != "true" && value != "false") {
                    error = "Particle options must be true or false.";
                    return false;
                }
                const bool on = value == "true";
                if (key == "placement") settings.particles.placement = on;
                else if (key == "breaking") settings.particles.breaking = on;
                return true;
            }
        }
        if (index == static_cast<std::size_t>(Feature::QuickSwap)) {
            if (key == "resetToggle") {
                if (value != "true" && value != "false") {
                    error = "Reset toggle must be true or false.";
                    return false;
                }
                settings.quickSwap.resetToggle = value == "true";
                return true;
            }
        }
        error = "Unknown expanded module setting.";
        return false;
    } catch (...) {
        error = "Expanded module setting update failed.";
        return false;
    }
}

bool installExpandedHooks(Diagnostics& diagnostics, bool verifiedImage) noexcept {
    bool resume{};
    try {
        if (!verifiedImage) {
            diagnostics.record(Severity::Error, "EXPANDED_IMAGE_REJECTED",
                "Expanded hooks refused: engine build ID does not match the verified 1.26.70 image.");
            return false;
        }
        std::lock_guard lock(g_installMutex);
        if (g_hookInstalled.load(std::memory_order_acquire)) {
            g_dispatchEnabled.store(true, std::memory_order_release);
            resume = true;
        } else {
            const auto base = g_base.load(std::memory_order_acquire);
            const auto read = g_read.load(std::memory_order_acquire);
            if (!base || !read) {
                diagnostics.record(Severity::Error, "EXPANDED_IMAGE_MISSING",
                    "Expanded hooks refused: verified image base or safe reader is unavailable.");
                return false;
            }
            // Per-site fault isolation: a site whose bytes were rewritten
            // by a co-installed mod (or any other mismatch) disables only
            // the feature that needs it, never the whole group.
            std::array<std::uintptr_t, VerifiedSiteCount> addresses{};
            std::array<bool, VerifiedSiteCount> siteOk{};
            // Overlay mode: when BedrockTools is resident, let it resolve
            // the sites it knows with its own scanner and trust that
            // result (cross-checked against the expected 1.26.70 offset)
            // instead of re-verifying bytes BedrockTools may already have
            // hooked. Unmapped sites keep EvenBetter's own verification.
            const bool overlay = bedrocktools::present();
            if (overlay) {
                particle_interactions::probeLog(
                    "EB overlay: BedrockTools API detected; mapped sites resolve via BedrockTools");
                diagnostics.record(Severity::Info, "EXPANDED_OVERLAY_BEDROCKTOOLS",
                    "BedrockTools API detected; shared sites resolve through BedrockTools (overlay mode).");
            }
            constexpr std::array<int, VerifiedSiteCount> kOverlaySignatureIds{{
                bedrocktools::kSigGuiDataAddMessage,
                bedrocktools::kSigActorGetNameTag,
                -1, // ActorGetHealthWrapper: no BedrockTools equivalent
                -1, // ActorQueryHurtTime: no BedrockTools equivalent
                bedrocktools::kSigItemRendererRenderGuiItemNew,
                bedrocktools::kSigChatScreenOpen,
                bedrocktools::kSigGameModeStartDestroyBlock,
                -1, // GameModeContinueDestroyBlock: no BedrockTools equivalent
            }};
            const auto hookPriority = overlay ? pl::memory::HookPriority::Low
                                              : pl::memory::HookPriority::Normal;
            for (std::size_t i = 0; i < VerifiedSiteCount; ++i) {
                const auto& site = VerifiedSites[i];
                const auto address = base + site.expected;
                if (overlay && kOverlaySignatureIds[i] >= 0) {
                    const auto resolved = bedrocktools::resolveSignature(
                        static_cast<std::uint16_t>(kOverlaySignatureIds[i]));
                    if (resolved == address) {
                        siteOk[i] = true;
                        addresses[i] = address;
                        char line[160];
                        std::snprintf(line, sizeof(line),
                            "EB overlay site: %.*s via BedrockTools API",
                            int(site.id.size()), site.id.data());
                        particle_interactions::probeLog(line);
                        continue;
                    }
                    char line[192];
                    std::snprintf(line, sizeof(line),
                        "EB overlay site: %.*s BedrockTools resolved %s; falling back to byte verification",
                        int(site.id.size()), site.id.data(),
                        resolved ? "a different offset" : "nothing");
                    particle_interactions::probeLog(line);
                }
                siteOk[i] = matchesVerifiedSignature(address, site.signature, read);
                if (siteOk[i]) {
                    addresses[i] = address;
                } else {
                    char line[160];
                    std::snprintf(line, sizeof(line), "EB site FAILED: %.*s (feature using it stays off)",
                        int(site.id.size()), site.id.data());
                    particle_interactions::probeLog(line);
                    diagnostics.record(Severity::Warning, "EXPANDED_SITE_SKIPPED", line);
                }
            }
            if (!siteOk[0] && !siteOk[2]) {
                diagnostics.record(Severity::Error, "EXPANDED_NO_USABLE_SITES",
                    "Expanded hooks refused: neither chat nor health sites verified.");
                return false;
            }
            if (siteOk[2]) g_healthFn.store(reinterpret_cast<ActorGetHealthFn>(addresses[2]),
                             std::memory_order_release);
            if (siteOk[3]) g_hurtFn.store(reinterpret_cast<ActorHurtTimeFn>(addresses[3]),
                           std::memory_order_release);
            if (siteOk[1]) g_nameTagFn.store(reinterpret_cast<ActorGetNameTagFn>(addresses[1]),
                              std::memory_order_release);
            if (siteOk[0]) {
                __atomic_store_n(&g_guiOriginal, nullptr, __ATOMIC_RELEASE);
                g_guiHook = pl::memory::HookHandle(reinterpret_cast<void*>(addresses[0]),
                        reinterpret_cast<void*>(&guiDataAddMessageDetour), &g_guiOriginal,
                        hookPriority);
                const auto original = __atomic_load_n(&g_guiOriginal, __ATOMIC_ACQUIRE);
                if (!g_guiHook.installed() || !original) {
                    g_guiHook.reset();
                    __atomic_store_n(&g_guiOriginal, nullptr, __ATOMIC_RELEASE);
                    particle_interactions::probeLog("EB gui hook install FAILED (chat notify off, others continue)");
                    diagnostics.record(Severity::Error, "EXPANDED_HOOK_FAILED",
                        "Expanded GuiData hook was not installed; other expanded features continue.");
                }
            }
            __atomic_store_n(&g_swapOriginal, nullptr, __ATOMIC_RELEASE);
            if (siteOk[4]) g_swapHook = pl::memory::HookHandle(reinterpret_cast<void*>(addresses[4]),
                    reinterpret_cast<void*>(&renderGuiItemDetour), &g_swapOriginal,
                    hookPriority);
            if (!siteOk[4] || !g_swapHook.installed()
                || !__atomic_load_n(&g_swapOriginal, __ATOMIC_ACQUIRE)) {
                g_swapHook.reset();
                __atomic_store_n(&g_swapOriginal, nullptr, __ATOMIC_RELEASE);
                g_swapDrawActive.store(false, std::memory_order_release);
                diagnostics.record(Severity::Info, "EXPANDED_SWAP_HOOK_SKIPPED",
                    "Gui item renderer hook was not installed; smooth swapping stays inactive and every other module keeps working.");
            } else {
                diagnostics.record(Severity::Info, "EXPANDED_SWAP_HOOK_ATTACHED",
                    "Verified 1.26.70 gui item renderer site attached for the smooth swap animation.");
            }
            /* Optional hooks, each fail-open: a failed attach disables only */
            /* its own behaviour and never blocks the original game call.     */
            auto attachOptional = [&](std::size_t index, void* detour, void** original,
                                      pl::memory::HookHandle& handle, const char* code) {
                __atomic_store_n(original, nullptr, __ATOMIC_RELEASE);
                handle = pl::memory::HookHandle(reinterpret_cast<void*>(addresses[index]),
                        detour, original, hookPriority);
                if (!handle.installed() || !__atomic_load_n(original, __ATOMIC_ACQUIRE)) {
                    handle.reset();
                    __atomic_store_n(original, nullptr, __ATOMIC_RELEASE);
                    diagnostics.record(Severity::Info, code,
                        "Optional verified 1.26.70 hook was not installed; its feature stays inactive.");
                    return false;
                }
                return true;
            };
            if (siteOk[5]) attachOptional(5, reinterpret_cast<void*>(&chatScreenOpenDetour),
                           &g_chatScreenOriginal, g_chatScreenHook,
                           "EXPANDED_CHAT_SCREEN_HOOK_SKIPPED");
            if (siteOk[6]) attachOptional(6, reinterpret_cast<void*>(&startDestroyDetour),
                           &g_startDestroyOriginal, g_startDestroyHook,
                           "EXPANDED_START_DESTROY_HOOK_SKIPPED");
            if (siteOk[7]) attachOptional(7, reinterpret_cast<void*>(&continueDestroyDetour),
                           &g_continueDestroyOriginal, g_continueDestroyHook,
                           "EXPANDED_CONTINUE_DESTROY_HOOK_SKIPPED");
            g_hookInstalled.store(true, std::memory_order_release);
            g_dispatchEnabled.store(true, std::memory_order_release);
            diagnostics.record(Severity::Info, "EXPANDED_HOOKS_ATTACHED",
                "Verified expanded-module sites attached; unresolved mechanisms remain fail-open alternatives.");
            resume = true;
        }
    } catch (...) {
        return false;
    }
    if (resume) resumeEvenBetterModuleHooks();
    return true;
}

void setExpandedImage(std::uintptr_t base, ExpandedRead read) noexcept {
    try {
        g_base.store(base, std::memory_order_release);
        g_read.store(read, std::memory_order_release);
    } catch (...) {
    }
}

bool expandedDispatchReady() noexcept {
    return g_dispatchEnabled.load(std::memory_order_acquire)
            && g_hookInstalled.load(std::memory_order_acquire)
            && g_base.load(std::memory_order_acquire) != 0
            && g_read.load(std::memory_order_acquire) != nullptr;
}

bool expandedHooksResident() noexcept {
    return g_hookInstalled.load(std::memory_order_acquire);
}

void expandedOnTick(void* localPlayer) noexcept {
    try {
        if (!g_dispatchEnabled.load(std::memory_order_acquire)) return;
        const auto address = reinterpret_cast<std::uintptr_t>(localPlayer);
        g_localPlayer.store(address, std::memory_order_release);
        if (g_enabled[static_cast<std::size_t>(Feature::ChatNotify)].load(
                std::memory_order_relaxed)) {
            if (address != g_lastNamedPlayer || ++g_localNameTickCounter >= 100U) {
                g_lastNamedPlayer = address;
                g_localNameTickCounter = 0U;
                refreshLocalName(localPlayer);
            }
        }
        refreshSwapAnimation(localPlayer);
        if (!g_enabled[static_cast<std::size_t>(Feature::DamageVignette)].load(
                    std::memory_order_acquire)) {
            if (g_vignetteStrength.load(std::memory_order_relaxed) != 0.0f)
                g_vignetteStrength.store(0.0f, std::memory_order_release);
            if (g_lastHurtTime.load(std::memory_order_relaxed) != 0)
                g_lastHurtTime.store(0, std::memory_order_release);
            return;
        }
        const auto healthFn = g_healthFn.load(std::memory_order_acquire);
        const auto hurtFn = g_hurtFn.load(std::memory_order_acquire);
        if (healthFn && address) {
            const int health = healthFn(localPlayer);
            if (health > 0 && health <= 1000) {
                g_health.store(health, std::memory_order_release);
                const float maximum = static_cast<float>(std::max(1, g_maxHealth.load(
                        std::memory_order_acquire)));
                const float ratio = std::clamp(static_cast<float>(health) / maximum, 0.0f, 1.0f);
                const float threshold = g_threshold.load(std::memory_order_acquire);
                const float intensity = g_intensity.load(std::memory_order_acquire);
                const float strength = ratio < threshold
                        ? std::clamp((threshold - ratio) / threshold, 0.0f, 1.0f) * intensity
                        : 0.0f;
                g_vignetteStrength.store(strength, std::memory_order_release);
            }
        }
        if (hurtFn && address) {
            const int hurt = hurtFn(localPlayer);
            const int previous = g_lastHurtTime.exchange(hurt, std::memory_order_acq_rel);
            if (hurt > 0 && previous == 0)
                g_damagePulseAt.store(nowNs(), std::memory_order_release);
        }
    } catch (...) {
    }
}

void expandedOnRender(void* levelRenderer, void* screenContext, void* parameters) noexcept {
    static_cast<void>(parameters);
    try {
        if (!g_dispatchEnabled.load(std::memory_order_acquire)) return;
        if (!g_idsReady.load(std::memory_order_acquire)) return;

        if (g_swapDrawActive.load(std::memory_order_acquire)) {
            std::lock_guard lock(g_inventoryMutex);
            g_swapAnimator.beginFrame();
        }

        const bool chatEnabled = g_enabled[static_cast<std::size_t>(Feature::ChatNotify)].load(
                std::memory_order_relaxed);
        const bool chatWantDraw = chatEnabled && g_chatBadgePending.load(std::memory_order_acquire);
        const bool vignetteEnabled = g_enabled[static_cast<std::size_t>(Feature::DamageVignette)]
                .load(std::memory_order_relaxed);
        const bool lootEnabled = g_enabled[static_cast<std::size_t>(Feature::LootBeams)].load(
                std::memory_order_relaxed);
        const bool petEnabled = g_enabled[static_cast<std::size_t>(Feature::Pet)].load(
                std::memory_order_relaxed);

        const bool needOverlayClear =
            (!petEnabled && g_petOverlayActive.load(std::memory_order_relaxed)) ||
            (!chatWantDraw && g_chatOverlayActive.load(std::memory_order_relaxed)) ||
            (!vignetteEnabled && g_vignetteOverlayActive.load(std::memory_order_relaxed));

        if (!chatWantDraw && !vignetteEnabled && !lootEnabled && !petEnabled && !needOverlayClear) {
            return;
        }

        const auto surface = pl::modmenu::getHudSurfaceSize();
        if (!std::isfinite(surface.width) || !std::isfinite(surface.height)
            || surface.width <= 1.0f || surface.height <= 1.0f)
            return;

        const auto now = nowNs();
        static const std::vector<pl::modmenu::DrawCommand> kEmptyCommands{};
        thread_local std::vector<pl::modmenu::DrawCommand> t_chatCommands;
        thread_local std::vector<pl::modmenu::DrawCommand> t_vignetteCommands;
        thread_local std::vector<pl::modmenu::DrawCommand> t_petCommands;

        // 1. Chat Notify unread badge
        if (chatWantDraw) {
            t_chatCommands.clear();
            constexpr float badgeSize = 20.0f;
            const double seconds = static_cast<double>(now) / 1000000000.0;
            const float vibrate = static_cast<float>(std::sin(seconds * 28.0) * 1.4);
            const float badgeX = -20000.0f + 36.0f + vibrate;
            constexpr float badgeY = 36.0f;
            appendRect(t_chatCommands, badgeX, badgeY, badgeSize, badgeSize,
                       0xffe53935u, badgeSize * 0.5f);
            appendText(t_chatCommands, "!", badgeX + 7.0f, badgeY + 2.0f, 15.0f,
                       0xffffffffu);
            submit(g_moduleIds[static_cast<std::size_t>(Feature::ChatNotify)], t_chatCommands);
            g_chatOverlayActive.store(true, std::memory_order_relaxed);
        } else if (g_chatOverlayActive.exchange(false, std::memory_order_relaxed)) {
            submit(g_moduleIds[static_cast<std::size_t>(Feature::ChatNotify)], kEmptyCommands);
        }

        // 2. Damage Vignette (quantized + cached so steady health skips rebuild & IPC)
        if (vignetteEnabled) {
            const float damagePulse = pulseAlpha(
                    g_damagePulseAt.load(std::memory_order_acquire), now, 0.6);
            const float strength = std::clamp(
                    g_vignetteStrength.load(std::memory_order_acquire)
                    + std::clamp(damagePulse, 0.0f, 1.0f) * g_intensity.load(
                            std::memory_order_acquire),
                    0.0f, 1.0f);
            if (strength > 0.02f) {
                const auto color = g_vignetteColor.load(std::memory_order_acquire);
                const auto qStrength = static_cast<std::uint64_t>(strength * 255.0f + 0.5f);
                const auto qW = static_cast<std::uint64_t>(static_cast<std::uint16_t>(surface.width));
                const auto qH = static_cast<std::uint64_t>(static_cast<std::uint16_t>(surface.height));
                const std::uint64_t key =
                    (static_cast<std::uint64_t>(color) << 32U) ^
                    (qW << 16U) ^ (qH << 4U) ^ qStrength ^ 0x8000000000000000ULL;
                if (!g_vignetteOverlayActive.load(std::memory_order_relaxed) ||
                    g_vignetteCacheKey.load(std::memory_order_relaxed) != key) {
                    t_vignetteCommands.clear();
                    appendRadialVignette(t_vignetteCommands, surface.width, surface.height,
                                         color, strength);
                    submit(g_moduleIds[static_cast<std::size_t>(Feature::DamageVignette)],
                           t_vignetteCommands);
                    g_vignetteCacheKey.store(key, std::memory_order_relaxed);
                    g_vignetteOverlayActive.store(true, std::memory_order_relaxed);
                }
            } else if (g_vignetteOverlayActive.exchange(false, std::memory_order_relaxed)) {
                g_vignetteCacheKey.store(0, std::memory_order_relaxed);
                submit(g_moduleIds[static_cast<std::size_t>(Feature::DamageVignette)], kEmptyCommands);
            }
        } else if (g_vignetteOverlayActive.exchange(false, std::memory_order_relaxed)) {
            g_vignetteCacheKey.store(0, std::memory_order_relaxed);
            submit(g_moduleIds[static_cast<std::size_t>(Feature::DamageVignette)], kEmptyCommands);
        }

        // 3. Loot Beams world pass
        if (lootEnabled && levelRenderer && screenContext) {
            const auto base = g_base.load(std::memory_order_acquire);
            const auto read = g_read.load(std::memory_order_acquire);
            const auto localPlayer = reinterpret_cast<void*>(g_localPlayer.load(
                    std::memory_order_acquire));
            if (localPlayer && base && read) {
                const auto lrAddr = reinterpret_cast<std::uintptr_t>(levelRenderer);
                const auto lpAddr = reinterpret_cast<std::uintptr_t>(localPlayer);
                std::uintptr_t playerRendererPtr{};
                std::uintptr_t renderLevelPtr{};
                std::uintptr_t lpVtable{};
                std::uintptr_t lpLevelPtr{};
                const bool localPlayerLiveInLevel =
                    lrAddr >= 0x1000 && lpAddr >= 0x1000 &&
                    read(&playerRendererPtr, lrAddr + 0x440, sizeof(playerRendererPtr)) &&
                    playerRendererPtr >= 0x1000 &&
                    read(&renderLevelPtr, playerRendererPtr + 0x1140, sizeof(renderLevelPtr)) &&
                    renderLevelPtr >= 0x1000 &&
                    read(&lpVtable, lpAddr, sizeof(lpVtable)) &&
                    lpVtable == base + 0x13ba10b8 &&
                    read(&lpLevelPtr, lpAddr + 0x1f0, sizeof(lpLevelPtr)) &&
                    lpLevelPtr == renderLevelPtr;

                if (localPlayerLiveInLevel) {
                    std::array<WorldBeam, 64> beams{};
                    std::size_t beamCount{};
                    std::array<void*, 64> actors{};
                    std::array<float, 64> distances{};
                    const int range = g_lootRange.load(std::memory_order_relaxed);
                    const float extent = static_cast<float>(range);
                    const std::size_t actorCount = combat::collectNearbyActors(
                            localPlayer, extent, actors.data(), distances.data(), actors.size(), read);
                    const int maxMarkers = g_maxMarkers.load(std::memory_order_relaxed);
                    const float opacity = g_beamOpacity.load(std::memory_order_relaxed);
                    const double seconds = static_cast<double>(now) / 1000000000.0;
                    const float invRange = 1.0f / std::max(1.0f, extent);
                    std::size_t lootCount{};
                    for (std::size_t i = 0; i < actorCount && i < actors.size()
                         && lootCount < static_cast<std::size_t>(maxMarkers); ++i) {
                        void* actor = actors[i];
                        if (!actor || actor == localPlayer || !std::isfinite(distances[i])
                            || distances[i] < 0.0f || distances[i] > extent)
                            continue;
                        if (!isItemActor(actor, base, read)) continue;
                        const auto stack = reinterpret_cast<std::uintptr_t>(actor) + kItemActorStack;
                        const auto nameOpt = readNativeItemName(stack, base, read);
                        if (!nameOpt) continue;
                        const std::string_view labelView = nameOpt->view();
                        if (labelView.empty()) continue;
                        const std::string label(labelView);
                        if (!items::hasRarity(label) || beamCount >= beams.size()) continue;
                        const auto position = readActorPosition(actor, read);
                        if (!position.valid) continue;
                        const float fade = 1.0f - std::clamp(distances[i] * invRange, 0.0f, 0.85f);
                        const auto color = items::beamColorFor(label);
                        const float pulse = 0.88f + 0.12f * static_cast<float>(
                                std::sin(seconds * 2.2 + distances[i]));
                        const float smoothFade = fade * fade * (3.0f - 2.0f * fade);
                        const float alpha = std::clamp(0.45f + 0.25f * smoothFade,
                                                       0.0f, 0.70f) * pulse * opacity;
                        beams[beamCount++] = WorldBeam{
                                position.base, 0.055f + 0.02f * smoothFade,
                                1.05f + 1.35f * smoothFade, withAlpha(color, alpha)};
                        ++lootCount;
                    }
                    if (beamCount > 0) {
                        combat::drawWorldOverlay(levelRenderer, screenContext, beams.data(), beamCount,
                                                 nullptr, 0, read);
                    }
                }
            }
        }

        // 4. Pet Companion HUD overlay
        if (petEnabled) {
            t_petCommands.clear();
            pet::appendPetCommands(surface.width, surface.height, now, t_petCommands);
            submit(g_moduleIds[static_cast<std::size_t>(Feature::Pet)], t_petCommands);
            g_petOverlayActive.store(!t_petCommands.empty(), std::memory_order_relaxed);
        } else if (g_petOverlayActive.exchange(false, std::memory_order_relaxed)) {
            submit(g_moduleIds[static_cast<std::size_t>(Feature::Pet)], kEmptyCommands);
        }
    } catch (...) {
    }
}

void clearExpandedOverlays() noexcept {
    try {
        g_chatBadgePending.store(false, std::memory_order_release);
        g_petOverlayActive.store(false, std::memory_order_release);
        g_chatOverlayActive.store(false, std::memory_order_release);
        g_vignetteOverlayActive.store(false, std::memory_order_release);
        g_vignetteCacheKey.store(0, std::memory_order_release);
        pet::resetPet();
        clearSwapAnimation();
        if (!g_idsReady.load(std::memory_order_acquire)) return;
        std::vector<pl::modmenu::DrawCommand> empty;
        for (std::size_t i = FirstExpandedFeature; i < FeatureCount; ++i)
            submit(g_moduleIds[i], empty);
    } catch (...) {
    }
}

void shutdownExpandedFeatures() noexcept {
    try {
        g_dispatchEnabled.store(false, std::memory_order_release);
        for (int attempt = 0; attempt < 128
             && g_activeDetours.load(std::memory_order_acquire) != 0; ++attempt)
            std::this_thread::sleep_for(std::chrono::microseconds(100));
        g_chatPingAt.store(0, std::memory_order_release);
        g_chatBadgePending.store(false, std::memory_order_release);
        g_damagePulseAt.store(0, std::memory_order_release);
        g_vignetteStrength.store(0.0f, std::memory_order_release);
        g_lastHurtTime.store(0, std::memory_order_release);
        g_localPlayer.store(0, std::memory_order_release);
        clearSwapAnimation();
        /* Closed last: the wait loop above has already drained every detour, so */
        /* no AAudio data callback can still be running against this module. */
        NotificationAudio::instance().close();
    } catch (...) {
    }
}

void triggerExpandedChatPing() noexcept {
    try {
        g_chatPingAt.store(nowNs(), std::memory_order_release);
        g_chatBadgePending.store(true, std::memory_order_release);
        if (g_notifySoundEnabled.load(std::memory_order_acquire))
            NotificationAudio::instance().play();
    } catch (...) {
    }
}

}
