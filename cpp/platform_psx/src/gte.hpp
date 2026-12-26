#pragma once
// The PlayStation's geometry coprocessor (GTE), written from its public register description.
// The SDK's own GTE library is not used: part of it comes from Sony's.
#include <cstdint>

namespace psx::gte {

/// A point as the GTE loads it: 16-bit, so relative to something near.
struct alignas(4) Vertex {
    int16_t x, y, z, pad;
};
/// 3.12 fixed point.
struct Matrix {
    int32_t m[3][3];
};
struct ScreenPoint {
    int16_t x, y;
};

inline void enable() {
    uint32_t status;
    __asm__ volatile("mfc0 %0, $12\n nop\n" : "=r"(status));
    status |= 0x40000000;
    __asm__ volatile("mtc0 %0, $12\n nop\n nop\n" : : "r"(status));
}

template <int Register>
inline void setControl(uint32_t value) {
    __asm__ volatile("ctc2 %0, $%1\n nop\n nop\n" : : "r"(value), "i"(Register));
}

/// Screen centre in pixels, and the distance to the projection plane (also in pixels).
inline void setScreen(int centerX, int centerY, int distance) {
    setControl<24>(static_cast<uint32_t>(centerX) << 16);
    setControl<25>(static_cast<uint32_t>(centerY) << 16);
    setControl<26>(static_cast<uint32_t>(distance));
}

inline void setCamera(const Matrix& r, int32_t x, int32_t y, int32_t z) {
    auto two = [](int32_t low, int32_t high) { return (static_cast<uint32_t>(low) & 0xFFFF) | (static_cast<uint32_t>(high) << 16); };
    setControl<0>(two(r.m[0][0], r.m[0][1]));
    setControl<1>(two(r.m[0][2], r.m[1][0]));
    setControl<2>(two(r.m[1][1], r.m[1][2]));
    setControl<3>(two(r.m[2][0], r.m[2][1]));
    setControl<4>(static_cast<uint32_t>(r.m[2][2]));
    setControl<5>(static_cast<uint32_t>(x));
    setControl<6>(static_cast<uint32_t>(y));
    setControl<7>(static_cast<uint32_t>(z));
}

/// One light. Directions are to the light, in the space of the normals; 4096 = 1.
inline void setLightDirection(int32_t x, int32_t y, int32_t z) {
    setControl<8>((static_cast<uint32_t>(x) & 0xFFFF) | (static_cast<uint32_t>(y) << 16));
    setControl<9>(static_cast<uint32_t>(z) & 0xFFFF);
}
/// 4096 = full strength. Switches the other two lights off.
inline void setLightColor(int32_t r, int32_t g, int32_t b) {
    setControl<10>(0);
    setControl<11>(0);
    setControl<12>(0);
    setControl<16>(static_cast<uint32_t>(r) & 0xFFFF); // red from light 1, 2
    setControl<17>(static_cast<uint32_t>(g) << 16); // red from 3, green from 1
    setControl<18>(0);
    setControl<19>(static_cast<uint32_t>(b) & 0xFFFF); // blue from 1, 2
    setControl<20>(0);
}
inline void setAmbient(int32_t r, int32_t g, int32_t b) {
    setControl<13>(static_cast<uint32_t>(r));
    setControl<14>(static_cast<uint32_t>(g));
    setControl<15>(static_cast<uint32_t>(b));
}

/// The camera matrix times a vector (MVMVA), 4096 = 1; plus the camera's translation if asked for.
template <bool Translate>
inline void transform(const Vertex& v, int32_t (&out)[3]) {
    __asm__ volatile("lwc2 $0, 0(%0)\n"
                     "lwc2 $1, 4(%0)\n"
                     "nop\n nop\n"
                     "cop2 %2\n"
                     "nop\n"
                     "swc2 $25, 0(%1)\n"
                     "swc2 $26, 4(%1)\n"
                     "swc2 $27, 8(%1)\n"
                     :
                     : "r"(&v), "r"(out), "i"(Translate ? 0x0480012 : 0x0486012)
                     : "memory");
}

/// Projects three points (RTPT): screen positions and depths.
inline void projectTriple(const void* vertices, ScreenPoint* out, uint16_t* depths) {
    uint32_t z0, z1, z2;
    __asm__ volatile("lwc2 $0, 0(%3)\n"
                     "lwc2 $1, 4(%3)\n"
                     "lwc2 $2, 8(%3)\n"
                     "lwc2 $3, 12(%3)\n"
                     "lwc2 $4, 16(%3)\n"
                     "lwc2 $5, 20(%3)\n"
                     "nop\n nop\n"
                     "cop2 0x0280030\n"
                     "nop\n"
                     "swc2 $12, 0(%4)\n"
                     "swc2 $13, 4(%4)\n"
                     "swc2 $14, 8(%4)\n"
                     "mfc2 %0, $17\n"
                     "mfc2 %1, $18\n"
                     "mfc2 %2, $19\n"
                     "nop\n"
                     : "=&r"(z0), "=&r"(z1), "=&r"(z2)
                     : "r"(vertices), "r"(out)
                     : "memory");
    depths[0] = static_cast<uint16_t>(z0);
    depths[1] = static_cast<uint16_t>(z1);
    depths[2] = static_cast<uint16_t>(z2);
}

/// Twice the signed area of a triangle on the screen (NCLIP); negative = anticlockwise from its front.
inline int32_t winding(const ScreenPoint& a, const ScreenPoint& b, const ScreenPoint& c) {
    int32_t area;
    __asm__ volatile("lwc2 $12, 0(%1)\n"
                     "lwc2 $13, 0(%2)\n"
                     "lwc2 $14, 0(%3)\n"
                     "nop\n nop\n"
                     "cop2 0x1400006\n"
                     "nop\n"
                     "mfc2 %0, $24\n"
                     "nop\n"
                     : "=r"(area)
                     : "r"(&a), "r"(&b), "r"(&c)
                     : "memory");
    return area;
}

/// Lights a colour (with the GPU command in its top byte) by a normal (NCCS).
inline void shade(const void* normal, const void* color, void* out) {
    __asm__ volatile("lwc2 $0, 0(%0)\n"
                     "lwc2 $1, 4(%0)\n"
                     "lwc2 $6, 0(%1)\n"
                     "nop\n nop\n"
                     "cop2 0x108041B\n"
                     "nop\n"
                     "swc2 $22, 0(%2)\n"
                     :
                     : "r"(normal), "r"(color), "r"(out)
                     : "memory");
}

/// Projects one point (RTPS). Returns its depth; 0 = behind the camera.
inline int32_t project(const Vertex& v, ScreenPoint* out) {
    int32_t depth;
    __asm__ volatile("lwc2 $0, 0(%1)\n"
                     "lwc2 $1, 4(%1)\n"
                     "nop\n nop\n"
                     "cop2 0x0180001\n"
                     "nop\n"
                     "swc2 $14, 0(%2)\n"
                     "mfc2 %0, $19\n"
                     "nop\n nop\n"
                     : "=&r"(depth)
                     : "r"(&v), "r"(out)
                     : "memory");
    return depth;
}

/// Projects three points at once (RTPT).
inline void project3(const Vertex* v, ScreenPoint* out) {
    __asm__ volatile("lwc2 $0, 0(%0)\n"
                     "lwc2 $1, 4(%0)\n"
                     "lwc2 $2, 8(%0)\n"
                     "lwc2 $3, 12(%0)\n"
                     "lwc2 $4, 16(%0)\n"
                     "lwc2 $5, 20(%0)\n"
                     "nop\n nop\n"
                     "cop2 0x0280030\n"
                     "nop\n"
                     "swc2 $12, 0(%1)\n"
                     "swc2 $13, 4(%1)\n"
                     "swc2 $14, 8(%1)\n"
                     :
                     : "r"(v), "r"(out)
                     : "memory");
}

} // namespace psx::gte
