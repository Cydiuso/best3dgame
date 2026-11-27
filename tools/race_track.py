#!/usr/bin/env python3
"""Writes the map of the example project "Rennen" (assets/scenes/rennen/scene.txt): a figure-eight track on a flat map.

The course is a lemniscate x = A sin t, z = B sin 2t; where it crosses itself in the middle, the first pass goes over the
second on a bridge (heights of the road points: BRIDGE). The road is one object
"road" (scene/Scene.h SceneRoad) with its control points below it: a closed loop, 12 m wide, curbs and markings drawn
by the program; driving beside it is slower (the character's value "offroad"). Checkpoints are volumes across the road
("CP1" .. "CP4", then "Ziel" at the start line); the rune GameMode of the project counts a lap only when they are
passed in order. Rebuild the program afterwards (the
scene is embedded).

    python tools/race_track.py
"""
import math
import os

A, B = 75.0, 38.0       # m: half the length of the eight, and how far each loop reaches across
ROAD = 12.0             # m wide
POINTS = 24             # control points of the road along the whole course
START_T = 0.5 * math.pi # the start line: the tip of the right loop
CHECKPOINTS = [0.8, 1.25, 1.75, 2.2]  # t / pi of CP1..CP4 (none at the crossing at t = pi, 2 pi)
GRID = 4                # start places
# Bridge: height above the ground (m) of the road points around the crossing at t = pi (point 6; the second pass at
# t = 2 pi stays on the ground and runs beneath it). The program eases the road from point to point
BRIDGE = {3: 0.0, 4: 1.5, 5: 4.5, 6: 6.0, 7: 4.5, 8: 1.5, 9: 0.0}

def point(t):
    return A * math.sin(t), B * math.sin(2 * t)

def heading(t):
    """Yaw in degrees of the direction of travel (as the view direction: forward = (sin yaw, -cos yaw))."""
    dx, dz = A * math.cos(t), 2 * B * math.cos(2 * t)
    return math.degrees(math.atan2(dx, -dz))

objects, boxes, extra = [], [], []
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

# Road: one object "road" with its points below it (relative to the road at the origin), a closed loop – the program
# lays a smooth surface through them (Catmull-Rom); the later pass over the crossing lies on top
road = add("road", 0, 0, 0, "Strecke")
extra.append(f"road {road} {ROAD:.1f} 1")
for k in range(POINTS):
    x, z = point(START_T + 2 * math.pi * k / POINTS)
    add("road.point", x, z, 0, f"Strecke {k + 1}", parent=road, y=BRIDGE.get(k, 0.0))

# Checkpoints and the finish: volumes across the road (a little wider than it, high enough for any jump)
for n, tp in enumerate(CHECKPOINTS + [START_T / math.pi + 2.0]):
    t = tp * math.pi
    x, z = point(t)
    name = f"CP{n + 1}" if n < len(CHECKPOINTS) else "Ziel"
    i = add("volume", x, z, heading(t), name)
    boxes.append(f"box {i} {ROAD + 4:.1f} 6 4")

# Loose objects (shoved away by the cars, they come back after a while): a slalom of cones after the start, left and
# right of the middle in turn, and a pyramid of crates outside the tip of the left loop
for n in range(6):
    t = START_T + 0.12 + 0.06 * n
    x, z = point(t)
    yaw = math.radians(heading(t))
    side = (2.6 if n % 2 == 0 else -2.6)
    add("loose.cone", x + side * math.cos(yaw), z + side * math.sin(yaw), 0, f"Pylone {n + 1}")
x, z = point(1.5 * math.pi)
for level, count in enumerate((3, 2, 1)):
    for k in range(count):
        along = (k - (count - 1) / 2) * 0.85
        add("loose.crate", x - ROAD / 2 - 6.0, z + along, 0, f"Kiste {level + 1}.{k + 1}", y=level * 0.8)

# Torches along the start line, so it can be found at dusk too
x, z = point(START_T)
yaw = math.radians(heading(START_T))
for side in (-1, 1):
    d = ROAD / 2 + 1.5
    add("light.torch", x + side * d * math.cos(yaw), z + side * d * math.sin(yaw), 0, "Fackel Ziel")

lines = ["scene 1", "name Rennen", "terrain custom 120 flat 0", "seed 2024", "time 15"]
lines += objects + boxes + extra
out = os.path.join(os.path.dirname(__file__), "..", "assets", "scenes", "rennen", "scene.txt")
os.makedirs(os.path.dirname(out), exist_ok=True)
with open(out, "w", encoding="utf-8") as f:
    f.write("\n".join(lines) + "\n")
print(f"{out}: {len(objects)} objects")
