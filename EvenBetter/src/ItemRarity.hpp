#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace evenbetter {
namespace items {

enum class Rarity : std::uint8_t { Common, Uncommon, Rare, Epic };

struct RarityEntry {
    std::string_view identifier;
    Rarity rarity;
};

/* Vanilla Bedrock rarity tiers (minecraft.wiki/w/Rarity). Only items */
/* that genuinely carry a rarity are listed; everything else is      */
/* Common and gets no beam. Pattern rules below cover the armour     */
/* trim, pottery sherd and music disc families.                      */
inline constexpr std::size_t RarityEntryCount = 78;

inline constexpr std::array<RarityEntry, RarityEntryCount> RarityTable{{
    {"minecraft:beacon", Rarity::Rare},
    {"minecraft:bolt_armor_trim_smithing_template", Rarity::Uncommon},
    {"minecraft:chainmail_boots", Rarity::Uncommon},
    {"minecraft:chainmail_chestplate", Rarity::Uncommon},
    {"minecraft:chainmail_helmet", Rarity::Uncommon},
    {"minecraft:chainmail_leggings", Rarity::Uncommon},
    {"minecraft:coast_armor_trim_smithing_template", Rarity::Uncommon},
    {"minecraft:conduit", Rarity::Uncommon},
    {"minecraft:creeper_banner_pattern", Rarity::Uncommon},
    {"minecraft:creeper_head", Rarity::Uncommon},
    {"minecraft:disc_fragment_5", Rarity::Uncommon},
    {"minecraft:dragon_breath", Rarity::Uncommon},
    {"minecraft:dragon_egg", Rarity::Epic},
    {"minecraft:dragon_head", Rarity::Epic},
    {"minecraft:dune_armor_trim_smithing_template", Rarity::Uncommon},
    {"minecraft:echo_shard", Rarity::Uncommon},
    {"minecraft:elytra", Rarity::Epic},
    {"minecraft:enchanted_golden_apple", Rarity::Rare},
    {"minecraft:experience_bottle", Rarity::Uncommon},
    {"minecraft:eye_armor_trim_smithing_template", Rarity::Rare},
    {"minecraft:flow_armor_trim_smithing_template", Rarity::Uncommon},
    {"minecraft:flow_banner_pattern", Rarity::Rare},
    {"minecraft:goat_horn", Rarity::Uncommon},
    {"minecraft:guster_banner_pattern", Rarity::Rare},
    {"minecraft:heart_of_the_sea", Rarity::Uncommon},
    {"minecraft:heavy_core", Rarity::Epic},
    {"minecraft:host_armor_trim_smithing_template", Rarity::Uncommon},
    {"minecraft:mace", Rarity::Epic},
    {"minecraft:mojang_banner_pattern", Rarity::Rare},
    {"minecraft:nautilus_shell", Rarity::Uncommon},
    {"minecraft:nether_star", Rarity::Rare},
    {"minecraft:netherite_upgrade_smithing_template", Rarity::Uncommon},
    {"minecraft:ominous_bottle", Rarity::Uncommon},
    {"minecraft:piglin_banner_pattern", Rarity::Uncommon},
    {"minecraft:piglin_head", Rarity::Uncommon},
    {"minecraft:player_head", Rarity::Uncommon},
    {"minecraft:raiser_armor_trim_smithing_template", Rarity::Uncommon},
    {"minecraft:record_11", Rarity::Uncommon},
    {"minecraft:record_13", Rarity::Uncommon},
    {"minecraft:record_5", Rarity::Uncommon},
    {"minecraft:record_blocks", Rarity::Uncommon},
    {"minecraft:record_cat", Rarity::Uncommon},
    {"minecraft:record_chirp", Rarity::Uncommon},
    {"minecraft:record_creator", Rarity::Rare},
    {"minecraft:record_creator_music_box", Rarity::Uncommon},
    {"minecraft:record_far", Rarity::Uncommon},
    {"minecraft:record_lava_chicken", Rarity::Uncommon},
    {"minecraft:record_mall", Rarity::Uncommon},
    {"minecraft:record_mellohi", Rarity::Uncommon},
    {"minecraft:record_otherside", Rarity::Rare},
    {"minecraft:record_pigstep", Rarity::Rare},
    {"minecraft:record_precipice", Rarity::Uncommon},
    {"minecraft:record_relic", Rarity::Uncommon},
    {"minecraft:record_stal", Rarity::Uncommon},
    {"minecraft:record_strad", Rarity::Uncommon},
    {"minecraft:record_tears", Rarity::Uncommon},
    {"minecraft:record_wait", Rarity::Uncommon},
    {"minecraft:record_ward", Rarity::Uncommon},
    {"minecraft:recovery_compass", Rarity::Uncommon},
    {"minecraft:rib_armor_trim_smithing_template", Rarity::Uncommon},
    {"minecraft:sentry_armor_trim_smithing_template", Rarity::Uncommon},
    {"minecraft:shaper_armor_trim_smithing_template", Rarity::Uncommon},
    {"minecraft:silence_armor_trim_smithing_template", Rarity::Epic},
    {"minecraft:skeleton_skull", Rarity::Uncommon},
    {"minecraft:skull_banner_pattern", Rarity::Rare},
    {"minecraft:sniffer_egg", Rarity::Uncommon},
    {"minecraft:snout_armor_trim_smithing_template", Rarity::Uncommon},
    {"minecraft:spire_armor_trim_smithing_template", Rarity::Rare},
    {"minecraft:tide_armor_trim_smithing_template", Rarity::Uncommon},
    {"minecraft:totem", Rarity::Uncommon},
    {"minecraft:totem_of_undying", Rarity::Uncommon},
    {"minecraft:trident", Rarity::Rare},
    {"minecraft:vex_armor_trim_smithing_template", Rarity::Rare},
    {"minecraft:ward_armor_trim_smithing_template", Rarity::Rare},
    {"minecraft:wayfinder_armor_trim_smithing_template", Rarity::Uncommon},
    {"minecraft:wild_armor_trim_smithing_template", Rarity::Uncommon},
    {"minecraft:wither_skeleton_skull", Rarity::Rare},
    {"minecraft:zombie_head", Rarity::Uncommon},
}};

inline constexpr std::uint32_t kRarityNeutralColor = 0xffd8d8d8u;
inline constexpr std::uint32_t kRarityUncommonColor = 0xffffff55u;
inline constexpr std::uint32_t kRarityRareColor = 0xff55ffffu;
inline constexpr std::uint32_t kRarityEpicColor = 0xffff55ffu;

inline bool tableSorted() noexcept {
    for (std::size_t i = 1; i < RarityTable.size(); ++i)
        if (!(RarityTable[i - 1].identifier < RarityTable[i].identifier)) return false;
    return true;
}

inline bool endsWith(std::string_view text, std::string_view suffix) noexcept {
    return text.size() >= suffix.size()
        && text.substr(text.size() - suffix.size()) == suffix;
}

inline Rarity rarityFor(std::string_view identifier) noexcept {
    if (identifier.empty()) return Rarity::Common;
    std::size_t low = 0;
    std::size_t high = RarityTable.size();
    while (low < high) {
        const std::size_t middle = low + (high - low) / 2;
        const auto& entry = RarityTable[middle];
        if (entry.identifier == identifier) return entry.rarity;
        if (entry.identifier < identifier) low = middle + 1;
        else high = middle;
    }
    /* Family rules for items whose tier is shared by a whole set. */
    if (endsWith(identifier, "_armor_trim_smithing_template")) {
        if (identifier.find("silence") != std::string_view::npos) return Rarity::Epic;
        if (identifier.find("ward") != std::string_view::npos
            || identifier.find("eye") != std::string_view::npos
            || identifier.find("vex") != std::string_view::npos
            || identifier.find("spire") != std::string_view::npos)
            return Rarity::Rare;
        return Rarity::Uncommon;
    }
    if (endsWith(identifier, "_pottery_sherd")) return Rarity::Uncommon;
    if (identifier.starts_with("minecraft:record_")) {
        if (identifier == "minecraft:record_pigstep"
            || identifier == "minecraft:record_otherside"
            || identifier == "minecraft:record_creator")
            return Rarity::Rare;
        return Rarity::Uncommon;
    }
    return Rarity::Common;
}

inline bool hasRarity(std::string_view identifier) noexcept {
    return rarityFor(identifier) != Rarity::Common;
}

inline std::uint32_t rarityColor(Rarity rarity) noexcept {
    switch (rarity) {
    case Rarity::Epic: return kRarityEpicColor;
    case Rarity::Rare: return kRarityRareColor;
    case Rarity::Uncommon: return kRarityUncommonColor;
    case Rarity::Common:
    default: return kRarityNeutralColor;
    }
}

inline std::string_view rarityName(Rarity rarity) noexcept {
    switch (rarity) {
    case Rarity::Epic: return "EPIC";
    case Rarity::Rare: return "RARE";
    case Rarity::Uncommon: return "UNCOMMON";
    case Rarity::Common:
    default: return "NONE";
    }
}

inline std::uint32_t beamColorFor(std::string_view identifier) noexcept {
    return rarityColor(rarityFor(identifier));
}

}
}
