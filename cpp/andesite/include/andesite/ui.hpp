#pragma once
// The in-game UI: the port of the original's UMG widgets (ASGameHUDWidget, ASInventoryWidget,
// ASCharacterWidget, ASShopWidget, ASAutomap, the game menu and ASGameEndWidget), drawn with
// the overlay (rectangles, circles, the built-in pixel font).
//
// It takes input before the world (IInputLayer): clicks on panels, buttons and item labels
// never walk the hero. What it asks for goes to the server as reliable requests. Layout is in
// screen pixels, recomputed from the window size; floats are fine (presentation only).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

#include "andesite/client_game.hpp"
#include "andesite/controller.hpp"
#include "andesite/items.hpp"
#include "bg/font.hpp"
#include "bg/input.hpp"
#include "bg/render.hpp"

namespace andesite {

namespace ui {

using bg::Color;
using bg::ui::Align;

/// A linear colour (the original's FLinearColor UI constants) as a display colour.
inline Color lin(float r, float g, float b, float a = 1.0f) {
    auto c = [](float v) { return static_cast<uint8_t>(std::lround(std::pow(std::clamp(v, 0.0f, 1.0f), 1.0f / 2.2f) * 255.0f)); };
    return {c(r), c(g), c(b), static_cast<uint8_t>(std::lround(std::clamp(a, 0.0f, 1.0f) * 255.0f))};
}
inline float value(Num n) { return static_cast<float>(n.num) / static_cast<float>(n.den); }
inline Color lin(const andesite::Color& c, float scale = 1.0f, float alpha = 1.0f) { return lin(value(c.r) * scale, value(c.g) * scale, value(c.b) * scale, alpha); }

// The original's palette.
inline Color text() { return lin(0.85f, 0.8f, 0.7f); }
inline Color title() { return lin(0.9f, 0.75f, 0.45f); }
inline Color dim() { return lin(0.5f, 0.47f, 0.42f); }
inline Color info() { return lin(0.6f, 0.58f, 0.55f); }
inline Color good() { return lin(0.45f, 0.85f, 0.4f); }
inline Color affix() { return lin(0.45f, 0.55f, 1.0f); }
inline Color plain() { return lin(0.9f, 0.88f, 0.85f); }
inline Color goldColor() { return lin(0.95f, 0.78f, 0.3f); }
inline Color bad() { return lin(0.9f, 0.15f, 0.1f); }
inline Color panelFill() { return lin(0.02f, 0.018f, 0.016f, 0.92f); }
inline Color rim() { return lin(0.25f, 0.22f, 0.17f); }
inline Color emptyFill() { return lin(0.06f, 0.055f, 0.05f, 0.95f); }

struct Rect {
    float x = 0, y = 0, w = 0, h = 0;
    bool contains(float px, float py) const { return px >= x && py >= y && px < x + w && py < y + h; }
    float right() const { return x + w; }
    float bottom() const { return y + h; }
};

inline void frame(bg::IRenderer& r, const Rect& b, Color fill, Color outline, float width = 2) {
    r.fillRect(b.x, b.y, b.w, b.h, outline);
    r.fillRect(b.x + width, b.y + width, b.w - 2 * width, b.h - 2 * width, fill);
}

/// A filled disc up to `fraction` of its height (the life and mana globes).
inline void globe(bg::IRenderer& r, float cx, float cy, float radius, float fraction, Color liquid) {
    r.fillCircle(cx, cy, radius + 3, lin(0.35f, 0.3f, 0.22f));
    r.fillCircle(cx, cy, radius, lin(0.03f, 0.025f, 0.025f, 0.95f));
    const float top = cy + radius - 2 * radius * std::clamp(fraction, 0.0f, 1.0f);
    for (float y = std::ceil(top); y < cy + radius; y += 1) {
        const float dy = y + 0.5f - cy;
        const float half = std::sqrt(std::max(0.0f, radius * radius - dy * dy));
        r.fillRect(cx - half, y, half * 2, 1, liquid);
    }
    // A glint on the glass.
    r.fillCircle(cx - radius * 0.35f, cy - radius * 0.4f, radius * 0.12f, {255, 255, 255, 40});
}

inline std::string formatNum(Num n) {
    char buffer[32];
    std::snprintf(buffer, sizeof buffer, "%g", static_cast<double>(n.num) / static_cast<double>(n.den));
    return buffer;
}

/// The colour an item shows (rarity, gold, potion).
inline Color itemColor(const GameData& data, const Item& item) {
    if (item.kind == ItemKind::Gold) return goldColor();
    if (item.kind == ItemKind::Potion) return plain();
    return lin(data.rarity(item.rarity).color);
}

/// The fill of an item's cell (its base colour, dimmed).
inline Color itemFill(const GameData& data, const Item& item) {
    if (item.kind == ItemKind::Potion) return lin(data.items().potions[static_cast<size_t>(item.base)].color, 0.8f, 0.95f);
    if (item.kind == ItemKind::Gear && item.base >= 0) return lin(data.items().bases[static_cast<size_t>(item.base)].color, 0.3f, 0.95f);
    return lin(0.3f, 0.3f, 0.3f, 0.95f);
}

inline std::string shortName(const GameData& data, const Item& item) {
    if (item.kind == ItemKind::Gear && item.base >= 0) return data.items().bases[static_cast<size_t>(item.base)].shortName;
    if (item.kind == ItemKind::Potion) return "P";
    return "$";
}

/// Tooltip lines (the original's ASItemUI::MakeTooltip): text, colour, scale.
struct Line {
    std::string text;
    Color color;
    int scale = 2;
};

inline std::vector<Line> tooltip(const GameData& data, const Item& item, const std::string& priceLine) {
    std::vector<Line> lines;
    const ItemsDef& d = data.items();
    lines.push_back({item.name, itemColor(data, item), 2});
    if (item.kind == ItemKind::Gear && item.base >= 0) {
        const ItemBaseDef& base = d.bases[static_cast<size_t>(item.base)];
        if (item.rarity == ItemRarity::Rare || item.rarity == ItemRarity::Unique) lines.push_back({base.displayName, itemColor(data, item), 2});
        if (item.unique >= 0 && !d.uniques[static_cast<size_t>(item.unique)].flavor.empty())
            lines.push_back({d.uniques[static_cast<size_t>(item.unique)].flavor, lin(0.62f, 0.55f, 0.45f), 1});
        lines.push_back({toString(base.type), info(), 1});
    }
    if (item.kind == ItemKind::Potion) {
        const PotionDef& p = d.potions[static_cast<size_t>(item.base)];
        const std::string over = p.duration.num > 0 ? " over " + formatNum(p.duration) + " seconds" : "";
        if (p.life.num > 0) lines.push_back({"Restores " + std::to_string(roundNum(p.life)) + " life" + over, plain(), 2});
        if (p.mana.num > 0) lines.push_back({"Restores " + std::to_string(roundNum(p.mana)) + " mana" + over, plain(), 2});
        lines.push_back({"Goes into the belt (keys 1-" + std::to_string(d.beltSlots) + ")", info(), 1});
    } else if (item.kind == ItemKind::Gear) {
        for (const StatLine& s : item.stats) lines.push_back({items::formatStat(s), s.implicit ? plain() : affix(), 2});
        lines.push_back({"Item level " + std::to_string(item.level), info(), 1});
    }
    if (!priceLine.empty()) lines.push_back({priceLine, goldColor(), 2});
    return lines;
}

struct Toast {
    std::string text;
    Color color;
    uint32_t at = 0;
};

} // namespace ui

/// A screen point a world thing is drawn at (the view projects them each frame).
struct ScreenAnchor {
    int id = 0; // ground item id, or npc index
    float x = 0, y = 0;
    bool onScreen = false;
};

template <bg::SimScalar S>
class GameUi final : public IInputLayer {
public:
    using O = bg::ScalarOps<S>;
    using Align = bg::ui::Align;

