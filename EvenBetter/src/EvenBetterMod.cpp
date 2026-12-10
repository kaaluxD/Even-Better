#include "Core.hpp"
#include "Settings.hpp"
#include "FeatureSchemas.hpp"
#include "ModuleRuntime.hpp"
#include "ExpandedFeatures.hpp"
#include "particleinteractions/ProbeLog.hpp"
#include "FastXPModule.hpp"
#include "QuickSwapModule.hpp"
#include "SwordAxeSwapModule.hpp"
#include "NativeHotbarProbe.hpp"
#include "CrosshairModule.hpp"
#include "SmoothHudModule.hpp"
#include "VisibleBarriersModule.hpp"
#include "PetOwnerModule.hpp"

#include <pl/Input.hpp>
#include <pl/Mod.hpp>
#include <pl/ModMenu.hpp>
#include <pl/ModMenuConfig.hpp>
#include <pl/Platform.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdio>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace evenbetter {
namespace {

std::string boolValue(bool value) { return value ? "true" : "false"; }

std::string formatScale(float value) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%.2f", static_cast<double>(value));
    return std::string(buf);
}

pl::modmenu::ConfigEntry entry(std::string key, std::string title,
                               pl::modmenu::ConfigType type, std::string defaultValue,
                               std::string minValue = {}, std::string maxValue = {}) {
    return {std::move(key), std::move(title), type, std::move(defaultValue),
            std::move(minValue), std::move(maxValue), {}};
}

