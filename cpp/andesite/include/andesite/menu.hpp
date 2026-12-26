#pragma once
// The menus: the port of the original's ASMainMenuWidget. The same widget serves the front end
// (Start, Join Game, Options, New Character, Exit) and the in-game menu (Resume, Options, Leave
// Game, Exit Game), with Options -> Video / Audio pages and the Join page's address box.
//
// Immediate mode: each frame the current page is laid out as a column of widgets, drawn, and
// kept for the input that follows. Presentation only.
#include <algorithm>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "andesite/settings.hpp"
#include "andesite/ui_style.hpp"
#include <optional>
#include "bg/font.hpp"
#include "bg/input.hpp"
#include "bg/render.hpp"

namespace andesite {

class Menu {
public:
    enum class Page { Main, Options, Video, Audio, Join };

    struct Hooks {
        std::function<void()> start;                    // front end: host a game
        std::function<void(const std::string&)> join;   // front end: connect to an address
        std::function<void()> newCharacter;             // front end: forget the save
        std::function<void()> resume;                   // in game
        std::function<void()> leave;                    // in game: back to the front end
        std::function<void()> exit;                     // close the program
        std::function<void()> videoChanged;             // Apply on the Video page
        std::function<void()> audioChanged;             // a volume slider moved
    };

    Menu(bool inGame, Settings& settings, Hooks hooks, std::vector<std::pair<int, int>> windowSizes = {{1280, 800}})
        : inGame_(inGame), settings_(settings), hooks_(std::move(hooks)), sizes_(std::move(windowSizes)) {
        if (sizes_.empty()) sizes_.push_back({1280, 800});
        address_ = settings_.lastJoinAddress;
    }

    Page page() const { return page_; }
    void show(Page p) {
        page_ = p;
        confirmNew_ = false;
        dragging_ = -1;
        if (p == Page::Video) {
            pendingFullscreen_ = settings_.fullscreen;
            pendingVsync_ = settings_.vsync;
            pendingSurfaceTextures_ = settings_.surfaceTextures;
            pendingNearestTextures_ = settings_.nearestTextures;
            pendingAffineTextures_ = settings_.affineTextures;
            pendingSnapVertices_ = settings_.snapVertices;
            pendingSize_ = 0;
            for (size_t i = 0; i < sizes_.size(); i++)
                if (sizes_[i].first == settings_.windowWidth && sizes_[i].second == settings_.windowHeight) pendingSize_ = static_cast<int>(i);
        }
        if (p == Page::Join) typing_ = true;
    }

    /// The line under the title in the front end ("Jahmolxes - level 4"), the status line, and
    /// the host's join line in game.
    void setCharacterLine(std::string line) { characterLine_ = std::move(line); }
    void setStatus(std::string status) { status_ = std::move(status); }
    void setHostLine(std::string line) { hostLine_ = std::move(line); }
    const std::string& address() const { return address_; }

    /// Takes every event while shown. `text` is a Text event's payload.
    bool takeEvent(const bg::Event& e, std::string_view text = {}) {
        if (e.type == bg::EventType::PointerPosition) {
            const auto p = bg::asPointer(e);
            px_ = static_cast<float>(p.x);
            py_ = static_cast<float>(p.y);
            if (dragging_ >= 0 && dragging_ < static_cast<int>(widgets_.size())) drag(widgets_[static_cast<size_t>(dragging_)]);
            return true;
        }
        if (e.type == bg::EventType::Text) {
            if (typing_ && page_ == Page::Join && address_.size() + text.size() <= 64)
                for (char c : text)
                    if (c >= 32 && c < 127) address_.push_back(c);
            return true;
        }
        if (e.type != bg::EventType::Key) return true;
        const auto k = bg::asKey(e);
        if (k.key == bg::Key::MouseLeft && !k.down) {
            dragging_ = -1;
            return true;
        }
        if (!k.down) return true;
        switch (k.key) {
        case bg::Key::Escape: back(); break;
        case bg::Key::Backspace:
            if (typing_ && page_ == Page::Join && !address_.empty()) address_.pop_back();
            break;
        case bg::Key::Enter:
            if (page_ == Page::Join) connect();
            break;
        case bg::Key::MouseLeft: click(); break;
        default: break;
        }
        return true;
    }

    /// Esc: up one page; on the main page in game, resume.
    void back() {
        switch (page_) {
        case Page::Main:
            if (inGame_ && hooks_.resume) hooks_.resume();
            break;
        case Page::Options:
        case Page::Join: show(Page::Main); break;
        case Page::Video:
        case Page::Audio: show(Page::Options); break;
        }
    }

