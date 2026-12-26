#pragma once
// The screen before a game: which character to play.
#include <cstdint>
#include <vector>

#include "pad.hpp"
#include "screen.hpp"

namespace psx {

struct Choice {
    int slot = -1;             // of the memory card; -1: play without saving
    std::vector<uint8_t> save; // empty: a new character
};

/// Returns once a game is to begin.
Choice chooseCharacter(Screen& screen, Pad& pad, const char* hero);

/// The sun behind it, also behind the ending. `time` in frames.
void drawSun(Screen& screen, uint32_t time);

} // namespace psx
