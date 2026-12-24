#pragma once
// The snapshot wire format and the reliable messages. Integers only (positions in 1/16 world
// units), so the format does not depend on the simulation scalar. Layout is stable (fixed
// hero slots, entities sorted by id) so delta encoding makes unchanged state nearly free.
#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "andesite/command.hpp"
#include "andesite/wire.hpp"

namespace andesite {

constexpr uint16_t GameVersion = 1;

struct SnapshotHero {
    bool connected = false;
    bool moving = false;
    uint8_t region = 0;
    uint8_t travelSeq = 0;
    int32_t x = 0; // 1/16 uu
    int32_t y = 0;
    uint16_t facing = 0;
    uint8_t look = 0;
    friend bool operator==(const SnapshotHero&, const SnapshotHero&) = default;
};

struct Snapshot {
    std::array<SnapshotHero, Config::MaxPlayers> heroes{};
};

inline size_t writeSnapshot(const Snapshot& s, std::span<uint8_t> dest) {
    Writer w(dest);
    w.u8(GameVersion);
    w.u8(Config::MaxPlayers);
    for (const SnapshotHero& h : s.heroes) {
        w.u8((h.connected ? 1u : 0u) | (h.moving ? 2u : 0u));
        w.u8(h.region);
        w.u8(h.travelSeq);
        w.i32(h.x);
        w.i32(h.y);
        w.u16(h.facing);
        w.u8(h.look);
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
        h.region = r.u8();
        h.travelSeq = r.u8();
        h.x = r.i32();
        h.y = r.i32();
        h.facing = r.u16();
        h.look = r.u8();
        if (i < Config::MaxPlayers) out.heroes[static_cast<size_t>(i)] = h;
    }
    return r.ok();
}

// ---- reliable messages -----------------------------------------------------------------------

enum class ServerMessage : uint8_t {
    Welcome = 1,  // [gameVersion u16][world seed u32][data hash u64][player id u8][demo u8]
    Traveled = 2, // [region u8]: the hero arrived somewhere new (clients fade, play the portal sound)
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
