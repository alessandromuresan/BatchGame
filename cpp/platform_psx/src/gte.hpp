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
