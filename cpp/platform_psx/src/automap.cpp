#include "automap.hpp"

#include <algorithm>

#include "directions.hpp"
#include "scenery.hpp"

namespace psx {

using namespace andesite;

namespace {
constexpr int RevealRadius = 1800;
constexpr int MiddleX = Screen::Width / 2, MiddleY = 112;
constexpr Rgb WallColor{170, 150, 110}, PersonColor{240, 200, 120};
constexpr int ReachX = 200, ReachY = 90; // pixels from the middle that are worth drawing
} // namespace

void Automap::reveal(const Region& region, Point hero) {
    const AreaLayout& l = region.layout;
    if (region.index != region_) {
        region_ = region.index;
        at_ = {-1, -1};
        stale_ = true;
    }
    if (l.grid.width == 0 || l.cellSize <= 0) return;
    const Cell at{hero.x / l.cellSize, hero.y / l.cellSize};
    if (at.x == at_.x && at.y == at_.y) return;
    at_ = at;
    stale_ = true;
    if (seen_.size() <= static_cast<size_t>(region_)) seen_.resize(static_cast<size_t>(region_) + 1);
    auto& seen = seen_[static_cast<size_t>(region_)];
    if (seen.empty()) seen.resize(static_cast<size_t>(l.grid.width * l.grid.height + 7) / 8);
    const int reach = RevealRadius / l.cellSize + 1;
    for (int y = std::max(0, at.y - reach); y <= std::min(l.grid.height - 1, at.y + reach); y++)
        for (int x = std::max(0, at.x - reach); x <= std::min(l.grid.width - 1, at.x + reach); x++) {
            const int dx = x * l.cellSize + l.cellSize / 2 - hero.x, dy = y * l.cellSize + l.cellSize / 2 - hero.y;
            if (dx * dx + dy * dy > RevealRadius * RevealRadius) continue;
            const int cell = y * l.grid.width + x;
            seen[static_cast<size_t>(cell / 8)] = static_cast<uint8_t>(seen[static_cast<size_t>(cell / 8)] | 1 << cell % 8);
        }
}

/// Between a seen open cell and a closed one; those in a row become one.
void Automap::findWalls(const Region& region) {
    constexpr int Reach = 17;
    walls_.clear();
    const auto& grid = region.layout.grid;
    if (static_cast<size_t>(region_) >= seen_.size() || seen_[static_cast<size_t>(region_)].empty()) return;
    const auto& seen = seen_[static_cast<size_t>(region_)];
    // 0: closed, 1: open, 2: open and seen. With an edge of closed ones around.
    static uint8_t cells[2 * Reach + 3][2 * Reach + 3];
    const int left = at_.x - Reach - 1, top = at_.y - Reach - 1;
    for (int y = 0; y < 2 * Reach + 3; y++)
        for (int x = 0; x < 2 * Reach + 3; x++) {
            const int gx = left + x, gy = top + y, cell = gy * grid.width + gx;
            cells[y][x] = !grid.isOpen(gx, gy) ? 0 : (seen[static_cast<size_t>(cell / 8)] >> cell % 8 & 1) != 0 ? 2 : 1;
        }
    for (int across = 0; across < 2; across++)
        for (int line = 1; line < 2 * Reach + 3; line++) {
            int from = -1;
            for (int i = 0; i <= 2 * Reach + 3; i++) {
                bool wall = false;
                if (i < 2 * Reach + 3) {
                    const int a = across == 0 ? cells[line - 1][i] : cells[i][line - 1], b = across == 0 ? cells[line][i] : cells[i][line];
                    wall = a + b == 2 && a != b;
                }
                if (wall && from < 0) from = i;
                if (wall || from < 0) continue;
                const int x0 = left + (across == 0 ? from : line), y0 = top + (across == 0 ? line : from);
                const int x1 = left + (across == 0 ? i : line), y1 = top + (across == 0 ? line : i);
                walls_.push_back({static_cast<uint8_t>(x0), static_cast<uint8_t>(y0), static_cast<uint8_t>(x1), static_cast<uint8_t>(y1)});
                from = -1;
            }
        }
}

void Automap::draw(Screen& screen, const Simulation& sim) {
    const auto& hero = sim.heroes()[Hero];
    const Region& region = sim.world().region(hero.motion.region);
    if (region.index != region_) return;
    if (stale_) findWalls(region);
    stale_ = false;
    const Point me = Motion<Scalar>::toPoint(hero.motion.position);
    // A pixel is 50 uu; up and down everything is squashed as the camera shows it.
    auto place = [me](int x, int y) {
        const int dx = x - me.x, dy = y - me.y;
        return gte::ScreenPoint{static_cast<int16_t>(MiddleX + ((dy - dx) * 58 >> 12)), static_cast<int16_t>(MiddleY - ((dx + dy) * 46 >> 12))};
    };
    auto shown = [](gte::ScreenPoint p) { return std::abs(p.x - MiddleX) < ReachX && std::abs(p.y - MiddleY) < ReachY; };
    struct Name {
        int x, y, width;
    } names[12];
    int nameCount = 0;
    auto mark = [&](Point p, int half, Rgb color, const char* name, Rgb nameColor) {
        const gte::ScreenPoint s = place(p.x, p.y);
        if (!shown(s)) return;
        if (name != nullptr && nameCount < 12) {
            // Under its mark, or further down if another name is there.
            Name n{s.x, s.y + half + 2, screen.textWidth(name)};
            n.x = std::clamp(n.x, 8 + n.width / 2, Screen::Width - 8 - n.width / 2);
            for (int i = 0, tries = 0; i < nameCount && tries < 12; i++) {
                const Name& o = names[i];
                if (std::abs(o.x - n.x) * 2 >= o.width + n.width + 4 || std::abs(o.y - n.y) >= 10) continue;
                n.y = o.y + 10;
                i = -1;
                tries++;
            }
            names[nameCount++] = n;
            screen.text(n.x, n.y, name, nameColor, Screen::Align::Center);
        }
        screen.bar(s.x - half, s.y - half, half * 2, half * 2, color);
    };

    // What is drawn first is on top.
    mark(me, 2, {255, 255, 255}, nullptr, {});
    if (region.kind == RegionKind::Hub)
        for (const Npc& n : sim.npcs()) {
            const NpcDef& def = sim.data().npcs()[static_cast<size_t>(n.def)];
            if (def.showName) mark(n.position, 2, PersonColor, def.displayName.c_str(), PersonColor);
        }
    for (const TownPortal& p : sim.townPortals())
        if (p.region == region.index) mark(p.position, 3, {60, 120, 255}, nullptr, {});
    for (const Portal& p : sim.world().portals())
        if (p.region == region.index) mark(p.position, 3, p.sealed ? Rgb{80, 80, 80} : toRgb(p.color), p.label.c_str(), {220, 210, 190});

    if (region.kind == RegionKind::Hub) {
        constexpr int Parts = 32;
        gte::ScreenPoint before{};
        for (int i = 0; i <= Parts; i++) {
            const Direction d = directions.of(static_cast<Angle16>(i * 65536 / Parts));
            const gte::ScreenPoint p = place(region.ringCenter.x + (region.ringRadius * d.x >> 12), region.ringCenter.y + (region.ringRadius * d.y >> 12));
            if (i > 0) screen.line(before, p, WallColor);
            before = p;
        }
        return;
    }
    const int size = region.layout.cellSize;
    for (const Wall& w : walls_) screen.line(place(w.x0 * size, w.y0 * size), place(w.x1 * size, w.y1 * size), WallColor);
}

} // namespace psx
