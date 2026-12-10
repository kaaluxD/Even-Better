#include "Settings.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <stdexcept>

#include <nlohmann/json.hpp>

namespace evenbetter {
namespace {

constexpr std::size_t MaximumFileSize = 65536;

bool readBool(const nlohmann::json& object, const char* key, bool& output) noexcept {
    const auto value = object.find(key);
    if (value == object.end() || !value->is_boolean()) return false;
    output = value->get<bool>();
    return true;
}

bool readInt(const nlohmann::json& object, const char* key, int& output) noexcept {
    const auto value = object.find(key);
    if (value == object.end() || !value->is_number_integer()) return false;
    try {
        const auto number = value->get<std::int64_t>();
        if (number < -2147483648LL || number > 2147483647LL) return false;
        output = static_cast<int>(number);
        return true;
    } catch (...) {
        return false;
    }
}

bool readFloat(const nlohmann::json& object, const char* key, float& output) noexcept {
    const auto value = object.find(key);
    if (value == object.end() || !value->is_number()) return false;
    try {
        const auto number = value->get<double>();
        if (!std::isfinite(number) || number < -3.402823466e38 || number > 3.402823466e38)
            return false;
        output = static_cast<float>(number);
        return true;
    } catch (...) {
        return false;
    }
}

bool readString(const nlohmann::json& object, const char* key, std::string& output) noexcept {
    const auto value = object.find(key);
    if (value == object.end() || !value->is_string()) return false;
    try {
        const auto& text = value->get_ref<const std::string&>();
        if (!validTriggerText(text)) return false;
        output = text;
        return true;
    } catch (...) {
        return false;
    }
}

int hexValue(char value) noexcept {
    if (value >= '0' && value <= '9') return value - '0';
    if (value >= 'a' && value <= 'f') return value - 'a' + 10;
    if (value >= 'A' && value <= 'F') return value - 'A' + 10;
    return -1;
}

Settings decode(const nlohmann::json& document) {
    if (!document.is_object()) throw std::runtime_error("Configuration root must be an object.");
    Settings result;
    std::array<int, FeatureKeys.size()> assigned{};
    for (std::size_t i = 0; i < FeatureKeys.size(); ++i) {
        const auto key = std::string(FeatureKeys[i]);
        const auto section = document.find(key);
        if (section == document.end() || !section->is_object()) continue;
        bool enabled{};
        if (readBool(*section, "enabled", enabled)) result.features[i].enabled = enabled;
        int toggleKey{};
        if (readInt(*section, "toggle_key", toggleKey) && validToggleKey(toggleKey))
            result.features[i].toggleKey = toggleKey;
        const auto bind = result.features[i].toggleKey;
        if (bind) {
            bool duplicate{};
            for (std::size_t other = 0; other < i; ++other) duplicate = duplicate || assigned[other] == bind;
            if (duplicate) result.features[i].toggleKey = 0;
            else assigned[i] = bind;
        }
    }
    const auto crosshair = document.find("crosshair");
    if (crosshair != document.end() && crosshair->is_object()) {
        bool target{};
        if (readBool(*crosshair, "target", target)) {
            result.crosshair.families[0] = target;
            result.crosshair.entityIndicator = target;
        }
        bool flag{};
        if (readBool(*crosshair, "entityIndicator", flag)) {
            result.crosshair.entityIndicator = flag;
            result.crosshair.families[0] = flag;
        }
        if (readBool(*crosshair, "playersOnly", flag)) result.crosshair.playersOnly = flag;
        if (readBool(*crosshair, "hitmarker", flag)) result.crosshair.hitmarker = flag;
        if (readBool(*crosshair, "meleeHitmarker", flag)) result.crosshair.meleeHitmarker = flag;
        if (readBool(*crosshair, "elytraIndicator", flag)) result.crosshair.elytraIndicator = flag;
        if (readBool(*crosshair, "rocketIndicator", flag)) result.crosshair.rocketIndicator = flag;
        if (readBool(*crosshair, "shieldIndicator", flag)) result.crosshair.shieldIndicator = flag;
        if (readBool(*crosshair, "centerCrosshair", flag)) result.crosshair.centerCrosshair = flag;
        if (readBool(*crosshair, "dynamicColor", flag)) result.crosshair.dynamicColor = flag;
        float scale{};
        if (readFloat(*crosshair, "scale", scale)) {
            result.crosshair.scale = std::clamp(scale, 0.5f, 4.0f);
        }
        int off{};
        if (readInt(*crosshair, "offsetX", off)) result.crosshair.offsetX = std::clamp(off, -64, 64);
        if (readInt(*crosshair, "offsetY", off)) result.crosshair.offsetY = std::clamp(off, -64, 64);
        const auto color = crosshair->find("color");
        if (color != crosshair->end() && color->is_string()) {
            std::uint32_t parsed{};
            if (parseColorValue(color->get_ref<const std::string&>(), parsed)) {
                result.crosshair.color = parsed;
            }
        }
    }
    const auto combat = document.find("combat");
    if (combat != document.end() && combat->is_object()) {
        for (const auto& item : {"hitboxColor", "targetColor"}) {
            const auto value = combat->find(item);
            if (value == combat->end() || !value->is_string()) continue;
            std::uint32_t color{};
            if (!parseColorValue(value->get_ref<const std::string&>(), color)) continue;
            if (std::string_view(item) == "hitboxColor") result.combat.hitboxColor = color;
            else result.combat.targetColor = color;
        }
        int width{};
        if (readInt(*combat, "lineWidth", width)) {
            int parsed{};
            if (parseLineWidthValue(std::to_string(width), parsed)) result.combat.lineWidth = parsed;
        }
        const auto offset = combat->find("hitboxOffset");
        if (offset != combat->end() && offset->is_number()) {
            int parsed{};
            const std::string text = std::to_string(offset->get<double>());
            if (parseHitboxOffsetValue(text, parsed)) result.combat.hitboxOffset = parsed;
        }
    }
    const auto chestplate = document.find("chestplate");
    if (chestplate != document.end() && chestplate->is_object()) {
        bool showButton{};
        if (readBool(*chestplate, "showButton", showButton)) result.chestplate.showButton = showButton;
        bool liveArmorIcon{};
        if (readBool(*chestplate, "liveArmorIcon", liveArmorIcon)) result.chestplate.liveArmorIcon = liveArmorIcon;
        int swapKeybind{};
        if (readInt(*chestplate, "swapKeybind", swapKeybind)) {
            int parsed{};
            if (parseSwapKeybindValue(std::to_string(swapKeybind), parsed)) result.chestplate.swapKeybind = parsed;
        }
    }
    const auto chatNotify = document.find("chatnotify");
    if (chatNotify != document.end() && chatNotify->is_object()) {
        static_cast<void>(readString(*chatNotify, "trigger", result.chatNotify.trigger));
        bool sound{};
        if (readBool(*chatNotify, "sound", sound)) result.chatNotify.sound = sound;
        int soundVolume{};
        if (readInt(*chatNotify, "soundVolume", soundVolume))
            result.chatNotify.soundVolume = std::clamp(soundVolume, 0, 100);
    }
    const auto vignette = document.find("vignette");
    if (vignette != document.end() && vignette->is_object()) {
        int maxHealth{};
        if (readInt(*vignette, "maxHealth", maxHealth)) {
            int parsed{};
            if (parseVignetteMaxHealthValue(std::to_string(maxHealth), parsed)) result.vignette.maxHealth = parsed;
        }
        float threshold{};
        if (readFloat(*vignette, "threshold", threshold))
            result.vignette.threshold = std::clamp(threshold, 0.1f, 1.0f);
        float intensity{};
        if (readFloat(*vignette, "intensity", intensity))
            result.vignette.intensity = std::clamp(intensity, 0.05f, 1.0f);
        const auto color = vignette->find("color");
        if (color != vignette->end() && color->is_string()) {
            std::uint32_t parsed{};
            if (parseColorValue(color->get_ref<const std::string&>(), parsed)) result.vignette.color = parsed;
        }
    }
    const auto lootBeams = document.find("lootbeams");
    if (lootBeams != document.end() && lootBeams->is_object()) {
        int range{};
        if (readInt(*lootBeams, "range", range)) {
            int parsed{};
            if (parseLootRangeValue(std::to_string(range), parsed)) result.lootBeams.range = parsed;
        }
        int opacity{};
        if (readInt(*lootBeams, "opacity", opacity)) {
            int parsed{};
            if (parseLootOpacityValue(std::to_string(opacity), parsed)) result.lootBeams.opacity = parsed;
        }
        int maxMarkers{};
        if (readInt(*lootBeams, "maxMarkers", maxMarkers)) {
            int parsed{};
            if (parseLootMaxMarkersValue(std::to_string(maxMarkers), parsed)) result.lootBeams.maxMarkers = parsed;
        }
    }
    const auto smoothInventory = document.find("smoothinventory");
    if (smoothInventory != document.end() && smoothInventory->is_object()) {
        int durationMs{};
        if (readInt(*smoothInventory, "durationMs", durationMs)) {
            int parsed{};
            if (parseSwapDurationValue(std::to_string(durationMs), parsed)) result.smoothInventory.durationMs = parsed;
        }
        bool smoothSwap{};
        if (readBool(*smoothInventory, "smoothSwap", smoothSwap)) result.smoothInventory.smoothSwap = smoothSwap;
        bool smoothHotbar{};
        if (readBool(*smoothInventory, "smoothHotbar", smoothHotbar)) result.smoothInventory.smoothHotbar = smoothHotbar;
        int hotbarSpeed{};
        if (readInt(*smoothInventory, "hotbarSpeed", hotbarSpeed)) {
            int parsed{};
            if (parseHotbarSpeedValue(std::to_string(hotbarSpeed), parsed)) result.smoothInventory.hotbarSpeed = parsed;
        }
    }
    const auto particles = document.find("particles");
    if (particles != document.end() && particles->is_object()) {
        bool parsed{};
        if (readBool(*particles, "placement", parsed))
            result.particles.placement = parsed;
        if (readBool(*particles, "breaking", parsed))
            result.particles.breaking = parsed;
        if (readBool(*particles, "tools", parsed))
            result.particles.tools = parsed;
        if (readBool(*particles, "ambient", parsed))
            result.particles.ambient = parsed;
        if (readBool(*particles, "vanilla", parsed))
            result.particles.vanilla = parsed;
    }
    const auto noDelay = document.find("nodelay");
    if (noDelay != document.end() && noDelay->is_object()) {
        bool parsed{};
        if (readBool(*noDelay, "noBreakDelay", parsed))
            result.noDelay.noBreakDelay = parsed;
        if (readBool(*noDelay, "noXpBottleDelay", parsed))
            result.noDelay.noXpBottleDelay = parsed;
    }
    const auto quickSwap = document.find("quickswap");
    if (quickSwap != document.end() && quickSwap->is_object()) {
        bool reset{};
        if (readBool(*quickSwap, "resetToggle", reset)) result.quickSwap.resetToggle = reset;
    }
    const auto swordAxe = document.find("swordaxeswap");
    if (swordAxe != document.end() && swordAxe->is_object()) {
        bool show{};
        if (readBool(*swordAxe, "showButton", show)) result.swordAxe.showButton = show;
        if (readBool(*swordAxe, "swordAxeButton", show)) result.swordAxe.showButton = show;
    }
    if (chestplate != document.end() && chestplate->is_object()) {
        bool show{};
        if (readBool(*chestplate, "swordAxeButton", show)) result.swordAxe.showButton = show;
    }
    const auto pet = document.find("pet");
    if (pet != document.end() && pet->is_object()) {
        int value{};
        if (readInt(*pet, "opacity", value)) result.pet.opacity = std::clamp(value, 10, 100);
        if (readInt(*pet, "sizePercent", value)) result.pet.sizePercent = std::clamp(value, 50, 200);
        if (readInt(*pet, "speedPercent", value)) result.pet.speedPercent = std::clamp(value, 25, 200);
        bool smooth{};
        if (readBool(*pet, "smoothFrames", smooth)) result.pet.smoothFrames = smooth;
    }
    return result;
}

nlohmann::json& objectSection(nlohmann::json& document, const char* key) {
    auto& section = document[key];
    if (!section.is_object()) section = nlohmann::json::object();
    return section;
}

}

bool validToggleKey(int key) noexcept { return key >= 0 && key < 1024; }

bool parseColorValue(std::string_view value, std::uint32_t& output) noexcept {
    if ((value.size() != 7 && value.size() != 9) || value.front() != '#') return false;
    std::uint32_t color{};
    for (std::size_t i = 1; i < value.size(); ++i) {
        const int digit = hexValue(value[i]);
        if (digit < 0) return false;
        color = (color << 4) | static_cast<std::uint32_t>(digit);
    }
    if (value.size() == 7) color |= 0xff000000u;
    output = color;
    return true;
}

bool parseLineWidthValue(std::string_view value, int& output) noexcept {
    int parsed{};
    const auto result = std::from_chars(value.data(), value.data() + value.size(), parsed);
    if (result.ec != std::errc{} || result.ptr != value.data() + value.size()
        || parsed < 1 || parsed > 4) return false;
    output = parsed;
    return true;
}

bool parseHitboxOffsetValue(std::string_view value, int& output) noexcept {
    const std::string text(value);
    char* end{};
    const float offset = std::strtof(text.c_str(), &end);
    if (end != text.c_str() + text.size() || !std::isfinite(offset)
        || offset < -0.1001f || offset > 0.3001f) return false;
    output = std::clamp(static_cast<int>(std::lround(offset * 100.0f)), -10, 30);
    return true;
}

bool parseSwapKeybindValue(std::string_view value, int& output) noexcept {
    int parsed{};
    const auto result = std::from_chars(value.data(), value.data() + value.size(), parsed);
    if (result.ec != std::errc{} || result.ptr != value.data() + value.size()
        || parsed < 0 || parsed > 512) return false;
    output = parsed;
    return true;
}

bool validTriggerText(std::string_view value) noexcept {
    if (value.empty() || value.size() > 64) return false;
    bool hasVisibleCharacter{};
    for (const char character : value) {
        const auto byte = static_cast<unsigned char>(character);
        if (byte < 0x20 || byte == 0x7f) return false;
        hasVisibleCharacter = hasVisibleCharacter || byte != 0x20;
    }
    return hasVisibleCharacter;
}

bool parseRangedIntValue(std::string_view value, int minimum, int maximum, int& output) noexcept {
    int parsed{};
    const auto result = std::from_chars(value.data(), value.data() + value.size(), parsed);
    if (result.ec == std::errc{} && result.ptr == value.data() + value.size()) {
        if (parsed < minimum || parsed > maximum) return false;
        output = parsed;
        return true;
    }
    const std::string text(value);
    char* end{};
    const float asFloat = std::strtof(text.c_str(), &end);
    if (end == text.c_str() || *end != '\0' || !std::isfinite(asFloat)) return false;
    const int rounded = static_cast<int>(std::lround(asFloat));
    if (rounded < minimum || rounded > maximum) return false;
    output = rounded;
    return true;
}

bool parseUnitFloatValue(std::string_view value, float& output) noexcept {
    const std::string text(value);
    char* end{};
    const float parsed = std::strtof(text.c_str(), &end);
    if (end != text.c_str() + text.size() || !std::isfinite(parsed)
        || parsed < 0.0f || parsed > 1.0f) return false;
    output = parsed;
    return true;
}

bool parseCrosshairScaleValue(std::string_view value, float& output) noexcept {
    const std::string text(value);
    char* end{};
    const float parsed = std::strtof(text.c_str(), &end);
    if (end != text.c_str() + text.size() || !std::isfinite(parsed)
        || parsed < 0.499f || parsed > 4.001f) return false;
    output = std::clamp(parsed, 0.5f, 4.0f);
    return true;
}

bool parseVignetteMaxHealthValue(std::string_view value, int& output) noexcept {
    return parseRangedIntValue(value, 1, 100, output);
}

bool parseVignetteThresholdValue(std::string_view value, float& output) noexcept {
    float parsed{};
    if (!parseUnitFloatValue(value, parsed) || parsed < 0.1f || parsed > 1.0f) return false;
    output = parsed;
    return true;
}

bool parseVignetteIntensityValue(std::string_view value, float& output) noexcept {
    float parsed{};
    if (!parseUnitFloatValue(value, parsed) || parsed < 0.05f) return false;
    output = parsed;
    return true;
}

bool parseLootRangeValue(std::string_view value, int& output) noexcept {
    return parseRangedIntValue(value, 4, 64, output);
}

bool parseLootMaxMarkersValue(std::string_view value, int& output) noexcept {
    return parseRangedIntValue(value, 1, 64, output);
}

bool parseLootOpacityValue(std::string_view value, int& output) noexcept {
    return parseRangedIntValue(value, 10, 100, output);
}

bool parseSwapDurationValue(std::string_view value, int& output) noexcept {
    return parseRangedIntValue(value, 80, 900, output);
}

bool parseHotbarSpeedValue(std::string_view value, int& output) noexcept {
    return parseRangedIntValue(value, 2, 40, output);
}

std::string formatColorValue(std::uint32_t value) {
    char buffer[16];
    std::snprintf(buffer, sizeof(buffer), "#%08X", static_cast<unsigned int>(value));
    return std::string(buffer);
}

std::string formatHitboxOffsetValue(int value) {
    char buffer[16];
    std::snprintf(buffer, sizeof(buffer), "%.2f", static_cast<double>(value) / 100.0);
    return std::string(buffer);
}

std::string formatUnitFloatValue(float value) {
    char buffer[16];
    std::snprintf(buffer, sizeof(buffer), "%.2f", static_cast<double>(value));
    return std::string(buffer);
}

SettingsLoad SettingsFile::load(Settings& settings, std::string& error) {
    error.clear();
    mWritable = false;
    try {
        std::error_code ec;
        const bool exists = std::filesystem::exists(mPath, ec);
        if (ec) throw std::runtime_error("Cannot inspect configuration path: " + ec.message());
        if (!exists) {
            mDocument = "{}";
            settings = Settings{};
            mWritable = true;
            return SettingsLoad::Missing;
        }
        const auto size = std::filesystem::file_size(mPath);
        if (size > MaximumFileSize) throw std::runtime_error("Configuration exceeds 64 KiB.");
        std::ifstream input(mPath, std::ios::binary);
        if (!input) throw std::runtime_error("Cannot open configuration for reading.");
        std::string text(static_cast<std::size_t>(size), '\0');
        input.read(text.data(), static_cast<std::streamsize>(text.size()));
        if (!input && !text.empty()) throw std::runtime_error("Could not read the entire configuration.");
        const auto document = nlohmann::json::parse(text);
        const auto decoded = decode(document);
        mDocument = document.dump();
        settings = decoded;
        mWritable = true;
        return SettingsLoad::Loaded;
    } catch (const std::exception& ex) {
        error = ex.what();
        return SettingsLoad::Failed;
    }
}

bool SettingsFile::save(const Settings& settings, std::string& error) {
    error.clear();
    if (!mWritable) {
        error = "Invalid configuration was preserved; fix it before saving settings.";
        return false;
    }
    auto temporary = mPath;
    temporary += ".tmp";
    bool wroteTemporary{};
    try {
        auto document = nlohmann::json::parse(mDocument);
        for (std::size_t i = 0; i < FeatureKeys.size(); ++i) {
            const auto& setting = settings.features[i];
            if (!validToggleKey(setting.toggleKey)) throw std::runtime_error("Invalid keybind cannot be saved.");
            auto& section = objectSection(document, FeatureKeys[i].data());
            section["enabled"] = setting.enabled;
            section["toggle_key"] = setting.toggleKey;
        }
        auto& crosshair = objectSection(document, "crosshair");
        crosshair["target"] = settings.crosshair.entityIndicator;
        crosshair["entityIndicator"] = settings.crosshair.entityIndicator;
        crosshair["playersOnly"] = settings.crosshair.playersOnly;
        crosshair["hitmarker"] = settings.crosshair.hitmarker;
        crosshair["meleeHitmarker"] = settings.crosshair.meleeHitmarker;
        crosshair["elytraIndicator"] = settings.crosshair.elytraIndicator;
        crosshair["rocketIndicator"] = settings.crosshair.rocketIndicator;
        crosshair["shieldIndicator"] = settings.crosshair.shieldIndicator;
        crosshair["centerCrosshair"] = settings.crosshair.centerCrosshair;
        crosshair["dynamicColor"] = settings.crosshair.dynamicColor;
        crosshair["scale"] = std::clamp(settings.crosshair.scale, 0.5f, 4.0f);
        crosshair["offsetX"] = std::clamp(settings.crosshair.offsetX, -64, 64);
        crosshair["offsetY"] = std::clamp(settings.crosshair.offsetY, -64, 64);
        crosshair["color"] = formatColorValue(settings.crosshair.color);
        crosshair.erase("elytra");
        crosshair.erase("rocket");
        crosshair.erase("projectile_hit");
        crosshair.erase("rocket_hide_without_elytra");

        auto& combat = objectSection(document, "combat");
        combat["hitboxColor"] = formatColorValue(settings.combat.hitboxColor);
        combat["targetColor"] = formatColorValue(settings.combat.targetColor);
        combat["lineWidth"] = std::clamp(settings.combat.lineWidth, 1, 4);
        combat["hitboxOffset"] = std::clamp(settings.combat.hitboxOffset, -10, 30) / 100.0;
        auto& chestplate = objectSection(document, "chestplate");
        chestplate["showButton"] = settings.chestplate.showButton;
        chestplate["liveArmorIcon"] = settings.chestplate.liveArmorIcon;
        chestplate["swapKeybind"] = std::clamp(settings.chestplate.swapKeybind, 0, 512);
        chestplate["swordAxeButton"] = settings.swordAxe.showButton;
        auto& chatNotify = objectSection(document, "chatnotify");
        if (!validTriggerText(settings.chatNotify.trigger))
            throw std::runtime_error("Invalid chat trigger cannot be saved.");
        chatNotify["trigger"] = settings.chatNotify.trigger;
        chatNotify["sound"] = settings.chatNotify.sound;
        chatNotify["soundVolume"] = std::clamp(settings.chatNotify.soundVolume, 0, 100);
        auto& vignette = objectSection(document, "vignette");
        vignette["maxHealth"] = std::clamp(settings.vignette.maxHealth, 1, 100);
        vignette["threshold"] = std::clamp(settings.vignette.threshold, 0.1f, 1.0f);
        vignette["intensity"] = std::clamp(settings.vignette.intensity, 0.05f, 1.0f);
        vignette["color"] = formatColorValue(settings.vignette.color);
        auto& lootBeams = objectSection(document, "lootbeams");
        lootBeams["range"] = std::clamp(settings.lootBeams.range, 4, 64);
        lootBeams["maxMarkers"] = std::clamp(settings.lootBeams.maxMarkers, 1, 64);
        lootBeams["opacity"] = std::clamp(settings.lootBeams.opacity, 10, 100);
        auto& particles = objectSection(document, "particles");
        particles["placement"] = settings.particles.placement;
        particles["breaking"] = settings.particles.breaking;
        particles["tools"] = settings.particles.tools;
        particles["ambient"] = settings.particles.ambient;
        particles["vanilla"] = settings.particles.vanilla;
        auto& noDelay = objectSection(document, "nodelay");
        noDelay["noBreakDelay"] = settings.noDelay.noBreakDelay;
        noDelay["noXpBottleDelay"] = settings.noDelay.noXpBottleDelay;
        auto& quickSwap = objectSection(document, "quickswap");
        quickSwap["resetToggle"] = settings.quickSwap.resetToggle;
        auto& swordAxe = objectSection(document, "swordaxeswap");
        swordAxe["showButton"] = settings.swordAxe.showButton;
        auto& pet = objectSection(document, "pet");
        pet["opacity"] = std::clamp(settings.pet.opacity, 10, 100);
        pet["sizePercent"] = std::clamp(settings.pet.sizePercent, 50, 200);
        pet["speedPercent"] = std::clamp(settings.pet.speedPercent, 25, 200);
        pet["smoothFrames"] = settings.pet.smoothFrames;
        auto& smoothInventory = objectSection(document, "smoothinventory");
        smoothInventory["durationMs"] = std::clamp(settings.smoothInventory.durationMs, 80, 900);
        smoothInventory["smoothSwap"] = settings.smoothInventory.smoothSwap;
        smoothInventory["smoothHotbar"] = settings.smoothInventory.smoothHotbar;
        smoothInventory["hotbarSpeed"] = std::clamp(settings.smoothInventory.hotbarSpeed, 2, 40);
        static_cast<void>(decode(document));
        const auto text = document.dump(2) + "\n";
        if (text.size() > MaximumFileSize) throw std::runtime_error("Configuration exceeds 64 KiB.");
        if (!mPath.parent_path().empty()) std::filesystem::create_directories(mPath.parent_path());
        std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
        if (!output) throw std::runtime_error("Cannot open temporary configuration for writing.");
        wroteTemporary = true;
        output.write(text.data(), static_cast<std::streamsize>(text.size()));
        output.close();
        if (!output) throw std::runtime_error("Could not finish writing configuration.");
        std::filesystem::rename(temporary, mPath);
        wroteTemporary = false;
        mDocument = document.dump();
        return true;
    } catch (const std::exception& ex) {
        error = ex.what();
        if (wroteTemporary) {
            std::error_code ignored;
            std::filesystem::remove(temporary, ignored);
        }
        return false;
    }
}

}
