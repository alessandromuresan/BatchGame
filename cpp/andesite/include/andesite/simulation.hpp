#pragma once
// The authoritative game: the world, heroes, enemies and their AI, abilities, projectiles,
// the boss, portals. Runs on the server only, templated on the simulation scalar (fixed point
// in the game, other scalars in tests). Ported from the original's GAS abilities, enemy and
// boss AI controllers, region activity and game mode.
#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
#include <span>
#include <vector>

#include "andesite/combat.hpp"
#include "andesite/command.hpp"
#include "andesite/data.hpp"
#include "andesite/hero.hpp"
#include "andesite/random.hpp"
#include "andesite/snapshot.hpp"
#include "andesite/world.hpp"
#include "bg/server.hpp"
#include "bg/sim.hpp"

namespace andesite {

struct HeroTraveled {
    int playerId;
    int fromRegion;
    int toRegion;
};
struct EnemyKilled {
    uint16_t enemyId;
    int character;
    int region;
    Point position;
    int itemLevel;
    bool summoned;
    bool boss;
    int killer; // hero id, or -1
};
struct HeroDied {
    int playerId;
};
struct AbilityUsed {
    int playerId; // -1 for enemies
    int ability;
};

struct GameEvents {
    bg::EventStream<HeroTraveled> traveled;
    bg::EventStream<EnemyKilled> killed;
    bg::EventStream<HeroDied> heroDied;
    bg::EventStream<AbilityUsed> abilities;
    void clear() {
        traveled.clear();
        killed.clear();
        heroDied.clear();
        abilities.clear();
    }
};

template <bg::SimScalar S>
struct HeroState {
    HeroMotion<S> motion;
    HeroCommand command{};
    bool inPortal = false;
    uint8_t look = 0;
    Attributes<S> attr;
    int respawnTicks = 0;
    bool godMode = false;
    std::array<int, MaxHeroSlots> cooldowns{};
    std::array<int, MaxHeroSlots> cooldownTotal{};
    std::array<uint8_t, MaxHeroSkills> ranks{};
    uint8_t lastAbilitySeq = 0;
    Action action = Action::None;
    uint8_t actionSeq = 0;
    /// Items and progression (steps 5+) add here; recomputeAttributes folds them in.
    S bonusLife{}, bonusMana{}, bonusDamage{}, bonusArmor{};

    bool alive() const { return motion.connected && motion.alive; }
};

template <bg::SimScalar S>
class GameSimulation final : public bg::IServerSimulation<HeroCommand> {
public:
    using O = bg::ScalarOps<S>;
    using M = Motion<S>;
    using V = bg::Vec2<S>;

    GameSimulation(const GameData& data, uint32_t worldSeed) : data_(data), world_(data, worldSeed), rng_(mixSeed(worldSeed, 0xA11CEu)) {
        heroStatsIndex_ = data_.characterIndex("Hero");
        const CharacterStats& hero = data_.character("Hero");
        heroSpeed_ = O::divInt(toScalar<S>(hero.moveSpeed), Config::TicksPerSecond);
        slotAbility_[0] = data_.abilityIndex("BasicAttack");
        for (int i = 0; i < MaxHeroSkills; i++) {
            const auto& skills = data_.progression().skills;
            slotAbility_[static_cast<size_t>(i + 1)] = i < static_cast<int>(skills.size()) ? data_.abilityIndex(skills[static_cast<size_t>(i)].ability) : -1;
        }
        regionOccupiedAt_.assign(static_cast<size_t>(world_.regionCount()), -CombatTuning::RegionLingerTicks - 1);
        spawnEnemies();
    }

    int maxPlayers() const override { return Config::MaxPlayers; }
    int ticksPerSecond() const override { return Config::TicksPerSecond; }
    int snapshotIntervalTicks() const override { return Config::SnapshotIntervalTicks; }
    int currentTick() const { return tick_; }

    const World& world() const { return world_; }
    const GameData& data() const { return data_; }
    std::span<const HeroState<S>> heroes() const { return heroes_; }
    const std::vector<Enemy<S>>& enemies() const { return enemies_; }
    const std::vector<Projectile<S>>& projectiles() const { return projectiles_; }
    const std::vector<Effect>& effects() const { return effects_; }
    const std::vector<TownPortal>& townPortals() const { return townPortals_; }
    S heroSpeedPerTick() const { return heroSpeed_; }
    /// The ability in a hero slot (0 = primary attack), or -1.
    int slotAbility(int slot) const { return slot >= 0 && slot < MaxHeroSlots ? slotAbility_[static_cast<size_t>(slot)] : -1; }
    bool regionAwake(int region) const { return tick_ - regionOccupiedAt_[static_cast<size_t>(region)] <= CombatTuning::RegionLingerTicks; }

    /// Read-only observers (logging, tests), called after each tick with its events.
    std::function<void(int tick, const GameEvents&)> onTickCompleted;

    void bindMessages(bg::IMessageSender& sender) override { messages_ = &sender; }

    void onPlayerJoined(int playerId) override {
        HeroState<S>& h = hero(playerId);
        h = HeroState<S>{};
        h.motion.connected = true;
        h.look = static_cast<uint8_t>(lowestFreeLook(playerId));
        for (int i = 0; i < MaxHeroSkills && i < static_cast<int>(data_.progression().skills.size()); i++)
            h.ranks[static_cast<size_t>(i)] = static_cast<uint8_t>(std::max(0, data_.progression().skills[static_cast<size_t>(i)].startRank));
        restart(playerId);
        if (startRegion_ > 0 && startRegion_ < world_.regionCount()) {
            teleport(playerId, startRegion_, world_.region(startRegion_).arrival);
            for (auto& rank : h.ranks) rank = std::max<uint8_t>(rank, 1);
            const Point at = world_.region(startRegion_).arrival;
            for (size_t i = 0; i < startSpawns_.size(); i++) {
                const S radians = O::divInt(O::mulInt(O::pi(), static_cast<int>(i) * 360 / static_cast<int>(startSpawns_.size()) + 20), 180);
                const Point spot{at.x + O::floorToInt(O::mulInt(O::cos(radians), 550)), at.y + O::floorToInt(O::mulInt(O::sin(radians), 550))};
                spawnArchetype(data_.characterIndex(startSpawns_[i]), startRegion_, spot, num(1), 1, false, 0, false);
            }
            startSpawns_.clear();
        }
        if (messages_ != nullptr) {
            Welcome w;
            w.worldSeed = world_.seed();
            w.dataHash = data_.contentHash();
            w.playerId = static_cast<uint8_t>(playerId);
            w.demo = data_.demoActive();
            const auto bytes = encodeWelcome(w);
            messages_->sendMessage(playerId, bytes);
        }
    }

