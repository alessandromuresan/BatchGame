#pragma once
// The textures of floors and walls (assets/textures/*.ppm): the PlayStation version's, made by
// tools/psx_scenery.py. Greyscale with a middle level of one half; the renderer tints them with the
// region's colours. Presentation only.
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <utility>

#include "bg/render.hpp"

namespace andesite {

enum class SurfaceTexture : uint8_t { None, Flagstones, Bricks, Earth, Rock };

/// Reads a binary PPM (P6, 8 bits a channel, no comments). False if the file is missing or not one.
inline bool loadPpm(const std::filesystem::path& file, bg::gfx::Image* out) {
    std::ifstream in(file, std::ios::binary);
    std::string magic;
    int width = 0, height = 0, highest = 0;
    if (!(in >> magic >> width >> height >> highest) || magic != "P6" || highest != 255) return false;
    if (width <= 0 || height <= 0 || width > 4096 || height > 4096) return false;
    in.get(); // the one white space before the pixels
    const size_t pixels = static_cast<size_t>(width) * static_cast<size_t>(height);
    std::string rgb(pixels * 3, '\0');
    if (!in.read(rgb.data(), static_cast<std::streamsize>(rgb.size()))) return false;
    out->width = width;
    out->height = height;
    out->rgba.resize(pixels * 4);
    for (size_t i = 0; i < pixels; i++) {
        for (size_t c = 0; c < 3; c++) out->rgba[i * 4 + c] = static_cast<uint8_t>(rgb[i * 3 + c]);
        out->rgba[i * 4 + 3] = 255;
    }
    return true;
}

class SurfaceArt {
public:
    explicit SurfaceArt(std::string assetsDir) : dir_(std::move(assetsDir)) {}

    /// Uploaded on first use; 0 (plain colour) for None and for a file that cannot be read.
    uint32_t texture(bg::IRenderer& renderer, SurfaceTexture which) {
        if (which == SurfaceTexture::None) return 0;
        if (!ready_) {
            static constexpr std::array<const char*, 4> Names{"flagstones", "bricks", "earth", "rock"};
            for (size_t i = 0; i < Names.size(); i++) {
                bg::gfx::Image image;
                if (loadPpm(std::filesystem::path(dir_) / "textures" / (std::string(Names[i]) + ".ppm"), &image)) ids_[i] = renderer.uploadSurfaceTexture(image);
            }
            ready_ = true;
        }
        return ids_[static_cast<size_t>(which) - 1];
    }

private:
    std::string dir_;
    std::array<uint32_t, 4> ids_{};
    bool ready_ = false;
};

} // namespace andesite
