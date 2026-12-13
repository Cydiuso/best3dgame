"""Generates the levels of the jump-and-run examples (side view) as scenes: "Sprunglauf" (a world in 3D) into
assets/scenes/sprunglauf/scene.txt and "Pixelsprung" (a map in 2D: "view 2d", drawn of pixel pictures, game/FlatView.h)
into assets/scenes/pixelsprung/scene.txt. Usage: python tools/jump_level.py [sprunglauf|pixelsprung|all] [TARGET]
(without arguments: both). Rebuild afterwards, the scenes are embedded.

A level consists of blocks on the 2 m grid (scene/Scene.h, kBlockSize): column i lies at x = 2i .. 2i + 2, the
ground height of a column in blocks is in its sections (0 = pit down to the terrain - whoever falls in has fallen off).
Play happens in the plane z = 0. Dimensions fit the play style of the projects (rules/SideScroller.h): a jump is
3.1 m high (one step of 2 m works, two do not), a good 5 m far (a gap of two blocks works, four do not); with the
double jump (jump spring) 4 m high and across four blocks. Everything here can be placed by hand in the editor too
(asset browser, folders "Jump and run" and "Physics objects").
"""
import sys

BLOCK = 2.0
x_of = lambda i: i * BLOCK + BLOCK / 2  # center of column i


class Level:
    def __init__(self, sections, first):
        self.ground = []
        for count, height in sections:
            self.ground += [height] * count
        self.first = first  # leftmost column
        self.entities = []  # (asset, x, y, z, yaw, scale, variant, name, floating)
        self.boxes = {}     # name of a volume -> (width, height, depth) in m
        self.templates = {} # name of an enemy object -> its template
        self.contact = {}   # name of a loose object -> "fixed" (stands like a block) or "ghost" (decoration)

    def column(self, n):
        return self.first + n

    def top(self, i):
        return self.ground[i - self.first] * BLOCK

    def add(self, asset, x, y, z=0.0, yaw=0.0, scale=1.0, variant=0.5, name=None, floating=False):
        self.entities.append((asset, x, y, z, yaw, scale, variant, name or asset, floating))

    # Ground: per column blocks from the terrain up to the ground height; the top layers grass, stone in the depth.
    # Borders left and right: high stone walls. Object names (Boden, Wand, Ziel, ...) are shown in the editor and stay
    # German like the rest of the examples
    def blocks(self, top_layers=2):
        for n, height in enumerate(self.ground):
            for level in range(height):
                look = "block.grass" if level >= height - top_layers else "block.stone"
                self.add(look, x_of(self.column(n)), level * BLOCK, name="Boden")
        for i in (self.first - 1, self.first + len(self.ground)):
            for level in range(8):
                self.add("block.stone", x_of(i), level * BLOCK, name="Wand")

    def write(self, name, target, time, seed, flat=False):
        # Order in the scene tree: first what one looks for (start, goal, enemies, ...), then the blocks and the
        # trees each in a group (group at 0/0: the coordinates of the children stay as they are)
        is_block = lambda e: e[0].startswith("block.")
        is_tree = lambda e: e[0].startswith("tree.")
        ordered = [(e, 0) for e in self.entities if not is_block(e) and not is_tree(e)]
        for title, pick in (("Blöcke", is_block), ("Bäume", is_tree)):
            if not any(pick(e) for e in self.entities):
                continue
            group = len(ordered) + 1
            ordered.append((("group", 0, 0, 0, 0, 1, 0.5, title, False), 0))
            ordered += [(e, group) for e in self.entities if pick(e)]
        lines = ["scene 1", f"name {name}", "terrain custom 127.5 flat 0", f"seed {seed}", f"time {time}"]
        if flat:
            lines.append("view 2d")
        templates, floating_lines, box_lines, contact_lines = [], [], [], []
        for number, ((asset, x, y, z, yaw, scale, variant, label, floating), parent) in enumerate(ordered, 1):
            lines.append(f"object {number} {parent} {asset} {x:g} {y:g} {z:g} {yaw:g} {scale:g} {variant:g} {label}")
            if floating:
                floating_lines.append(f"floating {number}")
            if asset == "enemy":
                templates.append(f"template {number} {self.templates[label]}")
            if label in self.contact:
                contact_lines.append(f"{self.contact[label]} {number}")
            if asset == "volume":
                box_lines.append("box {} {:g} {:g} {:g}".format(number, *self.boxes[label]))
        with open(target, "w", encoding="utf-8", newline="\n") as out:
            out.write("\n".join(lines + floating_lines + box_lines + contact_lines + templates) + "\n")
        print(f"written: {target}, {len(self.entities)} objects, {len(self.ground)} columns "
              f"(x {self.first * BLOCK:g} to {(self.first + len(self.ground)) * BLOCK:g} m)")


