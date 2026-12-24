#pragma once
// The player controller, as the original's: click (or hold) to walk, path found on the
// region's nav grid, corners rounded, the walking direction smoothed. It runs on the client
// and turns input into HeroCommands; the server only ever sees directions and requests.
// Integer/scalar only: pointer pixels become ground points through IGroundPicker, which the
// view implements (and tests replace with a plain mapping).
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
};

template <bg::SimScalar S>
class HeroController final : public bg::ICommandMapper<HeroCommand> {
public:
    using O = bg::ScalarOps<S>;
    using V = bg::Vec2<S>;
    using M = Motion<S>;

    HeroController(const ClientGame<S>& game, const IGroundPicker& picker) : game_(game), picker_(picker) {}

    const std::vector<Point>& path() const { return path_; }
    size_t pathIndex() const { return pathIndex_; }
    bool walking() const { return pathIndex_ < path_.size(); }
    /// The last ground point clicked (presentation: the destination marker).
    std::optional<Point> destination() const { return walking() ? std::optional<Point>(path_.back()) : std::nullopt; }

    void consume(const bg::FrameEventBuffer& frame) override {
        for (const bg::Event& e : frame.events()) {
            if (e.type == bg::EventType::PointerPosition) {
                const auto p = bg::asPointer(e);
                pointerX_ = p.x;
                pointerY_ = p.y;
            } else if (e.type == bg::EventType::Key) {
                const auto k = bg::asKey(e);
                if (k.key == bg::Key::MouseLeft) {
                    if (k.down && !held_) pressed_ = true;
                    held_ = k.down;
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
        if (hero.travelSeq != pathTravelSeq_) {
            stop();
            pathTravelSeq_ = hero.travelSeq;
        }

        ticksSinceRepath_++;
        if (pressed_) {
            pressed_ = false;
            ticksSinceRepath_ = 0;
            moveToCursor(*world, hero);
        } else if (held_ && ticksSinceRepath_ >= ControllerTuning::RepathTicks) {
            ticksSinceRepath_ = 0;
            moveToCursor(*world, hero);
        }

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

    const ClientGame<S>& game_;
    const IGroundPicker& picker_;
    int pointerX_ = 0;
    int pointerY_ = 0;
    bool held_ = false;
    bool pressed_ = false;
    int ticksSinceRepath_ = 0;
    std::vector<Point> path_;
    size_t pathIndex_ = 0;
    uint8_t pathTravelSeq_ = 0;
    V smoothed_{};
};

} // namespace andesite
