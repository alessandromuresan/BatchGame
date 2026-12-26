#include "screen.hpp"

namespace psx {

void Screen::open() {
    ResetGraph(0);
    SetVideoMode(MODE_NTSC); // 60 frames a second, the simulation's tick rate, on any console
    for (int i = 0; i < 2; i++) {
        Buffer& b = buffers_[i];
        SetDefDispEnv(&b.display, 0, i == 0 ? 0 : Height, Width, Height);
        SetDefDrawEnv(&b.draw, 0, i == 0 ? Height : 0, Width, Height);
        setRGB0(&b.draw, 8, 8, 16);
        b.draw.isbg = 1;
    }
    FntLoad(960, 0);
    gte::enable();
    gte::setScreen(Width / 2, Height / 2, 386); // 45 degrees across
    current_ = 0;
    beginFrame();
}

void Screen::beginFrame() {
    ClearOTagR(buffers_[current_].order, Depths);
    next_ = buffers_[current_].primitives;
    skipped_ = 0;
}

void Screen::endFrame() {
    DrawSync(0);
    VSync(0);
    Buffer& b = buffers_[current_];
    PutDispEnv(&b.display);
    DrawOTagEnv(&b.order[Depths - 1], &b.draw);
    SetDispMask(1);
    current_ ^= 1;
}

void Screen::quad(const gte::ScreenPoint& a, const gte::ScreenPoint& b, const gte::ScreenPoint& c, const gte::ScreenPoint& d, Rgb color, int slot) {
    // Entirely off one side (the GPU would clip it, after we paid for it).
    if (a.x < 0 && b.x < 0 && c.x < 0 && d.x < 0) return;
    if (a.y < 0 && b.y < 0 && c.y < 0 && d.y < 0) return;
    if (a.x >= Width && b.x >= Width && c.x >= Width && d.x >= Width) return;
    if (a.y >= Height && b.y >= Height && c.y >= Height && d.y >= Height) return;
    POLY_F4* p = allocate<POLY_F4>();
    if (p == nullptr) return;
    setPolyF4(p);
    setRGB0(p, color.r, color.g, color.b);
    setXY4(p, a.x, a.y, b.x, b.y, c.x, c.y, d.x, d.y);
    addPrim(&buffers_[current_].order[slot], p);
}

void Screen::ground(int x0, int y0, int x1, int y1, Rgb color) {
    auto s = [](int v) { return static_cast<int16_t>(v); };
    const gte::Vertex v[4] = {{s(x0), s(y0), 0, 0}, {s(x1), s(y0), 0, 0}, {s(x0), s(y1), 0, 0}, {s(x1), s(y1), 0, 0}};
    gte::ScreenPoint p[4];
    gte::project3(v, p);
    if (gte::project(v[3], &p[3]) == 0) return;
    quad(p[0], p[1], p[2], p[3], color, Depths - 1);
}

void Screen::box(int x, int y, int bottom, int halfX, int halfY, int height, Rgb color, int dirX, int dirY) {
    auto s = [](int v) { return static_cast<int16_t>(v); };
    const int ax = halfX * dirX >> 12, ay = halfX * dirY >> 12;  // half its x axis
    const int bx = -halfY * dirY >> 12, by = halfY * dirX >> 12; // half its y axis
    gte::Vertex v[9];
    for (int i = 0; i < 4; i++) { // corners in a circle, bottom then top
        const int along = i == 1 || i == 2 ? 1 : -1, across = i >= 2 ? 1 : -1;
        v[i] = {s(x + along * ax + across * bx), s(y + along * ay + across * by), s(bottom), 0};
        v[i + 4] = {v[i].x, v[i].y, s(bottom + height), 0};
    }
    v[8] = {s(x), s(y), s(bottom), 0};
    gte::ScreenPoint p[9];
    gte::project3(v, p);
    gte::project3(v + 3, p + 3);
    gte::project3(v + 6, p + 6);
    gte::ScreenPoint foot;
    const int32_t depth = gte::project(v[8], &foot);
    if (depth < 64) return;
    const int slot = depth / 4 < Depths - 2 ? depth / 4 : Depths - 2;
    for (int i = 0; i < 4; i++) {
        const int j = (i + 1) & 3;
        // Sides facing away from the camera wind the other way on the screen.
        const int area = (p[j].x - p[i].x) * (p[i + 4].y - p[i].y) - (p[j].y - p[i].y) * (p[i + 4].x - p[i].x);
        if (area <= 0) continue;
        quad(p[i], p[j], p[i + 4], p[j + 4], color.shaded((i & 1) == 0 ? 75 : 50), slot);
    }
    quad(p[4], p[5], p[7], p[6], color, slot);
}

void Screen::text(int x, int y, const char* s) {
    // One sprite per character, plus the texture page.
    size_t length = 0;
    while (s[length] != '\0') length++;
    if (bytesUsed() + (length + 1) * sizeof(SPRT) > PrimitiveBytes) {
        skipped_++;
        return;
    }
    next_ = static_cast<uint8_t*>(FntSort(buffers_[current_].order, next_, x, y, s));
}

void Screen::bar(int x, int y, int width, int height, Rgb color) {
    TILE* t = allocate<TILE>();
    if (t == nullptr) return;
    setTile(t);
    setRGB0(t, color.r, color.g, color.b);
    setXY0(t, x, y);
    setWH(t, width, height);
    addPrim(buffers_[current_].order, t);
}

} // namespace psx