    void onPlayerLeft(int playerId) override { hero(playerId) = HeroState<S>{}; }

    void onMessage(int, std::span<const uint8_t>) override {}

    HeroCommand sanitize(const HeroCommand& c) const override {
        HeroCommand clean = c;
        clean.moveX = static_cast<int16_t>(std::clamp<int>(c.moveX, -1024, 1024));
        clean.moveY = static_cast<int16_t>(std::clamp<int>(c.moveY, -1024, 1024));
        clean.targetX = static_cast<int16_t>(std::clamp<int>(c.targetX, 0, Config::MaxRegionSize));
        clean.targetY = static_cast<int16_t>(std::clamp<int>(c.targetY, 0, Config::MaxRegionSize));
        clean.ability = static_cast<uint8_t>(std::min<int>(c.ability, MaxHeroSlots - 1));
        return clean;
    }

    void tick(int tick, std::span<const bg::PlayerInput<HeroCommand>> inputs) override {
        tick_ = tick;
        for (const auto& input : inputs)
            if (input.playerId >= 0 && input.playerId < Config::MaxPlayers && hero(input.playerId).motion.connected)
                hero(input.playerId).command = input.command;

        for (int id = 0; id < Config::MaxPlayers; id++) {
            const HeroState<S>& h = hero(id);
            if (h.motion.connected) regionOccupiedAt_[h.motion.region] = tick_;
        }

        for (int id = 0; id < Config::MaxPlayers; id++) tickHero(id);
        tickEnemies();
        tickProjectiles();
        tickEffects();

        if (onTickCompleted) onTickCompleted(tick, events_);
        events_.clear();
    }

    size_t writeSnapshot(int forPlayer, std::span<uint8_t> destination) const override {
        Snapshot s;
        for (size_t i = 0; i < heroes_.size(); i++) {
            const HeroState<S>& h = heroes_[i];
            SnapshotHero& out = s.heroes[i];
            out.connected = h.motion.connected;
            if (!out.connected) continue;
            out.moving = h.motion.moving;
            out.dead = !h.motion.alive;
            out.region = h.motion.region;
            out.travelSeq = h.motion.travelSeq;
            out.x = M::toSixteenths(h.motion.position.x);
            out.y = M::toSixteenths(h.motion.position.y);
            out.pushX = M::toSixteenths(h.motion.push.x);
            out.pushY = M::toSixteenths(h.motion.push.y);
            out.facing = h.motion.facing;
            out.look = h.look;
            out.health = wireAmount(h.attr.health);
            out.maxHealth = wireAmount(h.attr.maxHealth);
            out.mana = wireAmount(h.attr.mana);
            out.maxMana = wireAmount(h.attr.maxMana);
            out.action = h.action;
            out.actionSeq = h.actionSeq;
        }
        int region = 0;
        if (forPlayer >= 0 && forPlayer < Config::MaxPlayers) {
            const HeroState<S>& me = heroes_[static_cast<size_t>(forPlayer)];
            region = me.motion.region;
            for (int i = 0; i < MaxHeroSlots; i++) {
                s.self.cooldownTicks[static_cast<size_t>(i)] = static_cast<uint16_t>(std::clamp(me.cooldowns[static_cast<size_t>(i)], 0, 65535));
                s.self.cooldownTotal[static_cast<size_t>(i)] = static_cast<uint16_t>(std::clamp(me.cooldownTotal[static_cast<size_t>(i)], 0, 65535));
            }
            s.self.skillRanks = me.ranks;
            s.self.respawnTicks = static_cast<uint16_t>(std::max(0, me.respawnTicks));
        }
        for (const Enemy<S>& e : enemies_) {
            if (e.region != region) continue;
            SnapshotEnemy out;
            out.id = e.id;
            out.character = static_cast<uint8_t>(e.character);
            out.dead = e.dead;
            out.boss = e.boss;
            out.moving = e.moving;
            out.x = M::toSixteenths(e.position.x);
            out.y = M::toSixteenths(e.position.y);
            out.facing = e.facing;
            out.health = wireAmount(e.attr.health);
            out.maxHealth = wireAmount(e.attr.maxHealth);
            out.action = e.action;
            out.actionSeq = e.actionSeq;
            s.enemies.push_back(out);
        }
        for (const Projectile<S>& p : projectiles_) {
            if (p.region != region) continue;
            SnapshotProjectile out;
            out.id = p.id;
            out.ability = static_cast<uint8_t>(p.ability);
            out.character = static_cast<uint8_t>(p.character);
            out.x = M::toSixteenths(p.position.x);
            out.y = M::toSixteenths(p.position.y);
            const V dir = bg::normalizeOr(p.velocity, V{});
            out.dirX = static_cast<int16_t>(O::floorToInt(O::mulInt(dir.x, 1024)));
            out.dirY = static_cast<int16_t>(O::floorToInt(O::mulInt(dir.y, 1024)));
            s.projectiles.push_back(out);
        }
        for (const Effect& e : effects_) {
            if (e.region != region) continue;
            s.effects.push_back({e.id, e.kind, static_cast<uint8_t>(e.ability), e.x, e.y, static_cast<uint16_t>(e.radius), static_cast<uint16_t>(e.length),
                                 e.dirX, e.dirY, static_cast<uint16_t>(e.age), static_cast<uint16_t>(e.life)});
        }
        for (const TownPortal& p : townPortals_) s.townPortals.push_back({p.region, p.position.x, p.position.y});
        return andesite::writeSnapshot(s, destination);
    }

    uint64_t stateHash() const override {
        bg::StateHasher hash;
        hash.add(static_cast<int32_t>(tick_));
        hash.add(static_cast<uint32_t>(rng_.state()));
        for (const HeroState<S>& h : heroes_) {
            hash.add(h.motion.connected);
            hash.add(h.motion.alive);
            hash.add(static_cast<uint32_t>(h.motion.region));
            hash.add(O::bits(h.motion.position.x));
            hash.add(O::bits(h.motion.position.y));
            hash.add(static_cast<uint32_t>(h.motion.facing));
            hash.add(static_cast<uint32_t>(h.motion.travelSeq));
            hash.add(O::bits(h.attr.health));
            hash.add(O::bits(h.attr.mana));
            hash.add(h.inPortal);
        }
        for (const Enemy<S>& e : enemies_) {
            hash.add(static_cast<uint32_t>(e.id));
            hash.add(O::bits(e.position.x));
            hash.add(O::bits(e.position.y));
            hash.add(O::bits(e.attr.health));
            hash.add(e.dead);
        }
        for (const Projectile<S>& p : projectiles_) {
            hash.add(O::bits(p.position.x));
            hash.add(O::bits(p.position.y));
        }
        return hash.value();
    }

