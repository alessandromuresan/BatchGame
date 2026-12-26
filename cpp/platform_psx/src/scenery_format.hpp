#pragma once
// What tools/psx_scenery.py puts in models/scenery.bin and models/textures.bin. Also read by a test
// on the PC, so nothing here needs the PlayStation.
#include <cstddef>
#include <cstdint>

namespace psx::scenery {

/// A group's "bone": where its colour comes from.
enum Material : uint8_t { Stone, Wall, Own, Glow, Materials };

/// In the file's order.
enum Model : uint8_t {
    Pillar, Urn, Crate, CrateStack, Rubble0, Rubble1, Rubble2, Bones0, Bones1, Boulder, BoulderPair, DeadTree0, DeadTree1,
    Column0, Column1, Column2, Torch, Flame, Post, Gate, Sun, Models
};
constexpr const char* ModelNames[Models] = {"Pillar", "Urn", "Crate", "CrateStack", "Rubble0", "Rubble1", "Rubble2", "Bones0", "Bones1", "Boulder", "BoulderPair",
                                            "DeadTree0", "DeadTree1", "Column0", "Column1", "Column2", "Torch", "Flame", "Post", "Gate", "Sun"};

/// 128 x 128 each, in one page of 256 x 256: left to right, top to bottom.
enum Texture : uint8_t { Flagstones, Bricks, Earth, Rock };
constexpr size_t TexturePixels = 256 * 128, TextureBytes = TexturePixels + 32; // 4 bits a pixel, then 16 colours

} // namespace psx::scenery
