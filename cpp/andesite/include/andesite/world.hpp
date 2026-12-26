#pragma once
// The single shared world: the hub plus every level's outdoor area and dungeons. Built
// identically on the server and every client from the world seed and the tuning data (it is
// never sent over the network). Integer-only.
//
// Positions are region-local world units (1 uu = 1 cm, origin at the region's min corner):
// the simulation never needs to add two regions' coordinates, and fixed point keeps its full
// precision. `Region::origin` is the region's place in the original game's world layout,
// kept for presentation (the automap) and for cross-checking with the UE version.
//
// A region is mostly its terrain, collision and pathfinding data. Those can be unloaded and
// generated again from the seed; names, sizes, arrival points and portals always stay.
#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "andesite/area_gen.hpp"
#include "andesite/data.hpp"
#include "bg/grid.hpp"

namespace andesite {

/// Which regions keep their terrain in memory: all of them (multiplayer), or only what load()
/// asked for (solo: where the hero is).
enum class RegionLoading : uint8_t { All, OnDemand };

enum class RegionKind : uint8_t { Hub, Outdoor, Dungeon };

struct Circle {
    Point center;
    int radius = 0;
};

struct Region {
    int index = 0;
    RegionKind kind = RegionKind::Hub;
    int levelIndex = -1;   // into GameData::levels(); -1 for the hub
    int dungeonIndex = -1; // dungeon number within its level
    uint32_t seed = 0;
    std::string displayName;
    BiomeTheme theme;
    Point origin; // world layout (presentation)
    int width = 0;
    int height = 0;
    bool loaded = false; // else: no grid, props, torches, spawns, blockers or nav
    AreaLayout layout;   // empty grid for the hub
    Point arrival;     // where travelling here places a hero (clear of any portal)

    // ---- collision (derived from the layout) ----
    std::vector<Circle> blockers; // props, posts: circles heroes and enemies cannot enter
    /// Hub only: walkable inside this circle.
    bool ring = false;
    Point ringCenter;
    int ringRadius = 0;

    // ---- pathfinding ----
    static constexpr int NavCell = 100;
    bg::OccupancyGrid nav; // walkable for a character of World::NavRadius

    bool isSafeZone() const { return kind == RegionKind::Hub; }
    bool inBounds(Point p) const { return p.x >= 0 && p.y >= 0 && p.x < width && p.y < height; }
    /// Solid terrain at a point (outside the open cells, or outside the hub ring).
    bool solidAt(Point p) const;
    /// True if a circle of `radius` at `p` touches no terrain and no blocker.
    bool circleFree(Point p, int radius) const;
    /// Terrain only (walls, the hub ring), ignoring blockers.
    bool terrainFree(Point p, int radius) const;
    /// A circle of `radius` swept from a to b touches nothing (sampled every radius/2, at least 25 uu).
    bool segmentClear(Point a, Point b, int radius) const;
    /// How far a circle can travel from `from` along `dir` (unit, in 1/1024) before touching
    /// anything, up to `maxDistance`.
    int clearDistance(Point from, int dirX1024, int dirY1024, int radius, int maxDistance) const;

    /// Blockers near a point (bucketed every BucketSize uu), for collision queries.
    static constexpr int BucketSize = 500;
    std::vector<std::vector<int>> blockerBuckets;
    int bucketColumns = 0;
    int bucketRows = 0;
    template <class F>
    void forBlockersNear(Point p, int reach, F&& f) const {
        if (bucketColumns == 0) return;
        const int c0 = std::clamp((p.x - reach) / BucketSize, 0, bucketColumns - 1), c1 = std::clamp((p.x + reach) / BucketSize, 0, bucketColumns - 1);
        const int r0 = std::clamp((p.y - reach) / BucketSize, 0, bucketRows - 1), r1 = std::clamp((p.y + reach) / BucketSize, 0, bucketRows - 1);
        for (int r = r0; r <= r1; r++)
            for (int c = c0; c <= c1; c++)
                for (int i : blockerBuckets[static_cast<size_t>(r * bucketColumns + c)]) f(blockers[static_cast<size_t>(i)]);
    }
    /// (Re)builds blockerBuckets from blockers: call after changing them.
    void indexBlockers();
    /// Largest blocker radius, so bucket queries can reach far enough.
    int maxBlockerRadius = 0;

    bg::GridPoint navCellOf(Point p) const { return {p.x / NavCell, p.y / NavCell}; }
    Point navCenter(bg::GridPoint c) const { return {c.x * NavCell + NavCell / 2, c.y * NavCell + NavCell / 2}; }
};

struct Portal {
    int region = 0;
    Point position;
    int destRegion = 0;
    Point destination;
    std::string label;
    Color color;
    bool sealed = false;
    bool dungeonLighting = false;
};

class World {
public:
    static constexpr int RegionSpacing = 40000;
    static constexpr int HubSize = 7000;
    static constexpr int ArrivalOffset = 380;
    static constexpr int PortalRadius = 110;
    static constexpr int PackRadius = 170;
    /// Characters the nav grids are built for (the default capsule radius, plus some slack).
    static constexpr int NavRadius = 45;
    static constexpr int HeroRadius = 40;

    World(const GameData& data, uint32_t seed, RegionLoading loading = RegionLoading::All);

    /// Generates a region's terrain, collision and nav grid again (no-op if loaded).
    void load(int index);
    /// Frees them. Everything there is then solid.
    void unload(int index);

    uint32_t seed() const { return seed_; }
    const GameData& data() const { return data_; }
    const std::vector<Region>& regions() const { return regions_; }
    const Region& region(int index) const { return regions_[static_cast<size_t>(index)]; }
    int regionCount() const { return static_cast<int>(regions_.size()); }
    const Region& hub() const { return regions_[0]; }
    const std::vector<Portal>& portals() const { return portals_; }

    /// The outdoor region of a level, or -1.
    int outdoorOf(int levelIndex) const;
    /// Hub-local point for a hub world position (NPC placement in npcs.json).
    Point hubLocal(int worldX, int worldY) const { return {worldX + HubSize / 2, worldY + HubSize / 2}; }
    /// Hero start slots in the hub.
    Point heroStart(int slot) const;

    /// Waypoints (region-local) from `from` to `to`, smoothed: the first is the first corner to
    /// head for, the last is `to` (or the reachable point nearest to it). Empty when no path.
    std::vector<Point> findPath(int regionIndex, Point from, Point to, int maxExpanded = 40000, bg::PathScratch* scratch = nullptr) const;

    /// Where the portal home opens after a boss dies at `feet` (inside its boss room, toward the
    /// way in), else beside it.
    Point bossPortalSpot(int regionIndex, Point feet) const;

    /// A deterministic content hash of the generated world (layouts, portals), for tests and to
    /// check that server and client built the same world. Every region must be loaded.
    uint64_t hash() const;

private:
    void createLayout(RegionLoading loading);
    AreaLayout generate(const Region& region) const;
    static void freeLayout(AreaLayout& layout);
    void buildCollision(Region& region);
    void buildNav(Region& region);
    void createPortals();

    const GameData& data_;
    uint32_t seed_;
    std::vector<Region> regions_;
    std::vector<Portal> portals_;
};

} // namespace andesite
