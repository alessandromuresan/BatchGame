#pragma once
// Scalar types for simulation code. Simulation code is written against `S` and the
// operations in ScalarOps<S>, so it can be instantiated with Fixed<F> (the shipped game)
// or float (for comparison tests). This is the only engine header allowed to name
// floating-point types.

#include <algorithm>
#include <bit>
#include <cmath>
#include <compare>
#include <cstdint>
#include <limits>
#include <stdexcept>

// Overflow checks are on in debug builds; define BG_FIXED_UNCHECKED to drop them.
#if !defined(NDEBUG) && !defined(BG_FIXED_UNCHECKED)
#define BG_FIXED_CHECKED 1
#else
#define BG_FIXED_CHECKED 0
#endif

namespace bg {

namespace detail {

constexpr int32_t narrow(int64_t value, const char* operation) {
    if constexpr (BG_FIXED_CHECKED != 0) {
        if (value > std::numeric_limits<int32_t>::max() || value < std::numeric_limits<int32_t>::min())
            throw std::overflow_error(operation);
    }
    return static_cast<int32_t>(value);
}

} // namespace detail

/// floor(sqrt(v)), bit by bit. Exact and deterministic on every platform.
constexpr uint64_t isqrt64(uint64_t v) {
    uint64_t result = 0;
    uint64_t bit = uint64_t{1} << 62;
    while (bit > v) bit >>= 2;
    while (bit != 0) {
        if (v >= result + bit) {
            v -= result + bit;
            result = (result >> 1) + bit;
        } else {
            result >>= 1;
        }
        bit >>= 2;
    }
    return result;
}

/// Signed fixed point in an int32 with `Frac` fractional bits. Fixed<12> is 20.12:
/// range about +-524288, resolution 1/4096. No implicit conversion from or to floating point.
/// Multiplication rounds toward negative infinity, division toward zero.
template <int Frac>
struct Fixed {
    static_assert(Frac >= 2 && Frac <= 24, "Fixed needs 2..24 fractional bits");
    static constexpr int fracBits = Frac;
    static constexpr int64_t one = int64_t{1} << Frac;

    int32_t raw = 0;

    constexpr Fixed() = default;
    constexpr explicit Fixed(int value) : raw(detail::narrow(int64_t{value} * one, "Fixed(int) overflow")) {}

    static constexpr Fixed fromRaw(int32_t r) {
        Fixed f;
        f.raw = r;
        return f;
    }

    /// num/den, computed in integers (use for constants like "220 px/s at 60 ticks/s").
    static constexpr Fixed ratio(int64_t num, int64_t den) {
        return fromRaw(detail::narrow(num * one / den, "Fixed::ratio overflow"));
    }

    constexpr Fixed operator-() const { return fromRaw(detail::narrow(-int64_t{raw}, "Fixed negate overflow")); }

    constexpr Fixed& operator+=(Fixed o) {
        raw = detail::narrow(int64_t{raw} + o.raw, "Fixed + overflow");
        return *this;
    }
    constexpr Fixed& operator-=(Fixed o) {
        raw = detail::narrow(int64_t{raw} - o.raw, "Fixed - overflow");
        return *this;
    }

    friend constexpr Fixed operator+(Fixed a, Fixed b) { return a += b; }
    friend constexpr Fixed operator-(Fixed a, Fixed b) { return a -= b; }

    friend constexpr Fixed operator*(Fixed a, Fixed b) {
        return fromRaw(detail::narrow((int64_t{a.raw} * b.raw) >> Frac, "Fixed * overflow"));
    }
    friend constexpr Fixed operator/(Fixed a, Fixed b) {
        if (b.raw == 0) throw std::domain_error("Fixed division by zero");
        return fromRaw(detail::narrow(int64_t{a.raw} * one / b.raw, "Fixed / overflow"));
    }
    friend constexpr Fixed operator*(Fixed a, int b) { return fromRaw(detail::narrow(int64_t{a.raw} * b, "Fixed * int overflow")); }
    friend constexpr Fixed operator/(Fixed a, int b) {
        if (b == 0) throw std::domain_error("Fixed division by zero");
        return fromRaw(a.raw / b);
    }

