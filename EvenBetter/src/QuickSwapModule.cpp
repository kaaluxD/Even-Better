#include "QuickSwapModule.hpp"

#include "Diagnostics.hpp"
#include "QuickSwapIcons.hpp"
#include "VerifiedSites.hpp"

#include <pl/ModMenu.hpp>
#include <pl/memory/Hook.hpp>

#include <atomic>
#include <cstdint>
#include <cstring>
#include <limits>
#include <mutex>
#include <string>
#include <unordered_set>

namespace evenbetter {

void refreshQuickSwapButtonVisibility();

namespace {

/* Quick Swap (friend source port, author Suraj / STRV lineage): while the   */
/* on-screen Quick Swap button is armed, tapping an item in an open       */
/* container transfers it via the game's own auto-place function. Sites   */
/* are exact 1.26.70 RVAs whose byte patterns were verified unique in     */
/* the target binary (selection 0x91fb9a8, autoPlace 0x91f9a30, container */
/* open 0x91f8be0 and close/destructor 0x91f7d64, the latter two already  */
/* in VerifiedSites). No runtime signature scanning is used.              */
constexpr std::uintptr_t kSelectionRva = 0x91fb9a8;
constexpr std::uintptr_t kAutoPlaceRva = 0x91f9a30;
constexpr std::uintptr_t kContainerOpenRva = 0x91f8be0;
constexpr std::uintptr_t kContainerCloseRva = 0x91f7d64;
constexpr const char* kSelectionSig =
    "FD 7B BF A9 FD 03 00 91 08 00 40 F9 08 E9 40 F9 00 01 3F D6 E0 03 1F 2A FD 7B C1 A8 C0 03 5F D6 FF C3 01 D1 FD 7B 03 A9 F7 23 00 F9 F6 57 05 A9";
constexpr const char* kAutoPlaceSig =
    "FF 83 05 D1 FD 7B 10 A9 FC 8B 00 F9 FA 67 12 A9 F8 5F 13 A9 F6 57 14 A9 F4 4F 15 A9 FD 03 04 91 58 D0 3B D5 F3 03 03 2A F4 03 02 AA 08 17 40 F9";
constexpr const char* kButtonId = "evenbetter.quickswap.button";

using SelectFn = std::uint32_t (*)(void*, const std::string&, int);
using AutoPlaceFn = void (*)(void*, int, const std::string&, int);
using ScreenFn = void* (*)(void*, void*, void*, void*, void*, void*, void*, void*);

std::atomic<bool> g_moduleEnabled{true};
std::atomic<bool> g_armed{false};
std::atomic<bool> g_resetToggle{false};
std::atomic<bool> g_containerOpen{false};
std::atomic<bool> g_hooksInstalled{false};
std::mutex g_containersMutex;
std::unordered_set<void*> g_containers;
thread_local bool t_inTransfer = false;

void* g_selectionOriginal{};
void* g_openOriginal{};
void* g_closeOriginal{};
AutoPlaceFn g_autoPlace = nullptr;
pl::memory::HookHandle g_selectionHook;
pl::memory::HookHandle g_openHook;
pl::memory::HookHandle g_closeHook;
bool g_buttonRegistered = false;
std::string g_buttonModuleId;
std::string g_buttonModId;


bool shouldTransfer(void* controller, const std::string& collection, int index) {
    if (!g_moduleEnabled.load(std::memory_order_acquire)
        || !g_armed.load(std::memory_order_acquire) || !g_autoPlace
        || t_inTransfer || index < 0)
        return false;
    if (collection != "container_items" && collection != "inventory_items"
        && collection != "hotbar_items")
        return false;
    std::lock_guard lock(g_containersMutex);
    return controller && g_containers.find(controller) != g_containers.end();
}

std::uint32_t selectionDetour(void* controller, const std::string& collection,
                              int index) {
    try {
        if (shouldTransfer(controller, collection, index)) {
            t_inTransfer = true;
            g_autoPlace(controller, std::numeric_limits<int>::max(), collection, index);
            t_inTransfer = false;
            return 0;
        }
    } catch (...) {
        t_inTransfer = false;
    }
    const auto original = __atomic_load_n(&g_selectionOriginal, __ATOMIC_ACQUIRE);
    return original ? reinterpret_cast<SelectFn>(original)(controller, collection, index)
                    : 0;
}

void* containerOpenDetour(void* a, void* b, void* c, void* d, void* e, void* f,
                          void* g, void* h) {
    const auto original = __atomic_load_n(&g_openOriginal, __ATOMIC_ACQUIRE);
    void* result = original
            ? reinterpret_cast<ScreenFn>(original)(a, b, c, d, e, f, g, h) : nullptr;
    try {
        if (a) {
            std::lock_guard lock(g_containersMutex);
            g_containers.insert(a);
            g_containerOpen.store(true, std::memory_order_release);
        }
    } catch (...) {
    }
    refreshQuickSwapButtonVisibility();
    return result;
}

void* containerCloseDetour(void* a, void* b, void* c, void* d, void* e, void* f,
                           void* g, void* h) {
    try {
        std::lock_guard lock(g_containersMutex);
        const bool removed = g_containers.erase(a) != 0;
        g_containerOpen.store(!g_containers.empty(), std::memory_order_release);
        if (removed && g_resetToggle.load(std::memory_order_acquire))
            g_armed.store(false, std::memory_order_release);
    } catch (...) {
    }
    refreshQuickSwapButtonVisibility();
    const auto original = __atomic_load_n(&g_closeOriginal, __ATOMIC_ACQUIRE);
    return original ? reinterpret_cast<ScreenFn>(original)(a, b, c, d, e, f, g, h)
                    : nullptr;
}

} /* anonymous namespace */

void setQuickSwapEnabled(bool enabled) noexcept {
    g_moduleEnabled.store(enabled, std::memory_order_release);
    if (!enabled) g_armed.store(false, std::memory_order_release);
    refreshQuickSwapButtonVisibility();
}

void applyQuickSwapSettings(const Settings& settings) noexcept {
    g_resetToggle.store(settings.quickSwap.resetToggle, std::memory_order_release);
}

bool installQuickSwapHooks(Diagnostics& diagnostics, bool verifiedImage,
                           std::uintptr_t base, QuickSwapRead read) noexcept {
    if (!verifiedImage || !base || !read) {
        diagnostics.record(Severity::Error, "QUICKSWAP_IMAGE_REJECTED",
            "Quick Swap hooks refused: verified 1.26.70 image unavailable.");
        return false;
    }
    if (g_hooksInstalled.load(std::memory_order_acquire)) return true;
    try {
        const auto selection = base + kSelectionRva;
        const auto autoPlace = base + kAutoPlaceRva;
        const auto open = base + kContainerOpenRva;
        const auto close = base + kContainerCloseRva;
        if (!matchesVerifiedSignature(selection, kSelectionSig, read)
            || !matchesVerifiedSignature(autoPlace, kAutoPlaceSig, read)
            || !matchesVerifiedSignature(open, VerifiedSites[8].signature, read)
            || !matchesVerifiedSignature(close, VerifiedSites[11].signature, read)) {
            diagnostics.record(Severity::Error, "QUICKSWAP_SIGNATURE_MISMATCH",
                "Quick Swap hooks refused: a verified 1.26.70 byte pattern did not match.");
            return false;
        }
        g_autoPlace = reinterpret_cast<AutoPlaceFn>(autoPlace);
        __atomic_store_n(&g_selectionOriginal, nullptr, __ATOMIC_RELEASE);
        g_selectionHook = pl::memory::HookHandle(reinterpret_cast<void*>(selection),
                reinterpret_cast<void*>(&selectionDetour), &g_selectionOriginal);
        __atomic_store_n(&g_openOriginal, nullptr, __ATOMIC_RELEASE);
        g_openHook = pl::memory::HookHandle(reinterpret_cast<void*>(open),
                reinterpret_cast<void*>(&containerOpenDetour), &g_openOriginal);
        __atomic_store_n(&g_closeOriginal, nullptr, __ATOMIC_RELEASE);
        g_closeHook = pl::memory::HookHandle(reinterpret_cast<void*>(close),
                reinterpret_cast<void*>(&containerCloseDetour), &g_closeOriginal);
        if (!g_selectionHook.installed() || !g_openHook.installed()
            || !g_closeHook.installed()
            || !__atomic_load_n(&g_selectionOriginal, __ATOMIC_ACQUIRE)
            || !__atomic_load_n(&g_openOriginal, __ATOMIC_ACQUIRE)
            || !__atomic_load_n(&g_closeOriginal, __ATOMIC_ACQUIRE)) {
            g_selectionHook.reset();
            g_openHook.reset();
            g_closeHook.reset();
            g_autoPlace = nullptr;
            diagnostics.record(Severity::Info, "QUICKSWAP_HOOKS_SKIPPED",
                "Quick Swap hooks were not installed; module stays inactive, game unchanged.");
            return false;
        }
        g_hooksInstalled.store(true, std::memory_order_release);
        diagnostics.record(Severity::Info, "QUICKSWAP_HOOKS_ATTACHED",
            "Quick Swap verified 1.26.70 sites attached (friend source port).");
        return true;
    } catch (...) {
        return false;
    }
}

void registerQuickSwapButton(const std::string& moduleId, const std::string& modId) {
    if (moduleId.empty()) return;
    g_buttonModuleId = moduleId;
    g_buttonModId = modId;
    refreshQuickSwapButtonVisibility();
}

void refreshQuickSwapButtonVisibility() {
    const bool wantVisible = g_moduleEnabled.load(std::memory_order_acquire)
            && !g_buttonModuleId.empty();
    if (!wantVisible) {
        if (g_buttonRegistered) {
            try { pl::modmenu::unregisterButton(kButtonId); } catch (...) {}
            g_buttonRegistered = false;
        }
        g_armed.store(false, std::memory_order_release);
        return;
    }
    if (g_buttonRegistered) return;
    try {
        pl::modmenu::ButtonInfo info{};
        info.buttonId = kButtonId;
        info.moduleId = g_buttonModuleId;
        info.displayName = "Quick Swap";
        info.modId = g_buttonModId;
        info.behavior = pl::modmenu::ButtonBehavior::Toggle;
        info.defaultVisible = true;
        info.normalBgColor = 0x00ffffffu;
        info.activeBgColor = 0x00ffffffu;
        info.borderColor = 0x00ffffffu;
        info.widthScale = 1.0f;
        info.heightScale = 1.0f;
        info.iconFormat = pl::modmenu::ButtonIconFormat::Png;
        info.hideLabelWhenIconPresent = true;
        info.iconData.assign(std::begin(quickswap_icons::normal),
                             std::end(quickswap_icons::normal));
        info.activeIconData.assign(std::begin(quickswap_icons::pressed),
                                   std::end(quickswap_icons::pressed));
        info.onEvent = [](std::string_view, pl::modmenu::ButtonEvent event, float value) {
            if (event == pl::modmenu::ButtonEvent::StateChanged)
                g_armed.store(value > 0.5f, std::memory_order_release);
        };
        g_buttonRegistered = pl::modmenu::registerButton(info);
    } catch (...) {
        g_buttonRegistered = false;
    }
}

void shutdownQuickSwap() noexcept {
    setQuickSwapEnabled(false);
    try {
        if (g_buttonRegistered) pl::modmenu::unregisterButton(kButtonId);
    } catch (...) {
    }
    g_buttonRegistered = false;
    g_armed.store(false, std::memory_order_release);
}

}