    // ---- tests and cheats ------------------------------------------------------------------

    /// Put a hero somewhere (counts as travel).
    void teleport(int playerId, int region, Point to) {
        HeroState<S>& h = hero(playerId);
        const int from = h.motion.region;
        h.motion.region = static_cast<uint8_t>(region);
        h.motion.position = M::toVec(to);
        h.motion.push = {};
        h.motion.travelSeq++;
        h.inPortal = false;
        regionOccupiedAt_[static_cast<size_t>(region)] = tick_;
        events_.traveled.emit({playerId, from, region});
    }

    /// Spawn an enemy archetype (returns its id, or 0 if it does not exist or does not fit).
    uint16_t spawnEnemy(const std::string& characterId, int region, Point at, int itemLevel = 1, Num healthMultiplier = num(1)) {
        return spawnArchetype(data_.characterIndex(characterId), region, at, healthMultiplier, itemLevel, false, 0, true);
    }

    void setGodMode(int playerId, bool on) { hero(playerId).godMode = on; }
    /// Debugging: heroes join at this region's arrival point instead of the hub (and learn
    /// every skill). Part of the setup, like the seed: a replay needs the same value.
    void setStartRegion(int region) { startRegion_ = region; }
    /// Debugging: when the first hero joins there, these enemies appear around it.
    void setStartSpawns(std::vector<std::string> ids) { startSpawns_ = std::move(ids); }
    void hurtHero(int playerId, int amount) { damageHero(playerId, O::fromInt(amount), -1); }
    void hurtEnemy(uint16_t id, int amount, int killer = -1) {
        if (Enemy<S>* e = findEnemy(id)) damageEnemy(*e, O::fromInt(amount), killer);
    }
    void setSkillRank(int playerId, int skill, int rank) {
        hero(playerId).ranks[static_cast<size_t>(skill)] = static_cast<uint8_t>(rank);
    }
    Enemy<S>* findEnemy(uint16_t id) {
        for (Enemy<S>& e : enemies_)
            if (e.id == id) return &e;
        return nullptr;
    }
    const Enemy<S>* findEnemy(uint16_t id) const {
        for (const Enemy<S>& e : enemies_)
            if (e.id == id) return &e;
        return nullptr;
    }
    /// Removes every enemy (tests that want an empty world).
    void clearEnemies() { enemies_.clear(); }

    /// Items and progression bonuses changed: recompute the maxima (keeping current values).
    void recomputeAttributes(int playerId) {
        HeroState<S>& h = hero(playerId);
        const CharacterStats& stats = data_.character("Hero");
        h.attr.maxHealth = toScalar<S>(stats.maxHealth) + h.bonusLife;
        h.attr.maxMana = toScalar<S>(stats.maxMana) + h.bonusMana;
        h.attr.bonusDamage = h.bonusDamage;
        h.attr.armor = h.bonusArmor;
        h.attr.manaRegenPerTick = O::divInt(toScalar<S>(stats.manaRegen), Config::TicksPerSecond);
        h.attr.health = std::min(h.attr.health, h.attr.maxHealth);
        h.attr.mana = std::min(h.attr.mana, h.attr.maxMana);
    }

private:
    HeroState<S>& hero(int id) { return heroes_[static_cast<size_t>(id)]; }
    const HeroState<S>& hero(int id) const { return heroes_[static_cast<size_t>(id)]; }

    int lowestFreeLook(int self) const {
        for (int look = 0; look < Config::MaxPlayers; look++) {
            bool taken = false;
            for (int i = 0; i < Config::MaxPlayers; i++)
                taken = taken || (i != self && heroes_[static_cast<size_t>(i)].motion.connected && heroes_[static_cast<size_t>(i)].look == look);
            if (!taken) return look;
        }
        return 0;
    }

    void send(int playerId, std::initializer_list<uint8_t> bytes) {
        if (messages_ == nullptr) return;
        const std::vector<uint8_t> message(bytes);
        messages_->sendMessage(playerId, message);
    }

    void play(HeroState<S>& h, Action a) {
        if (a == Action::None) return;
        h.action = a;
        h.actionSeq++;
    }
    static void play(Enemy<S>& e, Action a) {
        if (a == Action::None) return;
        e.action = a;
        e.actionSeq++;
    }

    uint16_t nextId() {
        if (++nextId_ == 0) nextId_ = 1;
        return nextId_;
    }

    void addEffect(int region, EffectKind kind, int ability, V at, int radius, int life, int length = 0, V dir = {}) {
        Effect e;
        e.id = nextId();
        e.region = static_cast<uint8_t>(region);
        e.kind = kind;
        e.ability = std::max(ability, 0);
        e.x = M::toSixteenths(at.x);
        e.y = M::toSixteenths(at.y);
        e.radius = radius;
        e.length = length;
        e.dirX = static_cast<int16_t>(O::floorToInt(O::mulInt(dir.x, 1024)));
        e.dirY = static_cast<int16_t>(O::floorToInt(O::mulInt(dir.y, 1024)));
        e.life = life;
        effects_.push_back(e);
    }

    // ---- heroes --------------------------------------------------------------------------------

    /// (Re)start a hero in the hub with full life and mana (items and progression are kept).
    void restart(int id) {
        HeroState<S>& h = hero(id);
        recomputeAttributes(id);
        h.attr.health = h.attr.maxHealth;
        h.attr.mana = h.attr.maxMana;
        h.motion.alive = true;
        h.respawnTicks = 0;
        h.cooldowns = {};
        h.action = Action::None;
        const int from = h.motion.region;
        h.motion.region = 0;
        h.motion.position = M::toVec(world_.heroStart(id));
        h.motion.push = {};
        h.motion.travelSeq++;
        h.inPortal = false;
        if (from != 0) events_.traveled.emit({id, from, 0});
    }

    void tickHero(int id) {
        HeroState<S>& h = hero(id);
        if (!h.motion.connected) return;
        if (!h.motion.alive) {
            if (--h.respawnTicks <= 0) {
                restart(id);
                send(id, {static_cast<uint8_t>(ServerMessage::Traveled), 0});
            }
            return;
        }
        h.attr.mana = std::min(h.attr.maxMana, h.attr.mana + h.attr.manaRegenPerTick);
        for (int& c : h.cooldowns) c = std::max(0, c - 1);
        if (h.command.abilitySeq != h.lastAbilitySeq) {
            h.lastAbilitySeq = h.command.abilitySeq;
            if (h.command.travelSeq == h.motion.travelSeq) heroAbility(id, h);
        }
        stepHero(world_, h.motion, h.command, heroSpeed_);
        checkPortals(id, h);
    }

