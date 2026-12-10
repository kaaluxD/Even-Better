# Even-Better

Even-Better is a client-side native mod for Minecraft Bedrock on Android. It
adds 14 visual, HUD, combat, inventory, and quality-of-life modules that can be
enabled individually in LeviLauncher's Mod Menu.

## Compatibility and identity

- **Minecraft Bedrock:** 1.26.70
- **Platform:** Android ARM64 (`arm64-v8a`)
- **Loader:** LeviLauncher / LeviLaunchroid
- **Catalog name:** Even-Better
- **LeviMC catalog ID:** `github.com/kaaluxD/Even-Better`
- **Installed package name:** `EvenBetter`
- **Release:** [v1.4.1](https://github.com/kaaluxD/Even-Better/releases/tag/v1.4.1)

The catalog display name and installed package name are intentionally different.
Keep the manifest name `EvenBetter` so the on-device module identity remains
stable.

## Features

### HUD, visuals, and combat

- **Aim Indicator:** Crosshair suite with entity and player aim indicators,
  including a Players Only filter; projectile and melee hitmarkers; an elytra
  wing indicator; a firework-duration progress bar; and target-shield and
  shield-break indicators. Also supports an optional center crosshair, dynamic
  inversion or custom color, scale, and X/Y offsets.
- **Combat Hitbox:** Displays hitboxes, eye lines, and look direction for players
  and mobs, with adjustable colors, line width, and offset.
- **Chat Notify:** Shows a badge and plays a sound for configured trigger words
  or mentions, while highlighting matching text.
- **Damage Vignette:** Adds a red vignette at low health and pulses it when
  damage is taken.
- **Smooth Animations:** Smooth Inventory animates items moving between
  container slots; Smooth HUD glides the hotbar selector with adjustable speed.
- **Loot Beams:** Marks dropped items with rarity-colored beams.
- **Visible Barriers:** Displays barrier, light, and structure-void blocks
  without requiring the item to be held.
- **Pet Companion:** Adds an animated pixel cat that wanders across the screen.
  Sprites can be overridden with `CustomizePet` PNGs.
- **Pet Owner:** Displays the owner's name above tamed pets and persists known
  player names between sessions.

### Inventory and utilities

- **Smart Hotbar Counts:** Includes matching items in the inventory when
  counting hotbar items.
- **Utilities Swap:** Swaps between chestplate and elytra, or sword and axe,
  using on-screen buttons or keybinds.
- **No Delay:** Provides separate controls for block-breaking delay in Survival
  and Creative, and XP-bottle throw delay for air, entity, and block targets.
- **Quick Swap:** Arm the button, open a container, and tap items to transfer
  them quickly between the container and inventory.

### Particles

- **Particle Interactions:** Adds effects for placing and breaking blocks,
  tilling, stripping and flattening, and using anvils, grindstones, and
  stonecutters. It also includes ambient embers, sparks, and lava bubbles. This
  module is a port of Enchanted-Games' Particle Interactions, identified as
  **CC BY-NC 4.0**. Native renderer components also include code adapted from
  Particular's `ParticleRenderer.cpp`, identified as **LGPL-3.0**.

## Installation

1. Install LeviLauncher and launch Minecraft through it.
2. Download [`EvenBetter.mcmod`](https://github.com/kaaluxD/Even-Better/releases/download/v1.4.1/EvenBetter.mcmod).
3. Import the package through LeviLauncher's mod manager and enable `EvenBetter`.

## Source and development

The CMake project, manifest, icon, and source are in [`EvenBetter/`](EvenBetter/);
host tests are in `EvenBetter/tests/`. The project targets Android ARM64 and
requires a compatible Android NDK, Levi preloader SDK and library, `fmt` headers,
and `nlohmann/json` headers. The checked-in build helper uses this project's
local SDK environment; configure the CMake paths for a different development
machine.
