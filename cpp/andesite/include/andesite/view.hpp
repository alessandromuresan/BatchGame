#pragma once
// Presentation: draws the local hero's region the way the original's AASRegionActor and
// AASPortal built it (UE basic shapes: cubes, cylinders, spheres, planes), the heroes, and a
// destination marker, from the original's camera (boom 1600 uu, pitch -55, yaw 45, 45 degree
// horizontal FOV). Floating point is fine here: nothing drawn feeds back into the simulation.
// It also implements IGroundPicker, so a pointer pixel becomes the ground point under it.
//
// Space: the simulation's region-local (x, y) is the 3D (x, z), +Y up, 1 unit = 1 uu.
// UE is left-handed (X forward, Y right, Z up); swapping Y and Z makes it right-handed with
// the same layout, so UE yaw a is rotationY(-a) here and UE pitch is rotationZ.
#include <algorithm>
#include <cmath>
#include <optional>
#include <vector>

#include "andesite/client_game.hpp"
#include "andesite/controller.hpp"
#include "andesite/random.hpp"
#include "bg/gfx.hpp"
#include "bg/render.hpp"

namespace andesite {

namespace view {

using bg::gfx::Mat4;
using bg::gfx::Vec3f;

constexpr float Pi = 3.14159265f;
inline float radians(float degrees) { return degrees * Pi / 180.0f; }
inline float toFloat(Num n) { return static_cast<float>(n.num) / static_cast<float>(n.den); }

/// A linear tuning colour to an 8-bit display colour (sRGB), with an exposure factor.
inline bg::Color toDisplay(const Color& c, float exposure = 1.0f) {
    auto channel = [exposure](Num v) {
        const float linear = std::clamp(toFloat(v) * exposure, 0.0f, 1.0f);
        return static_cast<uint8_t>(std::lround(std::pow(linear, 1.0f / 2.2f) * 255.0f));
    };
    return {channel(c.r), channel(c.g), channel(c.b), 255};
}

inline Color scaled(const Color& c, int percent) {
    return {{c.r.num * percent, c.r.den * 100}, {c.g.num * percent, c.g.den * 100}, {c.b.num * percent, c.b.den * 100}, c.a};
}

/// A UE transform (rotator in degrees, location and scale in UE axes).
struct UeTransform {
    float pitch = 0, yaw = 0, roll = 0;
    float x = 0, y = 0, z = 0;
    float sx = 1, sy = 1, sz = 1;

