#pragma once
// A fake input device: it "looks at the screen" (the client's latest snapshot) and produces
// the same raw key and pointer events a human would. It plugs in where SDL would, so a bot
// is just a client with a different platform layer.
#include <array>
#include <cstdint>

#include "bg/input.hpp"
#include "shooter/client_game.hpp"
#include "shooter/rules.hpp"

namespace shooter {

template <SimScalar S>
class BotInput final : public bg::IEventProducer {
public:
    BotInput(const ShooterClientGame<S>& view, uint32_t seed) : view_(view), rng_(seed) {}

    void poll(bg::FrameEventBuffer& frame, uint32_t now) override {
        static constexpr std::array<bg::Key, 3> horizontal{bg::Key::None, bg::Key::A, bg::Key::D};
        static constexpr std::array<bg::Key, 3> vertical{bg::Key::None, bg::Key::W, bg::Key::S};

        if (now >= nextDecisionAt_) {
            nextDecisionAt_ = now + 300 + rng_.next() % 700;
            change(frame, now, horizontal_, horizontal[rng_.next() % 3]);
            change(frame, now, vertical_, vertical[rng_.next() % 3]);
        }

        Vec2<S> target{};
        if (findTarget(target)) {
            using O = ScalarOps<S>;
            // Aim at the nearest enemy's pixel, with a little jitter so bots sometimes miss.
            const int x = O::toQuarter(target.x) / 4 + rng_.rangeInt(-14, 14);
            const int y = O::toQuarter(target.y) / 4 + rng_.rangeInt(-14, 14);
            bg::pushPointer(frame, now, x, y);
            if (!firing_) bg::pushKey(frame, now, bg::Key::MouseLeft, true);
            firing_ = true;
        } else if (firing_) {
            bg::pushKey(frame, now, bg::Key::MouseLeft, false);
            firing_ = false;
        }
    }

private:
    bool findTarget(Vec2<S>& target) const {
        const auto* snapshot = view_.latest();
        if (snapshot == nullptr || !view_.hasPrediction()) return false;

        bool found = false;
        typename ScalarOps<S>::Wide best{};
        for (const auto& p : snapshot->players()) {
            if (!p.alive || p.id == view_.localPlayerId()) continue;
            const auto d = bg::distanceSquared(p.position, view_.predictedPosition());
            if (found && !(d < best)) continue;
            best = d;
            target = p.position;
            found = true;
        }
        return found;
    }

    static void change(bg::FrameEventBuffer& frame, uint32_t now, bg::Key& current, bg::Key next) {
        if (current == next) return;
        if (current != bg::Key::None) bg::pushKey(frame, now, current, false);
        if (next != bg::Key::None) bg::pushKey(frame, now, next, true);
        current = next;
    }

    const ShooterClientGame<S>& view_;
    GameRng rng_;
    uint32_t nextDecisionAt_ = 0;
    bg::Key horizontal_ = bg::Key::None;
    bg::Key vertical_ = bg::Key::None;
    bool firing_ = false;
};

} // namespace shooter
