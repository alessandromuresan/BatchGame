#pragma once
// A whole session in one process: a server and N clients over a loopback network with one
// manual clock and scripted input. Templated on the simulation scalar like the game itself.
#include <functional>
#include <memory>
#include <ostream>
#include <vector>

#include "bg/client.hpp"
#include "bg/input.hpp"
#include "bg/net.hpp"
#include "bg/server.hpp"
#include "shooter/client_game.hpp"
#include "shooter/mapper.hpp"
#include "shooter/simulation.hpp"

namespace test {

class ManualClock final : public bg::IClock {
public:
    uint32_t now = 1000;
    uint32_t nowMs() override { return now; }
};

/// Scripted input device: queued key and pointer changes appear in the next frame.
class ScriptedInput final : public bg::IEventProducer {
public:
    std::function<void(bg::FrameEventBuffer&, uint32_t)> everyFrame;

    void press(bg::Key key) { pending_.push_back([key](auto& f, uint32_t t) { bg::pushKey(f, t, key, true); }); }
    void release(bg::Key key) { pending_.push_back([key](auto& f, uint32_t t) { bg::pushKey(f, t, key, false); }); }
    void pointAt(int x, int y) { pending_.push_back([x, y](auto& f, uint32_t t) { bg::pushPointer(f, t, x, y); }); }

    void poll(bg::FrameEventBuffer& frame, uint32_t now) override {
        for (auto& action : pending_) action(frame, now);
        pending_.clear();
        if (everyFrame) everyFrame(frame, now);
    }

private:
    std::vector<std::function<void(bg::FrameEventBuffer&, uint32_t)>> pending_;
};

template <bg::SimScalar S>
class TestServer {
public:
    TestServer(bg::IEventSource& source, bg::IPacketSender& sender, uint32_t seed = 0x5EED1234u)
        : simulation(seed), server(sender, simulation), source_(source) {}

    bool step() {
        frame_.reset();
        if (!source_.fillFrame(frame_)) return false;
        server.processFrame(frame_);
        return true;
    }

    shooter::ShooterSimulation<S> simulation;
    bg::GameServer<shooter::ShooterCommand> server;

private:
    bg::IEventSource& source_;
    bg::FrameEventBuffer frame_{1024, 256 * 1024};
};

template <bg::SimScalar S>
class TestClient {
public:
    TestClient(bg::IClock& clock, bg::ITransport& transport)
        : source_(clock, {&input, &transport}), client(transport, mapper_, game, shooter::Config::TicksPerSecond) {}

    void step() {
        frame_.reset();
        source_.fillFrame(frame_);
        client.processFrame(frame_);
    }

    ScriptedInput input;
    shooter::ShooterClientGame<S> game;

private:
    shooter::ShooterCommandMapper mapper_;
    bg::LiveEventSource source_;
    bg::FrameEventBuffer frame_;

public:
    bg::GameClient<shooter::ShooterCommand> client;
};

/// A simulation seed under which the first two players to join spawn in each other's line of
/// fire and within bullet range: fight tests choose their arena instead of hoping for one.
template <bg::SimScalar S>
uint32_t seedWithClearShot() {
    using O = bg::ScalarOps<S>;
    const S range = O::fromInt(shooter::Config::BulletSpeed * shooter::Config::BulletLifetimeTicks / shooter::Config::TicksPerSecond / 2);
    for (uint32_t seed = 1;; seed++) {
        shooter::ShooterSimulation<S> sim(seed);
        sim.onPlayerJoined(0);
        sim.onPlayerJoined(1);
        const auto a = sim.players()[0].position, b = sim.players()[1].position;
        if (shooter::lineOfSight(a, b, shooter::Config::BulletRadius + 2) && bg::distanceSquared(a, b) < O::mulWide(range, range))
            return seed;
    }
}

template <bg::SimScalar S>
class Session {
public:
    explicit Session(int clientCount, uint32_t latencyMs = 0, std::ostream* serverJournal = nullptr, uint32_t seed = 0x5EED1234u)
        : Session(clientCount, bg::NetworkConditions{latencyMs}, serverJournal, seed) {}

    Session(int clientCount, const bg::NetworkConditions& conditions, std::ostream* serverJournal = nullptr, uint32_t seed = 0x5EED1234u)
        : network_(clock, conditions), serverSource_(clock, {&network_.server()}, serverJournal), server(serverSource_, network_.server(), seed) {
        for (int i = 0; i < clientCount; i++) clients.push_back(std::make_unique<TestClient<S>>(clock, network_.createClient()));
    }

    /// Advance by `ms` in frames of `frameMs` (deliberately not a multiple of the 16.67 ms tick).
    void run(uint32_t ms, uint32_t frameMs = 7) {
        for (uint32_t elapsed = 0; elapsed < ms; elapsed += frameMs) {
            clock.now += frameMs;
            server.step();
            for (auto& c : clients) c->step();
        }
    }

    const shooter::ShooterSimulation<S>& sim() const { return server.simulation; }
    TestClient<S>& client(size_t i) { return *clients[i]; }

    /// Make `shooter` hold fire and keep aiming at wherever `targetId` currently is.
    void aimAndFire(TestClient<S>& shooterClient, int targetId) {
        using O = bg::ScalarOps<S>;
        shooterClient.input.press(bg::Key::MouseLeft);
        shooterClient.input.everyFrame = [this, targetId](bg::FrameEventBuffer& frame, uint32_t now) {
            const auto& p = sim().players()[static_cast<size_t>(targetId)].position;
            bg::pushPointer(frame, now, O::toQuarter(p.x) / 4, O::toQuarter(p.y) / 4);
        };
    }

    ManualClock clock;

private:
    bg::LoopbackNetwork network_;
    bg::LiveEventSource serverSource_;

public:
    TestServer<S> server;
    std::vector<std::unique_ptr<TestClient<S>>> clients;
};

} // namespace test
