#pragma once

#include "Settings.hpp"

#include <pl/Mod.hpp>

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

namespace evenbetter {

class Diagnostics;

void initializeModuleRuntime(pl::mod::ModContext& context, const Settings& settings, Diagnostics& diagnostics);
void applyCombatSettings(bool enabled, const CombatSettings& settings);
void setCombatEnabled(bool enabled);
void applyChestplateSettings(bool enabled, const ChestplateSettings& settings);
void setChestplateEnabled(bool enabled);
void requestChestplateSwap();
void registerChestplateMenuButton();
void unregisterChestplateMenuButton();
bool installEvenBetterModuleHooks(Diagnostics& diagnostics, bool verifiedImage);
void resumeEvenBetterModuleHooks() noexcept;
void stopEvenBetterModuleHooks() noexcept;
bool evenBetterModuleHooksResident() noexcept;
bool takeEvenBetterModuleException() noexcept;

namespace combat {

void setRuntimeLogPath(const std::filesystem::path& path);
void applySettings(bool enabled, const CombatSettings& settings);
void setEnabled(bool enabled);
void onTick(void* actor);
void onRender(void* levelRenderer, void* screenContext, void* parameters);
bool attach();
std::uintptr_t tickTarget();
std::uintptr_t renderTarget();
void clearRuntimeState();

}

namespace chestplate {

void setRuntimeLogPath(const std::filesystem::path& path);
void setMenuIdentity(std::string modId, std::string moduleId, std::string_view displayName);
void applySettings(bool enabled, const ChestplateSettings& settings);
void setEnabled(bool enabled);
void setReady(bool ready);
void queueSwap();
void registerMenuButton();
void unregisterMenuButton();
void onTick(void* actor);
bool attach();
std::uintptr_t tickTarget();
void shutdownRuntime();

}

}
