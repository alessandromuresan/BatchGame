#include "andesite/world.hpp"

#include <algorithm>

#include "andesite/random.hpp"
#include "bg/fixed.hpp"

namespace andesite {

namespace {

using Trig = bg::ScalarOps<bg::Fixed<12>>;

/// round(length * cos/sin(degrees)), integer-only (the engine's fixed-point trig).
Point polar(int length, int degreesTimes1000) {
    const auto radians = Trig::ratio(int64_t{degreesTimes1000} * 314159265, int64_t{180000} * 100000000);
    const auto c = Trig::cos(radians), s = Trig::sin(radians);
    auto scale = [length](bg::Fixed<12> v) { return static_cast<int>((int64_t{v.raw} * length + (v.raw >= 0 ? 2048 : -2048)) / 4096); };
    return {scale(c), scale(s)};
}

int64_t distSq(Point a, Point b) {
    const int64_t dx = a.x - b.x, dy = a.y - b.y;
    return dx * dx + dy * dy;
}

} // namespace

bool Region::solidAt(Point p) const {
    if (!inBounds(p)) return true;
    if (ring) return distSq(p, ringCenter) > int64_t{ringRadius} * ringRadius;
    const int cs = layout.cellSize;
    return !layout.grid.isOpen(p.x / cs, p.y / cs);
}

bool Region::terrainFree(Point p, int radius) const {
    if (ring) return distSq(p, ringCenter) <= int64_t{ringRadius - radius} * (ringRadius - radius);
    if (p.x - radius < 0 || p.y - radius < 0 || p.x + radius >= width || p.y + radius >= height) return false;
    const int cs = layout.cellSize;
    const int x0 = (p.x - radius) / cs, x1 = (p.x + radius) / cs;
    const int y0 = (p.y - radius) / cs, y1 = (p.y + radius) / cs;
    for (int y = y0; y <= y1; y++) {
        for (int x = x0; x <= x1; x++) {
            if (layout.grid.isOpen(x, y)) continue;
            // Distance from p to the cell's box.
            const int cx = std::clamp(p.x, x * cs, (x + 1) * cs);
            const int cy = std::clamp(p.y, y * cs, (y + 1) * cs);
            if (distSq(p, {cx, cy}) < int64_t{radius} * radius) return false;
        }
    }
    return true;
}

bool Region::circleFree(Point p, int radius) const {
    if (!terrainFree(p, radius)) return false;
    bool free = true;
    forBlockersNear(p, radius + maxBlockerRadius, [&](const Circle& b) {
        const int64_t r = b.radius + radius;
        if (distSq(p, b.center) < r * r) free = false;
    });
    return free;
}

bool Region::segmentClear(Point a, Point b, int radius) const {
    const int64_t dx = b.x - a.x, dy = b.y - a.y;
    const int64_t length = isqrt(dx * dx + dy * dy);
    const int64_t step = std::max(25, radius / 2);
    const int64_t steps = std::max<int64_t>(1, (length + step - 1) / step);
    for (int64_t i = 0; i <= steps; i++) {
        const Point p{static_cast<int>(a.x + dx * i / steps), static_cast<int>(a.y + dy * i / steps)};
        if (!circleFree(p, radius)) return false;
    }
    return true;
}

int Region::clearDistance(Point from, int dirX1024, int dirY1024, int radius, int maxDistance) const {
    const int step = std::max(25, radius / 2);
    int last = 0;
    for (int d = step; d <= maxDistance; d += step) {
        const Point p{from.x + dirX1024 * d / 1024, from.y + dirY1024 * d / 1024};
        if (!circleFree(p, radius)) return last;
        last = d;
    }
    return maxDistance;
}

World::World(const GameData& data, uint32_t seed, RegionLoading loading) : data_(data), seed_(seed) {
    createLayout(loading);
    if (loading == RegionLoading::All)
        for (Region& r : regions_) {
            buildCollision(r);
            buildNav(r);
            r.loaded = true;
        }
    createPortals();
}

void World::load(int index) {
    Region& r = regions_[static_cast<size_t>(index)];
    if (r.loaded) return;
    if (r.kind != RegionKind::Hub) r.layout = generate(r);
    buildCollision(r);
    buildNav(r);
    r.loaded = true;
}

void World::unload(int index) {
    Region& r = regions_[static_cast<size_t>(index)];
    freeLayout(r.layout);
    r.blockers = std::vector<Circle>();
    r.blockerBuckets = std::vector<std::vector<int>>();
    r.bucketColumns = r.bucketRows = 0;
    r.nav = bg::OccupancyGrid();
    r.loaded = false;
}

/// Frees the big lists; the start, entrances and boss room stay.
void World::freeLayout(AreaLayout& layout) {
    layout.grid = AreaGrid();
    layout.props = std::vector<Prop>();
    layout.torches = std::vector<Point>();
    layout.enemySpawns = std::vector<Point>();
}

AreaLayout World::generate(const Region& r) const {
    const LevelDef& level = data_.levels()[static_cast<size_t>(r.levelIndex)];
    if (r.kind == RegionKind::Outdoor) return generateOutdoor(r.seed, level.outdoorCells, level.dungeonCount, {level.groupSpacing, level.outdoorFill});
    return generateDungeon(r.seed, level.dungeonRooms, {level.groupSpacing, level.dungeonFill});
}

void World::createLayout(RegionLoading loading) {
    auto regionSeed = [this](int index) { return mixSeed(seed_, static_cast<uint32_t>(index * 7919 + 13)); };

    {
        Region hub;
        hub.index = 0;
        hub.kind = RegionKind::Hub;
        hub.seed = regionSeed(0);
        hub.displayName = data_.hub().displayName;
        hub.theme = data_.hub().theme;
        hub.origin = {-HubSize / 2, -HubSize / 2};
        hub.width = hub.height = HubSize;
        hub.ring = true;
        hub.ringCenter = {HubSize / 2, HubSize / 2};
        hub.ringRadius = 3200 - 60; // the ring wall's inner face
        hub.arrival = hubLocal(0, -700);
        regions_.push_back(std::move(hub));
    }

    const auto& levels = data_.levels();
    for (size_t li = 0; li < levels.size(); li++) {
        const LevelDef& level = levels[li];
        const int x = static_cast<int>(li + 1) * RegionSpacing;

        Region outdoor;
        outdoor.index = static_cast<int>(regions_.size());
        outdoor.kind = RegionKind::Outdoor;
        outdoor.levelIndex = static_cast<int>(li);
        outdoor.seed = regionSeed(outdoor.index);
        outdoor.displayName = level.displayName;
        outdoor.theme = level.outdoor;
        outdoor.origin = {x, 0};
        outdoor.layout = generate(outdoor);
        outdoor.width = outdoor.height = outdoor.layout.size();
        const Point start = outdoor.layout.cellCenter(outdoor.layout.start);
        outdoor.arrival = {start.x + ArrivalOffset, start.y};
        const int entrances = static_cast<int>(outdoor.layout.entrances.size());
        if (loading == RegionLoading::OnDemand) freeLayout(outdoor.layout); // one at a time: never all in memory
        regions_.push_back(std::move(outdoor));

        for (int d = 0; d < entrances; d++) {
            Region dungeon;
            dungeon.index = static_cast<int>(regions_.size());
            dungeon.kind = RegionKind::Dungeon;
            dungeon.levelIndex = static_cast<int>(li);
            dungeon.dungeonIndex = d;
            dungeon.seed = regionSeed(dungeon.index);
            dungeon.displayName = level.dungeonName + " - Level " + std::to_string(d + 1);
            dungeon.theme = level.dungeon;
            dungeon.origin = {x, (d + 1) * RegionSpacing};
            dungeon.layout = generate(dungeon);
            dungeon.width = dungeon.height = dungeon.layout.size();
            const Point dstart = dungeon.layout.cellCenter(dungeon.layout.start);
            dungeon.arrival = {dstart.x + ArrivalOffset * 8 / 10, dstart.y};
            if (loading == RegionLoading::OnDemand) freeLayout(dungeon.layout);
            regions_.push_back(std::move(dungeon));
        }
    }
}

void World::buildCollision(Region& r) {
    if (r.kind == RegionKind::Hub) {
        // Sanctuary posts: 24 short andesite posts around the sun.
        for (int i = 0; i < 24; i++) {
            const Point off = polar(1150, 360000 * i / 24);
            r.blockers.push_back({{r.ringCenter.x + off.x, r.ringCenter.y + off.y}, 30});
        }
        // Town NPCs stand still: they block like props.
        for (const NpcDef& npc : data_.npcs()) {
            const CharacterStats* c = data_.findCharacter(npc.character);
            r.blockers.push_back({hubLocal(static_cast<int>(roundNum(npc.position.x)), static_cast<int>(roundNum(npc.position.y))), c != nullptr ? c->radius() : 30});
        }
    } else {
        for (const Prop& p : r.layout.props)
            if (propBlocks(p.kind)) r.blockers.push_back({p.position, propRadius(p)});
        for (const Point t : r.layout.torches) r.blockers.push_back({t, 10});
    }
    r.indexBlockers();
}

void Region::indexBlockers() {
    Region& r = *this;
    r.maxBlockerRadius = 0;
    r.bucketColumns = std::max(1, (r.width + Region::BucketSize - 1) / Region::BucketSize);
    r.bucketRows = std::max(1, (r.height + Region::BucketSize - 1) / Region::BucketSize);
    r.blockerBuckets.assign(static_cast<size_t>(r.bucketColumns * r.bucketRows), {});
    for (size_t i = 0; i < r.blockers.size(); i++) {
        const Circle& b = r.blockers[i];
        r.maxBlockerRadius = std::max(r.maxBlockerRadius, b.radius);
        const int c = std::clamp(b.center.x / Region::BucketSize, 0, r.bucketColumns - 1);
        const int row = std::clamp(b.center.y / Region::BucketSize, 0, r.bucketRows - 1);
        r.blockerBuckets[static_cast<size_t>(row * r.bucketColumns + c)].push_back(static_cast<int>(i));
    }
}

void World::buildNav(Region& r) {
    const int w = (r.width + Region::NavCell - 1) / Region::NavCell;
    const int h = (r.height + Region::NavCell - 1) / Region::NavCell;
    r.nav = bg::OccupancyGrid(w, h, false);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) r.nav.set({x, y}, r.circleFree(r.navCenter({x, y}), NavRadius));
}

