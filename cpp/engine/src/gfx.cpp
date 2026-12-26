#include "bg/gfx.hpp"

#include <algorithm>
#include <numbers>

namespace bg::gfx {

namespace {
// The colour spaces (UE's TonemapCommon / ACES): linear sRGB (D65) to AP1 (D60) and back.
constexpr float SrgbToAp1[9] = {0.61319f, 0.33951f, 0.04737f, 0.07021f, 0.91634f, 0.01345f, 0.02062f, 0.10957f, 0.86961f};
constexpr float Ap1ToSrgb[9] = {1.70505f, -0.62179f, -0.08326f, -0.13026f, 1.14080f, -0.01055f, -0.02400f, -0.12897f, 1.15297f};
constexpr Vec3f Ap1Luma{0.2722287f, 0.6740818f, 0.0536895f};

Vec3f apply(const float (&m)[9], Vec3f v) {
    return {m[0] * v.x + m[1] * v.y + m[2] * v.z, m[3] * v.x + m[4] * v.y + m[5] * v.z, m[6] * v.x + m[7] * v.y + m[8] * v.z};
}
Vec3f lerp(float a, Vec3f b, float t) { return {a + (b.x - a) * t, a + (b.y - a) * t, a + (b.z - a) * t}; }

float filmicChannel(float x) {
    constexpr float Slope = 0.88f, Toe = 0.55f, Shoulder = 0.26f, BlackClip = 0, WhiteClip = 0.04f;
    constexpr float ToeScale = 1 + BlackClip - Toe, ShoulderScale = 1 + WhiteClip - Shoulder;
    const float bt = (0.18f + BlackClip) / ToeScale - 1;
    const float toeMatch = std::log10(0.18f) - 0.5f * std::log((1 + bt) / (1 - bt)) * (ToeScale / Slope);
    const float straightMatch = (1 - Toe) / Slope - toeMatch;
    const float shoulderMatch = Shoulder / Slope - straightMatch;
    const float l = std::log10(std::max(x, 1e-10f));
    const float straight = Slope * (l + straightMatch);
    const float toe = l < toeMatch ? -BlackClip + 2 * ToeScale / (1 + std::exp(-2 * Slope / ToeScale * (l - toeMatch))) : straight;
    const float shoulder = l > shoulderMatch ? 1 + WhiteClip - 2 * ShoulderScale / (1 + std::exp(2 * Slope / ShoulderScale * (l - shoulderMatch))) : straight;
    float t = std::clamp((l - toeMatch) / (shoulderMatch - toeMatch), 0.0f, 1.0f);
    if (shoulderMatch < toeMatch) t = 1 - t;
    t = (3 - 2 * t) * t * t;
    return toe + (shoulder - toe) * t;
}
} // namespace

Vec3f filmicToneCurve(Vec3f linear) {
    Vec3f c = apply(SrgbToAp1, linear);
    c = lerp(dot(c, Ap1Luma), c, 0.96f); // UE's RRT saturation
    c = {filmicChannel(c.x), filmicChannel(c.y), filmicChannel(c.z)};
    c = lerp(dot(c, Ap1Luma), c, 0.93f); // and its post-curve desaturation
    c = {std::max(c.x, 0.0f), std::max(c.y, 0.0f), std::max(c.z, 0.0f)};
    const Vec3f out = apply(Ap1ToSrgb, c);
    return {std::max(out.x, 0.0f), std::max(out.y, 0.0f), std::max(out.z, 0.0f)};
}

float encodeSrgb(float linear) {
    const float x = std::clamp(linear, 0.0f, 1.0f);
    return x <= 0.0031308f ? 12.92f * x : 1.055f * std::pow(x, 1 / 2.4f) - 0.055f;
}

Vec3f Lighting::display(Vec3f radiance) const {
    const Vec3f mapped = filmicToneCurve(radiance * exposure);
    return {encodeSrgb(mapped.x), encodeSrgb(mapped.y), encodeSrgb(mapped.z)};
}

float Lighting::emitted(float value) const {
    const float target = std::clamp(value, 0.0f, 0.96f);
    if (target <= 0) return 0;
    float lo = -6, hi = 3; // log10 of the radiance after exposure
    for (int i = 0; i < 40; i++) {
        const float mid = 0.5f * (lo + hi);
        (encodeSrgb(filmicToneCurve(Vec3f{1, 1, 1} * std::pow(10.0f, mid)).x) < target ? lo : hi) = mid;
    }
    return std::pow(10.0f, 0.5f * (lo + hi)) / std::max(exposure, 1e-6f);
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

MeshData box(int pieces) {
    MeshData d;
    auto face = [&d, pieces](Vec3f normal, Vec3f u, Vec3f v) {
        const uint32_t base = index(d);
        const auto n = static_cast<uint32_t>(pieces);
        auto at = [n](uint32_t i) { return static_cast<float>(i) / static_cast<float>(n) - 0.5f; };
        for (uint32_t j = 0; j <= n; j++)
            for (uint32_t i = 0; i <= n; i++) d.vertices.push_back({normal * 0.5f + u * at(i) + v * at(j), normal});
        for (uint32_t j = 0; j < n; j++)
            for (uint32_t i = 0; i < n; i++) {
                const uint32_t a = base + j * (n + 1) + i, above = a + n + 1;
                d.indices.insert(d.indices.end(), {a, a + 1, above + 1, a, above + 1, above});
            }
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
