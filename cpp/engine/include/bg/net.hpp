#pragma once
#include <cstdint>
#include <cstring>
#include <deque>
#include <memory>
#include <span>
#include <type_traits>
#include <vector>

#include "bg/ledger.hpp"

namespace bg {

/// Outbound side of a transport. Output is never journaled: replays use NullPacketSender.
class IPacketSender {
public:
    virtual ~IPacketSender() = default;
    /// Sends a datagram to a peer. On a client, the server is peer 0.
    virtual void send(int peer, std::span<const uint8_t> data) = 0;
};

/// A datagram transport. Inbound packets enter the ledger as Packet events (a = peer id).
class ITransport : public IEventProducer, public IPacketSender {};

class NullPacketSender final : public IPacketSender {
public:
    static NullPacketSender& instance() {
        static NullPacketSender sender;
        return sender;
    }
    void send(int, std::span<const uint8_t>) override {}
};

enum class MessageType : uint8_t {
    Hello = 1,        // client -> server: [type][protocol version u8]
    Welcome = 2,      // server -> client: [type][player id u8]
    Commands = 3,     // client -> server: [type][snapshot ack i32][reliable section][count u8] then count x ([tick i32][command])
    Snapshot = 4,     // server -> client: [type][server tick i32][acked command tick i32][base tick i32]
                      //                   [fragment u8][fragment count u8][reliable section][delta bytes]
    Bye = 5,          // client -> server: [type]
    ServerFull = 6,   // server -> client: [type]
    WrongVersion = 7, // server -> client: [type][server's protocol version u8]
};

namespace protocol {
constexpr uint8_t Version = 2;
/// Stay under a typical MTU so datagrams are never fragmented by IP.
constexpr size_t MaxPacketSize = 1200;
constexpr size_t SnapshotHeaderSize = 15;
constexpr size_t CommandsHeaderSize = 5;
/// The largest snapshot a game may write; it travels delta-encoded, split across packets.
constexpr size_t MaxSnapshotSize = 64 * 1024;
constexpr size_t MaxSnapshotFragments = 255;
/// Most reliable-stream bytes one packet carries; the rest is left for snapshots or commands.
constexpr size_t ReliableBudget = 512;
/// Snapshots both ends remember, as delta baselines.
constexpr size_t SnapshotHistory = 32;
} // namespace protocol

/// Network conditions for the loopback network (tests): seeded, so runs repeat exactly.
struct NetworkConditions {
    uint32_t latencyMs = 0;
    uint32_t jitterMs = 0;    // extra random delay, 0..jitter: this is what reorders packets
    int lossPercent = 0;
    int duplicatePercent = 0;
    uint32_t seed = 0xC0FFEEu;
};

/// Serializes any trivially copyable command as raw bytes. Every target we care about
/// (x86, ARM, the PS1's MIPS) is little-endian; give command structs 1-byte packing.
template <class T>
struct CommandCodec {
    static_assert(std::is_trivially_copyable_v<T>, "commands must be plain data");
    static constexpr size_t Size = sizeof(T);

    static void write(std::span<uint8_t> destination, const T& value) { std::memcpy(destination.data(), &value, Size); }

    static T read(std::span<const uint8_t> source) {
        T value{};
        std::memcpy(&value, source.data(), Size);
        return value;
    }
};

/// An in-memory network for tests: one server endpoint, any number of clients, simulated
/// latency, jitter, loss and duplication. On the server, client N is peer N (starting at 1).
class LoopbackNetwork {
public:
    explicit LoopbackNetwork(IClock& clock, uint32_t latencyMs = 0);
    LoopbackNetwork(IClock& clock, const NetworkConditions& conditions);
    ~LoopbackNetwork();
    LoopbackNetwork(const LoopbackNetwork&) = delete;
    LoopbackNetwork& operator=(const LoopbackNetwork&) = delete;

    ITransport& server();
    ITransport& createClient();

private:
    class Endpoint;
    class ServerEndpoint;
    class ClientEndpoint;

    /// Returns the delivery delays for one packet: empty if lost, two if duplicated.
    std::vector<uint32_t> plan();

    IClock& clock_;
    NetworkConditions conditions_;
    uint32_t rng_;
    std::unique_ptr<ServerEndpoint> server_;
    std::vector<std::unique_ptr<ClientEndpoint>> clients_;
};

} // namespace bg
