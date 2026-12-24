// Combat: abilities, enemies and their AI, projectiles, the boss, death and respawn, region
// sleep. Most tests drive the simulation directly with hand-made commands; the last ones go
// through the full client/server session.
#include <doctest/doctest.h>

#include <cmath>
#include <vector>

#include "andesite/simulation.hpp"
#include "andesite/snapshot.hpp"
#include "harness.hpp"

using namespace andesite;

namespace {

/// A simulation with one hero standing at the arrival point of the first outdoor area, which
/// is emptied of its own enemies.
template <class S>
struct Arena {
    GameSimulation<S> sim{atest::gameData(), 1234};
    HeroCommand command{};
    int region = 1;
    Point at;
    int tick = 0;

    Arena() {
        sim.onPlayerJoined(0);
        sim.clearEnemies();
        at = sim.world().region(region).arrival;
        sim.teleport(0, region, at);
        command.travelSeq = sim.heroes()[0].motion.travelSeq;
    }

    void step(int ticks = 1) {
        for (int i = 0; i < ticks; i++) {
            const bg::PlayerInput<HeroCommand> input{0, command};
            sim.tick(++tick, std::span<const bg::PlayerInput<HeroCommand>>(&input, 1));
        }
    }

    void use(int slot, Point target, uint16_t enemy = 0) {
        command.abilitySeq++;
        command.ability = static_cast<uint8_t>(slot);
        command.targetX = static_cast<int16_t>(target.x);
        command.targetY = static_cast<int16_t>(target.y);
        command.targetEntity = static_cast<uint16_t>(enemy == 0 ? 0 : enemy + 1);
        step();
    }

    const HeroState<S>& hero() const { return sim.heroes()[0]; }
    const Enemy<S>* enemy(uint16_t id) const { return sim.findEnemy(id); }
    /// A free spot `dx` east of the hero (searching a little for open floor).
    Point free(int dx, int radius = 60) const {
        const Region& r = sim.world().region(region);
        for (int dy = 0; dy < 600; dy += 20)
            for (int sign : {1, -1}) {
                const Point p{at.x + dx, at.y + dy * sign};
                if (r.circleFree(p, radius) && r.segmentClear(at, p, 20)) return p;
            }
        return {at.x + dx, at.y};
    }
};

template <class S>
double health(const Enemy<S>& e) {
    return static_cast<double>(bg::ScalarOps<S>::toFloat(e.attr.health));
}
template <class S>
double heroHealth(const HeroState<S>& h) {
    return static_cast<double>(bg::ScalarOps<S>::toFloat(h.attr.health));
}

} // namespace

TEST_CASE_TEMPLATE("combat: the primary attack hits an enemy in reach and kills it", S, bg::Fixed12, float) {
    Arena<S> a;
    a.sim.setGodMode(0, true);
    const uint16_t id = a.sim.spawnEnemy("Husk", a.region, a.free(150));
    REQUIRE(id != 0);
    int kills = 0, killer = -1;
    a.sim.onTickCompleted = [&](int, const GameEvents& ev) {
        for (const EnemyKilled& k : ev.killed.all()) {
            kills++;
            killer = k.killer;
        }
    };
    const double before = health(*a.enemy(id));
    a.use(0, a.free(150), id);
    CHECK(health(*a.enemy(id)) < before);
    CHECK(a.hero().cooldowns[0] > 0);
    // Requests during the cooldown do nothing.
    const double afterOne = health(*a.enemy(id));
    a.use(0, a.free(150), id);
    CHECK(health(*a.enemy(id)) == doctest::Approx(afterOne));
    for (int i = 0; i < 20 && !a.enemy(id)->dead; i++) {
        a.step(40);
        a.use(0, atest::toPoint(*a.enemy(id)), id);
    }
    CHECK(a.enemy(id)->dead);
    CHECK(kills == 1);
    CHECK(killer == 0);
    // The corpse lingers, then goes.
    a.step(7 * Config::TicksPerSecond);
    CHECK(a.enemy(id) == nullptr);
}

