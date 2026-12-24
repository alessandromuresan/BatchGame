// Minimal PNG encoder for debug screenshots: 8-bit RGB, no filtering, and zlib "stored"
// (uncompressed) deflate blocks, so it needs no compression library.
#include <array>
#include <cstdint>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace bg::sdl {

namespace {

std::array<uint32_t, 256> buildCrcTable() {
    std::array<uint32_t, 256> table{};
    for (uint32_t n = 0; n < 256; n++) {
        uint32_t c = n;
        for (int k = 0; k < 8; k++) c = (c & 1) != 0 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        table[n] = c;
    }
    return table;
}

uint32_t crc(uint32_t value, const uint8_t* data, size_t length) {
    static const auto table = buildCrcTable();
    for (size_t i = 0; i < length; i++) value = table[(value ^ data[i]) & 0xFF] ^ (value >> 8);
    return value;
}

void putBigEndian(std::vector<uint8_t>& out, uint32_t v) {
    for (int shift = 24; shift >= 0; shift -= 8) out.push_back(static_cast<uint8_t>(v >> shift));
}

void writeChunk(std::ofstream& file, const char (&type)[5], const std::vector<uint8_t>& data) {
    std::vector<uint8_t> chunk;
    putBigEndian(chunk, static_cast<uint32_t>(data.size()));
    chunk.insert(chunk.end(), type, type + 4);
    chunk.insert(chunk.end(), data.begin(), data.end());
    putBigEndian(chunk, crc(0xFFFFFFFFu, chunk.data() + 4, chunk.size() - 4) ^ 0xFFFFFFFFu);
    file.write(reinterpret_cast<const char*>(chunk.data()), static_cast<std::streamsize>(chunk.size()));
}

std::vector<uint8_t> zlibStored(const std::vector<uint8_t>& raw) {
    std::vector<uint8_t> out{0x78, 0x01};
    size_t offset = 0;
    do {
        const size_t length = std::min<size_t>(65535, raw.size() - offset);
        const bool last = offset + length == raw.size();
        out.push_back(last ? 1 : 0);
        out.push_back(static_cast<uint8_t>(length));
        out.push_back(static_cast<uint8_t>(length >> 8));
        out.push_back(static_cast<uint8_t>(~length));
        out.push_back(static_cast<uint8_t>(~length >> 8));
        out.insert(out.end(), raw.begin() + static_cast<std::ptrdiff_t>(offset), raw.begin() + static_cast<std::ptrdiff_t>(offset + length));
        offset += length;
    } while (offset < raw.size());

    uint32_t a = 1, b = 0; // Adler-32
    for (uint8_t byte : raw) {
        a = (a + byte) % 65521;
        b = (b + a) % 65521;
    }
    putBigEndian(out, (b << 16) | a);
    return out;
}

} // namespace

void writePngBgra(const std::string& path, const std::vector<uint8_t>& bgra, int width, int height) {
    const auto w = static_cast<size_t>(width), h = static_cast<size_t>(height);
    std::vector<uint8_t> raw;
    raw.reserve(h * (1 + w * 3));
    for (size_t y = 0; y < h; y++) {
        raw.push_back(0); // filter: none
        for (size_t x = 0; x < w; x++) {
            const size_t i = (y * w + x) * 4;
            raw.push_back(bgra[i + 2]);
            raw.push_back(bgra[i + 1]);
            raw.push_back(bgra[i]);
        }
    }

    std::ofstream file(path, std::ios::binary);
    if (!file) throw std::runtime_error("cannot write " + path);
    static constexpr uint8_t signature[] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    file.write(reinterpret_cast<const char*>(signature), sizeof signature);

    std::vector<uint8_t> header;
    putBigEndian(header, static_cast<uint32_t>(width));
    putBigEndian(header, static_cast<uint32_t>(height));
    header.insert(header.end(), {8, 2, 0, 0, 0}); // 8-bit, RGB, deflate, no filter, no interlace
    writeChunk(file, "IHDR", header);
    writeChunk(file, "IDAT", zlibStored(raw));
    writeChunk(file, "IEND", {});
}

} // namespace bg::sdl
