// Andesite Sun on the PlayStation 1: the test disc. The real simulation, called directly, with
// one region in memory; low-poly characters in a world of boxes. It shows how long a tick takes
// and how much memory is used.
//
//   d-pad                          walk
//   Cross                          primary attack (the nearest enemy)
//   Square, Circle, Triangle, L1   skills
//   Select                         travel to the next region
#include <psxapi.h>
#include <psxgpu.h>
#include <psxpad.h>
#include <stdio.h>

#include <memory>
#include <string>
#include <vector>

#include "andesite/simulation.hpp"
#include "characters.hpp"
#include "runtime.hpp"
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
#undef TUNING

namespace {

using namespace andesite;
using S = bg::Fixed12;
using O = bg::ScalarOps<S>;
using Simulation = GameSimulation<S>;
using psx::Rgb;

#if defined(ANDESITE_TOUR)
constexpr bool Tour = true; // plays by itself, three seconds in every region, and logs the timings
#else
constexpr bool Tour = false;
#endif
constexpr uint32_t WorldSeed = 1337;
constexpr int Hero = 0;
constexpr int SightRadius = 1500; // the camera sees about 1200 uu around the hero

/// The tuning's colours are linear light: the square root is close enough to what a screen wants.
Rgb toRgb(const Color& c) {
    auto part = [](const Num& v) { return static_cast<uint8_t>(std::clamp<int64_t>(static_cast<int64_t>(bg::isqrt64(static_cast<uint64_t>(std::max<int64_t>(0, v.num) * 65025 / v.den))), 0, 255)); };
    return {part(c.r), part(c.g), part(c.b)};
}

/// Directions for drawing, from a table: the simulation's sine is exact but slow.
struct Direction {
    int x, y; // 4096 = 1
};
class Directions {
public:
    void build() {
        for (int i = 0; i < 256; i++) sine_[i] = static_cast<int16_t>(O::sin(O::divInt(O::mulInt(O::pi(), i), 128)).raw);
    }
    Direction of(Angle16 angle) const {
        const unsigned i = (angle + 128u) >> 8;
        return {sine_[(i + 64) & 255], sine_[i & 255]};
    }

private:
    int16_t sine_[256];
};
Directions directions;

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

        static constexpr int buttons[] = {PAD_CROSS, PAD_SQUARE, PAD_CIRCLE, PAD_TRIANGLE, PAD_L1};
        for (int slot = 0; slot < 5 && slot < MaxHeroSlots; slot++) {
            if (!(pad.held(buttons[slot]) || Tour) || hero.cooldowns[static_cast<size_t>(slot)] > 0) continue;
            seq_++;
            slot_ = static_cast<uint8_t>(slot);
            break;
        }
        c.abilitySeq = seq_;
        c.ability = slot_;
        aim(sim, hero, &c, Tour ? 30000 : 1100);
        if (Tour) {
            const Point at = Motion<S>::toPoint(hero.motion.position);
            c.moveX = static_cast<int16_t>(std::clamp(c.targetX - at.x, -1024, 1024));
            c.moveY = static_cast<int16_t>(std::clamp(c.targetY - at.y, -1024, 1024));
        }
        return c;
    }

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
};

/// Draws a region around the hero. Everything is relative to the hero: the GTE's coordinates are 16-bit.
class View {
public:
    static void setCamera() {
        // The PC version's camera: looking along (1, 1), 55 degrees down, 1600 uu away.
        psx::gte::setCamera({{{-2896, 2896, 0}, {-2373, -2373, -2349}, {1661, 1661, -3355}}}, 0, 0, 1600);
    }

    void load(const void* models, const GameData& data) {
        characters_.load(models, data);
        psx::Characters::setLights();
    }

