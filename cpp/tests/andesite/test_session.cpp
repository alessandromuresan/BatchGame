// Andesite over the (loopback) network: welcome and world building, click-to-move with
// prediction, portals and travel, replays.
#include <doctest/doctest.h>

#include <sstream>

#include "harness.hpp"

using namespace andesite;

namespace {

template <bg::SimScalar S>
int64_t distSqToPoint(const bg::Vec2<S>& v, Point p) {
    const Point at = Motion<S>::toPoint(v);
    const int64_t dx = at.x - p.x, dy = at.y - p.y;
    return dx * dx + dy * dy;
}

const Portal& hubPortalTo(const World& world, int level) {
    for (const Portal& p : world.portals())
        if (p.region == 0 && world.region(p.destRegion).levelIndex == level) return p;
    throw std::logic_error("no hub portal");
}

} // namespace

TEST_CASE_TEMPLATE("session: clients build the server's world from the welcome", S, bg::Fixed12, float) {
    atest::Session<S> session(2);
    session.run(500);
    for (auto& c : session.clients) {
        REQUIRE(c->game.world() != nullptr);
        CHECK(c->game.world()->hash() == session.sim().world().hash());
        CHECK(!c->game.dataMismatch());
        CHECK(c->game.hasPrediction());
    }
    CHECK(session.sim().heroes()[0].motion.connected);
    CHECK(session.sim().heroes()[1].motion.connected);
    CHECK(session.sim().heroes()[0].look != session.sim().heroes()[1].look);
}

TEST_CASE_TEMPLATE("session: click to move, prediction agrees with the server", S, bg::Fixed12, float) {
    atest::Session<S> session(1, bg::NetworkConditions{40});
    session.run(500);
    auto& client = session.client(0);
    const World& world = session.sim().world();
    const Point start = world.heroStart(0);
    const Point target{start.x - 900, start.y + 300};
    REQUIRE(world.hub().circleFree(target, World::HeroRadius));

    client.input.click(target);
    const bool arrived = session.runUntil([&] { return distSqToPoint(session.sim().heroes()[0].motion.position, target) < 45 * 45; }, 6000);
    CHECK(arrived);
    session.run(500); // settle: no more input in flight
    CHECK_FALSE(client.controller.walking());
    const auto& server = session.sim().heroes()[0].motion;
    CHECK(client.game.localHero().position == server.position);
    CHECK(client.game.localHero().region == server.region);
}

TEST_CASE_TEMPLATE("session: walking through a hub portal travels to the level", S, bg::Fixed12, float) {
    atest::Session<S> session(1, bg::NetworkConditions{30});
    session.run(400);
    const World& world = session.sim().world();
    const Portal& portal = hubPortalTo(world, 0);
    auto& client = session.client(0);
    const int seqBefore = session.sim().heroes()[0].motion.travelSeq;

    client.input.click(portal.position);
    const bool traveled = session.runUntil([&] { return session.sim().heroes()[0].motion.region == portal.destRegion; }, 10000);
    REQUIRE(traveled);
    const auto& hero = session.sim().heroes()[0].motion;
    CHECK(hero.travelSeq == seqBefore + 1);
    CHECK(distSqToPoint(hero.position, world.region(portal.destRegion).arrival) < 20 * 20);

    // The client follows, and keeps predicting in the new region.
    session.run(500);
    CHECK(client.game.localHero().region == portal.destRegion);
    CHECK(client.game.localHero().position == hero.position);
    CHECK_FALSE(client.controller.walking());

    // Walking back through the return portal lands at the hub arrival point.
    const Portal* home = nullptr;
    for (const Portal& p : world.portals())
        if (p.region == portal.destRegion && p.destRegion == 0) home = &p;
    REQUIRE(home != nullptr);
    client.input.click(home->position);
    REQUIRE(session.runUntil([&] { return session.sim().heroes()[0].motion.region == 0; }, 10000));
    CHECK(distSqToPoint(session.sim().heroes()[0].motion.position, world.hub().arrival) < 20 * 20);
}

TEST_CASE_TEMPLATE("session: holding the button keeps walking toward the cursor", S, bg::Fixed12, float) {
    atest::Session<S> session(1);
    session.run(400);
    auto& client = session.client(0);
    const Point start = session.sim().world().heroStart(0);
    client.input.hold({start.x + 600, start.y});
    session.run(300);
    client.input.pointAt({start.x, start.y + 700});
    session.run(1500);
    client.input.release();
    session.run(1500);
    const Point at = Motion<S>::toPoint(session.sim().heroes()[0].motion.position);
    // It turned with the cursor: ended up toward +y, not +x.
    CHECK(at.y > start.y + 400);
    CHECK_FALSE(client.controller.walking());
}

TEST_CASE("session: a journaled server replays to the same state") {
    using S = bg::Fixed12;
    std::stringstream journal;
    uint64_t liveHash = 0;
    {
        atest::Session<S> session(2, bg::NetworkConditions{25, 10, 5, 2}, &journal, 99);
        session.run(400);
        const Portal& portal = hubPortalTo(session.sim().world(), 1);
        session.client(0).input.click(portal.position);
        session.client(1).input.hold({1500, 2000});
        session.run(6000);
        liveHash = session.sim().stateHash();
        const auto id = static_cast<size_t>(session.client(0).game.localPlayerId());
        CHECK(session.sim().heroes()[id].motion.region == portal.destRegion);
    }
    std::stringstream recording(journal.str());
    bg::ReplayEventSource source(recording);
    atest::TestServer<S> replay(source, bg::NullPacketSender::instance(), 99);
    while (replay.step()) {
    }
    CHECK(replay.simulation.stateHash() == liveHash);
}
