#pragma once
#include <array>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

#include "bg/bytes.hpp"
#include "bg/delta.hpp"
#include "bg/ledger.hpp"
#include "bg/net.hpp"
#include "bg/reliable.hpp"
#include "bg/sim.hpp"

namespace bg {

template <class TCommand>
struct PlayerInput {
    int playerId;
    TCommand command;
};

/// Reliable, ordered messages from the simulation to one player (inventory contents, a world
/// seed, a chat line): anything that must arrive exactly once rather than be in the next snapshot.
class IMessageSender {
public:
    virtual ~IMessageSender() = default;
    virtual void sendMessage(int playerId, std::span<const uint8_t> message) = 0;
};

/// The game's authoritative simulation, as the generic server sees it.
template <class TCommand>
class IServerSimulation {
public:
    virtual ~IServerSimulation() = default;

    virtual int maxPlayers() const = 0;
    virtual int ticksPerSecond() const = 0;
    /// Send a snapshot every this many ticks (clients interpolate in between).
    virtual int snapshotIntervalTicks() const { return 1; }

    /// Called once, before anything else: where the simulation sends reliable messages.
    virtual void bindMessages(IMessageSender&) {}
    /// A reliable message from a player: one-shot actions such as buying an item or spending a
    /// point, which must happen exactly once. Delivered in order, just before the next tick.
    virtual void onMessage(int, std::span<const uint8_t>) {}

    virtual void onPlayerJoined(int playerId) = 0;
    virtual void onPlayerLeft(int playerId) = 0;

    /// Clamp or reject anything a legitimate client could not have sent.
    virtual TCommand sanitize(const TCommand& command) const = 0;

    /// Advance one tick. Every connected player has exactly one input.
    virtual void tick(int tick, std::span<const PlayerInput<TCommand>> inputs) = 0;

    /// Serialize the state `forPlayer` may see (up to protocol::MaxSnapshotSize). Returns bytes
    /// written. Snapshots travel delta-encoded against one the client has: keep the layout stable
    /// (fixed slots, or entities sorted by id) and unchanged state costs almost nothing.
    virtual size_t writeSnapshot(int forPlayer, std::span<uint8_t> destination) const = 0;

    virtual uint64_t stateHash() const = 0;
};

/// Generic authoritative server: connections, per-player command queues, fixed ticks,
/// delta-encoded snapshots, and a reliable message stream per player. Commands are opaque
/// TCommand values; it never looks inside them. Its only input is the ledger, so a journaled
/// server replays exactly.
template <class TCommand>
class GameServer final : public IMessageSender {
public:
    GameServer(IPacketSender& sender, IServerSimulation<TCommand>& simulation, uint32_t timeoutMs = 5000)
        : sender_(sender), sim_(simulation), ticker_(simulation.ticksPerSecond()), timeoutMs_(timeoutMs),
          slots_(static_cast<size_t>(simulation.maxPlayers())), inputs_(static_cast<size_t>(simulation.maxPlayers())),
          snapshot_(protocol::MaxSnapshotSize) {
        sim_.bindMessages(*this);
    }

    std::function<void(const std::string&)> log;

    int currentTick() const { return ticker_.currentTick(); }
    int playerCount() const { return static_cast<int>(peerToPlayer_.size()); }
    /// Every byte sent so far (all players): for bandwidth checks.
    uint64_t bytesSent() const { return bytesSent_; }
    /// Reliable bytes queued for a player and not yet acknowledged.
    size_t pendingMessageBytes(int playerId) const {
        return playerId >= 0 && static_cast<size_t>(playerId) < slots_.size() ? slots_[static_cast<size_t>(playerId)].channel.pendingBytes() : 0;
    }

    void sendMessage(int playerId, std::span<const uint8_t> message) override {
        if (playerId >= 0 && static_cast<size_t>(playerId) < slots_.size() && slot(playerId).inUse()) slot(playerId).channel.send(message);
    }

    void processFrame(const FrameEventBuffer& frame) {
        const uint32_t now = frame.frameTime();

        for (const Event& e : frame.events())
            if (e.type == EventType::Packet) handlePacket(e.a, frame.payload(e), now);

        dropTimedOut(now);

        const int due = ticker_.due(now);
        for (int i = 0; i < due; i++) {
            deliverMessages();
            runTick(ticker_.next());
        }
        if (due > 0 && currentTick() - lastSnapshotTick_ >= std::max(1, sim_.snapshotIntervalTicks())) {
            lastSnapshotTick_ = currentTick();
            sendSnapshots(now);
        }
    }

private:
    static constexpr size_t QueueCapacity = 16;
    static constexpr size_t QueueHighWater = 4; // more queued than this: the client is ahead, drop the backlog
    static constexpr size_t QueueTarget = 2;

    struct Queued {
        int tick = 0;
        TCommand command{};
    };

