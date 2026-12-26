#pragma once
#include <algorithm>
#include <cstdint>
#include <span>
#include <vector>

namespace bg {

/// Converts ledger time into fixed simulation ticks. A pure function of the times it is
/// given, so a replay produces exactly the same tick sequence.
class FixedTicker {
public:
    explicit FixedTicker(int ticksPerSecond, int maxCatchUp = 8) : ticksPerSecond_(ticksPerSecond), maxCatchUp_(maxCatchUp) {}

    int ticksPerSecond() const { return ticksPerSecond_; }

    /// The last tick handed out by next() (0 before the first).
    int currentTick() const { return static_cast<int>(executed_); }

    /// How many ticks are due at `now`. Skips ahead instead of spiralling after a long stall.
    int due(uint32_t now) {
        if (!started_) {
            started_ = true;
            origin_ = now;
        }
        const int64_t target = int64_t{now - origin_} * ticksPerSecond_ / 1000;
        int64_t pending = target - executed_;
        if (pending > maxCatchUp_) {
            executed_ = target - maxCatchUp_;
            pending = maxCatchUp_;
        }
        return static_cast<int>(std::max<int64_t>(0, pending));
    }

    int next() { return static_cast<int>(++executed_); }

private:
    int ticksPerSecond_;
    int maxCatchUp_;
    bool started_ = false;
    uint32_t origin_ = 0;
    int64_t executed_ = 0;
};

/// A typed per-tick buffer of simulation events (facts the simulation produced).
/// clear() keeps the capacity, so steady state does not allocate.
template <class T>
class EventStream {
public:
    EventStream() { items_.reserve(16); }
    void emit(const T& e) { items_.push_back(e); }
    std::span<const T> all() const { return items_; }
    void clear() { items_.clear(); }

private:
    std::vector<T> items_;
};

/// FNV-1a over simulation state, for checking that two runs ended identically.
class StateHasher {
public:
    void add(uint32_t v) {
        for (int i = 0; i < 4; i++) {
            hash_ ^= static_cast<uint8_t>(v >> (i * 8));
            hash_ *= 1099511628211ULL;
        }
    }
    void add(int32_t v) { add(static_cast<uint32_t>(v)); }
    void add(bool v) { add(static_cast<uint32_t>(v ? 1 : 0)); }
    uint64_t value() const { return hash_; }

private:
    uint64_t hash_ = 14695981039346656037ULL;
};

} // namespace bg
