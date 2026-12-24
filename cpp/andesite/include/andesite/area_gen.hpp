#pragma once
// Seeded generators for outdoor areas and dungeons, ported from the original ASAreaGenerator.
// Integer-only: positions are whole world units (1 uu = 1 cm), every roll comes from Random,
// so a seed gives the same layout on every machine and under any simulation scalar.
#include <cstdint>
#include <vector>

#include "andesite/data.hpp"

namespace andesite {

struct Cell {
    int x = 0;
    int y = 0;
    friend constexpr bool operator==(Cell, Cell) = default;
};

/// A point in region-local world units.
struct Point {
    int x = 0;
    int y = 0;
    friend constexpr bool operator==(Point, Point) = default;
};

struct RectI { // [min, max) in world units
    int minX = 0, minY = 0, maxX = 0, maxY = 0;
    bool contains(Point p) const { return p.x >= minX && p.y >= minY && p.x < maxX && p.y < maxY; }
    Point center() const { return {(minX + maxX) / 2, (minY + maxY) / 2}; }
    friend constexpr bool operator==(RectI, RectI) = default;
};

/// 0 = solid, 1 = open.
struct AreaGrid {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> cells;

    void init(int w, int h, uint8_t value) {
        width = w;
        height = h;
        cells.assign(static_cast<size_t>(w) * static_cast<size_t>(h), value);
    }
    bool inBounds(int x, int y) const { return x >= 0 && y >= 0 && x < width && y < height; }
    bool isOpen(int x, int y) const { return inBounds(x, y) && cells[index(x, y)] != 0; }
    bool isOpen(Cell c) const { return isOpen(c.x, c.y); }
    void set(int x, int y, uint8_t v) {
        if (inBounds(x, y)) cells[index(x, y)] = v;
    }
    size_t index(int x, int y) const { return static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x); }
    int countOpen() const;
    /// 4-way walking distance in cells from `start` (-1 = unreachable).
    std::vector<int> distances(Cell start) const;
};

enum class PropKind : uint8_t { Pillar, Urn, Crate, Rubble, Bones, Boulder, DeadTree, Column };

struct Prop {
    Point position;
    PropKind kind = PropKind::Rubble;
    int yawDegrees = 0;
    int scalePercent = 100;
    friend constexpr bool operator==(const Prop&, const Prop&) = default;
};

/// Blocking props (collide and shape paths) and their footprint radius in world units.
bool propBlocks(PropKind kind);
int propRadius(const Prop& prop);

struct SpawnParams {
    Num groupSpacing = num(1500);
    Num fill = pct(50);
};

struct AreaLayout {
    AreaGrid grid;
    int cellSize = 1000;
    Cell start;
    std::vector<Cell> entrances; // outdoor: dungeon entrances
    std::vector<Prop> props;
    std::vector<Point> torches; // dungeon
    std::vector<Point> enemySpawns;
    bool hasBossRoom = false;
    RectI bossRoom;
    Point bossPoint;

    Point cellCenter(Cell c) const { return {c.x * cellSize + cellSize / 2, c.y * cellSize + cellSize / 2}; }
    int size() const { return grid.width * cellSize; }
};

/// Organic cave-like outdoor area: random walk + smoothing. Cell size 1000 uu.
AreaLayout generateOutdoor(uint32_t seed, int cells, int entrances, const SpawnParams& spawns);

/// Rooms joined by 2-cell-wide corridors. Cell size 500 uu.
AreaLayout generateDungeon(uint32_t seed, int rooms, const SpawnParams& spawns);

/// Every open cell is reachable from the start.
bool isFullyConnected(const AreaLayout& layout);

int64_t isqrt(int64_t v);

} // namespace andesite