    void render(bg::IRenderer& r, uint32_t nowMs) {
        now_ = nowMs;
        const float w = static_cast<float>(r.width()), h = static_cast<float>(r.height());
        build(w, h);
        if (inGame_) r.fillRect(0, 0, w, h, {0, 0, 0, 140});
        frame_ = {(w - 560) / 2, top_ - titleHeight(), 560, bottom_ - top_ + titleHeight() + 24};
        ui::frame(r, frame_, ui::lin(0.02f, 0.018f, 0.016f, 0.94f), ui::rim(), 2);
        const int titleScale = inGame_ ? 5 : 7;
        text_.draw(r, w / 2, frame_.y + 30, "ANDESITE SUN", titleScale, ui::lin(0.95f, 0.75f, 0.3f), bg::ui::Align::Center);
        for (size_t i = 0; i < widgets_.size(); i++) draw(r, widgets_[i], static_cast<int>(i));
    }

    /// For tests: the box of the widget labelled `label` on the current page (laid out for a w x h window).
    std::optional<ui::Rect> boxOf(const std::string& label, float w = 1280, float h = 800) {
        build(w, h);
        for (const Widget& x : widgets_)
            if (x.label == label) return x.box;
        return std::nullopt;
    }

private:
    enum class Kind { Text, Button, Slider, Toggle, Choice, TextBox };

    struct Widget {
        Kind kind = Kind::Text;
        std::string label;
        ui::Rect box;
        std::function<void()> action;
        float* value = nullptr;
        bool* flag = nullptr;
        int* choice = nullptr;
        std::vector<std::string> options;
        ui::Color color{220, 210, 190, 255};
        int scale = 2;
    };

    void build(float w, float h) {
        widgets_.clear();
        auto button = [&](std::string label, std::function<void()> action) {
            Widget x;
            x.kind = Kind::Button;
            x.label = std::move(label);
            x.action = std::move(action);
            widgets_.push_back(std::move(x));
        };
        auto line = [&](std::string label, ui::Color color, int scale = 2) {
            if (label.empty()) return;
            Widget x;
            x.kind = Kind::Text;
            x.label = std::move(label);
            x.color = color;
            x.scale = scale;
            widgets_.push_back(std::move(x));
        };
        auto slider = [&](std::string label, float* value) {
            Widget x;
            x.kind = Kind::Slider;
            x.label = std::move(label);
            x.value = value;
            widgets_.push_back(std::move(x));
        };
        auto toggle = [&](std::string label, bool* flag) {
            Widget x;
            x.kind = Kind::Toggle;
            x.label = std::move(label);
            x.flag = flag;
            widgets_.push_back(std::move(x));
        };
        auto choice = [&](std::string label, int* index, std::vector<std::string> options) {
            Widget x;
            x.kind = Kind::Choice;
            x.label = std::move(label);
            x.choice = index;
            x.options = std::move(options);
            widgets_.push_back(std::move(x));
        };
        const ui::Color pale{200, 190, 170, 255};
        switch (page_) {
        case Page::Main:
            if (inGame_) {
                button("Resume", hooks_.resume);
                button("Options", [this] { show(Page::Options); });
                button("Leave Game", hooks_.leave);
                button("Exit Game", hooks_.exit);
                line(hostLine_, pale, 1);
            } else {
                line(characterLine_, pale);
                button("Start", hooks_.start);
                button("Join Game", [this] { show(Page::Join); });
                button("Options", [this] { show(Page::Options); });
                button(confirmNew_ ? "Really start over?" : "New Character", [this] {
                    if (!confirmNew_) {
                        confirmNew_ = true;
                        return;
                    }
                    confirmNew_ = false;
                    if (hooks_.newCharacter) hooks_.newCharacter();
                });
                button("Exit", hooks_.exit);
            }
            line(status_, pale, 1);
            break;
        case Page::Options:
            button("Video", [this] { show(Page::Video); });
            button("Audio", [this] { show(Page::Audio); });
            button("Back", [this] { show(Page::Main); });
            break;
        case Page::Video: {
            std::vector<std::string> sizes;
            for (const auto& [sw, sh] : sizes_) sizes.push_back(std::to_string(sw) + " x " + std::to_string(sh));
            fullscreenIndex_ = pendingFullscreen_ ? 1 : 0;
            choice("Window mode", &fullscreenIndex_, {"Windowed", "Fullscreen"});
            choice("Resolution", &pendingSize_, sizes);
            toggle("VSync", &pendingVsync_);
            toggle("Surface textures", &pendingSurfaceTextures_);
            toggle("Unfiltered textures", &pendingNearestTextures_);
            toggle("Affine texture mapping", &pendingAffineTextures_);
            toggle("Integer vertex snapping", &pendingSnapVertices_);
            button("Apply", [this] {
                settings_.fullscreen = pendingFullscreen_;
                settings_.vsync = pendingVsync_;
                settings_.surfaceTextures = pendingSurfaceTextures_;
                settings_.nearestTextures = pendingNearestTextures_;
                settings_.affineTextures = pendingAffineTextures_;
                settings_.snapVertices = pendingSnapVertices_;
                const auto& size = sizes_[static_cast<size_t>(std::clamp(pendingSize_, 0, static_cast<int>(sizes_.size()) - 1))];
                settings_.windowWidth = size.first;
                settings_.windowHeight = size.second;
                if (hooks_.videoChanged) hooks_.videoChanged();
            });
            button("Back", [this] { show(Page::Options); });
            break;
        }
        case Page::Audio:
            slider("Master", &settings_.masterVolume);
            slider("Music", &settings_.musicVolume);
            slider("Effects", &settings_.effectsVolume);
            button("Back", [this] { show(Page::Options); });
            break;
        case Page::Join: {
            Widget box;
            box.kind = Kind::TextBox;
            box.label = "Host address";
            widgets_.push_back(std::move(box));
            line("Same network: the host's local address (shown in their Esc menu).", pale, 1);
            line("Internet: the host forwards UDP 27961, or use a virtual LAN.", pale, 1);
            button("Connect", [this] { connect(); });
            button("Back", [this] { show(Page::Main); });
            line(status_, pale, 1);
            break;
        }
        }
        // Lay the column out, centred.
        float total = 0;
        for (const Widget& x : widgets_) total += height(x) + 10;
        top_ = std::max(20.0f, (h - total - titleHeight()) / 2) + titleHeight();
        float y = top_;
        for (Widget& x : widgets_) {
            const float width = x.kind == Kind::Text ? 520.0f : x.kind == Kind::Button ? 320.0f : 480.0f;
            x.box = {(w - width) / 2, y, width, height(x)};
            y += height(x) + 10;
        }
        bottom_ = y;
    }

