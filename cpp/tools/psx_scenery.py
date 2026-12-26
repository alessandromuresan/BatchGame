"""Builds the PlayStation's scenery: platform_psx/models/scenery.bin (props) and textures.bin.

    python cpp/tools/psx_scenery.py            (needs only Python's standard library)

The props are coarse versions of what the PC version assembles from basic shapes (buildRegionScene and
addPortal in andesite/view.hpp), in the same sizes: world units, z up there, y up here. The file has the
format of characters.bin (model_format.hpp) without clips; a group's "bone" is its material: whether it
takes one of the region's colours or keeps its own (scenery_format.hpp).

The textures are four 128 x 128 greyscale ones, 4 bits a pixel, side by side in one 256 x 256 page. They
repeat seamlessly and are tinted by the region's colours. The PC version gets the same ones, as
andesite/assets/textures/*.ppm.
"""
import math
import os
import random
import struct

import psx_models as m

MODELS = os.path.join(m.CPP, "platform_psx", "models")
STONE, WALL, OWN, GLOW = range(4)  # psx::scenery::Material
GREY = 128  # times the region's colour, 128 = 1
CLAY, WOOD, BARK, BONE, IRON = (132, 90, 60), (112, 88, 66), (103, 92, 83), (195, 188, 172), (97, 97, 101)
rng = random.Random(7)


def hexed(rgb): return "#%02x%02x%02x" % tuple(max(0, min(255, round(c))) for c in rgb)


class Model:
    """Parts in world units: x left, y up, z forward."""

    def __init__(self):
        self.parts = []

    def add(self, material, color, v, faces, center, jitter=0.07):
        if isinstance(color, int):
            color = (color,) * 3
        for f in m.orient(v, faces, center):  # one part per face: each its own shade
            shade = 1 + rng.uniform(-jitter, jitter)
            self.parts.append((material, hexed([c * shade for c in color]), [m.mul(p, 0.01) for p in v], [f]))

    def box(self, material, color, center, size, yaw=0, tilt=0, bottom=False):
        w, h, d = (s / 2 for s in size)
        place = lambda p: m.add(center, turn(p, yaw, tilt))
        v = [place([x * w, y * h, z * d]) for y in (-1, 1) for x, z in ((-1, -1), (1, -1), (1, 1), (-1, 1))]
        faces = [[i, (i + 1) % 4, (i + 1) % 4 + 4, i + 4] for i in range(4)] + [[4, 5, 6, 7]]
        self.add(material, color, v, faces + ([[0, 1, 2, 3]] if bottom else []), center)

    def lathe(self, material, color, base, rings, sides, axis=(0, 0), cap=True, rough=0, flat=1.0, spin=0):
        """Rings of (radius, height) around an axis (yaw, tilt in degrees) that starts at `base`."""
        v, faces = [], []
        for k, (radius, height) in enumerate(rings):
            for i in range(sides):
                a = 2 * math.pi * (i + spin) / sides
                r = radius * (1 + rng.uniform(-rough, rough))
                v.append(m.add(base, turn([r * math.cos(a), height, r * math.sin(a) * flat], *axis)))
        for k in range(len(rings) - 1):
            at = m.add(base, turn([0, (rings[k][1] + rings[k + 1][1]) / 2, 0], *axis))
            ring = [[k * sides + i, k * sides + (i + 1) % sides, (k + 1) * sides + (i + 1) % sides, (k + 1) * sides + i] for i in range(sides)]
            self.add(material, color, v, ring, at)
        if cap:
            top = (len(rings) - 1) * sides
            faces = [[top, top + i, top + i + 1] + ([top + i + 2] if i + 2 < sides else []) for i in range(1, sides - 1, 2)]
            self.add(material, color, v, faces, m.add(base, turn([0, rings[-1][1] - 30, 0], *axis)), 0.02)

    def ball(self, material, color, center, radius):
        x, y, z = radius
        v = [m.add(center, o) for o in ([x, 0, 0], [0, 0, z], [-x, 0, 0], [0, 0, -z], [0, y, 0], [0, -y, 0])]
        self.add(material, color, v, [[i, (i + 1) % 4, k] for k in (4, 5) for i in range(4)], center)


def turn(p, yaw, tilt=0):
    """Tilted from upright towards the front, then turned."""
    c, s = math.cos(math.radians(tilt)), math.sin(math.radians(tilt))
    x, y, z = p[0], p[1] * c - p[2] * s, p[1] * s + p[2] * c
    c, s = math.cos(math.radians(yaw)), math.sin(math.radians(yaw))
    return [x * c + z * s, y, z * c - x * s]


