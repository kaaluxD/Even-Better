#pragma once

#include <pl/ModMenu.hpp>

#include <vector>

namespace evenbetter::pet {

/* Advances the screen-pet state machine to nowNs and appends the draw
   commands for the current frame. Coordinates are HUD surface pixels
   (the same space as pl::modmenu::getHudSurfaceSize). Calling this only
   while the Pet feature is enabled is the caller's job; when the feature
   is off the pet state is reset so it starts fresh when re-enabled. */
void appendPetCommands(float surfaceWidth, float surfaceHeight, long long nowNs,
                       std::vector<pl::modmenu::DrawCommand>& commands);

/* Forget pet state (position, animation, timers). */
void resetPet() noexcept;

/* Live customization from the Pet Companion module settings: opacity and
   size/speed as percents of the defaults. Values are clamped by callers
   and re-clamped here. */
void setPetSettings(int opacityPercent, int sizePercent, int speedPercent, bool smoothFrames) noexcept;

} // namespace evenbetter::pet
