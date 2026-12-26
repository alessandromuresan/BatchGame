#include "andesite/data.hpp"

#include <algorithm>
#include <fstream>
#include <sstream>
#include <utility>

#include "bg/fixed.hpp"

namespace andesite {

using bg::json::Value;

const char* toString(ItemType t) {
    static const char* names[] = {"Weapon", "Helm", "Armor", "Gloves", "Boots", "Belt", "Amulet", "Ring"};
    return t < ItemType::Count ? names[static_cast<int>(t)] : "?";
}
const char* toString(ItemRarity r) {
    static const char* names[] = {"Normal", "Magic", "Rare", "Unique"};
    return r < ItemRarity::Count ? names[static_cast<int>(r)] : "?";
}
const char* toString(ItemStat s) {
    static const char* names[] = {"Damage", "Armor", "Life", "Mana"};
    return s < ItemStat::Count ? names[static_cast<int>(s)] : "?";
}

using bg::Error;

struct DataLoader {
    static void get(const Value& o, const char* key, Num& out) {
        if (o[key].isNumber()) out = o[key].asDecimal();
    }
    static void get(const Value& o, const char* key, int& out) {
        if (o[key].isNumber()) out = static_cast<int>(o[key].asInt());
    }
    static void get(const Value& o, const char* key, bool& out) {
        if (o[key].kind() == Value::Kind::Bool) out = o[key].asBool();
    }
    static void get(const Value& o, const char* key, std::string& out) {
        if (o[key].isString()) out = o[key].asString();
    }
    static void get(const Value& o, const char* key, Color& out) {
        const Value& c = o[key];
        if (!c.isObject()) return;
        get(c, "R", out.r);
        get(c, "G", out.g);
        get(c, "B", out.b);
        get(c, "A", out.a);
    }
    static void get(const Value& o, const char* key, std::vector<std::string>& out) {
        if (!o[key].isArray()) return;
        out.clear();
        for (const Value& v : o[key].items()) out.push_back(v.asString());
    }

    template <class E>
    static Error parseEnum(const std::string& text, const char* what, E* result) {
        for (int i = 0; i < static_cast<int>(E::Count); i++)
            if (text == toString(static_cast<E>(i))) {
                *result = static_cast<E>(i);
                return Error::None;
            }
        bg::logError("data", (std::string("unknown ") + what + " '" + text + "'").c_str());
        return Error::BadFormat;
    }

    static Error get(const Value& o, const char* key, ItemType& out) {
        return o[key].isString() ? parseEnum(o[key].asString(), "item type", &out) : Error::None;
    }
    static Error get(const Value& o, const char* key, ItemStat& out) {
        return o[key].isString() ? parseEnum(o[key].asString(), "item stat", &out) : Error::None;
    }
    static Error get(const Value& o, const char* key, ItemRarity& out) {
        return o[key].isString() ? parseEnum(o[key].asString(), "item rarity", &out) : Error::None;
    }

    static Error statRanges(const Value& list, std::vector<StatRange>* result) {
        for (const Value& v : list.items()) {
            StatRange r;
            if (Error e = get(v, "Stat", r.stat); e != Error::None) return e;
            get(v, "Min", r.min);
            get(v, "Max", r.max);
            result->push_back(r);
        }
        return Error::None;
    }

