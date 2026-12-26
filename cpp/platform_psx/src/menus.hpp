#pragma once
// The screens over the game: items, the character, the shop. The game stands still while one is
// open. What they show and allow follows the PC's panels (andesite/ui.hpp); there is a cursor in
// place of the pointer.
#include <cstdint>

#include "game.hpp"
#include "pad.hpp"
#include "screen.hpp"
#include "style.hpp"

namespace psx {

class Menus {
public:
    enum class Page : uint8_t { None, Inventory, Character, Game, Buy, Sell, Ending };
    /// What only the caller can do.
    enum class Wish : uint8_t { None, Save, Leave, Log };

    Menus(Simulation& sim, const ItemLook& look) : sim_(sim), look_(look) {}

    void open(Page page);
    /// Greets the vendor and shows what they have.
    void openShop(int npc);
    Wish takeWish() {
        const Wish w = wish_;
        wish_ = Wish::None;
        return w;
    }
    bool isOpen() const { return page_ != Page::None; }
    void update(const Pad& pad);
    void draw(Screen& screen);

private:
    /// Something the cursor can be on.
    enum class What : uint8_t { Worn, Bag, Stock, Potion, Stat, Skill, Resume, Music, Effects, Save, Log, Leave };
    struct Cell {
        int16_t x, y;
        uint8_t w, h;
        What what;
        uint8_t index;
    };
    static constexpr int MaxCells = 64, Columns = 10;

    void close();
    void turn(int by);
    void layOut();
    void add(int x, int y, int w, int h, What what, int index);
    void addGrid(int y, What what, int count);
    void move(int dx, int dy);
    void act(bool second);
    bool adjust(int by);
    void request(andesite::ClientMessage type, int small, uint32_t arg);

    const andesite::HeroState<Scalar>& hero() const { return sim_.heroes()[Hero]; }
    const andesite::Npc& vendor() const { return sim_.npcs()[static_cast<size_t>(npc_)]; }
    const andesite::NpcDef& vendorDef() const { return sim_.data().npcs()[static_cast<size_t>(vendor().def)]; }
    /// The item in a cell, or null. Potions for sale are made up in `forSale_`.
    const andesite::Item* itemAt(const Cell& cell);

    void drawItems(Screen& screen);
    void drawDetails(Screen& screen, const andesite::Item& item, int x, const char* heading, int price);
    void drawCharacter(Screen& screen);
    void drawOptions(Screen& screen);
    void drawEnding(Screen& screen);

    Simulation& sim_;
    const ItemLook& look_;
    Page page_ = Page::None;
    Wish wish_ = Wish::None;
    Cell cells_[MaxCells];
    int count_ = 0, cursor_ = 0;
    int npc_ = 0;
    size_t greetings_ = 0;
    const char* greeting_ = "";
    andesite::Item forSale_;
};

} // namespace psx
