#pragma once
// The UI's look: the original's palette, rectangles and globes, item colours and tooltips.
// Shared by the in-game UI and the menus. Presentation only (floats are fine).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "andesite/data.hpp"
#include "andesite/items.hpp"
#include "bg/font.hpp"
#include "bg/render.hpp"

namespace andesite {

namespace ui {

using bg::Color;
using bg::ui::Align;

/// A linear colour (the original's FLinearColor UI constants) as a display colour.
inline Color lin(float r, float g, float b, float a = 1.0f) {
    auto c = [](float v) { return static_cast<uint8_t>(std::lround(std::pow(std::clamp(v, 0.0f, 1.0f), 1.0f / 2.2f) * 255.0f)); };
    return {c(r), c(g), c(b), static_cast<uint8_t>(std::lround(std::clamp(a, 0.0f, 1.0f) * 255.0f))};
}
inline float value(Num n) { return static_cast<float>(n.num) / static_cast<float>(n.den); }
inline Color lin(const andesite::Color& c, float scale = 1.0f, float alpha = 1.0f) { return lin(value(c.r) * scale, value(c.g) * scale, value(c.b) * scale, alpha); }

// The original's palette.
inline Color text() { return lin(0.85f, 0.8f, 0.7f); }
inline Color title() { return lin(0.9f, 0.75f, 0.45f); }
inline Color dim() { return lin(0.5f, 0.47f, 0.42f); }
inline Color info() { return lin(0.6f, 0.58f, 0.55f); }
inline Color good() { return lin(0.45f, 0.85f, 0.4f); }
inline Color affix() { return lin(0.45f, 0.55f, 1.0f); }
inline Color plain() { return lin(0.9f, 0.88f, 0.85f); }
inline Color goldColor() { return lin(0.95f, 0.78f, 0.3f); }
inline Color bad() { return lin(0.9f, 0.15f, 0.1f); }
inline Color panelFill() { return lin(0.02f, 0.018f, 0.016f, 0.92f); }
inline Color rim() { return lin(0.25f, 0.22f, 0.17f); }
inline Color emptyFill() { return lin(0.06f, 0.055f, 0.05f, 0.95f); }

struct Rect {
    float x = 0, y = 0, w = 0, h = 0;
    bool contains(float px, float py) const { return px >= x && py >= y && px < x + w && py < y + h; }
    float right() const { return x + w; }
    float bottom() const { return y + h; }
};

inline void frame(bg::IRenderer& r, const Rect& b, Color fill, Color outline, float width = 2) {
    r.fillRect(b.x, b.y, b.w, b.h, outline);
    r.fillRect(b.x + width, b.y + width, b.w - 2 * width, b.h - 2 * width, fill);
}

/// A filled disc up to `fraction` of its height (the life and mana globes).
inline void globe(bg::IRenderer& r, float cx, float cy, float radius, float fraction, Color liquid) {
    r.fillCircle(cx, cy, radius + 3, lin(0.35f, 0.3f, 0.22f));
    r.fillCircle(cx, cy, radius, lin(0.03f, 0.025f, 0.025f, 0.95f));
    const float top = cy + radius - 2 * radius * std::clamp(fraction, 0.0f, 1.0f);
    for (float y = std::ceil(top); y < cy + radius; y += 1) {
        const float dy = y + 0.5f - cy;
        const float half = std::sqrt(std::max(0.0f, radius * radius - dy * dy));
        r.fillRect(cx - half, y, half * 2, 1, liquid);
    }
    // A glint on the glass.
    r.fillCircle(cx - radius * 0.35f, cy - radius * 0.4f, radius * 0.12f, {255, 255, 255, 40});
}

inline std::string formatNum(Num n) {
    char buffer[32];
    std::snprintf(buffer, sizeof buffer, "%g", static_cast<double>(n.num) / static_cast<double>(n.den));
    return buffer;
}

/// The colour an item shows (rarity, gold, potion).
inline Color itemColor(const GameData& data, const Item& item) {
    if (item.kind == ItemKind::Gold) return goldColor();
    if (item.kind == ItemKind::Potion) return plain();
    return lin(data.rarity(item.rarity).color);
}

/// The fill of an item's cell (its base colour, dimmed).
inline Color itemFill(const GameData& data, const Item& item) {
    if (item.kind == ItemKind::Potion) return lin(data.items().potions[static_cast<size_t>(item.base)].color, 0.8f, 0.95f);
    if (item.kind == ItemKind::Gear && item.base >= 0) return lin(data.items().bases[static_cast<size_t>(item.base)].color, 0.3f, 0.95f);
    return lin(0.3f, 0.3f, 0.3f, 0.95f);
}

inline std::string shortName(const GameData& data, const Item& item) {
    if (item.kind == ItemKind::Gear && item.base >= 0) return data.items().bases[static_cast<size_t>(item.base)].shortName;
    if (item.kind == ItemKind::Potion) return "P";
    return "$";
}

/// Tooltip lines (the original's ASItemUI::MakeTooltip): text, colour, scale.
struct Line {
    std::string text;
    Color color;
    int scale = 2;
};

inline std::vector<Line> tooltip(const GameData& data, const Item& item, const std::string& priceLine) {
    std::vector<Line> lines;
    const ItemsDef& d = data.items();
    lines.push_back({item.name, itemColor(data, item), 2});
    if (item.kind == ItemKind::Gear && item.base >= 0) {
        const ItemBaseDef& base = d.bases[static_cast<size_t>(item.base)];
        if (item.rarity == ItemRarity::Rare || item.rarity == ItemRarity::Unique) lines.push_back({base.displayName, itemColor(data, item), 2});
        if (item.unique >= 0 && !d.uniques[static_cast<size_t>(item.unique)].flavor.empty())
            lines.push_back({d.uniques[static_cast<size_t>(item.unique)].flavor, lin(0.62f, 0.55f, 0.45f), 1});
        lines.push_back({toString(base.type), info(), 1});
    }
    if (item.kind == ItemKind::Potion) {
        const PotionDef& p = d.potions[static_cast<size_t>(item.base)];
        const std::string over = p.duration.num > 0 ? " over " + formatNum(p.duration) + " seconds" : "";
        if (p.life.num > 0) lines.push_back({"Restores " + std::to_string(roundNum(p.life)) + " life" + over, plain(), 2});
        if (p.mana.num > 0) lines.push_back({"Restores " + std::to_string(roundNum(p.mana)) + " mana" + over, plain(), 2});
        lines.push_back({"Goes into the belt (keys 1-" + std::to_string(d.beltSlots) + ")", info(), 1});
    } else if (item.kind == ItemKind::Gear) {
        for (const StatLine& s : item.stats) lines.push_back({items::formatStat(s), s.implicit ? plain() : affix(), 2});
        lines.push_back({"Item level " + std::to_string(item.level), info(), 1});
    }
    if (!priceLine.empty()) lines.push_back({priceLine, goldColor(), 2});
    return lines;
}

struct Toast {
    std::string text;
    Color color;
    uint32_t at = 0;
};

} // namespace ui

} // namespace andesite