    struct Tuning {
        static constexpr float LabelRange = 2500;
        static constexpr float GlobeRadius = 60;
        static constexpr float SkillIcon = 64;
        static constexpr float PopupIcon = 52;
        static constexpr float XpBarWidth = 420;
        static constexpr float TargetBarWidth = 320;
        static constexpr int BagColumns = 10;
        static constexpr float BagCell = 40;
        static constexpr float EquipCellW = 84, EquipCellH = 60;
        static constexpr int ShopColumns = 8;
        static constexpr int ShopCells = 32;
        static constexpr float ShopCell = 44;
        static constexpr float AutomapScale = 0.05f;   // pixels per uu
        static constexpr float AutomapSquash = 0.8f;   // the camera pitch's foreshortening
        static constexpr int RevealRadius = 1800;
        static constexpr uint32_t ToastMs = 3000;
        static constexpr uint32_t GameEndDelayMs = 7000;
    };

    GameUi(ClientGame<S>& game, HeroController<S>& controller) : game_(game), controller_(controller) {
        controller_.setInputLayer(this);
        controller_.setOnTalk([this](int npc) { openShop(npc); });
    }
    ~GameUi() override {
        controller_.setInputLayer(nullptr);
        controller_.setOnTalk(nullptr);
    }
    GameUi(const GameUi&) = delete;
    GameUi& operator=(const GameUi&) = delete;

    bg::ui::TextPainter& textPainter() { return text_; }
    /// Plays UI sounds (UI.Open, UI.Close) through the owner's sound director.
    void setSoundHook(std::function<void(const std::string&)> play) { sound_ = std::move(play); }
    /// The menu asked to leave the game.
    bool quitRequested() const { return quit_; }
    bool menuOpen() const { return menu_; }
    bool inventoryOpen() const { return inventory_; }
    bool characterOpen() const { return character_; }
    int shopNpc() const { return shop_; }
    bool automapOpen() const { return automap_; }
    bool gameEndShown() const { return endShown_ && !endDismissed_; }
    /// Where everything is for a window of this size (tests click through it).
    auto layout(int width, int height) {
        w_ = static_cast<float>(width);
        h_ = static_cast<float>(height);
        computeLayout();
        return layout_;
    }

    // ---- input ---------------------------------------------------------------------------------

    bool takeEvent(const bg::Event& e) override {
        if (e.type == bg::EventType::PointerPosition) {
            const auto p = bg::asPointer(e);
            px_ = static_cast<float>(p.x);
            py_ = static_cast<float>(p.y);
            return false; // the world follows the pointer too
        }
        if (e.type != bg::EventType::Key) return false;
        const auto k = bg::asKey(e);
        if (k.key == bg::Key::LeftControl || k.key == bg::Key::RightControl) {
            ctrl_ = k.down;
            return false;
        }
        if (!k.down) return false; // releases always reach the world (held buttons end)
        computeLayout();
        if (gameEndShown()) {
            if (k.key == bg::Key::MouseLeft) {
                if (layout_.endContinue.contains(px_, py_)) endDismissed_ = true;
                else if (layout_.endQuit.contains(px_, py_)) quit_ = true;
            }
            return true;
        }
        if (menu_) {
            if (k.key == bg::Key::Escape || k.key == bg::Key::F10) setMenu(false);
            else if (k.key == bg::Key::MouseLeft) {
                if (layout_.menuResume.contains(px_, py_)) setMenu(false);
                else if (layout_.menuQuit.contains(px_, py_)) quit_ = true;
            }
            return true;
        }
        switch (k.key) {
        case bg::Key::Escape:
            // Close what is open first (D2), else the menu.
            if (shop_ >= 0 || inventory_ || character_ || automap_ || popup_) {
                closeShop();
                inventory_ = character_ = automap_ = popup_ = false;
            } else {
                setMenu(true);
            }
            return true;
        case bg::Key::F10: setMenu(true); return true;
        case bg::Key::I:
            inventory_ = !inventory_;
            if (!inventory_) closeShop();
            return true;
        case bg::Key::C:
        case bg::Key::T:
            character_ = !character_;
            if (character_) closeShop();
            return true;
        case bg::Key::Tab: automap_ = !automap_; return true;
        case bg::Key::MouseLeft: return click();
        case bg::Key::MouseRight: return overUi(px_, py_);
        default: return false;
        }
    }

    /// Opens panels by name (a comma list: inventory, character, automap, menu, shop); for
    /// checking the UI without input. "shop" walks the hero to the first vendor and talks.
    void debugOpen(const std::string& list) {
        auto has = [&](const char* name) { return list.find(name) != std::string::npos; };
        inventory_ = has("inventory");
        character_ = has("character");
        automap_ = has("automap");
        if (has("menu")) setMenu(true);
        talkAtStart_ = has("shop");
    }

    void openShop(int npc) {
        const auto& npcs = game_.data().npcs();
        if (npc < 0 || npc >= static_cast<int>(npcs.size())) return;
        const NpcDef& def = npcs[static_cast<size_t>(npc)];
        if (def.stockCount <= 0 && def.potions.empty()) return;
        shop_ = npc;
        character_ = false;
        inventory_ = true;
        // A greeting picked locally (presentation).
        greeting_ = def.greetings.empty() ? std::string() : def.greetings[static_cast<size_t>(greetingPick_++ % def.greetings.size())];
    }

    // ---- drawing -------------------------------------------------------------------------------

    /// Draws the UI over the world. `items` and `npcs`: where ground items and NPC heads are.
    void render(bg::IRenderer& r, const Snapshot& s, uint32_t nowMs, std::span<const ScreenAnchor> items, std::span<const ScreenAnchor> npcs) {
        w_ = static_cast<float>(r.width());
        h_ = static_cast<float>(r.height());
        now_ = nowMs;
        computeLayout();
        const int me = game_.localPlayerId();
        if (me < 0 || me >= Config::MaxPlayers) return;
        const SnapshotHero& hero = s.heroes[static_cast<size_t>(me)];
        heardFeedback();
        if (talkAtStart_ && !hero.dead) {
            talkAtStart_ = false;
            const auto& defs = game_.data().npcs();
            for (size_t i = 0; i < defs.size(); i++)
                if (defs[i].stockCount > 0) {
                    controller_.talkTo(static_cast<int>(i));
                    break;
                }
        }
        trackShop(s, hero);
        if (game_.gameComplete() && !endShown_ && nowMs - game_.gameCompleteAt() >= Tuning::GameEndDelayMs) endShown_ = true;

        const int panels = (inventory_ ? 1 : 0) + (character_ ? 1 : 0) + (shop_ >= 0 ? 1 : 0);
        if (sound_ && panels != panelsOpen_) sound_(panels > panelsOpen_ ? "UI.Open" : "UI.Close");
        panelsOpen_ = panels;

        drawNpcNames(r, npcs);
        drawLabels(r, s, items);
        hoveredItem_ = nullptr;
        priceLine_.clear();
        if (automap_) drawAutomap(r, s, hero);
        drawHud(r, s, hero, nowMs);
        if (character_) drawCharacter(r, s, hero);
        if (shop_ >= 0) drawShop(r, s);
        if (inventory_) drawInventory(r, s, hero);
        drawToasts(r, nowMs);
        drawBanners(r, s, hero, nowMs);
        if (hoveredItem_ != nullptr) drawTooltip(r, *hoveredItem_, priceLine_);
        if (menu_) drawMenu(r);
        if (gameEndShown()) drawGameEnd(r);
    }

private:
    struct Layout {
        ui::Rect leftSkill, rightSkill, newPoints, xpBar;
        std::vector<ui::Rect> popup, belt;
        ui::Rect inventory, character, shop;
        std::array<ui::Rect, ItemTuning::NumEquipSlots> equip{};
        std::vector<ui::Rect> bag, stock, potions;
        std::array<ui::Rect, NumHeroStats> statPlus{};
        std::array<ui::Rect, MaxHeroSkills> skillPlus{};
        float statsTop = 0, skillsTop = 0, invStatsY = 0, invHelpY = 0, shopPotionsY = 0;
        ui::Rect menu, menuResume, menuQuit, end, endContinue, endQuit;
    };

