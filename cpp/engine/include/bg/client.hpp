#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <span>

#include "bg/bytes.hpp"
#include "bg/ledger.hpp"
#include "bg/net.hpp"
#include "bg/sim.hpp"

namespace bg {

template <class TCommand>
struct TickCommand {
    int tick = 0;
    TCommand command{};
};

/// The translation layer: raw input events in, game commands out. Bindings, sensitivity
/// and anything else per-user live here, on the client only.
template <class TCommand>
class ICommandMapper {
public:
    virtual ~ICommandMapper() = default;
    /// Called once per frame with that frame's events.
    virtual void consume(const FrameEventBuffer& frame) = 0;
    /// Called once per client tick (possibly several times per frame).
    virtual TCommand build(int tick) = 0;
};

/// The game's client side: what it does with snapshots and how it predicts.
template <class TCommand>
class IClientGame {
public:
    virtual ~IClientGame() = default;

    virtual void onConnected(int playerId) = 0;

    /// A newer authoritative snapshot arrived. `unacked` holds the commands the server has not
    /// applied yet, oldest first: re-apply them on top of the snapshot to reconcile.
    virtual void onSnapshot(int serverTick, std::span<const uint8_t> payload,
                            std::span<const TickCommand<TCommand>> unacked, uint32_t nowMs) = 0;

    /// Apply a just-issued command locally, before the server confirms it.
    virtual void predict(int tick, const TCommand& command) = 0;
};

enum class ConnectionState { Connecting, Connected, Rejected, Disconnected };

/// Generic client: handshake, one command per fixed tick, redundant sends, and the command
/// history needed for prediction and reconciliation.
template <class TCommand>
class GameClient {
public:
    GameClient(IPacketSender& sender, ICommandMapper<TCommand>& mapper, IClientGame<TCommand>& game, int ticksPerSecond)
        : sender_(sender), mapper_(mapper), game_(game), ticker_(ticksPerSecond) {}

    ConnectionState state() const { return state_; }
    int playerId() const { return playerId_; }
    int lastAckedTick() const { return lastAckedTick_; }

    void processFrame(const FrameEventBuffer& frame) {
        const uint32_t now = frame.frameTime();

        // Packets first, so prediction for this frame's ticks starts from the freshest snapshot.
        for (const Event& e : frame.events())
            if (e.type == EventType::Packet && e.a == ServerPeer) handlePacket(frame.payload(e), now);

        mapper_.consume(frame);

        if (state_ == ConnectionState::Connecting && (!helloSent_ || now - lastHelloMs_ >= HelloIntervalMs)) {
            helloSent_ = true;
            lastHelloMs_ = now;
            sendSingle(MessageType::Hello);
        }
        if (state_ != ConnectionState::Connected) return;

        const int due = ticker_.due(now);
        if (due == 0) return;
        for (int i = 0; i < due; i++) {
            const int tick = ticker_.next();
            const TCommand command = mapper_.build(tick);
            history_[index(tick)] = {tick, command};
            newestTick_ = tick;
            game_.predict(tick, command);
        }
        sendCommands(std::max(MinRedundancy, due));
    }

    void disconnect() {
        if (state_ != ConnectionState::Connected) return;
        sendSingle(MessageType::Bye);
        state_ = ConnectionState::Disconnected;
    }

private:
    static constexpr int ServerPeer = 0;
    static constexpr int HistorySize = 128;
    static constexpr int MinRedundancy = 3; // every packet repeats the last few commands: one lost packet loses nothing
    static constexpr uint32_t HelloIntervalMs = 250;

    static size_t index(int tick) { return static_cast<size_t>(tick % HistorySize); }

    void handlePacket(std::span<const uint8_t> data, uint32_t now) {
        if (data.empty()) return;
        switch (static_cast<MessageType>(data[0])) {
        case MessageType::Welcome:
            if (state_ != ConnectionState::Connecting || data.size() < 2) return;
            state_ = ConnectionState::Connected;
            playerId_ = data[1];
            game_.onConnected(playerId_);
            break;

        case MessageType::ServerFull:
            if (state_ == ConnectionState::Connecting) state_ = ConnectionState::Rejected;
            break;

        case MessageType::Snapshot: {
            if (state_ != ConnectionState::Connected || data.size() < protocol::SnapshotHeaderSize) return;
            const int serverTick = bytes::readI32(data.subspan(1));
            if (hasSnapshot_ && serverTick <= lastSnapshotTick_) return; // stale or reordered
            hasSnapshot_ = true;
            lastSnapshotTick_ = serverTick;
            lastAckedTick_ = bytes::readI32(data.subspan(5));
            const size_t unacked = collectUnacked(lastAckedTick_);
            game_.onSnapshot(serverTick, data.subspan(protocol::SnapshotHeaderSize), std::span(unacked_.data(), unacked), now);
            break;
        }

        default: break;
        }
    }

    size_t collectUnacked(int ackedTick) {
        size_t n = 0;
        for (int t = std::max(ackedTick + 1, newestTick_ - HistorySize + 1); t <= newestTick_; t++)
            if (history_[index(t)].tick == t) unacked_[n++] = history_[index(t)];
        return n;
    }

    void sendCommands(int count) {
        const size_t size = CommandCodec<TCommand>::Size;
        const int maxFit = static_cast<int>((protocol::MaxPacketSize - 2) / (4 + size));
        count = std::min({count, HistorySize, maxFit});

        std::span<uint8_t> buffer(sendBuffer_);
        buffer[0] = static_cast<uint8_t>(MessageType::Commands);
        size_t offset = 2;
        uint8_t written = 0;
        for (int t = std::max(1, newestTick_ - count + 1); t <= newestTick_; t++) {
            const auto& entry = history_[index(t)];
            if (entry.tick != t) continue;
            bytes::writeI32(buffer.subspan(offset), t);
            CommandCodec<TCommand>::write(buffer.subspan(offset + 4, size), entry.command);
            offset += 4 + size;
            written++;
        }
        buffer[1] = written;
        sender_.send(ServerPeer, buffer.first(offset));
    }

    void sendSingle(MessageType type) {
        sendBuffer_[0] = static_cast<uint8_t>(type);
        sender_.send(ServerPeer, std::span(sendBuffer_.data(), 1));
    }

    IPacketSender& sender_;
    ICommandMapper<TCommand>& mapper_;
    IClientGame<TCommand>& game_;
    FixedTicker ticker_;
    std::array<TickCommand<TCommand>, HistorySize> history_{};
    std::array<TickCommand<TCommand>, HistorySize> unacked_{};
    std::array<uint8_t, protocol::MaxPacketSize> sendBuffer_{};
    ConnectionState state_ = ConnectionState::Connecting;
    int playerId_ = -1;
    int lastAckedTick_ = 0;
    int newestTick_ = 0;
    int lastSnapshotTick_ = 0;
    bool hasSnapshot_ = false;
    uint32_t lastHelloMs_ = 0;
    bool helloSent_ = false;
};

} // namespace bg
