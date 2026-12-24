#pragma once
// Client side of the shooter: keeps the last two snapshots, predicts the local player with the
// same stepPlayer code the server runs, and draws everything. Prediction stays in S;
// floating point appears only when converting to screen coordinates.
#include <array>
#include <cmath>
#include <span>

#include "bg/client.hpp"
#include "bg/render.hpp"
#include "shooter/rules.hpp"
#include "shooter/snapshot.hpp"

namespace shooter {

template <SimScalar S>
class ShooterClientGame final : public bg::IClientGame<ShooterCommand>, public bg::IGameView {
public:
    using O = ScalarOps<S>;

    int localPlayerId() const { return localPlayerId_; }
    bool hasPrediction() const { return hasPrediction_; }
    Vec2<S> predictedPosition() const { return predicted_; }
    const ShooterSnapshot<S>* latest() const { return hasLatest_ ? &snapshots_[latest_] : nullptr; }

    void onConnected(int playerId) override { localPlayerId_ = playerId; }

    void onSnapshot(int serverTick, std::span<const uint8_t> payload,
                    std::span<const bg::TickCommand<ShooterCommand>> unacked, uint32_t nowMs) override {
        const size_t spare = 1 - latest_;
        if (!snapshots_[spare].decode(serverTick, payload)) return; // decode into the spare buffer, then flip
        hasPrevious_ = hasLatest_;
        hasLatest_ = true;
        latest_ = spare;
        latestReceivedAt_ = nowMs;

        // Reconcile: start from the authoritative position, re-apply what the server hasn't seen yet.
        const auto* me = snapshots_[latest_].find(localPlayerId_);
        hasPrediction_ = me != nullptr && me->alive;
        if (!hasPrediction_) return;
        predicted_ = me->position;
        for (const auto& pending : unacked) stepPlayer(predicted_, pending.command);
    }

    void predict(int, const ShooterCommand& command) override {
        localAimX_ = command.aimX;
        localAimY_ = command.aimY;
        if (hasPrediction_) stepPlayer(predicted_, command);
    }

    void render(bg::IRenderer& r, uint32_t nowMs) override {
        r.beginFrame({16, 18, 26});
        drawArena(r);

        if (!hasLatest_) {
            const float pulse = 8.0f + 6.0f * std::abs(std::sin(static_cast<float>(nowMs) / 300.0f));
            r.fillCircle(Config::WorldWidth / 2.0f, Config::WorldHeight / 2.0f, pulse, {120, 120, 150});
            r.endFrame();
            return;
        }

        // Remote players are drawn between the last two snapshots: one tick in the past, but smooth.
        const float tickMs = 1000.0f / static_cast<float>(Config::TicksPerSecond);
        const float alpha = std::clamp(static_cast<float>(nowMs - latestReceivedAt_) / tickMs, 0.0f, 1.0f);
        const auto& latest = snapshots_[latest_];

        for (const auto& b : latest.bullets())
            r.fillCircle(O::toFloat(b.position.x), O::toFloat(b.position.y), static_cast<float>(Config::BulletRadius),
                         colorOf(b.owner).scale(1.25f));

        for (const auto& p : latest.players()) {
            if (!p.alive) continue;
            const bool local = p.id == localPlayerId_;
            const Screen position = local && hasPrediction_ ? toScreen(predicted_) : interpolate(p, alpha);
            const Screen aim = local ? Screen{static_cast<float>(localAimX_), static_cast<float>(localAimY_)}
                                     : Screen{static_cast<float>(p.aimX), static_cast<float>(p.aimY)};
            drawPlayer(r, position, aim, p.health, colorOf(p.id), local);
        }

        drawScores(r, latest);
        r.endFrame();
    }

private:
    struct Screen {
        float x = 0;
        float y = 0;
    };

    static Screen toScreen(Vec2<S> v) { return {O::toFloat(v.x), O::toFloat(v.y)}; }

    Screen interpolate(const SnapshotPlayer<S>& current, float alpha) const {
        const Screen now = toScreen(current.position);
        if (!hasPrevious_) return now;
        const auto* before = snapshots_[1 - latest_].find(current.id);
        if (before == nullptr || !before->alive) return now;
        const Screen then = toScreen(before->position);
        return {then.x + (now.x - then.x) * alpha, then.y + (now.y - then.y) * alpha};
    }

    static void drawArena(bg::IRenderer& r) {
        const bg::Color border{48, 52, 70};
        const auto w = static_cast<float>(Config::WorldWidth);
        const auto h = static_cast<float>(Config::WorldHeight);
        r.fillRect(0, 0, w, 2, border);
        r.fillRect(0, h - 2, w, 2, border);
        r.fillRect(0, 0, 2, h, border);
        r.fillRect(w - 2, 0, 2, h, border);
    }

    static void drawPlayer(bg::IRenderer& r, Screen pos, Screen aim, int health, bg::Color color, bool local) {
        const auto radius = static_cast<float>(Config::PlayerRadius);
        if (local) r.fillCircle(pos.x, pos.y, radius + 3, {250, 250, 250});
        r.fillCircle(pos.x, pos.y, radius, color);

        float dx = aim.x - pos.x, dy = aim.y - pos.y;
        const float length = std::sqrt(dx * dx + dy * dy);
        if (length > 1.0f) {
            dx /= length;
            dy /= length;
        } else {
            dx = 1;
            dy = 0;
        }
        r.fillCircle(pos.x + dx * (radius - 1), pos.y + dy * (radius - 1), 6, color.scale(0.55f));

        const float fraction = std::clamp(static_cast<float>(health) / static_cast<float>(Config::MaxHealth), 0.0f, 1.0f);
        r.fillRect(pos.x - radius, pos.y - radius - 10, radius * 2, 4, {70, 20, 20});
        r.fillRect(pos.x - radius, pos.y - radius - 10, radius * 2 * fraction, 4, {110, 220, 110});
    }

    void drawScores(bg::IRenderer& r, const ShooterSnapshot<S>& latest) const {
        float y = 16;
        for (const auto& p : latest.players()) {
            const bg::Color color = colorOf(p.id);
            r.fillCircle(14, y, 5, p.id == localPlayerId_ ? bg::Color{250, 250, 250} : color);
            for (int s = 0; s < std::min(p.score, 60); s++) r.fillRect(26.0f + static_cast<float>(s) * 7.0f, y - 3, 5, 6, color);
            y += 14;
        }
    }

    static bg::Color colorOf(int playerId) {
        static constexpr std::array<bg::Color, 8> palette{{
            {235, 87, 87}, {86, 156, 245}, {98, 205, 112}, {242, 201, 76},
            {187, 107, 217}, {80, 214, 204}, {247, 141, 62}, {225, 225, 225},
        }};
        return palette[static_cast<size_t>(playerId) % palette.size()];
    }

    std::array<ShooterSnapshot<S>, 2> snapshots_{};
    size_t latest_ = 0;
    bool hasLatest_ = false;
    bool hasPrevious_ = false;
    uint32_t latestReceivedAt_ = 0;
    int localPlayerId_ = -1;
    bool hasPrediction_ = false;
    Vec2<S> predicted_{};
    int localAimX_ = 0;
    int localAimY_ = 0;
};

} // namespace shooter
