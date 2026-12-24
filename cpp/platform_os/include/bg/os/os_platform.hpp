#pragma once
// OS services: the wall clock and UDP. No socket or OS type appears in this header.
#include <chrono>
#include <cstdint>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

#include "bg/ledger.hpp"
#include "bg/net.hpp"

namespace bg::os {

/// The only place that reads the OS clock. Everything else gets time from the ledger.
class SystemClock final : public IClock {
public:
    uint32_t nowMs() override;

private:
    std::chrono::steady_clock::time_point start_ = std::chrono::steady_clock::now();
};

/// This machine's IPv4 addresses others on the network could reach it at (no loopback).
std::vector<std::string> localAddresses();

/// Non-blocking IPv4 UDP. As a server, each new remote endpoint gets a peer id (1, 2, ...).
/// As a client, only datagrams from the server are accepted, as peer 0.
class UdpTransport final : public ITransport {
public:
    static UdpTransport listen(uint16_t port);
    static UdpTransport connect(const std::string& host, uint16_t port);

    UdpTransport(UdpTransport&& other) noexcept;
    UdpTransport& operator=(UdpTransport&&) = delete;
    UdpTransport(const UdpTransport&) = delete;
    ~UdpTransport() override;

    void poll(FrameEventBuffer& frame, uint32_t now) override;
    void send(int peer, std::span<const uint8_t> data) override;

private:
    struct Address {
        uint32_t ip = 0;   // network byte order
        uint16_t port = 0; // network byte order
        uint64_t key() const { return (uint64_t{ip} << 16) | port; }
    };

    UdpTransport(intptr_t socket, bool isClient, Address server);
    int peerOf(Address from);

    intptr_t socket_;
    bool isClient_;
    Address server_;
    std::unordered_map<uint64_t, int> peerIds_; // lookups only
    std::vector<Address> peers_;
    std::vector<uint8_t> receiveBuffer_ = std::vector<uint8_t>(2048);
};

} // namespace bg::os
