#pragma once
// The hero's movement state and its per-tick step: shared by the server and client
// prediction (same function, same inputs, same result).
#include <cstdint>

#include "andesite/command.hpp"
#include "andesite/data.hpp"
#include "andesite/motion.hpp"
#include "andesite/world.hpp"

namespace andesite {

/// Facing as a binary angle: 65536 per turn, 0 = +x, 16384 = +y.
using Angle16 = uint16_t;

template <bg::SimScalar S>
Angle16 angleFromRadians(S radians) {
    using O = bg::ScalarOps<S>;
    // 65536 / (2 pi) = 10430.378
    return static_cast<Angle16>(static_cast<uint32_t>(O::floorToInt(O::mulInt(radians, 10430))) & 0xFFFFu);
}

template <bg::SimScalar S>
Angle16 angleOf(bg::Vec2<S> direction) {
    using O = bg::ScalarOps<S>;
    return angleFromRadians<S>(O::atan2(direction.y, direction.x));
}

inline Angle16 turnAngle(Angle16 from, Angle16 to, int maxStep) {
    const int diff = static_cast<int16_t>(static_cast<uint16_t>(to - from));
    if (diff > maxStep) return static_cast<Angle16>(from + maxStep);
    if (diff < -maxStep) return static_cast<Angle16>(from - maxStep);
    return to;
}

template <bg::SimScalar S>
struct HeroMotion {
    bool connected = false;
    bool alive = true;
    uint8_t region = 0;
    bg::Vec2<S> position{};
    /// Knockback (uu per second), decaying each tick (the boss's charge throws heroes aside).
    bg::Vec2<S> push{};
    Angle16 facing = 16384;
    uint8_t travelSeq = 0;
    bool moving = false;
};

struct HeroTuning {
    /// Rotation rate: 540 degrees a second (the original's RotationRate).
    static constexpr int TurnPerTick = 65536 * 540 / 360 / Config::TicksPerSecond;
};

/// One tick of walking. `speedPerTick` is the hero's move speed divided by the tick rate.
template <bg::SimScalar S>
void stepHero(const World& world, HeroMotion<S>& hero, const HeroCommand& command, S speedPerTick) {
    using O = bg::ScalarOps<S>;
    using M = Motion<S>;
    hero.moving = false;
    if (!hero.connected || !hero.alive || hero.region >= world.regionCount()) return;
    if (!O::isZero(hero.push.x) || !O::isZero(hero.push.y)) {
        M::move(world.region(hero.region), hero.position, {O::divInt(hero.push.x, Config::TicksPerSecond), O::divInt(hero.push.y, Config::TicksPerSecond)},
                World::HeroRadius);
        hero.position = M::snap(hero.position);
        hero.push = M::snap(hero.push - bg::Vec2<S>{O::divInt(hero.push.x, 8), O::divInt(hero.push.y, 8)});
        if (bg::lengthSquared(hero.push) < O::mulWide(O::fromInt(30), O::fromInt(30))) hero.push = {};
        return; // no walking while thrown
    }
    if (command.travelSeq != hero.travelSeq) return;
    if (command.moveX == 0 && command.moveY == 0) return;
    const bg::Vec2<S> wanted{O::ratio(command.moveX, 1024), O::ratio(command.moveY, 1024)};
    const bg::Vec2<S> dir = bg::normalizeOr(wanted, bg::Vec2<S>{});
    if (O::isZero(dir.x) && O::isZero(dir.y)) return;
    const bg::Vec2<S> before = hero.position;
    M::move(world.region(hero.region), hero.position, dir * speedPerTick, World::HeroRadius);
    hero.position = M::snap(hero.position);
    hero.moving = !(hero.position == before);
    hero.facing = turnAngle(hero.facing, angleOf(dir), HeroTuning::TurnPerTick);
}

} // namespace andesite
