#include "ItemRarity.hpp"

#include <array>
#include <cstdint>
#include <iostream>
#include <string_view>

namespace {

using evenbetter::items::Rarity;

int failures = 0;

void expect(bool condition, const char* what) {
    if (!condition) {
        std::cerr << "FAIL " << what << "\n";
        ++failures;
    }
}

void expectRarity(std::string_view identifier, Rarity rarity) {
    if (evenbetter::items::rarityFor(identifier) != rarity) {
        std::cerr << "FAIL rarity " << identifier << "\n";
        ++failures;
    }
}

}

int main() {
    expect(evenbetter::items::tableSorted(), "rarity table sorted and unique");
    expect(evenbetter::items::RarityEntryCount == evenbetter::items::RarityTable.size(),
           "rarity entry count");

    for (const auto& entry : evenbetter::items::RarityTable) {
        expect(entry.identifier.substr(0, 10) == "minecraft:", "rarity namespace");
        expect(entry.rarity != Rarity::Common, "rarity table holds no common entries");
    }

    expectRarity("minecraft:elytra", Rarity::Epic);
    expectRarity("minecraft:mace", Rarity::Epic);
    expectRarity("minecraft:heavy_core", Rarity::Epic);
    expectRarity("minecraft:dragon_egg", Rarity::Epic);
    expectRarity("minecraft:dragon_head", Rarity::Epic);
    expectRarity("minecraft:silence_armor_trim_smithing_template", Rarity::Epic);
    expectRarity("minecraft:enchanted_golden_apple", Rarity::Rare);
    expectRarity("minecraft:trident", Rarity::Rare);
    expectRarity("minecraft:nether_star", Rarity::Rare);
    expectRarity("minecraft:beacon", Rarity::Rare);
    expectRarity("minecraft:record_pigstep", Rarity::Rare);
    expectRarity("minecraft:ward_armor_trim_smithing_template", Rarity::Rare);
    expectRarity("minecraft:wither_skeleton_skull", Rarity::Rare);
    expectRarity("minecraft:totem", Rarity::Uncommon);
    expectRarity("minecraft:totem_of_undying", Rarity::Uncommon);
    expectRarity("minecraft:ominous_bottle", Rarity::Uncommon);
    expectRarity("minecraft:heart_of_the_sea", Rarity::Uncommon);
    expectRarity("minecraft:experience_bottle", Rarity::Uncommon);
    expectRarity("minecraft:record_cat", Rarity::Uncommon);
    expectRarity("minecraft:angler_pottery_sherd", Rarity::Uncommon);
    expectRarity("minecraft:sentry_armor_trim_smithing_template", Rarity::Uncommon);
    expectRarity("minecraft:golden_apple", Rarity::Common);
    expectRarity("minecraft:enchanted_book", Rarity::Common);
    expectRarity("minecraft:ancient_debris", Rarity::Common);
    expectRarity("minecraft:netherite_ingot", Rarity::Common);

    const std::array<std::string_view, 14> simple{
        "minecraft:dirt", "minecraft:stone", "minecraft:cobblestone", "minecraft:oak_log",
        "minecraft:iron_ingot", "minecraft:gold_ingot", "minecraft:diamond",
        "minecraft:emerald", "minecraft:apple", "minecraft:bread", "minecraft:cooked_beef",
        "minecraft:carrot", "minecraft:potato", "minecraft:rotten_flesh"};
    for (const auto identifier : simple) {
        expectRarity(identifier, Rarity::Common);
        expect(!evenbetter::items::hasRarity(identifier), "simple item carries no rarity");
        expect(evenbetter::items::beamColorFor(identifier)
                   == evenbetter::items::kRarityNeutralColor,
               "simple item uses the neutral beam color");
    }

    expectRarity("minecraft:totem_of_undying", Rarity::Uncommon);
    expect(evenbetter::items::beamColorFor("minecraft:enchanted_golden_apple")
               == evenbetter::items::kRarityRareColor,
           "enchanted golden apple beam is rare");
    expect(evenbetter::items::beamColorFor("minecraft:mace")
               == evenbetter::items::kRarityEpicColor,
           "mace beam is epic");
    expect(evenbetter::items::beamColorFor("minecraft:ominous_bottle")
               == evenbetter::items::kRarityUncommonColor,
           "ominous bottle beam is uncommon");
    expect(evenbetter::items::beamColorFor("minecraft:elytra")
               == evenbetter::items::kRarityEpicColor,
           "elytra beam is epic");
    expect(evenbetter::items::rarityFor("") == Rarity::Common, "empty identifier");
    expect(evenbetter::items::rarityFor("minecraft:not_a_real_item") == Rarity::Common,
           "unknown identifier");
    expect(evenbetter::items::rarityFor("othermod:elytra") == Rarity::Common,
           "foreign namespace");
    expect(evenbetter::items::beamColorFor("minecraft:beacon")
               == evenbetter::items::kRarityRareColor,
           "rare beam color");
    expect(evenbetter::items::rarityName(Rarity::Epic) == "EPIC", "epic name");
    expect(evenbetter::items::rarityName(Rarity::Rare) == "RARE", "rare name");
    expect(evenbetter::items::rarityName(Rarity::Uncommon) == "UNCOMMON", "uncommon name");
    expect(evenbetter::items::beamColorFor("minecraft:totem_of_undying")
               == evenbetter::items::kRarityUncommonColor,
           "totem beam is yellow uncommon");
    expect(evenbetter::items::rarityName(Rarity::Common) == "NONE", "common name");

    if (failures) {
        std::cerr << "ITEM RARITY TEST FAIL " << failures << "\n";
        return 1;
    }
    std::cout << "ITEM RARITY TEST PASS\n";
    return 0;
}
