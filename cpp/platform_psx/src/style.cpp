#include "style.hpp"

#include <algorithm>

#include "scenery.hpp"

namespace psx {

using namespace andesite;

void ItemLook::load(const GameData& data) {
    data_ = &data;
    const ItemsDef& d = data.items();
    for (const ItemBaseDef& b : d.bases) bases_.push_back(toRgb(b.color));
    for (const PotionDef& p : d.potions) potions_.push_back(toRgb(p.color));
    for (size_t i = 0; i < static_cast<size_t>(ItemRarity::Count); i++) rarities_[i] = toRgb(data.rarity(static_cast<ItemRarity>(i)).color);
}

Rgb ItemLook::text(const Item& item) const {
    if (item.kind == ItemKind::Gold) return style::Gold;
    if (item.kind == ItemKind::Potion) return style::Plain;
    return rarities_[static_cast<size_t>(item.rarity)];
}

Rgb ItemLook::block(const Item& item) const {
    if (item.kind == ItemKind::Gold || item.base < 0) return {230, 185, 60};
    return item.kind == ItemKind::Potion ? potion(item.base) : bases_[static_cast<size_t>(item.base)];
}

Rgb ItemLook::fill(const Item& item) const { return block(item).shaded(item.kind == ItemKind::Potion ? 89 : 55); }

const char* ItemLook::shortName(const Item& item) const {
    if (item.kind == ItemKind::Gear && item.base >= 0) return data_->items().bases[static_cast<size_t>(item.base)].shortName.c_str();
    return item.kind == ItemKind::Potion ? "P" : "$";
}

int wrapped(Screen& screen, int x, int y, int width, const char* s, Rgb color, int maxLines) {
    for (int line = 0; line < maxLines && *s != '\0'; line++) {
        // As many whole words as fit.
        char text[96];
        int length = 0, end = 0, used = 0;
        while (s[length] != '\0' && s[length] != '\n' && length + 1 < static_cast<int>(sizeof text)) {
            const char one[2] = {s[length], '\0'};
            used += screen.textWidth(one);
            if (used > width) break;
            length++;
            if (s[length] == ' ' || s[length] == '\0' || s[length] == '\n') end = length;
        }
        if (end == 0) end = std::max(length, 1); // one long word
        std::copy_n(s, end, text);
        text[end] = '\0';
        screen.text(x, y, text, color);
        y += 10;
        s += end;
        if (*s == ' ' || *s == '\n') s++;
    }
    return y;
}

} // namespace psx
