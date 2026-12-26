#pragma once
// Spells, projectiles and the boss's warnings, drawn as light. The kinds, sizes and timing follow the
// PC version (drawEffects and drawProjectiles in andesite/view.hpp). Positions are relative to the
// hero, `age` runs from 0 to 4096, and the GTE must hold the world's camera (camera.hpp).
#include <cstdint>

#include "screen.hpp"

namespace psx::effects {

/// Under someone or something, soft at its edge. `strength`: how much it takes away, of 255.
void shadow(Screen& screen, int x, int y, int radius, int strength);
/// A projectile, its tail (as a vector along its flight) and its light on the floor.
void bolt(Screen& screen, int x, int y, int tailX, int tailY, Rgb color, uint32_t time);
/// A wave that runs out over the ground to `radius`.
void burst(Screen& screen, int x, int y, int radius, int age, Rgb color);
/// A flash and sparks where a projectile hit.
void impact(Screen& screen, int x, int y, int radius, int age, Rgb color, uint32_t seed);
/// The lane a charge will come down: pulses faster and fills up until it does. Direction: 4096 = 1.
void lane(Screen& screen, int x, int y, int dirX, int dirY, int length, int width, int age);

} // namespace psx::effects