void World::createPortals() {
    const auto& levels = data_.levels();
    const Region& hub = regions_[0];
    const int numLevels = static_cast<int>(levels.size());

    for (const Region& region : regions_) {
        if (region.kind != RegionKind::Outdoor) continue;
        const LevelDef& level = levels[static_cast<size_t>(region.levelIndex)];
        // Hub ring: one portal per level, in album order.
        const int angle = -90000 + 360000 * region.levelIndex / std::max(numLevels, 1);
        const Point off = polar(1800, angle);
        Portal toLevel;
        toLevel.region = 0;
        toLevel.position = {hub.ringCenter.x + off.x, hub.ringCenter.y + off.y};
        toLevel.destRegion = region.index;
        toLevel.destination = region.arrival;
        toLevel.label = level.id + "\n(song " + std::to_string(level.song) + ")";
        toLevel.color = level.outdoor.accentColor;
        toLevel.sealed = !data_.isLevelOpen(level.id);
        portals_.push_back(toLevel);

        // Return portal at the outdoor start.
        Portal home;
        home.region = region.index;
        home.position = region.layout.cellCenter(region.layout.start);
        home.destRegion = 0;
        home.destination = hub.arrival;
        home.label = hub.displayName;
        home.color = hub.theme.accentColor;
        portals_.push_back(home);
    }

    for (const Region& dungeon : regions_) {
        if (dungeon.kind != RegionKind::Dungeon) continue;
        const Region& outdoor = region(outdoorOf(dungeon.levelIndex));
        const Point entrance = outdoor.layout.cellCenter(outdoor.layout.entrances[static_cast<size_t>(dungeon.dungeonIndex)]);
        Portal in;
        in.region = outdoor.index;
        in.position = entrance;
        in.destRegion = dungeon.index;
        in.destination = dungeon.arrival;
        in.label = dungeon.displayName;
        in.color = dungeon.theme.accentColor;
        portals_.push_back(in);

        Portal out;
        out.region = dungeon.index;
        out.position = dungeon.layout.cellCenter(dungeon.layout.start);
        out.destRegion = outdoor.index;
        out.destination = {entrance.x - ArrivalOffset, entrance.y};
        out.label = outdoor.displayName;
        out.color = outdoor.theme.accentColor;
        out.dungeonLighting = true;
        portals_.push_back(out);
    }
}

