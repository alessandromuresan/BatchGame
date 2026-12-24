#pragma once
// The authoritative top-down shooter. Runs on the server only. Written against the scalar
// type S: the game ships with fixed point, tests also run it on other scalars.
#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
#include <span>

#include "bg/server.hpp"
#include "bg/sim.hpp"
#include "shooter/rules.hpp"
#include "shooter/snapshot.hpp"

namespace shooter {

// Simulation events: facts the simulation produced. Outputs, never journaled.
struct PlayerSpawned {
    int playerId;
};
struct ShotFired {
    int playerId;
};
struct PlayerHit {
    int target;
    int shooter;
    int damage;
};
struct PlayerKilled {
    int victim;
    int killer;
};

struct ShooterEvents {
    bg::EventStream<PlayerSpawned> spawned;
    bg::EventStream<ShotFired> fired;
    bg::EventStream<PlayerHit> hits;
    bg::EventStream<PlayerKilled> kills;

    void clear() {
        spawned.clear();
        fired.clear();
        hits.clear();
        kills.clear();
    }
};

template <SimScalar S>
class ShooterSimulation final : public bg::IServerSimulation<ShooterCommand> {
public:
    using Scalar = S;
    using O = ScalarOps<S>;
    using R = Rules<S>;

    explicit ShooterSimulation(uint32_t seed = 0x5EED1234u) : rng_(seed) {}

    int maxPlayers() const override { return Config::MaxPlayers; }
    int ticksPerSecond() const override { return Config::TicksPerSecond; }
    int currentTick() const { return currentTick_; }

    std::span<const PlayerState<S>> players() const { return players_; }
    std::span<const BulletState<S>> bullets() const { return bullets_; }

    /// Read-only observers (logging, stats), called after each tick with that tick's events.
    /// They must not change simulation state.
    std::function<void(int tick, const ShooterEvents&)> onTickCompleted;

    void onPlayerJoined(int playerId) override {
        player(playerId) = PlayerState<S>{};
        player(playerId).connected = true;
        spawn(playerId);
    }

    void onPlayerLeft(int playerId) override { player(playerId) = PlayerState<S>{}; }

    ShooterCommand sanitize(const ShooterCommand& c) const override {
        ShooterCommand clean;
        clean.moveX = std::max<int8_t>(c.moveX, -127);
        clean.moveY = std::max<int8_t>(c.moveY, -127);
        clean.aimX = static_cast<int16_t>(std::clamp<int>(c.aimX, 0, Config::WorldWidth));
        clean.aimY = static_cast<int16_t>(std::clamp<int>(c.aimY, 0, Config::WorldHeight));
        clean.buttons = static_cast<uint8_t>(c.buttons & buttons::Fire);
        return clean;
    }

    void tick(int tick, std::span<const bg::PlayerInput<ShooterCommand>> inputs) override {
        currentTick_ = tick;

        for (const auto& input : inputs)
            if (input.playerId >= 0 && input.playerId < Config::MaxPlayers && player(input.playerId).connected)
                player(input.playerId).command = input.command;

        for (int id = 0; id < Config::MaxPlayers; id++) {
            auto& p = player(id);
            if (!p.connected) continue;

            if (!p.alive) {
                if (--p.respawnTimer <= 0) spawn(id);
                continue;
            }

            stepPlayer(p.position, p.command);

            if (p.fireCooldown > 0) p.fireCooldown--;
            if ((p.command.buttons & buttons::Fire) != 0 && p.fireCooldown == 0) fire(id, p);
        }

        stepBullets();

        if (onTickCompleted) onTickCompleted(tick, events_);
        events_.clear();
    }

    size_t writeSnapshot(int, std::span<uint8_t> destination) const override {
        return encodeSnapshot<S>(players_, bullets_, destination);
    }

    uint64_t stateHash() const override {
        bg::StateHasher h;
        h.add(static_cast<int32_t>(currentTick_));
        h.add(rng_.state());
        for (const auto& p : players_) {
            h.add(p.connected);
            h.add(p.alive);
            h.add(O::bits(p.position.x));
            h.add(O::bits(p.position.y));
            h.add(static_cast<int32_t>(p.health));
            h.add(static_cast<int32_t>(p.fireCooldown));
            h.add(static_cast<int32_t>(p.respawnTimer));
            h.add(static_cast<int32_t>(p.score));
            h.add(static_cast<int32_t>(p.deaths));
        }
        for (const auto& b : bullets_) {
            h.add(b.active);
            h.add(O::bits(b.position.x));
            h.add(O::bits(b.position.y));
            h.add(O::bits(b.velocity.x));
            h.add(O::bits(b.velocity.y));
            h.add(static_cast<int32_t>(b.owner));
            h.add(static_cast<int32_t>(b.ticksLeft));
        }
        return h.value();
    }

private:
    PlayerState<S>& player(int id) { return players_[static_cast<size_t>(id)]; }

