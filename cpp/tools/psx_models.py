"""Builds the PlayStation's low-poly characters and their animations: platform_psx/models/characters.bin.

    python cpp/tools/psx_models.py            (needs only Python's standard library)

The PC version draws assets/characters/SK_*.glb, which the original project's generate_characters.py
built from the recipes in andesite/art/characters. This builds a coarser variant of the same recipes
and never touches the .glb files. A recipe is a list of tubes and balls, each rigidly bound to one bone:

  - round tubes become four-sided (thin ones three-sided), balls become octahedra;
  - flat parts (sashes, blades) become two-sided ribbons;
  - long bends lose the points that hardly change their shape;
  - what would be under a pixel or two is dropped, then the smallest parts until the budget fits;
  - ends that sit inside another part are left open.

A part can say how to be treated with "low": {"keep": true}, {"drop": true} or any field to
replace (such as "sides"); the original generator ignores that key.

Animations are sampled to one rigid transform per bone and key. The format is described in
platform_psx/src/model_format.hpp.
"""
import json
import math
import os
import struct
import sys

CPP = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
RECIPES = os.path.join(CPP, "andesite", "art", "characters")
ASSETS = os.path.join(CPP, "andesite", "assets")
OUT = os.path.join(CPP, "platform_psx", "models", "characters.bin")

UNITS = 400              # model units per metre (a quarter of a world unit)
BUDGET = {"SK_Hero": 140, "SK_Humbaba": 200}
DEFAULT_BUDGET = 90      # faces (quads and triangles)
MIN_THICKNESS = 0.035    # metres: about one pixel


# ---- vectors ----
def add(a, b): return [a[i] + b[i] for i in range(3)]
def sub(a, b): return [a[i] - b[i] for i in range(3)]
def mul(a, s): return [v * s for v in a]
def dot(a, b): return sum(x * y for x, y in zip(a, b))
def cross(a, b): return [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]]
def length(a): return math.sqrt(dot(a, a))
def norm(a):
    n = length(a)
    return mul(a, 1 / n) if n > 1e-9 else [0.0, 0.0, 0.0]
def lerp(a, b, t): return [x + (y - x) * t for x, y in zip(a, b)]


