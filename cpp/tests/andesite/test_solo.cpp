// Solo play: the simulation called directly, without a server (andesite/local_game.hpp).
#include <doctest/doctest.h>

#include <sstream>

#include "andesite/local_game.hpp"
#include "harness.hpp"

using namespace andesite;
using namespace atest;

namespace {

/// Everything a server feeds its simulation, and the state after every tick.
struct TickLog {
    std::vector<std::vector<uint8_t>> messages; // delivered before the tick
    HeroCommand command;
    uint64_t hash = 0;
};

template <bg::SimScalar S>
class RecordingSimulation final : public bg::IServerSimulation<HeroCommand> {
public:
    GameSimulation<S> sim;
    std::vector<TickLog> log{1}; // [tick]; the last entry collects messages for the next tick

    explicit RecordingSimulation(uint32_t seed) : sim(gameData(), seed) {}

    int maxPlayers() const override { return sim.maxPlayers(); }
    int ticksPerSecond() const override { return sim.ticksPerSecond(); }
    int snapshotIntervalTicks() const override { return sim.snapshotIntervalTicks(); }
    void bindMessages(bg::IMessageSender& sender) override { sim.bindMessages(sender); }
    void onMessage(int id, std::span<const uint8_t> m) override {
        pending_.emplace_back(m.begin(), m.end());
        sim.onMessage(id, m);
    }
    void onPlayerJoined(int id) override {
        joinedAt = sim.currentTick();
        sim.onPlayerJoined(id);
    }
    void onPlayerLeft(int id) override { sim.onPlayerLeft(id); }
    HeroCommand sanitize(const HeroCommand& c) const override { return sim.sanitize(c); }
    void tick(int tick, std::span<const bg::PlayerInput<HeroCommand>> inputs) override {
        sim.tick(tick, inputs);
        REQUIRE(static_cast<size_t>(tick) == log.size());
        log.push_back({std::exchange(pending_, {}), inputs.empty() ? HeroCommand{} : inputs[0].command, sim.stateHash()});
    }
    size_t writeSnapshot(int id, std::span<uint8_t> to) const override { return sim.writeSnapshot(id, to); }
    uint64_t stateHash() const override { return sim.stateHash(); }

    int joinedAt = -1;

private:
    std::vector<std::vector<uint8_t>> pending_;
};

/// Gives a solo game what the server's simulation got, tick by tick.
template <bg::SimScalar S>
class LogMapper final : public bg::ICommandMapper<HeroCommand> {
public:
    LogMapper(LocalGame<S>& game, const std::vector<TickLog>& log) : game_(game), log_(log) { requestsFor(1); }
    void consume(const bg::FrameEventBuffer&) override {}
    HeroCommand build(int tick) override {
        requestsFor(tick + 1); // delivered just before the next tick
        return static_cast<size_t>(tick) < log_.size() ? log_[static_cast<size_t>(tick)].command : HeroCommand{};
    }

private:
    void requestsFor(int tick) {
        if (static_cast<size_t>(tick) >= log_.size()) return;
        for (const auto& m : log_[static_cast<size_t>(tick)].messages) {
            ClientRequest r;
            REQUIRE(decodeRequest(m, r));
            game_.request(r);
        }
    }
    LocalGame<S>& game_;
    const std::vector<TickLog>& log_;
};

/// Brings a saved character in through the ledger, as the app does.
class SavedCharacter final : public bg::IEventProducer {
public:
    std::optional<CharacterSave> save;
    void poll(bg::FrameEventBuffer& frame, uint32_t now) override {
        if (save) REQUIRE(LocalGame<bg::Fixed12>::pushCharacter(frame, now, *std::exchange(save, std::nullopt)));
    }
};

/// A solo player: scripted input -> ledger -> controller -> game.
template <bg::SimScalar S>
class SoloPlayer {
public:
    explicit SoloPlayer(uint32_t seed = 1234, std::ostream* journal = nullptr)
        : game(gameData(), seed), controller(game, picker_), source_(clock, {&character, &input}, journal) {}

    void run(uint32_t ms, uint32_t frameMs = 7) {
        for (uint32_t elapsed = 0; elapsed < ms; elapsed += frameMs) {
            clock.now += frameMs;
            frame_.reset();
            source_.fillFrame(frame_);
            game.processFrame(frame_, controller);
        }
    }

    ManualClock clock;
    ScriptedInput input;
    SavedCharacter character;
    LocalGame<S> game;

private:
    DirectPicker picker_;

public:
    HeroController<S> controller;

private:
    bg::LiveEventSource source_;
    bg::FrameEventBuffer frame_;
};

} // namespace

