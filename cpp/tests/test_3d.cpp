// 3D support: simulation-side Vec3<S>, presentation math (camera, picking, meshes), walls,
// and the isometric input mapping.
#include <doctest/doctest.h>

#include <cmath>

#include "bg/gfx.hpp"
#include "bg/vec3.hpp"
#include "harness.hpp"
#include "shooter/iso_view.hpp"

using bg::Fixed12;
using shooter::Config;

#define SCALARS Fixed12, float

namespace {
template <class S>
float toFloat(S v) { return bg::ScalarOps<S>::toFloat(v); }

template <class S>
bg::Vec2<S> at(int x, int y) {
    return {bg::ScalarOps<S>::fromInt(x), bg::ScalarOps<S>::fromInt(y)};
}

shooter::ShooterCommand move(int x, int y) {
    shooter::ShooterCommand c;
    c.moveX = static_cast<int8_t>(x);
    c.moveY = static_cast<int8_t>(y);
    return c;
}
} // namespace

TEST_CASE_TEMPLATE("Vec3 works on every scalar", S, SCALARS) {
    using O = bg::ScalarOps<S>;
    const bg::Vec3<S> x{O::fromInt(1), S{}, S{}}, y{S{}, O::fromInt(1), S{}};
    CHECK(bg::cross(x, y) == bg::Vec3<S>{S{}, S{}, O::fromInt(1)});
    CHECK(bg::dot(x, y) == O::wideFromInt(0));

    // Squared lengths are wide: a 3D diagonal across a big level does not overflow fixed point.
    const bg::Vec3<S> far{O::fromInt(2000), O::fromInt(2000), O::fromInt(2000)};
    CHECK(toFloat(O::sqrtWide(bg::lengthSquared(far))) == doctest::Approx(3464.1f).epsilon(0.001));

    const auto n = bg::normalizeOr(bg::Vec3<S>{O::fromInt(3), O::fromInt(0), O::fromInt(4)}, x);
    CHECK(toFloat(n.x) == doctest::Approx(0.6f).epsilon(0.01));
    CHECK(toFloat(n.z) == doctest::Approx(0.8f).epsilon(0.01));
}

TEST_CASE("the camera's projection and its picking ray are inverses") {
    const auto camera = shooter::arenaCamera(1280, 800);
    for (const auto world : {bg::gfx::Vec3f{0, 20, 0}, {960, 20, 640}, {480, 20, 320}, {123, 20, 456}}) {
        const auto pixel = camera.worldToScreen(world, 1280, 800);
        REQUIRE(pixel);
        CHECK(pixel->x >= 0);
        CHECK(pixel->x <= 1280);
        CHECK(pixel->y >= 0);
        CHECK(pixel->y <= 800);
        const auto hit = camera.screenRay(pixel->x, pixel->y, 1280, 800).intersectPlaneY(20);
        REQUIRE(hit);
        CHECK(hit->x == doctest::Approx(world.x).epsilon(0.001));
        CHECK(hit->z == doctest::Approx(world.z).epsilon(0.001));
    }

    // Perspective cameras pick too.
    bg::gfx::Camera p;
    p.orthographic = false;
    p.eye = {0, 500, 500};
    p.target = {0, 0, 0};
    const auto pixel = p.worldToScreen({100, 0, -50}, 800, 600);
    REQUIRE(pixel);
    const auto hit = p.screenRay(pixel->x, pixel->y, 800, 600).intersectPlaneY(0);
    REQUIRE(hit);
    CHECK(hit->x == doctest::Approx(100).epsilon(0.001));
    CHECK(hit->z == doctest::Approx(-50).epsilon(0.001));
}

TEST_CASE("UE's filmic tone curve: mid grey stays put, it rises, it never passes white") {
    using bg::gfx::Vec3f;
    // UE matches 0.18 in to 0.18 out; grey stays grey (the colour matrices keep white).
    const Vec3f mid = bg::gfx::filmicToneCurve({0.18f, 0.18f, 0.18f});
    CHECK(mid.x == doctest::Approx(0.18).epsilon(0.02));
    CHECK(mid.y == doctest::Approx(mid.x).epsilon(0.01));
    CHECK(mid.z == doctest::Approx(mid.x).epsilon(0.01));
    float last = -1;
    for (float x = 0.001f; x < 1000; x *= 1.5f) {
        const float y = bg::gfx::filmicToneCurve({x, x, x}).y;
        CHECK(y > last);
        CHECK(y <= 1.05f); // the shoulder ends at 1 + its white clip
        last = y;
    }
    CHECK(bg::gfx::encodeSrgb(0.0f) == 0.0f);
    CHECK(bg::gfx::encodeSrgb(1.0f) == doctest::Approx(1.0));

    // Emissive colours: the radiance whose display is the colour (exposure divided out).
    bg::gfx::Lighting l;
    l.exposure = 2;
    for (float v : {0.1f, 0.5f, 0.9f}) CHECK(l.display(Vec3f{1, 1, 1} * l.emitted(v)).x == doctest::Approx(v).epsilon(0.01));
    CHECK(l.emitted(0) == 0.0f);
    CHECK(l.emitted(1) == doctest::Approx(l.emitted(0.96f))); // capped short of white
}

