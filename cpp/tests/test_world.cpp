// Engine pieces the ARPG port builds on: deterministic trigonometry, grid pathfinding and the
// spatial grid.
#include <doctest/doctest.h>

#include <cmath>
#include <set>
#include <string>
#include <vector>

#include "bg/fixed.hpp"
#include "bg/grid.hpp"
#include "bg/spatial.hpp"

using bg::Fixed12;
using bg::GridPoint;

#define SCALARS Fixed12, float

namespace {
template <class S>
float f(S v) { return bg::ScalarOps<S>::toFloat(v); }

/// Builds a grid from rows of text: '#' blocked, anything else open.
bg::OccupancyGrid gridFrom(const std::vector<std::string>& rows) {
    bg::OccupancyGrid g(static_cast<int>(rows[0].size()), static_cast<int>(rows.size()));
    for (size_t y = 0; y < rows.size(); y++)
        for (size_t x = 0; x < rows[y].size(); x++) g.set({static_cast<int>(x), static_cast<int>(y)}, rows[y][x] != '#');
    return g;
}

int pathCost(const std::vector<GridPoint>& path) {
    int cost = 0;
    for (size_t i = 1; i < path.size(); i++) cost += path[i].x != path[i - 1].x && path[i].y != path[i - 1].y ? 14 : 10;
    return cost;
}
} // namespace

// Compile-time: the fixed-point trig is constexpr and exact where it should be.
static_assert(bg::ScalarOps<Fixed12>::sin(Fixed12(0)).raw == 0);
static_assert(bg::ScalarOps<Fixed12>::cos(Fixed12(0)).raw == 4096);
static_assert(bg::ScalarOps<Fixed12>::atan2(Fixed12(0), Fixed12(0)).raw == 0);

TEST_CASE_TEMPLATE("sin, cos and atan2 match the standard library closely", S, SCALARS) {
    using O = bg::ScalarOps<S>;
    for (int i = -400; i <= 400; i++) {
        const float radians = static_cast<float>(i) * 0.05f; // -20..20 rad: exercises range reduction
        const S a = O::ratio(i, 20);
        INFO("angle " << radians);
        CHECK(std::abs(f(O::sin(a)) - std::sin(radians)) < 0.0006f);
        CHECK(std::abs(f(O::cos(a)) - std::cos(radians)) < 0.0006f);
    }
    for (int y = -9; y <= 9; y++)
        for (int x = -9; x <= 9; x++) {
            if (x == 0 && y == 0) continue;
            INFO("atan2(" << y << ", " << x << ")");
            CHECK(std::abs(f(O::atan2(O::fromInt(y * 37), O::fromInt(x * 37))) -
                           std::atan2(static_cast<float>(y), static_cast<float>(x))) < 0.0006f);
        }
    CHECK(std::abs(f(O::pi()) - 3.14159265f) < 0.0003f);
}

TEST_CASE("a* finds the shortest path, around walls, without cutting corners") {
    const auto grid = gridFrom({
        "..........",
        "..........",
        "....#.....",
        "....#.....",
        "....#.....",
        "....#.....",
        "..........",
    });

    // Open line: straight, optimal.
    auto path = bg::findPath(grid, {{0, 0}, {9, 0}});
    REQUIRE(path);
    CHECK(path->size() == 10);
    CHECK(pathCost(*path) == 90);

    // Around the wall: the octile-optimal cost, and every step is legal.
    path = bg::findPath(grid, {{2, 4}, {7, 4}});
    REQUIRE(path);
    CHECK(path->front() == GridPoint{2, 4});
    CHECK(path->back() == GridPoint{7, 4});
    CHECK(pathCost(*path) == 72); // down and round the bottom end of the wall
    for (size_t i = 1; i < path->size(); i++) {
        const GridPoint a = (*path)[i - 1], b = (*path)[i];
        CHECK(grid.walkable(b));
        CHECK(std::abs(a.x - b.x) <= 1);
        CHECK(std::abs(a.y - b.y) <= 1);
        if (a.x != b.x && a.y != b.y) {
            CHECK(grid.walkable({b.x, a.y}));
            CHECK(grid.walkable({a.x, b.y}));
        }
    }

    // Deterministic: the same request always gives the same path.
    CHECK(*bg::findPath(grid, {{2, 4}, {7, 4}}) == *path);
}

