#pragma once
// Character movement against the world: walk a distance, then push out of terrain and
// blockers (which makes characters slide along walls). Templated on the simulation scalar;
// shared by the server and by client prediction, so both move a hero identically.
#include <algorithm>

#include "andesite/world.hpp"
#include "bg/vec2.hpp"

namespace andesite {

template <bg::SimScalar S>
struct Motion {
    using O = bg::ScalarOps<S>;
    using V = bg::Vec2<S>;
    using Wide = typename O::Wide;

    static V toVec(Point p) { return {O::fromInt(p.x), O::fromInt(p.y)}; }
    static Point toPoint(V v) { return {O::floorToInt(v.x), O::floorToInt(v.y)}; }

    /// Positions travel (and are kept) in 1/16 world units, so a snapshot is exact.
    static int32_t toSixteenths(S v) { return O::floorToInt(O::mulInt(v, 16) + O::ratio(1, 2)); }
    static S fromSixteenths(int32_t q) { return O::ratio(q, 16); }
    static S snap(S v) { return fromSixteenths(toSixteenths(v)); }
    static V snap(V v) { return {snap(v.x), snap(v.y)}; }

    static S length(V v) { return O::sqrtWide(bg::lengthSquared(v)); }

    /// Moves `pos` by `delta` in steps no longer than half the radius, resolving collisions
    /// after each step.
    static void move(const Region& region, V& pos, V delta, int radius) {
        const S len = length(delta);
        const S maxStep = O::fromInt(std::max(1, radius / 2));
        int steps = 1;
        while (steps < 8 && len > O::mulInt(maxStep, steps)) steps++;
        const V step = {O::divInt(delta.x, steps), O::divInt(delta.y, steps)};
        for (int i = 0; i < steps; i++) {
            pos += step;
            resolve(region, pos, radius);
        }
    }

    /// Push a circle out of everything it overlaps (two passes settle corners).
    static void resolve(const Region& region, V& pos, int radius) {
        for (int pass = 0; pass < 2; pass++) {
            if (region.ring) pushInsideRing(region, pos, radius);
            else pushOutOfCells(region, pos, radius);
            region.forBlockersNear(toPoint(pos), radius + region.maxBlockerRadius,
                                   [&](const Circle& b) { pushOutOfCircle(pos, toVec(b.center), b.radius + radius); });
        }
        clampToBounds(region, pos, radius);
    }

    /// Push `pos` out of a circle around `center` of radius `minDistance` (no-op if outside).
    static bool pushOutOfCircle(V& pos, V center, int minDistance) {
        const V d = pos - center;
        const S r = O::fromInt(minDistance);
        const Wide d2 = bg::lengthSquared(d);
        if (!(d2 < O::mulWide(r, r))) return false;
        const S dist = O::sqrtWide(d2);
        if (O::isZero(dist)) {
            pos.x = center.x + r; // exactly on the centre: pick a fixed side
            return true;
        }
        pos = center + d * (r / dist);
        return true;
    }

private:
    static void pushInsideRing(const Region& region, V& pos, int radius) {
        const V c = toVec(region.ringCenter);
        const S limit = O::fromInt(region.ringRadius - radius);
        const V d = pos - c;
        const Wide d2 = bg::lengthSquared(d);
        if (!(O::mulWide(limit, limit) < d2)) return;
        const S dist = O::sqrtWide(d2);
        pos = c + d * (limit / dist);
    }

    static void pushOutOfCells(const Region& region, V& pos, int radius) {
        const AreaLayout& l = region.layout;
        const int cs = l.cellSize;
        const Point p = toPoint(pos);
        const int x0 = std::max(0, (p.x - radius) / cs - (p.x - radius < 0 ? 1 : 0));
        const int y0 = std::max(0, (p.y - radius) / cs - (p.y - radius < 0 ? 1 : 0));
        const int x1 = std::min(l.grid.width - 1, (p.x + radius) / cs);
        const int y1 = std::min(l.grid.height - 1, (p.y + radius) / cs);
        const S r = O::fromInt(radius);
        for (int y = y0; y <= y1; y++) {
            for (int x = x0; x <= x1; x++) {
                if (l.grid.isOpen(x, y)) continue;
                const S minX = O::fromInt(x * cs), maxX = O::fromInt((x + 1) * cs);
                const S minY = O::fromInt(y * cs), maxY = O::fromInt((y + 1) * cs);
                const V closest{std::clamp(pos.x, minX, maxX), std::clamp(pos.y, minY, maxY)};
                const V d = pos - closest;
                const Wide d2 = bg::lengthSquared(d);
                if (!(d2 < O::mulWide(r, r))) continue;
                const S dist = O::sqrtWide(d2);
                if (!O::isZero(dist)) {
                    pos = closest + d * (r / dist);
                    continue;
                }
                // Centre inside the cell: leave by the nearest face.
                const S toMinX = pos.x - minX, toMaxX = maxX - pos.x, toMinY = pos.y - minY, toMaxY = maxY - pos.y;
                const S best = std::min({toMinX, toMaxX, toMinY, toMaxY});
                if (best == toMinX) pos.x = minX - r;
                else if (best == toMaxX) pos.x = maxX + r;
                else if (best == toMinY) pos.y = minY - r;
                else pos.y = maxY + r;
            }
        }
    }

    static void clampToBounds(const Region& region, V& pos, int radius) {
        pos.x = std::clamp(pos.x, O::fromInt(radius), O::fromInt(region.width - radius));
        pos.y = std::clamp(pos.y, O::fromInt(radius), O::fromInt(region.height - radius));
    }
};

/// Angles are radians in S, kept in (-pi, pi].
template <bg::SimScalar S>
S wrapAngle(S a) {
    using O = bg::ScalarOps<S>;
    const S pi = O::pi(), twoPi = O::mulInt(O::pi(), 2);
    while (a > pi) a = a - twoPi;
    while (a < -pi || a == -pi) a = a + twoPi;
    return a;
}

/// Turns `from` toward `to` by at most `maxStep`.
template <bg::SimScalar S>
S turnToward(S from, S to, S maxStep) {
    const S diff = wrapAngle<S>(to - from);
    if (diff > maxStep) return wrapAngle<S>(from + maxStep);
    if (diff < -maxStep) return wrapAngle<S>(from - maxStep);
    return to;
}

} // namespace andesite
