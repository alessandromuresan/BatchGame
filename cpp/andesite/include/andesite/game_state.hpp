#pragma once
// What the player's side knows about the game: the world, the last two snapshots, the local
// hero, outcomes of requests. The controller, view, UI, sound and bots read only this, so they
// do not care where it comes from:
//   ClientGame  a server elsewhere: decoded snapshots and a predicted hero (multiplayer)
//   LocalGame   the simulation in this process, called directly (solo; the PlayStation 1)
#include <algorithm>
#include <array>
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

namespace andesite {

/// The Restore message: brings a saved character into the game, once, right after joining.
inline std::vector<uint8_t> encodeRestore(const CharacterSave& save) {
    std::vector<uint8_t> m{static_cast<uint8_t>(ClientMessage::Restore)};
    const auto bytes = encodeSave(save);
    m.insert(m.end(), bytes.begin(), bytes.end());
    return m;
}

template <bg::SimScalar S>
class GameState {
public:
    explicit GameState(const GameData& data) : data_(data) {}
    virtual ~GameState() = default;
    GameState(const GameState&) = delete;
    GameState& operator=(const GameState&) = delete;

    /// Asks the simulation for something (inventory, shop, progression). It happens exactly
    /// once, just before a coming tick.
    virtual void request(const ClientRequest& r) = 0;
    /// Null until the game has started.
    virtual const World* world() const = 0;

    const GameData& data() const { return data_; }
    int localPlayerId() const { return localPlayerId_; }
    /// Whether the local hero is in the game (localHero is only valid then).
    bool hasHero() const { return hasHero_; }
    const HeroMotion<S>& localHero() const { return local_; }

    const Snapshot* latest() const { return hasLatest_ ? &snapshots_[latest_] : nullptr; }
    const Snapshot* previous() const { return hasPrevious_ ? &snapshots_[1 - latest_] : nullptr; }
    uint32_t latestReceivedAt() const { return latestReceivedAt_; }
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

    /// The saved character, if any, was applied (from then on, saving our own hero is safe).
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

protected:
    /// The older snapshot, to be overwritten and then published as the latest.
    Snapshot& spareSnapshot() { return snapshots_[1 - latest_]; }
    void publishSnapshot(uint32_t nowMs) {
        hasPrevious_ = hasLatest_;
        hasLatest_ = true;
        latest_ = 1 - latest_;
        latestReceivedAt_ = nowMs;
    }

    /// Something that happened, reported by the simulation.
    void hear(std::span<const uint8_t> message) {
        if (message.empty()) return;
        switch (static_cast<ServerMessage>(message[0])) {
        case ServerMessage::Welcome: break; // the client's business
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

    const GameData& data_;
    int localPlayerId_ = -1;
    uint32_t nowMs_ = 0;
    HeroMotion<S> local_{};
    bool hasHero_ = false;
    bool restored_ = false;

private:
    std::array<Snapshot, 2> snapshots_{};
    size_t latest_ = 0;
    bool hasLatest_ = false;
    bool hasPrevious_ = false;
    uint32_t latestReceivedAt_ = 0;
    uint32_t lastTravelAt_ = 0;
    int bossSlain_ = -1;
    uint32_t bossSlainAt_ = 0;
    uint32_t diedAt_ = 0;
    uint32_t gameCompleteAt_ = 0;
    std::vector<FeedbackEvent> feedback_;
    uint32_t feedbackSeq_ = 0;
};

} // namespace andesite
