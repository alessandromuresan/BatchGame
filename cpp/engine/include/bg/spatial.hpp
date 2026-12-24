#pragma once
// A uniform bucket grid for "who is near this point" queries over many moving entities.
// Rebuild it each tick (clear + insert); queries return ids in ascending order, so callers
// iterate them in the same order on every machine.
#include <algorithm>
#include <vector>

#include "bg/fixed.hpp"
#include "bg/vec2.hpp"

namespace bg {

template <SimScalar S>
class SpatialGrid {
public:
    using O = ScalarOps<S>;

    /// Covers [0, width) x [0, height) world units; points outside go to the edge buckets.
    SpatialGrid(int width, int height, int cellSize)
        : cellSize_(cellSize), columns_(std::max(1, (width + cellSize - 1) / cellSize)), rows_(std::max(1, (height + cellSize - 1) / cellSize)),
          buckets_(static_cast<size_t>(columns_) * static_cast<size_t>(rows_)) {}

    void clear() {
        for (auto& b : buckets_) b.clear(); // keeps capacity
    }

    void insert(int id, Vec2<S> position) { buckets_[bucket(column(position.x), row(position.y))].push_back(id); }

    /// Every id within the square around `center` that encloses `radius` (filter by exact
    /// distance yourself). `out` is cleared, then filled in ascending id order.
    void query(Vec2<S> center, S radius, std::vector<int>& out) const {
        out.clear();
        const int c0 = column(center.x - radius), c1 = column(center.x + radius);
        const int r0 = row(center.y - radius), r1 = row(center.y + radius);
        for (int r = r0; r <= r1; r++)
            for (int c = c0; c <= c1; c++) {
                const auto& b = buckets_[bucket(c, r)];
                out.insert(out.end(), b.begin(), b.end());
            }
        std::sort(out.begin(), out.end());
    }

private:
    int column(S x) const { return std::clamp(O::floorToInt(x) / cellSize_, 0, columns_ - 1); }
    int row(S y) const { return std::clamp(O::floorToInt(y) / cellSize_, 0, rows_ - 1); }
    size_t bucket(int c, int r) const { return static_cast<size_t>(r) * static_cast<size_t>(columns_) + static_cast<size_t>(c); }

    int cellSize_;
    int columns_;
    int rows_;
    std::vector<std::vector<int>> buckets_;
};

} // namespace bg
