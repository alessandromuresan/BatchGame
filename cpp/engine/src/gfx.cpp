#include "bg/gfx.hpp"

#include <algorithm>
#include <numbers>

namespace bg::gfx {

Vec3f Lighting::display(Vec3f radiance) const {
    auto curve = [this](float x) {
        x *= exposure;
        const float mapped = std::clamp((x * (2.51f * x + 0.03f)) / (x * (2.43f * x + 0.59f) + 0.14f), 0.0f, 1.0f);
        return std::pow(mapped, 1.0f / 2.2f);
    };
    return {curve(radiance.x), curve(radiance.y), curve(radiance.z)};
}

Mat4 Mat4::identity() {
    Mat4 r;
    r.m[0] = r.m[5] = r.m[10] = r.m[15] = 1;
    return r;
}

Mat4 Mat4::translation(Vec3f t) {
    Mat4 r = identity();
    r.m[12] = t.x;
    r.m[13] = t.y;
    r.m[14] = t.z;
    return r;
}

Mat4 Mat4::scaling(Vec3f s) {
    Mat4 r;
    r.m[0] = s.x;
    r.m[5] = s.y;
    r.m[10] = s.z;
    r.m[15] = 1;
    return r;
}

Mat4 Mat4::rotationY(float radians) {
    const float c = std::cos(radians), s = std::sin(radians);
    Mat4 r = identity();
    r.m[0] = c;   // (0,0)
    r.m[2] = -s;  // (2,0)
    r.m[8] = s;   // (0,2)
    r.m[10] = c;  // (2,2)
    return r;
}

Mat4 Mat4::rotationX(float radians) {
    const float c = std::cos(radians), s = std::sin(radians);
    Mat4 r = identity();
    r.m[5] = c;   // (1,1)
    r.m[6] = s;   // (2,1)
    r.m[9] = -s;  // (1,2)
    r.m[10] = c;  // (2,2)
    return r;
}

Mat4 Mat4::rotationZ(float radians) {
    const float c = std::cos(radians), s = std::sin(radians);
    Mat4 r = identity();
    r.m[0] = c;  // (0,0)
    r.m[1] = s;  // (1,0)
    r.m[4] = -s; // (0,1)
    r.m[5] = c;  // (1,1)
    return r;
}

Mat4 Mat4::lookAt(Vec3f eye, Vec3f target, Vec3f up) {
    const Vec3f f = normalize(target - eye);
    const Vec3f s = normalize(cross(f, up));
    const Vec3f u = cross(s, f);
    Mat4 r = identity();
    r.m[0] = s.x;  r.m[4] = s.y;  r.m[8] = s.z;
    r.m[1] = u.x;  r.m[5] = u.y;  r.m[9] = u.z;
    r.m[2] = -f.x; r.m[6] = -f.y; r.m[10] = -f.z;
    r.m[12] = -dot(s, eye);
    r.m[13] = -dot(u, eye);
    r.m[14] = dot(f, eye);
    return r;
}

Mat4 Mat4::orthographic(float left, float right, float bottom, float top, float nearZ, float farZ) {
    Mat4 r = identity();
    r.m[0] = 2 / (right - left);
    r.m[5] = 2 / (top - bottom);
    r.m[10] = -2 / (farZ - nearZ);
    r.m[12] = -(right + left) / (right - left);
    r.m[13] = -(top + bottom) / (top - bottom);
    r.m[14] = -(farZ + nearZ) / (farZ - nearZ);
    return r;
}

Mat4 Mat4::perspective(float fovY, float aspect, float nearZ, float farZ) {
    const float f = 1.0f / std::tan(fovY / 2);
    Mat4 r;
    r.m[0] = f / aspect;
    r.m[5] = f;
    r.m[10] = (farZ + nearZ) / (nearZ - farZ);
    r.m[11] = -1;
    r.m[14] = 2 * farZ * nearZ / (nearZ - farZ);
    return r;
}

Vec4f Mat4::transform(Vec4f v) const {
    return {at(0, 0) * v.x + at(0, 1) * v.y + at(0, 2) * v.z + at(0, 3) * v.w,
            at(1, 0) * v.x + at(1, 1) * v.y + at(1, 2) * v.z + at(1, 3) * v.w,
            at(2, 0) * v.x + at(2, 1) * v.y + at(2, 2) * v.z + at(2, 3) * v.w,
            at(3, 0) * v.x + at(3, 1) * v.y + at(3, 2) * v.z + at(3, 3) * v.w};
}

Mat4 operator*(const Mat4& a, const Mat4& b) {
    Mat4 r;
    for (int c = 0; c < 4; c++)
        for (int row = 0; row < 4; row++) {
            float sum = 0;
            for (int k = 0; k < 4; k++) sum += a.at(row, k) * b.at(k, c);
            r.m[static_cast<size_t>(c * 4 + row)] = sum;
        }
    return r;
}

std::optional<Vec3f> Ray::intersectPlaneY(float height) const {
    if (std::abs(direction.y) < 1e-6f) return std::nullopt;
    const float t = (height - origin.y) / direction.y;
    if (t < 0) return std::nullopt;
    return origin + direction * t;
}

Mat4 Camera::view() const { return Mat4::lookAt(eye, target, up); }

Mat4 Camera::projection(float aspect) const {
    if (!orthographic) return Mat4::perspective(fovY, aspect, nearZ, farZ);
    const float halfWidth = halfHeight * aspect;
    return Mat4::orthographic(-halfWidth, halfWidth, -halfHeight, halfHeight, nearZ, farZ);
}

std::optional<ScreenPoint> Camera::worldToScreen(Vec3f world, int width, int height) const {
    const float aspect = static_cast<float>(width) / static_cast<float>(height);
    const Vec4f clip = (projection(aspect) * view()).transform({world.x, world.y, world.z, 1});
    if (clip.w <= 0) return std::nullopt;
    const float ndcX = clip.x / clip.w, ndcY = clip.y / clip.w;
    return ScreenPoint{(ndcX + 1) * 0.5f * static_cast<float>(width), (1 - ndcY) * 0.5f * static_cast<float>(height)};
}

Ray Camera::screenRay(float x, float y, int width, int height) const {
    const float aspect = static_cast<float>(width) / static_cast<float>(height);
    const float ndcX = 2 * x / static_cast<float>(width) - 1;
    const float ndcY = 1 - 2 * y / static_cast<float>(height);
    const Vec3f f = normalize(target - eye);
    const Vec3f s = normalize(cross(f, up));
    const Vec3f u = cross(s, f);

    if (orthographic) return {eye + s * (ndcX * halfHeight * aspect) + u * (ndcY * halfHeight), f};
    const float t = std::tan(fovY / 2);
    return {eye, normalize(f + s * (ndcX * t * aspect) + u * (ndcY * t))};
}

Camera Camera::orthographicFit(Vec3f target, Vec3f towardEye, std::span<const Vec3f> points, float aspect, float margin) {
    Camera camera;
    camera.target = target;
    camera.eye = target + normalize(towardEye) * 3000.0f;
    camera.orthographic = true;
    camera.nearZ = 1;
    camera.farZ = 6000;

    const Vec3f f = normalize(target - camera.eye);
    const Vec3f s = normalize(cross(f, camera.up));
    const Vec3f u = cross(s, f);
    float halfWidth = 1, halfHeight = 1;
    for (Vec3f p : points) {
        const Vec3f d = p - target;
        halfWidth = std::max(halfWidth, std::abs(dot(d, s)));
        halfHeight = std::max(halfHeight, std::abs(dot(d, u)));
    }
    camera.halfHeight = std::max(halfHeight, halfWidth / aspect) * margin;
    return camera;
}

namespace meshes {

namespace {
uint32_t index(const MeshData& d) { return static_cast<uint32_t>(d.vertices.size()); }
constexpr float Tau = 2 * std::numbers::pi_v<float>;
} // namespace

MeshData box() {
    MeshData d;
    auto face = [&d](Vec3f normal, Vec3f u, Vec3f v) {
        const uint32_t base = index(d);
        for (auto [a, b] : {std::pair{-1.0f, -1.0f}, {1.0f, -1.0f}, {1.0f, 1.0f}, {-1.0f, 1.0f}})
            d.vertices.push_back({normal * 0.5f + u * (0.5f * a) + v * (0.5f * b), normal});
        d.indices.insert(d.indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
    };
    // u x v == normal, so every face winds counter-clockwise seen from outside.
    face({1, 0, 0}, {0, 0, -1}, {0, 1, 0});
    face({-1, 0, 0}, {0, 0, 1}, {0, 1, 0});
    face({0, 1, 0}, {1, 0, 0}, {0, 0, -1});
    face({0, -1, 0}, {1, 0, 0}, {0, 0, 1});
    face({0, 0, 1}, {1, 0, 0}, {0, 1, 0});
    face({0, 0, -1}, {-1, 0, 0}, {0, 1, 0});
    return d;
}

MeshData cylinder(int segments) {
    MeshData d;
    const auto n = static_cast<uint32_t>(segments);

    // Side: a ring at the bottom and one at the top, with outward normals.
    const uint32_t side = index(d);
    for (uint32_t i = 0; i <= n; i++) {
        const float a = Tau * static_cast<float>(i) / static_cast<float>(n);
        const Vec3f radial{std::cos(a), 0, std::sin(a)};
        d.vertices.push_back({radial, radial});
        d.vertices.push_back({radial + Vec3f{0, 1, 0}, radial});
    }
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t b = side + i * 2;
        d.indices.insert(d.indices.end(), {b, b + 1, b + 2, b + 1, b + 3, b + 2});
    }

    // Caps.
    for (float y : {0.0f, 1.0f}) {
        const Vec3f normal{0, y > 0 ? 1.0f : -1.0f, 0};
        const uint32_t center = index(d);
        d.vertices.push_back({{0, y, 0}, normal});
        for (uint32_t i = 0; i <= n; i++) {
            const float a = Tau * static_cast<float>(i) / static_cast<float>(n);
            d.vertices.push_back({{std::cos(a), y, std::sin(a)}, normal});
        }
        for (uint32_t i = 0; i < n; i++) {
            if (y > 0) d.indices.insert(d.indices.end(), {center, center + 2 + i, center + 1 + i});
            else d.indices.insert(d.indices.end(), {center, center + 1 + i, center + 2 + i});
        }
    }
    return d;
}

MeshData sphere(int stacks, int slices) {
    MeshData d;
    const auto st = static_cast<uint32_t>(stacks), sl = static_cast<uint32_t>(slices);
    for (uint32_t i = 0; i <= st; i++) {
        const float phi = std::numbers::pi_v<float> * static_cast<float>(i) / static_cast<float>(st);
        for (uint32_t j = 0; j <= sl; j++) {
            const float theta = Tau * static_cast<float>(j) / static_cast<float>(sl);
            const Vec3f p{std::sin(phi) * std::cos(theta), std::cos(phi), std::sin(phi) * std::sin(theta)};
            d.vertices.push_back({p, p});
        }
    }
    for (uint32_t i = 0; i < st; i++)
        for (uint32_t j = 0; j < sl; j++) {
            const uint32_t a = i * (sl + 1) + j, b = a + sl + 1;
            d.indices.insert(d.indices.end(), {a, a + 1, b, a + 1, b + 1, b});
        }
    return d;
}

} // namespace meshes

} // namespace bg::gfx