    Mat4 rotation() const { return Mat4::rotationY(-radians(yaw)) * Mat4::rotationZ(radians(pitch)) * Mat4::rotationX(radians(roll)); }
    Mat4 at() const { return Mat4::translation({x, z, y}); }
};

enum class Shape : uint8_t { Cube, Cylinder, Sphere, Plane };

/// Model matrices for UE basic shapes (100 uu, centred; the plane is 100 x 100 at z = 0) in
/// terms of the engine's unit meshes (box -0.5..0.5, cylinder r=1 y=0..1, sphere r=1).
inline Mat4 model(Shape shape, const UeTransform& t) {
    switch (shape) {
    case Shape::Cube: return t.at() * t.rotation() * Mat4::scaling({100 * t.sx, 100 * t.sz, 100 * t.sy});
    case Shape::Cylinder:
        return t.at() * t.rotation() * Mat4::translation({0, -50 * t.sz, 0}) * Mat4::scaling({50 * t.sx, 100 * t.sz, 50 * t.sy});
    case Shape::Sphere: return t.at() * t.rotation() * Mat4::scaling({50 * t.sx, 50 * t.sz, 50 * t.sy});
    case Shape::Plane: return t.at() * t.rotation() * Mat4::translation({0, -1, 0}) * Mat4::scaling({100 * t.sx, 2, 100 * t.sy});
    }
    return Mat4::identity();
}

struct DrawItem {
    Shape shape;
    Mat4 matrix;
    bg::Color color;
    float emissive = 0;
};

/// A float stream for set-dressing jitter (presentation only), seeded like the original.
class VisualRandom {
public:
    explicit VisualRandom(uint32_t seed) : rng_(seed) {}
    float range(float lo, float hi) { return lo + (hi - lo) * static_cast<float>(rng_.frac24()) / 16777216.0f; }

private:
    Random rng_;
};

/// Everything static in one region, built once when the hero arrives.
inline std::vector<DrawItem> buildRegionScene(const World& world, const Region& region) {
    std::vector<DrawItem> items;
    const BiomeTheme& theme = region.theme;
    const bool dungeon = region.kind == RegionKind::Dungeon;
    const float exposure = dungeon ? 1.3f : 1.0f;
    auto add = [&](Shape s, const UeTransform& t, const Color& c, float emissive = 0) { items.push_back({s, model(s, t), toDisplay(c, exposure), emissive}); };

    if (region.kind == RegionKind::Hub) {
        const float cx = static_cast<float>(region.width) * 0.5f, cy = static_cast<float>(region.height) * 0.5f;
        // Floor tiles.
        for (int x = 0; x * 1000 < region.width; x++)
            for (int y = 0; y * 1000 < region.height; y++)
                add(Shape::Plane, {0, 0, 0, (static_cast<float>(x) + 0.5f) * 1000, (static_cast<float>(y) + 0.5f) * 1000, 0, 10, 10, 1},
                    (x + y) % 2 == 0 ? theme.floorColor : scaled(theme.floorColor, 115));
        // Outer ring wall.
        const int segments = 48;
        const float wallRadius = 3200, segmentLength = 2 * Pi * wallRadius / segments + 40;
        for (int i = 0; i < segments; i++) {
            const float a = 360.0f * static_cast<float>(i) / segments;
            add(Shape::Cube, {0, a, 0, cx + wallRadius * std::cos(radians(a)), cy + wallRadius * std::sin(radians(a)), 250, 1.2f, segmentLength / 100, 5},
                theme.wallColor);
        }
        // Round sanctuary posts (the collision blockers).
        for (const Circle& b : region.blockers)
            add(Shape::Cylinder, {0, 0, 0, static_cast<float>(b.center.x), static_cast<float>(b.center.y), 60, 0.6f, 0.6f, 1.2f}, theme.obstacleColor);
        // The Andesite Sun: a stone disc with radiating ridges.
        add(Shape::Cylinder, {0, 0, 0, cx, cy, 8, 7, 7, 0.16f}, theme.obstacleColor);
        for (int i = 0; i < 10; i++) {
            const float a = 36.0f * static_cast<float>(i);
            add(Shape::Cube, {0, a, 0, cx + 520 * std::cos(radians(a)), cy + 520 * std::sin(radians(a)), 8, 3, 0.5f, 0.16f}, theme.wallColor);
        }
        return items;
    }

    // Grid areas: floors and a wall segment on every edge facing a solid cell.
    const AreaLayout& l = region.layout;
    const float cell = static_cast<float>(l.cellSize);
    const bool outdoor = region.kind == RegionKind::Outdoor;
    VisualRandom rng(region.seed + 7);
    constexpr float WallThickness = 100;
    static constexpr Cell dirs[4] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    for (int y = 0; y < l.grid.height; y++) {
        for (int x = 0; x < l.grid.width; x++) {
            if (!l.grid.isOpen(x, y)) continue;
            const float cxf = (static_cast<float>(x) + 0.5f) * cell, cyf = (static_cast<float>(y) + 0.5f) * cell;
            add(Shape::Plane, {0, 0, 0, cxf, cyf, 0, cell / 100, cell / 100, 1}, (x + y) % 2 == 0 ? theme.floorColor : scaled(theme.floorColor, 112));
            for (const Cell d : dirs) {
                if (l.grid.isOpen(x + d.x, y + d.y)) continue;
                const float height = outdoor ? rng.range(350, 650) : 400;
                const float ex = cxf + static_cast<float>(d.x) * (cell * 0.5f + WallThickness * 0.5f);
                const float ey = cyf + static_cast<float>(d.y) * (cell * 0.5f + WallThickness * 0.5f);
                const bool alongY = d.x != 0;
                const float sx = alongY ? WallThickness / 100 : (cell + WallThickness * 2) / 100;
                const float sy = alongY ? (cell + WallThickness * 2) / 100 : WallThickness / 100;
                // Brighter than the tuning colour until the hero's point light exists (step 4).
                add(Shape::Cube, {0, 0, 0, ex, ey, height * 0.5f, sx, sy, height / 100}, scaled(theme.wallColor, 220));
            }
        }
    }

    // Set dressing.
    const Color stone = scaled(theme.obstacleColor, 120), stoneSphere = theme.obstacleColor, stoneBlock = scaled(theme.obstacleColor, 110);
    const Color clay = rgb(32, 17, 9), wood = rgb(22, 14, 8), bark = rgb(13, 10, 8), bone = rgb(55, 51, 42);
    for (const Prop& p : l.props) {
        const float s = static_cast<float>(p.scalePercent) / 100.0f;
        const float yaw = static_cast<float>(p.yawDegrees);
        const float px = static_cast<float>(p.position.x), py = static_cast<float>(p.position.y);
        // A point offset in the prop's own (yawed, scaled) frame.
        auto local = [&](float ox, float oy, float oz) {
            const float c = std::cos(radians(yaw)), sn = std::sin(radians(yaw));
            return std::array<float, 3>{px + (ox * c - oy * sn) * s, py + (ox * sn + oy * c) * s, oz * s};
        };
        switch (p.kind) {
        case PropKind::Pillar:
            add(Shape::Cylinder, {0, yaw, 0, px, py, 200, 0.9f * s, 0.9f * s, 4}, stone);
            add(Shape::Cube, {0, yaw, 0, px, py, 15, 1.3f * s, 1.3f * s, 0.3f}, stoneBlock);
            add(Shape::Cube, {0, yaw, 0, px, py, 395, 1.25f * s, 1.25f * s, 0.25f}, stoneBlock);
            break;
        case PropKind::Urn: {
            const auto a = local(0, 0, 32), b = local(0, 0, 66);
            add(Shape::Sphere, {0, yaw, 0, a[0], a[1], a[2], 0.55f * s, 0.55f * s, 0.65f * s}, clay);
            add(Shape::Sphere, {0, yaw, 0, b[0], b[1], b[2], 0.28f * s, 0.28f * s, 0.22f * s}, clay);
            break;
        }
        case PropKind::Crate: {
            const auto a = local(0, 0, 30);
            add(Shape::Cube, {0, yaw, 0, a[0], a[1], a[2], 0.6f * s, 0.6f * s, 0.6f * s}, wood);
            if (s > 1.05f) {
                const auto b = local(0, 0, 82);
                add(Shape::Cube, {0, yaw + 25, 0, b[0], b[1], b[2], 0.45f * s, 0.45f * s, 0.45f * s}, wood);
            }
            break;
        }
        case PropKind::Rubble:
            for (int i = 0; i < 4; i++) {
                const float ox = rng.range(-45, 45), oy = rng.range(-45, 45);
                const auto a = local(ox, oy, 6);
                const float pitch = rng.range(-20, 20), ryaw = rng.range(0, 360), roll = rng.range(-20, 20);
                const float sx = rng.range(0.2f, 0.45f), sy = rng.range(0.15f, 0.35f), sz = rng.range(0.1f, 0.25f);
                add(Shape::Cube, {pitch, ryaw, roll, a[0], a[1], a[2], sx * s, sy * s, sz * s}, theme.wallColor);
            }
            break;
        case PropKind::Bones:
            for (int i = 0; i < 3; i++) {
                const float boneYaw = yaw + rng.range(-70, 70);
                const float ox = rng.range(-25, 25), oy = rng.range(-25, 25);
                const auto a = local(ox, oy, 4);
                const float length = rng.range(0.35f, 0.55f);
                add(Shape::Cylinder, {90, boneYaw, 0, a[0], a[1], a[2], 0.06f * s, 0.06f * s, length * s}, bone);
            }
            {
                const auto skull = local(30, 10, 9);
                add(Shape::Sphere, {0, yaw, 0, skull[0], skull[1], skull[2], 0.2f * s, 0.17f * s, 0.17f * s}, bone);
            }
            break;
        case PropKind::Boulder: {
            const float pitch = rng.range(-15, 15);
            add(Shape::Sphere, {pitch, yaw, 0, px, py, 25 * s, 1.5f * s, 1.2f * s, 0.9f * s}, stoneSphere);
            if (s > 1.1f) {
                const auto a = local(80, 40, 15);
                add(Shape::Sphere, {0, yaw, 0, a[0], a[1], a[2], 0.6f * s, 0.5f * s, 0.45f * s}, stoneSphere);
            }
            break;
        }
        case PropKind::DeadTree:
            add(Shape::Cylinder, {0, yaw, 0, px, py, 170 * s, 0.3f * s, 0.3f * s, 3.4f * s}, bark);
            for (int i = 0; i < 3; i++) {
                const float branchYaw = yaw + static_cast<float>(i) * 120 + rng.range(-30, 30);
                const float height = (180 + static_cast<float>(i) * 45) * s;
                const float tilt = rng.range(35, 60);
                const float length = rng.range(0.8f, 1.3f) * s;
                // Tilted about the branch's pitch axis: its centre sits half a length out along the axis.
                const UeTransform t{tilt, branchYaw, 0, px, py, height, 0.1f * s, 0.1f * s, length};
                const Mat4 rot = t.rotation();
                const auto axis = rot.transform({0, 1, 0, 0}); // UE +Z (our +Y) after the rotation
                UeTransform placed = t;
                placed.x += axis.x * length * 50;
                placed.y += axis.z * length * 50;
                placed.z += axis.y * length * 50;
                add(Shape::Cylinder, placed, bark);
            }
            break;
        case PropKind::Column: {
            const float height = rng.range(0.8f, 2.4f) * s;
            add(Shape::Cylinder, {0, yaw, 0, px, py, height * 50, 1.0f * s, 1.0f * s, height}, stone);
            const auto a = local(120, 0, 40);
            add(Shape::Cylinder, {90, yaw + 60, 0, a[0], a[1], a[2], 0.8f * s, 0.8f * s, 0.6f * s}, theme.wallColor);
            break;
        }
        }
    }

    // Dungeon torches: a short post and a flame (the light itself comes with point lights).
    for (const Point t : l.torches) {
        add(Shape::Cylinder, {0, 0, 0, static_cast<float>(t.x), static_cast<float>(t.y), 75, 0.2f, 0.2f, 1.5f}, theme.obstacleColor);
        items.push_back({Shape::Sphere, model(Shape::Sphere, {0, 0, 0, static_cast<float>(t.x), static_cast<float>(t.y), 160, 0.22f, 0.22f, 0.3f}),
                         toDisplay(theme.accentColor, 1.0f), 1.0f});
    }
    (void)world;
    return items;
}

/// A portal gate facing the camera (yaw 45), as AASPortal.
inline void addPortal(std::vector<DrawItem>& items, const Portal& p) {
    const float x = static_cast<float>(p.position.x), y = static_cast<float>(p.position.y);
    const float facing = 45;
    const float rx = -std::sin(radians(facing)), ry = std::cos(radians(facing)); // the gate's right (UE +Y rotated)
    const Color frame = rgb(12, 12, 13);
    const Color veil = p.sealed ? rgb(8, 8, 9) : p.color;
    items.push_back({Shape::Cylinder, model(Shape::Cylinder, {0, 0, 0, x - rx * 110, y - ry * 110, 60, 0.3f, 0.3f, 2.6f}), toDisplay(frame, 3), 0});
    items.push_back({Shape::Cylinder, model(Shape::Cylinder, {0, 0, 0, x + rx * 110, y + ry * 110, 60, 0.3f, 0.3f, 2.6f}), toDisplay(frame, 3), 0});
    items.push_back({Shape::Cube, model(Shape::Cube, {0, facing, 0, x, y, 200, 0.35f, 2.6f, 0.3f}), toDisplay(frame, 3), 0});
    items.push_back({Shape::Sphere, model(Shape::Sphere, {0, facing, 0, x, y, 70, 0.1f, 1.8f, 2.4f}), toDisplay(veil, 1), p.sealed ? 0.2f : 0.85f});
}

inline bg::Color heroColor(int look) {
    static const bg::Color colors[4] = {{200, 170, 120, 255}, {110, 190, 110, 255}, {110, 150, 220, 255}, {220, 210, 190, 255}};
    return colors[look & 3];
}

} // namespace view

template <bg::SimScalar S>
class GameView final : public bg::IGameView, public IGroundPicker {
public:
    using O = bg::ScalarOps<S>;