    void computeLayout() {
        Layout& l = layout_;
        const float w = w_, h = h_;
        const float g = Tuning::GlobeRadius * 2;
        l.leftSkill = {24 + g + 14, h - 20 - 4 - Tuning::SkillIcon, Tuning::SkillIcon, Tuning::SkillIcon};
        l.rightSkill = {w - 24 - g - 14 - Tuning::SkillIcon, h - 20 - 4 - Tuning::SkillIcon, Tuning::SkillIcon, Tuning::SkillIcon};
        l.popup.clear();
        const int skills = std::min<int>(MaxHeroSkills, static_cast<int>(game_.data().progression().skills.size())) + 1;
        for (int i = 0; i < skills; i++) {
            const float size = Tuning::PopupIcon + 6;
            l.popup.push_back({l.rightSkill.right() - size * static_cast<float>(skills - i) + 3, l.rightSkill.y - 16 - size + 3, Tuning::PopupIcon, Tuning::PopupIcon});
        }
        // Bottom centre: the xp bar, the level text above it, the belt above that, the points button on top.
        l.xpBar = {(w - Tuning::XpBarWidth) / 2, h - 14 - 6, Tuning::XpBarWidth, 6};
        const float levelY = l.xpBar.y - 4 - 11;
        const int beltSlots = std::max(1, game_.data().items().beltSlots);
        l.belt.clear();
        const float beltWidth = static_cast<float>(beltSlots) * 38;
        for (int i = 0; i < beltSlots; i++) l.belt.push_back({(w - beltWidth) / 2 + static_cast<float>(i) * 38 + 2, levelY - 6 - 34, 34, 34});
        l.newPoints = {(w - 200) / 2, levelY - 6 - 34 - 6 - 26, 200, 26};

        // Inventory: right side.
        const float pad = 14;
        const float bagWidth = Tuning::BagColumns * (Tuning::BagCell + 2);
        const int capacity = Inventory::capacity(game_.data());
        const int bagRows = (capacity + Tuning::BagColumns - 1) / Tuning::BagColumns;
        const float equipW = 3 * (Tuning::EquipCellW + 6), equipH = 3 * (Tuning::EquipCellH + 6);
        const float innerW = std::max(bagWidth, equipW);
        const float invH = pad + 24 + 8 + equipH + 8 + 30 + 10 + static_cast<float>(bagRows) * (Tuning::BagCell + 2) + 8 + 14 + pad;
        l.inventory = {w - 24 - innerW - 2 * pad, std::max(10.0f, (h - 60 - invH) / 2), innerW + 2 * pad, invH};
        static constexpr int EquipRow[9] = {1, 0, 1, 2, 2, 2, 0, 0, 1}, EquipCol[9] = {0, 1, 1, 0, 2, 1, 2, 0, 2};
        const float equipX = l.inventory.x + pad + (innerW - equipW) / 2, equipY = l.inventory.y + pad + 24 + 8;
        for (int i = 0; i < ItemTuning::NumEquipSlots; i++)
            l.equip[static_cast<size_t>(i)] = {equipX + static_cast<float>(EquipCol[i]) * (Tuning::EquipCellW + 6) + 3,
                                               equipY + static_cast<float>(EquipRow[i]) * (Tuning::EquipCellH + 6) + 3, Tuning::EquipCellW, Tuning::EquipCellH};
        l.invStatsY = equipY + equipH + 8;
        const float bagX = l.inventory.x + pad + (innerW - bagWidth) / 2, bagY = l.invStatsY + 30 + 10;
        l.bag.clear();
        for (int i = 0; i < capacity; i++)
            l.bag.push_back({bagX + static_cast<float>(i % Tuning::BagColumns) * (Tuning::BagCell + 2) + 1,
                             bagY + static_cast<float>(i / Tuning::BagColumns) * (Tuning::BagCell + 2) + 1, Tuning::BagCell, Tuning::BagCell});
        l.invHelpY = bagY + static_cast<float>(bagRows) * (Tuning::BagCell + 2) + 8;

        // Character: left side.
        const float charW = 470;
        l.character = {24, std::max(10.0f, (h - 200 - 540) / 2), charW, 540};
        l.statsTop = l.character.y + pad + 60;
        for (int i = 0; i < NumHeroStats; i++) l.statPlus[static_cast<size_t>(i)] = {l.character.x + pad, l.statsTop + 26 + static_cast<float>(i) * 44, 22, 22};
        l.skillsTop = l.statsTop + 26 + NumHeroStats * 44 + 40;
        for (int i = 0; i < MaxHeroSkills; i++) l.skillPlus[static_cast<size_t>(i)] = {l.character.x + pad, l.skillsTop + 26 + static_cast<float>(i) * 52, 22, 22};

        // Shop: left side.
        const float shopInner = Tuning::ShopColumns * (Tuning::ShopCell + 2);
        l.shop = {24, l.inventory.y, shopInner + 2 * pad, 0};
        const float stockY = l.shop.y + pad + 24 + 6 + 44 + 8;
        l.stock.clear();
        for (int i = 0; i < Tuning::ShopCells; i++)
            l.stock.push_back({l.shop.x + pad + static_cast<float>(i % Tuning::ShopColumns) * (Tuning::ShopCell + 2) + 1,
                               stockY + static_cast<float>(i / Tuning::ShopColumns) * (Tuning::ShopCell + 2) + 1, Tuning::ShopCell, Tuning::ShopCell});
        l.shopPotionsY = stockY + (Tuning::ShopCells / Tuning::ShopColumns) * (Tuning::ShopCell + 2) + 10;
        l.potions.clear();
        const auto& potions = game_.data().items().potions;
        for (size_t i = 0; i < potions.size(); i++) l.potions.push_back({l.shop.x + pad + static_cast<float>(i) * 50, l.shopPotionsY + 20, 46, 46});
        l.shop.h = l.shopPotionsY + 20 + 46 + 10 + 14 + pad - l.shop.y;

        l.menu = {(w - 300) / 2, (h - 190) / 2, 300, 190};
        l.menuResume = {l.menu.x + 40, l.menu.y + 60, 220, 40};
        l.menuQuit = {l.menu.x + 40, l.menu.y + 115, 220, 40};
        l.end = {(w - 640) / 2, (h - 360) / 2, 640, 360};
        l.endContinue = {l.end.x + 90, l.end.bottom() - 70, 210, 40};
        l.endQuit = {l.end.right() - 300, l.end.bottom() - 70, 210, 40};
    }

    bool overUi(float x, float y) const {
        const Layout& l = layout_;
        if (inventory_ && l.inventory.contains(x, y)) return true;
        if (character_ && l.character.contains(x, y)) return true;
        if (shop_ >= 0 && l.shop.contains(x, y)) return true;
        if (l.leftSkill.contains(x, y) || l.rightSkill.contains(x, y)) return true;
        if (popup_)
            for (const auto& p : l.popup)
                if (p.contains(x, y)) return true;
        for (const auto& b : l.belt)
            if (b.contains(x, y)) return true;
        if (pointsVisible_ && l.newPoints.contains(x, y)) return true;
        return false;
    }

    void setMenu(bool open) {
        menu_ = open;
        controller_.setInputBlocked(open);
        if (open) controller_.stop();
    }

    void closeShop() { shop_ = -1; }

    const Snapshot* snapshot() const { return game_.latest(); }

