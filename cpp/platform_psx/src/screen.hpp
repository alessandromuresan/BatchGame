#pragma once
// Drawing on the PlayStation: two frame buffers and an ordering table (primitives are linked
// into it by depth, and the GPU draws them from the far end).
#include <cstddef>
#include <cstdint>

#include "font_format.hpp"
#include "gte.hpp"
#include "model_format.hpp"

#include <psxgpu.h>

namespace psx {

struct Rgb {
    uint8_t r, g, b;
    /// Percent of this colour.
    Rgb shaded(int percent) const {
        auto part = [percent](uint8_t c) { return static_cast<uint8_t>(c * percent / 100 > 255 ? 255 : c * percent / 100); };
        return {part(r), part(g), part(b)};
    }
};

class Screen {
public:
    static constexpr int Width = 320, Height = 240;

    void open();
    void beginFrame();
    /// Shows the previous frame and starts drawing this one. Waits for the GPU and the vertical blank.
    void endFrame();

    /// Puts the 256 x 256 page of 4-bit textures and, after it, its 16 colours into video memory.
    void loadTextures(const void* page);
    /// A corner of a textured surface: where, its colour (r | g << 8 | b << 16, 128 = as the texture) and its texel.
    struct Corner {
        gte::ScreenPoint at;
        uint32_t color;
        uint8_t u, v;
    };
    /// In a zigzag: 0 1 2, 1 2 3. `depth` is the GTE's, or one of the two below.
    void textured(const Corner& a, const Corner& b, const Corner& c, const Corner& d, int depth);
    /// A triangle with a colour (as above) at each corner.
    void blended(const gte::ScreenPoint (&at)[3], const uint32_t (&color)[3], int depth);
    static constexpr int Ground = 0xFFFF; // under everything
    static constexpr int OnGround = 0xFFFE;
    static constexpr int ShadowOnGround = 0xFFFD;
    static constexpr int GlowOnGround = 0xFFFC; // over what lies on the ground, under what stands on it

    /// Light: these add their colours to what is behind them (black adds nothing). Zigzag as above.
    void glow(const gte::ScreenPoint (&at)[4], const uint32_t (&color)[4], int depth);
    void glowLine(const gte::ScreenPoint& a, const gte::ScreenPoint& b, uint32_t colorA, uint32_t colorB, int depth);

    /// Takes its colours away from what lies on the ground.
    void shadow(const gte::ScreenPoint (&at)[4], const uint32_t (&color)[4]);
    /// Haze over everything but the display: `color` at the top of the picture, nothing from its middle on.
    void haze(Rgb color);
    /// Where there is nothing else.
    void setBackground(Rgb color);

    /// A box standing at `bottom`: half sizes along its own axes, `dirX/dirY` = its x axis (4096 = 1).
    void box(int x, int y, int bottom, int halfX, int halfY, int height, Rgb color, int dirX = 4096, int dirY = 0);
    /// One rigid part of a model, with the camera and the lights set for it. `flat`: lying on the ground.
    void group(const model::Group& group, bool flat = false);

    // Over the picture. What is drawn first is on top.
    static constexpr int Overlay = -1, UnderOverlay = 0;
    enum class Align { Left, Center, Right };
    void loadFont(const void* file); // font_format.hpp; before any text
    /// One line, `x` being its left end, middle or right end.
    void text(int x, int y, const char* s, Rgb color = {255, 255, 255}, Align align = Align::Left, int scale = 1);
    int textWidth(const char* s) const;
    void line(const gte::ScreenPoint& a, const gte::ScreenPoint& b, Rgb color, int depth = Overlay);
    void bar(int x, int y, int width, int height, Rgb color, int depth = Overlay);
    /// Adds a colour to the whole picture.
    void wash(uint8_t r, uint8_t g, uint8_t b);

    /// How long the GPU took to draw the last finished frame (Stopwatch units). It works beside the CPU.
    static uint32_t gpuTime();
    size_t bytesUsed() const { return static_cast<size_t>(next_ - buffers_[current_].primitives); }
    int skipped() const { return skipped_; } // primitives that did not fit

private:
    static constexpr int Depths = 1024; // depth / 4; 0 = the overlay, the last = the ground
    static constexpr size_t PrimitiveBytes = 56 * 1024;
    struct Buffer {
        DISPENV display;
        DRAWENV draw;
        uint32_t order[Depths];
        uint8_t primitives[PrimitiveBytes];
    };

    static int slotOf(int depth) {
        if (depth == Overlay) return 0;
        if (depth >= GlowOnGround) return Depths - 1 - (Ground - depth);
        const int slot = depth / 4;
        return slot < 1 ? 1 : slot < Depths - 5 ? slot : Depths - 5;
    }
    static bool outside(const gte::ScreenPoint& a, const gte::ScreenPoint& b, const gte::ScreenPoint& c, const gte::ScreenPoint& d);
    /// Puts a primitive of `words` words (after its link) into the ordering table.
    void link(uint32_t* primitive, unsigned words, int depth);
    void blendMode(int mode, int depth);
    void quad(const gte::ScreenPoint& a, const gte::ScreenPoint& b, const gte::ScreenPoint& c, const gte::ScreenPoint& d, Rgb color, int slot);
    template <class P>
    P* allocate() {
        if (bytesUsed() + sizeof(P) > PrimitiveBytes) {
            skipped_++;
            return nullptr;
        }
        P* p = reinterpret_cast<P*>(next_);
        next_ += sizeof(P);
        return p;
    }

    Buffer buffers_[2];
    int current_ = 0;
    uint8_t* next_ = nullptr;
    int skipped_ = 0;
    const font::File* font_ = nullptr;
};

} // namespace psx
