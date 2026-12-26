#pragma once
// A solo game without a server: the simulation runs right here and is called directly. No
// packets, no prediction, no second copy of the world, and only the region the hero is in is
// loaded. The journal still works: everything
// that comes from outside (input, time, the saved character) arrives through the ledger.
#include <functional>
#include <span>
#include <utility>
#include <vector>

#include "andesite/game_state.hpp"
#include "andesite/simulation.hpp"
#include "bg/client.hpp"
#include "bg/ledger.hpp"
#include "bg/sim.hpp"

namespace andesite {

template <bg::SimScalar S>
class LocalGame final : public GameState<S>, private bg::IMessageSender {
public:
    static constexpr int PlayerId = 0;

    LocalGame(const GameData& data, uint32_t worldSeed, RegionLoading loading = RegionLoading::OnDemand)
        : GameState<S>(data), simulation_(data, worldSeed, loading) {
        simulation_.bindMessages(*this);
    }

    /// Setup (start region, spawns) goes here, before the first frame.
    GameSimulation<S>& simulation() { return simulation_; }
    const GameSimulation<S>& simulation() const { return simulation_; }
    int currentTick() const { return ticker_.currentTick(); }

    /// The character to play, as an event for the first frame (so that it is journaled too).
    static bool pushCharacter(bg::FrameEventBuffer& frame, uint32_t nowMs, const CharacterSave& save) {
        return frame.pushWithPayload(bg::EventType::Packet, nowMs, encodeRestore(save));
    }

    const World* world() const override { return &simulation_.world(); }
    void request(const ClientRequest& r) override { requests_.push_back(r); }

    /// One frame: input through the mapper, then every tick that is due.
    void processFrame(const bg::FrameEventBuffer& frame, bg::ICommandMapper<HeroCommand>& mapper) {
        nowMs_ = frame.frameTime();
        if (localPlayerId_ < 0) join(frame);
        mapper.consume(frame);

        const int due = ticker_.due(nowMs_);
        for (int i = 0; i < due; i++) {
            // Requests made during a tick wait for the next one.
            delivering_.swap(requests_);
            for (const ClientRequest& r : delivering_) simulation_.request(PlayerId, r);
            delivering_.clear();

            const int tick = ticker_.next();
            const bg::PlayerInput<HeroCommand> input[] = {{PlayerId, simulation_.sanitize(mapper.build(tick))}};
            simulation_.tick(tick, input);
            const uint8_t travelSeq = local_.travelSeq;
            local_ = simulation_.heroState(PlayerId).motion;
            // Elsewhere now: nobody may see the old region's enemies around the hero.
            if (local_.travelSeq != travelSeq) takeSnapshot();
        }
        // Otherwise as often as a server would send one: the view blends between the last two.
        if (this->latest() == nullptr || currentTick() - snapshotTick_ >= Config::SnapshotIntervalTicks) takeSnapshot();
    }

private:
    void join(const bg::FrameEventBuffer& frame) {
        localPlayerId_ = PlayerId;
        simulation_.onPlayerJoined(PlayerId);
        restored_ = true; // a new character, unless a saved one comes with this frame
        for (const bg::Event& e : frame.events())
            if (e.type == bg::EventType::Packet) {
                restored_ = false; // until the simulation confirms it
                simulation_.onMessage(PlayerId, frame.payload(e));
            }
        local_ = simulation_.heroState(PlayerId).motion;
        hasHero_ = true;
    }

    void takeSnapshot() {
        simulation_.fillSnapshot(PlayerId, &this->spareSnapshot());
        this->publishSnapshot(nowMs_);
        snapshotTick_ = currentTick();
    }

    void sendMessage(int, std::span<const uint8_t> message) override { this->hear(message); }

    using GameState<S>::localPlayerId_;
    using GameState<S>::nowMs_;
    using GameState<S>::local_;
    using GameState<S>::hasHero_;
    using GameState<S>::restored_;

    GameSimulation<S> simulation_;
    bg::FixedTicker ticker_{Config::TicksPerSecond};
    int snapshotTick_ = 0;
    std::vector<ClientRequest> requests_, delivering_;
};

} // namespace andesite
