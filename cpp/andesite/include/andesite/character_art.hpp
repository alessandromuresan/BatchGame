#pragma once
// Character presentation: the generated skinned meshes (assets/characters/SK_*.glb) and the
// Quaternius animation libraries (assets/animations), played the way the original's
// AASCharacterBase did: single-node playback (clips switch at once, no blending), locomotion
// from the speed (Idle, Move scaled by MoveAnimSpeed, Run above 1.6x the move speed), and
// one-shot actions (Attack, Cast, Hit...) that play out, Hit giving way to movement.
// Floating point: presentation only.
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "andesite/data.hpp"
#include "andesite/snapshot.hpp"
#include "bg/gltf.hpp"
#include "bg/render.hpp"
#include "bg/skeleton.hpp"

namespace andesite {

class CharacterArt {
public:
    struct Model {
        bg::MeshId mesh = 0;
    };

    /// `assetsDir` holds characters/ and animations/. Missing files leave characters as capsules.
    explicit CharacterArt(std::string assetsDir) : dir_(std::move(assetsDir)) {
        namespace fs = std::filesystem;
        std::error_code ec;
        const fs::path anims = fs::path(dir_) / "animations";
        const std::vector<std::string> libraries{"UAL1_Standard.glb", "UAL2_Standard.glb"};
        for (const std::string& file : libraries) {
            const fs::path path = anims / file;
            if (!fs::exists(path, ec)) continue;
            bg::gltf::Document doc;
            if (bg::Error e = bg::gltf::loadGlbFile(path.string(), &doc); e != bg::Error::None) {
                error_ = path.string() + ": " + bg::errorText(e);
                continue;
            }
            if (skeleton_.size() == 0) skeleton_ = bg::anim::Skeleton::fromGltf(doc);
            clips_.add(doc, skeleton_);
        }
    }

    bool available() const { return skeleton_.size() > 0 && clips_.size() > 0; }
    const std::string& error() const { return error_; }
    const bg::anim::Skeleton& skeleton() const { return skeleton_; }
    const bg::anim::ClipLibrary& clips() const { return clips_; }

    /// The mesh for a characters.json path such as "/Game/Characters/SK_Husk" (uploaded on first
    /// use), or nullptr if it cannot be loaded.
    const Model* model(bg::IRenderer& renderer, const std::string& meshPath) {
        if (!available()) return nullptr;
        const auto found = models_.find(meshPath);
        if (found != models_.end()) return found->second ? &*found->second : nullptr;
        std::optional<Model>& slot = models_[meshPath];
        const std::string name = meshPath.substr(meshPath.find_last_of('/') + 1);
        const std::string path = (std::filesystem::path(dir_) / "characters" / (name + ".glb")).string();
        bg::gltf::Document doc;
        bg::gfx::SkinnedMeshData mesh;
        bg::Error e = bg::gltf::loadGlbFile(path, &doc);
        if (e == bg::Error::None) e = convert(doc, &mesh);
        if (e != bg::Error::None) {
            error_ = path + ": " + bg::errorText(e);
            return nullptr;
        }
        slot = Model{renderer.uploadSkinnedMesh(mesh)};
        return &*slot;
    }

private:
    /// Every primitive of the skinned mesh as one rigidly bound mesh; each vertex follows its
    /// heaviest joint (the generated characters bind each part to exactly one), remapped to the
    /// animation skeleton by name.
    bg::Error convert(const bg::gltf::Document& doc, bg::gfx::SkinnedMeshData* result) const {
        bg::gfx::SkinnedMeshData& out = *result;
        int skinIndex = 0, meshIndex = -1;
        for (const bg::gltf::Node& n : doc.nodes)
            if (n.mesh >= 0 && n.skin >= 0) {
                meshIndex = n.mesh;
                skinIndex = n.skin;
                break;
            }
        if (meshIndex < 0 || doc.skins.empty()) return bg::Error::BadFormat; // no skinned mesh
        const bg::gltf::Skin& skin = doc.skins[static_cast<size_t>(skinIndex)];
        std::vector<uint8_t> remap(skin.joints.size(), 0);
        for (size_t j = 0; j < skin.joints.size(); j++) remap[j] = static_cast<uint8_t>(std::max(0, skeleton_.find(doc.nodes[static_cast<size_t>(skin.joints[j])].name)));
        auto encode = [](float linear) { return static_cast<uint8_t>(std::lround(std::pow(std::clamp(linear, 0.0f, 1.0f), 1.0f / 2.2f) * 255.0f)); };
        for (const bg::gltf::Primitive& p : doc.meshes[static_cast<size_t>(meshIndex)].primitives) {
            const auto base = static_cast<uint32_t>(out.vertices.size());
            bg::gfx::Vec4f tint{1, 1, 1, 1};
            if (p.material >= 0 && p.material < static_cast<int>(doc.materials.size())) tint = doc.materials[static_cast<size_t>(p.material)].baseColor;
            for (size_t i = 0; i < p.positions.size(); i++) {
                bg::gfx::SkinnedVertex v;
                v.position = p.positions[i];
                v.normal = i < p.normals.size() ? p.normals[i] : bg::gfx::Vec3f{0, 1, 0};
                const bg::gfx::Vec4f c = i < p.colors.size() ? p.colors[i] : bg::gfx::Vec4f{1, 1, 1, 1};
                v.color[0] = encode(c.x * tint.x);
                v.color[1] = encode(c.y * tint.y);
                v.color[2] = encode(c.z * tint.z);
                v.color[3] = 255;
                if (i < p.joints.size()) {
                    const bg::gfx::Vec4f w = i < p.weights.size() ? p.weights[i] : bg::gfx::Vec4f{1, 0, 0, 0};
                    const float weights[4] = {w.x, w.y, w.z, w.w};
                    const size_t heaviest = static_cast<size_t>(std::max_element(weights, weights + 4) - weights);
                    const uint16_t joint = p.joints[i][heaviest];
                    v.joint = joint < remap.size() ? remap[joint] : 0;
                }
                out.vertices.push_back(v);
            }
            for (uint32_t index : p.indices) out.indices.push_back(base + index);
        }
        return bg::Error::None;
    }

