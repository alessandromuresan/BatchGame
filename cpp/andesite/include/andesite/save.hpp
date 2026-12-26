#pragma once
// A character save: everything that makes a hero persistent (the original's FASCharacterData):
// progression and items. Kept on the player's own machine (D2 "open" characters) and sent to
// the server when joining, which sanitizes it before applying. Items are stored by data id,
// not index, so saves survive changes to the tuning data (unknown ids are dropped).
#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "andesite/items.hpp"
#include "andesite/wire.hpp"

namespace andesite {

struct SavedItem {
    std::string base; // gear base or potion id
    std::string unique;
    ItemRarity rarity = ItemRarity::Normal;
    int level = 1;
    std::string name;
    StatLines stats;
    friend bool operator==(const SavedItem&, const SavedItem&) = default;
};

struct SavedBelt {
    std::string potion;
    int count = 0;
    friend bool operator==(const SavedBelt&, const SavedBelt&) = default;
};

struct CharacterSave {
    static constexpr uint16_t Version = 1;
    int level = 1;
    int64_t xp = 0;
    int statPoints = 0;
    int skillPoints = 0;
    std::array<int, NumHeroStats> stats{};
    std::vector<std::pair<std::string, int>> skillRanks; // ability id, rank
    std::vector<SavedItem> bag;
    std::array<SavedItem, ItemTuning::NumEquipSlots> equipped{}; // empty base = empty slot
    std::vector<SavedBelt> belt;
    int gold = 0;
    std::vector<std::string> defeatedBosses; // character ids
    friend bool operator==(const CharacterSave&, const CharacterSave&) = default;
};

namespace save_detail {
template <class W>
void writeSaved(W& w, const SavedItem& i) {
    w.str(i.base);
    if (i.base.empty()) return;
    w.str(i.unique);
    w.u8(static_cast<uint8_t>(i.rarity));
    w.u8(static_cast<uint32_t>(std::clamp(i.level, 1, 255)));
    w.str(i.name);
    w.u8(static_cast<uint32_t>(std::min<size_t>(i.stats.size(), 255)));
    for (size_t k = 0; k < i.stats.size() && k < 255; k++) {
        w.u8(static_cast<uint32_t>(i.stats[k].stat) | (i.stats[k].implicit ? 0x80u : 0u));
        w.i32(i.stats[k].value);
    }
}
inline SavedItem readSaved(Reader& r) {
    SavedItem i;
    i.base = r.str();
    if (i.base.empty()) return i;
    i.unique = r.str();
    i.rarity = static_cast<ItemRarity>(r.u8());
    i.level = r.u8();
    i.name = r.str();
    const int lines = r.u8();
    for (int k = 0; k < lines && r.ok(); k++) {
        const uint8_t s = r.u8();
        const StatLine line{static_cast<ItemStat>(s & 0x7F), r.i32(), (s & 0x80) != 0};
        if (!i.stats.full()) i.stats.push_back(line); // no item has more, but a hand-edited save may
    }
    return i;
}
} // namespace save_detail

template <class W>
void writeSave(W& w, const CharacterSave& s) {
    w.u16(CharacterSave::Version);
    w.u8(static_cast<uint32_t>(std::clamp(s.level, 1, 255)));
    w.u32(static_cast<uint32_t>(std::clamp<int64_t>(s.xp, 0, INT32_MAX)));
    w.u16(static_cast<uint32_t>(std::clamp(s.statPoints, 0, 65535)));
    w.u16(static_cast<uint32_t>(std::clamp(s.skillPoints, 0, 65535)));
    for (int v : s.stats) w.u16(static_cast<uint32_t>(std::clamp(v, 0, 65535)));
    w.u8(static_cast<uint32_t>(std::min<size_t>(s.skillRanks.size(), 255)));
    for (size_t i = 0; i < s.skillRanks.size() && i < 255; i++) {
        w.str(s.skillRanks[i].first);
        w.u8(static_cast<uint32_t>(std::clamp(s.skillRanks[i].second, 0, 255)));
    }
    w.u16(static_cast<uint32_t>(std::min<size_t>(s.bag.size(), 1000)));
    for (size_t i = 0; i < s.bag.size() && i < 1000; i++) save_detail::writeSaved(w, s.bag[i]);
    for (const SavedItem& i : s.equipped) save_detail::writeSaved(w, i);
    w.u8(static_cast<uint32_t>(std::min<size_t>(s.belt.size(), ItemTuning::MaxBeltSlots)));
    for (size_t i = 0; i < s.belt.size() && i < ItemTuning::MaxBeltSlots; i++) {
        w.str(s.belt[i].potion);
        w.u8(static_cast<uint32_t>(std::clamp(s.belt[i].count, 0, 255)));
    }
    w.u32(static_cast<uint32_t>(std::clamp(s.gold, 0, ItemTuning::MaxGold)));
    w.u8(static_cast<uint32_t>(std::min<size_t>(s.defeatedBosses.size(), 255)));
    for (size_t i = 0; i < s.defeatedBosses.size() && i < 255; i++) w.str(s.defeatedBosses[i]);
}

/// False for a truncated save or one from a newer version.
inline bool readSave(std::span<const uint8_t> bytes, CharacterSave& s) {
    Reader r(bytes);
    s = {};
    const uint16_t version = r.u16();
    if (!r.ok() || version == 0 || version > CharacterSave::Version) return false;
    s.level = r.u8();
    s.xp = r.u32();
    s.statPoints = r.u16();
    s.skillPoints = r.u16();
    for (int& v : s.stats) v = r.u16();
    const int ranks = r.u8();
    for (int i = 0; i < ranks && r.ok(); i++) {
        std::string id = r.str();
        s.skillRanks.emplace_back(std::move(id), r.u8());
    }
    const int bag = r.u16();
    for (int i = 0; i < bag && r.ok(); i++) s.bag.push_back(save_detail::readSaved(r));
    for (SavedItem& i : s.equipped) i = save_detail::readSaved(r);
    const int belt = r.u8();
    for (int i = 0; i < belt && r.ok(); i++) {
        SavedBelt b;
        b.potion = r.str();
        b.count = r.u8();
        s.belt.push_back(std::move(b));
    }
    s.gold = static_cast<int>(std::min<uint32_t>(r.u32(), ItemTuning::MaxGold));
    const int bosses = r.u8();
    for (int i = 0; i < bosses && r.ok(); i++) s.defeatedBosses.push_back(r.str());
    return r.ok();
}

inline std::vector<uint8_t> encodeSave(const CharacterSave& s) {
    MessageWriter w;
    writeSave(w, s);
    return {w.bytes().begin(), w.bytes().end()};
}

// ---- items <-> saves -------------------------------------------------------------------------

inline SavedItem toSaved(const GameData& data, const Item& item) {
    SavedItem s;
    if (!item.valid() || !itemFits(data, item) || item.kind == ItemKind::Gold) return s;
    const ItemsDef& d = data.items();
    s.base = item.kind == ItemKind::Potion ? d.potions[static_cast<size_t>(item.base)].id : d.bases[static_cast<size_t>(item.base)].id;
    if (item.unique >= 0) s.unique = d.uniques[static_cast<size_t>(item.unique)].id;
    s.rarity = item.rarity;
    s.level = item.level;
    s.name = item.name;
    s.stats = item.stats;
    return s;
}

/// A saved item, gear or potion, back as an item (new uid), or an invalid item for unknown ones. Stat
/// lines are kept as saved but clamped to sane values (saves are local files players can edit;
/// the original trusted them the same way, keeping hand-edited stats).
inline Item fromSaved(const GameData& data, const SavedItem& s, items::UidSource& uids) {
    Item item;
    const int base = items::findBase(data, s.base);
    if (base < 0)
        if (const int potion = items::findPotion(data, s.base); potion >= 0) return items::makePotion(data, potion, uids);
    if (base < 0 || s.rarity >= ItemRarity::Count) return item;
    item.uid = uids.next();
    item.kind = ItemKind::Gear;
    item.base = static_cast<int16_t>(base);
    item.unique = s.unique.empty() ? int16_t{-1} : static_cast<int16_t>(items::findUnique(data, s.unique));
    item.rarity = s.rarity;
    if (item.rarity == ItemRarity::Unique && item.unique < 0) item.rarity = ItemRarity::Rare;
    item.level = static_cast<uint8_t>(std::clamp(s.level, 1, 255));
    item.name = s.name.substr(0, 64);
    for (const StatLine& line : s.stats)
        if (line.stat < ItemStat::Count && !item.stats.full()) item.stats.push_back({line.stat, std::clamp(line.value, -9999, 9999), line.implicit});
    return item;
}

/// The save of a hero's progression and inventory (skill ranks by ability id).
inline CharacterSave makeSave(const GameData& data, const Progression& p, const Inventory& inv, std::span<const uint8_t> ranks) {
    CharacterSave s;
    s.level = p.level;
    s.xp = p.xp;
    s.statPoints = p.statPoints;
    s.skillPoints = p.skillPoints;
    s.stats = p.stats;
    const auto& skills = data.progression().skills;
    for (size_t i = 0; i < skills.size() && i < ranks.size(); i++) s.skillRanks.emplace_back(skills[i].ability, ranks[i]);
    for (const Item& item : inv.bag)
        if (SavedItem saved = toSaved(data, item); !saved.base.empty()) s.bag.push_back(std::move(saved));
    for (size_t i = 0; i < inv.equipped.size(); i++) s.equipped[i] = toSaved(data, inv.equipped[i]);
    for (const BeltSlot& b : inv.belt)
        s.belt.push_back(b.empty() ? SavedBelt{} : SavedBelt{data.items().potions[static_cast<size_t>(b.potion)].id, b.count});
    s.gold = inv.gold;
    for (int boss : p.defeatedBosses)
        if (boss >= 0 && boss < static_cast<int>(data.characters().size())) s.defeatedBosses.push_back(data.characters()[static_cast<size_t>(boss)].id);
    return s;
}

} // namespace andesite
