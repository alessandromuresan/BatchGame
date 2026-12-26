// Andesite Sun on the PlayStation 1. The real simulation, called directly, with one region in
// memory; low-poly characters and scenery.
//
//   d-pad                          walk
//   Cross                          primary attack on the nearest enemy, walking up to it
//   Square, Circle, Triangle       skills
//   L1 and one of the four         drink from the belt
//   R1                             pick up, talk, walking there
//   Select                         the map
//   Start                          items, character, saving and leaving
//
// For testing:
//   L2                             timings and memory, on and off
//   L2 held, Select                travel to the next region
#include <psxapi.h>
#include <psxgpu.h>
#include <stdio.h>

#include <memory>
#include <string>
#include <vector>

#include "automap.hpp"
#include "camera.hpp"
#include "card.hpp"
#include "characters.hpp"
#include "controls.hpp"
#include "director.hpp"
#include "directions.hpp"
#include "effects.hpp"
#include "game.hpp"
#include "hud.hpp"
#include "menus.hpp"
#include "pad.hpp"
#include "report.hpp"
#include "runtime.hpp"
#include "scenery.hpp"
#include "screen.hpp"
#include "sounds.hpp"
#include "style.hpp"
#include "title.hpp"

#define TUNING(name) extern "C" const char name##_begin[], name##_end[];
TUNING(data_characters)
TUNING(data_abilities)
TUNING(data_levels)
TUNING(data_items)
TUNING(data_progression)
TUNING(data_npcs)
TUNING(data_demo)
TUNING(data_sounds)
TUNING(data_models)
TUNING(data_scenery)
TUNING(data_textures)
TUNING(data_font)
#undef TUNING

namespace {

using namespace andesite;
using S = psx::Scalar;
using O = bg::ScalarOps<S>;
using psx::Hero;
using psx::Pad;
using psx::Simulation;
using psx::BeltButton;
using psx::Direction;
using psx::directions;
using psx::FaceButtons;
using psx::Rgb;
using psx::Tour;
using psx::Usable;
using psx::UseButton;

constexpr uint32_t TourSeed = 1337;

/// Draws a region around the hero. Everything is relative to the hero: the GTE's coordinates are 16-bit.
class View {
public:
    void load(const GameData& data, const psx::ItemLook& look) {
        look_ = &look;
        characters_.load(data_models_begin, data);
        scenery_.load(data_scenery_begin);
        // Worked out once: it takes square roots.
        for (const AbilityStats& a : data.abilities()) abilityColors_.push_back(psx::toRgb(a.projectileColor));
        for (const CharacterStats& c : data.characters()) {
            characterColors_.push_back(psx::toRgb(c.projectileColor));
            const int strength = static_cast<int>(roundNum(c.glowIntensity));
            glows_.push_back({psx::toRgb(c.glowColor), std::min(5000, strength * 250), strength > 0 ? static_cast<int>(roundNum(c.glowRadius)) : 0});
        }
    }