std::vector<pl::modmenu::ConfigEntry> legacyConfigs(std::size_t index, const Settings& settings) {
    std::vector<pl::modmenu::ConfigEntry> configs;
    configs.push_back(entry("toggle_key", "Toggle module key", pl::modmenu::ConfigType::Keybind,
        std::to_string(settings.features[index].toggleKey)));
    if (index == static_cast<std::size_t>(Feature::Crosshair)) {
        configs.push_back(entry("entityIndicator", "Entity Indicator", pl::modmenu::ConfigType::Toggle,
            boolValue(settings.crosshair.entityIndicator)));
        configs.push_back(entry("playersOnly", "Players Only", pl::modmenu::ConfigType::Toggle,
            boolValue(settings.crosshair.playersOnly)));
        configs.push_back(entry("hitmarker", "Projectile Hitmarker", pl::modmenu::ConfigType::Toggle,
            boolValue(settings.crosshair.hitmarker)));
        configs.push_back(entry("meleeHitmarker", "Melee Hitmarker", pl::modmenu::ConfigType::Toggle,
            boolValue(settings.crosshair.meleeHitmarker)));
        configs.push_back(entry("elytraIndicator", "Elytra Indicator", pl::modmenu::ConfigType::Toggle,
            boolValue(settings.crosshair.elytraIndicator)));
        configs.push_back(entry("rocketIndicator", "Rocket Progress Bar", pl::modmenu::ConfigType::Toggle,
            boolValue(settings.crosshair.rocketIndicator)));
        configs.push_back(entry("shieldIndicator", "Shield Indicator", pl::modmenu::ConfigType::Toggle,
            boolValue(settings.crosshair.shieldIndicator)));
        configs.push_back(entry("centerCrosshair", "Center Crosshair", pl::modmenu::ConfigType::Toggle,
            boolValue(settings.crosshair.centerCrosshair)));
        configs.push_back(entry("dynamicColor", "Dynamic Color (Vanilla Invert)", pl::modmenu::ConfigType::Toggle,
            boolValue(settings.crosshair.dynamicColor)));
        configs.push_back(entry("color", "Indicator Color", pl::modmenu::ConfigType::Color,
            formatColorValue(settings.crosshair.color)));
        configs.push_back(entry("scale", "Indicator Scale", pl::modmenu::ConfigType::SliderFloat,
            formatScale(settings.crosshair.scale), "0.50", "4.00"));
        configs.push_back(entry("offsetX", "Horizontal Offset", pl::modmenu::ConfigType::SliderInt,
            std::to_string(settings.crosshair.offsetX), "-64", "64"));
        configs.push_back(entry("offsetY", "Vertical Offset", pl::modmenu::ConfigType::SliderInt,
            std::to_string(settings.crosshair.offsetY), "-64", "64"));
    } else if (index == static_cast<std::size_t>(Feature::Combat)) {
        configs.push_back(entry("hitboxColor", "Normal color", pl::modmenu::ConfigType::Color,
            formatColorValue(settings.combat.hitboxColor)));
        configs.push_back(entry("targetColor", "Target color", pl::modmenu::ConfigType::Color,
            formatColorValue(settings.combat.targetColor)));
        configs.push_back(entry("lineWidth", "Line width", pl::modmenu::ConfigType::SliderInt,
            std::to_string(settings.combat.lineWidth), "1", "4"));
        configs.push_back(entry("hitboxOffset", "Hitbox offset", pl::modmenu::ConfigType::SliderFloat,
            formatHitboxOffsetValue(settings.combat.hitboxOffset), "-0.10", "0.30"));
    } else if (index == static_cast<std::size_t>(Feature::Chestplate)) {
        configs.push_back(entry("showButton", "Show button", pl::modmenu::ConfigType::Toggle,
            boolValue(settings.chestplate.showButton)));
        configs.push_back(entry("liveArmorIcon", "Live armor icon", pl::modmenu::ConfigType::Toggle,
            boolValue(settings.chestplate.liveArmorIcon)));
        configs.push_back(entry("swapKeybind", "Swap key", pl::modmenu::ConfigType::Keybind,
            std::to_string(settings.chestplate.swapKeybind)));
    } else if (index == static_cast<std::size_t>(Feature::ChatNotify)) {
        configs.push_back(entry("trigger", "Trigger text", pl::modmenu::ConfigType::Text,
            settings.chatNotify.trigger));
        configs.push_back(entry("trigger_draft", "Trigger text", pl::modmenu::ConfigType::Text,
            settings.chatNotify.trigger));
        configs.push_back(entry("trigger_apply", "Apply trigger", pl::modmenu::ConfigType::Button,
            "commit"));
        configs.push_back(entry("trigger_test", "Test ping", pl::modmenu::ConfigType::Button,
            "test"));
        configs.push_back(entry("trigger_status", "Status", pl::modmenu::ConfigType::Text,
            "Saved"));
    } else if (index == static_cast<std::size_t>(Feature::DamageVignette)) {
        configs.push_back(entry("threshold", "Threshold", pl::modmenu::ConfigType::SliderFloat,
            formatUnitFloatValue(settings.vignette.threshold), "0.10", "1.00"));
        configs.push_back(entry("intensity", "Intensity", pl::modmenu::ConfigType::SliderFloat,
            formatUnitFloatValue(settings.vignette.intensity), "0.05", "1.00"));
        configs.push_back(entry("color", "Color", pl::modmenu::ConfigType::Color,
            formatColorValue(settings.vignette.color)));
    } else if (index == static_cast<std::size_t>(Feature::LootBeams)) {
        configs.push_back(entry("range", "Range", pl::modmenu::ConfigType::SliderInt,
            std::to_string(settings.lootBeams.range), "4", "64"));
        configs.push_back(entry("maxMarkers", "Maximum markers",
            pl::modmenu::ConfigType::SliderInt,
            std::to_string(settings.lootBeams.maxMarkers), "1", "12"));
    } else if (index == static_cast<std::size_t>(Feature::ParticleInteractions)) {
        configs.push_back(entry("placement", "Placement particles", pl::modmenu::ConfigType::Toggle,
            boolValue(settings.particles.placement)));
        configs.push_back(entry("breaking", "Breaking particles", pl::modmenu::ConfigType::Toggle,
            boolValue(settings.particles.breaking)));
    } else if (index == static_cast<std::size_t>(Feature::SmoothInventory)) {
        configs.push_back(entry("smoothSwap", "Smooth Inventory", pl::modmenu::ConfigType::Toggle,
            boolValue(settings.smoothInventory.smoothSwap)));
        configs.push_back(entry("durationMs", "Animation length (ms)", pl::modmenu::ConfigType::SliderInt,
            std::to_string(settings.smoothInventory.durationMs), "80", "900"));
        configs.push_back(entry("smoothHotbar", "Smooth Hotbar Selector", pl::modmenu::ConfigType::Toggle,
            boolValue(settings.smoothInventory.smoothHotbar)));
        configs.push_back(entry("hotbarSpeed", "Hotbar Glide Speed", pl::modmenu::ConfigType::SliderInt,
            std::to_string(settings.smoothInventory.hotbarSpeed), "2", "40"));
    }
    return configs;
}