    struct Sent {
        int tick = 0;
        std::vector<uint8_t> bytes;
    };

    struct Slot {
        int peer = -1;
        uint32_t lastHeardMs = 0;
        int lastReceivedTick = 0;
        int lastConsumedTick = 0;
        TCommand lastCommand{};
        std::array<Queued, QueueCapacity> queue{};
        size_t head = 0;
        size_t count = 0;
        ReliableChannel channel;
        std::vector<std::vector<uint8_t>> inbox; // complete messages waiting for the next tick
        int snapshotAck = 0;                     // newest snapshot the client has rebuilt
        std::array<Sent, protocol::SnapshotHistory> history{};

        bool inUse() const { return peer >= 0; }

        void enqueue(int tick, const TCommand& command) {
            if (count == QueueCapacity) dequeue();
            queue[(head + count) % QueueCapacity] = {tick, command};
            count++;
        }

        Queued dequeue() {
            Queued item = queue[head];
            head = (head + 1) % QueueCapacity;
            count--;
            return item;
        }

        void reset() { *this = Slot{}; }
    };

    void handlePacket(int peer, std::span<const uint8_t> data, uint32_t now) {
        if (data.empty()) return;
        const auto type = static_cast<MessageType>(data[0]);
        auto found = peerToPlayer_.find(peer);
        int player = found != peerToPlayer_.end() ? found->second : -1;

        if (type == MessageType::Hello) {
            if (data.size() < 2 || data[1] != protocol::Version) {
                sendBuffer_[0] = static_cast<uint8_t>(MessageType::WrongVersion);
                sendBuffer_[1] = protocol::Version;
                send(peer, std::span(sendBuffer_.data(), 2));
                return;
            }
            if (player < 0) {
                player = findFreeSlot();
                if (player < 0) {
                    sendSingle(peer, MessageType::ServerFull);
                    return;
                }
                join(peer, player, now);
            }
            slot(player).lastHeardMs = now;
            sendBuffer_[0] = static_cast<uint8_t>(MessageType::Welcome);
            sendBuffer_[1] = static_cast<uint8_t>(player);
            send(peer, std::span(sendBuffer_.data(), 2));
            return;
        }

        if (player < 0) return;
        Slot& s = slot(player);
        s.lastHeardMs = now;

        switch (type) {
        case MessageType::Commands: receiveCommands(s, data, now); break;
        case MessageType::Bye: remove(player, "left"); break;
        default: break;
        }
    }

    void receiveCommands(Slot& s, std::span<const uint8_t> data, uint32_t now) {
        if (data.size() < protocol::CommandsHeaderSize) return;
        s.snapshotAck = std::max(s.snapshotAck, bytes::readI32(data.subspan(1)));

        const size_t section = s.channel.readSection(data.subspan(protocol::CommandsHeaderSize), now);
        if (section == 0) return;
        for (std::vector<uint8_t> message; s.channel.receive(message);) s.inbox.push_back(std::move(message));

        size_t offset = protocol::CommandsHeaderSize + section;
        if (offset >= data.size()) return;
        const size_t count = data[offset++];
        const size_t size = CommandCodec<TCommand>::Size;
        for (size_t i = 0; i < count && offset + 4 + size <= data.size(); i++, offset += 4 + size) {
            const int tick = bytes::readI32(data.subspan(offset));
            if (tick <= s.lastReceivedTick) continue; // a redundant copy we already have
            s.lastReceivedTick = tick;
            s.enqueue(tick, sim_.sanitize(CommandCodec<TCommand>::read(data.subspan(offset + 4, size))));
        }
    }

    void deliverMessages() {
        for (size_t id = 0; id < slots_.size(); id++) {
            Slot& s = slots_[id];
            if (!s.inUse() || s.inbox.empty()) continue;
            for (const auto& message : s.inbox) sim_.onMessage(static_cast<int>(id), message);
            s.inbox.clear();
        }
    }

    void runTick(int tick) {
        size_t n = 0;
        for (size_t id = 0; id < slots_.size(); id++) {
            Slot& s = slots_[id];
            if (!s.inUse()) continue;

            if (s.count > QueueHighWater)
                while (s.count > QueueTarget) s.dequeue();

            // No command arrived in time: repeat the last one, as if the input were still held.
            if (s.count > 0) {
                Queued q = s.dequeue();
                s.lastConsumedTick = q.tick;
                s.lastCommand = q.command;
            }
            inputs_[n++] = {static_cast<int>(id), s.lastCommand};
        }
        sim_.tick(tick, std::span(inputs_.data(), n));
    }

