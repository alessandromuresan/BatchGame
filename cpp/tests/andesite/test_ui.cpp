// The client's item, NPC and UI paths: walking to an item and picking it up, talking to the
// vendor, the belt keys, and the UI taking clicks before the world.
#include <doctest/doctest.h>

#include "andesite/ui.hpp"
#include "harness.hpp"

using namespace andesite;

template class andesite::GameUi<float>; // every member compiles

namespace {

class NullRenderer final : public bg::IRenderer {
public:
    int width() const override { return 1280; }
    int height() const override { return 800; }
    bg::MeshId uploadMesh(const bg::gfx::MeshData&) override { return 0; }
    void beginFrame(bg::Color, const bg::gfx::Camera&) override {}
    void drawMesh(bg::MeshId, const bg::gfx::Mat4&, bg::Color, float) override {}
    void drawSilhouette(bg::MeshId, const bg::gfx::Mat4&, bg::Color) override {}
    bg::MeshId uploadSkinnedMesh(const bg::gfx::SkinnedMeshData&) override { return 0; }
    void drawSkinned(bg::MeshId, const bg::gfx::Mat4&, std::span<const bg::gfx::Mat4>, bg::Color, float) override {}
    void drawSkinnedSilhouette(bg::MeshId, const bg::gfx::Mat4&, std::span<const bg::gfx::Mat4>, bg::Color) override {}
    void setLighting(const bg::gfx::Lighting&) override {}
    bg::TextureId uploadTexture(const bg::gfx::Image&) override { return 1; }
    void drawImage(bg::TextureId, float, float, float, float, float, float, float, float, bg::Color) override {}
    void fillRect(float, float, float, float, bg::Color) override { rects++; }
    void fillCircle(float, float, float, bg::Color) override {}
    void endFrame() override {}
    int rects = 0;
};

template <bg::SimScalar S>
struct Town {
    atest::Session<S> session{1};
    const GameData& data = atest::gameData();

    Town() { REQUIRE(session.runUntil([&] { return session.client(0).game.hasPrediction() && session.client(0).game.latest() != nullptr; }, 3000)); }
    atest::TestClient<S>& client() { return session.client(0); }
    Point hero() { return Motion<S>::toPoint(client().game.localHero().position); }
    const Snapshot& snapshot() { return *client().game.latest(); }
};

} // namespace

TEST_CASE_TEMPLATE("controller: clicking an item's label walks to it and picks it up", S, bg::Fixed12, float) {
    Town<S> t;
    const Point at = t.hero();
    Item item = items::roll(t.data, 1, t.session.sim().lootRandom(), t.session.sim().uids());
    const std::string name = item.name;
    const uint16_t id = t.session.sim().dropItem(0, {at.x + 500, at.y}, item);
    REQUIRE(id != 0);
    REQUIRE(t.session.runUntil([&] {
        for (const auto& g : t.snapshot().groundItems)
            if (g.id == id) return true;
        return false;
    }, 1000));
    t.client().controller.pickUp(id);
    CHECK(t.client().controller.pendingPickup() == id);
    REQUIRE(t.session.runUntil([&] { return t.snapshot().self.bag.size() == 1; }, 8000));
    CHECK(t.snapshot().self.bag[0].name == name);
    CHECK(t.client().controller.pendingPickup() == 0);
    CHECK(t.session.sim().groundItems().empty());
}

TEST_CASE_TEMPLATE("controller: clicking the vendor walks there, greets and opens the shop", S, bg::Fixed12, float) {
    Town<S> t;
    int talked = -1;
    t.client().controller.setOnTalk([&](int npc) { talked = npc; });
    t.client().controller.talkTo(0);
    REQUIRE(t.session.runUntil([&] { return talked == 0; }, 15000));
    const NpcDef& def = t.data.npcs()[0];
    const Npc& npc = t.session.sim().npcs()[0];
    const Point me = t.hero();
    const double d = std::hypot(static_cast<double>(me.x - npc.position.x), static_cast<double>(me.y - npc.position.y));
    CHECK(d <= static_cast<double>(roundNum(def.talkRange)) + 1);
    REQUIRE(t.session.runUntil([&] { return t.session.sim().npcs()[0].action == Action::Greet; }, 1000));
    t.client().controller.setOnTalk(nullptr);
}

