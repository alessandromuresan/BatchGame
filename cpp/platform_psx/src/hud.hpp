#pragma once
// What lies over the picture: life, mana, the skills, the enemy in reach or the boss, and messages.
// What is shown and when follows the PC's GameUi::drawHud and drawBanners (andesite/ui.hpp).
#include <cstdint>

#include "screen.hpp"

namespace psx {

class Hud {
public:
    static constexpr int Slots = 4;
    struct Slot {
        const char* name = "";
        char button = ' ';
        Rgb color{40, 40, 40};
        bool learned = false, affordable = true;
        int left = 0, full = 0; // cooldown
    };
    struct Potion {
        Rgb color{};
        int count = 0;
    };
    struct State {
        int life = 0, maxLife = 1, mana = 0, maxMana = 1;
        int level = 1, experience = 0; // towards the next level, 4096 = there
        Slot slots[Slots];
        Potion belt[Slots];
        bool beltHeld = false;
        const char* target = nullptr; // an enemy's name, if there is one to show
        bool boss = false;
        int targetLife = 0, targetMaxLife = 1;
        const char* place = "";
        const char* home = "";
        int ticksHere = 0;
        bool dead = false;
        int respawnSeconds = 0;
    };

    /// `now` in 1/60 s.
    void say(const char* message, Rgb color, uint32_t now);
    void drawMessage(Screen& screen, int y, uint32_t now) const;
    void levelUp(int level, uint32_t now);
    void victory(const char* boss, uint32_t now);
    void draw(Screen& screen, const State& state, uint32_t now) const;

    /// A small life bar over a wounded enemy; `at` = above its head.
    static void overhead(Screen& screen, const gte::ScreenPoint& at, int life, int maxLife);

private:
    static void slot(Screen& screen, const Slot& s, int x, int y);
    char toast_[40] = "";
    Rgb toastColor_{};
    uint32_t toastUntil_ = 0, victoryUntil_ = 0;
    const char* slain_ = "";
};

} // namespace psx
