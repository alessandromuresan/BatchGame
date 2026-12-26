#pragma once
// A reader for binary glTF (.glb): nodes, skins, triangle meshes with skinning attributes,
// materials' base colours and animations. Presentation only (floats); no textures, no
// sparse accessors, no morph targets: what skinned low-poly characters need.
#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "bg/error.hpp"
#include "bg/gfx.hpp"

namespace bg::gltf {

struct Quat {
    float x = 0, y = 0, z = 0, w = 1;
};

struct Node {
    std::string name;
    int parent = -1;
    std::vector<int> children;
    gfx::Vec3f translation{0, 0, 0};
    Quat rotation{};
    gfx::Vec3f scale{1, 1, 1};
    bool hasMatrix = false;
    gfx::Mat4 matrix = gfx::Mat4::identity();
    int mesh = -1;
    int skin = -1;
};

struct Skin {
    std::vector<int> joints; // node indices
    std::vector<gfx::Mat4> inverseBind;
};

struct Primitive {
    std::vector<gfx::Vec3f> positions;
    std::vector<gfx::Vec3f> normals;
    std::vector<gfx::Vec4f> colors; // linear, may be empty
    std::vector<std::array<uint16_t, 4>> joints;
    std::vector<gfx::Vec4f> weights;
    std::vector<uint32_t> indices;
    int material = -1;
};

struct Mesh {
    std::string name;
    std::vector<Primitive> primitives;
};

struct Material {
    std::string name;
    gfx::Vec4f baseColor{1, 1, 1, 1}; // linear
};

enum class Path : uint8_t { Translation, Rotation, Scale };

struct Channel {
    int node = -1;
    Path path = Path::Translation;
    bool step = false;
    std::vector<float> times;
    std::vector<float> values; // 3 (translation, scale) or 4 (rotation) floats per key
};

struct Animation {
    std::string name;
    std::vector<Channel> channels;
    float duration = 0;
};

struct Document {
    std::vector<Node> nodes;
    std::vector<Skin> skins;
    std::vector<Mesh> meshes;
    std::vector<Material> materials;
    std::vector<Animation> animations;

    int findNode(const std::string& name) const;
};

Error loadGlb(std::span<const uint8_t> bytes, Document* result);
Error loadGlbFile(const std::string& path, Document* result);

} // namespace bg::gltf
