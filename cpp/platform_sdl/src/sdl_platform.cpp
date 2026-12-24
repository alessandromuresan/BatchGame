#include "bg/sdl/sdl_platform.hpp"

#include <array>
#include <cmath>
#include <stdexcept>
#include <vector>

#define SDL_MAIN_HANDLED
#include <SDL.h>

#include "bg/input.hpp"

namespace bg::sdl {

void writePngBgra(const std::string& path, const std::vector<uint8_t>& bgra, int width, int height); // png_writer.cpp

namespace {

std::runtime_error sdlError(const char* what) { return std::runtime_error(std::string(what) + " failed: " + SDL_GetError()); }

Key mapScancode(SDL_Scancode scancode) {
    const int s = static_cast<int>(scancode);
    if (s >= SDL_SCANCODE_A && s <= SDL_SCANCODE_Z) return static_cast<Key>(static_cast<int>(Key::A) + (s - SDL_SCANCODE_A));
    if (s >= SDL_SCANCODE_1 && s <= SDL_SCANCODE_9) return static_cast<Key>(static_cast<int>(Key::D1) + (s - SDL_SCANCODE_1));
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

    window_ = SDL_CreateWindow(title.c_str(), SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, width, height, SDL_WINDOW_SHOWN);
    if (window_ == nullptr) throw sdlError("SDL_CreateWindow");

    // No SDL_RENDERER_PRESENTVSYNC: on the development machine every Windows backend got vsync wrong
    // (Direct3D 9 presented every other vblank, Direct3D 11 from this source build ~4 fps, OpenGL ignored it).
    // endFrame() paces to the display's refresh rate instead, which behaves the same on every backend.
    renderer_ = SDL_CreateRenderer(window_, -1, SDL_RENDERER_ACCELERATED);
    if (renderer_ == nullptr) throw sdlError("SDL_CreateRenderer");
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);

    SDL_DisplayMode mode{};
    const int hz = SDL_GetCurrentDisplayMode(0, &mode) == 0 && mode.refresh_rate > 0 ? mode.refresh_rate : 60;
    frameTicks_ = SDL_GetPerformanceFrequency() / static_cast<Uint64>(hz);
}

SdlPlatform::~SdlPlatform() {
    if (renderer_ != nullptr) SDL_DestroyRenderer(renderer_);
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

void SdlPlatform::beginFrame(Color clear) {
    setColor(clear);
    SDL_RenderClear(renderer_);
}

void SdlPlatform::fillRect(float x, float y, float width, float height, Color color) {
    setColor(color);
    const SDL_FRect rect{x, y, width, height};
    SDL_RenderFillRectF(renderer_, &rect);
}

void SdlPlatform::fillCircle(float centerX, float centerY, float radius, Color color) {
    constexpr int MaxRows = 256;
    if (radius <= 0) return;

    // One 1-pixel-high rect per scanline, submitted in a single call.
    std::array<SDL_FRect, MaxRows> rows{};
    const int top = static_cast<int>(std::floor(centerY - radius));
    const int bottom = std::min(static_cast<int>(std::ceil(centerY + radius)), top + MaxRows);
    int count = 0;
    for (int y = top; y < bottom; y++) {
        const float dy = static_cast<float>(y) + 0.5f - centerY;
        const float halfWidthSquared = radius * radius - dy * dy;
        if (halfWidthSquared <= 0) continue;
        const float halfWidth = std::sqrt(halfWidthSquared);
        rows[static_cast<size_t>(count++)] = {centerX - halfWidth, static_cast<float>(y), halfWidth * 2, 1};
    }

    setColor(color);
    SDL_RenderFillRectsF(renderer_, rows.data(), count);
}

void SdlPlatform::endFrame() {
    if (screenshotPath_) {
        saveScreenshot(*screenshotPath_);
        screenshotPath_.reset();
    }
    SDL_RenderPresent(renderer_);
    if (pace_) waitForNextFrame();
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

void SdlPlatform::setColor(Color c) { SDL_SetRenderDrawColor(renderer_, c.r, c.g, c.b, c.a); }

void SdlPlatform::saveScreenshot(const std::string& path) {
    std::vector<uint8_t> pixels(static_cast<size_t>(width_) * static_cast<size_t>(height_) * 4);
    if (SDL_RenderReadPixels(renderer_, nullptr, SDL_PIXELFORMAT_ARGB8888, pixels.data(), width_ * 4) != 0)
        throw sdlError("SDL_RenderReadPixels");
    writePngBgra(path, pixels, width_, height_);
}

} // namespace bg::sdl
