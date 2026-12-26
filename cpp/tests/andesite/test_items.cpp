// Items, the inventory, progression, the town's vendor and character saves. The first tests are
// ports of the original's automation tests (AndesiteSun.Items.Generation, Progression.XpCurve);
// the rest drive the simulation with reliable requests, as the client sends them.
#include <doctest/doctest.h>

#include <set>
#include <vector>

#include "andesite/items.hpp"
#include "andesite/save.hpp"
#include "andesite/simulation.hpp"
#include "harness.hpp"

using namespace andesite;

namespace {

template <class S>
struct Town {
    GameSimulation<S> sim{atest::gameData(), 1234};
    int tick = 0;
    HeroCommand command{};

    Town() {
        sim.onPlayerJoined(0);
        command.travelSeq = hero().motion.travelSeq;
    }
    const HeroState<S>& hero() const { return sim.heroState(0); }
    void step(int ticks = 1) {
        for (int i = 0; i < ticks; i++) {
            const bg::PlayerInput<HeroCommand> input{0, command};
            sim.tick(++tick, std::span<const bg::PlayerInput<HeroCommand>>(&input, 1));
        }
    }
    void request(ClientMessage type, uint8_t small = 0, uint32_t arg = 0) { sim.onMessage(0, encodeRequest({type, small, arg})); }
    /// Moves the hero to the vendor (it trades within TalkRange).
    void goToVendor() {
        const Npc& n = sim.npcs()[0];
        sim.teleport(0, 0, {n.position.x + n.radius + 80, n.position.y});
        command.travelSeq = hero().motion.travelSeq;
    }
    double health() const { return static_cast<double>(bg::ScalarOps<S>::toFloat(hero().attr.health)); }
    double maxHealth() const { return static_cast<double>(bg::ScalarOps<S>::toFloat(hero().attr.maxHealth)); }
};

Item rollWith(uint64_t seed, int level, const ItemRarity* rarity = nullptr) {
    Random rng(seed);
    items::UidSource uids;
    return items::roll(atest::gameData(), level, rng, uids, rarity);
}

} // namespace

TEST_CASE("items: rolls are deterministic, valid, and follow their rarity") {
    const GameData& data = atest::gameData();
    REQUIRE(!data.items().bases.empty());
    REQUIRE(!data.items().affixes.empty());
    int counts[3] = {0, 0, 0};
    items::UidSource uids;
    std::set<uint32_t> seen;
    for (uint64_t seed = 1; seed <= 300; seed++) {
        const int level = 1 + static_cast<int>(seed % 6);
        Random a(seed), b(seed);
        const Item x = items::roll(data, level, a, uids);
        const Item y = items::roll(data, level, b, uids);
        CHECK(x.sameRoll(y));
        CHECK(x.valid());
        CHECK(!x.name.empty());
        CHECK(seen.insert(x.uid).second);
        seen.insert(y.uid);
        REQUIRE(x.base >= 0);
        const ItemBaseDef& base = data.items().bases[static_cast<size_t>(x.base)];
        int implicit = 0, affixLines = 0;
        for (const StatLine& line : x.stats) {
            CHECK(line.value > 0);
            (line.implicit ? implicit : affixLines)++;
        }
        CHECK(implicit == static_cast<int>(base.implicit.size()));
        // Affixes of the same stat merge into one line, so lines <= affixes rolled.
        CHECK(affixLines <= data.rarity(x.rarity).maxAffixes);
        if (x.rarity == ItemRarity::Normal) CHECK(affixLines == 0);
        else CHECK(affixLines > 0);
        REQUIRE(static_cast<int>(x.rarity) != static_cast<int>(ItemRarity::Unique));
        counts[static_cast<int>(x.rarity)]++;
    }
    MESSAGE("300 rolls: " << counts[0] << " normal, " << counts[1] << " magic, " << counts[2] << " rare");
    CHECK(counts[0] > 0);
    CHECK(counts[1] > 0);
    CHECK(counts[2] > 0);

    // A higher item level never lowers the stat ranges: the same roll at levels 1 and 5.
    const ItemRarity rare = ItemRarity::Rare;
    for (uint64_t seed = 1; seed <= 50; seed++) {
        const Item low = rollWith(seed, 1, &rare);
        const Item high = rollWith(seed, 5, &rare);
        CHECK(low.base == high.base);
        for (int s = 0; s < static_cast<int>(ItemStat::Count); s++) CHECK(high.stat(static_cast<ItemStat>(s)) >= low.stat(static_cast<ItemStat>(s)));
    }
}

