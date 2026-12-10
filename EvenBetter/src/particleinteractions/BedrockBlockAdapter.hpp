#pragma once
// Narrow identifier-only bridge. These are explicit vanilla names, not a
// substitute for Bedrock registry tags, block states, or biome tint sampling.
#include "RuleEngine.hpp"
#include "BillboardGeometry.hpp"
#include <array>
#include <string_view>
namespace particle_interactions {
inline StateRef approximateBedrockState(std::string_view fullName) {
 StateRef s{fullName,{}, {}};
 if(!fullName.starts_with("minecraft:"))return s;
 auto id=identifier(fullName);
 // Bedrock names that differ from the Java names used by upstream lists.
 // The returned StateRef keeps a literal Java ID so the compiled upstream
 // matcher can find the intended texture/rule instead of falling back.
 if(id=="redstone") s.id="minecraft:redstone_wire";
 else if(id=="web") s.id="minecraft:cobweb";
 else if(id=="trip_wire") s.id="minecraft:tripwire";
 else if(id=="portal") s.id="minecraft:nether_portal";
 else if(id=="snow_layer") s.id="minecraft:snow";
 id=identifier(s.id);
 // Upstream's grass-blade rule is state based: non-snowy grass_block only.
 // Bedrock's block-change path used here does not expose the snowy state,
 // so use the common non-snowy form (this is what makes Grass use the
 // same grass-blade texture family as Hay Bale instead of Dirt dust).
 if(id=="grass_block") s.properties.push_back({"snowy","false"});
 if(id=="redstone_ore"||id=="deepslate_redstone_ore"||id=="studded_redstone_ore"||id=="lit_redstone_ore"||id=="lit_deepslate_redstone_ore") s.tags.emplace_back("redstone_ores");
 if(id.ends_with("_leaves")) s.tags.emplace_back("minecraft:leaves");
 if(id=="glass"||id=="tinted_glass"||id.ends_with("_stained_glass")) s.tags.emplace_back("c:glass_blocks");
 if(id.ends_with("_stained_glass_pane")||id=="glass_pane") s.tags.emplace_back("c:glass_panes");
 if(id=="chain"||id.ends_with("_chain")) {s.tags.emplace_back("chains");s.tags.emplace_back("c:chains");}
 if(id=="snow"||id=="snow_block"||id=="powder_snow") s.tags.emplace_back("snow");
 constexpr std::array leaves={std::string_view("oak_leaves"),std::string_view("birch_leaves"),std::string_view("spruce_leaves"),std::string_view("jungle_leaves"),std::string_view("acacia_leaves"),std::string_view("dark_oak_leaves"),std::string_view("mangrove_leaves"),std::string_view("cherry_leaves"),std::string_view("azalea_leaves"),std::string_view("flowering_azalea_leaves"),std::string_view("pale_oak_leaves")};
 constexpr std::array crops={std::string_view("wheat"),std::string_view("carrots"),std::string_view("potatoes"),std::string_view("beetroot"),std::string_view("nether_wart"),std::string_view("melon_stem"),std::string_view("pumpkin_stem"),std::string_view("sweet_berry_bush"),std::string_view("cocoa"),std::string_view("torchflower_crop"),std::string_view("pitcher_crop")};
 constexpr std::array flowers={std::string_view("dandelion"),std::string_view("poppy"),std::string_view("blue_orchid"),std::string_view("allium"),std::string_view("azure_bluet"),std::string_view("red_tulip"),std::string_view("orange_tulip"),std::string_view("white_tulip"),std::string_view("pink_tulip"),std::string_view("oxeye_daisy"),std::string_view("cornflower"),std::string_view("lily_of_the_valley"),std::string_view("sunflower"),std::string_view("lilac"),std::string_view("rose_bush"),std::string_view("peony"),std::string_view("torchflower"),std::string_view("wither_rose"),std::string_view("open_eyeblossom"),std::string_view("closed_eyeblossom"),std::string_view("spore_blossom"),std::string_view("pink_petals"),std::string_view("wildflowers"),std::string_view("leaf_litter")};
 for(auto name:flowers)if(id==name){s.tags.emplace_back("minecraft:flowers");break;}
 for(auto name:leaves)if(id==name){s.tags.emplace_back("minecraft:leaves");break;}
 for(auto name:crops)if(id==name){s.tags.emplace_back("minecraft:crops");break;}
 return s;
}
// Wood species palette shared by the allowlist and the color lookup, so a
// block can never be admitted with a white (1,1,1) fallback color. Species
// matching ignores a leading "stripped_" and covers the wooden block
// suffixes (_planks/_log/_wood/_stem/_hyphae) for every species, which is
// what admits cherry/bamboo/pale-oak/crimson/warped wood as a family
// instead of one name at a time.
inline bool woodSpeciesColor(std::string_view id,Color& out) noexcept {
 if(id.starts_with("stripped_"))id.remove_prefix(9);
 struct Species {std::string_view name;Color value;};
 constexpr Species species[]={
  {"oak",{.65f,.50f,.31f,1}},{"spruce",{.40f,.30f,.19f,1}},
  {"birch",{.78f,.72f,.54f,1}},{"jungle",{.63f,.50f,.35f,1}},
  {"acacia",{.66f,.42f,.26f,1}},{"dark_oak",{.36f,.26f,.16f,1}},
  {"mangrove",{.55f,.38f,.26f,1}},{"cherry",{.84f,.62f,.55f,1}},
  {"bamboo",{.76f,.68f,.38f,1}},{"pale_oak",{.70f,.64f,.55f,1}},
  {"crimson",{.55f,.28f,.32f,1}},{"warped",{.24f,.52f,.48f,1}}
 };
 constexpr std::array suffixes={std::string_view("_planks"),std::string_view("_log"),std::string_view("_wood"),std::string_view("_stem"),std::string_view("_hyphae")};
 for(auto suffix:suffixes){
  if(!id.ends_with(suffix))continue;
  const auto stem=id.substr(0,id.size()-suffix.size());
  for(const auto& entry:species)if(stem==entry.name){out=entry.value;return true;}
  return false;
 }
 return false;
}
// Strict allowlist for an approximate fallback, not a texture or tag lookup.
// Unknown identifiers are intentionally skipped rather than shown as white.
// Every admitted identifier must resolve to a non-white color in
// approximateBlockColor below (host-tested invariant).
inline bool hasApproximateTerrainColor(std::string_view name) noexcept {
 if(!name.starts_with("minecraft:"))return false;
 const auto id=identifier(name);
 Color ignored{};if(woodSpeciesColor(id,ignored))return true;
 constexpr std::array names={std::string_view("stone"),std::string_view("cobblestone"),std::string_view("deepslate"),std::string_view("cobbled_deepslate"),std::string_view("dirt"),std::string_view("coarse_dirt"),std::string_view("grass_block"),std::string_view("sand"),std::string_view("red_sand"),std::string_view("gravel"),std::string_view("clay"),std::string_view("netherrack"),std::string_view("end_stone"),std::string_view("nether_wart_block"),std::string_view("pumpkin"),std::string_view("carved_pumpkin"),std::string_view("melon"),std::string_view("hay_block"),std::string_view("diamond_block"),std::string_view("gold_block"),std::string_view("iron_block"),std::string_view("emerald_block"),std::string_view("lapis_block"),std::string_view("redstone_block"),std::string_view("coal_block"),std::string_view("quartz_block"),std::string_view("obsidian"),std::string_view("bricks"),std::string_view("bookshelf"),std::string_view("moss_block"),std::string_view("mycelium"),std::string_view("podzol"),std::string_view("soul_sand"),std::string_view("soul_soil"),std::string_view("bone_block"),std::string_view("tnt"),std::string_view("crafting_table"),std::string_view("dirt_path"),std::string_view("farmland"),std::string_view("mud"),std::string_view("packed_mud"),std::string_view("terracotta")};
 for(auto n:names)if(id==n)return true;
 if(id.ends_with("_terracotta"))return true;
 if(id.ends_with("_concrete"))return true;
 return false;
}
// Temporary hardcoded colors, NOT sampled textures or biome-aware colors.
inline Color approximateBlockColor(std::string_view name) noexcept {
 if(!name.starts_with("minecraft:"))return {1,1,1,1};
 auto id=identifier(name);
 struct NamedColor {std::string_view id;Color value;};
 constexpr NamedColor concrete[]={
  {"white_concrete_powder",{.88f,.89f,.89f,1}},{"light_gray_concrete_powder",{.60f,.60f,.56f,1}},
  {"gray_concrete_powder",{.30f,.32f,.33f,1}},{"black_concrete_powder",{.10f,.11f,.12f,1}},
  {"brown_concrete_powder",{.38f,.25f,.16f,1}},{"red_concrete_powder",{.66f,.18f,.16f,1}},
  {"orange_concrete_powder",{.88f,.43f,.12f,1}},{"yellow_concrete_powder",{.90f,.77f,.15f,1}},
  {"lime_concrete_powder",{.49f,.74f,.12f,1}},{"green_concrete_powder",{.38f,.48f,.19f,1}},
  {"cyan_concrete_powder",{.15f,.47f,.50f,1}},{"light_blue_concrete_powder",{.29f,.67f,.80f,1}},
  {"blue_concrete_powder",{.26f,.29f,.63f,1}},{"purple_concrete_powder",{.51f,.29f,.65f,1}},
  {"magenta_concrete_powder",{.74f,.35f,.71f,1}},{"pink_concrete_powder",{.89f,.60f,.67f,1}}
 };
 for(const auto& entry:concrete)if(id==entry.id)return entry.value;
 if(id=="stone"||id=="cobblestone")return {.49f,.49f,.49f,1};
 if(id=="deepslate"||id=="cobbled_deepslate")return {.28f,.28f,.30f,1};
 if(id=="dirt"||id=="coarse_dirt")return {.47f,.34f,.22f,1};
 // Java tints grass-block dust from the grass_block_top texture palette:
 // green, NOT dirt brown (dirt uses the dirt texture palette).
 if(id=="grass_block")return {.48f,.70f,.32f,1};
 if(id=="clay")return {.62f,.66f,.70f,1};
 if(id=="netherrack")return {.43f,.20f,.20f,1};
 if(id=="end_stone")return {.83f,.83f,.60f,1};
 if(id=="oak_planks"||id=="oak_log")return {.65f,.50f,.31f,1};
 if(id=="spruce_planks"||id=="spruce_log")return {.40f,.30f,.19f,1};
 if(id=="birch_planks"||id=="birch_log")return {.78f,.72f,.54f,1};
 if(id=="sand"||id=="suspicious_sand")return {.85f,.78f,.57f,1};
 if(id=="red_sand")return {.72f,.34f,.15f,1};
 if(id=="gravel"||id=="suspicious_gravel")return {.52f,.50f,.48f,1};
 if(id=="soul_sand"||id=="soul_soil")return {.34f,.26f,.21f,1};
 if(id=="red_poplar_leaves")return {.75f,.18f,.12f,1};
 if(id=="orange_poplar_leaves")return {.92f,.47f,.12f,1};
 if(id=="yellow_poplar_leaves")return {.92f,.76f,.18f,1};
 if(id=="cherry_leaves"||id=="cherry_sapling"||id=="pink_petals")return {.96f,.66f,.73f,1};
 if(id=="pale_oak_leaves"||id=="pale_oak_sapling")return {.73f,.76f,.68f,1};
 if(id=="poppy"||id=="red_tulip"||id=="rose_bush")return {.88f,.20f,.16f,1};
 if(id=="dandelion"||id=="sunflower")return {.94f,.79f,.18f,1};
 if(id=="blue_orchid"||id=="cornflower")return {.30f,.59f,.86f,1};
 if(id=="allium"||id=="lilac")return {.73f,.49f,.76f,1};
 if(id=="pink_tulip"||id=="peony")return {.94f,.62f,.70f,1};
 if(id=="orange_tulip"||id=="torchflower"||id=="torchflower_crop")return {.95f,.47f,.15f,1};
 if(id=="red_shrub"||id=="weeping_vines"||id=="weeping_vines_plant")return {.68f,.23f,.18f,1};
 if(id=="twisting_vines"||id=="twisting_vines_plant")return {.19f,.66f,.59f,1};
 if(id=="spruce_leaves"||id=="spruce_sapling")return {.30f,.44f,.30f,1};
 if(id=="dead_bush"||id=="hay_block"||id=="wheat")return {.68f,.55f,.26f,1};
 {Color wood{};if(woodSpeciesColor(id,wood))return wood;}
 if(id=="nether_wart_block")return {.45f,.16f,.14f,1};
 if(id=="pumpkin"||id=="carved_pumpkin")return {.80f,.52f,.10f,1};
 if(id=="melon")return {.55f,.72f,.25f,1};
 if(id=="diamond_block")return {.38f,.85f,.80f,1};
 if(id=="gold_block")return {.98f,.84f,.25f,1};
 if(id=="iron_block")return {.85f,.85f,.85f,1};
 if(id=="emerald_block")return {.25f,.78f,.40f,1};
 if(id=="lapis_block")return {.25f,.38f,.75f,1};
 if(id=="redstone_block")return {.85f,.15f,.10f,1};
 if(id=="coal_block")return {.12f,.12f,.12f,1};
 if(id=="quartz_block")return {.93f,.90f,.85f,1};
 if(id=="obsidian")return {.10f,.08f,.16f,1};
 if(id=="bricks")return {.60f,.32f,.26f,1};
 if(id=="bookshelf")return {.62f,.48f,.30f,1};
 if(id=="moss_block")return {.36f,.48f,.22f,1};
 if(id=="mycelium")return {.50f,.44f,.48f,1};
 if(id=="podzol")return {.55f,.42f,.24f,1};
 if(id=="bone_block")return {.86f,.83f,.72f,1};
 if(id=="tnt")return {.72f,.38f,.18f,1};
 if(id=="crafting_table")return {.60f,.46f,.28f,1};
 if(id=="dirt_path")return {.62f,.50f,.30f,1};
 if(id=="farmland")return {.34f,.24f,.14f,1};
 if(id=="mud"||id=="packed_mud")return {.34f,.30f,.30f,1};
 if(id=="terracotta")return {.60f,.40f,.30f,1};
 if(id.ends_with("_terracotta"))return {.62f,.42f,.32f,1};
 if(id.ends_with("_concrete"))return {.70f,.70f,.70f,1};
 if(id.find("leaves")!=id.npos||id=="vine"||id=="short_grass"||id=="tall_grass"||id=="fern"||id=="large_fern"||id=="carrots"||id=="potatoes"||id=="beetroot"||id=="sweet_berry_bush"||id=="cave_vines"||id=="cave_vines_plant"||id=="bush"||id=="firefly_bush"||id=="glow_lichen")return {.43f,.67f,.32f,1};
 return {1,1,1,1};
}
inline bool needsBlockTint(std::string_view appearance) noexcept {
 return appearance=="leaf/cherry_leaves"||appearance=="leaf/pale_oak_leaves"||appearance=="leaf/red_poplar_leaves"||appearance=="leaf/orange_poplar_leaves"||appearance=="leaf/yellow_poplar_leaves"||appearance=="dust/block"||appearance=="dust/block_speck"||appearance=="leaf/generic_leaves"||appearance=="leaf/pine_leaves"||appearance=="grass_blade"||appearance=="kelp"||appearance=="large_stick"||appearance=="chain_snap"||appearance=="petal/tinted";
}
}