    /// `ticks`: how many the simulation ran since the last frame.
    void draw(psx::Screen& screen, const Simulation& sim, int ticks) {
        time_ += static_cast<uint32_t>(ticks);
        const HeroState<S>& hero = sim.heroes()[Hero];
        const Region& region = sim.world().region(hero.motion.region);
        center_ = Motion<S>::toPoint(hero.motion.position);
        labelCount_ = 0;

        scenery_.begin(region, center_, time_);
        for (const Portal& p : sim.world().portals())
            if (p.region == region.index) scenery_.addPortal(p.position, p.sealed ? Color{} : p.color, p.sealed);
        for (const TownPortal& p : sim.townPortals())
            if (p.region == region.index) scenery_.addPortal(p.position, {{10, 100}, {40, 100}, {120, 100}, {1, 1}}, false);
        for (const Effect& e : sim.effects())
            if (e.region == region.index && e.kind == EffectKind::Burst)
                scenery_.addLight({e.x / 16, e.y / 16}, abilityColor(e.ability), 5000 * (e.life - e.age) / std::max(1, e.life), e.radius * 2);
        // Then what else shines, as far as there are lamps left.
        const auto& stats = sim.data().characters();
        for (const Enemy<S>& e : sim.enemies()) {
            const Glow& glow = glows_[static_cast<size_t>(e.character)];
            if (e.region != region.index || e.dead || glow.radius == 0) continue;
            const Point at = Motion<S>::toPoint(e.position);
            const Direction dir = directions.of(e.facing);
            const int ahead = stats[static_cast<size_t>(e.character)].radius() * 8 / 5;
            scenery_.addLight({at.x + (ahead * dir.x >> 12), at.y + (ahead * dir.y >> 12)}, glow.color, glow.strength, glow.radius);
        }
        int flying = 0;
        for (const Projectile<S>& p : sim.projectiles())
            if (p.region == region.index && flying < 5 && visible(Motion<S>::toPoint(p.position))) {
                scenery_.addLight(Motion<S>::toPoint(p.position), projectileColor(p), 2600, 450);
                flying++;
            }
        if (region.kind == RegionKind::Hub)
            for (const Npc& n : sim.npcs()) {
                const NpcDef& def = sim.data().npcs()[static_cast<size_t>(n.def)];
                scenery_.addLight({n.position.x + static_cast<int>(roundNum(def.emberX)), n.position.y + static_cast<int>(roundNum(def.emberY))}, psx::toRgb(def.emberColor), 3000, 800);
            }
        scenery_.draw(screen);

        psx::setWorldCamera();
        for (const GroundItem& g : sim.groundItems())
            if (g.region == region.index) groundItem(screen, g);
        if (region.kind == RegionKind::Hub)
            for (const Npc& n : sim.npcs()) {
                npcs_.push_back(&n);
                const NpcDef& def = sim.data().npcs()[static_cast<size_t>(n.def)];
                if (def.showName && visible(n.position)) label(n.position, 230, def.displayName.c_str(), {240, 200, 120}, n.def, true);
            }

        for (const Effect& e : sim.effects())
            if (e.region == region.index) effect(screen, e);
        for (const Projectile<S>& p : sim.projectiles()) {
            const Point at = Motion<S>::toPoint(p.position);
            if (p.region != region.index || !visible(at)) continue;
            const Rgb color = projectileColor(p);
            psx::effects::bolt(screen, at.x - center_.x, at.y - center_.y, O::floorToInt(O::mulInt(p.velocity.x, 6)), O::floorToInt(O::mulInt(p.velocity.y, 6)), color, time_ + p.id);
        }

        // How the wounded are doing. The boss has a bar of his own.
        for (const Enemy<S>& e : sim.enemies()) {
            if (e.region != region.index || e.dead || e.boss || !(e.attr.health < e.attr.maxHealth)) continue;
            const Point at = Motion<S>::toPoint(e.position);
            if (!visible(at)) continue;
            const int up = sim.data().characters()[static_cast<size_t>(e.character)].halfHeight() * 2 + 45;
            psx::gte::ScreenPoint head;
            psx::gte::project({static_cast<int16_t>(at.x - center_.x), static_cast<int16_t>(at.y - center_.y), static_cast<int16_t>(up), 0}, &head);
            psx::Hud::overhead(screen, head, O::floorToInt(O::mulInt(e.attr.health, 16)), O::floorToInt(O::mulInt(e.attr.maxHealth, 16)));
        }

        for (const Npc* n : npcs_) shadow(screen, n->position, 45);
        for (const Enemy<S>& e : sim.enemies())
            if (e.region == region.index && !e.dead) shadow(screen, Motion<S>::toPoint(e.position), stats[static_cast<size_t>(e.character)].radius() * 4 / 3);
        shadow(screen, center_, 50);

        // Characters last: drawing them takes the camera over.
        characters_.beginFrame(ticks);
        for (const Npc* n : npcs_) {
            const NpcDef& def = sim.data().npcs()[static_cast<size_t>(n->def)];
            const auto angle = static_cast<Angle16>(def.yaw.num * 65536 / (360 * def.yaw.den));
            character(screen, {2000 + n->def, sim.data().characterIndex(def.character)}, n->position, angle, false, n->action, n->actionSeq);
        }
        npcs_.clear();
        for (const Enemy<S>& e : sim.enemies()) {
            if (e.region != region.index) continue;
            character(screen, {e.id, e.character}, Motion<S>::toPoint(e.position), e.facing, e.dead, e.action, e.actionSeq);
        }
        character(screen, {-2, heroCharacter(stats)}, center_, hero.motion.facing, !hero.alive(), hero.action, hero.actionSeq);
    }