struct RuntimeState {
    std::recursive_mutex mutex;
    Settings settings;
    std::optional<SettingsFile> file;
    Diagnostics diagnostics;
    std::array<std::string, FeatureCount> ids;
    std::array<bool, 1024> heldKeys{};
    std::array<std::string, FeatureCount> publishedSchema;
    std::string modId;
    std::string chatDraft;
    std::string chatStatus;
    bool chatDraftReady{};
    bool active{};
    bool inputRegistered{};

    void saveLocked() {
        std::string error;
        if (file && !file->save(settings, error))
            diagnostics.record(Severity::Error, "CONFIG_SAVE", error);
    }

    void publishSchemaLocked(std::size_t index) {
        if (index >= ids.size() || ids[index].empty()) return;
        const auto schema = buildFeatureSchema(index, settings, chatStatus);
        if (schema.empty() || publishedSchema[index] == schema) return;
        if (!pl::modmenu::setConfigSchemaJson(ids[index], schema))
            diagnostics.record(Severity::Error, "FEATURE_SCHEMA", "Could not publish module settings.");
        else publishedSchema[index] = schema;
    }
};

void refreshCrosshair(const RuntimeState& state) {
    const bool modOn = state.settings.features[
        static_cast<std::size_t>(Feature::Crosshair)].enabled;
    crosshair::applySettings(modOn, state.settings.crosshair);
}

void refreshNoDelay(const RuntimeState& state) {
    const bool modOn = state.settings.features[
        static_cast<std::size_t>(Feature::NoBreakDelay)].enabled;
    setFastXPEnabled(modOn && state.settings.noDelay.noXpBottleDelay);
}

void refreshSmoothHud(const RuntimeState& state) {
    const bool modOn = state.settings.features[
        static_cast<std::size_t>(Feature::SmoothInventory)].enabled;
    smoothhud::applySettings(modOn, state.settings.smoothInventory);
}

void applyFeatureEnabled(std::size_t index, bool enabled) {
    if (index == static_cast<std::size_t>(Feature::QuickSwap)) setQuickSwapEnabled(enabled);
    else if (index == static_cast<std::size_t>(Feature::SwordAxeSwap)) { /* folded into Utilities Swap */ }
    else if (index == static_cast<std::size_t>(Feature::Counts)) setNativeCountsEnabled(enabled);
    else if (index == static_cast<std::size_t>(Feature::Crosshair)) { /* applied via refreshCrosshair */ }
    else if (index == static_cast<std::size_t>(Feature::Combat)) setCombatEnabled(enabled);
    else if (index == static_cast<std::size_t>(Feature::Chestplate)) {
        setChestplateEnabled(enabled);
        setSwordAxeEnabled(enabled);
    }
    else if (index == static_cast<std::size_t>(Feature::VisibleBarriers)) {
        visiblebarriers::setEnabled(enabled);
        setExpandedFeatureEnabled(index, enabled);
    }
    else if (index == static_cast<std::size_t>(Feature::PetOwner)) {
        petowner::setEnabled(enabled);
        setExpandedFeatureEnabled(index, enabled);
    }
    else if (index >= FirstExpandedFeature) setExpandedFeatureEnabled(index, enabled);
}

void onModuleToggle(const std::weak_ptr<RuntimeState>& weak, std::size_t index, bool enabled) {
    if (const auto state = weak.lock()) {
        std::lock_guard lock(state->mutex);
        if (!state->active || state->settings.features[index].enabled == enabled) return;
        state->settings.features[index].enabled = enabled;
        applyFeatureEnabled(index, enabled);
        refreshCrosshair(*state);
        refreshNoDelay(*state);
        refreshSmoothHud(*state);
        state->saveLocked();
    }
}

void republish(const std::shared_ptr<RuntimeState>& state, std::size_t index) {
    state->publishSchemaLocked(index);
}

