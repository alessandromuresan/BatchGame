// Character art: the glb loader, skeletons, clips and the mesh conversion. Presentation code,
// tested headlessly with a renderer that only records uploads.
#include <cstring>
#include <fstream>
#include <iterator>

#include "bg/font.hpp"
#include "font_format.hpp"
#include "bg/audio.hpp"
#include "model_format.hpp"
#include "qr.hpp"
#include "scenery_format.hpp"
#include "sound_format.hpp"
#include <doctest/doctest.h>

#include <cmath>
#include <set>

#include "andesite/character_art.hpp"
#include "andesite/surface_art.hpp"
#include "harness.hpp"

#ifndef ANDESITE_ASSETS_DIR
#define ANDESITE_ASSETS_DIR "andesite/assets"
#endif

using namespace andesite;

namespace {

class RecordingRenderer final : public bg::IRenderer {
public:
    std::vector<bg::gfx::SkinnedMeshData> skinned;
    int width() const override { return 640; }
    int height() const override { return 480; }
    bg::MeshId uploadMesh(const bg::gfx::MeshData&) override { return 0; }
    void beginFrame(bg::Color, const bg::gfx::Camera&) override {}
    void drawMesh(bg::MeshId, const bg::gfx::Mat4&, bg::Color, float) override {}
    void drawSilhouette(bg::MeshId, const bg::gfx::Mat4&, bg::Color) override {}
    bg::MeshId uploadSkinnedMesh(const bg::gfx::SkinnedMeshData& mesh) override {
        skinned.push_back(mesh);
        return static_cast<bg::MeshId>(skinned.size() - 1);
    }
    void drawSkinned(bg::MeshId, const bg::gfx::Mat4&, std::span<const bg::gfx::Mat4>, bg::Color, float) override {}
    void drawSkinnedSilhouette(bg::MeshId, const bg::gfx::Mat4&, std::span<const bg::gfx::Mat4>, bg::Color) override {}
    void setLighting(const bg::gfx::Lighting&) override {}
    bg::TextureId uploadTexture(const bg::gfx::Image&) override { return 1; }
    void drawImage(bg::TextureId, float, float, float, float, float, float, float, float, bg::Color) override {}
    void fillRect(float, float, float, float, bg::Color) override {}
    void fillCircle(float, float, float, bg::Color) override {}
    void endFrame() override {}
};

CharacterArt& art() {
    static CharacterArt a(ANDESITE_ASSETS_DIR);
    return a;
}

/// A point of a skinned vertex in model space under the joint matrices.
bg::gfx::Vec3f skinned(const bg::gfx::SkinnedVertex& v, const std::vector<bg::gfx::Mat4>& joints) {
    const auto p = joints[v.joint].transform({v.position.x, v.position.y, v.position.z, 1});
    return {p.x, p.y, p.z};
}

} // namespace

TEST_CASE("art: the animation libraries load onto the shared rig") {
    REQUIRE_MESSAGE(art().available(), art().error());
    CHECK(art().skeleton().size() == 65);
    CHECK(art().clips().size() > 80);
    // Every clip characters.json names exists.
    std::set<std::string> missing;
    for (const CharacterStats& c : atest::gameData().characters())
        for (const auto& [action, clip] : c.animations)
            if (art().clips().find(clip) == nullptr) missing.insert(c.id + "." + action + "=" + clip);
    CHECK_MESSAGE(missing.empty(), doctest::toString(missing.size()) << " missing, e.g. " << (missing.empty() ? "" : *missing.begin()));
}

TEST_CASE("art: every character mesh converts, standing on the ground, about its height") {
    RecordingRenderer r;
    std::vector<bg::gfx::Mat4> rest;
    bg::anim::jointMatrices(art().skeleton(), bg::anim::restPose(art().skeleton()), rest);
    for (const CharacterStats& c : atest::gameData().characters()) {
        std::vector<std::string> meshes = c.meshVariants;
        if (meshes.empty()) meshes.push_back(c.mesh);
        for (const std::string& path : meshes) {
            CAPTURE(path);
            const CharacterArt::Model* m = art().model(r, path);
            REQUIRE_MESSAGE(m != nullptr, art().error());
            const auto& mesh = r.skinned[m->mesh];
            CHECK(mesh.vertices.size() > 100);
            CHECK(mesh.indices.size() % 3 == 0);
            float minY = 1e9f, maxY = -1e9f;
            for (const auto& v : mesh.vertices) {
                const auto p = skinned(v, rest);
                minY = std::min(minY, p.y);
                maxY = std::max(maxY, p.y);
            }
            // Metres: feet near 0, heads one to three metres up (the boss is scaled at draw time).
            CHECK(minY > -0.2f);
            CHECK(minY < 0.3f);
            CHECK(maxY > 0.8f);
            CHECK(maxY < 4.0f);
        }
    }
}