    void checkPortals(int id, HeroState<S>& h) {
        bool overlapping = false;
        int destRegion = -1;
        Point destination{};
        const S reach = O::fromInt(World::PortalRadius + World::HeroRadius);
        const auto inside = [&](Point p) { return bg::distanceSquared(h.motion.position, M::toVec(p)) < O::mulWide(reach, reach); };
        for (const Portal& p : world_.portals()) {
            if (p.region != h.motion.region || !inside(p.position)) continue;
            overlapping = true;
            if (!p.sealed && destRegion < 0) {
                destRegion = p.destRegion;
                destination = p.destination;
            }
        }
        for (const TownPortal& p : townPortals_) {
            if (p.region != h.motion.region || !inside(p.position)) continue;
            overlapping = true;
            if (destRegion < 0) {
                destRegion = 0;
                destination = world_.hub().arrival;
            }
        }
        // Like a trigger volume: travel when the hero steps in, not while it stands inside.
        if (overlapping && !h.inPortal && destRegion >= 0) {
            teleport(id, destRegion, destination);
            send(id, {static_cast<uint8_t>(ServerMessage::Traveled), static_cast<uint8_t>(destRegion)});
            return;
        }
        h.inPortal = overlapping;
    }

    void heroAbility(int id, HeroState<S>& h) {
        const int slot = h.command.ability;
        const int abilityIndex = slotAbility(slot);
        if (abilityIndex < 0) return;
        const Region& region = world_.region(h.motion.region);
        if (region.isSafeZone()) return; // town: no combat (checked by the client too)
        const int rank = slot == 0 ? 1 : h.ranks[static_cast<size_t>(slot - 1)];
        if (rank <= 0) return; // not learned
        const AbilityStats& a = data_.abilities()[static_cast<size_t>(abilityIndex)];
        if (h.cooldowns[static_cast<size_t>(slot)] > 0) return;
        const S cost = toScalar<S>(a.manaCost);
        if (h.attr.mana < cost) return;
        const V target = M::toVec({h.command.targetX, h.command.targetY});

        if (a.id == "BasicAttack") {
            Enemy<S>* e = h.command.targetEntity > 0 ? findEnemy(static_cast<uint16_t>(h.command.targetEntity - 1)) : nullptr;
            if (e == nullptr || e->dead || e->region != h.motion.region) return;
            const S maxDistance = toScalar<S>(a.range) + O::fromInt(e->radius + CombatTuning::MeleeTolerance);
            if (O::mulWide(maxDistance, maxDistance) < bg::distanceSquared(h.motion.position, e->position)) return;
            commit(h, slot, a, cost);
            face(h.motion.facing, h.motion.position, e->position);
            damageEnemy(*e, heroDamage(h, a, rank), id);
        } else if (a.heal.num > 0) { // Heal
            commit(h, slot, a, cost);
            h.attr.health = std::min(h.attr.maxHealth, h.attr.health + toScalar<S>(a.heal) * rankScale<S>(a.healPerRank, rank));
            addEffect(h.motion.region, EffectKind::Burst, abilityIndex, h.motion.position, static_cast<int>(roundNum(a.radius)), CombatTuning::BurstTicks);
        } else if (a.radius.num > 0) { // Nova
            commit(h, slot, a, cost);
            const S damage = heroDamage(h, a, rank);
            for (Enemy<S>& e : enemies_) {
                if (e.dead || e.region != h.motion.region) continue;
                const S reach = toScalar<S>(a.radius) + O::fromInt(e.radius);
                if (bg::distanceSquared(e.position, h.motion.position) <= O::mulWide(reach, reach)) damageEnemy(e, damage, id);
            }
            addEffect(h.motion.region, EffectKind::Burst, abilityIndex, h.motion.position, static_cast<int>(roundNum(a.radius)), CombatTuning::BurstTicks);
        } else { // Firebolt
            commit(h, slot, a, cost);
            V dir = bg::normalizeOr(target - h.motion.position, V{});
            if (O::isZero(dir.x) && O::isZero(dir.y)) dir = facingVector(h.motion.facing);
            h.motion.facing = angleOf(dir);
            spawnProjectile(h.motion.region, Team::Heroes, id, abilityIndex, heroStatsIndex_, h.motion.position, dir, heroDamage(h, a, rank));
        }
        events_.abilities.emit({id, abilityIndex});
    }

    void commit(HeroState<S>& h, int slot, const AbilityStats& a, S cost) {
        h.attr.mana = h.attr.mana - cost;
        const int cooldown = secondsToTicks(a.cooldown);
        h.cooldowns[static_cast<size_t>(slot)] = cooldown;
        h.cooldownTotal[static_cast<size_t>(slot)] = cooldown;
        play(h, actionFromName(a.animation));
    }

    S heroDamage(const HeroState<S>& h, const AbilityStats& a, int rank) const {
        const S amount = toScalar<S>(a.damage);
        const S scale = toScalar<S>(data_.character("Hero").damageScale);
        const S bonus = S{} < amount ? h.attr.bonusDamage : S{};
        return amount * scale * rankScale<S>(a.damagePerRank, rank) + bonus;
    }

    static void face(Angle16& facing, V from, V to) {
        const V d = to - from;
        if (!O::isZero(d.x) || !O::isZero(d.y)) facing = angleOf(d);
    }

    static V facingVector(Angle16 facing) {
        const S radians = O::divInt(O::mulInt(O::pi(), static_cast<int>(facing)), 32768);
        return {O::cos(radians), O::sin(radians)};
    }

    void damageHero(int id, S amount, int sourceEnemy) {
        HeroState<S>& h = hero(id);
        if (!h.alive() || h.godMode || !(S{} < amount)) return;
        (void)sourceEnemy;
        const S dealt = mitigate(amount, h.attr.armor, toScalar<S>(data_.items().armorScale));
        h.attr.health = std::max(S{}, h.attr.health - dealt);
        if (O::isZero(h.attr.health)) {
            h.motion.alive = false;
            h.motion.push = {};
            h.respawnTicks = CombatTuning::RespawnTicks;
            play(h, Action::Death);
            events_.heroDied.emit({id});
            send(id, {static_cast<uint8_t>(ServerMessage::HeroDied)});
            for (Enemy<S>& e : enemies_)
                if (e.target == id) e.target = -1;
        } else {
            play(h, Action::Hit);
        }
    }

