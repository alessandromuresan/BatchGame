#pragma once
// A wandering bot: clicks somewhere walkable near its hero every couple of seconds, and now
// and then heads for a portal. Near enemies it fights: holds the button on the nearest one,
// or right-clicks a firebolt at it. It produces the same pointer and button events a person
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
            bg::pushKey(frame, now, releaseKey_, false);
            releasePending_ = false;
            return;
        }
        const World* world = game_.world();
        if (world == nullptr || !game_.hasPrediction()) return;
        if (nextActionAt_ != 0 && static_cast<int32_t>(now - nextActionAt_) < 0) return;
        nextActionAt_ = now + static_cast<uint32_t>(rng_.range(1200, 3200));

        const HeroMotion<S>& hero = game_.localHero();
        if (const SnapshotEnemy* enemy = nearestEnemy(hero, 900)) {
            // Fight: a held attack (released on the next action) or a firebolt.
            const bool bolt = rng_.percent(35);
            bg::pushPointer(frame, now, enemy->x / 16, enemy->y / 16);
            bg::pushKey(frame, now, bolt ? bg::Key::MouseRight : bg::Key::MouseLeft, true);
            releaseKey_ = bolt ? bg::Key::MouseRight : bg::Key::MouseLeft;
            releasePending_ = bolt;
            nextActionAt_ = now + static_cast<uint32_t>(bolt ? 350 : rng_.range(700, 1500));
            if (!bolt) holding_ = true;
            return;
        }
        if (holding_) {
            bg::pushKey(frame, now, bg::Key::MouseLeft, false);
            holding_ = false;
            return;
        }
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
        releaseKey_ = bg::Key::MouseLeft;
        releasePending_ = true;
    }

private:
    const SnapshotEnemy* nearestEnemy(const HeroMotion<S>& hero, int within) const {
        const Snapshot* s = game_.latest();
        if (s == nullptr || game_.world()->region(hero.region).isSafeZone()) return nullptr;
        const Point at = Motion<S>::toPoint(hero.position);
        const SnapshotEnemy* best = nullptr;
        int64_t bestD = int64_t{within} * within;
        for (const SnapshotEnemy& e : s->enemies) {
            if (e.dead) continue;
            const int64_t dx = e.x / 16 - at.x, dy = e.y / 16 - at.y;
            if (dx * dx + dy * dy < bestD) {
                bestD = dx * dx + dy * dy;
                best = &e;
            }
        }
        return best;
    }

    const ClientGame<S>& game_;
    Random rng_;
    uint32_t nextActionAt_ = 0;
    bool releasePending_ = false;
    bool holding_ = false;
    bg::Key releaseKey_ = bg::Key::MouseLeft;
};

} // namespace andesite
