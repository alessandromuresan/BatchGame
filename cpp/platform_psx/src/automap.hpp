#pragma once
// The map over the picture: the walls of what the hero has seen, the ways out and the people. As the
// PC's (drawAutomap in andesite/ui.hpp), on which up is where the camera looks.
#include <cstdint>
#include <vector>

#include "game.hpp"
#include "screen.hpp"

namespace psx {

class Automap {
public:
    bool isOpen() const { return open_; }
    void toggle() {
        open_ = !open_;
        stale_ = true;
    }
    /// Once a frame, open or not: marks what the hero sees.
    void reveal(const andesite::Region& region, andesite::Point hero);
    void draw(Screen& screen, const Simulation& sim);

private:
    /// Along the edges of the cells, in cells.
    struct Wall {
        uint8_t x0, y0, x1, y1;
    };
    void findWalls(const andesite::Region& region);

    bool open_ = false, stale_ = true;
    int region_ = -1;
    andesite::Cell at_;
    std::vector<std::vector<uint8_t>> seen_; // by region, a bit for every cell
    std::vector<Wall> walls_;                // around the hero
};

} // namespace psx