TEST_CASE("mesh triangles wind counter-clockwise seen from outside") {
    using namespace bg::gfx;
    for (const MeshData& mesh : {meshes::box(), meshes::box(3), meshes::cylinder(16), meshes::sphere(8, 10)}) {
        REQUIRE(mesh.indices.size() % 3 == 0);
        for (size_t i = 0; i < mesh.indices.size(); i += 3) {
            const auto& a = mesh.vertices[mesh.indices[i]];
            const auto& b = mesh.vertices[mesh.indices[i + 1]];
            const auto& c = mesh.vertices[mesh.indices[i + 2]];
            const Vec3f face = cross(b.position - a.position, c.position - a.position);
            if (length(face) < 1e-6f) continue; // degenerate pole triangles of the sphere
            CHECK(dot(face, a.normal + b.normal + c.normal) > 0);
        }
    }
}

TEST_CASE_TEMPLATE("walls stop players flush and let them slide", S, SCALARS) {
    using O = bg::ScalarOps<S>;
    // Walking right into the centre block (x 432..528, y 272..368) stops at its edge minus the radius.
    auto p = at<S>(400, 320);
    for (int i = 0; i < 30; i++) shooter::stepPlayer(p, move(127, 0));
    CHECK(p.x == O::fromInt(432 - Config::PlayerRadius));
    CHECK(p.y == O::fromInt(320));

    // Pushing diagonally into it slides along the face instead of sticking.
    for (int i = 0; i < 10; i++) shooter::stepPlayer(p, move(127, 127));
    CHECK(p.x == O::fromInt(432 - Config::PlayerRadius));
    CHECK(toFloat(p.y) > 330.0f);
    CHECK_FALSE(shooter::overlapsAnyWall(p, Config::PlayerRadius));
}

TEST_CASE_TEMPLATE("walls block line of sight", S, SCALARS) {
    CHECK_FALSE(shooter::lineOfSight(at<S>(380, 320), at<S>(580, 320))); // through the centre block
    CHECK(shooter::lineOfSight(at<S>(380, 230), at<S>(580, 230)));       // just above it
}

TEST_CASE_TEMPLATE("players never spawn inside walls", S, SCALARS) {
    shooter::ShooterSimulation<S> sim(0xC0FFEEu);
    for (int round = 0; round < 60; round++) {
        for (int id = 0; id < Config::MaxPlayers; id++) {
            sim.onPlayerLeft(id);
            sim.onPlayerJoined(id);
        }
        for (const auto& p : sim.players())
            if (p.alive) CHECK_FALSE(shooter::overlapsAnyWall(p.position, Config::PlayerRadius));
    }
}

TEST_CASE_TEMPLATE("bullets stop at walls", S, SCALARS) {
    // The simulation retires a bullet on the first tick its circle overlaps a wall; at 10 px per
    // tick against walls at least 24 px thick (plus the bullet radius) it cannot tunnel through.
    using O = bg::ScalarOps<S>;
    bg::Vec2<S> bullet = at<S>(380, 320);
    const bg::Vec2<S> velocity{shooter::Rules<S>::bulletSpeedPerTick(), S{}};
    int ticksAlive = 0;
    while (!shooter::overlapsAnyWall(bullet, Config::BulletRadius) && ticksAlive < 100) {
        bullet += velocity;
        ticksAlive++;
    }
    CHECK(ticksAlive < 10);
    CHECK(toFloat(bullet.x) < 432.0f + O::toFloat(shooter::Rules<S>::bulletSpeedPerTick()));
}

TEST_CASE("the isometric mapper turns screen directions and pixels into world commands") {
    const shooter::IsoProjection iso(1280, 800);

    // "Up" on screen walks away from the camera, which sits past the world's (max, max) corner.
    const auto up = iso.screenDirectionToWorld({0, -127});
    CHECK(up.x < 0);
    CHECK(up.y < 0);
    CHECK(std::abs(up.x * up.x + up.y * up.y - 127 * 127) < 400);

    // Pointing at a world point's pixel aims at that world point.
    for (const auto target : {shooter::IViewProjection::Point{100, 100}, {480, 320}, {900, 600}}) {
        const auto pixel = iso.worldToScreen(target);
        const auto back = iso.screenToWorld(pixel);
        CHECK(std::abs(back.x - target.x) <= 2);
        CHECK(std::abs(back.y - target.y) <= 2);
    }

    shooter::ShooterCommandMapper mapper(iso);
    bg::FrameEventBuffer frame;
    bg::pushKey(frame, 0, bg::Key::W, true);
    const auto pixel = iso.worldToScreen({700, 200});
    bg::pushPointer(frame, 0, pixel.x, pixel.y);
    mapper.consume(frame);
    const auto command = mapper.build(0);
    CHECK(command.moveX == up.x);
    CHECK(command.moveY == up.y);
    CHECK(std::abs(command.aimX - 700) <= 2);
    CHECK(std::abs(command.aimY - 200) <= 2);
}
