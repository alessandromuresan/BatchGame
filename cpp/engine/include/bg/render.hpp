#pragma once
// Presentation interfaces. Floating point is fine here: nothing in presentation feeds back
// into the simulation.
#include <algorithm>
#include <cstdint>
#include <span>

#include "bg/gfx.hpp"

namespace bg {

struct Color {
    uint8_t r = 0;
    uint8_t g = 0;
    uint8_t b = 0;
    uint8_t a = 255;

    Color scale(float factor) const {
        auto channel = [factor](uint8_t c) { return static_cast<uint8_t>(std::clamp(static_cast<float>(c) * factor, 0.0f, 255.0f)); };
        return {channel(r), channel(g), channel(b), a};
    }
};

using MeshId = uint32_t;
using TextureId = uint32_t;

/// A 3D renderer with a 2D overlay. Per frame: beginFrame (clears, sets the camera), any number
/// of drawMesh calls (depth-tested, lit by one directional light), any overlay calls (screen
/// pixels, drawn on top in submission order), endFrame (presents).
class IRenderer {
public:
    virtual ~IRenderer() = default;

    virtual int width() const = 0;
    virtual int height() const = 0;

    /// Upload once, draw many times.
    virtual MeshId uploadMesh(const gfx::MeshData& mesh) = 0;

    virtual void beginFrame(Color clear, const gfx::Camera& camera) = 0;
    /// `emissive` in [0, 1]: 0 = fully lit, 1 = flat colour that ignores the light.
    virtual void drawMesh(MeshId mesh, const gfx::Mat4& model, Color color, float emissive) = 0;
    /// Flat colour only where the mesh is hidden behind something already drawn (x-ray
    /// silhouettes). Draw it after the occluders.
    virtual void drawSilhouette(MeshId mesh, const gfx::Mat4& model, Color color) = 0;

    /// Skinned meshes: drawn with one matrix per joint (model space), times `model`. Vertex
    /// colours are multiplied by `tint`.
    virtual MeshId uploadSkinnedMesh(const gfx::SkinnedMeshData& mesh) = 0;
    virtual void drawSkinned(MeshId mesh, const gfx::Mat4& model, std::span<const gfx::Mat4> joints, Color tint, float emissive) = 0;
    virtual void drawSkinnedSilhouette(MeshId mesh, const gfx::Mat4& model, std::span<const gfx::Mat4> joints, Color color) = 0;

    /// Switches this frame's meshes to physically based lighting (call after beginFrame).
    /// Without it, meshes get the plain look: one fixed light, colours as given.
    virtual void setLighting(const gfx::Lighting& lighting) = 0;
    /// The surface of the mesh draws that follow, until the next call (beginFrame resets it to
    /// UE's default material). Only the lit look uses it.
    virtual void setSurface(const gfx::Surface& surface) { (void)surface; }
    /// A repeating texture for Surface::texture. 0 is never a valid id: a renderer that has none
    /// returns it, and surfaces stay plain.
    virtual uint32_t uploadSurfaceTexture(const gfx::Image& image) {
        (void)image;
        return 0;
    }

    virtual void fillRect(float x, float y, float width, float height, Color color) = 0;
    virtual void fillCircle(float centerX, float centerY, float radius, Color color) = 0;

    /// Overlay images (sampled nearest: pixel art stays crisp). 0 is never a valid id.
    virtual TextureId uploadTexture(const gfx::Image& image) = 0;
    /// Part of a texture (u, v in 0..1) on a screen rectangle, multiplied by `tint`; drawn in
    /// submission order with the other overlay calls.
    virtual void drawImage(TextureId texture, float x, float y, float width, float height, float u0, float v0, float u1, float v1, Color tint) = 0;

    virtual void endFrame() = 0;
};

/// Reads game state and draws it; never feeds anything back into the simulation.
class IGameView {
public:
    virtual ~IGameView() = default;
    virtual void render(IRenderer& renderer, uint32_t nowMs) = 0;
};

} // namespace bg