    float titleHeight() const { return inGame_ ? 110.0f : 140.0f; }

    static float height(const Widget& x) {
        switch (x.kind) {
        case Kind::Text: return x.scale == 1 ? 12.0f : 22.0f;
        case Kind::Button: return 44;
        default: return 36;
        }
    }

    void connect() {
        if (address_.empty()) {
            status_ = "Type the host's address first.";
            return;
        }
        settings_.lastJoinAddress = address_;
        if (hooks_.join) hooks_.join(address_);
    }

    void click() {
        for (size_t i = 0; i < widgets_.size(); i++) {
            Widget& x = widgets_[i];
            if (!x.box.contains(px_, py_)) continue;
            switch (x.kind) {
            case Kind::Button:
                if (x.action) x.action();
                return;
            case Kind::Slider:
                dragging_ = static_cast<int>(i);
                drag(x);
                return;
            case Kind::Toggle:
                if (x.flag != nullptr) *x.flag = !*x.flag;
                return;
            case Kind::Choice:
                if (x.choice != nullptr && !x.options.empty()) {
                    // Left half: previous, right half: next.
                    const int n = static_cast<int>(x.options.size());
                    const int step = px_ < x.box.x + x.box.w * 0.6f ? -1 : 1;
                    *x.choice = ((*x.choice + step) % n + n) % n;
                    if (x.label == "Window mode") pendingFullscreen_ = *x.choice == 1;
                }
                return;
            case Kind::TextBox: typing_ = true; return;
            case Kind::Text: return;
            }
        }
    }

    void drag(const Widget& x) {
        if (x.value == nullptr) return;
        const ui::Rect track = trackOf(x);
        const float v = std::clamp((px_ - track.x) / track.w, 0.0f, 1.0f);
        *x.value = std::round(v * 20) / 20; // steps of 0.05, as the original's sliders
        if (hooks_.audioChanged) hooks_.audioChanged();
    }

    static ui::Rect trackOf(const Widget& x) { return {x.box.x + 170, x.box.y + 14, x.box.w - 230, 8}; }