    std::string dir_;
    std::string error_;
    bg::anim::Skeleton skeleton_;
    bg::anim::ClipLibrary clips_;
    std::map<std::string, std::optional<Model>> models_;
};

/// One character's animation state (AASCharacterBase::UpdateAnimation / PlayAction).
class Animator {
public:
    /// Advance by `dt` seconds. `speed` is the drawn ground speed (uu/s).
    void update(const CharacterStats& stats, const bg::anim::ClipLibrary& clips, float dt, float speed, bool dead, Action action, uint8_t actionSeq) {
        if (!initialized_) {
            initialized_ = true;
            lastSeq_ = actionSeq; // don't replay whatever happened before we saw it
            if (dead) die(stats, clips, true);
        }
        if (dead && !dead_) die(stats, clips, false);
        if (!dead && dead_) { // respawned
            dead_ = false;
            current_.clear();
        }
        if (actionSeq != lastSeq_) {
            lastSeq_ = actionSeq;
            if (!dead_ && action != Action::None && action != Action::Death) playAction(stats, clips, actionName(action));
        }
        time_ += dt * rate_;
        if (dead_) return; // the death clip holds its last frame

        if (!activeAction_.empty()) {
            actionLeft_ -= dt;
            // Hit reactions give way to movement at once; attacks and casts play out.
            const bool interrupted = activeAction_ == "Hit" && speed > 100;
            if (actionLeft_ > 0 && !interrupted) return;
            activeAction_.clear();
        }
        const float moveSpeed = view_float(stats.moveSpeed);
        if (speed > moveSpeed * 1.6f && stats.animations.contains("Run")) {
            play(stats, clips, "Run", true, rate(stats, "Run"));
        } else if (speed > 20) {
            const float r = rate(stats, "Move") * std::clamp(speed / std::max(view_float(stats.moveAnimSpeed), 1.0f), 0.5f, 2.0f);
            play(stats, clips, "Move", true, r);
        } else {
            play(stats, clips, "Idle", true, rate(stats, "Idle"));
        }
    }

    /// The pose's joint matrices (empty if no clip plays: draw the rest pose).
    void pose(const bg::anim::Skeleton& skeleton, std::vector<bg::gfx::Mat4>& joints) const {
        bg::anim::Pose p = bg::anim::restPose(skeleton);
        if (clip_ != nullptr) clip_->sample(time_, loop_, p);
        bg::anim::jointMatrices(skeleton, p, joints);
    }

private:
    static float view_float(Num n) { return static_cast<float>(n.num) / static_cast<float>(n.den); }

    static float rate(const CharacterStats& stats, const std::string& action) {
        const auto it = stats.animRates.find(action);
        return it == stats.animRates.end() ? 1.0f : std::max(view_float(it->second), 0.05f);
    }

    static const bg::anim::Clip* find(const CharacterStats& stats, const bg::anim::ClipLibrary& clips, const std::string& action) {
        const auto it = stats.animations.find(action);
        return it == stats.animations.end() ? nullptr : clips.find(it->second);
    }

    bool play(const CharacterStats& stats, const bg::anim::ClipLibrary& clips, const std::string& action, bool loop, float r) {
        if (current_ != action) {
            const bg::anim::Clip* clip = find(stats, clips, action);
            if (clip == nullptr) return false;
            clip_ = clip;
            current_ = action;
            time_ = 0;
            loop_ = loop;
        }
        rate_ = r;
        return true;
    }

    void playAction(const CharacterStats& stats, const bg::anim::ClipLibrary& clips, const std::string& action) {
        // A hit doesn't interrupt an attack or cast in progress.
        if (action == "Hit" && !activeAction_.empty() && activeAction_ != "Hit") return;
        const bg::anim::Clip* clip = find(stats, clips, action);
        if (clip == nullptr) return;
        const float r = rate(stats, action);
        current_.clear(); // restart even if the same action is already playing
        play(stats, clips, action, false, r);
        activeAction_ = action;
        actionLeft_ = clip->duration / r;
    }

    void die(const CharacterStats& stats, const bg::anim::ClipLibrary& clips, bool alreadyOver) {
        dead_ = true;
        activeAction_.clear();
        current_.clear();
        play(stats, clips, "Death", false, rate(stats, "Death"));
        if (alreadyOver && clip_ != nullptr) time_ = clip_->duration; // a corpse from before we arrived
    }

    bool initialized_ = false;
    bool dead_ = false;
    uint8_t lastSeq_ = 0;
    std::string current_;
    const bg::anim::Clip* clip_ = nullptr;
    float time_ = 0;
    float rate_ = 1;
    bool loop_ = true;
    std::string activeAction_;
    float actionLeft_ = 0;
};

} // namespace andesite
