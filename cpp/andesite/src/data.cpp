#include "andesite/data.hpp"

#include <algorithm>
#include <fstream>
#include <sstream>
#include <stdexcept>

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
    static E parseEnum(const std::string& text, E count, const char* what) {
        for (int i = 0; i < static_cast<int>(count); i++)
            if (text == toString(static_cast<E>(i))) return static_cast<E>(i);
        throw std::runtime_error(std::string("unknown ") + what + " '" + text + "'");
    }

    static void get(const Value& o, const char* key, ItemType& out) {
        if (o[key].isString()) out = parseEnum(o[key].asString(), ItemType::Count, "item type");
    }
    static void get(const Value& o, const char* key, ItemStat& out) {
        if (o[key].isString()) out = parseEnum(o[key].asString(), ItemStat::Count, "item stat");
    }
    static void get(const Value& o, const char* key, ItemRarity& out) {
        if (o[key].isString()) out = parseEnum(o[key].asString(), ItemRarity::Count, "item rarity");
    }

    static std::vector<StatRange> statRanges(const Value& list) {
        std::vector<StatRange> out;
        for (const Value& v : list.items()) {
            StatRange r;
            get(v, "Stat", r.stat);
            get(v, "Min", r.min);
            get(v, "Max", r.max);
            out.push_back(r);
        }
        return out;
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

    static ItemsDef items(const Value& v) {
        ItemsDef d;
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
            get(r, "Rarity", def.rarity);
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
            get(b, "Type", def.type);
            get(b, "Color", def.color);
            get(b, "Weight", def.weight);
            def.implicit = statRanges(b["Implicit"]);
            d.bases.push_back(def);
        }
        for (const Value& a : v["Affixes"].items()) {
            AffixDef def;
            get(a, "Id", def.id);
            get(a, "Text", def.text);
            get(a, "Prefix", def.prefix);
            get(a, "Stat", def.stat);
            get(a, "Min", def.min);
            get(a, "Max", def.max);
            for (const Value& t : a["Types"].items()) def.types.push_back(parseEnum(t.asString(), ItemType::Count, "item type"));
            get(a, "Weight", def.weight);
            d.affixes.push_back(def);
        }
        for (const Value& u : v["Uniques"].items()) {
            UniqueDef def;
            get(u, "Id", def.id);
            get(u, "DisplayName", def.displayName);
            get(u, "Base", def.base);
            get(u, "Flavor", def.flavor);
            def.stats = statRanges(u["Stats"]);
            d.uniques.push_back(def);
        }
        get(v, "RareNamesA", d.rareNamesA);
        get(v, "RareNamesB", d.rareNamesB);
        return d;
    }

    static ProgressionDef progression(const Value& v) {
        ProgressionDef p;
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
        buildXpTable(p);
        return p;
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
    static void buildXpTable(ProgressionDef& p) {
        const Num base = p.xpBase, exponent = p.xpExponent;
        if (exponent.num < 0 || exponent.num > int64_t{4} * exponent.den) throw std::runtime_error("XpExponent must be between 0 and 4");
        p.xpTable.assign(static_cast<size_t>(std::max(p.maxLevel, 1) + 2), 0);
        const int64_t one = int64_t{base.den} << 24;
        int64_t total = 0;
        for (size_t n = 1; n < p.xpTable.size(); n++) {
            p.xpTable[n] = total;
            total += (base.num * powQ24(static_cast<int64_t>(n), exponent.num, exponent.den) + one / 2) / one;
        }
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
};

namespace {
std::string readText(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("cannot read game data " + path);
    std::ostringstream buffer;
    buffer << in.rdbuf();
    return buffer.str();
}

void hashInto(uint64_t& h, const std::string& text) {
    for (unsigned char c : text) {
        h ^= c;
        h *= 1099511628211ULL;
    }
}
} // namespace

GameData GameData::load(const std::string& directory) {
    GameData d;
    d.contentHash_ = 14695981039346656037ULL;
    auto file = [&](const char* name) {
        const std::string path = directory + "/" + name;
        const std::string text = readText(path);
        hashInto(d.contentHash_, text);
        try {
            return bg::json::parse(text);
        } catch (const bg::json::ParseError& e) {
            throw bg::json::ParseError(path + ": " + e.what());
        }
    };

    // Parsed documents are held in locals: a range-for over a member of a temporary would
    // outlive the temporary (until C++23).
    const Value characters = file("characters.json");
    for (const Value& v : characters["Characters"].items()) d.characters_.push_back(DataLoader::character(v));
    const Value abilities = file("abilities.json");
    for (const Value& v : abilities["Abilities"].items()) d.abilities_.push_back(DataLoader::ability(v));
    {
        const Value levels = file("levels.json");
        DataLoader::get(levels["Hub"], "DisplayName", d.hub_.displayName);
        if (levels["Hub"].has("Theme")) d.hub_.theme = DataLoader::theme(levels["Hub"]["Theme"]);
        DataLoader::get(levels["Ending"], "Title", d.ending_.title);
        DataLoader::get(levels["Ending"], "Message", d.ending_.message);
        for (const Value& v : levels["Levels"].items()) d.levels_.push_back(DataLoader::level(v));
    }
    d.items_ = DataLoader::items(file("items.json"));
    d.progression_ = DataLoader::progression(file("progression.json"));
    const Value npcs = file("npcs.json");
    for (const Value& v : npcs["Npcs"].items()) d.npcs_.push_back(DataLoader::npc(v));
    {
        const Value demo = file("demo.json");
        DataLoader::get(demo, "Enabled", d.demo_.enabled);
        DataLoader::get(demo, "Levels", d.demo_.levels);
        DataLoader::get(demo, "EndTitle", d.demo_.endTitle);
        DataLoader::get(demo, "EndMessage", d.demo_.endMessage);
    }
    d.sounds_ = DataLoader::sounds(file("sounds.json"));
    return d;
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
    DataLoader::buildXpTable(d.progression_);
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