TEST_CASE("items: uniques, potions, gold and prices") {
    const GameData& data = atest::gameData();
    Random rng(7);
    items::UidSource uids;
    REQUIRE(!data.items().uniques.empty());
    const Item unique = items::makeUnique(data, 0, 3, rng, uids);
    REQUIRE(unique.valid());
    CHECK(static_cast<int>(unique.rarity) == static_cast<int>(ItemRarity::Unique));
    CHECK(unique.name == data.items().uniques[0].displayName);
    CHECK(!items::makeUnique(data, 999, 3, rng, uids).valid());

    const Item potion = items::rollPotion(data, 1, rng, uids);
    REQUIRE(potion.valid());
    CHECK(static_cast<int>(potion.kind) == static_cast<int>(ItemKind::Potion));
    CHECK(data.items().potions[static_cast<size_t>(potion.base)].minLevel <= 1);
    CHECK(items::price(data, potion) == data.items().potions[static_cast<size_t>(potion.base)].price);

    const Item gold = items::makeGold(42, uids);
    CHECK(static_cast<int>(gold.kind) == static_cast<int>(ItemKind::Gold));
    CHECK(gold.name == "42 Gold");
    CHECK(!items::makeGold(0, uids).valid());

    // Price = (base + perLevel * (level-1) + perStat * stats) * rarity scale; sell = a fraction.
    Item sword;
    sword.uid = 1;
    sword.kind = ItemKind::Gear;
    sword.base = 0;
    sword.level = 3;
    sword.rarity = ItemRarity::Magic;
    sword.stats = {{ItemStat::Damage, 5, true}, {ItemStat::Life, 10, false}};
    const ItemsDef& d = data.items();
    const double raw = (static_cast<double>(d.priceBase.num) / static_cast<double>(d.priceBase.den)) +
                       (static_cast<double>(d.pricePerLevel.num) / static_cast<double>(d.pricePerLevel.den)) * 2 +
                       (static_cast<double>(d.pricePerStat.num) / static_cast<double>(d.pricePerStat.den)) * 15;
    const Num scale = data.rarity(ItemRarity::Magic).priceScale;
    CHECK(items::price(data, sword) == static_cast<int>(std::lround(raw * static_cast<double>(scale.num) / static_cast<double>(scale.den))));
    CHECK(items::sellPrice(data, sword) < items::price(data, sword));
    CHECK(items::sellPrice(data, sword) >= 1);
}

TEST_CASE("progression: the experience curve") {
    const ProgressionDef& p = atest::gameData().progression();
    CHECK(p.maxLevel >= 2);
    CHECK(p.xpToReach(1) == 0);
    int64_t previous = 0;
    for (int level = 2; level <= p.maxLevel; level++) {
        const int64_t step = p.xpToReach(level) - p.xpToReach(level - 1);
        CHECK(step > 0);
        CHECK(step >= previous);
        previous = step;
    }
    // The whole curve for the shipped tuning, round(100 * n^1.5) summed: saves depend on it.
    const std::vector<int64_t> expected = {
        0,     0,     100,   383,   903,   1703,  2821,  4291,   6143,   8406,   11106,  14268,  17916,  22073,  26760,  31998,
        37807, 44207, 51216, 58853, 67135, 76079, 85702, 96021,  107051, 118809, 131309, 144566, 158596, 173412, 189029, 205461};
    CHECK(p.xpTable == expected);
    CHECK(p.xpToReach(p.maxLevel) < INT32_MAX);
    for (const SkillDef& skill : p.skills) CHECK(atest::gameData().findAbility(skill.ability) != nullptr);
}

