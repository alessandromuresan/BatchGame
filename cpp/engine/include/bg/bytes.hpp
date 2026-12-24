#pragma once
// Little-endian helpers for wire and journal formats. Callers check lengths first.
#include <cstdint>
#include <span>

namespace bg::bytes {

inline void writeU16(std::span<uint8_t> d, uint16_t v) {
    d[0] = static_cast<uint8_t>(v);
    d[1] = static_cast<uint8_t>(v >> 8);
}

inline void writeU32(std::span<uint8_t> d, uint32_t v) {
    for (size_t i = 0; i < 4; i++) d[i] = static_cast<uint8_t>(v >> (8 * i));
}

inline void writeI32(std::span<uint8_t> d, int32_t v) { writeU32(d, static_cast<uint32_t>(v)); }

inline uint16_t readU16(std::span<const uint8_t> s) { return static_cast<uint16_t>(s[0] | (s[1] << 8)); }

inline uint32_t readU32(std::span<const uint8_t> s) {
    return uint32_t{s[0]} | (uint32_t{s[1]} << 8) | (uint32_t{s[2]} << 16) | (uint32_t{s[3]} << 24);
}

inline int32_t readI32(std::span<const uint8_t> s) { return static_cast<int32_t>(readU32(s)); }

} // namespace bg::bytes
