#pragma once
// Items, the inventory and progression: the port of the original's ASItemGenerator,
// ASInventoryComponent and ASProgressionComponent, without UE. Server-authoritative and
// integer-only (rolls use the game's PCG stream, never floats), so a seed rolls the same item
// on every machine. Clients only ever receive rolled items (snapshot, see snapshot.hpp).
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

#include "andesite/data.hpp"
#include "bg/fixed_vector.hpp"
#include "andesite/random.hpp"
#include "andesite/wire.hpp"

namespace andesite {

enum class ItemKind : uint8_t { None, Gear, Potion, Gold };

struct StatLine {
    ItemStat stat = ItemStat::Damage;
    int value = 0;
    /// From the base item (white in tooltips) rather than an affix (blue).
    bool implicit = false;
    friend bool operator==(const StatLine&, const StatLine&) = default;
};

/// Rolled affixes of the same stat merge, so an item has its implicit lines plus one per stat.
using StatLines = bg::FixedVector<StatLine, DataLimits::ImplicitStats + static_cast<size_t>(ItemStat::Count)>;

/// One rolled item. `uid` is unique per server session; 0 = no item (an empty slot).
struct Item {
    uint32_t uid = 0;
    ItemKind kind = ItemKind::None;
    int16_t base = -1;   // Gear: ItemsDef::bases index. Potion: ItemsDef::potions index.
    int16_t unique = -1; // ItemsDef::uniques index (Unique rarity)
    ItemRarity rarity = ItemRarity::Normal;
    uint8_t level = 1;
    int32_t quantity = 0; // gold piles: the amount
    std::string name;
    StatLines stats;

