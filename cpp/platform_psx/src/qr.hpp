#pragma once
// QR codes, for getting text off the screen with a phone. Byte mode, error correction M (a seventh of
// the code may be unreadable), versions 1 to 11. No heap, and nothing here needs the PlayStation: a
// test on the PC reads the codes back.
#include <cstdint>

namespace psx::qr {

constexpr int MaxVersion = 11, MaxSize = 17 + 4 * MaxVersion; // modules along a side

/// How many characters a version holds.
int capacity(int version);

/// The smallest version that holds `length` characters, or 0.
int versionFor(int length);

struct Code {
    int size = 0;
    uint8_t dark[MaxSize][MaxSize];     // 1 = dark
    uint8_t fixed[MaxSize][MaxSize];    // not data; for the making of it
};
/// False if the text is too long.
bool encode(const char* text, int length, Code* code);

} // namespace psx::qr