bool applyCrosshairConfig(CrosshairSettings& cs, std::string_view key, std::string_view value) {
    auto parseBool = [&](bool& out) -> bool {
        if (value != "true" && value != "false") return false;
        out = (value == "true");
        return true;
    };
    if (key == "target" || key == "entityIndicator") {
        bool v{};
        if (!parseBool(v)) return false;
        cs.entityIndicator = v;
        cs.families[0] = v;
        return true;
    }
    if (key == "playersOnly") return parseBool(cs.playersOnly);
    if (key == "hitmarker") return parseBool(cs.hitmarker);
    if (key == "meleeHitmarker") return parseBool(cs.meleeHitmarker);
    if (key == "elytraIndicator") return parseBool(cs.elytraIndicator);
    if (key == "rocketIndicator") return parseBool(cs.rocketIndicator);
    if (key == "shieldIndicator") return parseBool(cs.shieldIndicator);
    if (key == "centerCrosshair") return parseBool(cs.centerCrosshair);
    if (key == "dynamicColor") return parseBool(cs.dynamicColor);
    if (key == "scale") {
        float parsed{};
        if (!parseCrosshairScaleValue(value, parsed)) return false;
        cs.scale = parsed;
        return true;
    }
    if (key == "offsetX") {
        int parsed{};
        if (!parseRangedIntValue(value, -64, 64, parsed)) return false;
        cs.offsetX = parsed;
        return true;
    }
    if (key == "offsetY") {
        int parsed{};
        if (!parseRangedIntValue(value, -64, 64, parsed)) return false;
        cs.offsetY = parsed;
        return true;
    }
    if (key == "color") {
        std::uint32_t parsed{};
        if (!parseColorValue(value, parsed)) return false;
        cs.color = parsed;
        return true;
    }
    return false;
}

