#pragma once
// Tuning data, loaded from the JSON files in andesite/data (the original game's Content/Data,
// unchanged). Field names are the JSON keys; a missing key keeps the default written here.
//
// Every number is an exact decimal (Num). Simulation code converts with num<S>(...), so a
// tuning value means the same thing in fixed point on every machine; presentation code may
// convert to floats with toFloat (render side only).
#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "bg/fixed.hpp"
#include "bg/json.hpp"

namespace andesite {

using Num = bg::json::Decimal;

constexpr Num num(int64_t value) { return {value, 1}; }
/// n / 100, for writing defaults like 0.35 as pct(35).
constexpr Num pct(int64_t hundredths) { return {hundredths, 100}; }

template <bg::SimScalar S>
constexpr S toScalar(Num n) {
    return bg::ScalarOps<S>::ratio(n.num, n.den);
}

/// Integer value of n, rounded half away from zero.
constexpr int64_t roundNum(Num n) {
    const int64_t half = n.den / 2;
    return n.num >= 0 ? (n.num + half) / n.den : -((-n.num + half) / n.den);
}

/// n scaled by an integer and rounded: e.g. seconds -> ticks with scaled(cooldown, 30).
constexpr int64_t scaledNum(Num n, int64_t factor) { return roundNum({n.num * factor, n.den}); }

struct Color {
    Num r{8, 100};
    Num g{8, 100};
    Num b{8, 100};
    Num a{1, 1};
};

constexpr Color rgb(int64_t r100, int64_t g100, int64_t b100, int64_t a100 = 100) { return {pct(r100), pct(g100), pct(b100), pct(a100)}; }

enum class ItemType : uint8_t { Weapon, Helm, Armor, Gloves, Boots, Belt, Amulet, Ring, Count };
enum class ItemRarity : uint8_t { Normal, Magic, Rare, Unique, Count };
enum class ItemStat : uint8_t { Damage, Armor, Life, Mana, Count };

const char* toString(ItemType);
const char* toString(ItemRarity);
const char* toString(ItemStat);

struct CharacterStats {
    std::string id;
    std::string displayName;
    Num maxHealth = num(100);
    Num maxMana = num(0);
    Num manaRegen = num(0); // per second
    Num moveSpeed = num(400);
    Num attackRange = num(120); // enemies: edge to edge
    Num aggroRadius = num(1400);
    Num corpseLifeSpan = num(6);
    Num dropChance = num(0);
    std::string behavior = "Melee"; // Melee, Ranged, Boss
    Num damageScale = num(1);
    Color projectileColor = rgb(0, 0, 0, 0);
    Num xp = num(0);
    int dropCount = 1;
    Num stepDistance = num(0);
    std::string uniqueDrop;
    int packMin = 1;
    int packMax = 1;
    std::string mesh;
    std::vector<std::string> meshVariants;
    Num meshScale = num(1);
    Color glowColor = rgb(100, 60, 25);
    Num glowIntensity = num(0);
    Num glowRadius = num(900);
    Num capsuleRadius = num(0);     // 0 = 40
    Num capsuleHalfHeight = num(0); // 0 = 90
    std::map<std::string, std::string> animations;
    std::map<std::string, Num> animRates;
    Num moveAnimSpeed = num(400);

