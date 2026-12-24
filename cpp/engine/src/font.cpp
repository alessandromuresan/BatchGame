#include "bg/font.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <vector>

namespace bg::ui {

namespace {

// Each glyph: up to 9 rows of 5 columns ('#' = ink). Rows 0..6 sit on the baseline (row 6);
// rows 7..8 are descenders. Missing rows are blank.
struct Glyph {
    char c;
    std::array<const char*, 9> rows;
};

// clang-format off
const Glyph Glyphs[] = {
    {' ', {}},
    {'!', {"..#..", "..#..", "..#..", "..#..", "..#..", ".....", "..#.."}},
    {'"', {".#.#.", ".#.#."}},
    {'#', {".#.#.", ".#.#.", "#####", ".#.#.", "#####", ".#.#.", ".#.#."}},
    {'$', {"..#..", ".####", "#.#..", ".###.", "..#.#", "####.", "..#.."}},
    {'%', {"##...", "##..#", "...#.", "..#..", ".#...", "#..##", "...##"}},
    {'&', {".##..", "#..#.", "#.#..", ".#...", "#.#.#", "#..#.", ".##.#"}},
    {'\'', {"..#..", "..#.."}},
    {'(', {"...#.", "..#..", ".#...", ".#...", ".#...", "..#..", "...#."}},
    {')', {".#...", "..#..", "...#.", "...#.", "...#.", "..#..", ".#..."}},
    {'*', {".....", "..#..", "#.#.#", ".###.", "#.#.#", "..#..", "....."}},
    {'+', {".....", "..#..", "..#..", "#####", "..#..", "..#..", "....."}},
    {',', {".....", ".....", ".....", ".....", ".....", "..#..", "..#..", ".#..."}},
    {'-', {".....", ".....", ".....", "#####", ".....", ".....", "....."}},
    {'.', {".....", ".....", ".....", ".....", ".....", ".....", "..#.."}},
    {'/', {".....", "....#", "...#.", "..#..", ".#...", "#....", "....."}},
    {'0', {".###.", "#...#", "#..##", "#.#.#", "##..#", "#...#", ".###."}},
    {'1', {"..#..", ".##..", "..#..", "..#..", "..#..", "..#..", ".###."}},
    {'2', {".###.", "#...#", "....#", "...#.", "..#..", ".#...", "#####"}},
    {'3', {"#####", "...#.", "..#..", "...#.", "....#", "#...#", ".###."}},
    {'4', {"...#.", "..##.", ".#.#.", "#..#.", "#####", "...#.", "...#."}},
    {'5', {"#####", "#....", "####.", "....#", "....#", "#...#", ".###."}},
    {'6', {"..##.", ".#...", "#....", "####.", "#...#", "#...#", ".###."}},
    {'7', {"#####", "....#", "...#.", "..#..", ".#...", ".#...", ".#..."}},
    {'8', {".###.", "#...#", "#...#", ".###.", "#...#", "#...#", ".###."}},
    {'9', {".###.", "#...#", "#...#", ".####", "....#", "...#.", ".##.."}},
    {':', {".....", "..#..", ".....", ".....", ".....", "..#..", "....."}},
    {';', {".....", "..#..", ".....", ".....", ".....", "..#..", "..#..", ".#..."}},
    {'<', {"...#.", "..#..", ".#...", "#....", ".#...", "..#..", "...#."}},
    {'=', {".....", ".....", "#####", ".....", "#####", ".....", "....."}},
    {'>', {".#...", "..#..", "...#.", "....#", "...#.", "..#..", ".#..."}},
    {'?', {".###.", "#...#", "....#", "...#.", "..#..", ".....", "..#.."}},
    {'@', {".###.", "#...#", "....#", ".##.#", "#.#.#", "#.#.#", ".###."}},
    {'A', {".###.", "#...#", "#...#", "#####", "#...#", "#...#", "#...#"}},
    {'B', {"####.", "#...#", "#...#", "####.", "#...#", "#...#", "####."}},
    {'C', {".###.", "#...#", "#....", "#....", "#....", "#...#", ".###."}},
    {'D', {"###..", "#..#.", "#...#", "#...#", "#...#", "#..#.", "###.."}},
    {'E', {"#####", "#....", "#....", "####.", "#....", "#....", "#####"}},
    {'F', {"#####", "#....", "#....", "####.", "#....", "#....", "#...."}},
    {'G', {".###.", "#...#", "#....", "#.###", "#...#", "#...#", ".####"}},
    {'H', {"#...#", "#...#", "#...#", "#####", "#...#", "#...#", "#...#"}},
    {'I', {".###.", "..#..", "..#..", "..#..", "..#..", "..#..", ".###."}},
    {'J', {"..###", "...#.", "...#.", "...#.", "...#.", "#..#.", ".##.."}},
    {'K', {"#...#", "#..#.", "#.#..", "##...", "#.#..", "#..#.", "#...#"}},
    {'L', {"#....", "#....", "#....", "#....", "#....", "#....", "#####"}},
    {'M', {"#...#", "##.##", "#.#.#", "#.#.#", "#...#", "#...#", "#...#"}},
    {'N', {"#...#", "#...#", "##..#", "#.#.#", "#..##", "#...#", "#...#"}},
    {'O', {".###.", "#...#", "#...#", "#...#", "#...#", "#...#", ".###."}},
    {'P', {"####.", "#...#", "#...#", "####.", "#....", "#....", "#...."}},
    {'Q', {".###.", "#...#", "#...#", "#...#", "#.#.#", "#..#.", ".##.#"}},
    {'R', {"####.", "#...#", "#...#", "####.", "#.#..", "#..#.", "#...#"}},
    {'S', {".####", "#....", "#....", ".###.", "....#", "....#", "####."}},
    {'T', {"#####", "..#..", "..#..", "..#..", "..#..", "..#..", "..#.."}},
    {'U', {"#...#", "#...#", "#...#", "#...#", "#...#", "#...#", ".###."}},
    {'V', {"#...#", "#...#", "#...#", "#...#", "#...#", ".#.#.", "..#.."}},
    {'W', {"#...#", "#...#", "#...#", "#.#.#", "#.#.#", "#.#.#", ".#.#."}},
    {'X', {"#...#", "#...#", ".#.#.", "..#..", ".#.#.", "#...#", "#...#"}},
    {'Y', {"#...#", "#...#", ".#.#.", "..#..", "..#..", "..#..", "..#.."}},
    {'Z', {"#####", "....#", "...#.", "..#..", ".#...", "#....", "#####"}},
    {'[', {".###.", ".#...", ".#...", ".#...", ".#...", ".#...", ".###."}},
    {'\\', {".....", "#....", ".#...", "..#..", "...#.", "....#", "....."}},
    {']', {".###.", "...#.", "...#.", "...#.", "...#.", "...#.", ".###."}},
    {'^', {"..#..", ".#.#.", "#...#"}},
    {'_', {".....", ".....", ".....", ".....", ".....", ".....", ".....", "#####"}},
    {'`', {".#...", "..#.."}},
    {'a', {".....", ".....", ".###.", "....#", ".####", "#...#", ".####"}},
    {'b', {"#....", "#....", "#.##.", "##..#", "#...#", "#...#", "####."}},
    {'c', {".....", ".....", ".###.", "#....", "#....", "#...#", ".###."}},
    {'d', {"....#", "....#", ".##.#", "#..##", "#...#", "#...#", ".####"}},
    {'e', {".....", ".....", ".###.", "#...#", "#####", "#....", ".###."}},
    {'f', {"..##.", ".#..#", ".#...", "###..", ".#...", ".#...", ".#..."}},
    {'g', {".....", ".....", ".####", "#...#", "#...#", "#...#", ".####", "....#", ".###."}},
    {'h', {"#....", "#....", "#.##.", "##..#", "#...#", "#...#", "#...#"}},
    {'i', {"..#..", ".....", ".##..", "..#..", "..#..", "..#..", ".###."}},
    {'j', {"...#.", ".....", "..##.", "...#.", "...#.", "...#.", "...#.", "#..#.", ".##.."}},
    {'k', {"#....", "#....", "#..#.", "#.#..", "##...", "#.#..", "#..#."}},
    {'l', {".##..", "..#..", "..#..", "..#..", "..#..", "..#..", ".###."}},
    {'m', {".....", ".....", "##.#.", "#.#.#", "#.#.#", "#.#.#", "#.#.#"}},
    {'n', {".....", ".....", "#.##.", "##..#", "#...#", "#...#", "#...#"}},
    {'o', {".....", ".....", ".###.", "#...#", "#...#", "#...#", ".###."}},
    {'p', {".....", ".....", "####.", "#...#", "#...#", "#...#", "####.", "#....", "#...."}},
    {'q', {".....", ".....", ".####", "#...#", "#...#", "#...#", ".####", "....#", "....#"}},
    {'r', {".....", ".....", "#.##.", "##..#", "#....", "#....", "#...."}},
    {'s', {".....", ".....", ".####", "#....", ".###.", "....#", "####."}},
    {'t', {".#...", ".#...", "###..", ".#...", ".#...", ".#..#", "..##."}},
    {'u', {".....", ".....", "#...#", "#...#", "#...#", "#..##", ".##.#"}},
    {'v', {".....", ".....", "#...#", "#...#", "#...#", ".#.#.", "..#.."}},
    {'w', {".....", ".....", "#...#", "#...#", "#.#.#", "#.#.#", ".#.#."}},
    {'x', {".....", ".....", "#...#", ".#.#.", "..#..", ".#.#.", "#...#"}},
    {'y', {".....", ".....", "#...#", "#...#", "#...#", "#...#", ".####", "....#", ".###."}},
    {'z', {".....", ".....", "#####", "...#.", "..#..", ".#...", "#####"}},
    {'{', {"...##", "..#..", "..#..", ".#...", "..#..", "..#..", "...##"}},
    {'|', {"..#..", "..#..", "..#..", "..#..", "..#..", "..#..", "..#.."}},
    {'}', {"##...", "..#..", "..#..", "...#.", "..#..", "..#..", "##..."}},
    {'~', {".....", ".....", ".#...", "#.#.#", "...#.", ".....", "....."}},
    // 127: a small filled box (bullets, missing glyphs are '?').
    {'\x7f', {".....", ".....", ".###.", ".###.", ".###.", ".....", "....."}},
};
// clang-format on

} // namespace

const PixelFont& PixelFont::builtin() {
    static const PixelFont font;
    return font;
}

PixelFont::PixelFont() {
    atlas_.width = Columns * CellWidth;
    atlas_.height = Rows * CellHeight;
    atlas_.rgba.assign(static_cast<size_t>(atlas_.width) * static_cast<size_t>(atlas_.height) * 4, 0);
    for (int i = 0; i < 96; i++) {
        advance_[i] = 4;
        left_[i] = 0;
        width_[i] = 0;
    }
    for (const Glyph& g : Glyphs) {
        const int i = index(g.c);
        const int cellX = (i % Columns) * CellWidth, cellY = (i / Columns) * CellHeight;
        int minX = 5, maxX = -1;
        for (int row = 0; row < 9; row++) {
            const char* bits = g.rows[static_cast<size_t>(row)];
            if (bits == nullptr) continue;
            for (int col = 0; col < 5 && bits[col] != '\0'; col++) {
                if (bits[col] != '#') continue;
                minX = std::min(minX, col);
                maxX = std::max(maxX, col);
                const size_t at = (static_cast<size_t>(cellY + row) * static_cast<size_t>(atlas_.width) + static_cast<size_t>(cellX + col)) * 4;
                atlas_.rgba[at] = atlas_.rgba[at + 1] = atlas_.rgba[at + 2] = atlas_.rgba[at + 3] = 255;
            }
        }
        if (maxX < minX) { // blank (space)
            left_[i] = 0;
            width_[i] = 0;
            advance_[i] = 3;
        } else {
            left_[i] = minX;
            width_[i] = maxX - minX + 1;
            advance_[i] = width_[i] + 1;
        }
    }
}

int TextPainter::measure(std::string_view text, int scale) const {
    int width = 0, best = 0;
    for (char c : text) {
        if (c == '\n') {
            best = std::max(best, width);
            width = 0;
            continue;
        }
        width += font_.advance(c);
    }
    best = std::max(best, width);
    return std::max(0, best - 1) * scale; // no spacing after the last glyph
}

void TextPainter::drawLine(IRenderer& r, float x, float y, std::string_view line, int scale, Color color) {
    const float s = static_cast<float>(scale);
    const float cw = static_cast<float>(PixelFont::CellWidth), ch = static_cast<float>(PixelFont::CellHeight);
    const float aw = static_cast<float>(font_.atlas().width), ah = static_cast<float>(font_.atlas().height);
    float pen = x;
    for (char c : line) {
        const int i = PixelFont::index(c);
        const int w = font_.inkWidth(c);
        if (w > 0) {
            const float u0 = (static_cast<float>(i % PixelFont::Columns) * cw + static_cast<float>(font_.inkLeft(c))) / aw;
            const float v0 = (static_cast<float>(i / PixelFont::Columns) * ch) / ah;
            const float u1 = u0 + static_cast<float>(w) / aw, v1 = v0 + 9.0f / ah;
            r.drawImage(texture_, pen, y, static_cast<float>(w) * s, 9.0f * s, u0, v0, u1, v1, color);
        }
        pen += static_cast<float>(font_.advance(c)) * s;
    }
}

void TextPainter::draw(IRenderer& r, float x, float y, std::string_view text, int scale, Color color, Align align, bool shadow) {
    if (uploadedTo_ != &r) {
        texture_ = r.uploadTexture(font_.atlas());
        uploadedTo_ = &r;
    }
    if (texture_ == 0 || text.empty()) return;
    float lineY = y;
    size_t start = 0;
    while (start <= text.size()) {
        const size_t end = std::min(text.find('\n', start), text.size());
        const std::string_view line = text.substr(start, end - start);
        const float width = static_cast<float>(measure(line, scale));
        const float lx = align == Align::Left ? x : align == Align::Center ? x - std::floor(width / 2) : x - width;
        if (shadow) drawLine(r, lx + static_cast<float>(scale), lineY + static_cast<float>(scale), line, scale, {0, 0, 0, static_cast<uint8_t>(color.a * 3 / 4)});
        drawLine(r, lx, lineY, line, scale, color);
        lineY += static_cast<float>(lineHeight(scale));
        if (end == text.size()) break;
        start = end + 1;
    }
}

template <class F>
void TextPainter::wrap(std::string_view text, int scale, int maxWidth, F&& emit) const {
    std::string line;
    size_t i = 0;
    while (i < text.size()) {
        if (text[i] == '\n') {
            emit(line);
            line.clear();
            i++;
            continue;
        }
        size_t wordEnd = i;
        while (wordEnd < text.size() && text[wordEnd] != ' ' && text[wordEnd] != '\n') wordEnd++;
        const std::string_view word = text.substr(i, wordEnd - i);
        const std::string candidate = line.empty() ? std::string(word) : line + " " + std::string(word);
        if (!line.empty() && measure(candidate, scale) > maxWidth) {
            emit(line);
            line = std::string(word);
        } else {
            line = candidate;
        }
        i = wordEnd;
        while (i < text.size() && text[i] == ' ') i++;
    }
    if (!line.empty()) emit(line);
}

int TextPainter::wrappedHeight(std::string_view text, int scale, int maxWidth) const {
    int lines = 0;
    wrap(text, scale, maxWidth, [&](const std::string&) { lines++; });
    return lines * lineHeight(scale);
}

int TextPainter::drawWrapped(IRenderer& r, float x, float y, std::string_view text, int scale, Color color, int maxWidth, Align align, bool shadow) {
    float lineY = y;
    wrap(text, scale, maxWidth, [&](const std::string& line) {
        draw(r, x, lineY, line, scale, color, align, shadow);
        lineY += static_cast<float>(lineHeight(scale));
    });
    return static_cast<int>(lineY - y);
}

} // namespace bg::ui