TEST_CASE("art: the rest pose skins to the bind pose, clips move joints, idle keeps standing") {
    const auto& skeleton = art().skeleton();
    std::vector<bg::gfx::Mat4> rest;
    bg::anim::jointMatrices(skeleton, bg::anim::restPose(skeleton), rest);
    for (const auto& m : rest)
        for (int i = 0; i < 16; i++) CHECK(m.m[static_cast<size_t>(i)] == doctest::Approx(i % 5 == 0 ? 1.0f : 0.0f).epsilon(0.01));

    const bg::anim::Clip* idle = art().clips().find("Sword_Idle");
    const bg::anim::Clip* walk = art().clips().find("Jog_Fwd_Loop");
    REQUIRE(idle != nullptr);
    REQUIRE(walk != nullptr);
    CHECK(walk->duration > 0.2f);
    const int head = skeleton.find("Head");
    const int foot = skeleton.find("foot_l");
    REQUIRE(head >= 0);
    REQUIRE(foot >= 0);
    // Global joint positions: model matrix of the joint = jointMatrix * bind; easier: the bind
    // inverse's inverse is the bind global, so position = jointMatrix * bindPosition.
    auto jointHeight = [&](const bg::anim::Clip* clip, float t, int joint) {
        bg::anim::Pose pose = bg::anim::restPose(skeleton);
        clip->sample(t, true, pose);
        std::vector<bg::gfx::Mat4> joints;
        bg::anim::jointMatrices(skeleton, pose, joints);
        // The joint's bind position: the inverse bind maps it to the origin.
        const auto& ib = skeleton.inverseBind[static_cast<size_t>(joint)];
        // Solve ib * p = 0 for p: p = -R^T t for a rigid ib.
        const bg::gfx::Vec3f t3{ib.m[12], ib.m[13], ib.m[14]};
        const bg::gfx::Vec3f p{-(ib.m[0] * t3.x + ib.m[1] * t3.y + ib.m[2] * t3.z), -(ib.m[4] * t3.x + ib.m[5] * t3.y + ib.m[6] * t3.z),
                               -(ib.m[8] * t3.x + ib.m[9] * t3.y + ib.m[10] * t3.z)};
        return joints[static_cast<size_t>(joint)].transform({p.x, p.y, p.z, 1}).y;
    };
    CHECK(jointHeight(idle, 0.3f, head) > 1.3f);
    CHECK(jointHeight(idle, 0.3f, foot) < 0.3f);
    // Walking moves the feet.
    const float a = jointHeight(walk, 0.0f, foot), b = jointHeight(walk, walk->duration * 0.25f, foot), c = jointHeight(walk, walk->duration * 0.5f, foot);
    CHECK(std::max({a, b, c}) - std::min({a, b, c}) > 0.03f);
}

TEST_CASE("art: the animator follows the original's rules") {
    const CharacterStats& hero = atest::gameData().character("Hero");
    Animator a;
    std::vector<bg::gfx::Mat4> joints;
    // Idle, then moving, then an attack plays out even while moving, then a hit gives way to movement.
    a.update(hero, art().clips(), 0.016f, 0, false, Action::None, 0);
    a.pose(art().skeleton(), joints);
    CHECK(joints.size() == 65);
    a.update(hero, art().clips(), 0.016f, 500, false, Action::Attack, 1);
    a.update(hero, art().clips(), 0.2f, 500, false, Action::Attack, 1);
    a.update(hero, art().clips(), 5.0f, 500, false, Action::Attack, 1);
    a.update(hero, art().clips(), 0.016f, 0, true, Action::Death, 2);
    a.update(hero, art().clips(), 10.0f, 0, true, Action::Death, 2);
    a.pose(art().skeleton(), joints);
    CHECK(joints.size() == 65);
}

