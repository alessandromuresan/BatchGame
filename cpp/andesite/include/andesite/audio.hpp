#pragma once
// Sound for the client: the port of the original's ASSound and ASAudioSubsystem.
//
// Sounds are named events ("Hero.Attack"). An event plays `<Event>.wav` with every '.' written
// as '_', or one of its variants `<Event>_2.wav` .. `_8.wav` picked at random, found anywhere
// under the audio folder. A missing sound is silent. sounds.json tunes each event's volume and
// pitch range, how far 3D sounds carry from the local hero (full within HearingRadius, silent
// HearingFalloff further) and how many play at once.
//
// The director watches what the client sees (snapshots, feedback, travel) and fires the same
// events the original did. Presentation only: none of this touches the simulation.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <initializer_list>
#include <optional>
#include <random>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "andesite/client_game.hpp"
#include "bg/audio.hpp"

namespace andesite {

class SoundBank {
public:
    SoundBank(bg::audio::Mixer& mixer, const GameData& data, const std::string& directory) : mixer_(mixer), data_(data) {
        std::error_code error;
        if (!directory.empty() && std::filesystem::is_directory(directory, error))
            for (const auto& entry : std::filesystem::recursive_directory_iterator(directory, error)) {
                if (!entry.is_regular_file() || entry.path().extension() != ".wav") continue;
                files_[entry.path().stem().string()] = entry.path().string();
            }
        mixer_.setMaxVoices(std::max(1, data.sounds().maxVoices) + 2); // + music and ambience
    }

    /// How many sound files were found.
    size_t fileCount() const { return files_.size(); }
    bool exists(const std::string& event) { return !resolve(event).variants.empty(); }

    /// Plays the first of `events` that has a sound. Returns the voice (0: none).
    bg::audio::VoiceId play(std::initializer_list<std::string> events, float gain = 1.0f, float pan = 0.0f, bool loop = false, float fadeIn = 0.0f) {
        for (const std::string& event : events) {
            Entry& e = resolve(event);
            if (e.variants.empty()) continue;
            std::uniform_int_distribution<size_t> pick(0, e.variants.size() - 1);
            std::uniform_real_distribution<float> pitch(e.pitchMin, std::max(e.pitchMin, e.pitchMax));
            bg::audio::PlayParams p;
            p.volume = e.volume * gain;
            p.pitch = loop ? 1.0f : pitch(rng_);
            p.pan = pan;
            p.loop = loop;
            p.fadeInSeconds = fadeIn;
            if (played_.size() >= 256) played_.erase(played_.begin());
            played_.push_back(event);
            return mixer_.play(e.variants[pick(rng_)], p);
        }
        return 0;
    }

    /// The first of `events` that has a sound, or "".
    std::string firstExisting(const std::vector<std::string>& events) {
        for (const std::string& e : events)
            if (exists(e)) return e;
        return {};
    }

    /// The events played lately, oldest first (the last 256; for tests and debugging).
    const std::vector<std::string>& played() const { return played_; }
    void clearPlayed() { played_.clear(); }

    /// Fades a voice out and lets it go.
    void stop(bg::audio::VoiceId voice, float fadeSeconds) { mixer_.stop(voice, fadeSeconds); }

    /// The looping tracks (the original's ASAudioSubsystem): slot 0 music, 1 ambience. The first
    /// of `events` with a sound plays; a change cross-fades over 2 s, the same event carries on
    /// (from the menu into the game, from region to region).
    enum LoopSlot { MusicLoop = 0, AmbienceLoop = 1 };
    void setLoop(LoopSlot slot, const std::vector<std::string>& events, float volume) {
        Loop& l = loops_[slot];
        const std::string wanted = firstExisting(events);
        if (wanted != l.event) {
            if (l.voice != 0) mixer_.stop(l.voice, 2.0f);
            l.event = wanted;
            l.voice = wanted.empty() ? 0 : play({wanted}, volume, 0, true, 2.0f);
            l.volume = volume;
        } else if (l.voice != 0 && volume != l.volume) {
            mixer_.setVolume(l.voice, resolve(wanted).volume * volume);
            l.volume = volume;
        }
    }
    const std::string& loopEvent(LoopSlot slot) const { return loops_[slot].event; }

private:
    struct Entry {
        std::vector<bg::audio::ClipId> variants;
        float volume = 1, pitchMin = 1, pitchMax = 1;
    };