TEST_CASE_TEMPLATE("combat: out of reach, or in town, nothing happens", S, bg::Fixed12, float) {
    Arena<S> a;
    a.sim.setGodMode(0, true);
    const uint16_t far = a.sim.spawnEnemy("Husk", a.region, a.free(900));
    REQUIRE(far != 0);
    const double before = health(*a.enemy(far));
    a.use(0, atest::toPoint(*a.enemy(far)), far);
    CHECK(health(*a.enemy(far)) == doctest::Approx(before));

    // In the hub (a safe zone) abilities are refused: no mana spent, no cooldown.
    a.sim.teleport(0, 0, a.sim.world().hub().arrival);
    a.command.travelSeq = a.hero().motion.travelSeq;
    const auto mana = a.hero().attr.mana;
    a.use(1, {3500, 3000});
    CHECK(a.hero().attr.mana == mana);
    CHECK(a.hero().cooldowns[1] == 0);
    CHECK(a.sim.projectiles().empty());
}

TEST_CASE_TEMPLATE("combat: firebolt costs mana, flies, and burns what it hits", S, bg::Fixed12, float) {
    Arena<S> a;
    a.sim.setGodMode(0, true);
    const Point spot = a.free(500, 80);
    const uint16_t id = a.sim.spawnEnemy("Brute", a.region, spot);
    REQUIRE(id != 0);
    const double before = health(*a.enemy(id));
    const auto mana = a.hero().attr.mana;
    a.use(1, spot);
    CHECK(a.hero().attr.mana < mana);
    REQUIRE(a.sim.projectiles().size() == 1);
    bool impact = false; // the hit leaves an effect the clients can draw
    for (int i = 0; i < 40; i++) {
        a.step();
        for (const Effect& e : a.sim.effects()) impact = impact || e.kind == EffectKind::Impact;
    }
    CHECK(a.sim.projectiles().empty());
    CHECK(health(*a.enemy(id)) < before);
    CHECK(impact);
}

TEST_CASE_TEMPLATE("combat: a firebolt stops at walls", S, bg::Fixed12, float) {
    Arena<S> a;
    a.sim.setGodMode(0, true);
    // Fire into every direction until one bolt dies early: some wall is always within 2 s of flight.
    int shortest = 1000;
    for (int dir = 0; dir < 8; dir++) {
        a.step(30);
        const int dx = (dir % 3 - 1) * 1000, dy = (dir / 3 - 1) * 1000;
        a.use(1, {a.at.x + (dx == 0 && dy == 0 ? 1000 : dx), a.at.y + dy});
        int life = 0;
        while (!a.sim.projectiles().empty() && life < 200) {
            a.step();
            life++;
        }
        shortest = std::min(shortest, life);
    }
    CHECK(shortest < CombatTuning::ProjectileLifeTicks);
}

TEST_CASE_TEMPLATE("combat: nova hits everything in its radius, heal restores life", S, bg::Fixed12, float) {
    Arena<S> a;
    a.sim.setGodMode(0, true);
    a.sim.setSkillRank(0, 2, 1); // learn Nova
    a.sim.setSkillRank(0, 1, 1); // learn Heal
    const uint16_t near = a.sim.spawnEnemy("Brute", a.region, a.free(300, 80));
    const uint16_t far = a.sim.spawnEnemy("Brute", a.region, a.free(1400, 80));
    REQUIRE(near != 0);
    REQUIRE(far != 0);
    const double nearBefore = health(*a.enemy(near)), farBefore = health(*a.enemy(far));
    a.use(3, a.at);
    CHECK(health(*a.enemy(near)) < nearBefore);
    CHECK(health(*a.enemy(far)) == doctest::Approx(farBefore));
    REQUIRE_FALSE(a.sim.effects().empty());
    CHECK(a.sim.effects().back().kind == EffectKind::Burst);

    a.sim.setGodMode(0, false);
    a.sim.hurtHero(0, 30);
    const double hurt = heroHealth(a.hero());
    a.use(2, a.at);
    CHECK(heroHealth(a.hero()) > hurt);
}

TEST_CASE_TEMPLATE("combat: unlearned skills are refused", S, bg::Fixed12, float) {
    Arena<S> a;
    const uint16_t near = a.sim.spawnEnemy("Brute", a.region, a.free(300, 80));
    const double before = health(*a.enemy(near));
    a.use(3, a.at); // Nova starts at rank 0
    CHECK(health(*a.enemy(near)) == doctest::Approx(before));
}

