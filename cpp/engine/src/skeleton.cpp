#include "bg/skeleton.hpp"

#include <algorithm>
#include <cmath>
#include <functional>

namespace bg::anim {

namespace {

gfx::Mat4 rotationMatrix(Quat q) {
    const float x = q.x, y = q.y, z = q.z, w = q.w;
    gfx::Mat4 m = gfx::Mat4::identity();
    m.m[0] = 1 - 2 * (y * y + z * z);
    m.m[1] = 2 * (x * y + z * w);
    m.m[2] = 2 * (x * z - y * w);
    m.m[4] = 2 * (x * y - z * w);
    m.m[5] = 1 - 2 * (x * x + z * z);
    m.m[6] = 2 * (y * z + x * w);
    m.m[8] = 2 * (x * z + y * w);
    m.m[9] = 2 * (y * z - x * w);
    m.m[10] = 1 - 2 * (x * x + y * y);
    return m;
}

Quat normalized(Quat q) {
    const float l = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    if (l <= 0) return {};
    return {q.x / l, q.y / l, q.z / l, q.w / l};
}

gfx::Mat4 nodeMatrix(const gltf::Node& n) {
    if (n.hasMatrix) return n.matrix;
    return Transform{n.translation, n.rotation, n.scale}.matrix();
}

} // namespace

gfx::Mat4 Transform::matrix() const { return gfx::Mat4::translation(translation) * rotationMatrix(rotation) * gfx::Mat4::scaling(scale); }

Quat slerp(Quat a, Quat b, float t) {
    float d = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
    if (d < 0) { // the short way round
        b = {-b.x, -b.y, -b.z, -b.w};
        d = -d;
    }
    if (d > 0.9995f) return normalized({a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t});
    const float theta = std::acos(std::clamp(d, -1.0f, 1.0f));
    const float s = std::sin(theta);
    const float wa = std::sin((1 - t) * theta) / s, wb = std::sin(t * theta) / s;
    return {a.x * wa + b.x * wb, a.y * wa + b.y * wb, a.z * wa + b.z * wb, a.w * wa + b.w * wb};
}

int Skeleton::find(const std::string& name) const {
    for (size_t i = 0; i < names.size(); i++)
        if (names[i] == name) return static_cast<int>(i);
    return -1;
}

Skeleton Skeleton::fromGltf(const gltf::Document& doc, int skinIndex) {
    Skeleton s;
    if (skinIndex < 0 || skinIndex >= static_cast<int>(doc.skins.size())) return s;
    const gltf::Skin& skin = doc.skins[static_cast<size_t>(skinIndex)];
    std::vector<int> jointOfNode(doc.nodes.size(), -1);
    for (size_t j = 0; j < skin.joints.size(); j++) jointOfNode[static_cast<size_t>(skin.joints[j])] = static_cast<int>(j);
    for (size_t j = 0; j < skin.joints.size(); j++) {
        const gltf::Node& n = doc.nodes[static_cast<size_t>(skin.joints[j])];
        s.names.push_back(n.name);
        s.rest.push_back({n.translation, n.rotation, n.scale});
        s.inverseBind.push_back(skin.inverseBind[j]);
        // Nearest ancestor that is a joint.
        int parent = n.parent, joint = -1;
        while (parent >= 0 && (joint = jointOfNode[static_cast<size_t>(parent)]) < 0) parent = doc.nodes[static_cast<size_t>(parent)].parent;
        s.parents.push_back(joint);
    }
    // The root joint's non-joint ancestors (the armature) apply to the whole skeleton.
    for (size_t j = 0; j < s.parents.size(); j++) {
        if (s.parents[j] >= 0) continue;
        gfx::Mat4 m = gfx::Mat4::identity();
        for (int p = doc.nodes[static_cast<size_t>(skin.joints[j])].parent; p >= 0; p = doc.nodes[static_cast<size_t>(p)].parent)
            m = nodeMatrix(doc.nodes[static_cast<size_t>(p)]) * m;
        s.rootTransform = m;
        break;
    }
    // Evaluation order: parents first.
    std::vector<bool> placed(s.size(), false);
    std::function<void(int)> place = [&](int j) {
        if (placed[static_cast<size_t>(j)]) return;
        if (s.parents[static_cast<size_t>(j)] >= 0) place(s.parents[static_cast<size_t>(j)]);
        placed[static_cast<size_t>(j)] = true;
        s.order.push_back(j);
    };
    for (size_t j = 0; j < s.size(); j++) place(static_cast<int>(j));
    return s;
}

Clip Clip::fromGltf(const gltf::Document& doc, const gltf::Animation& animation, const Skeleton& skeleton) {
    Clip clip;
    clip.name = animation.name;
    clip.duration = animation.duration;
    for (const gltf::Channel& ch : animation.channels) {
        if (ch.node < 0 || ch.node >= static_cast<int>(doc.nodes.size())) continue;
        const int joint = skeleton.find(doc.nodes[static_cast<size_t>(ch.node)].name);
        if (joint < 0) continue;
        clip.tracks.push_back({joint, ch.path, ch.step, ch.times, ch.values});
    }
    return clip;
}

void Clip::sample(float time, bool loop, Pose& pose) const {
    if (duration > 0) time = loop ? std::fmod(std::max(time, 0.0f), duration) : std::clamp(time, 0.0f, duration);
    for (const Track& t : tracks) {
        if (t.times.empty() || static_cast<size_t>(t.joint) >= pose.size()) continue;
        const size_t width = t.path == gltf::Path::Rotation ? 4 : 3;
        // The key at or before `time`.
        const auto it = std::upper_bound(t.times.begin(), t.times.end(), time);
        const size_t next = static_cast<size_t>(std::min<std::ptrdiff_t>(it - t.times.begin(), static_cast<std::ptrdiff_t>(t.times.size()) - 1));
        const size_t prev = next == 0 ? 0 : (it == t.times.end() ? t.times.size() - 1 : next - 1);
        float w = 0;
        if (!t.step && next != prev) w = std::clamp((time - t.times[prev]) / std::max(t.times[next] - t.times[prev], 1e-6f), 0.0f, 1.0f);
        const float* a = &t.values[prev * width];
        const float* b = &t.values[(w > 0 ? next : prev) * width];
        Transform& out = pose[static_cast<size_t>(t.joint)];
        if (t.path == gltf::Path::Rotation) {
            out.rotation = slerp({a[0], a[1], a[2], a[3]}, {b[0], b[1], b[2], b[3]}, w);
        } else {
            const gfx::Vec3f v{a[0] + (b[0] - a[0]) * w, a[1] + (b[1] - a[1]) * w, a[2] + (b[2] - a[2]) * w};
            if (t.path == gltf::Path::Translation) out.translation = v;
            else out.scale = v;
        }
    }
}

void ClipLibrary::add(const gltf::Document& doc, const Skeleton& skeleton) {
    for (const gltf::Animation& a : doc.animations) clips_.insert_or_assign(a.name, Clip::fromGltf(doc, a, skeleton));
}

const Clip* ClipLibrary::find(const std::string& name) const {
    const auto it = clips_.find(name);
    return it == clips_.end() ? nullptr : &it->second;
}

Pose restPose(const Skeleton& skeleton) { return skeleton.rest; }

void jointMatrices(const Skeleton& skeleton, const Pose& pose, std::vector<gfx::Mat4>& out) {
    std::vector<gfx::Mat4> global(skeleton.size());
    for (int j : skeleton.order) {
        const auto index = static_cast<size_t>(j);
        const gfx::Mat4 local = pose[index].matrix();
        const int parent = skeleton.parents[index];
        global[index] = (parent >= 0 ? global[static_cast<size_t>(parent)] : skeleton.rootTransform) * local;
    }
    out.resize(skeleton.size());
    for (size_t j = 0; j < skeleton.size(); j++) out[j] = global[j] * skeleton.inverseBind[j];
}

} // namespace bg::anim
