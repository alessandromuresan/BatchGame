"""Builds the PlayStation's sound effects: platform_psx/models/sounds.bin.

    python cpp/tools/psx_sounds.py            (needs only Python's standard library; takes a minute)

Every effect of andesite/assets/audio/sfx as the sound chip's 4-bit ADPCM at a third of the rate (half
for the bright ones, such as coins), with as many variants of each as fit into its 512 KB together, so that nothing has to be read from the disc
while playing. The layout is described in platform_psx/src/sound_format.hpp.
"""
import glob
import math
import multiprocessing
import os
import re
import struct
import wave

CPP = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
SFX = os.path.join(CPP, "andesite", "assets", "audio", "sfx")
OUT = os.path.join(CPP, "platform_psx", "models", "sounds.bin")

RATE = 44100
THIN, BRIGHT_THIN = 3, 2  # keep every third sample, or every second
BRIGHT = 0.12            # the part of the energy that would be lost
FIRST = 0x1010           # psx::sound::FirstAddress: after the capture buffers and a silent block
LIMIT = 0x80000 - FIRST
FILTERS = [(0, 0), (60, 0), (115, -52), (98, -55), (122, -60)]  # of 64


def samples(path):
    with wave.open(path) as w:
        assert w.getframerate() == RATE and w.getsampwidth() == 2, path
        raw = struct.unpack("<%dh" % (w.getnframes() * w.getnchannels()), w.readframes(w.getnframes()))
        n = w.getnchannels()
    mono = raw if n == 1 else [sum(raw[i:i + n]) // n for i in range(0, len(raw), n)]
    last = len(mono)
    while last > 1 and abs(mono[last - 1]) < 64:  # silence at the end
        last -= 1
    return mono[:last]


def thinned(x, thin):
    """Low-pass (a windowed sinc) and keep every so manieth."""
    half = 24
    taps = []
    for i in range(-half, half + 1):
        t = i / thin * 0.92
        taps.append((1.0 if i == 0 else math.sin(math.pi * t) / (math.pi * t)) * (0.5 + 0.5 * math.cos(math.pi * i / (half + 1))))
    total = sum(taps)
    taps = [t / total for t in taps]
    padded = [0] * half + list(x) + [0] * (half + 1)
    return [sum(a * b for a, b in zip(taps, padded[i:i + 2 * half + 1])) for i in range(0, len(x), thin)]


def encoded(x):
    """The chip's blocks: 28 samples in 16 bytes, each with the best of five predictions."""
    x = [max(-32768, min(32767, round(v))) for v in x] + [0] * (-len(x) % 28)
    out = bytearray()
    p1 = p2 = 0
    for at in range(0, len(x), 28):
        block = x[at:at + 28]
        best = None
        for f, (a, b) in enumerate(FILTERS):
            # How large the corrections are, from the real samples; then with what the chip will have.
            q1, q2, peak = p1, p2, 1
            for s in block:
                peak = max(peak, abs(s - (q1 * a + q2 * b >> 6)))
                q2, q1 = q1, s
            shift = 12
            while shift > 0 and (peak >> (12 - shift)) > 7:
                shift -= 1
            for sh in {shift, max(shift - 1, 0)}:
                q1, q2, error, codes = p1, p2, 0, []
                for s in block:
                    guess = q1 * a + q2 * b + 32 >> 6
                    code = max(-8, min(7, round((s - guess) / (1 << (12 - sh)))))
                    v = max(-32768, min(32767, guess + (code << (12 - sh))))
                    error += (s - v) ** 2
                    codes.append(code & 15)
                    q2, q1 = q1, v
                if best is None or error < best[0]:
                    best = (error, f, sh, codes, q1, q2)
        _, f, sh, codes, p1, p2 = best
        out += bytes([sh | f << 4, 0]) + bytes(codes[i] | codes[i + 1] << 4 for i in range(0, 28, 2))
    out[-15] = 1  # the last block: stop
    return bytes(out)


def convert(path):
    """How much it was thinned, and the blocks."""
    x = samples(path)
    y, thin = thinned(x, THIN), THIN
    if sum(v * v for v in y) * THIN < (1 - BRIGHT) * sum(v * v for v in x):
        y, thin = thinned(x, BRIGHT_THIN), BRIGHT_THIN
    return thin, encoded(y)


def main():
    events = {}
    for path in sorted(glob.glob(os.path.join(SFX, "*.wav"))):
        name, number = re.fullmatch(r"(.*?)(?:_([2-8]))?", os.path.basename(path)[:-4]).groups()
        events.setdefault(name.replace("_", "."), []).append((int(number or 1), path))
    paths = [p for _, v in sorted(events.items()) for _, p in sorted(v)]
    with multiprocessing.Pool(4) as pool:
        encodings = dict(zip(paths, pool.map(convert, paths, chunksize=2)))

    # The first of every event, then second ones, and so on while there is room: the short ones first.
    room, kept = LIMIT, set()
    for turn in range(8):
        row = sorted((p for v in events.values() for p in [q for _, q in sorted(v)][turn:turn + 1]), key=lambda p: len(encodings[p][1]))
        for p in row:
            if len(encodings[p][1]) <= room:
                kept.add(p)
                room -= len(encodings[p][1])
            else:
                assert turn > 0, "%s does not fit" % p
    chosen = [(name, [p for _, p in sorted(v) if p in kept]) for name, v in sorted(events.items())]
    clips = [encodings[p] for _, v in chosen for p in v]

    table, addresses, address, first = b"", b"", FIRST, 0
    for name, v in chosen:
        assert len(name) < 24, name
        table += struct.pack("<24sHH", name.encode(), first, len(v))
        first += len(v)
    for thin, c in clips:
        addresses += struct.pack("<HHHH", address // 8, len(c) // 16, 4096 // thin, 0)
        address += len(c)
    assert address <= 0x80000, "%d bytes too many" % (address - 0x80000)
    head = struct.pack("<4sHHI", b"ASND", len(chosen), len(clips), address - FIRST) + table + addresses
    head += bytes(-len(head) % 2048)  # the clips begin a sector
    data = b"".join(c for _, c in clips)
    with open(OUT, "wb") as f:
        f.write(head + data + bytes(-len(data) % 2048))
    bright = sum(thin == BRIGHT_THIN for thin, _ in clips)
    print("%d events, %d of %d clips (%d bright), %d of %d bytes" % (len(chosen), len(clips), len(paths), bright, len(data), LIMIT))


if __name__ == "__main__":
    main()
