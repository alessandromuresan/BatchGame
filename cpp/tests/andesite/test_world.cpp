// Andesite: data loading, the area generators (the original's automation tests, ported), the
// world layout, collision and pathfinding.
#include <filesystem>
#include <fstream>

#include <doctest/doctest.h>

#include "andesite/area_gen.hpp"
#include "andesite/motion.hpp"
#include "andesite/random.hpp"
#include "andesite/world.hpp"
#include "bg/json.hpp"
#include "harness.hpp"

using namespace andesite;

TEST_CASE("json: decimals stay exact") {
    bg::json::Value v;
    REQUIRE(bg::json::parse(R"({"a": 0.35, "b": -12, "c": 1.50, "d": 2e3, "s": "x\ny", "arr": [1, 2, 3,], "t": true, "n": null})", &v) == bg::Error::None);
    CHECK(v["a"].asDecimal() == bg::json::Decimal{35, 100});
    CHECK(v["b"].asInt() == -12);
    CHECK(v["c"].asDecimal() == bg::json::Decimal{15, 10});
    CHECK(v["d"].asInt() == 2000);
    CHECK(v["s"].asString() == "x\ny");
    CHECK(v["arr"].size() == 3);
    CHECK(v["arr"][2].asInt() == 3);
    CHECK(v["t"].asBool());
    CHECK(v["n"].isNull());
    CHECK(v["missing"].isNull());
    for (const char* bad : {R"({"a": })", R"({"a" 1})", R"([1, 2)", R"({"a": 1} x)", R"("\u12G4")", R"("abc)", "99999999999999999999", "-", "{,}", ""}) {
        bg::json::Value ignored;
        CHECK_MESSAGE(bg::json::parse(bad, &ignored) == bg::Error::BadFormat, bad);
    }
    CHECK(toScalar<bg::Fixed12>(v["a"].asDecimal()) == bg::Fixed12::ratio(35, 100));
}

TEST_CASE("data: the original tuning files load") {
    const GameData& d = atest::gameData();
    CHECK(d.levels().size() == 5);
    CHECK(d.findCharacter("Hero") != nullptr);
    CHECK(d.character("Hero").moveSpeed == num(560));
    CHECK(d.findAbility("Firebolt") != nullptr);
    CHECK(d.ability("Firebolt").cooldown == Num{35, 100});
    CHECK(!d.items().bases.empty());
    CHECK(!d.items().rarities.empty());
    CHECK(d.npcs().size() >= 1);
    CHECK(d.progression().xpToReach(1) == 0);
    CHECK(d.progression().xpToReach(2) == 100);
    CHECK(d.progression().xpToReach(3) == 100 + 283); // round(100 * 2^1.5)
    for (const LevelDef& l : d.levels()) {
        CHECK(l.outdoorCells * 1000 <= Config::MaxRegionSize);
        for (const EnemySpawnEntry& e : l.enemies) CHECK_MESSAGE(d.findCharacter(e.enemy) != nullptr, e.enemy);
    }
}

TEST_CASE("data: missing files and tuning beyond the fixed capacities are refused") {
    namespace fs = std::filesystem;
    GameData d;
    CHECK(GameData::load("no such directory", &d) == bg::Error::NotFound);

    const fs::path dir = fs::temp_directory_path() / "andesite_limits_test";
    fs::remove_all(dir);
    fs::copy(ANDESITE_DATA_DIR, dir);
    CHECK(GameData::load(dir.string(), &d) == bg::Error::None);
    std::ofstream(dir / "items.json") << "{\"BagSize\": " << DataLimits::BagSize + 1 << "}";
    CHECK(GameData::load(dir.string(), &d) == bg::Error::OutOfRange);
    std::ofstream(dir / "items.json") << R"({"Bases": [{"Id": "X", "Type": "Spoon"}]})";
    CHECK(GameData::load(dir.string(), &d) == bg::Error::BadFormat);
    fs::remove_all(dir);
}

TEST_CASE("random: deterministic and in range") {
    Random a(42), b(42);
    for (int i = 0; i < 1000; i++) {
        const int x = a.range(-5, 7);
        CHECK(x == b.range(-5, 7));
        CHECK(x >= -5);
        CHECK(x <= 7);
    }
    Random c(7);
    int hits = 0;
    for (int i = 0; i < 10000; i++) hits += c.percent(30) ? 1 : 0;
    CHECK(hits > 2700);
    CHECK(hits < 3300);
}

namespace {
bool layoutsEqual(const AreaLayout& a, const AreaLayout& b) {
    return a.grid.cells == b.grid.cells && a.start == b.start && a.entrances == b.entrances && a.props == b.props && a.enemySpawns == b.enemySpawns &&
           a.torches == b.torches;
}
} // namespace

