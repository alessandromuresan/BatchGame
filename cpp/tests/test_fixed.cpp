#include <doctest/doctest.h>

#include <cmath>

#include "bg/fixed.hpp"
#include "bg/vec2.hpp"
#include "shooter/rules.hpp"

using bg::Fixed12;
using bg::Vec2;
using O = bg::ScalarOps<Fixed12>;

namespace {
double toDouble(Fixed12 v) { return static_cast<double>(v.raw) / 4096.0; }
} // namespace

TEST_CASE("Fixed12 arithmetic matches exact rationals within one unit") {
    const Fixed12 a(3), b = Fixed12::ratio(1, 4);
    CHECK((a + b).raw == 3 * 4096 + 1024);
    CHECK((a - b).raw == 3 * 4096 - 1024);
    CHECK((a * b).raw == 3072);
    CHECK((a / b).raw == 12 * 4096);
    CHECK(Fixed12::ratio(220, 60).raw == 15018); // 3.6666... truncated to 1/4096
    CHECK((-a).raw == -3 * 4096);
    CHECK(Fixed12(-5) < Fixed12(2));
}

TEST_CASE("multiplication floors, division truncates toward zero") {
    const auto tiny = Fixed12::fromRaw(1);
    CHECK((tiny * Fixed12::ratio(1, 2)).raw == 0);
    CHECK((-tiny * Fixed12::ratio(1, 2)).raw == -1); // arithmetic shift: floor
    CHECK((Fixed12(-7) / 2).raw == -14336);          // -3.5 exactly
}

TEST_CASE("integer square root is exact floor") {
    for (uint64_t v : {0ull, 1ull, 2ull, 3ull, 4ull, 15ull, 16ull, 17ull, 1ull << 40, (1ull << 62) + 12345}) {
        const uint64_t r = bg::isqrt64(v);
        CHECK(r * r <= v);
        CHECK((r + 1) * (r + 1) > v);
    }
}

TEST_CASE("sqrt is within one unit of the true value across the world's range") {
    for (int v : {1, 2, 3, 10, 100, 960, 921600, 1331200}) {
        const auto root = O::sqrtWide(O::wideFromInt(v));
        CHECK(std::abs(toDouble(root) - std::sqrt(static_cast<double>(v))) <= 1.0 / 4096.0);
    }
}

TEST_CASE("world-scale squared distances do not overflow") {
    // 960^2 + 640^2 = 1331200: far beyond 20.12's +-524288 range, fine in the wide type.
    const Vec2<Fixed12> a{Fixed12(0), Fixed12(0)}, b{Fixed12(960), Fixed12(640)};
    CHECK(bg::distanceSquared(a, b) == O::wideFromInt(1331200));

    const auto unit = bg::normalizeOr(b - a, Vec2<Fixed12>{});
    CHECK(std::abs(toDouble(unit.x) - 960.0 / std::sqrt(1331200.0)) < 2e-3);
    CHECK(std::abs(toDouble(unit.y) - 640.0 / std::sqrt(1331200.0)) < 2e-3);
}

#if BG_FIXED_CHECKED
TEST_CASE("overflow in the narrow type is caught, not wrapped (debug builds)") {
    CHECK_THROWS_AS(Fixed12(960) * Fixed12(960), bg::AssertionFailed);
    CHECK_THROWS_AS(Fixed12(600000), bg::AssertionFailed);
}
#endif

TEST_CASE("division by zero is an error, and normalizeOr avoids it") {
    CHECK_THROWS_AS(Fixed12(1) / Fixed12(), bg::AssertionFailed);
    const Vec2<Fixed12> fallback{Fixed12(1), Fixed12()};
    CHECK(bg::normalizeOr(Vec2<Fixed12>{}, fallback) == fallback);
}

TEST_CASE("quarter-pixel snapping and wire quantization agree") {
    for (int raw : {0, 1, 511, 512, 1023, 1024, 3 * 4096 + 1500, 959 * 4096 + 4095}) {
        const auto v = Fixed12::fromRaw(raw);
        const auto snapped = O::snapQuarter(v);
        CHECK(snapped.raw % 1024 == 0);
        CHECK(O::fromQuarter(O::toQuarter(v)) == snapped); // what the client decodes = what the server holds
    }
}

TEST_CASE("Fixed12 Rules are compile-time constants") {
    static_assert(shooter::Rules<Fixed12>::bulletSpeedPerTick() == Fixed12(10));
    static_assert(shooter::Rules<Fixed12>::playerMax().x == Fixed12(944));
    CHECK(true);
}