def props():
    out = {}

    def new(name):
        out[name] = Model()
        return out[name]

    p = new("Pillar")
    p.box(STONE, 140, [0, 15, 0], [130, 30, 130])
    p.lathe(STONE, 128, [0, 0, 0], [(47, 30), (40, 382)], 6, cap=False)
    p.box(STONE, 140, [0, 395, 0], [125, 26, 125])

    p = new("Urn")
    p.lathe(OWN, CLAY, [0, 0, 0], [(14, 0), (28, 32), (12, 60), (17, 74)], 6, cap=False)
    p.lathe(OWN, (30, 22, 18), [0, 0, 0], [(15, 71)], 6)

    p = new("Crate")
    p.box(OWN, WOOD, [0, 30, 0], [60, 60, 60])
    p = new("CrateStack")
    p.box(OWN, WOOD, [0, 30, 0], [60, 60, 60])
    p.box(OWN, WOOD, [0, 82, 0], [45, 45, 45], yaw=25)

    for name in ("Rubble0", "Rubble1", "Rubble2"):
        p = new(name)
        for i in range(4):
            size = [rng.uniform(15, 35), rng.uniform(14, 28), rng.uniform(20, 45)]
            p.box(WALL, 128, [rng.uniform(-45, 45), 7, rng.uniform(-45, 45)], size, rng.uniform(0, 360), rng.uniform(-20, 20))

    for name in ("Bones0", "Bones1"):
        p = new(name)
        for i in range(3):
            long, yaw = rng.uniform(38, 55), rng.uniform(-70, 70)
            start = m.add([rng.uniform(-25, 25), 4, rng.uniform(-25, 25)], turn([0, 0, -long / 2], yaw))
            p.lathe(OWN, BONE, start, [(4, 0), (4, long)], 3, (yaw, 90), cap=False)
        p.ball(OWN, BONE, [10, 10, 30], [9, 10, 11])

    for name, second in (("Boulder", False), ("BoulderPair", True)):
        p = new(name)
        p.lathe(STONE, 128, [0, 0, 0], [(72, 0), (64, 38), (30, 68)], 6, rough=0.13, flat=0.8)
        if second:
            p.lathe(STONE, 118, [40, 0, 80], [(30, 0), (25, 20), (10, 36)], 5, rough=0.13)

    for name, lean in (("DeadTree0", 10), ("DeadTree1", -14)):
        p = new(name)
        p.lathe(OWN, BARK, [0, 0, 0], [(21, 0), (13, 130)], 4, cap=False)
        top = [lean, 330, -lean]
        p.lathe(OWN, BARK, [0, 128, 0], [(13, 0), (6, 205)], 4, (math.degrees(math.atan2(top[0], top[2])), 4), cap=False)
        for i in range(3):
            yaw, tilt, long = i * 120 + rng.uniform(-30, 30), rng.uniform(35, 60), rng.uniform(80, 130)
            start = [0, 180 + i * 45, 0]
            p.lathe(OWN, BARK, start, [(10, 0), (7, long * 0.55)], 3, (yaw, tilt), cap=False)
            elbow = m.add(start, turn([0, long * 0.55, 0], yaw, tilt))
            p.lathe(OWN, BARK, elbow, [(7, 0), (3, long * 0.5)], 3, (yaw + 35, tilt - 30), cap=False)

    for name, height in (("Column0", 95), ("Column1", 160), ("Column2", 225)):
        p = new(name)
        sides, v = 7, []
        for level in range(2):
            for i in range(sides):
                a = 2 * math.pi * i / sides
                v.append([50 * math.cos(a), level * height * (1 + 0.16 * math.cos(a + 1) + rng.uniform(-0.05, 0.05)), 50 * math.sin(a)])
        p.add(STONE, 128, v, [[i, (i + 1) % sides, (i + 1) % sides + sides, i + sides] for i in range(sides)], [0, height / 2, 0])
        p.add(STONE, 150, v, [[7, 8, 9, 10], [7, 10, 11], [7, 11, 12, 13]], [0, 0, 0], 0.03)
        p.lathe(WALL, 128, m.add([0, 40, 120], turn([0, 0, -30], 60)), [(40, 0), (40, 60)], 6, (60, 90))

    p = new("Torch")
    p.lathe(OWN, IRON, [0, 0, 0], [(9, 0), (6, 128)], 4, cap=False)
    p.lathe(OWN, IRON, [0, 128, 0], [(7, 0), (15, 20)], 4, cap=False)
    p = new("Flame")  # in the torch's bowl; stretched a little to flicker
    p.lathe(GLOW, 128, [0, 140, 0], [(10, 0), (19, 16), (2, 74)], 4, cap=False)

    p = new("Post")
    p.lathe(STONE, 128, [0, 0, 0], [(32, 0), (28, 120)], 6)

    p = new("Gate")  # facing forward, 220 wide; taller than the PC's, as the camera looks down on it
    for x in (-110, 110):
        p.lathe(OWN, IRON, [x, 0, 0], [(24, 0), (16, 28), (13, 270)], 5, cap=False)
    p.box(OWN, IRON, [0, 282, 0], [270, 30, 35], bottom=True)
    p.box(OWN, IRON, [0, 306, 0], [70, 22, 28])

    p = new("Sun")  # flat on the ground
    for inner, outer, shade in ((0, 150, 150), (150, 290, 84), (290, 350, 128)):
        v = [[r * math.cos(math.pi * i / 6), 0, r * math.sin(math.pi * i / 6)] for r in (outer, inner) for i in range(12)]
        ring = [[i, (i + 1) % 12, (i + 1) % 12 + 12, i + 12] for i in range(12)] if inner else [[0, i, i + 1, i + 2] for i in range(1, 11, 2)]
        p.add(STONE, shade, v, ring, [0, -10, 0], 0.08 if inner else 0)
    for i in range(10):
        a = 36 * i
        ray = [turn([x, 0, z], a) for x, z in ((-28, 380), (28, 380), (14, 670), (-14, 670))]
        p.add(WALL, 150, ray, [[0, 1, 2, 3]], [0, -10, 0], 0)
    return out


