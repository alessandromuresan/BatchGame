// Andesite Sun on BatchGame: composition root. The only place that knows every concrete type:
// SDL, sockets and the clock are created here and handed to the engine as interfaces; the
// game is instantiated with its fixed-point scalar.
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <cmath>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "andesite/audio.hpp"
#include "andesite/bot.hpp"
#include "andesite/client_game.hpp"
#include "andesite/controller.hpp"
#include "andesite/local_game.hpp"
#include "andesite/menu.hpp"
#include "andesite/save.hpp"
#include "andesite/settings.hpp"
#include "andesite/simulation.hpp"
#include "andesite/view.hpp"
#include "bg/client.hpp"
#include "bg/input.hpp"
#include "bg/net.hpp"
#include "bg/os/os_platform.hpp"
#include "bg/sdl/sdl_audio.hpp"
#include "bg/sdl/sdl_platform.hpp"
#include "bg/server.hpp"

namespace {

using S = bg::Fixed12;
using andesite::Config;
using andesite::HeroCommand;

constexpr int WindowWidth = 1280;
constexpr int WindowHeight = 800;

constexpr const char* Usage = R"(usage:
  andesite                the game: main menu, Start hosts on --port, Join connects
  andesite solo          [--seed N] [--record NAME]    one player, no server and no network
  andesite host          [--port 27961] [--bots N] [--seed N] [--record NAME]
  andesite server        [--port 27961] [--bots N] [--seed N] [--record NAME]
  andesite client        [--connect HOST:PORT] [--record NAME]
  andesite replay-server FILE [--seed N]
  andesite replay-client FILE
  andesite replay-solo FILE   [--seed N]
options:
  --data DIR          tuning data (default: andesite/data, searched upward from here)
  --demo              demo build rules (demo.json: only its levels open)
  --character NAME    the character save to play (saves/NAME.sav beside the program; default Character)
  --no-save           start a fresh hero and write nothing (automated runs never save)
  --no-audio          no sound
  --windowed          a window, not fullscreen (settings.ini decides otherwise; --frames runs are windowed)
  --volume V          effects volume 0..1 (default 1)
  --music-volume V    music volume 0..1 (default 0.8)
debugging:
  --frames N          stop after N frames
  --screenshot FILE   save the last frame as PNG (with --frames)
  --no-vsync          do not pace frames to the display
  --walk X,Y          the local hero clicks this hub-local point once connected (visual checks)
  --ui LIST           open these at start: inventory,character,automap,menu,shop (shop: walk to the vendor)
  --autoplay SEED     a bot plays the windowed client (visual checks; pointer in world units)
  --spawn A,B,...      with --start-region: these enemies appear around the first hero
  --start-region N    heroes join in region N with every skill (pass it to replays too)
--record NAME writes NAME.server.bgj, NAME.client.bgj or NAME.solo.bgj
)";

/// Panels the windowed client opens at start (the --ui debugging aid).
std::string uiOpen;

struct AudioSettings {
    bool enabled = true;
    float effects = 1.0f, music = 0.8f;
} audioSettings;