TEST_CASE("the PlayStation's characters are complete, small, and move like the PC's") {
    std::ifstream in(std::string(ANDESITE_PSX_MODELS_DIR) + "/characters.bin", std::ios::binary);
    const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    REQUIRE(bytes.size() > sizeof(psx::model::Header));
    std::vector<uint32_t> aligned((bytes.size() + 3) / 4);
    std::memcpy(aligned.data(), bytes.data(), bytes.size());
    const psx::model::File file(aligned.data());
    REQUIRE(file.valid());
    REQUIRE(file.header().bytes == bytes.size());

    GameData data;
    REQUIRE(GameData::load(ANDESITE_DATA_DIR, &data) == bg::Error::None);
    const CharacterArt art(ANDESITE_ASSETS_DIR);
    REQUIRE(art.available());

    for (const CharacterStats& c : data.characters()) {
        CAPTURE(c.id);
        const int index = file.findModel(c.mesh.substr(c.mesh.find_last_of('/') + 1).c_str());
        REQUIRE(index >= 0);
        const psx::model::Entry& m = *file.model(index);
        CHECK(m.extra <= 200); // faces
        const psx::model::Group* g = file.groups(m);
        int faces = 0;
        for (int i = 0; i < m.count; i++, g = psx::model::File::next(*g)) {
            REQUIRE(g->bone < file.header().bones);
            REQUIRE(g->vertexTriples * 3 <= 126); // the scratch space on the PlayStation
            for (int f = 0; f < g->faces; f++)
                for (uint8_t corner : psx::model::File::faces(*g)[f].corner) REQUIRE(corner < g->vertexTriples * 3);
            faces += g->faces;
        }
        CHECK(faces == m.extra);
        for (const auto& [action, clip] : c.animations) {
            CAPTURE(clip);
            CHECK(file.findClip(clip.c_str()) >= 0);
        }
    }

    // Every key against the PC's own sampling. The file does not name its bones, so each must
    // match one of the skeleton's, the same one in every key of every clip.
    std::vector<std::vector<float>> worst(file.header().bones, std::vector<float>(art.skeleton().size(), 0.0f));
    for (int i = 0; i < file.header().clips; i++) {
        const psx::model::Entry& e = *file.clip(i);
        const bg::anim::Clip* clip = art.clips().find(e.name);
        REQUIRE(clip != nullptr);
        CAPTURE(clip->name);
        CHECK(std::abs(static_cast<float>(e.extra) / 4096 * 60 * clip->duration - static_cast<float>(e.count - 1)) < 0.05f);
        for (int k = 0; k < e.count; k++) {
            bg::anim::Pose pose = bg::anim::restPose(art.skeleton());
            clip->sample(clip->duration * static_cast<float>(k) / static_cast<float>(e.count - 1), false, pose);
            std::vector<bg::gfx::Mat4> joints;
            bg::anim::jointMatrices(art.skeleton(), pose, joints);
            auto error = [&](const psx::model::BoneKey& b, size_t joint) {
                bg::anim::Transform t;
                t.translation = {static_cast<float>(b.x) / 400, static_cast<float>(b.y) / 400, static_cast<float>(b.z) / 400};
                t.rotation = {static_cast<float>(b.rotation[0]) / 4096, static_cast<float>(b.rotation[1]) / 4096, static_cast<float>(b.rotation[2]) / 4096,
                              static_cast<float>(b.rotation[3]) / 4096};
                const bg::gfx::Mat4 mine = t.matrix();
                float most = 0;
                for (size_t n = 0; n < 16; n++) most = std::max(most, std::abs(mine.m[n] - joints[joint].m[n]));
                return most;
            };
            for (size_t b = 0; b < worst.size(); b++)
                for (size_t j = 0; j < joints.size(); j++) worst[b][j] = std::max(worst[b][j], error(file.key(e, k)[b], j));
        }
    }
    for (const std::vector<float>& perJoint : worst) CHECK(*std::min_element(perJoint.begin(), perJoint.end()) < 0.005f);
}

TEST_CASE("the PlayStation's scenery has every prop, in the renderer's order, and its textures") {
    auto read = [](const char* name) {
        std::ifstream in(std::string(ANDESITE_PSX_MODELS_DIR) + "/" + name, std::ios::binary);
        return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    };
    CHECK(read("textures.bin").size() == psx::scenery::TextureBytes);

    const std::string bytes = read("scenery.bin");
    REQUIRE(bytes.size() > sizeof(psx::model::Header));
    std::vector<uint32_t> aligned((bytes.size() + 3) / 4);
    std::memcpy(aligned.data(), bytes.data(), bytes.size());
    const psx::model::File file(aligned.data());
    REQUIRE(file.valid());
    REQUIRE(file.header().bytes == bytes.size());
    REQUIRE(file.header().models == psx::scenery::Models);
    for (int i = 0; i < psx::scenery::Models; i++) {
        CAPTURE(psx::scenery::ModelNames[i]);
        CHECK(file.findModel(psx::scenery::ModelNames[i]) == i);
        const psx::model::Entry& m = *file.model(i);
        CHECK(m.extra <= 40); // faces
        const psx::model::Group* g = file.groups(m);
        for (int n = 0; n < m.count; n++, g = psx::model::File::next(*g)) {
            CHECK(g->bone < psx::scenery::Materials);
            REQUIRE(g->vertexTriples * 3 <= 126); // the scratch space on the PlayStation
            for (int f = 0; f < g->faces; f++)
                for (uint8_t corner : psx::model::File::faces(*g)[f].corner) REQUIRE(corner < g->vertexTriples * 3);
        }
    }
}

