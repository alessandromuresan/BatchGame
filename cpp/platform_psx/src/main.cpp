// Andesite Sun on the PlayStation 1: the test disc. The real simulation, called directly, with
// one region in memory; low-poly characters and scenery. L2 shows how long a tick takes and how
// much memory is used.
//
//   d-pad                          walk
//   Cross                          primary attack (the nearest enemy)
//   Square, Circle, Triangle       skills
//   Select                         travel to the next region
//   L2                             timings and memory, on and off
#include <psxapi.h>
#include <psxgpu.h>
#include <psxpad.h>
#include <stdio.h>

#include <memory>
#include <string>
#include <vector>

#include "andesite/simulation.hpp"
#include "camera.hpp"
#include "characters.hpp"
#include "directions.hpp"
#include "effects.hpp"
#include "hud.hpp"
#include "runtime.hpp"
#include "scenery.hpp"
#include "screen.hpp"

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
using S = bg::Fixed12;
using O = bg::ScalarOps<S>;
using Simulation = GameSimulation<S>;
using psx::Direction;
using psx::directions;
using psx::Rgb;

#if defined(ANDESITE_TOUR)
constexpr bool Tour = true; // plays by itself, three seconds in every region, and logs the timings
#else
constexpr bool Tour = false;
#endif
constexpr uint32_t WorldSeed = 1337;
constexpr int Hero = 0;

class Pad {
public:
    void open() {
        InitPAD(raw_[0], sizeof raw_[0], raw_[1], sizeof raw_[1]);
        StartPAD();
        ChangeClearPAD(0);
    }
    void poll() {
        const auto* pad = reinterpret_cast<const PADTYPE*>(raw_[0]);
        const bool usable = pad->stat == 0 && (pad->type == PAD_ID_DIGITAL || pad->type == PAD_ID_ANALOG || pad->type == PAD_ID_ANALOG_STICK);
        before_ = now_;
        now_ = usable ? static_cast<uint16_t>(~pad->btn) : uint16_t{0};
        used_ = used_ || now_ != 0;
    }
    bool held(int button) const { return (now_ & button) != 0; }
    bool pressed(int button) const { return held(button) && (before_ & button) == 0; }
    bool everUsed() const { return used_; }

private:
    alignas(4) uint8_t raw_[2][34] = {};
    uint16_t now_ = 0, before_ = 0;
    bool used_ = false;
};

/// The pad as a hero command. The camera looks along (1, 1), so "up" walks that way.
class Controls {
public:
    HeroCommand build(const Pad& pad, const Simulation& sim) {
        const HeroState<S>& hero = sim.heroes()[Hero];
        const int up = pad.held(PAD_UP) - pad.held(PAD_DOWN), right = pad.held(PAD_RIGHT) - pad.held(PAD_LEFT);
        HeroCommand c;
        c.moveX = static_cast<int16_t>((up - right) * 512);
        c.moveY = static_cast<int16_t>((up + right) * 512);
        c.travelSeq = hero.motion.travelSeq;

        static constexpr int buttons[] = {PAD_CROSS, PAD_SQUARE, PAD_CIRCLE, PAD_TRIANGLE};
        for (int slot = 0; slot < MaxHeroSlots; slot++) {
            if (!(pad.held(buttons[slot]) || Tour) || hero.cooldowns[static_cast<size_t>(slot)] > 0) continue;
            seq_++;
            slot_ = static_cast<uint8_t>(slot);
            break;
        }
        c.abilitySeq = seq_;
        c.ability = slot_;
        aim(sim, hero, &c, Tour ? 30000 : 1100);
        target_ = c.targetEntity;
        if (Tour) {
            const Point at = Motion<S>::toPoint(hero.motion.position);
            c.moveX = static_cast<int16_t>(std::clamp(c.targetX - at.x, -1024, 1024));
            c.moveY = static_cast<int16_t>(std::clamp(c.targetY - at.y, -1024, 1024));
        }
        return c;
    }
    /// The enemy an attack would go to: its id + 1, or 0.
    uint16_t target() const { return target_; }

private:
    /// At the nearest living enemy within `reach` (what the screen shows), or straight ahead.
    static void aim(const Simulation& sim, const HeroState<S>& hero, HeroCommand* c, int reach) {
        const Point at = Motion<S>::toPoint(hero.motion.position);
        const Enemy<S>* best = nullptr;
        int bestDistance = reach * reach;
        for (const Enemy<S>& e : sim.enemies()) {
            if (e.dead || e.region != hero.motion.region) continue;
            const Point p = Motion<S>::toPoint(e.position);
            const int dx = p.x - at.x, dy = p.y - at.y;
            if (std::abs(dx) > reach || std::abs(dy) > reach) continue;
            const int distance = dx * dx + dy * dy;
            if (distance >= bestDistance) continue;
            best = &e;
            bestDistance = distance;
        }
        Point target;
        if (best != nullptr) {
            target = Motion<S>::toPoint(best->position);
            c->targetEntity = static_cast<uint16_t>(best->id + 1);
        } else {
            const Direction dir = directions.of(hero.motion.facing);
            target = {at.x + (dir.x * 500 >> 12), at.y + (dir.y * 500 >> 12)};
        }
        c->targetX = static_cast<int16_t>(std::clamp(target.x, 0, Config::MaxRegionSize));
        c->targetY = static_cast<int16_t>(std::clamp(target.y, 0, Config::MaxRegionSize));
    }

