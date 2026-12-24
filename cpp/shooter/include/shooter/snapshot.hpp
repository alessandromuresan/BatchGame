#pragma once
// The shooter's snapshot wire format. The engine only carries the bytes.
//   [player count u8] then per player: id u8, flags u8, x u16, y u16, health u8, score u16, aimX u16, aimY u16
//   [bullet count u8] then per bullet: x u16, y u16, owner u8
// Positions in quarter pixels. Worst case 1 + 8*13 + 1 + 128*5 = 746 bytes: one datagram.
#include <algorithm>
#include <array>
#include <cstdint>
#include <span>

#include "bg/bytes.hpp"
#include "shooter/rules.hpp"

namespace shooter {

template <SimScalar S>
struct PlayerState {
    bool connected = false;
    bool alive = false;
    Vec2<S> position{};
    int health = 0;
    int fireCooldown = 0;
    int respawnTimer = 0;
    int score = 0;
    int deaths = 0;
    ShooterCommand command{};
};

template <SimScalar S>
struct BulletState {
    bool active = false;
    Vec2<S> position{};
    Vec2<S> velocity{}; // pixels per tick
    int owner = 0;
    int ticksLeft = 0;
};

template <SimScalar S>
struct SnapshotPlayer {
    int id = 0;
    bool alive = false;
    Vec2<S> position{};
    int health = 0;
    int score = 0;
    int aimX = 0;
    int aimY = 0;
};

template <SimScalar S>
struct SnapshotBullet {
    Vec2<S> position{};
    int owner = 0;
};

namespace detail {
constexpr size_t PlayerBytes = 13;
constexpr size_t BulletBytes = 5;

inline void putU16(std::span<uint8_t> dest, size_t& at, int value) {
    bg::bytes::writeU16(dest.subspan(at), static_cast<uint16_t>(std::clamp(value, 0, 65535)));
    at += 2;
}

inline uint16_t getU16(std::span<const uint8_t> src, size_t& at) {
    const uint16_t value = bg::bytes::readU16(src.subspan(at));
    at += 2;
    return value;
}
} // namespace detail

template <SimScalar S>
size_t encodeSnapshot(std::span<const PlayerState<S>> players, std::span<const BulletState<S>> bullets, std::span<uint8_t> dest) {
    using O = ScalarOps<S>;
    size_t at = 0;

    const size_t playerCountAt = at++;
    uint8_t playerCount = 0;
    for (size_t id = 0; id < players.size() && at + detail::PlayerBytes + 1 <= dest.size(); id++) {
        const auto& p = players[id];
        if (!p.connected) continue;
        dest[at++] = static_cast<uint8_t>(id);
        dest[at++] = p.alive ? 1 : 0;
        detail::putU16(dest, at, O::toQuarter(p.position.x));
        detail::putU16(dest, at, O::toQuarter(p.position.y));
        dest[at++] = static_cast<uint8_t>(std::clamp(p.health, 0, 255));
        detail::putU16(dest, at, p.score);
        detail::putU16(dest, at, p.command.aimX);
        detail::putU16(dest, at, p.command.aimY);
        playerCount++;
    }
    dest[playerCountAt] = playerCount;

    const size_t bulletCountAt = at++;
    uint8_t bulletCount = 0;
    for (const auto& b : bullets) {
        if (at + detail::BulletBytes > dest.size()) break;
        if (!b.active) continue;
        detail::putU16(dest, at, O::toQuarter(b.position.x));
        detail::putU16(dest, at, O::toQuarter(b.position.y));
        dest[at++] = static_cast<uint8_t>(b.owner);
        bulletCount++;
    }
    dest[bulletCountAt] = bulletCount;
    return at;
}

template <SimScalar S>
class ShooterSnapshot {
public:
    int serverTick() const { return serverTick_; }
    std::span<const SnapshotPlayer<S>> players() const { return {players_.data(), playerCount_}; }
    std::span<const SnapshotBullet<S>> bullets() const { return {bullets_.data(), bulletCount_}; }

    const SnapshotPlayer<S>* find(int playerId) const {
        for (const auto& p : players())
            if (p.id == playerId) return &p;
        return nullptr;
    }

    bool decode(int serverTick, std::span<const uint8_t> src) {
        using O = ScalarOps<S>;
        size_t at = 0;
        if (src.empty()) return false;

        const size_t players = src[at++];
        if (players > players_.size() || src.size() < at + players * detail::PlayerBytes + 1) return false;
        for (size_t i = 0; i < players; i++) {
            auto& p = players_[i];
            p.id = src[at++];
            p.alive = (src[at++] & 1) != 0;
            p.position.x = O::fromQuarter(detail::getU16(src, at));
            p.position.y = O::fromQuarter(detail::getU16(src, at));
            p.health = src[at++];
            p.score = detail::getU16(src, at);
            p.aimX = detail::getU16(src, at);
            p.aimY = detail::getU16(src, at);
        }

        const size_t bullets = src[at++];
        if (bullets > bullets_.size() || src.size() < at + bullets * detail::BulletBytes) return false;
        for (size_t i = 0; i < bullets; i++) {
            auto& b = bullets_[i];
            b.position.x = O::fromQuarter(detail::getU16(src, at));
            b.position.y = O::fromQuarter(detail::getU16(src, at));
            b.owner = src[at++];
        }

        serverTick_ = serverTick;
        playerCount_ = players;
        bulletCount_ = bullets;
        return true;
    }

private:
    int serverTick_ = 0;
    std::array<SnapshotPlayer<S>, Config::MaxPlayers> players_{};
    size_t playerCount_ = 0;
    std::array<SnapshotBullet<S>, Config::MaxBullets> bullets_{};
    size_t bulletCount_ = 0;
};

} // namespace shooter
