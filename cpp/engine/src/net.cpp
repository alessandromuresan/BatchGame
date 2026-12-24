#include "bg/net.hpp"

#include <algorithm>

namespace bg {

class LoopbackNetwork::Endpoint : public ITransport {
public:
    explicit Endpoint(LoopbackNetwork& net) : net_(net) {}

    void deliver(int fromPeer, std::span<const uint8_t> data) {
        for (const uint32_t delay : net_.plan()) {
            InFlight message{net_.clock_.nowMs() + delay, fromPeer, std::vector<uint8_t>(data.begin(), data.end())};
            // Keep the inbox ordered by delivery time (stable for equal times).
            auto at = std::upper_bound(inbox_.begin(), inbox_.end(), message.deliverAt,
                                       [](uint32_t t, const InFlight& m) { return t < m.deliverAt; });
            inbox_.insert(at, std::move(message));
        }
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

LoopbackNetwork::LoopbackNetwork(IClock& clock, uint32_t latencyMs) : LoopbackNetwork(clock, NetworkConditions{latencyMs}) {}

LoopbackNetwork::LoopbackNetwork(IClock& clock, const NetworkConditions& conditions)
    : clock_(clock), conditions_(conditions), rng_(conditions.seed == 0 ? 1u : conditions.seed),
      server_(std::make_unique<ServerEndpoint>(*this)) {}

std::vector<uint32_t> LoopbackNetwork::plan() {
    auto next = [this] {
        rng_ ^= rng_ << 13;
        rng_ ^= rng_ >> 17;
        rng_ ^= rng_ << 5;
        return rng_;
    };
    auto delay = [&] { return conditions_.latencyMs + (conditions_.jitterMs > 0 ? next() % (conditions_.jitterMs + 1) : 0u); };
    std::vector<uint32_t> delays;
    if (conditions_.lossPercent > 0 && static_cast<int>(next() % 100) < conditions_.lossPercent) return delays;
    delays.push_back(delay());
    if (conditions_.duplicatePercent > 0 && static_cast<int>(next() % 100) < conditions_.duplicatePercent) delays.push_back(delay());
    return delays;
}

LoopbackNetwork::~LoopbackNetwork() = default;

ITransport& LoopbackNetwork::server() { return *server_; }

ITransport& LoopbackNetwork::createClient() {
    clients_.push_back(std::make_unique<ClientEndpoint>(*this, static_cast<int>(clients_.size()) + 1));
    return *clients_.back();
}

} // namespace bg
