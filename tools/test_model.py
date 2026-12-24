"""Writes a small test model as glTF binary (.glb): stone golem made of boxes, foot point at the origin, Y up,
front = -z. Two materials (stone, glowing eyes), optionally a glass plate covering one eye. Or a small thing for the
ground of a landscape (base type "detail", tools/testprojects/crystals): a group of crystals, a bone.
Usage: python tools/test_model.py TARGET.glb [--glass | --crystal | --bone]"""
import json
import math
import struct
import sys


def box(lo, hi):
    (x0, y0, z0), (x1, y1, z1) = lo, hi
    faces = [  # normal, four corners counterclockwise seen from outside
        ((1, 0, 0), [(x1, y0, z1), (x1, y0, z0), (x1, y1, z0), (x1, y1, z1)]),
        ((-1, 0, 0), [(x0, y0, z0), (x0, y0, z1), (x0, y1, z1), (x0, y1, z0)]),
        ((0, 1, 0), [(x0, y1, z1), (x1, y1, z1), (x1, y1, z0), (x0, y1, z0)]),
        ((0, -1, 0), [(x0, y0, z0), (x1, y0, z0), (x1, y0, z1), (x0, y0, z1)]),
        ((0, 0, 1), [(x0, y0, z1), (x1, y0, z1), (x1, y1, z1), (x0, y1, z1)]),
        ((0, 0, -1), [(x1, y0, z0), (x0, y0, z0), (x0, y1, z0), (x1, y1, z0)]),
    ]
    positions, normals, indices = [], [], []
    for normal, corners in faces:
        first = len(positions)
        positions += corners
        normals += [normal] * 4
        indices += [first, first + 1, first + 2, first, first + 2, first + 3]
    return positions, normals, indices


def merge(boxes):
    positions, normals, indices = [], [], []
    for lo, hi in boxes:
        p, n, i = box(lo, hi)
        indices += [k + len(positions) for k in i]
        positions += p
        normals += n
    return positions, normals, indices


stone = merge([
    ((-0.28, 0.0, -0.18), (-0.06, 0.75, 0.18)),   # legs
    ((0.06, 0.0, -0.18), (0.28, 0.75, 0.18)),
    ((-0.45, 0.7, -0.28), (0.45, 1.55, 0.28)),    # torso
    ((-0.75, 0.75, -0.16), (-0.47, 1.5, 0.16)),   # arms
    ((0.47, 0.75, -0.16), (0.75, 1.5, 0.16)),
    ((-0.82, 0.45, -0.22), (-0.42, 0.8, 0.2)),    # fists
    ((0.42, 0.45, -0.22), (0.82, 0.8, 0.2)),
    ((-0.22, 1.55, -0.24), (0.22, 1.95, 0.18)),   # head
])
eyes = merge([
    ((-0.16, 1.74, -0.26), (-0.05, 1.82, -0.23)),
    ((0.05, 1.74, -0.26), (0.16, 1.82, -0.23)),
])

def spike(foot, tip, radius, sides=6, waist=0.72):
    """A crystal from foot to tip: straight sides up to the waist (share of its length), then a point."""
    axis = [t - f for f, t in zip(foot, tip)]
    length = math.sqrt(sum(a * a for a in axis))
    axis = [a / length for a in axis]
    norm = math.hypot(axis[0], axis[1]) or 1.0
    side = [axis[1] / norm, -axis[0] / norm, 0.0]  # (at right angles to the axis)
    other = [axis[1] * side[2] - axis[2] * side[1], axis[2] * side[0] - axis[0] * side[2], axis[0] * side[1] - axis[1] * side[0]]

    def ring(along, r):
        return [tuple(foot[k] + axis[k] * along + (side[k] * math.cos(a) + other[k] * math.sin(a)) * r for k in range(3))
                for a in (2 * math.pi * i / sides for i in range(sides))]

    low, high = ring(0, radius), ring(length * waist, radius * 0.85)
    positions, normals, indices = [], [], []

    def triangle(a, b, c):
        u, v = [b[k] - a[k] for k in range(3)], [c[k] - a[k] for k in range(3)]
        n = [u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]]
        out = sum(n[k] * ((a[k] + b[k] + c[k]) / 3 - foot[k] - axis[k] * sum((a[j] - foot[j]) * axis[j] for j in range(3)))
                  for k in range(3))
        if out < 0:
            b, c, n = c, b, [-x for x in n]
        size = math.sqrt(sum(x * x for x in n)) or 1.0
        indices.extend(range(len(positions), len(positions) + 3))
        positions.extend([a, b, c])
        normals.extend([tuple(x / size for x in n)] * 3)

    for i in range(sides):
        j = (i + 1) % sides
        triangle(low[i], low[j], high[j])
        triangle(low[i], high[j], high[i])
        triangle(high[i], high[j], tuple(tip))
    return positions, normals, indices


