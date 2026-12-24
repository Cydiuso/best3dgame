#!/usr/bin/env python3
"""Writes the map of the example project "Rennen" (assets/scenes/rennen/scene.txt): a figure-eight track on a flat map.

The course is a lemniscate x = A sin t, z = B sin 2t; where it crosses itself in the middle, the first pass goes over the
second on a bridge (heights of the road points: BRIDGE). The road is one object "road" (scene/Scene.h SceneRoad) with
its control points below it: a closed loop, curbs and markings drawn by the program; driving beside it is slower (the
character's value "offroad"). What the rune GameMode of the project plays with:

  - start places (spawn points, two by two behind the line: the grid of the players and computer players in their order)
  - checkpoints: volumes across the road ("CP1" .. "CP4", then "Ziel" at the start line) - a lap only counts when they
    are passed in order
  - item boxes (pickup.box) in rows across the road: whoever drives through one gets an item
  - boost strips: volumes "Turbo 1", "Turbo 2" with a light plate on the road
  - loose objects the cars shove (a slalom of cones, a pyramid of crates), trees around the course, a gantry and torches
    at the start line

Rebuild the program afterwards (the scene is embedded).

    python tools/race_track.py
"""
import math
import os
import random

from plant_templates import ALL, PROJECTS, write_air, write_plants

A, B = 100.0, 50.0      # m: half the length of the eight, and how far each loop reaches across
ROAD = 14.0             # m wide
MAP = 140               # m: half the edge of the map
POINTS = 28             # control points of the road along the whole course
START_T = 0.5 * math.pi # the start line: the tip of the right loop
CHECKPOINTS = [0.8, 1.25, 1.75, 2.2]  # t / pi of CP1..CP4 (none at the crossing at t = pi, 2 pi)
GRID = 8                # start places
ROW = 7.0               # m between two rows of the grid
# Bridge: height above the ground (m) of the road points around the crossing at t = pi (point 7; the second pass at
# t = 2 pi stays on the ground and runs beneath it). The program lays a curve with a continuous slope through them
BRIDGE = {5: 2.0, 6: 5.0, 7: 6.5, 8: 5.0, 9: 2.0}
ITEM_ROWS = [0.68, 1.6, 2.1]   # t / pi: three boxes across the road each (on the ground, not on the bridge)
TURBOS = [1.36, 2.36]          # t / pi: boost strips
TREES = 110

def point(t):
    return A * math.sin(t), B * math.sin(2 * t)

def heading(t):
    """Yaw in degrees of the direction of travel (as the view direction: forward = (sin yaw, -cos yaw))."""
    dx, dz = A * math.cos(t), 2 * B * math.cos(2 * t)
    return math.degrees(math.atan2(dx, -dz))

def across(t, side):
    """The spot `side` m to the right of the middle of the road at t."""
    x, z = point(t)
    yaw = math.radians(heading(t))
    return x + side * math.cos(yaw), z + side * math.sin(yaw)

def back(t, meters):
    """t this many m before t along the course (the course is nearly straight over a few m)."""
    return t - meters / math.hypot(A * math.cos(t), 2 * B * math.cos(2 * t))

objects, extra = [], []
next_id = [1]

def add(asset, x, z, yaw, name, parent=0, y=0.0, size=1.0, variant=0.5):
    i = next_id[0]
    next_id[0] += 1
    objects.append(f"object {i} {parent} {asset} {x:.2f} {y:.2f} {z:.2f} {yaw:.1f} {size:g} {variant:g} {name}")
    return i

def box(asset, x, z, yaw, name, width, height, depth, y=0.0, look=None, ghost=False, floating=False):
    """A volume or a shape with its size (look: 0 stone, 1 wood, 2 grass, 3 sand)."""
    i = add(asset, x, z, yaw, name, y=y)
    extra.append(f"box {i} {width:g} {height:g} {depth:g}")
    if look is not None:
        extra.append(f"shape {i} {look} 8 1 1 1 1")
    if ghost:
        extra.append(f"ghost {i}")
    if floating:
        extra.append(f"floating {i}")
    return i

