#pragma once
// The player controller, as the original's: click (or hold) to walk, path found on the
// region's nav grid, corners rounded, the walking direction smoothed. It runs on the client
// and turns input into HeroCommands; the server only ever sees directions and requests.
// Integer/scalar only: pointer pixels become ground points through IGroundPicker, which the
// view implements (and tests replace with a plain mapping).
#include <algorithm>
#include <array>
#include <functional>
#include <optional>
#include <vector>

#include "andesite/client_game.hpp"
#include "andesite/command.hpp"
#include "bg/client.hpp"
#include "bg/input.hpp"

namespace andesite {

/// Pointer pixel -> region-local ground point under it, in the local hero's region.
class IGroundPicker {
public:
    virtual ~IGroundPicker() = default;
    virtual std::optional<Point> groundAt(int pixelX, int pixelY) const = 0;
    /// A living enemy whose body is under the pointer, if the picker can tell (the view casts
    /// against the drawn capsules). Otherwise the controller looks near the ground point.
    virtual std::optional<uint16_t> enemyAt(int, int) const { return std::nullopt; }
    /// A town NPC under the pointer (GameData::npcs() index), if the picker can tell.
    virtual std::optional<int> npcAt(int, int) const { return std::nullopt; }
};

/// Something drawn over the world that takes input first (the UI: panels, item labels,
/// buttons). It sees every event; the ones it takes never reach the world.
class IInputLayer {
public:
    virtual ~IInputLayer() = default;
    virtual bool takeEvent(const bg::Event& e) = 0;
};

/// Pointer coordinates are region-local world units (bots and tests).
class DirectPicker final : public IGroundPicker {
public:
    std::optional<Point> groundAt(int x, int y) const override { return Point{x, y}; }
};

struct ControllerTuning {
    static constexpr int RepathTicks = Config::TicksPerSecond / 10; // 0.1 s
    static constexpr int AcceptanceRadius = 40;
    static constexpr int CornerRadius = 90;
    static constexpr int MinTargetDistance = 80;
    static constexpr int SmoothingDivisor = 5; // direction lerp 12/s at 60 Hz = 1/5 a tick
    static constexpr int AbilityRequestTicks = Config::TicksPerSecond * 15 / 100; // 0.15 s
    static constexpr int ChaseRepathTicks = RepathTicks * 5 / 2;
    static constexpr int PickSlack = 30; // ground pick: how far outside the body still counts
    static constexpr int NumHotkeys = 8;
    static constexpr int PendingRepathTicks = Config::TicksPerSecond / 2;
};

template <bg::SimScalar S>
class HeroController final : public bg::ICommandMapper<HeroCommand> {
public:
    using O = bg::ScalarOps<S>;
    using V = bg::Vec2<S>;
    using M = Motion<S>;

    HeroController(ClientGame<S>& game, const IGroundPicker& picker) : game_(game), picker_(picker) {}

    /// The UI: sees input first (optional).
    void setInputLayer(IInputLayer* layer) { layer_ = layer; }
    /// Called when the hero reaches an NPC it was sent to talk to (the UI opens the shop).
    void setOnTalk(std::function<void(int npc)> onTalk) { onTalk_ = std::move(onTalk); }

    /// Walk to a ground item and pick it up when in reach (clicking its label).
    void pickUp(uint16_t groundId) {
        if (blocked_) return;
        pendingPickup_ = groundId;
        pendingNpc_ = -1;
        attackTarget_ = 0;
        pendingRepathIn_ = 0;
    }
    /// Walk to a town NPC and talk to it when in reach (clicking it).
    void talkTo(int npc) {
        if (blocked_) return;
        pendingNpc_ = npc;
        pendingPickup_ = 0;
        attackTarget_ = 0;
        pendingRepathIn_ = 0;
    }
    uint16_t pendingPickup() const { return pendingPickup_; }
    int pendingNpc() const { return pendingNpc_; }
    /// The NPC under the pointer (highlight), or -1.
    int hoveredNpc() const { return hoveredNpc_; }

    const std::vector<Point>& path() const { return path_; }
    /// The skill on the right button (0-based index into the hero's skills).
    int selectedSkill() const { return selectedSkill_; }
    void selectSkill(int skill) {
        if (skill >= 0 && skill < MaxHeroSkills) selectedSkill_ = skill;
    }
    /// F1..F8 -> skill index, or -1 (D2: one key per skill).
    int hotkey(int slot) const { return hotkeys_[static_cast<size_t>(slot)]; }
    void bindHotkey(int slot, int skill) {
        for (int& h : hotkeys_)
            if (h == skill) h = -1;
        hotkeys_[static_cast<size_t>(slot)] = skill;
    }
    /// The enemy being attacked (attack-move), or 0.
    uint16_t attackTarget() const { return attackTarget_; }
    /// The enemy under the pointer (presentation: highlight, name plate), or 0.
    uint16_t hoveredEnemy() const { return hovered_; }
    /// Clicks and keys are ignored while a menu owns the input (set by the UI).
    void setInputBlocked(bool blocked) { blocked_ = blocked; }
    size_t pathIndex() const { return pathIndex_; }
    bool walking() const { return pathIndex_ < path_.size(); }
    /// The last ground point clicked (presentation: the destination marker).
    std::optional<Point> destination() const { return walking() ? std::optional<Point>(path_.back()) : std::nullopt; }