void onKeyConfig(const std::weak_ptr<RuntimeState>& weak, std::size_t index,
                 std::string_view key, std::string_view value) {
    const auto state = weak.lock();
    if (!state) return;
    std::lock_guard lock(state->mutex);
    if (!state->active) return;
    if (key == "toggle_key") {
        int code{};
        const auto parsed = std::from_chars(value.data(), value.data() + value.size(), code);
        if (parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size()
            || !validToggleKey(code)) {
            state->diagnostics.record(Severity::Error, "KEYBIND_INVALID", "Rejected invalid module keybind.");
            republish(state, index);
            return;
        }
        for (std::size_t other = 0; other < FeatureKeys.size(); ++other) {
            if (code && other != index && state->settings.features[other].toggleKey == code) {
                state->diagnostics.record(Severity::Error, "KEYBIND_DUPLICATE", "Choose a distinct key for each module.");
                republish(state, index);
                return;
            }
        }
        state->settings.features[index].toggleKey = code;
        state->saveLocked();
        republish(state, index);
        return;
    }
    if (index == static_cast<std::size_t>(Feature::ChatNotify)) {
        auto commitTrigger = [&](std::string text) {
            if (!validTriggerText(text)) {
                state->chatStatus = std::string(chatDraftStatus(false));
                state->diagnostics.record(Severity::Error, "CHAT_TRIGGER_INVALID",
                    "Rejected invalid chat trigger.");
                return;
            }
            state->settings.chatNotify.trigger = std::move(text);
            state->chatDraft = state->settings.chatNotify.trigger;
            state->chatDraftReady = true;
            state->chatStatus = std::string(chatStatusSaved());
            applyExpandedSettings(state->settings);
            state->saveLocked();
        };
        if (key == "trigger_draft") {
            std::string text(value);
            const bool valid = validTriggerText(text);
            state->chatDraft = std::move(text);
            state->chatDraftReady = valid;
            state->chatStatus = std::string(chatDraftStatus(valid));
            if (!valid) {
                state->diagnostics.record(Severity::Error, "CHAT_TRIGGER_INVALID",
                    "Rejected invalid chat trigger draft.");
            } else {
                Settings live = state->settings;
                live.chatNotify.trigger = state->chatDraft;
                applyExpandedSettings(live);
            }
            return;
        }
        if (key == "trigger") {
            commitTrigger(std::string(value));
            return;
        }
        if (key == "trigger_apply") {
            commitTrigger(state->chatDraftReady
                    ? state->chatDraft : state->settings.chatNotify.trigger);
            return;
        }
        if (key == "trigger_test") {
            triggerExpandedChatPing();
            state->chatStatus = std::string(chatStatusPreview());
            republish(state, index);
            return;
        }
        if (key == "trigger_status" || key == "trigger_saved") return;
    }
    if (index >= FirstExpandedFeature) {
        std::string error;
        if (!applyExpandedConfig(state->settings, index, key, value, error)) {
            state->diagnostics.record(Severity::Error, "EXPANDED_OPTION", error);
            republish(state, index);
            return;
        }
        applyExpandedSettings(state->settings);
        refreshNoDelay(*state);
        refreshSmoothHud(*state);
        applyQuickSwapSettings(state->settings);
        applySwordAxeSettings(state->settings);
        state->saveLocked();
        republish(state, index);
        return;
    }
    if (index == static_cast<std::size_t>(Feature::Crosshair)) {
        if (!applyCrosshairConfig(state->settings.crosshair, key, value)) {
            state->diagnostics.record(Severity::Error, "CROSSHAIR_OPTION", "Rejected invalid crosshair option.");
            republish(state, index);
            return;
        }
        refreshCrosshair(*state);
        state->saveLocked();
        republish(state, index);
        return;
    }
    if (index == static_cast<std::size_t>(Feature::Combat)) {
        bool changed{};
        if (key == "hitboxColor" || key == "targetColor") {
            std::uint32_t color{};
            if (!parseColorValue(value, color)) {
                state->diagnostics.record(Severity::Error, "COMBAT_OPTION", "Rejected invalid color.");
                republish(state, index);
                return;
            }
            if (key == "hitboxColor") state->settings.combat.hitboxColor = color;
            else state->settings.combat.targetColor = color;
            changed = true;
        } else if (key == "lineWidth") {
            int width{};
            if (!parseLineWidthValue(value, width)) {
                state->diagnostics.record(Severity::Error, "COMBAT_OPTION", "Rejected invalid line width.");
                republish(state, index);
                return;
            }
            state->settings.combat.lineWidth = width;
            changed = true;
        } else if (key == "hitboxOffset") {
            int offset{};
            if (!parseHitboxOffsetValue(value, offset)) {
                state->diagnostics.record(Severity::Error, "COMBAT_OPTION", "Rejected invalid hitbox offset.");
                republish(state, index);
                return;
            }
            state->settings.combat.hitboxOffset = offset;
            changed = true;
        }
        if (!changed) return;
        applyCombatSettings(state->settings.features[index].enabled, state->settings.combat);
        state->saveLocked();
        republish(state, index);
        return;
    }
    if (index == static_cast<std::size_t>(Feature::Chestplate)) {
        bool changed{};
        if (key == "swordAxeButton") {
            if (value != "true" && value != "false") {
                state->diagnostics.record(Severity::Error, "CHESTPLATE_OPTION", "Rejected non-boolean option.");
                republish(state, index);
                return;
            }
            state->settings.swordAxe.showButton = value == "true";
            applySwordAxeSettings(state->settings);
            state->saveLocked();
            republish(state, index);
            return;
        }
        if (key == "showButton" || key == "liveArmorIcon") {
            if (value != "true" && value != "false") {
                state->diagnostics.record(Severity::Error, "CHESTPLATE_OPTION", "Rejected non-boolean option.");
                republish(state, index);
                return;
            }
            if (key == "showButton") state->settings.chestplate.showButton = value == "true";
            else state->settings.chestplate.liveArmorIcon = value == "true";
            changed = true;
        } else if (key == "swapKeybind") {
            int keybind{};
            if (!parseSwapKeybindValue(value, keybind)) {
                state->diagnostics.record(Severity::Error, "CHESTPLATE_OPTION", "Rejected invalid swap keybind.");
                republish(state, index);
                return;
            }
            state->settings.chestplate.swapKeybind = keybind;
            changed = true;
        }
        if (!changed) return;
        applyChestplateSettings(state->settings.features[index].enabled, state->settings.chestplate);
        state->saveLocked();
        republish(state, index);
    }
}

bool onKey(const std::weak_ptr<RuntimeState>& weak, const pl::input::KeyEvent& event) {
    const auto state = weak.lock();
    if (!state || event.keyCode <= 0 || !validToggleKey(event.keyCode)) return false;
    std::string changedModule;
    bool enabled{};
    {
        std::lock_guard lock(state->mutex);
        if (!state->active) return false;
        auto& held = state->heldKeys[static_cast<std::size_t>(event.keyCode)];
        if (!event.isKeyDown) {
            held = false;
            return false;
        }
        if (held) return false;
        held = true;
        for (std::size_t i = 0; i < FeatureKeys.size(); ++i) {
            if (i == static_cast<std::size_t>(Feature::SwordAxeSwap)) continue;
            auto& setting = state->settings.features[i];
            if (setting.toggleKey != event.keyCode) continue;
            setting.enabled = !setting.enabled;
            applyFeatureEnabled(i, setting.enabled);
            refreshCrosshair(*state);
            refreshNoDelay(*state);
            refreshSmoothHud(*state);
            enabled = setting.enabled;
            changedModule = state->ids[i];
            state->saveLocked();
            break;
        }
    }
    if (!changedModule.empty()) pl::modmenu::setModuleEnabled(changedModule, enabled);
    return false;
}

}

