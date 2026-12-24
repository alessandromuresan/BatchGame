#pragma once
#include <chrono>
#include <cstdio>
#include <iostream>
#include <optional>
#include <string>
#include <thread>

#include "bg/client.hpp"
#include "bg/input.hpp"
#include "bg/server.hpp"
#include "bg/sdl/sdl_platform.hpp"
#include "shooter/client_game.hpp"
#include "shooter/mapper.hpp"
#include "shooter/simulation.hpp"

namespace app {

/// One server: ledger -> generic server -> shooter simulation.
template <bg::SimScalar S>
class ServerMachine {
public:
    ServerMachine(bg::IEventSource& source, bg::IPacketSender& sender, bool verbose) : server(sender, simulation), source_(source) {
        if (!verbose) return;
        server.log = [](const std::string& message) { std::cout << "[server] " << message << "\n"; };
        simulation.onTickCompleted = [](int tick, const shooter::ShooterEvents& events) {
            for (const auto& kill : events.kills.all())
                std::cout << "[server] tick " << tick << ": player " << kill.killer << " fragged player " << kill.victim << "\n";
        };
    }

    bool step() {
        frame_.reset();
        if (!source_.fillFrame(frame_)) return false;
        server.processFrame(frame_);
        return true;
    }

    std::string summary() const {
        char hash[17];
        std::snprintf(hash, sizeof hash, "%016llX", static_cast<unsigned long long>(simulation.stateHash()));
        return "ticks=" + std::to_string(server.currentTick()) + " players=" + std::to_string(server.playerCount()) + " hash=" + hash;
    }

    shooter::ShooterSimulation<S> simulation;
    bg::GameServer<shooter::ShooterCommand> server;

private:
    bg::FrameEventBuffer frame_{1024, 256 * 1024};
    bg::IEventSource& source_;
};

/// One client: ledger -> mapper -> generic client -> shooter client game -> (optional) window.
/// Human clients, bots and replays differ only in the producers and sender they are given.
template <bg::SimScalar S>
class ClientMachine {
public:
    ClientMachine(shooter::ShooterClientGame<S>& game, bg::IClock& clock, bg::IEventSource& source, bg::IPacketSender& sender,
                  bg::sdl::SdlPlatform* window, bool replay)
        : game_(game), client_(sender, mapper_, game, shooter::Config::TicksPerSecond), clock_(clock), source_(source),
          window_(window), replay_(replay) {}

    ~ClientMachine() { client_.disconnect(); }
    ClientMachine(const ClientMachine&) = delete;
    ClientMachine& operator=(const ClientMachine&) = delete;

    const bg::GameClient<shooter::ShooterCommand>& client() const { return client_; }

    /// Runs one frame. Returns false when the client should stop.
    bool step() {
        frame_.reset();
        if (!source_.fillFrame(frame_)) return false;
        bool quit = wantsToQuit(frame_);

        if (replay_) {
            // The window still needs pumping during a replay, but those events are not part of the recording.
            if (window_ != nullptr) {
                windowEvents_.reset();
                window_->poll(windowEvents_, 0);
                quit = quit || wantsToQuit(windowEvents_);
            }
            paceToRecording(frame_.frameTime());
        }

        client_.processFrame(frame_);
        if (window_ != nullptr) game_.render(*window_, frame_.frameTime());
        return !quit && client_.state() != bg::ConnectionState::Rejected;
    }

private:
    static bool wantsToQuit(const bg::FrameEventBuffer& frame) {
        for (const bg::Event& e : frame.events()) {
            if (e.type == bg::EventType::Quit) return true;
            if (e.type == bg::EventType::Key) {
                const auto key = bg::asKey(e);
                if (key.key == bg::Key::Escape && key.down) return true;
            }
        }
        return false;
    }

    void paceToRecording(uint32_t recordedTime) {
        if (!replayRealStart_) {
            replayRealStart_ = clock_.nowMs();
            replayRecordedStart_ = recordedTime;
        }
        const uint32_t target = recordedTime - replayRecordedStart_;
        while (clock_.nowMs() - *replayRealStart_ < target) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    shooter::ShooterClientGame<S>& game_;
    shooter::ShooterCommandMapper mapper_;
    bg::GameClient<shooter::ShooterCommand> client_;
    bg::IClock& clock_;
    bg::IEventSource& source_;
    bg::sdl::SdlPlatform* window_;
    bool replay_;
    bg::FrameEventBuffer frame_;
    bg::FrameEventBuffer windowEvents_{64, 1024};
    std::optional<uint32_t> replayRealStart_;
    uint32_t replayRecordedStart_ = 0;
};

} // namespace app
