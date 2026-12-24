#pragma once
// 3D vectors for simulation code, on the same scalar template as Vec2<S>. Products of two
// vectors (dot, lengths) are wide; cross products stay in S, so keep their inputs direction-sized.
#include <algorithm>

#include "bg/fixed.hpp"

namespace bg {

template <SimScalar S>
struct Vec3 {
    S x{};
    S y{};
    S z{};

    friend constexpr Vec3 operator+(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
    friend constexpr Vec3 operator-(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
    friend constexpr Vec3 operator*(Vec3 a, S s) { return {a.x * s, a.y * s, a.z * s}; }
    friend constexpr Vec3 operator/(Vec3 a, S s) { return {a.x / s, a.y / s, a.z / s}; }
    constexpr Vec3& operator+=(Vec3 b) { return *this = *this + b; }
    friend constexpr bool operator==(Vec3, Vec3) = default;
};

template <SimScalar S>
constexpr typename ScalarOps<S>::Wide dot(Vec3<S> a, Vec3<S> b) {
    using O = ScalarOps<S>;
    return O::mulWide(a.x, b.x) + O::mulWide(a.y, b.y) + O::mulWide(a.z, b.z);
}

template <SimScalar S>
constexpr typename ScalarOps<S>::Wide lengthSquared(Vec3<S> v) { return dot(v, v); }

template <SimScalar S>
constexpr typename ScalarOps<S>::Wide distanceSquared(Vec3<S> a, Vec3<S> b) { return lengthSquared(a - b); }

template <SimScalar S>
constexpr Vec3<S> cross(Vec3<S> a, Vec3<S> b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

template <SimScalar S>
constexpr Vec3<S> normalizeOr(Vec3<S> v, Vec3<S> fallback) {
    using O = ScalarOps<S>;
    S length = O::sqrtWide(lengthSquared(v));
    if (O::isZero(length)) return fallback;
    return v / length;
}

} // namespace bg