    bool click() {
        const Layout& l = layout_;
        const Snapshot* s = snapshot();
        if (s == nullptr) return false;
        // HUD.
        if (l.rightSkill.contains(px_, py_)) {
            popup_ = !popup_;
            return true;
        }
        if (popup_) {
            for (size_t i = 0; i < l.popup.size(); i++)
                if (l.popup[i].contains(px_, py_)) {
                    if (i > 0 && s->self.skillRanks[i - 1] > 0) controller_.selectSkill(static_cast<int>(i) - 1);
                    popup_ = false;
                    return true;
                }
        }
        if (l.leftSkill.contains(px_, py_)) return true;
        for (size_t i = 0; i < l.belt.size(); i++)
            if (l.belt[i].contains(px_, py_)) {
                if (i < s->self.belt.size() && !s->self.belt[i].empty()) game_.request({ClientMessage::UsePotion, static_cast<uint8_t>(i), 0});
                return true;
            }
        if (pointsVisible_ && l.newPoints.contains(px_, py_)) {
            character_ = true;
            closeShop();
            return true;
        }
        // Panels.
        if (inventory_ && l.inventory.contains(px_, py_)) {
            for (int i = 0; i < ItemTuning::NumEquipSlots; i++)
                if (l.equip[static_cast<size_t>(i)].contains(px_, py_) && s->self.equipped[static_cast<size_t>(i)].valid())
                    game_.request({ClientMessage::Unequip, static_cast<uint8_t>(i), 0});
            for (size_t i = 0; i < l.bag.size() && i < s->self.bag.size(); i++) {
                if (!l.bag[i].contains(px_, py_)) continue;
                const uint32_t uid = s->self.bag[i].uid;
                if (shop_ >= 0) game_.request({ClientMessage::Sell, static_cast<uint8_t>(shop_), uid});
                else if (ctrl_) game_.request({ClientMessage::Drop, 0, uid});
                else game_.request({ClientMessage::Equip, 0, uid});
            }
            return true;
        }
        if (character_ && l.character.contains(px_, py_)) {
            for (int i = 0; i < NumHeroStats; i++)
                if (l.statPlus[static_cast<size_t>(i)].contains(px_, py_) && s->self.statPoints > 0)
                    game_.request({ClientMessage::SpendStat, static_cast<uint8_t>(i), 0});
            for (int i = 0; i < MaxHeroSkills; i++)
                if (l.skillPlus[static_cast<size_t>(i)].contains(px_, py_) && s->self.skillPoints > 0)
                    game_.request({ClientMessage::SpendSkill, static_cast<uint8_t>(i), 0});
            return true;
        }
        if (shop_ >= 0 && l.shop.contains(px_, py_)) {
            if (const SnapshotNpc* n = vendor(*s)) {
                for (size_t i = 0; i < l.stock.size() && i < n->stock.size(); i++)
                    if (l.stock[i].contains(px_, py_)) game_.request({ClientMessage::Buy, static_cast<uint8_t>(shop_), n->stock[i].uid});
                const auto& sold = game_.data().npcs()[static_cast<size_t>(shop_)].potions;
                for (size_t i = 0; i < l.potions.size(); i++)
                    if (l.potions[i].contains(px_, py_) && std::find(sold.begin(), sold.end(), game_.data().items().potions[i].id) != sold.end())
                        game_.request({ClientMessage::BuyPotion, static_cast<uint8_t>(shop_), static_cast<uint32_t>(i)});
            }
            return true;
        }
        // Item labels on the ground: walk there and pick it up.
        for (auto it = labels_.rbegin(); it != labels_.rend(); ++it)
            if (it->box.contains(px_, py_)) {
                controller_.pickUp(static_cast<uint16_t>(it->id));
                return true;
            }
        return false;
    }

    const SnapshotNpc* vendor(const Snapshot& s) const {
        for (const SnapshotNpc& n : s.npcs)
            if (n.npc == shop_) return &n;
        return nullptr;
    }

    /// The shop closes when the hero walks away, dies or leaves town.
    void trackShop(const Snapshot& s, const SnapshotHero& hero) {
        if (shop_ < 0) return;
        const World* world = game_.world();
        if (world == nullptr || hero.dead || hero.region != 0 || vendor(s) == nullptr) {
            closeShop();
            return;
        }
        const NpcDef& def = game_.data().npcs()[static_cast<size_t>(shop_)];
        const Point at = world->hubLocal(static_cast<int>(roundNum(def.position.x)), static_cast<int>(roundNum(def.position.y)));
        const Point me = Motion<S>::toPoint(game_.localHero().position);
        const float range = ui::value(def.talkRange) + 300;
        if (std::hypot(static_cast<float>(me.x - at.x), static_cast<float>(me.y - at.y)) > range) {
            closeShop();
            inventory_ = false;
        }
    }

    void heardFeedback() {
        for (const auto& f : game_.feedback()) {
            switch (f.what) {
            case Feedback::BagFull: toast("No room for that", ui::bad()); break;
            case Feedback::NoGold: toast("Not enough gold", ui::bad()); break;
            case Feedback::LevelUp: toast("You have reached level " + std::to_string(f.arg), ui::title()); break;
            default: break;
            }
        }
        game_.clearFeedback();
    }

    void toast(std::string text, ui::Color color) {
        toasts_.push_back({std::move(text), color, now_});
        if (toasts_.size() > 4) toasts_.erase(toasts_.begin());
    }

    // ---- world labels --------------------------------------------------------------------------

    struct LabelBox {
        int id;
        ui::Rect box;
    };

    void drawNpcNames(bg::IRenderer& r, std::span<const ScreenAnchor> npcs) {
        const auto& defs = game_.data().npcs();
        for (const ScreenAnchor& a : npcs) {
            if (!a.onScreen || a.id < 0 || a.id >= static_cast<int>(defs.size()) || !defs[static_cast<size_t>(a.id)].showName) continue;
            const bool hovered = controller_.hoveredNpc() == a.id;
            text_.draw(r, a.x, a.y - 22, defs[static_cast<size_t>(a.id)].displayName, 2, hovered ? ui::Color{255, 235, 180, 255} : ui::Color{240, 200, 120, 255},
                       Align::Center);
        }
    }

    /// Item names over items on the ground, nearest the bottom first; overlapping ones stack up (D2).
    void drawLabels(bg::IRenderer& r, const Snapshot& s, std::span<const ScreenAnchor> anchors) {
        labels_.clear();
        struct Placed {
            const SnapshotGroundItem* item;
            float x, y;
        };
        std::vector<Placed> order;
        for (const ScreenAnchor& a : anchors) {
            if (!a.onScreen) continue;
            for (const SnapshotGroundItem& g : s.groundItems)
                if (g.id == a.id) order.push_back({&g, a.x, a.y});
        }
        std::sort(order.begin(), order.end(), [](const Placed& a, const Placed& b) { return a.y > b.y; });
        std::vector<ui::Rect> placed;
        for (const Placed& p : order) {
            const float width = static_cast<float>(text_.measure(p.item->item.name, 1)) + 12, height = 14;
            float y = p.y;
            ui::Rect box{p.x - width / 2, y - height, width, height};
            for (int attempt = 0; attempt < 24; attempt++) {
                box = {p.x - width / 2, y - height, width, height};
                const bool overlaps = std::any_of(placed.begin(), placed.end(), [&](const ui::Rect& o) {
                    return box.x < o.right() && o.x < box.right() && box.y < o.bottom() && o.y < box.bottom();
                });
                if (!overlaps) break;
                y -= height + 2;
            }
            placed.push_back(box);
            labels_.push_back({p.item->id, box});
            const bool hovered = box.contains(px_, py_) && !overUi(px_, py_);
            r.fillRect(box.x, box.y, box.w, box.h, hovered ? ui::Color{40, 36, 60, 220} : ui::Color{0, 0, 0, 178});
            text_.draw(r, box.x + 6, box.y + 3, p.item->item.name, 1, ui::itemColor(game_.data(), p.item->item), Align::Left, false);
            if (hovered && p.item->item.kind != ItemKind::Gold) hoveredItem_ = &p.item->item;
        }
    }

    // ---- HUD -------------------------------------------------------------------------------------

