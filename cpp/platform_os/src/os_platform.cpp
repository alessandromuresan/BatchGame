#include "bg/os/os_platform.hpp"

#include <algorithm>
#include <stdexcept>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#ifndef SIO_UDP_CONNRESET
#define SIO_UDP_CONNRESET _WSAIOW(IOC_VENDOR, 12)
#endif
using NativeSocket = SOCKET;
using SockLen = int;
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
using NativeSocket = int;
using SockLen = socklen_t;
#endif

namespace bg::os {

uint32_t SystemClock::nowMs() {
    const auto elapsed = std::chrono::steady_clock::now() - start_;
    return static_cast<uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count());
}

namespace {

#ifdef _WIN32
void ensureWinsock() {
    static const bool started = [] {
        WSADATA data;
        if (WSAStartup(MAKEWORD(2, 2), &data) != 0) throw std::runtime_error("WSAStartup failed");
        return true;
    }();
    (void)started;
}
void closeSocket(NativeSocket s) { closesocket(s); }
bool wouldBlock() { return WSAGetLastError() == WSAEWOULDBLOCK; }
bool transientReceiveError() {
    const int e = WSAGetLastError();
    return e == WSAECONNRESET || e == WSAEMSGSIZE;
}
#else
void ensureWinsock() {}
void closeSocket(NativeSocket s) { close(s); }
bool wouldBlock() { return errno == EAGAIN || errno == EWOULDBLOCK; }
bool transientReceiveError() { return errno == ECONNREFUSED || errno == EINTR; }
#endif

NativeSocket native(intptr_t s) { return static_cast<NativeSocket>(s); }

intptr_t openSocket(uint16_t bindPort) {
    ensureWinsock();
    NativeSocket s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
#ifdef _WIN32
    if (s == INVALID_SOCKET) throw std::runtime_error("socket() failed");
#else
    if (s < 0) throw std::runtime_error("socket() failed");
#endif

    sockaddr_in local{};
    local.sin_family = AF_INET;
    local.sin_addr.s_addr = htonl(INADDR_ANY);
    local.sin_port = htons(bindPort);
    if (bind(s, reinterpret_cast<const sockaddr*>(&local), sizeof local) != 0) {
        closeSocket(s);
        throw std::runtime_error("bind() failed on port " + std::to_string(bindPort));
    }

#ifdef _WIN32
    u_long nonBlocking = 1;
    ioctlsocket(s, FIONBIO, &nonBlocking);
    // Windows reports an earlier send to a closed port as an error on the next receive; turn that off.
    BOOL reportReset = FALSE;
    DWORD returned = 0;
    WSAIoctl(s, SIO_UDP_CONNRESET, &reportReset, sizeof reportReset, nullptr, 0, &returned, nullptr, nullptr);
#else
    fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) | O_NONBLOCK);
#endif
    return static_cast<intptr_t>(s);
}

} // namespace

UdpTransport::UdpTransport(intptr_t socket, bool isClient, Address server) : socket_(socket), isClient_(isClient), server_(server) {}

UdpTransport::UdpTransport(UdpTransport&& other) noexcept
    : socket_(other.socket_), isClient_(other.isClient_), server_(other.server_), peerIds_(std::move(other.peerIds_)),
      peers_(std::move(other.peers_)), receiveBuffer_(std::move(other.receiveBuffer_)) {
    other.socket_ = -1;
}

std::vector<std::string> localAddresses() {
    ensureWinsock();
    std::vector<std::string> out;
    char name[256] = {};
    if (gethostname(name, sizeof name - 1) != 0) return out;
    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    addrinfo* result = nullptr;
    if (getaddrinfo(name, nullptr, &hints, &result) != 0) return out;
    for (const addrinfo* a = result; a != nullptr; a = a->ai_next) {
        const auto* in = reinterpret_cast<const sockaddr_in*>(a->ai_addr);
        const uint32_t ip = ntohl(in->sin_addr.s_addr);
        if ((ip >> 24) == 127 || ip == 0) continue;
        const std::string text = std::to_string(ip >> 24) + "." + std::to_string((ip >> 16) & 255) + "." + std::to_string((ip >> 8) & 255) + "." + std::to_string(ip & 255);
        if (std::find(out.begin(), out.end(), text) == out.end()) out.push_back(text);
    }
    freeaddrinfo(result);
    return out;
}

UdpTransport::~UdpTransport() {
    if (socket_ != -1) closeSocket(native(socket_));
}

UdpTransport UdpTransport::listen(uint16_t port) { return UdpTransport(openSocket(port), false, {}); }

UdpTransport UdpTransport::connect(const std::string& host, uint16_t port) {
    ensureWinsock();
    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    addrinfo* result = nullptr;
    if (getaddrinfo(host.c_str(), nullptr, &hints, &result) != 0 || result == nullptr)
        throw std::runtime_error("cannot resolve host " + host);
    const auto* address = reinterpret_cast<const sockaddr_in*>(result->ai_addr);
    Address server{address->sin_addr.s_addr, htons(port)};
    freeaddrinfo(result);
    return UdpTransport(openSocket(0), true, server);
}

void UdpTransport::poll(FrameEventBuffer& frame, uint32_t now) {
    while (true) {
        sockaddr_in from{};
        SockLen fromLength = sizeof from;
        const auto received = recvfrom(native(socket_), reinterpret_cast<char*>(receiveBuffer_.data()),
                                       static_cast<int>(receiveBuffer_.size()), 0, reinterpret_cast<sockaddr*>(&from), &fromLength);
        if (received < 0) {
            if (wouldBlock()) return;
            if (transientReceiveError()) continue;
            return;
        }

        const int peer = peerOf({from.sin_addr.s_addr, from.sin_port});
        if (peer >= 0)
            frame.pushWithPayload(EventType::Packet, now, std::span(receiveBuffer_.data(), static_cast<size_t>(received)), peer);
    }
}

void UdpTransport::send(int peer, std::span<const uint8_t> data) {
    Address target;
    if (isClient_) {
        target = server_;
    } else if (peer >= 1 && static_cast<size_t>(peer) <= peers_.size()) {
        target = peers_[static_cast<size_t>(peer) - 1];
    } else {
        return;
    }

    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_addr.s_addr = target.ip;
    to.sin_port = target.port;
    // UDP is best-effort; the protocol already tolerates loss, so send errors are ignored.
    sendto(native(socket_), reinterpret_cast<const char*>(data.data()), static_cast<int>(data.size()), 0,
           reinterpret_cast<const sockaddr*>(&to), sizeof to);
}

int UdpTransport::peerOf(Address from) {
    if (isClient_) return from.ip == server_.ip && from.port == server_.port ? 0 : -1;
    if (auto found = peerIds_.find(from.key()); found != peerIds_.end()) return found->second;
    peers_.push_back(from);
    const int id = static_cast<int>(peers_.size());
    peerIds_[from.key()] = id;
    return id;
}

} // namespace bg::os
