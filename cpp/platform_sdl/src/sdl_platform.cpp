#include "bg/sdl/sdl_platform.hpp"

#include <stdexcept>
#include <vector>

#define SDL_MAIN_HANDLED
#include <SDL.h>

#include "bg/input.hpp"
#include "gl_renderer.hpp"

namespace bg::sdl {

void writePngBgra(const std::string& path, const std::vector<uint8_t>& bgra, int width, int height); // png_writer.cpp

namespace {

std::runtime_error sdlError(const char* what) { return std::runtime_error(std::string(what) + " failed: " + SDL_GetError()); }

Key mapScancode(SDL_Scancode scancode) {
    const int s = static_cast<int>(scancode);
    if (s >= SDL_SCANCODE_A && s <= SDL_SCANCODE_Z) return static_cast<Key>(static_cast<int>(Key::A) + (s - SDL_SCANCODE_A));
    if (s >= SDL_SCANCODE_1 && s <= SDL_SCANCODE_9) return static_cast<Key>(static_cast<int>(Key::D1) + (s - SDL_SCANCODE_1));
    if (s >= SDL_SCANCODE_F1 && s <= SDL_SCANCODE_F12) return static_cast<Key>(static_cast<int>(Key::F1) + (s - SDL_SCANCODE_F1));
    switch (scancode) {
    case SDL_SCANCODE_0: return Key::D0;
    case SDL_SCANCODE_RETURN: return Key::Enter;
    case SDL_SCANCODE_ESCAPE: return Key::Escape;
    case SDL_SCANCODE_BACKSPACE: return Key::Backspace;
    case SDL_SCANCODE_TAB: return Key::Tab;
    case SDL_SCANCODE_SPACE: return Key::Space;
    case SDL_SCANCODE_RIGHT: return Key::Right;
    case SDL_SCANCODE_LEFT: return Key::Left;
    case SDL_SCANCODE_DOWN: return Key::Down;
    case SDL_SCANCODE_UP: return Key::Up;
    case SDL_SCANCODE_LCTRL: return Key::LeftControl;
    case SDL_SCANCODE_LSHIFT: return Key::LeftShift;
    case SDL_SCANCODE_RCTRL: return Key::RightControl;
    case SDL_SCANCODE_RSHIFT: return Key::RightShift;
    default: return Key::None;
    }
}

Key mapMouseButton(uint8_t button) {
    switch (button) {
    case SDL_BUTTON_LEFT: return Key::MouseLeft;
    case SDL_BUTTON_MIDDLE: return Key::MouseMiddle;
    case SDL_BUTTON_RIGHT: return Key::MouseRight;
    default: return Key::None;
    }
}

} // namespace

SdlPlatform::SdlPlatform(const std::string& title, int width, int height, bool paceToDisplay)
    : width_(width), height_(height), pace_(paceToDisplay) {
    SDL_SetMainReady();
    if (SDL_Init(SDL_INIT_VIDEO) != 0) throw sdlError("SDL_Init");

    // OpenGL 3.3 core. The renderer draws into its own multisampled framebuffer, so the
    // window needs neither depth nor multisampling.
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0);
    window_ = SDL_CreateWindow(title.c_str(), SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, width, height, SDL_WINDOW_SHOWN | SDL_WINDOW_OPENGL);
    if (window_ == nullptr) throw sdlError("SDL_CreateWindow");
    glContext_ = SDL_GL_CreateContext(window_);
    if (glContext_ == nullptr) throw sdlError("creating an OpenGL 3.3 context");

    // No vsync: on the development machine every Windows backend got it wrong (Direct3D 9 presented
    // every other vblank, Direct3D 11 from this source build ~4 fps, OpenGL ignored it).
    // endFrame() paces to the display's refresh rate instead, which behaves the same everywhere.
    SDL_GL_SetSwapInterval(0);
    gl_ = std::make_unique<GlRenderer>([](const char* name) { return SDL_GL_GetProcAddress(name); });

    SDL_DisplayMode mode{};
    const int hz = SDL_GetCurrentDisplayMode(0, &mode) == 0 && mode.refresh_rate > 0 ? mode.refresh_rate : 60;
    frameTicks_ = SDL_GetPerformanceFrequency() / static_cast<Uint64>(hz);
}

SdlPlatform::~SdlPlatform() {
    gl_.reset(); // GL objects go while their context still exists
    if (glContext_ != nullptr) SDL_GL_DeleteContext(glContext_);
    if (window_ != nullptr) SDL_DestroyWindow(window_);
    SDL_Quit();
}

void SdlPlatform::poll(FrameEventBuffer& frame, uint32_t now) {
    SDL_Event ev;
    bool pointerMoved = false;
    int pointerX = 0, pointerY = 0;

    while (SDL_PollEvent(&ev) != 0) {
        switch (ev.type) {
        case SDL_QUIT:
            frame.push(EventType::Quit, now);
            break;

        case SDL_KEYDOWN:
        case SDL_KEYUP: {
            if (ev.key.repeat != 0) break; // OS auto-repeat is not a new press
            const Key key = mapScancode(ev.key.keysym.scancode);
            if (key != Key::None) pushKey(frame, now, key, ev.type == SDL_KEYDOWN);
            break;
        }

        case SDL_TEXTINPUT: {
            const auto length = static_cast<size_t>(SDL_strlen(ev.text.text));
            frame.pushWithPayload(EventType::Text, now, std::span(reinterpret_cast<const uint8_t*>(ev.text.text), length));
            break;
        }

        case SDL_MOUSEMOTION:
            // Coalesce: only the last position of the frame matters.
            pointerMoved = true;
            pointerX = ev.motion.x;
            pointerY = ev.motion.y;
            break;

        case SDL_MOUSEBUTTONDOWN:
        case SDL_MOUSEBUTTONUP: {
            if (pointerMoved) { // keep the aim that was current at the click
                pushPointer(frame, now, pointerX, pointerY);
                pointerMoved = false;
            }
            const Key button = mapMouseButton(ev.button.button);
            if (button != Key::None) pushKey(frame, now, button, ev.type == SDL_MOUSEBUTTONDOWN);
            break;
        }

        default: break;
        }
    }

    if (pointerMoved) pushPointer(frame, now, pointerX, pointerY);
}