# ---- 4x4 matrices, row major ----
def mat_mul(a, b): return [[sum(a[r][k] * b[k][c] for k in range(4)) for c in range(4)] for r in range(4)]
def mat_trs(t, q, s):
    x, y, z, w = q
    r = [[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
         [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
         [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]]
    return [[r[i][j] * s[j] for j in range(3)] + [t[i]] for i in range(3)] + [[0, 0, 0, 1]]


def quat_from(m):
    t = m[0][0] + m[1][1] + m[2][2]
    if t > 0:
        s = math.sqrt(t + 1) * 2
        q = [(m[2][1] - m[1][2]) / s, (m[0][2] - m[2][0]) / s, (m[1][0] - m[0][1]) / s, s / 4]
    else:
        i = max(range(3), key=lambda k: m[k][k])
        j, k = (i + 1) % 3, (i + 2) % 3
        s = math.sqrt(1 + m[i][i] - m[j][j] - m[k][k]) * 2
        q = [0, 0, 0, (m[k][j] - m[j][k]) / s]
        q[i], q[j], q[k] = s / 4, (m[j][i] + m[i][j]) / s, (m[k][i] + m[i][k]) / s
    n = math.sqrt(sum(v * v for v in q))
    return [v / n for v in q]


def slerp(a, b, t):
    d = dot(a, b)
    if d < 0:
        b, d = [-v for v in b], -d
    if d > 0.9995:
        q = [x + (y - x) * t for x, y in zip(a, b)]
    else:
        th = math.acos(d)
        q = [(x * math.sin((1 - t) * th) + y * math.sin(t * th)) / math.sin(th) for x, y in zip(a, b)]
    n = math.sqrt(sum(v * v for v in q))
    return [v / n for v in q]


# ---- glTF ----
class Glb:
    SIZE = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}

    def __init__(self, path):
        data = open(path, "rb").read()
        size = struct.unpack_from("<I", data, 12)[0]
        self.doc, self.bin = json.loads(data[20:20 + size]), data[28 + size:]

    def floats(self, index):
        a = self.doc["accessors"][index]
        v = self.doc["bufferViews"][a["bufferView"]]
        assert a["componentType"] == 5126 and "byteStride" not in v
        n = self.SIZE[a["type"]]
        flat = struct.unpack_from("<%df" % (n * a["count"]), self.bin, v.get("byteOffset", 0) + a.get("byteOffset", 0))
        return [list(flat[i:i + n]) for i in range(0, len(flat), n)]


class Rig:
    def __init__(self, glb):
        self.nodes = glb.doc["nodes"]
        skin = glb.doc["skins"][0]
        self.names = [self.nodes[n]["name"] for n in skin["joints"]]
        self.node_of = dict(zip(self.names, skin["joints"]))
        self.inverse_bind = {}
        self.position = {}
        for name, m in zip(self.names, glb.floats(skin["inverseBindMatrices"])):
            rows = [[m[c * 4 + r] for c in range(4)] for r in range(4)]
            self.inverse_bind[name] = rows
            self.position[name] = [-sum(rows[k][r] * rows[k][3] for k in range(3)) for r in range(3)]
        self.parent = {}
        for i, n in enumerate(self.nodes):
            for c in n.get("children", []):
                self.parent[c] = i

    def point(self, spec):
        if isinstance(spec, str):
            return list(self.position[spec])
        if isinstance(spec[0], str):
            return add(self.position[spec[0]], spec[1] if len(spec) > 1 else [0, 0, 0])
        return list(spec)


# ---- recipes: inheritance and mirroring, as in generate_characters.py ----
def load_recipe(name):
    recipe = json.load(open(os.path.join(RECIPES, name + ".json"), encoding="utf-8"))
    if "extends" not in recipe:
        return recipe
    base = load_recipe(recipe["extends"])
    out = dict(base, **{k: v for k, v in recipe.items() if k not in ("parts", "palette", "extends")})
    out["palette"] = dict(base.get("palette", {}), **recipe.get("palette", {}))
    removed = set(recipe.get("remove_colors", []))
    parts = [p for p in base["parts"] if p.get("color") not in removed]
    for borrow in recipe.get("borrow", []):
        donor = load_recipe(borrow["from"])
        parts += [p for p in donor["parts"] if p.get("bone") == borrow["bone"]]
        out["palette"] = dict(donor.get("palette", {}), **out["palette"])
    # What a variant adds is what tells it apart.
    out["parts"] = parts + [dict(p, low=dict({"keep": True}, **p.get("low", {}))) for p in recipe.get("parts", [])]
    return out


def mirror(spec):
    def swap(n): return n[:-2] + {"_l": "_r", "_r": "_l"}[n[-2:]] if n[-2:] in ("_l", "_r") else n
    if isinstance(spec, str):
        return swap(spec)
    if isinstance(spec[0], str):
        off = spec[1] if len(spec) > 1 else [0, 0, 0]
        return [swap(spec[0]), [-off[0], off[1], off[2]]]
    return [-spec[0], spec[1], spec[2]]


def expand(recipe, rig):
    """Every part with absolute points and one [w, d] size per point."""
    scale = recipe.get("size_scale", 1.0)
    out = []
    for source in recipe["parts"]:
        source = dict(source, **source.get("low", {}))
        if source.get("drop"):
            continue
        for flip in ([False, True] if source.get("mirror") else [False]):
            m = mirror if flip else (lambda s: s)
            part = {"bone": m(source["bone"]), "color": recipe["palette"].get(source.get("color"), source.get("color", "#808080")),
                    "sides": source.get("sides", 6), "keep": source.get("keep", False)}
            if source.get("shape") == "ball":
                r = source.get("radius", 0.05)
                part.update(shape="ball", center=rig.point(m(source["center"])), radius=mul(r if isinstance(r, list) else [r] * 3, scale))
            else:
                points = [rig.point(m(p)) for p in source.get("points", [source.get("a"), source.get("b")])]
                sizes = source.get("sizes") or ([source["size0"], source["size1"]] if "size0" in source else [source.get("size", 0.1)])
                sizes = [mul(s if isinstance(s, list) else [s, s], scale) for s in sizes]
                if len(sizes) == 1:
                    sizes *= len(points)
                if len(sizes) == 2 and len(points) > 2:
                    sizes = [lerp(sizes[0], sizes[1], i / (len(points) - 1)) for i in range(len(points))]
                hint = source.get("hint")
                part.update(shape="tube", points=points, sizes=sizes, hint=norm(m(hint)) if hint else None,
                            rot=source.get("rot", 0) * (-1 if flip else 1), caps=source.get("caps", [True, True]))
            out.append(part)
    return out


# ---- the low-poly shapes ----
def simplify(points, sizes, tolerance=0.03):
    """Keeps the ends and whatever changes the path or the thickness by more than the tolerance."""
    if len(points) <= 2:
        return points, sizes
    span = length(sub(points[-1], points[0])) or 1
    worst, at = 0, 0
    for i in range(1, len(points) - 1):
        t = max(0, min(1, dot(sub(points[i], points[0]), sub(points[-1], points[0])) / span ** 2))
        off = length(sub(points[i], lerp(points[0], points[-1], t)))
        off = max([off] + [abs(a - b) / 2 for a, b in zip(sizes[i], lerp(sizes[0], sizes[-1], t))])
        if off > worst:
            worst, at = off, i
    if worst <= tolerance:
        return [points[0], points[-1]], [sizes[0], sizes[-1]]
    p0, s0 = simplify(points[:at + 1], sizes[:at + 1], tolerance)
    p1, s1 = simplify(points[at:], sizes[at:], tolerance)
    return p0 + p1[1:], s0 + s1[1:]


def frames(part):
    points = part["points"]
    out = []
    for i in range(len(points)):
        axis = norm(sub(points[min(i + 1, len(points) - 1)], points[max(i - 1, 0)]))
        d = part["hint"] or ([0, 0, 1] if abs(axis[2]) < 0.9 else [0, 1, 0])
        d = norm(sub(d, mul(axis, dot(d, axis))))
        out.append((norm(cross(axis, d)), d))
    return out


def inside(p, part, margin=0.01):
    """Is a point inside a part (as built for the PC)?"""
    if part["shape"] == "ball":
        return sum(((p[i] - part["center"][i]) / part["radius"][i]) ** 2 for i in range(3)) < 1
    axes = frames(part)
    for i in range(len(part["points"]) - 1):
        a, b = part["points"][i], part["points"][i + 1]
        along = sub(b, a)
        t = dot(sub(p, a), along) / max(dot(along, along), 1e-9)
        if t * length(along) < -margin or (t - 1) * length(along) > margin:
            continue
        t = max(0, min(1, t))
        off, size = sub(p, lerp(a, b, t)), lerp(part["sizes"][i], part["sizes"][i + 1], t)
        if abs(dot(off, axes[i][0])) < size[0] / 2 and abs(dot(off, axes[i][1])) < size[1] / 2:
            return True
    return False


def shape(part, others):
    """The part's vertices and faces (3 or 4 indices, anticlockwise from outside)."""
    if part["shape"] == "ball":
        c, r = part["center"], mul(part["radius"], 1.12)
        v = [add(c, o) for o in ([r[0], 0, 0], [0, 0, r[2]], [-r[0], 0, 0], [0, 0, -r[2]], [0, r[1], 0], [0, -r[1], 0])]
        return v, orient(v, [[i, (i + 1) % 4, k] for k in (4, 5) for i in range(4)], c)
    points, sizes = part["points"], part["sizes"]
    if part["sides"] != 4:
        sizes = [mul(s, 0.89) for s in sizes]  # a rectangle of an ellipse's area
    axes = frames(part)
    flat = max(min(s) for s in sizes) <= 0.03 and max(max(s) for s in sizes) >= 0.05
    if flat:
        wide = 0 if max(s[0] for s in sizes) >= max(s[1] for s in sizes) else 1
        v = []
        for p, s, ax in zip(points, sizes, axes):
            half = max(s[wide], MIN_THICKNESS if s is not sizes[-1] else 0.01) / 2
            v += [add(p, mul(ax[wide], half)), add(p, mul(ax[wide], -half))]
        faces = [[2 * i, 2 * i + 1, 2 * i + 3, 2 * i + 2] for i in range(len(points) - 1)]
        return v, faces + [f[::-1] for f in faces]
    thin = max(max(s) for s in sizes) < 0.06
    sides = 3 if thin and part["sides"] != 4 or max(max(s) for s in sizes) <= 0.03 else 4
    v, rings = [], []
    for i, (p, s, ax) in enumerate(zip(points, sizes, axes)):
        pointed = i == len(points) - 1 and max(s) < 0.025
        if pointed:
            rings.append([len(v)] * sides)
            v.append(p)
            continue
        w, d = max(s[0], MIN_THICKNESS), max(s[1], MIN_THICKNESS)
        corners = [(0.5, 0.5), (-0.5, 0.5), (-0.5, -0.5), (0.5, -0.5)] if sides == 4 else [(0.5, -0.4), (0, 0.6), (-0.5, -0.4)]
        a = math.radians(part["rot"])
        ring = []
        for x, y in corners:
            x, y = x * w, y * d
            x, y = x * math.cos(a) - y * math.sin(a), x * math.sin(a) + y * math.cos(a)
            ring.append(len(v))
            v.append(add(p, add(mul(ax[0], x), mul(ax[1], y))))
        rings.append(ring)
    faces = []
    for r0, r1 in zip(rings, rings[1:]):
        for s in range(sides):
            t = (s + 1) % sides
            faces.append([r0[s], r0[t], r1[t]] if r1[s] == r1[t] else [r0[s], r0[t], r1[t], r1[s]])
    for end, ring in ((0, rings[0]), (-1, rings[-1])):
        if part["caps"][end] and len(set(ring)) > 2 and not any(inside(points[end], o) for o in others):
            faces.append(list(ring))
    return v, orient_tube(v, faces, points)


def face_normal(v, f):
    n = [0, 0, 0]
    for i in range(1, len(f) - 1):
        n = add(n, cross(sub(v[f[i]], v[f[0]]), sub(v[f[i + 1]], v[f[0]])))
    return n


def orient(v, faces, center):
    middle = [mul([sum(v[i][k] for i in f) for k in range(3)], 1 / len(f)) for f in faces]
    return [f if dot(face_normal(v, f), sub(m, center)) >= 0 else f[::-1] for f, m in zip(faces, middle)]


def orient_tube(v, faces, points):
    out = []
    for f in faces:
        m = mul([sum(v[i][k] for i in f) for k in range(3)], 1 / len(f))
        best = None
        for a, b in zip(points, points[1:]):
            ab = sub(b, a)
            c = lerp(a, b, max(0.05, min(0.95, dot(sub(m, a), ab) / max(dot(ab, ab), 1e-9))))
            if best is None or length(sub(m, c)) < length(sub(m, best)):
                best = c
        out += orient(v, [f], best)
    return out


def area(v, faces): return sum(length(face_normal(v, f)) / 2 for f in faces)


def build(name, recipe, rig):
    parts = expand(recipe, rig)
    built = []
    for i, part in enumerate(parts):
        low = dict(part)
        if part["shape"] == "tube":
            low["points"], low["sizes"] = simplify(part["points"], part["sizes"])
        v, faces = shape(low, parts[:i] + parts[i + 1:])
        size = sorted(max(p[k] for p in v) - min(p[k] for p in v) for k in range(3))
        if part["keep"] or size[2] >= 0.1 or size[1] >= 0.06:
            built.append((part["keep"], area(v, faces), part, v, faces))
    budget = BUDGET.get(name, DEFAULT_BUDGET)
    built.sort(key=lambda b: (not b[0], -b[1]))
    while sum(len(b[4]) for b in built) > budget:
        built.pop()
    return [(b[2]["bone"], b[2]["color"], b[3], b[4]) for b in built]


# ---- animation ----
def sample(channel, time):
    times, values = channel
    if time <= times[0][0]:
        return values[0]
    if time >= times[-1][0]:
        return values[-1]
    i = next(k for k, t in enumerate(times) if t[0] > time)
    w = (time - times[i - 1][0]) / (times[i][0] - times[i - 1][0])
    return slerp(values[i - 1], values[i], w) if len(values[0]) == 4 else lerp(values[i - 1], values[i], w)


def bake(glb, animation, rig, bones):
    """Keys of (quaternion, translation) per bone: bind pose to animated pose, in model space."""
    channels = {}
    for c in animation["channels"]:
        s = animation["samplers"][c["sampler"]]
        assert s.get("interpolation", "LINEAR") == "LINEAR"
        name = glb.doc["nodes"][c["target"]["node"]].get("name")
        channels[(name, c["target"]["path"])] = (glb.floats(s["input"]), glb.floats(s["output"]))
    duration = max(t[-1][0] for t, _ in channels.values())
    per_second = 15 if duration < 0.7 else 6 if "Idle" in animation["name"] else 10
    count = max(2, round(duration * per_second) + 1)
    keys = []
    for k in range(count):
        time = duration * k / (count - 1)
        world = {}

        def globally(node):
            if node not in world:
                n = rig.nodes[node]
                get = lambda path, rest: sample(channels[(n.get("name"), path)], time) if (n.get("name"), path) in channels else n.get(path, rest)
                local = mat_trs(get("translation", [0, 0, 0]), get("rotation", [0, 0, 0, 1]), get("scale", [1, 1, 1]))
                world[node] = mat_mul(globally(rig.parent[node]), local) if node in rig.parent else local
            return world[node]

        key = []
        for bone in bones:
            m = mat_mul(globally(rig.node_of[bone]), rig.inverse_bind[bone])
            size = [math.sqrt(sum(m[r][c] ** 2 for r in range(3))) for c in range(3)]
            if any(abs(s - 1) > 0.02 for s in size):
                sys.exit("%s scales %s by %s: only rigid motion is supported" % (animation["name"], bone, size))
            q = quat_from(m)
            if keys and dot(q, keys[-1][len(key)][0]) < 0:
                q = [-v for v in q]
            key.append((q, [m[r][3] for r in range(3)]))
        keys.append(key)
    return duration, keys


# ---- output ----
def clamp16(v): return max(-32768, min(32767, round(v)))


def pack_model(parts, bones):
    groups = {}
    for bone, color, v, faces in parts:
        groups.setdefault(bone, []).append((color, v, faces))
    chunks = []
    for bone, items in groups.items():
        vertices, index, records = [], {}, []
        for color, v, faces in items:
            rgb = [int(color.lstrip("#")[i:i + 2], 16) for i in (0, 2, 4)]
            for f in faces:
                if len(f) == 4:
                    # The renderer tells front from back by the first triangle (0 1 3): never the one
                    # at a pointed end, which can shrink to nothing on the screen.
                    f = max((f[r:] + f[:r] for r in range(4)), key=lambda q: round(area(v, [[q[0], q[1], q[3]]]), 9))
                ids = []
                for i in f:
                    p = tuple(clamp16(c * UNITS) for c in v[i])
                    ids.append(index.setdefault(p, len(vertices)))
                    if ids[-1] == len(vertices):
                        vertices.append(p)
                n = [clamp16(c * 4096) for c in norm(face_normal(v, f))]
                quad = len(f) == 4
                # The GPU wants a quad's corners in a zigzag; a triangle repeats its last one.
                order = [ids[0], ids[1], ids[3], ids[2]] if quad else ids + [ids[2]]
                records.append(struct.pack("<4B3hH4B", *order, *n, 0, *rgb, 0x28 if quad else 0x20))
        while len(vertices) % 3:
            vertices.append(vertices[-1])  # the GTE takes three at a time
        assert len(vertices) <= 126 and len(records) <= 255
        chunks.append(struct.pack("<4B", bones.index(bone), len(vertices) // 3, len(records), 0)
                      + b"".join(struct.pack("<4h", *p, 0) for p in vertices) + b"".join(records))
    return len(chunks), b"".join(chunks)


def main():
    libraries = [Glb(os.path.join(ASSETS, "animations", f)) for f in ("UAL1_Standard.glb", "UAL2_Standard.glb")]
    rig = Rig(libraries[0])
    characters = json.load(open(os.path.join(CPP, "andesite", "data", "characters.json"), encoding="utf-8"))["Characters"]
    recipes = {}
    for file in sorted(os.listdir(RECIPES)):
        recipe = load_recipe(file[:-5])
        recipes[recipe["name"]] = recipe
    wanted, clips = [], []
    for c in characters:
        mesh = c["Mesh"].rsplit("/", 1)[1]
        if mesh not in wanted:
            wanted.append(mesh)
        clips += [a for a in c.get("Animations", {}).values() if a not in clips]

    models = {name: build(name, recipes[name], rig) for name in wanted}
    bones = [n for n in rig.names if any(p[0] == n for m in models.values() for p in m)]
    baked = {}
    for name in clips:
        for glb in libraries:
            found = [a for a in glb.doc["animations"] if a["name"] == name]
            if found:
                baked[name] = bake(glb, found[0], rig, bones)
                break
        else:
            sys.exit("no animation library has a clip called " + name)

    head_size = 16 + 32 * (len(models) + len(baked))
    table, body = b"", b""
    for name, parts in models.items():
        groups, data = pack_model(parts, bones)
        table += struct.pack("<24sHHI", name.encode(), groups, sum(len(p[3]) for p in parts), head_size + len(body))
        body += data
        print("%-18s %3d faces, %5d bytes" % (name, sum(len(p[3]) for p in parts), len(data)))
    models_size = len(body)
    for name, (duration, keys) in baked.items():
        step = round(4096 * (len(keys) - 1) / duration / 60)  # 1/4096 keys per tick at normal speed
        table += struct.pack("<24sHHI", name.encode(), len(keys), step, head_size + len(body))
        for key in keys:
            for q, t in key:
                body += struct.pack("<7h", *[clamp16(v * 4096) for v in q], *[clamp16(v * UNITS) for v in t])
        body += b"\0" * (-len(body) % 4)
    header = struct.pack("<4sHHHHI", b"APS1", len(models), len(baked), len(bones), 0, head_size + len(body))
    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    with open(OUT, "wb") as f:
        f.write(header + table + body)
    print("%d bones, %d clips with %d keys (%d KB), models %d KB: %s" % (len(bones), len(baked), sum(len(k) for _, k in baked.values()),
          (len(body) - models_size) // 1024, models_size // 1024, os.path.relpath(OUT, CPP)))


if __name__ == "__main__":
    main()
