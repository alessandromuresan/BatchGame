#pragma once
// The simulation as the PlayStation runs it.
#include "andesite/simulation.hpp"

namespace psx {

using Scalar = bg::Fixed12;
using Simulation = andesite::GameSimulation<Scalar>;
constexpr int Hero = 0; // the player's id

} // namespace psx