TEST_CASE("inventory: bag, equipment slots, belt stacks and gold") {
    const GameData& data = atest::gameData();
    Inventory inv;
    inv.reset(data);
    CHECK(static_cast<int>(inv.belt.size()) == data.items().beltSlots);

    items::UidSource uids;
    const auto gear = [&](ItemType type, int damage) {
        Item i;
        i.uid = uids.next();
        i.kind = ItemKind::Gear;
        for (size_t b = 0; b < data.items().bases.size(); b++)
            if (data.items().bases[b].type == type) i.base = static_cast<int16_t>(b);
        i.stats = {{ItemStat::Damage, damage, true}};
        i.name = "test";
        return i;
    };
    const Item ring1 = gear(ItemType::Ring, 1), ring2 = gear(ItemType::Ring, 2), ring3 = gear(ItemType::Ring, 4);
    REQUIRE(ring1.base >= 0);
    CHECK(inv.addToBag(data, ring1));
    CHECK(inv.addToBag(data, ring2));
    CHECK(inv.addToBag(data, ring3));
    CHECK(inv.equip(data, ring1.uid));
    CHECK(inv.equip(data, ring2.uid)); // the second ring slot
    CHECK(inv.equipped[static_cast<size_t>(ItemType::Ring)].uid == ring1.uid);
    CHECK(inv.equipped[ItemTuning::SecondRingSlot].uid == ring2.uid);
    CHECK(inv.equippedStat(ItemStat::Damage) == 3);
    CHECK(inv.equip(data, ring3.uid)); // both full: swaps with the first
    CHECK(inv.equippedStat(ItemStat::Damage) == 6);
    REQUIRE(inv.bag.size() == 1);
    CHECK(inv.bag[0].uid == ring1.uid);
    CHECK(inv.unequip(data, ItemTuning::SecondRingSlot));
    CHECK(inv.bag.size() == 2);
    CHECK(!inv.unequip(data, ItemTuning::SecondRingSlot)); // empty now

    // Belt: stacks of one kind up to BeltStack, then the next empty column.
    const int stack = data.items().beltStack;
    for (int i = 0; i < stack + 1; i++) CHECK(inv.addPotion(data, 0));
    CHECK(inv.belt[0].count == stack);
    CHECK(inv.belt[1].potion == 0);
    CHECK(inv.belt[1].count == 1);
    CHECK(inv.takePotion(1) == 0);
    CHECK(inv.belt[1].empty());
    CHECK(inv.takePotion(1) == -1);

    inv.addGold(ItemTuning::MaxGold);
    inv.addGold(100);
    CHECK(inv.gold == ItemTuning::MaxGold);
    CHECK(!inv.spendGold(ItemTuning::MaxGold + 1));
    CHECK(inv.spendGold(10));

    // Bag capacity.
    Inventory full;
    full.reset(data);
    for (int i = 0; i < Inventory::capacity(data); i++) CHECK(full.addToBag(data, gear(ItemType::Helm, 1)));
    CHECK(!full.addToBag(data, gear(ItemType::Helm, 1)));
}

