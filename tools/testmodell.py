"""Schreibt ein kleines Testmodell als glTF Binary (.glb): Steingolem aus Quadern, Fußpunkt im Ursprung, Y oben,
vorn = -z. Zwei Materialien (Stein, glühende Augen). Aufruf: python golem.py ZIEL.glb"""
import json
import struct
import sys


def box(lo, hi):
    (x0, y0, z0), (x1, y1, z1) = lo, hi
    faces = [  # Normale, vier Ecken gegen den Uhrzeigersinn von außen gesehen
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
    ((-0.28, 0.0, -0.18), (-0.06, 0.75, 0.18)),   # Beine
    ((0.06, 0.0, -0.18), (0.28, 0.75, 0.18)),
    ((-0.45, 0.7, -0.28), (0.45, 1.55, 0.28)),    # Rumpf
    ((-0.75, 0.75, -0.16), (-0.47, 1.5, 0.16)),   # Arme
    ((0.47, 0.75, -0.16), (0.75, 1.5, 0.16)),
    ((-0.82, 0.45, -0.22), (-0.42, 0.8, 0.2)),    # Fäuste
    ((0.42, 0.45, -0.22), (0.82, 0.8, 0.2)),
    ((-0.22, 1.55, -0.24), (0.22, 1.95, 0.18)),   # Kopf
])
eyes = merge([
    ((-0.16, 1.74, -0.26), (-0.05, 1.82, -0.23)),
    ((0.05, 1.74, -0.26), (0.16, 1.82, -0.23)),
])

binary = bytearray()
views, accessors, primitives = [], [], []


def add_view(data, target):
    while len(binary) % 4:
        binary.append(0)
    views.append({"buffer": 0, "byteOffset": len(binary), "byteLength": len(data), "target": target})
    binary.extend(data)
    return len(views) - 1


for material, (positions, normals, indices) in enumerate((stone, eyes)):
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
    "asset": {"version": "2.0", "generator": "best3dgame Testmodell"},
    "scene": 0,
    "scenes": [{"nodes": [0]}],
    "nodes": [{"mesh": 0, "name": "Golem"}],
    "meshes": [{"name": "Golem", "primitives": primitives}],
    "materials": [
        {"name": "Stein", "pbrMetallicRoughness": {"baseColorFactor": [0.32, 0.33, 0.36, 1], "roughnessFactor": 0.9, "metallicFactor": 0}},
        {"name": "Augen", "pbrMetallicRoughness": {"baseColorFactor": [1.0, 0.45, 0.1, 1], "roughnessFactor": 0.4, "metallicFactor": 0}},
    ],
    "accessors": accessors,
    "bufferViews": views,
    "buffers": [{"byteLength": len(binary)}],
}
text = json.dumps(document, separators=(",", ":")).encode("utf-8")
text += b" " * (-len(text) % 4)
total = 12 + 8 + len(text) + 8 + len(binary)
with open(sys.argv[1], "wb") as out:
    out.write(struct.pack("<4sII", b"glTF", 2, total))
    out.write(struct.pack("<I4s", len(text), b"JSON") + text)
    out.write(struct.pack("<I4s", len(binary), b"BIN\0") + bytes(binary))
print("geschrieben:", sys.argv[1], total, "Bytes")
