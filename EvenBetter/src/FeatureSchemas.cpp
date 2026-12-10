#include "FeatureSchemas.hpp"

#include "Settings.hpp"

#include <pl/ModMenuConfig.hpp>

#include <cstdio>
#include <string>
#include <string_view>
#include <utility>

namespace evenbetter {
namespace {

constexpr std::string_view SectionId = "even_better";
constexpr std::string_view SectionTitle = "Even Better";

std::string boolValue(bool value) { return value ? "true" : "false"; }

std::string formatFloat2(float value) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%.2f", static_cast<double>(value));
    return std::string(buf);
}

void addNode(pl::modmenu::ConfigSchemaBuilder& builder, std::string key, std::string title,
             std::string description, pl::modmenu::ConfigControlTypeV2 type,
             std::string defaultValue, std::string currentValue,
             std::string minValue = {}, std::string maxValue = {}, std::string step = {},
             std::string placeholder = {}, std::string actionValue = "true",
             int maxLength = 0, bool hasCurrentValue = true,
             std::vector<pl::modmenu::ConfigConditionV2> visibleWhen = {}) {
    pl::modmenu::ConfigNodeV2 node;
    node.id = node.key = std::move(key);
    node.category = std::string(SectionId);
    node.section = std::string(SectionTitle);
    node.title = std::move(title);
    node.description = std::move(description);
    node.type = type;
    node.defaultValue = std::move(defaultValue);
    node.currentValue = std::move(currentValue);
    node.hasCurrentValue = hasCurrentValue;
    node.minValue = std::move(minValue);
    node.maxValue = std::move(maxValue);
    node.step = std::move(step);
    node.placeholder = std::move(placeholder);
    node.actionValue = std::move(actionValue);
    node.maxLength = maxLength;
    node.visibleWhen = std::move(visibleWhen);
    builder.node(std::move(node));
}

void addSection(pl::modmenu::ConfigSchemaBuilder& builder) {
    pl::modmenu::ConfigNodeV2 node;
    node.id = "even_better_section";
    node.category = std::string(SectionId);
    node.section = std::string(SectionTitle);
    node.title = std::string(SectionTitle);
    node.type = pl::modmenu::ConfigControlTypeV2::Section;
    node.collapsible = true;
    builder.node(std::move(node));
}

void addSubSection(pl::modmenu::ConfigSchemaBuilder& builder, std::string id,
                   std::string title) {
    pl::modmenu::ConfigNodeV2 node;
    node.id = std::move(id);
    node.category = std::string(SectionId);
    node.section = std::string(SectionTitle);
    node.title = std::move(title);
    node.type = pl::modmenu::ConfigControlTypeV2::Section;
    node.collapsible = true;
    builder.node(std::move(node));
}

pl::modmenu::ConfigConditionV2 truthy(const char* key) {
    pl::modmenu::ConfigConditionV2 c;
    c.key = key;
    c.op = pl::modmenu::ConfigConditionOpV2::Truthy;
    return c;
}

pl::modmenu::ConfigConditionV2 falsy(const char* key) {
    pl::modmenu::ConfigConditionV2 c;
    c.key = key;
    c.op = pl::modmenu::ConfigConditionOpV2::Falsy;
    return c;
}

}

std::string_view chatStatusSaved() noexcept {
    return "Saved";
}

std::string_view chatStatusPreview() noexcept {
    return "Ping preview triggered.";
}

std::string_view chatDraftStatus(bool valid) noexcept {
    return valid ? "Unsaved changes - tap Apply trigger."
                 : "Invalid trigger - not saved.";
}