TEST_CASE_TEMPLATE("solo: the same commands give the same game as over a server", S, bg::Fixed12, float) {
    // A networked game, with fighting, looting and requests.
    ManualClock clock;
    bg::LoopbackNetwork network(clock);
    RecordingSimulation<S> recorded(77);
    recorded.sim.setStartRegion(2);
    recorded.sim.setStartSpawns({"Husk", "Brute", "Slinger"});
    bg::GameServer<HeroCommand> server(network.server(), recorded);
    bg::LiveEventSource serverSource(clock, {&network.server()});
    bg::FrameEventBuffer frame(1024, 256 * 1024);
    TestClient<S> client(clock, network.createClient());

    Random random(5);
    for (int i = 0; i < 3000; i++) {
        clock.now += 7;
        frame.reset();
        serverSource.fillFrame(frame);
        server.processFrame(frame);
        client.step();
        const Snapshot* s = client.game.latest();
        if (s == nullptr || !client.game.hasHero() || i % 40 != 0) continue;
        // Attack the first living enemy, use skills on it, and pick up what it drops.
        for (const SnapshotEnemy& e : s->enemies)
            if (!e.dead) {
                const Point at{e.x / 16, e.y / 16};
                if (random.percent(50)) client.input.click(at);
                else {
                    client.input.holdRight(at);
                    client.input.releaseRight();
                }
                break;
            }
        for (const SnapshotGroundItem& g : s->groundItems) client.game.request({ClientMessage::PickUp, 0, g.id});
        if (!s->self.bag.empty()) client.game.request({ClientMessage::Equip, 0, s->self.bag[0].uid});
        client.game.request({ClientMessage::UsePotion, static_cast<uint8_t>(random.range(0, 3)), 0});
    }
    REQUIRE(recorded.joinedAt == 0); // before the first tick, like a solo player
    size_t requests = 0;
    int abilities = 0;
    for (const TickLog& t : recorded.log) {
        requests += t.messages.size();
        abilities = std::max<int>(abilities, t.command.abilitySeq);
    }
    REQUIRE(recorded.log.size() > 1000);
    REQUIRE(requests > 20);
    REQUIRE(abilities > 5);

    // The same, straight into the simulation.
    LocalGame<S> solo(gameData(), 77);
    solo.simulation().setStartRegion(2);
    solo.simulation().setStartSpawns({"Husk", "Brute", "Slinger"});
    int firstDifference = 0;
    solo.simulation().onTickCompleted = [&](int tick, const GameEvents&) {
        if (static_cast<size_t>(tick) < recorded.log.size() && firstDifference == 0 && solo.simulation().stateHash() != recorded.log[static_cast<size_t>(tick)].hash)
            firstDifference = tick;
    };
    LogMapper<S> mapper(solo, recorded.log);
    uint32_t now = 1000;
    while (static_cast<size_t>(solo.currentTick()) + 1 < recorded.log.size()) {
        now += 16;
        frame.reset();
        frame.push(bg::EventType::Tick, now);
        solo.processFrame(frame, mapper);
    }
    CHECK(firstDifference == 0);
}

TEST_CASE_TEMPLATE("solo: the player walks, asks for things and sees the result", S, bg::Fixed12, float) {
    SoloPlayer<S> p;
    CHECK(p.game.latest() == nullptr);
    p.run(7);
    REQUIRE(p.game.hasHero());
    REQUIRE(p.game.latest() != nullptr);
    CHECK(p.game.characterRestored()); // a new hero may be saved at once
    CHECK(p.game.currentSave().has_value());

    const Point start = toPoint(p.game.localHero());
    const Point goal{start.x + 300, start.y};
    p.input.click(goal);
    p.run(3000);
    CHECK(distance(toPoint(p.game.localHero()), goal) < 60);

    // What the player sees is what a server would have sent.
    p.game.simulation().giveXp(0, 5000);
    p.game.request({ClientMessage::SpendStat, 0, 0});
    p.run(100);
    CHECK(p.game.latest()->self.stats[0] == 1);
    std::vector<uint8_t> seen(1 << 16), sent(1 << 16);
    Snapshot fresh;
    p.game.simulation().fillSnapshot(0, &fresh);
    seen.resize(writeSnapshot(fresh, seen));
    sent.resize(p.game.simulation().writeSnapshot(0, sent));
    CHECK(!seen.empty());
    CHECK(seen == sent);
    bool levelUp = false;
    for (const auto& f : p.game.feedback()) levelUp = levelUp || f.what == Feedback::LevelUp;
    CHECK(levelUp);
}

TEST_CASE_TEMPLATE("solo: a saved character comes back", S, bg::Fixed12, float) {
    SoloPlayer<S> first;
    first.run(50);
    first.game.simulation().giveXp(0, 5000);
    first.game.simulation().giveGold(0, 123);
    first.run(50);
    const auto save = first.game.currentSave();
    REQUIRE(save.has_value());
    REQUIRE(save->level > 1);

    SoloPlayer<S> second;
    second.character.save = save;
    second.run(50);
    CHECK(second.game.characterRestored());
    const auto again = second.game.currentSave();
    REQUIRE(again.has_value());
    CHECK(encodeSave(*again) == encodeSave(*save));
}

TEST_CASE_TEMPLATE("solo: a journal replays the same game, saved character included", S, bg::Fixed12, float) {
    std::stringstream journal(std::ios::in | std::ios::out | std::ios::binary);
    SoloPlayer<S> live(9, &journal);
    CharacterSave save;
    save.level = 4;
    save.xp = gameData().progression().xpToReach(4);
    live.character.save = save;
    live.run(100);
    const Point start = live.game.world()->heroStart(0);
    live.input.click({start.x + 400, start.y + 100});
    live.run(4000);
    CHECK(live.game.simulation().heroState(0).prog.level == 4);
    CHECK(distance(toPoint(live.game.localHero()), start) > 200);

    LocalGame<S> replayed(gameData(), 9);
    DirectPicker picker;
    HeroController<S> controller(replayed, picker);
    bg::ReplayEventSource source(journal);
    bg::FrameEventBuffer frame;
    for (frame.reset(); source.fillFrame(frame); frame.reset()) replayed.processFrame(frame, controller);
    CHECK(replayed.currentTick() == live.game.currentTick());
    CHECK(replayed.simulation().stateHash() == live.game.simulation().stateHash());
}