    Entry& resolve(const std::string& event) {
        auto found = entries_.find(event);
        if (found != entries_.end()) return found->second;
        Entry& e = entries_[event];
        std::string base = event;
        std::replace(base.begin(), base.end(), '.', '_');
        for (const SoundDef& d : data_.sounds().sounds) {
            if (d.event != event) continue;
            e.volume = static_cast<float>(d.volume.num) / static_cast<float>(d.volume.den);
            e.pitchMin = static_cast<float>(d.pitchMin.num) / static_cast<float>(d.pitchMin.den);
            e.pitchMax = static_cast<float>(d.pitchMax.num) / static_cast<float>(d.pitchMax.den);
            if (!d.file.empty()) base = std::filesystem::path(d.file).stem().string();
        }
        load(e, base);
        for (int variant = 2; variant <= 8; variant++) load(e, base + "_" + std::to_string(variant));
        return e;
    }

    void load(Entry& e, const std::string& name) {
        const auto file = files_.find(name);
        if (file == files_.end()) return;
        bg::audio::Clip clip;
        if (bg::Error error = bg::audio::loadWavFile(file->second, &clip); error != bg::Error::None) {
            bg::logError("audio", (file->second + ": " + bg::errorText(error)).c_str());
            return;
        }
        e.variants.push_back(mixer_.add(std::move(clip)));
    }

    bg::audio::Mixer& mixer_;
    const GameData& data_;
    std::unordered_map<std::string, std::string> files_; // stem -> path
    std::unordered_map<std::string, Entry> entries_;
    std::vector<std::string> played_;
    struct Loop {
        std::string event;
        bg::audio::VoiceId voice = 0;
        float volume = 1;
    };
    std::array<Loop, 2> loops_{};
    std::mt19937 rng_{std::random_device{}()};
};

template <bg::SimScalar S>
class SoundDirector {
public:
    SoundDirector(SoundBank& bank, const ClientGame<S>& game) : bank_(bank), game_(game) {}

    /// Effects volume and music volume (0..1).
    void setVolumes(float effects, float music) {
        effects_ = effects;
        music_ = music;
    }

    /// A 2D sound (the UI's).
    void play2d(const std::string& event) { bank_.play({event}, effects_); }

    /// Call once a frame, before the UI reads (and clears) the client's feedback.
    void update(uint32_t nowMs) {
        const Snapshot* s = game_.latest();
        const World* world = game_.world();
        const int me = game_.localPlayerId();
        if (s == nullptr || world == nullptr || me < 0 || me >= Config::MaxPlayers || !game_.hasPrediction()) {
            updateMusic(nullptr, nullptr);
            return;
        }
        const HeroMotion<S>& hero = game_.localHero();
        const int region = hero.region;
        listenerX_ = bg::ScalarOps<S>::toFloat(hero.position.x);
        listenerY_ = bg::ScalarOps<S>::toFloat(hero.position.y);
        const bool fresh = s != lastSnapshot_;
        lastSnapshot_ = s;
        bool travelled = false;
        if (region != region_) {
            // A new region: what is already there is not news.
            travelled = region_ >= 0;
            region_ = region;
            seen_.clear();
            items_.clear();
            effects_seen_.clear();
            primed_ = false;
        }
        if (fresh) {
            heroes(*s, me);
            enemies(*s);
            npcs(*s);
            things(*s);
            primed_ = true;
        }
        steps(*s, me);
        feedback();
        if (game_.lastTravelAt() != travelAt_) { // joining is not travel (it stays 0)
            travelled = true;
            travelAt_ = game_.lastTravelAt();
        }
        if (travelled && (portalAt_ == 0 || nowMs - portalAt_ > 500)) { // the message and the new region may come apart
            play2d("World.Portal");
            portalAt_ = nowMs;
        }
        if (game_.bossSlainAt() != 0 && game_.bossSlainAt() != bossSlainAt_) {
            play2d("Boss.Slain");
            bossSlainAt_ = game_.bossSlainAt();
        }
        updateMusic(&world->region(region), s);
    }

private:
    /// Volume and pan of a sound at a point, heard from the local hero (none: out of earshot).
    std::optional<std::pair<float, float>> hear(float x, float y) const {
        const SoundsDef& d = game_.data().sounds();
        const float radius = static_cast<float>(d.hearingRadius.num) / static_cast<float>(d.hearingRadius.den);
        const float falloff = std::max(1.0f, static_cast<float>(d.hearingFalloff.num) / static_cast<float>(d.hearingFalloff.den));
        const float dx = x - listenerX_, dy = y - listenerY_;
        const float distance = std::sqrt(dx * dx + dy * dy);
        const float gain = distance <= radius ? 1.0f : 1.0f - (distance - radius) / falloff;
        if (gain <= 0.01f) return std::nullopt;
        // The camera looks along (1, 1): screen right is (-1, 1) / sqrt 2.
        const float across = (dy - dx) * 0.70710678f;
        const float pan = std::clamp(across / (radius + falloff * 0.5f), -0.8f, 0.8f);
        return std::pair{gain, pan};
    }

