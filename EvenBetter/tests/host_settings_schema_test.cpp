#include "FeatureSchemas.hpp"
#include "Settings.hpp"

#include <nlohmann/json.hpp>

#include <cassert>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace {

using json = nlohmann::json;

constexpr std::size_t kMaxConfigStringLength = 2048;
constexpr std::size_t kMaxDescriptionLength = 1024;
constexpr std::size_t kMaxConfigSchemaBytes = 512 * 1024;
constexpr std::size_t kMaxConfigSchemaCategories = 48;
constexpr std::size_t kMaxConfigSchemaNodes = 512;
constexpr std::size_t kMaxConfigSchemaOptions = 2048;

std::string stringField(const json& object, const char* key) {
    const auto value = object.find(key);
    if (value == object.end() || !value->is_string()) return {};
    return value->get<std::string>();
}

bool underLimit(std::string_view value, std::size_t limit) {
    return value.size() <= limit;
}

bool validateSchema(std::string_view schemaJson, std::string& reason) {
    if (schemaJson.empty() || schemaJson.size() > kMaxConfigSchemaBytes) {
        reason = "invalid schema size";
        return false;
    }
    try {
        const auto root = json::parse(schemaJson);
        if (!root.is_object() || root.value("version", 0) != 2 ||
            !root.contains("categories") || !root.contains("nodes")) {
            reason = "unsupported or incomplete schema";
            return false;
        }
        const auto& categories = root.at("categories");
        const auto& nodes = root.at("nodes");
        if (!categories.is_array() || !nodes.is_array() ||
            categories.size() > kMaxConfigSchemaCategories ||
            nodes.size() > kMaxConfigSchemaNodes) {
            reason = "invalid category or node count";
            return false;
        }

        static const std::unordered_set<std::string> validTypes = {
            "toggle", "slider_int", "slider_float", "range_slider", "choice",
            "multi_choice", "toggle_group", "ordered_list", "color", "keybind",
            "text", "multiline_text", "button", "info", "section"};
        static const std::unordered_set<std::string> validStyles = {
            "auto", "radio", "segmented", "dropdown", "chips", "checklist"};
        static const std::unordered_set<std::string> validOps = {
            "equals", "not_equals", "truthy", "falsy", "contains"};

        std::unordered_set<std::string> categoryIds;
        for (const auto& category : categories) {
            if (!category.is_object()) {
                reason = "category is not an object";
                return false;
            }
            const std::string id = stringField(category, "id");
            const std::string title = stringField(category, "title");
            const std::string description = stringField(category, "description");
            if (id.empty() || !underLimit(id, kMaxConfigStringLength) ||
                !underLimit(title, kMaxConfigStringLength) ||
                !underLimit(description, kMaxDescriptionLength) ||
                !categoryIds.insert(id).second) {
                reason = "invalid category";
                return false;
            }
        }

        const std::string defaultCategory = stringField(root, "default_category");
        if (!defaultCategory.empty() && !categoryIds.contains(defaultCategory)) {
            reason = "default category is not declared";
            return false;
        }

        std::unordered_set<std::string> nodeIds;
        std::size_t optionCount = 0;
        for (const auto& node : nodes) {
            if (!node.is_object()) {
                reason = "node is not an object";
                return false;
            }
            const std::string id = stringField(node, "id");
            const std::string key = stringField(node, "key");
            const std::string category = stringField(node, "category");
            const std::string type = stringField(node, "type");
            const std::string style = stringField(node, "style");
            if (id.empty() || !underLimit(id, kMaxConfigStringLength) ||
                !underLimit(key, kMaxConfigStringLength) ||
                !underLimit(category, kMaxConfigStringLength) ||
                !underLimit(stringField(node, "title"), kMaxConfigStringLength) ||
                !underLimit(stringField(node, "description"), kMaxDescriptionLength) ||
                !underLimit(stringField(node, "section"), kMaxConfigStringLength) ||
                !underLimit(stringField(node, "unit"), kMaxConfigStringLength) ||
                !underLimit(stringField(node, "placeholder"), kMaxDescriptionLength) ||
                !nodeIds.insert(id).second || !validTypes.contains(type) ||
                !validStyles.contains(style)) {
                reason = "invalid node " + id;
                return false;
            }
            if (!category.empty() && !categoryIds.contains(category)) {
                reason = "node " + id + " uses an undeclared category";
                return false;
            }
            if (type != "section" && type != "info" && type != "toggle_group" && key.empty()) {
                reason = "node " + id + " requires a key";
                return false;
            }
            if (!node.contains("max_length") || !node.at("max_length").is_number_integer()) {
                reason = "node " + id + " has invalid max_length";
                return false;
            }
            const int maxLength = node.at("max_length").get<int>();
            if (maxLength < 0 || maxLength > 65536) {
                reason = "node " + id + " has out-of-range max_length";
                return false;
            }

            if (node.contains("options")) {
                const auto& options = node.at("options");
                if (!options.is_array()) {
                    reason = "node " + id + " has invalid options";
                    return false;
                }
                optionCount += options.size();
                if (optionCount > kMaxConfigSchemaOptions) {
                    reason = "too many schema options";
                    return false;
                }
                std::unordered_set<std::string> optionValues;
                for (const auto& option : options) {
                    if (!option.is_object()) {
                        reason = "node " + id + " has a non-object option";
                        return false;
                    }
                    const std::string value = stringField(option, "value");
                    const std::string optionKey = stringField(option, "key");
                    if (!underLimit(value, kMaxConfigStringLength) ||
                        !underLimit(optionKey, kMaxConfigStringLength) ||
                        !underLimit(stringField(option, "label"), kMaxConfigStringLength) ||
                        !underLimit(stringField(option, "description"), kMaxDescriptionLength) ||
                        !underLimit(stringField(option, "current_value"), kMaxConfigStringLength)) {
                        reason = "node " + id + " has an oversized option field";
                        return false;
                    }
                    if (type != "toggle_group" && !value.empty() && !optionValues.insert(value).second) {
                        reason = "node " + id + " has duplicate option values";
                        return false;
                    }
                    if (type == "toggle_group" && value.empty() && optionKey.empty()) {
                        reason = "node " + id + " has an invalid toggle-group option";
                        return false;
                    }
                }
            }

            for (const char* field : {"visible_when", "enabled_when"}) {
                if (!node.contains(field)) continue;
                const auto& conditions = node.at(field);
                if (!conditions.is_array() || conditions.size() > 32) {
                    reason = "node " + id + " has invalid conditions";
                    return false;
                }
                for (const auto& condition : conditions) {
                    if (!condition.is_object()) {
                        reason = "node " + id + " has a non-object condition";
                        return false;
                    }
                    const std::string conditionKey = stringField(condition, "key");
                    const std::string op = stringField(condition, "op");
                    if (conditionKey.empty() || !underLimit(conditionKey, kMaxConfigStringLength) ||
                        !underLimit(stringField(condition, "value"), kMaxConfigStringLength) ||
                        !validOps.contains(op)) {
                        reason = "node " + id + " has an invalid condition";
                        return false;
                    }
                }
            }
        }
        return true;
    } catch (const std::exception& error) {
        reason = std::string("JSON error: ") + error.what();
        return false;
    }
}