    friend constexpr auto operator<=>(Fixed, Fixed) = default;
    friend constexpr bool operator==(Fixed, Fixed) = default;
};

/// Wider companion for products of two world-scale values (squared lengths and distances).
/// 960 * 960 already overflows 20.12, so these live in an int64 with the same fractional bits.
template <int Frac>
struct FixedWide {
    int64_t raw = 0;

    static constexpr FixedWide fromRaw(int64_t r) {
        FixedWide w;
        w.raw = r;
        return w;
    }

    friend constexpr FixedWide operator+(FixedWide a, FixedWide b) { return fromRaw(a.raw + b.raw); }
    friend constexpr FixedWide operator-(FixedWide a, FixedWide b) { return fromRaw(a.raw - b.raw); }
    friend constexpr auto operator<=>(FixedWide, FixedWide) = default;
    friend constexpr bool operator==(FixedWide, FixedWide) = default;
};

using Fixed12 = Fixed<12>;

/// Every operation simulation code needs beyond + - * / and comparisons.
template <class S>
struct ScalarOps;

template <>
struct ScalarOps<float> {
    using Wide = float;

    static constexpr float fromInt(int v) { return static_cast<float>(v); }
    static constexpr float ratio(int64_t num, int64_t den) { return static_cast<float>(num) / static_cast<float>(den); }
    static constexpr float divInt(float a, int b) { return a / static_cast<float>(b); }
    static constexpr float mulInt(float a, int b) { return a * static_cast<float>(b); }
    static constexpr Wide mulWide(float a, float b) { return a * b; }
    static constexpr Wide wideFromInt(int v) { return static_cast<float>(v); }
    static float sqrtWide(Wide w) { return w > 0.0f ? std::sqrt(w) : 0.0f; }
    static constexpr bool isZero(float v) { return v == 0.0f; }

    /// [0, 1) from 24 random bits.
    static constexpr float unit24(uint32_t bits24) { return static_cast<float>(bits24) * (1.0f / 16777216.0f); }

    /// Positions live on a quarter-pixel grid: exactly what snapshots carry.
    static float snapQuarter(float v) { return std::round(v * 4.0f) * 0.25f; }
    static uint16_t toQuarter(float v) { return static_cast<uint16_t>(std::clamp(std::lround(v * 4.0f), 0L, 65535L)); }
    static constexpr float fromQuarter(uint16_t q) { return static_cast<float>(q) * 0.25f; }

    static uint32_t bits(float v) { return std::bit_cast<uint32_t>(v); }
    static int floorToInt(float v) { return static_cast<int>(std::floor(v)); }
    static constexpr float pi() { return 3.14159265358979f; }
    static float sin(float radians) { return std::sin(radians); }
    static float cos(float radians) { return std::cos(radians); }
    static float atan2(float y, float x) { return std::atan2(y, x); }
    static constexpr float toFloat(float v) { return v; }
};

namespace detail {
// Trigonometry in Q28 (radians * 2^28) with int64 arithmetic only: deterministic everywhere.
inline constexpr int64_t Q28 = int64_t{1} << 28;
inline constexpr int64_t PiQ28 = 843314857;
inline constexpr int64_t TwoPiQ28 = 1686629713;
inline constexpr int64_t HalfPiQ28 = 421657428;

/// sin(x) for any x: reduce to [-pi, pi], fold to [-pi/2, pi/2], then a 9th-order Taylor
/// series in Horner form (truncation error < 4e-6 at the ends of the range).
constexpr int64_t sinQ28(int64_t x) {
    x %= TwoPiQ28;
    if (x > PiQ28) x -= TwoPiQ28;
    if (x < -PiQ28) x += TwoPiQ28;
    if (x > HalfPiQ28) x = PiQ28 - x;
    if (x < -HalfPiQ28) x = -PiQ28 - x;
    const int64_t x2 = (x * x) >> 28;
    int64_t t = Q28 - x2 / 72;
    t = Q28 - ((x2 * t) >> 28) / 42;
    t = Q28 - ((x2 * t) >> 28) / 20;
    t = Q28 - ((x2 * t) >> 28) / 6;
    return (x * t) >> 28;
}

/// atan(t) for t in [0, 1] (Abramowitz & Stegun 4.4.49, error < 1e-5 rad).
constexpr int64_t atanUnitQ28(int64_t t) {
    const int64_t t2 = (t * t) >> 28;
    int64_t p = 5592880;
    p = -22852716 + ((t2 * p) >> 28);
    p = 48356231 + ((t2 * p) >> 28);
    p = -88664097 + ((t2 * p) >> 28);
    p = 268399486 + ((t2 * p) >> 28);
    return (t * p) >> 28;
}

/// atan2(y, x) in Q28 for any raw inputs of the same scale; atan2(0, 0) is 0.
constexpr int64_t atan2Q28(int64_t y, int64_t x) {
    if (x == 0 && y == 0) return 0;
    const int64_t ax = x < 0 ? -x : x, ay = y < 0 ? -y : y;
    int64_t a = ay <= ax ? atanUnitQ28((ay << 28) / ax) : HalfPiQ28 - atanUnitQ28((ax << 28) / ay);
    if (x < 0) a = PiQ28 - a;
    return y < 0 ? -a : a;
}
} // namespace detail

template <int F>
struct ScalarOps<Fixed<F>> {
    using S = Fixed<F>;
    using Wide = FixedWide<F>;
    static constexpr int quarterShift = F - 2;