TEST_CASE_TEMPLATE("items: equipment and stat points change the hero's attributes", S, bg::Fixed12, float) {
    Town<S> t;
    const double baseLife = t.maxHealth();
    Item helm;
    helm.kind = ItemKind::Gear;
    for (size_t b = 0; b < atest::gameData().items().bases.size(); b++)
        if (atest::gameData().items().bases[b].type == ItemType::Helm) helm.base = static_cast<int16_t>(b);
    helm.stats = {{ItemStat::Life, 25, false}, {ItemStat::Armor, 7, true}};
    REQUIRE(t.sim.giveItem(0, helm));
    const uint32_t uid = t.hero().inv.bag[0].uid;
    t.request(ClientMessage::Equip, 0, uid);
    CHECK(t.hero().inv.bag.empty());
    CHECK(t.maxHealth() == doctest::Approx(baseLife + 25));
    CHECK(static_cast<double>(bg::ScalarOps<S>::toFloat(t.hero().attr.armor)) == doctest::Approx(7));
    t.request(ClientMessage::Unequip, static_cast<uint8_t>(ItemType::Helm));
    CHECK(t.maxHealth() == doctest::Approx(baseLife));

    // Levelling: points, life per level, refill; then a point in Vitality.
    const ProgressionDef& p = atest::gameData().progression();
    t.sim.hurtHero(0, 20);
    t.sim.giveXp(0, p.xpToReach(3));
    CHECK(t.hero().prog.level == 3);
    CHECK(t.hero().prog.statPoints == 2 * p.statPointsPerLevel);
    CHECK(t.hero().prog.skillPoints == 2 * p.skillPointsPerLevel);
    const double perLevel = static_cast<double>(p.lifePerLevel.num) / static_cast<double>(p.lifePerLevel.den);
    CHECK(t.maxHealth() == doctest::Approx(baseLife + 2 * perLevel).epsilon(0.01));
    CHECK(t.health() == doctest::Approx(t.maxHealth())); // refilled
    const double before = t.maxHealth();
    t.request(ClientMessage::SpendStat, static_cast<uint8_t>(HeroStat::Vitality));
    CHECK(t.hero().prog.stat(HeroStat::Vitality) == 1);
    const double perVitality = static_cast<double>(p.lifePerVitality.num) / static_cast<double>(p.lifePerVitality.den);
    CHECK(t.maxHealth() == doctest::Approx(before + perVitality).epsilon(0.01));

    // Skills: Heal needs level 2, Nova level 3; ranks go up with points.
    CHECK(t.hero().ranks[1] == 0);
    t.request(ClientMessage::SpendSkill, 1);
    t.request(ClientMessage::SpendSkill, 2);
    CHECK(t.hero().ranks[1] == 1);
    CHECK(t.hero().ranks[2] == 1);
    CHECK(t.hero().prog.skillPoints == 0);
    t.request(ClientMessage::SpendSkill, 0); // no points left
    CHECK(t.hero().ranks[0] == 1);
}

TEST_CASE_TEMPLATE("items: potions heal over their duration", S, bg::Fixed12, float) {
    Town<S> t;
    const GameData& data = atest::gameData();
    const int healing = items::findPotion(data, "HealingPotion");
    REQUIRE(healing >= 0);
    Item potion = items::makePotion(data, healing, t.sim.uids());
    t.sim.dropItem(0, atest::toPoint(t.hero().motion), potion);
    REQUIRE(t.sim.groundItems().size() == 1);
    t.request(ClientMessage::PickUp, 0, t.sim.groundItems()[0].id);
    CHECK(t.sim.groundItems().empty());
    CHECK(t.hero().inv.belt[0].count == 1);

    t.sim.hurtHero(0, 60);
    const double hurt = t.health();
    t.request(ClientMessage::UsePotion, 0);
    CHECK(t.hero().inv.belt[0].empty());
    CHECK(t.health() > hurt); // the first share at once
    CHECK(t.health() < hurt + 45);
    t.step(3 * Config::TicksPerSecond);
    const double life = static_cast<double>(data.items().potions[static_cast<size_t>(healing)].life.num) /
                        static_cast<double>(data.items().potions[static_cast<size_t>(healing)].life.den);
    CHECK(t.health() == doctest::Approx(std::min(hurt + life, t.maxHealth())).epsilon(0.02));
    t.request(ClientMessage::UsePotion, 0); // empty column: nothing
    CHECK(t.hero().drinking.empty());
}