    /// `ticks`: how many the simulation ran since the last frame.
    void draw(psx::Screen& screen, const Simulation& sim, int ticks) {
        setCamera();
        characters_.beginFrame(ticks);
        const HeroState<S>& hero = sim.heroes()[Hero];
        const Region& region = sim.world().region(hero.motion.region);
        center_ = Motion<S>::toPoint(hero.motion.position);

        if (region.kind == RegionKind::Hub) hub(screen, region);
        else area(screen, region);

        const Rgb obstacle = toRgb(region.theme.obstacleColor);
        for (const Circle& b : region.blockers) put(screen, b.center, b.radius * 7 / 8, 120, obstacle);
        for (const Portal& p : sim.world().portals())
            if (p.region == region.index) put(screen, p.position, 60, 260, p.sealed ? Rgb{70, 70, 70} : toRgb(p.color));
        for (const TownPortal& p : sim.townPortals())
            if (p.region == region.index) put(screen, p.position, 60, 260, {80, 140, 255});
        for (const GroundItem& g : sim.groundItems())
            if (g.region == region.index) put(screen, g.position, 18, 18, {240, 210, 60});
        if (region.kind == RegionKind::Hub)
            for (const Npc& n : sim.npcs()) npcs_.push_back(&n);

        for (const Effect& e : sim.effects()) {
            if (e.region != region.index || e.kind == EffectKind::Telegraph) continue;
            const Point at{e.x / 16, e.y / 16};
            const int radius = std::max(20, e.radius * std::min(e.age + 1, 10) / 10);
            put(screen, at, radius, 6, {90, 130, 220});
        }
        for (const Projectile<S>& p : sim.projectiles())
            if (p.region == region.index) put(screen, Motion<S>::toPoint(p.position), 16, 32, {255, 150, 40}, 90);

        // Characters last: drawing them takes the camera over.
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
    /// Whether something this far around a point can be on the screen: what the camera sees of the
    /// ground is a trapezoid, wider away from it (margins for height included).
    bool visible(Point p, int size = 100) const {
        const int dx = p.x - center_.x, dy = p.y - center_.y;
        const int ahead = (dx + dy) * 181 >> 8, right = (dy - dx) * 181 >> 8;
        return ahead > -950 - size && ahead < 820 + size && std::abs(right) < 720 + size + (ahead * 61 >> 8);
    }
    void put(psx::Screen& screen, Point p, int half, int height, Rgb color, int bottom = 0) const {
        if (visible(p)) screen.box(p.x - center_.x, p.y - center_.y, bottom, half, half, height, color);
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

    void hub(psx::Screen& screen, const Region& region) const {
        constexpr int Tile = 500;
        const Rgb floor = toRgb(region.theme.floorColor);
        for (int y = std::max(0, (center_.y - SightRadius) / Tile); y * Tile < std::min(region.height, center_.y + SightRadius); y++)
            for (int x = std::max(0, (center_.x - SightRadius) / Tile); x * Tile < std::min(region.width, center_.x + SightRadius); x++)
                tile(screen, x, y, Tile, floor);
        const Rgb wall = toRgb(region.theme.wallColor);
        for (int i = 0; i < 48; i++) {
            const Direction dir = directions.of(static_cast<Angle16>(i * 65536 / 48));
            const Point p{region.ringCenter.x + (region.ringRadius * dir.x >> 12), region.ringCenter.y + (region.ringRadius * dir.y >> 12)};
            if (visible(p, 250)) screen.box(p.x - center_.x, p.y - center_.y, 0, 50, 230, 300, wall, dir.x, dir.y);
        }
    }

    void area(psx::Screen& screen, const Region& region) const {
        const auto& grid = region.layout.grid;
        const int cell = region.layout.cellSize;
        const Rgb floor = toRgb(region.theme.floorColor), wall = toRgb(region.theme.wallColor);
        const int x0 = std::max(0, (center_.x - SightRadius) / cell), x1 = std::min(grid.width - 1, (center_.x + SightRadius) / cell);
        const int y0 = std::max(0, (center_.y - SightRadius) / cell), y1 = std::min(grid.height - 1, (center_.y + SightRadius) / cell);
        constexpr int Thickness = 50, WallHeight = 300;
        // Pieces of 500 uu: a long wall has no single depth to sort by.
        const int pieces = std::max(1, cell / 500), piece = cell / pieces;
        for (int y = y0; y <= y1; y++)
            for (int x = x0; x <= x1; x++) {
                if (!grid.isOpen(x, y)) continue;
                for (int i = 0; i < pieces * pieces; i++) tile(screen, x * pieces + i % pieces, y * pieces + i / pieces, piece, floor);
                for (int i = 0; i < pieces; i++) {
                    const int along = piece * i + piece / 2;
                    auto wallAt = [&](int offX, int offY, int halfX, int halfY, int height) {
                        const Point p{x * cell + offX, y * cell + offY};
                        if (visible(p, piece / 2)) screen.box(p.x - center_.x, p.y - center_.y, 0, halfX, halfY, height, wall);
                    };
                    // The two walls nearest the camera are left out: they would hide the hero.
                    if (!grid.isOpen(x + 1, y)) wallAt(cell + Thickness, along, Thickness, piece / 2, WallHeight);
                    if (!grid.isOpen(x, y + 1)) wallAt(along, cell + Thickness, piece / 2, Thickness, WallHeight);
                    if (!grid.isOpen(x - 1, y)) wallAt(-Thickness, along, Thickness, piece / 2, 30);
                    if (!grid.isOpen(x, y - 1)) wallAt(along, -Thickness, piece / 2, Thickness, 30);
                }
            }
    }
    void tile(psx::Screen& screen, int x, int y, int size, Rgb color) const {
        if (!visible({x * size + size / 2, y * size + size / 2}, size * 3 / 4)) return;
        const int left = x * size - center_.x, top = y * size - center_.y;
        screen.ground(left, top, left + size, top + size, (x + y) % 2 == 0 ? color : color.shaded(112));
    }

    Point center_;
    psx::Characters characters_;
    std::vector<const Npc*> npcs_;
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
        screen.text(96, 112, what);
        screen.endFrame();
    }
}

} // namespace