    bool valid() const { return uid != 0; }
    /// Sum of every line (implicit + affixes) for that stat.
    int stat(ItemStat s) const {
        int total = 0;
        for (const StatLine& line : stats) total += line.stat == s ? line.value : 0;
        return total;
    }
    /// Same roll (uid aside).
    bool sameRoll(const Item& o) const {
        return kind == o.kind && base == o.base && unique == o.unique && rarity == o.rarity && level == o.level && quantity == o.quantity &&
               name == o.name && stats == o.stats;
    }
    friend bool operator==(const Item&, const Item&) = default;
};

/// One belt column: a stack of one potion kind, drunk with keys 1..N.
struct BeltSlot {
    int16_t potion = -1; // ItemsDef::potions index
    uint8_t count = 0;
    bool empty() const { return potion < 0 || count == 0; }
    friend bool operator==(const BeltSlot&, const BeltSlot&) = default;
};

enum class HeroStat : uint8_t { Strength, Dexterity, Vitality, Energy, Count };
constexpr int NumHeroStats = static_cast<int>(HeroStat::Count);
const char* toString(HeroStat);

struct ItemTuning {
    /// One per ItemType in order, plus a second ring slot at the end.
    static constexpr int NumEquipSlots = 9;
    static constexpr int SecondRingSlot = 8;
    static constexpr int MaxBeltSlots = 10;
    static constexpr int MaxGold = 99999999;
    static constexpr int PickupSlack = 150;    // server-side range slack for pickups
    static constexpr int TradeSlack = 400;     // and for trading with a vendor
    static constexpr int PotionPeriodTicks = 15; // 0.25 s
    static constexpr size_t MaxDrinking = 32;    // potions working at once; more are refused
};

using Bag = bg::FixedVector<Item, DataLimits::BagSize>;
using Belt = bg::FixedVector<BeltSlot, ItemTuning::MaxBeltSlots>;
/// The rolled items plus as many sold back by heroes.
using Stock = bg::FixedVector<Item, 2 * DataLimits::StockCount>;

const char* slotName(int slot);

// ---- rolling ---------------------------------------------------------------------------------

namespace items {

namespace detail {
inline int64_t thousandths(Num n) { return scaledNum(n, 1000); }

/// A weighted pick among `count` entries whose weights `weightOf(i)` returns (weight 0 = never
/// picked at random). Returns -1 when there is nothing.
template <class F>
int pickWeighted(Random& rng, int count, F&& weightOf) {
    int64_t total = 0;
    for (int i = 0; i < count; i++) total += std::max<int64_t>(0, thousandths(weightOf(i)));
    if (count == 0) return -1;
    if (total <= 0) return rng.range(0, count - 1);
    int64_t pick = rng.weightedPick(total);
    for (int i = 0; i < count; i++) {
        const int64_t w = std::max<int64_t>(0, thousandths(weightOf(i)));
        if (w == 0) continue;
        pick -= w;
        if (pick < 0) return i;
    }
    return count - 1;
}

/// The level scale in thousandths: 1 + LevelScale * (level - 1).
inline int64_t levelScale(const ItemsDef& d, int level) { return 1000 + thousandths(d.levelScale) * std::max(level - 1, 0); }

/// A rolled value: uniform in [min, max], times the scale (thousandths), rounded, at least 1.
/// Affix lines of the same stat merge into one (like D2's combined display).
inline void addStat(Item& item, ItemStat stat, Num min, Num max, int64_t scale1000, bool implicit, Random& rng) {
    const int64_t lo = thousandths(min);
    const int64_t hi = std::max(lo, thousandths(max));
    const int64_t rolled = lo + (((hi - lo) * static_cast<int64_t>(rng.frac24())) >> 24); // thousandths
    const int64_t product = rolled * scale1000;                                            // millionths
    const int value = static_cast<int>(std::max<int64_t>(1, (product + 500000) / 1000000));
    if (!implicit) {
        for (StatLine& line : item.stats)
            if (!line.implicit && line.stat == stat) {
                line.value += value;
                return;
            }
    }
    item.stats.push_back({stat, value, implicit});
}
} // namespace detail

/// Session-unique item ids (rolled, restored and bought items). Owned by the simulation.
class UidSource {
public:
    uint32_t next() { return ++last_ == 0 ? ++last_ : last_; }
    uint32_t last() const { return last_; }

private:
    uint32_t last_ = 0;
};

/// A random base, rarity (or the forced one) and affixes; the item level scales stat ranges.
inline Item roll(const GameData& data, int level, Random& rng, UidSource& uids, const ItemRarity* forced = nullptr) {
    const ItemsDef& d = data.items();
    Item item;
    const int baseIndex = detail::pickWeighted(rng, static_cast<int>(d.bases.size()), [&](int i) { return d.bases[static_cast<size_t>(i)].weight; });
    if (baseIndex < 0) return item;
    const ItemBaseDef& base = d.bases[static_cast<size_t>(baseIndex)];
    item.uid = uids.next();
    item.kind = ItemKind::Gear;
    item.base = static_cast<int16_t>(baseIndex);
    item.level = static_cast<uint8_t>(std::clamp(level, 1, 255));
    const int64_t scale = detail::levelScale(d, item.level);
    for (const StatRange& r : base.implicit) detail::addStat(item, r.stat, r.min, r.max, scale, true, rng);

    const RarityDef* rarity = nullptr;
    if (forced != nullptr) {
        rarity = &data.rarity(*forced);
        item.rarity = *forced;
    } else {
        const int r = detail::pickWeighted(rng, static_cast<int>(d.rarities.size()), [&](int i) { return d.rarities[static_cast<size_t>(i)].weight; });
        if (r >= 0) {
            rarity = &d.rarities[static_cast<size_t>(r)];
            item.rarity = rarity->rarity;
        }
    }

    // Affixes: at most half (rounded up) of the rarity's maximum on each side, no affix twice.
    const int count = rarity != nullptr ? rng.range(rarity->minAffixes, std::max(rarity->minAffixes, rarity->maxAffixes)) : 0;
    const int maxPerSide = rarity != nullptr ? std::max(1, (rarity->maxAffixes + 1) / 2) : 0;
    using AffixList = bg::FixedVector<const AffixDef*, DataLimits::Affixes>;
    std::array<AffixList, 2> candidates; // 0 = prefixes, 1 = suffixes
    for (const AffixDef& a : d.affixes)
        if (a.types.empty() || std::find(a.types.begin(), a.types.end(), base.type) != a.types.end()) candidates[a.prefix ? 0 : 1].push_back(&a);
    std::array<AffixList, 2> chosen;
    for (int i = 0; i < count; i++) {
        const bool canPrefix = static_cast<int>(chosen[0].size()) < maxPerSide && !candidates[0].empty();
        const bool canSuffix = static_cast<int>(chosen[1].size()) < maxPerSide && !candidates[1].empty();
        if (!canPrefix && !canSuffix) break;
        const size_t side = canPrefix && canSuffix ? (rng.range(0, 1) == 0 ? 0u : 1u) : (canPrefix ? 0u : 1u);
        auto& list = candidates[side];
        const int pick = detail::pickWeighted(rng, static_cast<int>(list.size()), [&](int k) { return list[static_cast<size_t>(k)]->weight; });
        const AffixDef* affix = list[static_cast<size_t>(pick)];
        list.erase(list.begin() + pick);
        chosen[side].push_back(affix);
        detail::addStat(item, affix->stat, affix->min, affix->max, scale, false, rng);
    }

    if (item.rarity == ItemRarity::Rare && !d.rareNamesA.empty() && !d.rareNamesB.empty()) {
        const std::string& a = d.rareNamesA[static_cast<size_t>(rng.range(0, static_cast<int>(d.rareNamesA.size()) - 1))];
        const std::string& b = d.rareNamesB[static_cast<size_t>(rng.range(0, static_cast<int>(d.rareNamesB.size()) - 1))];
        item.name = a + " " + b;
    } else {
        // Normal: the base name. Magic: "[Prefix] Base [Suffix]".
        item.name = base.displayName;
        if (item.rarity == ItemRarity::Magic) {
            if (!chosen[0].empty()) item.name = chosen[0][0]->text + " " + item.name;
            if (!chosen[1].empty()) item.name += " " + chosen[1][0]->text;
        }
    }
    return item;
}

inline int findBase(const GameData& data, const std::string& id) {
    const auto& b = data.items().bases;
    for (size_t i = 0; i < b.size(); i++)
        if (b[i].id == id) return static_cast<int>(i);
    return -1;
}
inline int findPotion(const GameData& data, const std::string& id) {
    const auto& p = data.items().potions;
    for (size_t i = 0; i < p.size(); i++)
        if (p[i].id == id) return static_cast<int>(i);
    return -1;
}
inline int findUnique(const GameData& data, const std::string& id) {
    const auto& u = data.items().uniques;
    for (size_t i = 0; i < u.size(); i++)
        if (u[i].id == id) return static_cast<int>(i);
    return -1;
}

/// A unique item: its base's implicit stats at that level plus its own (fixed ranges, not
/// level-scaled). Invalid if unknown.
inline Item makeUnique(const GameData& data, int uniqueIndex, int level, Random& rng, UidSource& uids) {
    Item item;
    const ItemsDef& d = data.items();
    if (uniqueIndex < 0 || uniqueIndex >= static_cast<int>(d.uniques.size())) return item;
    const UniqueDef& u = d.uniques[static_cast<size_t>(uniqueIndex)];
    const int baseIndex = findBase(data, u.base);
    if (baseIndex < 0) return item;
    item.uid = uids.next();
    item.kind = ItemKind::Gear;
    item.base = static_cast<int16_t>(baseIndex);
    item.unique = static_cast<int16_t>(uniqueIndex);
    item.rarity = ItemRarity::Unique;
    item.level = static_cast<uint8_t>(std::clamp(level, 1, 255));
    item.name = u.displayName;
    const int64_t scale = detail::levelScale(d, item.level);
    for (const StatRange& r : d.bases[static_cast<size_t>(baseIndex)].implicit) detail::addStat(item, r.stat, r.min, r.max, scale, true, rng);
    for (const StatRange& r : u.stats) detail::addStat(item, r.stat, r.min, r.max, 1000, false, rng);
    return item;
}

inline Item makePotion(const GameData& data, int potionIndex, UidSource& uids) {
    Item item;
    const auto& p = data.items().potions;
    if (potionIndex < 0 || potionIndex >= static_cast<int>(p.size())) return item;
    item.uid = uids.next();
    item.kind = ItemKind::Potion;
    item.base = static_cast<int16_t>(potionIndex);
    item.name = p[static_cast<size_t>(potionIndex)].displayName;
    return item;
}

/// A weighted pick among the potions allowed at that item level.
inline Item rollPotion(const GameData& data, int level, Random& rng, UidSource& uids) {
    const auto& p = data.items().potions;
    int64_t total = 0;
    for (const PotionDef& def : p) total += def.minLevel <= level ? std::max<int64_t>(0, detail::thousandths(def.weight)) : 0;
    if (total <= 0) return {};
    int64_t pick = rng.weightedPick(total);
    for (size_t i = 0; i < p.size(); i++) {
        const int64_t w = p[i].minLevel <= level ? std::max<int64_t>(0, detail::thousandths(p[i].weight)) : 0;
        if (w == 0) continue;
        pick -= w;
        if (pick < 0) return makePotion(data, static_cast<int>(i), uids);
    }
    return {};
}

inline Item makeGold(int amount, UidSource& uids) {
    Item item;
    if (amount <= 0) return item;
    item.uid = uids.next();
    item.kind = ItemKind::Gold;
    item.quantity = amount;
    item.name = std::to_string(amount) + " Gold";
    return item;
}

/// What a vendor asks for it (items.json prices; potions use their Price).
inline int price(const GameData& data, const Item& item) {
    const ItemsDef& d = data.items();
    if (item.kind == ItemKind::Potion) return std::max(d.potions[static_cast<size_t>(item.base)].price, 1);
    int statTotal = 0;
    for (const StatLine& line : item.stats) statTotal += std::abs(line.value);
    // Raw = base + perLevel * (level - 1) + perStat * stats, in thousandths, then the rarity scale.
    const int64_t raw = detail::thousandths(d.priceBase) + detail::thousandths(d.pricePerLevel) * std::max(item.level - 1, 0) +
                        detail::thousandths(d.pricePerStat) * statTotal;
    const int64_t scaled = raw * detail::thousandths(data.rarity(item.rarity).priceScale); // millionths
    return static_cast<int>(std::max<int64_t>(1, (scaled + 500000) / 1000000));
}

/// What a vendor pays for it.
inline int sellPrice(const GameData& data, const Item& item) {
    const int64_t scaled = int64_t{price(data, item)} * detail::thousandths(data.items().sellFraction);
    return static_cast<int>(std::max<int64_t>(1, (scaled + 500) / 1000));
}

/// "+5 Damage" (tooltip line).
inline std::string formatStat(const StatLine& line) {
    const std::string v = std::to_string(line.value);
    switch (line.stat) {
    case ItemStat::Damage: return "+" + v + " Damage";
    case ItemStat::Armor: return "+" + v + " Armor";
    case ItemStat::Life: return "+" + v + " to Life";
    case ItemStat::Mana: return "+" + v + " to Mana";
    case ItemStat::Count: break;
    }
    return {};
}

/// The equipment slot an item goes to (-1: not equippable).
inline int equipSlot(const GameData& data, const Item& item) {
    if (item.kind != ItemKind::Gear || item.base < 0) return -1;
    return static_cast<int>(data.items().bases[static_cast<size_t>(item.base)].type);
}

} // namespace items

// ---- the inventory -----------------------------------------------------------------------------

/// A hero's bag, equipment, belt and gold. Survives death and respawn. Every change bumps
/// `version` (the client saves its character when it changes).
struct Inventory {
    Bag bag;
    std::array<Item, ItemTuning::NumEquipSlots> equipped{};
    Belt belt;
    int gold = 0;
    uint32_t version = 0;

