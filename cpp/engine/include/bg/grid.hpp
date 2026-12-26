#pragma once
// Pathfinding on an occupancy grid: integer-only and deterministic, so the server and a
// predicting client compute exactly the same path from the same world.
//
// Agents are points on this grid: the game builds it with obstacles already grown by the
// agent's radius (clearance), so any walkable cell is a valid place to stand.
#include <cstdint>
#include <optional>
#include <vector>

namespace bg {

struct GridPoint {
    int x = 0;
    int y = 0;
    friend constexpr bool operator==(GridPoint, GridPoint) = default;
};

class OccupancyGrid {
public:
    OccupancyGrid() = default;
    OccupancyGrid(int width, int height, bool walkable = true)
        : width_(width), height_(height), walkable_(static_cast<size_t>(width) * static_cast<size_t>(height), walkable ? 1 : 0) {}

    int width() const { return width_; }
    int height() const { return height_; }
    bool inBounds(GridPoint p) const { return p.x >= 0 && p.y >= 0 && p.x < width_ && p.y < height_; }
    bool walkable(GridPoint p) const { return inBounds(p) && walkable_[index(p)] != 0; }
    void set(GridPoint p, bool walkable) {
        if (inBounds(p)) walkable_[index(p)] = walkable ? 1 : 0;
    }
    void fillRect(GridPoint min, GridPoint max, bool walkable) { // inclusive
        for (int y = min.y; y <= max.y; y++)
            for (int x = min.x; x <= max.x; x++) set({x, y}, walkable);
    }

    size_t index(GridPoint p) const { return static_cast<size_t>(p.y) * static_cast<size_t>(width_) + static_cast<size_t>(p.x); }

private:
    int width_ = 0;
    int height_ = 0;
    std::vector<uint8_t> walkable_;
};

/// Working memory of findPath, one word per cell. Kept between calls it need not be cleared each time,
/// which on a slow machine takes longer than the search. Not for two threads at once.
class PathScratch {
public:
    /// Every cell unvisited.
    void begin(size_t cells);
    // cost: 20 bits, direction it was reached by: 3, closed: 1, the search it belongs to: 8
    bool visited(size_t cell) const { return (words_[cell] >> 24) == search_; }
    int cost(size_t cell) const { return static_cast<int>(words_[cell] & 0xFFFFF); }
    int direction(size_t cell) const { return static_cast<int>(words_[cell] >> 20 & 7); }
    bool closed(size_t cell) const { return visited(cell) && (words_[cell] >> 23 & 1) != 0; }
    void visit(size_t cell, int cost, int direction) { words_[cell] = static_cast<uint32_t>(cost) | static_cast<uint32_t>(direction) << 20 | search_ << 24; }
    void close(size_t cell) { words_[cell] |= 1u << 23; }

private:
    std::vector<uint32_t> words_;
    uint32_t search_ = 0;
};

struct PathRequest {
    GridPoint from;
    GridPoint to;
    /// Give up after expanding this many cells (bounds the cost of an unreachable goal).
    int maxExpanded = 40000;
    /// If the goal cannot be reached, return a path to the reachable cell closest to it
    /// (how click-to-move behaves when you click on a wall), instead of nothing.
    bool allowPartial = true;
    /// Optional: see PathScratch. The path is the same with or without.
    PathScratch* scratch = nullptr;
};

/// A* with 8-way moves (orthogonal cost 10, diagonal 14, no cutting corners), octile
/// heuristic, and a fixed tie-break order. Returns every cell from `from` to the end, or
/// nothing if `from` is blocked or (without allowPartial) the goal is unreachable.
std::optional<std::vector<GridPoint>> findPath(const OccupancyGrid& grid, const PathRequest& request);

/// True if the straight segment between the two cell centres only crosses walkable cells
/// (every cell it touches, including both cells at a corner crossing).
bool lineOfSight(const OccupancyGrid& grid, GridPoint a, GridPoint b);

/// Drops every waypoint that can be skipped in a straight line ("string pulling"). Keeps the
/// first and last cells.
std::vector<GridPoint> smoothPath(const OccupancyGrid& grid, const std::vector<GridPoint>& path);

/// The walkable cell nearest to `p` within `maxRadius` rings (Chebyshev), scanning in a fixed
/// order so ties always resolve the same way.
std::optional<GridPoint> nearestWalkable(const OccupancyGrid& grid, GridPoint p, int maxRadius);

} // namespace bg