# ---- textures ----
SIZE = 128


class Noise:
    """Smooth noise that repeats every SIZE pixels."""

    def __init__(self, seed):
        self.rng = random.Random(seed)
        self.grids = {}

    def at(self, x, y, cells_x, cells_y=None):
        cells_y = cells_y or cells_x
        grid = self.grids.setdefault((cells_x, cells_y), [[self.rng.random() for _ in range(cells_x)] for _ in range(cells_y)])
        fx, fy = x * cells_x / SIZE, y * cells_y / SIZE
        ix, iy = int(fx) % cells_x, int(fy) % cells_y
        tx, ty = fx % 1, fy % 1
        tx, ty = tx * tx * (3 - 2 * tx), ty * ty * (3 - 2 * ty)
        a, b = grid[iy][ix], grid[iy][(ix + 1) % cells_x]
        c, d = grid[(iy + 1) % cells_y][ix], grid[(iy + 1) % cells_y][(ix + 1) % cells_x]
        return a + (b - a) * tx + (c - a) * ty + (a - b - c + d) * tx * ty


def blocks(seed, rows, contrast):
    """Rows of (height, [widths], offset): stones with dark joints, lit along their top and left edges."""
    noise, r = Noise(seed), random.Random(seed + 1)
    image = [[0.0] * SIZE for _ in range(SIZE)]
    top = 0
    for height, widths, offset in rows:
        left = offset
        for width in widths:
            tone = 0.5 + r.uniform(-contrast, contrast)
            for y in range(height):
                for x in range(width):
                    px, py = (left + x) % SIZE, (top + y) % SIZE
                    value = tone + (noise.at(px, py, 32) - 0.5) * 0.16 + (noise.at(px, py, 8) - 0.5) * 0.16
                    if x == 0 or y == 0:
                        value = 0.2 + noise.at(px, py, 32) * 0.1
                    elif x == 1 or y == 1:
                        value += 0.1
                    elif x == width - 1 or y == height - 1:
                        value -= 0.09
                    image[py][px] = value
            left += width
        top += height
    assert top == SIZE
    return image


def flagstones():
    return blocks(11, [(32, [40, 32, 56], 0), (24, [32, 48, 48], 20), (40, [56, 40, 32], 8), (32, [36, 52, 40], 28)], 0.09)


def bricks():
    rows = []
    for i in range(12):
        rows.append((11 if i % 3 else 10, [22, 20, 22, 21, 22, 21], 11 * (i % 2)))
    rows[-1] = (SIZE - sum(r[0] for r in rows[:-1]),) + rows[-1][1:]
    return blocks(23, rows, 0.12)