    // ---- enemies -------------------------------------------------------------------------------

    void spawnEnemies() {
        const auto& levels = data_.levels();
        for (const Region& region : world_.regions()) {
            if (region.levelIndex < 0) continue;
            const LevelDef& level = levels[static_cast<size_t>(region.levelIndex)];
            // Weights as integers in 1/1000.
            int64_t total = 0;
            for (const EnemySpawnEntry& e : level.enemies) total += scaledNum(e.weight, 1000);
            if (total <= 0) continue;
            const int itemLevel = std::max(1, level.order);

            const bool bossRegion = !level.boss.empty() && region.kind == RegionKind::Dungeon && region.dungeonIndex == level.dungeonCount - 1 &&
                                    region.layout.hasBossRoom;
            if (bossRegion) {
                const uint16_t id = spawnArchetype(data_.characterIndex(level.boss), region.index, region.layout.bossPoint, level.healthMultiplier, itemLevel,
                                                   false, 0, false);
                if (Enemy<S>* boss = findEnemy(id)) face(boss->facing, boss->position, M::toVec(region.layout.cellCenter(region.layout.start)));
            }

            Random rng(region.seed + 1);
            for (const Point local : region.layout.enemySpawns) {
                if (bossRegion) {
                    RectI room = region.layout.bossRoom;
                    room.minX -= 1;
                    room.minY -= 1;
                    room.maxX += 1;
                    room.maxY += 1;
                    if (room.contains(local)) continue;
                }
                // Weighted pick from the level's enemy table.
                int64_t pick = rng.weightedPick(total);
                std::string enemyId = level.enemies.back().enemy;
                for (const EnemySpawnEntry& e : level.enemies) {
                    pick -= scaledNum(e.weight, 1000);
                    if (pick < 0) {
                        enemyId = e.enemy;
                        break;
                    }
                }
                const int character = data_.characterIndex(enemyId);
                if (character < 0) continue;
                const CharacterStats& stats = data_.characters()[static_cast<size_t>(character)];
                // A pack around the spawn point: the first at the point, the rest on a small ring.
                const int packSize = rng.range(std::max(1, stats.packMin), std::max(stats.packMin, stats.packMax));
                const int ringStart = rng.range(0, 359);
                for (int member = 0; member < packSize; member++) {
                    Point spot = local;
                    if (member > 0) {
                        const int degrees = ringStart + member * 360 / std::max(1, packSize - 1);
                        const S radians = O::divInt(O::mulInt(O::pi(), degrees), 180);
                        spot.x += O::floorToInt(O::mulInt(O::cos(radians), World::PackRadius));
                        spot.y += O::floorToInt(O::mulInt(O::sin(radians), World::PackRadius));
                    }
                    const uint16_t id = spawnArchetype(character, region.index, spot, level.healthMultiplier, itemLevel, false, 0, false);
                    if (Enemy<S>* e = findEnemy(id)) e->facing = static_cast<Angle16>(rng.range(0, 65535));
                }
            }
        }
    }

    uint16_t spawnArchetype(int character, int region, Point at, Num healthMultiplier, int itemLevel, bool summoned, uint16_t summoner, bool force) {
        if (character < 0 || region < 0 || region >= world_.regionCount()) return 0;
        const CharacterStats& stats = data_.characters()[static_cast<size_t>(character)];
        const Region& r = world_.region(region);
        if (!force && !r.circleFree(at, stats.radius())) return 0; // "don't spawn if colliding"
        Enemy<S> e;
        e.id = nextId();
        e.character = character;
        e.region = static_cast<uint8_t>(region);
        e.boss = stats.behavior == "Boss";
        e.summoned = summoned;
        e.summoner = summoner;
        e.itemLevel = itemLevel;
        e.radius = stats.radius();
        e.position = M::toVec(at);
        e.attr.maxHealth = toScalar<S>(stats.maxHealth) * toScalar<S>(healthMultiplier);
        e.attr.health = e.attr.maxHealth;
        e.thinkIn = rng_.range(0, CombatTuning::ThinkTicks - 1); // random phase: not all on one tick
        enemies_.push_back(std::move(e));
        return enemies_.back().id;
    }

    const CharacterStats& statsOf(const Enemy<S>& e) const { return data_.characters()[static_cast<size_t>(e.character)]; }

    /// The archetype's abilities: attack (by behaviour), and the boss's charge and summon.
    const AbilityStats* attackAbility(const Enemy<S>& e) const {
        const std::string& behavior = statsOf(e).behavior;
        return data_.findAbility(behavior == "Boss" ? "HumbabaClaw" : behavior == "Ranged" ? "EnemyBolt" : "EnemyMelee");
    }

    void damageEnemy(Enemy<S>& e, S amount, int killer) {
        if (e.dead || !(S{} < amount)) return;
        e.attr.health = std::max(S{}, e.attr.health - mitigate(amount, e.attr.armor, toScalar<S>(data_.items().armorScale)));
        if (!O::isZero(e.attr.health)) {
            if (e.phase == BossPhase::None) play(e, Action::Hit);
            // Being hit wakes the enemy's interest in its attacker.
            if (killer >= 0 && e.target < 0) e.target = killer;
            return;
        }
        e.dead = true;
        e.moving = false;
        e.path.clear();
        e.hasGoal = false;
        e.corpseTicks = secondsToTicks(statsOf(e).corpseLifeSpan);
        if (e.telegraph != 0) removeEffect(e.telegraph);
        e.phase = BossPhase::None;
        play(e, Action::Death);
        const Point at = M::toPoint(e.position);
        events_.killed.emit({e.id, e.character, e.region, at, e.itemLevel, e.summoned, e.boss, killer});
        if (e.boss) {
            // A portal back to town opens in the boss room.
            townPortals_.push_back({e.region, world_.bossPortalSpot(e.region, at)});
            for (int id = 0; id < Config::MaxPlayers; id++)
                if (hero(id).motion.connected) send(id, {static_cast<uint8_t>(ServerMessage::BossSlain), static_cast<uint8_t>(e.character)});
        }
    }

    void removeEffect(uint16_t id) {
        effects_.erase(std::remove_if(effects_.begin(), effects_.end(), [id](const Effect& f) { return f.id == id; }), effects_.end());
    }