    int radius() const { return capsuleRadius.num > 0 ? static_cast<int>(roundNum(capsuleRadius)) : 40; }
    int halfHeight() const { return capsuleHalfHeight.num > 0 ? static_cast<int>(roundNum(capsuleHalfHeight)) : 90; }
};

struct AbilityStats {
    std::string id;
    std::string displayName;
    std::string shortName;
    Color iconColor = rgb(30, 30, 30);
    Num damage = num(0);
    Num heal = num(0);
    Num radius = num(0);
    Num manaCost = num(0);
    Num cooldown = num(0);
    Num range = num(0);
    Num projectileSpeed = num(1500);
    Color projectileColor = rgb(100, 45, 10);
    std::string animation;
    Num damagePerRank = num(0);
    Num healPerRank = num(0);
    Num windupTime = num(0);
    Num speed = num(0);
    Num width = num(0);
    Num minRange = num(0);
    Num knockback = num(0);
    int summonCount = 0;
    int summonMax = 0;
    std::vector<std::string> summon;
};

struct EnemySpawnEntry {
    std::string enemy;
    Num weight = num(1);
};

struct BiomeTheme {
    Color floorColor = rgb(8, 7, 6);
    Color wallColor = rgb(15, 14, 13);
    Color obstacleColor = rgb(12, 11, 10);
    Color fogColor = {pct(1), {12, 1000}, pct(2), num(1)};
    Num fogDensity = pct(3);
    Color accentColor = rgb(100, 50, 20);
};

struct LevelDef {
    std::string id;
    int song = 0;
    int order = 0;
    std::string displayName;
    std::string dungeonName;
    BiomeTheme outdoor;
    BiomeTheme dungeon;
    int outdoorCells = 16;
    int dungeonCount = 2;
    int dungeonRooms = 7;
    Num groupSpacing = num(1500);
    Num outdoorFill = pct(50);
    Num dungeonFill = pct(75);
    Num healthMultiplier = num(1);
    std::vector<EnemySpawnEntry> enemies;
    std::string boss;
};

struct HubDef {
    std::string displayName = "Sarmisegetusa";
    BiomeTheme theme;
};

struct EndingDef {
    std::string title;
    std::string message;
};

struct StatRange {
    ItemStat stat = ItemStat::Damage;
    Num min = num(0);
    Num max = num(0);
};

struct ItemBaseDef {
    std::string id;
    std::string displayName;
    std::string shortName;
    ItemType type = ItemType::Weapon;
    Color color = rgb(40, 35, 30);
    Num weight = num(1);
    std::vector<StatRange> implicit;
};

struct PotionDef {
    std::string id;
    std::string displayName;
    Color color = rgb(80, 10, 10);
    Num life = num(0);
    Num mana = num(0);
    Num duration = num(2);
    Num weight = num(1);
    int minLevel = 1;
    int price = 25;
};

struct AffixDef {
    std::string id;
    std::string text;
    bool prefix = true;
    ItemStat stat = ItemStat::Damage;
    Num min = num(0);
    Num max = num(0);
    std::vector<ItemType> types; // empty = all
    Num weight = num(1);
};

struct RarityDef {
    ItemRarity rarity = ItemRarity::Normal;
    Color color = rgb(100, 100, 100);
    Num weight = num(1);
    int minAffixes = 0;
    int maxAffixes = 0;
    Num priceScale = num(1);
};

struct UniqueDef {
    std::string id;
    std::string displayName;
    std::string base;
    std::string flavor;
    std::vector<StatRange> stats;
};

struct SkillDef {
    std::string ability;
    int requiredLevel = 1;
    int startRank = 0;
    int maxRank = 20;
    std::string description;
};

struct ProgressionDef {
    int maxLevel = 30;
    Num xpBase = num(100);
    Num xpExponent = {15, 10};
    Num xpLevelScale = pct(50);
    Num xpShareRadius = num(3000);
    int statPointsPerLevel = 5;
    int skillPointsPerLevel = 1;
    Num lifePerLevel = num(4);
    Num manaPerLevel = num(2);
    Num damagePerStrength = pct(40);
    Num armorPerDexterity = pct(150);
    Num lifePerVitality = num(3);
    Num manaPerEnergy = num(2);
    std::vector<SkillDef> skills;

