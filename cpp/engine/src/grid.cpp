#include "bg/grid.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <queue>

namespace bg {

namespace {

constexpr int Straight = 10;
constexpr int Diagonal = 14;

int octile(GridPoint a, GridPoint b) {
    const int dx = std::abs(a.x - b.x), dy = std::abs(a.y - b.y);
    return Straight * std::max(dx, dy) + (Diagonal - Straight) * std::min(dx, dy);
}

struct Open {
    int f;
    int h;
    uint32_t order; // insertion order: the final tie-break, so results never depend on heap internals
    uint32_t cell;
};

struct Worse {
    bool operator()(const Open& a, const Open& b) const {
        if (a.f != b.f) return a.f > b.f;
        if (a.h != b.h) return a.h > b.h;
        return a.order > b.order;
    }
};

constexpr std::array<GridPoint, 8> Directions{{{1, 0}, {-1, 0}, {0, 1}, {0, -1}, {1, 1}, {-1, 1}, {1, -1}, {-1, -1}}};

} // namespace

std::optional<std::vector<GridPoint>> findPath(const OccupancyGrid& grid, const PathRequest& request) {
    if (!grid.walkable(request.from)) return std::nullopt;
    const GridPoint goal = request.to;
    const size_t cells = static_cast<size_t>(grid.width()) * static_cast<size_t>(grid.height());

    constexpr int Unvisited = -1;
    std::vector<int> cost(cells, Unvisited);
    std::vector<uint32_t> parent(cells, 0);
    std::vector<uint8_t> closed(cells, 0);
    std::priority_queue<Open, std::vector<Open>, Worse> open;
    uint32_t order = 0;

    auto pointOf = [&grid](uint32_t cell) {
        return GridPoint{static_cast<int>(cell % static_cast<uint32_t>(grid.width())), static_cast<int>(cell / static_cast<uint32_t>(grid.width()))};
    };

    const auto start = static_cast<uint32_t>(grid.index(request.from));
    cost[start] = 0;
    parent[start] = start;
    open.push({octile(request.from, goal), octile(request.from, goal), order++, start});

    uint32_t best = start; // closest to the goal so far, for partial paths
    int bestH = octile(request.from, goal);
    bool reached = false;
    int expanded = 0;

    while (!open.empty() && expanded < request.maxExpanded) {
        const Open current = open.top();
        open.pop();
        if (closed[current.cell] != 0) continue;
        closed[current.cell] = 1;
        expanded++;

        const GridPoint p = pointOf(current.cell);
        if (current.h < bestH) {
            bestH = current.h;
            best = current.cell;
        }
        if (p == goal) {
            reached = true;
            best = current.cell;
            break;
        }

        for (const GridPoint d : Directions) {
            const GridPoint n{p.x + d.x, p.y + d.y};
            if (!grid.walkable(n)) continue;
            const bool diagonal = d.x != 0 && d.y != 0;
            if (diagonal && (!grid.walkable({p.x + d.x, p.y}) || !grid.walkable({p.x, p.y + d.y}))) continue; // no corner cutting
            const auto cell = static_cast<uint32_t>(grid.index(n));
            if (closed[cell] != 0) continue;
            const int g = cost[current.cell] + (diagonal ? Diagonal : Straight);
            if (cost[cell] != Unvisited && cost[cell] <= g) continue;
            cost[cell] = g;
            parent[cell] = current.cell;
            const int h = octile(n, goal);
            open.push({g + h, h, order++, cell});
        }
    }

    if (!reached && !request.allowPartial) return std::nullopt;

    std::vector<GridPoint> path;
    for (uint32_t cell = best;; cell = parent[cell]) {
        path.push_back(pointOf(cell));
        if (cell == start) break;
    }
    std::reverse(path.begin(), path.end());
    return path;
}

bool lineOfSight(const OccupancyGrid& grid, GridPoint a, GridPoint b) {
    // Integer supercover traversal of the segment between cell centres: visits every cell the
    // segment touches; where it passes exactly through a corner, both side cells must be open.
    int x = a.x, y = a.y;
    int dx = std::abs(b.x - a.x), dy = std::abs(b.y - a.y);
    const int sx = b.x > a.x ? 1 : -1, sy = b.y > a.y ? 1 : -1;
    int error = dx - dy;
    dx *= 2;
    dy *= 2;
    for (int n = 1 + std::abs(b.x - a.x) + std::abs(b.y - a.y); n > 0; n--) {
        if (!grid.walkable({x, y})) return false;
        if (error > 0) {
            x += sx;
            error -= dy;
        } else if (error < 0) {
            y += sy;
            error += dx;
        } else {
            if (n > 1 && (!grid.walkable({x + sx, y}) || !grid.walkable({x, y + sy}))) return false;
            x += sx;
            y += sy;
            error += dx - dy;
            n--;
        }
    }
    return true;
}

std::vector<GridPoint> smoothPath(const OccupancyGrid& grid, const std::vector<GridPoint>& path) {
    if (path.size() <= 2) return path;
    std::vector<GridPoint> out{path.front()};
    size_t anchor = 0;
    while (anchor < path.size() - 1) {
        size_t next = anchor + 1;
        for (size_t candidate = path.size() - 1; candidate > anchor + 1; candidate--)
            if (lineOfSight(grid, path[anchor], path[candidate])) {
                next = candidate;
                break;
            }
        out.push_back(path[next]);
        anchor = next;
    }
    return out;
}

std::optional<GridPoint> nearestWalkable(const OccupancyGrid& grid, GridPoint p, int maxRadius) {
    if (grid.walkable(p)) return p;
    for (int r = 1; r <= maxRadius; r++) {
        std::optional<GridPoint> best;
        int bestDistance = 0;
        for (int y = p.y - r; y <= p.y + r; y++)
            for (int x = p.x - r; x <= p.x + r; x++) {
                if (std::max(std::abs(x - p.x), std::abs(y - p.y)) != r || !grid.walkable({x, y})) continue;
                const int d = (x - p.x) * (x - p.x) + (y - p.y) * (y - p.y);
                if (!best || d < bestDistance) {
                    best = GridPoint{x, y};
                    bestDistance = d;
                }
            }
        if (best) return best;
    }
    return std::nullopt;
}

} // namespace bg
