#include "menus.hpp"

#include <algorithm>

#include "sounds.hpp"

namespace psx {

using namespace andesite;
using Align = Screen::Align;
using O = bg::ScalarOps<Scalar>;

namespace {
constexpr int Left = 16, Right = Screen::Width - 16, Middle = Screen::Width / 2;
constexpr int DetailsTop = 125, TotalsTop = 201, HelpTop = 213;
constexpr int CellWidth = 27, CellStep = 29;

/// Value * scale * (1 + perRank * (rank - 1)), rounded.
int atRank(Num value, Num scale, Num perRank, int rank) {
    const int64_t base = scaledNum(value, 1000) * scaledNum(scale, 1000) / 1000;
    return static_cast<int>((base * (1000 + scaledNum(perRank, 1000) * std::max(rank - 1, 0)) + 500000) / 1000000);
}
} // namespace

void Menus::open(Page page) {
    if (!isOpen()) sounds.play("UI.Open");
    page_ = page;
    cursor_ = 0;
    layOut();
    // The bag is where things are done; what is worn is above it.
    for (int i = 0; i < count_; i++)
        if (cells_[i].what == What::Bag) {
            cursor_ = i;
            break;
        }
}

void Menus::close() {
    page_ = Page::None;
    sounds.play("UI.Close");
}

void Menus::openShop(int npc) {
    npc_ = npc;
    const auto& greetings = vendorDef().greetings;
    greeting_ = greetings.empty() ? "" : greetings[greetings_++ % greetings.size()].c_str();
    request(ClientMessage::Greet, npc, 0);
    open(Page::Buy);
}

void Menus::turn(int by) {
    switch (page_) {
    case Page::Inventory: return open(by > 0 ? Page::Character : Page::Game);
    case Page::Character: return open(by > 0 ? Page::Game : Page::Inventory);
    case Page::Game: return open(by > 0 ? Page::Inventory : Page::Character);
    case Page::Buy: return open(Page::Sell);
    case Page::Sell: return open(Page::Buy);
    case Page::Ending:
    case Page::None: break;
    }
}

void Menus::add(int x, int y, int w, int h, What what, int index) {
    if (count_ < MaxCells) cells_[count_++] = {static_cast<int16_t>(x), static_cast<int16_t>(y), static_cast<uint8_t>(w), static_cast<uint8_t>(h), what, static_cast<uint8_t>(index)};
}

void Menus::addGrid(int y, What what, int count) {
    for (int i = 0; i < count; i++) add(Left + i % Columns * CellStep, y + i / Columns * 18, CellWidth, 16, what, i);
}

void Menus::layOut() {
    count_ = 0;
    switch (page_) {
    case Page::Inventory:
        addGrid(31, What::Worn, ItemTuning::NumEquipSlots);
        [[fallthrough]];
    case Page::Sell: addGrid(52, What::Bag, Inventory::capacity(sim_.data())); break;
    case Page::Buy: {
        const auto& potions = sim_.data().items().potions;
        int shown = 0;
        for (size_t i = 0; i < potions.size(); i++) {
            const auto& sold = vendorDef().potions;
            if (std::find(sold.begin(), sold.end(), potions[i].id) != sold.end()) add(Left + shown++ * CellStep, 52, CellWidth, 16, What::Potion, static_cast<int>(i));
        }
        addGrid(70, What::Stock, 3 * Columns);
        break;
    }
    case Page::Character:
        for (int i = 0; i < NumHeroStats; i++) add(Left, 68 + i * 12, 11, 10, What::Stat, i);
        for (int i = 0; i < MaxHeroSkills && i < static_cast<int>(sim_.data().progression().skills.size()); i++) add(Left, 144 + i * 22, 11, 10, What::Skill, i);
        break;
    case Page::Game:
        for (int i = 0; i < 6; i++) add(Middle - 60, 60 + i * 20, 120, 14, static_cast<What>(static_cast<int>(What::Resume) + i), 0);
        break;
    case Page::Ending:
        add(Middle - 60, 172, 120, 14, What::Resume, 0);
        add(Middle - 60, 190, 120, 14, What::Leave, 0);
        break;
    case Page::None: break;
    }
    cursor_ = std::clamp(cursor_, 0, std::max(count_ - 1, 0));
}

/// To the nearest cell that way, straight ahead rather than aside.
void Menus::move(int dx, int dy) {
    const Cell& from = cells_[cursor_];
    int best = -1, bestCost = 0;
    for (int i = 0; i < count_; i++) {
        const int x = cells_[i].x - from.x, y = cells_[i].y - from.y;
        const int ahead = x * dx + y * dy, aside = std::abs(x * dy) + std::abs(y * dx);
        if (ahead <= 0 || (dx != 0 && y != 0)) continue; // left and right stay in the row
        const int cost = ahead + aside * 3;
        if (best < 0 || cost < bestCost) {
            best = i;
            bestCost = cost;
        }
    }
    if (best >= 0) cursor_ = best;
}

void Menus::request(ClientMessage type, int small, uint32_t arg) { sim_.request(Hero, {type, static_cast<uint8_t>(small), arg}); }

const Item* Menus::itemAt(const Cell& cell) {
    const auto n = static_cast<size_t>(cell.index);
    const Item* item = nullptr;
    switch (cell.what) {
    case What::Worn: item = &hero().inv.equipped[n]; break;
    case What::Bag: item = n < hero().inv.bag.size() ? &hero().inv.bag[n] : nullptr; break;
    case What::Stock: item = n < vendor().stock.size() ? &vendor().stock[n] : nullptr; break;
    case What::Potion:
        forSale_ = {};
        forSale_.uid = 1;
        forSale_.kind = ItemKind::Potion;
        forSale_.base = static_cast<int16_t>(cell.index);
        forSale_.name = sim_.data().items().potions[n].displayName;
        item = &forSale_;
        break;
    default: break;
    }
    return item != nullptr && item->valid() ? item : nullptr;
}

/// Left and right on a volume.
bool Menus::adjust(int by) {
    if (count_ == 0 || (cells_[cursor_].what != What::Music && cells_[cursor_].what != What::Effects)) return false;
    const bool music = cells_[cursor_].what == What::Music;
    sounds.setVolumes(sounds.effects() + (music ? 0 : by), sounds.music() + (music ? by : 0));
    if (!music) sounds.play("Item.PickUp");
    return true;
}

/// Cross, or the `second` thing one can do: Square.
void Menus::act(bool second) {
    if (count_ == 0) return;
    const Cell& cell = cells_[cursor_];
    if (cell.what == What::Stat || cell.what == What::Skill) {
        if (!second) request(cell.what == What::Stat ? ClientMessage::SpendStat : ClientMessage::SpendSkill, cell.index, 0);
        return;
    }
    if (cell.what == What::Music || cell.what == What::Effects) return;
    if (cell.what == What::Resume || cell.what == What::Save || cell.what == What::Log || cell.what == What::Leave) {
        if (second) return;
        if (cell.what != What::Resume) wish_ = cell.what == What::Save ? Wish::Save : cell.what == What::Log ? Wish::Log : Wish::Leave;
        if (cell.what == What::Resume || cell.what == What::Leave) close();
        return;
    }
    const Item* item = itemAt(cell);
    if (item == nullptr) return;
    const uint32_t uid = item->uid;
    if (cell.what == What::Worn) {
        if (!second) request(ClientMessage::Unequip, cell.index, 0);
    } else if (cell.what == What::Potion) {
        if (!second) request(ClientMessage::BuyPotion, npc_, cell.index);
    } else if (cell.what == What::Stock) {
        if (!second) request(ClientMessage::Buy, npc_, uid);
    } else if (page_ == Page::Sell) {
        if (!second) request(ClientMessage::Sell, npc_, uid);
    } else {
        request(second ? ClientMessage::Drop : ClientMessage::Equip, 0, uid);
    }
}

void Menus::update(const Pad& pad) {
    if (pad.pressed(PAD_START) || pad.pressed(PAD_CIRCLE)) return close();
    if (pad.pressed(PAD_L1)) return turn(-1);
    if (pad.pressed(PAD_R1)) return turn(1);
    if (pad.repeated(PAD_UP)) move(0, -1);
    if (pad.repeated(PAD_DOWN)) move(0, 1);
    if (pad.repeated(PAD_LEFT) && !adjust(-1)) move(-1, 0);
    if (pad.repeated(PAD_RIGHT) && !adjust(1)) move(1, 0);
    if (pad.pressed(PAD_CROSS)) act(false);
    if (pad.pressed(PAD_SQUARE)) act(true);
}

// What is drawn first is on top.
void Menus::draw(Screen& screen) {
    if (!isOpen()) return;
    const bool shop = page_ == Page::Buy || page_ == Page::Sell;
    if (page_ == Page::Ending) {
        drawEnding(screen);
    } else {
        auto tab = [&](int x, const char* name, Page page) { screen.text(x, 15, name, page == page_ ? style::Title : style::Dim, Align::Center); };
        if (shop) {
            tab(Middle - 50, "Buy", Page::Buy);
            tab(Middle + 50, "Sell", Page::Sell);
        } else {
            tab(Middle - 80, "Inventory", Page::Inventory);
            tab(Middle, "Character", Page::Character);
            tab(Middle + 80, "Game", Page::Game);
        }
        screen.text(Left, 15, "L1", style::Dim);
        screen.text(Right, 15, "R1", style::Dim, Align::Right);
        if (page_ == Page::Character) drawCharacter(screen);
        else if (page_ == Page::Game) drawOptions(screen);
        else drawItems(screen);
    }
    screen.bar(10, 10, Screen::Width - 20, Screen::Height - 20, style::Panel);
    screen.bar(9, 9, Screen::Width - 18, Screen::Height - 18, style::Rim);
}

void Menus::drawItems(Screen& screen) {
    const GameData& data = sim_.data();
    const Cell chosen = cells_[cursor_];
    const Item* item = itemAt(chosen);

    if (page_ != Page::Inventory) wrapped(screen, Left, 30, Right - Left, page_ == Page::Buy ? greeting_ : "What have you brought?", style::Dim, 2);

    if (item != nullptr) {
        const bool buying = chosen.what == What::Stock || chosen.what == What::Potion;
        drawDetails(screen, *item, Left, nullptr, buying ? items::price(data, *item) : page_ == Page::Sell ? items::sellPrice(data, *item) : 0);
        // Beside it, what it would replace.
        const int slot = chosen.what == What::Worn ? -1 : items::equipSlot(data, *item);
        if (slot >= 0) {
            const Item& worn = hero().inv.equipped[static_cast<size_t>(slot)];
            if (worn.valid()) drawDetails(screen, worn, Middle + 4, "You wear", 0);
        }
    } else if (chosen.what == What::Worn) {
        Line line;
        line << slotName(chosen.index) << ": nothing";
        screen.text(Left, DetailsTop, line, style::Dim);
    }

    const auto& attr = hero().attr;
    const int armor = O::floorToInt(attr.armor), scale = std::max(1, static_cast<int>(roundNum(data.items().armorScale)));
    Line totals, gold, help;
    totals << "Damage +" << O::floorToInt(attr.bonusDamage) << "   Armor " << armor << " (-" << (200 * armor + scale + armor) / (2 * (scale + armor)) << "%)";
    gold << "Gold " << hero().inv.gold;
    screen.text(Left, TotalsTop, totals, style::Text);
    screen.text(Right, TotalsTop, gold, style::Gold, Align::Right);
    const char cross[] = {font::Cross, ' ', '\0'}, square[] = {font::Square, ' ', '\0'}, circle[] = {font::Circle, ' ', '\0'};
    if (item != nullptr) {
        help << cross;
        if (page_ == Page::Buy) help << "buy";
        else if (page_ == Page::Sell) help << "sell";
        else if (chosen.what == What::Worn) help << "take off";
        else help << (item->kind == ItemKind::Potion ? "to the belt" : "wear") << "   " << square << "drop";
        help << "   ";
    }
    help << circle << "close";
    screen.text(Middle, HelpTop, help, style::Dim, Align::Center);

    for (int i = 0; i < count_; i++) {
        const Cell& c = cells_[i];
        const Item* in = itemAt(c);
        const Rgb rim = i == cursor_ ? style::Chosen : in != nullptr ? look_.text(*in).shaded(70) : style::Rim.shaded(45);
        if (in != nullptr) screen.text(c.x + c.w / 2, c.y + 4, look_.shortName(*in), look_.text(*in), Align::Center);
        screen.bar(c.x, c.y, c.w, c.h, in != nullptr ? look_.fill(*in) : style::Empty);
        screen.bar(c.x - 1, c.y - 1, c.w + 2, c.h + 2, rim);
        if (i == cursor_) screen.bar(c.x - 2, c.y - 2, c.w + 4, c.h + 4, rim);
    }
}

/// As the PC's tooltip.
void Menus::drawDetails(Screen& screen, const Item& item, int x, const char* heading, int price) {
    const ItemsDef& d = sim_.data().items();
    constexpr int Width = Middle - Left - 8;
    int y = DetailsTop;
    if (heading != nullptr) {
        screen.text(x, y, heading, style::Dim);
        y += 10;
    }
    y = wrapped(screen, x, y, Width, item.name.c_str(), look_.text(item), 2);
    if (price > 0) {
        Line line;
        line << (page_ == Page::Sell ? "Sells for " : "Costs ") << price << " gold";
        screen.text(x, y, line, page_ == Page::Buy && price > hero().inv.gold ? style::Bad : style::Gold);
        y += 10;
    }
    if (item.kind == ItemKind::Potion) {
        const PotionDef& p = d.potions[static_cast<size_t>(item.base)];
        auto restores = [&](const Num& amount, const char* what) {
            if (amount.num <= 0) return;
            Line line;
            line << "Restores " << static_cast<int>(roundNum(amount)) << what;
            if (p.duration.num > 0) line << " over " << p.duration << " seconds";
            screen.text(x, y, line, style::Plain);
            y += 10;
        };
        restores(p.life, " life");
        restores(p.mana, " mana");
        return;
    }
    if (item.kind != ItemKind::Gear || item.base < 0) return;
    const ItemBaseDef& base = d.bases[static_cast<size_t>(item.base)];
    Line kind;
    if (item.rarity == ItemRarity::Rare || item.rarity == ItemRarity::Unique) kind << base.displayName << ", ";
    kind << toString(base.type) << ", level " << item.level;
    screen.text(x, y, kind, style::Dim);
    y += 10;
    for (const StatLine& s : item.stats) {
        if (y >= TotalsTop - 5) break;
        screen.text(x, y, items::formatStat(s).c_str(), s.implicit ? style::Plain : style::Affix);
        y += 10;
    }
    if (item.unique >= 0 && y < TotalsTop - 5 && heading == nullptr)
        wrapped(screen, x, y, Width, d.uniques[static_cast<size_t>(item.unique)].flavor.c_str(), style::Dim, (TotalsTop - y) / 10);
}

void Menus::drawOptions(Screen& screen) {
    for (int i = 0; i < count_; i++) {
        const Cell& c = cells_[i];
        if (c.what == What::Music || c.what == What::Effects) {
            // A bar over the whole cell, with the name on it.
            const bool music = c.what == What::Music;
            const int level = music ? sounds.music() : sounds.effects();
            screen.text(Middle, c.y + 3, music ? "Music" : "Effects", i == cursor_ ? style::Chosen : style::Text, Align::Center);
            if (level > 0) screen.bar(c.x, c.y, c.w * level / Sounds::Loudest, c.h, i == cursor_ ? Rgb{120, 88, 44} : Rgb{74, 58, 38});
            screen.bar(c.x, c.y, c.w, c.h, style::Empty);
            screen.bar(c.x - 1, c.y - 1, c.w + 2, c.h + 2, i == cursor_ ? style::Chosen : style::Rim.shaded(60));
            continue;
        }
        const char* name = c.what == What::Resume ? (page_ == Page::Ending ? "Keep playing" : "Resume") : c.what == What::Save ? "Save" : c.what == What::Log ? "Log (QR code)" : "Leave game";
        screen.text(Middle, c.y + 3, name, i == cursor_ ? style::Chosen : style::Dim, Align::Center);
        if (i != cursor_) continue;
        screen.bar(c.x, c.y, c.w, c.h, {58, 44, 30});
        screen.bar(c.x - 1, c.y - 1, c.w + 2, c.h + 2, style::Rim);
    }
}

void Menus::drawEnding(Screen& screen) {
    const EndingDef ending = sim_.data().activeEnding();
    wrapped(screen, Left + 8, 90, Right - Left - 16, ending.message.c_str(), style::Text, 8);
    const char* title = ending.title.empty() ? "Thank you for playing" : ending.title.c_str();
    screen.text(Middle, 46, title, style::Gold, Align::Center, screen.textWidth(title) * 2 < Right - Left ? 2 : 1);
    drawOptions(screen);
}

void Menus::drawCharacter(Screen& screen) {
    const GameData& data = sim_.data();
    const ProgressionDef& p = data.progression();
    const auto& h = hero();
    const CharacterStats& stats = data.character("Hero");

    auto plus = [&](int index, bool possible) {
        const Cell& c = cells_[index];
        const bool chosen = index == cursor_;
        if (possible) screen.text(c.x + c.w / 2 + 1, c.y + 1, "+", style::Gold, Align::Center);
        screen.bar(c.x, c.y, c.w, c.h, possible ? Rgb{110, 88, 48} : style::Empty);
        screen.bar(c.x - 1, c.y - 1, c.w + 2, c.h + 2, chosen ? style::Chosen : style::Rim.shaded(60));
    };
    auto heading = [&](int y, const char* what, int points) {
        Line line;
        line << what;
        if (points > 0) line << " - " << points << (points == 1 ? " point" : " points") << " to spend";
        screen.text(Left, y, line, style::Good);
    };

    Line title, experience, totals;
    title << stats.displayName << " - Level " << h.prog.level;
    experience << "Experience " << static_cast<int>(h.prog.xp);
    if (h.prog.level < p.maxLevel) experience << " / " << static_cast<int>(p.xpToReach(h.prog.level + 1));
    screen.text(Left, 31, title, style::Title);
    screen.text(Left, 42, experience, style::Text);

    heading(56, "Attributes", h.prog.statPoints);
    const Num per[NumHeroStats] = {p.damagePerStrength, p.armorPerDexterity, p.lifePerVitality, p.manaPerEnergy};
    static constexpr const char* What[NumHeroStats] = {" damage", " armor", " life", " mana"};
    for (int i = 0; i < NumHeroStats; i++) {
        const int y = cells_[i].y + 1;
        Line value, info;
        value << h.prog.stats[static_cast<size_t>(i)];
        info << "+" << per[i] << What[i] << " per point";
        plus(i, h.prog.statPoints > 0);
        screen.text(Left + 18, y, toString(static_cast<HeroStat>(i)), style::Text);
        screen.text(Left + 100, y, value, style::Text, Align::Right);
        screen.text(Left + 120, y, info, style::Dim);
    }
    totals << "Damage +" << O::floorToInt(h.attr.bonusDamage) << "   Armor " << O::floorToInt(h.attr.armor) << "   Life " << O::floorToInt(h.attr.maxHealth) << "   Mana "
           << O::floorToInt(h.attr.maxMana);
    screen.text(Left, 118, totals, style::Text);

    heading(132, "Skills", h.prog.skillPoints);
    for (int i = NumHeroStats; i < count_; i++) {
        const auto n = static_cast<size_t>(cells_[i].index);
        const SkillDef& skill = p.skills[n];
        const AbilityStats* a = data.findAbility(skill.ability);
        const int rank = h.ranks[n], y = cells_[i].y + 1;
        const bool locked = h.prog.level < skill.requiredLevel;
        plus(i, h.prog.skillPoints > 0 && !locked && rank < skill.maxRank);
        Line state, info;
        if (locked) state << "Level " << skill.requiredLevel;
        else state << "Rank " << rank << " / " << skill.maxRank;
        screen.text(Left + 18, y, a != nullptr ? a->displayName.c_str() : skill.ability.c_str(), rank > 0 ? style::Text : style::Dim);
        screen.text(Left + 120, y, state, locked ? style::Dim : style::Text);
        if (a == nullptr) continue;
        const bool heals = a->damage.num <= 0;
        auto amount = [&](int k) { return heals ? atRank(a->heal, num(1), a->healPerRank, k) : atRank(a->damage, stats.damageScale, a->damagePerRank, k); };
        info << (heals ? "Heals " : "Damage ") << amount(std::max(rank, 1));
        if (rank > 0) info << " (next rank " << amount(rank + 1) << ")";
        info << "   Mana " << a->manaCost;
        screen.text(Left + 18, y + 10, info, style::Dim);
    }
    const char help[] = {font::Cross, ' ', 's', 'p', 'e', 'n', 'd', ' ', 'a', ' ', 'p', 'o', 'i', 'n', 't', ' ', ' ', ' ', font::Circle, ' ', 'c', 'l', 'o', 's', 'e', '\0'};
    screen.text(Middle, HelpTop, help, style::Dim, Align::Center);
}

} // namespace psx
