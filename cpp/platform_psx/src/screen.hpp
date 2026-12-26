#pragma once
// Drawing on the PlayStation: two frame buffers and an ordering table (primitives are linked
// into it by depth, and the GPU draws them from the far end).
#include <cstddef>
#include <cstdint>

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

    /// A box standing at `bottom`: half sizes along its own axes, `dirX/dirY` = its x axis (4096 = 1).
    void box(int x, int y, int bottom, int halfX, int halfY, int height, Rgb color, int dirX = 4096, int dirY = 0);
    /// One rigid part of a model, with the camera and the lights set for it. `flat`: lying on the ground.
    void group(const model::Group& group, bool flat = false);
    void text(int x, int y, const char* s);
    void bar(int x, int y, int width, int height, Rgb color);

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
        if (depth >= OnGround) return Depths - (depth == Ground ? 1 : 2);
        return depth / 4 < Depths - 3 ? depth / 4 : Depths - 3;
    }
    static bool outside(const gte::ScreenPoint& a, const gte::ScreenPoint& b, const gte::ScreenPoint& c, const gte::ScreenPoint& d);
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
};

} // namespace psx