    void drawSkillIcon(bg::IRenderer& r, const ui::Rect& box, int slot, const Snapshot& s, const SnapshotHero& hero, const std::string& hotkey) {
        const AbilityStats* a = ability(slot);
        const bool learned = slot == 0 || (slot - 1 < MaxHeroSkills && s.self.skillRanks[static_cast<size_t>(slot - 1)] > 0);
        const ui::Color fill = a != nullptr ? ui::lin(a->iconColor, learned ? 1.0f : 0.25f) : ui::Color{40, 40, 40, 255};
        ui::frame(r, box, fill, box.contains(px_, py_) ? ui::lin(0.9f, 0.8f, 0.5f) : ui::lin(0.35f, 0.3f, 0.22f), 2);
        if (a != nullptr) {
            const bool affordable = ui::value(a->manaCost) <= static_cast<float>(hero.mana) + 0.01f;
            const int scale = box.w >= 60 ? 3 : 2;
            text_.draw(r, box.x + box.w / 2, box.y + box.h / 2 - static_cast<float>(scale) * 4, a->shortName, scale, affordable ? ui::text() : ui::bad(), Align::Center);
        }
        const uint16_t left = s.self.cooldownTicks[static_cast<size_t>(slot)], full = s.self.cooldownTotal[static_cast<size_t>(slot)];
        if (left > 0 && full > 0) r.fillRect(box.x, box.y, box.w, box.h * static_cast<float>(left) / full, {0, 0, 0, 166});
        if (!hotkey.empty()) text_.draw(r, box.right() - 3, box.bottom() - 12, hotkey, 1, ui::lin(0.9f, 0.85f, 0.5f), Align::Right);
    }

    const AbilityStats* ability(int slot) const {
        if (slot == 0) return game_.data().findAbility("BasicAttack");
        const auto& skills = game_.data().progression().skills;
        return slot - 1 < static_cast<int>(skills.size()) ? game_.data().findAbility(skills[static_cast<size_t>(slot - 1)].ability) : nullptr;
    }

    std::string hotkeyOf(int skill) const {
        for (int i = 0; i < ControllerTuning::NumHotkeys; i++)
            if (controller_.hotkey(i) == skill) return "F" + std::to_string(i + 1);
        return {};
    }

    void drawHud(bg::IRenderer& r, const Snapshot& s, const SnapshotHero& hero, uint32_t nowMs) {
        const Layout& l = layout_;
        const float g = Tuning::GlobeRadius;
        const float lifeX = 24 + g, manaX = w_ - 24 - g, globeY = h_ - 20 - g;
        ui::globe(r, lifeX, globeY, g, hero.maxHealth > 0 ? static_cast<float>(hero.health) / hero.maxHealth : 0, ui::lin(0.6f, 0.03f, 0.03f));
        ui::globe(r, manaX, globeY, g, hero.maxMana > 0 ? static_cast<float>(hero.mana) / hero.maxMana : 0, ui::lin(0.08f, 0.15f, 0.65f));
        text_.draw(r, lifeX, globeY - g - 22, "Life " + std::to_string(hero.health) + "/" + std::to_string(hero.maxHealth), 1, ui::text(), Align::Center);
        text_.draw(r, manaX, globeY - g - 22, "Mana " + std::to_string(hero.mana) + "/" + std::to_string(hero.maxMana), 1, ui::text(), Align::Center);

        drawSkillIcon(r, l.leftSkill, 0, s, hero, "");
        drawSkillIcon(r, l.rightSkill, controller_.selectedSkill() + 1, s, hero, hotkeyOf(controller_.selectedSkill()));
        if (popup_)
            for (size_t i = 1; i < l.popup.size(); i++) drawSkillIcon(r, l.popup[i], static_cast<int>(i), s, hero, hotkeyOf(static_cast<int>(i) - 1));

        // Belt.
        const auto& potions = game_.data().items().potions;
        for (size_t i = 0; i < l.belt.size(); i++) {
            const BeltSlot slot = i < s.self.belt.size() ? s.self.belt[i] : BeltSlot{};
            const ui::Color fill = slot.empty() ? ui::Color{0, 0, 0, 153} : ui::lin(potions[static_cast<size_t>(slot.potion)].color, 0.8f, 0.85f);
            ui::frame(r, l.belt[i], fill, ui::lin(0.25f, 0.22f, 0.17f), 1);
            text_.draw(r, l.belt[i].x + 3, l.belt[i].y + 3, std::to_string(i + 1), 1, ui::lin(0.7f, 0.68f, 0.6f), Align::Left, false);
            if (!slot.empty()) text_.draw(r, l.belt[i].right() - 3, l.belt[i].bottom() - 14, std::to_string(slot.count), 1, {255, 255, 255, 255}, Align::Right);
            if (!slot.empty() && l.belt[i].contains(px_, py_)) {
                static Item shown;
                shown = {};
                shown.uid = 1;
                shown.kind = ItemKind::Potion;
                shown.base = slot.potion;
                shown.name = potions[static_cast<size_t>(slot.potion)].displayName;
                hoveredItem_ = &shown;
            }
        }

        // Level and experience.
        const ProgressionDef& p = game_.data().progression();
        const int level = hero.level;
        const int64_t from = p.xpToReach(level), to = p.xpToReach(level + 1);
        const float ratio = level >= p.maxLevel || to <= from ? 1.0f : std::clamp(static_cast<float>(static_cast<int64_t>(s.self.xp) - from) / static_cast<float>(to - from), 0.0f, 1.0f);
        text_.draw(r, w_ / 2, l.xpBar.y - 15, "Level " + std::to_string(level), 1, ui::text(), Align::Center);
        r.fillRect(l.xpBar.x, l.xpBar.y, l.xpBar.w, l.xpBar.h, {0, 0, 0, 191});
        r.fillRect(l.xpBar.x, l.xpBar.y, l.xpBar.w * ratio, l.xpBar.h, ui::lin(0.75f, 0.6f, 0.25f));
        if (l.xpBar.contains(px_, py_) || ui::Rect{l.xpBar.x, l.xpBar.y - 16, l.xpBar.w, 22}.contains(px_, py_))
            text_.draw(r, w_ / 2, l.xpBar.y - 30, "Experience " + std::to_string(s.self.xp) + " / " + std::to_string(to), 1, ui::text(), Align::Center);
        pointsVisible_ = (s.self.statPoints > 0 || s.self.skillPoints > 0) && !character_;
        if (pointsVisible_) {
            ui::frame(r, l.newPoints, ui::lin(0.2f, 0.15f, 0.05f, 0.9f), l.newPoints.contains(px_, py_) ? ui::Color{255, 240, 200, 255} : ui::lin(0.9f, 0.75f, 0.45f), 1);
            text_.draw(r, w_ / 2, l.newPoints.y + 6, "New points (C)", 2, ui::lin(0.95f, 0.8f, 0.45f), Align::Center);
        }

        // The hovered (or attacked) enemy: name and life, top centre; the boss's whenever it is around.
        const SnapshotEnemy* shown = nullptr;
        const uint16_t hovered = controller_.hoveredEnemy() != 0 ? controller_.hoveredEnemy() : controller_.attackTarget();
        for (const SnapshotEnemy& e : s.enemies)
            if (!e.dead && (e.id == hovered || (shown == nullptr && e.boss))) shown = &e;
        if (shown != nullptr && shown->maxHealth > 0) {
            const CharacterStats& c = game_.data().characters()[shown->character];
            text_.draw(r, w_ / 2, 24, c.displayName, 2, shown->boss ? ui::lin(0.85f, 0.7f, 0.35f) : ui::lin(0.9f, 0.85f, 0.75f), Align::Center);
            const float bx = w_ / 2 - Tuning::TargetBarWidth / 2;
            r.fillRect(bx, 50, Tuning::TargetBarWidth, 12, {0, 0, 0, 191});
            r.fillRect(bx, 50, Tuning::TargetBarWidth * static_cast<float>(shown->health) / shown->maxHealth, 12, ui::lin(0.6f, 0.03f, 0.03f));
        }

        // The region's name for a moment after arriving (and while the automap is open).
        const uint32_t since = nowMs - game_.lastTravelAt();
        const World* world = game_.world();
        if (world != nullptr && (since < 3500 || automap_)) {
            const float a = automap_ ? 1.0f : since < 2500 ? 1.0f : 1.0f - static_cast<float>(since - 2500) / 1000.0f;
            text_.draw(r, w_ - 24, 20, world->region(hero.region).displayName, 2, {240, 210, 150, static_cast<uint8_t>(255 * a)}, Align::Right);
        }
        if (s.self.gold > 0 && inventory_) {
        }
    }