struct Options {
    std::string mode = "play";
    uint16_t port = 27961;
    std::string host = "127.0.0.1";
    int bots = 0;
    uint32_t seed = 20240611;
    bool seedGiven = false;
    bool windowed = false;
    std::optional<std::string> record;
    std::optional<std::string> file;
    std::optional<std::string> dataDir;
    bool demo = false;
    int frames = 0;
    std::optional<std::string> screenshot;
    bool vsync = true;
    std::optional<andesite::Point> walk;
    int startRegion = 0;
    std::vector<std::string> spawn;
    std::optional<uint32_t> autoplay;
    std::string character = "Character";
    bool noSave = false;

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
        else if (arg == "--seed") {
            o.seed = static_cast<uint32_t>(std::stoul(value()));
            o.seedGiven = true;
        }
        else if (arg == "--record") o.record = value();
        else if (arg == "--data") o.dataDir = value();
        else if (arg == "--demo") o.demo = true;
        else if (arg == "--frames") o.frames = std::stoi(value());
        else if (arg == "--screenshot") o.screenshot = value();
        else if (arg == "--no-vsync") o.vsync = false;
        else if (arg == "--start-region") o.startRegion = std::stoi(value());
        else if (arg == "--spawn") {
            std::string list = value();
            for (size_t at = 0; at <= list.size();) {
                const size_t comma = std::min(list.find(',', at), list.size());
                if (comma > at) o.spawn.push_back(list.substr(at, comma - at));
                at = comma + 1;
            }
        }
        else if (arg == "--autoplay") o.autoplay = static_cast<uint32_t>(std::stoul(value()));
        else if (arg == "--character") o.character = value();
        else if (arg == "--no-save") o.noSave = true;
        else if (arg == "--no-audio") audioSettings.enabled = false;
        else if (arg == "--windowed") o.windowed = true;
        else if (arg == "--volume") audioSettings.effects = std::clamp(std::stof(value()), 0.0f, 1.0f);
        else if (arg == "--music-volume") audioSettings.music = std::clamp(std::stof(value()), 0.0f, 1.0f);
        else if (arg == "--ui") uiOpen = value();
        else if (arg == "--walk") {
            const std::string v = value();
            const auto comma = v.find(',');
            o.walk = andesite::Point{std::stoi(v.substr(0, comma)), std::stoi(v.substr(comma + 1))};
        } else if (arg == "--connect") {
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

std::string findDataDir(const Options& o, const char* argv0) {
    if (o.dataDir) return *o.dataDir;
    namespace fs = std::filesystem;
    std::vector<fs::path> roots{fs::current_path()};
    std::error_code ec;
    const fs::path exe = fs::absolute(argv0, ec);
    if (!ec) roots.push_back(exe.parent_path());
    for (fs::path root : roots) {
        for (int up = 0; up < 5 && !root.empty(); up++) {
            for (const char* rel : {"andesite/data", "cpp/andesite/data", "data"}) {
                const fs::path candidate = root / rel;
                if (fs::exists(candidate / "levels.json", ec)) return candidate.string();
            }
            root = root.parent_path();
        }
    }
    throw std::runtime_error("cannot find the tuning data (andesite/data); pass --data DIR");
}

std::unique_ptr<std::ofstream> openJournal(const std::optional<std::string>& path) {
    if (!path) return nullptr;
    auto stream = std::make_unique<std::ofstream>(*path, std::ios::binary);
    if (!*stream) throw std::runtime_error("cannot write " + *path);
    return stream;
}

void printLine(const char* tag, const std::string& message) { std::cout << "[" << tag << "] " << message << "\n"; }

/// Prints travels, boss kills and deaths.
void logEvents(andesite::GameSimulation<S>& simulation, const char* tag) {
    simulation.onTickCompleted = [&simulation, tag](int tick, const andesite::GameEvents& events) {
        const std::string at = "tick " + std::to_string(tick) + ": ";
        for (const auto& t : events.traveled.all())
            printLine(tag, at + "player " + std::to_string(t.playerId) + " travelled to " + simulation.world().region(t.toRegion).displayName);
        for (const auto& k : events.killed.all())
            if (k.boss) printLine(tag, at + simulation.data().characters()[static_cast<size_t>(k.character)].displayName + " slain");
        for (const auto& d : events.heroDied.all()) printLine(tag, at + "player " + std::to_string(d.playerId) + " died");
    };
}

std::string hashText(const andesite::GameSimulation<S>& simulation) {
    char hash[17];
    std::snprintf(hash, sizeof hash, "%016llX", static_cast<unsigned long long>(simulation.stateHash()));
    return hash;
}

/// One server: ledger -> generic server -> game simulation.
class ServerMachine {
public:
    ServerMachine(const andesite::GameData& data, uint32_t seed, bg::IEventSource& source, bg::IPacketSender& sender, bool verbose, int startRegion = 0,
                  std::vector<std::string> spawn = {})
        : simulation(data, seed), server(sender, simulation), source_(source) {
        simulation.setStartRegion(startRegion);
        simulation.setStartSpawns(std::move(spawn));
        if (!verbose) return;
        server.log = [](const std::string& message) { printLine("server", message); };
        logEvents(simulation, "server");
    }

    bool step() {
        frame_.reset();
        if (!source_.fillFrame(frame_)) return false;
        server.processFrame(frame_);
        return true;
    }

    std::string summary() const {
        return "ticks=" + std::to_string(server.currentTick()) + " players=" + std::to_string(server.playerCount()) + " hash=" + hashText(simulation);
    }

    andesite::GameSimulation<S> simulation;
    bg::GameServer<HeroCommand> server;

private:
    bg::FrameEventBuffer frame_{1024, 256 * 1024};
    bg::IEventSource& source_;
};

/// Pointer pixels -> ground through the view's camera (people), or region-local units (bots).
struct ClientParts {
    andesite::GameState<S>& game;
    andesite::GameView<S> view;
    andesite::DirectPicker direct;
    andesite::HeroController<S> controller;
    /// The in-game UI: people only (bots point in region units, not pixels).
    std::optional<andesite::GameUi<S>> ui;

    ClientParts(andesite::GameState<S>& state, bool directPointer)
        : game(state), view(game, WindowWidth, WindowHeight),
          controller(game, directPointer ? static_cast<const andesite::IGroundPicker&>(direct) : static_cast<const andesite::IGroundPicker&>(view)) {
        view.setController(&controller);
        if (!directPointer) {
            ui.emplace(game, controller);
            view.setUi(&*ui);
            ui->debugOpen(uiOpen);
        }
    }
};

/// The character meshes and animations, loaded once for the windowed client (bots draw nothing).
std::string assetsDir;
andesite::CharacterArt* sharedArt() {
    static std::unique_ptr<andesite::CharacterArt> art;
    if (!art) {
        art = std::make_unique<andesite::CharacterArt>(assetsDir);
        if (!art->available()) std::cout << "[client] no character art in " << assetsDir << ": drawing capsules" << (art->error().empty() ? "" : " (" + art->error() + ")") << "\n";
    }
    return art.get();
}

/// The floor and wall textures, uploaded once for the windowed client.
andesite::SurfaceArt* sharedSurfaces() {
    static andesite::SurfaceArt surfaces(assetsDir);
    return &surfaces;
}

/// Sound for the windowed client: one mixer, its device and the sound files (assets/audio).
andesite::SoundBank* sharedSound(const andesite::GameData& data) {
    static std::unique_ptr<bg::audio::Mixer> mixer;
    static std::unique_ptr<bg::sdl::SdlAudio> device;
    static std::unique_ptr<andesite::SoundBank> bank;
    if (!audioSettings.enabled) return nullptr;
    if (!bank) {
        mixer = std::make_unique<bg::audio::Mixer>(48000);
        device = std::make_unique<bg::sdl::SdlAudio>(*mixer);
        if (!device->ok()) std::cout << "[client] no audio device: " << device->error() << "\n";
        const std::string dir = (std::filesystem::path(assetsDir) / "audio").string();
        bank = std::make_unique<andesite::SoundBank>(*mixer, data, dir);
        std::cout << "[client] " << bank->fileCount() << " sound files in " << dir << "\n";
    }
    return bank.get();
}

/// The local character save (the original's ASCharacterSaves): loaded before joining, written
/// every few seconds when it changed, and when leaving.
class CharacterStore {
public:
    explicit CharacterStore(std::filesystem::path path) : path_(std::move(path)) {}

    std::optional<andesite::CharacterSave> load() const {
        std::ifstream in(path_, std::ios::binary);
        if (!in) return std::nullopt;
        const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        andesite::CharacterSave save;
        if (!andesite::readSave(bytes, save)) {
            std::cout << "[client] character save " << path_.string() << " unreadable or from a newer version; starting fresh\n";
            return std::nullopt;
        }
        std::cout << "[client] loaded " << path_.string() << ": level " << save.level << ", " << save.bag.size() << " items\n";
        return save;
    }

    void maybeSave(const andesite::GameState<S>& game, uint32_t now, bool force) {
        if (!force && now - lastCheck_ < 5000) return;
        lastCheck_ = now;
        const auto save = game.currentSave();
        if (!save) return;
        const auto bytes = andesite::encodeSave(*save);
        if (bytes == lastSaved_) return;
        std::error_code ec;
        std::filesystem::create_directories(path_.parent_path(), ec);
        const auto temp = path_.string() + ".tmp";
        {
            std::ofstream out(temp, std::ios::binary);
            out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
            if (!out) return;
        }
        std::filesystem::rename(temp, path_, ec);
        if (ec) return;
        lastSaved_ = bytes;
        std::cout << "[client] saved " << path_.string() << ": level " << save->level << ", " << save->bag.size() << " bag items\n";
    }

private:
    std::filesystem::path path_;
    uint32_t lastCheck_ = 0;
    std::vector<uint8_t> lastSaved_;
};

std::filesystem::path savesDir;
std::filesystem::path settingsFile;

/// Fullscreen unless asked for a window, or an automated run (screenshots keep their size).
bool startFullscreen(const Options& o, bool setting) { return setting && !o.windowed && o.frames == 0; }

bg::gfx::RasterStyle rasterStyle(const andesite::Settings& s) { return {s.surfaceTextures, s.nearestTextures, s.affineTextures, s.snapVertices}; }

/// For the modes that skip the menu.
void applySavedVideo(const Options& o, bg::sdl::SdlPlatform& window) {
    const andesite::Settings s = andesite::Settings::load(settingsFile);
    if (startFullscreen(o, s.fullscreen)) window.setFullscreen(true);
    window.setRasterStyle(rasterStyle(s));
}

/// One player: ledger -> controller -> game (over the network or in this process) -> (optional)
/// window, sound and character save.
class PlayerMachine {
public:
    PlayerMachine(ClientParts& parts, bg::IClock& clock, bg::IEventSource& source, bg::sdl::SdlPlatform* window, bool replay)
        : parts_(parts), clock_(clock), source_(source), window_(window), replay_(replay) {
        if (window != nullptr) {
            parts.view.setArt(sharedArt());
            parts.view.setSurfaces(sharedSurfaces());
        }
        if (window != nullptr && parts.ui)
            if (andesite::SoundBank* bank = sharedSound(parts.game.data())) {
                sound_ = std::make_unique<andesite::SoundDirector<S>>(*bank, parts.game);
                sound_->setVolumes(audioSettings.effects, audioSettings.music);
                parts.ui->setSoundHook([this](const std::string& event) { sound_->play2d(event); });
            }
    }
    virtual ~PlayerMachine() {
        if (store_) store_->maybeSave(parts_.game, clock_.nowMs(), true);
    }
    PlayerMachine(const PlayerMachine&) = delete;
    PlayerMachine& operator=(const PlayerMachine&) = delete;

    /// Keep this character save up to date.
    void setStore(std::unique_ptr<CharacterStore> store) { store_ = std::move(store); }
    /// The window was closed (or Escape pressed without a UI): leave the program, not just the game.
    bool windowClosed() const { return windowClosed_; }
    void setVolumes(float effects, float music) {
        if (sound_) sound_->setVolumes(effects, music);
    }

    bool step() {
        frame_.reset();
        if (!source_.fillFrame(frame_)) return false;
        // With the UI, Escape opens its menu and "Leave Game" quits; without it Escape quits.
        const bool hasUi = parts_.ui.has_value();
        bool quit = wantsToQuit(frame_, !hasUi);
        if (quit) windowClosed_ = true;
        if (replay_) {
            if (window_ != nullptr) {
                windowEvents_.reset();
                window_->poll(windowEvents_, 0);
                quit = quit || wantsToQuit(windowEvents_, true);
            }
            paceToRecording(frame_.frameTime());
        }
        const bool goesOn = play(frame_);
        if (store_) store_->maybeSave(parts_.game, frame_.frameTime(), false);
        if (sound_) sound_->update(frame_.frameTime()); // before the UI drains the feedback
        if (window_ != nullptr) parts_.view.render(*window_, frame_.frameTime());
        if (hasUi && parts_.ui->quitRequested()) quit = true;
        return !quit && goesOn;
    }

protected:
    /// Advances the game by one frame. Returns whether it goes on.
    virtual bool play(const bg::FrameEventBuffer& frame) = 0;

private:
    static bool wantsToQuit(const bg::FrameEventBuffer& frame, bool escapeQuits) {
        for (const bg::Event& e : frame.events()) {
            if (e.type == bg::EventType::Quit) return true;
            if (e.type == bg::EventType::Key) {
                const auto key = bg::asKey(e);
                if (escapeQuits && key.key == bg::Key::Escape && key.down) return true;
            }
        }
        return false;
    }

    void paceToRecording(uint32_t recordedTime) {
        if (!replayRealStart_) {
            replayRealStart_ = clock_.nowMs();
            replayRecordedStart_ = recordedTime;
        }
        const uint32_t target = recordedTime - replayRecordedStart_;
        while (clock_.nowMs() - *replayRealStart_ < target) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    ClientParts& parts_;
    std::unique_ptr<andesite::SoundDirector<S>> sound_;
    bool windowClosed_ = false;

public:
    /// What the client sees (visual checks: printed with the screenshot).
    void describe(std::ostream& out) const {
        const andesite::Snapshot* s = parts_.game.latest();
        if (s == nullptr || !parts_.game.hasHero()) return;
        const auto at = andesite::Motion<S>::toPoint(parts_.game.localHero().position);
        int living = 0, near = 0;
        for (const auto& e : s->enemies) {
            if (e.dead) continue;
            living++;
            const int64_t dx = e.x / 16 - at.x, dy = e.y / 16 - at.y;
            near += dx * dx + dy * dy < 1500 * 1500 ? 1 : 0;
        }
        out << "[client] region " << int(parts_.game.localHero().region) << " at " << at.x << "," << at.y << ": " << living << " enemies, " << near
            << " within 1500, " << s->projectiles.size() << " projectiles, " << s->effects.size() << " effects\n";
    }

private:
    bg::IClock& clock_;
    bg::IEventSource& source_;
    bg::sdl::SdlPlatform* window_;
    bool replay_;
    bg::FrameEventBuffer frame_;
    bg::FrameEventBuffer windowEvents_{64, 1024};
    std::optional<uint32_t> replayRealStart_;
    uint32_t replayRecordedStart_ = 0;
    std::unique_ptr<CharacterStore> store_;
};

/// A networked client: the game comes from a server.
class ClientMachine final : public PlayerMachine {
public:
    ClientMachine(andesite::ClientGame<S>& game, ClientParts& parts, bg::IClock& clock, bg::IEventSource& source, bg::IPacketSender& sender,
                  bg::sdl::SdlPlatform* window, bool replay)
        : PlayerMachine(parts, clock, source, window, replay), game_(game), client_(sender, parts.controller, game, Config::TicksPerSecond) {}
    ~ClientMachine() override { client_.disconnect(); }

    /// Play this character (and keep its save up to date).
    void useCharacter(std::unique_ptr<CharacterStore> store) {
        game_.setCharacter(store->load());
        setStore(std::move(store));
    }
    const bg::GameClient<HeroCommand>& client() const { return client_; }

protected:
    bool play(const bg::FrameEventBuffer& frame) override {
        client_.processFrame(frame);
        for (const auto& message : game_.takeOutgoing()) client_.sendMessage(message);
        return client_.state() != bg::ConnectionState::Rejected;
    }

private:
    andesite::ClientGame<S>& game_;
    bg::GameClient<HeroCommand> client_;
};

/// A solo game: the simulation is called directly.
class SoloMachine final : public PlayerMachine {
public:
    SoloMachine(andesite::LocalGame<S>& game, ClientParts& parts, bg::IClock& clock, bg::IEventSource& source, bg::sdl::SdlPlatform* window, bool replay)
        : PlayerMachine(parts, clock, source, window, replay), game_(game), controller_(parts.controller) {
        logEvents(game.simulation(), "solo");
    }

    std::string summary() const { return "ticks=" + std::to_string(game_.currentTick()) + " hash=" + hashText(game_.simulation()); }

protected:
    bool play(const bg::FrameEventBuffer& frame) override {
        game_.processFrame(frame, controller_);
        return true;
    }

private:
    andesite::LocalGame<S>& game_;
    andesite::HeroController<S>& controller_;
};

/// Clicks one hub-local point once the hero exists (the --walk debugging aid). Its events go
/// through the ledger like any input, so a recorded client replays it.
class ScriptedWalk final : public bg::IEventProducer {
public:
    ScriptedWalk(const andesite::GameState<S>& game, andesite::Point target) : game_(game), target_(target) {}
    void poll(bg::FrameEventBuffer& frame, uint32_t now) override {
        if (state_ == 0 && game_.hasHero()) {
            bg::pushPointer(frame, now, target_.x, target_.y);
            bg::pushKey(frame, now, bg::Key::MouseLeft, true);
            state_ = 1;
        } else if (state_ == 1) {
            bg::pushKey(frame, now, bg::Key::MouseLeft, false);
            state_ = 2;
        }
    }

private:
    const andesite::GameState<S>& game_;
    andesite::Point target_;
    int state_ = 0;
};

struct LiveServer {
    bg::os::UdpTransport transport;
    std::unique_ptr<std::ofstream> journal;
    bg::LiveEventSource source;
    ServerMachine machine;

    LiveServer(const andesite::GameData& data, uint32_t seed, bg::IClock& clock, uint16_t port, const std::optional<std::string>& journalPath, int startRegion,
               std::vector<std::string> spawn)
        : transport(bg::os::UdpTransport::listen(port)), journal(openJournal(journalPath)), source(clock, {&transport}, journal.get()),
          machine(data, seed, source, transport, true, startRegion, std::move(spawn)) {}
};

struct LiveClient {
    bg::os::UdpTransport transport;
    andesite::ClientGame<S> game;
    ClientParts parts;
    std::unique_ptr<andesite::WanderBot<S>> bot;
    std::unique_ptr<ScriptedWalk> walk;
    std::unique_ptr<std::ofstream> journal;
    bg::LiveEventSource source;
    ClientMachine machine;

    LiveClient(const andesite::GameData& data, bg::IClock& clock, const std::string& host, uint16_t port, bg::sdl::SdlPlatform* window,
               const std::optional<std::string>& journalPath, std::optional<uint32_t> botSeed, std::optional<andesite::Point> walkTo)
        : transport(bg::os::UdpTransport::connect(host, port)), game(data), parts(game, botSeed.has_value() || walkTo.has_value()),
          bot(botSeed ? std::make_unique<andesite::WanderBot<S>>(parts.game, *botSeed) : nullptr),
          walk(walkTo ? std::make_unique<ScriptedWalk>(parts.game, *walkTo) : nullptr), journal(openJournal(journalPath)),
          source(clock, producers(window, bot.get(), walk.get(), transport), journal.get()), machine(game, parts, clock, source, transport, window, false) {}

    static std::vector<bg::IEventProducer*> producers(bg::sdl::SdlPlatform* window, bg::IEventProducer* bot, bg::IEventProducer* walk,
                                                      bg::os::UdpTransport& transport) {
        std::vector<bg::IEventProducer*> list;
        // With a scripted walk the pointer is region-local, so the window's own pointer events stay out.
        if (window != nullptr && walk == nullptr) list.push_back(window);
        if (bot != nullptr) list.push_back(bot);
        if (walk != nullptr) list.push_back(walk);
        list.push_back(&transport);
        return list;
    }
};

std::vector<std::unique_ptr<LiveClient>> makeBots(const andesite::GameData& data, bg::IClock& clock, uint16_t port, int count) {
    std::vector<std::unique_ptr<LiveClient>> bots;
    for (int i = 1; i <= count; i++)
        bots.push_back(std::make_unique<LiveClient>(data, clock, "127.0.0.1", port, nullptr, std::nullopt, static_cast<uint32_t>(i), std::nullopt));
    return bots;
}

/// A person plays their saved character; automated runs (--autoplay, --walk) never save.
std::unique_ptr<CharacterStore> characterStore(const Options& o) {
    if (o.noSave || o.autoplay || o.walk || o.startRegion > 0) return nullptr;
    return std::make_unique<CharacterStore>(savesDir / (o.character + ".sav"));
}
void useCharacter(const Options& o, LiveClient& client) {
    if (auto store = characterStore(o)) client.machine.useCharacter(std::move(store));
}

template <class BeforeClient>
void runFrames(const Options& o, PlayerMachine& client, bg::sdl::SdlPlatform& window, BeforeClient beforeClient) {
    for (int frame = 0; o.frames == 0 || frame < o.frames; frame++) {
        beforeClient();
        if (o.screenshot && o.frames > 0 && frame == o.frames - 1) {
            window.requestScreenshot(*o.screenshot);
            client.describe(std::cout);
        }
        if (!client.step()) break;
    }
}

int runHost(const Options& o, const andesite::GameData& data) {
    bg::os::SystemClock clock;
    LiveServer server(data, o.seed, clock, o.port, o.journalPath("server"), o.startRegion, o.spawn);
    bg::sdl::SdlPlatform window("Andesite Sun (BatchGame) - host :" + std::to_string(o.port), WindowWidth, WindowHeight, o.vsync);
    applySavedVideo(o, window);
    LiveClient client(data, clock, "127.0.0.1", o.port, &window, o.journalPath("client"), o.autoplay, o.walk);
    useCharacter(o, client);
    auto bots = makeBots(data, clock, o.port, o.bots);
    runFrames(o, client.machine, window, [&] {
        server.machine.step();
        for (auto& bot : bots) bot->machine.step();
    });
    bots.clear();
    server.machine.step();
    std::cout << "[server] final: " << server.machine.summary() << "\n";
    return 0;
}

/// Brings the saved character into a solo game through the ledger.
class SavedCharacter final : public bg::IEventProducer {
public:
    explicit SavedCharacter(std::optional<andesite::CharacterSave> save) : save_(std::move(save)) {}
    void poll(bg::FrameEventBuffer& frame, uint32_t now) override {
        if (!save_) return;
        if (!andesite::LocalGame<S>::pushCharacter(frame, now, *save_)) throw std::runtime_error("the character save is too large");
        save_.reset();
    }

private:
    std::optional<andesite::CharacterSave> save_;
};

void setUpSolo(const Options& o, andesite::LocalGame<S>& game) {
    game.simulation().setStartRegion(o.startRegion);
    game.simulation().setStartSpawns(o.spawn);
}

int runSolo(const Options& o, const andesite::GameData& data) {
    bg::os::SystemClock clock;
    bg::sdl::SdlPlatform window("Andesite Sun (BatchGame) - solo", WindowWidth, WindowHeight, o.vsync);
    applySavedVideo(o, window);
    andesite::LocalGame<S> game(data, o.seed);
    setUpSolo(o, game);
    ClientParts parts(game, o.autoplay.has_value() || o.walk.has_value());

    auto store = characterStore(o);
    SavedCharacter character(store ? store->load() : std::nullopt);
    std::optional<andesite::WanderBot<S>> bot;
    std::optional<ScriptedWalk> walk;
    std::vector<bg::IEventProducer*> producers{&character};
    if (o.autoplay) producers.push_back(&bot.emplace(game, *o.autoplay));
    if (o.walk) producers.push_back(&walk.emplace(game, *o.walk));
    else producers.push_back(&window);
    const auto journal = openJournal(o.journalPath("solo"));
    bg::LiveEventSource source(clock, producers, journal.get());

    SoloMachine machine(game, parts, clock, source, &window, false);
    if (store) machine.setStore(std::move(store));
    runFrames(o, machine, window, [] {});
    printLine("solo", "final: " + machine.summary());
    return 0;
}

std::atomic<bool> stopRequested{false};

int runServer(const Options& o, const andesite::GameData& data) {
    bg::os::SystemClock clock;
    LiveServer server(data, o.seed, clock, o.port, o.journalPath("server"), o.startRegion, o.spawn);
    auto bots = makeBots(data, clock, o.port, o.bots);
    std::signal(SIGINT, [](int) { stopRequested = true; });
    std::cout << "[server] listening on UDP " << o.port << ", world seed " << o.seed << ", Ctrl+C to stop" << std::endl;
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

int runClient(const Options& o, const andesite::GameData& data) {
    bg::os::SystemClock clock;
    bg::sdl::SdlPlatform window("Andesite Sun (BatchGame) - " + o.host + ":" + std::to_string(o.port), WindowWidth, WindowHeight, o.vsync);
    applySavedVideo(o, window);
    LiveClient client(data, clock, o.host, o.port, &window, o.journalPath("client"), o.autoplay, o.walk);
    useCharacter(o, client);
    runFrames(o, client.machine, window, [] {});
    return 0;
}

int replayServer(const Options& o, const andesite::GameData& data) {
    std::ifstream in(o.requireFile(), std::ios::binary);
    if (!in) throw std::runtime_error("cannot read " + o.requireFile());
    bg::ReplayEventSource source(in);
    ServerMachine server(data, o.seed, source, bg::NullPacketSender::instance(), true, o.startRegion, o.spawn);
    while (server.step()) {
    }
    std::cout << "[server] final: " << server.summary() << "\n";
    return 0;
}

int replayClient(const Options& o, const andesite::GameData& data) {
    bg::os::SystemClock clock;
    std::ifstream in(o.requireFile(), std::ios::binary);
    if (!in) throw std::runtime_error("cannot read " + o.requireFile());
    bg::ReplayEventSource source(in);
    bg::sdl::SdlPlatform window("Andesite Sun (BatchGame) - replay", WindowWidth, WindowHeight, o.vsync);
    applySavedVideo(o, window);
    // A recorded --walk or --autoplay client used region-local pointer units; a person's pixels.
    andesite::ClientGame<S> game(data);
    ClientParts parts(game, o.walk.has_value() || o.autoplay.has_value());
    ClientMachine client(game, parts, clock, source, bg::NullPacketSender::instance(), &window, true);
    runFrames(o, client, window, [] {});
    return 0;
}

int replaySolo(const Options& o, const andesite::GameData& data) {
    bg::os::SystemClock clock;
    std::ifstream in(o.requireFile(), std::ios::binary);
    if (!in) throw std::runtime_error("cannot read " + o.requireFile());
    bg::ReplayEventSource source(in);
    bg::sdl::SdlPlatform window("Andesite Sun (BatchGame) - replay", WindowWidth, WindowHeight, o.vsync);
    applySavedVideo(o, window);
    andesite::LocalGame<S> game(data, o.seed);
    setUpSolo(o, game);
    ClientParts parts(game, o.walk.has_value() || o.autoplay.has_value());
    SoloMachine machine(game, parts, clock, source, &window, true);
    runFrames(o, machine, window, [] {});
    printLine("solo", "final: " + machine.summary());
    return 0;
}

// ---- The front end: the main menu, and games started from it -----------------------------------

void applyVolumes(const andesite::Settings& s) {
    audioSettings.effects = s.masterVolume * s.effectsVolume;
    audioSettings.music = s.masterVolume * s.musicVolume;
}

void applyVideo(bg::sdl::SdlPlatform& window, const andesite::Settings& s, const Options& o) {
    const bool full = startFullscreen(o, s.fullscreen);
    window.setFullscreen(full);
    if (!full) window.setWindowSize(s.windowWidth, s.windowHeight);
    window.setPacing(s.vsync && o.vsync);
    window.setRasterStyle(rasterStyle(s));
}

std::string characterLine(const andesite::GameData& data, const std::string& name) {
    const std::string& hero = data.character("Hero").displayName;
    std::ifstream in(savesDir / (name + ".sav"), std::ios::binary);
    if (!in) return hero + " - a new hero";
    const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    andesite::CharacterSave save;
    return andesite::readSave(bytes, save) ? hero + " - level " + std::to_string(save.level) : hero + " - a new hero";
}

/// The backdrop behind the main menu: dark, with a slow ember glow.
void drawBackdrop(bg::sdl::SdlPlatform& window, uint32_t nowMs) {
    bg::gfx::Camera idle;
    idle.orthographic = true;
    idle.eye = {0, 100, 100};
    idle.target = {0, 0, 0};
    window.beginFrame({6, 5, 5, 255}, idle);
    const float w = static_cast<float>(window.width()), h = static_cast<float>(window.height());
    const float pulse = 0.5f + 0.5f * std::sin(static_cast<float>(nowMs) / 1800.0f);
    for (int i = 6; i >= 1; i--) {
        const auto a = static_cast<uint8_t>(10 + 6 * pulse);
        window.fillCircle(w / 2, h * 1.05f, static_cast<float>(i) * h * 0.14f, {static_cast<uint8_t>(60 + 10 * i), 22, 8, a});
    }
}

struct SessionResult {
    bool exitApp = false;
    std::string status;
};

/// One game from the menu: hosting (an in-process server on --port) or joining `address`.
SessionResult runSession(const Options& o, const andesite::GameData& data, andesite::Settings& settings, bg::sdl::SdlPlatform& window, bg::IClock& clock,
                         const std::optional<std::string>& address) {
    std::unique_ptr<LiveServer> server;
    std::string host = "127.0.0.1";
    uint16_t port = o.port;
    if (address) {
        host = *address;
        if (const auto colon = host.rfind(':'); colon != std::string::npos) {
            try {
                port = static_cast<uint16_t>(std::stoi(host.substr(colon + 1)));
            } catch (...) {
                return {false, "That address's port is not a number."};
            }
            host = host.substr(0, colon);
        }
    } else {
        uint32_t seed = o.seed;
        if (!o.seedGiven) seed = static_cast<uint32_t>(std::chrono::system_clock::now().time_since_epoch().count());
        try {
            server = std::make_unique<LiveServer>(data, seed, clock, port, std::nullopt, 0, std::vector<std::string>{});
        } catch (const std::exception& e) {
            return {false, "Could not host on UDP port " + std::to_string(port) + ": " + e.what()};
        }
    }
    std::unique_ptr<LiveClient> client;
    try {
        client = std::make_unique<LiveClient>(data, clock, host, port, &window, std::nullopt, std::nullopt, std::nullopt);
    } catch (const std::exception& e) {
        return {false, e.what()};
    }
    if (!o.noSave) client->machine.useCharacter(std::make_unique<CharacterStore>(savesDir / (settings.character + ".sav")));
    andesite::GameUi<S>& ui = *client->parts.ui;
    andesite::Menu::Hooks hooks;
    hooks.resume = [&] { ui.closeMenu(); };
    hooks.leave = [&] { ui.requestLeave(); };
    hooks.exit = [&] { ui.requestExit(); };
    hooks.videoChanged = [&] {
        applyVideo(window, settings, o);
        settings.save(settingsFile);
    };
    hooks.audioChanged = [&] {
        applyVolumes(settings);
        client->machine.setVolumes(audioSettings.effects, audioSettings.music);
    };
    andesite::Menu menu(true, settings, hooks, window.windowSizes());
    if (server) {
        std::string where;
        for (const std::string& a : bg::os::localAddresses()) where += (where.empty() ? "" : "  or  ") + a + ":" + std::to_string(port);
        menu.setHostLine(where.empty() ? "Hosting on UDP port " + std::to_string(port) : "Others can join at " + where);
    }
    ui.attachMenu(&menu);
    window.setTitle(server ? "Andesite Sun - hosting on :" + std::to_string(port) : "Andesite Sun - " + host + ":" + std::to_string(port));

    SessionResult result;
    const uint32_t started = clock.nowMs();
    for (int frame = 0; o.frames == 0 || frame < o.frames; frame++) {
        if (server) server->machine.step();
        if (o.screenshot && o.frames > 0 && frame == o.frames - 1) window.requestScreenshot(*o.screenshot);
        if (!client->machine.step()) break;
        const auto state = client->machine.client().state();
        if (state == bg::ConnectionState::Connecting && clock.nowMs() - started > 8000) {
            result.status = "No answer from " + host + ":" + std::to_string(port) + ".";
            break;
        }
        if (state == bg::ConnectionState::Rejected) {
            result.status = "The host turned us away (the game is full, or runs a different version).";
            break;
        }
        if (state == bg::ConnectionState::Disconnected) {
            result.status = "The connection to the host was lost.";
            break;
        }
    }
    result.exitApp = ui.exitRequested() || client->machine.windowClosed() || o.frames > 0;
    ui.attachMenu(nullptr);
    client.reset(); // saves the character and says goodbye
    if (server) {
        server->machine.step();
        std::cout << "[server] final: " << server->machine.summary() << "\n";
    }
    window.setTitle("Andesite Sun");
    return result;
}

int runFrontEnd(const Options& o, const andesite::GameData& data) {
    andesite::Settings settings = andesite::Settings::load(settingsFile);
    if (o.character != "Character") settings.character = o.character;
    bg::os::SystemClock clock;
    bg::sdl::SdlPlatform window("Andesite Sun", settings.windowWidth, settings.windowHeight, settings.vsync && o.vsync);
    if (startFullscreen(o, settings.fullscreen)) window.setFullscreen(true);
    window.setRasterStyle(rasterStyle(settings));
    applyVolumes(settings);
    andesite::SoundBank* bank = sharedSound(data);
    std::string status;
    int frames = 0;
    bool startNow = uiOpen.find("start") != std::string::npos;
    while (true) {
        enum class Next { Stay, Start, Join, Exit } next = startNow ? Next::Start : Next::Stay;
        startNow = false;
        std::string address;
        andesite::Menu::Hooks hooks;
        andesite::Menu* self = nullptr;
        hooks.start = [&] { next = Next::Start; };
        hooks.join = [&](const std::string& a) {
            address = a;
            next = Next::Join;
        };
        hooks.newCharacter = [&] {
            // Keep the old save beside the new one, just in case.
            std::error_code error;
            const auto file = savesDir / (settings.character + ".sav");
            if (std::filesystem::exists(file, error)) std::filesystem::rename(file, savesDir / (settings.character + ".sav.old"), error);
            self->setCharacterLine(characterLine(data, settings.character));
            self->setStatus("A new hero awaits. The old save is kept as " + settings.character + ".sav.old.");
        };
        hooks.exit = [&] { next = Next::Exit; };
        hooks.videoChanged = [&] {
            applyVideo(window, settings, o);
            settings.save(settingsFile);
        };
        hooks.audioChanged = [&] { applyVolumes(settings); };
        andesite::Menu menu(false, settings, hooks, window.windowSizes());
        self = &menu;
        menu.setCharacterLine(characterLine(data, settings.character));
        menu.setStatus(status);
        if (uiOpen.find("video") != std::string::npos) menu.show(andesite::Menu::Page::Video);
        else if (uiOpen.find("audio") != std::string::npos) menu.show(andesite::Menu::Page::Audio);
        else if (uiOpen.find("join") != std::string::npos) menu.show(andesite::Menu::Page::Join);
        bg::FrameEventBuffer frame;
        while (next == Next::Stay) {
            frame.reset();
            const uint32_t now = clock.nowMs();
            window.poll(frame, now);
            for (const bg::Event& e : frame.events()) {
                if (e.type == bg::EventType::Quit) next = Next::Exit;
                const auto payload = e.type == bg::EventType::Text ? frame.payload(e) : std::span<const uint8_t>{};
                menu.takeEvent(e, std::string_view(reinterpret_cast<const char*>(payload.data()), payload.size()));
            }
            if (bank != nullptr) bank->setLoop(andesite::SoundBank::MusicLoop, {"Music.Menu", "Music"}, audioSettings.music);
            if (o.frames > 0 && ++frames >= o.frames) {
                if (o.screenshot) window.requestScreenshot(*o.screenshot);
                next = Next::Exit;
            }
            drawBackdrop(window, now);
            menu.render(window, now);
            window.endFrame();
        }
        settings.save(settingsFile);
        if (next == Next::Exit) break;
        const SessionResult result = runSession(o, data, settings, window, clock, next == Next::Join ? std::optional<std::string>(address) : std::nullopt);
        status = result.status;
        if (result.exitApp) break;
    }
    settings.save(settingsFile);
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    try {
        const Options o = parse(argc, argv);
        const std::string dataDir = findDataDir(o, argv[0]);
        assetsDir = (std::filesystem::path(dataDir).parent_path() / "assets").string();
        {
            std::error_code ec;
            const auto exe = std::filesystem::absolute(argv[0], ec);
            savesDir = (ec ? std::filesystem::current_path() : exe.parent_path()) / "saves";
            settingsFile = savesDir.parent_path() / "settings.ini";
        }
        andesite::GameData data;
        if (andesite::GameData::load(dataDir, &data) != bg::Error::None) {
            std::cerr << "fatal: cannot load the game data in " << dataDir << "\n";
            return 2;
        }
        data.setDemoActive(o.demo);
        if (o.mode == "play") return runFrontEnd(o, data);
        if (o.mode == "solo") return runSolo(o, data);
        if (o.mode == "host") return runHost(o, data);
        if (o.mode == "server") return runServer(o, data);
        if (o.mode == "client") return runClient(o, data);
        if (o.mode == "replay-server") return replayServer(o, data);
        if (o.mode == "replay-client") return replayClient(o, data);
        if (o.mode == "replay-solo") return replaySolo(o, data);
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