int main() {
    screen.open();
    psx::Stopwatch::setup();
    pad.open();
    directions.build();

    loading("READING DATA...");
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

    loading("BUILDING WORLD...");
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
    view.load(data_models_begin, data);
    Controls controls;
    Meter ticks, draws;
    int tick = 0, frames = 0, framesPerSecond = 0, tourUntil = 180;
    uint32_t tickTime = 0, drawTime = 0;
    char lines[4][48] = {};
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
        if (pad.pressed(PAD_SELECT) || (Tour && tick >= tourUntil)) {
            tourUntil = tick + 180;
            const int next = (sim.heroes()[Hero].motion.region + 1) % sim.world().regionCount();
            loading("TRAVELLING...");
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
        for (int i = 0; i < 4; i++) screen.text(16, 16 + 10 * i, lines[i]);
        const int life = O::floorToInt(hero.attr.health), maxLife = std::max(1, O::floorToInt(hero.attr.maxHealth));
        const int mana = O::floorToInt(hero.attr.mana), maxMana = std::max(1, O::floorToInt(hero.attr.maxMana));
        screen.bar(16, 212, std::clamp(life * 100 / maxLife, 0, 100), 6, {200, 40, 40});
        screen.bar(16, 220, std::clamp(mana * 100 / maxMana, 0, 100), 6, {50, 80, 220});
        drawTime = watch.elapsed();
        draws.add(drawTime);
        const unsigned primitives = static_cast<unsigned>(screen.bytesUsed());
        screen.endFrame();
        if (halfRate > 0 && VSync(-1) - now < 2) VSync(0);

        frames++;
        if (now - second >= 60 || shownRegion != region.index) {
            if (now - second >= 60) {
                second = now;
                ticks.close();
                draws.close();
                framesPerSecond = frames;
                frames = 0;
            }
            // Formatting text is slow, so only when there is something new to say.
            shownRegion = region.index;
            snprintf(lines[0], sizeof lines[0], "%s", region.displayName.c_str());
            snprintf(lines[1], sizeof lines[1], "TICK %u.%u MS  MAX %u.%u", ticks.average() / 1000, ticks.average() / 100 % 10, ticks.worst() / 1000,
                     ticks.worst() / 100 % 10);
            snprintf(lines[2], sizeof lines[2], "DRAW %u.%u MS  FPS %d  TICKS/S %u", draws.average() / 1000, draws.average() / 100 % 10, framesPerSecond, ticks.count());
            snprintf(lines[3], sizeof lines[3], "HEAP %u KB  ENEMIES %d", static_cast<unsigned>(psx::heapUsed() / 1024), here);
            if (Tour) printf("[psx] region %d, %d enemies: tick %u us (max %u), draw %u us, %d fps, %u ticks/s, heap %u, peak %u, primitives %u, skipped %d\n", region.index,
                   here, ticks.average(), ticks.worst(), draws.average(), framesPerSecond, ticks.count(), static_cast<unsigned>(psx::heapUsed()),
                   static_cast<unsigned>(psx::heapPeak()), primitives, screen.skipped());
        }
    }
}
