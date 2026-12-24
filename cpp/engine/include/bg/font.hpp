#pragma once
// A built-in pixel font (printable ASCII, 5x7 glyphs with descenders, proportional spacing) and
// a text painter that draws it through IRenderer's overlay images. Presentation only.
#include <cstdint>
#include <string_view>

#include "bg/gfx.hpp"
#include "bg/render.hpp"

namespace bg::ui {

class PixelFont {
public:
    static constexpr int CellWidth = 6;
    static constexpr int CellHeight = 10;
    static constexpr int Columns = 16;
    static constexpr int Rows = 6; // ASCII 32..127
    /// Rows above the baseline (cap height + 1), and the full line (with descenders and a gap).
    static constexpr int Ascent = 7;
    static constexpr int LineHeight = 11;

    static const PixelFont& builtin();

    /// The atlas: white glyphs on transparent (tinted when drawn).
    const gfx::Image& atlas() const { return atlas_; }
    /// Pixels from one glyph's left edge to the next (1 px of spacing included).
    int advance(char c) const { return advance_[index(c)]; }
    /// Where a glyph starts in its atlas cell (glyphs are trimmed to their ink).
    int inkLeft(char c) const { return left_[index(c)]; }
    int inkWidth(char c) const { return width_[index(c)]; }
    static int index(char c) {
        const int code = static_cast<unsigned char>(c);
        return code < 32 || code > 127 ? ('?' - 32) : code - 32;
    }

private:
    PixelFont();
    gfx::Image atlas_;
    int advance_[96]{};
    int left_[96]{};
    int width_[96]{};
};

enum class Align { Left, Center, Right };

/// Draws text with the built-in font at an integer scale (2 = 12x22 px lines). Uploads the atlas
/// on first use with a renderer.
class TextPainter {
public:
    explicit TextPainter(const PixelFont& font = PixelFont::builtin()) : font_(font) {}

    /// Width in pixels of a single line at `scale`.
    int measure(std::string_view text, int scale) const;
    int lineHeight(int scale) const { return PixelFont::LineHeight * scale; }

    /// Draws a line with its top-left (or top-centre / top-right) at x, y; '\n' starts a new
    /// line. `shadow`: a dark copy one scaled pixel down-right first (readable on anything).
    void draw(IRenderer& r, float x, float y, std::string_view text, int scale, Color color, Align align = Align::Left, bool shadow = true);

    /// Word-wrapped to `maxWidth`: returns the height used.
    int drawWrapped(IRenderer& r, float x, float y, std::string_view text, int scale, Color color, int maxWidth, Align align = Align::Left, bool shadow = true);
    int wrappedHeight(std::string_view text, int scale, int maxWidth) const;

private:
    void drawLine(IRenderer& r, float x, float y, std::string_view line, int scale, Color color);
    template <class F>
    void wrap(std::string_view text, int scale, int maxWidth, F&& line) const;

    const PixelFont& font_;
    IRenderer* uploadedTo_ = nullptr;
    TextureId texture_ = 0;
};

} // namespace bg::ui
