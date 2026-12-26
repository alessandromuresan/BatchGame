#include "andesite/area_gen.hpp"

#include <algorithm>
#include <climits>
#include <cstdlib>

#include "andesite/random.hpp"

namespace andesite {

int64_t isqrt(int64_t v) {
    if (v <= 0) return 0;
    int64_t r = 0;
    int64_t bit = int64_t{1} << 62;
    while (bit > v) bit >>= 2;
    while (bit != 0) {
        if (v >= r + bit) {
            v -= r + bit;
            r = (r >> 1) + bit;
        } else {
            r >>= 1;
        }
        bit >>= 2;
    }
    return r;
}

int AreaGrid::countOpen() const {
    int count = 0;
    for (uint8_t c : cells) count += c != 0 ? 1 : 0;
    return count;
}

std::vector<int> AreaGrid::distances(Cell start) const {
    std::vector<int> dist(cells.size(), -1);
    if (!isOpen(start)) return dist;
    static constexpr Cell dirs[4] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    std::vector<Cell> queue;
    queue.reserve(cells.size());
    queue.push_back(start);
    dist[index(start.x, start.y)] = 0;
    for (size_t head = 0; head < queue.size(); head++) {
        const Cell p = queue[head];
        const int d = dist[index(p.x, p.y)];
        for (const Cell dir : dirs) {
            const Cell n{p.x + dir.x, p.y + dir.y};
            if (isOpen(n) && dist[index(n.x, n.y)] < 0) {
                dist[index(n.x, n.y)] = d + 1;
                queue.push_back(n);
            }
        }
    }
    return dist;
}

bool propBlocks(PropKind kind) { return kind != PropKind::Rubble && kind != PropKind::Bones; }

int propRadius(const Prop& prop) {
    int base = 0;
    switch (prop.kind) {
    case PropKind::Pillar: base = 60; break;   // 1.3-scale plinth
    case PropKind::Urn: base = 28; break;
    case PropKind::Crate: base = 36; break;    // 60 uu box
    case PropKind::Boulder: base = 68; break;  // 150 x 120 ellipsoid
    case PropKind::DeadTree: base = 16; break; // trunk only; branches are walk-under
    case PropKind::Column: base = 50; break;
    case PropKind::Rubble: base = 45; break;
    case PropKind::Bones: base = 35; break;
    }
    return base * prop.scalePercent / 100;
}

namespace {

int countOpenNeighbors8(const AreaGrid& grid, int x, int y) {
    int count = 0;
    for (int dy = -1; dy <= 1; dy++)
        for (int dx = -1; dx <= 1; dx++)
            if ((dx != 0 || dy != 0) && grid.isOpen(x + dx, y + dy)) count++;
    return count;
}

int64_t distSq(Point a, Point b) {
    const int64_t dx = a.x - b.x, dy = a.y - b.y;
    return dx * dx + dy * dy;
}

/// cellSize * fraction (in percent), e.g. 30 -> 0.3 of a cell.
int cellPart(int cellSize, int percent) { return cellSize * percent / 100; }

/// Enemy groups: one jittered candidate per allowed cell, visited in random order; a spot is
/// kept if it is at least GroupSpacing from every kept spot and from the start, until
/// Fill x (area / spacing^2) are placed.
void placeGroups(AreaLayout& layout, Random& rng, const std::vector<Cell>& cells, const SpawnParams& params) {
    const int64_t cs = layout.cellSize;
    const int64_t spacing = std::max<int64_t>(roundNum(params.groupSpacing), cs / 2);
    const int64_t area = static_cast<int64_t>(cells.size()) * cs * cs;
    // round(fill * area / spacing^2)
    const int64_t maxGroups = roundNum({params.fill.num * area / (spacing * spacing), params.fill.den});
    std::vector<Point> candidates;
    candidates.reserve(cells.size());
    for (const Cell c : cells)
        candidates.push_back({static_cast<int>(c.x * cs + rng.range(cellPart(layout.cellSize, 30), cellPart(layout.cellSize, 70))),
                              static_cast<int>(c.y * cs + rng.range(cellPart(layout.cellSize, 30), cellPart(layout.cellSize, 70)))});
    for (int i = static_cast<int>(candidates.size()) - 1; i > 0; i--) std::swap(candidates[static_cast<size_t>(i)], candidates[static_cast<size_t>(rng.range(0, i))]);

    const Point start = layout.cellCenter(layout.start);
    const int64_t startClear = std::max(spacing, cs * 3);
    for (const Point spot : candidates) {
        if (static_cast<int64_t>(layout.enemySpawns.size()) >= maxGroups) break;
        if (distSq(spot, start) < startClear * startClear) continue;
        bool tooClose = false;
        for (const Point other : layout.enemySpawns) {
            if (distSq(spot, other) < spacing * spacing) {
                tooClose = true;
                break;
            }
        }
        if (!tooClose) layout.enemySpawns.push_back(spot);
    }
}

Prop makeProp(Random& rng, Point position, PropKind kind, int minScalePct, int maxScalePct) {
    Prop p;
    p.position = position;
    p.kind = kind;
    p.yawDegrees = rng.range(0, 359);
    p.scalePercent = rng.range(minScalePct, maxScalePct);
    return p;
}

bool isNearAny(Cell cell, const std::vector<Cell>& others, int radius) {
    for (const Cell o : others)
        if (std::abs(cell.x - o.x) <= radius && std::abs(cell.y - o.y) <= radius) return true;
    return false;
}

struct RoomRect { // cells, [min, max)
    int minX, minY, maxX, maxY;
    int width() const { return maxX - minX; }
    int height() const { return maxY - minY; }
    bool intersects(const RoomRect& o) const { return minX < o.maxX && o.minX < maxX && minY < o.maxY && o.minY < maxY; }
    Cell mid() const { return {(minX + maxX) / 2, (minY + maxY) / 2}; }
};

} // namespace

AreaLayout generateOutdoor(uint32_t seed, int cells, int numEntrances, const SpawnParams& spawns) {
    Random rng(seed);
    AreaLayout layout;
    layout.cellSize = 1000;
    const int n = std::max(cells, 8);
    AreaGrid& grid = layout.grid;
    grid.init(n, n, 0);

    // 1. Random walk from the west edge until about half of the interior is open.
    layout.start = {1, n / 2};
    const int targetOpen = ((n - 2) * (n - 2) + 1) / 2;
    static constexpr Cell dirs[4] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    Cell pos = layout.start;
    int open = 0;
    for (int step = 0; step < 50000 && open < targetOpen; step++) {
        if (!grid.isOpen(pos)) {
            grid.set(pos.x, pos.y, 1);
            open++;
        }
        // Slight eastward bias so the area stretches away from the arrival point.
        const int dir = rng.percent(30) ? 0 : rng.range(0, 3);
        pos = {std::clamp(pos.x + dirs[dir].x, 1, n - 2), std::clamp(pos.y + dirs[dir].y, 1, n - 2)};
    }

    // 2. Smoothing: fill solid pockets surrounded by floor (only opens cells: connectivity holds).
    std::vector<Cell> toOpen;
    for (int y = 1; y < n - 1; y++)
        for (int x = 1; x < n - 1; x++)
            if (!grid.isOpen(x, y) && countOpenNeighbors8(grid, x, y) >= 5) toOpen.push_back({x, y});
    for (const Cell c : toOpen) grid.set(c.x, c.y, 1);

    // 3. Safety: close anything unreachable.
    const std::vector<int> dist = grid.distances(layout.start);
    int maxDist = 0;
    for (size_t i = 0; i < dist.size(); i++) {
        if (dist[i] < 0) grid.cells[i] = 0;
        maxDist = std::max(maxDist, dist[i]);
    }

    // 4. Dungeon entrances: far from the start and from each other. Scores in 1/1000 cells.
    std::vector<Cell> candidates;
    for (int y = 0; y < n; y++)
        for (int x = 0; x < n; x++)
            if (dist[grid.index(x, y)] >= maxDist / 2) candidates.push_back({x, y});
    for (int e = 0; e < numEntrances && !candidates.empty(); e++) {
        size_t best = 0;
        int64_t bestScore = -1;
        for (size_t c = 0; c < candidates.size(); c++) {
            const Cell cell = candidates[c];
            int64_t score = int64_t{dist[grid.index(cell.x, cell.y)]} * 1000;
            for (const Cell chosen : layout.entrances) {
                const int64_t dx = cell.x - chosen.x, dy = cell.y - chosen.y;
                score = std::min(score, isqrt((dx * dx + dy * dy) * 1000000) * 3 / 2);
            }
            if (score > bestScore) {
                bestScore = score;
                best = c;
            }
        }
        layout.entrances.push_back(candidates[best]);
        candidates.erase(candidates.begin() + static_cast<std::ptrdiff_t>(best));
    }

    // 5. Set dressing: blockers (boulders, dead trees, column stumps: small enough never to cut a
    // passage) and walk-over rubble and bones, kept off the start and the entrances.
    std::vector<Cell> keepClear = layout.entrances;
    keepClear.push_back(layout.start);
    std::vector<Cell> groupCells;
    const int cs = layout.cellSize;
    for (int y = 0; y < n; y++) {
        for (int x = 0; x < n; x++) {
            const Cell cell{x, y};
            if (!grid.isOpen(cell) || isNearAny(cell, keepClear, 1)) continue;
            groupCells.push_back(cell);
            auto spot = [&]() {
                const int sx = x * cs + rng.range(cellPart(cs, 20), cellPart(cs, 80));
                const int sy = y * cs + rng.range(cellPart(cs, 20), cellPart(cs, 80));
                return Point{sx, sy};
            };
            if (rng.percent(45)) {
                const int count = rng.range(1, 2);
                for (int i = 0; i < count; i++) {
                    const int roll = rng.range(0, 99);
                    const PropKind kind = roll < 45 ? PropKind::Boulder : (roll < 75 ? PropKind::DeadTree : PropKind::Column);
                    const Point at = spot();
                    layout.props.push_back(makeProp(rng, at, kind, 70, 140));
                }
            }
            if (rng.percent(40)) {
                const Point at = spot();
                const PropKind kind = rng.percent(60) ? PropKind::Rubble : PropKind::Bones;
                layout.props.push_back(makeProp(rng, at, kind, 70, 130));
            }
        }
    }

    // 6. Enemy groups, spaced so they don't all wake at once.
    placeGroups(layout, rng, groupCells, spawns);
    return layout;
}

AreaLayout generateDungeon(uint32_t seed, int rooms, const SpawnParams& spawns) {
    Random rng(seed);
    AreaLayout layout;
    layout.cellSize = 500;
    const int n = 40;
    AreaGrid& grid = layout.grid;
    grid.init(n, n, 0);

    // 1. Non-overlapping rooms with a 2-cell gap.
    std::vector<RoomRect> rects;
    for (int attempt = 0; attempt < 500 && static_cast<int>(rects.size()) < rooms; attempt++) {
        const int w = rng.range(4, 8);
        const int h = rng.range(4, 8);
        const int x = rng.range(1, n - w - 1);
        const int y = rng.range(1, n - h - 1);
        const RoomRect rect{x, y, x + w, y + h};
        const RoomRect padded{x - 2, y - 2, x + w + 2, y + h + 2};
        bool overlaps = false;
        for (const RoomRect& o : rects) overlaps = overlaps || padded.intersects(o);
        if (!overlaps) rects.push_back(rect);
    }
    if (rects.empty()) rects.push_back({18, 18, 22, 22}); // degenerate fallback
    for (const RoomRect& r : rects)
        for (int y = r.minY; y < r.maxY; y++)
            for (int x = r.minX; x < r.maxX; x++) grid.set(x, y, 1);

    // 2. Connect rooms: grow a tree from room 0, always joining the nearest unconnected room.
    auto carveWide = [&grid](int x, int y) {
        grid.set(x, y, 1);
        grid.set(x + 1, y, 1);
        grid.set(x, y + 1, 1);
        grid.set(x + 1, y + 1, 1);
    };
    auto carveCorridor = [&](Cell a, Cell b) {
        const bool horizontalFirst = rng.percent(50);
        auto walkX = [&] {
            while (a.x != b.x) {
                carveWide(a.x, a.y);
                a.x += a.x < b.x ? 1 : -1;
            }
        };
        auto walkY = [&] {
            while (a.y != b.y) {
                carveWide(a.x, a.y);
                a.y += a.y < b.y ? 1 : -1;
            }
        };
        if (horizontalFirst) {
            walkX();
            walkY();
        } else {
            walkY();
            walkX();
        }
        carveWide(a.x, a.y);
    };
    std::vector<int> connected{0};
    std::vector<int> remaining;
    for (int i = 1; i < static_cast<int>(rects.size()); i++) remaining.push_back(i);
    auto anchor = [n](const RoomRect& r) { return Cell{std::clamp((r.minX + r.maxX) / 2, 1, n - 3), std::clamp((r.minY + r.maxY) / 2, 1, n - 3)}; };
    while (!remaining.empty()) {
        int bestFrom = 0;
        size_t bestTo = 0;
        int64_t bestDist = INT64_MAX;
        for (const int from : connected) {
            for (size_t r = 0; r < remaining.size(); r++) {
                const RoomRect& a = rects[static_cast<size_t>(from)];
                const RoomRect& b = rects[static_cast<size_t>(remaining[r])];
                const int64_t dx = (a.minX + a.maxX) - (b.minX + b.maxX), dy = (a.minY + a.maxY) - (b.minY + b.maxY);
                const int64_t d = dx * dx + dy * dy;
                if (d < bestDist) {
                    bestDist = d;
                    bestFrom = from;
                    bestTo = r;
                }
            }
        }
        const int toRoom = remaining[bestTo];
        carveCorridor(anchor(rects[static_cast<size_t>(bestFrom)]), anchor(rects[static_cast<size_t>(toRoom)]));
        connected.push_back(toRoom);
        remaining.erase(remaining.begin() + static_cast<std::ptrdiff_t>(bestTo));
    }

    // 3. Start in room 0; torches in room corners; enemies in the other rooms.
    const int cs = layout.cellSize;
    layout.start = rects[0].mid();

    // Boss room: farthest from the start by walking distance.
    {
        const std::vector<int> dist = grid.distances(layout.start);
        int bestDist = -1;
        for (size_t r = 1; r < rects.size(); r++) {
            const Cell c = rects[r].mid();
            const int d = grid.inBounds(c.x, c.y) ? dist[grid.index(c.x, c.y)] : -1;
            if (d > bestDist) {
                bestDist = d;
                layout.hasBossRoom = true;
                layout.bossRoom = {rects[r].minX * cs, rects[r].minY * cs, rects[r].maxX * cs, rects[r].maxY * cs};
                layout.bossPoint = layout.bossRoom.center();
            }
        }
    }

    std::vector<Cell> groupCells;
    for (size_t r = 0; r < rects.size(); r++) {
        const RoomRect& rect = rects[r];
        const int inset = cs * 35 / 100;
        layout.torches.push_back({rect.minX * cs + inset, rect.minY * cs + inset});
        layout.torches.push_back({rect.maxX * cs - inset, rect.maxY * cs - inset});

        // Corridors enter rooms along the centre row / column, so that band stays clear.
        const Cell mid = rect.mid();
        auto inDoorBand = [mid](int x, int y) { return (x >= mid.x - 1 && x <= mid.x + 2) || (y >= mid.y - 1 && y <= mid.y + 2); };
        // Pillars in the corners of big rooms.
        if (rect.width() >= 6 && rect.height() >= 6) {
            const Cell corners[4] = {{rect.minX + 1, rect.minY + 1}, {rect.maxX - 2, rect.minY + 1}, {rect.minX + 1, rect.maxY - 2}, {rect.maxX - 2, rect.maxY - 2}};
            for (const Cell c : corners)
                if (!inDoorBand(c.x, c.y)) layout.props.push_back(makeProp(rng, layout.cellCenter(c), PropKind::Pillar, 95, 110));
        }
        // Clutter against the walls, never in a doorway.
        static constexpr Cell sides[4] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
        for (int y = rect.minY; y < rect.maxY; y++) {
            for (int x = rect.minX; x < rect.maxX; x++) {
                for (const Cell side : sides) {
                    const Cell out{x + side.x, y + side.y};
                    const Cell along{side.y, side.x};
                    // Solid wall here and on both sides: never next to a doorway.
                    if (grid.isOpen(out) || grid.isOpen(out.x + along.x, out.y + along.y) || grid.isOpen(out.x - along.x, out.y - along.y) || r == 0 ||
                        !rng.percent(45))
                        continue;
                    const Point c = layout.cellCenter({x, y});
                    const Point wallSide{c.x + side.x * cs * 3 / 10, c.y + side.y * cs * 3 / 10};
                    const int count = rng.range(1, 3);
                    for (int i = 0; i < count; i++) {
                        const int alongOffset = rng.range(-cs * 3 / 10, cs * 3 / 10);
                        const int sideOffset = rng.range(-cs * 5 / 100, cs * 8 / 100);
                        const Point at{wallSide.x + along.x * alongOffset + side.x * sideOffset, wallSide.y + along.y * alongOffset + side.y * sideOffset};
                        const int roll = rng.range(0, 99);
                        const PropKind kind = roll < 30 ? PropKind::Urn : (roll < 50 ? PropKind::Crate : (roll < 80 ? PropKind::Rubble : PropKind::Bones));
                        layout.props.push_back(makeProp(rng, at, kind, 80, 120));
                    }
                }
            }
        }

        // Walk-over debris across the floor.
        const int debris = rect.width() * rect.height() / 6;
        for (int i = 0; i < debris && r != 0; i++) {
            const int sx = rng.range(rect.minX * cs + cs * 3 / 10, rect.maxX * cs - cs * 3 / 10);
            const int sy = rng.range(rect.minY * cs + cs * 3 / 10, rect.maxY * cs - cs * 3 / 10);
            const PropKind kind = rng.percent(60) ? PropKind::Rubble : PropKind::Bones;
            layout.props.push_back(makeProp(rng, {sx, sy}, kind, 70, 120));
        }

        if (r == 0) continue;
        for (int y = rect.minY; y < rect.maxY; y++)
            for (int x = rect.minX; x < rect.maxX; x++) groupCells.push_back({x, y});
    }

    // Enemy groups in the rooms (not the start room), spaced apart: big rooms get several.
    placeGroups(layout, rng, groupCells, spawns);
    return layout;
}

bool isFullyConnected(const AreaLayout& layout) {
    const std::vector<int> dist = layout.grid.distances(layout.start);
    for (size_t i = 0; i < dist.size(); i++)
        if (layout.grid.cells[i] != 0 && dist[i] < 0) return false;
    return true;
}

} // namespace andesite
