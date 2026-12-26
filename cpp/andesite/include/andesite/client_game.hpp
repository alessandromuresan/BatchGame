#pragma once
// Client side of a networked game: builds the world from the server's Welcome, decodes its
// snapshots, predicts the local hero with the same stepHero the server runs and reconciles on
// every snapshot. No rendering here (see view.hpp): this part stays in S.
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "andesite/game_state.hpp"
#include "bg/client.hpp"

namespace andesite {

template <bg::SimScalar S>
class ClientGame final : public GameState<S>, public bg::IClientGame<HeroCommand> {
public:
    using O = bg::ScalarOps<S>;
    using M = Motion<S>;

    explicit ClientGame(const GameData& data) : GameState<S>(data) {
        heroSpeed_ = O::divInt(toScalar<S>(data_.character("Hero").moveSpeed), Config::TicksPerSecond);
    }

    const World* world() const override { return world_.get(); }
    bool dataMismatch() const { return dataMismatch_; }

    /// The character to bring into the game: sent once, right after the Welcome.
    void setCharacter(std::optional<CharacterSave> save) { save_ = std::move(save); }

    /// Sent on the reliable channel by whoever owns the GameClient (see takeOutgoing).
    void request(const ClientRequest& r) override { outgoing_.push_back(encodeRequest(r)); }
    /// Messages waiting to be sent (the app hands them to GameClient::sendMessage).
    std::vector<std::vector<uint8_t>> takeOutgoing() { return std::exchange(outgoing_, {}); }

    void onConnected(int playerId) override { localPlayerId_ = playerId; }

    void onMessage(std::span<const uint8_t> message) override {
        if (message.empty()) return;
        if (static_cast<ServerMessage>(message[0]) != ServerMessage::Welcome) {
            this->hear(message);
            return;
        }
        Welcome w;
        if (!decodeWelcome(message, w)) return;
        dataMismatch_ = w.dataHash != data_.contentHash() || w.gameVersion != GameVersion;
        if (!world_ || world_->seed() != w.worldSeed) world_ = std::make_unique<World>(data_, w.worldSeed);
        if (dataMismatch_) return;
        if (save_) outgoing_.push_back(encodeRestore(*save_));
        else restored_ = true; // a new character: nothing to wait for
    }

    void onSnapshot(int, std::span<const uint8_t> payload, std::span<const bg::TickCommand<HeroCommand>> unacked, uint32_t nowMs) override {
        nowMs_ = nowMs;
        Snapshot decoded;
        if (!readSnapshot(payload, decoded)) return;
        this->spareSnapshot() = std::move(decoded);
        this->publishSnapshot(nowMs);

        // Reconcile: start from the authoritative state, re-apply what the server hasn't seen.
        if (localPlayerId_ < 0 || localPlayerId_ >= Config::MaxPlayers || !world_) {
            hasHero_ = false;
            return;
        }
        const SnapshotHero& me = this->latest()->heroes[static_cast<size_t>(localPlayerId_)];
        hasHero_ = me.connected;
        if (!hasHero_) return;
        local_.connected = true;
        local_.alive = !me.dead;
        local_.push = {M::fromSixteenths(me.pushX), M::fromSixteenths(me.pushY)};
        local_.region = me.region;
        local_.travelSeq = me.travelSeq;
        local_.position = {M::fromSixteenths(me.x), M::fromSixteenths(me.y)};
        local_.facing = me.facing;
        for (const auto& pending : unacked) stepHero(*world_, local_, pending.command, heroSpeed_);
    }

    void predict(int, const HeroCommand& command) override {
        if (hasHero_ && world_) stepHero(*world_, local_, command, heroSpeed_);
    }

private:
    using GameState<S>::data_;
    using GameState<S>::localPlayerId_;
    using GameState<S>::nowMs_;
    using GameState<S>::local_;
    using GameState<S>::hasHero_;
    using GameState<S>::restored_;

    std::unique_ptr<World> world_;
    bool dataMismatch_ = false;
    S heroSpeed_{};
    std::optional<CharacterSave> save_;
    std::vector<std::vector<uint8_t>> outgoing_;
};

} // namespace andesite
