#pragma once
// What the game's simulation looks like to whatever drives it: the networked server, or a solo
// game that calls it directly. No networking here.
#include <cstdint>
#include <span>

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

} // namespace bg
