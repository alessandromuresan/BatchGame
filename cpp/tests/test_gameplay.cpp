// Every gameplay test runs twice: once on the fixed-point simulation the game ships with,
// once on a float instantiation of the same template.
#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <sstream>

#include "harness.hpp"

using bg::Fixed12;
using shooter::Config;

#define SCALARS Fixed12, float

namespace {
template <class S>
float toFloat(S v) { return bg::ScalarOps<S>::toFloat(v); }
} // namespace

TEST_CASE_TEMPLATE("clients connect and get distinct player ids", S, SCALARS) {
    test::Session<S> session(3);
    session.run(200);

    std::vector<int> ids;
    for (auto& c : session.clients) {
        CHECK(c->client.state() == bg::ConnectionState::Connected);
        ids.push_back(c->client.playerId());
        REQUIRE(c->game.latest() != nullptr);
        CHECK(c->game.latest()->players().size() == 3);
    }
    std::sort(ids.begin(), ids.end());
    CHECK(ids == std::vector<int>{0, 1, 2});
    CHECK(session.server.server.playerCount() == 3);
}

TEST_CASE_TEMPLATE("the server moves the player from commands alone", S, SCALARS) {
    test::Session<S> session(1);
    session.run(200);
    auto& client = session.client(0);
    const auto id = static_cast<size_t>(client.client.playerId());
    const float startX = toFloat(session.sim().players()[id].position.x);

    // Head toward the far side so the wall never stops us.
    const auto key = startX < Config::WorldWidth / 2.0f ? bg::Key::D : bg::Key::A;
    client.input.press(key);
    session.run(500);
    client.input.release(key);
    session.run(300);

    const float moved = std::abs(toFloat(session.sim().players()[id].position.x) - startX);
    CHECK(moved == doctest::Approx(Config::PlayerSpeed * 0.5f).epsilon(0.07));
}

TEST_CASE_TEMPLATE("prediction moves immediately and converges bit-exactly on the server", S, SCALARS) {
    test::Session<S> session(1, 60);
    session.run(500);
    auto& client = session.client(0);
    const auto id = static_cast<size_t>(client.client.playerId());
    REQUIRE(client.game.hasPrediction());

    const auto before = client.game.predictedPosition();
    const auto serverBefore = client.game.latest()->players()[0].position;
    const auto key = toFloat(before.x) < Config::WorldWidth / 2.0f ? bg::Key::D : bg::Key::A;

    client.input.press(key);
    session.run(40); // less than the one-way latency: the server cannot know yet

    CHECK_FALSE(client.game.predictedPosition() == before);          // the local player already moved
    CHECK(client.game.latest()->players()[0].position == serverBefore); // the authoritative view did not

    session.run(400);
    client.input.release(key);
    session.run(600);

    // Same code, snapped positions: once acks catch up, prediction equals the server state exactly.
    CHECK(client.game.predictedPosition() == session.sim().players()[id].position);
}

TEST_CASE_TEMPLATE("shooting a player kills them and scores", S, SCALARS) {
    test::Session<S> session(2, 0, nullptr, test::seedWithClearShot<S>());
    session.run(200);
    const int shooterId = session.client(0).client.playerId();
    const int targetId = session.client(1).client.playerId();

    session.aimAndFire(session.client(0), targetId);
    session.run(3000);

    CHECK(session.sim().players()[static_cast<size_t>(shooterId)].score >= 1);
    CHECK(session.sim().players()[static_cast<size_t>(targetId)].deaths >= 1);
}

TEST_CASE_TEMPLATE("a server journal replays to an identical state", S, SCALARS) {
    std::stringstream journal;
    const uint32_t seed = test::seedWithClearShot<S>(); // the seed is server configuration, not journaled input
    test::Session<S> session(3, 30, &journal, seed);
    session.run(300);
    session.aimAndFire(session.client(0), session.client(1).client.playerId());
    session.client(2).input.press(bg::Key::W);
    session.client(2).input.press(bg::Key::MouseLeft);
    session.run(4000);

    const auto& live = session.sim();
    REQUIRE(live.players()[static_cast<size_t>(session.client(0).client.playerId())].score >= 1); // something happened

    // A fresh server, fed only the journal, its output discarded.
    std::stringstream recording(journal.str());
    bg::ReplayEventSource source(recording);
    test::TestServer<S> replay(source, bg::NullPacketSender::instance(), seed);
    while (replay.step()) {
    }

    CHECK(replay.simulation.currentTick() == live.currentTick());
    CHECK(replay.simulation.stateHash() == live.stateHash());
}

TEST_CASE_TEMPLATE("the server sanitizes commands a client could not legitimately send", S, SCALARS) {
    shooter::ShooterSimulation<S> sim;
    shooter::ShooterCommand bad;
    bad.moveX = -128;
    bad.aimX = -500;
    bad.aimY = 32767;
    bad.buttons = 0xFF;
    const auto clean = sim.sanitize(bad);

    CHECK(clean.moveX == -127);
    CHECK(clean.aimX == 0);
    CHECK(clean.aimY == Config::WorldHeight);
    CHECK(clean.buttons == shooter::buttons::Fire);
}