    GameView(const ClientGame<S>& game, int width, int height) : game_(game), width_(width), height_(height) {}

    /// The controller's walking destination, for the marker (optional).
    void setController(const HeroController<S>* controller) { controller_ = controller; }

    std::optional<Point> groundAt(int px, int py) const override {
        if (!hasCamera_) return std::nullopt;
        const auto ray = camera_.screenRay(static_cast<float>(px) + 0.5f, static_cast<float>(py) + 0.5f, width_, height_);
        const auto hit = ray.intersectPlaneY(0);
        if (!hit) return std::nullopt;
        return Point{static_cast<int>(std::lround(hit->x)), static_cast<int>(std::lround(hit->z))};
    }

    void render(bg::IRenderer& r, uint32_t nowMs) override {
        using namespace view;
        ensureMeshes(r);
        width_ = r.width();
        height_ = r.height();
        const World* world = game_.world();
        const Snapshot* latest = game_.latest();
        if (world == nullptr || latest == nullptr || !game_.hasPrediction()) {
            bg::gfx::Camera idle;
            idle.orthographic = true;
            idle.eye = {0, 100, 100};
            idle.target = {0, 0, 0};
            r.beginFrame({4, 4, 6, 255}, idle);
            const float pulse = 0.5f + 0.5f * std::sin(static_cast<float>(nowMs) / 300.0f);
            r.fillCircle(static_cast<float>(r.width()) / 2, static_cast<float>(r.height()) / 2, 6 + 6 * pulse, {200, 160, 110, 255});
            r.endFrame();
            return;
        }

        const HeroMotion<S>& me = game_.localHero();
        const int regionIndex = me.region;
        if (regionIndex != sceneRegion_) {
            scene_ = buildRegionScene(*world, world->region(regionIndex));
            for (const Portal& p : world->portals())
                if (p.region == regionIndex) addPortal(scene_, p);
            sceneRegion_ = regionIndex;
        }

        // Camera: the original's spring arm, following the hero.
        const float hx = O::toFloat(me.position.x), hy = O::toFloat(me.position.y);
        const Vec3f target{hx, 0, hy};
        const float pitch = radians(55), yaw = radians(45), arm = 1600;
        const Vec3f back{-std::cos(pitch) * std::cos(yaw), std::sin(pitch), -std::cos(pitch) * std::sin(yaw)};
        camera_.orthographic = false;
        camera_.target = target;
        camera_.eye = target + back * arm;
        camera_.up = {0, 1, 0};
        const float aspect = static_cast<float>(r.width()) / static_cast<float>(r.height());
        camera_.fovY = 2 * std::atan(std::tan(radians(45) / 2) / aspect);
        camera_.nearZ = 20;
        camera_.farZ = 12000;
        hasCamera_ = true;

        const Region& region = world->region(regionIndex);
        r.beginFrame(view::toDisplay(region.theme.fogColor, 3), camera_);
        for (const DrawItem& item : scene_) {
            // Cull what is far off screen (the camera sees ~2500 uu around the hero).
            const float dx = item.matrix.m[12] - hx, dz = item.matrix.m[14] - hy;
            if (dx * dx + dz * dz > 4200.0f * 4200.0f) continue;
            r.drawMesh(mesh(item.shape), item.matrix, item.color, item.emissive);
        }

        // Destination marker.
        if (controller_ != nullptr) {
            if (const auto dest = controller_->destination()) {
                const float pulse = 0.8f + 0.2f * std::sin(static_cast<float>(nowMs) / 120.0f);
                r.drawMesh(cylinder_, Mat4::translation({static_cast<float>(dest->x), 1, static_cast<float>(dest->y)}) * Mat4::scaling({22 * pulse, 2, 22 * pulse}),
                           {220, 200, 150, 255}, 0.8f);
            }
        }

        // Heroes in this region: the local one predicted, the others between the last two snapshots.
        const Snapshot* previous = game_.previous();
        const float intervalMs = 1000.0f * Config::SnapshotIntervalTicks / Config::TicksPerSecond;
        const float alpha = std::clamp(static_cast<float>(nowMs - game_.latestReceivedAt()) / intervalMs, 0.0f, 1.0f);
        for (int id = 0; id < Config::MaxPlayers; id++) {
            const SnapshotHero& h = latest->heroes[static_cast<size_t>(id)];
            if (!h.connected) continue;
            float x = 0, y = 0, facing = 0;
            if (id == game_.localPlayerId()) {
                x = hx;
                y = hy;
                facing = static_cast<float>(me.facing) * 2 * Pi / 65536.0f;
            } else {
                if (h.region != regionIndex) continue;
                x = static_cast<float>(h.x) / 16, y = static_cast<float>(h.y) / 16;
                facing = static_cast<float>(h.facing) * 2 * Pi / 65536.0f;
                if (previous != nullptr) {
                    const SnapshotHero& p = previous->heroes[static_cast<size_t>(id)];
                    if (p.connected && p.region == h.region && p.travelSeq == h.travelSeq) {
                        x = static_cast<float>(p.x) / 16 + (x - static_cast<float>(p.x) / 16) * alpha;
                        y = static_cast<float>(p.y) / 16 + (y - static_cast<float>(p.y) / 16) * alpha;
                    }
                }
            }
            drawHero(r, x, y, facing, heroColor(h.look));
        }

        // Fade in after travelling.
        const uint32_t sinceTravel = nowMs - game_.lastTravelAt();
        if (game_.lastTravelAt() != 0 && sinceTravel < 400) {
            const auto a = static_cast<uint8_t>(255 - sinceTravel * 255 / 400);
            r.fillRect(0, 0, static_cast<float>(r.width()), static_cast<float>(r.height()), {0, 0, 0, a});
        }
        r.endFrame();
    }

private:
    void ensureMeshes(bg::IRenderer& r) {
        if (meshesReady_) return;
        cube_ = r.uploadMesh(bg::gfx::meshes::box());
        cylinder_ = r.uploadMesh(bg::gfx::meshes::cylinder(16));
        sphere_ = r.uploadMesh(bg::gfx::meshes::sphere(10, 14));
        meshesReady_ = true;
    }