    /// Total experience needed to be at `level` (level 1 = 0). Precomputed at load.
    int64_t xpToReach(int level) const;
    std::vector<int64_t> xpTable; // index = level
};

/// Capacities the simulation is compiled with; GameData::load refuses tuning beyond them.
struct DataLimits {
    static constexpr size_t BagSize = 64;
    static constexpr size_t Affixes = 64;
    static constexpr size_t ImplicitStats = 4; // per item base
    static constexpr size_t StockCount = 32;   // rolled items a vendor keeps
    static constexpr size_t Bosses = 16;
};

struct ItemsDef {
    int bagSize = 40;
    Num armorScale = num(100);
    Num levelScale = pct(35);
    Num pickupRange = num(160);
    Num potionDropChance = pct(20);
    int beltSlots = 4;
    int beltStack = 4;
    std::vector<PotionDef> potions;
    Num goldDropChance = pct(45);
    int goldMin = 3;
    int goldMax = 10;
    Num priceBase = num(30);
    Num pricePerLevel = num(15);
    Num pricePerStat = num(4);
    Num sellFraction = pct(25);
    std::vector<RarityDef> rarities;
    std::vector<ItemBaseDef> bases;
    std::vector<AffixDef> affixes;
    std::vector<UniqueDef> uniques;
    std::vector<std::string> rareNamesA;
    std::vector<std::string> rareNamesB;
};

struct Vec2Num {
    Num x = num(0);
    Num y = num(0);
};

struct NpcDef {
    std::string id;
    std::string displayName;
    std::string character;
    Vec2Num position; // hub world position (the hub is centred on the origin)
    Num yaw = num(0);
    bool showName = true;
    Num emberX = num(0), emberY = num(0), emberZ = num(0);
    Color emberColor = rgb(100, 45, 12);
    int stockCount = 0;
    Num restockSeconds = num(300);
    std::vector<std::string> potions;
    std::vector<std::string> greetings;
    Num talkRange = num(260);
};

struct DemoDef {
    bool enabled = false;
    std::vector<std::string> levels;
    std::string endTitle;
    std::string endMessage;
};

struct SoundDef {
    std::string event;
    std::string file; // empty = <event>.wav, see sounds.json
    Num volume = num(1);
    Num pitchMin = num(1);
    Num pitchMax = num(1);
    bool ui = false;
};

struct SoundsDef {
    Num hearingRadius = num(700);
    Num hearingFalloff = num(2600);
    int maxVoices = 32;
    std::vector<SoundDef> sounds;
    std::vector<std::pair<std::string, bg::json::Value>> extra; // keys we do not model (music, ...)
};

class GameData {
public:
    /// The JSON files, in the order parse() takes their texts (the content hash depends on it).
    static constexpr std::array<const char*, 8> FileNames{"characters.json",  "abilities.json", "levels.json", "items.json",
                                                          "progression.json", "npcs.json",      "demo.json",   "sounds.json"};
    using Texts = std::array<std::string_view, FileNames.size()>;

    /// Fills `result` from the contents of the files. What is wrong is logged.
    static bg::Error parse(const Texts& texts, GameData* result);
    /// The same, reading the files from a directory (data_files.cpp; needs a file system).
    static bg::Error load(const std::string& directory, GameData* result);

    /// Built-in minimal data (tests that do not care about the real tuning).
    static GameData minimal();

    const CharacterStats& character(const std::string& id) const;
    const CharacterStats* findCharacter(const std::string& id) const;
    const AbilityStats& ability(const std::string& id) const;
    const AbilityStats* findAbility(const std::string& id) const;
    int abilityIndex(const std::string& id) const; // -1 if none
    int characterIndex(const std::string& id) const;

    const HubDef& hub() const { return hub_; }
    const EndingDef& ending() const { return ending_; }
    const std::vector<LevelDef>& levels() const { return levels_; }
    const std::vector<CharacterStats>& characters() const { return characters_; }
    const std::vector<AbilityStats>& abilities() const { return abilities_; }
    const ItemsDef& items() const { return items_; }
    const ProgressionDef& progression() const { return progression_; }
    const std::vector<NpcDef>& npcs() const { return npcs_; }
    const DemoDef& demo() const { return demo_; }
    const SoundsDef& sounds() const { return sounds_; }
    const RarityDef& rarity(ItemRarity r) const;

    /// Demo builds seal the levels outside demo.json (only when enabled).
    bool isLevelOpen(const std::string& levelId) const;
    bool demoActive() const { return demoActive_; }
    void setDemoActive(bool active) { demoActive_ = active && demo_.enabled; }

    /// Every boss of an open level: slaying them all ends the game.
    std::vector<std::string> requiredBosses() const;
    EndingDef activeEnding() const;

    /// FNV-1a of the raw file contents: server and clients compare it at join.
    uint64_t contentHash() const { return contentHash_; }

private:
    std::vector<CharacterStats> characters_;
    std::vector<AbilityStats> abilities_;
    HubDef hub_;
    EndingDef ending_;
    std::vector<LevelDef> levels_;
    ItemsDef items_;
    ProgressionDef progression_;
    std::vector<NpcDef> npcs_;
    DemoDef demo_;
    SoundsDef sounds_;
    bool demoActive_ = false;
    uint64_t contentHash_ = 0;

    friend struct DataLoader;
};

} // namespace andesite
