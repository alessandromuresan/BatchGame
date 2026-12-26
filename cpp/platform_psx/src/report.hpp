#pragma once
// Finding out what went wrong on a console without a debugger: a log in memory, and a screen that shows
// it as QR codes for a phone. The screen comes up by itself when the game stops: at a failed check, at a
// CPU exception, or when no frame has been finished for a while.
// `tools/psx_where.py` turns the addresses in a report into lines of source.
#include <cstdint>

#include "pad.hpp"

namespace psx::report {

/// What the game was doing. Plain numbers, kept up to date, so that a crash need not ask for them.
struct State {
    int region = -1, x = 0, y = 0, tick = 0, enemies = 0, framesPerSecond = 0;
    unsigned worstTick = 0, worstDraw = 0, worstGpu = 0; // microseconds, over the last second
    uint32_t seed = 0;
};
extern State state;

/// Watches from here on. Once the screen, the font and the pad are there.
void start(const Pad& pad, const void* font);

/// Adds a line to the log; the oldest goes. Also to the debug console.
[[gnu::format(printf, 1, 2)]] void note(const char* format, ...);

/// A frame is done, or something slow went on. After `FreezeSeconds` without, the game counts as frozen.
void alive();
constexpr int FreezeSeconds = 20;

/// The report so far, until the player closes it.
void show();

/// The report with this message, for good.
[[noreturn]] void stop(const char* message, uint32_t calledFrom, uint32_t stack);

} // namespace psx::report