    void spawn(int id) {
        using Wide = typename O::Wide;
        const S margin = O::fromInt(Config::SpawnMargin);

        // Pick the candidate farthest from everyone else, stopping early once one is far enough.
        Vec2<S> best{};
        Wide bestNearest{};
        bool haveBest = false;   // found any wall-free candidate
        bool haveScored = false; // found one with someone else alive to measure against
        for (int attempt = 0; attempt < Config::SpawnAttempts; attempt++) {
            const Vec2<S> candidate = bg::snapQuarter(Vec2<S>{
                rng_.range(margin, O::fromInt(Config::WorldWidth - Config::SpawnMargin)),
                rng_.range(margin, O::fromInt(Config::WorldHeight - Config::SpawnMargin))});
            if (overlapsAnyWall(candidate, Config::PlayerRadius + 4)) continue;
            if (!haveBest) { // any free spot beats none, even if it is close to someone
                best = candidate;
                haveBest = true;
            }

            bool anyOther = false;
            Wide nearest{};
            for (int other = 0; other < Config::MaxPlayers; other++) {
                if (other == id || !player(other).alive) continue;
                const Wide d = bg::distanceSquared(candidate, player(other).position);
                if (!anyOther || d < nearest) nearest = d;
                anyOther = true;
            }

            if (!anyOther) { // nobody else alive: any free spot is fine
                best = candidate;
                break;
            }
            if (!haveScored || nearest > bestNearest) {
                best = candidate;
                bestNearest = nearest;
                haveScored = true;
            }
            if (nearest >= R::minSpawnDistanceSquared()) break;
        }
        if (!haveBest) best = Vec2<S>{margin, margin}; // the corner the level keeps clear

        auto& p = player(id);
        p.alive = true;
        p.position = best;
        p.health = Config::MaxHealth;
        p.fireCooldown = 0;
        p.respawnTimer = 0;
        events_.spawned.emit({id});
    }

    void fire(int id, PlayerState<S>& p) {
        auto slot = std::find_if(bullets_.begin(), bullets_.end(), [](const BulletState<S>& b) { return !b.active; });
        if (slot == bullets_.end()) return;

        const Vec2<S> aim{O::fromInt(p.command.aimX), O::fromInt(p.command.aimY)};
        const Vec2<S> direction = bg::normalizeOr(aim - p.position, Vec2<S>{O::fromInt(1), S{}});

        slot->active = true;
        slot->position = p.position + direction * R::bulletSpawnOffset();
        slot->velocity = direction * R::bulletSpeedPerTick();
        slot->owner = id;
        slot->ticksLeft = Config::BulletLifetimeTicks;

        p.fireCooldown = Config::FireCooldownTicks;
        events_.fired.emit({id});
    }

    void stepBullets() {
        const auto hitRadiusSq = R::hitRadiusSquared();
        for (auto& b : bullets_) {
            if (!b.active) continue;

            b.position += b.velocity;
            if (--b.ticksLeft <= 0 || !insideWorld(b.position) || overlapsAnyWall(b.position, Config::BulletRadius)) {
                b.active = false;
                continue;
            }

            for (int target = 0; target < Config::MaxPlayers; target++) {
                if (target == b.owner || !player(target).alive) continue;
                if (bg::distanceSquared(b.position, player(target).position) > hitRadiusSq) continue;
                b.active = false;
                damage(target, b.owner);
                break;
            }
        }
    }

    void damage(int target, int shooter) {
        auto& victim = player(target);
        victim.health -= Config::BulletDamage;
        events_.hits.emit({target, shooter, Config::BulletDamage});
        if (victim.health > 0) return;

        victim.alive = false;
        victim.deaths++;
        victim.respawnTimer = Config::RespawnTicks;
        if (player(shooter).connected) player(shooter).score++;
        events_.kills.emit({target, shooter});
    }

    static bool insideWorld(Vec2<S> p) {
        const Vec2<S> max = R::worldMax();
        return p.x >= S{} && p.y >= S{} && p.x <= max.x && p.y <= max.y;
    }

    std::array<PlayerState<S>, Config::MaxPlayers> players_{};
    std::array<BulletState<S>, Config::MaxBullets> bullets_{};
    GameRng rng_;
    int currentTick_ = 0;
    ShooterEvents events_;
};

} // namespace shooter
