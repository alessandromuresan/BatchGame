#pragma once
// models/characters.bin, written by tools/psx_models.py and used in place. Little-endian, every
// structure 4-byte aligned. Also read by a test on the PC, so nothing here needs the PlayStation.
#include <cstddef>
#include <cstdint>

namespace psx::model {

/// Model coordinates: 400 per metre, 4 per world unit. x = the character's left, y = up, z = forward.
constexpr int UnitsPerWorldUnit = 4;

struct Header {
    char magic[4]; // "APS1"
    uint16_t models, clips, bones, reserved;
    uint32_t bytes;
};
/// `models` entries, then `clips` entries, follow the header.
struct Entry {
    char name[24];
    uint16_t count; // a model's groups, a clip's keys
    uint16_t extra; // a model's faces; a clip's speed in 1/4096 keys per tick (60 a second)
    uint32_t offset;
};

/// What hangs on one bone. Its vertices follow, then its faces.
struct Group {
    uint8_t bone;
    uint8_t vertexTriples; // the GTE projects three at a time
    uint8_t faces;
    uint8_t reserved;
};
struct Vertex {
    int16_t x, y, z, pad;
};
struct Face {
    uint8_t corner[4]; // in the GPU's order: 0 1 2, 1 2 3
    int16_t nx, ny, nz; // 4096 = 1
    uint16_t pad;
    uint8_t r, g, b;
    uint8_t code; // the GPU command: 0x28 = four corners, 0x20 = three
};

/// A bone's motion from the bind pose, in model space. A key has one per bone.
struct BoneKey {
    int16_t rotation[4]; // quaternion x y z w, 4096 = 1
    int16_t x, y, z;
};

static_assert(sizeof(Header) == 16 && sizeof(Entry) == 32 && sizeof(Group) == 4 && sizeof(Vertex) == 8 && sizeof(Face) == 16 && sizeof(BoneKey) == 14);

class File {
public:
    /// `data` must be 4-byte aligned.
    explicit File(const void* data) : base_(static_cast<const uint8_t*>(data)) {}
    const Header& header() const { return *reinterpret_cast<const Header*>(base_); }
    bool valid() const { return header().magic[0] == 'A' && header().magic[1] == 'P' && header().magic[2] == 'S' && header().magic[3] == '1'; }
    const Entry* model(int i) const { return entries() + i; }
    const Entry* clip(int i) const { return entries() + header().models + i; }
    /// The index, or -1.
    int findModel(const char* name) const { return find(name, entries(), header().models); }
    int findClip(const char* name) const { return find(name, entries() + header().models, header().clips); }
    const Group* groups(const Entry& model) const { return reinterpret_cast<const Group*>(base_ + model.offset); }
    const BoneKey* key(const Entry& clip, int k) const { return reinterpret_cast<const BoneKey*>(base_ + clip.offset) + k * header().bones; }

    static const Vertex* vertices(const Group& g) { return reinterpret_cast<const Vertex*>(&g + 1); }
    static const Face* faces(const Group& g) { return reinterpret_cast<const Face*>(vertices(g) + g.vertexTriples * 3); }
    static const Group* next(const Group& g) { return reinterpret_cast<const Group*>(faces(g) + g.faces); }

private:
    const Entry* entries() const { return reinterpret_cast<const Entry*>(base_ + sizeof(Header)); }
    static int find(const char* name, const Entry* list, int count) {
        for (int i = 0; i < count; i++) {
            size_t c = 0;
            while (c < sizeof list[i].name && name[c] != '\0' && name[c] == list[i].name[c]) c++;
            if (c < sizeof list[i].name && name[c] == '\0' && list[i].name[c] == '\0') return i;
        }
        return -1;
    }
    const uint8_t* base_;
};

} // namespace psx::model
