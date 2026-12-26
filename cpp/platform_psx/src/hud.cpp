#include "hud.hpp"

#include <algorithm>

#include "style.hpp"

namespace psx {

namespace {

using namespace style;
constexpr Rgb Life{202, 52, 52}, Mana{81, 108, 210}, Experience{224, 202, 136};

constexpr int Middle = Screen::Width / 2, Left = 16, Right = Screen::Width - 16; // a television hides the edges

int part(int value, int of, int width) { return of <= 0 || value <= 0 ? 0 : std::clamp(static_cast<int>(static_cast<int64_t>(value) * width / of), 1, width); }

/// The first thing drawn at a place is on top, so: the filling, then what is behind it.
void bar(Screen& screen, int x, int y, int width, int height, int filled, Rgb color) {
    if (filled > 0) screen.bar(x, y, filled, height, color);
    screen.bar(x, y, width, height, Back);
    screen.bar(x - 1, y - 1, width + 2, height + 2, Black);
}

} // namespace

void Hud::levelUp(int level, uint32_t now) {
    Line line;
    line << "You have reached level " << level;
    say(line, Title, now);
}

void Hud::say(const char* message, Rgb color, uint32_t now) {
    std::copy_n(static_cast<const char*>(Line() << message), sizeof toast_ - 1, toast_);
    toastColor_ = color;
    toastUntil_ = now + 3 * 60;
}

void Hud::drawMessage(Screen& screen, int y, uint32_t now) const {
    if (now < toastUntil_) screen.text(Middle, y, toast_, toastColor_, Screen::Align::Center);
}

void Hud::victory(const char* boss, uint32_t now) {
    slain_ = boss;
    victoryUntil_ = now + 7 * 60;
}

void Hud::overhead(Screen& screen, const gte::ScreenPoint& at, int life, int maxLife) {
    constexpr int Width = 20;
    if (at.x < -Width || at.x > Screen::Width + Width || at.y < 0 || at.y > Screen::Height) return;
    const int x = at.x - Width / 2, y = at.y;
    screen.bar(x, y, part(life, maxLife, Width), 2, Life, Screen::UnderOverlay);
    screen.bar(x - 1, y - 1, Width + 2, 4, Black, Screen::UnderOverlay);
}

void Hud::slot(Screen& screen, const Slot& s, int x, int y) {
    constexpr int Width = 26, Height = 22;
    const char button[2] = {s.button, '\0'};
    screen.text(x + Width / 2, y + 2, s.name, !s.learned ? Rim : s.affordable ? Text : Bad, Screen::Align::Center);
    screen.text(x + Width / 2 + 1, y + 12, button, s.learned ? Title : Rim, Screen::Align::Center);
    // Dark from the top for as long as it cools down.
    const Rgb fill = s.learned ? s.color : s.color.shaded(50);
    const int cooling = std::min(Height, part(s.left, s.full, Height));
    if (cooling > 0) screen.bar(x, y, Width, cooling, fill.shaded(35));
    screen.bar(x, y, Width, Height, fill);
    screen.bar(x - 1, y - 1, Width + 2, Height + 2, Rim);
    screen.bar(x - 2, y - 2, Width + 4, Height + 4, Black);
}

void Hud::draw(Screen& screen, const State& s, uint32_t now) const {
    using Align = Screen::Align;
    // Messages.
    if (s.dead) {
        screen.text(Middle, 78, "You have died", Bad, Align::Center, 2);
        Line line;
        line << "Returning to " << s.home << " in " << s.respawnSeconds;
        screen.text(Middle, 104, line, Text, Align::Center);
    } else if (now < victoryUntil_) {
        screen.text(Middle, 62, "Victory!", Gold, Align::Center, 2);
        screen.text(Middle, 88, slain_, Plain, Align::Center);
        Line line;
        line << "has been slain. A portal to " << s.home << " has opened.";
        screen.text(Middle, 100, line, Plain, Align::Center);
    }
    drawMessage(screen, 150, now);

    // The enemy.
    if (s.target != nullptr) {
        constexpr int Width = 140;
        screen.text(Middle, 14, s.target, s.boss ? Gold : Plain, Align::Center);
        bar(screen, Middle - Width / 2, 27, Width, s.boss ? 6 : 4, part(s.targetLife, s.targetMaxLife, Width), Life);
    }
    // Where we are, for a moment after arriving.
    if (s.ticksHere < 210) {
        const int fade = s.ticksHere < 150 ? 100 : (210 - s.ticksHere) * 100 / 60;
        screen.text(Middle, 40, s.place, Rgb{240, 210, 150}.shaded(fade), Align::Center);
    }

    // The hero.
    constexpr int Width = 78, Top = 212, Height = 8;
    Line life, mana, level;
    life << "Life " << s.life << "/" << s.maxLife;
    mana << "Mana " << s.mana << "/" << s.maxMana;
    level << "Level " << s.level;
    screen.text(Left, Top - 12, life, Text);
    screen.text(Right, Top - 12, mana, Text, Align::Right);
    bar(screen, Left, Top, Width, Height, part(s.life, s.maxLife, Width), Life);
    bar(screen, Right - Width, Top, Width, Height, part(s.mana, s.maxMana, Width), Mana);

    // The belt. L1 turns the buttons into its columns.
    for (int i = 0; i < Slots; i++) {
        constexpr int Size = 15;
        const Potion& p = s.belt[i];
        const int x = Right - Width + i * 21, y = Top - 32;
        const char button[2] = {s.slots[i].button, '\0'};
        if (s.beltHeld) screen.text(x + Size / 2 + 1, y + 3, button, p.count > 0 ? Title : Rim, Align::Center);
        else if (p.count > 0) screen.text(x + Size / 2 + 1, y + 3, Line() << p.count, Text, Align::Center);
        screen.bar(x, y, Size, 13, p.count > 0 ? p.color.shaded(s.beltHeld ? 60 : 89) : Back);
        screen.bar(x - 1, y - 1, Size + 2, 15, s.beltHeld ? Chosen : Rim);
        screen.bar(x - 2, y - 2, Size + 4, 17, Black);
    }

    constexpr int Step = 31, First = Middle - (Slots * Step - 5) / 2;
    for (int i = 0; i < Slots; i++) slot(screen, s.slots[i], First + i * Step, 194);
    screen.text(Middle, 180, level, Text, Align::Center);
    bar(screen, First, 222, Slots * Step - 5, 2, part(s.experience, 4096, Slots * Step - 5), Experience);

    if (s.dead) screen.wash(70, 0, 0);
}

} // namespace psx