    void at(float x, float y, std::initializer_list<std::string> events) {
        if (const auto h = hear(x, y)) bank_.play(events, effects_ * h->first, h->second);
    }

    static const char* actionEvent(Action a) {
        switch (a) {
        case Action::Attack: return "Attack";
        case Action::Cast: return "Cast";
        case Action::Nova: return "Nova";
        case Action::Heal: return "Heal";
        case Action::Hit: return "Hit";
        case Action::Death: return "Death";
        case Action::ChargeWindup: return "ChargeWindup";
        case Action::Charge: return "Charge";
        case Action::Summon: return "Summon";
        case Action::Drink: return "Drink";
        case Action::Greet: return "Greet";
        default: return nullptr;
        }
    }

    /// A character's action started: `<Id>.<Action>`, else `Hero.<Action>` / `Enemy.<Action>`.
    void action(int key, const std::string& character, bool isHero, Action a, uint8_t seq, float x, float y) {
        // First sight is not news (a character already busy when it came into view).
        auto [it, inserted] = seen_.try_emplace(key, seq);
        if (inserted || it->second == seq) return;
        it->second = seq;
        const char* name = actionEvent(a);
        if (name == nullptr) return;
        at(x, y, {character + "." + name, std::string(isHero ? "Hero." : "Enemy.") + name});
    }

    void heroes(const Snapshot& s, int me) {
        for (int id = 0; id < Config::MaxPlayers; id++) {
            const SnapshotHero& h = s.heroes[static_cast<size_t>(id)];
            if (!h.connected || h.region != region_) continue;
            const float x = id == me ? listenerX_ : static_cast<float>(h.x) / 16, y = id == me ? listenerY_ : static_cast<float>(h.y) / 16;
            action(1000 + id, "Hero", true, h.action, h.actionSeq, x, y);
        }
    }

    void enemies(const Snapshot& s) {
        const auto& chars = game_.data().characters();
        for (const SnapshotEnemy& e : s.enemies) {
            const std::string& id = chars[std::min<size_t>(e.character, chars.size() - 1)].id;
            action(e.id, id, false, e.action, e.actionSeq, static_cast<float>(e.x) / 16, static_cast<float>(e.y) / 16);
        }
    }

    void npcs(const Snapshot& s) {
        const World* world = game_.world();
        const auto& defs = game_.data().npcs();
        for (const SnapshotNpc& n : s.npcs) {
            if (n.npc >= defs.size()) continue;
            auto [it, inserted] = seen_.try_emplace(3000 + n.npc, n.actionSeq);
            if (inserted || it->second == n.actionSeq) continue;
            it->second = n.actionSeq;
            if (n.action != Action::Greet) continue;
            const NpcDef& def = defs[n.npc];
            const Point p = world->hubLocal(static_cast<int>(roundNum(def.position.x)), static_cast<int>(roundNum(def.position.y)));
            at(static_cast<float>(p.x), static_cast<float>(p.y), {def.id + ".Greet", "Npc.Greet"});
        }
    }

    /// Loot falling, bolts landing, the boss's charge lane.
    void things(const Snapshot& s) {
        std::unordered_set<uint16_t> now;
        for (const SnapshotGroundItem& g : s.groundItems) {
            now.insert(g.id);
            if (items_.count(g.id) != 0 || !primed_) continue;
            std::string kind;
            switch (g.item.kind) {
            case ItemKind::Gold: kind = "Item.Drop.Gold"; break;
            case ItemKind::Potion: kind = "Item.Drop.Potion"; break;
            default: kind = std::string("Item.Drop.") + toString(g.item.rarity); break;
            }
            at(static_cast<float>(g.x), static_cast<float>(g.y), {kind, "Item.Drop"});
        }
        items_ = std::move(now);
        std::unordered_set<uint16_t> effects;
        for (const SnapshotEffect& e : s.effects) {
            effects.insert(e.id);
            if (effects_seen_.count(e.id) != 0 || !primed_) continue;
            if (e.kind == EffectKind::Impact) at(static_cast<float>(e.x) / 16, static_cast<float>(e.y) / 16, {"Projectile.Impact"});
            else if (e.kind == EffectKind::Telegraph) at(static_cast<float>(e.x) / 16, static_cast<float>(e.y) / 16, {"Boss.ChargeWarning"});
        }
        effects_seen_ = std::move(effects);
    }

