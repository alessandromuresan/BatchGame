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

    /// A flat rectangle on the ground, under everything else.
    void ground(int x0, int y0, int x1, int y1, Rgb color);
    /// A box standing at `bottom`: half sizes along its own axes, `dirX/dirY` = its x axis (4096 = 1).
    void box(int x, int y, int bottom, int halfX, int halfY, int height, Rgb color, int dirX = 4096, int dirY = 0);
    /// One bone's part of a character, with the camera and the light set for it. `points` and
    /// `depths` are scratch space for its vertices.
    void group(const model::Group& group, gte::ScreenPoint* points, uint16_t* depths);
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
