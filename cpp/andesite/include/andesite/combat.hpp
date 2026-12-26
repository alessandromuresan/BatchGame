#pragma once
// Combat state and rules: the port of the original's GAS setup (attributes, abilities,
// cooldowns, mana costs, damage with armor) without GAS. Server-side; templated on S.
#include <array>
#include <cstdint>
#include <vector>

#include "andesite/data.hpp"
#include "andesite/hero.hpp"
#include "andesite/snapshot.hpp"
#include "andesite/world.hpp"

namespace andesite {

struct CombatTuning {
    static constexpr int ProjectileRadius = 16;
    static constexpr int ProjectileLifeTicks = 2 * Config::TicksPerSecond;
    static constexpr int ProjectileSpawnOffset = 60;
    static constexpr int MeleeTolerance = 80; // server-side slack for latency
    static constexpr int ThinkTicks = Config::TicksPerSecond / 5; // AI thinks every 0.2 s
    static constexpr int LeashPercent = 150;
    static constexpr int RespawnTicks = 3 * Config::TicksPerSecond;
    static constexpr int RegionLingerTicks = 4 * Config::TicksPerSecond; // region sleep (ADR 0031)
    static constexpr int ChaseAcceptanceMin = 50;
    static constexpr int EnemyPathBudget = 4000; // A* expansions per enemy re-path
    static constexpr int ChargeRecoveryTicks = Config::TicksPerSecond * 7 / 10;
    static constexpr int SummonRecoveryTicks = Config::TicksPerSecond * 4 / 10;
    static constexpr int SummonRingExtra = 160;
    static constexpr int BurstTicks = Config::TicksPerSecond * 6 / 10;
    static constexpr int ImpactTicks = Config::TicksPerSecond / 4;
};

/// Ticks for a duration in seconds (rounded).
inline int secondsToTicks(Num seconds) { return static_cast<int>(scaledNum(seconds, Config::TicksPerSecond)); }

/// The four combat attributes (GAS attribute set), plus the bonuses items and progression add.
template <bg::SimScalar S>
struct Attributes {
    S health{};
    S maxHealth{};
    S mana{};
    S maxMana{};
    S manaRegenPerTick{};
    S bonusDamage{};
    S armor{};
};

enum class Team : uint8_t { Heroes, Enemies };

enum class BossPhase : uint8_t { None, ChargeWindup, Charging, ChargeRecovery, SummonWindup, SummonRecovery };

template <bg::SimScalar S>
struct Enemy {
    uint16_t id = 0;
    int character = 0; // GameData::characters() index
    uint8_t region = 0;
    bool boss = false;
    bool summoned = false;
    uint16_t summoner = 0; // boss id + 1, for summons
    int itemLevel = 1;
    int radius = 40;
    bg::Vec2<S> position{};
    Angle16 facing = 0;
    Attributes<S> attr;
    bool dead = false;
    int corpseTicks = 0;
    bool moving = false;
    Action action = Action::None;
    uint8_t actionSeq = 0;

    // AI
    int thinkIn = 0;
    int target = -1; // hero id
    bool hasGoal = false;
    Point goal;
    int acceptance = 50;
    std::vector<Point> path;
    size_t pathIndex = 0;
    std::array<int, 3> cooldowns{}; // attack, charge, summon (ticks)

    // Boss
    BossPhase phase = BossPhase::None;
    int phaseTicks = 0;
    bg::Vec2<S> chargeDir{};
    int laneLength = 0;
    uint8_t chargeHits = 0; // hero bitmask
    uint16_t telegraph = 0; // effect id
};

/// What is remembered of an enemy while its region is unloaded: 24 bytes. The rest follows from
/// its character, or starts afresh (what it was doing, its attack cooldown).
template <bg::SimScalar S>
struct RememberedEnemy {
    uint16_t id = 0;
    uint16_t summoner = 0;
    uint8_t character = 0;
    uint8_t itemLevel = 1;
    Angle16 facing = 0;
    bg::Vec2<S> position{};
    S health{};
    S maxHealth{};
};

/// A region the heroes have left. Ground items and town portals need nothing here: the
/// simulation keeps those of every region.
template <bg::SimScalar S>
struct RegionMemory {
    bool visited = false; // its enemies were spawned: whoever is missing below is dead
    std::vector<RememberedEnemy<S>> enemies;
    std::vector<Enemy<S>> bosses; // complete: a fight goes on where it was left
};

template <bg::SimScalar S>
struct Projectile {
    uint16_t id = 0;
    uint8_t region = 0;
    Team team = Team::Heroes;
    int owner = 0; // hero id, or enemy id
    int ability = 0;
    int character = 0;
    bg::Vec2<S> position{};
    bg::Vec2<S> velocity{}; // uu per tick
    S damage{};
    int lifeTicks = 0;
};

struct Effect {
    uint16_t id = 0;
    uint8_t region = 0;
    EffectKind kind = EffectKind::Burst;
    int ability = 0;
    int32_t x = 0, y = 0; // 1/16 uu
    int radius = 0;
    int length = 0;
    int16_t dirX = 0, dirY = 0;
    int age = 0;
    int life = 0;
};

struct TownPortal {
    uint8_t region = 0;
    Point position;
};

/// Damage after armor: amount * scale / (scale + armor), never negative.
template <bg::SimScalar S>
S mitigate(S amount, S armor, S armorScale) {
    using O = bg::ScalarOps<S>;
    const S scale = std::max(armorScale, O::fromInt(1));
    const S a = std::max(armor, S{});
    return amount * (scale / (scale + a));
}

/// 1 + perRank * (rank - 1).
template <bg::SimScalar S>
S rankScale(Num perRank, int rank) {
    using O = bg::ScalarOps<S>;
    return O::fromInt(1) + O::mulInt(toScalar<S>(perRank), std::max(rank - 1, 0));
}

/// Rounded up to a whole number for the wire (health bars): 0 only when really 0.
template <bg::SimScalar S>
uint16_t wireAmount(S v) {
    using O = bg::ScalarOps<S>;
    if (!(S{} < v)) return 0;
    const int whole = O::floorToInt(v);
    const int up = (O::fromInt(whole) < v) ? whole + 1 : whole;
    return static_cast<uint16_t>(std::clamp(up, 0, 65535));
}

} // namespace andesite
