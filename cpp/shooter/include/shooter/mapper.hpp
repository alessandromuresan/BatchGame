#pragma once
// Raw keys and pointer -> ShooterCommand. Bindings are per-user configuration and never
// leave the client; the server only ever sees commands.
#include <array>
#include <cstdint>
#include <optional>

#include "bg/client.hpp"
#include "bg/input.hpp"
#include "shooter/rules.hpp"

namespace shooter {

/// How the screen relates to the world, supplied by the presentation layer (which owns the
/// camera). Integers on both sides, so the mapper itself never touches floating point. The
/// default is the 2D top-down view, where a pixel is a world pixel.
class IViewProjection {
public:
    virtual ~IViewProjection() = default;
    struct Point {
        int x = 0;
        int y = 0;
    };
    /// The world point under a pointer pixel, on the plane where shots fly.
    virtual Point screenToWorld(Point pixel) const = 0;
    /// Where a world point appears on screen (bots use this to aim like a human would).
    virtual Point worldToScreen(Point world) const = 0;
    /// A screen-space movement intent (x right, y down, each -127..127) as a world direction.
    virtual Point screenDirectionToWorld(Point direction) const = 0;
};

class TopDownProjection final : public IViewProjection {
public:
    static const TopDownProjection& instance() {
        static const TopDownProjection p;
        return p;
    }
    Point screenToWorld(Point pixel) const override { return pixel; }
    Point worldToScreen(Point world) const override { return world; }
    Point screenDirectionToWorld(Point direction) const override { return direction; }
};

enum class ShooterAction : uint8_t { MoveUp, MoveDown, MoveLeft, MoveRight, Fire, Count };

class ShooterCommandMapper final : public bg::ICommandMapper<ShooterCommand> {
public:
    using Bindings = std::array<std::optional<ShooterAction>, bg::KeyCount>;

    explicit ShooterCommandMapper(const IViewProjection& projection = TopDownProjection::instance());
    ShooterCommandMapper(const Bindings& bindings, const IViewProjection& projection);

    static Bindings defaultBindings();

    void consume(const bg::FrameEventBuffer& frame) override;
    ShooterCommand build(int tick) override;

private:
    Bindings bindings_;
    const IViewProjection* projection_;
    std::array<bool, bg::KeyCount> held_{};
    std::array<bool, bg::KeyCount> tapped_{}; // pressed during the frame, even if already released
    IViewProjection::Point pointer_;
    bool havePointer_ = false;
};

} // namespace shooter