    void tickEnemies() {
        for (Enemy<S>& e : enemies_) {
            if (e.dead) {
                e.corpseTicks--;
                continue;
            }
            if (!regionAwake(e.region)) {
                e.moving = false;
                continue; // asleep: no thinking, no moving
            }
            for (int& c : e.cooldowns) c = std::max(0, c - 1);
            if (e.boss && e.phase != BossPhase::None) {
                tickBossPhase(e);
                continue;
            }
            if (--e.thinkIn <= 0) {
                e.thinkIn = CombatTuning::ThinkTicks;
                if (e.boss) thinkBoss(e);
                else think(e);
            }
            walk(e);
        }
        separate();
        enemies_.erase(std::remove_if(enemies_.begin(), enemies_.end(), [](const Enemy<S>& e) { return e.dead && e.corpseTicks <= 0; }), enemies_.end());
    }

    /// Keep the current target unless it died, left, or ran beyond the leash; else the nearest
    /// living hero in the aggro radius.
    int updateTarget(Enemy<S>& e) {
        const S aggro = toScalar<S>(statsOf(e).aggroRadius);
        if (e.target >= 0) {
            const HeroState<S>& t = hero(e.target);
            const S leash = O::divInt(O::mulInt(aggro, CombatTuning::LeashPercent), 100);
            if (!t.alive() || t.motion.region != e.region || O::mulWide(leash, leash) < bg::distanceSquared(t.motion.position, e.position)) e.target = -1;
        }
        if (e.target < 0) {
            typename O::Wide best = O::mulWide(aggro, aggro);
            for (int id = 0; id < Config::MaxPlayers; id++) {
                const HeroState<S>& t = hero(id);
                if (!t.alive() || t.motion.region != e.region) continue;
                const auto d = bg::distanceSquared(t.motion.position, e.position);
                if (d < best) {
                    best = d;
                    e.target = id;
                }
            }
        }
        return e.target;
    }

    bool sight(const Enemy<S>& e, V to) const { return world_.region(e.region).segmentClear(M::toPoint(e.position), M::toPoint(to), 8); }

    void stop(Enemy<S>& e) {
        e.hasGoal = false;
        e.path.clear();
        e.pathIndex = 0;
    }

    void think(Enemy<S>& e) {
        const int target = updateTarget(e);
        if (target < 0) {
            stop(e);
            return;
        }
        const HeroState<S>& t = hero(target);
        const CharacterStats& stats = statsOf(e);
        const S distance = M::length(t.motion.position - e.position);
        const S edge = distance - O::fromInt(World::HeroRadius);
        const S attackRange = toScalar<S>(stats.attackRange);
        const bool inRange = !(attackRange < edge);
        const bool hasSight = sight(e, t.motion.position);
        if (inRange && hasSight) {
            stop(e);
            face(e.facing, e.position, t.motion.position);
            enemyAttack(e, target);
            return;
        }
        // Close in until well inside attack range; ranged ones stop a bit inside theirs. In range
        // but without sight (a pillar): walk all the way, so the path leads around it.
        const int centerRange = O::floorToInt(attackRange) + World::HeroRadius;
        const int acceptance = (inRange && !hasSight) ? CombatTuning::ChaseAcceptanceMin : std::max(centerRange * 8 / 10, CombatTuning::ChaseAcceptanceMin);
        moveTo(e, M::toPoint(t.motion.position), acceptance);
    }

    void moveTo(Enemy<S>& e, Point goal, int acceptance) {
        e.hasGoal = true;
        e.goal = goal;
        e.acceptance = acceptance;
        const Region& r = world_.region(e.region);
        const Point from = M::toPoint(e.position);
        if (r.segmentClear(from, goal, std::min(e.radius, World::NavRadius))) {
            e.path = {goal};
        } else {
            e.path = world_.findPath(e.region, from, goal, CombatTuning::EnemyPathBudget);
            if (e.path.empty()) e.path = {goal};
        }
        e.pathIndex = 0;
    }

    void walk(Enemy<S>& e) {
        e.moving = false;
        if (!e.hasGoal || e.pathIndex >= e.path.size()) return;
        const bool final = e.pathIndex + 1 == e.path.size();
        const V wp = M::toVec(e.path[e.pathIndex]);
        const V to = wp - e.position;
        const auto d2 = bg::lengthSquared(to);
        if (final) {
            const S acc = O::fromInt(e.acceptance);
            if (!(O::mulWide(acc, acc) < d2)) {
                stop(e);
                return;
            }
        } else if (d2 < O::mulWide(O::fromInt(60), O::fromInt(60))) {
            e.pathIndex++;
            return;
        }
        const V dir = bg::normalizeOr(to, V{});
        const S speed = O::divInt(toScalar<S>(statsOf(e).moveSpeed), Config::TicksPerSecond);
        const V before = e.position;
        M::move(world_.region(e.region), e.position, dir * speed, e.radius);
        e.position = M::snap(e.position);
        e.moving = !(e.position == before);
        e.facing = turnAngle(e.facing, angleOf(dir), HeroTuning::TurnPerTick);
    }

    /// Characters don't overlap: enemies give way to heroes and share space among themselves.
    void separate() {
        for (Enemy<S>& e : enemies_) {
            if (e.dead || !regionAwake(e.region)) continue;
            for (int id = 0; id < Config::MaxPlayers; id++) {
                const HeroState<S>& h = hero(id);
                if (!h.alive() || h.motion.region != e.region) continue;
                if (M::pushOutOfCircle(e.position, h.motion.position, e.radius + World::HeroRadius))
                    M::resolve(world_.region(e.region), e.position, e.radius);
            }
        }
        for (size_t i = 0; i < enemies_.size(); i++) {
            Enemy<S>& a = enemies_[i];
            if (a.dead || !regionAwake(a.region)) continue;
            for (size_t j = i + 1; j < enemies_.size(); j++) {
                Enemy<S>& b = enemies_[j];
                if (b.dead || b.region != a.region) continue;
                const int reach = a.radius + b.radius;
                const V d = a.position - b.position;
                if (O::fromInt(reach) < std::max(d.x, -d.x) || O::fromInt(reach) < std::max(d.y, -d.y)) continue;
                const S r = O::fromInt(reach);
                const auto d2 = bg::lengthSquared(d);
                if (!(d2 < O::mulWide(r, r))) continue;
                const S dist = O::sqrtWide(d2);
                const V n = O::isZero(dist) ? V{O::fromInt(1), S{}} : d / dist;
                const S overlap = O::divInt(r - dist, 2);
                // Bosses push through crowds instead of dancing around them.
                const V pa = a.boss ? V{} : n * (b.boss ? overlap + overlap : overlap);
                const V pb = b.boss ? V{} : n * (a.boss ? overlap + overlap : overlap);
                a.position = a.position + pa;
                b.position = b.position - pb;
                M::resolve(world_.region(a.region), a.position, a.radius);
                M::resolve(world_.region(b.region), b.position, b.radius);
                a.position = M::snap(a.position);
                b.position = M::snap(b.position);
            }
        }
    }

