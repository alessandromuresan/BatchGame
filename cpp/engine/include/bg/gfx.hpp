#pragma once
// Presentation-side 3D math: vectors, matrices, cameras, procedural meshes. Floating point
// on purpose: nothing here feeds back into the simulation (which uses Vec2<S>/Vec3<S>).
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace bg::gfx {

struct Vec3f {
    float x = 0;
    float y = 0;
    float z = 0;

    friend constexpr Vec3f operator+(Vec3f a, Vec3f b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
    friend constexpr Vec3f operator-(Vec3f a, Vec3f b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
    friend constexpr Vec3f operator*(Vec3f a, float s) { return {a.x * s, a.y * s, a.z * s}; }
};

constexpr float dot(Vec3f a, Vec3f b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
constexpr Vec3f cross(Vec3f a, Vec3f b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline float length(Vec3f v) { return std::sqrt(dot(v, v)); }
inline Vec3f normalize(Vec3f v) {
    const float l = length(v);
    return l > 0 ? v * (1.0f / l) : Vec3f{};
}

struct Vec4f {
    float x = 0;
    float y = 0;
    float z = 0;
    float w = 0;
};

/// Column-major 4x4 matrix (OpenGL layout): element (row r, column c) is m[c * 4 + r].
struct Mat4 {
    std::array<float, 16> m{};

    static Mat4 identity();
    static Mat4 translation(Vec3f t);
    static Mat4 scaling(Vec3f s);
    /// Right-handed rotation about +Y: maps +X to (cos a, 0, -sin a).
    static Mat4 rotationY(float radians);
    /// Right-handed rotations about +X (maps +Y to (0, cos a, sin a)) and +Z (maps +X to (cos a, sin a, 0)).
    static Mat4 rotationX(float radians);
    static Mat4 rotationZ(float radians);
    static Mat4 lookAt(Vec3f eye, Vec3f target, Vec3f up);
    static Mat4 orthographic(float left, float right, float bottom, float top, float nearZ, float farZ);
    static Mat4 perspective(float fovY, float aspect, float nearZ, float farZ);

    float at(int row, int column) const { return m[static_cast<size_t>(column * 4 + row)]; }
    Vec4f transform(Vec4f v) const;
    friend Mat4 operator*(const Mat4& a, const Mat4& b);
};

struct Ray {
    Vec3f origin;
    Vec3f direction;
    /// Where the ray crosses the horizontal plane y = height (if it does, in front of the origin).
    std::optional<Vec3f> intersectPlaneY(float height) const;
};

struct ScreenPoint {
    float x = 0;
    float y = 0;
};

struct Camera {
    Vec3f eye{};
    Vec3f target{};
    Vec3f up{0, 1, 0};
    bool orthographic = true;
    float halfHeight = 100;  // orthographic: half the visible height in world units
    float fovY = 1.0f;       // perspective: vertical field of view in radians
    float nearZ = 1;
    float farZ = 10000;

    Mat4 view() const;
    Mat4 projection(float aspect) const;

    /// Pixel position of a world point in a width x height viewport (nullopt if behind the camera).
    std::optional<ScreenPoint> worldToScreen(Vec3f world, int width, int height) const;
    /// The ray through a pixel (for picking).
    Ray screenRay(float x, float y, int width, int height) const;

    /// An orthographic camera looking at `target` from direction `towardEye`, zoomed so every
    /// point in `points` is visible with some margin.
    static Camera orthographicFit(Vec3f target, Vec3f towardEye, std::span<const Vec3f> points, float aspect, float margin = 1.05f);
};

struct MeshVertex {
    Vec3f position;
    Vec3f normal;
};

struct MeshData {
    std::vector<MeshVertex> vertices;
    std::vector<uint32_t> indices; // triangles
};

/// A vertex rigidly bound to one joint (PS1-style skinning): the joint's matrix moves it.
struct SkinnedVertex {
    Vec3f position;
    Vec3f normal;
    uint8_t color[4] = {255, 255, 255, 255}; // sRGB-encoded
    uint8_t joint = 0;
    uint8_t pad[3] = {0, 0, 0};
};

struct SkinnedMeshData {
    std::vector<SkinnedVertex> vertices;
    std::vector<uint32_t> indices;
};

/// An RGBA8 image, rows top to bottom (overlay textures: fonts, icons).
struct Image {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> rgba;
};

struct PointLight {
    Vec3f position;
    Vec3f color{1, 1, 1}; // linear
    float intensity = 0;  // candela
    float radius = 1000;  // attenuation radius, world units
};

/// A scene lit the way UE lights it, roughly: Lambertian surfaces, a directional light and
/// inverse-square point lights (illuminance in lux, 100 world units to the metre), exponential
/// height fog, a fixed exposure and a filmic tone curve. Colours given to draw calls are the
/// surfaces' albedo (sRGB-encoded); emissive surfaces show their colour as it is.
struct Lighting {
    static constexpr int MaxPointLights = 32;
    Vec3f ambient{};           // lux from all around
    Vec3f sunDirection{0, 1, 0}; // toward the light
    Vec3f sunColor{};          // colour * lux
    Vec3f fogColor{};          // linear inscattered radiance
    float fogDensity = 0;      // as UE's FogDensity
    float fogHeightFalloff = 0.2f;
    float exposure = 1;
    float vignette = 0; // as UE's VignetteIntensity
    std::vector<PointLight> points; // the first MaxPointLights are used

    /// A linear radiance as the display shows it (exposure, tone curve, sRGB): clear colours.
    Vec3f display(Vec3f radiance) const;
};

/// Unit primitives; place them with a model matrix.
namespace meshes {
MeshData box();                                  // -0.5..0.5 on every axis
MeshData cylinder(int segments = 32);            // radius 1 around +Y, from y = 0 to y = 1, capped
MeshData sphere(int stacks = 12, int slices = 18); // radius 1, centred
} // namespace meshes

} // namespace bg::gfx