def join(meshes):
    positions, normals, indices = [], [], []
    for p, n, i in meshes:
        indices += [k + len(positions) for k in i]
        positions += p
        normals += n
    return positions, normals, indices


binary = bytearray()
views, accessors, primitives = [], [], []


def add_view(data, target):
    while len(binary) % 4:
        binary.append(0)
    views.append({"buffer": 0, "byteOffset": len(binary), "byteLength": len(data), "target": target})
    binary.extend(data)
    return len(views) - 1


parts = [stone, eyes]
if "--glass" in sys.argv[2:]:
    # Put BLEND first in the file to check opaque-first draw and shadow ranges.
    parts.insert(0, ([(-.23, 1.68, -.29), (-.23, 1.89, -.29), (.01, 1.89, -.29), (.01, 1.68, -.29)],
                     [(0, 0, -1)] * 4, [0, 1, 2, 0, 2, 3]))

names, colors = ["Stone", "Eyes"], [[0.32, 0.33, 0.36, 1], [1.0, 0.45, 0.1, 1]]
if "--crystal" in sys.argv[2:]:
    names, colors = ["Crystal", "Shards"], [[0.16, 0.42, 0.62, 1], [0.42, 0.68, 0.8, 1]]
    parts = [spike((0, -0.1, 0), (0.08, 1.0, 0.03), 0.17),
             join([spike((0.12, -0.1, 0.05), (0.52, 0.62, 0.16), 0.11), spike((-0.1, -0.1, 0.06), (-0.42, 0.5, 0.26), 0.1),
                   spike((0.0, -0.1, -0.1), (-0.1, 0.42, -0.42), 0.09)])]
elif "--bone" in sys.argv[2:]:
    names, colors = ["Shaft", "Ends"], [[0.62, 0.57, 0.46, 1], [0.7, 0.66, 0.55, 1]]
    ends = [spike((x, 0.05, z), (x * 1.24, 0.09, z * 2.2), 0.075, 6, 0.6) for x in (-0.42, 0.42) for z in (-0.045, 0.045)]
    parts = [join([spike((0.0, 0.05, 0), (side * 0.52, 0.06, 0), 0.05, 6, 0.85) for side in (-1, 1)]), join(ends)]

for material, (positions, normals, indices) in enumerate(parts):
    lo = [min(p[k] for p in positions) for k in range(3)]
    hi = [max(p[k] for p in positions) for k in range(3)]
    pv = add_view(b"".join(struct.pack("<3f", *p) for p in positions), 34962)
    nv = add_view(b"".join(struct.pack("<3f", *n) for n in normals), 34962)
    iv = add_view(struct.pack("<%dH" % len(indices), *indices), 34963)
    base = len(accessors)
    accessors += [
        {"bufferView": pv, "componentType": 5126, "count": len(positions), "type": "VEC3", "min": lo, "max": hi},
        {"bufferView": nv, "componentType": 5126, "count": len(normals), "type": "VEC3"},
        {"bufferView": iv, "componentType": 5123, "count": len(indices), "type": "SCALAR"},
    ]
    primitives.append({"attributes": {"POSITION": base, "NORMAL": base + 1}, "indices": base + 2, "material": material})
while len(binary) % 4:
    binary.append(0)

document = {
    "asset": {"version": "2.0", "generator": "best3dgame test model"},
    "scene": 0,
    "scenes": [{"nodes": [0]}],
    "nodes": [{"mesh": 0, "name": "Model"}],
    "meshes": [{"name": "Model", "primitives": primitives}],
    "materials": [
        {"name": names[0], "pbrMetallicRoughness": {"baseColorFactor": colors[0], "roughnessFactor": 0.9, "metallicFactor": 0}},
        {"name": names[1], "pbrMetallicRoughness": {"baseColorFactor": colors[1], "roughnessFactor": 0.4, "metallicFactor": 0}},
    ],
    "accessors": accessors,
    "bufferViews": views,
    "buffers": [{"byteLength": len(binary)}],
}
if "--glass" in sys.argv[2:]:
    document["materials"].insert(0, {"name": "Glass", "alphaMode": "BLEND", "doubleSided": True,
                                     "pbrMetallicRoughness": {"baseColorFactor": [0.02, 0.3, 1, 0.45],
                                                              "metallicFactor": 0, "roughnessFactor": 0.25}})
text = json.dumps(document, separators=(",", ":")).encode("utf-8")
text += b" " * (-len(text) % 4)
total = 12 + 8 + len(text) + 8 + len(binary)
with open(sys.argv[1], "wb") as out:
    out.write(struct.pack("<4sII", b"glTF", 2, total))
    out.write(struct.pack("<I4s", len(text), b"JSON") + text)
    out.write(struct.pack("<I4s", len(binary), b"BIN\0") + bytes(binary))
print("written:", sys.argv[1], total, "bytes")