TEST_CASE_TEMPLATE("items: enemies drop loot and experience; heroes pick it up in range", S, bg::Fixed12, float) {
    Town<S> t;
    t.sim.clearEnemies();
    const int region = 1;
    const Point at = t.sim.world().region(region).arrival;
    t.sim.teleport(0, region, at);
    t.command.travelSeq = t.hero().motion.travelSeq;
    // A boss always drops: DropCount items at DropChance 1, its unique.
    const uint16_t boss = t.sim.spawnEnemy("Humbaba", region, {at.x + 600, at.y}, 2);
    REQUIRE(boss != 0);
    for (int i = 0; i < 20 && !t.sim.findEnemy(boss)->dead; i++) t.sim.hurtEnemy(boss, 100000, 0);
    const auto& ground = t.sim.groundItems();
    int gear = 0, uniques = 0;
    for (const GroundItem& g : ground) {
        CHECK(g.region == region);
        gear += g.item.kind == ItemKind::Gear ? 1 : 0;
        uniques += g.item.rarity == ItemRarity::Unique ? 1 : 0;
        CHECK(atest::distance(g.position, {at.x + 600, at.y}) <= 91);
    }
    CHECK(gear >= 4 + 1);
    CHECK(uniques == 1);
    CHECK(t.hero().prog.xp > 0);
    CHECK(t.hero().prog.level > 1);

    // Too far: refused. Next to it: taken.
    const GroundItem first = ground[0];
    t.request(ClientMessage::PickUp, 0, first.id);
    CHECK(t.sim.groundItems().size() == ground.size());
    t.sim.teleport(0, region, first.position);
    t.request(ClientMessage::PickUp, 0, first.id);
    CHECK(std::none_of(ground.begin(), ground.end(), [&](const GroundItem& g) { return g.id == first.id; }));
    const bool worn = std::any_of(t.hero().inv.equipped.begin(), t.hero().inv.equipped.end(), [](const Item& i) { return i.valid(); });
    const bool inBag = worn || !t.hero().inv.bag.empty() || t.hero().inv.gold > 0 || !t.hero().inv.belt[0].empty();
    CHECK(inBag);

    // Dropping puts it back on the ground near the hero.
    if (!t.hero().inv.bag.empty()) {
        const uint32_t uid = t.hero().inv.bag[0].uid;
        const size_t before = t.sim.groundItems().size();
        t.request(ClientMessage::Drop, 0, uid);
        CHECK(t.sim.groundItems().size() == before + 1);
        CHECK(t.sim.groundItems().back().item.uid == uid);
    }

    // The boss credits every hero; with every required boss slain the game is complete.
    CHECK(t.hero().prog.defeated(atest::gameData().characterIndex("Humbaba")));
}

TEST_CASE_TEMPLATE("items: the vendor sells, buys back and restocks", S, bg::Fixed12, float) {
    Town<S> t;
    REQUIRE(!t.sim.npcs().empty());
    const Npc& vendor = t.sim.npcs()[0];
    REQUIRE(vendor.vendor);
    const int stockCount = atest::gameData().npcs()[0].stockCount;
    CHECK(static_cast<int>(vendor.stock.size()) == stockCount);

    const Item wanted = vendor.stock[0];
    const int price = items::price(atest::gameData(), wanted);
    t.goToVendor();
    t.request(ClientMessage::Buy, 0, wanted.uid); // no gold
    CHECK(t.hero().inv.bag.empty());
    t.sim.giveGold(0, price + 5);
    t.sim.teleport(0, 0, t.sim.world().hub().arrival); // too far away
    t.request(ClientMessage::Buy, 0, wanted.uid);
    CHECK(t.hero().inv.bag.empty());
    t.goToVendor();
    t.request(ClientMessage::Buy, 0, wanted.uid);
    REQUIRE(t.hero().inv.bag.size() == 1);
    CHECK(t.hero().inv.bag[0].uid == wanted.uid);
    CHECK(t.hero().inv.gold == 5);
    CHECK(static_cast<int>(t.sim.npcs()[0].stock.size()) == stockCount - 1);

    // Selling: gold back (a fraction), the item joins the stock.
    t.request(ClientMessage::Sell, 0, wanted.uid);
    CHECK(t.hero().inv.bag.empty());
    CHECK(t.hero().inv.gold == 5 + items::sellPrice(atest::gameData(), wanted));
    CHECK(t.sim.npcs()[0].stock.back().uid == wanted.uid);

    // Potions are always for sale.
    const int potion = items::findPotion(atest::gameData(), "ManaPotion");
    t.sim.giveGold(0, 1000);
    t.request(ClientMessage::BuyPotion, 0, static_cast<uint32_t>(potion));
    CHECK(t.hero().inv.belt[0].potion == potion);

    // The stall refills after RestockSeconds.
    t.step(secondsToTicks(atest::gameData().npcs()[0].restockSeconds) + 1);
    CHECK(static_cast<int>(t.sim.npcs()[0].stock.size()) - static_cast<int>(t.sim.npcs()[0].soldUids.size()) == stockCount);
}

