#pragma once
// Client side of the shooter: keeps the last two snapshots, predicts the local player with the
// same stepPlayer code the server runs, and draws everything in 3D from an isometric camera.
// Prediction stays in S; floating point appears only on the way to the renderer.
#include <algorithm>
#include <array>
#include <cmath>
#include <span>

#include "bg/client.hpp"
#include "bg/render.hpp"
#include "shooter/iso_view.hpp"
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
        using bg::gfx::Mat4;
        ensureMeshes(r);
        const bg::gfx::Camera camera = arenaCamera(r.width(), r.height());
        r.beginFrame({14, 16, 24}, camera);
        drawArena(r);

        if (!hasLatest_) {
            const float pulse = 10.0f + 6.0f * std::abs(std::sin(static_cast<float>(nowMs) / 300.0f));
            r.drawMesh(sphere_, place(groundPoint(Config::WorldWidth / 2.0f, Config::WorldHeight / 2.0f, 30), {pulse, pulse, pulse}),
                       {120, 120, 150}, 0.3f);
            r.endFrame();
            return;
        }

        // Remote players are drawn between the last two snapshots: one tick in the past, but smooth.
        const float tickMs = 1000.0f / static_cast<float>(Config::TicksPerSecond);
        const float alpha = std::clamp(static_cast<float>(nowMs - latestReceivedAt_) / tickMs, 0.0f, 1.0f);
        const auto& latest = snapshots_[latest_];

        for (const auto& b : latest.bullets()) {
            const P2 at = toP2(b.position);
            const auto radius = static_cast<float>(Config::BulletRadius) + 0.5f;
            drawShadow(r, at, radius);
            r.drawMesh(sphere_, place(groundPoint(at.x, at.y, Config::ShotHeight), {radius, radius, radius}),
                       colorOf(b.owner).scale(1.25f), 0.7f);
        }

        for (const auto& p : latest.players()) {
            if (!p.alive) continue;
            const bool local = p.id == localPlayerId_;
            const P2 position = local && hasPrediction_ ? toP2(predicted_) : interpolate(p, alpha);
            const P2 aim = local ? P2{static_cast<float>(localAimX_), static_cast<float>(localAimY_)}
                                 : P2{static_cast<float>(p.aimX), static_cast<float>(p.aimY)};
            drawPlayer(r, position, aim, colorOf(p.id), local);
            if (local) drawReticle(r, aim);
        }

        // Players hidden behind walls show through as silhouettes (everything is drawn by now).
        for (const auto& p : latest.players()) {
            if (!p.alive) continue;
            const bool local = p.id == localPlayerId_;
            const P2 position = local && hasPrediction_ ? toP2(predicted_) : interpolate(p, alpha);
            const auto radius = static_cast<float>(Config::PlayerRadius);
            const bg::Color tint = local ? bg::Color{245, 245, 250, 150} : colorOf(p.id).scale(0.8f);
            r.drawSilhouette(cylinder_, place(groundPoint(position.x, position.y), {radius, Config::PlayerHeight, radius}),
                             {tint.r, tint.g, tint.b, 120});
        }

        // 2D overlay, positioned from the 3D scene.
        for (const auto& p : latest.players()) {
            if (!p.alive) continue;
            const bool local = p.id == localPlayerId_;
            const P2 position = local && hasPrediction_ ? toP2(predicted_) : interpolate(p, alpha);
            const auto head = camera.worldToScreen(groundPoint(position.x, position.y, Config::PlayerHeight + 12), r.width(), r.height());
            if (head) drawHealthBar(r, head->x, head->y, p.health);
        }
        drawScores(r, latest);
        r.endFrame();
    }