    uint8_t seq_ = 0, slot_ = 0;
    uint16_t target_ = 0;
};

/// Draws a region around the hero. Everything is relative to the hero: the GTE's coordinates are 16-bit.
class View {
public:
    void load(const GameData& data) {
        characters_.load(data_models_begin, data);
        scenery_.load(data_scenery_begin);
        // Worked out once: it takes square roots.
        for (const AbilityStats& a : data.abilities()) abilityColors_.push_back(psx::toRgb(a.projectileColor));
        for (const CharacterStats& c : data.characters()) characterColors_.push_back(psx::toRgb(c.projectileColor));
    }

    /// `ticks`: how many the simulation ran since the last frame.
    void draw(psx::Screen& screen, const Simulation& sim, int ticks) {
        time_ += static_cast<uint32_t>(ticks);
        const HeroState<S>& hero = sim.heroes()[Hero];
        const Region& region = sim.world().region(hero.motion.region);
        center_ = Motion<S>::toPoint(hero.motion.position);

        scenery_.begin(region, center_, time_);
        for (const Portal& p : sim.world().portals())
            if (p.region == region.index) scenery_.addPortal(p.position, p.sealed ? Color{} : p.color, p.sealed);
        for (const TownPortal& p : sim.townPortals())
            if (p.region == region.index) scenery_.addPortal(p.position, {{10, 100}, {40, 100}, {120, 100}, {1, 1}}, false);
        for (const Effect& e : sim.effects())
            if (e.region == region.index && e.kind == EffectKind::Burst)
                scenery_.addLight({e.x / 16, e.y / 16}, abilityColor(e.ability), 5000 * (e.life - e.age) / std::max(1, e.life), e.radius * 2);
        scenery_.draw(screen);

        psx::setWorldCamera();
        for (const GroundItem& g : sim.groundItems())
            if (g.region == region.index) groundItem(screen, g, sim.data().items());
        if (region.kind == RegionKind::Hub)
            for (const Npc& n : sim.npcs()) npcs_.push_back(&n);

        for (const Effect& e : sim.effects())
            if (e.region == region.index) effect(screen, e);
        for (const Projectile<S>& p : sim.projectiles()) {
            const Point at = Motion<S>::toPoint(p.position);
            if (p.region != region.index || !visible(at)) continue;
            // The caster's own colour wins, as on the PC.
            Rgb color = p.character >= 0 ? characterColors_[static_cast<size_t>(p.character)] : Rgb{};
            if (color.r == 0 && color.g == 0 && color.b == 0) color = abilityColor(p.ability);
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

        // Characters last: drawing them takes the camera over.
        characters_.beginFrame(ticks);
        const auto& stats = sim.data().characters();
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

private:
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
    struct Who {
        int key, character;
    };
    void character(psx::Screen& screen, Who who, Point p, Angle16 facing, bool dead, Action action, uint8_t actionSeq) {
        if (!visible(p)) return;
        const Direction dir = directions.of(facing);
        characters_.draw(screen, {who.key, who.character, p.x, p.y, p.x - center_.x, p.y - center_.y, dir.x, dir.y, dead, action, actionSeq});
    }
    static int heroCharacter(const std::vector<CharacterStats>& all) {
        for (size_t i = 0; i < all.size(); i++)
            if (all[i].id == "Hero") return static_cast<int>(i);
        return 0;
    }

    /// A flat block in the base's colour, as on the PC (a little larger: it is a few pixels here).
    void groundItem(psx::Screen& screen, const GroundItem& g, const ItemsDef& d) const {
        if (!visible(g.position)) return;
        Rgb color{150, 150, 150};
        if (g.item.kind == ItemKind::Gold) color = {230, 185, 60};
        else if (g.item.kind == ItemKind::Potion && g.item.base >= 0) color = psx::toRgb(d.potions[static_cast<size_t>(g.item.base)].color);
        else if (g.item.base >= 0) color = psx::toRgb(d.bases[static_cast<size_t>(g.item.base)].color);
        auto brighter = [](uint8_t v) { return static_cast<uint8_t>(std::min(255, v + 50)); };
        const Direction dir = directions.of(static_cast<Angle16>(g.id * 4096));
        screen.box(g.position.x - center_.x, g.position.y - center_.y, 0, 22, 14, 12, {brighter(color.r), brighter(color.g), brighter(color.b)}, dir.x, dir.y);
    }

    Point center_;
    uint32_t time_ = 0;
    psx::Scenery scenery_;
    psx::Characters characters_;
    std::vector<const Npc*> npcs_;
    std::vector<Rgb> abilityColors_, characterColors_;
};

/// Collects what the display shows.
class HudState {
public:
    HudState(const Simulation& sim) : sim_(sim) {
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

    const psx::Hud::State& collect(uint16_t target, int tick) {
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
    psx::Hud::State state_;
    int cost_[MaxHeroSlots] = {};
    int64_t xp_ = -1;
    int region_ = -1, arrived_ = 0;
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
    printf("[psx] %s\n", what);
    for (int i = 0; i < 2; i++) {
        screen.beginFrame();
        screen.text(psx::Screen::Width / 2, 112, what, {240, 210, 150}, psx::Screen::Align::Center);
        screen.endFrame();
    }
}

} // namespace

int main() {
    screen.open();
    screen.loadTextures(data_textures_begin);
    screen.loadFont(data_font_begin);
    psx::Stopwatch::setup();
    pad.open();
    directions.build();

    loading("Reading data...");
    psx::Stopwatch watch;
    auto text = [](const char* begin, const char* end) { return std::string_view(begin, static_cast<size_t>(end - begin)); };
    const GameData::Texts texts{{text(data_characters_begin, data_characters_end), text(data_abilities_begin, data_abilities_end),
                                 text(data_levels_begin, data_levels_end), text(data_items_begin, data_items_end),
                                 text(data_progression_begin, data_progression_end), text(data_npcs_begin, data_npcs_end),
                                 text(data_demo_begin, data_demo_end), text(data_sounds_begin, data_sounds_end)}};
    static GameData data;
    int began = VSync(-1);
    if (const bg::Error e = GameData::parse(texts, &data); e != bg::Error::None) psx::halt(bg::errorText(e));
    printf("[psx] data: %d ms, heap %u bytes, peak %u\n", (VSync(-1) - began) * 1000 / 60, static_cast<unsigned>(psx::heapUsed()),
           static_cast<unsigned>(psx::heapPeak()));

    loading("Building the world...");
    began = VSync(-1);
    Simulation& sim = *new Simulation(data, WorldSeed, RegionLoading::OnDemand);
    int start = 0;
    for (const Region& r : sim.world().regions())
        if (r.kind == RegionKind::Dungeon) {
            start = r.index;
            break;
        }
    sim.setStartRegion(start);
    sim.setStartSpawns(std::vector<std::string>{"Husk", "Husk", "Caster", "Ghoul", "Slinger"});
    sim.onPlayerJoined(Hero);
    // Nobody at the pad (a demonstration, a measurement): do not die.
    sim.setGodMode(Hero, true);
    printf("[psx] world: %d ms, heap %u bytes, peak %u\n", (VSync(-1) - began) * 1000 / 60, static_cast<unsigned>(psx::heapUsed()),
           static_cast<unsigned>(psx::heapPeak()));

    View view;
    view.load(data);
    Controls controls;
    psx::Hud hud;
    HudState hudState(sim);
    sim.onTickCompleted = [&hud, &data = data](int at, const GameEvents& events) {
        for (const LevelGained& e : events.levels.all()) hud.levelUp(e.level, static_cast<uint32_t>(at));
        for (const BossCredited& e : events.bosses.all()) hud.victory(data.characters()[static_cast<size_t>(e.boss)].displayName.c_str(), static_cast<uint32_t>(at));
    };
    bool timings = false;
    Meter ticks, draws, gpu;
    int tick = 0, frames = 0, framesPerSecond = 0, tourUntil = 180;
    uint32_t tickTime = 0, drawTime = 0;
    char lines[3][48] = {};
    int shownRegion = -1;
    int halfRate = 0, second = VSync(-1);
    while (true) {
        const int now = VSync(-1);
        // 60 frames a second with a tick each, or 30 with two when a tick and the drawing do not fit
        // in 1/60 s. Back to 60 only after half a second with time to spare: a steady 30 looks
        // better than a mixture. Slower still than that: the game slows down.
        const uint32_t busy = psx::Stopwatch::toMicroseconds(tickTime + drawTime);
        if (busy > 15000) halfRate = 30;
        else if (halfRate > 0 && busy < 14000) halfRate--;
        const int due = halfRate > 0 ? 2 : 1;

        pad.poll();
        if (pad.everUsed()) sim.setGodMode(Hero, false);
        if (pad.pressed(PAD_L2)) timings = !timings;
        if (pad.pressed(PAD_SELECT) || (Tour && tick >= tourUntil)) {
            tourUntil = tick + 180;
            const int next = (sim.heroes()[Hero].motion.region + 1) % sim.world().regionCount();
            loading("Travelling...");
            sim.teleport(Hero, next, sim.world().region(next).arrival);
        }
        for (int i = 0; i < due; i++) {
            const bg::PlayerInput<HeroCommand> input[] = {{Hero, sim.sanitize(controls.build(pad, sim))}};
            watch.start();
            sim.tick(++tick, input);
            tickTime = watch.elapsed();
            ticks.add(tickTime);
        }

        watch.start();
        screen.beginFrame();
        view.draw(screen, sim, due);
        const HeroState<S>& hero = sim.heroes()[Hero];
        const Region& region = sim.world().region(hero.motion.region);
        int here = 0;
        for (const Enemy<S>& e : sim.enemies()) here += e.region == region.index && !e.dead ? 1 : 0;
        hud.draw(screen, hudState.collect(controls.target(), tick), static_cast<uint32_t>(tick));
        if (timings)
            for (int i = 0; i < 3; i++) screen.text(16, 54 + 11 * i, lines[i]);
        drawTime = watch.elapsed();
        draws.add(drawTime);
        gpu.add(psx::Screen::gpuTime());
        const unsigned primitives = static_cast<unsigned>(screen.bytesUsed());
        screen.endFrame();
        if (halfRate > 0 && VSync(-1) - now < 2) VSync(0);

        frames++;
        if (now - second >= 60 || shownRegion != region.index) {
            if (now - second >= 60) {
                second = now;
                ticks.close();
                draws.close();
                gpu.close();
                framesPerSecond = frames;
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
