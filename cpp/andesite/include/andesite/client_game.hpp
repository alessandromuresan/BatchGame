#pragma once
// Client side of the game logic: builds the world from the server's Welcome, keeps the last
// two snapshots, predicts the local hero with the same stepHero the server runs and
// reconciles on every snapshot. No rendering here (see view.hpp): this part stays in S.
#include <array>
#include <memory>
#include <span>

#include "andesite/command.hpp"
#include "andesite/data.hpp"
#include "andesite/hero.hpp"
#include "andesite/snapshot.hpp"
#include "andesite/world.hpp"
#include "bg/client.hpp"

namespace andesite {

template <bg::SimScalar S>
class ClientGame final : public bg::IClientGame<HeroCommand> {
public:
    using O = bg::ScalarOps<S>;
    using M = Motion<S>;

    explicit ClientGame(const GameData& data) : data_(data) {
        heroSpeed_ = O::divInt(toScalar<S>(data_.character("Hero").moveSpeed), Config::TicksPerSecond);
    }

    int localPlayerId() const { return localPlayerId_; }
    const GameData& data() const { return data_; }
    const World* world() const { return world_.get(); }
    bool dataMismatch() const { return dataMismatch_; }

    bool hasPrediction() const { return hasPrediction_; }
    const HeroMotion<S>& localHero() const { return local_; }
    S heroSpeedPerTick() const { return heroSpeed_; }

    const Snapshot* latest() const { return hasLatest_ ? &snapshots_[latest_] : nullptr; }
    const Snapshot* previous() const { return hasPrevious_ ? &snapshots_[1 - latest_] : nullptr; }
    uint32_t latestReceivedAt() const { return latestReceivedAt_; }
    int latestServerTick() const { return latestTick_; }
    /// When the local hero last arrived in a new region (presentation: fade in, sound).
    uint32_t lastTravelAt() const { return lastTravelAt_; }
    /// The last boss kill banner (character index, or -1) and when it arrived.
    int bossSlain() const { return bossSlain_; }
    uint32_t bossSlainAt() const { return bossSlainAt_; }
    uint32_t diedAt() const { return diedAt_; }
    uint32_t nowMs() const { return nowMs_; }

    void onConnected(int playerId) override { localPlayerId_ = playerId; }

    void onMessage(std::span<const uint8_t> message) override {
        if (message.empty()) return;
        switch (static_cast<ServerMessage>(message[0])) {
        case ServerMessage::Welcome: {
            Welcome w;
            if (!decodeWelcome(message, w)) return;
            dataMismatch_ = w.dataHash != data_.contentHash() || w.gameVersion != GameVersion;
            if (!world_ || world_->seed() != w.worldSeed) world_ = std::make_unique<World>(data_, w.worldSeed);
            break;
        }
        case ServerMessage::Traveled:
            lastTravelAt_ = nowMs_;
            break;
        case ServerMessage::BossSlain:
            if (message.size() >= 2) {
                bossSlain_ = message[1];
                bossSlainAt_ = nowMs_;
            }
            break;
        case ServerMessage::HeroDied:
            diedAt_ = nowMs_;
            break;
        }
    }

    void onSnapshot(int serverTick, std::span<const uint8_t> payload, std::span<const bg::TickCommand<HeroCommand>> unacked,
                    uint32_t nowMs) override {
        nowMs_ = nowMs;
        const size_t spare = 1 - latest_;
        Snapshot decoded;
        if (!readSnapshot(payload, decoded)) return;
        snapshots_[spare] = decoded;
        hasPrevious_ = hasLatest_;
        hasLatest_ = true;
        latest_ = spare;
        latestReceivedAt_ = nowMs;
        latestTick_ = serverTick;

        // Reconcile: start from the authoritative state, re-apply what the server hasn't seen.
        if (localPlayerId_ < 0 || localPlayerId_ >= Config::MaxPlayers || !world_) {
            hasPrediction_ = false;
            return;
        }
        const SnapshotHero& me = decoded.heroes[static_cast<size_t>(localPlayerId_)];
        hasPrediction_ = me.connected;
        if (!hasPrediction_) return;
        local_.connected = true;
        local_.alive = !me.dead;
        local_.push = {M::fromSixteenths(me.pushX), M::fromSixteenths(me.pushY)};
        local_.region = me.region;
        local_.travelSeq = me.travelSeq;
        local_.position = {M::fromSixteenths(me.x), M::fromSixteenths(me.y)};
        local_.facing = me.facing;
        for (const auto& pending : unacked) stepHero(*world_, local_, pending.command, heroSpeed_);
    }

    /// The clock, for presentation timing between snapshots.
    void setNow(uint32_t nowMs) { nowMs_ = nowMs; }

    void predict(int, const HeroCommand& command) override {
        if (hasPrediction_ && world_) stepHero(*world_, local_, command, heroSpeed_);
    }

private:
    const GameData& data_;
    std::unique_ptr<World> world_;
    bool dataMismatch_ = false;
    int localPlayerId_ = -1;
    S heroSpeed_{};

    std::array<Snapshot, 2> snapshots_{};
    size_t latest_ = 0;
    bool hasLatest_ = false;
    bool hasPrevious_ = false;
    uint32_t latestReceivedAt_ = 0;
    int latestTick_ = 0;
    uint32_t nowMs_ = 0;
    uint32_t lastTravelAt_ = 0;
    int bossSlain_ = -1;
    uint32_t bossSlainAt_ = 0;
    uint32_t diedAt_ = 0;

    HeroMotion<S> local_{};
    bool hasPrediction_ = false;
};

} // namespace andesite