# Start places: two by two behind the start line, looking along the course
for k in range(GRID):
    t = back(START_T, ROW * (1 + k // 2) - 2.0)
    x, z = across(t, -3.4 if k % 2 == 0 else 3.4)
    add("spawn", x, z, heading(t), f"Start {k + 1}")


# Road: one object "road" with its points below it (relative to the road at the origin), a closed loop - the program
# lays a smooth surface through them; the later pass over the crossing lies on top
road = add("road", 0, 0, 0, "Strecke")
extra.append(f"road {road} {ROAD:.1f} 1")
for k in range(POINTS):
    x, z = point(START_T + 2 * math.pi * k / POINTS)
    add("road.point", x, z, 0, f"Strecke {k + 1}", parent=road, y=BRIDGE.get(k, 0.0))

# Checkpoints and the finish: volumes across the road (a little wider than it, high enough for any jump)
for n, tp in enumerate(CHECKPOINTS + [START_T / math.pi + 2.0]):
    t = tp * math.pi
    x, z = point(t)
    box("volume", x, z, heading(t), f"CP{n + 1}" if n < len(CHECKPOINTS) else "Ziel", ROAD + 4, 6, 4)

# Item boxes: a row of three across the road
for row, tp in enumerate(ITEM_ROWS):
    for n, side in enumerate((-4.2, 0.0, 4.2)):
        x, z = across(tp * math.pi, side)
        add("pickup.box", x, z, 0, f"Itembox {row + 1}.{n + 1}")

# Boost strips: a volume the rules ask about, and a light plate on the road that shows where it is
for n, tp in enumerate(TURBOS):
    t = tp * math.pi
    x, z = point(t)
    box("volume", x, z, heading(t), f"Turbo {n + 1}", 6, 4, 9)
    box("shape.box", x, z, heading(t), f"Turbostreifen {n + 1}", 6, 0.07, 9, look=3, ghost=True)

# Loose objects (shoved away by the cars, they come back after a while): a slalom of cones in the left loop, left and
# right of the middle in turn, and a pyramid of crates outside the tip of the left loop
for n in range(6):
    x, z = across((1.66 + 0.022 * n) * math.pi, 3.2 if n % 2 == 0 else -3.2)
    add("loose.cone", x, z, 0, f"Pylone {n + 1}")
x, z = point(1.5 * math.pi)
for level, count in enumerate((3, 2, 1)):
    for k in range(count):
        along = (k - (count - 1) / 2) * 0.85
        add("loose.crate", x - ROAD / 2 - 7.0, z + along, 0, f"Kiste {level + 1}.{k + 1}", y=level * 0.8)

# The start line: a gantry over the road (two posts beside it, a beam across) and torches, so it is found at dusk too
x, z = point(START_T)
yaw = heading(START_T)
for side in (-1, 1):
    px, pz = across(START_T, side * (ROAD / 2 + 2.2))
    box("shape.box", px, pz, yaw, "Startbogen Pfosten", 0.9, 7.0, 0.9, look=1)
    tx, tz = across(START_T, side * (ROAD / 2 + 4.0))
    add("light.torch", tx, tz, 0, "Fackel Ziel")
box("shape.box", x, z, yaw, "Startbogen Balken", ROAD + 6.2, 1.1, 1.1, y=7.0, look=1, ghost=True, floating=True)

# Trees around the course and inside its loops: never closer than a few m to the road or the start places (and a
# clearing south of the course stays free)
course = [point(2 * math.pi * k / 600) for k in range(600)]
rng = random.Random(7)
SPECIES = ["Kiefer", "Fichte", "Eiche", "Birke"]  # templates of the project (tools/plant_templates.py)
placed = []
while len(placed) < TREES:
    x, z = rng.uniform(-MAP + 8, MAP - 8), rng.uniform(-MAP + 8, MAP - 8)
    if min(math.hypot(x - cx, z - cz) for cx, cz in course) < ROAD / 2 + 9:
        continue
    if math.hypot(x, z + B + 45) < 10 or any(math.hypot(x - px, z - pz) < 5 for px, pz in placed):
        continue
    placed.append((x, z))
    species = rng.choice(SPECIES)
    add("plant", x, z, rng.uniform(0, 360), f"Baum {len(placed)}", size=round(rng.uniform(0.85, 1.35), 2),
        variant=round(rng.uniform(0.1, 0.9), 2))
    extra.append(f"template {len(objects)} {species}")

lines = ["scene 1", "name Rennen", f"terrain custom {MAP} flat 0", "seed 2024", "time 15"]
lines += objects + extra
out = os.path.join(os.path.dirname(__file__), "..", "assets", "scenes", "rennen", "scene.txt")
os.makedirs(os.path.dirname(out), exist_ok=True)
with open(out, "w", encoding="utf-8", newline="\n") as f:
    f.write("\n".join(lines) + "\n")
print(f"{out}: {len(objects)} objects")
write_plants(os.path.join(PROJECTS, "rennen", "templates.txt"), ALL)
write_air(os.path.join(PROJECTS, "rennen", "templates.txt"), "Landschaft")