int World::outdoorOf(int levelIndex) const {
    for (const Region& r : regions_)
        if (r.kind == RegionKind::Outdoor && r.levelIndex == levelIndex) return r.index;
    return -1;
}

Point World::heroStart(int slot) const {
    const Point off = polar(800, 45000 + (slot % 4) * 90000);
    return hubLocal(off.x, off.y);
}

std::vector<Point> World::findPath(int regionIndex, Point from, Point to, int maxExpanded, bg::PathScratch* scratch) const {
    std::vector<Point> waypoints;
    if (regionIndex < 0 || regionIndex >= regionCount()) return waypoints;
    const Region& r = region(regionIndex);
    const auto start = bg::nearestWalkable(r.nav, r.navCellOf(from), 3);
    if (!start) return waypoints;
    bg::GridPoint goalCell = r.navCellOf({std::clamp(to.x, 0, r.width - 1), std::clamp(to.y, 0, r.height - 1)});
    const bool goalWalkable = r.nav.walkable(goalCell);
    if (!goalWalkable) {
        if (const auto near = bg::nearestWalkable(r.nav, goalCell, 4)) goalCell = *near;
    }
    bg::PathRequest request;
    request.from = *start;
    request.to = goalCell;
    request.maxExpanded = maxExpanded;
    request.scratch = scratch;
    const auto path = bg::findPath(r.nav, request);
    if (!path || path->empty()) return waypoints;
    const std::vector<bg::GridPoint> smooth = bg::smoothPath(r.nav, *path);
    for (size_t i = 1; i < smooth.size(); i++) waypoints.push_back(r.navCenter(smooth[i]));
    const bool reached = smooth.back() == goalCell;
    if (reached && goalWalkable && r.circleFree(to, HeroRadius)) {
        if (waypoints.empty()) waypoints.push_back(to);
        else waypoints.back() = to;
    } else if (waypoints.empty()) {
        waypoints.push_back(r.navCenter(smooth.back()));
    }
    return waypoints;
}