    /// The names of people and of what lies on the ground, those at the bottom first; others move up.
    void drawLabels(psx::Screen& screen, Usable reach) {
        std::sort(labels_, labels_ + labelCount_, [](const Label& a, const Label& b) { return a.at.y > b.at.y; });
        for (int i = 0; i < labelCount_; i++) {
            Label& l = labels_[i];
            const bool chosen = l.person ? l.id == reach.npc : l.id == reach.item;
            const psx::Line text = psx::Line() << (chosen ? "R1  " : "") << l.text;
            l.width = screen.textWidth(text) + 6;
            for (int k = 0, tries = 0; k < i && tries < 24; k++) {
                const Label& o = labels_[k];
                if (std::abs(o.at.x - l.at.x) * 2 >= o.width + l.width || std::abs(o.at.y - l.at.y) >= Label::Height + 2) continue;
                l.at.y = static_cast<int16_t>(o.at.y - Label::Height - 2);
                k = -1; // it may lie on another one now
                tries++;
            }
            if (l.at.y < 36) continue; // the enemy's life is there
            const int x = l.at.x - l.width / 2;
            screen.text(l.at.x, l.at.y + 2, text, l.color, psx::Screen::Align::Center);
            if (l.person) continue;
            screen.bar(x, l.at.y, l.width, Label::Height, psx::style::Back);
            if (chosen) screen.bar(x - 1, l.at.y - 1, l.width + 2, Label::Height + 2, psx::style::Rim);
        }
    }

private:
    struct Label {
        static constexpr int Height = 12;
        psx::gte::ScreenPoint at;
        const char* text;
        Rgb color;
        int id, width;
        bool person;
    };
    void label(Point p, int up, const char* text, Rgb color, int id, bool person) {
        if (labelCount_ == static_cast<int>(sizeof labels_ / sizeof labels_[0])) return;
        Label& l = labels_[labelCount_++];
        l = {{}, text, color, id, 0, person};
        psx::gte::project({static_cast<int16_t>(p.x - center_.x), static_cast<int16_t>(p.y - center_.y), static_cast<int16_t>(up), 0}, &l.at);
        l.at.y = static_cast<int16_t>(std::min(l.at.y - Label::Height - 3, 164)); // not over the display
    }
    bool visible(Point p) const { return psx::Scenery::visible(p.x - center_.x, p.y - center_.y, 100); }
    Rgb abilityColor(int ability) const {
        return ability >= 0 && ability < static_cast<int>(abilityColors_.size()) ? abilityColors_[static_cast<size_t>(ability)] : Rgb{255, 160, 80};
    }
    void effect(psx::Screen& screen, const Effect& e) const {
        const int x = e.x / 16 - center_.x, y = e.y / 16 - center_.y, age = std::min(4096, e.age * 4096 / std::max(1, e.life));
        if (e.kind == EffectKind::Telegraph) { // may start off the screen
            psx::effects::lane(screen, x, y, e.dirX * 4, e.dirY * 4, e.length, e.radius, age);
            return;
        }
        if (!psx::Scenery::visible(x, y, e.radius + 100)) return;
        if (e.kind == EffectKind::Burst) psx::effects::burst(screen, x, y, e.radius, age, abilityColor(e.ability));
        else psx::effects::impact(screen, x, y, e.radius, age, abilityColor(e.ability), e.id);
    }
    /// The caster's own colour wins, as on the PC.
    Rgb projectileColor(const Projectile<S>& p) const {
        const Rgb own = p.character >= 0 ? characterColors_[static_cast<size_t>(p.character)] : Rgb{};
        return own.r == 0 && own.g == 0 && own.b == 0 ? abilityColor(p.ability) : own;
    }
    struct Glow {
        Rgb color;
        int strength, radius;
    };
    struct Who {
        int key, character;
    };
    void shadow(psx::Screen& screen, Point p, int radius) const {
        if (visible(p)) psx::effects::shadow(screen, p.x - center_.x, p.y - center_.y, radius, 60);
    }
    void character(psx::Screen& screen, Who who, Point p, Angle16 facing, bool dead, Action action, uint8_t actionSeq) {
        if (!visible(p)) return;
        const Direction dir = directions.of(facing);
        const auto shine = scenery_.shineAt(p.x - center_.x, p.y - center_.y);
        characters_.draw(screen, {who.key, who.character, p.x, p.y, p.x - center_.x, p.y - center_.y, dir.x, dir.y, dead, action, actionSeq, {shine.r, shine.g, shine.b}});
    }
    static int heroCharacter(const std::vector<CharacterStats>& all) {
        for (size_t i = 0; i < all.size(); i++)
            if (all[i].id == "Hero") return static_cast<int>(i);
        return 0;
    }

