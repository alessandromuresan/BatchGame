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
    Hello = 1,      // client -> server: [type]
    Welcome = 2,    // server -> client: [type][player id u8]
    Commands = 3,   // client -> server: [type][count u8] then count x ([tick i32][command bytes])
    Snapshot = 4,   // server -> client: [type][server tick i32][acked command tick i32][game payload]
    Bye = 5,        // client -> server: [type]
    ServerFull = 6, // server -> client: [type]
};

namespace protocol {
/// Stay under a typical MTU so datagrams are never fragmented.
constexpr size_t MaxPacketSize = 1200;
constexpr size_t SnapshotHeaderSize = 9;
constexpr size_t MaxSnapshotPayload = MaxPacketSize - SnapshotHeaderSize;
} // namespace protocol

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

/// An in-memory network for tests: one server endpoint, any number of clients, optional
/// fixed latency. On the server, client N is peer N (starting at 1).
class LoopbackNetwork {
public:
    explicit LoopbackNetwork(IClock& clock, uint32_t latencyMs = 0);
    ~LoopbackNetwork();
    LoopbackNetwork(const LoopbackNetwork&) = delete;
    LoopbackNetwork& operator=(const LoopbackNetwork&) = delete;

    ITransport& server();
    ITransport& createClient();

private:
    class Endpoint;
    class ServerEndpoint;
    class ClientEndpoint;

    IClock& clock_;
    uint32_t latencyMs_;
    std::unique_ptr<ServerEndpoint> server_;
    std::vector<std::unique_ptr<ClientEndpoint>> clients_;
};

} // namespace bg