    static CharacterStats character(const Value& v) {
        CharacterStats c;
        get(v, "Id", c.id);
        get(v, "DisplayName", c.displayName);
        get(v, "MaxHealth", c.maxHealth);
        get(v, "MaxMana", c.maxMana);
        get(v, "ManaRegen", c.manaRegen);
        get(v, "MoveSpeed", c.moveSpeed);
        get(v, "AttackRange", c.attackRange);
        get(v, "AggroRadius", c.aggroRadius);
        get(v, "CorpseLifeSpan", c.corpseLifeSpan);
        get(v, "DropChance", c.dropChance);
        get(v, "Behavior", c.behavior);
        get(v, "DamageScale", c.damageScale);
        get(v, "ProjectileColor", c.projectileColor);
        get(v, "Xp", c.xp);
        get(v, "DropCount", c.dropCount);
        get(v, "StepDistance", c.stepDistance);
        get(v, "UniqueDrop", c.uniqueDrop);
        get(v, "PackMin", c.packMin);
        get(v, "PackMax", c.packMax);
        get(v, "Mesh", c.mesh);
        get(v, "MeshVariants", c.meshVariants);
        get(v, "MeshScale", c.meshScale);
        get(v, "GlowColor", c.glowColor);
        get(v, "GlowIntensity", c.glowIntensity);
        get(v, "GlowRadius", c.glowRadius);
        get(v, "CapsuleRadius", c.capsuleRadius);
        get(v, "CapsuleHalfHeight", c.capsuleHalfHeight);
        for (const auto& [action, clip] : v["Animations"].members()) c.animations[action] = clip.asString();
        for (const auto& [action, rate] : v["AnimRates"].members()) c.animRates[action] = rate.asDecimal(num(1));
        get(v, "MoveAnimSpeed", c.moveAnimSpeed);
        return c;
    }

    static AbilityStats ability(const Value& v) {
        AbilityStats a;
        get(v, "Id", a.id);
        get(v, "DisplayName", a.displayName);
        get(v, "ShortName", a.shortName);
        get(v, "IconColor", a.iconColor);
        get(v, "Damage", a.damage);
        get(v, "Heal", a.heal);
        get(v, "Radius", a.radius);
        get(v, "ManaCost", a.manaCost);
        get(v, "Cooldown", a.cooldown);
        get(v, "Range", a.range);
        get(v, "ProjectileSpeed", a.projectileSpeed);
        get(v, "ProjectileColor", a.projectileColor);
        get(v, "Animation", a.animation);
        get(v, "DamagePerRank", a.damagePerRank);
        get(v, "HealPerRank", a.healPerRank);
        get(v, "WindupTime", a.windupTime);
        get(v, "Speed", a.speed);
        get(v, "Width", a.width);
        get(v, "MinRange", a.minRange);
        get(v, "Knockback", a.knockback);
        get(v, "SummonCount", a.summonCount);
        get(v, "SummonMax", a.summonMax);
        get(v, "Summon", a.summon);
        return a;
    }

    static BiomeTheme theme(const Value& v) {
        BiomeTheme t;
        get(v, "FloorColor", t.floorColor);
        get(v, "WallColor", t.wallColor);
        get(v, "ObstacleColor", t.obstacleColor);
        get(v, "FogColor", t.fogColor);
        get(v, "FogDensity", t.fogDensity);
        get(v, "AccentColor", t.accentColor);
        return t;
    }

    static LevelDef level(const Value& v) {
        LevelDef l;
        get(v, "Id", l.id);
        get(v, "Song", l.song);
        get(v, "Order", l.order);
        get(v, "DisplayName", l.displayName);
        get(v, "DungeonName", l.dungeonName);
        if (v.has("Outdoor")) l.outdoor = theme(v["Outdoor"]);
        if (v.has("Dungeon")) l.dungeon = theme(v["Dungeon"]);
        get(v, "OutdoorCells", l.outdoorCells);
        get(v, "DungeonCount", l.dungeonCount);
        get(v, "DungeonRooms", l.dungeonRooms);
        get(v, "GroupSpacing", l.groupSpacing);
        get(v, "OutdoorFill", l.outdoorFill);
        get(v, "DungeonFill", l.dungeonFill);
        get(v, "HealthMultiplier", l.healthMultiplier);
        for (const Value& e : v["Enemies"].items()) {
            EnemySpawnEntry entry;
            get(e, "Enemy", entry.enemy);
            get(e, "Weight", entry.weight);
            l.enemies.push_back(entry);
        }
        get(v, "Boss", l.boss);
        return l;
    }

