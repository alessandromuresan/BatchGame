#pragma once
// Commands, tuning and the movement code shared by server (authoritative) and client (prediction).
#include <cstdint>

#include "bg/fixed.hpp"
#include "bg/vec2.hpp"

namespace shooter {

using bg::ScalarOps;
using bg::SimScalar;
using bg::Vec2;

/// The scalar the shipped game uses. Tests also instantiate everything with others.
using GameScalar = bg::Fixed12;

namespace buttons {
constexpr uint8_t None = 0;
constexpr uint8_t Fire = 1;
} // namespace buttons

/// What a player could physically do this tick: move direction, aim point, buttons.
/// Never outcomes ("I moved to P"): the server decides those. Plain integers, so the wire
/// format does not depend on the scalar type.
#pragma pack(push, 1)
struct ShooterCommand {
    int8_t moveX = 0;  // -127..127
    int8_t moveY = 0;  // -127..127
    int16_t aimX = 0;  // world pixels
    int16_t aimY = 0;
    uint8_t buttons = buttons::None;
};
#pragma pack(pop)
static_assert(sizeof(ShooterCommand) == 7);

/// All tuning is integers; per-tick rates are exact ratios computed in the scalar type.
struct Config {
    static constexpr int TicksPerSecond = 60;
    static constexpr int WorldWidth = 960;
    static constexpr int WorldHeight = 640;
    static constexpr int MaxPlayers = 8;
    static constexpr int MaxBullets = 128;

    static constexpr int PlayerRadius = 16;
    static constexpr int PlayerSpeed = 220; // pixels per second
    static constexpr int MaxHealth = 100;
    static constexpr int RespawnTicks = 2 * TicksPerSecond;

    static constexpr int BulletRadius = 4;
    static constexpr int BulletSpeed = 600; // pixels per second
    static constexpr int BulletLifetimeTicks = 90;
    static constexpr int BulletDamage = 25;
    static constexpr int FireCooldownTicks = 10;

    static constexpr int SpawnMargin = 48;
    static constexpr int MinSpawnDistance = 200;
};

template <SimScalar S>
struct Rules {
    using O = ScalarOps<S>;

    static constexpr S playerSpeedPerTick() { return O::ratio(Config::PlayerSpeed, Config::TicksPerSecond); }
    static constexpr S bulletSpeedPerTick() { return O::ratio(Config::BulletSpeed, Config::TicksPerSecond); }
    static constexpr S bulletSpawnOffset() { return O::fromInt(Config::PlayerRadius + Config::BulletRadius + 1); }

    static constexpr auto hitRadiusSquared() {
        const S r = O::fromInt(Config::PlayerRadius + Config::BulletRadius);
        return O::mulWide(r, r);
    }

    static constexpr auto minSpawnDistanceSquared() {
        const S d = O::fromInt(Config::MinSpawnDistance);
        return O::mulWide(d, d);
    }

    static constexpr Vec2<S> playerMin() { return {O::fromInt(Config::PlayerRadius), O::fromInt(Config::PlayerRadius)}; }
    static constexpr Vec2<S> playerMax() {
        return {O::fromInt(Config::WorldWidth - Config::PlayerRadius), O::fromInt(Config::WorldHeight - Config::PlayerRadius)};
    }
    static constexpr Vec2<S> worldMax() { return {O::fromInt(Config::WorldWidth), O::fromInt(Config::WorldHeight)}; }
};

/// Player movement. Server and client must run exactly this code on exactly the same inputs.
template <SimScalar S>
constexpr void stepPlayer(Vec2<S>& position, const ShooterCommand& command) {
    using O = ScalarOps<S>;
    Vec2<S> direction{O::divInt(O::fromInt(command.moveX), 127), O::divInt(O::fromInt(command.moveY), 127)};

    const auto lengthSq = bg::lengthSquared(direction);
    if (lengthSq > O::wideFromInt(1)) direction = direction / O::sqrtWide(lengthSq); // diagonals are not faster

    const Vec2<S> next = position + direction * Rules<S>::playerSpeedPerTick();
    position = bg::snapQuarter(bg::clamp(next, Rules<S>::playerMin(), Rules<S>::playerMax()));
}

/// xorshift32. Seeded, and part of the simulation state (it is hashed and would be snapshotted).
class GameRng {
public:
    explicit constexpr GameRng(uint32_t seed) : state_(seed == 0 ? 0x9E3779B9u : seed) {}

    constexpr uint32_t state() const { return state_; }

    constexpr uint32_t next() {
        uint32_t x = state_;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        return state_ = x;
    }

    /// Uniform in [lo, hi), computed without leaving the scalar type.
    template <SimScalar S>
    constexpr S range(S lo, S hi) {
        return lo + (hi - lo) * ScalarOps<S>::unit24(next() >> 8);
    }

    /// Uniform integer in [lo, hi].
    constexpr int rangeInt(int lo, int hi) { return lo + static_cast<int>(next() % static_cast<uint32_t>(hi - lo + 1)); }

private:
    uint32_t state_;
};

} // namespace shooter
