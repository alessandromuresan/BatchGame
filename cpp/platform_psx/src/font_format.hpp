#pragma once
// What tools/psx_font.py puts in models/font.bin. Also read by a test on the PC, so nothing here needs
// the PlayStation.
#include <cstddef>
#include <cstdint>

namespace psx::font {

constexpr int First = 32, Count = 100;
constexpr int CellWidth = 8, CellHeight = 12, Columns = 16;
constexpr int Width = CellWidth * Columns, Height = CellHeight * ((Count + Columns - 1) / Columns);
constexpr int GlyphHeight = 10; // with the shadow; the rest of a cell is empty

/// The pad's symbols, as characters of a string.
constexpr char Cross = static_cast<char>(128), Square = static_cast<char>(129), Circle = static_cast<char>(130), Triangle = static_cast<char>(131);

struct File {
    uint8_t advance[Count]; // pixels to the next character
    uint8_t pixels[Width * Height / 2]; // 4 bits each
    uint16_t colors[16];
};
static_assert(sizeof(File) % 4 == 0 && offsetof(File, pixels) % 4 == 0 && offsetof(File, colors) % 4 == 0);

/// Which glyph a character has.
constexpr int index(char c) {
    const int i = static_cast<unsigned char>(c) - First;
    return i >= 0 && i < Count ? i : '?' - First;
}

} // namespace psx::font
