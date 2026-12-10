#pragma once

#include "Settings.hpp"

#include <pl/Mod.hpp>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace evenbetter {

class Diagnostics;

using ExpandedRead = bool (*)(void*, std::uintptr_t, std::size_t) noexcept;

void initializeExpandedFeatures(pl::mod::ModContext& context, const Settings& settings,
                                Diagnostics& diagnostics);
void applyExpandedSettings(const Settings& settings) noexcept;
void setExpandedFeatureEnabled(std::size_t index, bool enabled) noexcept;
bool applyExpandedConfig(Settings& settings, std::size_t index, std::string_view key,
                         std::string_view value, std::string& error) noexcept;
bool installExpandedHooks(Diagnostics& diagnostics, bool verifiedImage) noexcept;
void setExpandedImage(std::uintptr_t base, ExpandedRead read) noexcept;
bool expandedDispatchReady() noexcept;
bool expandedHooksResident() noexcept;
void expandedOnTick(void* localPlayer) noexcept;
void expandedOnRender(void* levelRenderer, void* screenContext, void* parameters) noexcept;
void clearExpandedOverlays() noexcept;
void shutdownExpandedFeatures() noexcept;
void triggerExpandedChatPing() noexcept;

struct WorldVec3 {
    float x{};
    float y{};
    float z{};
};

struct WorldBeam {
    WorldVec3 base{};
    float width{};
    float height{};
    std::uint32_t color{};
};

struct WorldLine {
    WorldVec3 start{};
    WorldVec3 end{};
    std::uint32_t color{};
};

namespace combat {

std::size_t collectNearbyActors(void* localPlayer, float extent, void** actors,
                                float* distances, std::size_t capacity,
                                ExpandedRead read) noexcept;
void drawWorldOverlay(void* levelRenderer, void* screenContext,
                      const WorldBeam* beams, std::size_t beamCount,
                      const WorldLine* lines, std::size_t lineCount,
                      ExpandedRead read) noexcept;

}

}