TEST_CASE("saves: round trip, and the server sanitizes what it is sent") {
    const GameData& data = atest::gameData();
    GameSimulation<bg::Fixed12> sim{data, 99};
    sim.onPlayerJoined(0);
    Random rng(3);
    for (int i = 0; i < 5; i++) sim.giveItem(0, items::roll(data, 2, rng, sim.uids()));
    sim.giveGold(0, 321);
    sim.giveXp(0, data.progression().xpToReach(4));
    const auto& h = sim.heroState(0);
    const CharacterSave save = makeSave(data, h.prog, h.inv, h.ranks);
    CHECK(save.level == 4);
    CHECK(save.bag.size() == 5);
    CHECK(save.gold == 321);
    CharacterSave back;
    REQUIRE(readSave(encodeSave(save), back));
    CHECK(back == save);

    // A fresh game with that save: same hero, new uids.
    GameSimulation<bg::Fixed12> other{data, 5};
    other.onPlayerJoined(0);
    std::vector<uint8_t> message{static_cast<uint8_t>(ClientMessage::Restore)};
    const auto bytes = encodeSave(save);
    message.insert(message.end(), bytes.begin(), bytes.end());
    other.onMessage(0, message);
    const auto& r = other.heroState(0);
    CHECK(r.prog.level == 4);
    CHECK(r.inv.gold == 321);
    REQUIRE(r.inv.bag.size() == 5);
    for (size_t i = 0; i < 5; i++) {
        CHECK(r.inv.bag[i].name == h.inv.bag[i].name);
        CHECK(r.inv.bag[i].stats == h.inv.bag[i].stats);
    }
    CHECK(r.attr.maxHealth == h.attr.maxHealth);

    // Edited saves: points beyond what the level grants, unknown items, wrong slots, bad bosses.
    CharacterSave cheat = save;
    cheat.statPoints = 999;
    cheat.stats = {500, 0, 0, 0};
    cheat.skillPoints = 50;
    cheat.bag.push_back({"NoSuchBase", "", ItemRarity::Rare, 1, "Fake", {}});
    cheat.equipped[static_cast<size_t>(ItemType::Boots)] = save.bag[0]; // whatever type it is
    cheat.defeatedBosses = {"Husk", "Humbaba"};
    cheat.level = 1000;
    GameSimulation<bg::Fixed12> third{data, 5};
    third.onPlayerJoined(0);
    std::vector<uint8_t> m2{static_cast<uint8_t>(ClientMessage::Restore)};
    const auto b2 = encodeSave(cheat);
    m2.insert(m2.end(), b2.begin(), b2.end());
    third.onMessage(0, m2);
    const auto& c = third.heroState(0);
    const ProgressionDef& p = data.progression();
    CHECK(c.prog.level == p.maxLevel);
    CHECK(c.prog.stat(HeroStat::Strength) + c.prog.statPoints <= p.statPointsPerLevel * (c.prog.level - 1));
    CHECK(c.inv.bag.size() == 5);
    const bool bootsOk = !c.inv.equipped[static_cast<size_t>(ItemType::Boots)].valid() ||
                         items::equipSlot(data, c.inv.equipped[static_cast<size_t>(ItemType::Boots)]) == static_cast<int>(ItemType::Boots);
    CHECK(bootsOk);
    CHECK(c.prog.defeatedBosses.size() == 1);
    // A second restore is ignored.
    third.onMessage(0, message);
    CHECK(third.heroState(0).prog.level == p.maxLevel);
}

