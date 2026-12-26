#include "qr.hpp"

namespace psx::qr {

namespace {

// For error correction M, by version.
constexpr uint8_t CorrectionPerBlock[] = {0, 10, 16, 26, 18, 24, 16, 18, 22, 22, 26, 30};
constexpr uint8_t Blocks[] = {0, 1, 1, 1, 2, 2, 4, 4, 4, 5, 5, 5};
constexpr uint16_t Bytes[] = {0, 26, 44, 70, 100, 134, 172, 196, 242, 292, 346, 404}; // correction included

int dataBytes(int version) { return Bytes[version] - CorrectionPerBlock[version] * Blocks[version]; }
int lengthBits(int version) { return version < 10 ? 8 : 16; }

uint8_t multiply(uint8_t a, uint8_t b) { // in the field QR codes calculate in
    unsigned r = 0;
    for (int i = 7; i >= 0; i--) {
        r = (r << 1) ^ ((r >> 7) * 0x11D);
        if ((b >> i & 1) != 0) r ^= a;
    }
    return static_cast<uint8_t>(r);
}

void correction(const uint8_t* data, int count, int degree, uint8_t* out) {
    uint8_t divisor[30] = {};
    divisor[degree - 1] = 1;
    uint8_t root = 1;
    for (int i = 0; i < degree; i++) {
        for (int j = 0; j < degree; j++) {
            divisor[j] = multiply(divisor[j], root);
            if (j + 1 < degree) divisor[j] = static_cast<uint8_t>(divisor[j] ^ divisor[j + 1]);
        }
        root = multiply(root, 2);
    }
    for (int j = 0; j < degree; j++) out[j] = 0;
    for (int i = 0; i < count; i++) {
        const auto factor = static_cast<uint8_t>(data[i] ^ out[0]);
        for (int j = 0; j < degree; j++) out[j] = static_cast<uint8_t>((j + 1 < degree ? out[j + 1] : 0) ^ multiply(divisor[j], factor));
    }
}

void put(Code& c, int x, int y, bool dark) {
    if (x < 0 || y < 0 || x >= c.size || y >= c.size) return;
    c.dark[y][x] = dark ? 1 : 0;
    c.fixed[y][x] = 1;
}

void square(Code& c, int middleX, int middleY, int reach, int ringA, int ringB) {
    for (int y = -reach; y <= reach; y++)
        for (int x = -reach; x <= reach; x++) {
            const int ax = x < 0 ? -x : x, ay = y < 0 ? -y : y, ring = ax > ay ? ax : ay;
            put(c, middleX + x, middleY + y, ring != ringA && ring != ringB);
        }
}

void format(Code& c, int mask) {
    const int data = mask; // correction M is 00
    int rest = data;
    for (int i = 0; i < 10; i++) rest = (rest << 1) ^ ((rest >> 9) * 0x537);
    const int bits = (data << 10 | rest) ^ 0x5412;
    auto bit = [bits](int i) { return (bits >> i & 1) != 0; };
    for (int i = 0; i <= 5; i++) put(c, 8, i, bit(i));
    put(c, 8, 7, bit(6));
    put(c, 8, 8, bit(7));
    put(c, 7, 8, bit(8));
    for (int i = 9; i < 15; i++) put(c, 14 - i, 8, bit(i));
    for (int i = 0; i < 8; i++) put(c, c.size - 1 - i, 8, bit(i));
    for (int i = 8; i < 15; i++) put(c, 8, c.size - 15 + i, bit(i));
    put(c, 8, c.size - 8, true);
}

void patterns(Code& c, int version) {
    for (int i = 0; i < c.size; i++) {
        put(c, 6, i, i % 2 == 0);
        put(c, i, 6, i % 2 == 0);
    }
    square(c, 3, 3, 4, 2, 4);
    square(c, c.size - 4, 3, 4, 2, 4);
    square(c, 3, c.size - 4, 4, 2, 4);
    if (version >= 2) {
        const int last = c.size - 7, places[3] = {6, version >= 7 ? (6 + last) / 2 : last, last}, count = version >= 7 ? 3 : 2;
        for (int i = 0; i < count; i++)
            for (int j = 0; j < count; j++)
                if (!((i == 0 && j == 0) || (i == 0 && j == count - 1) || (i == count - 1 && j == 0))) square(c, places[i], places[j], 2, 1, -1);
    }
    format(c, 0); // keeps the place
    if (version >= 7) {
        int rest = version;
        for (int i = 0; i < 12; i++) rest = (rest << 1) ^ ((rest >> 11) * 0x1F25);
        const int bits = version << 12 | rest;
        for (int i = 0; i < 18; i++) {
            put(c, c.size - 11 + i % 3, i / 3, (bits >> i & 1) != 0);
            put(c, i / 3, c.size - 11 + i % 3, (bits >> i & 1) != 0);
        }
    }
}

bool masked(int mask, int x, int y) {
    switch (mask) {
    case 0: return (x + y) % 2 == 0;
    case 1: return y % 2 == 0;
    case 2: return x % 3 == 0;
    case 3: return (x + y) % 3 == 0;
    case 4: return (x / 3 + y / 2) % 2 == 0;
    case 5: return x * y % 2 + x * y % 3 == 0;
    case 6: return (x * y % 2 + x * y % 3) % 2 == 0;
    default: return ((x + y) % 2 + x * y % 3) % 2 == 0;
    }
}

/// How hard it would be to read: long runs of one colour, blocks, and what looks like a corner.
int penalty(const Code& c) {
    int total = 0, darks = 0;
    for (int way = 0; way < 2; way++)
        for (int a = 0; a < c.size; a++) {
            int run = 0, before = -1;
            unsigned window = 0;
            for (int b = 0; b < c.size; b++) {
                const int v = way == 0 ? c.dark[a][b] : c.dark[b][a];
                run = v == before ? run + 1 : 1;
                before = v;
                if (run == 5) total += 3;
                else if (run > 5) total++;
                window = (window << 1 | static_cast<unsigned>(v)) & 0x7FF;
                if (b >= 10 && (window == 0x5D0 || window == 0x05D)) total += 40;
                if (way == 0) darks += v;
            }
        }
    for (int y = 0; y + 1 < c.size; y++)
        for (int x = 0; x + 1 < c.size; x++) {
            const int sum = c.dark[y][x] + c.dark[y][x + 1] + c.dark[y + 1][x] + c.dark[y + 1][x + 1];
            if (sum == 0 || sum == 4) total += 3;
        }
    const int off = darks * 20 - c.size * c.size * 10; // from half, in twentieths
    return total + (off < 0 ? -off : off) / (c.size * c.size) * 10;
}

void apply(Code& c, int mask) {
    for (int y = 0; y < c.size; y++)
        for (int x = 0; x < c.size; x++)
            if (c.fixed[y][x] == 0 && masked(mask, x, y)) c.dark[y][x] ^= 1;
}

} // namespace

int capacity(int version) { return (dataBytes(version) * 8 - 4 - lengthBits(version)) / 8; }

int versionFor(int length) {
    for (int v = 1; v <= MaxVersion; v++)
        if (capacity(v) >= length) return v;
    return 0;
}

bool encode(const char* text, int length, Code* code) {
    const int version = versionFor(length);
    if (version == 0) return false;
    Code& c = *code;
    c.size = 17 + 4 * version;
    for (int y = 0; y < c.size; y++)
        for (int x = 0; x < c.size; x++) c.dark[y][x] = c.fixed[y][x] = 0;
    patterns(c, version);

    // The text: mode 4 (bytes), its length, itself, and filling.
    static uint8_t data[Bytes[MaxVersion]], all[Bytes[MaxVersion]];
    const int count = dataBytes(version);
    for (int i = 0; i < count; i++) data[i] = 0;
    int bits = 0;
    auto append = [&bits](unsigned value, int n) {
        for (int i = n - 1; i >= 0; i--, bits++)
            if ((value >> i & 1) != 0) data[bits >> 3] = static_cast<uint8_t>(data[bits >> 3] | 0x80 >> (bits & 7));
    };
    append(4, 4);
    append(static_cast<unsigned>(length), lengthBits(version));
    for (int i = 0; i < length; i++) append(static_cast<uint8_t>(text[i]), 8);
    for (int i = (bits + 4 + 7) / 8, odd = 0; i < count; i++, odd ^= 1) data[i] = odd == 0 ? 0xEC : 0x11;

    // In blocks, each with its correction, interleaved. The last ones may be a byte longer.
    const int blocks = Blocks[version], degree = CorrectionPerBlock[version];
    const int shorter = count / blocks, longer = count % blocks;
    int from = 0;
    for (int b = 0; b < blocks; b++) {
        const bool isLong = b >= blocks - longer;
        const int n = shorter + (isLong ? 1 : 0);
        uint8_t fix[30];
        correction(data + from, n, degree, fix);
        for (int i = 0; i < n; i++) all[i < shorter ? i * blocks + b : shorter * blocks + b - (blocks - longer)] = data[from + i];
        for (int i = 0; i < degree; i++) all[count + i * blocks + b] = fix[i];
        from += n;
    }

    // Up and down in columns of two, from the right.
    int bit = 0;
    const int end = Bytes[version] * 8;
    for (int right = c.size - 1; right >= 1; right -= 2) {
        if (right == 6) right = 5;
        const bool up = ((right + 1) & 2) == 0;
        for (int i = 0; i < c.size; i++)
            for (int k = 0; k < 2; k++) {
                const int x = right - k, y = up ? c.size - 1 - i : i;
                if (c.fixed[y][x] != 0 || bit >= end) continue;
                c.dark[y][x] = all[bit >> 3] >> (7 - (bit & 7)) & 1;
                bit++;
            }
    }

    int best = 0, least = 0x7FFFFFFF;
    for (int mask = 0; mask < 8; mask++) {
        apply(c, mask);
        format(c, mask);
        const int p = penalty(c);
        if (p < least) {
            least = p;
            best = mask;
        }
        apply(c, mask); // off again
    }
    apply(c, best);
    format(c, best);
    return true;
}

} // namespace psx::qr
