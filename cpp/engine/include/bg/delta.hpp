#pragma once
// Generic snapshot delta compression: XOR against a baseline the receiver already has, then
// run-length encode the zeros. Works on opaque bytes, so it needs no knowledge of the game;
// games get the most out of it by writing entities in stable positions (fixed slots, or
// sorted by id) so unchanged state lines up with the baseline.
//
// Format: varint(length of the result), then pairs of varint(zero run) varint(literal count)
// followed by that many XORed bytes, until the result is complete.
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace bg::delta {

inline void writeVarint(std::vector<uint8_t>& out, uint32_t v) {
    while (v >= 0x80) {
        out.push_back(static_cast<uint8_t>(v | 0x80));
        v >>= 7;
    }
    out.push_back(static_cast<uint8_t>(v));
}

/// Reads a varint at `offset`, advancing it. False if truncated or longer than 5 bytes.
inline bool readVarint(std::span<const uint8_t> in, size_t& offset, uint32_t& value) {
    value = 0;
    for (int shift = 0; shift < 35; shift += 7) {
        if (offset >= in.size()) return false;
        const uint8_t byte = in[offset++];
        value |= static_cast<uint32_t>(byte & 0x7F) << shift;
        if ((byte & 0x80) == 0) return true;
    }
    return false;
}

namespace detail {
inline uint8_t baseAt(std::span<const uint8_t> base, size_t i) { return i < base.size() ? base[i] : uint8_t{0}; }
} // namespace detail

/// Appends the encoding of `current` relative to `base` (which may be empty) to `out`.
inline void encode(std::span<const uint8_t> base, std::span<const uint8_t> current, std::vector<uint8_t>& out) {
    // A literal stretch only ends at a zero run long enough to pay for its own two varints.
    constexpr size_t MinZeroRun = 3;
    writeVarint(out, static_cast<uint32_t>(current.size()));
    size_t i = 0;
    while (i < current.size()) {
        size_t zeros = 0;
        while (i + zeros < current.size() && (current[i + zeros] ^ detail::baseAt(base, i + zeros)) == 0) zeros++;
        i += zeros;

        size_t literalEnd = i;
        while (literalEnd < current.size()) {
            size_t run = 0;
            while (literalEnd + run < current.size() && run < MinZeroRun &&
                   (current[literalEnd + run] ^ detail::baseAt(base, literalEnd + run)) == 0)
                run++;
            if (run >= MinZeroRun || literalEnd + run == current.size()) break;
            literalEnd += run + 1;
        }

        writeVarint(out, static_cast<uint32_t>(zeros));
        writeVarint(out, static_cast<uint32_t>(literalEnd - i));
        for (; i < literalEnd; i++) out.push_back(static_cast<uint8_t>(current[i] ^ detail::baseAt(base, i)));
    }
}

/// Rebuilds the encoded bytes on top of `base` into `out`. False on malformed input.
inline bool decode(std::span<const uint8_t> base, std::span<const uint8_t> encoded, std::vector<uint8_t>& out, size_t maxLength = 1u << 24) {
    size_t offset = 0;
    uint32_t length = 0;
    if (!readVarint(encoded, offset, length) || length > maxLength) return false;
    out.assign(length, 0);
    size_t i = 0;
    while (i < length) {
        uint32_t zeros = 0, literals = 0;
        if (!readVarint(encoded, offset, zeros) || !readVarint(encoded, offset, literals)) return false;
        if (zeros > length - i || literals > length - i - zeros || literals > encoded.size() - offset) return false;
        for (size_t end = i + zeros; i < end; i++) out[i] = detail::baseAt(base, i);
        for (size_t end = i + literals; i < end; i++) out[i] = static_cast<uint8_t>(encoded[offset++] ^ detail::baseAt(base, i));
    }
    return offset == encoded.size();
}

} // namespace bg::delta