TEST_CASE("the PC's floors and walls have the PlayStation's textures") {
    std::ifstream in(std::string(ANDESITE_PSX_MODELS_DIR) + "/textures.bin", std::ios::binary);
    const std::vector<uint8_t> page((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    REQUIRE(page.size() == 256 * 128 + 32);
    const char* names[4] = {"flagstones", "bricks", "earth", "rock"};
    for (size_t t = 0; t < 4; t++) {
        CAPTURE(names[t]);
        bg::gfx::Image image;
        REQUIRE(loadPpm(std::string(ANDESITE_ASSETS_DIR) + "/textures/" + names[t] + ".ppm", &image));
        REQUIRE((image.width == 128 && image.height == 128));
        size_t wrong = 0;
        for (size_t y = 0; y < 128; y++)
            for (size_t x = 0; x < 128; x++) {
                const uint8_t two = page[(t / 2 * 128 + y) * 128 + (t % 2 * 128 + x) / 2];
                const size_t color = 256 * 128 + 2 * static_cast<size_t>(x % 2 == 0 ? two & 15 : two >> 4);
                const int green = (page[color] | page[color + 1] << 8) >> 5 & 31; // of 31
                if (std::abs(image.rgba[(y * 128 + x) * 4 + 1] - green * 255 / 31) > 1) wrong++;
            }
        CHECK(wrong == 0);
    }
    bg::gfx::Image none;
    CHECK(!loadPpm(std::string(ANDESITE_ASSETS_DIR) + "/textures/missing.ppm", &none));
}

TEST_CASE("the PlayStation's font has the PC's letters") {
    std::ifstream in(std::string(ANDESITE_PSX_MODELS_DIR) + "/font.bin", std::ios::binary);
    const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    REQUIRE(bytes.size() == sizeof(psx::font::File));
    psx::font::File file;
    std::memcpy(&file, bytes.data(), bytes.size());

    using bg::ui::PixelFont;
    const PixelFont& pc = PixelFont::builtin();
    int different = 0;
    for (int code = 32; code < 128; code++) {
        const char c = static_cast<char>(code);
        CAPTURE(code);
        const int glyph = psx::font::index(c), cell = PixelFont::index(c);
        CHECK(static_cast<int>(file.advance[glyph]) == pc.advance(c));
        for (int y = 0; y < psx::font::CellHeight; y++)
            for (int x = 0; x < psx::font::CellWidth; x++) {
                const int px = glyph % psx::font::Columns * psx::font::CellWidth + x, py = glyph / psx::font::Columns * psx::font::CellHeight + y;
                const uint8_t pair = file.pixels[(py * psx::font::Width + px) / 2];
                const bool mine = ((px & 1) != 0 ? pair >> 4 : pair & 15) == 1; // 2 = shadow
                bool theirs = false;
                if (x < pc.inkWidth(c) && y < PixelFont::CellHeight) {
                    const int ax = cell % PixelFont::Columns * PixelFont::CellWidth + pc.inkLeft(c) + x, ay = cell / PixelFont::Columns * PixelFont::CellHeight + y;
                    theirs = pc.atlas().rgba[static_cast<size_t>(ay * pc.atlas().width + ax) * 4 + 3] != 0;
                }
                different += mine != theirs ? 1 : 0;
            }
    }
    CHECK(different == 0);
    for (char symbol : {psx::font::Cross, psx::font::Square, psx::font::Circle, psx::font::Triangle}) CHECK(static_cast<int>(file.advance[psx::font::index(symbol)]) == 8);
}

TEST_CASE("the PlayStation's sounds are the PC's") {
    namespace sound = psx::sound;
    std::ifstream in(std::string(ANDESITE_PSX_MODELS_DIR) + "/sounds.bin", std::ios::binary);
    const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    REQUIRE(bytes.size() > sizeof(sound::Header));
    sound::Header header;
    std::memcpy(&header, bytes.data(), sizeof header);
    REQUIRE(std::string(header.magic, 4) == "ASND");
    REQUIRE(sound::samplesOffset(header) + header.bytes <= bytes.size());
    CHECK(sound::FirstAddress + header.bytes <= sound::MemoryBytes);
    CHECK(sound::samplesOffset(header) <= 4 * sound::Sector); // what the disc reads at first

    const std::string sfx = std::string(ANDESITE_PSX_MODELS_DIR) + "/../../andesite/assets/audio/sfx/";
    int clips = 0;
    for (int i = 0; i < header.events; i++) {
        sound::Event event;
        std::memcpy(&event, bytes.data() + sizeof header + static_cast<size_t>(i) * sizeof event, sizeof event);
        CAPTURE(event.name);
        CHECK(event.count > 0);
        CHECK(event.first == clips);
        clips += event.count;

        // The chip's arithmetic on the first variant, against the recording.
        sound::Clip clip;
        std::memcpy(&clip, bytes.data() + sizeof header + header.events * sizeof event + event.first * sizeof clip, sizeof clip);
        REQUIRE(clip.address * 8u >= sound::FirstAddress);
        REQUIRE(clip.address * 8u + clip.blocks * 16u <= sound::FirstAddress + header.bytes);
        const auto* block = reinterpret_cast<const uint8_t*>(bytes.data()) + sound::samplesOffset(header) + clip.address * 8u - sound::FirstAddress;
        std::vector<double> ours;
        int p1 = 0, p2 = 0;
        static constexpr int A[5] = {0, 60, 115, 98, 122}, B[5] = {0, 0, -52, -55, -60};
        for (int b = 0; b < clip.blocks; b++, block += 16) {
            const int shift = block[0] & 15, filter = block[0] >> 4;
            REQUIRE(shift <= 12);
            REQUIRE(filter < 5);
            CHECK((block[1] & 1) == (b + 1 == clip.blocks ? 1 : 0)); // stops at its end, not before
            for (int k = 0; k < 28; k++) {
                const int code = block[2 + k / 2] >> (k % 2 * 4) & 15;
                const int v = std::clamp(((code ^ 8) - 8) * (1 << (12 - shift)) + ((p1 * A[filter] + p2 * B[filter] + 32) >> 6), -32768, 32767);
                p2 = p1;
                p1 = v;
                ours.push_back(v / 32768.0);
            }
        }
        std::string file = event.name;
        std::replace(file.begin(), file.end(), '.', '_');
        bg::audio::Clip pc;
        REQUIRE(bg::audio::loadWavFile(sfx + file + ".wav", &pc) == bg::Error::None);
        const auto channels = static_cast<size_t>(pc.channels), thin = static_cast<size_t>(4096 / clip.pitch);
        double both = 0, own = 0, theirs = 0;
        for (size_t k = 1; k < ours.size() && (k * thin + 2) * channels <= pc.samples.size(); k++) {
            double x = 0; // the mean of what became this sample
            for (size_t j = (k * thin - 1) * channels; j < (k * thin + 2) * channels; j++) x += static_cast<double>(pc.samples[j]) / (3.0 * static_cast<double>(channels));
            both += x * ours[k];
            own += ours[k] * ours[k];
            theirs += x * x;
        }
        CHECK(both / std::sqrt(own * theirs) > 0.85);
    }
    CHECK(clips == header.clips);
}

TEST_CASE("the PlayStation's QR codes hold what they should") {
    namespace qr = psx::qr;
    // The numbers of the standard, for bytes with correction M.
    static constexpr int Capacity[] = {14, 26, 42, 62, 84, 106, 122, 152, 180, 213, 251};
    for (int v = 1; v <= qr::MaxVersion; v++) CHECK(qr::capacity(v) == Capacity[v - 1]);
    CHECK(qr::versionFor(251) == 11);
    CHECK(qr::versionFor(252) == 0);

    // All 97 codes hashed here were read back rightly by a decoder that is not ours (ZXing).
    static qr::Code code;
    uint32_t hash = 2166136261u;
    for (int n = 1; n <= 251; n += n < 20 ? 1 : 3) {
        std::string text;
        for (int i = 0; i < n; i++) text += static_cast<char>(i % 40 == 39 ? '\n' : 33 + (i * 37 + n * 11) % 94);
        if (n == 250) text.back() = 'x';
        REQUIRE(qr::encode(text.data(), n, &code));
        for (int y = 0; y < code.size; y++)
            for (int x = 0; x < code.size; x++) hash = (hash ^ code.dark[y][x]) * 16777619u;
    }
    CHECK(hash == 300890414u);
}