    /// A flat block in the base's colour, as on the PC (a little larger: it is a few pixels here).
    void groundItem(psx::Screen& screen, const GroundItem& g) {
        if (!visible(g.position)) return;
        const Rgb color = look_->block(g.item);
        auto brighter = [](uint8_t v) { return static_cast<uint8_t>(std::min(255, v + 50)); };
        const Direction dir = directions.of(static_cast<Angle16>(g.id * 4096));
        screen.box(g.position.x - center_.x, g.position.y - center_.y, 0, 22, 14, 12, {brighter(color.r), brighter(color.g), brighter(color.b)}, dir.x, dir.y);
        label(g.position, 0, g.item.name.c_str(), look_->text(g.item), g.id, false);
    }

    Point center_;
    uint32_t time_ = 0;
    psx::Scenery scenery_;
    psx::Characters characters_;
    std::vector<const Npc*> npcs_;
    const psx::ItemLook* look_ = nullptr;
    Label labels_[16];
    int labelCount_ = 0;
    std::vector<Rgb> abilityColors_, characterColors_;
    std::vector<Glow> glows_; // by character; radius 0 = none
};

/// Collects what the display shows.
class HudState {
public:
    HudState(const Simulation& sim, const psx::ItemLook& look) : sim_(sim), look_(look) {
        static constexpr char Buttons[] = {psx::font::Cross, psx::font::Square, psx::font::Circle, psx::font::Triangle};
        static_assert(MaxHeroSlots == psx::Hud::Slots);
        for (int i = 0; i < MaxHeroSlots; i++) {
            state_.slots[i].button = Buttons[i];
            const int ability = sim.slotAbility(i);
            if (ability < 0) continue;
            const AbilityStats& a = sim.data().abilities()[static_cast<size_t>(ability)];
            state_.slots[i].name = a.shortName.c_str();
            state_.slots[i].color = psx::toRgb(a.iconColor);
            cost_[i] = static_cast<int>((a.manaCost.num + a.manaCost.den - 1) / a.manaCost.den);
        }
        state_.home = sim.data().hub().displayName.c_str();
    }

