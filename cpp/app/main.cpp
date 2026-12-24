// Composition root: the only place that knows every concrete type. SDL, sockets and the
// clock are created here and handed to the engine as interfaces; the game is instantiated
// with its fixed-point scalar.
#include <atomic>
#include <csignal>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "bg/net.hpp"
#include "bg/os/os_platform.hpp"
#include "bg/sdl/sdl_platform.hpp"
#include "machines.hpp"
#include "shooter/bot.hpp"
#include "shooter/iso_view.hpp"

namespace {

using S = shooter::GameScalar;
using shooter::Config;

constexpr int WindowWidth = 1280;
constexpr int WindowHeight = 800;

/// The camera every client uses, humans and bots alike: keys and pointer pixels mean the same
/// to all of them, and a recorded client journal replays through the same projection.
const shooter::IsoProjection& projection() {
    static const shooter::IsoProjection p(WindowWidth, WindowHeight);
    return p;
}

constexpr const char* Usage = R"(usage:
  batchgame host          [--port 27960] [--bots N] [--record NAME]
  batchgame server        [--port 27960] [--bots N] [--record NAME]
  batchgame client        [--connect HOST:PORT] [--record NAME]
  batchgame replay-server FILE
  batchgame replay-client FILE
debugging:
  --frames N          stop after N frames
  --screenshot FILE   save the last frame as PNG (with --frames)
  --no-vsync          do not pace frames to the display (benchmarking)
--record NAME writes NAME.server.bgj and/or NAME.client.bgj
)";

struct Options {
    std::string mode = "host";
    uint16_t port = 27960;
    std::string host = "127.0.0.1";
    int bots = 0;
    std::optional<std::string> record;
    std::optional<std::string> file;
    int frames = 0;
    std::optional<std::string> screenshot;
    bool vsync = true;

    std::optional<std::string> journalPath(const char* role) const {
        if (!record) return std::nullopt;
        return *record + "." + role + ".bgj";
    }

    const std::string& requireFile() const {
        if (!file) throw std::invalid_argument(mode + " needs a journal file.");
        return *file;
    }
};

Options parse(int argc, char** argv) {
    Options o;
    int i = 1;
    if (argc > 1 && std::string(argv[1]).rfind("--", 0) != 0) o.mode = argv[i++];

    auto value = [&]() -> std::string {
        if (i >= argc) throw std::invalid_argument("Missing value after the last option.");
        return argv[i++];
    };

    while (i < argc) {
        const std::string arg = argv[i++];
        if (arg == "--port") o.port = static_cast<uint16_t>(std::stoi(value()));
        else if (arg == "--bots") o.bots = std::stoi(value());
        else if (arg == "--record") o.record = value();
        else if (arg == "--frames") o.frames = std::stoi(value());
        else if (arg == "--screenshot") o.screenshot = value();
        else if (arg == "--no-vsync") o.vsync = false;
        else if (arg == "--connect") {
            const std::string target = value();
            const auto colon = target.find(':');
            o.host = target.substr(0, colon);
            if (colon != std::string::npos) o.port = static_cast<uint16_t>(std::stoi(target.substr(colon + 1)));
        } else if (arg.rfind("--", 0) != 0 && !o.file) {
            o.file = arg;
        } else {
            throw std::invalid_argument("Unknown argument '" + arg + "'.");
        }
    }
    return o;
}

std::unique_ptr<std::ofstream> openJournal(const std::optional<std::string>& path) {
    if (!path) return nullptr;
    auto stream = std::make_unique<std::ofstream>(*path, std::ios::binary);
    if (!*stream) throw std::runtime_error("cannot write " + *path);
    return stream;
}

/// Everything one live server owns. Members are destroyed in reverse order: machine first.
struct LiveServer {
    bg::os::UdpTransport transport;
    std::unique_ptr<std::ofstream> journal;
    bg::LiveEventSource source;
    app::ServerMachine<S> machine;

    LiveServer(bg::IClock& clock, uint16_t port, const std::optional<std::string>& journalPath)
        : transport(bg::os::UdpTransport::listen(port)), journal(openJournal(journalPath)),
          source(clock, {&transport}, journal.get()), machine(source, transport, true) {}
};

/// Everything one live client owns (a human with a window, or a bot without one).
struct LiveClient {
    bg::os::UdpTransport transport;
    shooter::ShooterClientGame<S> game;
    std::unique_ptr<shooter::BotInput<S>> bot;
    std::unique_ptr<std::ofstream> journal;
    bg::LiveEventSource source;
    app::ClientMachine<S> machine;

    LiveClient(bg::IClock& clock, const std::string& host, uint16_t port, bg::sdl::SdlPlatform* window,
               const std::optional<std::string>& journalPath, std::optional<uint32_t> botSeed)
        : transport(bg::os::UdpTransport::connect(host, port)),
          bot(botSeed ? std::make_unique<shooter::BotInput<S>>(game, *botSeed, projection()) : nullptr), journal(openJournal(journalPath)),
          source(clock, producers(window, bot.get(), transport), journal.get()),
          machine(game, clock, source, transport, window, false, projection()) {}