TEST_CASE("controller: the belt keys drink") {
    Town<bg::Fixed12> t;
    const Npc& vendor = t.session.sim().npcs()[0];
    t.session.sim().teleport(0, 0, {vendor.position.x + vendor.radius + 80, vendor.position.y});
    t.session.sim().giveGold(0, 500);
    t.client().game.request({ClientMessage::BuyPotion, 0, static_cast<uint32_t>(items::findPotion(t.data, "HealingPotion"))});
    t.client().game.request({ClientMessage::BuyPotion, 0, static_cast<uint32_t>(items::findPotion(t.data, "HealingPotion"))});
    REQUIRE(t.session.runUntil([&] { return !t.snapshot().self.belt.empty() && t.snapshot().self.belt[0].count == 2; }, 2000));
    t.client().input.press(bg::Key::D1);
    REQUIRE(t.session.runUntil([&] { return t.snapshot().self.belt[0].count == 1; }, 2000));
    t.client().input.press(bg::Key::D2); // an empty slot asks nothing
    t.session.run(300);
    CHECK(t.snapshot().self.belt[0].count == 1);
}

TEST_CASE("ui: panels take clicks before the world") {
    Town<bg::Fixed12> t;
    GameUi<bg::Fixed12> ui(t.client().game, t.client().controller);
    NullRenderer r;
    const auto layout = ui.layout(r.width(), r.height());
    Item sword = items::roll(t.data, 1, t.session.sim().lootRandom(), t.session.sim().uids());
    REQUIRE(t.session.sim().giveItem(0, sword));
    REQUIRE(t.session.runUntil([&] { return t.snapshot().self.bag.size() == 1; }, 1000));
    ui.render(r, t.snapshot(), t.session.clock.now, {}, {});
    CHECK(r.rects > 20); // the HUD drew

    // Open the inventory and click the first bag cell: the item is equipped, the hero stays put.
    t.client().input.press(bg::Key::I);
    t.session.run(50);
    REQUIRE(ui.inventoryOpen());
    const Point before = t.hero();
    const ui::Rect cell = layout.bag[0];
    t.client().input.click({static_cast<int>(cell.x + cell.w / 2), static_cast<int>(cell.y + cell.h / 2)});
    REQUIRE(t.session.runUntil([&] { return t.snapshot().self.bag.empty(); }, 1000));
    const int slot = items::equipSlot(t.data, sword);
    CHECK(t.snapshot().self.equipped[static_cast<size_t>(slot)].uid == sword.uid);
    CHECK(!t.client().controller.destination());
    CHECK(t.hero() == before);

    // Clicking the equipped item takes it off again.
    const ui::Rect worn = layout.equip[static_cast<size_t>(slot)];
    t.client().input.click({static_cast<int>(worn.x + worn.w / 2), static_cast<int>(worn.y + worn.h / 2)});
    REQUIRE(t.session.runUntil([&] { return t.snapshot().self.bag.size() == 1; }, 1000));

    // Escape closes the panel, a second Escape opens the menu (the world is blocked), Leave quits.
    t.client().input.press(bg::Key::Escape);
    t.session.run(50);
    CHECK(!ui.inventoryOpen());
    CHECK(!ui.menuOpen());
    t.client().input.press(bg::Key::Escape);
    t.session.run(50);
    REQUIRE(ui.menuOpen());
    t.client().input.click({static_cast<int>(layout.menuQuit.x + 10), static_cast<int>(layout.menuQuit.y + 10)});
    t.session.run(50);
    CHECK(ui.quitRequested());
}