TEST_CASE_TEMPLATE("combat: melee enemies chase and hit, ranged ones shoot", S, bg::Fixed12, float) {
    Arena<S> a;
    const uint16_t husk = a.sim.spawnEnemy("Husk", a.region, a.free(600));
    REQUIRE(husk != 0);
    const double full = heroHealth(a.hero());
    a.step(8 * Config::TicksPerSecond);
    CHECK(heroHealth(a.hero()) < full);
    CHECK(atest::distance(atest::toPoint(*a.enemy(husk)), a.at) < 250);

    Arena<S> b;
    const uint16_t slinger = b.sim.spawnEnemy("Slinger", b.region, b.free(500));
    REQUIRE(slinger != 0);
    bool sawBolt = false;
    for (int i = 0; i < 6 * Config::TicksPerSecond; i++) {
        b.step();
        for (const auto& p : b.sim.projectiles()) sawBolt = sawBolt || p.team == Team::Enemies;
    }
    CHECK(sawBolt);
    CHECK(heroHealth(b.hero()) < full);
}

TEST_CASE_TEMPLATE("combat: a dead hero respawns in town with full life", S, bg::Fixed12, float) {
    Arena<S> a;
    int deaths = 0;
    a.sim.onTickCompleted = [&](int, const GameEvents& ev) { deaths += static_cast<int>(ev.heroDied.all().size()); };
    a.sim.hurtHero(0, 100000);
    CHECK_FALSE(a.hero().motion.alive);
    a.step();
    CHECK(deaths == 1);
    // Dead heroes don't walk.
    a.command.moveX = 1024;
    const auto pos = a.hero().motion.position;
    a.step(10);
    CHECK(a.hero().motion.position == pos);
    a.step(CombatTuning::RespawnTicks);
    CHECK(a.hero().motion.alive);
    CHECK(a.hero().motion.region == 0);
    CHECK(a.hero().attr.health == a.hero().attr.maxHealth);
}

TEST_CASE_TEMPLATE("combat: enemies sleep in regions without heroes", S, bg::Fixed12, float) {
    Arena<S> a;
    // Spawn a husk in the hero's region, then leave for the hub.
    const uint16_t id = a.sim.spawnEnemy("Husk", a.region, a.free(600));
    a.sim.teleport(0, 0, a.sim.world().hub().arrival);
    a.command.travelSeq = a.hero().motion.travelSeq;
    a.step(CombatTuning::RegionLingerTicks + 5);
    CHECK_FALSE(a.sim.regionAwake(a.region));
    const auto before = a.enemy(id)->position;
    a.step(120);
    CHECK(a.enemy(id)->position == before);
}

TEST_CASE("combat: spawning fills every level, packs stay on open floor, deterministically") {
    GameSimulation<bg::Fixed12> one(atest::gameData(), 777), two(atest::gameData(), 777);
    REQUIRE(one.enemies().size() == two.enemies().size());
    CHECK(one.enemies().size() > 50);
    for (size_t i = 0; i < one.enemies().size(); i++) {
        const auto& e = one.enemies()[i];
        CHECK(e.position == two.enemies()[i].position);
        CHECK(e.character == two.enemies()[i].character);
        CHECK(one.world().region(e.region).circleFree(Motion<bg::Fixed12>::toPoint(e.position), e.radius));
    }
    // Every area of every level has enemies, and exactly one boss waits in the last dungeon.
    std::vector<int> perRegion(static_cast<size_t>(one.world().regionCount()));
    int bosses = 0;
    for (const auto& e : one.enemies()) {
        perRegion[e.region]++;
        bosses += e.boss ? 1 : 0;
    }
    CHECK(perRegion[0] == 0);
    for (const Region& r : one.world().regions())
        if (r.levelIndex >= 0 && r.kind == RegionKind::Outdoor) CHECK(perRegion[static_cast<size_t>(r.index)] > 0);
    CHECK(bosses >= 1);
}

TEST_CASE_TEMPLATE("combat: killing the boss opens a portal home", S, bg::Fixed12, float) {
    GameSimulation<S> sim(atest::gameData(), 1234);
    sim.onPlayerJoined(0);
    const Enemy<S>* boss = nullptr;
    for (const auto& e : sim.enemies())
        if (e.boss) boss = &e;
    REQUIRE(boss != nullptr);
    const uint16_t id = boss->id;
    const int region = boss->region;
    CHECK(sim.townPortals().empty());
    sim.hurtEnemy(id, 100000, 0);
    CHECK(sim.findEnemy(id)->dead);
    REQUIRE(sim.townPortals().size() == 1);
    CHECK(sim.townPortals()[0].region == region);

    // Stepping into it leads to the hub.
    sim.teleport(0, region, sim.townPortals()[0].position);
    HeroCommand cmd{};
    cmd.travelSeq = sim.heroes()[0].motion.travelSeq;
    // Already inside on arrival: walk out and back in.
    for (int i = 0; i < 300 && sim.heroes()[0].motion.region != 0; i++) {
        cmd.moveX = static_cast<int16_t>((i / 60) % 2 == 0 ? 1024 : -1024);
        const bg::PlayerInput<HeroCommand> input{0, cmd};
        sim.tick(i + 1, std::span<const bg::PlayerInput<HeroCommand>>(&input, 1));
    }
    CHECK(sim.heroes()[0].motion.region == 0);
}

