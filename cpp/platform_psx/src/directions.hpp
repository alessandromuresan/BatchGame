#pragma once
#include <cstdint>

#include "andesite/simulation.hpp"

namespace psx {

/// Directions for drawing, from a table: the simulation's sine is exact but slow.
struct Direction {
    int x, y; // 4096 = 1
};
class Directions {
public:
    void build() {
        using O = bg::ScalarOps<bg::Fixed12>;
        for (int i = 0; i < 256; i++) sine_[i] = static_cast<int16_t>(O::sin(O::divInt(O::mulInt(O::pi(), i), 128)).raw);
    }
    Direction of(andesite::Angle16 angle) const {
        const unsigned i = (angle + 128u) >> 8;
        return {sine_[(i + 64) & 255], sine_[i & 255]};
    }

private:
    int16_t sine_[256];
};
inline Directions directions;

} // namespace psx