    void reset(const GameData& data) {
        *this = Inventory{};
        belt.assign(static_cast<size_t>(std::clamp(data.items().beltSlots, 1, ItemTuning::MaxBeltSlots)), {});
    }

    static int capacity(const GameData& data) { return std::max(1, data.items().bagSize); }
    bool bagFull(const GameData& data) const { return static_cast<int>(bag.size()) >= capacity(data); }

    int bagIndex(uint32_t uid) const {
        for (size_t i = 0; i < bag.size(); i++)
            if (bag[i].uid == uid) return static_cast<int>(i);
        return -1;
    }

    bool addToBag(const GameData& data, const Item& item) {
        if (!item.valid() || bagFull(data)) return false;
        bag.push_back(item);
        version++;
        return true;
    }

    bool removeFromBag(uint32_t uid, Item& out) {
        const int i = bagIndex(uid);
        if (i < 0) return false;
        out = std::move(bag[static_cast<size_t>(i)]);
        bag.erase(bag.begin() + i);
        version++;
        return true;
    }

    void addGold(int amount) {
        if (amount <= 0) return;
        gold = static_cast<int>(std::min<int64_t>(int64_t{gold} + amount, ItemTuning::MaxGold));
        version++;
    }

    bool spendGold(int amount) {
        if (amount < 0 || amount > gold) return false;
        gold -= amount;
        version++;
        return true;
    }

