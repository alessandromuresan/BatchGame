#pragma once
// The authoritative game: the world, the heroes, portals. Runs on the server only, templated
// on the simulation scalar (fixed point in the game, other scalars in tests).
#include <array>
#include <cstdint>
#include <functional>
#include <span>

#include "andesite/command.hpp"
#include "andesite/data.hpp"
#include "andesite/hero.hpp"
#include "andesite/snapshot.hpp"
#include "andesite/world.hpp"
#include "bg/server.hpp"
#include "bg/sim.hpp"

namespace andesite {

struct HeroTraveled {
    int playerId;
    int fromRegion;
    int toRegion;
};

struct GameEvents {
    bg::EventStream<HeroTraveled> traveled;
    void clear() { traveled.clear(); }
};

template <bg::SimScalar S>
struct HeroState {
    HeroMotion<S> motion;
    HeroCommand command{};
    bool inPortal = false;
    uint8_t look = 0;
};

template <bg::SimScalar S>
class GameSimulation final : public bg::IServerSimulation<HeroCommand> {
public:
    using O = bg::ScalarOps<S>;
    using M = Motion<S>;

    GameSimulation(const GameData& data, uint32_t worldSeed) : data_(data), world_(data, worldSeed) {
        const CharacterStats& hero = data_.character("Hero");
        heroSpeed_ = O::divInt(toScalar<S>(hero.moveSpeed), Config::TicksPerSecond);
    }

    int maxPlayers() const override { return Config::MaxPlayers; }
    int ticksPerSecond() const override { return Config::TicksPerSecond; }
    int snapshotIntervalTicks() const override { return Config::SnapshotIntervalTicks; }
    int currentTick() const { return tick_; }

    const World& world() const { return world_; }
    const GameData& data() const { return data_; }
    std::span<const HeroState<S>> heroes() const { return heroes_; }
    S heroSpeedPerTick() const { return heroSpeed_; }

    /// Read-only observers (logging, tests), called after each tick with its events.
    std::function<void(int tick, const GameEvents&)> onTickCompleted;

    void bindMessages(bg::IMessageSender& sender) override { messages_ = &sender; }

    void onPlayerJoined(int playerId) override {
        HeroState<S>& h = hero(playerId);
        h = HeroState<S>{};
        h.motion.connected = true;
        h.motion.region = 0;
        h.motion.position = M::toVec(world_.heroStart(playerId));
        h.look = static_cast<uint8_t>(lowestFreeLook(playerId));
        if (messages_ != nullptr) {
            Welcome w;
            w.worldSeed = world_.seed();
            w.dataHash = data_.contentHash();
            w.playerId = static_cast<uint8_t>(playerId);
            w.demo = data_.demoActive();
            const auto bytes = encodeWelcome(w);
            messages_->sendMessage(playerId, bytes);
        }
    }

    void onPlayerLeft(int playerId) override { hero(playerId) = HeroState<S>{}; }

    void onMessage(int, std::span<const uint8_t>) override {}

    HeroCommand sanitize(const HeroCommand& c) const override {
        HeroCommand clean = c;
        clean.moveX = static_cast<int16_t>(std::clamp<int>(c.moveX, -1024, 1024));
        clean.moveY = static_cast<int16_t>(std::clamp<int>(c.moveY, -1024, 1024));
        clean.targetX = static_cast<int16_t>(std::clamp<int>(c.targetX, 0, Config::MaxRegionSize));
        clean.targetY = static_cast<int16_t>(std::clamp<int>(c.targetY, 0, Config::MaxRegionSize));
        return clean;
    }