    void enemyAttack(Enemy<S>& e, int target) {
        const AbilityStats* a = attackAbility(e);
        if (a == nullptr || e.cooldowns[0] > 0) return;
        const CharacterStats& stats = statsOf(e);
        const HeroState<S>& t = hero(target);
        const S damage = toScalar<S>(a->damage) * toScalar<S>(stats.damageScale);
        if (stats.behavior == "Ranged") {
            e.cooldowns[0] = secondsToTicks(a->cooldown);
            play(e, actionFromName(a->animation));
            const V dir = bg::normalizeOr(t.motion.position - e.position, facingVector(e.facing));
            spawnProjectile(e.region, Team::Enemies, e.id, data_.abilityIndex(a->id), e.character, e.position, dir, damage);
        } else {
            const S maxDistance = toScalar<S>(a->range) + O::fromInt(World::HeroRadius + CombatTuning::MeleeTolerance);
            if (O::mulWide(maxDistance, maxDistance) < bg::distanceSquared(t.motion.position, e.position)) return;
            e.cooldowns[0] = secondsToTicks(a->cooldown);
            play(e, actionFromName(a->animation.empty() ? std::string("Attack") : a->animation));
            damageHero(target, damage, e.id);
        }
        events_.abilities.emit({-1, data_.abilityIndex(a->id)});
    }

    // ---- the boss ------------------------------------------------------------------------------

    int countSummons(const Enemy<S>& boss) const {
        int n = 0;
        for (const Enemy<S>& e : enemies_) n += !e.dead && e.summoner == boss.id + 1 ? 1 : 0;
        return n;
    }

    void thinkBoss(Enemy<S>& e) {
        const int target = updateTarget(e);
        if (target >= 0) {
            const HeroState<S>& t = hero(target);
            const AbilityStats* summon = data_.findAbility("HumbabaSummon");
            if (summon != nullptr && !summon->summon.empty() && e.cooldowns[2] == 0 && countSummons(e) < summon->summonMax) {
                stop(e);
                e.cooldowns[2] = secondsToTicks(summon->cooldown);
                e.phase = BossPhase::SummonWindup;
                e.phaseTicks = std::max(3, secondsToTicks(summon->windupTime));
                play(e, Action::Summon);
                return;
            }
            const AbilityStats* charge = data_.findAbility("HumbabaCharge");
            const S distance = M::length(t.motion.position - e.position);
            if (charge != nullptr && e.cooldowns[1] == 0 && !(distance < toScalar<S>(charge->minRange)) && !(toScalar<S>(charge->range) < distance) &&
                sight(e, t.motion.position) && startCharge(e, *charge, t.motion.position))
                return;
        }
        think(e);
    }

    bool startCharge(Enemy<S>& e, const AbilityStats& charge, V target) {
        const V dir = bg::normalizeOr(target - e.position, V{});
        if ((O::isZero(dir.x) && O::isZero(dir.y)) || charge.speed.num <= 0) return false;
        // The lane ends at the first wall or blocker (or Range): the boss stops there.
        const int dx = O::floorToInt(O::mulInt(dir.x, 1024)), dy = O::floorToInt(O::mulInt(dir.y, 1024));
        const int lane = world_.region(e.region).clearDistance(M::toPoint(e.position), dx, dy, e.radius * 8 / 10, static_cast<int>(roundNum(charge.range)));
        if (lane < roundNum(charge.minRange) / 2) return false;
        stop(e);
        e.cooldowns[1] = secondsToTicks(charge.cooldown);
        e.chargeDir = dir;
        e.laneLength = lane;
        e.chargeHits = 0;
        e.facing = angleOf(dir);
        e.phase = BossPhase::ChargeWindup;
        e.phaseTicks = std::max(3, secondsToTicks(charge.windupTime));
        play(e, Action::ChargeWindup);
        // Telegraph on the floor, from the boss's back edge to where its front will stop.
        const V start = e.position - dir * O::fromInt(e.radius);
        addEffect(e.region, EffectKind::Telegraph, data_.abilityIndex(charge.id), start, static_cast<int>(roundNum(charge.width)), e.phaseTicks,
                  lane + e.radius * 2, dir);
        e.telegraph = effects_.back().id;
        return true;
    }

    void tickBossPhase(Enemy<S>& e) {
        e.moving = false;
        const AbilityStats* charge = data_.findAbility("HumbabaCharge");
        switch (e.phase) {
        case BossPhase::ChargeWindup:
            if (--e.phaseTicks <= 0 && charge != nullptr) {
                e.telegraph = 0;
                e.phase = BossPhase::Charging;
                e.phaseTicks = e.laneLength * Config::TicksPerSecond / std::max<int>(1, static_cast<int>(roundNum(charge->speed))) + Config::TicksPerSecond / 10;
                play(e, Action::Charge);
            }
            break;
        case BossPhase::Charging: {
            if (charge == nullptr) {
                e.phase = BossPhase::None;
                break;
            }
            const S speed = O::divInt(toScalar<S>(charge->speed), Config::TicksPerSecond);
            const V before = e.position;
            M::move(world_.region(e.region), e.position, e.chargeDir * speed, e.radius);
            e.position = M::snap(e.position);
            e.moving = !(e.position == before);
            // Heroes in the lane: the boss's radius plus a margin, in front of its centre.
            const S reach = O::fromInt(e.radius) + O::divInt(toScalar<S>(charge->width), 4) + O::fromInt(World::HeroRadius);
            for (int id = 0; id < Config::MaxPlayers; id++) {
                HeroState<S>& h = hero(id);
                if (!h.alive() || h.motion.region != e.region || (e.chargeHits & (1u << id)) != 0) continue;
                const V offset = h.motion.position - e.position;
                if (O::mulWide(reach, reach) < bg::lengthSquared(offset)) continue;
                if (bg::dot(offset, e.chargeDir) < O::wideFromInt(-20)) continue; // already behind the boss
                e.chargeHits = static_cast<uint8_t>(e.chargeHits | (1u << id));
                damageHero(id, toScalar<S>(charge->damage) * toScalar<S>(statsOf(e).damageScale), e.id);
                if (h.alive() && charge->knockback.num > 0) {
                    // Thrown sideways out of the lane, away from the boss's path.
                    const V side{-e.chargeDir.y, e.chargeDir.x};
                    const S sign = bg::dot(offset, side) < O::wideFromInt(0) ? O::fromInt(-1) : O::fromInt(1);
                    const V away = bg::normalizeOr(e.chargeDir * O::ratio(6, 10) + side * sign, side);
                    h.motion.push = M::snap(away * toScalar<S>(charge->knockback));
                }
            }
            if (--e.phaseTicks <= 0) {
                e.phase = BossPhase::ChargeRecovery;
                e.phaseTicks = CombatTuning::ChargeRecoveryTicks;
            }
            break;
        }
        case BossPhase::ChargeRecovery:
        case BossPhase::SummonRecovery:
            if (--e.phaseTicks <= 0) e.phase = BossPhase::None;
            break;
        case BossPhase::SummonWindup:
            if (--e.phaseTicks <= 0) {
                summonMinions(e);
                e.phase = BossPhase::SummonRecovery;
                e.phaseTicks = CombatTuning::SummonRecoveryTicks;
            }
            break;
        case BossPhase::None: break;
        }
    }