    /// Onto a column holding that potion with room, else an empty column; false if no room.
    bool addPotion(const GameData& data, int potion) {
        if (potion < 0 || potion >= static_cast<int>(data.items().potions.size())) return false;
        const int stack = std::max(data.items().beltStack, 1);
        int target = -1;
        for (size_t i = 0; i < belt.size() && target < 0; i++)
            if (belt[i].potion == potion && belt[i].count < stack) target = static_cast<int>(i);
        for (size_t i = 0; i < belt.size() && target < 0; i++)
            if (belt[i].empty()) target = static_cast<int>(i);
        if (target < 0) return false;
        BeltSlot& s = belt[static_cast<size_t>(target)];
        s.potion = static_cast<int16_t>(potion);
        s.count = static_cast<uint8_t>(s.count + 1);
        version++;
        return true;
    }

    /// Takes one potion from a belt column: its potions index, or -1.
    int takePotion(int slot) {
        if (slot < 0 || slot >= static_cast<int>(belt.size()) || belt[static_cast<size_t>(slot)].empty()) return -1;
        BeltSlot& s = belt[static_cast<size_t>(slot)];
        const int potion = s.potion;
        if (--s.count == 0) s = {};
        version++;
        return potion;
    }

    /// Equip a bag item (swaps with whatever is in its slot). True if the equipment changed.
    /// Puts an item straight into its equipment slot if that slot is empty (the second ring
    /// slot when the first is taken). For pickups.
    bool autoEquip(const GameData& data, const Item& item) {
        int slot = items::equipSlot(data, item);
        if (slot < 0 || !item.valid()) return false;
        if (slot == static_cast<int>(ItemType::Ring) && equipped[static_cast<size_t>(slot)].valid()) slot = ItemTuning::SecondRingSlot;
        if (equipped[static_cast<size_t>(slot)].valid()) return false;
        equipped[static_cast<size_t>(slot)] = item;
        version++;
        return true;
    }

