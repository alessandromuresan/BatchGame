#pragma once
// A wandering bot: clicks somewhere walkable near its hero every couple of seconds, and now
// and then heads for a portal. It produces the same pointer and button events a person
// would, in region-local units (pair it with DirectPicker), so it exercises the whole client.
#include <cstdint>

#include "andesite/client_game.hpp"
#include "andesite/random.hpp"
#include "bg/input.hpp"
#include "bg/ledger.hpp"

namespace andesite {

template <bg::SimScalar S>
class WanderBot final : public bg::IEventProducer {
public:
    WanderBot(const ClientGame<S>& game, uint32_t seed) : game_(game), rng_(seed) {}

    void poll(bg::FrameEventBuffer& frame, uint32_t now) override {
        if (releasePending_) {
            bg::pushKey(frame, now, bg::Key::MouseLeft, false);
            releasePending_ = false;
            return;
        }
        const World* world = game_.world();
        if (world == nullptr || !game_.hasPrediction()) return;
        if (nextActionAt_ != 0 && static_cast<int32_t>(now - nextActionAt_) < 0) return;
        nextActionAt_ = now + static_cast<uint32_t>(rng_.range(1200, 3200));

        const HeroMotion<S>& hero = game_.localHero();
        const Region& region = world->region(hero.region);
        const Point at = Motion<S>::toPoint(hero.position);
        Point target = at;
        if (rng_.percent(15)) {
            // A portal in this region (travel keeps the server busy with all its regions).
            int count = 0;
            for (const Portal& p : world->portals()) count += p.region == hero.region && !p.sealed ? 1 : 0;
            int pick = rng_.range(0, std::max(0, count - 1));
            for (const Portal& p : world->portals()) {
                if (p.region != hero.region || p.sealed) continue;
                if (pick-- == 0) target = p.position;
            }
        } else {
            for (int attempt = 0; attempt < 12; attempt++) {
                const Point candidate{at.x + rng_.range(-1400, 1400), at.y + rng_.range(-1400, 1400)};
                if (region.circleFree(candidate, World::HeroRadius)) {
                    target = candidate;
                    break;
                }
            }
        }
        bg::pushPointer(frame, now, target.x, target.y);
        bg::pushKey(frame, now, bg::Key::MouseLeft, true);
        releasePending_ = true;
    }

private:
    const ClientGame<S>& game_;
    Random rng_;
    uint32_t nextActionAt_ = 0;
    bool releasePending_ = false;
};

} // namespace andesite
