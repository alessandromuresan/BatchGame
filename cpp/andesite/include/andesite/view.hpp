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
#include <unordered_map>
#include <vector>

#include "andesite/character_art.hpp"
#include "andesite/surface_art.hpp"
#include "andesite/game_state.hpp"
#include "andesite/controller.hpp"
#include "andesite/random.hpp"
#include "andesite/ui.hpp"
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
    SurfaceTexture texture = SurfaceTexture::None;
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
    // Colours are albedo: the lighting (setLighting) does the rest.
    auto add = [&](Shape s, const UeTransform& t, const Color& c, float emissive = 0) { items.push_back({s, model(s, t), toDisplay(c), emissive}); };
    // Textures as on the PlayStation: paving and bricks, or earth and rock outdoors.
    const bool paved = region.kind != RegionKind::Outdoor;
    const SurfaceTexture floorTexture = paved ? SurfaceTexture::Flagstones : SurfaceTexture::Earth;
    const SurfaceTexture wallTexture = paved ? SurfaceTexture::Bricks : SurfaceTexture::Rock;
    auto addTextured = [&](SurfaceTexture texture, Shape s, const UeTransform& t, const Color& c) {
        add(s, t, c);
        items.back().texture = texture;
    };

    if (region.kind == RegionKind::Hub) {
        const float cx = static_cast<float>(region.width) * 0.5f, cy = static_cast<float>(region.height) * 0.5f;
        // Floor tiles.
        for (int x = 0; x * 1000 < region.width; x++)
            for (int y = 0; y * 1000 < region.height; y++)
                addTextured(floorTexture, Shape::Plane, {0, 0, 0, (static_cast<float>(x) + 0.5f) * 1000, (static_cast<float>(y) + 0.5f) * 1000, 0, 10, 10, 1},
                    (x + y) % 2 == 0 ? theme.floorColor : scaled(theme.floorColor, 115));
        // Outer ring wall.
        const int segments = 48;
        const float wallRadius = 3200, segmentLength = 2 * Pi * wallRadius / segments + 40;
        for (int i = 0; i < segments; i++) {
            const float a = 360.0f * static_cast<float>(i) / segments;
            addTextured(wallTexture, Shape::Cube, {0, a, 0, cx + wallRadius * std::cos(radians(a)), cy + wallRadius * std::sin(radians(a)), 250, 1.2f, segmentLength / 100, 5},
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
            addTextured(floorTexture, Shape::Plane, {0, 0, 0, cxf, cyf, 0, cell / 100, cell / 100, 1}, (x + y) % 2 == 0 ? theme.floorColor : scaled(theme.floorColor, 112));
            for (const Cell d : dirs) {
                if (l.grid.isOpen(x + d.x, y + d.y)) continue;
                const float height = outdoor ? rng.range(350, 650) : 400;
                const float ex = cxf + static_cast<float>(d.x) * (cell * 0.5f + WallThickness * 0.5f);
                const float ey = cyf + static_cast<float>(d.y) * (cell * 0.5f + WallThickness * 0.5f);
                const bool alongY = d.x != 0;
                const float sx = alongY ? WallThickness / 100 : (cell + WallThickness * 2) / 100;
                const float sy = alongY ? (cell + WallThickness * 2) / 100 : WallThickness / 100;
                // Brighter than the tuning colour until the hero's point light exists (step 4).
                addTextured(wallTexture, Shape::Cube, {0, 0, 0, ex, ey, height * 0.5f, sx, sy, height / 100}, theme.wallColor);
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
    items.push_back({Shape::Cylinder, model(Shape::Cylinder, {0, 0, 0, x - rx * 110, y - ry * 110, 60, 0.3f, 0.3f, 2.6f}), toDisplay(frame), 0});
    items.push_back({Shape::Cylinder, model(Shape::Cylinder, {0, 0, 0, x + rx * 110, y + ry * 110, 60, 0.3f, 0.3f, 2.6f}), toDisplay(frame), 0});
    items.push_back({Shape::Cube, model(Shape::Cube, {0, facing, 0, x, y, 200, 0.35f, 2.6f, 0.3f}), toDisplay(frame), 0});
    items.push_back({Shape::Sphere, model(Shape::Sphere, {0, facing, 0, x, y, 70, 0.1f, 1.8f, 2.4f}), toDisplay(veil, 1), p.sealed ? 0.2f : 0.85f});
}

inline bg::Color heroColor(int look) {
    static const bg::Color colors[4] = {{200, 170, 120, 255}, {110, 190, 110, 255}, {110, 150, 220, 255}, {220, 210, 190, 255}};
    return colors[look & 3];
}

inline Vec3f linear(const Color& c) { return {toFloat(c.r), toFloat(c.g), toFloat(c.b)}; }

/// The original's light rig (ASWorldSubsystem, ASRegionActor, the characters and effects):
/// dim blue moonlight outdoors only (dungeons are lit by point lights alone), the biome's height
/// fog, and a fixed exposure.
struct LightTuning {
    static constexpr float Exposure = 1.0f;
    static constexpr float Vignette = 0.6f;
    static constexpr float MoonLux = 0.6f;
    static constexpr float MoonPitch = -50, MoonYaw = 30; // degrees, UE rotator
    static constexpr float HeroCandela = 70, HeroRadius = 1100, HeroHeight = 450; // above the capsule's centre
    static constexpr float TorchCandela = 15, TorchRadius = 900, TorchHeight = 220;
    static constexpr float TownCandela = 60, TownRadius = 2600, TownHeight = 700;
    static constexpr float ProjectileCandela = 30, ProjectileRadius = 450;
    static constexpr float BurstCandela = 60;
    static constexpr float TelegraphCandela = 25;
    // Not in the original's code: its emissive portal veils lit the floor through Lumen.
    static constexpr float PortalCandela = 12, PortalRadius = 700;
    // UE's default bloom (the original's post-process volume leaves it alone).
    static constexpr float Bloom = 0.675f;
    // Every surface: the original's M_PSXBase (rough, low specular).
    static constexpr float Roughness = 0.95f, Specular = 0.2f;
};

/// The original's surface material; `casts` false for what it marks SetCastShadow(false).
inline bg::gfx::Surface surface(bool casts = true) { return {LightTuning::Roughness, LightTuning::Specular, 0, casts}; }

inline bg::gfx::Lighting regionLighting(const Region& region) {
    bg::gfx::Lighting l;
    l.exposure = LightTuning::Exposure;
    l.vignette = LightTuning::Vignette;
    l.bloom = LightTuning::Bloom;
    l.fogColor = linear(region.theme.fogColor);
    l.fogDensity = toFloat(region.theme.fogDensity);
    if (region.kind != RegionKind::Dungeon) {
        const float p = radians(LightTuning::MoonPitch), y = radians(LightTuning::MoonYaw);
        // Toward the light: minus the rotator's forward, UE (x, y, z) -> here (x, z, y).
        l.sunDirection = {-std::cos(p) * std::cos(y), -std::sin(p), -std::cos(p) * std::sin(y)};
        l.sunColor = Vec3f{0.55f, 0.6f, 0.85f} * LightTuning::MoonLux;
    }
    return l;
}

/// Placeholder body colour of an enemy archetype (until the skeletal meshes, step 4): the
/// ranged ones take their projectile colour, the rest a muted tint picked from the id.
inline bg::Color enemyColor(const CharacterStats& c) {
    if (c.behavior == "Boss") return {150, 60, 40, 255};
    if (c.projectileColor.a.num > 0 || c.projectileColor.r.num > 0) {
        const bg::Color p = toDisplay(c.projectileColor, 0.08f);
        return {static_cast<uint8_t>(60 + p.r / 2), static_cast<uint8_t>(60 + p.g / 2), static_cast<uint8_t>(60 + p.b / 2), 255};
    }
    uint32_t h = 2166136261u;
    for (char ch : c.id) h = (h ^ static_cast<uint8_t>(ch)) * 16777619u;
    static const bg::Color palette[] = {{120, 125, 100, 255}, {130, 110, 95, 255}, {95, 110, 120, 255}, {125, 120, 130, 255}, {140, 120, 90, 255}};
    return palette[h % 5];
}

/// The colour a projectile of an ability glows in (the caster's ProjectileColor wins).
inline bg::Color projectileColor(const GameData& data, int ability, int character) {
    const auto& chars = data.characters();
    if (character >= 0 && character < static_cast<int>(chars.size())) {
        const Color& c = chars[static_cast<size_t>(character)].projectileColor;
        if (c.r.num > 0 || c.g.num > 0 || c.b.num > 0) return toDisplay(c, 0.05f);
    }
    const auto& abilities = data.abilities();
    if (ability >= 0 && ability < static_cast<int>(abilities.size())) return toDisplay(abilities[static_cast<size_t>(ability)].projectileColor, 0.05f);
    return {255, 160, 80, 255};
}

} // namespace view

template <bg::SimScalar S>
class GameView final : public bg::IGameView, public IGroundPicker {
public:
    using O = bg::ScalarOps<S>;

    GameView(const GameState<S>& game, int width, int height) : game_(game), width_(width), height_(height) {}

    /// The controller's walking destination, for the marker (optional).
    void setController(const HeroController<S>* controller) { controller_ = controller; }
    /// Skinned characters (optional: without it they are capsules).
    void setArt(CharacterArt* art) { art_ = art; }
    /// Without it floors and walls are plain colours.
    void setSurfaces(SurfaceArt* surfaces) { surfaces_ = surfaces; }
    /// The in-game UI, drawn over the world (optional: without it a plain HUD).
    void setUi(GameUi<S>* ui) { ui_ = ui; }

    /// The town NPC drawn under a pixel.
    std::optional<int> npcAt(int px, int py) const override {
        if (!hasCamera_) return std::nullopt;
        for (const DrawnNpc& n : drawnNpcs_) {
            const auto foot = camera_.worldToScreen({n.x, 0, n.y}, width_, height_);
            const auto head = camera_.worldToScreen({n.x, n.height, n.y}, width_, height_);
            if (!foot || !head) continue;
            const float halfWidth = std::max((foot->y - head->y) * 0.3f, 14.0f);
            const float x = static_cast<float>(px), y = static_cast<float>(py);
            if (x >= foot->x - halfWidth && x <= foot->x + halfWidth && y >= head->y - 6 && y <= foot->y + 6) return n.npc;
        }
        return std::nullopt;
    }

    /// The living enemy drawn under a pixel: its capsule's screen rectangle, nearest first.
    std::optional<uint16_t> enemyAt(int px, int py) const override {
        if (!hasCamera_) return std::nullopt;
        std::optional<uint16_t> best;
        float bestDepth = 0;
        for (const DrawnEnemy& e : drawn_) {
            const auto foot = camera_.worldToScreen({e.x, 0, e.y}, width_, height_);
            const auto head = camera_.worldToScreen({e.x, e.height, e.y}, width_, height_);
            const auto side = camera_.worldToScreen({e.x + e.radius, e.height * 0.5f, e.y - e.radius}, width_, height_);
            const auto mid = camera_.worldToScreen({e.x, e.height * 0.5f, e.y}, width_, height_);
            if (!foot || !head || !side || !mid) continue;
            const float halfWidth = std::max(std::hypot(side->x - mid->x, side->y - mid->y), 12.0f);
            const float x = static_cast<float>(px), y = static_cast<float>(py);
            if (x < mid->x - halfWidth || x > mid->x + halfWidth || y < head->y - 6 || y > foot->y + 6) continue;
            const float depth = foot->y; // lower on screen = nearer the camera
            if (!best || depth > bestDepth) {
                best = e.id;
                bestDepth = depth;
            }
        }
        return best;
    }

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
        if (world == nullptr || latest == nullptr || !game_.hasHero()) {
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
        const float dt = lastFrameMs_ == 0 ? 0.0f : std::min(static_cast<float>(nowMs - lastFrameMs_) / 1000.0f, 0.1f);
        lastFrameMs_ = nowMs;
        lighting_ = regionLighting(region);
        const view::Vec3f sky = lighting_.display(lighting_.fogColor);
        r.beginFrame({static_cast<uint8_t>(sky.x * 255), static_cast<uint8_t>(sky.y * 255), static_cast<uint8_t>(sky.z * 255), 255}, camera_);
        gatherLights(*world, region, *latest, hx, hy, nowMs);
        r.setLighting(lighting_);
        r.setSurface(view::surface());
        for (const DrawItem& item : scene_) {
            // Cull what is far off screen (the camera sees ~2500 uu around the hero).
            const float dx = item.matrix.m[12] - hx, dz = item.matrix.m[14] - hy;
            if (dx * dx + dz * dz > 4200.0f * 4200.0f) continue;
            bg::gfx::Surface surface = view::surface();
            if (surfaces_ != nullptr) surface.texture = surfaces_->texture(r, item.texture);
            r.setSurface(surface);
            // In pieces, so that affine mapping bends textures no more than on the PlayStation.
            r.drawMesh(item.texture != SurfaceTexture::None ? fineCube_ : mesh(item.shape), item.matrix, item.color, item.emissive);
        }
        r.setSurface(view::surface());

        // Heroes in this region: the local one predicted, the others between the last two snapshots.
        const Snapshot* previous = game_.previous();
        const float intervalMs = 1000.0f * Config::SnapshotIntervalTicks / Config::TicksPerSecond;
        const float sinceSnapshot = static_cast<float>(nowMs - game_.latestReceivedAt());
        const float alpha = std::clamp(sinceSnapshot / intervalMs, 0.0f, 1.0f);

        for (const SnapshotPortal& p : latest->townPortals) {
            if (p.region != regionIndex) continue;
            std::vector<DrawItem> gate;
            Portal portal;
            portal.position = {p.x, p.y};
            portal.color = rgb(10, 40, 120);
            addPortal(gate, portal);
            for (const DrawItem& item : gate) r.drawMesh(mesh(item.shape), item.matrix, item.color, item.emissive);
        }
        drawEnemies(r, *latest, previous, alpha, nowMs, dt);
        drawGroundItems(r, *latest, nowMs);
        drawNpcs(r, *world, *latest, dt);
        drawProjectiles(r, *latest, sinceSnapshot);
        drawEffects(r, *latest, sinceSnapshot, nowMs);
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
            const CharacterStats& stats = game_.data().character("Hero");
            const std::string& mesh = stats.meshVariants.empty() ? stats.mesh : stats.meshVariants[h.look % stats.meshVariants.size()];
            if (drawCharacter(r, 1000 + id, stats, mesh, x, y, facing, dt, h.dead, h.action, h.actionSeq, {255, 255, 255, 255}, 0, !h.dead)) continue;
            bg::Color color = heroColor(h.look);
            if (h.dead) color = color.scale(0.35f);
            else if (flash(1000 + id, h.action, h.actionSeq, nowMs, Action::Hit)) color = {255, 120, 110, 255};
            drawHero(r, x, y, facing, color, h.dead);
        }

        if (ui_ != nullptr) {
            ui_->reveal(region, Motion<S>::toPoint(me.position));
            ui_->render(r, *latest, nowMs, itemAnchors_, npcAnchors_);
        } else {
            drawHud(r, *latest, nowMs);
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
        fineCube_ = r.uploadMesh(bg::gfx::meshes::box(2));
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

    struct DrawnNpc {
        int npc;
        float x, y, height;
    };

    /// Items lying on the floor: a small block in the base's colour (gold glints), and its label anchor.
    void drawGroundItems(bg::IRenderer& r, const Snapshot& latest, uint32_t nowMs) {
        using view::Mat4;
        itemAnchors_.clear();
        const ItemsDef& d = game_.data().items();
        r.setSurface(view::surface(false));
        for (const SnapshotGroundItem& g : latest.groundItems) {
            const float x = static_cast<float>(g.x), y = static_cast<float>(g.y);
            // The original's pickup: one flat block (32 x 20 x 8 uu) in the base's or potion's colour, gold for gold.
            bg::Color color{150, 150, 150, 255};
            float emissive = 0.15f;
            if (g.item.kind == ItemKind::Gold) {
                color = {230, 185, 60, 255};
                emissive = 0.35f + 0.15f * std::sin(static_cast<float>(nowMs) / 200.0f + static_cast<float>(g.id));
            } else if (g.item.kind == ItemKind::Potion && g.item.base >= 0) {
                color = view::toDisplay(d.potions[static_cast<size_t>(g.item.base)].color, 0.2f);
                emissive = 0.4f;
            } else if (g.item.base >= 0) {
                color = view::toDisplay(d.bases[static_cast<size_t>(g.item.base)].color, 0.05f);
                if (g.item.rarity == ItemRarity::Unique) emissive = 0.45f;
            }
            const float yaw = static_cast<float>(g.id % 16) * 0.39f;
            r.drawMesh(cube_, Mat4::translation({x, 4, y}) * Mat4::rotationY(yaw) * Mat4::scaling({32, 8, 20}), color, emissive);
            ScreenAnchor a;
            a.id = g.id;
            if (const auto p = camera_.worldToScreen({x, 34, y}, width_, height_)) {
                a.x = p->x;
                a.y = p->y;
                a.onScreen = p->x > -100 && p->y > -40 && p->x < static_cast<float>(width_) + 100 && p->y < static_cast<float>(height_) + 40;
            }
            itemAnchors_.push_back(a);
        }
        r.setSurface(view::surface());
    }

    /// Ciotin and his helper in town (skinned, else capsules), with their name anchors.
    void drawNpcs(bg::IRenderer& r, const World& world, const Snapshot& latest, float dt) {
        drawnNpcs_.clear();
        npcAnchors_.clear();
        if (game_.localHero().region != 0) return;
        const auto& defs = game_.data().npcs();
        const int hovered = controller_ != nullptr ? controller_->hoveredNpc() : -1;
        for (const SnapshotNpc& n : latest.npcs) {
            if (n.npc >= defs.size()) continue;
            const NpcDef& def = defs[n.npc];
            const Point at = world.hubLocal(static_cast<int>(roundNum(def.position.x)), static_cast<int>(roundNum(def.position.y)));
            const CharacterStats& c = game_.data().character(def.character);
            const float x = static_cast<float>(at.x), y = static_cast<float>(at.y);
            const float facing = view::radians(view::toFloat(def.yaw));
            const float height = static_cast<float>(c.halfHeight()) * 2 - 20;
            drawnNpcs_.push_back({n.npc, x, y, height});
            const bool lit = hovered == n.npc;
            if (!drawCharacter(r, 3000 + n.npc, c, c.mesh, x, y, facing, dt, false, n.action, n.actionSeq, {255, 255, 255, 255}, lit ? 0.25f : 0.0f, false))
                drawCapsule(r, x, y, facing, static_cast<float>(c.radius()), height, lit ? bg::Color{220, 190, 140, 255} : bg::Color{150, 125, 90, 255}, 0.1f);
            ScreenAnchor a;
            a.id = n.npc;
            if (const auto p = camera_.worldToScreen({x, height + 30, y}, width_, height_)) {
                a.x = p->x;
                a.y = p->y;
                a.onScreen = true;
            }
            npcAnchors_.push_back(a);
        }
    }

    struct DrawnEnemy {
        uint16_t id;
        float x, y, radius, height;
    };

    /// Whether an action (by its seq) started within the last 120 ms and is `kind`.
    bool flash(int key, Action action, uint8_t seq, uint32_t nowMs, Action kind) {
        auto& seen = actionSeen_[key];
        if (seen.seq != seq) {
            seen.seq = seq;
            seen.at = nowMs;
            seen.action = action;
        }
        return seen.action == kind && nowMs - seen.at < 120;
    }

    void drawEnemies(bg::IRenderer& r, const Snapshot& latest, const Snapshot* previous, float alpha, uint32_t nowMs, float dt) {
        using view::Mat4;
        drawn_.clear();
        const auto& chars = game_.data().characters();
        const uint16_t hovered = controller_ != nullptr ? controller_->hoveredEnemy() : 0;
        for (const SnapshotEnemy& e : latest.enemies) {
            float x = static_cast<float>(e.x) / 16, y = static_cast<float>(e.y) / 16;
            if (previous != nullptr) {
                for (const SnapshotEnemy& p : previous->enemies)
                    if (p.id == e.id) {
                        x = static_cast<float>(p.x) / 16 + (x - static_cast<float>(p.x) / 16) * alpha;
                        y = static_cast<float>(p.y) / 16 + (y - static_cast<float>(p.y) / 16) * alpha;
                        break;
                    }
            }
            const CharacterStats& c = chars[e.character];
            const float radius = static_cast<float>(c.radius());
            const float height = static_cast<float>(c.halfHeight()) * 2 - 30;
            const float facing = static_cast<float>(e.facing) * 2 * view::Pi / 65536.0f;
            if (!e.dead) drawn_.push_back({e.id, x, y, radius, height});
            if (drawCharacter(r, e.id, c, c.mesh, x, y, facing, dt, e.dead, e.action, e.actionSeq, {255, 255, 255, 255}, e.id == hovered ? 0.2f : 0.0f, false))
                continue;
            bg::Color color = view::enemyColor(c);
            if (e.dead) {
                // Corpse: the capsule lying on the floor.
                const float fx = std::cos(facing), fy = std::sin(facing);
                r.drawMesh(cylinder_, Mat4::translation({x - fx * height * 0.5f, radius * 0.6f, y - fy * height * 0.5f}) * Mat4::rotationY(-facing) *
                                          Mat4::rotationZ(-view::Pi / 2) * Mat4::scaling({radius * 0.6f, height, radius * 0.6f}),
                           color.scale(0.35f), 0.05f);
                continue;
            }
            if (flash(e.id, e.action, e.actionSeq, nowMs, Action::Hit)) color = {255, 235, 220, 255};
            if (e.id == hovered) color = color.scale(1.35f);
            const bool windup = e.action == Action::ChargeWindup || e.action == Action::Summon;
            if (e.boss && windup) color = {static_cast<uint8_t>(std::min(255, color.r + 80)), color.g, color.b, 255};
            drawCapsule(r, x, y, facing, radius, height, color, e.boss ? 0.25f : 0.1f);
        }
    }

    /// A skinned character, animated. False when there is no art for it (draw a capsule).
    bool drawCharacter(bg::IRenderer& r, int key, const CharacterStats& stats, const std::string& meshPath, float x, float y, float facing, float dt, bool dead,
                       Action action, uint8_t actionSeq, bg::Color tint, float emissive, bool silhouette) {
        if (art_ == nullptr || meshPath.empty()) return false;
        const CharacterArt::Model* m = art_->model(r, meshPath);
        if (m == nullptr) return false;
        Track& t = tracks_[key];
        if (t.seenAt != 0 && dt > 0) {
            const float dx = x - t.x, dy = y - t.y, moved = std::sqrt(dx * dx + dy * dy);
            const float speed = moved > 400 ? 0.0f : moved / dt; // a jump is travel, not speed
            t.speed += (speed - t.speed) * std::min(1.0f, dt * 12);
        }
        t.x = x;
        t.y = y;
        t.seenAt = lastFrameMs_;
        t.animator.update(stats, art_->clips(), dt, t.speed, dead, action, actionSeq);
        t.animator.pose(art_->skeleton(), joints_);
        const float scale = 100.0f * view::toFloat(stats.meshScale);
        const view::Mat4 model = view::Mat4::translation({x, 0, y}) * view::Mat4::rotationY(view::Pi / 2 - facing) * view::Mat4::scaling({scale, scale, scale});
        // The x-ray silhouette first: it then only shows where the world hides the character. Drawn
        // after, the character's own body would count as an occluder and wash it out.
        if (silhouette) r.drawSkinnedSilhouette(m->mesh, model, joints_, {200, 170, 120, 110});
        r.drawSkinned(m->mesh, model, joints_, tint, emissive);
        return true;
    }

    /// The point lights near the hero, nearest first (the renderer takes the first 32).
    void gatherLights(const World& world, const Region& region, const Snapshot& latest, float hx, float hy, uint32_t nowMs) {
        using T = view::LightTuning;
        using view::Vec3f;
        auto& points = lighting_.points;
        points.clear();
        auto add = [&](float x, float height, float y, Vec3f color, float candela, float radius, bool shadow = false) {
            if (candela <= 0) return;
            const float dx = x - hx, dy = y - hy;
            if (dx * dx + dy * dy > (radius + 3000) * (radius + 3000)) return;
            points.push_back({{x, height, y}, color, candela, radius, shadow});
        };
        // The hero's light hangs HeroHeight above the capsule's centre, half its height off the floor.
        const float heroLight = T::HeroHeight + static_cast<float>(game_.data().character("Hero").halfHeight());
        for (const SnapshotHero& h : latest.heroes)
            if (h.connected && !h.dead && h.region == region.index) {
                const bool me = &h == &latest.heroes[static_cast<size_t>(std::max(game_.localPlayerId(), 0))];
                const float x = me ? hx : static_cast<float>(h.x) / 16, y = me ? hy : static_cast<float>(h.y) / 16;
                add(x, heroLight, y, {1.0f, 0.84f, 0.67f}, T::HeroCandela, T::HeroRadius, true); // the only shadowed lights, as in the original
            }
        const Vec3f accent = view::linear(region.theme.accentColor);
        for (const Point t : region.layout.torches) add(static_cast<float>(t.x), T::TorchHeight, static_cast<float>(t.y), accent, T::TorchCandela, T::TorchRadius);
        if (region.kind == RegionKind::Hub)
            add(static_cast<float>(region.width) * 0.5f, T::TownHeight, static_cast<float>(region.height) * 0.5f, accent, T::TownCandela, T::TownRadius);
        for (const Portal& p : world.portals())
            if (p.region == region.index && !p.sealed)
                add(static_cast<float>(p.position.x), 200, static_cast<float>(p.position.y), view::linear(p.color), T::PortalCandela, T::PortalRadius);
        for (const SnapshotPortal& p : latest.townPortals)
            if (p.region == region.index) add(static_cast<float>(p.x), 200, static_cast<float>(p.y), {0.1f, 0.4f, 1.0f}, T::PortalCandela, T::PortalRadius);
        if (region.kind == RegionKind::Hub)
            for (const NpcDef& n : game_.data().npcs()) {
                // The NPC's ember (the original's point light by the vendor), in hub coordinates.
                const Point at = world.hubLocal(static_cast<int>(roundNum(n.position.x) + roundNum(n.emberX)), static_cast<int>(roundNum(n.position.y) + roundNum(n.emberY)));
                add(static_cast<float>(at.x), view::toFloat(n.emberZ), static_cast<float>(at.y), view::linear(n.emberColor), T::TorchCandela, T::TorchRadius);
            }
        const auto& chars = game_.data().characters();
        for (const SnapshotEnemy& e : latest.enemies) {
            const CharacterStats& c = chars[e.character];
            if (e.dead || c.glowIntensity.num <= 0) continue;
            const float f = static_cast<float>(e.facing) * 2 * view::Pi / 65536.0f, reach = static_cast<float>(c.radius()) * 1.6f;
            add(static_cast<float>(e.x) / 16 + std::cos(f) * reach, static_cast<float>(c.halfHeight()) * 1.7f, static_cast<float>(e.y) / 16 + std::sin(f) * reach,
                view::linear(c.glowColor), view::toFloat(c.glowIntensity), view::toFloat(c.glowRadius));
        }
        const auto& abilities = game_.data().abilities();
        for (const SnapshotProjectile& p : latest.projectiles) {
            Vec3f color = p.ability < abilities.size() ? view::linear(abilities[p.ability].projectileColor) : Vec3f{1, 0.45f, 0.1f};
            const Color& own = chars[std::min<size_t>(p.character, chars.size() - 1)].projectileColor;
            if (own.r.num > 0 || own.g.num > 0 || own.b.num > 0) color = view::linear(own);
            add(static_cast<float>(p.x) / 16, 90, static_cast<float>(p.y) / 16, color, T::ProjectileCandela, T::ProjectileRadius);
        }
        for (const SnapshotEffect& e : latest.effects) {
            const float age = static_cast<float>(e.ageTicks) / std::max<float>(1, e.lifeTicks);
            const Vec3f color = e.ability < abilities.size() ? view::linear(abilities[e.ability].projectileColor) : Vec3f{1, 0.45f, 0.1f};
            const float x = static_cast<float>(e.x) / 16, y = static_cast<float>(e.y) / 16;
            if (e.kind == EffectKind::Burst) add(x, 120, y, color, T::BurstCandela * (1 - age), static_cast<float>(e.radius) * 2);
            else if (e.kind == EffectKind::Telegraph) {
                const float pulse = 0.55f + 0.45f * std::sin(static_cast<float>(nowMs) / 90.0f);
                const float dx = static_cast<float>(e.dirX) / 1024, dy = static_cast<float>(e.dirY) / 1024, length = static_cast<float>(e.length);
                for (int i = 0; i < 3; i++) {
                    const float along = length * (static_cast<float>(i) + 0.5f) / 3;
                    add(x + dx * along, 60, y + dy * along, {1.0f, 0.25f, 0.1f}, T::TelegraphCandela * pulse * (0.4f + 0.6f * age),
                        std::max(length / 3, static_cast<float>(e.radius)) * 0.9f);
                }
            }
        }
        std::sort(points.begin(), points.end(), [&](const bg::gfx::PointLight& a, const bg::gfx::PointLight& b) {
            const float da = (a.position.x - hx) * (a.position.x - hx) + (a.position.z - hy) * (a.position.z - hy);
            const float db = (b.position.x - hx) * (b.position.x - hx) + (b.position.z - hy) * (b.position.z - hy);
            return da < db;
        });
        // Forget characters not drawn for a while.
        for (auto it = tracks_.begin(); it != tracks_.end();) it = nowMs - it->second.seenAt > 5000 ? tracks_.erase(it) : std::next(it);
    }

    void drawProjectiles(bg::IRenderer& r, const Snapshot& latest, float sinceSnapshotMs) {
        using view::Mat4;
        const auto& abilities = game_.data().abilities();
        for (const SnapshotProjectile& p : latest.projectiles) {
            const float speed = p.ability < abilities.size() ? view::toFloat(abilities[p.ability].projectileSpeed) : 1500.0f;
            // Extrapolated along its flight: bolts fly straight, so this is exact until they hit.
            const float t = std::min(sinceSnapshotMs, 100.0f) / 1000.0f;
            const float x = static_cast<float>(p.x) / 16 + static_cast<float>(p.dirX) / 1024 * speed * t;
            const float y = static_cast<float>(p.y) / 16 + static_cast<float>(p.dirY) / 1024 * speed * t;
            const bg::Color color = view::projectileColor(game_.data(), p.ability, p.character);
            r.drawMesh(sphere_, Mat4::translation({x, 90, y}) * Mat4::scaling({22, 22, 22}), color, 1.0f);
            r.drawMesh(sphere_, Mat4::translation({x, 1, y}) * Mat4::scaling({26, 2, 26}), color.scale(0.4f), 1.0f);
        }
    }

    void drawEffects(bg::IRenderer& r, const Snapshot& latest, float sinceSnapshotMs, uint32_t nowMs) {
        using view::Mat4;
        const auto& abilities = game_.data().abilities();
        const float elapsedTicks = sinceSnapshotMs * Config::TicksPerSecond / 1000.0f;
        r.setSurface(view::surface(false));
        for (const SnapshotEffect& e : latest.effects) {
            const float x = static_cast<float>(e.x) / 16, y = static_cast<float>(e.y) / 16;
            const float age = std::clamp((static_cast<float>(e.ageTicks) + elapsedTicks) / std::max<float>(1, e.lifeTicks), 0.0f, 1.0f);
            bg::Color color = e.ability < abilities.size() ? view::toDisplay(abilities[e.ability].projectileColor, 0.05f) : bg::Color{255, 160, 80, 255};
            switch (e.kind) {
            case EffectKind::Burst: {
                // An expanding, fading ring on the floor.
                const float radius = static_cast<float>(e.radius) * (0.25f + 0.75f * age);
                const bg::Color c = color.scale(1.0f - age * 0.8f);
                r.drawMesh(cylinder_, Mat4::translation({x, 2, y}) * Mat4::scaling({radius, 6, radius}), c.scale(0.5f), 1.0f);
                r.drawMesh(cylinder_, Mat4::translation({x, 3, y}) * Mat4::scaling({radius * 0.92f, 7, radius * 0.92f}), c.scale(0.25f), 1.0f);
                break;
            }
            case EffectKind::Impact: {
                const float radius = static_cast<float>(e.radius) * (0.6f + age);
                r.drawMesh(sphere_, Mat4::translation({x, 90, y}) * Mat4::scaling({radius, radius, radius}), color.scale(1.0f - age * 0.7f), 1.0f);
                break;
            }
            case EffectKind::Telegraph: {
                // The charge lane on the floor, pulsing faster as the charge comes.
                const float dx = static_cast<float>(e.dirX) / 1024, dy = static_cast<float>(e.dirY) / 1024;
                const float length = static_cast<float>(e.length), width = static_cast<float>(e.radius);
                const float angle = std::atan2(dy, dx);
                const float pulse = 0.55f + 0.45f * std::sin(static_cast<float>(nowMs) / (90.0f - 60.0f * age));
                r.drawMesh(cube_, Mat4::translation({x + dx * length * 0.5f, 2, y + dy * length * 0.5f}) * Mat4::rotationY(-angle) *
                                      Mat4::scaling({length, 3, width}),
                           bg::Color{static_cast<uint8_t>(120 + 100 * pulse), 30, 20, 255}, 1.0f);
                break;
            }
            }
        }
        r.setSurface(view::surface());
    }

    /// Placeholder HUD until the UI toolkit (step 5): life and mana bars, the skill slots with
    /// their cooldowns, enemy and boss life, the death and victory tints.
    void drawHud(bg::IRenderer& r, const Snapshot& latest, uint32_t nowMs) {
        const float w = static_cast<float>(r.width()), h = static_cast<float>(r.height());
        const int me = game_.localPlayerId();
        if (me < 0) return;
        const SnapshotHero& hero = latest.heroes[static_cast<size_t>(me)];
        auto bar = [&](float x, float y, float width, float height, float fraction, bg::Color color) {
            r.fillRect(x - 2, y - 2, width + 4, height + 4, {10, 9, 8, 230});
            r.fillRect(x, y, width, height, {40, 36, 32, 255});
            r.fillRect(x, y, width * std::clamp(fraction, 0.0f, 1.0f), height, color);
        };
        const float barWidth = std::min(260.0f, w * 0.25f);
        bar(24, h - 40, barWidth, 16, hero.maxHealth > 0 ? static_cast<float>(hero.health) / hero.maxHealth : 0, {170, 30, 25, 255});
        bar(w - 24 - barWidth, h - 40, barWidth, 16, hero.maxMana > 0 ? static_cast<float>(hero.mana) / hero.maxMana : 0, {40, 70, 190, 255});

        // Skill slots: primary, then the three skills; the selected one framed.
        const float slot = 44, gap = 8, total = MaxHeroSlots * slot + (MaxHeroSlots - 1) * gap;
        const float x0 = (w - total) / 2, y0 = h - slot - 24;
        const int selected = controller_ != nullptr ? controller_->selectedSkill() + 1 : -1;
        for (int i = 0; i < MaxHeroSlots; i++) {
            const float x = x0 + static_cast<float>(i) * (slot + gap);
            const bool learned = i == 0 || latest.self.skillRanks[static_cast<size_t>(i - 1)] > 0;
            const AbilityStats* a = nullptr;
            if (i == 0) a = game_.data().findAbility("BasicAttack");
            else if (static_cast<size_t>(i - 1) < game_.data().progression().skills.size())
                a = game_.data().findAbility(game_.data().progression().skills[static_cast<size_t>(i - 1)].ability);
            const bg::Color icon = a != nullptr ? view::toDisplay(a->iconColor, 1.0f) : bg::Color{60, 60, 60, 255};
            r.fillRect(x - 3, y0 - 3, slot + 6, slot + 6, i == selected ? bg::Color{220, 190, 120, 255} : bg::Color{12, 11, 10, 230});
            r.fillRect(x, y0, slot, slot, learned ? icon : icon.scale(0.25f));
            const uint16_t left = latest.self.cooldownTicks[static_cast<size_t>(i)], full = latest.self.cooldownTotal[static_cast<size_t>(i)];
            if (left > 0 && full > 0) {
                const float f = static_cast<float>(left) / full;
                r.fillRect(x, y0, slot, slot * f, {0, 0, 0, 170});
            }
        }

        // The hovered (or attacked) enemy's life on top; the boss's whenever it is around.
        const SnapshotEnemy* shown = nullptr;
        const uint16_t hovered = controller_ != nullptr ? (controller_->hoveredEnemy() != 0 ? controller_->hoveredEnemy() : controller_->attackTarget()) : 0;
        for (const SnapshotEnemy& e : latest.enemies)
            if (!e.dead && (e.id == hovered || (shown == nullptr && e.boss))) shown = &e;
        if (shown != nullptr && shown->maxHealth > 0)
            bar(w * 0.5f - 160, 18, 320, shown->boss ? 14.0f : 10.0f, static_cast<float>(shown->health) / shown->maxHealth, {150, 25, 20, 255});

        if (hero.dead) r.fillRect(0, 0, w, h, {90, 0, 0, 90});
        const uint32_t sinceVictory = nowMs - game_.bossSlainAt();
        if (game_.bossSlain() >= 0 && sinceVictory < 4000) {
            const float a = sinceVictory < 3000 ? 1.0f : 1.0f - static_cast<float>(sinceVictory - 3000) / 1000.0f;
            r.fillRect(0, h * 0.3f, w, 6, {220, 180, 90, static_cast<uint8_t>(220 * a)});
            r.fillRect(0, h * 0.3f + 60, w, 6, {220, 180, 90, static_cast<uint8_t>(220 * a)});
        }
    }

    void drawCapsule(bg::IRenderer& r, float x, float y, float facing, float radius, float height, bg::Color color, float emissive) {
        using view::Mat4;
        r.setSurface(view::surface(false));
        r.drawMesh(sphere_, Mat4::translation({x, 1, y}) * Mat4::scaling({radius * 1.05f, 2, radius * 1.05f}), {0, 0, 0, 255}, 1.0f);
        r.setSurface(view::surface());
        r.drawMesh(cylinder_, Mat4::translation({x, 0, y}) * Mat4::scaling({radius, height * 0.83f, radius}), color, emissive);
        r.drawMesh(sphere_, Mat4::translation({x, height * 0.83f + radius * 0.5f, y}) * Mat4::scaling({radius * 0.65f, radius * 0.65f, radius * 0.65f}),
                   color.scale(1.1f), emissive);
        const float fx = std::cos(facing), fy = std::sin(facing);
        r.drawMesh(cube_, Mat4::translation({x + fx * radius, height * 0.62f, y + fy * radius}) * Mat4::rotationY(-facing) * Mat4::scaling({radius * 0.6f, 14, 14}),
                   color.scale(1.4f), 0.4f);
    }

    /// Placeholder capsule (the original's fallback when no skeletal mesh): body, head, facing nub.
    void drawHero(bg::IRenderer& r, float x, float y, float facing, bg::Color color, bool dead = false) {
        using view::Mat4;
        if (dead) {
            const float fx = std::cos(facing), fy = std::sin(facing);
            r.drawMesh(cylinder_, Mat4::translation({x - fx * 75, 24, y - fy * 75}) * Mat4::rotationY(-facing) * Mat4::rotationZ(-view::Pi / 2) *
                                      Mat4::scaling({24, 150, 24}),
                       color, 0.1f);
            return;
        }
        r.setSurface(view::surface(false));
        r.drawMesh(sphere_, Mat4::translation({x, 1, y}) * Mat4::scaling({42, 2, 42}), {0, 0, 0, 255}, 1.0f); // shadow
        r.setSurface(view::surface());
        r.drawMesh(cylinder_, Mat4::translation({x, 0, y}) * Mat4::scaling({40, 150, 40}), color, 0.15f);
        r.drawMesh(sphere_, Mat4::translation({x, 170, y}) * Mat4::scaling({26, 26, 26}), color.scale(1.1f), 0.15f);
        const float fx = std::cos(facing), fy = std::sin(facing);
        r.drawMesh(cube_, Mat4::translation({x + fx * 42, 120, y + fy * 42}) * Mat4::rotationY(-facing) * Mat4::scaling({24, 14, 14}), color.scale(1.4f), 0.4f);
        r.drawSilhouette(cylinder_, Mat4::translation({x, 0, y}) * Mat4::scaling({40, 150, 40}), {color.r, color.g, color.b, 110});
    }

    const GameState<S>& game_;
    const HeroController<S>* controller_ = nullptr;
    int width_;
    int height_;
    bg::gfx::Camera camera_{};
    bool hasCamera_ = false;
    bool meshesReady_ = false;
    bg::MeshId cube_ = 0, cylinder_ = 0, sphere_ = 0;
    int sceneRegion_ = -1;
    std::vector<view::DrawItem> scene_;
    std::vector<DrawnEnemy> drawn_;
    std::vector<DrawnNpc> drawnNpcs_;
    std::vector<ScreenAnchor> itemAnchors_, npcAnchors_;
    GameUi<S>* ui_ = nullptr;
    struct SeenAction {
        uint8_t seq = 0;
        uint32_t at = 0;
        Action action = Action::None;
    };
    std::unordered_map<int, SeenAction> actionSeen_;
    CharacterArt* art_ = nullptr;
    SurfaceArt* surfaces_ = nullptr;
    bg::MeshId fineCube_ = 0;
    struct Track {
        float x = 0, y = 0, speed = 0;
        uint32_t seenAt = 0;
        Animator animator;
    };
    std::unordered_map<int, Track> tracks_;
    std::vector<bg::gfx::Mat4> joints_;
    bg::gfx::Lighting lighting_;
    uint32_t lastFrameMs_ = 0;
};

} // namespace andesite