std::string buildFeatureSchema(std::size_t index, const Settings& settings,
                               std::string_view chatStatus) {
    static_cast<void>(chatStatus);
    if (index >= FeatureCount) return {};
    using namespace pl::modmenu;
    ConfigSchemaBuilder builder;
    builder.category(std::string(SectionId), std::string(SectionTitle))
        .defaultCategory(std::string(SectionId));
    addSection(builder);
    addNode(builder, "toggle_key", "Toggle module key", "Unbound by default.",
        ConfigControlTypeV2::Keybind, "0",
        std::to_string(settings.features[index].toggleKey));

    if (index == static_cast<std::size_t>(Feature::Crosshair)) {
        addSubSection(builder, "crosshair_indicators_section", "Indicators");
        addNode(builder, "entityIndicator", "Entity Indicator",
            "Show aim indicator when targeting entities or players.",
            ConfigControlTypeV2::Toggle, "true", boolValue(settings.crosshair.entityIndicator));
        addNode(builder, "playersOnly", "Players Only",
            "Only show the entity aim indicator on players.",
            ConfigControlTypeV2::Toggle, "false", boolValue(settings.crosshair.playersOnly),
            {}, {}, {}, {}, "true", 0, true, {truthy("entityIndicator")});
        addNode(builder, "hitmarker", "Projectile Hitmarker",
            "Flash a hitmarker when your projectile hits an entity.",
            ConfigControlTypeV2::Toggle, "true", boolValue(settings.crosshair.hitmarker));
        addNode(builder, "meleeHitmarker", "Melee Hitmarker",
            "Flash a hitmarker on melee attacks as well.",
            ConfigControlTypeV2::Toggle, "false", boolValue(settings.crosshair.meleeHitmarker));
        addNode(builder, "elytraIndicator", "Elytra Indicator",
            "Display wing indicator beneath the crosshair while wearing an elytra.",
            ConfigControlTypeV2::Toggle, "true", boolValue(settings.crosshair.elytraIndicator));
        addNode(builder, "rocketIndicator", "Rocket Progress Bar",
            "Display firework boost remaining bar while gliding.",
            ConfigControlTypeV2::Toggle, "true", boolValue(settings.crosshair.rocketIndicator));
        addNode(builder, "shieldIndicator", "Shield Indicator",
            "Display shield status when targeting a blocking player or when their shield breaks.",
            ConfigControlTypeV2::Toggle, "true", boolValue(settings.crosshair.shieldIndicator));
        addNode(builder, "centerCrosshair", "Center Crosshair",
            "Render the vanilla center crosshair alongside indicators.",
            ConfigControlTypeV2::Toggle, "true", boolValue(settings.crosshair.centerCrosshair));

        addSubSection(builder, "crosshair_appearance_section", "Appearance");
        addNode(builder, "dynamicColor", "Dynamic Color (Vanilla Invert)",
            "Match vanilla crosshair environment-invert blending.",
            ConfigControlTypeV2::Toggle, "true", boolValue(settings.crosshair.dynamicColor));
        addNode(builder, "color", "Indicator Color",
            "Custom tint color when Dynamic Color is off.",
            ConfigControlTypeV2::Color, "#FFFFFFFF", formatColorValue(settings.crosshair.color),
            {}, {}, {}, {}, "true", 0, true, {falsy("dynamicColor")});
        addNode(builder, "scale", "Indicator Scale",
            "Scale multiplier for crosshair indicators.",
            ConfigControlTypeV2::SliderFloat, "1.00", formatFloat2(settings.crosshair.scale),
            "0.50", "4.00", "0.25");
        addNode(builder, "offsetX", "Horizontal Offset",
            "Shift crosshair indicators horizontally in UI pixels.",
            ConfigControlTypeV2::SliderInt, "0", std::to_string(settings.crosshair.offsetX),
            "-64", "64", "1");
        addNode(builder, "offsetY", "Vertical Offset",
            "Shift crosshair indicators vertically in UI pixels.",
            ConfigControlTypeV2::SliderInt, "0", std::to_string(settings.crosshair.offsetY),
            "-64", "64", "1");
    } else if (index == static_cast<std::size_t>(Feature::Combat)) {
        addNode(builder, "hitboxColor", "Normal color", "Hitbox color.",
            ConfigControlTypeV2::Color, "#FFFFFFFF", formatColorValue(settings.combat.hitboxColor));
        addNode(builder, "targetColor", "Target color", "Target color.",
            ConfigControlTypeV2::Color, "#FFFF0000", formatColorValue(settings.combat.targetColor));
        addNode(builder, "lineWidth", "Line width", "Line width.",
            ConfigControlTypeV2::SliderInt, "2", std::to_string(settings.combat.lineWidth),
            "1", "4", "1");
        addNode(builder, "hitboxOffset", "Hitbox offset", "Hitbox offset.",
            ConfigControlTypeV2::SliderFloat, "0.05",
            formatHitboxOffsetValue(settings.combat.hitboxOffset), "-0.10", "0.30", "0.01");
    } else if (index == static_cast<std::size_t>(Feature::Chestplate)) {
        addSubSection(builder, "utilities_chestplate_section", "Chestplate Swapper");
        addNode(builder, "showButton", "Show button", "On-screen button.",
            ConfigControlTypeV2::Toggle, "true", boolValue(settings.chestplate.showButton));
        addNode(builder, "liveArmorIcon", "Live armor icon", "Armor icon.",
            ConfigControlTypeV2::Toggle, "true", boolValue(settings.chestplate.liveArmorIcon));
        addNode(builder, "swapKeybind", "Swap key", "Unbound by default.",
            ConfigControlTypeV2::Keybind, "0", std::to_string(settings.chestplate.swapKeybind));
        addSubSection(builder, "utilities_tools_section", "Tool Swapper");
        addNode(builder, "swordAxeButton", "Show sword/axe swap button",
            "Show the TOOL button that switches between a sword and an axe in your hotbar. With an empty hand (or another item held) the button first swaps to a sword; sword swaps to axe and axe swaps back to sword.",
            ConfigControlTypeV2::Toggle, "true", boolValue(settings.swordAxe.showButton));
    } else if (index == static_cast<std::size_t>(Feature::ChatNotify)) {
        addNode(builder, "trigger_draft", "Trigger words",
            "Words that ping you, separated by commas. Tap Apply to save.",
            ConfigControlTypeV2::Text, settings.chatNotify.trigger, "", {}, {}, {},
            "e.g. arrow", "true", 64, false);
        addNode(builder, "trigger_apply", "Apply trigger",
            "Save the trigger words above.",
            ConfigControlTypeV2::Button, "", "", {}, {}, {}, {}, "commit", 0);
        addNode(builder, "trigger_test", "Test ping",
            "Preview the alert sound and badge.",
            ConfigControlTypeV2::Button, "", "", {}, {}, {}, {}, "test", 0);
        addNode(builder, "sound", "Notification sound",
            "Play a sound when you are pinged.",
            ConfigControlTypeV2::Toggle, "true", boolValue(settings.chatNotify.sound));
        addNode(builder, "soundVolume", "Sound volume",
            "How loud the alert sound is.",
            ConfigControlTypeV2::SliderInt, "80",
            std::to_string(settings.chatNotify.soundVolume), "0", "100", "5");
    } else if (index == static_cast<std::size_t>(Feature::DamageVignette)) {
        addNode(builder, "threshold", "Threshold", "Low-health threshold.",
            ConfigControlTypeV2::SliderFloat, "0.50",
            formatUnitFloatValue(settings.vignette.threshold), "0.10", "1.00", "0.01");
        addNode(builder, "intensity", "Intensity", "Radial intensity.",
            ConfigControlTypeV2::SliderFloat, "0.70",
            formatUnitFloatValue(settings.vignette.intensity), "0.05", "1.00", "0.01");
        addNode(builder, "color", "Color", "Radial color.",
            ConfigControlTypeV2::Color, "#FFFF0000",
            formatColorValue(settings.vignette.color));
    } else if (index == static_cast<std::size_t>(Feature::LootBeams)) {
        addNode(builder, "range", "Range", "World beam range.",
            ConfigControlTypeV2::SliderInt, "24",
            std::to_string(settings.lootBeams.range), "4", "64", "1");
    }

    if (index == static_cast<std::size_t>(Feature::NoBreakDelay)) {
        addNode(builder, "noBreakDelay", "No break Delay",
            "Remove the delay after breaking a block before mining the next one.",
            ConfigControlTypeV2::Toggle, "true",
            boolValue(settings.noDelay.noBreakDelay));
        addNode(builder, "noXpBottleDelay", "No Xp Bottle delay",
            "Remove the delay between XP bottle throws completely.",
            ConfigControlTypeV2::Toggle, "true",
            boolValue(settings.noDelay.noXpBottleDelay));
    }
    if (index == static_cast<std::size_t>(Feature::QuickSwap)) {
        addNode(builder, "resetToggle", "Reset toggle on close",
            "Turn the Quick Swap button off when a container closes.",
            ConfigControlTypeV2::Toggle, "false", boolValue(settings.quickSwap.resetToggle));
    }
    if (index == static_cast<std::size_t>(Feature::ParticleInteractions)) {
        addNode(builder, "placement", "Placement particles",
            "Particles when you place a block.",
            ConfigControlTypeV2::Toggle, "true", boolValue(settings.particles.placement));
        addNode(builder, "breaking", "Breaking particles",
            "Particles when you break a block.",
            ConfigControlTypeV2::Toggle, "true", boolValue(settings.particles.breaking));
    }
    if (index == static_cast<std::size_t>(Feature::Pet)) {
        addNode(builder, "opacity", "Pet opacity",
            "How opaque the pet is (10-100%).",
            ConfigControlTypeV2::SliderInt, "100",
            std::to_string(settings.pet.opacity), "10", "100", "5");
        addNode(builder, "sizePercent", "Pet size",
            "Pet size as a percent of the default size.",
            ConfigControlTypeV2::SliderInt, "100",
            std::to_string(settings.pet.sizePercent), "50", "200", "5");
        addNode(builder, "speedPercent", "Pet movement speed",
            "How fast the pet walks and runs.",
            ConfigControlTypeV2::SliderInt, "100",
            std::to_string(settings.pet.speedPercent), "25", "200", "5");
        addNode(builder, "smoothFrames", "Frame smoothness",
            "Glide smoothly instead of stepping every 200 ms.",
            ConfigControlTypeV2::Toggle, "true", boolValue(settings.pet.smoothFrames));
    }
    if (index == static_cast<std::size_t>(Feature::SmoothInventory)) {
        addSubSection(builder, "smooth_inventory_section", "Smooth Inventory");
        addNode(builder, "smoothSwap", "Smooth Inventory",
            "Slide items between slots when they move.",
            ConfigControlTypeV2::Toggle, "true", boolValue(settings.smoothInventory.smoothSwap));
        addNode(builder, "durationMs", "Animation length (ms)",
            "How long an item takes to slide to its new slot.",
            ConfigControlTypeV2::SliderInt, "300",
            std::to_string(settings.smoothInventory.durationMs), "80", "900", "10");

        addSubSection(builder, "smooth_hud_section", "Smooth HUD");
        addNode(builder, "smoothHotbar", "Smooth Hotbar Selector",
            "Smoothly glide the HUD hotbar selection frame between slots.",
            ConfigControlTypeV2::Toggle, "true", boolValue(settings.smoothInventory.smoothHotbar));
        addNode(builder, "hotbarSpeed", "Hotbar Glide Speed",
            "Exponential smoothing responsiveness for the hotbar selector (higher = snappier).",
            ConfigControlTypeV2::SliderInt, "25",
            std::to_string(settings.smoothInventory.hotbarSpeed), "2", "40", "1");
    }
    return builder.toJson();
}

}