    void drawToasts(bg::IRenderer& r, uint32_t nowMs) {
        toasts_.erase(std::remove_if(toasts_.begin(), toasts_.end(), [&](const ui::Toast& t) { return nowMs - t.at > Tuning::ToastMs; }), toasts_.end());
        float y = h_ * 0.62f;
        for (const ui::Toast& t : toasts_) {
            const float age = static_cast<float>(nowMs - t.at) / Tuning::ToastMs;
            ui::Color c = t.color;
            c.a = static_cast<uint8_t>(255 * std::clamp((1 - age) * 3, 0.0f, 1.0f));
            text_.draw(r, w_ / 2, y, t.text, 2, c, Align::Center);
            y += 24;
        }
    }

    void drawBanners(bg::IRenderer& r, const Snapshot& s, const SnapshotHero& hero, uint32_t nowMs) {
        if (hero.dead) {
            r.fillRect(0, 0, w_, h_, {90, 0, 0, 90});
            text_.draw(r, w_ / 2, h_ * 0.3f, "You have died", 5, ui::lin(0.8f, 0.1f, 0.08f), Align::Center);
            const float seconds = static_cast<float>(s.self.respawnTicks) / Config::TicksPerSecond;
            char buffer[64];
            std::snprintf(buffer, sizeof buffer, "Returning to %s in %.0f", game_.data().hub().displayName.c_str(), static_cast<double>(std::ceil(seconds)));
            text_.draw(r, w_ / 2, h_ * 0.3f + 70, buffer, 2, ui::text(), Align::Center);
        }
        const uint32_t sinceVictory = nowMs - game_.bossSlainAt();
        if (game_.bossSlain() >= 0 && game_.bossSlainAt() != 0 && sinceVictory < 7000) {
            const float a = sinceVictory < 6000 ? 1.0f : 1.0f - static_cast<float>(sinceVictory - 6000) / 1000.0f;
            const auto alpha = static_cast<uint8_t>(255 * a);
            const auto& chars = game_.data().characters();
            const std::string name = game_.bossSlain() < static_cast<int>(chars.size()) ? chars[static_cast<size_t>(game_.bossSlain())].displayName : "The boss";
            ui::Color gold = ui::lin(0.95f, 0.75f, 0.3f);
            gold.a = alpha;
            text_.draw(r, w_ / 2, h_ * 0.22f, "Victory!", 6, gold, Align::Center);
            text_.draw(r, w_ / 2, h_ * 0.22f + 80, name + " has been slain. A portal to " + game_.data().hub().displayName + " has opened.", 2,
                       {230, 220, 200, alpha}, Align::Center);
        }
    }

    // ---- panels ------------------------------------------------------------------------------------

    void panel(bg::IRenderer& r, const ui::Rect& b, const std::string& heading) {
        ui::frame(r, b, ui::panelFill(), ui::rim(), 2);
        if (!heading.empty()) text_.draw(r, b.x + b.w / 2, b.y + 14, heading, 2, ui::title(), Align::Center);
    }

    void itemCell(bg::IRenderer& r, const ui::Rect& box, const Item* item, const std::string& emptyText, const std::string& price) {
        const bool hovered = box.contains(px_, py_);
        if (item == nullptr || !item->valid()) {
            ui::frame(r, box, ui::emptyFill(), hovered ? ui::lin(0.5f, 0.45f, 0.35f) : ui::rim(), 1);
            if (!emptyText.empty()) text_.draw(r, box.x + box.w / 2, box.y + box.h / 2 - 5, emptyText, 1, ui::dim(), Align::Center, false);
            return;
        }
        ui::Color outline = ui::itemColor(game_.data(), *item);
        if (!hovered) outline = outline.scale(0.8f);
        ui::frame(r, box, ui::itemFill(game_.data(), *item), outline, hovered ? 2.0f : 1.5f);
        text_.draw(r, box.x + box.w / 2, box.y + box.h / 2 - 8, ui::shortName(game_.data(), *item), 2, ui::itemColor(game_.data(), *item), Align::Center);
        if (hovered) {
            hoveredItem_ = item;
            priceLine_ = price;
        }
    }

    void drawInventory(bg::IRenderer& r, const Snapshot& s, const SnapshotHero& hero) {
        const Layout& l = layout_;
        panel(r, l.inventory, "Inventory");
        for (int i = 0; i < ItemTuning::NumEquipSlots; i++) itemCell(r, l.equip[static_cast<size_t>(i)], &s.self.equipped[static_cast<size_t>(i)], slotName(i), "");
        const float armorScale = std::max(ui::value(game_.data().items().armorScale), 1.0f);
        const float armor = s.self.armor;
        const int reduction = static_cast<int>(std::lround(100.0f * armor / (armorScale + armor)));
        const std::string line1 = "Damage +" + std::to_string(s.self.damageBonus) + "    Armor " + std::to_string(s.self.armor) + " (-" + std::to_string(reduction) +
                                  "% damage taken)";
        const std::string line2 = "Life " + std::to_string(hero.health) + " / " + std::to_string(hero.maxHealth) + "    Mana " + std::to_string(hero.mana) + " / " +
                                  std::to_string(hero.maxMana);
        text_.draw(r, l.inventory.x + l.inventory.w / 2, l.invStatsY, line1, 1, ui::text(), Align::Center);
        text_.draw(r, l.inventory.x + l.inventory.w / 2, l.invStatsY + 13, line2, 1, ui::text(), Align::Center);
        text_.draw(r, l.inventory.x + l.inventory.w / 2, l.invStatsY + 26, "Gold " + std::to_string(s.self.gold), 1, ui::goldColor(), Align::Center);
        for (size_t i = 0; i < l.bag.size(); i++) {
            const Item* item = i < s.self.bag.size() ? &s.self.bag[i] : nullptr;
            const std::string price = shop_ >= 0 && item != nullptr ? "Sell: " + std::to_string(items::sellPrice(game_.data(), *item)) + " gold" : "";
            itemCell(r, l.bag[i], item, "", price);
        }
        text_.draw(r, l.inventory.x + l.inventory.w / 2, l.invHelpY, shop_ >= 0 ? "Click a bag item: sell    Esc: close" : "Click: equip / take off    Ctrl+click: drop    I: close",
                   1, ui::dim(), Align::Center, false);
    }

    void plusButton(bg::IRenderer& r, const ui::Rect& b, bool visible) {
        if (!visible) return;
        ui::frame(r, b, ui::lin(0.2f, 0.15f, 0.05f, 0.9f), b.contains(px_, py_) ? ui::Color{255, 240, 200, 255} : ui::lin(0.9f, 0.75f, 0.45f), 1);
        text_.draw(r, b.x + b.w / 2 + 1, b.y + 4, "+", 2, ui::lin(0.95f, 0.8f, 0.45f), Align::Center, false);
    }