TEST_CASE_TEMPLATE("combat: the boss charges, summons and throws heroes aside", S, bg::Fixed12, float) {
    GameSimulation<S> sim(atest::gameData(), 1234);
    sim.onPlayerJoined(0);
    const Enemy<S>* boss = nullptr;
    for (const auto& e : sim.enemies())
        if (e.boss) boss = &e;
    REQUIRE(boss != nullptr);
    const uint16_t id = boss->id;
    const int region = boss->region;
    const Region& r = sim.world().region(region);
    // Stand well away in the boss room, in sight, so both the summon and the charge come.
    const Point bossAt = Motion<S>::toPoint(boss->position);
    Point stand = bossAt;
    for (int d = 1000; d >= 500; d -= 50) {
        for (int k = 0; k < 16; k++) {
            const double ang = k * 3.14159265 / 8;
            const Point p{bossAt.x + static_cast<int>(d * std::cos(ang)), bossAt.y + static_cast<int>(d * std::sin(ang))};
            if (r.circleFree(p, 60) && r.segmentClear(bossAt, p, 60)) {
                stand = p;
                d = 0;
                break;
            }
        }
    }
    REQUIRE_FALSE(stand == bossAt);
    sim.teleport(0, region, stand);
    HeroCommand cmd{};
    cmd.travelSeq = sim.heroes()[0].motion.travelSeq;
    bool summoned = false, telegraph = false, thrown = false, charged = false;
    for (int i = 0; i < 20 * Config::TicksPerSecond; i++) {
        const bg::PlayerInput<HeroCommand> input{0, cmd};
        sim.tick(i + 1, std::span<const bg::PlayerInput<HeroCommand>>(&input, 1));
        for (const auto& e : sim.enemies()) summoned = summoned || e.summoned;
        for (const auto& f : sim.effects()) telegraph = telegraph || f.kind == EffectKind::Telegraph;
        const Enemy<S>* b = sim.findEnemy(id);
        charged = charged || (b != nullptr && b->phase == BossPhase::Charging);
        const auto& hero = sim.heroes()[0];
        thrown = thrown || !(hero.motion.push == bg::Vec2<S>{});
        if (!hero.motion.alive) break;
    }
    CHECK(summoned);
    CHECK(telegraph);
    CHECK(charged);
    CHECK(thrown);
}

TEST_CASE("combat: mitigation and rank scaling") {
    using S = bg::Fixed12;
    using O = bg::ScalarOps<S>;
    CHECK(O::toFloat(mitigate<S>(O::fromInt(100), O::fromInt(100), O::fromInt(100))) == doctest::Approx(50).epsilon(0.01));
    CHECK(O::toFloat(mitigate<S>(O::fromInt(100), S{}, O::fromInt(100))) == doctest::Approx(100));
    CHECK(O::toFloat(rankScale<S>(pct(10), 1)) == doctest::Approx(1));
    CHECK(O::toFloat(rankScale<S>(pct(10), 5)) == doctest::Approx(1.4).epsilon(0.01));
    CHECK(wireAmount<S>(O::ratio(1, 3)) == 1);
    CHECK(wireAmount<S>(S{}) == 0);
    CHECK(wireAmount<S>(O::fromInt(12)) == 12);
}

