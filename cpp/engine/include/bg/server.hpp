#pragma once
#include <array>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

#include "bg/bytes.hpp"
#include "bg/ledger.hpp"
#include "bg/net.hpp"
#include "bg/sim.hpp"

namespace bg {

template <class TCommand>
struct PlayerInput {
    int playerId;
    TCommand command;
};

/// The game's authoritative simulation, as the generic server sees it.
template <class TCommand>
class IServerSimulation {
public:
    virtual ~IServerSimulation() = default;

    virtual int maxPlayers() const = 0;
    virtual int ticksPerSecond() const = 0;

    virtual void onPlayerJoined(int playerId) = 0;
    virtual void onPlayerLeft(int playerId) = 0;

    /// Clamp or reject anything a legitimate client could not have sent.
    virtual TCommand sanitize(const TCommand& command) const = 0;

    /// Advance one tick. Every connected player has exactly one input.
    virtual void tick(int tick, std::span<const PlayerInput<TCommand>> inputs) = 0;

    /// Serialize the state `forPlayer` may see. Returns bytes written.
    virtual size_t writeSnapshot(int forPlayer, std::span<uint8_t> destination) const = 0;

    virtual uint64_t stateHash() const = 0;
};

/// Generic authoritative server: connections, per-player command queues, fixed ticks,
/// snapshots. Commands are opaque TCommand values; it never looks inside them. Its only
/// input is the ledger, so a journaled server replays exactly.
template <class TCommand>
class GameServer {
public:
    GameServer(IPacketSender& sender, IServerSimulation<TCommand>& simulation, uint32_t timeoutMs = 5000)
        : sender_(sender), sim_(simulation), ticker_(simulation.ticksPerSecond()), timeoutMs_(timeoutMs),
          slots_(static_cast<size_t>(simulation.maxPlayers())), inputs_(static_cast<size_t>(simulation.maxPlayers())) {}

    std::function<void(const std::string&)> log;

    int currentTick() const { return ticker_.currentTick(); }
    int playerCount() const { return static_cast<int>(peerToPlayer_.size()); }

    void processFrame(const FrameEventBuffer& frame) {
        const uint32_t now = frame.frameTime();

        for (const Event& e : frame.events())
            if (e.type == EventType::Packet) handlePacket(e.a, frame.payload(e), now);

        dropTimedOut(now);

        const int due = ticker_.due(now);
        for (int i = 0; i < due; i++) runTick(ticker_.next());
        if (due > 0) sendSnapshots();
    }

private:
    static constexpr size_t QueueCapacity = 16;
    static constexpr size_t QueueHighWater = 4; // more queued than this: the client is ahead, drop the backlog
    static constexpr size_t QueueTarget = 2;

    struct Queued {
        int tick = 0;
        TCommand command{};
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
            sender_.send(peer, std::span(sendBuffer_.data(), 2));
            return;
        }

        if (player < 0) return;
        Slot& s = slot(player);
        s.lastHeardMs = now;

        switch (type) {
        case MessageType::Commands: receiveCommands(s, data); break;
        case MessageType::Bye: remove(player, "left"); break;
        default: break;
        }
    }

    void receiveCommands(Slot& s, std::span<const uint8_t> data) {
        if (data.size() < 2) return;
        const size_t count = data[1];
        const size_t size = CommandCodec<TCommand>::Size;
        size_t offset = 2;

        for (size_t i = 0; i < count && offset + 4 + size <= data.size(); i++, offset += 4 + size) {
            const int tick = bytes::readI32(data.subspan(offset));
            if (tick <= s.lastReceivedTick) continue; // a redundant copy we already have
            s.lastReceivedTick = tick;
            s.enqueue(tick, sim_.sanitize(CommandCodec<TCommand>::read(data.subspan(offset + 4, size))));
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

    void sendSnapshots() {
        std::span<uint8_t> buffer(sendBuffer_);
        for (size_t id = 0; id < slots_.size(); id++) {
            const Slot& s = slots_[id];
            if (!s.inUse()) continue;

            buffer[0] = static_cast<uint8_t>(MessageType::Snapshot);
            bytes::writeI32(buffer.subspan(1), currentTick());
            bytes::writeI32(buffer.subspan(5), s.lastConsumedTick);
            const size_t length = sim_.writeSnapshot(static_cast<int>(id), buffer.subspan(protocol::SnapshotHeaderSize));
            sender_.send(s.peer, buffer.first(protocol::SnapshotHeaderSize + length));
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
        sender_.send(peer, std::span(sendBuffer_.data(), 1));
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
};

} // namespace bg