def sprunglauf(target):
    # Sections from left to right: (number of columns, ground height in blocks)
    level = Level([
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
    ], first=-45)
    add, top = level.add, level.top
    level.blocks()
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
    level.boxes["Ziel"] = (4, 6, 4)  # m: width, height, depth of that volume
    for i in (-20, 5, 24):
        add("enemy", x_of(i), top(i), yaw=-90, name="Wurzelwicht")
    level.templates["Wurzelwicht"] = "Wurzelwicht"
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
        add(asset, x, 0, z=z, yaw=(n * 53) % 360, scale=1.5 + (n * 17 % 6) * 0.1, variant=(n * 29 % 10) / 10.0,
            name="Wald")
    level.write("Sprunglauf", target, 15.5, 4711)


def pixelsprung(target):
    # A level in 2D: the camera sees ~22 m high. Sections from left to right: (number of columns, ground height in
    # blocks)
    level = Level([
        (8, 2),           # start
        (2, 0),           # first pit
        (6, 2),           # crates to knock over
        (1, 3), (6, 4),   # step up: the first slime
        (2, 0),           # pit
        (5, 4),           # landing
        (8, 0),           # wide pit with floating platforms
        (8, 3),           # plain: the second slime, the jump spring at the end
        (5, 5),           # wall, 4 m high: only with the double jump
        (4, 0),           # far pit: only with the double jump
        (8, 3),           # a stack of crates and the third slime
        (2, 0),           # last pit
        (7, 2),           # goal
    ], first=-36)
    add, top = level.add, level.top
    level.blocks(top_layers=1)  # (one layer of grass: the stone below reads as a clear second color in pixels)
    # Floating platforms above the wide pit (columns -6 to 1), level with the landing before it (top edge 8 m)
    for i in (-5, -4, -1, 0):
        add("block.stone", x_of(i), 3 * BLOCK, name="Plattform")

    add("spawn", x_of(-34), top(-34), yaw=90, name="Start")
    add("model.nexus", x_of(31), top(31), name="Zielkristall")
    add("volume", x_of(31), top(31), name="Ziel")
    level.boxes["Ziel"] = (4, 6, 4)
    for i in (-16, 5, 25):
        add("enemy", x_of(i), top(i), yaw=-90, name="Schleimling")
    level.templates["Schleimling"] = "Schleimling"
    add("pickup.spring", x_of(9), top(9), name="Sprungfeder")  # right in front of the wall
    # Loose crates (Jolt physics: the figures shove them and stand on them, they tumble, fall into the pits and come
    # back later; one is 0.8 m high, a stack puts them on each other)
    for i, height, name in ((-23, 0, "Kiste"), (-22, 0, "Kiste"), (-22, 0.8, "Kiste"),
                            (22, 0, "Kistenstapel"), (23, 0, "Kistenstapel"), (22, 0.8, "Kistenstapel"),
                            (23, 0.8, "Kistenstapel"), (22.5, 1.6, "Kistenstapel")):
        add("loose.crate", i * BLOCK + 1, top(int(i)) + height, name=name)
    # The other two kinds of crates (inspector "Collision"): fixed ones stand like a block - a step that carries and
    # stops a figure, in front of the loose crates (no pit right behind it: one jumps off it onto level ground) -,
    # decoration has no contact at all: crates the figures walk past at the goal
    for i, height in ((-25, 0), (-24, 0), (-24, 0.8)):
        add("loose.crate", i * BLOCK + 1, top(i) + height, name="Feste Kiste")
    for i, height in ((33, 0), (34, 0), (33.5, 0.8)):
        add("loose.crate", i * BLOCK + 1, top(int(i)) + height, name="Deko-Kiste")
    level.contact.update({"Feste Kiste": "fixed", "Deko-Kiste": "ghost"})

    level.write("Pixelsprung", target, 17.6, 1987, flat=True)


LEVELS = {"sprunglauf": sprunglauf, "pixelsprung": pixelsprung}
which = sys.argv[1] if len(sys.argv) > 1 else "all"
for key, build in LEVELS.items():
    if which in ("all", key):
        build(sys.argv[2] if len(sys.argv) > 2 and which != "all" else f"assets/scenes/{key}/scene.txt")
