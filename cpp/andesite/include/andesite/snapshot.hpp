#pragma once
// The snapshot wire format and the reliable messages. Integers only (positions in 1/16 world
// units), so the format does not depend on the simulation scalar. Layout is stable (fixed
// hero slots, entities sorted by id) so delta encoding makes unchanged state nearly free.
//
// Interest management: a player is sent the heroes (all of them, for the party frames) and
// only the enemies, projectiles and effects in its own hero's region.
#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "andesite/command.hpp"
#include "andesite/wire.hpp"

namespace andesite {

constexpr uint16_t GameVersion = 2;

/// What a character is visibly doing (animation and sound on clients).
enum class Action : uint8_t { None, Attack, Cast, Nova, Heal, Hit, Death, ChargeWindup, Charge, Summon };

const char* actionName(Action a);

constexpr int MaxHeroSkills = 3;  // slots 1..3 (progression.json Skills, in order)
constexpr int MaxHeroSlots = 1 + MaxHeroSkills; // slot 0 = primary attack

struct SnapshotHero {
    bool connected = false;
    bool moving = false;
    bool dead = false;
    uint8_t region = 0;
    uint8_t travelSeq = 0;
    int32_t x = 0; // 1/16 uu
    int32_t y = 0;
    int32_t pushX = 0; // knockback, 1/16 uu per second
    int32_t pushY = 0;
    uint16_t facing = 0;
    uint8_t look = 0;
    uint16_t health = 0; // rounded up: 0 only when dead
    uint16_t maxHealth = 0;
    uint16_t mana = 0;
    uint16_t maxMana = 0;
    Action action = Action::None;
    uint8_t actionSeq = 0;
    friend bool operator==(const SnapshotHero&, const SnapshotHero&) = default;
};

/// The receiving player's own hero: what only its HUD needs.
struct SnapshotSelf {
    std::array<uint16_t, MaxHeroSlots> cooldownTicks{};
    std::array<uint16_t, MaxHeroSlots> cooldownTotal{};
    std::array<uint8_t, MaxHeroSkills> skillRanks{};
    uint16_t respawnTicks = 0;
};

struct SnapshotEnemy {
    uint16_t id = 0;
    uint8_t character = 0; // index into GameData::characters()
    bool dead = false;
    bool boss = false;
    bool moving = false;
    int32_t x = 0;
    int32_t y = 0;
    uint16_t facing = 0;
    uint16_t health = 0;
    uint16_t maxHealth = 0;
    Action action = Action::None;
    uint8_t actionSeq = 0;
};

struct SnapshotProjectile {
    uint16_t id = 0;
    uint8_t ability = 0;   // index into GameData::abilities()
    uint8_t character = 0; // the caster's character (its ProjectileColor wins)
    int32_t x = 0;
    int32_t y = 0;
    int16_t dirX = 0; // 1/1024
    int16_t dirY = 0;
};

enum class EffectKind : uint8_t { Burst, Impact, Telegraph };

struct SnapshotEffect {
    uint16_t id = 0;
    EffectKind kind = EffectKind::Burst;
    uint8_t ability = 0;
    int32_t x = 0; // 1/16 uu; telegraph: the lane's start
    int32_t y = 0;
    uint16_t radius = 0; // uu; telegraph: width
    uint16_t length = 0; // telegraph: lane length (uu)
    int16_t dirX = 0;
    int16_t dirY = 0;
    uint16_t ageTicks = 0;
    uint16_t lifeTicks = 0;
};

struct SnapshotPortal {
    uint8_t region = 0;
    int32_t x = 0; // uu
    int32_t y = 0;
};

struct Snapshot {
    std::array<SnapshotHero, Config::MaxPlayers> heroes{};
    SnapshotSelf self;
    std::vector<SnapshotEnemy> enemies;
    std::vector<SnapshotProjectile> projectiles;
    std::vector<SnapshotEffect> effects;
    std::vector<SnapshotPortal> townPortals;
};

inline size_t writeSnapshot(const Snapshot& s, std::span<uint8_t> dest) {
    Writer w(dest);
    w.u8(GameVersion);
    w.u8(Config::MaxPlayers);
    for (const SnapshotHero& h : s.heroes) {
        w.u8((h.connected ? 1u : 0u) | (h.moving ? 2u : 0u) | (h.dead ? 4u : 0u));
        if (!h.connected) continue;
        w.u8(h.region);
        w.u8(h.travelSeq);
        w.i32(h.x);
        w.i32(h.y);
        w.i32(h.pushX);
        w.i32(h.pushY);
        w.u16(h.facing);
        w.u8(h.look);
        w.u16(h.health);
        w.u16(h.maxHealth);
        w.u16(h.mana);
        w.u16(h.maxMana);
        w.u8(static_cast<uint8_t>(h.action));
        w.u8(h.actionSeq);
    }
    for (int i = 0; i < MaxHeroSlots; i++) {
        w.u16(s.self.cooldownTicks[static_cast<size_t>(i)]);
        w.u16(s.self.cooldownTotal[static_cast<size_t>(i)]);
    }
    for (uint8_t r : s.self.skillRanks) w.u8(r);
    w.u16(s.self.respawnTicks);

    w.u16(static_cast<uint32_t>(s.enemies.size()));
    for (const SnapshotEnemy& e : s.enemies) {
        w.u16(e.id);
        w.u8(e.character);
        w.u8((e.dead ? 1u : 0u) | (e.boss ? 2u : 0u) | (e.moving ? 4u : 0u));
        w.i32(e.x);
        w.i32(e.y);
        w.u16(e.facing);
        w.u16(e.health);
        w.u16(e.maxHealth);
        w.u8(static_cast<uint8_t>(e.action));
        w.u8(e.actionSeq);
    }
    w.u16(static_cast<uint32_t>(s.projectiles.size()));
    for (const SnapshotProjectile& p : s.projectiles) {
        w.u16(p.id);
        w.u8(p.ability);
        w.u8(p.character);
        w.i32(p.x);
        w.i32(p.y);
        w.i16(p.dirX);
        w.i16(p.dirY);
    }
    w.u16(static_cast<uint32_t>(s.effects.size()));
    for (const SnapshotEffect& e : s.effects) {
        w.u16(e.id);
        w.u8(static_cast<uint8_t>(e.kind));
        w.u8(e.ability);
        w.i32(e.x);
        w.i32(e.y);
        w.u16(e.radius);
        w.u16(e.length);
        w.i16(e.dirX);
        w.i16(e.dirY);
        w.u16(e.ageTicks);
        w.u16(e.lifeTicks);
    }
    w.u8(static_cast<uint32_t>(s.townPortals.size()));
    for (const SnapshotPortal& p : s.townPortals) {
        w.u8(p.region);
        w.i32(p.x);
        w.i32(p.y);
    }
    return w.ok() ? w.size() : 0;
}

inline bool readSnapshot(std::span<const uint8_t> src, Snapshot& out) {
    Reader r(src);
    if (r.u8() != GameVersion) return false;
    const int heroes = r.u8();
    for (int i = 0; i < heroes; i++) {
        SnapshotHero h;
        const uint8_t flags = r.u8();
        h.connected = (flags & 1u) != 0;
        h.moving = (flags & 2u) != 0;
        h.dead = (flags & 4u) != 0;
        if (h.connected) {
            h.region = r.u8();
            h.travelSeq = r.u8();
            h.x = r.i32();
            h.y = r.i32();
            h.pushX = r.i32();
            h.pushY = r.i32();
            h.facing = r.u16();
            h.look = r.u8();
            h.health = r.u16();
            h.maxHealth = r.u16();
            h.mana = r.u16();
            h.maxMana = r.u16();
            h.action = static_cast<Action>(r.u8());
            h.actionSeq = r.u8();
        }
        if (i < Config::MaxPlayers) out.heroes[static_cast<size_t>(i)] = h;
    }
    for (int i = 0; i < MaxHeroSlots; i++) {
        out.self.cooldownTicks[static_cast<size_t>(i)] = r.u16();
        out.self.cooldownTotal[static_cast<size_t>(i)] = r.u16();
    }
    for (uint8_t& rank : out.self.skillRanks) rank = r.u8();
    out.self.respawnTicks = r.u16();

    out.enemies.resize(r.u16());
    for (SnapshotEnemy& e : out.enemies) {
        e.id = r.u16();
        e.character = r.u8();
        const uint8_t flags = r.u8();
        e.dead = (flags & 1u) != 0;
        e.boss = (flags & 2u) != 0;
        e.moving = (flags & 4u) != 0;
        e.x = r.i32();
        e.y = r.i32();
        e.facing = r.u16();
        e.health = r.u16();
        e.maxHealth = r.u16();
        e.action = static_cast<Action>(r.u8());
        e.actionSeq = r.u8();
        if (!r.ok()) return false;
    }
    out.projectiles.resize(r.u16());
    for (SnapshotProjectile& p : out.projectiles) {
        p.id = r.u16();
        p.ability = r.u8();
        p.character = r.u8();
        p.x = r.i32();
        p.y = r.i32();
        p.dirX = r.i16();
        p.dirY = r.i16();
        if (!r.ok()) return false;
    }
    out.effects.resize(r.u16());
    for (SnapshotEffect& e : out.effects) {
        e.id = r.u16();
        e.kind = static_cast<EffectKind>(r.u8());
        e.ability = r.u8();
        e.x = r.i32();
        e.y = r.i32();
        e.radius = r.u16();
        e.length = r.u16();
        e.dirX = r.i16();
        e.dirY = r.i16();
        e.ageTicks = r.u16();
        e.lifeTicks = r.u16();
        if (!r.ok()) return false;
    }
    out.townPortals.resize(r.u8());
    for (SnapshotPortal& p : out.townPortals) {
        p.region = r.u8();
        p.x = r.i32();
        p.y = r.i32();
    }
    return r.ok();
}

inline const char* actionName(Action a) {
    switch (a) {
    case Action::None: return "";
    case Action::Attack: return "Attack";
    case Action::Cast: return "Cast";
    case Action::Nova: return "Nova";
    case Action::Heal: return "Heal";
    case Action::Hit: return "Hit";
    case Action::Death: return "Death";
    case Action::ChargeWindup: return "ChargeWindup";
    case Action::Charge: return "Charge";
    case Action::Summon: return "Summon";
    }
    return "";
}

/// The ability's characters.json Animations key -> Action.
inline Action actionFromName(const std::string& name) {
    for (int i = 1; i <= static_cast<int>(Action::Summon); i++)
        if (name == actionName(static_cast<Action>(i))) return static_cast<Action>(i);
    return Action::None;
}

// ---- reliable messages -----------------------------------------------------------------------

enum class ServerMessage : uint8_t {
    Welcome = 1,    // [gameVersion u16][world seed u32][data hash u64][player id u8][demo u8]
    Traveled = 2,   // [region u8]: the hero arrived somewhere new (fade, portal sound)
    BossSlain = 3,  // [character u8]: victory banner for everyone
    HeroDied = 4,   // []: the local hero died (death screen until respawn)
};

enum class ClientMessage : uint8_t {
    None = 0,
};

struct Welcome {
    uint16_t gameVersion = GameVersion;
    uint32_t worldSeed = 0;
    uint64_t dataHash = 0;
    uint8_t playerId = 0;
    bool demo = false;
};

inline std::vector<uint8_t> encodeWelcome(const Welcome& w) {
    MessageWriter m;
    m.u8(static_cast<uint8_t>(ServerMessage::Welcome));
    m.u16(w.gameVersion);
    m.u32(w.worldSeed);
    m.u64(w.dataHash);
    m.u8(w.playerId);
    m.u8(w.demo ? 1 : 0);
    return {m.bytes().begin(), m.bytes().end()};
}

inline bool decodeWelcome(std::span<const uint8_t> bytes, Welcome& out) {
    Reader r(bytes);
    if (r.u8() != static_cast<uint8_t>(ServerMessage::Welcome)) return false;
    out.gameVersion = r.u16();
    out.worldSeed = r.u32();
    out.dataHash = r.u64();
    out.playerId = r.u8();
    out.demo = r.u8() != 0;
    return r.ok();
}

} // namespace andesite