    void summonMinions(Enemy<S>& boss) {
        const AbilityStats* summon = data_.findAbility("HumbabaSummon");
        if (summon == nullptr || summon->summon.empty()) return;
        const int count = std::min(summon->summonCount, summon->summonMax - countSummons(boss));
        const int radius = boss.radius + CombatTuning::SummonRingExtra;
        const int startDegrees = rng_.range(0, 359);
        const LevelDef* level = world_.region(boss.region).levelIndex >= 0 ? &data_.levels()[static_cast<size_t>(world_.region(boss.region).levelIndex)] : nullptr;
        for (int i = 0; i < count; i++) {
            const int degrees = startDegrees + i * 360 / std::max(count, 1);
            const S radians = O::divInt(O::mulInt(O::pi(), degrees), 180);
            const Point at{M::toPoint(boss.position).x + O::floorToInt(O::mulInt(O::cos(radians), radius)),
                           M::toPoint(boss.position).y + O::floorToInt(O::mulInt(O::sin(radians), radius))};
            const std::string& id = summon->summon[static_cast<size_t>(rng_.range(0, static_cast<int>(summon->summon.size()) - 1))];
            const uint16_t minion = spawnArchetype(data_.characterIndex(id), boss.region, at, level != nullptr ? level->healthMultiplier : num(1), boss.itemLevel,
                                                   true, static_cast<uint16_t>(boss.id + 1), false);
            if (Enemy<S>* m = findEnemy(minion)) {
                face(m->facing, boss.position, m->position);
                m->target = boss.target;
                addEffect(boss.region, EffectKind::Burst, data_.abilityIndex(summon->id), m->position, 140, CombatTuning::BurstTicks);
            }
        }
    }

    // ---- projectiles and effects ------------------------------------------------------------

    void spawnProjectile(int region, Team team, int owner, int ability, int character, V from, V dir, S damage) {
        const AbilityStats& a = data_.abilities()[static_cast<size_t>(ability)];
        Projectile<S> p;
        p.id = nextId();
        p.region = static_cast<uint8_t>(region);
        p.team = team;
        p.owner = owner;
        p.ability = ability;
        p.character = std::max(character, 0);
        p.position = M::snap(from + dir * O::fromInt(CombatTuning::ProjectileSpawnOffset));
        p.velocity = dir * O::divInt(toScalar<S>(a.projectileSpeed), Config::TicksPerSecond);
        p.damage = damage;
        p.lifeTicks = CombatTuning::ProjectileLifeTicks;
        projectiles_.push_back(p);
    }

    void tickProjectiles() {
        for (Projectile<S>& p : projectiles_) {
            const Region& r = world_.region(p.region);
            // Two half steps: a bolt never skips through a character or a thin wall.
            bool done = false;
            for (int half = 0; half < 2 && !done; half++) {
                p.position = p.position + V{O::divInt(p.velocity.x, 2), O::divInt(p.velocity.y, 2)};
                const Point at = M::toPoint(p.position);
                if (!r.circleFree(at, CombatTuning::ProjectileRadius)) {
                    done = true;
                    break;
                }
                if (p.team == Team::Heroes) {
                    for (Enemy<S>& e : enemies_) {
                        if (e.dead || e.region != p.region) continue;
                        const S reach = O::fromInt(e.radius + CombatTuning::ProjectileRadius);
                        if (bg::distanceSquared(e.position, p.position) < O::mulWide(reach, reach)) {
                            damageEnemy(e, p.damage, p.owner);
                            done = true;
                            break;
                        }
                    }
                } else {
                    for (int id = 0; id < Config::MaxPlayers; id++) {
                        const HeroState<S>& h = hero(id);
                        if (!h.alive() || h.motion.region != p.region) continue;
                        const S reach = O::fromInt(World::HeroRadius + CombatTuning::ProjectileRadius);
                        if (bg::distanceSquared(h.motion.position, p.position) < O::mulWide(reach, reach)) {
                            damageHero(id, p.damage, p.owner);
                            done = true;
                            break;
                        }
                    }
                }
            }
            p.position = M::snap(p.position);
            if (done) {
                addEffect(p.region, EffectKind::Impact, p.ability, p.position, 40, CombatTuning::ImpactTicks);
                p.lifeTicks = 0;
            } else {
                p.lifeTicks--;
            }
        }
        projectiles_.erase(std::remove_if(projectiles_.begin(), projectiles_.end(), [](const Projectile<S>& p) { return p.lifeTicks <= 0; }), projectiles_.end());
    }

    void tickEffects() {
        for (Effect& e : effects_) e.age++;
        effects_.erase(std::remove_if(effects_.begin(), effects_.end(), [](const Effect& e) { return e.age >= e.life; }), effects_.end());
    }

    const GameData& data_;
    World world_;
    Random rng_;
    S heroSpeed_{};
    int heroStatsIndex_ = 0;
    std::array<int, MaxHeroSlots> slotAbility_{};
    std::array<HeroState<S>, Config::MaxPlayers> heroes_{};
    std::vector<Enemy<S>> enemies_;
    std::vector<Projectile<S>> projectiles_;
    std::vector<Effect> effects_;
    std::vector<TownPortal> townPortals_;
    std::vector<int> regionOccupiedAt_;
    uint16_t nextId_ = 0;
    int startRegion_ = 0;
    std::vector<std::string> startSpawns_;
    GameEvents events_;
    bg::IMessageSender* messages_ = nullptr;
    int tick_ = 0;
};

} // namespace andesite
