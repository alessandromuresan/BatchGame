#pragma once
// SDL2 window and input, plus an OpenGL 3.3 renderer, behind engine interfaces. SDL and
// OpenGL are only included in the .cpp files: callers see engine Key codes and IRenderer.
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "bg/ledger.hpp"
#include "bg/render.hpp"

struct SDL_Window;

namespace bg::sdl {

class GlRenderer;

class SdlPlatform final : public IEventProducer, public IRenderer {
public:
    /// paceToDisplay: endFrame() waits so frames come at the display refresh rate.
    SdlPlatform(const std::string& title, int width, int height, bool paceToDisplay = true);
    ~SdlPlatform() override;
    SdlPlatform(const SdlPlatform&) = delete;
    SdlPlatform& operator=(const SdlPlatform&) = delete;

    /// Save the next presented frame as a PNG (a debugging aid for the composition root).
    void requestScreenshot(std::string path) { screenshotPath_ = std::move(path); }

    /// Fullscreen at the desktop's resolution, or a window of the given size.
    void setFullscreen(bool fullscreen);
    bool fullscreen() const;
    void setWindowSize(int width, int height);
    /// Whether endFrame() paces frames to the display (the VSync setting).
    void setPacing(bool pace) { pace_ = pace; }
    void setTitle(const std::string& title);
    /// From the next frame on.
    void setRasterStyle(const gfx::RasterStyle& style);
    /// Window sizes that fit the display (for a resolution list), largest last.
    std::vector<std::pair<int, int>> windowSizes() const;

    // IEventProducer
    void poll(FrameEventBuffer& frame, uint32_t now) override;

    // IRenderer
    int width() const override { return width_; }
    int height() const override { return height_; }
    MeshId uploadMesh(const gfx::MeshData& mesh) override;
    void beginFrame(Color clear, const gfx::Camera& camera) override;
    void drawMesh(MeshId mesh, const gfx::Mat4& model, Color color, float emissive) override;
    void drawSilhouette(MeshId mesh, const gfx::Mat4& model, Color color) override;
    MeshId uploadSkinnedMesh(const gfx::SkinnedMeshData& mesh) override;
    void drawSkinned(MeshId mesh, const gfx::Mat4& model, std::span<const gfx::Mat4> joints, Color tint, float emissive) override;
    void drawSkinnedSilhouette(MeshId mesh, const gfx::Mat4& model, std::span<const gfx::Mat4> joints, Color color) override;
    void setLighting(const gfx::Lighting& lighting) override;
    void setSurface(const gfx::Surface& surface) override;
    uint32_t uploadSurfaceTexture(const gfx::Image& image) override;
    TextureId uploadTexture(const gfx::Image& image) override;
    void drawImage(TextureId texture, float x, float y, float width, float height, float u0, float v0, float u1, float v1, Color tint) override;
    void fillRect(float x, float y, float width, float height, Color color) override;
    void fillCircle(float centerX, float centerY, float radius, Color color) override;
    void endFrame() override;

private:
    void waitForNextFrame();

    int width_;
    int height_;
    SDL_Window* window_ = nullptr;
    void* glContext_ = nullptr; // SDL_GLContext
    std::unique_ptr<GlRenderer> gl_;
    std::optional<std::string> screenshotPath_;
    bool pace_;
    uint64_t frameTicks_ = 0;
    uint64_t nextFrame_ = 0;
};

} // namespace bg::sdl