    void draw(bg::IRenderer& r, const Widget& x, int index) {
        const bool hovered = x.box.contains(px_, py_) || dragging_ == index;
        const ui::Color gold = ui::lin(0.9f, 0.8f, 0.5f), textColor = ui::text();
        const auto& b = x.box;
        switch (x.kind) {
        case Kind::Text: text_.drawWrapped(r, b.x + b.w / 2, b.y, x.label, x.scale, x.color, static_cast<int>(b.w), bg::ui::Align::Center); break;
        case Kind::Button:
            ui::frame(r, b, hovered ? ui::lin(0.12f, 0.09f, 0.04f, 0.95f) : ui::lin(0.05f, 0.04f, 0.03f, 0.95f), hovered ? gold : ui::rim(), 2);
            text_.draw(r, b.x + b.w / 2, b.y + 13, x.label, 2, hovered ? ui::Color{255, 240, 200, 255} : textColor, bg::ui::Align::Center);
            break;
        case Kind::Slider: {
            text_.draw(r, b.x, b.y + 10, x.label, 2, textColor);
            const ui::Rect t = trackOf(x);
            r.fillRect(t.x, t.y, t.w, t.h, {30, 27, 24, 255});
            const float v = x.value != nullptr ? *x.value : 0;
            r.fillRect(t.x, t.y, t.w * v, t.h, ui::lin(0.75f, 0.6f, 0.25f));
            r.fillRect(t.x + t.w * v - 5, t.y - 7, 10, 22, hovered ? ui::Color{255, 240, 200, 255} : gold);
            text_.draw(r, b.right(), b.y + 10, std::to_string(static_cast<int>(std::lround(v * 100))) + "%", 2, textColor, bg::ui::Align::Right);
            break;
        }
        case Kind::Toggle: {
            text_.draw(r, b.x, b.y + 10, x.label, 2, textColor);
            const ui::Rect c{b.right() - 30, b.y + 4, 28, 28};
            ui::frame(r, c, ui::lin(0.05f, 0.04f, 0.03f, 0.95f), hovered ? gold : ui::rim(), 2);
            if (x.flag != nullptr && *x.flag) r.fillRect(c.x + 7, c.y + 7, 14, 14, gold);
            break;
        }
        case Kind::Choice: {
            text_.draw(r, b.x, b.y + 10, x.label, 2, textColor);
            const std::string shown = x.choice != nullptr && !x.options.empty() ? x.options[static_cast<size_t>(std::clamp(*x.choice, 0, static_cast<int>(x.options.size()) - 1))] : "";
            text_.draw(r, b.right(), b.y + 10, "<  " + shown + "  >", 2, hovered ? ui::Color{255, 240, 200, 255} : textColor, bg::ui::Align::Right);
            break;
        }
        case Kind::TextBox: {
            text_.draw(r, b.x, b.y + 10, x.label, 2, textColor);
            const ui::Rect field{b.x + 170, b.y, b.w - 170, b.h};
            ui::frame(r, field, ui::lin(0.05f, 0.04f, 0.03f, 0.95f), typing_ ? gold : ui::rim(), 2);
            const bool caret = typing_ && (now_ / 500) % 2 == 0;
            if (address_.empty() && !typing_) text_.draw(r, field.x + 10, field.y + 10, "192.168.1.23 or host:port", 2, ui::dim());
            else text_.draw(r, field.x + 10, field.y + 10, address_ + (caret ? "_" : ""), 2, {255, 250, 235, 255});
            break;
        }
        }
    }

    bool inGame_;
    Settings& settings_;
    Hooks hooks_;
    std::vector<std::pair<int, int>> sizes_;
    Page page_ = Page::Main;
    std::vector<Widget> widgets_;
    bg::ui::TextPainter text_;
    ui::Rect frame_;
    float top_ = 0, bottom_ = 0;
    float px_ = 0, py_ = 0;
    int dragging_ = -1;
    uint32_t now_ = 0;
    bool confirmNew_ = false;
    bool typing_ = false;
    bool pendingFullscreen_ = false, pendingVsync_ = true;
    bool pendingSurfaceTextures_ = true, pendingNearestTextures_ = true, pendingAffineTextures_ = true, pendingSnapVertices_ = true;
    int pendingSize_ = 0, fullscreenIndex_ = 0;
    std::string address_;
    std::string characterLine_, status_, hostLine_;
};

} // namespace andesite
