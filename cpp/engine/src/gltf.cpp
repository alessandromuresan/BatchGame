#include "bg/gltf.hpp"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>

#include "bg/json.hpp"

namespace bg::gltf {

namespace {

constexpr uint32_t GlbMagic = 0x46546C67; // "glTF"
constexpr uint32_t ChunkJson = 0x4E4F534A;
constexpr uint32_t ChunkBin = 0x004E4942;

Error fail(Error error, const char* what) {
    logError("glb", what);
    return error;
}

/// The caller checks that the four bytes are there.
uint32_t readU32(std::span<const uint8_t> b, size_t at) {
    return static_cast<uint32_t>(b[at]) | static_cast<uint32_t>(b[at + 1]) << 8 | static_cast<uint32_t>(b[at + 2]) << 16 |
           static_cast<uint32_t>(b[at + 3]) << 24;
}

float number(const json::Value& v, float fallback = 0) {
    if (!v.isNumber()) return fallback;
    return std::strtof(v.numberText().c_str(), nullptr); // full precision, not the 9-decimal Decimal
}

int integer(const json::Value& v, int fallback = -1) { return v.isNumber() ? static_cast<int>(v.asInt()) : fallback; }

enum ComponentType : int { Byte = 5120, UnsignedByte = 5121, Short = 5122, UnsignedShort = 5123, UnsignedInt = 5125, Float = 5126 };

/// 0 = unsupported.
int componentCount(const std::string& type) {
    if (type == "SCALAR") return 1;
    if (type == "VEC2") return 2;
    if (type == "VEC3") return 3;
    if (type == "VEC4") return 4;
    if (type == "MAT4") return 16;
    return 0;
}

/// 0 = unsupported.
int componentSize(int componentType) {
    switch (componentType) {
    case Byte:
    case UnsignedByte: return 1;
    case Short:
    case UnsignedShort: return 2;
    case UnsignedInt:
    case Float: return 4;
    default: return 0;
    }
}

class Reader {
public:
    Reader(const json::Value& root, std::span<const uint8_t> bin) : root_(root), bin_(bin) {}

    /// The accessor's elements as floats (normalized integers become [0, 1] / [-1, 1];
    /// plain integers keep their value), `components` per element.
    Error floats(int accessorIndex, int& components, std::vector<float>* result) const {
        const json::Value& a = root_["accessors"][static_cast<size_t>(accessorIndex)];
        if (!a.isObject()) return fail(Error::BadFormat, "missing accessor");
        if (a.has("sparse")) return fail(Error::Unsupported, "sparse accessors are not supported");
        components = componentCount(a["type"].asString());
        if (components == 0) return fail(Error::Unsupported, "unsupported accessor type");
        const int type = integer(a["componentType"]);
        const bool normalized = a["normalized"].asBool(false);
        const auto count = static_cast<size_t>(integer(a["count"], 0));
        std::vector<float>& out = *result;
        out.assign(count * static_cast<size_t>(components), 0.0f);
        if (!a.has("bufferView")) return Error::None; // all zeros
        const json::Value& view = root_["bufferViews"][static_cast<size_t>(integer(a["bufferView"]))];
        const size_t viewOffset = static_cast<size_t>(integer(view["byteOffset"], 0));
        const size_t offset = viewOffset + static_cast<size_t>(integer(a["byteOffset"], 0));
        const size_t size = static_cast<size_t>(componentSize(type));
        if (size == 0) return fail(Error::Unsupported, "unsupported component type");
        const size_t elementSize = size * static_cast<size_t>(components);
        const size_t stride = view.has("byteStride") ? static_cast<size_t>(integer(view["byteStride"])) : elementSize;
        if (count > 0 && offset + stride * (count - 1) + elementSize > bin_.size()) return fail(Error::BadFormat, "accessor out of range");
        for (size_t i = 0; i < count; i++) {
            const uint8_t* element = bin_.data() + offset + stride * i;
            for (size_t c = 0; c < static_cast<size_t>(components); c++) {
                const uint8_t* p = element + c * size;
                float v = 0;
                switch (type) {
                case Float: std::memcpy(&v, p, 4); break;
                case UnsignedByte: v = normalized ? static_cast<float>(*p) / 255.0f : static_cast<float>(*p); break;
                case Byte: {
                    const auto s = static_cast<int8_t>(*p);
                    v = normalized ? std::max(static_cast<float>(s) / 127.0f, -1.0f) : static_cast<float>(s);
                    break;
                }
                case UnsignedShort: {
                    uint16_t u = 0;
                    std::memcpy(&u, p, 2);
                    v = normalized ? static_cast<float>(u) / 65535.0f : static_cast<float>(u);
                    break;
                }
                case Short: {
                    int16_t s = 0;
                    std::memcpy(&s, p, 2);
                    v = normalized ? std::max(static_cast<float>(s) / 32767.0f, -1.0f) : static_cast<float>(s);
                    break;
                }
                case UnsignedInt: {
                    uint32_t u = 0;
                    std::memcpy(&u, p, 4);
                    v = static_cast<float>(u);
                    break;
                }
                default: break;
                }
                out[i * static_cast<size_t>(components) + c] = v;
            }
        }
        return Error::None;
    }

