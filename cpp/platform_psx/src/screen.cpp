#include "screen.hpp"

#include "runtime.hpp"

namespace psx {

namespace {

/// Video memory right of the two frames: the textures' page and, below it, their colours.
/// How the GPU mixes what is half-transparent. It goes by the last textured primitive: the floor's.
constexpr int Additive = 1, Subtractive = 2;
constexpr int PageX = 640, PageY = 0, ColorsX = 640, ColorsY = 256;
constexpr int FontX = 704, FontY = 0; // its colours are in the same row as the textures'

/// 1 KB of memory inside the CPU: as fast as a register, almost.
struct FastMemory {
    gte::ScreenPoint points[126];
    uint16_t depths[126];
};
static_assert(sizeof(FastMemory) <= 1024);
FastMemory& fast() { return *reinterpret_cast<FastMemory*>(0x1F800000); }

} // namespace

namespace {
Stopwatch gpuWatch;
volatile bool gpuBusy = false;
volatile uint32_t gpuLast = 0;
/// From an interrupt, when the GPU has nothing left to do.
void gpuDone() {
    if (!gpuBusy) return; // pictures being loaded
    gpuLast = gpuWatch.elapsed();
    gpuBusy = false;
}
} // namespace

uint32_t Screen::gpuTime() { return gpuLast; }

void Screen::open() {
    ResetGraph(0);
    DrawSyncCallback(gpuDone);
    SetVideoMode(MODE_NTSC); // 60 frames a second, the simulation's tick rate, on any console
    for (int i = 0; i < 2; i++) {
        Buffer& b = buffers_[i];
        SetDefDispEnv(&b.display, 0, i == 0 ? 0 : Height, Width, Height);
        SetDefDrawEnv(&b.draw, 0, i == 0 ? Height : 0, Width, Height);
        setRGB0(&b.draw, 8, 8, 16);
        b.draw.isbg = 1;
        b.draw.tpage = getTPage(0, Additive, PageX, PageY);
        b.draw.dtd = 1; // dithered: 15-bit colour shows its steps
    }
    gte::enable();
    gte::setScreen(Width / 2, Height / 2, 386); // 45 degrees across
    current_ = 0;
    beginFrame();
}

void Screen::beginFrame() {
    ClearOTagR(buffers_[current_].order, Depths);
    next_ = buffers_[current_].primitives;
    skipped_ = 0;
    blendMode(Additive, ShadowOnGround); // after the shadows: what comes first is drawn last
}

void Screen::endFrame() {
    blendMode(Subtractive, ShadowOnGround);
    DrawSync(0);
    VSync(0);
    Buffer& b = buffers_[current_];
    PutDispEnv(&b.display);
    gpuWatch.start();
    gpuBusy = true;
    DrawOTagEnv(&b.order[Depths - 1], &b.draw);
    SetDispMask(1);
    current_ ^= 1;
}

void Screen::loadTextures(const void* page) {
    const RECT pixels = {PageX, PageY, 64, 256}, colors = {ColorsX, ColorsY, 16, 1};
    const auto* words = static_cast<const uint32_t*>(page);
    LoadImage(&pixels, words);
    DrawSync(0);
    LoadImage(&colors, words + 64 * 256 / 2);
    DrawSync(0);
}

/// Entirely off one side: the GPU would clip it, after we paid for it.
bool Screen::outside(const gte::ScreenPoint& a, const gte::ScreenPoint& b, const gte::ScreenPoint& c, const gte::ScreenPoint& d) {
    return (a.x < 0 && b.x < 0 && c.x < 0 && d.x < 0) || (a.y < 0 && b.y < 0 && c.y < 0 && d.y < 0) ||
           (a.x >= Width && b.x >= Width && c.x >= Width && d.x >= Width) || (a.y >= Height && b.y >= Height && c.y >= Height && d.y >= Height);
}

void Screen::link(uint32_t* primitive, unsigned words, int depth) {
    uint32_t& slot = buffers_[current_].order[slotOf(depth)];
    primitive[0] = (slot & 0xFFFFFF) | words << 24;
    slot = (slot & 0xFF000000) | (reinterpret_cast<uint32_t>(primitive) & 0xFFFFFF);
}

void Screen::textured(const Corner& a, const Corner& b, const Corner& c, const Corner& d, int depth) {
    if (outside(a.at, b.at, c.at, d.at)) return;
    POLY_GT4* p = allocate<POLY_GT4>();
    if (p == nullptr) return;
    // As the words it is made of: colour, position, texel (with the colours' and the page's address) per corner.
    auto* w = reinterpret_cast<uint32_t*>(p);
    auto at = [](const Corner& k) { return *reinterpret_cast<const uint32_t*>(&k.at); };
    auto texel = [](const Corner& k) { return static_cast<uint32_t>(k.u) | static_cast<uint32_t>(k.v) << 8; };
    w[1] = a.color | 0x3C000000;
    w[2] = at(a);
    w[3] = texel(a) | static_cast<uint32_t>(getClut(ColorsX, ColorsY)) << 16;
    w[4] = b.color;
    w[5] = at(b);
    w[6] = texel(b) | static_cast<uint32_t>(getTPage(0, Additive, PageX, PageY)) << 16;
    w[7] = c.color;
    w[8] = at(c);
    w[9] = texel(c);
    w[10] = d.color;
    w[11] = at(d);
    w[12] = texel(d);
    link(w, 12, depth);
}

void Screen::blended(const gte::ScreenPoint (&at)[3], const uint32_t (&color)[3], int depth) {
    POLY_G3* p = allocate<POLY_G3>();
    if (p == nullptr) return;
    auto* w = reinterpret_cast<uint32_t*>(p);
    for (int i = 0; i < 3; i++) {
        w[1 + 2 * i] = color[i] | (i == 0 ? 0x30000000 : 0);
        w[2 + 2 * i] = *reinterpret_cast<const uint32_t*>(&at[i]);
    }
    link(w, 6, depth);
}

void Screen::glow(const gte::ScreenPoint (&at)[4], const uint32_t (&color)[4], int depth) {
    if (outside(at[0], at[1], at[2], at[3])) return;
    POLY_G4* p = allocate<POLY_G4>();
    if (p == nullptr) return;
    auto* w = reinterpret_cast<uint32_t*>(p);
    for (int i = 0; i < 4; i++) {
        w[1 + 2 * i] = color[i] | (i == 0 ? 0x3A000000 : 0);
        w[2 + 2 * i] = *reinterpret_cast<const uint32_t*>(&at[i]);
    }
    link(w, 8, depth);
}

void Screen::blendMode(int mode, int depth) {
    DR_TPAGE* p = allocate<DR_TPAGE>();
    if (p == nullptr) return;
    setDrawTPage(p, 0, 1, getTPage(0, mode, PageX, PageY));
    link(reinterpret_cast<uint32_t*>(p), 1, depth);
}

void Screen::shadow(const gte::ScreenPoint (&at)[4], const uint32_t (&color)[4]) { glow(at, color, ShadowOnGround); }

void Screen::haze(Rgb color) {
    const uint32_t top = static_cast<uint32_t>(color.r | color.g << 8 | color.b << 16);
    constexpr int16_t Right = Width, Middle = Height * 9 / 16;
    glow({{0, 0}, {Right, 0}, {0, Middle}, {Right, Middle}}, {top, top, 0, 0}, UnderOverlay);
}

void Screen::setBackground(Rgb color) { setRGB0(&buffers_[current_].draw, color.r, color.g, color.b); }

void Screen::glowLine(const gte::ScreenPoint& a, const gte::ScreenPoint& b, uint32_t colorA, uint32_t colorB, int depth) {
    if (outside(a, b, a, b)) return;
    LINE_G2* p = allocate<LINE_G2>();
    if (p == nullptr) return;
    auto* w = reinterpret_cast<uint32_t*>(p);
    w[1] = colorA | 0x52000000;
    w[2] = *reinterpret_cast<const uint32_t*>(&a);
    w[3] = colorB;
    w[4] = *reinterpret_cast<const uint32_t*>(&b);
    link(w, 4, depth);
}

void Screen::line(const gte::ScreenPoint& a, const gte::ScreenPoint& b, Rgb color, int depth) {
    if (outside(a, b, a, b)) return;
    LINE_F2* p = allocate<LINE_F2>();
    if (p == nullptr) return;
    auto* w = reinterpret_cast<uint32_t*>(p);
    w[1] = static_cast<uint32_t>(color.r | color.g << 8 | color.b << 16) | 0x40000000;
    w[2] = *reinterpret_cast<const uint32_t*>(&a);
    w[3] = *reinterpret_cast<const uint32_t*>(&b);
    link(w, 3, depth);
}

void Screen::quad(const gte::ScreenPoint& a, const gte::ScreenPoint& b, const gte::ScreenPoint& c, const gte::ScreenPoint& d, Rgb color, int slot) {
    if (outside(a, b, c, d)) return;
    POLY_F4* p = allocate<POLY_F4>();
    if (p == nullptr) return;
    setPolyF4(p);
    setRGB0(p, color.r, color.g, color.b);
    setXY4(p, a.x, a.y, b.x, b.y, c.x, c.y, d.x, d.y);
    addPrim(&buffers_[current_].order[slot], p);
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
    const int slot = slotOf(depth);
    for (int i = 0; i < 4; i++) {
        const int j = (i + 1) & 3;
        // Sides facing away from the camera wind the other way on the screen.
        const int area = (p[j].x - p[i].x) * (p[i + 4].y - p[i].y) - (p[j].y - p[i].y) * (p[i + 4].x - p[i].x);
        if (area <= 0) continue;
        quad(p[i], p[j], p[i + 4], p[j + 4], color.shaded((i & 1) == 0 ? 75 : 50), slot);
    }
    quad(p[4], p[5], p[7], p[6], color, slot);
}

void Screen::group(const model::Group& group, bool flat) {
    gte::ScreenPoint* const points = fast().points;
    uint16_t* const depths = fast().depths;
    const model::Vertex* v = model::File::vertices(group);
    for (int i = 0; i < group.vertexTriples; i++) gte::projectTriple(v + 3 * i, points + 3 * i, depths + 3 * i);
    if (bytesUsed() + group.faces * sizeof(POLY_F4) > PrimitiveBytes) {
        skipped_ += group.faces;
        return;
    }
    uint32_t* const order = buffers_[current_].order;
    const model::Face* f = model::File::faces(group);
    const model::Face* const end = f + group.faces;
    uint8_t* next = next_; // everything in registers: main memory is slow
    for (; f != end; f++) {
        const unsigned ia = f->corner[0], ib = f->corner[1], ic = f->corner[2], id = f->corner[3];
        // The zigzag's first three corners turn the same way as the face.
        if (gte::winding(points[ia], points[ib], points[ic]) >= 0) continue;
        // A triangle's last corner counts twice: close enough for sorting.
        const unsigned slot = flat ? Depths - 2 : static_cast<unsigned>(depths[ia] + depths[ib] + depths[ic] + depths[id]) >> 4;
        if (slot - 1 >= Depths - 2) continue;
        const bool quad = f->code == 0x28;
        // The primitive as the words it is made of: link, colour and command, corners.
        uint32_t* const p = reinterpret_cast<uint32_t*>(next);
        gte::shade(&f->nx, &f->r, p + 1);
        const uint32_t* const corner = reinterpret_cast<const uint32_t*>(points);
        p[2] = corner[ia];
        p[3] = corner[ib];
        p[4] = corner[ic];
        if (quad) p[5] = corner[id];
        p[0] = (order[slot] & 0xFFFFFF) | (quad ? 5u << 24 : 4u << 24);
        order[slot] = (order[slot] & 0xFF000000) | (reinterpret_cast<uint32_t>(p) & 0xFFFFFF);
        next += quad ? sizeof(POLY_F4) : sizeof(POLY_F3);
    }
    next_ = next;
}

void Screen::loadFont(const void* file) {
    font_ = static_cast<const font::File*>(file);
    const RECT pixels = {FontX, FontY, font::Width / 4, font::Height}, colors = {FontX, ColorsY, 16, 1};
    LoadImage(&pixels, reinterpret_cast<const uint32_t*>(font_->pixels));
    DrawSync(0);
    LoadImage(&colors, reinterpret_cast<const uint32_t*>(font_->colors));
    DrawSync(0);
}

int Screen::textWidth(const char* s) const {
    int width = 0;
    for (; *s != '\0'; s++) width += font_->advance[font::index(*s)];
    return width;
}

void Screen::text(int x, int y, const char* s, Rgb color, Align align, int scale) {
    if (align != Align::Left) x -= textWidth(s) * scale / (align == Align::Center ? 2 : 1);
    // The font's texture is multiplied by the colour, 128 = 1.
    const uint32_t tint = static_cast<uint32_t>(color.r >> 1) | static_cast<uint32_t>(color.g >> 1) << 8 | static_cast<uint32_t>(color.b >> 1) << 16;
    const uint32_t page = getTPage(0, Additive, FontX, FontY), clut = getClut(FontX, ColorsY);
    auto xy = [](int px, int py) { return (static_cast<uint32_t>(px) & 0xFFFF) | static_cast<uint32_t>(py) << 16; };
    for (; *s != '\0'; s++) {
        const int glyph = font::index(*s), advance = font_->advance[glyph];
        if (glyph != 0) { // not a space
            const uint32_t u = static_cast<uint32_t>(glyph % font::Columns * font::CellWidth), v = static_cast<uint32_t>(glyph / font::Columns * font::CellHeight);
            if (scale == 1) {
                SPRT* p = allocate<SPRT>();
                if (p == nullptr) return;
                auto* w = reinterpret_cast<uint32_t*>(p);
                w[1] = tint | 0x64000000;
                w[2] = xy(x, y);
                w[3] = u | v << 8 | clut << 16;
                w[4] = xy(advance, font::GlyphHeight); // the glyph, its shadow included
                link(w, 4, Overlay);
            } else {
                POLY_FT4* p = allocate<POLY_FT4>();
                if (p == nullptr) return;
                auto* w = reinterpret_cast<uint32_t*>(p);
                const int right = x + advance * scale, bottom = y + font::GlyphHeight * scale;
                const uint32_t u1 = u + static_cast<uint32_t>(advance), v1 = v + font::GlyphHeight;
                w[1] = tint | 0x2C000000;
                w[2] = xy(x, y);
                w[3] = u | v << 8 | clut << 16;
                w[4] = xy(right, y);
                w[5] = u1 | v << 8 | page << 16;
                w[6] = xy(x, bottom);
                w[7] = u | v1 << 8;
                w[8] = xy(right, bottom);
                w[9] = u1 | v1 << 8;
                link(w, 9, Overlay);
            }
        }
        x += advance * scale;
    }
    // Sprites do not say which texture page they are on. Added last, so it comes before them.
    DR_TPAGE* mode = allocate<DR_TPAGE>();
    if (mode == nullptr) return;
    auto* w = reinterpret_cast<uint32_t*>(mode);
    w[1] = 0xE1000000 | page | 1u << 9; // dithering stays on
    link(w, 1, Overlay);
}

void Screen::bar(int x, int y, int width, int height, Rgb color, int depth) {
    TILE* t = allocate<TILE>();
    if (t == nullptr) return;
    setTile(t);
    setRGB0(t, color.r, color.g, color.b);
    setXY0(t, x, y);
    setWH(t, width, height);
    link(reinterpret_cast<uint32_t*>(t), 3, depth);
}

void Screen::wash(uint8_t r, uint8_t g, uint8_t b) {
    TILE* t = allocate<TILE>();
    if (t == nullptr) return;
    setTile(t);
    setSemiTrans(t, 1);
    setRGB0(t, r, g, b);
    setXY0(t, 0, 0);
    setWH(t, Width, Height);
    link(reinterpret_cast<uint32_t*>(t), 3, Overlay);
}

} // namespace psx
