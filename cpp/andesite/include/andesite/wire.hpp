#pragma once
// Bounds-checked little-endian writer and reader for snapshots and reliable messages.
// A reader past the end returns zeros and remembers that it failed.
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace andesite {

class Writer {
public:
    explicit Writer(std::span<uint8_t> dest) : dest_(dest) {}

    void u8(uint32_t v) { put(static_cast<uint8_t>(v)); }
    void u16(uint32_t v) {
        put(static_cast<uint8_t>(v));
        put(static_cast<uint8_t>(v >> 8));
    }
    void u32(uint32_t v) {
        for (int i = 0; i < 4; i++) put(static_cast<uint8_t>(v >> (8 * i)));
    }
    void i16(int32_t v) { u16(static_cast<uint16_t>(static_cast<int16_t>(v))); }
    void i32(int32_t v) { u32(static_cast<uint32_t>(v)); }
    void u64(uint64_t v) {
        u32(static_cast<uint32_t>(v));
        u32(static_cast<uint32_t>(v >> 32));
    }
    /// Length-prefixed (u16) string.
    void str(std::string_view s) {
        const size_t n = std::min<size_t>(s.size(), 65535);
        u16(static_cast<uint32_t>(n));
        for (size_t i = 0; i < n; i++) put(static_cast<uint8_t>(s[i]));
    }

    /// Reserve a byte to fill later (counts written after their items).
    size_t mark() {
        const size_t at = at_;
        put(0);
        return at;
    }
    void patch(size_t at, uint8_t v) {
        if (at < dest_.size()) dest_[at] = v;
    }
    size_t mark16() {
        const size_t at = at_;
        u16(0);
        return at;
    }
    void patch16(size_t at, uint16_t v) {
        if (at + 1 < dest_.size()) {
            dest_[at] = static_cast<uint8_t>(v);
            dest_[at + 1] = static_cast<uint8_t>(v >> 8);
        }
    }

    size_t size() const { return at_; }
    size_t remaining() const { return at_ <= dest_.size() ? dest_.size() - at_ : 0; }
    bool ok() const { return at_ <= dest_.size(); }

private:
    void put(uint8_t b) {
        if (at_ < dest_.size()) dest_[at_] = b;
        at_++;
    }

    std::span<uint8_t> dest_;
    size_t at_ = 0;
};

/// Growable writer for reliable messages.
class MessageWriter {
public:
    void u8(uint32_t v) { bytes_.push_back(static_cast<uint8_t>(v)); }
    void u16(uint32_t v) {
        u8(v);
        u8(v >> 8);
    }
    void u32(uint32_t v) {
        for (int i = 0; i < 4; i++) u8(v >> (8 * i));
    }
    void i16(int32_t v) { u16(static_cast<uint16_t>(static_cast<int16_t>(v))); }
    void i32(int32_t v) { u32(static_cast<uint32_t>(v)); }
    void u64(uint64_t v) {
        u32(static_cast<uint32_t>(v));
        u32(static_cast<uint32_t>(v >> 32));
    }
    void str(std::string_view s) {
        const size_t n = std::min<size_t>(s.size(), 65535);
        u16(static_cast<uint32_t>(n));
        bytes_.insert(bytes_.end(), s.begin(), s.begin() + static_cast<std::ptrdiff_t>(n));
    }
    std::span<const uint8_t> bytes() const { return bytes_; }
    void clear() { bytes_.clear(); }

private:
    std::vector<uint8_t> bytes_;
};

class Reader {
public:
    explicit Reader(std::span<const uint8_t> src) : src_(src) {}

    uint8_t u8() { return get(); }
    uint16_t u16() {
        const uint16_t lo = get();
        return static_cast<uint16_t>(lo | (get() << 8));
    }
    uint32_t u32() {
        uint32_t v = 0;
        for (int i = 0; i < 4; i++) v |= uint32_t{get()} << (8 * i);
        return v;
    }
    int16_t i16() { return static_cast<int16_t>(u16()); }
    int32_t i32() { return static_cast<int32_t>(u32()); }
    uint64_t u64() {
        const uint64_t lo = u32();
        return lo | (uint64_t{u32()} << 32);
    }
    std::string str() {
        const uint16_t n = u16();
        std::string s;
        for (uint16_t i = 0; i < n && ok(); i++) s += static_cast<char>(get());
        return s;
    }

    bool ok() const { return !failed_; }
    bool atEnd() const { return at_ >= src_.size(); }
    size_t position() const { return at_; }

private:
    uint8_t get() {
        if (at_ >= src_.size()) {
            failed_ = true;
            return 0;
        }
        return src_[at_++];
    }

    std::span<const uint8_t> src_;
    size_t at_ = 0;
    bool failed_ = false;
};

} // namespace andesite