Point World::bossPortalSpot(int regionIndex, Point feet) const {
    if (regionIndex >= 0 && regionIndex < regionCount()) {
        const Region& r = region(regionIndex);
        const AreaLayout& l = r.layout;
        if (l.hasBossRoom && l.bossRoom.contains(feet)) {
            const Point start = l.cellCenter(l.start);
            const int64_t dx = start.x - l.bossPoint.x, dy = start.y - l.bossPoint.y;
            const int64_t len = std::max<int64_t>(1, isqrt(dx * dx + dy * dy));
            Point spot{static_cast<int>(l.bossPoint.x + dx * 450 / len), static_cast<int>(l.bossPoint.y + dy * 450 / len)};
            if (distSq(spot, feet) < 300 * 300) spot = {static_cast<int>(l.bossPoint.x - dx * 450 / len), static_cast<int>(l.bossPoint.y - dy * 450 / len)};
            spot.x = std::clamp(spot.x, l.bossRoom.minX + 250, l.bossRoom.maxX - 250);
            spot.y = std::clamp(spot.y, l.bossRoom.minY + 250, l.bossRoom.maxY - 250);
            return spot;
        }
    }
    return {feet.x + 350, feet.y};
}

uint64_t World::hash() const {
    uint64_t h = 14695981039346656037ULL;
    auto add = [&h](int64_t v) {
        for (int i = 0; i < 8; i++) {
            h ^= static_cast<uint8_t>(v >> (i * 8));
            h *= 1099511628211ULL;
        }
    };
    for (const Region& r : regions_) {
        BG_ASSERT(r.loaded, "hashing a world that is not fully loaded");
        add(r.width);
        add(r.arrival.x);
        add(r.arrival.y);
        for (uint8_t c : r.layout.grid.cells) add(c);
        for (const Prop& p : r.layout.props) {
            add(p.position.x);
            add(p.position.y);
            add(static_cast<int>(p.kind));
            add(p.scalePercent);
        }
        for (const Point s : r.layout.enemySpawns) {
            add(s.x);
            add(s.y);
        }
    }
    for (const Portal& p : portals_) {
        add(p.position.x);
        add(p.position.y);
        add(p.destRegion);
    }
    return h;
}

} // namespace andesite
