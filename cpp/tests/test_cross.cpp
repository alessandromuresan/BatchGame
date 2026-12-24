// Tests that only the template makes possible: the same session on two scalar types, side by side.
#include <doctest/doctest.h>

#include <cmath>
#include <sstream>

#include "harness.hpp"

using bg::Fixed12;
using shooter::Config;

namespace {

template <class S>
float toFloat(S v) { return bg::ScalarOps<S>::toFloat(v); }

/// Drive two sessions with identical scripted input.
template <class A, class B, class Script>
void runBoth(test::Session<A>& a, test::Session<B>& b, uint32_t ms, Script script) {
    script(a);
    script(b);
    a.run(ms);
    b.run(ms);
}

} // namespace

TEST_CASE("fixed and float simulations agree on movement within a pixel") {
    test::Session<Fixed12> fixed(2);
    test::Session<float> floating(2);
    fixed.run(200);
    floating.run(200);

    // Spawns come from the same seeded RNG; fixed keeps 12 of its 24 random bits, so they differ by < 1/4 px.
    for (size_t i = 0; i < 2; i++) {
        CHECK(std::abs(toFloat(fixed.sim().players()[i].position.x) - floating.sim().players()[i].position.x) <= 0.25f);
        CHECK(std::abs(toFloat(fixed.sim().players()[i].position.y) - floating.sim().players()[i].position.y) <= 0.25f);
    }

    // Diagonal movement exercises the sqrt normalization; run long enough to hit walls too.
    runBoth(fixed, floating, 1500, [](auto& s) {
        s.client(0).input.press(bg::Key::D);
        s.client(0).input.press(bg::Key::S);
        s.client(1).input.press(bg::Key::A);
        s.client(1).input.press(bg::Key::W);
    });
    runBoth(fixed, floating, 700, [](auto& s) {
        s.client(0).input.release(bg::Key::S);
        s.client(1).input.release(bg::Key::A);
    });

    for (size_t i = 0; i < 2; i++) {
        const float fx = toFloat(fixed.sim().players()[i].position.x), fy = toFloat(fixed.sim().players()[i].position.y);
        const float gx = floating.sim().players()[i].position.x, gy = floating.sim().players()[i].position.y;
        INFO("player " << i << ": fixed (" << fx << ", " << fy << ") float (" << gx << ", " << gy << ")");
        CHECK(std::abs(fx - gx) <= 1.0f);
        CHECK(std::abs(fy - gy) <= 1.0f);
    }
}

TEST_CASE("fixed and float simulations produce the same kills for the same fight") {
    const uint32_t seed = test::seedWithClearShot<Fixed12>();
    REQUIRE(seed == test::seedWithClearShot<float>()); // both arenas agree on who can see whom
    test::Session<Fixed12> fixed(2, 0, nullptr, seed);
    test::Session<float> floating(2, 0, nullptr, seed);
    fixed.run(200);
    floating.run(200);
    fixed.aimAndFire(fixed.client(0), 1);
    floating.aimAndFire(floating.client(0), 1);
    fixed.run(5000);
    floating.run(5000);

    CHECK(fixed.sim().players()[0].score == floating.sim().players()[0].score);
    CHECK(fixed.sim().players()[1].deaths == floating.sim().players()[1].deaths);
    CHECK(fixed.sim().players()[0].score >= 1); // the respawn may land behind a wall, so one kill is all that is certain
}

TEST_CASE("each scalar type is deterministic, and the two are distinguishable") {
    // Two identical fixed sessions hash identically; a float session of the same script does not,
    // which is why the scalar type must be part of any protocol or journal version.
    auto play = [](auto& session) {
        session.run(200);
        session.aimAndFire(session.client(0), 1);
        session.client(1).input.press(bg::Key::D);
        session.run(2000);
        return session.sim().stateHash();
    };

    test::Session<Fixed12> a(2), b(2);
    test::Session<float> c(2);
    const auto ha = play(a), hb = play(b), hc = play(c);
    CHECK(ha == hb);
    CHECK(ha != hc);
}
