#!/usr/bin/env python3
"""Writes the map of the example project "Rennen" (assets/scenes/rennen/scene.txt): a figure-eight track on a flat map.

The course is a lemniscate x = A sin t, z = B sin 2t (it crosses itself in the middle, flat). The road is made of
flat stone slabs without collision (shape.box, "ghost": the car drives on the ground below, no bumps at the seams),
grouped under "Strecke". Checkpoints are volumes across the road ("CP1" .. "CP4", then "Ziel" at the start line); the
rune GameMode of the project counts a lap only when they are passed in order. Rebuild the program afterwards (the
scene is embedded).

    python tools/race_track.py
"""
import math
import os

A, B = 75.0, 38.0       # m: half the length of the eight, and how far each loop reaches across
ROAD = 12.0             # m wide
SEGMENTS = 96           # slabs along the whole course
START_T = 0.5 * math.pi # the start line: the tip of the right loop
CHECKPOINTS = [0.8, 1.25, 1.75, 2.2]  # t / pi of CP1..CP4 (none at the crossing at t = pi, 2 pi)
GRID = 4                # start places

def point(t):
    return A * math.sin(t), B * math.sin(2 * t)

def heading(t):
    """Yaw in degrees of the direction of travel (as the view direction: forward = (sin yaw, -cos yaw))."""
    dx, dz = A * math.cos(t), 2 * B * math.cos(2 * t)
    return math.degrees(math.atan2(dx, -dz))

objects, boxes, shapes, extra = [], [], [], []
next_id = [1]

def add(asset, x, z, yaw, name, parent=0, y=0.0):
    i = next_id[0]
    next_id[0] += 1
    objects.append(f"object {i} {parent} {asset} {x:.2f} {y:.2f} {z:.2f} {yaw:.1f} 1 0.5 {name}")
    return i

# Start places: two by two behind the start line, looking along the course
for k in range(GRID):
    t = START_T - 0.035 * (1 + k // 2)
    x, z = point(t)
    yaw = math.radians(heading(t))
    side = (-1 if k % 2 == 0 else 1) * 3.0 # across the road: right = (cos yaw, sin yaw)
    add("spawn", x + side * math.cos(yaw), z + side * math.sin(yaw), heading(t), f"Start {k + 1}")

# The nexus of the game mode stands far off the course (the defense needs one; here it is only decoration)
add("model.nexus", 0, -100, 0, "Zielturm")

# Road: one slab per piece of the course, a little longer than the piece so the outer side of a bend has no gap
road = add("group", 0, 0, 0, "Strecke")
for k in range(SEGMENTS):
    t0 = 2 * math.pi * k / SEGMENTS
    t1 = 2 * math.pi * (k + 1) / SEGMENTS
    (x0, z0), (x1, z1) = point(t0), point(t1)
    length = math.hypot(x1 - x0, z1 - z0) + 1.6
    i = add("shape.box", (x0 + x1) / 2, (z0 + z1) / 2, heading((t0 + t1) / 2), f"Straße {k + 1}", parent=road)
    boxes.append(f"box {i} {ROAD:.1f} 0.06 {length:.2f}")
    shapes.append(f"shape {i} 0 8 1 1 1 1")
    extra.append(f"ghost {i}")

# Checkpoints and the finish: volumes across the road (a little wider than it, high enough for any jump)
for n, tp in enumerate(CHECKPOINTS + [START_T / math.pi + 2.0]):
    t = tp * math.pi
    x, z = point(t)
    name = f"CP{n + 1}" if n < len(CHECKPOINTS) else "Ziel"
    i = add("volume", x, z, heading(t), name)
    boxes.append(f"box {i} {ROAD + 4:.1f} 6 4")

# Torches along the start line, so it can be found at dusk too
x, z = point(START_T)
yaw = math.radians(heading(START_T))
for side in (-1, 1):
    d = ROAD / 2 + 1.5
    add("light.torch", x + side * d * math.cos(yaw), z + side * d * math.sin(yaw), 0, "Fackel Ziel")

lines = ["scene 1", "name Rennen", "terrain custom 120 flat 0", "seed 2024", "time 15"]
lines += objects + boxes + shapes + extra
out = os.path.join(os.path.dirname(__file__), "..", "assets", "scenes", "rennen", "scene.txt")
os.makedirs(os.path.dirname(out), exist_ok=True)
with open(out, "w", encoding="utf-8") as f:
    f.write("\n".join(lines) + "\n")
print(f"{out}: {len(objects)} objects")