    /// A potion in the bag goes into the belt, if the belt has room for it.
    bool beltFromBag(const GameData& data, uint32_t uid) {
        const int i = bagIndex(uid);
        if (i < 0 || bag[static_cast<size_t>(i)].kind != ItemKind::Potion) return false;
        if (!addPotion(data, bag[static_cast<size_t>(i)].base)) return false;
        bag.erase(bag.begin() + i);
        version++;
        return true;
    }

    bool equip(const GameData& data, uint32_t uid) {
        const int i = bagIndex(uid);
        if (i < 0) return false;
        int slot = items::equipSlot(data, bag[static_cast<size_t>(i)]);
        if (slot < 0) return false;
        if (slot == static_cast<int>(ItemType::Ring) && equipped[static_cast<size_t>(slot)].valid() && !equipped[ItemTuning::SecondRingSlot].valid())
            slot = ItemTuning::SecondRingSlot;
        Item previous = std::move(equipped[static_cast<size_t>(slot)]);
        equipped[static_cast<size_t>(slot)] = std::move(bag[static_cast<size_t>(i)]);
        if (previous.valid()) bag[static_cast<size_t>(i)] = std::move(previous);
        else bag.erase(bag.begin() + i);
        version++;
        return true;
    }

    /// Back to the bag (needs a free bag slot). True if the equipment changed.
    bool unequip(const GameData& data, int slot) {
        if (slot < 0 || slot >= ItemTuning::NumEquipSlots || !equipped[static_cast<size_t>(slot)].valid() || bagFull(data)) return false;
        bag.push_back(std::move(equipped[static_cast<size_t>(slot)]));
        equipped[static_cast<size_t>(slot)] = {};
        version++;
        return true;
    }

    /// Equipment totals for a stat.
    int equippedStat(ItemStat s) const {
        int total = 0;
        for (const Item& item : equipped) total += item.stat(s);
        return total;
    }
};

// ---- progression -------------------------------------------------------------------------------

struct Progression {
    int level = 1;
    int64_t xp = 0;
    int statPoints = 0;
    int skillPoints = 0;
    std::array<int, NumHeroStats> stats{};
    bg::FixedVector<int, DataLimits::Bosses> defeatedBosses; // GameData::characters() indices
    uint32_t version = 0;

