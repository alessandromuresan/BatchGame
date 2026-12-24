#pragma once
// The isometric camera, shared by the 3D view (to draw) and the command mapper (to pick).
// Presentation code: floating point is fine here. What leaves it is integers, through
// IViewProjection, so the commands the server sees stay plain world pixels.
//
// World layout: the simulation's ground plane (x, y) is the 3D plane (x, z), with +Y up.
#include <algorithm>
#include <array>
#include <cmath>

#include "bg/gfx.hpp"
#include "shooter/mapper.hpp"
#include "shooter/rules.hpp"

namespace shooter {

inline bg::gfx::Vec3f groundPoint(float x, float y, float height = 0) { return {x, height, y}; }

/// The arena seen from above one corner at the classic isometric angle, zoomed to fit the window.
inline bg::gfx::Camera arenaCamera(int width, int height) {
    const auto w = static_cast<float>(Config::WorldWidth), h = static_cast<float>(Config::WorldHeight);
    const auto top = static_cast<float>(Config::WallHeight);
    const std::array<bg::gfx::Vec3f, 8> corners{{
        {0, 0, 0}, {w, 0, 0}, {0, 0, h}, {w, 0, h}, {0, top, 0}, {w, top, 0}, {0, top, h}, {w, top, h},
    }};
    const float aspect = static_cast<float>(width) / static_cast<float>(height);
    return bg::gfx::Camera::orthographicFit(groundPoint(w / 2, h / 2), {1, 1, 1}, corners, aspect, 1.04f);
}

class IsoProjection final : public IViewProjection {
public:
    IsoProjection(int width, int height) : width_(width), height_(height), camera_(arenaCamera(width, height)) {}

    const bg::gfx::Camera& camera() const { return camera_; }

    Point screenToWorld(Point pixel) const override {
        const auto ray = camera_.screenRay(static_cast<float>(pixel.x) + 0.5f, static_cast<float>(pixel.y) + 0.5f, width_, height_);
        const auto hit = ray.intersectPlaneY(static_cast<float>(Config::ShotHeight));
        if (!hit) return {Config::WorldWidth / 2, Config::WorldHeight / 2};
        return {static_cast<int>(std::lround(hit->x)), static_cast<int>(std::lround(hit->z))};
    }

    Point worldToScreen(Point world) const override {
        const auto p = camera_.worldToScreen(groundPoint(static_cast<float>(world.x), static_cast<float>(world.y),
                                                         static_cast<float>(Config::ShotHeight)),
                                             width_, height_);
        if (!p) return {width_ / 2, height_ / 2};
        return {static_cast<int>(std::floor(p->x)), static_cast<int>(std::floor(p->y))};
    }

    Point screenDirectionToWorld(Point d) const override {
        // The camera's right and down axes, flattened onto the ground.
        using namespace bg::gfx;
        const Vec3f forward = normalize(camera_.target - camera_.eye);
        const Vec3f right = normalize(cross(forward, camera_.up));
        const Vec3f flatRight = normalize(Vec3f{right.x, 0, right.z});
        const Vec3f flatDown = normalize(Vec3f{-forward.x, 0, -forward.z}); // screen down = toward the camera
        Vec3f world = flatRight * static_cast<float>(d.x) + flatDown * static_cast<float>(d.y);
        const float length = std::sqrt(world.x * world.x + world.z * world.z);
        if (length > 127.0f) world = world * (127.0f / length);
        return {static_cast<int>(std::lround(world.x)), static_cast<int>(std::lround(world.z))};
    }

private:
    int width_;
    int height_;
    bg::gfx::Camera camera_;
};

} // namespace shooter
