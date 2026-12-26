#pragma once
// A whole Andesite session in one process: server and clients over the loopback network, a
// manual clock, scripted pointer input in region-local world units (DirectPicker).
#include <cmath>
#include <functional>
#include <type_traits>
#include <memory>
#include <ostream>
#include <vector>

#include "andesite/client_game.hpp"
#include "andesite/controller.hpp"
#include "andesite/simulation.hpp"
#include "bg/client.hpp"
#include "bg/input.hpp"
#include "bg/net.hpp"
#include "bg/server.hpp"

#ifndef ANDESITE_DATA_DIR
#define ANDESITE_DATA_DIR "andesite/data"
#endif

namespace atest {

inline const andesite::GameData& gameData() {
    static const andesite::GameData data = [] {
        andesite::GameData d;
        const bg::Error e = andesite::GameData::load(ANDESITE_DATA_DIR, &d);
        BG_ASSERT(e == bg::Error::None, "the game data loads");
        return d;
    }();
    return data;
}

template <class E>
andesite::Point toPoint(const E& entity) {
    using S = std::remove_cvref_t<decltype(entity.position.x)>;
    return andesite::Motion<S>::toPoint(entity.position);
}
inline double distance(andesite::Point a, andesite::Point b) {
    const double dx = a.x - b.x, dy = a.y - b.y;
    return std::sqrt(dx * dx + dy * dy);
}

class ManualClock final : public bg::IClock {
public:
    uint32_t now = 1000;
    uint32_t nowMs() override { return now; }
};

class ScriptedInput final : public bg::IEventProducer {
public:
    void click(andesite::Point p) {
        pending_.push_back([p](auto& f, uint32_t t) {
            bg::pushPointer(f, t, p.x, p.y);
            bg::pushKey(f, t, bg::Key::MouseLeft, true);
        });
        pending_.push_back([](auto& f, uint32_t t) { bg::pushKey(f, t, bg::Key::MouseLeft, false); });
    }
    void hold(andesite::Point p) {
        pending_.push_back([p](auto& f, uint32_t t) {
            bg::pushPointer(f, t, p.x, p.y);
            bg::pushKey(f, t, bg::Key::MouseLeft, true);
        });
    }
    void pointAt(andesite::Point p) {
        pending_.push_back([p](auto& f, uint32_t t) { bg::pushPointer(f, t, p.x, p.y); });
    }
    void holdRight(andesite::Point p) {
        pending_.push_back([p](auto& f, uint32_t t) {
            bg::pushPointer(f, t, p.x, p.y);
            bg::pushKey(f, t, bg::Key::MouseRight, true);
        });
    }
    void releaseRight() {
        pending_.push_back([](auto& f, uint32_t t) { bg::pushKey(f, t, bg::Key::MouseRight, false); });
    }
    void press(bg::Key key) {
        pending_.push_back([key](auto& f, uint32_t t) { bg::pushKey(f, t, key, true); });
        pending_.push_back([key](auto& f, uint32_t t) { bg::pushKey(f, t, key, false); });
    }
    void release() {
        pending_.push_back([](auto& f, uint32_t t) { bg::pushKey(f, t, bg::Key::MouseLeft, false); });
    }

    /// One queued action per frame, so a press and its release land in different frames.
    void poll(bg::FrameEventBuffer& frame, uint32_t now) override {
        if (pending_.empty()) return;
        pending_.front()(frame, now);
        pending_.erase(pending_.begin());
    }

private:
    std::vector<std::function<void(bg::FrameEventBuffer&, uint32_t)>> pending_;
};

template <bg::SimScalar S>
class TestServer {
public:
    TestServer(bg::IEventSource& source, bg::IPacketSender& sender, uint32_t seed)
        : simulation(gameData(), seed), server(sender, simulation), source_(source) {}

    bool step() {
        frame_.reset();
        if (!source_.fillFrame(frame_)) return false;
        server.processFrame(frame_);
        return true;
    }

    andesite::GameSimulation<S> simulation;
    bg::GameServer<andesite::HeroCommand> server;

private:
    bg::IEventSource& source_;
    bg::FrameEventBuffer frame_{1024, 256 * 1024};
};

template <bg::SimScalar S>
class TestClient {
public:
    TestClient(bg::IClock& clock, bg::ITransport& transport)
        : game(gameData()), controller(game, picker_), source_(clock, {&input, &transport}),
          client(transport, controller, game, andesite::Config::TicksPerSecond) {}

    void step() {
        frame_.reset();
        source_.fillFrame(frame_);
        client.processFrame(frame_);
        for (const auto& m : game.takeOutgoing()) client.sendMessage(m);
    }

    ScriptedInput input;
    andesite::ClientGame<S> game;

private:
    andesite::DirectPicker picker_;

public:
    andesite::HeroController<S> controller;

private:
    bg::LiveEventSource source_;
    bg::FrameEventBuffer frame_;

public:
    bg::GameClient<andesite::HeroCommand> client;
};

template <bg::SimScalar S>
class Session {
public:
    Session(int clientCount, const bg::NetworkConditions& conditions = {}, std::ostream* serverJournal = nullptr, uint32_t seed = 1234)
        : network_(clock, conditions), serverSource_(clock, {&network_.server()}, serverJournal), server(serverSource_, network_.server(), seed) {
        for (int i = 0; i < clientCount; i++) clients.push_back(std::make_unique<TestClient<S>>(clock, network_.createClient()));
    }

    void run(uint32_t ms, uint32_t frameMs = 7) {
        for (uint32_t elapsed = 0; elapsed < ms; elapsed += frameMs) {
            clock.now += frameMs;
            server.step();
            for (auto& c : clients) c->step();
        }
    }

    /// Runs until `done` or `ms` pass. Returns whether `done` became true.
    bool runUntil(const std::function<bool()>& done, uint32_t ms, uint32_t frameMs = 7) {
        for (uint32_t elapsed = 0; elapsed < ms; elapsed += frameMs) {
            clock.now += frameMs;
            server.step();
            for (auto& c : clients) c->step();
            if (done()) return true;
        }
        return false;
    }

    const andesite::GameSimulation<S>& sim() const { return server.simulation; }
    andesite::GameSimulation<S>& sim() { return server.simulation; }
    TestClient<S>& client(size_t i) { return *clients[i]; }

    ManualClock clock;

private:
    bg::LoopbackNetwork network_;
    bg::LiveEventSource serverSource_;

public:
    TestServer<S> server;
    std::vector<std::unique_ptr<TestClient<S>>> clients;
};

} // namespace atest
