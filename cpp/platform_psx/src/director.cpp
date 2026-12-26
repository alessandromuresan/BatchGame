#include "director.hpp"

#include <algorithm>

#include "bg/fixed.hpp"
#include "sounds.hpp"

namespace psx {

using namespace andesite;
using M = Motion<Scalar>;

namespace {
/// By Action; null = no sound.
const char* soundOf(Action a) {
    switch (a) {
    case Action::Attack: return "Attack";
    case Action::Cast: return "Cast";
    case Action::Nova: return "Nova";
    case Action::Heal: return "Heal";
    case Action::Hit: return "Hit";
    case Action::Death: return "Death";
    case Action::ChargeWindup: return "ChargeWindup";
    case Action::Charge: return "Charge";
    case Action::Summon: return "Summon";
    case Action::Drink: return "Drink";
    case Action::Greet: return "Greet";
    default: return nullptr;
    }
}
int find(const std::string& name) { return sounds.find(name.c_str()); }
int distance(int dx, int dy) { return static_cast<int>(bg::isqrt64(static_cast<uint64_t>(int64_t{dx} * dx + int64_t{dy} * dy))); }
} // namespace

Director::Director(const Simulation& sim) : sim_(sim) {
    const GameData& data = sim.data();
    hero_ = data.characterIndex("Hero");
    for (size_t i = 0; i < data.characters().size(); i++) {
        const CharacterStats& c = data.characters()[i];
        Voice v;
        for (int a = 0; a < Actions; a++) {
            v.action[a] = -1;
            const char* name = soundOf(static_cast<Action>(a));
            if (name == nullptr) continue;
            int event = find(c.id + "." + name);
            if (event < 0) event = find(std::string(static_cast<int>(i) == hero_ ? "Hero." : "Enemy.") + name);
            v.action[a] = static_cast<int8_t>(event);
        }
        v.step = static_cast<int8_t>(find(c.id + ".Step"));
        v.stride = static_cast<int>(roundNum(c.stepDistance));
        characters_.push_back(v);
    }
    for (const NpcDef& n : data.npcs()) {
        const int own = find(n.id + ".Greet");
        greetings_.push_back(own >= 0 ? own : sounds.find("Npc.Greet"));
    }
    impact_ = sounds.find("Projectile.Impact");
    warning_ = sounds.find("Boss.ChargeWarning");
    portal_ = sounds.find("World.Portal");
    slain_ = sounds.find("Boss.Slain");
    drop_ = sounds.find("Item.Drop");
    auto orDrop = [this](int event) { return event >= 0 ? event : drop_; };
    dropGold_ = orDrop(sounds.find("Item.Drop.Gold"));
    dropPotion_ = orDrop(sounds.find("Item.Drop.Potion"));
    for (size_t i = 0; i < static_cast<size_t>(ItemRarity::Count); i++) dropRarity_[i] = orDrop(find(std::string("Item.Drop.") + toString(static_cast<ItemRarity>(i))));
    radius_ = static_cast<int>(roundNum(data.sounds().hearingRadius));
    falloff_ = std::max(1, static_cast<int>(roundNum(data.sounds().hearingFalloff)));
    acted_.clear();
    effects_.clear();
}

/// Full within the hearing radius, fading beyond it, and from the side it is on.
void Director::at(Point p, int event) {
    if (event < 0) return;
    const int dx = p.x - listener_.x, dy = p.y - listener_.y;
    if (std::abs(dx) > radius_ + falloff_ || std::abs(dy) > radius_ + falloff_) return;
    const int away = distance(dx, dy);
    const int gain = away <= radius_ ? 4096 : 4096 - (away - radius_) * 4096 / falloff_;
    if (gain <= 40) return;
    // The camera looks along (1, 1): right on the screen is (-1, 1) / sqrt 2.
    const int across = (dy - dx) * 181 / 256;
    sounds.play(event, gain, std::clamp(across * 4096 / (radius_ + falloff_ / 2), -3277, 3277));
}

void Director::step(int character, Point p, bool dead, int* travelled, Point* last) {
    const Voice& v = characters_[static_cast<size_t>(character)];
    const int moved = std::abs(p.x - last->x) + std::abs(p.y - last->y) == 0 ? 0 : distance(p.x - last->x, p.y - last->y);
    *last = p;
    if (v.stride <= 0 || dead || moved >= 400) return; // a jump is travel, not walking
    *travelled += moved;
    if (*travelled < v.stride) return;
    *travelled %= v.stride;
    at(p, v.step);
}

void Director::ticked(const GameEvents& events) {
    for (const HeroTraveled& e : events.traveled.all())
        if (e.playerId == Hero) sounds.play(portal_);
    if (!events.bosses.all().empty()) sounds.play(slain_);
    for (const ItemDropped& e : events.dropped.all()) {
        if (e.region != region_) continue;
        at(e.position, e.item.kind == ItemKind::Gold ? dropGold_ : e.item.kind == ItemKind::Potion ? dropPotion_ : dropRarity_[static_cast<size_t>(e.item.rarity)]);
    }
}

void Director::update() {
    const auto& hero = sim_.heroes()[Hero];
    listener_ = M::toPoint(hero.motion.position);
    if (region_ != hero.motion.region) { // what is already there is not news
        region_ = hero.motion.region;
        acted_.clear();
        effects_.clear();
        heroLast_ = bossLast_ = listener_;
        primed_ = false;
    }
    const auto& chars = characters_;
    auto acted = [&](uint16_t key, int character, Action a, uint8_t seq, Point p) {
        if (acted_.changed(key, seq) && static_cast<int>(a) < Actions) at(p, chars[static_cast<size_t>(character)].action[static_cast<int>(a)]);
    };
    acted(0xFFF0, hero_, hero.action, hero.actionSeq, listener_);
    step(hero_, listener_, !hero.alive(), &heroTravelled_, &heroLast_);
    for (const Enemy<Scalar>& e : sim_.enemies()) {
        if (e.region != region_) continue;
        const Point p = M::toPoint(e.position);
        acted(e.id, e.character, e.action, e.actionSeq, p);
        if (e.boss) step(e.character, p, e.dead, &bossTravelled_, &bossLast_);
    }
    if (sim_.world().region(region_).kind == RegionKind::Hub)
        for (const Npc& n : sim_.npcs())
            if (acted_.changed(static_cast<uint16_t>(0xFF00 + n.def), n.actionSeq) && n.action == Action::Greet) at(n.position, greetings_[static_cast<size_t>(n.def)]);
    for (const Effect& e : sim_.effects()) {
        if (e.region != region_ || !effects_.isNew(e.id) || !primed_) continue;
        if (e.kind == EffectKind::Impact) at({e.x / 16, e.y / 16}, impact_);
        else if (e.kind == EffectKind::Telegraph) at({e.x / 16, e.y / 16}, warning_);
    }
    primed_ = true;
}

void Director::feedback(Feedback what) {
    switch (what) {
    case Feedback::PickedUp: return sounds.play("Item.PickUp");
    case Feedback::PickedUpGold: return sounds.play("Item.PickUp.Gold");
    case Feedback::PickedUpPotion: return sounds.play("Item.PickUp.Potion");
    case Feedback::Bought: return sounds.play("Shop.Buy");
    case Feedback::Sold: return sounds.play("Shop.Sell");
    case Feedback::NoGold: return sounds.play("Shop.NoGold");
    case Feedback::BagFull: return sounds.play("UI.Full");
    case Feedback::LevelUp: return sounds.play("UI.LevelUp");
    default: return;
    }
}

} // namespace psx