    void consume(const bg::FrameEventBuffer& frame) override {
        for (const bg::Event& e : frame.events()) {
            if (layer_ != nullptr && layer_->takeEvent(e)) {
                if (e.type == bg::EventType::PointerPosition) {
                    const auto p = bg::asPointer(e);
                    pointerX_ = p.x;
                    pointerY_ = p.y;
                }
                continue;
            }
            if (e.type == bg::EventType::PointerPosition) {
                const auto p = bg::asPointer(e);
                pointerX_ = p.x;
                pointerY_ = p.y;
            } else if (e.type == bg::EventType::Key) {
                const auto k = bg::asKey(e);
                if (k.key == bg::Key::MouseLeft) {
                    if (k.down && !held_ && !blocked_) pressed_ = true;
                    held_ = k.down && !blocked_;
                } else if (k.key == bg::Key::MouseRight) {
                    skillHeld_ = k.down && !blocked_;
                } else if (k.down && !blocked_ && k.key >= bg::Key::F1 && k.key <= bg::Key::F8) {
                    const int slot = static_cast<int>(k.key) - static_cast<int>(bg::Key::F1);
                    if (hotkeys_[static_cast<size_t>(slot)] >= 0) selectSkill(hotkeys_[static_cast<size_t>(slot)]);
                } else if (k.down && !blocked_ && k.key >= bg::Key::D1 && k.key <= bg::Key::D9) {
                    // Belt keys 1..N: drink.
                    const int slot = static_cast<int>(k.key) - static_cast<int>(bg::Key::D1);
                    const Snapshot* s = game_.latest();
                    if (s != nullptr && slot < static_cast<int>(s->self.belt.size()) && !s->self.belt[static_cast<size_t>(slot)].empty())
                        game_.request({ClientMessage::UsePotion, static_cast<uint8_t>(slot), 0});
                }
            }
        }
    }

    HeroCommand build(int) override {
        HeroCommand cmd;
        const World* world = game_.world();
        if (world == nullptr || !game_.hasPrediction()) return cmd;
        const HeroMotion<S>& hero = game_.localHero();
        cmd.travelSeq = hero.travelSeq;
        copyRequest(cmd);
        if (hero.travelSeq != pathTravelSeq_) {
            stop();
            pathTravelSeq_ = hero.travelSeq;
        }

        ticksSinceRepath_++;
        ticksSinceAbility_++;
        if (!hero.alive) {
            stop();
            attackTarget_ = 0;
            pressed_ = false;
            return cmd;
        }
        hovered_ = enemyUnderCursor(hero);
        const bool combat = !world->region(hero.region).isSafeZone();
        hoveredNpc_ = -1;
        if (hero.region == 0)
            if (const auto npc = picker_.npcAt(pointerX_, pointerY_)) hoveredNpc_ = *npc;
        if (pressed_) {
            pressed_ = false;
            ticksSinceRepath_ = 0;
            pendingPickup_ = 0;
            pendingNpc_ = -1;
            attackTarget_ = combat ? hovered_ : 0;
            if (attackTarget_ == 0 && hoveredNpc_ >= 0) talkTo(hoveredNpc_);
            else if (attackTarget_ == 0) moveToCursor(*world, hero);
        } else if (held_ && attackTarget_ == 0 && ticksSinceRepath_ >= ControllerTuning::RepathTicks) {
            // While attacking, holding keeps the same target (D2); otherwise keep walking.
            ticksSinceRepath_ = 0;
            moveToCursor(*world, hero);
        }

        if (skillHeld_ && combat && ticksSinceAbility_ >= ControllerTuning::AbilityRequestTicks) castSkill(cmd, hero);
        else if (attackTarget_ != 0) updateAttack(cmd, *world, hero);
        updatePending(*world, hero);

        const V dir = followPath(hero);
        cmd.moveX = static_cast<int16_t>(O::floorToInt(O::mulInt(dir.x, 1024)));
        cmd.moveY = static_cast<int16_t>(O::floorToInt(O::mulInt(dir.y, 1024)));
        return cmd;
    }