TEST_CASE("session: the client brings its character and trades over the network") {
    atest::Session<bg::Fixed12> session(1);
    const GameData& data = atest::gameData();
    CharacterSave save;
    save.level = 2;
    save.xp = data.progression().xpToReach(2);
    save.gold = 500;
    save.bag.push_back({data.items().bases[0].id, "", ItemRarity::Normal, 1, data.items().bases[0].displayName, {{ItemStat::Damage, 3, true}}});
    session.client(0).game.setCharacter(save);
    REQUIRE(session.runUntil([&] { return session.client(0).game.characterRestored(); }, 3000));
    CHECK(session.sim().heroState(0).prog.level == 2);
    REQUIRE(session.runUntil(
        [&] {
            const Snapshot* s = session.client(0).game.latest();
            return s != nullptr && s->self.gold == 500 && s->self.bag.size() == 1;
        },
        1000));
    const Snapshot& s = *session.client(0).game.latest();
    CHECK(s.self.bag[0].name == data.items().bases[0].displayName);
    CHECK(s.heroes[0].level == 2);
    REQUIRE(!s.npcs.empty()); // in town: the vendor and its stock
    CHECK(s.npcs[0].stock.size() == static_cast<size_t>(data.npcs()[0].stockCount));

    // Walk up to the vendor and buy a potion with a request on the reliable channel.
    const Npc& vendor = session.sim().npcs()[0];
    session.sim().teleport(0, 0, {vendor.position.x + vendor.radius + 80, vendor.position.y});
    session.client(0).game.request({ClientMessage::BuyPotion, 0, static_cast<uint32_t>(items::findPotion(data, "HealingPotion"))});
    REQUIRE(session.runUntil(
        [&] {
            const Snapshot* l = session.client(0).game.latest();
            return l != nullptr && !l->self.belt.empty() && !l->self.belt[0].empty();
        },
        2000));
    bool heard = false;
    for (const auto& f : session.client(0).game.feedback()) heard = heard || f.what == Feedback::Bought;
    CHECK(heard);
}

TEST_CASE("saves: potions in the bag come back as potions") {
    const GameData& data = atest::gameData();
    GameSimulation<bg::Fixed12> sim{data, 99};
    sim.onPlayerJoined(0);
    Inventory inv = sim.heroState(0).inv;
    Random rng(3);
    const int potions = static_cast<int>(data.items().potions.size());
    inv.bag.push_back(items::roll(data, 2, rng, sim.uids()));
    for (int i = 0; i < potions; i++) inv.bag.push_back(items::makePotion(data, i, sim.uids()));
    inv.bag.push_back(items::roll(data, 2, rng, sim.uids()));
    CharacterSave save = makeSave(data, sim.heroState(0).prog, inv, sim.heroState(0).ranks);
    REQUIRE(save.bag.size() == inv.bag.size());

    auto restored = [&](const CharacterSave& from) {
        GameSimulation<bg::Fixed12> other{data, 5};
        other.onPlayerJoined(0);
        std::vector<uint8_t> message{static_cast<uint8_t>(ClientMessage::Restore)};
        const auto bytes = encodeSave(from);
        message.insert(message.end(), bytes.begin(), bytes.end());
        other.onMessage(0, message);
        return other.heroState(0).inv;
    };
    const Inventory back = restored(save);
    REQUIRE(back.bag.size() == inv.bag.size());
    for (size_t i = 0; i < inv.bag.size(); i++) CHECK(back.bag[i].sameRoll(inv.bag[i]));

    // Unknown things are still left out, and nobody wears a potion.
    save.bag[1].base = "NoSuchThing";
    save.equipped[0] = save.bag[2];
    const Inventory edited = restored(save);
    CHECK(edited.bag.size() == inv.bag.size() - 1);
    CHECK_FALSE(edited.equipped[0].valid());
}