    static Error items(const Value& v, ItemsDef* result) {
        ItemsDef& d = *result;
        get(v, "BagSize", d.bagSize);
        get(v, "ArmorScale", d.armorScale);
        get(v, "LevelScale", d.levelScale);
        get(v, "PickupRange", d.pickupRange);
        get(v, "PotionDropChance", d.potionDropChance);
        get(v, "BeltSlots", d.beltSlots);
        get(v, "BeltStack", d.beltStack);
        get(v, "GoldDropChance", d.goldDropChance);
        get(v, "GoldMin", d.goldMin);
        get(v, "GoldMax", d.goldMax);
        get(v, "PriceBase", d.priceBase);
        get(v, "PricePerLevel", d.pricePerLevel);
        get(v, "PricePerStat", d.pricePerStat);
        get(v, "SellFraction", d.sellFraction);
        for (const Value& p : v["Potions"].items()) {
            PotionDef def;
            get(p, "Id", def.id);
            get(p, "DisplayName", def.displayName);
            get(p, "Color", def.color);
            get(p, "Life", def.life);
            get(p, "Mana", def.mana);
            get(p, "Duration", def.duration);
            get(p, "Weight", def.weight);
            get(p, "MinLevel", def.minLevel);
            get(p, "Price", def.price);
            d.potions.push_back(def);
        }
        for (const Value& r : v["Rarities"].items()) {
            RarityDef def;
            if (Error e = get(r, "Rarity", def.rarity); e != Error::None) return e;
            get(r, "Color", def.color);
            get(r, "Weight", def.weight);
            get(r, "MinAffixes", def.minAffixes);
            get(r, "MaxAffixes", def.maxAffixes);
            get(r, "PriceScale", def.priceScale);
            d.rarities.push_back(def);
        }
        for (const Value& b : v["Bases"].items()) {
            ItemBaseDef def;
            get(b, "Id", def.id);
            get(b, "DisplayName", def.displayName);
            get(b, "ShortName", def.shortName);
            if (Error e = get(b, "Type", def.type); e != Error::None) return e;
            get(b, "Color", def.color);
            get(b, "Weight", def.weight);
            if (Error e = statRanges(b["Implicit"], &def.implicit); e != Error::None) return e;
            d.bases.push_back(def);
        }
        for (const Value& a : v["Affixes"].items()) {
            AffixDef def;
            get(a, "Id", def.id);
            get(a, "Text", def.text);
            get(a, "Prefix", def.prefix);
            if (Error e = get(a, "Stat", def.stat); e != Error::None) return e;
            get(a, "Min", def.min);
            get(a, "Max", def.max);
            for (const Value& t : a["Types"].items())
                if (Error e = parseEnum(t.asString(), "item type", &def.types.emplace_back()); e != Error::None) return e;
            get(a, "Weight", def.weight);
            d.affixes.push_back(def);
        }
        for (const Value& u : v["Uniques"].items()) {
            UniqueDef def;
            get(u, "Id", def.id);
            get(u, "DisplayName", def.displayName);
            get(u, "Base", def.base);
            get(u, "Flavor", def.flavor);
            if (Error e = statRanges(u["Stats"], &def.stats); e != Error::None) return e;
            d.uniques.push_back(def);
        }
        get(v, "RareNamesA", d.rareNamesA);
        get(v, "RareNamesB", d.rareNamesB);
        return Error::None;
    }

