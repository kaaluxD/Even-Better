#include "ModuleRuntime.hpp"
#include "particleinteractions/ProbeLog.hpp"
#include "Diagnostics.hpp"
#include "ExpandedFeatures.hpp"

#include <pl/memory/Hook.hpp>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <system_error>
#include <thread>
#include <utility>

namespace evenbetter {
namespace {

using TickFunction = void (*)(void*);
using RenderFunction = void (*)(void*, void*, void*);

struct HookState {
    std::mutex mutex;
    pl::memory::HookHandle tickHook;
    pl::memory::HookHandle renderHook;
    void* tickOriginal{};
    void* renderOriginal{};
    std::atomic<bool> resident{};
    std::atomic<bool> dispatchEnabled{};
    std::atomic<bool> combatTickAttached{};
    std::atomic<bool> chestplateTickAttached{};
    std::atomic<bool> combatRenderAttached{};
    std::atomic<bool> combatTickReady{};
    std::atomic<bool> chestplateTickReady{};
    std::atomic<bool> combatRenderReady{};
    std::atomic<bool> expandedTickReady{};
    std::atomic<bool> expandedRenderReady{};
    std::atomic<int> activeDetours{};
    std::atomic<bool> exceptionPending{};
};

HookState& hooks() {
    static HookState* value = new HookState;
    return *value;
}

void markException() noexcept {
    hooks().exceptionPending.store(true, std::memory_order_relaxed);
}

void resumeLocked(HookState& state) noexcept {
    if (!state.tickHook.installed()) return;
    const bool combatTick = state.combatTickAttached.load(std::memory_order_relaxed);
    const bool chestplateTick = state.chestplateTickAttached.load(std::memory_order_relaxed);
    const bool combatRender = state.combatRenderAttached.load(std::memory_order_relaxed)
        && state.renderHook.installed();
    const bool expandedReady = expandedDispatchReady();
    const bool expandedTick = expandedReady && state.tickHook.installed();
    const bool expandedRender = expandedReady && state.renderHook.installed();
    state.combatTickReady.store(combatTick, std::memory_order_relaxed);
    state.chestplateTickReady.store(chestplateTick, std::memory_order_relaxed);
    state.combatRenderReady.store(combatRender, std::memory_order_relaxed);
    state.expandedTickReady.store(expandedTick, std::memory_order_relaxed);
    state.expandedRenderReady.store(expandedRender, std::memory_order_relaxed);
    chestplate::setReady(chestplateTick);
    state.dispatchEnabled.store(true, std::memory_order_release);
    state.resident.store(true, std::memory_order_release);
}

struct DetourScope {
    explicit DetourScope(HookState& value) noexcept : state(value),
        counted(value.dispatchEnabled.load(std::memory_order_acquire)) {
        if (counted) state.activeDetours.fetch_add(1, std::memory_order_acq_rel);
    }

    ~DetourScope() {
        if (counted) state.activeDetours.fetch_sub(1, std::memory_order_release);
    }

    DetourScope(const DetourScope&) = delete;
    DetourScope& operator=(const DetourScope&) = delete;