def earth():
    noise, r = Noise(37), random.Random(38)
    image = [[0.5 + (noise.at(x, y, 5) - 0.5) * 0.34 + (noise.at(x, y, 16) - 0.5) * 0.24 + (noise.at(x, y, 64) - 0.5) * 0.2 for x in range(SIZE)] for y in range(SIZE)]
    for _ in range(46):  # pebbles, lit from the top left
        cx, cy, radius = r.randrange(SIZE), r.randrange(SIZE), r.uniform(1.2, 3.4)
        for dy in range(-4, 5):
            for dx in range(-4, 5):
                far = math.hypot(dx, dy) / radius
                if far <= 1:
                    image[(cy + dy) % SIZE][(cx + dx) % SIZE] = 0.6 - 0.08 * (dx + dy) / radius
                elif far <= 1.4 and dx + dy > 0:
                    image[(cy + dy) % SIZE][(cx + dx) % SIZE] -= 0.13
    return image


def rock():
    """Facets: every pixel belongs to the nearest of some points, each with its own tone and slope."""
    noise, r = Noise(51), random.Random(52)
    points = [(r.uniform(0, SIZE), r.uniform(0, SIZE), r.uniform(0.36, 0.62), r.uniform(-0.012, 0.012), r.uniform(-0.014, 0.004)) for _ in range(34)]
    wrap = lambda d: (d + SIZE / 2) % SIZE - SIZE / 2
    image = []
    for y in range(SIZE):
        row = []
        for x in range(SIZE):
            bx, by = x + (noise.at(x, y, 16) - 0.5) * 7, y + (noise.at(y, x, 16) - 0.5) * 7
            near = sorted((math.hypot(wrap(bx - p[0]), wrap(by - p[1]) * 0.75), k) for k, p in enumerate(points))[:2]
            px, py, tone, sx, sy = points[near[0][1]]
            value = tone + wrap(bx - px) * sx + wrap(by - py) * sy + (noise.at(x, y, 32) - 0.5) * 0.18
            row.append(value - (0.17 if near[1][0] - near[0][0] < 1.1 else 0))
        image.append(row)
    return image


def surfaces():
    return [flagstones(), bricks(), earth(), rock()]  # psx::scenery::Texture


def level(v): return max(0, min(15, round(v * 15)))


def palette(i):
    """5 bits a channel: shadows a little cold, lights a little warm; never 0, which is transparent."""
    v = i / 15
    return [max(1, min(31, round(31 * c))) for c in (v * 1.03, v, v * 0.93 + 0.03)]


def write_pc_textures(pages):
    """The same textures for the PC version (andesite/surface_art.hpp), one PPM each."""
    folder = os.path.join(m.CPP, "andesite", "assets", "textures")
    os.makedirs(folder, exist_ok=True)
    colors = [bytes(round(c * 255 / 31) for c in palette(i)) for i in range(16)]
    for name, image in zip(("flagstones", "bricks", "earth", "rock"), pages):
        with open(os.path.join(folder, name + ".ppm"), "wb") as f:
            f.write(b"P6\n%d %d\n255\n" % (SIZE, SIZE) + b"".join(colors[level(v)] for row in image for v in row))


def textures(pages):
    """The page's pixels row by row, two to a byte, then its 16 colours (the PlayStation's 5 bits each)."""
    out = bytearray()
    for y in range(256):
        row = [level(pages[y // SIZE * 2 + x // SIZE][y % SIZE][x % SIZE]) for x in range(256)]
        out += bytes(row[x] | row[x + 1] << 4 for x in range(0, 256, 2))
    for i in range(16):
        r, g, b = palette(i)
        out += struct.pack("<H", r | g << 5 | b << 10)
    return bytes(out)


def main():
    models = props()
    head = 16 + 32 * len(models)
    table, body = b"", b""
    for name, model in models.items():
        groups, data = m.pack_model(model.parts, [STONE, WALL, OWN, GLOW])
        table += struct.pack("<24sHHI", name.encode(), groups, len(model.parts), head + len(body))
        body += data
        print("%-12s %3d faces, %5d bytes" % (name, len(model.parts), len(data)))
    with open(os.path.join(MODELS, "scenery.bin"), "wb") as f:
        f.write(struct.pack("<4sHHHHI", b"APS1", len(models), 0, 4, 0, head + len(body)) + table + body)
    pages = surfaces()
    with open(os.path.join(MODELS, "textures.bin"), "wb") as f:
        f.write(textures(pages))
    write_pc_textures(pages)
    print("props %d bytes, textures %d bytes" % (head + len(body), 256 * 128 + 32))


if __name__ == "__main__":
    main()
