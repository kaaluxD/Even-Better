#include "SwordAxeSwapModule.hpp"

#include "Diagnostics.hpp"
#include "SwordAxeIcons.hpp"
#include "ExactEngineSites.hpp"
#include "NativeItemName.hpp"
#include "VerifiedSites.hpp"

#include <pl/ModMenu.hpp>
#include <pl/memory/Hook.hpp>

#include <atomic>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

namespace evenbetter {
namespace {

/* Sword Axe Swap (module by Electrocharge, integrated with permission):  */
/* tapping the SWAP button toggles the held hotbar item between a sword   */
/* and an axe. Kyle integration notes: execution runs on the exact        */
/* 1.26.70 Player::normalTick site (signature-verified, shared with the   */
/* Chestplate module and chained through the preloader), items are read   */
/* with the snapshot-stable native name reader, and the swap itself only  */
/* writes the selected hotbar index - items are never moved or copied.    */
constexpr const char* kButtonId = "evenbetter.utilitiesswap.toolbutton";

using NormalTickFn = void (*)(void*);

std::atomic<bool> g_moduleEnabled{true};
std::atomic<bool> g_showButton{true};
std::atomic<bool> g_swapRequested{false};
std::atomic<bool> g_hooksInstalled{false};
std::uintptr_t g_imageBase{};
SwordAxeRead g_read{};
void* g_tickOriginal{};
pl::memory::HookHandle g_tickHook;
bool g_buttonRegistered{};
std::string g_buttonModuleId;
std::string g_buttonModId;
/* The button shows the weapon you can switch TO - with its vanilla
   texture and material (holding a diamond sword with an iron axe in the
   hotbar shows the iron axe) - on Levi Launcher's empty button base. */
struct ButtonIcon {
    swordaxe_icons::Material material{swordaxe_icons::Material::Diamond};
    swordaxe_icons::Weapon weapon{swordaxe_icons::Weapon::Sword};
    bool operator==(const ButtonIcon&) const noexcept = default;
};
ButtonIcon g_buttonIcon{};

enum class HeldKind { Other, Sword, Axe };

struct ClassifiedStack {
    HeldKind kind{HeldKind::Other};
    swordaxe_icons::Material material{swordaxe_icons::Material::Iron};
};

ClassifiedStack classifyStackDetailed(std::uintptr_t stack) noexcept {
    ClassifiedStack result;
    const auto name = readNativeItemName(stack, g_imageBase, g_read);
    if (!name) return result;
    const std::string_view view = name->view();
    using Material = swordaxe_icons::Material;
    if (view.find("wooden_") != std::string_view::npos) result.material = Material::Wooden;
    else if (view.find("stone_") != std::string_view::npos) result.material = Material::Stone;
    else if (view.find("copper_") != std::string_view::npos) result.material = Material::Copper;
    else if (view.find("golden_") != std::string_view::npos) result.material = Material::Golden;
    else if (view.find("diamond_") != std::string_view::npos) result.material = Material::Diamond;
    else if (view.find("netherite_") != std::string_view::npos) result.material = Material::Netherite;
    else result.material = Material::Iron;
    if (view.find("_sword") != std::string_view::npos) result.kind = HeldKind::Sword;
    else if (view.find("pickaxe") == std::string_view::npos
             && view.find("_axe") != std::string_view::npos) result.kind = HeldKind::Axe;
    return result;
}

HeldKind classifyStack(std::uintptr_t stack) noexcept {
    return classifyStackDetailed(stack).kind;
}

template <typename T>
bool readValue(std::uintptr_t address, T& value) noexcept {
    return g_read && g_read(&value, address, sizeof(T));
}

std::atomic<std::uint64_t> g_lastHotbarSignature{0};

std::uint64_t computeHotbarSignature(std::uintptr_t slotsBase, std::int32_t selected) noexcept {
    std::uint64_t hash = 0xcbf29ce484222325ULL ^ static_cast<std::uint64_t>(selected + 1);
    for (int slot = 0; slot < 9; ++slot) {
        const std::uintptr_t stack = slotsBase + static_cast<std::size_t>(slot) * 0x98;
        std::uintptr_t itemCounter{};
        std::uint16_t countAndValid{};
        (void)readValue(stack + 0x08, itemCounter);
        (void)readValue(stack + 0x22, countAndValid);
        hash ^= itemCounter + 0x9e3779b97f4a7c15ULL + (hash << 6U) + (hash >> 2U);
        hash ^= static_cast<std::uint64_t>(countAndValid);
    }
    return hash ? hash : 1ULL;
}

/* Classifies the held stack and, when it is a sword/axe, finds the first
   hotbar stack the swap would jump to (same scan as performSwap). */
bool classifyHeldTarget(void* player, ButtonIcon& icon, bool forceScan = false) noexcept {
    if (!player || !g_imageBase || !g_read) return false;
    const auto playerAddress = reinterpret_cast<std::uintptr_t>(player);
    std::uintptr_t proxy{};
    std::uintptr_t table{};
    if (!readValue(playerAddress + 0x5a8, proxy) || !proxy) return false;
    if (!readValue(proxy, table) || table != g_imageBase + 0x13e34ee8) return false;
    std::int32_t selected{};
    if (!readValue(proxy + 0x10, selected) || selected < 0 || selected >= 9) return false;
    std::uintptr_t inventory{};
    if (!readValue(proxy + 0xb8, inventory) || !inventory) return false;
    if (!readValue(inventory, table) || table != g_imageBase + 0x13e39490) return false;
    std::array<std::uintptr_t, 2> slots{};
    if (!readValue(inventory + 0x140, slots) || !slots[0] || slots[1] < slots[0]
        || slots[1] - slots[0] != 36 * 0x98) return false;

    const std::uint64_t sig = computeHotbarSignature(slots[0], selected);
    if (!forceScan && sig == g_lastHotbarSignature.load(std::memory_order_relaxed)) {
        return false;
    }
    g_lastHotbarSignature.store(sig, std::memory_order_relaxed);

    const auto held = classifyStackDetailed(slots[0] + static_cast<std::size_t>(selected) * 0x98);
    /* Sword -> axe; axe, empty hand or anything else -> sword first. */
    const HeldKind wanted = held.kind == HeldKind::Sword ? HeldKind::Axe : HeldKind::Sword;
    for (int slot = 0; slot < 9; ++slot) {
        if (slot == selected) continue;
        const auto candidate = classifyStackDetailed(slots[0] + static_cast<std::size_t>(slot) * 0x98);
        if (candidate.kind != wanted) continue;
        icon = ButtonIcon{candidate.material,
            wanted == HeldKind::Sword ? swordaxe_icons::Weapon::Sword
                                      : swordaxe_icons::Weapon::Axe};
        return true;
    }
    return false;
}

void refreshButtonIcon(ButtonIcon icon, bool force = false);

void performSwap(void* player) noexcept {
    if (!player || !g_imageBase || !g_read) return;
    const auto playerAddress = reinterpret_cast<std::uintptr_t>(player);
    std::uintptr_t proxy{};
    std::uintptr_t table{};
    if (!readValue(playerAddress + 0x5a8, proxy) || !proxy) return;
    if (!readValue(proxy, table) || table != g_imageBase + 0x13e34ee8) return;
    std::uint8_t suppressed{};
    if (!readValue(proxy + 0xb0, suppressed) || suppressed) return;
    std::int32_t selected{};
    if (!readValue(proxy + 0x10, selected) || selected < 0 || selected >= 9) return;
    std::uintptr_t inventory{};
    if (!readValue(proxy + 0xb8, inventory) || !inventory) return;
    if (!readValue(inventory, table) || table != g_imageBase + 0x13e39490) return;
    std::array<std::uintptr_t, 2> slots{};
    if (!readValue(inventory + 0x140, slots) || !slots[0] || slots[1] < slots[0]
        || slots[1] - slots[0] != 36 * 0x98) return;
    const auto held = classifyStack(slots[0] + static_cast<std::size_t>(selected) * 0x98);
    /* Sword -> axe; axe, empty hand or anything else -> sword first. */
    const HeldKind wanted = held == HeldKind::Sword ? HeldKind::Axe : HeldKind::Sword;
    for (int slot = 0; slot < 9; ++slot) {
        if (slot == selected) continue;
        if (classifyStack(slots[0] + static_cast<std::size_t>(slot) * 0x98) != wanted) continue;
        auto* selectedSlot = reinterpret_cast<volatile std::int32_t*>(proxy + 0x10);
        *selectedSlot = slot;
        return;
    }
}

void tickDetour(void* player) {
    const auto original = reinterpret_cast<NormalTickFn>(
        __atomic_load_n(&g_tickOriginal, __ATOMIC_ACQUIRE));
    if (original) original(player);
    if (!g_moduleEnabled.load(std::memory_order_acquire)) return;
    if (g_showButton.load(std::memory_order_relaxed)) {
        ButtonIcon icon;
        if (classifyHeldTarget(player, icon, false)) refreshButtonIcon(icon);
    }
    if (!g_swapRequested.exchange(false, std::memory_order_acq_rel)) return;
    try {
        performSwap(player);
        ButtonIcon icon;
        if (classifyHeldTarget(player, icon, true)) refreshButtonIcon(icon, true);
    } catch (...) {
    }
}

bool registerSwordAxeButton(ButtonIcon icon) {
    pl::modmenu::ButtonInfo info{};
    info.buttonId = kButtonId;
    info.moduleId = g_buttonModuleId;
    info.displayName = "Utilities Swap";
    info.modId = g_buttonModId;
    info.behavior = pl::modmenu::ButtonBehavior::Hold;
    info.defaultVisible = true;
    info.normalBgColor = 1;
    info.activeBgColor = 1;
    info.borderColor = 1;
    info.widthScale = 1.0f;
    info.heightScale = 1.0f;
    info.iconFormat = pl::modmenu::ButtonIconFormat::Png;
    info.hideLabelWhenIconPresent = true;
    const auto data = swordaxe_icons::iconFor(icon.material, icon.weapon);
    info.iconData.assign(data.begin(), data.end());
    info.onEvent = [](std::string_view, pl::modmenu::ButtonEvent event, float) {
        if ((event == pl::modmenu::ButtonEvent::Down
             || event == pl::modmenu::ButtonEvent::Click)
            && g_moduleEnabled.load(std::memory_order_acquire))
            g_swapRequested.store(true, std::memory_order_release);
    };
    if (!pl::modmenu::registerButton(info)) return false;
    g_buttonRegistered = true;
    g_buttonIcon = icon;
    return true;
}

void refreshButtonVisibility() {
    const bool wantVisible = g_moduleEnabled.load(std::memory_order_acquire)
            && g_showButton.load(std::memory_order_acquire) && !g_buttonModuleId.empty();
    if (!wantVisible) {
        if (g_buttonRegistered) {
            try { pl::modmenu::unregisterButton(kButtonId); } catch (...) {}
            g_buttonRegistered = false;
        }
        g_swapRequested.store(false, std::memory_order_release);
        return;
    }
    if (g_buttonRegistered) return;
    try {
        registerSwordAxeButton(g_buttonIcon);
    } catch (...) {
        g_buttonRegistered = false;
    }
}

void refreshButtonIcon(ButtonIcon icon, bool force) {
    if (!force && g_buttonRegistered && g_buttonIcon == icon) return;
    if (!g_moduleEnabled.load(std::memory_order_acquire)
        || !g_showButton.load(std::memory_order_acquire) || g_buttonModuleId.empty()) {
        g_buttonIcon = icon;
        return;
    }
    try {
        if (g_buttonRegistered) {
            pl::modmenu::unregisterButton(kButtonId);
            g_buttonRegistered = false;
        }
        registerSwordAxeButton(icon);
    } catch (...) {
        g_buttonRegistered = false;
    }
}

} // namespace

void setSwordAxeEnabled(bool enabled) noexcept {
    g_moduleEnabled.store(enabled, std::memory_order_release);
    g_lastHotbarSignature.store(0, std::memory_order_relaxed);
    if (!enabled) g_swapRequested.store(false, std::memory_order_release);
    refreshButtonVisibility();
}

void applySwordAxeSettings(const Settings& settings) noexcept {
    g_showButton.store(settings.swordAxe.showButton, std::memory_order_release);
    g_lastHotbarSignature.store(0, std::memory_order_relaxed);
    refreshButtonVisibility();
}

bool installSwordAxeHooks(Diagnostics& diagnostics, bool verifiedImage,
                          std::uintptr_t base, SwordAxeRead read) noexcept {
    if (!verifiedImage || !base || !read) {
        diagnostics.record(Severity::Error, "SWORDAXE_IMAGE_REJECTED",
            "Sword Axe Swap hooks refused: verified 1.26.70 image unavailable.");
        return false;
    }
    if (g_hooksInstalled.load(std::memory_order_acquire)) return true;
    try {
        const auto& site = ChestplateExactSites[0];
        const auto tick = base + site.rva;
        if (!matchesVerifiedSignature(tick, site.signature, read)) {
            diagnostics.record(Severity::Error, "SWORDAXE_SIGNATURE_MISMATCH",
                "Sword Axe Swap hooks refused: the verified 1.26.70 tick pattern did not match.");
            return false;
        }
        g_imageBase = base;
        g_read = read;
        __atomic_store_n(&g_tickOriginal, nullptr, __ATOMIC_RELEASE);
        g_tickHook = pl::memory::HookHandle(reinterpret_cast<void*>(tick),
                reinterpret_cast<void*>(&tickDetour), &g_tickOriginal);
        if (!g_tickHook.installed()
            || !__atomic_load_n(&g_tickOriginal, __ATOMIC_ACQUIRE)) {
            g_tickHook.reset();
            g_imageBase = 0;
            g_read = nullptr;
            diagnostics.record(Severity::Info, "SWORDAXE_HOOKS_SKIPPED",
                "Sword Axe Swap tick hook was not installed; the module stays inactive.");
            return false;
        }
        g_hooksInstalled.store(true, std::memory_order_release);
        diagnostics.record(Severity::Info, "SWORDAXE_HOOKS_ATTACHED",
            "Sword Axe Swap tick hook attached on the verified 1.26.70 site.");
        return true;
    } catch (...) {
        diagnostics.record(Severity::Error, "SWORDAXE_HOOKS_FAILED",
            "Sword Axe Swap hook installation raised an exception.");
        return false;
    }
}

void registerSwordAxeButton(const std::string& moduleId, const std::string& modId) {
    g_buttonModuleId = moduleId;
    g_buttonModId = modId;
    refreshButtonVisibility();
}

void shutdownSwordAxeSwap() noexcept {
    setSwordAxeEnabled(false);
    try {
        if (g_buttonRegistered) pl::modmenu::unregisterButton(kButtonId);
    } catch (...) {
    }
    g_buttonRegistered = false;
    g_swapRequested.store(false, std::memory_order_release);
}

}