    HookState& state;
    bool counted;
};

void tickDetour(void* actor) {
    auto& state = hooks();
    DetourScope scope(state);
    const auto original = reinterpret_cast<TickFunction>(
        __atomic_load_n(&state.tickOriginal, __ATOMIC_ACQUIRE));
    try {
        if (original) original(actor);
    } catch (...) {
        markException();
    }
    if (!scope.counted || !state.dispatchEnabled.load(std::memory_order_acquire)) return;
    if (state.combatTickReady.load(std::memory_order_relaxed)) {
        try {
            combat::onTick(actor);
        } catch (...) {
            markException();
        }
    }
    if (state.chestplateTickReady.load(std::memory_order_relaxed)) {
        try {
            chestplate::onTick(actor);
        } catch (...) {
            markException();
        }
    }
    if (state.expandedTickReady.load(std::memory_order_relaxed)) {
        try {
            expandedOnTick(actor);
        } catch (...) {
            markException();
        }
    }
}

void renderDetour(void* levelRenderer, void* screenContext, void* parameters) {
    auto& state = hooks();
    DetourScope scope(state);
    const auto original = reinterpret_cast<RenderFunction>(
        __atomic_load_n(&state.renderOriginal, __ATOMIC_ACQUIRE));
    try {
        if (original) original(levelRenderer, screenContext, parameters);
    } catch (...) {
        markException();
    }
    if (!scope.counted || !state.dispatchEnabled.load(std::memory_order_acquire)) return;
    if (state.combatRenderReady.load(std::memory_order_relaxed)) {
        try {
            combat::onRender(levelRenderer, screenContext, parameters);
        } catch (...) {
            markException();
        }
    }
    if (state.expandedRenderReady.load(std::memory_order_relaxed)) {
        try {
            expandedOnRender(levelRenderer, screenContext, parameters);
        } catch (...) {
            markException();
        }
    }
}

std::string moduleIdForKey(pl::mod::ModContext& context, std::string_view key) {
    return context.id() + "." + std::string(key);
}

}

void initializeModuleRuntime(pl::mod::ModContext& context, const Settings& settings, Diagnostics& diagnostics) {
    std::error_code error;
    const auto logs = context.modRootPath() / "logs";
    std::filesystem::create_directories(context.configDir(), error);
    if (error) diagnostics.record(Severity::Error, "MODULE_CONFIG_PATH", "Could not create module config directory.");
    error.clear();
    std::filesystem::create_directories(logs, error);
    if (error) diagnostics.record(Severity::Error, "MODULE_LOG_PATH", "Could not create module log directory.");
    combat::setRuntimeLogPath(logs / "combat.runtime.error");
    chestplate::setRuntimeLogPath(logs / "chestplate.runtime.error");
    chestplate::setMenuIdentity(context.id(),
        moduleIdForKey(context, FeatureKeys[static_cast<std::size_t>(Feature::Chestplate)]),
        FeatureNames[static_cast<std::size_t>(Feature::Chestplate)]);
    applyCombatSettings(settings.features[static_cast<std::size_t>(Feature::Combat)].enabled, settings.combat);
    applyChestplateSettings(settings.features[static_cast<std::size_t>(Feature::Chestplate)].enabled, settings.chestplate);
}

void applyCombatSettings(bool enabled, const CombatSettings& settings) {
    combat::applySettings(enabled, settings);
}

void setCombatEnabled(bool enabled) {
    combat::setEnabled(enabled);
}

void applyChestplateSettings(bool enabled, const ChestplateSettings& settings) {
    chestplate::applySettings(enabled, settings);
}

void setChestplateEnabled(bool enabled) {
    chestplate::setEnabled(enabled);
}

void requestChestplateSwap() {
    chestplate::queueSwap();
}

void registerChestplateMenuButton() {
    chestplate::registerMenuButton();
}

void unregisterChestplateMenuButton() {
    chestplate::unregisterMenuButton();
}

bool installEvenBetterModuleHooks(Diagnostics& diagnostics, bool verifiedImage) {
    auto& state = hooks();
    try {
        std::lock_guard lock(state.mutex);
        if (state.tickHook.installed()) {
            resumeLocked(state);
            return true;
        }
        if (!verifiedImage) {
            diagnostics.record(Severity::Error, "MODULE_IMAGE_REJECTED",
                "Module hooks refused: engine build ID does not match the verified 1.26.70 image.");
            return false;
        }
        bool combatReady{};
        bool chestplateReady{};
        try {
            combatReady = combat::attach();
        } catch (...) {
            markException();
        }
        try {
            chestplateReady = chestplate::attach();
        } catch (...) {
            markException();
        }
        const std::uintptr_t combatTick = combatReady ? combat::tickTarget() : 0;
        const std::uintptr_t chestplateTick = chestplateReady ? chestplate::tickTarget() : 0;
        if (combatTick && chestplateTick && combatTick != chestplateTick) {
            diagnostics.record(Severity::Error, "MODULE_TICK_MISMATCH",
                "Combat Hitbox and Chestplate Swapper resolved different NormalTick sites.");
            chestplateReady = false;
        }
        const std::uintptr_t tick = combatTick ? combatTick : chestplateTick;
        if (!tick) {
            diagnostics.record(Severity::Error, "MODULE_SIGNATURES_MISSING",
                "Required module signatures did not resolve; original game calls were preserved.");
            combat::clearRuntimeState();
            chestplate::setReady(false);
            return false;
        }
        state.combatTickAttached.store(combatReady, std::memory_order_relaxed);
        state.chestplateTickAttached.store(chestplateReady, std::memory_order_relaxed);
        state.combatRenderAttached.store(false, std::memory_order_relaxed);
        state.combatTickReady.store(false, std::memory_order_relaxed);
        state.chestplateTickReady.store(false, std::memory_order_relaxed);
        state.combatRenderReady.store(false, std::memory_order_relaxed);
        state.expandedTickReady.store(false, std::memory_order_relaxed);
        state.expandedRenderReady.store(false, std::memory_order_relaxed);
        state.dispatchEnabled.store(false, std::memory_order_release);
        __atomic_store_n(&state.tickOriginal, nullptr, __ATOMIC_RELEASE);
        state.tickHook = pl::memory::HookHandle(reinterpret_cast<void*>(tick),
            reinterpret_cast<void*>(&tickDetour), &state.tickOriginal);
        const auto tickOriginal = __atomic_load_n(&state.tickOriginal, __ATOMIC_ACQUIRE);
        if (!state.tickHook.installed() || !tickOriginal) {
            state.tickHook.reset();
            state.combatTickAttached.store(false, std::memory_order_relaxed);
            state.chestplateTickAttached.store(false, std::memory_order_relaxed);
            state.combatRenderAttached.store(false, std::memory_order_relaxed);
            state.expandedTickReady.store(false, std::memory_order_relaxed);
            state.expandedRenderReady.store(false, std::memory_order_relaxed);
            __atomic_store_n(&state.tickOriginal, nullptr, __ATOMIC_RELEASE);
            diagnostics.record(Severity::Error, "MODULE_TICK_HOOK_FAILED",
                "Shared NormalTick hook was not installed; original game calls were preserved.");
            combat::clearRuntimeState();
            chestplate::setReady(false);
            return false;
        }
        const std::uintptr_t render = combatReady ? combat::renderTarget() : 0;
        if (render) {
            __atomic_store_n(&state.renderOriginal, nullptr, __ATOMIC_RELEASE);
            state.renderHook = pl::memory::HookHandle(reinterpret_cast<void*>(render),
                reinterpret_cast<void*>(&renderDetour), &state.renderOriginal);
            const auto renderOriginal = __atomic_load_n(&state.renderOriginal, __ATOMIC_ACQUIRE);
            if (state.renderHook.installed() && renderOriginal) {
                state.combatRenderAttached.store(true, std::memory_order_relaxed);
            } else {
                state.renderHook.reset();
                __atomic_store_n(&state.renderOriginal, nullptr, __ATOMIC_RELEASE);
                diagnostics.record(Severity::Error, "MODULE_RENDER_HOOK_FAILED",
                    "Combat Hitbox render hook was not installed; other modules remain active.");
            }
        }
        resumeLocked(state);
        diagnostics.record(Severity::Info, "MODULE_HOOKS_ATTACHED", "Even Better module hooks attached.");
        return true;
    } catch (...) {
        diagnostics.record(Severity::Error, "MODULE_ATTACH_EXCEPTION",
            "Module attach contained an exception; original game calls were preserved.");
        return false;
    }
}

void resumeEvenBetterModuleHooks() noexcept {
    try {
        auto& state = hooks();
        std::lock_guard lock(state.mutex);
        resumeLocked(state);
    } catch (...) {
    }
}

void stopEvenBetterModuleHooks() noexcept {
    try {
        shutdownExpandedFeatures();
        auto& state = hooks();
        std::lock_guard lock(state.mutex);
        state.dispatchEnabled.store(false, std::memory_order_release);
        state.combatTickReady.store(false, std::memory_order_relaxed);
        state.chestplateTickReady.store(false, std::memory_order_relaxed);
        state.combatRenderReady.store(false, std::memory_order_relaxed);
        state.expandedTickReady.store(false, std::memory_order_relaxed);
        state.expandedRenderReady.store(false, std::memory_order_relaxed);
        chestplate::setReady(false);
        chestplate::shutdownRuntime();
        for (int attempt = 0; attempt < 128 && state.activeDetours.load(std::memory_order_acquire) != 0;
             ++attempt) {
            std::this_thread::sleep_for(std::chrono::microseconds(100));
        }
        if (state.activeDetours.load(std::memory_order_acquire) == 0) combat::clearRuntimeState();
        state.exceptionPending.store(false, std::memory_order_relaxed);
    } catch (...) {
    }
}

bool evenBetterModuleHooksResident() noexcept {
    try {
        auto& state = hooks();
        std::lock_guard lock(state.mutex);
        return state.resident.load(std::memory_order_acquire)
            || state.tickHook.installed() || state.renderHook.installed();
    } catch (...) {
        return hooks().resident.load(std::memory_order_acquire);
    }
}

bool takeEvenBetterModuleException() noexcept {
    return hooks().exceptionPending.exchange(false, std::memory_order_relaxed);
}

}