private:
    struct P2 {
        float x = 0;
        float y = 0;
    };

    static P2 toP2(Vec2<S> v) { return {O::toFloat(v.x), O::toFloat(v.y)}; }

    static bg::gfx::Mat4 place(bg::gfx::Vec3f at, bg::gfx::Vec3f size) {
        return bg::gfx::Mat4::translation(at) * bg::gfx::Mat4::scaling(size);
    }

    P2 interpolate(const SnapshotPlayer<S>& current, float alpha) const {
        const P2 now = toP2(current.position);
        if (!hasPrevious_) return now;
        const auto* before = snapshots_[1 - latest_].find(current.id);
        if (before == nullptr || !before->alive) return now;
        const P2 then = toP2(before->position);
        return {then.x + (now.x - then.x) * alpha, then.y + (now.y - then.y) * alpha};
    }

    void ensureMeshes(bg::IRenderer& r) {
        if (meshesOwner_ == &r) return;
        box_ = r.uploadMesh(bg::gfx::meshes::box());
        cylinder_ = r.uploadMesh(bg::gfx::meshes::cylinder(40));
        sphere_ = r.uploadMesh(bg::gfx::meshes::sphere());
        meshesOwner_ = &r;
    }

    void drawArena(bg::IRenderer& r) const {
        constexpr int Tile = 64;
        const auto w = static_cast<float>(Config::WorldWidth), h = static_cast<float>(Config::WorldHeight);

        // Checkerboard floor, top face at height 0.
        for (int ty = 0; ty * Tile < Config::WorldHeight; ty++)
            for (int tx = 0; tx * Tile < Config::WorldWidth; tx++) {
                const bg::Color shade = (tx + ty) % 2 == 0 ? bg::Color{40, 44, 60} : bg::Color{34, 38, 52};
                const auto cx = static_cast<float>(tx * Tile + Tile / 2), cy = static_cast<float>(ty * Tile + Tile / 2);
                r.drawMesh(box_, place(groundPoint(cx, cy, -4), {Tile, 8, Tile}), shade, 0);
            }

        // A low rim just outside the world bounds.
        const bg::Color rim{70, 76, 100};
        constexpr float Rim = 10, Thick = 10;
        r.drawMesh(box_, place(groundPoint(w / 2, -Thick / 2, Rim / 2), {w + 2 * Thick, Rim, Thick}), rim, 0);
        r.drawMesh(box_, place(groundPoint(w / 2, h + Thick / 2, Rim / 2), {w + 2 * Thick, Rim, Thick}), rim, 0);
        r.drawMesh(box_, place(groundPoint(-Thick / 2, h / 2, Rim / 2), {Thick, Rim, h}), rim, 0);
        r.drawMesh(box_, place(groundPoint(w + Thick / 2, h / 2, Rim / 2), {Thick, Rim, h}), rim, 0);

        // The walls the simulation collides with, drawn from the very same level data.
        const auto wallHeight = static_cast<float>(Config::WallHeight);
        for (const Wall& wall : Walls) {
            const auto x0 = static_cast<float>(wall.minX), y0 = static_cast<float>(wall.minY);
            const auto x1 = static_cast<float>(wall.maxX), y1 = static_cast<float>(wall.maxY);
            r.drawMesh(box_, place(groundPoint((x0 + x1) / 2, (y0 + y1) / 2, wallHeight / 2), {x1 - x0, wallHeight, y1 - y0}),
                       {104, 112, 142}, 0);
        }
    }

    void drawShadow(bg::IRenderer& r, P2 at, float radius) const {
        r.drawMesh(cylinder_, place(groundPoint(at.x, at.y, 0.05f), {radius * 1.1f, 0.6f, radius * 1.1f}), {0, 0, 0, 90}, 1);
    }

    void drawPlayer(bg::IRenderer& r, P2 pos, P2 aim, bg::Color color, bool local) const {
        using bg::gfx::Mat4;
        const auto radius = static_cast<float>(Config::PlayerRadius);
        const auto height = static_cast<float>(Config::PlayerHeight);

        drawShadow(r, pos, radius);
        if (local) r.drawMesh(cylinder_, place(groundPoint(pos.x, pos.y, 0.1f), {radius + 5, 1.2f, radius + 5}), {245, 245, 250}, 0.9f);

        r.drawMesh(cylinder_, place(groundPoint(pos.x, pos.y), {radius, height, radius}), color, 0.05f);
        r.drawMesh(cylinder_, place(groundPoint(pos.x, pos.y, height), {radius * 0.7f, 2, radius * 0.7f}), color.scale(1.2f), 0.15f);

        // The gun points where the player aims.
        float dx = aim.x - pos.x, dy = aim.y - pos.y;
        const float length = std::sqrt(dx * dx + dy * dy);
        if (length > 1.0f) {
            dx /= length;
            dy /= length;
        } else {
            dx = 1;
            dy = 0;
        }
        const float yaw = std::atan2(-dy, dx); // rotationY maps +X to (cos, 0, -sin)
        const Mat4 gun = Mat4::translation(groundPoint(pos.x, pos.y, static_cast<float>(Config::ShotHeight))) * Mat4::rotationY(yaw) *
                         Mat4::translation({radius + 3, 0, 0}) * Mat4::scaling({14, 7, 7});
        r.drawMesh(box_, gun, color.scale(0.5f), 0);
    }

    void drawReticle(bg::IRenderer& r, P2 aim) const {
        r.drawMesh(cylinder_, place(groundPoint(aim.x, aim.y, 0.1f), {7, 0.8f, 7}), {250, 250, 250, 110}, 1);
    }

    static void drawHealthBar(bg::IRenderer& r, float x, float y, int health) {
        constexpr float Width = 34;
        const float fraction = std::clamp(static_cast<float>(health) / static_cast<float>(Config::MaxHealth), 0.0f, 1.0f);
        r.fillRect(x - Width / 2 - 1, y - 1, Width + 2, 6, {10, 10, 14, 200});
        r.fillRect(x - Width / 2, y, Width, 4, {90, 24, 24});
        r.fillRect(x - Width / 2, y, Width * fraction, 4, {110, 220, 110});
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
    const bg::IRenderer* meshesOwner_ = nullptr;
    bg::MeshId box_ = 0;
    bg::MeshId cylinder_ = 0;
    bg::MeshId sphere_ = 0;
};

} // namespace shooter
