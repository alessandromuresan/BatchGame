#pragma once
// What tools/psx_sounds.py puts in models/sounds.bin. Also read by a test on the PC, so nothing here
// needs the PlayStation.
//
//   Header, Event[events], Clip[clips], zeroes up to a whole sector, then the samples: what goes to
//   FirstAddress of the sound memory, as it is.
#include <cstdint>

namespace psx::sound {

constexpr uint32_t FirstAddress = 0x1010, MemoryBytes = 512 * 1024, Sector = 2048;

struct Header {
    char magic[4]; // "ASND"
    uint16_t events, clips;
    uint32_t bytes; // of samples
};
struct Event {
    char name[24]; // "Hero.Attack"
    uint16_t first, count; // its variants
};
struct Clip {
    uint16_t address; // / 8
    uint16_t blocks;  // of 28 samples in 16 bytes
    uint16_t pitch;   // that plays it at its own speed, 4096 = 44100 Hz
    uint16_t unused;
};
static_assert(sizeof(Header) == 12 && sizeof(Event) == 28 && sizeof(Clip) == 8);

constexpr uint32_t samplesOffset(const Header& h) {
    return (static_cast<uint32_t>(sizeof(Header) + h.events * sizeof(Event) + h.clips * sizeof(Clip)) + Sector - 1) / Sector * Sector;
}

} // namespace psx::sound
