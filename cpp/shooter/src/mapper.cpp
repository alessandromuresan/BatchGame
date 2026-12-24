#include "shooter/mapper.hpp"

#include <algorithm>

namespace shooter {

namespace {

constexpr size_t actionIndex(ShooterAction a) { return static_cast<size_t>(a); }

int8_t axis(bool negative, bool positive) { return static_cast<int8_t>((positive ? 127 : 0) - (negative ? 127 : 0)); }

} // namespace

ShooterCommandMapper::ShooterCommandMapper() : ShooterCommandMapper(defaultBindings()) {}

ShooterCommandMapper::ShooterCommandMapper(const Bindings& bindings) : bindings_(bindings) {}

ShooterCommandMapper::Bindings ShooterCommandMapper::defaultBindings() {
    Bindings b{};
    auto bind = [&b](bg::Key key, ShooterAction action) { b[static_cast<size_t>(key)] = action; };
    bind(bg::Key::W, ShooterAction::MoveUp);
    bind(bg::Key::Up, ShooterAction::MoveUp);
    bind(bg::Key::S, ShooterAction::MoveDown);
    bind(bg::Key::Down, ShooterAction::MoveDown);
    bind(bg::Key::A, ShooterAction::MoveLeft);
    bind(bg::Key::Left, ShooterAction::MoveLeft);
    bind(bg::Key::D, ShooterAction::MoveRight);
    bind(bg::Key::Right, ShooterAction::MoveRight);
    bind(bg::Key::MouseLeft, ShooterAction::Fire);
    bind(bg::Key::Space, ShooterAction::Fire);
    return b;
}

void ShooterCommandMapper::consume(const bg::FrameEventBuffer& frame) {
    for (const bg::Event& e : frame.events()) {
        if (e.type == bg::EventType::Key) {
            const auto [key, down] = bg::asKey(e);
            const auto index = static_cast<size_t>(key);
            if (index >= bg::KeyCount) continue;
            held_[index] = down;
            if (down) tapped_[index] = true;
        } else if (e.type == bg::EventType::PointerPosition) {
            const auto [x, y] = bg::asPointer(e);
            pointerX_ = x;
            pointerY_ = y;
        }
    }
}

ShooterCommand ShooterCommandMapper::build(int) {
    std::array<bool, actionIndex(ShooterAction::Count)> active{};
    for (size_t key = 0; key < bg::KeyCount; key++)
        if ((held_[key] || tapped_[key]) && bindings_[key]) active[actionIndex(*bindings_[key])] = true;
    tapped_.fill(false); // a quick tap counts for one tick, not for every tick of the frame

    ShooterCommand command;
    command.moveX = axis(active[actionIndex(ShooterAction::MoveLeft)], active[actionIndex(ShooterAction::MoveRight)]);
    command.moveY = axis(active[actionIndex(ShooterAction::MoveUp)], active[actionIndex(ShooterAction::MoveDown)]);
    command.aimX = static_cast<int16_t>(std::clamp(pointerX_, 0, Config::WorldWidth));
    command.aimY = static_cast<int16_t>(std::clamp(pointerY_, 0, Config::WorldHeight));
    command.buttons = active[actionIndex(ShooterAction::Fire)] ? buttons::Fire : buttons::None;
    return command;
}

} // namespace shooter
