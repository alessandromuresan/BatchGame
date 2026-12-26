#include "scenery.hpp"

#include <algorithm>
#include <cstdlib>

#include "bg/fixed.hpp"
#include "camera.hpp"
#include "directions.hpp"
#include "effects.hpp"
#include "runtime.hpp"

namespace psx {

using andesite::Point;
using andesite::Prop;
using andesite::PropKind;
using andesite::RegionKind;

namespace {

constexpr int WallThickness = 100;
constexpr int TexelsPerPiece = 64;

int floorDiv(int a, int b) { return a >= 0 ? a / b : -((b - 1 - a) / b); }

/// Always the same for the same place.
uint32_t scramble(uint32_t v) {
    v = (v ^ (v >> 15)) * 0x2C1B3C6Du;
    return (v ^ (v >> 12)) * 0x297A2D39u >> 8;
}

gte::Vertex vertex(int x, int y, int up) { return {static_cast<int16_t>(x), static_cast<int16_t>(y), static_cast<int16_t>(up), 0}; }

} // namespace

Rgb toRgb(const andesite::Color& c) {
    auto part = [](const andesite::Num& v) {
        return static_cast<uint8_t>(std::clamp<int64_t>(static_cast<int64_t>(bg::isqrt64(static_cast<uint64_t>(std::max<int64_t>(0, v.num) * 65025 / v.den))), 0, 255));
    };
    return {part(c.r), part(c.g), part(c.b)};
}

void Scenery::load(const void* models) {
    file_ = model::File(models);
    if (!file_.valid() || file_.header().models != scenery::Models) halt("BAD SCENERY FILE");
}

bool Scenery::visible(int x, int y, int size) {
    const int ahead = (x + y) * 181 >> 8, right = (y - x) * 181 >> 8;
    return ahead > -950 - size && ahead < 820 + size && std::abs(right) < 720 + size + (ahead * 61 >> 8);
}

// ---- light ----

void Scenery::addLamp(Point at, Shine shine, int radius) {
    const int x = at.x - center_.x, y = at.y - center_.y;
    if (lampCount_ == MaxLamps || !visible(x, y, radius)) return;
    const int reach = radius * radius >> 8;
    lamps_[lampCount_++] = {x, y, shine, reach, 4096 * 4096 / reach};
}

Scenery::Shine Scenery::shineAt(int x, int y) const {
    Shine s = ambient_;
    for (int i = 0; i < lampCount_; i++) {
        const Lamp& l = lamps_[i];
        const int dx = x - l.x, dy = y - l.y;
        const int far = (dx * dx + dy * dy) >> 8;
        if (far >= l.reach) continue;
        int near = 4096 - (far * l.perReach >> 12);
        near = near * near >> 12;
        s.r += l.shine.r * near >> 12;
        s.g += l.shine.g * near >> 12;
        s.b += l.shine.b * near >> 12;
    }
    return s;
}

uint32_t Scenery::tint(Rgb color, const Shine& s) {
    auto part = [](int c, int by) { return static_cast<uint32_t>(std::min(255, c * by >> 12)); };
    return part(color.r, s.r) | part(color.g, s.g) << 8 | part(color.b, s.b) << 16;
}

// ---- the frame ----

void Scenery::begin(const andesite::Region& region, Point center, uint32_t time) {
    if (region_ != &region) {
        region_ = &region;
        floorColor_ = toRgb(region.theme.floorColor);
        wallColor_ = toRgb(region.theme.wallColor);
        stoneColor_ = toRgb(region.theme.obstacleColor);
        accent_ = toRgb(region.theme.accentColor);
        // FogDensity 0.04 is the usual one.
        const auto density = static_cast<int>(region.theme.fogDensity.num * 1000 / region.theme.fogDensity.den);
        fogColor_ = toRgb(region.theme.fogColor).shaded(std::min(200, density * 100 / 40));
    }
    center_ = center;
    time_ = time;
    gateCount_ = lampCount_ = 0;
    // Moonlight outdoors; dungeons have only the hero's light and the torches.
    ambient_ = region.kind == RegionKind::Dungeon ? Shine{1500, 1500, 1700} : Shine{1900, 2000, 2500};
    addLamp(center, {3900, 3700, 3300}, 1150);
    if (region.kind == RegionKind::Hub) addLamp(region.ringCenter, {1300, 1000, 500}, 2400);
}

void Scenery::addPortal(Point at, const andesite::Color& color, bool sealed) {
    if (gateCount_ == MaxGates || !visible(at.x - center_.x, at.y - center_.y, 700)) return;
    const Rgb c = sealed ? Rgb{36, 36, 40} : toRgb(color);
    gates_[gateCount_++] = {at, c, sealed};
    if (!sealed) addLamp(at, {c.r * 16, c.g * 16, c.b * 16}, 700);
}

void Scenery::draw(Screen& screen) {
    for (const Point t : region_->layout.torches) {
        const int flicker = 3400 + static_cast<int>(scramble(static_cast<uint32_t>(t.x * 31 + t.y) + time_ / 5) & 511);
        addLamp(t, {accent_.r * flicker >> 8, accent_.g * flicker >> 8, accent_.b * flicker >> 8}, 800);
    }
    screen.setBackground(fogColor_.shaded(45));
    screen.haze(fogColor_.shaded(70));
    setWorldCamera();
    projectCorners();
    if (region_->kind == RegionKind::Hub) hub(screen);
    else grid(screen);
    props(screen);
}

// ---- floors and walls ----

void Scenery::projectCorners() {
    left_ = floorDiv(center_.x - Sight, Piece);
    top_ = floorDiv(center_.y - Sight, Piece);
    for (int y = 0; y < Across; y++) {
        constexpr int Count = (Across + 2) / 3 * 3; // the GTE takes three at a time
        gte::Vertex v[Count];
        gte::ScreenPoint at[Count];
        uint16_t depth[Count];
        for (int x = 0; x < Count; x++) v[x] = vertex((left_ + std::min(x, Across - 1)) * Piece - center_.x, (top_ + y) * Piece - center_.y, 0);
        for (int x = 0; x < Across; x += 3) gte::projectTriple(v + x, at + x, depth + x);
        for (int x = 0; x < Across; x++) {
            Corner& c = corners_[y][x];
            c.at = at[x];
            c.depth = depth[x];
            c.lit = false;
        }
    }
}

const Scenery::Corner& Scenery::corner(int x, int y) {
    Corner& c = corners_[y - top_][x - left_];
    if (!c.lit) { // only those that are needed
        c.lit = true;
        c.shine = shineAt(x * Piece - center_.x, y * Piece - center_.y);
    }
    return c;
}

void Scenery::floor(Screen& screen, int x, int y) {
    if (!visible(x * Piece + Piece / 2 - center_.x, y * Piece + Piece / 2 - center_.y, Piece * 3 / 4)) return;
    const Corner &a = corner(x, y), &b = corner(x + 1, y), &c = corner(x, y + 1), &d = corner(x + 1, y + 1);
    // Two by two pieces make up a texture.
    const bool paved = region_->kind != RegionKind::Outdoor;
    const auto u = static_cast<uint8_t>((x & 1) * TexelsPerPiece), v = static_cast<uint8_t>((y & 1) * TexelsPerPiece + (paved ? 0 : 128));
    const auto u1 = static_cast<uint8_t>(u + TexelsPerPiece - 1), v1 = static_cast<uint8_t>(v + TexelsPerPiece - 1);
    screen.textured({a.at, tint(floorColor_, a.shine), u, v}, {b.at, tint(floorColor_, b.shine), u1, v}, {c.at, tint(floorColor_, c.shine), u, v1},
                    {d.at, tint(floorColor_, d.shine), u1, v1}, Screen::Ground);
}

int Scenery::wallHeight(int x, int y) const {
    if (region_->kind == RegionKind::Dungeon) return 300;
    return 250 + static_cast<int>(scramble(static_cast<uint32_t>(x * 7919 + y * 104729)) % 200);
}

void Scenery::wall(Screen& screen, int ax, int ay, int bx, int by, int outX, int outY) {
    if (!visible((ax + bx) * Piece / 2 - center_.x, (ay + by) * Piece / 2 - center_.y, Piece / 2 + 150)) return;
    const Corner &a = corner(ax, ay), &b = corner(bx, by);
    const int x0 = ax * Piece - center_.x, y0 = ay * Piece - center_.y, x1 = bx * Piece - center_.x, y1 = by * Piece - center_.y;
    const int ha = wallHeight(ax, ay), hb = wallHeight(bx, by);
    const gte::Vertex v[6] = {vertex(x0, y0, ha), vertex(x1, y1, hb), vertex(x0 + outX, y0 + outY, ha), vertex(x1 + outX, y1 + outY, hb), {}, {}};
    gte::ScreenPoint p[6];
    gte::project3(v, p);
    gte::project3(v + 3, p + 3);
    // By its farther end: whatever stands before a wall is nearer than that.
    const int depth = std::max(a.depth, b.depth);
    const uint8_t base = region_->kind == RegionKind::Dungeon ? 127 : 255;
    auto up = [&](int height) { return static_cast<uint8_t>(base - height * TexelsPerPiece / Piece); };
    const auto u = static_cast<uint8_t>(128 + ((ax + ay) & 1) * TexelsPerPiece), u1 = static_cast<uint8_t>(u + TexelsPerPiece - 1);
    const uint32_t ca = tint(wallColor_, a.shine), cb = tint(wallColor_, b.shine);
    // Darker towards the top, so that its rim stands out.
    auto dim = [](uint32_t c) { return (c >> 1 & 0x7F7F7F) + (c >> 2 & 0x3F3F3F); };
    screen.textured({p[0], dim(ca), u, up(ha)}, {p[1], dim(cb), u1, up(hb)}, {a.at, ca, u, base}, {b.at, cb, u1, base}, depth);
    const auto rim = static_cast<uint8_t>(base - 13);
    screen.textured({p[2], dim(ca), u, rim}, {p[3], dim(cb), u1, rim}, {p[0], ca, u, base}, {p[1], cb, u1, base}, depth);
}

void Scenery::kerb(Screen& screen, int ax, int ay, int bx, int by, int outX, int outY) {
    if (!visible((ax + bx) * Piece / 2 - center_.x, (ay + by) * Piece / 2 - center_.y, Piece / 2)) return;
    const Corner &a = corner(ax, ay), &b = corner(bx, by);
    const gte::Vertex v[3] = {vertex(ax * Piece - center_.x + outX, ay * Piece - center_.y + outY, 0), vertex(bx * Piece - center_.x + outX, by * Piece - center_.y + outY, 0), {}};
    gte::ScreenPoint p[3];
    gte::project3(v, p);
    const uint8_t base = region_->kind == RegionKind::Dungeon ? 127 : 255;
    const auto u = static_cast<uint8_t>(128 + ((ax + ay) & 1) * TexelsPerPiece), u1 = static_cast<uint8_t>(u + TexelsPerPiece - 1), rim = static_cast<uint8_t>(base - 13);
    screen.textured({a.at, tint(wallColor_, a.shine), u, rim}, {b.at, tint(wallColor_, b.shine), u1, rim}, {p[0], 0x101010, u, base}, {p[1], 0x101010, u1, base}, Screen::OnGround);
}

void Scenery::grid(Screen& screen) {
    const auto& cells = region_->layout.grid;
    const int pieces = std::max(1, region_->layout.cellSize / Piece); // a cell's side
    auto open = [&](int x, int y) { return cells.isOpen(floorDiv(x, pieces), floorDiv(y, pieces)); };
    for (int y = top_; y < top_ + Across - 1; y++)
        for (int x = left_; x < left_ + Across - 1; x++) {
            if (!open(x, y)) continue;
            floor(screen, x, y);
            if (!open(x + 1, y)) wall(screen, x + 1, y, x + 1, y + 1, WallThickness, 0);
            if (!open(x, y + 1)) wall(screen, x, y + 1, x + 1, y + 1, 0, WallThickness);
            if (!open(x - 1, y)) kerb(screen, x, y, x, y + 1, -WallThickness, 0);
            if (!open(x, y - 1)) kerb(screen, x, y, x + 1, y, 0, -WallThickness);
        }
}

void Scenery::hub(Screen& screen) {
    const int width = region_->width / Piece, height = region_->height / Piece;
    for (int y = std::max(0, top_); y < std::min(height, top_ + Across - 1); y++)
        for (int x = std::max(0, left_); x < std::min(width, left_ + Across - 1); x++) floor(screen, x, y);
    ringWall(screen);
}

void Scenery::ringWall(Screen& screen) {
    constexpr int Segments = 48;
    const Point middle{region_->ringCenter.x - center_.x, region_->ringCenter.y - center_.y};
    for (int i = 0; i < Segments; i++) {
        const Direction a = directions.of(static_cast<andesite::Angle16>(i * 65536 / Segments)), b = directions.of(static_cast<andesite::Angle16>((i + 1) * 65536 / Segments));
        auto at = [&](const Direction& d, int out, int up) {
            const int r = region_->ringRadius + out;
            return vertex(middle.x + (r * d.x >> 12), middle.y + (r * d.y >> 12), up);
        };
        const gte::Vertex foot = at(a, 0, 0);
        if (!visible(foot.x, foot.y, 500)) continue;
        const int height = a.x + a.y + b.x + b.y > 0 ? 300 : 0; // the near side would hide the hero
        const gte::Vertex v[6] = {foot, at(b, 0, 0), at(a, 0, height), at(b, 0, height), at(a, WallThickness, height), at(b, WallThickness, height)};
        gte::ScreenPoint p[6];
        uint16_t depth[6];
        gte::projectTriple(v, p, depth);
        gte::projectTriple(v + 3, p + 3, depth + 3);
        const uint32_t ca = tint(wallColor_, shineAt(v[0].x, v[0].y)), cb = tint(wallColor_, shineAt(v[1].x, v[1].y));
        const auto u = static_cast<uint8_t>(128 + (i & 1) * TexelsPerPiece), u1 = static_cast<uint8_t>(u + TexelsPerPiece - 1);
        const int behind = height > 0 ? std::max(depth[0], depth[1]) : Screen::OnGround;
        if (height > 0) screen.textured({p[2], ca, u, 89}, {p[3], cb, u1, 89}, {p[0], ca, u, 127}, {p[1], cb, u1, 127}, behind);
        screen.textured({p[4], ca, u, 114}, {p[5], cb, u1, 114}, {p[2], ca, u, 127}, {p[3], cb, u1, 127}, behind);
    }
}

// ---- props ----

void Scenery::model(Screen& screen, scenery::Model which, Point at, int dirX, int dirY, int size, int stretch, Rgb glow) {
    const int x = at.x - center_.x, y = at.y - center_.y;
    const int turn[3][3] = {{dirY, 0, dirX}, {0, stretch, 0}, {-dirX, 0, dirY}};
    gte::Matrix m;
    int32_t light[3];
    for (int c = 0; c < 3; c++) {
        light[c] = c == 1 ? Light[1] : (turn[0][c] * Light[0] + turn[2][c] * Light[2]) >> 12;
        for (int r = 0; r < 3; r++)
            m.m[r][c] = ((Camera[r][0] * turn[0][c] + Camera[r][1] * turn[1][c] + Camera[r][2] * turn[2][c]) >> 12) * size >> 12 >> 2; // a quarter: UnitsPerWorldUnit
    }
    static_assert(model::UnitsPerWorldUnit == 4);
    gte::setCamera(m, (Camera[0][0] * x + Camera[0][2] * y) >> 12, (Camera[1][0] * x + Camera[1][2] * y) >> 12,
                   ((Camera[2][0] * x + Camera[2][2] * y) >> 12) + CameraDistance);
    gte::setLightDirection(light[0], light[1], light[2]);

    Shine s = shineAt(x, y);
    // Right beside a lamp everything would be white.
    s = {std::min(s.r, 5200), std::min(s.g, 5200), std::min(s.b, 5200)};
    const model::Entry& entry = *file_.model(which);
    const model::Group* g = file_.groups(entry);
    for (int i = 0; i < entry.count; i++, g = model::File::next(*g)) {
        const Rgb color = g->bone == scenery::Stone ? stoneColor_ : g->bone == scenery::Wall ? wallColor_ : g->bone == scenery::Glow ? glow : Rgb{128, 128, 128};
        if (g->bone == scenery::Glow) { // gives light instead of catching it
            gte::setLightColor(0, 0, 0);
            gte::setAmbient(color.r * 32, color.g * 32, color.b * 32);
        } else {
            // Two thirds from the lamp's side, the rest from everywhere.
            auto part = [](int c, int by, int of4096) { return (c * by >> 7) * of4096 >> 12; };
            gte::setLightColor(part(color.r, s.r, 2900), part(color.g, s.g, 2900), part(color.b, s.b, 2900));
            gte::setAmbient(part(color.r, s.r, 1600), part(color.g, s.g, 1600), part(color.b, s.b, 1600));
        }
        screen.group(*g, which == scenery::Sun);
    }
}

void Scenery::props(Screen& screen) {
    using namespace scenery;
    auto seen = [&](Point p, int size) { return visible(p.x - center_.x, p.y - center_.y, size); };
    // All shadows first, while the camera is the world's.
    for (const Prop& p : region_->layout.props) {
        const int size = p.kind == PropKind::Pillar || p.kind == PropKind::Boulder ? 130 : p.kind == PropKind::Rubble || p.kind == PropKind::Bones ? 0 : 80;
        if (size > 0 && seen(p.position, 150)) effects::shadow(screen, p.position.x - center_.x, p.position.y - center_.y, size * p.scalePercent / 100, 44);
    }
    if (region_->kind == RegionKind::Hub) {
        if (seen(region_->ringCenter, 700)) model(screen, Sun, region_->ringCenter, 4096, 0);
        for (const andesite::Circle& b : region_->blockers)
            if (b.radius == 30 && seen(b.center, 120)) model(screen, Post, b.center, 4096, 0);
    }
    for (const Prop& p : region_->layout.props) {
        const bool tall = p.kind == PropKind::Pillar || p.kind == PropKind::DeadTree || p.kind == PropKind::Column;
        if (!seen(p.position, tall ? 300 : 100)) continue;
        const uint32_t dice = scramble(static_cast<uint32_t>(p.position.x * 7919 + p.position.y));
        Model which = Pillar;
        switch (p.kind) {
        case PropKind::Pillar: which = Pillar; break;
        case PropKind::Urn: which = Urn; break;
        case PropKind::Crate: which = p.scalePercent > 105 ? CrateStack : Crate; break;
        case PropKind::Rubble: which = static_cast<Model>(Rubble0 + dice % 3); break;
        case PropKind::Bones: which = static_cast<Model>(Bones0 + dice % 2); break;
        case PropKind::Boulder: which = p.scalePercent > 110 ? BoulderPair : Boulder; break;
        case PropKind::DeadTree: which = static_cast<Model>(DeadTree0 + dice % 2); break;
        case PropKind::Column: which = static_cast<Model>(Column0 + dice % 3); break;
        }
        const Direction dir = directions.of(static_cast<andesite::Angle16>(p.yawDegrees * 65536 / 360));
        // A pillar holds up the ceiling whatever its width.
        const int size = p.scalePercent * 4096 / 100;
        model(screen, which, p.position, dir.x, dir.y, size, which == Pillar ? 4096 * 100 / std::max(1, p.scalePercent) : 4096);
    }
    for (const Point t : region_->layout.torches) {
        if (!seen(t, 180)) continue;
        model(screen, Torch, t, 4096, 0);
        const uint32_t dice = scramble(static_cast<uint32_t>(t.x * 31 + t.y) + time_ / 4);
        const Direction dir = directions.of(static_cast<andesite::Angle16>(dice * 97));
        model(screen, Flame, t, dir.x, dir.y, 4096, 3900 + static_cast<int>(dice >> 8 & 511), accent_);
    }
    for (int i = 0; i < gateCount_; i++)
        if (seen(gates_[i].at, 250)) portal(screen, gates_[i]);
}

void Scenery::portal(Screen& screen, const Gate& gate) {
    // The veil: an oval facing the camera, with waves of light turning in it.
    setWorldCamera();
    constexpr int Rim = 12;
    const int x = gate.at.x - center_.x, y = gate.at.y - center_.y;
    gte::Vertex v[15];
    gte::ScreenPoint p[15];
    uint16_t depth[15];
    v[0] = vertex(x, y, 135);
    for (int i = 0; i < Rim; i++) {
        const Direction d = directions.of(static_cast<andesite::Angle16>(i * 65536 / Rim));
        const int across = 96 * d.x >> 12; // along the screen's x axis: (-1, 1)
        v[1 + i] = vertex(x - (across * 181 >> 8), y + (across * 181 >> 8), 135 + (132 * d.y >> 12));
    }
    v[13] = v[14] = v[0];
    for (int i = 0; i < 15; i += 3) gte::projectTriple(v + i, p + i, depth + i);
    auto level = [&](int by) { return tint(gate.color, {by, by, by}); };
    uint32_t rim[Rim];
    for (int i = 0; i < Rim; i++) {
        const int wave = gate.sealed ? 0 : directions.of(static_cast<andesite::Angle16>(i * 2 * 65536 / Rim - time_ * 700)).x;
        rim[i] = level(2700 + wave / 3);
    }
    const uint32_t middle = level(gate.sealed ? 1500 : 6200 + directions.of(static_cast<andesite::Angle16>(time_ * 500)).x / 4);
    for (int i = 0; i < Rim; i++) {
        const int j = (i + 1) % Rim;
        screen.blended({p[0], p[1 + i], p[1 + j]}, {middle, rim[i], rim[j]}, depth[0]);
    }
    model(screen, scenery::Gate, gate.at, -2896, -2896);
}

} // namespace psx