    const psx::Hud::State& collect(uint16_t target, int tick, bool beltHeld) {
        const HeroState<S>& hero = sim_.heroes()[Hero];
        psx::Hud::State& s = state_;
        s.life = O::floorToInt(hero.attr.health);
        s.maxLife = O::floorToInt(hero.attr.maxHealth);
        s.mana = O::floorToInt(hero.attr.mana);
        s.maxMana = O::floorToInt(hero.attr.maxMana);
        s.level = hero.prog.level;
        if (hero.prog.xp != xp_) { // 64-bit divisions
            xp_ = hero.prog.xp;
            const ProgressionDef& p = sim_.data().progression();
            const int64_t from = p.xpToReach(s.level), to = p.xpToReach(s.level + 1);
            s.experience = s.level >= p.maxLevel || to <= from ? 4096 : static_cast<int>(std::clamp<int64_t>((xp_ - from) * 4096 / (to - from), 0, 4096));
        }
        for (int i = 0; i < MaxHeroSlots; i++) {
            const auto n = static_cast<size_t>(i);
            s.slots[i].learned = i == 0 || hero.ranks[n - 1] > 0;
            s.slots[i].affordable = cost_[i] <= s.mana;
            s.slots[i].left = hero.cooldowns[n];
            s.slots[i].full = hero.cooldownTotal[n];
        }
        s.beltHeld = beltHeld;
        for (size_t i = 0; i < static_cast<size_t>(psx::Hud::Slots) && i < hero.inv.belt.size(); i++) {
            const BeltSlot& b = hero.inv.belt[i];
            s.belt[i] = b.empty() ? psx::Hud::Potion{} : psx::Hud::Potion{look_.potion(b.potion), b.count};
        }
        const Region& region = sim_.world().region(hero.motion.region);
        if (region.index != region_) {
            region_ = region.index;
            arrived_ = tick;
            s.place = region.displayName.c_str();
        }
        s.ticksHere = tick - arrived_;
        s.dead = !hero.alive();
        s.respawnSeconds = (hero.respawnTicks + Config::TicksPerSecond - 1) / Config::TicksPerSecond;

        // The boss whenever he is around, or the enemy an attack would go to.
        const Enemy<S>* shown = nullptr;
        for (const Enemy<S>& e : sim_.enemies()) {
            if (e.dead || e.region != region.index) continue;
            if (e.boss || (shown == nullptr && e.id + 1 == target)) shown = &e;
            if (e.boss) break;
        }
        s.target = nullptr;
        if (shown != nullptr && !s.dead) {
            s.target = sim_.data().characters()[static_cast<size_t>(shown->character)].displayName.c_str();
            s.boss = shown->boss;
            s.targetLife = std::max(1, O::floorToInt(shown->attr.health));
            s.targetMaxLife = O::floorToInt(shown->attr.maxHealth);
        }
        return s;
    }

private:
    const Simulation& sim_;
    const psx::ItemLook& look_;
    psx::Hud::State state_;
    int cost_[MaxHeroSlots] = {};
    int64_t xp_ = -1;
    int region_ = -1, arrived_ = 0;
};

uint32_t clock() { return static_cast<uint32_t>(VSync(-1)); }

/// What the simulation tells the player.
class Messages final : public bg::IMessageSender {
public:
    Messages(psx::Hud& hud, psx::Director& director) : hud_(hud), director_(director) {}
    void sendMessage(int, std::span<const uint8_t> message) override {
        if (message.size() < 3 || static_cast<ServerMessage>(message[0]) != ServerMessage::Feedback) return;
        director_.feedback(static_cast<Feedback>(message[1]));
        switch (static_cast<Feedback>(message[1])) {
        case Feedback::BagFull: return hud_.say("No room for that", psx::style::Bad, clock());
        case Feedback::NoGold: return hud_.say("Not enough gold", psx::style::Bad, clock());
        case Feedback::LevelUp: return hud_.levelUp(message[2], clock());
        default: break;
        }
    }

private:
    psx::Hud& hud_;
    psx::Director& director_;
};

/// Average and worst over the last second.
class Meter {
public:
    void add(uint32_t units) {
        sum_ += units;
        worst_ = std::max(worst_, units);
        count_++;
    }
    void close() {
        shownAverage_ = count_ == 0 ? 0 : psx::Stopwatch::toMicroseconds(sum_ / count_);
        shownWorst_ = psx::Stopwatch::toMicroseconds(worst_);
        shownCount_ = count_;
        sum_ = worst_ = count_ = 0;
    }
    unsigned average() const { return shownAverage_; }
    unsigned worst() const { return shownWorst_; }
    unsigned count() const { return shownCount_; }

private:
    uint32_t sum_ = 0, worst_ = 0, count_ = 0;
    uint32_t shownAverage_ = 0, shownWorst_ = 0, shownCount_ = 0;
};

psx::Screen screen;
Pad pad;

void loading(const char* what) {
    psx::report::alive();
    psx::report::note("%s", what);
    for (int i = 0; i < 2; i++) {
        screen.beginFrame();
        screen.text(psx::Screen::Width / 2, 112, what, {240, 210, 150}, psx::Screen::Align::Center);
        screen.endFrame();
    }
}

/// Writes the character to the memory card when there is something new.
class Keeper {
public:
    Keeper(const Simulation& sim, int slot) : sim_(sim), slot_(slot) {}