    void drawCharacter(bg::IRenderer& r, const Snapshot& s, const SnapshotHero& hero) {
        const Layout& l = layout_;
        const GameData& data = game_.data();
        const ProgressionDef& p = data.progression();
        panel(r, l.character, "");
        const float x = l.character.x + 14, nameX = x + 32;
        const std::string& name = data.character("Hero").displayName;
        if (hero.level >= p.maxLevel) {
            text_.draw(r, x, l.character.y + 14, name + " - Level " + std::to_string(hero.level) + " (max)", 2, ui::title());
        } else {
            text_.draw(r, x, l.character.y + 14, name + " - Level " + std::to_string(hero.level), 2, ui::title());
            text_.draw(r, x, l.character.y + 38, "Experience " + std::to_string(s.self.xp) + " / " + std::to_string(p.xpToReach(hero.level + 1)), 1, ui::text());
        }
        text_.draw(r, x, l.statsTop, s.self.statPoints > 0 ? "Attributes - " + std::to_string(s.self.statPoints) + " points to spend" : "Attributes", 2, ui::good());
        const std::string infoText[NumHeroStats] = {"+" + ui::formatNum(p.damagePerStrength) + " damage per point", "+" + ui::formatNum(p.armorPerDexterity) + " armor per point",
                                                    "+" + ui::formatNum(p.lifePerVitality) + " life per point", "+" + ui::formatNum(p.manaPerEnergy) + " mana per point"};
        for (int i = 0; i < NumHeroStats; i++) {
            const ui::Rect& plus = l.statPlus[static_cast<size_t>(i)];
            plusButton(r, plus, s.self.statPoints > 0);
            text_.draw(r, nameX, plus.y + 3, toString(static_cast<HeroStat>(i)), 2, ui::text());
            text_.draw(r, nameX + 160, plus.y + 3, std::to_string(s.self.stats[static_cast<size_t>(i)]), 2, ui::text());
            text_.draw(r, nameX + 210, plus.y + 7, infoText[i], 1, ui::dim());
        }
        text_.draw(r, x, l.statsTop + 26 + NumHeroStats * 44 + 2,
                   "Damage +" + std::to_string(s.self.damageBonus) + "    Armor " + std::to_string(s.self.armor) + "    Life " + std::to_string(hero.maxHealth) + "    Mana " +
                       std::to_string(hero.maxMana),
                   1, ui::text());
        text_.draw(r, x, l.skillsTop, s.self.skillPoints > 0 ? "Skills - " + std::to_string(s.self.skillPoints) + " points to spend" : "Skills", 2, ui::good());
        for (int i = 0; i < MaxHeroSkills && i < static_cast<int>(p.skills.size()); i++) {
            const SkillDef& skill = p.skills[static_cast<size_t>(i)];
            const AbilityStats* a = data.findAbility(skill.ability);
            const int rank = s.self.skillRanks[static_cast<size_t>(i)];
            const bool locked = hero.level < skill.requiredLevel;
            const ui::Rect& plus = l.skillPlus[static_cast<size_t>(i)];
            plusButton(r, plus, s.self.skillPoints > 0 && !locked && rank < skill.maxRank);
            text_.draw(r, nameX, plus.y + 3, a != nullptr && !a->displayName.empty() ? a->displayName : skill.ability, 2, rank > 0 ? ui::text() : ui::dim());
            text_.draw(r, nameX + 160, plus.y + 3, locked ? "Level " + std::to_string(skill.requiredLevel) : "Rank " + std::to_string(rank) + " / " + std::to_string(skill.maxRank), 2,
                       locked ? ui::dim() : ui::text());
            if (a == nullptr) continue;
            std::string infoLine = skill.description;
            const float heroScale = ui::value(data.character("Hero").damageScale);
            if (a->damage.num > 0) {
                const auto at = [&](int k) { return static_cast<int>(std::lround(ui::value(a->damage) * heroScale * (1 + ui::value(a->damagePerRank) * static_cast<float>(std::max(k - 1, 0))))); };
                infoLine = rank > 0 ? "Damage " + std::to_string(at(rank)) + " (next rank " + std::to_string(at(rank + 1)) + ")" : skill.description + " Damage " + std::to_string(at(1));
            } else if (a->heal.num > 0) {
                const auto at = [&](int k) { return static_cast<int>(std::lround(ui::value(a->heal) * (1 + ui::value(a->healPerRank) * static_cast<float>(std::max(k - 1, 0))))); };
                infoLine = rank > 0 ? "Heals " + std::to_string(at(rank)) + " (next rank " + std::to_string(at(rank + 1)) + ")" : skill.description + " Heals " + std::to_string(at(1));
            }
            text_.draw(r, nameX, plus.y + 26, infoLine + "    Mana " + ui::formatNum(a->manaCost), 1, ui::dim());
        }
        text_.draw(r, x, l.character.bottom() - 24, "C / T: close", 1, ui::dim(), Align::Left, false);
    }

    void drawShop(bg::IRenderer& r, const Snapshot& s) {
        const Layout& l = layout_;
        const SnapshotNpc* n = vendor(s);
        if (n == nullptr) return;
        const GameData& data = game_.data();
        const NpcDef& def = data.npcs()[static_cast<size_t>(shop_)];
        panel(r, l.shop, def.displayName);
        text_.drawWrapped(r, l.shop.x + 14, l.shop.y + 14 + 26, "\"" + greeting_ + "\"", 1, ui::info(), static_cast<int>(l.shop.w - 28));
        for (size_t i = 0; i < l.stock.size(); i++) {
            const Item* item = i < n->stock.size() ? &n->stock[i] : nullptr;
            itemCell(r, l.stock[i], item, "", item != nullptr ? "Buy: " + std::to_string(items::price(data, *item)) + " gold" : "");
        }
        text_.draw(r, l.shop.x + 14, l.shopPotionsY, "Potions", 2, ui::title());
        const auto& potions = data.items().potions;
        for (size_t i = 0; i < l.potions.size(); i++) {
            if (std::find(def.potions.begin(), def.potions.end(), potions[i].id) == def.potions.end()) continue;
            const ui::Rect& b = l.potions[i];
            ui::frame(r, b, ui::lin(potions[i].color, 0.8f, 0.95f), b.contains(px_, py_) ? ui::Color{255, 240, 200, 255} : ui::rim(), b.contains(px_, py_) ? 2.0f : 1.0f);
            if (b.contains(px_, py_)) {
                static Item shown;
                shown = {};
                shown.uid = 1;
                shown.kind = ItemKind::Potion;
                shown.base = static_cast<int16_t>(i);
                shown.name = potions[i].displayName;
                hoveredItem_ = &shown;
                priceLine_ = "Buy: " + std::to_string(std::max(potions[i].price, 1)) + " gold";
            }
        }
        text_.draw(r, l.shop.x + 14, l.shop.bottom() - 24, "Click: buy    Gold " + std::to_string(s.self.gold), 1, ui::goldColor(), Align::Left, false);
    }

    void drawTooltip(bg::IRenderer& r, const Item& item, const std::string& price) {
        const auto lines = ui::tooltip(game_.data(), item, price);
        float width = 0, height = 0;
        for (const auto& line : lines) {
            width = std::max(width, static_cast<float>(text_.measure(line.text, line.scale)));
            height += static_cast<float>(text_.lineHeight(line.scale)) + 2;
        }
        width += 20;
        height += 12;
        float x = px_ + 18, y = py_ + 18;
        if (x + width > w_ - 4) x = px_ - width - 8;
        if (y + height > h_ - 4) y = std::max(4.0f, h_ - 4 - height);
        r.fillRect(x, y, width, height, {0, 0, 0, 230});
        float ly = y + 6;
        for (const auto& line : lines) {
            text_.draw(r, x + width / 2, ly, line.text, line.scale, line.color, Align::Center);
            ly += static_cast<float>(text_.lineHeight(line.scale)) + 2;
        }
    }

    void button(bg::IRenderer& r, const ui::Rect& b, const std::string& label) {
        const bool hovered = b.contains(px_, py_);
        ui::frame(r, b, hovered ? ui::lin(0.12f, 0.09f, 0.04f, 0.95f) : ui::lin(0.05f, 0.04f, 0.03f, 0.95f), hovered ? ui::lin(0.9f, 0.8f, 0.5f) : ui::rim(), 2);
        text_.draw(r, b.x + b.w / 2, b.y + b.h / 2 - 9, label, 2, hovered ? ui::Color{255, 240, 200, 255} : ui::text(), Align::Center);
    }

    void drawMenu(bg::IRenderer& r) {
        r.fillRect(0, 0, w_, h_, {0, 0, 0, 120});
        panel(r, layout_.menu, "Andesite Sun");
        button(r, layout_.menuResume, "Resume");
        button(r, layout_.menuQuit, "Leave Game");
    }

    void drawGameEnd(bg::IRenderer& r) {
        const EndingDef ending = game_.data().activeEnding();
        r.fillRect(0, 0, w_, h_, {0, 0, 0, 200});
        const ui::Rect& b = layout_.end;
        text_.draw(r, b.x + b.w / 2, b.y + 20, ending.title.empty() ? "Thank you for playing" : ending.title, 4, ui::lin(0.93f, 0.8f, 0.55f), Align::Center);
        text_.drawWrapped(r, b.x + b.w / 2, b.y + 90, ending.message, 2, ui::text(), static_cast<int>(b.w - 40), Align::Center);
        button(r, layout_.endContinue, "Keep playing");
        button(r, layout_.endQuit, "Leave Game");
    }