    void tick(int tick, std::span<const bg::PlayerInput<HeroCommand>> inputs) override {
        tick_ = tick;
        for (const auto& input : inputs)
            if (input.playerId >= 0 && input.playerId < Config::MaxPlayers && hero(input.playerId).motion.connected)
                hero(input.playerId).command = input.command;

        for (int id = 0; id < Config::MaxPlayers; id++) {
            HeroState<S>& h = hero(id);
            if (!h.motion.connected) continue;
            stepHero(world_, h.motion, h.command, heroSpeed_);
            checkPortals(id, h);
        }

        if (onTickCompleted) onTickCompleted(tick, events_);
        events_.clear();
    }

    size_t writeSnapshot(int, std::span<uint8_t> destination) const override {
        Snapshot s;
        for (size_t i = 0; i < heroes_.size(); i++) {
            const HeroState<S>& h = heroes_[i];
            SnapshotHero& out = s.heroes[i];
            out.connected = h.motion.connected;
            if (!out.connected) continue;
            out.moving = h.motion.moving;
            out.region = h.motion.region;
            out.travelSeq = h.motion.travelSeq;
            out.x = M::toSixteenths(h.motion.position.x);
            out.y = M::toSixteenths(h.motion.position.y);
            out.facing = h.motion.facing;
            out.look = h.look;
        }
        return andesite::writeSnapshot(s, destination);
    }

    uint64_t stateHash() const override {
        bg::StateHasher hash;
        hash.add(static_cast<int32_t>(tick_));
        for (const HeroState<S>& h : heroes_) {
            hash.add(h.motion.connected);
            hash.add(static_cast<uint32_t>(h.motion.region));
            hash.add(O::bits(h.motion.position.x));
            hash.add(O::bits(h.motion.position.y));
            hash.add(static_cast<uint32_t>(h.motion.facing));
            hash.add(static_cast<uint32_t>(h.motion.travelSeq));
            hash.add(h.inPortal);
        }
        return hash.value();
    }

    /// Tests and cheats: put a hero somewhere (counts as travel).
    void teleport(int playerId, int region, Point to) {
        HeroState<S>& h = hero(playerId);
        const int from = h.motion.region;
        h.motion.region = static_cast<uint8_t>(region);
        h.motion.position = M::toVec(to);
        h.motion.travelSeq++;
        h.inPortal = false;
        events_.traveled.emit({playerId, from, region});
    }

private:
    HeroState<S>& hero(int id) { return heroes_[static_cast<size_t>(id)]; }

    int lowestFreeLook(int self) const {
        for (int look = 0; look < Config::MaxPlayers; look++) {
            bool taken = false;
            for (int i = 0; i < Config::MaxPlayers; i++)
                taken = taken || (i != self && heroes_[static_cast<size_t>(i)].motion.connected && heroes_[static_cast<size_t>(i)].look == look);
            if (!taken) return look;
        }
        return 0;
    }

    void checkPortals(int id, HeroState<S>& h) {
        bool overlapping = false;
        const Portal* entered = nullptr;
        const S reach = O::fromInt(World::PortalRadius + World::HeroRadius);
        for (const Portal& p : world_.portals()) {
            if (p.region != h.motion.region) continue;
            if (!(bg::distanceSquared(h.motion.position, M::toVec(p.position)) < O::mulWide(reach, reach))) continue;
            overlapping = true;
            if (!p.sealed && entered == nullptr) entered = &p;
        }
        // Like a trigger volume: travel when the hero steps in, not while it stands inside.
        if (overlapping && !h.inPortal && entered != nullptr) {
            teleport(id, entered->destRegion, entered->destination);
            if (messages_ != nullptr) {
                const uint8_t msg[2] = {static_cast<uint8_t>(ServerMessage::Traveled), static_cast<uint8_t>(entered->destRegion)};
                messages_->sendMessage(id, msg);
            }
            return;
        }
        h.inPortal = overlapping;
    }

    const GameData& data_;
    World world_;
    S heroSpeed_{};
    std::array<HeroState<S>, Config::MaxPlayers> heroes_{};
    GameEvents events_;
    bg::IMessageSender* messages_ = nullptr;
    int tick_ = 0;
};

} // namespace andesite
