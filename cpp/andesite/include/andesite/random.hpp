#pragma once
// The game's seeded random stream: integer-only (PCG32), so a seed produces exactly the same
// world and the same rolls on every machine and with any simulation scalar.
#include <cstdint>

#include "andesite/data.hpp"

namespace andesite {

class Random {
public:
    explicit Random(uint64_t seed = 0x853C49E6748FEA9BULL) { reseed(seed); }

    void reseed(uint64_t seed) {
        state_ = 0;
        next();
        state_ += seed;
        next();
    }

    uint64_t state() const { return state_; }

    uint32_t next() {
        const uint64_t old = state_;
        state_ = old * 6364136223846793005ULL + 1442695040888963407ULL;
        const auto xorshifted = static_cast<uint32_t>(((old >> 18u) ^ old) >> 27u);
        const auto rot = static_cast<uint32_t>(old >> 59u);
        return (xorshifted >> rot) | (xorshifted << ((32u - rot) & 31u));
    }

    /// Uniform integer in [lo, hi] (hi < lo returns lo).
    int range(int lo, int hi) {
        if (hi <= lo) return lo;
        const uint64_t span = static_cast<uint64_t>(static_cast<int64_t>(hi) - lo) + 1;
        return static_cast<int>(lo + static_cast<int64_t>((static_cast<uint64_t>(next()) * span) >> 32));
    }

    /// 24 random bits: a uniform fraction in [0, 1) as bits / 2^24.
    uint32_t frac24() { return next() >> 8; }

    /// True with probability p (0..1).
    bool chance(Num p) {
        if (p.num <= 0) return false;
        if (p.num >= p.den) return true;
        return static_cast<int64_t>(frac24()) * p.den < p.num * (int64_t{1} << 24);
    }

    /// True with probability percent / 100.
    bool percent(int percent) { return chance({percent, 100}); }

    /// A uniform pick in [0, total) for weighted tables, total in any decimal units.
    /// Returns the pick scaled by `scale` (so weights compare as integers).
    int64_t weightedPick(int64_t totalScaled) {
        if (totalScaled <= 0) return 0;
        return static_cast<int64_t>((static_cast<uint64_t>(next()) * static_cast<uint64_t>(totalScaled)) >> 32);
    }

private:
    uint64_t state_ = 0;
};

/// Mixes a world seed and an index into a region seed (stand-in for HashCombine).
constexpr uint32_t mixSeed(uint32_t a, uint32_t b) {
    uint64_t h = (uint64_t{a} << 32) ^ b;
    h ^= h >> 33;
    h *= 0xFF51AFD7ED558CCDULL;
    h ^= h >> 33;
    h *= 0xC4CEB9FE1A85EC53ULL;
    h ^= h >> 33;
    return static_cast<uint32_t>(h);
}

} // namespace andesite