    void stop() {
        path_.clear();
        pathIndex_ = 0;
        smoothed_ = {};
    }

private:
    /// Walking to an item or an NPC: act once in reach, else keep (re)pathing toward it.
    void updatePending(const World& world, const HeroMotion<S>& hero) {
        std::optional<Point> goal;
        int reach = 0;
        if (pendingPickup_ != 0) {
            const Snapshot* s = game_.latest();
            if (s != nullptr)
                for (const SnapshotGroundItem& g : s->groundItems)
                    if (g.id == pendingPickup_) goal = Point{g.x, g.y};
            if (!goal) {
                pendingPickup_ = 0;
                return;
            }
            reach = static_cast<int>(roundNum(game_.data().items().pickupRange));
        } else if (pendingNpc_ >= 0) {
            const auto& npcs = game_.data().npcs();
            if (hero.region != 0 || pendingNpc_ >= static_cast<int>(npcs.size())) {
                pendingNpc_ = -1;
                return;
            }
            const NpcDef& def = npcs[static_cast<size_t>(pendingNpc_)];
            goal = world.hubLocal(static_cast<int>(roundNum(def.position.x)), static_cast<int>(roundNum(def.position.y)));
            reach = static_cast<int>(roundNum(def.talkRange));
        } else {
            return;
        }
        const Point at = M::toPoint(hero.position);
        const int64_t dx = goal->x - at.x, dy = goal->y - at.y;
        if (dx * dx + dy * dy <= int64_t{reach} * reach) {
            stop();
            if (pendingPickup_ != 0) game_.request({ClientMessage::PickUp, 0, pendingPickup_});
            else {
                game_.request({ClientMessage::Greet, static_cast<uint8_t>(pendingNpc_), 0});
                if (onTalk_) onTalk_(pendingNpc_);
            }
            pendingPickup_ = 0;
            pendingNpc_ = -1;
            return;
        }
        // Path when not walking (at once the first time, then at most every 0.5 s).
        if (!walking() && --pendingRepathIn_ <= 0) {
            pendingRepathIn_ = ControllerTuning::PendingRepathTicks;
            setDestination(world, hero, *goal);
        }
    }

    const SnapshotEnemy* enemy(uint16_t id) const {
        const Snapshot* s = game_.latest();
        if (s == nullptr || id == 0) return nullptr;
        for (const SnapshotEnemy& e : s->enemies)
            if (e.id == id && !e.dead) return &e;
        return nullptr;
    }

    uint16_t enemyUnderCursor(const HeroMotion<S>& hero) const {
        const Snapshot* s = game_.latest();
        if (s == nullptr) return 0;
        if (const auto picked = picker_.enemyAt(pointerX_, pointerY_)) return enemy(*picked) != nullptr ? *picked : 0;
        const auto ground = picker_.groundAt(pointerX_, pointerY_);
        if (!ground) return 0;
        (void)hero;
        uint16_t best = 0;
        int64_t bestD = 0;
        for (const SnapshotEnemy& e : s->enemies) {
            if (e.dead) continue;
            const int reach = game_.data().characters()[e.character].radius() + ControllerTuning::PickSlack;
            const int64_t dx = e.x / 16 - ground->x, dy = e.y / 16 - ground->y;
            const int64_t d = dx * dx + dy * dy;
            if (d <= int64_t{reach} * reach && (best == 0 || d < bestD)) {
                best = e.id;
                bestD = d;
            }
        }
        return best;
    }

    /// Every command repeats the latest request; the server acts when abilitySeq changes, so a
    /// lost packet delays a request instead of dropping it, and repeats never double it.
    void request(HeroCommand& cmd, int slot, Point target, uint16_t targetEnemy) {
        last_.abilitySeq = ++abilitySeq_;
        last_.ability = static_cast<uint8_t>(slot);
        last_.targetX = static_cast<int16_t>(std::clamp(target.x, 0, Config::MaxRegionSize));
        last_.targetY = static_cast<int16_t>(std::clamp(target.y, 0, Config::MaxRegionSize));
        last_.targetEntity = static_cast<uint16_t>(targetEnemy == 0 ? 0 : targetEnemy + 1);
        copyRequest(cmd);
        ticksSinceAbility_ = 0;
    }
    void copyRequest(HeroCommand& cmd) const {
        cmd.abilitySeq = last_.abilitySeq;
        cmd.ability = last_.ability;
        cmd.targetX = last_.targetX;
        cmd.targetY = last_.targetY;
        cmd.targetEntity = last_.targetEntity;
    }

    void castSkill(HeroCommand& cmd, const HeroMotion<S>& hero) {
        Point target;
        if (const SnapshotEnemy* e = enemy(hovered_)) target = {e->x / 16, e->y / 16};
        else if (const auto ground = picker_.groundAt(pointerX_, pointerY_)) target = *ground;
        else return;
        // Casting stops movement and cancels the attack-move.
        stop();
        attackTarget_ = 0;
        (void)hero;
        request(cmd, selectedSkill_ + 1, target, hovered_);
    }