class EvenBetterMod {
public:
    bool load(pl::mod::ModContext& context) {
        static_cast<void>(context);
        std::lock_guard lifecycle(mLifecycleMutex);
        mLoaded = true;
        return true;
    }

    bool enable(pl::mod::ModContext& context) {
        std::lock_guard lifecycle(mLifecycleMutex);
        try {
            return activate(context);
        } catch (const std::exception& error) {
            {
                std::lock_guard lock(mState->mutex);
                mState->active = false;
                mState->heldKeys.fill(false);
            }
            detachMenus();
            mState->diagnostics.record(Severity::Error, "ENABLE_FAILED", error.what());
            return false;
        } catch (...) {
            {
                std::lock_guard lock(mState->mutex);
                mState->active = false;
                mState->heldKeys.fill(false);
            }
            detachMenus();
            mState->diagnostics.record(Severity::Error, "ENABLE_FAILED", "Unknown activation error.");
            return false;
        }
    }

    bool activate(pl::mod::ModContext& context) {
        if (!mLoaded) return false;
        {
            std::lock_guard lock(mState->mutex);
            if (mState->active) return true;
        }
        initializeDeferred(context);
        const std::weak_ptr<RuntimeState> weak = mState;
        for (std::size_t i = 0; i < FeatureCount; ++i) {
            if (i == static_cast<std::size_t>(Feature::SwordAxeSwap)) continue;
            pl::modmenu::ModuleInfo info;
            info.moduleId = mState->ids[i];
            info.modId = context.id();
            info.displayName = std::string(FeatureNames[i]);
            info.description = std::string(FeatureDescriptions[i]);
            info.hideInHudEditor = true;
            {
                std::lock_guard lock(mState->mutex);
                info.defaultEnabled = mState->settings.features[i].enabled;
                info.configs = legacyConfigs(i, mState->settings);
            }
            info.onToggle = [weak, i](std::string_view, bool enabled) {
                onModuleToggle(weak, i, enabled);
            };
            info.onConfigChanged = [weak, i](std::string_view, std::string_view key, std::string_view value) {
                onKeyConfig(weak, i, key, value);
            };
            if (i == static_cast<std::size_t>(Feature::Chestplate)) {
                info.onKeybind = [](std::string_view, std::string_view key, bool isDown) {
                    if (key == "swapKeybind" && isDown) requestChestplateSwap();
                };
            }
            if (!pl::modmenu::registerModule(info)) {
                mState->diagnostics.record(Severity::Error, "FEATURE_MENU", "Failed to register a module.");
                detachMenus();
                return false;
            }
            mRegistered[i] = true;
            pl::modmenu::setModuleEnabled(info.moduleId, info.defaultEnabled);
            {
                std::lock_guard lock(mState->mutex);
                mState->publishSchemaLocked(i);
            }
        }
        registerChestplateMenuButton();
        registerQuickSwapButton(
            mState->ids[static_cast<std::size_t>(Feature::QuickSwap)], context.id());
        registerSwordAxeButton(
            mState->ids[static_cast<std::size_t>(Feature::Chestplate)], context.id());
        bool registerInput{};
        {
            std::lock_guard lock(mState->mutex);
            registerInput = !mState->inputRegistered;
        }
        if (registerInput) {
            pl::input::registerKeyCallback([weak](const pl::input::KeyEvent& event) {
                try {
                    return onKey(weak, event);
                } catch (...) {
                    if (const auto state = weak.lock())
                        state->diagnostics.record(Severity::Error, "KEY_CALLBACK", "Module key callback failed.");
                    return false;
                }
            });
            std::lock_guard lock(mState->mutex);
            mState->inputRegistered = true;
        }
        {
            std::lock_guard lock(mState->mutex);
            mState->heldKeys.fill(false);
            mState->active = true;
            applyExpandedSettings(mState->settings);
            applyQuickSwapSettings(mState->settings);
            applySwordAxeSettings(mState->settings);
            for (std::size_t i = 0; i < FeatureCount; ++i)
                applyFeatureEnabled(i, mState->settings.features[i].enabled);
            refreshCrosshair(*mState);
            refreshNoDelay(*mState);
            refreshSmoothHud(*mState);
        }
        startNativeHotbarProbe(mState->diagnostics);
        resumeEvenBetterModuleHooks();
        context.logger().info("Even Better {}: {} modules active.", Version, FeatureCount - 1);
        return true;
    }

