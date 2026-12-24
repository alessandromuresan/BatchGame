#pragma once
// Skeletal animation for presentation: a joint hierarchy with its bind pose, clips sampled into
// local poses, and the joint matrices a skinned mesh is drawn with. Clips bind to joints by name,
// so one animation library plays on every mesh built on the same rig.
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

#include "bg/gfx.hpp"
#include "bg/gltf.hpp"

namespace bg::anim {

using gltf::Quat;

struct Transform {
    gfx::Vec3f translation{0, 0, 0};
    Quat rotation{};
    gfx::Vec3f scale{1, 1, 1};
    gfx::Mat4 matrix() const;
};

Quat slerp(Quat a, Quat b, float t);

struct Skeleton {
    std::vector<std::string> names;
    std::vector<int> parents;         // -1 for roots
    std::vector<Transform> rest;      // local bind pose
    std::vector<gfx::Mat4> inverseBind;
    std::vector<int> order;           // parents before children
    gfx::Mat4 rootTransform = gfx::Mat4::identity(); // non-joint ancestors (the armature node)

    int find(const std::string& name) const;
    size_t size() const { return names.size(); }

    /// The first skin of a document (joint order = the skin's, as the vertices index it).
    static Skeleton fromGltf(const gltf::Document& doc, int skinIndex = 0);
};

using Pose = std::vector<Transform>;

class Clip {
public:
    struct Track {
        int joint = -1;
        gltf::Path path = gltf::Path::Translation;
        bool step = false;
        std::vector<float> times;
        std::vector<float> values;
    };

    std::string name;
    float duration = 0;
    std::vector<Track> tracks;

    /// Binds an animation's channels to the skeleton's joints by node name.
    static Clip fromGltf(const gltf::Document& doc, const gltf::Animation& animation, const Skeleton& skeleton);

    /// Writes the pose at `time` (wrapped when looping, held at the end otherwise) over `pose`,
    /// which should start as the rest pose (joints without tracks keep it).
    void sample(float time, bool loop, Pose& pose) const;
};

/// Clips by name, from any number of animation library files.
class ClipLibrary {
public:
    void add(const gltf::Document& doc, const Skeleton& skeleton);
    const Clip* find(const std::string& name) const;
    size_t size() const { return clips_.size(); }

private:
    std::unordered_map<std::string, Clip> clips_;
};

Pose restPose(const Skeleton& skeleton);

/// Model-space joint matrices for skinning: global(joint) * inverseBind(joint).
void jointMatrices(const Skeleton& skeleton, const Pose& pose, std::vector<gfx::Mat4>& out);

} // namespace bg::anim
