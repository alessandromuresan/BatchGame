#pragma once
#include <algorithm>

#include "bg/fixed.hpp"

namespace bg {

template <SimScalar S>
struct Vec2 {
    S x{};
    S y{};

    friend constexpr Vec2 operator+(Vec2 a, Vec2 b) { return {a.x + b.x, a.y + b.y}; }
    friend constexpr Vec2 operator-(Vec2 a, Vec2 b) { return {a.x - b.x, a.y - b.y}; }
    friend constexpr Vec2 operator*(Vec2 a, S s) { return {a.x * s, a.y * s}; }
    friend constexpr Vec2 operator/(Vec2 a, S s) { return {a.x / s, a.y / s}; }
    constexpr Vec2& operator+=(Vec2 b) { return *this = *this + b; }
    friend constexpr bool operator==(Vec2, Vec2) = default;
};

/// Products of two vectors are wide: they can exceed the scalar's range at world scale.
template <SimScalar S>
constexpr typename ScalarOps<S>::Wide dot(Vec2<S> a, Vec2<S> b) {
    using O = ScalarOps<S>;
    return O::mulWide(a.x, b.x) + O::mulWide(a.y, b.y);
}

template <SimScalar S>
constexpr typename ScalarOps<S>::Wide lengthSquared(Vec2<S> v) { return dot(v, v); }

template <SimScalar S>
constexpr typename ScalarOps<S>::Wide distanceSquared(Vec2<S> a, Vec2<S> b) { return lengthSquared(a - b); }

template <SimScalar S>
constexpr Vec2<S> clamp(Vec2<S> v, Vec2<S> lo, Vec2<S> hi) {
    return {std::clamp(v.x, lo.x, hi.x), std::clamp(v.y, lo.y, hi.y)};
}

/// Unit vector in v's direction, or `fallback` when v has (near) zero length:
/// fixed-point division by zero is an error, not an infinity.
template <SimScalar S>
constexpr Vec2<S> normalizeOr(Vec2<S> v, Vec2<S> fallback) {
    using O = ScalarOps<S>;
    S length = O::sqrtWide(lengthSquared(v));
    if (O::isZero(length)) return fallback;
    return v / length;
}

template <SimScalar S>
constexpr Vec2<S> snapQuarter(Vec2<S> v) {
    using O = ScalarOps<S>;
    return {O::snapQuarter(v.x), O::snapQuarter(v.y)};
}

} // namespace bg