TEST_CASE("a* finds the same path in memory used before") {
    using namespace bg;
    uint32_t dice = 12345;
    auto roll = [&dice](int below) {
        dice = dice * 1664525u + 1013904223u;
        return static_cast<int>((dice >> 16) % static_cast<uint32_t>(below));
    };
    PathScratch scratch;
    int found = 0;
    for (int i = 0; i < 700; i++) { // more than the 255 searches between clearings
        const int width = 5 + roll(40), height = 5 + roll(40);
        OccupancyGrid grid(width, height);
        for (int k = width * height * roll(45) / 100; k > 0; k--) grid.set({roll(width), roll(height)}, false);
        PathRequest request;
        request.from = {roll(width), roll(height)};
        request.to = {roll(width), roll(height)};
        request.maxExpanded = 1 + roll(600);
        request.allowPartial = roll(2) == 0;
        const auto fresh = findPath(grid, request);
        request.scratch = &scratch;
        const auto reused = findPath(grid, request);
        REQUIRE(fresh == reused);
        found += fresh.has_value() ? 1 : 0;
    }
    CHECK(found > 200);
}

TEST_CASE("a* never squeezes diagonally between two blocked cells") {
    const auto grid = gridFrom({
        "...",
        ".#.",
        "#..",
    });
    const auto path = bg::findPath(grid, {{0, 1}, {1, 2}});
    REQUIRE(path);
    CHECK(path->back() == GridPoint{1, 2});
    CHECK(path->size() > 2); // the direct diagonal would cut between (1,1) and (0,2)
}

TEST_CASE("unreachable goals give the closest reachable spot, or nothing when asked") {
    const auto grid = gridFrom({
        ".....#...",
        ".....#.X.",
        ".....#...",
    });
    auto partial = bg::findPath(grid, {{0, 1}, {7, 1}});
    REQUIRE(partial);
    CHECK(partial->back() == GridPoint{4, 1});

    bg::PathRequest strict{{0, 1}, {7, 1}};
    strict.allowPartial = false;
    CHECK_FALSE(bg::findPath(grid, strict));
    CHECK_FALSE(bg::findPath(grid, {{5, 0}, {0, 0}})); // starting inside a wall
}

TEST_CASE("line of sight, path smoothing and the nearest open cell") {
    const auto grid = gridFrom({
        "........",
        "........",
        "...##...",
        "...##...",
        "........",
    });
    CHECK(bg::lineOfSight(grid, {0, 0}, {7, 0}));
    CHECK(bg::lineOfSight(grid, {0, 0}, {7, 1}));
    CHECK_FALSE(bg::lineOfSight(grid, {0, 2}, {7, 3}));
    CHECK_FALSE(bg::lineOfSight(grid, {3, 0}, {4, 4}));

    const auto path = bg::findPath(grid, {{1, 3}, {6, 3}});
    REQUIRE(path);
    const auto smooth = bg::smoothPath(grid, *path);
    CHECK(smooth.front() == GridPoint{1, 3});
    CHECK(smooth.back() == GridPoint{6, 3});
    CHECK(smooth.size() < path->size());
    for (size_t i = 1; i < smooth.size(); i++) CHECK(bg::lineOfSight(grid, smooth[i - 1], smooth[i]));

    CHECK(*bg::nearestWalkable(grid, {3, 2}, 3) == GridPoint{3, 1});
    CHECK(*bg::nearestWalkable(grid, {5, 5}, 3) == GridPoint{5, 4});
    CHECK_FALSE(bg::nearestWalkable(gridFrom({"###"}), {1, 0}, 2));
}

TEST_CASE_TEMPLATE("the spatial grid finds everything near a point, in id order", S, SCALARS) {
    using O = bg::ScalarOps<S>;
    bg::SpatialGrid<S> spatial(4000, 3000, 250);
    std::vector<bg::Vec2<S>> points;
    uint32_t rng = 5;
    auto next = [&rng] {
        rng ^= rng << 13;
        rng ^= rng >> 17;
        rng ^= rng << 5;
        return rng;
    };
    for (int id = 0; id < 500; id++) {
        points.push_back({O::fromInt(static_cast<int>(next() % 4000)), O::fromInt(static_cast<int>(next() % 3000))});
        spatial.insert(id, points.back());
    }

    std::vector<int> found;
    for (int q = 0; q < 50; q++) {
        const bg::Vec2<S> center{O::fromInt(static_cast<int>(next() % 4000)), O::fromInt(static_cast<int>(next() % 3000))};
        const S radius = O::fromInt(static_cast<int>(100 + next() % 400));
        spatial.query(center, radius, found);
        CHECK(std::is_sorted(found.begin(), found.end()));
        const std::set<int> candidates(found.begin(), found.end());
        for (int id = 0; id < 500; id++)
            if (bg::distanceSquared(points[static_cast<size_t>(id)], center) <= O::mulWide(radius, radius))
                CHECK(candidates.count(id) == 1);
    }
}
