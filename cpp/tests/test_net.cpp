// The network layer: snapshot delta codec, the reliable message stream, and whole sessions
// over a lossy, jittery, duplicating network.
#include <doctest/doctest.h>

#include <deque>
#include <map>
#include <numeric>
#include <vector>

#include "bg/client.hpp"
#include "bg/delta.hpp"
#include "bg/reliable.hpp"
#include "bg/server.hpp"
#include "harness.hpp"

namespace {

uint32_t xorshift(uint32_t& s) {
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return s;
}

std::vector<uint8_t> randomBytes(uint32_t& rng, size_t n) {
    std::vector<uint8_t> v(n);
    for (auto& b : v) b = static_cast<uint8_t>(xorshift(rng));
    return v;
}

std::vector<uint8_t> pattern(size_t n, uint8_t seed) {
    std::vector<uint8_t> v(n);
    for (size_t i = 0; i < n; i++) v[i] = static_cast<uint8_t>(i * 31 + seed);
    return v;
}

} // namespace

TEST_CASE("delta encoding round-trips any pair of byte strings") {
    uint32_t rng = 12345;
    for (int round = 0; round < 300; round++) {
        const size_t baseSize = xorshift(rng) % 3000, size = xorshift(rng) % 3000;
        auto base = randomBytes(rng, baseSize);
        auto current = randomBytes(rng, size);
        // Make most of `current` match the base, as consecutive snapshots do.
        for (size_t i = 0; i < std::min(baseSize, size); i++)
            if (xorshift(rng) % 100 < 90) current[i] = base[i];

        std::vector<uint8_t> encoded, decoded;
        bg::delta::encode(base, current, encoded);
        REQUIRE(bg::delta::decode(base, encoded, decoded));
        CHECK(decoded == current);
    }
}

TEST_CASE("an unchanged snapshot costs a few bytes and a malformed one is rejected") {
    const auto base = pattern(6000, 7);
    auto current = base;
    current[100] ^= 1;
    current[4000] ^= 0x80;

    std::vector<uint8_t> encoded, decoded;
    bg::delta::encode(base, current, encoded);
    CHECK(encoded.size() < 20);
    REQUIRE(bg::delta::decode(base, encoded, decoded));
    CHECK(decoded == current);

    encoded.clear();
    bg::delta::encode(base, base, encoded);
    CHECK(encoded.size() <= 6);

    std::vector<uint8_t> full;
    bg::delta::encode({}, current, full);
    CHECK(full.size() > 5000); // no baseline: everything is literal

    full.pop_back();
    CHECK_FALSE(bg::delta::decode({}, full, decoded));
}

namespace {

/// Two reliable channels joined by a simulated link that loses, duplicates and reorders.
struct Link {
    struct InFlight {
        uint32_t at;
        std::vector<uint8_t> bytes;
    };
    bg::ReliableChannel a, b;
    std::deque<InFlight> toA, toB;
    uint32_t rng = 99;
    uint32_t now = 0;

    void carry(std::deque<InFlight>& queue, std::vector<uint8_t> bytes) {
        if (xorshift(rng) % 100 < 20) return; // 20% loss
        const int copies = xorshift(rng) % 100 < 10 ? 2 : 1;
        for (int i = 0; i < copies; i++) queue.push_back({now + 20 + xorshift(rng) % 60, bytes});
    }

    void step() {
        now += 16;
        std::vector<uint8_t> packet(1200);
        packet.resize(a.writeSection(packet, 512, now));
        carry(toB, packet);
        packet.assign(1200, 0);
        packet.resize(b.writeSection(packet, 512, now));
        carry(toA, packet);

        auto deliver = [this](std::deque<InFlight>& queue, bg::ReliableChannel& to) {
            for (auto it = queue.begin(); it != queue.end();) {
                if (it->at <= now) {
                    REQUIRE(to.readSection(it->bytes, now) == it->bytes.size());
                    it = queue.erase(it);
                } else {
                    ++it;
                }
            }
        };
        deliver(toA, a);
        deliver(toB, b);
    }
};

} // namespace