    Error indices(int accessorIndex, std::vector<uint32_t>* result) const {
        const json::Value& a = root_["accessors"][static_cast<size_t>(accessorIndex)];
        const int type = integer(a["componentType"]);
        const auto count = static_cast<size_t>(integer(a["count"], 0));
        const json::Value& view = root_["bufferViews"][static_cast<size_t>(integer(a["bufferView"]))];
        const size_t offset = static_cast<size_t>(integer(view["byteOffset"], 0)) + static_cast<size_t>(integer(a["byteOffset"], 0));
        const size_t size = static_cast<size_t>(componentSize(type));
        if (size == 0) return fail(Error::Unsupported, "unsupported component type");
        if (offset + size * count > bin_.size()) return fail(Error::BadFormat, "index accessor out of range");
        std::vector<uint32_t>& out = *result;
        out.assign(count, 0);
        for (size_t i = 0; i < count; i++) {
            const uint8_t* p = bin_.data() + offset + size * i;
            if (type == UnsignedByte) out[i] = *p;
            else if (type == UnsignedShort) {
                uint16_t u = 0;
                std::memcpy(&u, p, 2);
                out[i] = u;
            } else {
                std::memcpy(&out[i], p, 4);
            }
        }
        return Error::None;
    }

private:
    const json::Value& root_;
    std::span<const uint8_t> bin_;
};

gfx::Vec3f vec3(const json::Value& v, gfx::Vec3f fallback) {
    if (!v.isArray() || v.size() < 3) return fallback;
    return {number(v[0]), number(v[1]), number(v[2])};
}

} // namespace

int Document::findNode(const std::string& name) const {
    for (size_t i = 0; i < nodes.size(); i++)
        if (nodes[i].name == name) return static_cast<int>(i);
    return -1;
}

Error loadGlb(std::span<const uint8_t> bytes, Document* result) {
    if (bytes.size() < 12 || readU32(bytes, 0) != GlbMagic) return fail(Error::BadFormat, "not a binary glTF file");
    if (readU32(bytes, 4) != 2) return fail(Error::Unsupported, "only glTF 2.0 is supported");
    const size_t total = std::min<size_t>(readU32(bytes, 8), bytes.size());
    std::string_view jsonText;
    std::span<const uint8_t> bin;
    for (size_t at = 12; at + 8 <= total;) {
        const size_t length = readU32(bytes, at);
        const uint32_t type = readU32(bytes, at + 4);
        if (at + 8 + length > total) return fail(Error::BadFormat, "chunk out of range");
        if (type == ChunkJson) jsonText = std::string_view(reinterpret_cast<const char*>(bytes.data() + at + 8), length);
        else if (type == ChunkBin && bin.empty()) bin = bytes.subspan(at + 8, length);
        at += 8 + ((length + 3) & ~size_t{3});
    }
    if (jsonText.empty()) return fail(Error::BadFormat, "no JSON chunk");
    json::Value root;
    if (Error e = json::parse(jsonText, &root); e != Error::None) return e;
    const Reader reader(root, bin);

    Document& doc = *result;
    doc = {};
    for (const json::Value& n : root["nodes"].items()) {
        Node node;
        node.name = n["name"].asString();
        for (const json::Value& c : n["children"].items()) node.children.push_back(integer(c));
        node.translation = vec3(n["translation"], {0, 0, 0});
        node.scale = vec3(n["scale"], {1, 1, 1});
        if (n["rotation"].size() == 4) node.rotation = {number(n["rotation"][0]), number(n["rotation"][1]), number(n["rotation"][2]), number(n["rotation"][3], 1)};
        if (n["matrix"].size() == 16) {
            node.hasMatrix = true;
            for (size_t i = 0; i < 16; i++) node.matrix.m[i] = number(n["matrix"][i]);
        }
        node.mesh = integer(n["mesh"]);
        node.skin = integer(n["skin"]);
        doc.nodes.push_back(std::move(node));
    }
    for (size_t i = 0; i < doc.nodes.size(); i++)
        for (int c : doc.nodes[i].children)
            if (c >= 0 && c < static_cast<int>(doc.nodes.size())) doc.nodes[static_cast<size_t>(c)].parent = static_cast<int>(i);

    for (const json::Value& s : root["skins"].items()) {
        Skin skin;
        for (const json::Value& j : s["joints"].items()) skin.joints.push_back(integer(j));
        if (s.has("inverseBindMatrices")) {
            int components = 0;
            std::vector<float> m;
            if (Error e = reader.floats(integer(s["inverseBindMatrices"]), components, &m); e != Error::None) return e;
            for (size_t i = 0; i + 16 <= m.size(); i += 16) {
                gfx::Mat4 mat;
                std::copy_n(m.begin() + static_cast<std::ptrdiff_t>(i), 16, mat.m.begin());
                skin.inverseBind.push_back(mat);
            }
        }
        skin.inverseBind.resize(skin.joints.size(), gfx::Mat4::identity());
        doc.skins.push_back(std::move(skin));
    }

    for (const json::Value& m : root["materials"].items()) {
        Material material;
        material.name = m["name"].asString();
        const json::Value& c = m["pbrMetallicRoughness"]["baseColorFactor"];
        if (c.size() == 4) material.baseColor = {number(c[0]), number(c[1]), number(c[2]), number(c[3])};
        doc.materials.push_back(material);
    }

    for (const json::Value& m : root["meshes"].items()) {
        Mesh mesh;
        mesh.name = m["name"].asString();
        for (const json::Value& p : m["primitives"].items()) {
            if (integer(p["mode"], 4) != 4) continue; // triangles only
            Primitive prim;
            prim.material = integer(p["material"]);
            const json::Value& attr = p["attributes"];
            int n = 0;
            std::vector<float> v;
            if (attr.has("POSITION")) {
                if (Error e = reader.floats(integer(attr["POSITION"]), n, &v); e != Error::None) return e;
                for (size_t i = 0; i + 2 < v.size(); i += 3) prim.positions.push_back({v[i], v[i + 1], v[i + 2]});
            }
            if (attr.has("NORMAL")) {
                if (Error e = reader.floats(integer(attr["NORMAL"]), n, &v); e != Error::None) return e;
                for (size_t i = 0; i + 2 < v.size(); i += 3) prim.normals.push_back({v[i], v[i + 1], v[i + 2]});
            }
            if (attr.has("COLOR_0")) {
                if (Error e = reader.floats(integer(attr["COLOR_0"]), n, &v); e != Error::None) return e;
                for (size_t i = 0; i + static_cast<size_t>(n) <= v.size(); i += static_cast<size_t>(n))
                    prim.colors.push_back({v[i], v[i + 1], v[i + 2], n == 4 ? v[i + 3] : 1.0f});
            }
            if (attr.has("JOINTS_0")) {
                if (Error e = reader.floats(integer(attr["JOINTS_0"]), n, &v); e != Error::None) return e;
                for (size_t i = 0; i + 3 < v.size(); i += 4)
                    prim.joints.push_back({static_cast<uint16_t>(v[i]), static_cast<uint16_t>(v[i + 1]), static_cast<uint16_t>(v[i + 2]), static_cast<uint16_t>(v[i + 3])});
            }
            if (attr.has("WEIGHTS_0")) {
                if (Error e = reader.floats(integer(attr["WEIGHTS_0"]), n, &v); e != Error::None) return e;
                for (size_t i = 0; i + 3 < v.size(); i += 4) prim.weights.push_back({v[i], v[i + 1], v[i + 2], v[i + 3]});
            }
            if (p.has("indices")) {
                if (Error e = reader.indices(integer(p["indices"]), &prim.indices); e != Error::None) return e;
            } else {
                for (uint32_t i = 0; i < prim.positions.size(); i++) prim.indices.push_back(i);
            }
            mesh.primitives.push_back(std::move(prim));
        }
        doc.meshes.push_back(std::move(mesh));
    }

    for (const json::Value& a : root["animations"].items()) {
        Animation anim;
        anim.name = a["name"].asString();
        const json::Value& samplers = a["samplers"];
        for (const json::Value& c : a["channels"].items()) {
            const std::string path = c["target"]["path"].asString();
            Channel ch;
            if (path == "translation") ch.path = Path::Translation;
            else if (path == "rotation") ch.path = Path::Rotation;
            else if (path == "scale") ch.path = Path::Scale;
            else continue; // morph weights
            ch.node = integer(c["target"]["node"]);
            const json::Value& s = samplers[static_cast<size_t>(integer(c["sampler"]))];
            const std::string interpolation = s["interpolation"].asString("LINEAR");
            if (interpolation == "CUBICSPLINE") return fail(Error::Unsupported, "cubic spline animation is not supported");
            ch.step = interpolation == "STEP";
            int n = 0;
            if (Error e = reader.floats(integer(s["input"]), n, &ch.times); e != Error::None) return e;
            if (Error e = reader.floats(integer(s["output"]), n, &ch.values); e != Error::None) return e;
            if (!ch.times.empty()) anim.duration = std::max(anim.duration, ch.times.back());
            anim.channels.push_back(std::move(ch));
        }
        doc.animations.push_back(std::move(anim));
    }
    return Error::None;
}

Error loadGlbFile(const std::string& path, Document* result) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return Error::NotFound;
    const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return loadGlb(bytes, result);
}

} // namespace bg::gltf