TEST_CASE("generator: outdoor areas (AndesiteSun.World.OutdoorGeneration)") {
    for (uint32_t seed = 1; seed <= 100; seed++) {
        const int cells = 16 + static_cast<int>(seed % 5);
        const AreaLayout a = generateOutdoor(seed, cells, 2, SpawnParams{});
        const AreaLayout b = generateOutdoor(seed, cells, 2, SpawnParams{});
        CAPTURE(seed);
        CHECK(layoutsEqual(a, b));
        CHECK(a.grid.isOpen(a.start));
        CHECK(isFullyConnected(a));
        REQUIRE(a.entrances.size() == 2);
        for (const Cell e : a.entrances) {
            CHECK(a.grid.isOpen(e));
            CHECK(!(e == a.start));
        }
        const int open = a.grid.countOpen();
        const int total = a.grid.width * a.grid.height;
        CHECK(open * 100 > total * 25);
        CHECK(open * 100 < total * 85);
    }
}

TEST_CASE("generator: dungeons (AndesiteSun.World.DungeonGeneration)") {
    for (uint32_t seed = 1; seed <= 100; seed++) {
        const int rooms = 6 + static_cast<int>(seed % 5);
        const AreaLayout a = generateDungeon(seed, rooms, SpawnParams{});
        const AreaLayout b = generateDungeon(seed, rooms, SpawnParams{});
        CAPTURE(seed);
        CHECK(layoutsEqual(a, b));
        CHECK(a.grid.isOpen(a.start));
        CHECK(isFullyConnected(a));
        CHECK(!a.enemySpawns.empty());
        CHECK(a.hasBossRoom);
        bool borderSolid = true;
        for (int i = 0; i < a.grid.width; i++)
            borderSolid = borderSolid && !a.grid.isOpen(i, 0) && !a.grid.isOpen(i, a.grid.height - 1) && !a.grid.isOpen(0, i) && !a.grid.isOpen(a.grid.width - 1, i);
        CHECK(borderSolid);
    }
}

TEST_CASE("world: layout, portals and reachability") {
    const GameData& d = atest::gameData();
    const World world(d, 1234);
    const World again(d, 1234);
    const World other(d, 4321);
    CHECK(world.hash() == again.hash());
    CHECK(world.hash() != other.hash());

    int expected = 1;
    for (const LevelDef& l : d.levels()) expected += 1 + l.dungeonCount;
    CHECK(world.regionCount() == expected);
    CHECK(world.portals().size() == static_cast<size_t>(2 * (expected - 1)));

    for (int slot = 0; slot < Config::MaxPlayers; slot++) CHECK(world.hub().circleFree(world.heroStart(slot), World::HeroRadius));

    for (const Region& r : world.regions()) {
        CAPTURE(r.displayName);
        CHECK(r.width <= Config::MaxRegionSize);
        CHECK(r.circleFree(r.arrival, World::HeroRadius));
        // Every portal in a region can be walked to from where travellers arrive.
        for (const Portal& p : world.portals()) {
            if (p.region != r.index) continue;
            const auto path = world.findPath(r.index, r.arrival, p.position);
            REQUIRE(!path.empty());
            const Point end = path.back();
            const int64_t dx = end.x - p.position.x, dy = end.y - p.position.y;
            CHECK(dx * dx + dy * dy < int64_t{World::PortalRadius + World::HeroRadius} * (World::PortalRadius + World::HeroRadius));
        }
        // Arrival points are clear of every portal trigger (no instant bounce back).
        for (const Portal& p : world.portals()) {
            if (p.region != r.index) continue;
            const int64_t dx = r.arrival.x - p.position.x, dy = r.arrival.y - p.position.y;
            CHECK(dx * dx + dy * dy > int64_t{World::PortalRadius + World::HeroRadius} * (World::PortalRadius + World::HeroRadius));
        }
    }
}

TEST_CASE_TEMPLATE("motion: walls stop and slide, blockers push out", S, bg::Fixed12, float) {
    using O = bg::ScalarOps<S>;
    using M = Motion<S>;
    Region r;
    r.layout.cellSize = 500;
    r.layout.grid.init(4, 4, 1);
    r.layout.grid.set(2, 1, 0); // a solid cell at [1000,1500) x [500,1000)
    r.width = r.height = 2000;
    // Walking east into the solid cell stops at its face.
    bg::Vec2<S> pos = M::toVec({800, 750});
    for (int i = 0; i < 40; i++) M::move(r, pos, {O::fromInt(10), O::fromInt(0)}, 40);
    CHECK(M::toPoint(pos).x == 960 - 1 + 1);
    // Walking diagonally into it slides along the face.
    pos = M::toVec({800, 600});
    for (int i = 0; i < 40; i++) M::move(r, pos, {O::fromInt(10), O::fromInt(10)}, 40);
    CHECK(M::toPoint(pos).x <= 960);
    CHECK(M::toPoint(pos).y > 900);
    // Blockers push out.
    r.blockers.push_back({{300, 300}, 50});
    r.indexBlockers();
    pos = M::toVec({310, 300});
    M::resolve(r, pos, 40);
    CHECK(M::toPoint(pos).x >= 389);
}