MeshId SdlPlatform::uploadMesh(const gfx::MeshData& mesh) { return gl_->uploadMesh(mesh); }

void SdlPlatform::beginFrame(Color clear, const gfx::Camera& camera) {
    SDL_GL_GetDrawableSize(window_, &width_, &height_);
    gl_->beginFrame(width_, height_, clear, camera);
}

void SdlPlatform::drawMesh(MeshId mesh, const gfx::Mat4& model, Color color, float emissive) { gl_->drawMesh(mesh, model, color, emissive); }

void SdlPlatform::drawSilhouette(MeshId mesh, const gfx::Mat4& model, Color color) { gl_->drawSilhouette(mesh, model, color); }

MeshId SdlPlatform::uploadSkinnedMesh(const gfx::SkinnedMeshData& mesh) { return gl_->uploadSkinnedMesh(mesh); }

void SdlPlatform::drawSkinned(MeshId mesh, const gfx::Mat4& model, std::span<const gfx::Mat4> joints, Color tint, float emissive) {
    gl_->drawSkinned(mesh, model, joints, tint, emissive);
}

void SdlPlatform::drawSkinnedSilhouette(MeshId mesh, const gfx::Mat4& model, std::span<const gfx::Mat4> joints, Color color) {
    gl_->drawSkinnedSilhouette(mesh, model, joints, color);
}

void SdlPlatform::setLighting(const gfx::Lighting& lighting) { gl_->setLighting(lighting); }

void SdlPlatform::setSurface(const gfx::Surface& surface) { gl_->setSurface(surface); }
uint32_t SdlPlatform::uploadSurfaceTexture(const gfx::Image& image) { return gl_->uploadSurfaceTexture(image); }
void SdlPlatform::setRasterStyle(const gfx::RasterStyle& style) { gl_->setRasterStyle(style); }
TextureId SdlPlatform::uploadTexture(const gfx::Image& image) { return gl_->uploadTexture(image); }
void SdlPlatform::drawImage(TextureId texture, float x, float y, float width, float height, float u0, float v0, float u1, float v1, Color tint) {
    gl_->drawImage(texture, x, y, width, height, u0, v0, u1, v1, tint);
}

void SdlPlatform::fillRect(float x, float y, float width, float height, Color color) { gl_->fillRect(x, y, width, height, color); }

void SdlPlatform::fillCircle(float centerX, float centerY, float radius, Color color) { gl_->fillCircle(centerX, centerY, radius, color); }

void SdlPlatform::endFrame() {
    gl_->finishFrame();
    if (screenshotPath_) {
        writePngBgra(*screenshotPath_, gl_->readPixelsBgra(), width_, height_);
        screenshotPath_.reset();
    }
    SDL_GL_SwapWindow(window_);
    if (pace_) waitForNextFrame();
}

void SdlPlatform::setFullscreen(bool fullscreen) {
    SDL_SetWindowFullscreen(window_, fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
    SDL_GL_GetDrawableSize(window_, &width_, &height_);
}

bool SdlPlatform::fullscreen() const { return (SDL_GetWindowFlags(window_) & SDL_WINDOW_FULLSCREEN_DESKTOP) != 0; }

void SdlPlatform::setWindowSize(int width, int height) {
    if (fullscreen()) return;
    SDL_SetWindowSize(window_, width, height);
    SDL_SetWindowPosition(window_, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
    SDL_GL_GetDrawableSize(window_, &width_, &height_);
}

void SdlPlatform::setTitle(const std::string& title) { SDL_SetWindowTitle(window_, title.c_str()); }

std::vector<std::pair<int, int>> SdlPlatform::windowSizes() const {
    static constexpr std::pair<int, int> Common[] = {{1024, 640}, {1280, 720}, {1280, 800}, {1440, 900}, {1600, 900}, {1600, 1000}, {1920, 1080}, {1920, 1200}, {2560, 1440}};
    SDL_Rect usable{0, 0, 1920, 1080};
    SDL_GetDisplayUsableBounds(SDL_GetWindowDisplayIndex(window_), &usable);
    std::vector<std::pair<int, int>> out;
    for (const auto& s : Common)
        if (s.first <= usable.w && s.second <= usable.h - 40) out.push_back(s);
    if (out.empty()) out.push_back({1024, 640});
    return out;
}

void SdlPlatform::waitForNextFrame() {
    const Uint64 now = SDL_GetPerformanceCounter();
    if (nextFrame_ == 0 || now > nextFrame_ + frameTicks_) nextFrame_ = now; // first frame, or fell behind: don't sprint to catch up
    nextFrame_ += frameTicks_;

    // SDL raises the Windows timer resolution to 1 ms, so coarse sleeps are cheap; spin the last stretch.
    const Uint64 spinTicks = SDL_GetPerformanceFrequency() / 500; // 2 ms
    while (true) {
        const Uint64 current = SDL_GetPerformanceCounter();
        if (current >= nextFrame_) break;
        if (nextFrame_ - current > spinTicks) SDL_Delay(1);
    }
}

} // namespace bg::sdl
