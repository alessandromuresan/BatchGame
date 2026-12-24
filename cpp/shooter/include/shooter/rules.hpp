#pragma once
// Commands, tuning and the movement code shared by server (authoritative) and client (prediction).
#include <algorithm>
#include <array>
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
    static constexpr int SpawnAttempts = 24;

    // Presentation only: how tall things are drawn. The simulation is 2D on the ground plane.
    static constexpr int PlayerHeight = 34;
    static constexpr int WallHeight = 56;
    static constexpr int ShotHeight = 20; // bullets fly at this height; the mouse aims on this plane
};

/// A static axis-aligned wall on the ground plane, in world pixels. Level data shared by the
/// server and client prediction, like the movement code.
struct Wall {
    int minX;
    int minY;
    int maxX;
    int maxY;
};

inline constexpr std::array<Wall, 8> Walls{{
    {432, 272, 528, 368}, // centre block
    {160, 112, 352, 136}, // top-left bar
    {608, 504, 800, 528}, // bottom-right bar
    {160, 400, 184, 560}, // bottom-left post
    {776, 80, 800, 240},  // top-right post
    {296, 296, 320, 344}, // left of centre
    {640, 296, 664, 344}, // right of centre
    {448, 40, 512, 64},   // top middle
}};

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

/// True if a circle of `radius` at `p` overlaps the wall. Walls are grown by the radius into a
/// square (not rounded) box: slightly generous at the corners, but exact, cheap and branch-light.
template <SimScalar S>
constexpr bool overlapsWall(Vec2<S> p, int radius, const Wall& w) {
    using O = ScalarOps<S>;
    return p.x > O::fromInt(w.minX - radius) && p.x < O::fromInt(w.maxX + radius) &&
           p.y > O::fromInt(w.minY - radius) && p.y < O::fromInt(w.maxY + radius);
}

template <SimScalar S>
constexpr bool overlapsAnyWall(Vec2<S> p, int radius) {
    for (const Wall& w : Walls)
        if (overlapsWall(p, radius, w)) return true;
    return false;
}

/// Line of sight between two points for something of `radius` (a bullet, say): samples every
/// 8 px, enough for walls at least 24 px thick.
template <SimScalar S>
constexpr bool lineOfSight(Vec2<S> from, Vec2<S> to, int radius = 0) {
    using O = ScalarOps<S>;
    const Vec2<S> delta = to - from;
    const S length = O::sqrtWide(bg::lengthSquared(delta));
    const int steps = std::max(1, O::toQuarter(length) / 32);
    for (int i = 1; i < steps; i++)
        if (overlapsAnyWall(from + delta * O::ratio(i, steps), radius)) return false;
    return true;
}

namespace detail {
/// Move along one axis, stopping flush against any wall in the way. Moving one axis at a time
/// is what makes players slide along walls instead of sticking to them.
template <SimScalar S>
constexpr void moveAxis(Vec2<S>& position, S delta, bool alongX) {
    using O = ScalarOps<S>;
    if (O::isZero(delta)) return;
    Vec2<S> next = position;
    (alongX ? next.x : next.y) += delta;
    for (const Wall& w : Walls) {
        if (!overlapsWall(next, Config::PlayerRadius, w)) continue;
        S& axis = alongX ? next.x : next.y;
        const int lo = alongX ? w.minX : w.minY, hi = alongX ? w.maxX : w.maxY;
        axis = delta > S{} ? O::fromInt(lo - Config::PlayerRadius) : O::fromInt(hi + Config::PlayerRadius);
    }
    position = next;
}
} // namespace detail

/// Player movement. Server and client must run exactly this code on exactly the same inputs.
template <SimScalar S>
constexpr void stepPlayer(Vec2<S>& position, const ShooterCommand& command) {
    using O = ScalarOps<S>;
    Vec2<S> direction{O::divInt(O::fromInt(command.moveX), 127), O::divInt(O::fromInt(command.moveY), 127)};

    const auto lengthSq = bg::lengthSquared(direction);
    if (lengthSq > O::wideFromInt(1)) direction = direction / O::sqrtWide(lengthSq); // diagonals are not faster

    const Vec2<S> step = direction * Rules<S>::playerSpeedPerTick();
    Vec2<S> next = position;
    detail::moveAxis(next, step.x, true);
    detail::moveAxis(next, step.y, false);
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
