#include "effects.hpp"

#include <algorithm>
#include <cstdlib>

#include "directions.hpp"
#include "scenery.hpp"

namespace psx::effects {

namespace {

constexpr int Flight = 90; // projectiles' height

gte::Vertex vertex(int x, int y, int up) { return {static_cast<int16_t>(x), static_cast<int16_t>(y), static_cast<int16_t>(up), 0}; }

/// 4096 = as it is; brighter turns towards white.
uint32_t lit(Rgb c, int by) {
    auto part = [by](int v) { return static_cast<uint32_t>(std::min(255, v * by >> 12)); };
    return part(c.r) | part(c.g) << 8 | part(c.b) << 16;
}

Direction around(int i, int of) { return directions.of(static_cast<andesite::Angle16>(i * 65536 / of)); }

/// A ball of light: brightest in its middle, nothing at its edge. `radius` in pixels.
void ball(Screen& screen, const gte::ScreenPoint& at, int radius, uint32_t color, int depth) {
    gte::ScreenPoint rim[8];
    for (int i = 0; i < 8; i++) {
        const Direction d = around(i, 8);
        rim[i] = {static_cast<int16_t>(at.x + (radius * d.x >> 12)), static_cast<int16_t>(at.y + (radius * d.y >> 12))};
    }
    for (int i = 0; i < 8; i += 2) screen.glow({rim[i], at, rim[i + 1], rim[(i + 2) & 7]}, {0, color, 0, 0}, depth);
}

/// The same lying on the ground, `radius` in world units.
void pool(Screen& screen, int x, int y, int radius, uint32_t color) {
    gte::Vertex v[9];
    gte::ScreenPoint p[9];
    for (int i = 0; i < 8; i++) {
        const Direction d = around(i, 8);
        v[i] = vertex(x + (radius * d.x >> 12), y + (radius * d.y >> 12), 0);
    }
    v[8] = vertex(x, y, 0);
    for (int i = 0; i < 9; i += 3) gte::project3(v + i, p + i);
    for (int i = 0; i < 8; i += 2) screen.glow({p[i], p[8], p[i + 1], p[(i + 2) & 7]}, {0, color, 0, 0}, Screen::GlowOnGround);
}

/// World units to pixels at a depth.
int pixels(int size, int depth) { return size * 386 / std::max(1, depth); }

} // namespace

void shadow(Screen& screen, int x, int y, int radius, int strength) {
    // The hero carries the light, so it falls away from the hero.
    const int far = std::max(1, std::max(std::abs(x), std::abs(y))), away = std::min(radius * 3 / 4, far / 8);
    x += x * away / far;
    y += y * away / far;
    constexpr int Rim = 6;
    gte::Vertex v[9] = {};
    gte::ScreenPoint p[9];
    for (int i = 0; i < Rim; i++) {
        const Direction d = around(i, Rim);
        v[i] = vertex(x + (radius * d.x >> 12), y + (radius * d.y >> 12), 0);
    }
    v[Rim] = vertex(x, y, 0);
    for (int i = 0; i < 9; i += 3) gte::project3(v + i, p + i);
    const auto dark = static_cast<uint32_t>(strength) * 0x010101u;
    for (int i = 0; i < Rim; i += 2) screen.shadow({p[i], p[Rim], p[i + 1], p[(i + 2) % Rim]}, {0, dark, 0, 0});
}

void bolt(Screen& screen, int x, int y, int tailX, int tailY, Rgb color, uint32_t time) {
    pool(screen, x, y, 130, lit(color, 1800));
    gte::ScreenPoint head, tail;
    const int depth = gte::project(vertex(x, y, Flight), &head);
    if (depth < 200 || gte::project(vertex(x - tailX, y - tailY, Flight), &tail) < 200) return;
    const int near = depth - 40; // in front of whoever it hits

    // The tail tapers from the ball's width to nothing.
    const int dx = head.x - tail.x, dy = head.y - tail.y;
    const int length = std::max(std::abs(dx), std::abs(dy)) + std::min(std::abs(dx), std::abs(dy)) * 3 / 8;
    const int width = pixels(20, depth);
    if (length > 0) {
        const auto sideX = static_cast<int16_t>(-dy * width / length), sideY = static_cast<int16_t>(dx * width / length);
        const gte::ScreenPoint left{static_cast<int16_t>(head.x + sideX), static_cast<int16_t>(head.y + sideY)};
        const gte::ScreenPoint right{static_cast<int16_t>(head.x - sideX), static_cast<int16_t>(head.y - sideY)};
        screen.glow({left, head, tail, right}, {0, lit(color, 4096), 0, 0}, near);
    }
    const int flicker = (time & 2) != 0 ? 6 : 0;
    ball(screen, head, pixels(52 + flicker, depth), lit(color, 3600), near);
    ball(screen, head, pixels(26, depth), 0xE0E0E0, near);
}

void burst(Screen& screen, int x, int y, int radius, int age, Rgb color) {
    constexpr int Parts = 16;
    const int reach = radius * (1024 + (age * 3 >> 2)) >> 12, inner = reach * 5 / 8;
    const int height = 20 + std::min(radius, 300) * (4096 - age) / 4096 / 4;
    const int fade = 4096 - (age * 13 >> 4);
    gte::Vertex v[3 * Parts]; // by threes: inside, the wave's foot, its top
    gte::ScreenPoint p[3 * Parts];
    uint16_t depth[3 * Parts];
    for (int i = 0; i < Parts; i++) {
        const Direction d = around(i, Parts);
        const int ex = x + (reach * d.x >> 12), ey = y + (reach * d.y >> 12);
        v[3 * i] = vertex(x + (inner * d.x >> 12), y + (inner * d.y >> 12), 0);
        v[3 * i + 1] = vertex(ex, ey, 0);
        v[3 * i + 2] = vertex(ex, ey, height);
        gte::projectTriple(v + 3 * i, p + 3 * i, depth + 3 * i);
    }
    const uint32_t bright = lit(color, fade), dim = lit(color, fade >> 1);
    for (int i = 0; i < Parts; i++) {
        const int a = 3 * i, b = 3 * ((i + 1) % Parts);
        screen.glow({p[a], p[b], p[a + 1], p[b + 1]}, {0, 0, dim, dim}, Screen::GlowOnGround);
        screen.glow({p[a + 1], p[b + 1], p[a + 2], p[b + 2]}, {bright, bright, 0, 0}, (depth[a + 1] + depth[b + 1]) / 2);
    }
}

void impact(Screen& screen, int x, int y, int radius, int age, Rgb color, uint32_t seed) {
    gte::ScreenPoint at;
    const int depth = gte::project(vertex(x, y, Flight), &at);
    if (depth < 200) return;
    const int left = 4096 - age, near = depth - 60;
    pool(screen, x, y, radius * 4, lit(color, left >> 1));
    ball(screen, at, pixels(radius * (5000 + age) >> 11, depth), lit(color, left), near);
    ball(screen, at, pixels(radius * left >> 12, depth), lit({255, 255, 255}, left), near);
    const int from = pixels(radius * age >> 11, depth), to = from + pixels(radius * left >> 12, depth) + 2;
    for (uint32_t i = 0; i < 6; i++) {
        const Direction d = directions.of(static_cast<andesite::Angle16>(i * 10923 + (seed * 7919 + i * i * 2741) % 8000));
        auto out = [&](int far) { return gte::ScreenPoint{static_cast<int16_t>(at.x + (far * d.x >> 12)), static_cast<int16_t>(at.y + (far * d.y >> 12))}; };
        screen.glowLine(out(from), out(to), 0, lit(color, left + 2048), near);
    }
}

void lane(Screen& screen, int x, int y, int dirX, int dirY, int length, int width, int age) {
    constexpr int Step = 160;
    // About two beats a second at first and five at the end, as on the PC; in 1/65536 turns.
    const Direction beat = directions.of(static_cast<andesite::Angle16>(age * 40 + (age * age >> 12) * 30));
    const int pulse = 2250 + (beat.x * 1840 >> 12);
    const Rgb red{255, 14, 6};
    const uint32_t body = lit(red, 900 + (pulse * 3 >> 3)), filled = lit(red, 1900 + (pulse >> 1)), edge = lit({255, 60, 24}, 2400 + (pulse >> 1));
    const int half = width / 2, rim = half - 14, sideX = -dirY, sideY = dirX;
    const int front = length * age >> 12; // how far it has filled up
    gte::ScreenPoint last[4];
    uint32_t lastBody = 0;
    for (int along = 0;; along = std::min(along + Step, length)) {
        const int cx = x + (along * dirX >> 12), cy = y + (along * dirY >> 12);
        gte::Vertex v[6];
        gte::ScreenPoint p[6];
        const int across[4] = {-half, -rim, rim, half};
        for (int i = 0; i < 4; i++) v[i] = vertex(cx + (across[i] * sideX >> 12), cy + (across[i] * sideY >> 12), 0);
        v[4] = v[5] = v[3];
        gte::project3(v, p);
        gte::project3(v + 3, p + 3);
        const uint32_t now = along <= front ? filled : body;
        if (along > 0 && Scenery::visible(cx - (dirX * Step >> 13), cy - (dirY * Step >> 13), Step + half)) {
            screen.glow({last[1], last[2], p[1], p[2]}, {lastBody, lastBody, now, now}, Screen::GlowOnGround);
            screen.glow({last[0], last[1], p[0], p[1]}, {edge, edge, edge, edge}, Screen::GlowOnGround);
            screen.glow({last[2], last[3], p[2], p[3]}, {edge, edge, edge, edge}, Screen::GlowOnGround);
        }
        for (int i = 0; i < 4; i++) last[i] = p[i];
        lastBody = now;
        if (along >= length) break;
    }
}

} // namespace psx::effects
