#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>

namespace evenbetter {

enum class Feature : std::size_t {
    Crosshair,
    Counts,
    Combat,
    Chestplate,
    ChatNotify,
    DamageVignette,
    SmoothInventory,
    LootBeams,
    NoBreakDelay,
    QuickSwap,
    ParticleInteractions,
    SwordAxeSwap,
    Pet,
    VisibleBarriers,
    PetOwner
};

inline constexpr std::size_t FeatureCount = 15;
inline constexpr std::size_t FirstExpandedFeature = 4;
inline constexpr std::array<std::string_view, FeatureCount> FeatureKeys{
    "crosshair", "counts", "combat", "chestplate", "chatnotify", "vignette",
    "smoothinventory", "lootbeams", "nobreakdelay", "quickswap",
    "particleinteractions", "swordaxeswap", "pet",
    "visiblebarriers", "petowner"};
inline constexpr std::array<std::string_view, FeatureCount> FeatureNames{
    "Aim Indicator", "Smart Hotbar Counts", "Combat Hitbox", "Utilities Swap",
    "Chat Notify", "Damage Vignette", "Smooth Animations",
    "Loot Beams", "No Delay", "Quick Swap", "Particle Interactions", "Utilities Swap Tool",
    "Pet Companion", "Visible Barriers", "Pet Owner"};
inline constexpr std::array<std::string_view, FeatureCount> FeatureDescriptions{
    "Enhances crosshair with target, hitmarker, elytra, rocket, and shield indicators.",
    "Hotbar totals.",
    "Entity and player hitboxes.",
    "Swap chestplate/elytra, or switch between sword and axe.",
    "Alerts you when your trigger word appears in chat.",
    "Red vignette at low health.",
    "Animates inventory item swaps and smooths the HUD hotbar selector.",
    "Shows loot beams on rarity items.",
    "No delay options for block breaking and XP bottle throwing.",
    "Arm the Quick Swap button, then tap items to transfer them between container and inventory.",
    "Particles for placing, breaking and using blocks, plus ambient campfire, fire and lava effects.",
    "Included in Utilities Swap.",
    "A little pet that wanders your screen: walks, sleeps, blinks and sometimes runs.",
    "Renders invisible barrier, light, and structure void blocks at all times.",
    "Displays the owner's name above tamed pets."};

struct FeatureSetting {
    bool enabled{true};
    int toggleKey{};
};

inline constexpr std::array<std::string_view, 1> CrosshairFamilyKeys{"target"};
inline constexpr std::array<std::string_view, 1> CrosshairFamilyNames{"Player target"};
struct CrosshairSettings {
    std::array<bool, 1> families{true};
    bool entityIndicator{true};
    bool playersOnly{false};
    bool hitmarker{true};
    bool meleeHitmarker{false};
    bool elytraIndicator{true};
    bool rocketIndicator{true};
    bool shieldIndicator{true};
    bool centerCrosshair{true};
    float scale{1.0f};
    int offsetX{0};
    int offsetY{0};
    std::uint32_t color{0xffffffffu};
    bool dynamicColor{true};
};

struct CombatSettings {
    std::uint32_t hitboxColor{0xffffffffu};
    std::uint32_t targetColor{0xffff0000u};
    int lineWidth{2};
    int hitboxOffset{5};
};

struct ChestplateSettings {
    bool showButton{true};
    bool liveArmorIcon{true};
    int swapKeybind{};
};

struct ChatNotifySettings {
    std::string trigger{"arrow"};
    bool sound{true};
    int soundVolume{80};
};

struct VignetteSettings {
    int maxHealth{20};
    float threshold{0.5f};
    float intensity{0.7f};
    std::uint32_t color{0xffff0000u};
};

struct LootBeamsSettings {
    int range{24};
    int maxMarkers{8};
    int opacity{85};
    int lbIntensity{100};
    bool lbCommon{false};
    bool lbUncommon{true};
    bool lbRare{true};
    bool lbEpic{true};
    bool lbOther{true};
    int lbHeightPercent{100};
    int lbWidthPercent{100};
    int lbAnimSpeedPercent{100};
    bool lbPulse{true};
    bool lbRays{true};
    bool lbHalo{true};
    bool lbRipples{true};
    bool lbSparkles{true};
    bool lbGroundLight{true};
    int lbLightPercent{100};
    bool lbDespawn{true};
    int lbMaxDistance{256};
};

struct NoDelaySettings {
    bool noBreakDelay{true};
    bool noXpBottleDelay{true};
};

struct ParticleSettings {
    bool placement{true};
    bool breaking{true};
    bool tools{true};
    bool ambient{true};
    bool vanilla{true};
};

struct QuickSwapSettings {
    bool resetToggle{false};
};

struct SwordAxeSettings {
    bool showButton{true};
};

struct PetSettings {
    int opacity{100};
    int sizePercent{100};
    int speedPercent{100};
    bool smoothFrames{true};
};

struct SmoothInventorySettings {
    int durationMs{300};
    bool smoothSwap{true};
    bool smoothHotbar{true};
    int hotbarSpeed{25};
};

struct Settings {
    Settings() {
        features[static_cast<std::size_t>(Feature::VisibleBarriers)].enabled = false;
    }

    std::array<FeatureSetting, FeatureCount> features{};
    CrosshairSettings crosshair;
    CombatSettings combat;
    ChestplateSettings chestplate;
    ChatNotifySettings chatNotify;
    VignetteSettings vignette;
    LootBeamsSettings lootBeams;
    SmoothInventorySettings smoothInventory;
    NoDelaySettings noDelay;
    QuickSwapSettings quickSwap;
    ParticleSettings particles;
    SwordAxeSettings swordAxe;
    PetSettings pet;
};

enum class SettingsLoad { Loaded, Missing, Failed };

class SettingsFile {
public:
    explicit SettingsFile(std::filesystem::path path) : mPath(std::move(path)) {}
    SettingsLoad load(Settings& settings, std::string& error);
    bool save(const Settings& settings, std::string& error);
    const std::filesystem::path& path() const noexcept { return mPath; }
    bool writable() const noexcept { return mWritable; }

private:
    std::filesystem::path mPath;
    std::string mDocument{"{}"};
    bool mWritable{true};
};

bool validToggleKey(int key) noexcept;
bool validTriggerText(std::string_view value) noexcept;
bool parseColorValue(std::string_view value, std::uint32_t& output) noexcept;
bool parseLineWidthValue(std::string_view value, int& output) noexcept;
bool parseHitboxOffsetValue(std::string_view value, int& output) noexcept;
bool parseSwapKeybindValue(std::string_view value, int& output) noexcept;
bool parseRangedIntValue(std::string_view value, int minimum, int maximum, int& output) noexcept;
bool parseUnitFloatValue(std::string_view value, float& output) noexcept;
bool parseCrosshairScaleValue(std::string_view value, float& output) noexcept;
bool parseVignetteMaxHealthValue(std::string_view value, int& output) noexcept;
bool parseVignetteThresholdValue(std::string_view value, float& output) noexcept;
bool parseVignetteIntensityValue(std::string_view value, float& output) noexcept;
bool parseLootRangeValue(std::string_view value, int& output) noexcept;
bool parseLootMaxMarkersValue(std::string_view value, int& output) noexcept;
bool parseLootOpacityValue(std::string_view value, int& output) noexcept;
bool parseSwapDurationValue(std::string_view value, int& output) noexcept;
bool parseHotbarSpeedValue(std::string_view value, int& output) noexcept;
std::string formatColorValue(std::uint32_t value);
std::string formatHitboxOffsetValue(int value);
std::string formatUnitFloatValue(float value);

}