    // ---- the automap (the original's ASAutomap) ------------------------------------------------------

    void drawAutomap(bg::IRenderer& r, const Snapshot& s, const SnapshotHero& hero) {
        const World* world = game_.world();
        if (world == nullptr) return;
        const Region& region = world->region(hero.region);
        const Point me = Motion<S>::toPoint(game_.localHero().position);
        auto& seen = revealed(region);
        // Map projection: the camera's view direction (yaw 45), forward squashed.
        const float cx = w_ / 2, cy = h_ / 2;
        const float k = Tuning::AutomapScale;
        const float rx = std::cos(0.785398f), ry = -std::sin(0.785398f); // camera right in (x, y)
        const float fx = std::cos(0.785398f), fy = std::sin(0.785398f);  // camera forward
        auto project = [&](float x, float y) {
            const float dx = x - static_cast<float>(me.x), dy = y - static_cast<float>(me.y);
            return std::pair<float, float>{cx + (dx * rx + dy * ry) * k, cy - (dx * fx + dy * fy) * Tuning::AutomapSquash * k};
        };
        auto dotLine = [&](float x0, float y0, float x1, float y1, ui::Color c) {
            const auto [ax, ay] = project(x0, y0);
            const auto [bx, by] = project(x1, y1);
            const float length = std::hypot(bx - ax, by - ay);
            const int steps = std::max(1, static_cast<int>(length / 2));
            for (int i = 0; i <= steps; i++) {
                const float t = static_cast<float>(i) / static_cast<float>(steps);
                r.fillRect(ax + (bx - ax) * t - 1, ay + (by - ay) * t - 1, 2, 2, c);
            }
        };
        const ui::Color wall{170, 150, 110, 170};
        if (region.kind == RegionKind::Hub) {
            const float c0 = static_cast<float>(region.ringCenter.x), c1 = static_cast<float>(region.ringCenter.y), radius = static_cast<float>(region.ringRadius);
            for (int i = 0; i < 64; i++) {
                const float a0 = static_cast<float>(i) * 6.2831853f / 64, a1 = static_cast<float>(i + 1) * 6.2831853f / 64;
                dotLine(c0 + std::cos(a0) * radius, c1 + std::sin(a0) * radius, c0 + std::cos(a1) * radius, c1 + std::sin(a1) * radius, wall);
            }
        } else {
            const AreaLayout& l = region.layout;
            const float cell = static_cast<float>(l.cellSize);
            for (int y = 0; y < l.grid.height; y++)
                for (int x = 0; x < l.grid.width; x++) {
                    if (!l.grid.isOpen(x, y) || !seen[static_cast<size_t>(y * l.grid.width + x)]) continue;
                    const float x0 = static_cast<float>(x) * cell, y0 = static_cast<float>(y) * cell, x1 = x0 + cell, y1 = y0 + cell;
                    if (!l.grid.isOpen(x - 1, y)) dotLine(x0, y0, x0, y1, wall);
                    if (!l.grid.isOpen(x + 1, y)) dotLine(x1, y0, x1, y1, wall);
                    if (!l.grid.isOpen(x, y - 1)) dotLine(x0, y0, x1, y0, wall);
                    if (!l.grid.isOpen(x, y + 1)) dotLine(x0, y1, x1, y1, wall);
                }
        }
        for (const Portal& p : world->portals()) {
            if (p.region != region.index) continue;
            const auto [x, y] = project(static_cast<float>(p.position.x), static_cast<float>(p.position.y));
            r.fillRect(x - 4, y - 4, 8, 8, p.sealed ? ui::Color{80, 80, 80, 220} : ui::lin(p.color, 4.0f, 0.95f));
            text_.draw(r, x, y + 6, p.label, 1, {220, 210, 190, 220}, Align::Center);
        }
        for (const SnapshotPortal& p : s.townPortals)
            if (p.region == region.index) {
                const auto [x, y] = project(static_cast<float>(p.x), static_cast<float>(p.y));
                r.fillRect(x - 4, y - 4, 8, 8, {60, 120, 255, 230});
            }
        if (region.kind == RegionKind::Hub)
            for (size_t i = 0; i < game_.data().npcs().size(); i++) {
                const NpcDef& n = game_.data().npcs()[i];
                if (!n.showName) continue;
                const Point at = world->hubLocal(static_cast<int>(roundNum(n.position.x)), static_cast<int>(roundNum(n.position.y)));
                const auto [x, y] = project(static_cast<float>(at.x), static_cast<float>(at.y));
                r.fillRect(x - 3, y - 3, 6, 6, {240, 200, 120, 230});
                text_.draw(r, x, y + 5, n.displayName, 1, {240, 200, 120, 220}, Align::Center);
            }
        for (int id = 0; id < Config::MaxPlayers; id++) {
            const SnapshotHero& h = s.heroes[static_cast<size_t>(id)];
            if (!h.connected || h.region != hero.region) continue;
            const bool self = id == game_.localPlayerId();
            const auto [x, y] = self ? project(static_cast<float>(me.x), static_cast<float>(me.y)) : project(static_cast<float>(h.x) / 16, static_cast<float>(h.y) / 16);
            r.fillRect(x - 3, y - 3, 6, 6, self ? ui::Color{255, 255, 255, 255} : ui::Color{120, 220, 120, 255});
        }
    }

    /// The cells the hero has seen in a region (within RevealRadius of where it has been).
    std::vector<uint8_t>& revealed(const Region& region) {
        auto& seen = revealed_[region.index];
        const AreaLayout& l = region.layout;
        if (l.grid.width == 0) return seen;
        if (seen.size() != static_cast<size_t>(l.grid.width * l.grid.height)) seen.assign(static_cast<size_t>(l.grid.width * l.grid.height), 0);
        return seen;
    }

public:
    /// Marks what the hero sees (call every frame, even with the map closed).
    void reveal(const Region& region, Point at) {
        auto& seen = revealed(region);
        const AreaLayout& l = region.layout;
        if (seen.empty() || l.cellSize <= 0) return;
        const int reach = Tuning::RevealRadius / l.cellSize + 1;
        const int cx = at.x / l.cellSize, cy = at.y / l.cellSize;
        for (int y = std::max(0, cy - reach); y <= std::min(l.grid.height - 1, cy + reach); y++)
            for (int x = std::max(0, cx - reach); x <= std::min(l.grid.width - 1, cx + reach); x++) {
                const float dx = (static_cast<float>(x) + 0.5f) * static_cast<float>(l.cellSize) - static_cast<float>(at.x);
                const float dy = (static_cast<float>(y) + 0.5f) * static_cast<float>(l.cellSize) - static_cast<float>(at.y);
                if (dx * dx + dy * dy <= static_cast<float>(Tuning::RevealRadius) * Tuning::RevealRadius) seen[static_cast<size_t>(y * l.grid.width + x)] = 1;
            }
    }

private:
    ClientGame<S>& game_;
    HeroController<S>& controller_;
    bg::ui::TextPainter text_;
    Layout layout_;
    float w_ = 1280, h_ = 800;
    float px_ = 0, py_ = 0;
    bool ctrl_ = false;
    uint32_t now_ = 0;
    bool inventory_ = false, character_ = false, automap_ = false, menu_ = false, popup_ = false, quit_ = false;
    bool pointsVisible_ = false, talkAtStart_ = false;
    int panelsOpen_ = 0;
    std::function<void(const std::string&)> sound_;
    bool endShown_ = false, endDismissed_ = false;
    int shop_ = -1;
    size_t greetingPick_ = 0;
    std::string greeting_;
    std::vector<LabelBox> labels_;
    const Item* hoveredItem_ = nullptr;
    std::string priceLine_;
    std::vector<ui::Toast> toasts_;
    std::unordered_map<int, std::vector<uint8_t>> revealed_;
};

} // namespace andesite