    /// Called where the game pauses anyway, as a card is slow. `asked`: say how it went.
    void save(psx::Hud& hud, bool asked) {
        const HeroState<S>& h = sim_.heroes()[Hero];
        const uint32_t version = versionNow();
        if (slot_ < 0) {
            if (asked) hud.say("Playing without saving", psx::style::Bad, clock());
            return;
        }
        if (!asked && version == saved_) return;
        const auto result = psx::card::save(slot_, encodeSave(makeSave(sim_.data(), h.prog, h.inv, h.ranks)), h.prog.level,
                                            {static_cast<uint8_t>(psx::sounds.effects()), static_cast<uint8_t>(psx::sounds.music())});
        psx::report::note("save: %s", result == psx::card::Status::Ok ? "ok" : psx::card::text(result));
        if (result == psx::card::Status::Ok) saved_ = version;
        if (result != psx::card::Status::Ok) hud.say(psx::card::text(result), psx::style::Bad, clock());
        else if (asked) hud.say("Saved", psx::style::Good, clock());
    }
    /// The character as it is now is on the card.
    void sameAsSaved() { saved_ = versionNow(); }

private:
    uint32_t versionNow() const {
        const HeroState<S>& h = sim_.heroes()[Hero];
        return (h.inv.version + h.prog.version) * 256 + static_cast<uint32_t>(psx::sounds.effects() * 16 + psx::sounds.music());
    }
    const Simulation& sim_;
    int slot_;
    uint32_t saved_ = 0;
};

/// One game, until the player leaves it.
void play(const GameData& data, const psx::ItemLook& look, const psx::Choice& choice) {
    psx::Stopwatch watch;
    const uint32_t seed = Tour ? TourSeed : clock() * 2654435761u; // when the button was pressed: as good as chance
    loading("Building the world...");
    int began = VSync(-1);
    const auto owner = std::make_unique<Simulation>(data, seed, RegionLoading::OnDemand);
    Simulation& sim = *owner;
    if (Tour) {
        int start = 0;
        for (const Region& r : sim.world().regions())
            if (r.kind == RegionKind::Dungeon) {
                start = r.index;
                break;
            }
        sim.setStartRegion(start);
        sim.setStartSpawns(std::vector<std::string>{"Husk", "Husk", "Caster", "Ghoul", "Slinger"});
    }
    sim.onPlayerJoined(Hero);
    if (Tour) sim.setGodMode(Hero, true); // nobody at the pad: do not die
    if (!choice.save.empty()) {
        std::vector<uint8_t> message{static_cast<uint8_t>(ClientMessage::Restore)};
        message.insert(message.end(), choice.save.begin(), choice.save.end());
        sim.onMessage(Hero, message);
    }
    psx::report::state.seed = seed;
    psx::report::note("seed %lx", static_cast<unsigned long>(seed));
    psx::report::note("world: %d ms, heap %u, peak %u", (VSync(-1) - began) * 1000 / 60, static_cast<unsigned>(psx::heapUsed()),
           static_cast<unsigned>(psx::heapPeak()));

    View view;
    view.load(data, look);
    psx::Controls controls;
    psx::Automap automap;
    psx::Hud hud;
    HudState hudState(sim, look);
    psx::Menus menus(sim, look);
    const auto directorOwner = std::make_unique<psx::Director>(sim);
    psx::Director& director = *directorOwner;
    Messages messages(hud, director);
    sim.bindMessages(messages);
    Keeper keeper(sim, choice.slot);
    if (!choice.save.empty()) keeper.sameAsSaved();
    uint32_t endingAt = 0;
    bool travelled = false;
    sim.onTickCompleted = [&](int, const GameEvents& events) {
        director.ticked(events);
        travelled = travelled || !events.traveled.all().empty();
        for (const BossCredited& e : events.bosses.all()) hud.victory(data.characters()[static_cast<size_t>(e.boss)].displayName.c_str(), clock());
        if (!events.bosses.all().empty()) psx::report::note("boss slain");
        for (const BossCredited& e : events.bosses.all())
            if (e.complete) endingAt = clock() + 7 * 60; // after the victory
    };
    bool timings = false;
    Meter ticks, draws, gpu;
    int tick = 0, frames = 0, framesPerSecond = 0, tourUntil = 180;
    uint32_t tickTime = 0, drawTime = 0;
    char lines[3][48] = {};
    int shownRegion = -1;
    int slowNoted = -1000, skippedNoted = -1000;
    bool wasAlive = true;
    int halfRate = 0, second = VSync(-1);
    while (true) {
        const int now = VSync(-1);
        // 60 frames a second with a tick each, or 30 with two when a tick and the drawing do not fit
        // in 1/60 s. Back to 60 only after half a second with time to spare: a steady 30 looks
        // better than a mixture. Slower still than that: the game slows down.
        const uint32_t busy = psx::Stopwatch::toMicroseconds(tickTime + drawTime);
        if (busy > 15000) halfRate = 30;
        else if (halfRate > 0 && busy < 14000) halfRate--;
        pad.poll();
        if (menus.isOpen()) {
            menus.update(pad);
            if (!menus.isOpen()) pad.ignoreHeld();
        } else if (pad.pressed(PAD_START)) {
            controls.stop();
            menus.open(psx::Menus::Page::Inventory);
        } else if (pad.pressed(UseButton)) {
            controls.goTo(Usable::nearest(sim));
        } else if (pad.pressed(PAD_SELECT) && !pad.held(PAD_L2)) {
            automap.toggle();
        } else if (pad.held(BeltButton)) {
            for (int i = 0; i < MaxHeroSlots; i++)
                if (pad.pressed(FaceButtons[i])) sim.request(Hero, {ClientMessage::UsePotion, static_cast<uint8_t>(i), 0});
        }
        if (!menus.isOpen()) {
            controls.read(pad, sim);
            const Usable there = controls.arrived(sim);
            if (there.npc >= 0) menus.openShop(there.npc);
            else if (there.item >= 0) sim.request(Hero, {ClientMessage::PickUp, 0, static_cast<uint32_t>(there.item)});
        }
        if (endingAt != 0 && clock() >= endingAt && !menus.isOpen()) {
            endingAt = 0;
            menus.open(psx::Menus::Page::Ending);
        }
        if (const psx::Menus::Wish wish = menus.takeWish(); wish == psx::Menus::Wish::Log) {
            psx::report::show();
            pad.poll();
            pad.ignoreHeld();
        } else if (wish != psx::Menus::Wish::None) {
            loading("Saving...");
            keeper.save(hud, wish == psx::Menus::Wish::Save);
            if (wish == psx::Menus::Wish::Leave) return;
        } else if (travelled) {
            travelled = false;
            keeper.save(hud, false);
        }
        const int due = menus.isOpen() ? 0 : halfRate > 0 ? 2 : 1; // the game waits while one reads
        if (pad.pressed(PAD_L2)) timings = !timings;
        if ((pad.pressed(PAD_SELECT) && pad.held(PAD_L2) && !menus.isOpen()) || (Tour && tick >= tourUntil)) {
            tourUntil = tick + 180;
            const int next = (sim.heroes()[Hero].motion.region + 1) % sim.world().regionCount();
            loading("Travelling...");
            sim.teleport(Hero, next, sim.world().region(next).arrival);
            travelled = false;
        }
        for (int i = 0; i < due; i++) {
            const bg::PlayerInput<HeroCommand> input[] = {{Hero, sim.sanitize(controls.build(sim))}};
            watch.start();
            sim.tick(++tick, input);
            tickTime = watch.elapsed();
            ticks.add(tickTime);
        }

        watch.start();
        if (due > 0) director.update();
        psx::sounds.update();
        screen.beginFrame();
        view.draw(screen, sim, due);
        const HeroState<S>& hero = sim.heroes()[Hero];
        const Region& region = sim.world().region(hero.motion.region);
        automap.reveal(region, Motion<S>::toPoint(hero.motion.position));
        int here = 0;
        for (const Enemy<S>& e : sim.enemies()) here += e.region == region.index && !e.dead ? 1 : 0;
        if (menus.isOpen()) {
            hud.drawMessage(screen, 190, clock());
            menus.draw(screen);
        } else {
            hud.draw(screen, hudState.collect(controls.target(), tick, pad.held(BeltButton)), clock());
            if (automap.isOpen()) automap.draw(screen, sim);
            else view.drawLabels(screen, Usable::nearest(sim));
        }
        if (timings)
            for (int i = 0; i < 3; i++) screen.text(16, 54 + 11 * i, lines[i]);
        drawTime = watch.elapsed();
        draws.add(drawTime);
        gpu.add(psx::Screen::gpuTime());
        const unsigned primitives = static_cast<unsigned>(screen.bytesUsed());
        screen.endFrame();
        if (halfRate > 0 && VSync(-1) - now < 2) VSync(0);

        frames++;
        psx::report::alive();
        psx::report::State& seen = psx::report::state;
        const Point at = Motion<S>::toPoint(hero.motion.position);
        if (seen.region != region.index) psx::report::note("region %d %.24s, %d enemies", region.index, region.displayName.c_str(), here);
        seen.region = region.index;
        seen.x = at.x;
        seen.y = at.y;
        seen.tick = tick;
        seen.enemies = here;
        if (hero.alive() != wasAlive) psx::report::note(hero.alive() ? "hero back" : "hero died");
        wasAlive = hero.alive();
        const unsigned tickUs = psx::Stopwatch::toMicroseconds(tickTime), drawUs = psx::Stopwatch::toMicroseconds(drawTime);
        if (tickUs + drawUs > 40000 && now - slowNoted > 300) {
            slowNoted = now;
            psx::report::note("slow: tick %u, draw %u us, %d enemies", tickUs, drawUs, here);
        }
        if (screen.skipped() > 0 && now - skippedNoted > 600) {
            skippedNoted = now;
            psx::report::note("%d primitives did not fit", screen.skipped());
        }
        if (now - second >= 60 || shownRegion != region.index) {
            if (now - second >= 60) {
                second = now;
                ticks.close();
                draws.close();
                gpu.close();
                framesPerSecond = frames;
                seen.framesPerSecond = frames;
                if (ticks.count() > 0) seen.worstTick = ticks.worst(); // else a menu is open
                seen.worstDraw = draws.worst();
                seen.worstGpu = gpu.worst();
                frames = 0;
            }
            // Formatting text is slow, so only when there is something new to say.
            shownRegion = region.index;
            snprintf(lines[0], sizeof lines[0], "Tick %u.%u ms, at most %u.%u", ticks.average() / 1000, ticks.average() / 100 % 10, ticks.worst() / 1000,
                     ticks.worst() / 100 % 10);
            snprintf(lines[1], sizeof lines[1], "Draw %u.%u ms, GPU %u.%u, %d fps, %u ticks", draws.average() / 1000, draws.average() / 100 % 10,
                     gpu.average() / 1000, gpu.average() / 100 % 10, framesPerSecond, ticks.count());
            snprintf(lines[2], sizeof lines[2], "Heap %u KB, %d enemies", static_cast<unsigned>(psx::heapUsed() / 1024), here);
            if (Tour) printf("[psx] region %d, %d enemies: tick %u us (max %u), draw %u us, gpu %u us (max %u), %d fps, %u ticks/s, heap %u, peak %u, primitives %u, skipped %d\n", region.index,
                   here, ticks.average(), ticks.worst(), draws.average(), gpu.average(), gpu.worst(), framesPerSecond, ticks.count(), static_cast<unsigned>(psx::heapUsed()),
                   static_cast<unsigned>(psx::heapPeak()), primitives, screen.skipped());
        }
    }
}

} // namespace

