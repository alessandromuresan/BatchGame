#pragma once
// SDL2 window, input and renderer behind engine interfaces. SDL itself is only included in
// the .cpp: callers see opaque handles, engine Key codes and the IRenderer interface.
#include <cstdint>
#include <optional>
#include <string>

#include "bg/ledger.hpp"
#include "bg/render.hpp"

struct SDL_Window;
struct SDL_Renderer;

namespace bg::sdl {

class SdlPlatform final : public IEventProducer, public IRenderer {
public:
    /// paceToDisplay: endFrame() waits so frames come at the display refresh rate.
    SdlPlatform(const std::string& title, int width, int height, bool paceToDisplay = true);
    ~SdlPlatform() override;
    SdlPlatform(const SdlPlatform&) = delete;
    SdlPlatform& operator=(const SdlPlatform&) = delete;

    /// Save the next presented frame as a PNG (a debugging aid for the composition root).
    void requestScreenshot(std::string path) { screenshotPath_ = std::move(path); }

    // IEventProducer
    void poll(FrameEventBuffer& frame, uint32_t now) override;

    // IRenderer
    int width() const override { return width_; }
    int height() const override { return height_; }
    void beginFrame(Color clear) override;
    void fillRect(float x, float y, float width, float height, Color color) override;
    void fillCircle(float centerX, float centerY, float radius, Color color) override;
    void endFrame() override;

private:
    void setColor(Color c);
    void saveScreenshot(const std::string& path);
    void waitForNextFrame();

    int width_;
    int height_;
    SDL_Window* window_ = nullptr;
    SDL_Renderer* renderer_ = nullptr;
    std::optional<std::string> screenshotPath_;
    bool pace_;
    uint64_t frameTicks_ = 0;
    uint64_t nextFrame_ = 0;
};

} // namespace bg::sdl
