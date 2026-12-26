#include "controls.hpp"

#include <algorithm>
#include <cstdlib>

#include "bg/fixed.hpp"
#include "bg/grid.hpp"
#include "directions.hpp"

namespace psx {

using namespace andesite;
using M = Motion<Scalar>;

namespace {

constexpr int Sight = 1100;                  // what the screen shows
constexpr int Arrived = 40, Corner = 90;     // as ControllerTuning's
constexpr int RepathTicks = 15;
constexpr int ErrandTicks = 10 * Config::TicksPerSecond; // something holds the hero up

int square(int v) { return v * v; }
/// Squared; far away is just far away.
int distance(Point a, Point b) {
    const int dx = std::abs(a.x - b.x), dy = std::abs(a.y - b.y);
    return dx > 20000 || dy > 20000 ? INT32_MAX : dx * dx + dy * dy;
}

int talkRange(const Simulation& sim, const Npc& n) { return static_cast<int>(roundNum(sim.data().npcs()[static_cast<size_t>(n.def)].talkRange)); }
int pickUpRange(const Simulation& sim) { return static_cast<int>(roundNum(sim.data().items().pickupRange)); }

const GroundItem* groundItem(const Simulation& sim, int id) {
    for (const GroundItem& g : sim.groundItems())
        if (g.id == id) return &g;
    return nullptr;
}

const Enemy<Scalar>* living(const Simulation& sim, uint16_t target) {
    if (target == 0) return nullptr;
    for (const Enemy<Scalar>& e : sim.enemies())
        if (e.id + 1 == target) return e.dead || e.region != sim.heroes()[Hero].motion.region ? nullptr : &e;
    return nullptr;
}

const Enemy<Scalar>* nearestEnemy(const Simulation& sim, Point at, int reach) {
    const Enemy<Scalar>* best = nullptr;
    int bestDistance = square(reach);
    for (const Enemy<Scalar>& e : sim.enemies()) {
        if (e.dead || e.region != sim.heroes()[Hero].motion.region) continue;
        const int d = distance(M::toPoint(e.position), at);
        if (d >= bestDistance) continue;
        best = &e;
        bestDistance = d;
    }
    return best;
}

} // namespace

Usable Usable::nearest(const Simulation& sim) {
    const auto& hero = sim.heroes()[Hero];
    if (!hero.alive()) return {};
    const Point at = M::toPoint(hero.motion.position);
    Usable near, far;
    int nearest = INT32_MAX, farthest = square(Sight);
    auto consider = [&](Point p, int reach, Usable what) {
        const int d = distance(p, at);
        if (d <= square(reach) && d < nearest) {
            nearest = d;
            near = what;
        } else if (d < farthest) {
            farthest = d;
            far = what;
        }
    };
    if (sim.world().region(hero.motion.region).kind == RegionKind::Hub)
        for (size_t i = 0; i < sim.npcs().size(); i++)
            if (sim.npcs()[i].vendor) consider(sim.npcs()[i].position, talkRange(sim, sim.npcs()[i]), {static_cast<int>(i), -1});
    const int range = pickUpRange(sim) + ItemTuning::PickupSlack;
    for (const GroundItem& g : sim.groundItems())
        if (g.region == hero.motion.region && g.item.kind != ItemKind::Gold) consider(g.position, range, {-1, static_cast<int>(g.id)});
    return near.any() ? near : far;
}

// ---- walking ----

void Controls::clearPath() {
    path_.clear();
    step_ = 0;
    way_ = false;
    repathIn_ = 0;
    headX_ = headY_ = 0;
}

void Controls::stop() {
    chased_ = 0;
    struck_ = false;
    errand_ = {};
    clearPath();
}

bool Controls::walkTo(const Region& region, Point from, Point goal) {
    if (repathIn_ > 0) repathIn_--;
    const bool stale = path_.empty() || distance(goal, goal_) > square(120);
    if (stale && repathIn_ == 0) {
        repathIn_ = RepathTicks;
        way_ = findWay(region, from, goal);
        goal_ = goal;
    }
    return way_;
}

/// On a piece of the navigation grid around the hero. World::findPath would look at the whole region,
/// and clearing its memory alone takes longer than a frame.
bool Controls::findWay(const Region& region, Point from, Point goal) {
    constexpr int Across = 32;
    path_.clear();
    step_ = 0;
    const auto start = bg::nearestWalkable(region.nav, region.navCellOf(from), 3);
    const auto end = bg::nearestWalkable(region.nav, region.navCellOf(goal), 4);
    if (!start || !end) return false;
    if (bg::lineOfSight(region.nav, *start, *end)) {
        path_.push_back(goal);
        return true;
    }
    const bg::GridPoint corner{(start->x + end->x) / 2 - Across / 2, (start->y + end->y) / 2 - Across / 2};
    bg::OccupancyGrid window(Across, Across, false);
    for (int y = 0; y < Across; y++)
        for (int x = 0; x < Across; x++)
            if (region.nav.walkable({corner.x + x, corner.y + y})) window.set({x, y}, true);
    bg::PathRequest request;
    request.from = {start->x - corner.x, start->y - corner.y};
    request.to = {end->x - corner.x, end->y - corner.y};
    request.maxExpanded = 400;
    request.allowPartial = false;
    const auto found = bg::findPath(window, request);
    if (!found) return false;
    const auto corners = bg::smoothPath(window, *found);
    for (size_t i = 1; i < corners.size(); i++) path_.push_back(region.navCenter({corners[i].x + corner.x, corners[i].y + corner.y}));
    if (path_.empty()) path_.push_back(goal);
    return true;
}

void Controls::follow(Point from, HeroCommand* c) {
    while (step_ < path_.size() && distance(path_[step_], from) < square(step_ + 1 == path_.size() ? Arrived : Corner)) step_++;
    if (step_ >= path_.size()) {
        path_.clear();
        step_ = 0;
        return;
    }
    const int dx = path_[step_].x - from.x, dy = path_[step_].y - from.y;
    const int length = std::max(1, static_cast<int>(bg::isqrt64(static_cast<uint64_t>(dx * dx + dy * dy))));
    const int x = dx * 1024 / length, y = dy * 1024 / length;
    if (headX_ == 0 && headY_ == 0) {
        headX_ = x;
        headY_ = y;
    }
    // A fifth of the turn every tick, at full speed. Straight around if it would turn on the spot.
    headX_ += (x - headX_) / 5;
    headY_ += (y - headY_) / 5;
    const int size = static_cast<int>(bg::isqrt64(static_cast<uint64_t>(headX_ * headX_ + headY_ * headY_)));
    if (size < 200) {
        headX_ = x;
        headY_ = y;
    } else {
        headX_ = headX_ * 1024 / size;
        headY_ = headY_ * 1024 / size;
    }
    c->moveX = static_cast<int16_t>(headX_);
    c->moveY = static_cast<int16_t>(headY_);
}

// ---- the pad ----

void Controls::read(const Pad& pad, const Simulation& sim) {
    up_ = pad.held(PAD_UP) - pad.held(PAD_DOWN);
    right_ = pad.held(PAD_RIGHT) - pad.held(PAD_LEFT);
    const bool drinks = pad.held(BeltButton);
    bool skill = false;
    for (int i = 0; i < MaxHeroSlots; i++) {
        held_[i] = pad.held(FaceButtons[i]) && !drinks;
        skill = skill || (i > 0 && held_[i]);
    }
    if (up_ != 0 || right_ != 0 || skill) stop(); // by hand
    if (pad.pressed(FaceButtons[0]) && !drinks && up_ == 0 && right_ == 0) {
        stop();
        if (const auto* e = nearestEnemy(sim, M::toPoint(sim.heroes()[Hero].motion.position), Sight)) chased_ = static_cast<uint16_t>(e->id + 1);
    }
}

void Controls::goTo(Usable what) {
    stop();
    errand_ = what;
    errandFor_ = 0;
}

Usable Controls::arrived(const Simulation& sim) {
    if (!errand_.any()) return {};
    const Point at = M::toPoint(sim.heroes()[Hero].motion.position);
    const GroundItem* item = errand_.item >= 0 ? groundItem(sim, errand_.item) : nullptr;
    const bool there = errand_.npc >= 0 ? distance(sim.npcs()[static_cast<size_t>(errand_.npc)].position, at) <= square(talkRange(sim, sim.npcs()[static_cast<size_t>(errand_.npc)]))
                                        : item != nullptr && distance(item->position, at) <= square(pickUpRange(sim));
    if (!there) return {};
    const Usable done = errand_;
    stop();
    return done;
}

HeroCommand Controls::build(const Simulation& sim) {
    const auto& hero = sim.heroes()[Hero];
    const Region& region = sim.world().region(hero.motion.region);
    const Point at = M::toPoint(hero.motion.position);
    if (hero.motion.travelSeq != travels_ || !hero.alive()) stop();
    travels_ = hero.motion.travelSeq;

    // The camera looks along (1, 1), so "up" walks that way.
    HeroCommand c;
    c.moveX = static_cast<int16_t>((up_ - right_) * 512);
    c.moveY = static_cast<int16_t>((up_ + right_) * 512);
    c.travelSeq = hero.motion.travelSeq;
    const bool byHand = up_ != 0 || right_ != 0;

    auto ask = [this](int slot) {
        seq_++;
        slot_ = static_cast<uint8_t>(slot);
    };
    const Enemy<Scalar>* aim = living(sim, chased_);
    if (aim == nullptr) {
        if (chased_ != 0) stop();
        aim = nearestEnemy(sim, at, Tour ? 30000 : Sight);
        if (aim != nullptr && held_[0] && !byHand && !Tour) chased_ = static_cast<uint16_t>(aim->id + 1); // the next one
    }
    bool strike = held_[0];
    if (chased_ != 0) {
        const Point to = M::toPoint(aim->position);
        const AbilityStats& basic = sim.data().abilities()[static_cast<size_t>(sim.slotAbility(0))];
        const int range = static_cast<int>(roundNum(basic.range)) + sim.data().characters()[static_cast<size_t>(aim->character)].radius();
        if (distance(to, at) > square(range)) {
            strike = false;
            if (walkTo(region, at, to)) follow(at, &c);
            else if (repathIn_ == 0 || !held_[0]) stop(); // no way to it
        } else {
            clearPath();
            strike = true;
            if (struck_ && hero.cooldowns[0] > 0 && !held_[0]) { // one press, one attack
                stop();
                strike = false;
            }
        }
    } else if (errand_.any()) {
        const GroundItem* item = errand_.item >= 0 ? groundItem(sim, errand_.item) : nullptr;
        if ((errand_.npc < 0 && item == nullptr) || ++errandFor_ > ErrandTicks) stop();
        else if (walkTo(region, at, errand_.npc >= 0 ? sim.npcs()[static_cast<size_t>(errand_.npc)].position : item->position)) follow(at, &c);
        else stop();
    }

    for (int slot = 0; slot < MaxHeroSlots; slot++) {
        if (!((slot == 0 ? strike : held_[slot]) || Tour) || hero.cooldowns[static_cast<size_t>(slot)] > 0) continue;
        ask(slot);
        if (slot == 0) struck_ = true;
        break;
    }
    c.abilitySeq = seq_;
    c.ability = slot_;

    // At the enemy, or straight ahead.
    Point to;
    if (aim != nullptr) {
        to = M::toPoint(aim->position);
        c.targetEntity = static_cast<uint16_t>(aim->id + 1);
    } else {
        const Direction dir = directions.of(hero.motion.facing);
        to = {at.x + (dir.x * 500 >> 12), at.y + (dir.y * 500 >> 12)};
    }
    c.targetX = static_cast<int16_t>(std::clamp(to.x, 0, Config::MaxRegionSize));
    c.targetY = static_cast<int16_t>(std::clamp(to.y, 0, Config::MaxRegionSize));
    target_ = c.targetEntity;
    if (Tour) {
        c.moveX = static_cast<int16_t>(std::clamp(c.targetX - at.x, -1024, 1024));
        c.moveY = static_cast<int16_t>(std::clamp(c.targetY - at.y, -1024, 1024));
    }
    return c;
}

} // namespace psx
