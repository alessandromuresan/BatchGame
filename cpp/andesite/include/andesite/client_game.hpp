#pragma once
// Client side of the game logic: builds the world from the server's Welcome, keeps the last
// two snapshots, predicts the local hero with the same stepHero the server runs and
// reconciles on every snapshot. No rendering here (see view.hpp): this part stays in S.
#include <array>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "andesite/command.hpp"
#include "andesite/data.hpp"
#include "andesite/hero.hpp"
#include "andesite/save.hpp"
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
    /// The server said every required boss is slain (the ending), and when.
    bool gameComplete() const { return gameCompleteAt_ != 0; }
    uint32_t gameCompleteAt() const { return gameCompleteAt_; }

    /// Outcomes of requests (sounds, messages), oldest first, with when they arrived.
    struct FeedbackEvent {
        Feedback what;
        uint8_t arg;
        uint32_t at;
        uint32_t seq; // counts every event ever heard (listeners that do not clear keep their place)
    };
    const std::vector<FeedbackEvent>& feedback() const { return feedback_; }
    /// Presentation drains them once heard.
    void clearFeedback() { feedback_.clear(); }

    /// The character to bring into the game: sent once, right after the Welcome.
    void setCharacter(std::optional<CharacterSave> save) { save_ = std::move(save); }
    /// The server applied our save (from then on, saving our own hero is safe).
    bool characterRestored() const { return restored_; }
    /// The local hero as a save, from the latest snapshot (nothing before it is restored).
    std::optional<CharacterSave> currentSave() const {
        const Snapshot* s = latest();
        if (!restored_ || s == nullptr || localPlayerId_ < 0 || localPlayerId_ >= Config::MaxPlayers) return std::nullopt;
        const SnapshotHero& me = s->heroes[static_cast<size_t>(localPlayerId_)];
        if (!me.connected) return std::nullopt;
        Progression p;
        p.level = me.level;
        p.xp = s->self.xp;
        p.statPoints = s->self.statPoints;
        p.skillPoints = s->self.skillPoints;
        for (size_t i = 0; i < p.stats.size(); i++) p.stats[i] = s->self.stats[i];
        for (uint8_t b : s->self.defeatedBosses) p.defeatedBosses.push_back(b);
        Inventory inv;
        inv.bag = s->self.bag;
        inv.equipped = s->self.equipped;
        inv.belt = s->self.belt;
        inv.gold = static_cast<int>(s->self.gold);
        return makeSave(data_, p, inv, s->self.skillRanks);
    }

    /// A request for the server (inventory, shop, progression). Sent on the reliable channel
    /// by whoever owns the GameClient (see takeOutgoing).
    void request(const ClientRequest& r) { outgoing_.push_back(encodeRequest(r)); }
    /// Messages waiting to be sent (the app hands them to GameClient::sendMessage).
    std::vector<std::vector<uint8_t>> takeOutgoing() { return std::exchange(outgoing_, {}); }

    void onConnected(int playerId) override { localPlayerId_ = playerId; }

    void onMessage(std::span<const uint8_t> message) override {
        if (message.empty()) return;
        switch (static_cast<ServerMessage>(message[0])) {
        case ServerMessage::Welcome: {
            Welcome w;
            if (!decodeWelcome(message, w)) return;
            dataMismatch_ = w.dataHash != data_.contentHash() || w.gameVersion != GameVersion;
            if (!world_ || world_->seed() != w.worldSeed) world_ = std::make_unique<World>(data_, w.worldSeed);
            if (!dataMismatch_) {
                if (save_) {
                    std::vector<uint8_t> m{static_cast<uint8_t>(ClientMessage::Restore)};
                    const auto bytes = encodeSave(*save_);
                    m.insert(m.end(), bytes.begin(), bytes.end());
                    outgoing_.push_back(std::move(m));
                } else {
                    restored_ = true; // a new character: nothing to wait for
                }
            }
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
        case ServerMessage::Feedback:
            if (message.size() >= 3) {
                const auto what = static_cast<Feedback>(message[1]);
                if (what == Feedback::Restored) restored_ = true;
                if (feedback_.size() < 64) feedback_.push_back({what, message[2], nowMs_, ++feedbackSeq_});
            }
            break;
        case ServerMessage::GameComplete:
            if (gameCompleteAt_ == 0) gameCompleteAt_ = std::max<uint32_t>(nowMs_, 1);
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
    uint32_t gameCompleteAt_ = 0;
    std::vector<FeedbackEvent> feedback_;
    uint32_t feedbackSeq_ = 0;
    std::optional<CharacterSave> save_;
    bool restored_ = false;
    std::vector<std::vector<uint8_t>> outgoing_;

    HeroMotion<S> local_{};
    bool hasPrediction_ = false;
};

} // namespace andesite