TEST_CASE("items: pickups fill empty slots, overflow potions into the bag, and gold comes by walking over it") {
    Town<bg::Fixed12> t;
    const GameData& data = atest::gameData();
    const Point at = Motion<bg::Fixed12>::toPoint(t.hero().motion.position);
    auto dropAndTake = [&](Item item) {
        const uint16_t id = t.sim.dropItem(0, at, std::move(item));
        REQUIRE(id != 0);
        t.request(ClientMessage::PickUp, 0, id);
        return id;
    };

    // Gear goes straight into its empty slot (and counts at once); a second one of the same kind goes to the bag.
    const ItemRarity normal = ItemRarity::Normal;
    Item first = items::roll(data, 1, t.sim.lootRandom(), t.sim.uids(), &normal);
    const int slot = items::equipSlot(data, first);
    REQUIRE(slot >= 0);
    dropAndTake(first);
    CHECK(t.hero().inv.equipped[static_cast<size_t>(slot)].uid == first.uid);
    CHECK(t.hero().inv.bag.empty());
    Item second = first;
    second.uid = 0; // a fresh uid
    dropAndTake(second);
    if (slot == static_cast<int>(ItemType::Ring)) {
        CHECK(t.hero().inv.equipped[ItemTuning::SecondRingSlot].valid()); // the second ring slot
    } else {
        CHECK(t.hero().inv.bag.size() == 1);
    }

    // Potions fill the belt; once it is full they go to the bag.
    const int healing = items::findPotion(data, "HealingPotion");
    const int beltRoom = static_cast<int>(t.hero().inv.belt.size()) * std::max(data.items().beltStack, 1);
    const size_t bagBefore = t.hero().inv.bag.size();
    for (int i = 0; i < beltRoom; i++) dropAndTake(items::makePotion(data, healing, t.sim.uids()));
    CHECK(t.hero().inv.bag.size() == bagBefore);
    dropAndTake(items::makePotion(data, healing, t.sim.uids()));
    REQUIRE(t.hero().inv.bag.size() == bagBefore + 1);
    CHECK(t.hero().inv.bag.back().kind == ItemKind::Potion);
    CHECK(t.sim.groundItems().empty());

    // Clicking a bag potion moves it into the belt once there is room.
    const uint32_t bagPotion = t.hero().inv.bag.back().uid;
    t.request(ClientMessage::Equip, 0, bagPotion);
    CHECK(t.hero().inv.bagIndex(bagPotion) >= 0); // still full
    t.request(ClientMessage::UsePotion, 0);
    t.request(ClientMessage::Equip, 0, bagPotion);
    CHECK(t.hero().inv.bagIndex(bagPotion) < 0);
    CHECK(t.hero().inv.bag.size() == bagBefore);

    // Gold within reach is collected by the next tick, no request needed; farther gold waits.
    const int gold = t.hero().inv.gold;
    t.sim.dropItem(0, {at.x + 40, at.y}, items::makeGold(25, t.sim.uids()));
    const uint16_t far = t.sim.dropItem(0, {at.x + 1500, at.y}, items::makeGold(7, t.sim.uids()));
    t.step();
    CHECK(t.hero().inv.gold == gold + 25);
    REQUIRE(t.sim.groundItems().size() == 1);
    CHECK(t.sim.groundItems()[0].id == far);
}
