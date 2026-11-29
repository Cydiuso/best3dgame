"""Generates the level of the example project "Sprunglauf" (jump and run in side view) as a scene:
assets/scenes/sprunglauf/scene.txt. Usage: python tools/jump_level.py [TARGET]

The level consists of blocks on the 2 m grid (scene/Scene.h, kBlockSize): column i lies at x = 2i .. 2i + 2, the
ground height of a column in blocks is in GROUND (0 = pit down to the terrain – whoever falls in has fallen off).
Play happens in the plane z = 0. Dimensions fit the play style of the project (rules/SideScroller.h): a jump is
3.1 m high (one step of 2 m works, two do not), a good 5 m far (a gap of two blocks works, four do not); with the
double jump (jump spring) 4 m high and across four blocks.
"""
import sys

BLOCK = 2.0

# Sections from left to right: (number of columns, ground height in blocks)
SECTIONS = [
    (10, 3),          # start
    (4, 4),           # one step up ...
    (4, 3),           # ... and down again
    (2, 0),           # first pit
    (10, 3),          # plain with the first root imp
    (1, 4), (5, 5),   # stairs
    (9, 0),           # wide pit with two floating platforms
    (10, 4),          # plain: second root imp, the jump spring at the end
    (6, 6),           # wall, 4 m high: only with the double jump
    (4, 0),           # far pit: only with the double jump
    (10, 5),          # plain with the third root imp and an obstacle
    (1, 4), (5, 3),   # stairs down
    (2, 0),           # last pit
    (7, 3),           # goal
]
FIRST = -45  # leftmost column

ground = []
for count, height in SECTIONS:
    ground += [height] * count
column = lambda n: FIRST + n          # n-th column from the left
x_of = lambda i: i * BLOCK + BLOCK / 2  # center of column i

entities = []  # (asset, x, y, z, yaw, scale, variant, name, floating)


def add(asset, x, y, z=0.0, yaw=0.0, scale=1.0, variant=0.5, name=None, floating=False):
    entities.append((asset, x, y, z, yaw, scale, variant, name or asset, floating))


def top(i):
    return ground[i - FIRST] * BLOCK


# Object names (Boden, Wand, Ziel, ...) are shown in the editor and stay German like the rest of the interface.
# Ground: per column blocks from the terrain up to the ground height; the top layers grass, stone in the depth
for n, height in enumerate(ground):
    for level in range(height):
        look = "block.grass" if level >= height - 2 else "block.stone"
        add(look, x_of(column(n)), level * BLOCK, name="Boden")
# Borders left and right (high stone walls)
for i in (FIRST - 1, FIRST + len(ground)):
    for level in range(8):
        add("block.stone", x_of(i), level * BLOCK, name="Wand")
# Floating platforms above the wide pit (top edge like the stairs before it: 10 m)
for i in (-7, -6, -3, -2):
    add("block.stone", x_of(i), 4 * BLOCK, name="Plattform")
# Obstacle on the plain behind the far pit
add("block.stone", x_of(27), top(27), name="Hindernis")

# Start, goal, enemies, jump spring
add("spawn", x_of(-43), top(-43), yaw=90, name="Start")
# The goal: a crystal to look at, and around it the volume the rules ask about ("Player enters a volume": Ziel)
add("model.nexus", x_of(42), top(42), name="Zielkristall")
add("volume", x_of(42), top(42), name="Ziel")
GOAL_BOX = (4, 6, 4)  # m: width, height, depth of that volume
for i in (-20, 5, 24):
    add("enemy", x_of(i), top(i), yaw=-90, name="Wurzelwicht")
add("pickup.spring", x_of(9), top(9), name="Sprungfeder")  # right in front of the wall: impossible to miss

# Trees: some stand at the back of the blocks (the figure walks past in front), many behind them on the meadow
for i, asset, variant in ((-40, "tree.birch", 0.3), (-22, "tree.oak", 0.7), (-12, "tree.birch", 0.6),
                          (2, "tree.pine", 0.4), (12, "tree.oak", 0.5), (22, "tree.birch", 0.8),
                          (33, "tree.pine", 0.7), (40, "tree.oak", 0.3)):
    add(asset, x_of(i) + 0.3, top(i), z=-1.4, yaw=(i * 37) % 360, scale=0.8, variant=variant, name="Baum",
        floating=True)
for n in range(22):  # far enough back so the figure in front stays easy to see
    x = -100 + n * 9.4 + (n * 7919 % 5) - 2
    z = -30 - (n * 104729 % 40)
    asset = ("tree.spruce", "tree.oak", "tree.pine", "tree.birch")[n * 31 % 4]
    add(asset, x, 0, z=z, yaw=(n * 53) % 360, scale=1.5 + (n * 17 % 6) * 0.1, variant=(n * 29 % 10) / 10.0, name="Wald")

# Order in the scene tree: first what one looks for (start, goal, enemies, jump spring), then the blocks and the trees
# each in a group (group at 0/0: the coordinates of the children stay as they are)
is_block = lambda e: e[0].startswith("block.")
is_tree = lambda e: e[0].startswith("tree.")
ordered = [(e, 0) for e in entities if not is_block(e) and not is_tree(e)]
for title, pick in (("Blöcke", is_block), ("Bäume", is_tree)):
    group = len(ordered) + 1
    ordered.append((("group", 0, 0, 0, 0, 1, 0.5, title, False), 0))
    ordered += [(e, group) for e in entities if pick(e)]

lines = ["scene 1", "name Sprunglauf", "terrain custom 127.5 flat 0", "seed 4711", "time 15.5"]
templates, floating_lines, box_lines = [], [], []
for number, ((asset, x, y, z, yaw, scale, variant, name, floating), parent) in enumerate(ordered, 1):
    lines.append(f"object {number} {parent} {asset} {x:g} {y:g} {z:g} {yaw:g} {scale:g} {variant:g} {name}")
    if floating:
        floating_lines.append(f"floating {number}")
    if asset == "enemy":
        templates.append(f"template {number} Wurzelwicht")
    if asset == "volume":
        box_lines.append("box {} {:g} {:g} {:g}".format(number, *GOAL_BOX))
target = sys.argv[1] if len(sys.argv) > 1 else "assets/scenes/sprunglauf/scene.txt"
with open(target, "w", encoding="utf-8", newline="\n") as out:
    out.write("\n".join(lines + floating_lines + box_lines + templates) + "\n")
print(f"written: {target}, {len(entities)} objects, {len(ground)} columns "
      f"(x {FIRST * BLOCK:g} to {(FIRST + len(ground)) * BLOCK:g} m)")