    int stat(HeroStat s) const { return stats[static_cast<size_t>(s)]; }

    /// Adds experience; returns the number of levels gained.
    int addXp(const ProgressionDef& d, int64_t amount) {
        if (amount <= 0 || level >= d.maxLevel) return 0;
        xp += amount;
        const int old = level;
        while (level < d.maxLevel && xp >= d.xpToReach(level + 1)) {
            level++;
            statPoints += d.statPointsPerLevel;
            skillPoints += d.skillPointsPerLevel;
        }
        version++;
        return level - old;
    }

    bool spendStat(HeroStat s) {
        const int i = static_cast<int>(s);
        if (statPoints <= 0 || i < 0 || i >= NumHeroStats) return false;
        statPoints--;
        stats[static_cast<size_t>(i)]++;
        version++;
        return true;
    }

    bool defeated(int boss) const { return std::find(defeatedBosses.begin(), defeatedBosses.end(), boss) != defeatedBosses.end(); }
    bool markDefeated(int boss) {
        if (boss < 0 || defeated(boss)) return false;
        defeatedBosses.push_back(boss);
        version++;
        return true;
    }
};

// ---- wire encoding (snapshots, saves, messages) ----------------------------------------------

template <class W>
void writeItem(W& w, const Item& item) {
    w.u32(item.uid);
    if (item.uid == 0) return;
    w.u8(static_cast<uint8_t>(item.kind));
    w.i16(item.base);
    w.i16(item.unique);
    w.u8(static_cast<uint8_t>(item.rarity));
    w.u8(item.level);
    w.u32(static_cast<uint32_t>(item.quantity));
    w.str(item.name);
    w.u8(static_cast<uint32_t>(std::min<size_t>(item.stats.size(), 255)));
    for (size_t i = 0; i < item.stats.size() && i < 255; i++) {
        const StatLine& line = item.stats[i];
        w.u8(static_cast<uint32_t>(line.stat) | (line.implicit ? 0x80u : 0u));
        w.i32(line.value);
    }
}

inline bool readItem(Reader& r, Item& item) {
    item = {};
    item.uid = r.u32();
    if (item.uid == 0) return r.ok();
    item.kind = static_cast<ItemKind>(r.u8());
    item.base = r.i16();
    item.unique = r.i16();
    item.rarity = static_cast<ItemRarity>(r.u8());
    item.level = r.u8();
    item.quantity = static_cast<int32_t>(r.u32());
    item.name = r.str();
    const size_t lines = r.u8();
    if (lines > StatLines::capacity()) return false;
    for (size_t i = 0; i < lines && r.ok(); i++) {
        const uint8_t s = r.u8();
        StatLine line;
        line.stat = static_cast<ItemStat>(s & 0x7F);
        line.implicit = (s & 0x80) != 0;
        line.value = r.i32();
        item.stats.push_back(line);
    }
    return r.ok() && item.kind <= ItemKind::Gold && item.rarity < ItemRarity::Count;
}

/// Is a received item consistent with this game's data (indices in range)?
inline bool itemFits(const GameData& data, const Item& item) {
    const ItemsDef& d = data.items();
    switch (item.kind) {
    case ItemKind::Gear:
        if (item.base < 0 || item.base >= static_cast<int>(d.bases.size())) return false;
        if (item.unique >= static_cast<int>(d.uniques.size())) return false;
        for (const StatLine& line : item.stats)
            if (line.stat >= ItemStat::Count) return false;
        return true;
    case ItemKind::Potion: return item.base >= 0 && item.base < static_cast<int>(d.potions.size());
    case ItemKind::Gold: return item.quantity > 0;
    case ItemKind::None: return false;
    }
    return false;
}

inline const char* toString(HeroStat s) {
    switch (s) {
    case HeroStat::Strength: return "Strength";
    case HeroStat::Dexterity: return "Dexterity";
    case HeroStat::Vitality: return "Vitality";
    case HeroStat::Energy: return "Energy";
    case HeroStat::Count: break;
    }
    return "";
}

inline const char* slotName(int slot) {
    if (slot == ItemTuning::SecondRingSlot) return "Ring";
    if (slot < 0 || slot >= static_cast<int>(ItemType::Count)) return "";
    return toString(static_cast<ItemType>(slot));
}

} // namespace andesite