std::string readFile(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    std::ostringstream output;
    output << input.rdbuf();
    return output.str();
}

}

int main() {
    using namespace evenbetter;
    static_assert(FeatureCount == 15);
    static_assert(FirstExpandedFeature == 4);

    Settings settings;
    assert(settings.features.size() == 15);
    assert(settings.features[static_cast<std::size_t>(Feature::VisibleBarriers)].enabled == false);
    assert(settings.features[static_cast<std::size_t>(Feature::PetOwner)].enabled == true);
    assert(settings.chatNotify.trigger == "arrow");
    assert(validTriggerText("arrow"));
    assert(validTriggerText("hit player"));
    assert(!validTriggerText(""));
    assert(!validTriggerText("   "));
    assert(!validTriggerText(std::string(65, 'a')));
    assert(!validTriggerText("bad\ntext"));
    assert(!validTriggerText("bad\x7f text"));

    settings.features[static_cast<std::size_t>(Feature::ChatNotify)].enabled = false;
    settings.features[static_cast<std::size_t>(Feature::DamageVignette)].toggleKey = 42;
    settings.features[static_cast<std::size_t>(Feature::VisibleBarriers)].enabled = true;
    settings.features[static_cast<std::size_t>(Feature::PetOwner)].toggleKey = 77;
    settings.crosshair.playersOnly = true;
    settings.crosshair.meleeHitmarker = true;
    settings.crosshair.dynamicColor = false;
    settings.crosshair.color = 0xff112233u;
    settings.crosshair.scale = 1.75f;
    settings.crosshair.offsetX = -12;
    settings.crosshair.offsetY = 8;
    settings.chatNotify.trigger = "hit player";
    settings.vignette.maxHealth = 30;
    settings.vignette.threshold = 0.35f;
    settings.vignette.intensity = 0.85f;
    settings.vignette.color = 0xff00ff00u;
    settings.lootBeams.range = 40;
    settings.lootBeams.opacity = 85;
    settings.lootBeams.maxMarkers = 6;
    settings.smoothInventory.durationMs = 420;
    settings.smoothInventory.smoothHotbar = false;
    settings.smoothInventory.hotbarSpeed = 14;

    const auto path = std::filesystem::path("/tmp/evenbetter-quality-settings.json");
    std::error_code fsError;
    std::filesystem::remove(path, fsError);
    std::string error;
    SettingsFile file(path);
    assert(file.save(settings, error));
    const std::string persistedText = readFile(path);
    Settings loaded;
    assert(file.load(loaded, error) == SettingsLoad::Loaded);
    assert(loaded.features[static_cast<std::size_t>(Feature::ChatNotify)].enabled == false);
    assert(loaded.features[static_cast<std::size_t>(Feature::DamageVignette)].toggleKey == 42);
    assert(loaded.features[static_cast<std::size_t>(Feature::VisibleBarriers)].enabled == true);
    assert(loaded.features[static_cast<std::size_t>(Feature::PetOwner)].toggleKey == 77);
    assert(loaded.crosshair.playersOnly == true);
    assert(loaded.crosshair.meleeHitmarker == true);
    assert(loaded.crosshair.dynamicColor == false);
    assert(loaded.crosshair.color == 0xff112233u);
    assert(loaded.crosshair.scale > 1.74f && loaded.crosshair.scale < 1.76f);
    assert(loaded.crosshair.offsetX == -12);
    assert(loaded.crosshair.offsetY == 8);
    assert(loaded.chatNotify.trigger == "hit player");
    assert(loaded.vignette.maxHealth == 30);
    assert(loaded.vignette.threshold > 0.349f && loaded.vignette.threshold < 0.351f);
    assert(loaded.vignette.intensity > 0.849f && loaded.vignette.intensity < 0.851f);
    assert(loaded.vignette.color == 0xff00ff00u);
    assert(loaded.lootBeams.range == 40);
    assert(loaded.lootBeams.opacity == 85);
    assert(loaded.lootBeams.maxMarkers == 6);
    assert(loaded.smoothInventory.durationMs == 420);
    assert(loaded.smoothInventory.smoothHotbar == false);
    assert(loaded.smoothInventory.hotbarSpeed == 14);

    loaded.chatNotify.trigger = "";
    assert(!file.save(loaded, error));
    assert(readFile(path) == persistedText);
    std::cout << "SETTINGS 15 TEST PASS\n";
    std::cout << "CHAT TRIGGER PERSISTENCE PASS\n";

    std::vector<std::string> schemas;
    for (std::size_t index = 0; index < FeatureCount; ++index) {
        const std::string schema = buildFeatureSchema(index, settings, "Saved");
        assert(!schema.empty());
        std::string reason;
        if (!validateSchema(schema, reason)) {
            std::cerr << "V2 SCHEMA " << index << " FAIL: " << reason << "\n";
            return 1;
        }
        const auto root = json::parse(schema);
        assert(!root.at("categories").empty());
        assert(stringField(root.at("categories").at(0), "id") == "even_better");
        bool hasSection = false;
        for (const auto& node : root.at("nodes")) {
            if (stringField(node, "type") == "section") hasSection = true;
        }
        assert(hasSection);
        schemas.push_back(schema);
    }

    const auto crosshairSchema = json::parse(schemas[static_cast<std::size_t>(Feature::Crosshair)]);
    std::map<std::string, json> crosshairNodes;
    for (const auto& node : crosshairSchema.at("nodes")) crosshairNodes[stringField(node, "id")] = node;
    assert(crosshairNodes.contains("crosshair_indicators_section"));
    assert(crosshairNodes.contains("crosshair_appearance_section"));
    assert(crosshairNodes.contains("entityIndicator"));
    assert(crosshairNodes.contains("playersOnly"));
    assert(crosshairNodes.contains("hitmarker"));
    assert(crosshairNodes.contains("meleeHitmarker"));
    assert(crosshairNodes.contains("elytraIndicator"));
    assert(crosshairNodes.contains("rocketIndicator"));
    assert(crosshairNodes.contains("shieldIndicator"));
    assert(crosshairNodes.contains("centerCrosshair"));
    assert(crosshairNodes.contains("dynamicColor"));
    assert(crosshairNodes.contains("color"));
    assert(crosshairNodes.contains("scale"));
    assert(crosshairNodes.contains("offsetX"));
    assert(crosshairNodes.contains("offsetY"));

    const auto swap = json::parse(schemas[static_cast<std::size_t>(Feature::SmoothInventory)]);
    std::map<std::string, json> swapNodes;
    for (const auto& node : swap.at("nodes")) swapNodes[stringField(node, "id")] = node;
    assert(swapNodes.contains("smooth_inventory_section"));
    assert(swapNodes.contains("smooth_hud_section"));
    assert(swapNodes.contains("durationMs"));
    assert(swapNodes.contains("smoothSwap"));
    assert(swapNodes.contains("smoothHotbar"));
    assert(swapNodes.contains("hotbarSpeed"));

    assert(std::string(FeatureNames[static_cast<std::size_t>(Feature::Crosshair)])
           == "Aim Indicator");
    assert(std::string(FeatureNames[static_cast<std::size_t>(Feature::SmoothInventory)])
           == "Smooth Animations");
    assert(std::string(FeatureNames[static_cast<std::size_t>(Feature::VisibleBarriers)])
           == "Visible Barriers");
    assert(std::string(FeatureNames[static_cast<std::size_t>(Feature::PetOwner)])
           == "Pet Owner");
    for (const auto& schema : schemas) assert(schema.find("UNRESOLVED") == std::string::npos);

    std::cout << "V2 SCHEMA 15 TEST PASS\n";
    return 0;
}
