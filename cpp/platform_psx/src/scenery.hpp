#pragma once
// A region's surroundings: textured floors and walls lit at their corners, and the props. What the PC
// version builds from basic shapes (buildRegionScene in andesite/view.hpp), as low-poly models.
#include <cstdint>

#include "andesite/world.hpp"
#include "model_format.hpp"
#include "scenery_format.hpp"
#include "screen.hpp"

namespace psx {

/// The tuning's colours are linear light: the square root is close enough to what a screen wants.
Rgb toRgb(const andesite::Color& c);

class Scenery {
public:
    void load(const void* models);

    /// Each frame: begin, every portal, draw. `center`: the hero, whom the camera looks at. `time` in ticks.
    void begin(const andesite::Region& region, andesite::Point center, uint32_t time);
    void addPortal(andesite::Point at, const andesite::Color& color, bool sealed);
    /// A light that comes and goes, such as a spell's. `strength`: 4096 = the colour as it is.
    void addLight(andesite::Point at, Rgb color, int strength, int radius) {
        addLamp(at, {color.r * strength >> 8, color.g * strength >> 8, color.b * strength >> 8}, radius);
    }
    /// Takes the GTE's camera and lights over.
    void draw(Screen& screen);

    /// Whether something this far around a point (from the hero) can be on the screen: what the camera
    /// sees of the ground is a trapezoid, wider away from it.
    static bool visible(int x, int y, int size);

    /// Light as a multiple of a surface's colour, 4096 = 1.
    struct Shine {
        int r, g, b;
    };
    /// What falls on something there; after `draw`, relative to the hero.
    Shine shineAt(int x, int y) const;

private:
    struct Lamp {
        int x, y;       // from the hero
        Shine shine;
        int reach;      // squared radius / 256
        int perReach;   // 4096 * 4096 / reach
    };
    struct Gate {
        andesite::Point at;
        Rgb color;
        bool sealed;
    };
    /// Where the floor's tiles meet, every Piece uu.
    struct Corner {
        gte::ScreenPoint at;
        uint16_t depth;
        bool lit;
        Shine shine;
    };
    static constexpr int MaxLamps = 16, MaxGates = 8;
    static constexpr int Piece = 500, Sight = 1500, Across = 2 * Sight / Piece + 2;

    void addLamp(andesite::Point at, Shine shine, int radius);
    static uint32_t tint(Rgb color, const Shine& shine);
    const Corner& corner(int x, int y); // absolute, in pieces

    void projectCorners();
    void grid(Screen& screen);
    void hub(Screen& screen);
    void floor(Screen& screen, int x, int y);
    int wallHeight(int x, int y) const;
    /// A wall on the ground from a to b (in pieces), a to the left of b as seen from the floor.
    void wall(Screen& screen, int ax, int ay, int bx, int by, int outX, int outY);
    /// What is left of a wall that would hide the hero.
    void kerb(Screen& screen, int ax, int ay, int bx, int by, int outX, int outY);
    void ringWall(Screen& screen);

    void props(Screen& screen);
    void portal(Screen& screen, const Gate& gate);
    /// 4096 = 1 for the direction it faces and its size; `stretch` = its height on top of that.
    void model(Screen& screen, scenery::Model which, andesite::Point at, int dirX, int dirY, int size = 4096, int stretch = 4096, Rgb glow = {128, 128, 128});

    model::File file_{nullptr};
    const andesite::Region* region_ = nullptr;
    andesite::Point center_;
    uint32_t time_ = 0;
    Rgb fogColor_{}, floorColor_{}, wallColor_{}, stoneColor_{}, accent_{};
    Shine ambient_{};
    Lamp lamps_[MaxLamps];
    int lampCount_ = 0;
    Gate gates_[MaxGates];
    int gateCount_ = 0;
    Corner corners_[Across][Across];
    int left_ = 0, top_ = 0; // the first corner, in pieces
};

} // namespace psx