    static Error progression(const Value& v, ProgressionDef* result) {
        ProgressionDef& p = *result;
        get(v, "MaxLevel", p.maxLevel);
        get(v, "XpBase", p.xpBase);
        get(v, "XpExponent", p.xpExponent);
        get(v, "XpLevelScale", p.xpLevelScale);
        get(v, "XpShareRadius", p.xpShareRadius);
        get(v, "StatPointsPerLevel", p.statPointsPerLevel);
        get(v, "SkillPointsPerLevel", p.skillPointsPerLevel);
        get(v, "LifePerLevel", p.lifePerLevel);
        get(v, "ManaPerLevel", p.manaPerLevel);
        get(v, "DamagePerStrength", p.damagePerStrength);
        get(v, "ArmorPerDexterity", p.armorPerDexterity);
        get(v, "LifePerVitality", p.lifePerVitality);
        get(v, "ManaPerEnergy", p.manaPerEnergy);
        for (const Value& s : v["Skills"].items()) {
            SkillDef def;
            get(s, "Ability", def.ability);
            get(s, "RequiredLevel", def.requiredLevel);
            get(s, "StartRank", def.startRank);
            get(s, "MaxRank", def.maxRank);
            get(s, "Description", def.description);
            p.skills.push_back(def);
        }
        return buildXpTable(p);
    }

    /// n ^ (num / den) in Q24. The whole part is repeated multiplication; each binary digit of
    /// the fraction is one more square root (n^0.5, n^0.25, ...).
    static int64_t powQ24(int64_t n, int64_t num, int64_t den) {
        int64_t whole = 1;
        for (int64_t i = 0; i < num / den; i++) whole *= n;
        int64_t rest = num % den;
        uint64_t root = static_cast<uint64_t>(n) << 24;
        int64_t fraction = int64_t{1} << 24;
        for (int digit = 0; digit < 16 && rest != 0; digit++) {
            root = bg::isqrt64(root << 24);
            rest *= 2;
            if (rest >= den) {
                rest -= den;
                fraction = (fraction * static_cast<int64_t>(root)) >> 24;
            }
        }
        return whole * fraction;
    }

    /// XpBase * N ^ XpExponent, rounded, summed (as the original). Computed once at load, in
    /// integers only, so every machine gets the same table.
    static Error buildXpTable(ProgressionDef& p) {
        const Num base = p.xpBase, exponent = p.xpExponent;
        if (exponent.num < 0 || exponent.num > int64_t{4} * exponent.den) {
            bg::logError("data", "XpExponent must be between 0 and 4");
            return Error::OutOfRange;
        }
        p.xpTable.assign(static_cast<size_t>(std::max(p.maxLevel, 1) + 2), 0);
        const int64_t one = int64_t{base.den} << 24;
        int64_t total = 0;
        for (size_t n = 1; n < p.xpTable.size(); n++) {
            p.xpTable[n] = total;
            total += (base.num * powQ24(static_cast<int64_t>(n), exponent.num, exponent.den) + one / 2) / one;
        }
        return Error::None;
    }

    static int64_t gcd(int64_t a, int64_t b) {
        while (b != 0) {
            const int64_t t = a % b;
            a = b;
            b = t;
        }
        return a < 0 ? -a : a;
    }

    static NpcDef npc(const Value& v) {
        NpcDef n;
        get(v, "Id", n.id);
        get(v, "DisplayName", n.displayName);
        get(v, "Character", n.character);
        get(v["Position"], "X", n.position.x);
        get(v["Position"], "Y", n.position.y);
        get(v, "Yaw", n.yaw);
        get(v, "bShowName", n.showName);
        get(v["Ember"], "X", n.emberX);
        get(v["Ember"], "Y", n.emberY);
        get(v["Ember"], "Z", n.emberZ);
        get(v, "EmberColor", n.emberColor);
        get(v, "StockCount", n.stockCount);
        get(v, "RestockSeconds", n.restockSeconds);
        get(v, "Potions", n.potions);
        get(v, "Greetings", n.greetings);
        get(v, "TalkRange", n.talkRange);
        return n;
    }