int main() {
    screen.open();
    screen.loadTextures(data_textures_begin);
    screen.loadFont(data_font_begin);
    psx::Stopwatch::setup();
    pad.open();
    psx::report::start(pad, data_font_begin);
    psx::card::start();
    directions.build();

    loading("Reading data...");
    auto text = [](const char* begin, const char* end) { return std::string_view(begin, static_cast<size_t>(end - begin)); };
    const GameData::Texts texts{{text(data_characters_begin, data_characters_end), text(data_abilities_begin, data_abilities_end),
                                 text(data_levels_begin, data_levels_end), text(data_items_begin, data_items_end),
                                 text(data_progression_begin, data_progression_end), text(data_npcs_begin, data_npcs_end),
                                 text(data_demo_begin, data_demo_end), text(data_sounds_begin, data_sounds_end)}};
    static GameData data;
    int began = VSync(-1);
    if (const bg::Error e = GameData::parse(texts, &data); e != bg::Error::None) psx::halt(bg::errorText(e));
    psx::report::note("data: %d ms, heap %u, peak %u", (VSync(-1) - began) * 1000 / 60, static_cast<unsigned>(psx::heapUsed()),
           static_cast<unsigned>(psx::heapPeak()));
    loading("Reading the sounds...");
    psx::sounds.load(data);
    psx::sounds.startMusic();
    psx::ItemLook look;
    look.load(data);
    while (true) {
        const std::string& hero = data.character("Hero").displayName;
        play(data, look, Tour ? psx::Choice{} : psx::chooseCharacter(screen, pad, hero.c_str()));
    }
}