    static constexpr S fromInt(int v) { return S(v); }
    static constexpr S ratio(int64_t num, int64_t den) { return S::ratio(num, den); }
    static constexpr S divInt(S a, int b) { return a / b; }
    static constexpr S mulInt(S a, int b) { return a * b; }
    static constexpr Wide mulWide(S a, S b) { return Wide::fromRaw((int64_t{a.raw} * b.raw) >> F); }
    static constexpr Wide wideFromInt(int v) { return Wide::fromRaw(int64_t{v} << F); }
    static constexpr bool isZero(S v) { return v.raw == 0; }

    static constexpr S sqrtWide(Wide w) {
        if (w.raw <= 0) return S{};
        // sqrt(raw / 2^F) * 2^F == sqrt(raw * 2^F)
        auto root = isqrt64(static_cast<uint64_t>(w.raw) << F);
        return S::fromRaw(detail::narrow(static_cast<int64_t>(root), "Fixed sqrt overflow"));
    }

    static constexpr S unit24(uint32_t bits24) { return S::fromRaw(static_cast<int32_t>(bits24 >> (24 - F))); }

    static constexpr S snapQuarter(S v) {
        if constexpr (quarterShift == 0) {
            return v;
        } else {
            const int32_t half = int32_t{1} << (quarterShift - 1);
            return S::fromRaw(((v.raw + half) >> quarterShift) << quarterShift);
        }
    }

    static constexpr uint16_t toQuarter(S v) {
        int32_t q = v.raw;
        if constexpr (quarterShift > 0) q = (v.raw + (int32_t{1} << (quarterShift - 1))) >> quarterShift;
        return static_cast<uint16_t>(std::clamp(q, 0, 65535));
    }
    static constexpr S fromQuarter(uint16_t q) { return S::fromRaw(static_cast<int32_t>(q) << quarterShift); }

    static constexpr uint32_t bits(S v) { return static_cast<uint32_t>(v.raw); }

    /// Largest integer <= v.
    static constexpr int floorToInt(S v) { return v.raw >> F; }

    // Angles are radians in S.
    static constexpr S pi() { return S::fromRaw(static_cast<int32_t>(detail::PiQ28 >> (28 - F))); }
    static constexpr S sin(S radians) { return fromQ28(detail::sinQ28(int64_t{radians.raw} << (28 - F))); }
    static constexpr S cos(S radians) { return fromQ28(detail::sinQ28((int64_t{radians.raw} << (28 - F)) + detail::HalfPiQ28)); }
    static constexpr S atan2(S y, S x) { return fromQ28(detail::atan2Q28(y.raw, x.raw)); }

    /// Presentation only (rendering, interpolation). Never feed the result back into the simulation.
    static constexpr float toFloat(S v) { return static_cast<float>(v.raw) / static_cast<float>(S::one); }

private:
    static constexpr S fromQ28(int64_t q) {
        constexpr int shift = 28 - F;
        return S::fromRaw(static_cast<int32_t>((q + (int64_t{1} << (shift - 1))) >> shift)); // rounded
    }
};

template <class S>
concept SimScalar = requires { typename ScalarOps<S>::Wide; };

} // namespace bg
