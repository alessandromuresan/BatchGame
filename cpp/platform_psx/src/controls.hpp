#pragma once
// The pad as hero commands: steering by hand, and walking up to what an attack or R1 is meant for,
// by the rules of the PC's controller (andesite/controller.hpp).
#include <vector>

#include "game.hpp"
#include "pad.hpp"

namespace psx {

#if defined(ANDESITE_TOUR)
constexpr bool Tour = true; // plays by itself, three seconds in every region, and logs the timings
#else
constexpr bool Tour = false;
#endif

constexpr int FaceButtons[] = {PAD_CROSS, PAD_SQUARE, PAD_CIRCLE, PAD_TRIANGLE};
constexpr int BeltButton = PAD_L1, UseButton = PAD_R1;

/// What R1 is for: someone to talk to or something to pick up (gold needs no button).
struct Usable {
    int npc = -1, item = -1; // an index of npcs(), the id of a ground item
    bool any() const { return npc >= 0 || item >= 0; }

    /// The nearest on the screen, what is in reach before what is not.
    static Usable nearest(const Simulation& sim);
};

class Controls {
public:
    /// Once a frame, before the ticks.
    void read(const Pad& pad, const Simulation& sim);
    /// Every tick.
    andesite::HeroCommand build(const Simulation& sim);

    /// Go there; `arrived` gives it back once it is in reach.
    void goTo(Usable what);
    Usable arrived(const Simulation& sim);
    /// Forgets where it was going.
    void stop();

    /// The enemy an attack would go to: its id + 1, or 0.
    uint16_t target() const { return target_; }

private:
    void clearPath();
    /// Heads for a point. False if there is no way.
    bool walkTo(const andesite::Region& region, andesite::Point from, andesite::Point goal);
    bool findWay(const andesite::Region& region, andesite::Point from, andesite::Point goal);
    void follow(andesite::Point from, andesite::HeroCommand* c);

    bool held_[andesite::MaxHeroSlots] = {};
    int up_ = 0, right_ = 0;
    uint8_t seq_ = 0, slot_ = 0;
    uint16_t target_ = 0;

    uint16_t chased_ = 0; // id + 1
    bool struck_ = false; // the attack on it was asked for
    Usable errand_;
    int errandFor_ = 0; // ticks
    std::vector<andesite::Point> path_;
    size_t step_ = 0;
    andesite::Point goal_; // that the path is for
    bool way_ = false;     // there is one
    int repathIn_ = 0;
    int headX_ = 0, headY_ = 0; // where it walks, 1024 = 1; turns smoothly
    int travels_ = -1;
};

} // namespace psx