    static SoundsDef sounds(const Value& v) {
        SoundsDef s;
        get(v, "HearingRadius", s.hearingRadius);
        get(v, "HearingFalloff", s.hearingFalloff);
        get(v, "MaxVoices", s.maxVoices);
        for (const Value& e : v["Sounds"].items()) {
            SoundDef d;
            get(e, "Event", d.event);
            get(e, "File", d.file);
            get(e, "Volume", d.volume);
            get(e, "PitchMin", d.pitchMin);
            get(e, "PitchMax", d.pitchMax);
            get(e, "UI", d.ui);
            s.sounds.push_back(d);
        }
        for (const auto& [key, value] : v.members())
            if (key != "HearingRadius" && key != "HearingFalloff" && key != "MaxVoices" && key != "Sounds") s.extra.emplace_back(key, value);
        return s;
    }

    /// The tuning must fit the fixed capacities of the simulation (DataLimits).
    static Error checkLimits(const GameData& d) {
        auto check = [](size_t value, size_t limit, const char* what) {
            if (value <= limit) return Error::None;
            bg::logError("data", (std::string(what) + ": " + std::to_string(value) + ", at most " + std::to_string(limit) + " supported").c_str());
            return Error::OutOfRange;
        };
        auto count = [](int n) { return static_cast<size_t>(std::max(n, 0)); };
        if (Error e = check(count(d.items_.bagSize), DataLimits::BagSize, "BagSize"); e != Error::None) return e;
        if (Error e = check(d.items_.affixes.size(), DataLimits::Affixes, "item affixes"); e != Error::None) return e;
        for (const ItemBaseDef& b : d.items_.bases)
            if (Error e = check(b.implicit.size(), DataLimits::ImplicitStats, "implicit stats on an item base"); e != Error::None) return e;
        for (const NpcDef& n : d.npcs_)
            if (Error e = check(count(n.stockCount), DataLimits::StockCount, "StockCount"); e != Error::None) return e;
        size_t bosses = 0;
        for (const CharacterStats& c : d.characters_) {
            bool boss = c.behavior == "Boss";
            for (const LevelDef& l : d.levels_) boss = boss || l.boss == c.id;
            bosses += boss ? 1 : 0;
        }
        return check(bosses, DataLimits::Bosses, "bosses");
    }
};

namespace {
Error readText(const std::string& path, std::string* result) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return Error::NotFound;
    std::ostringstream buffer;
    buffer << in.rdbuf();
    *result = buffer.str();
    return Error::None;
}

void hashInto(uint64_t& h, const std::string& text) {
    for (unsigned char c : text) {
        h ^= c;
        h *= 1099511628211ULL;
    }
}
} // namespace

Error GameData::load(const std::string& directory, GameData* result) {
    GameData& d = *result;
    d = GameData{};
    d.contentHash_ = 14695981039346656037ULL;
    // In this order: the content hash depends on it.
    Value characters, abilities, levels, items, progression, npcs, demo, sounds;
    const std::pair<const char*, Value*> files[] = {
        {"characters.json", &characters},   {"abilities.json", &abilities}, {"levels.json", &levels}, {"items.json", &items},
        {"progression.json", &progression}, {"npcs.json", &npcs},           {"demo.json", &demo},     {"sounds.json", &sounds},
    };
    for (const auto& [name, document] : files) {
        const std::string path = directory + "/" + name;
        std::string text;
        Error e = readText(path, &text);
        if (e == Error::None) {
            hashInto(d.contentHash_, text);
            e = bg::json::parse(text, document);
        }
        if (e != Error::None) {
            bg::logError("data", (path + ": " + bg::errorText(e)).c_str());
            return e;
        }
    }

    for (const Value& v : characters["Characters"].items()) d.characters_.push_back(DataLoader::character(v));
    for (const Value& v : abilities["Abilities"].items()) d.abilities_.push_back(DataLoader::ability(v));
    DataLoader::get(levels["Hub"], "DisplayName", d.hub_.displayName);
    if (levels["Hub"].has("Theme")) d.hub_.theme = DataLoader::theme(levels["Hub"]["Theme"]);
    DataLoader::get(levels["Ending"], "Title", d.ending_.title);
    DataLoader::get(levels["Ending"], "Message", d.ending_.message);
    for (const Value& v : levels["Levels"].items()) d.levels_.push_back(DataLoader::level(v));
    if (Error e = DataLoader::items(items, &d.items_); e != Error::None) return e;
    if (Error e = DataLoader::progression(progression, &d.progression_); e != Error::None) return e;
    for (const Value& v : npcs["Npcs"].items()) d.npcs_.push_back(DataLoader::npc(v));
    DataLoader::get(demo, "Enabled", d.demo_.enabled);
    DataLoader::get(demo, "Levels", d.demo_.levels);
    DataLoader::get(demo, "EndTitle", d.demo_.endTitle);
    DataLoader::get(demo, "EndMessage", d.demo_.endMessage);
    d.sounds_ = DataLoader::sounds(sounds);
    return DataLoader::checkLimits(d);
}