    static std::vector<bg::IEventProducer*> producers(bg::sdl::SdlPlatform* window, shooter::BotInput<S>* bot, bg::os::UdpTransport& transport) {
        std::vector<bg::IEventProducer*> list;
        if (window != nullptr) list.push_back(window);
        if (bot != nullptr) list.push_back(bot);
        list.push_back(&transport);
        return list;
    }
};

std::vector<std::unique_ptr<LiveClient>> makeBots(bg::IClock& clock, uint16_t port, int count) {
    std::vector<std::unique_ptr<LiveClient>> bots;
    for (int i = 1; i <= count; i++)
        bots.push_back(std::make_unique<LiveClient>(clock, "127.0.0.1", port, nullptr, std::nullopt, static_cast<uint32_t>(i)));
    return bots;
}

template <class BeforeClient>
void runFrames(const Options& o, app::ClientMachine<S>& client, bg::sdl::SdlPlatform& window, BeforeClient beforeClient) {
    for (int frame = 0; o.frames == 0 || frame < o.frames; frame++) {
        beforeClient();
        if (o.screenshot && o.frames > 0 && frame == o.frames - 1) window.requestScreenshot(*o.screenshot);
        if (!client.step()) break;
    }
}

int runHost(const Options& o) {
    bg::os::SystemClock clock;
    LiveServer server(clock, o.port, o.journalPath("server"));
    bg::sdl::SdlPlatform window("BatchGame (C++) - host :" + std::to_string(o.port), WindowWidth, WindowHeight, o.vsync);
    LiveClient client(clock, "127.0.0.1", o.port, &window, o.journalPath("client"), std::nullopt);
    auto bots = makeBots(clock, o.port, o.bots);

    runFrames(o, client.machine, window, [&] {
        server.machine.step();
        for (auto& bot : bots) bot->machine.step();
    });

    bots.clear();          // bots say goodbye
    server.machine.step(); // let the server see it
    std::cout << "[server] final: " << server.machine.summary() << "\n";
    return 0;
}

std::atomic<bool> stopRequested{false};

int runServer(const Options& o) {
    bg::os::SystemClock clock;
    LiveServer server(clock, o.port, o.journalPath("server"));
    auto bots = makeBots(clock, o.port, o.bots);

    std::signal(SIGINT, [](int) { stopRequested = true; });
    std::cout << "[server] listening on UDP " << o.port << ", Ctrl+C to stop" << std::endl;

    for (int frame = 0; !stopRequested && (o.frames == 0 || frame < o.frames); frame++) {
        server.machine.step();
        for (auto& bot : bots) bot->machine.step();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    bots.clear();
    server.machine.step();
    std::cout << "[server] final: " << server.machine.summary() << "\n";
    return 0;
}

int runClient(const Options& o) {
    bg::os::SystemClock clock;
    bg::sdl::SdlPlatform window("BatchGame (C++) - " + o.host + ":" + std::to_string(o.port), WindowWidth, WindowHeight, o.vsync);
    LiveClient client(clock, o.host, o.port, &window, o.journalPath("client"), std::nullopt);
    runFrames(o, client.machine, window, [] {});
    return 0;
}

int replayServer(const Options& o) {
    // Same machine, but its ledger comes from a file and its output goes nowhere.
    std::ifstream in(o.requireFile(), std::ios::binary);
    if (!in) throw std::runtime_error("cannot read " + o.requireFile());
    bg::ReplayEventSource source(in);
    app::ServerMachine<S> server(source, bg::NullPacketSender::instance(), true);
    while (server.step()) {
    }
    std::cout << "[server] final: " << server.summary() << "\n";
    return 0;
}

int replayClient(const Options& o) {
    bg::os::SystemClock clock;
    std::ifstream in(o.requireFile(), std::ios::binary);
    if (!in) throw std::runtime_error("cannot read " + o.requireFile());
    bg::ReplayEventSource source(in);
    bg::sdl::SdlPlatform window("BatchGame (C++) - replay", WindowWidth, WindowHeight, o.vsync);
    shooter::ShooterClientGame<S> game;
    app::ClientMachine<S> client(game, clock, source, bg::NullPacketSender::instance(), &window, true, projection());
    runFrames(o, client, window, [] {});
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    try {
        const Options o = parse(argc, argv);
        if (o.mode == "host") return runHost(o);
        if (o.mode == "server") return runServer(o);
        if (o.mode == "client") return runClient(o);
        if (o.mode == "replay-server") return replayServer(o);
        if (o.mode == "replay-client") return replayClient(o);
        std::cerr << Usage;
        return 1;
    } catch (const std::invalid_argument& e) {
        std::cerr << e.what() << "\n" << Usage;
        return 1;
    } catch (const std::exception& e) {
        std::cerr << "fatal: " << e.what() << "\n";
        return 2;
    }
}