    void updateAttack(HeroCommand& cmd, const World& world, const HeroMotion<S>& hero) {
        const SnapshotEnemy* e = enemy(attackTarget_);
        if (e == nullptr) {
            attackTarget_ = 0;
            stop();
            return;
        }
        const AbilityStats* basic = game_.data().findAbility("BasicAttack");
        const int range = (basic != nullptr ? static_cast<int>(roundNum(basic->range)) : 150) + game_.data().characters()[e->character].radius();
        const Point target{e->x / 16, e->y / 16};
        const Point at = M::toPoint(hero.position);
        const int64_t dx = target.x - at.x, dy = target.y - at.y;
        if (dx * dx + dy * dy > int64_t{range} * range) {
            // Chase: refresh the path toward the (moving) target.
            if (ticksSinceRepath_ >= ControllerTuning::ChaseRepathTicks || !walking()) {
                ticksSinceRepath_ = 0;
                setDestination(world, hero, target);
            }
            return;
        }
        stop();
        if (ticksSinceAbility_ >= ControllerTuning::AbilityRequestTicks) {
            request(cmd, 0, target, attackTarget_);
            if (!held_) attackTarget_ = 0; // single click = single attack
        }
    }

    void moveToCursor(const World& world, const HeroMotion<S>& hero) {
        const auto ground = picker_.groundAt(pointerX_, pointerY_);
        if (!ground) return;
        const Point at = M::toPoint(hero.position);
        const int64_t dx = ground->x - at.x, dy = ground->y - at.y;
        if (dx * dx + dy * dy < int64_t{ControllerTuning::MinTargetDistance} * ControllerTuning::MinTargetDistance) return;
        setDestination(world, hero, *ground);
    }

    void setDestination(const World& world, const HeroMotion<S>& hero, Point destination) {
        path_ = world.findPath(hero.region, M::toPoint(hero.position), destination);
        if (path_.empty()) path_ = {destination}; // no path: walk straight, collision still applies
        pathIndex_ = 0;
    }

    V followPath(const HeroMotion<S>& hero) {
        if (pathIndex_ >= path_.size()) return {};
        const bool finalPoint = pathIndex_ + 1 == path_.size();
        const V toNext = M::toVec(path_[pathIndex_]) - hero.position;
        const S radius = O::fromInt(finalPoint ? ControllerTuning::AcceptanceRadius : ControllerTuning::CornerRadius);
        // Pass intermediate points early so corners are rounded instead of sharp turns.
        if (bg::lengthSquared(toNext) < O::mulWide(radius, radius)) {
            if (++pathIndex_ >= path_.size()) stop();
            return {};
        }
        const V desired = bg::normalizeOr(toNext, V{});
        if (O::isZero(smoothed_.x) && O::isZero(smoothed_.y)) smoothed_ = facingVector(hero.facing);
        const V blended = smoothed_ + V{O::divInt(desired.x - smoothed_.x, ControllerTuning::SmoothingDivisor),
                                        O::divInt(desired.y - smoothed_.y, ControllerTuning::SmoothingDivisor)};
        smoothed_ = bg::normalizeOr(blended, desired);
        return smoothed_;
    }

    static V facingVector(Angle16 facing) {
        const S radians = O::divInt(O::mulInt(O::pi(), static_cast<int>(facing)), 32768);
        return {O::cos(radians), O::sin(radians)};
    }

    ClientGame<S>& game_;
    const IGroundPicker& picker_;
    IInputLayer* layer_ = nullptr;
    std::function<void(int)> onTalk_;
    uint16_t pendingPickup_ = 0;
    int pendingNpc_ = -1;
    int pendingRepathIn_ = 0;
    int hoveredNpc_ = -1;
    int pointerX_ = 0;
    int pointerY_ = 0;
    bool held_ = false;
    bool pressed_ = false;
    int ticksSinceRepath_ = 0;
    int ticksSinceAbility_ = 1000;
    bool skillHeld_ = false;
    bool blocked_ = false;
    uint8_t abilitySeq_ = 0;
    HeroCommand last_{};
    int selectedSkill_ = 0;
    std::array<int, ControllerTuning::NumHotkeys> hotkeys_{0, 1, 2, -1, -1, -1, -1, -1};
    uint16_t attackTarget_ = 0;
    uint16_t hovered_ = 0;
    std::vector<Point> path_;
    size_t pathIndex_ = 0;
    uint8_t pathTravelSeq_ = 0;
    V smoothed_{};
};

} // namespace andesite
