#include "title.hpp"

#include <algorithm>

#include "card.hpp"
#include "directions.hpp"
#include "report.hpp"
#include "sounds.hpp"
#include "style.hpp"

namespace psx {

namespace {
constexpr int Middle = Screen::Width / 2;
using Align = Screen::Align;
} // namespace

void drawSun(Screen& screen, uint32_t time) {
    // Rays and disc, in light over the darkness; a ridge in front of them.
    const int centerY = 118;
    auto on = [&](unsigned turn, int radius) {
        const Direction d = directions.of(static_cast<uint16_t>(turn));
        return gte::ScreenPoint{static_cast<int16_t>(Middle + (d.x * radius >> 12)), static_cast<int16_t>(centerY + (d.y * radius >> 12))};
    };
    const gte::ScreenPoint middle{static_cast<int16_t>(Middle), static_cast<int16_t>(centerY)};
    constexpr unsigned Parts = 24, Step = 65536 / Parts;
    for (unsigned i = 0; i < Parts; i++) {
        const unsigned a = i * Step, b = a + Step;
        screen.glow({on(a, 62), on(b, 62), on(a, 0), on(b, 0)}, {0x0A2A60, 0x0A2A60, 0x2050A0, 0x2050A0}, 3000);
        screen.glow({on(a, 170), on(b, 170), on(a, 62), on(b, 62)}, {0, 0, 0x061430, 0x061430}, 3000);
        if (i % 2 != 0) continue;
        const unsigned turn = a + time * 12;
        screen.glow({on(turn, 190), on(turn + Step / 3, 190), middle, middle}, {0, 0, 0x08183A, 0x08183A}, 3000);
    }
    static constexpr int16_t Ridge[] = {150, 128, 141, 112, 138, 146, 120, 144, 152};
    for (int i = 0; i < 8; i++) {
        const auto x0 = static_cast<int16_t>(i * 40), x1 = static_cast<int16_t>(x0 + 40);
        const uint32_t top = 0x101418, foot = 0x060608;
        screen.blended({{x0, Ridge[i]}, {x1, Ridge[i + 1]}, {x0, Screen::Height}}, {top, top, foot}, 100);
        screen.blended({{x1, Ridge[i + 1]}, {x0, Screen::Height}, {x1, Screen::Height}}, {top, foot, foot}, 100);
    }
}

Choice chooseCharacter(Screen& screen, Pad& pad, const char* hero) {
    card::Entry entries[card::Slots];
    card::Status status = card::list(entries);
    int cursor = 0;
    bool erasing = false;
    const char* trouble = "";
    for (uint32_t time = 1;; time++) {
        pad.poll();
        const bool usable = status == card::Status::Ok;
        // A card may be put in meanwhile.
        if (!usable && time % 120 == 0) status = card::list(entries);
        if (usable && pad.repeated(PAD_UP) && !erasing) cursor = (cursor + card::Slots - 1) % card::Slots;
        if (usable && pad.repeated(PAD_DOWN) && !erasing) cursor = (cursor + 1) % card::Slots;
        const card::Entry chosen = usable ? entries[cursor] : card::Entry{};
        const bool cross = pad.pressed(PAD_CROSS) || (!erasing && pad.pressed(PAD_START));
        if (erasing) {
            if (cross) {
                if (const card::Status s = card::erase(cursor); s != card::Status::Ok) trouble = card::text(s);
                status = card::list(entries);
            }
            if (cross || pad.pressed(PAD_CIRCLE)) erasing = false;
        } else if (chosen.used && pad.pressed(PAD_SQUARE)) {
            erasing = true;
            trouble = "";
        } else if (cross) {
            Choice choice;
            choice.slot = usable ? cursor : -1;
            card::Settings settings{static_cast<uint8_t>(sounds.effects()), static_cast<uint8_t>(sounds.music())};
            const card::Status s = chosen.used ? card::load(cursor, &choice.save, &settings) : card::Status::Ok;
            if (s == card::Status::Ok) {
                if (chosen.used) sounds.setVolumes(settings.effects, settings.music);
                pad.ignoreHeld();
                return choice;
            }
            trouble = s == card::Status::Failed ? "This character cannot be read" : card::text(s);
            status = card::list(entries);
        }

        sounds.update();
        report::alive();
        screen.beginFrame();
        screen.text(Middle, 40, "ANDESITE SUN", style::Gold, Align::Center, 3);
        const char cross_[] = {font::Cross, ' ', '\0'}, square[] = {font::Square, ' ', '\0'}, circle[] = {font::Circle, ' ', '\0'};
        Line help;
        if (!usable) {
            screen.text(Middle, 158, card::text(status), style::Bad, Align::Center);
            screen.text(Middle, 172, "Play without saving", style::Chosen, Align::Center);
            help << cross_ << "begin";
        } else {
            for (int i = 0; i < card::Slots; i++) {
                const card::Entry& e = entries[i];
                Line line;
                if (!e.used) line << "New game";
                else if (!e.readable) line << "Damaged character";
                else line << hero << ", level " << e.level;
                screen.text(Middle, 152 + i * 14, line, i == cursor ? style::Chosen : style::Dim, Align::Center);
                if (i == cursor) {
                    screen.bar(Middle - 70, 150 + i * 14, 140, 12, {58, 44, 30});
                    screen.bar(Middle - 71, 149 + i * 14, 142, 14, style::Rim);
                }
            }
            if (erasing) help << "Erase this character for good?   " << cross_ << "erase   " << circle << "keep";
            else help << cross_ << (chosen.used ? "continue" : "begin") << (chosen.used ? "   " : "") << (chosen.used ? square : "") << (chosen.used ? "erase" : "");
        }
        screen.text(Middle, 214, help, erasing ? style::Bad : style::Dim, Align::Center);
        screen.text(Middle, 200, trouble, style::Bad, Align::Center);
        drawSun(screen, time);
        screen.endFrame();
    }
}

} // namespace psx