    /// Footsteps every StepDistance walked (the hero and Humbaba).
    void steps(const Snapshot& s, int me) {
        const auto& chars = game_.data().characters();
        auto walk = [&](int key, const CharacterStats& c, float x, float y, bool dead) {
            const float stride = static_cast<float>(c.stepDistance.num) / static_cast<float>(c.stepDistance.den);
            if (stride <= 0) return;
            Stride& st = strides_[key];
            if (st.known && !dead) {
                const float moved = std::hypot(x - st.x, y - st.y);
                if (moved < 400) st.travelled += moved; // a jump is travel, not walking
                if (st.travelled >= stride) {
                    st.travelled = std::fmod(st.travelled, stride);
                    at(x, y, {c.id + ".Step"});
                }
            }
            st = {x, y, st.travelled, true};
        };
        const CharacterStats& heroStats = game_.data().character("Hero");
        for (int id = 0; id < Config::MaxPlayers; id++) {
            const SnapshotHero& h = s.heroes[static_cast<size_t>(id)];
            if (!h.connected || h.region != region_) continue;
            if (id == me) walk(1000 + id, heroStats, listenerX_, listenerY_, h.dead);
            else walk(1000 + id, heroStats, static_cast<float>(h.x) / 16, static_cast<float>(h.y) / 16, h.dead);
        }
        for (const SnapshotEnemy& e : s.enemies)
            walk(e.id, chars[std::min<size_t>(e.character, chars.size() - 1)], static_cast<float>(e.x) / 16, static_cast<float>(e.y) / 16, e.dead);
    }

    void feedback() {
        for (const auto& f : game_.feedback()) {
            if (f.seq <= heardSeq_) continue;
            heardSeq_ = f.seq;
            switch (f.what) {
            case Feedback::PickedUp: play2d("Item.PickUp"); break;
            case Feedback::PickedUpGold: play2d("Item.PickUp.Gold"); break;
            case Feedback::PickedUpPotion: play2d("Item.PickUp.Potion"); break;
            case Feedback::Bought: play2d("Shop.Buy"); break;
            case Feedback::Sold: play2d("Shop.Sell"); break;
            case Feedback::NoGold: play2d("Shop.NoGold"); break;
            case Feedback::BagFull: play2d("UI.Full"); break;
            case Feedback::LevelUp: play2d("UI.LevelUp"); break;
            default: break;
            }
        }
    }

    /// Music and ambience by where the hero is (and whether a boss is fighting), cross-faded.
    void updateMusic(const Region* where, const Snapshot* s) {
        std::vector<std::string> music, ambience;
        if (where == nullptr) {
            music = {"Music.Menu", "Music"};
        } else {
            const Region& r = *where;
            const auto& levels = game_.data().levels();
            if (s != nullptr) {
                const auto& chars = game_.data().characters();
                for (const SnapshotEnemy& e : s->enemies) {
                    if (!e.boss || e.dead) continue;
                    const float dx = static_cast<float>(e.x) / 16 - listenerX_, dy = static_cast<float>(e.y) / 16 - listenerY_;
                    if (dx * dx + dy * dy > 2500.0f * 2500.0f) continue;
                    music.push_back("Music.Boss." + chars[std::min<size_t>(e.character, chars.size() - 1)].id);
                    music.push_back("Music.Boss");
                    break;
                }
            }
            if (r.kind == RegionKind::Hub || r.levelIndex < 0 || r.levelIndex >= static_cast<int>(levels.size())) {
                music.push_back("Music.Hub");
                ambience = {"Ambience.Hub"};
            } else {
                const std::string& level = levels[static_cast<size_t>(r.levelIndex)].id;
                if (r.dungeonIndex >= 0) {
                    music.push_back("Music." + level + ".Dungeon");
                    ambience = {"Ambience." + level + ".Dungeon", "Ambience.Dungeon"};
                }
                music.push_back("Music." + level);
                if (r.dungeonIndex < 0) ambience = {"Ambience." + level, "Ambience.Outdoor"};
            }
            music.push_back("Music");
        }
        bank_.setLoop(SoundBank::MusicLoop, music, music_);
        bank_.setLoop(SoundBank::AmbienceLoop, ambience, effects_);
    }
    struct Stride {
        float x = 0, y = 0, travelled = 0;
        bool known = false;
    };

    SoundBank& bank_;
    const ClientGame<S>& game_;
    float effects_ = 1.0f, music_ = 0.8f;
    float listenerX_ = 0, listenerY_ = 0;
    int region_ = -1;
    bool primed_ = false;
    const Snapshot* lastSnapshot_ = nullptr;
    std::unordered_map<int, uint8_t> seen_;
    std::unordered_set<uint16_t> items_, effects_seen_;
    std::unordered_map<int, Stride> strides_;
    uint32_t travelAt_ = 0, bossSlainAt_ = 0, portalAt_ = 0;
    uint32_t heardSeq_ = 0;
};

} // namespace andesite