TEST_CASE("combat: snapshots carry enemies, projectiles, effects and the HUD state") {
    Snapshot s;
    s.heroes[1].connected = true;
    s.heroes[1].health = 77;
    s.heroes[1].action = Action::Cast;
    s.self.cooldownTicks = {1, 2, 3, 4};
    s.self.skillRanks = {1, 0, 3};
    s.enemies.push_back({9, 3, false, true, true, 160, -32, 1000, 50, 900, Action::Charge, 4});
    s.projectiles.push_back({10, 1, 2, 5, 6, 1024, -1});
    s.effects.push_back({11, EffectKind::Telegraph, 5, 7, 8, 260, 1400, 0, 1024, 3, 54});
    s.townPortals.push_back({4, 100, 200});
    std::vector<uint8_t> buffer(4096);
    const size_t n = writeSnapshot(s, buffer);
    REQUIRE(n > 0);
    Snapshot back;
    REQUIRE(readSnapshot(std::span<const uint8_t>(buffer.data(), n), back));
    CHECK(back.heroes[1] == s.heroes[1]);
    CHECK(back.self.cooldownTicks[3] == 4);
    CHECK(back.self.skillRanks[2] == 3);
    REQUIRE(back.enemies.size() == 1);
    CHECK(back.enemies[0].boss);
    CHECK(back.enemies[0].action == Action::Charge);
    CHECK(back.enemies[0].maxHealth == 900);
    CHECK(back.projectiles[0].dirY == -1);
    CHECK(back.effects[0].length == 1400);
    CHECK(back.townPortals[0].y == 200);
}

TEST_CASE_TEMPLATE("session: clicking an enemy walks up to it and attacks", S, bg::Fixed12, float) {
    atest::Session<S> session(1, bg::NetworkConditions{20});
    session.run(300);
    auto& sim = session.sim();
    sim.clearEnemies();
    sim.setGodMode(0, true);
    const int region = 1;
    const Point arrival = sim.world().region(region).arrival;
    sim.teleport(0, region, arrival);
    session.run(200);
    Point spot{arrival.x + 500, arrival.y};
    for (int dy = 0; dy < 600; dy += 20)
        if (sim.world().region(region).circleFree({arrival.x + 500, arrival.y + dy}, 80)) {
            spot = {arrival.x + 500, arrival.y + dy};
            break;
        }
    const uint16_t id = sim.spawnEnemy("Brute", region, spot);
    REQUIRE(id != 0);
    session.run(60);
    const double before = health(*sim.findEnemy(id));
    auto& client = session.client(0);
    client.input.hold(atest::toPoint(*sim.findEnemy(id)));
    REQUIRE(session.runUntil([&] { return sim.findEnemy(id) == nullptr || health(*sim.findEnemy(id)) < before; }, 8000));
    client.input.release();
    session.run(200);
    // Prediction never diverged: the client agrees with the server once all is acked.
    CHECK(client.game.localHero().position == sim.heroes()[0].motion.position);
}

TEST_CASE_TEMPLATE("session: right click casts the selected skill; hotkeys change it", S, bg::Fixed12, float) {
    atest::Session<S> session(1);
    session.run(300);
    auto& sim = session.sim();
    sim.clearEnemies();
    sim.setGodMode(0, true);
    const Point arrival = sim.world().region(1).arrival;
    sim.teleport(0, 1, arrival);
    session.run(200);
    auto& client = session.client(0);
    int casts = 0;
    sim.onTickCompleted = [&](int, const GameEvents& ev) { casts += static_cast<int>(ev.abilities.all().size()); };
    const auto mana = sim.heroes()[0].attr.mana;
    client.input.holdRight({arrival.x + 400, arrival.y});
    session.run(1000);
    client.input.releaseRight();
    session.run(300);
    const int castsWhileHeld = casts;
    session.run(1000);
    CHECK(casts == castsWhileHeld); // released: no more
    CHECK(casts >= 2); // held: repeats as the cooldown allows
    CHECK(sim.heroes()[0].attr.mana < mana);
    CHECK(client.controller.selectedSkill() == 0);
    client.input.press(bg::Key::F3);
    session.run(50);
    CHECK(client.controller.selectedSkill() == 2);
}

TEST_CASE("combat: areas start calm, with enemies a short walk from the arrival") {
    GameSimulation<bg::Fixed12> sim(atest::gameData(), 20240611);
    for (const Region& r : sim.world().regions()) {
        if (r.kind != RegionKind::Outdoor) continue;
        double nearest = 1e9;
        int count = 0;
        for (const auto& e : sim.enemies())
            if (e.region == r.index) {
                nearest = std::min(nearest, atest::distance(atest::toPoint(e), r.arrival));
                count++;
            }
        MESSAGE(r.displayName << ": " << count << " enemies, nearest " << nearest);
        CHECK(count > 0);
        CHECK(nearest > 600);
    }
}
