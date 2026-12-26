#pragma once
// The player's settings (the original's ASGameUserSettings): volumes, the window, the last
// address joined and the character played. Kept beside the program as settings.ini, one
// `key = value` a line. Unknown keys are kept, bad values fall back to the defaults.
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>

namespace andesite {

struct Settings {
    float masterVolume = 1.0f;
    float musicVolume = 0.8f;
    float effectsVolume = 1.0f;
    bool fullscreen = true;
    int windowWidth = 1280;
    int windowHeight = 800;
    bool vsync = true;
    // The PlayStation look (bg::gfx::RasterStyle).
    bool surfaceTextures = true;
    bool nearestTextures = true;
    bool affineTextures = true;
    bool snapVertices = true;
    std::string lastJoinAddress;
    std::string character = "Character";

    static Settings load(const std::filesystem::path& file) {
        Settings s;
        std::ifstream in(file);
        std::string line;
        while (std::getline(in, line)) {
            const auto eq = line.find('=');
            if (eq == std::string::npos || line.empty() || line[0] == '#') continue;
            const std::string key = trim(line.substr(0, eq)), value = trim(line.substr(eq + 1));
            s.extra_[key] = value;
            auto number = [&](float& out, float lo, float hi) {
                try {
                    out = std::clamp(std::stof(value), lo, hi);
                } catch (...) {
                }
            };
            auto integer = [&](int& out, int lo, int hi) {
                try {
                    out = std::clamp(std::stoi(value), lo, hi);
                } catch (...) {
                }
            };
            if (key == "master_volume") number(s.masterVolume, 0, 1);
            else if (key == "music_volume") number(s.musicVolume, 0, 1);
            else if (key == "effects_volume") number(s.effectsVolume, 0, 1);
            else if (key == "fullscreen") s.fullscreen = value == "1" || value == "true";
            else if (key == "window_width") integer(s.windowWidth, 640, 7680);
            else if (key == "window_height") integer(s.windowHeight, 400, 4320);
            else if (key == "vsync") s.vsync = value != "0" && value != "false";
            else if (key == "surface_textures") s.surfaceTextures = value != "0" && value != "false";
            else if (key == "nearest_textures") s.nearestTextures = value != "0" && value != "false";
            else if (key == "affine_textures") s.affineTextures = value != "0" && value != "false";
            else if (key == "snap_vertices") s.snapVertices = value != "0" && value != "false";
            else if (key == "last_join_address") s.lastJoinAddress = value;
            else if (key == "character" && !value.empty()) s.character = value;
        }
        return s;
    }

    /// Writes the file (through a temporary, so a crash never leaves half of it).
    bool save(const std::filesystem::path& file) const {
        std::map<std::string, std::string> values = extra_;
        auto put = [&](const char* key, const std::string& value) { values[key] = value; };
        auto real = [](float v) {
            std::ostringstream o;
            o << v;
            return o.str();
        };
        put("master_volume", real(masterVolume));
        put("music_volume", real(musicVolume));
        put("effects_volume", real(effectsVolume));
        put("fullscreen", fullscreen ? "1" : "0");
        put("window_width", std::to_string(windowWidth));
        put("window_height", std::to_string(windowHeight));
        put("vsync", vsync ? "1" : "0");
        put("surface_textures", surfaceTextures ? "1" : "0");
        put("nearest_textures", nearestTextures ? "1" : "0");
        put("affine_textures", affineTextures ? "1" : "0");
        put("snap_vertices", snapVertices ? "1" : "0");
        put("last_join_address", lastJoinAddress);
        put("character", character);
        std::error_code error;
        std::filesystem::create_directories(file.parent_path(), error);
        const auto temp = file.string() + ".tmp";
        {
            std::ofstream out(temp, std::ios::trunc);
            if (!out) return false;
            out << "# Andesite Sun settings\n";
            for (const auto& [k, v] : values) out << k << " = " << v << "\n";
            if (!out) return false;
        }
        std::filesystem::rename(temp, file, error);
        return !error;
    }

private:
    static std::string trim(const std::string& s) {
        const auto a = s.find_first_not_of(" \t\r");
        const auto b = s.find_last_not_of(" \t\r");
        return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
    }
    std::map<std::string, std::string> extra_;
};

} // namespace andesite