GameData GameData::minimal() {
    GameData d;
    CharacterStats hero;
    hero.id = "Hero";
    hero.displayName = "Hero";
    hero.maxMana = num(60);
    hero.moveSpeed = num(560);
    d.characters_.push_back(hero);
    AbilityStats attack;
    attack.id = "BasicAttack";
    attack.damage = num(12);
    attack.cooldown = pct(60);
    attack.range = num(180);
    d.abilities_.push_back(attack);
    LevelDef level;
    level.id = "Test";
    level.order = 1;
    level.displayName = "Test Level";
    level.dungeonName = "Test Dungeon";
    d.levels_.push_back(level);
    const Error e = DataLoader::buildXpTable(d.progression_);
    BG_ASSERT(e == Error::None, "the built-in tuning is valid");
    return d;
}

const CharacterStats* GameData::findCharacter(const std::string& id) const {
    for (const auto& c : characters_)
        if (c.id == id) return &c;
    return nullptr;
}

const CharacterStats& GameData::character(const std::string& id) const {
    static const CharacterStats fallback;
    const CharacterStats* found = findCharacter(id);
    return found != nullptr ? *found : fallback;
}

const AbilityStats* GameData::findAbility(const std::string& id) const {
    for (const auto& a : abilities_)
        if (a.id == id) return &a;
    return nullptr;
}

const AbilityStats& GameData::ability(const std::string& id) const {
    static const AbilityStats fallback;
    const AbilityStats* found = findAbility(id);
    return found != nullptr ? *found : fallback;
}

int GameData::abilityIndex(const std::string& id) const {
    for (size_t i = 0; i < abilities_.size(); i++)
        if (abilities_[i].id == id) return static_cast<int>(i);
    return -1;
}

int GameData::characterIndex(const std::string& id) const {
    for (size_t i = 0; i < characters_.size(); i++)
        if (characters_[i].id == id) return static_cast<int>(i);
    return -1;
}

const RarityDef& GameData::rarity(ItemRarity r) const {
    for (const auto& def : items_.rarities)
        if (def.rarity == r) return def;
    static const RarityDef fallback;
    return fallback;
}

bool GameData::isLevelOpen(const std::string& levelId) const {
    if (!demoActive_) return true;
    for (const auto& id : demo_.levels)
        if (id == levelId) return true;
    return false;
}

std::vector<std::string> GameData::requiredBosses() const {
    std::vector<std::string> bosses;
    for (const auto& level : levels_) {
        if (level.boss.empty() || !isLevelOpen(level.id)) continue;
        bool seen = false;
        for (const auto& b : bosses) seen = seen || b == level.boss;
        if (!seen) bosses.push_back(level.boss);
    }
    return bosses;
}

EndingDef GameData::activeEnding() const {
    if (demoActive_) return {demo_.endTitle, demo_.endMessage};
    return ending_;
}

int64_t ProgressionDef::xpToReach(int level) const {
    if (level <= 1 || xpTable.empty()) return 0;
    const size_t i = static_cast<size_t>(level);
    return i < xpTable.size() ? xpTable[i] : xpTable.back();
}

} // namespace andesite