    void sendSnapshots(uint32_t now) {
        const int tick = currentTick();
        for (size_t id = 0; id < slots_.size(); id++) {
            Slot& s = slots_[id];
            if (!s.inUse()) continue;

            const size_t length = std::min(sim_.writeSnapshot(static_cast<int>(id), snapshot_), snapshot_.size());
            const std::span<const uint8_t> current(snapshot_.data(), length);

            // Delta against the newest snapshot the client says it has, if we still remember it.
            const Sent& candidate = s.history[static_cast<size_t>(s.snapshotAck) % protocol::SnapshotHistory];
            const bool haveBase = s.snapshotAck > 0 && candidate.tick == s.snapshotAck;
            encoded_.clear();
            delta::encode(haveBase ? std::span<const uint8_t>(candidate.bytes) : std::span<const uint8_t>{}, current, encoded_);

            Sent& record = s.history[static_cast<size_t>(tick) % protocol::SnapshotHistory];
            record.tick = tick;
            record.bytes.assign(current.begin(), current.end());

            sendFragments(s, tick, haveBase ? s.snapshotAck : 0, now);
        }
    }

    void sendFragments(Slot& s, int tick, int baseTick, uint32_t now) {
        constexpr size_t Header = protocol::SnapshotHeaderSize;
        std::span<uint8_t> buffer(sendBuffer_);

        // The first fragment carries reliable data; the rest only acknowledgements.
        const size_t firstSection = s.channel.writeSection(buffer.subspan(Header), protocol::ReliableBudget, now);
        const size_t firstRoom = protocol::MaxPacketSize - Header - firstSection;
        const size_t room = protocol::MaxPacketSize - Header - ReliableChannel::SectionHeaderSize;
        const size_t rest = encoded_.size() > firstRoom ? encoded_.size() - firstRoom : 0;
        const size_t fragments = 1 + (rest + room - 1) / room;
        if (fragments > protocol::MaxSnapshotFragments) {
            if (log) log("snapshot too large to send: " + std::to_string(encoded_.size()) + " bytes");
            return; // the reliable bytes just written are resent later
        }

        size_t offset = 0;
        for (size_t f = 0; f < fragments; f++) {
            buffer[0] = static_cast<uint8_t>(MessageType::Snapshot);
            bytes::writeI32(buffer.subspan(1), tick);
            bytes::writeI32(buffer.subspan(5), s.lastConsumedTick);
            bytes::writeI32(buffer.subspan(9), baseTick);
            buffer[13] = static_cast<uint8_t>(f);
            buffer[14] = static_cast<uint8_t>(fragments);
            const size_t section = f == 0 ? firstSection : s.channel.writeSection(buffer.subspan(Header), 0, now);
            size_t at = Header + section;
            const size_t chunk = std::min(encoded_.size() - offset, protocol::MaxPacketSize - at);
            std::copy_n(encoded_.begin() + static_cast<std::ptrdiff_t>(offset), chunk, buffer.begin() + static_cast<std::ptrdiff_t>(at));
            offset += chunk;
            at += chunk;
            send(s.peer, buffer.first(at));
        }
    }

    void join(int peer, int player, uint32_t now) {
        Slot& s = slot(player);
        s.reset();
        s.peer = peer;
        s.lastHeardMs = now;
        peerToPlayer_[peer] = player;
        sim_.onPlayerJoined(player);
        if (log) log("player " + std::to_string(player) + " joined (peer " + std::to_string(peer) + ")");
    }

    void remove(int player, const char* reason) {
        Slot& s = slot(player);
        peerToPlayer_.erase(s.peer);
        s.reset();
        sim_.onPlayerLeft(player);
        if (log) log("player " + std::to_string(player) + " " + reason);
    }

    void dropTimedOut(uint32_t now) {
        for (size_t id = 0; id < slots_.size(); id++)
            if (slots_[id].inUse() && now - slots_[id].lastHeardMs > timeoutMs_) remove(static_cast<int>(id), "timed out");
    }

    int findFreeSlot() const {
        for (size_t id = 0; id < slots_.size(); id++)
            if (!slots_[id].inUse()) return static_cast<int>(id);
        return -1;
    }

    void sendSingle(int peer, MessageType type) {
        sendBuffer_[0] = static_cast<uint8_t>(type);
        send(peer, std::span(sendBuffer_.data(), 1));
    }

    void send(int peer, std::span<const uint8_t> data) {
        bytesSent_ += data.size();
        sender_.send(peer, data);
    }

    Slot& slot(int player) { return slots_[static_cast<size_t>(player)]; }

    IPacketSender& sender_;
    IServerSimulation<TCommand>& sim_;
    FixedTicker ticker_;
    uint32_t timeoutMs_;
    std::vector<Slot> slots_;
    std::unordered_map<int, int> peerToPlayer_; // lookups only, never iterated
    std::vector<PlayerInput<TCommand>> inputs_;
    std::array<uint8_t, protocol::MaxPacketSize> sendBuffer_{};
    std::vector<uint8_t> snapshot_;
    std::vector<uint8_t> encoded_;
    int lastSnapshotTick_ = 0;
    uint64_t bytesSent_ = 0;
};

} // namespace bg