TEST_CASE("the reliable channel delivers every message once, in order, over a bad link") {
    Link link;
    std::vector<std::vector<uint8_t>> sentAB, sentBA, gotAB, gotBA;
    uint32_t rng = 7;
    for (const size_t size : {size_t{0}, size_t{1}, size_t{300}, size_t{511}, size_t{512}, size_t{513}, size_t{5000}, size_t{30000}, size_t{3}}) {
        sentAB.push_back(randomBytes(rng, size));
        link.a.send(sentAB.back());
        sentBA.push_back(randomBytes(rng, size / 2 + 1));
        link.b.send(sentBA.back());
    }

    for (int i = 0; i < 4000 && (gotAB.size() < sentAB.size() || gotBA.size() < sentBA.size()); i++) {
        link.step();
        for (std::vector<uint8_t> m; link.b.receive(m);) gotAB.push_back(m);
        for (std::vector<uint8_t> m; link.a.receive(m);) gotBA.push_back(m);
    }
    CHECK(gotAB == sentAB);
    CHECK(gotBA == sentBA);

    for (int i = 0; i < 100; i++) link.step(); // let the last acknowledgements through
    CHECK(link.a.pendingBytes() == 0);
    CHECK(link.b.pendingBytes() == 0);
}

namespace {

using EchoCommand = uint8_t;

/// A test simulation: a large snapshot that is a pure function of the tick (so the client can
/// check every byte it rebuilds), and messages echoed back to their sender.
class EchoSimulation final : public bg::IServerSimulation<EchoCommand> {
public:
    static std::vector<uint8_t> stateAt(int tick) {
        std::vector<uint8_t> s(6000);
        for (size_t i = 0; i < s.size(); i++) s[i] = static_cast<uint8_t>(i * 7);
        for (size_t i = 0; i < s.size(); i += 500) s[i] = static_cast<uint8_t>(tick + static_cast<int>(i)); // a few bytes change
        bg::bytes::writeI32(s, tick);
        return s;
    }

    int maxPlayers() const override { return 4; }
    int ticksPerSecond() const override { return 60; }
    int snapshotIntervalTicks() const override { return 3; }
    void bindMessages(bg::IMessageSender& out) override { out_ = &out; }
    void onMessage(int player, std::span<const uint8_t> message) override {
        received.emplace_back(message.begin(), message.end());
        std::vector<uint8_t> reply(message.rbegin(), message.rend());
        out_->sendMessage(player, reply);
    }
    void onPlayerJoined(int) override {}
    void onPlayerLeft(int) override {}
    EchoCommand sanitize(const EchoCommand& c) const override { return c; }
    void tick(int tick, std::span<const bg::PlayerInput<EchoCommand>>) override { tick_ = tick; }
    size_t writeSnapshot(int, std::span<uint8_t> destination) const override {
        const auto s = stateAt(tick_);
        std::copy(s.begin(), s.end(), destination.begin());
        return s.size();
    }
    uint64_t stateHash() const override { return static_cast<uint64_t>(tick_); }

    std::vector<std::vector<uint8_t>> received;

private:
    bg::IMessageSender* out_ = nullptr;
    int tick_ = 0;
};

class EchoClientGame final : public bg::IClientGame<EchoCommand> {
public:
    void onConnected(int) override {}
    void onSnapshot(int serverTick, std::span<const uint8_t> payload, std::span<const bg::TickCommand<EchoCommand>>, uint32_t) override {
        snapshots++;
        if (std::vector<uint8_t>(payload.begin(), payload.end()) != EchoSimulation::stateAt(bg::bytes::readI32(payload))) corrupt++;
        lastTick = serverTick;
    }
    void predict(int, const EchoCommand&) override {}
    void onMessage(std::span<const uint8_t> message) override { messages.emplace_back(message.begin(), message.end()); }

    int snapshots = 0;
    int corrupt = 0;
    int lastTick = 0;
    std::vector<std::vector<uint8_t>> messages;
};

class NoInput final : public bg::ICommandMapper<EchoCommand> {
public:
    void consume(const bg::FrameEventBuffer&) override {}
    EchoCommand build(int) override { return 0; }
};

struct EchoSession {
    test::ManualClock clock;
    bg::LoopbackNetwork network;
    EchoSimulation sim;
    bg::GameServer<EchoCommand> server;
    bg::LiveEventSource serverSource;
    EchoClientGame game;
    NoInput mapper;
    bg::ITransport& clientTransport;
    bg::GameClient<EchoCommand> client;
    bg::LiveEventSource clientSource;
    bg::FrameEventBuffer frame{1024, 512 * 1024};

