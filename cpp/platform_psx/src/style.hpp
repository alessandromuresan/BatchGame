#pragma once
// Colours and small helpers of everything written on the screen. The PC's palette (ui_style.hpp),
// as display colours.
#include <cstdint>
#include <vector>

#include "andesite/items.hpp"
#include "screen.hpp"

namespace psx {

namespace style {
constexpr Rgb Text{237, 230, 217}, Dim{158, 150, 134}, Title{243, 224, 177}, Good{186, 224, 150}, Bad{243, 108, 90}, Gold{249, 224, 148}, Plain{243, 237, 224};
constexpr Rgb Affix{160, 172, 255}, Rim{158, 148, 128}, Back{16, 14, 14}, Black{0, 0, 0}, Panel{26, 22, 20}, Empty{38, 34, 30}, Chosen{255, 240, 200};
} // namespace style

/// Text being put together. printf is slow, and this is all it was needed for.
class Line {
public:
    Line& operator<<(const char* s) {
        while (*s != '\0' && length_ + 1 < static_cast<int>(sizeof text_)) text_[length_++] = *s++;
        text_[length_] = '\0';
        return *this;
    }
    Line& operator<<(const std::string& s) { return *this << s.c_str(); }
    Line& operator<<(int v) {
        char digits[12];
        int i = sizeof digits;
        digits[--i] = '\0';
        const bool negative = v < 0;
        auto left = negative ? 0u - static_cast<unsigned>(v) : static_cast<unsigned>(v);
        do digits[--i] = static_cast<char>('0' + left % 10);
        while ((left /= 10) > 0);
        if (negative) digits[--i] = '-';
        return *this << (digits + i);
    }
    /// With up to two decimals: 0.4, 1.5, 3.
    Line& operator<<(const andesite::Num& v) {
        const int hundredths = static_cast<int>(andesite::scaledNum(v, 100));
        *this << hundredths / 100;
        if (hundredths % 100 == 0) return *this;
        *this << "." << hundredths / 10 % 10;
        return hundredths % 10 == 0 ? *this : *this << hundredths % 10;
    }
    operator const char*() const { return text_; }

private:
    char text_[128] = "";
    int length_ = 0;
};

/// The colours of items, worked out once: display colours take square roots.
class ItemLook {
public:
    void load(const andesite::GameData& data);
    Rgb text(const andesite::Item& item) const;
    Rgb fill(const andesite::Item& item) const;
    Rgb potion(int index) const { return potions_[static_cast<size_t>(index)]; }
    /// On the ground.
    Rgb block(const andesite::Item& item) const;
    const char* shortName(const andesite::Item& item) const;

private:
    const andesite::GameData* data_ = nullptr;
    std::vector<Rgb> bases_, potions_;
    Rgb rarities_[static_cast<size_t>(andesite::ItemRarity::Count)] = {};
};

/// Text broken at spaces to fit `width`, 10 pixels a line. Returns where the next line would go.
int wrapped(Screen& screen, int x, int y, int width, const char* s, Rgb color, int maxLines = 9);

} // namespace psx
