#pragma once
// OpenGL 3.3 core implementation of the drawing half of IRenderer. Internal to bg_platform_sdl:
// it knows nothing about SDL (functions come from a loader callback) and nothing outside this
// library knows about OpenGL.
#include <cstdint>
#include <memory>
#include <vector>

#include "bg/render.hpp"

namespace bg::sdl {

class GlRenderer {
public:
    using Loader = void* (*)(const char* name);

    explicit GlRenderer(Loader load);
    ~GlRenderer();
    GlRenderer(const GlRenderer&) = delete;
    GlRenderer& operator=(const GlRenderer&) = delete;

    MeshId uploadMesh(const gfx::MeshData& mesh);
    void beginFrame(int width, int height, Color clear, const gfx::Camera& camera);
    void drawMesh(MeshId mesh, const gfx::Mat4& model, Color color, float emissive);
    void drawSilhouette(MeshId mesh, const gfx::Mat4& model, Color color);
    MeshId uploadSkinnedMesh(const gfx::SkinnedMeshData& mesh);
    void drawSkinned(MeshId mesh, const gfx::Mat4& model, std::span<const gfx::Mat4> joints, Color tint, float emissive);
    void drawSkinnedSilhouette(MeshId mesh, const gfx::Mat4& model, std::span<const gfx::Mat4> joints, Color color);
    void setLighting(const gfx::Lighting& lighting);
    void setSurface(const gfx::Surface& surface);
    uint32_t uploadSurfaceTexture(const gfx::Image& image);
    void setRasterStyle(const gfx::RasterStyle& style);
    TextureId uploadTexture(const gfx::Image& image);
    void drawImage(TextureId texture, float x, float y, float width, float height, float u0, float v0, float u1, float v1, Color tint);
    void fillRect(float x, float y, float width, float height, Color color);
    void fillCircle(float centerX, float centerY, float radius, Color color);
    /// Renders the recorded frame (shadows, scene, bloom, composite) and the overlay. Call
    /// before swapping buffers.
    void finishFrame();
    /// The finished frame as top-down BGRA rows (call after finishFrame, before swapping).
    std::vector<uint8_t> readPixelsBgra() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace bg::sdl