    explicit EchoSession(const bg::NetworkConditions& conditions)
        : network(clock, conditions), server(network.server(), sim), serverSource(clock, {&network.server()}),
          clientTransport(network.createClient()), client(clientTransport, mapper, game, 60), clientSource(clock, {&clientTransport}) {}

    void run(uint32_t ms) {
        for (uint32_t t = 0; t < ms; t += 8) {
            clock.now += 8;
            frame.reset();
            serverSource.fillFrame(frame);
            server.processFrame(frame);
            frame.reset();
            clientSource.fillFrame(frame);
            client.processFrame(frame);
        }
    }
};

} // namespace

TEST_CASE("large snapshots arrive intact, delta-encoded, over a lossy jittery network") {
    EchoSession s(bg::NetworkConditions{40, 30, 10, 5, 42});
    s.run(5000);
    REQUIRE(s.client.state() == bg::ConnectionState::Connected);
    CHECK(s.game.corrupt == 0);
    CHECK(s.game.snapshots > 40); // 20 per second sent, some lost along the way
    CHECK(s.game.lastTick > s.server.currentTick() - 30);

    // 6000-byte snapshots at 20 per second would be ~600 KB in 5 s; deltas make it a fraction.
    const auto snapshotsSent = static_cast<uint64_t>(s.server.currentTick() / 3);
    INFO("bytes sent: " << s.server.bytesSent() << " for " << snapshotsSent << " snapshots");
    CHECK(s.server.bytesSent() < snapshotsSent * 6000 / 10);
}

TEST_CASE("messages reach the simulation exactly once and in order, and replies come back") {
    EchoSession s(bg::NetworkConditions{30, 40, 15, 10, 7});
    s.run(500);
    REQUIRE(s.client.state() == bg::ConnectionState::Connected);

    uint32_t rng = 3;
    std::vector<std::vector<uint8_t>> sent;
    for (const size_t size : {size_t{5}, size_t{1}, size_t{20000}, size_t{0}, size_t{700}, size_t{64}}) {
        sent.push_back(randomBytes(rng, size));
        s.client.sendMessage(sent.back());
    }
    s.run(6000); // ~1.2 s up and ~2 s back for the 20 KB message at 15% loss with heavy jitter

    CHECK(s.sim.received == sent);
    REQUIRE(s.game.messages.size() == sent.size());
    for (size_t i = 0; i < sent.size(); i++) CHECK(s.game.messages[i] == std::vector<uint8_t>(sent[i].rbegin(), sent[i].rend()));
    CHECK(s.client.pendingMessageBytes() == 0);
}

TEST_CASE("a client with another protocol version is turned away") {
    test::ManualClock clock;
    bg::LoopbackNetwork network(clock);
    EchoSimulation sim;
    bg::GameServer<EchoCommand> server(network.server(), sim);
    bg::LiveEventSource serverSource(clock, {&network.server()});
    bg::ITransport& raw = network.createClient();

    const std::array<uint8_t, 2> hello{static_cast<uint8_t>(bg::MessageType::Hello), static_cast<uint8_t>(bg::protocol::Version + 1)};
    raw.send(0, hello);
    bg::FrameEventBuffer frame;
    clock.now += 10;
    serverSource.fillFrame(frame);
    server.processFrame(frame);
    CHECK(server.playerCount() == 0);

    frame.reset();
    raw.poll(frame, clock.now);
    REQUIRE(frame.events().size() >= 1);
    const auto reply = frame.payload(frame.events()[0]);
    REQUIRE(reply.size() == 2);
    CHECK(reply[0] == static_cast<uint8_t>(bg::MessageType::WrongVersion));
    CHECK(reply[1] == bg::protocol::Version);
}

TEST_CASE("the shooter still plays and predicts exactly over a bad network") {
    test::Session<bg::Fixed12> session(2, bg::NetworkConditions{50, 30, 10, 5, 11});
    session.run(800);
    auto& client = session.client(0);
    REQUIRE(client.client.state() == bg::ConnectionState::Connected);
    const auto id = static_cast<size_t>(client.client.playerId());

    client.input.press(bg::Key::S);
    session.run(600);
    client.input.release(bg::Key::S);
    session.run(1500);

    CHECK(client.game.predictedPosition() == session.sim().players()[id].position);
}
