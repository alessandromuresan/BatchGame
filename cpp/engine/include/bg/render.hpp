#pragma once
// Presentation interfaces. Floating point is fine here: nothing in presentation feeds back
// into the simulation.
#include <algorithm>
#include <cstdint>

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

/// Minimal immediate-mode 2D renderer. Coordinates are window pixels.
class IRenderer {
public:
    virtual ~IRenderer() = default;
    virtual int width() const = 0;
    virtual int height() const = 0;
    virtual void beginFrame(Color clear) = 0;
    virtual void fillRect(float x, float y, float width, float height, Color color) = 0;
    virtual void fillCircle(float centerX, float centerY, float radius, Color color) = 0;
    virtual void endFrame() = 0;
};

/// Reads game state and draws it; never feeds anything back into the simulation.
class IGameView {
public:
    virtual ~IGameView() = default;
    virtual void render(IRenderer& renderer, uint32_t nowMs) = 0;
};

} // namespace bg
