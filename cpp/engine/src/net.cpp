#include "bg/net.hpp"

namespace bg {

class LoopbackNetwork::Endpoint : public ITransport {
public:
    explicit Endpoint(LoopbackNetwork& net) : net_(net) {}

    void deliver(int fromPeer, std::span<const uint8_t> data) {
        inbox_.push_back({net_.clock_.nowMs() + net_.latencyMs_, fromPeer, std::vector<uint8_t>(data.begin(), data.end())});
    }

    void poll(FrameEventBuffer& frame, uint32_t now) override {
        while (!inbox_.empty() && inbox_.front().deliverAt <= now) {
            const InFlight& message = inbox_.front();
            frame.pushWithPayload(EventType::Packet, now, message.data, message.fromPeer);
            inbox_.pop_front();
        }
    }

protected:
    LoopbackNetwork& net_;

private:
    struct InFlight {
        uint32_t deliverAt;
        int fromPeer;
        std::vector<uint8_t> data;
    };
    std::deque<InFlight> inbox_;
};

class LoopbackNetwork::ServerEndpoint final : public Endpoint {
public:
    using Endpoint::Endpoint;

    void send(int peer, std::span<const uint8_t> data) override;
};

class LoopbackNetwork::ClientEndpoint final : public Endpoint {
public:
    ClientEndpoint(LoopbackNetwork& net, int peerId) : Endpoint(net), peerId_(peerId) {}

    void send(int, std::span<const uint8_t> data) override { net_.server_->deliver(peerId_, data); }

private:
    int peerId_;
};

void LoopbackNetwork::ServerEndpoint::send(int peer, std::span<const uint8_t> data) {
    if (peer >= 1 && static_cast<size_t>(peer) <= net_.clients_.size())
        net_.clients_[static_cast<size_t>(peer) - 1]->deliver(0, data);
}

LoopbackNetwork::LoopbackNetwork(IClock& clock, uint32_t latencyMs)
    : clock_(clock), latencyMs_(latencyMs), server_(std::make_unique<ServerEndpoint>(*this)) {}

LoopbackNetwork::~LoopbackNetwork() = default;

ITransport& LoopbackNetwork::server() { return *server_; }

ITransport& LoopbackNetwork::createClient() {
    clients_.push_back(std::make_unique<ClientEndpoint>(*this, static_cast<int>(clients_.size()) + 1));
    return *clients_.back();
}

} // namespace bg