    bool disable() {
        std::lock_guard lifecycle(mLifecycleMutex);
        {
            std::lock_guard lock(mState->mutex);
            mState->active = false;
            mState->heldKeys.fill(false);
        }
        detachMenus();
        return true;
    }

    bool unload() {
        disable();
        std::lock_guard lifecycle(mLifecycleMutex);
        if (nativeHotbarProbeResident()) {
            mState->diagnostics.record(Severity::Warning, "NATIVE_RESIDENT",
                "Observer is inactive but resident trampolines remain. Restart Minecraft to remove them safely.");
            return false;
        }
        mLoaded = false;
        mDeferredReady = false;
        return true;
    }

private:
    void initializeDeferred(pl::mod::ModContext& context) {
        if (mDeferredReady) return;
        mDeferredReady = true;
        std::lock_guard lock(mState->mutex);
        mState->file.emplace(context.configDir() / "config.json");
        petowner::setKnownOwnersPath(context.configDir() / "known_owners.json");
        mState->settings = Settings{};
        std::string error;
        const auto result = mState->file->load(mState->settings, error);
        if (result == SettingsLoad::Failed) {
            mState->diagnostics.record(Severity::Error, "CONFIG_LOAD", error);
            context.logger().error("Configuration was preserved after a read/validation failure: {}", error);
        }
        if (result == SettingsLoad::Missing) {
            mState->saveLocked();
        }
        mState->chatDraft = mState->settings.chatNotify.trigger;
        mState->chatDraftReady = true;
        mState->chatStatus = std::string(chatStatusSaved());
        mState->modId = context.id();
        for (std::size_t i = 0; i < FeatureKeys.size(); ++i)
            mState->ids[i] = mState->modId + "." + std::string(FeatureKeys[i]);
        initializeModuleRuntime(context, mState->settings, mState->diagnostics);
        initializeExpandedFeatures(context, mState->settings, mState->diagnostics);
    }

    void detachMenus() {
        setNativeCountsEnabled(false);
        setCombatEnabled(false);
        setChestplateEnabled(false);
        visiblebarriers::setEnabled(false);
        petowner::setEnabled(false);
        petowner::flushKnownOwners();
        {
            std::lock_guard lock(mState->mutex);
            crosshair::applySettings(false, mState->settings.crosshair);
            smoothhud::applySettings(false, mState->settings.smoothInventory);
        }
        for (std::size_t i = FirstExpandedFeature; i < FeatureCount; ++i)
            setExpandedFeatureEnabled(i, false);
        clearExpandedOverlays();
        shutdownFastXP();
        shutdownQuickSwap();
        shutdownSwordAxeSwap();
        unregisterChestplateMenuButton();
        stopNativeHotbarProbe();
        {
            std::lock_guard lock(mState->mutex);
            mState->publishedSchema.fill({});
        }
        for (std::size_t i = 0; i < mRegistered.size(); ++i) {
            if (!mRegistered[i]) continue;
            pl::modmenu::submitDrawCommands(mState->ids[i], {});
            pl::modmenu::clearConfigSchema(mState->ids[i]);
            pl::modmenu::unregisterModule(mState->ids[i]);
            mRegistered[i] = false;
        }
    }

    std::shared_ptr<RuntimeState> mState{std::make_shared<RuntimeState>()};
    std::array<bool, FeatureCount> mRegistered{};
    std::recursive_mutex mLifecycleMutex;
    bool mLoaded{};
    bool mDeferredReady{};
};

}

namespace {
evenbetter::EvenBetterMod evenBetterInstance;
}

PL_REGISTER_MOD(evenbetter::EvenBetterMod, evenBetterInstance);
