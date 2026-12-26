// The client's item, NPC and UI paths: walking to an item and picking it up, talking to the
// vendor, the belt keys, and the UI taking clicks before the world.
#include <doctest/doctest.h>

#include <filesystem>
#include <fstream>
#include <iterator>

#include "andesite/menu.hpp"
#include "andesite/settings.hpp"
#include "andesite/ui.hpp"
#include "andesite/view.hpp"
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

    Town() { REQUIRE(session.runUntil([&] { return session.client(0).game.hasHero() && session.client(0).game.latest() != nullptr; }, 3000)); }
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
    // Its slot is empty, so it is worn at once.
    const size_t slot = static_cast<size_t>(items::equipSlot(t.data, item));
    REQUIRE(t.session.runUntil([&] { return t.snapshot().self.equipped[slot].valid(); }, 8000));
    CHECK(t.snapshot().self.equipped[slot].name == name);
    CHECK(t.client().controller.pendingPickup() == 0);
    CHECK(t.session.sim().groundItems().empty());
}

TEST_CASE_TEMPLATE("view: lit as the original: only heroes' lights cast shadows, ground items cast none", S, bg::Fixed12, float) {
    // Records the lighting and the surface of each mesh draw.
    class LightingRenderer final : public bg::IRenderer {
    public:
        int width() const override { return 1280; }
        int height() const override { return 800; }
        bg::MeshId uploadMesh(const bg::gfx::MeshData&) override { return 0; }
        void beginFrame(bg::Color, const bg::gfx::Camera&) override { surface = {}; }
        void drawMesh(bg::MeshId, const bg::gfx::Mat4& model, bg::Color, float) override { draws.push_back({model, surface}); }
        void drawSilhouette(bg::MeshId, const bg::gfx::Mat4&, bg::Color) override {}
        bg::MeshId uploadSkinnedMesh(const bg::gfx::SkinnedMeshData&) override { return 0; }
        void drawSkinned(bg::MeshId, const bg::gfx::Mat4& model, std::span<const bg::gfx::Mat4>, bg::Color, float) override { draws.push_back({model, surface}); }
        void drawSkinnedSilhouette(bg::MeshId, const bg::gfx::Mat4&, std::span<const bg::gfx::Mat4>, bg::Color) override {}
        void setLighting(const bg::gfx::Lighting& l) override { lighting = l; }
        void setSurface(const bg::gfx::Surface& s) override { surface = s; }
        bg::TextureId uploadTexture(const bg::gfx::Image&) override { return 1; }
        void drawImage(bg::TextureId, float, float, float, float, float, float, float, float, bg::Color) override {}
        void fillRect(float, float, float, float, bg::Color) override {}
        void fillCircle(float, float, float, bg::Color) override {}
        void endFrame() override {}
        struct Recorded {
            bg::gfx::Mat4 model;
            bg::gfx::Surface surface;
        };
        std::vector<Recorded> draws;
        bg::gfx::Lighting lighting;
        bg::gfx::Surface surface;
    };

    Town<S> t;
    const Point at = t.hero();
    Item item = items::roll(t.data, 1, t.session.sim().lootRandom(), t.session.sim().uids());
    const uint16_t id = t.session.sim().dropItem(0, {at.x + 300, at.y}, item);
    REQUIRE(t.session.runUntil([&] {
        for (const auto& g : t.snapshot().groundItems)
            if (g.id == id) return true;
        return false;
    }, 1000));

    GameView<S> view(t.client().game, 1280, 800);
    LightingRenderer r;
    view.render(r, t.session.clock.now);
    int shadowed = 0;
    for (const auto& p : r.lighting.points) shadowed += p.castsShadow ? 1 : 0;
    CHECK(shadowed == 1); // the hero's
    CHECK(r.lighting.bloom == doctest::Approx(0.675));
    bool sawItem = false;
    for (const auto& d : r.draws) {
        CHECK(d.surface.roughness == doctest::Approx(0.95)); // the original's M_PSXBase
        if (std::abs(d.model.m[12] - static_cast<float>(at.x + 300)) < 1 && std::abs(d.model.m[14] - static_cast<float>(at.y)) < 1 && d.model.m[13] < 10) {
            sawItem = true;
            CHECK_FALSE(d.surface.castsShadow);
        }
    }
    CHECK(sawItem);
    CHECK(std::any_of(r.draws.begin(), r.draws.end(), [](const auto& d) { return d.surface.castsShadow; }));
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

namespace {

bg::FrameEventBuffer& scratchFrame() {
    static bg::FrameEventBuffer f;
    return f;
}

void clickAt(Menu& m, const ui::Rect& box, float fx = 0.5f) {
    auto& f = scratchFrame();
    f.reset();
    bg::pushPointer(f, 0, static_cast<int>(box.x + box.w * fx), static_cast<int>(box.y + box.h / 2));
    bg::pushKey(f, 0, bg::Key::MouseLeft, true);
    bg::pushKey(f, 0, bg::Key::MouseLeft, false);
    for (const auto& e : f.events()) m.takeEvent(e);
}

void key(Menu& m, bg::Key k) {
    auto& f = scratchFrame();
    f.reset();
    bg::pushKey(f, 0, k, true);
    bg::pushKey(f, 0, k, false);
    for (const auto& e : f.events()) m.takeEvent(e);
}

} // namespace

TEST_CASE("menu: buttons, pages, sliders, choices and the address box") {
    Settings settings;
    settings.fullscreen = false;
    int started = 0, newCharacters = 0, video = 0, audio = 0;
    std::string joined;
    Menu::Hooks hooks;
    hooks.start = [&] { started++; };
    hooks.join = [&](const std::string& a) { joined = a; };
    hooks.newCharacter = [&] { newCharacters++; };
    hooks.videoChanged = [&] { video++; };
    hooks.audioChanged = [&] { audio++; };
    Menu menu(false, settings, hooks, {{1280, 800}, {1600, 1000}});

    clickAt(menu, *menu.boxOf("Start"));
    CHECK(started == 1);
    // New Character asks first.
    clickAt(menu, *menu.boxOf("New Character"));
    CHECK(newCharacters == 0);
    clickAt(menu, *menu.boxOf("Really start over?"));
    CHECK(newCharacters == 1);

    // Options -> Audio: dragging the music slider to the far left mutes it.
    clickAt(menu, *menu.boxOf("Options"));
    CHECK(menu.page() == Menu::Page::Options);
    clickAt(menu, *menu.boxOf("Audio"));
    REQUIRE(menu.page() == Menu::Page::Audio);
    clickAt(menu, *menu.boxOf("Music"), 0.0f);
    CHECK(settings.musicVolume == doctest::Approx(0.0));
    CHECK(audio >= 1);
    clickAt(menu, *menu.boxOf("Music"), 0.99f);
    CHECK(settings.musicVolume == doctest::Approx(1.0));
    key(menu, bg::Key::Escape);
    CHECK(menu.page() == Menu::Page::Options);

    // Video: choices cycle; nothing changes until Apply.
    clickAt(menu, *menu.boxOf("Video"));
    clickAt(menu, *menu.boxOf("Window mode"), 0.9f);
    clickAt(menu, *menu.boxOf("Resolution"), 0.9f);
    clickAt(menu, *menu.boxOf("VSync"));
    // The PlayStation look is on until switched off, each part on its own.
    CHECK((settings.surfaceTextures && settings.nearestTextures && settings.affineTextures && settings.snapVertices));
    clickAt(menu, *menu.boxOf("Unfiltered textures"));
    clickAt(menu, *menu.boxOf("Integer vertex snapping"));
    CHECK((settings.nearestTextures && settings.snapVertices));
    CHECK(!settings.fullscreen);
    CHECK(video == 0);
    clickAt(menu, *menu.boxOf("Apply"));
    CHECK(video == 1);
    CHECK(settings.fullscreen);
    CHECK(settings.windowWidth == 1600);
    CHECK(!settings.vsync);
    CHECK((settings.surfaceTextures && !settings.nearestTextures && settings.affineTextures && !settings.snapVertices));
    key(menu, bg::Key::Escape);
    key(menu, bg::Key::Escape);
    CHECK(menu.page() == Menu::Page::Main);

    // Join: type an address, fix a typo, press Enter.
    clickAt(menu, *menu.boxOf("Join Game"));
    REQUIRE(menu.page() == Menu::Page::Join);
    auto& f = scratchFrame();
    f.reset();
    const std::string typed = "10.0.0.99";
    f.pushWithPayload(bg::EventType::Text, 0, std::span(reinterpret_cast<const uint8_t*>(typed.data()), typed.size()));
    for (const auto& e : f.events()) {
        const auto p = f.payload(e);
        menu.takeEvent(e, std::string_view(reinterpret_cast<const char*>(p.data()), p.size()));
    }
    key(menu, bg::Key::Backspace);
    key(menu, bg::Key::Enter);
    CHECK(joined == "10.0.0.9");
    CHECK(settings.lastJoinAddress == "10.0.0.9");
}

TEST_CASE("menu: settings survive a round trip, and bad values fall back") {
    const auto file = std::filesystem::temp_directory_path() / "andesite_settings_test.ini";
    Settings s;
    s.masterVolume = 0.25f;
    s.fullscreen = true;
    s.windowWidth = 1600;
    s.lastJoinAddress = "host:1234";
    s.character = "Zalmo";
    s.affineTextures = false;
    REQUIRE(s.save(file));
    const Settings back = Settings::load(file);
    CHECK(back.masterVolume == doctest::Approx(0.25));
    CHECK(back.fullscreen);
    CHECK(back.windowWidth == 1600);
    CHECK(back.lastJoinAddress == "host:1234");
    CHECK(back.character == "Zalmo");
    CHECK((back.surfaceTextures && back.nearestTextures && !back.affineTextures && back.snapVertices));
    {
        std::ofstream out(file);
        out << "master_volume = loud\nwindow_width = 5\nsomething_new = kept\n";
    }
    const Settings odd = Settings::load(file);
    CHECK(odd.masterVolume == doctest::Approx(1.0));
    CHECK(odd.windowWidth == 640);
    REQUIRE(odd.save(file));
    {
        std::ifstream in(file);
        const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        CHECK(text.find("something_new = kept") != std::string::npos);
    }
    std::filesystem::remove(file);
}

TEST_CASE("ui: Escape opens the app's menu in game; Resume and Leave work through it") {
    Town<bg::Fixed12> t;
    GameUi<bg::Fixed12> ui(t.client().game, t.client().controller);
    Settings settings;
    settings.fullscreen = false;
    Menu::Hooks hooks;
    hooks.resume = [&] { ui.closeMenu(); };
    hooks.leave = [&] { ui.requestLeave(); };
    hooks.exit = [&] { ui.requestExit(); };
    Menu menu(true, settings, hooks);
    ui.attachMenu(&menu);
    t.client().input.press(bg::Key::Escape);
    t.session.run(50);
    REQUIRE(ui.menuOpen());
    const auto resume = *menu.boxOf("Resume");
    t.client().input.click({static_cast<int>(resume.x + 20), static_cast<int>(resume.y + 20)});
    t.session.run(50);
    CHECK(!ui.menuOpen());
    t.client().input.press(bg::Key::Escape);
    t.session.run(50);
    REQUIRE(ui.menuOpen());
    const auto leave = *menu.boxOf("Leave Game");
    t.client().input.click({static_cast<int>(leave.x + 20), static_cast<int>(leave.y + 20)});
    t.session.run(50);
    CHECK(ui.quitRequested());
    CHECK(!ui.exitRequested());
    ui.attachMenu(nullptr);
}