    bg::MeshId mesh(view::Shape s) const {
        switch (s) {
        case view::Shape::Cylinder: return cylinder_;
        case view::Shape::Sphere: return sphere_;
        default: return cube_;
        }
    }

    /// Placeholder capsule (the original's fallback when no skeletal mesh): body, head, facing nub.
    void drawHero(bg::IRenderer& r, float x, float y, float facing, bg::Color color) {
        using view::Mat4;
        r.drawMesh(sphere_, Mat4::translation({x, 1, y}) * Mat4::scaling({42, 2, 42}), {0, 0, 0, 255}, 1.0f); // shadow
        r.drawMesh(cylinder_, Mat4::translation({x, 0, y}) * Mat4::scaling({40, 150, 40}), color, 0.15f);
        r.drawMesh(sphere_, Mat4::translation({x, 170, y}) * Mat4::scaling({26, 26, 26}), color.scale(1.1f), 0.15f);
        const float fx = std::cos(facing), fy = std::sin(facing);
        r.drawMesh(cube_, Mat4::translation({x + fx * 42, 120, y + fy * 42}) * Mat4::rotationY(-facing) * Mat4::scaling({24, 14, 14}), color.scale(1.4f), 0.4f);
        r.drawSilhouette(cylinder_, Mat4::translation({x, 0, y}) * Mat4::scaling({40, 150, 40}), {color.r, color.g, color.b, 110});
    }

    const ClientGame<S>& game_;
    const HeroController<S>* controller_ = nullptr;
    int width_;
    int height_;
    bg::gfx::Camera camera_{};
    bool hasCamera_ = false;
    bool meshesReady_ = false;
    bg::MeshId cube_ = 0, cylinder_ = 0, sphere_ = 0;
    int sceneRegion_ = -1;
    std::vector<view::DrawItem> scene_;
};

} // namespace andesite
