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
import math
import os
import struct
import sys

from plant_templates import ALL, PROJECTS, write_air, write_plants

BLOCK = 2.0
x_of = lambda i: i * BLOCK + BLOCK / 2  # center of column i


class Level:
    def __init__(self, sections, first):
        self.ground = []
        for count, height in sections:
            self.ground += [height] * count
        self.first = first  # leftmost column
        self.entities = []  # (asset, x, y, z, yaw, scale, variant, name, floating, extra)
        self.backdrops = [] # a map in 2D: images of the project behind the level, far to near
        self.boxes = {}     # name of a volume -> (width, height, depth) in m
        self.templates = {} # name of an enemy object -> its template
        self.contact = {}   # name of a loose object -> "fixed" (stands like a block) or "ghost" (decoration)
        self.lines = []     # further lines of the scene (a ground of pixels: Ground.lines)

    def column(self, n):
        return self.first + n

    def top(self, i):
        return self.ground[i - self.first] * BLOCK

    def add(self, asset, x, y, z=0.0, yaw=0.0, scale=1.0, variant=0.5, name=None, floating=False, **extra):
        """extra: picture= an image of the project it is drawn as (a map in 2D), box= (w, h, d) of a shape,
        ghost=True without collision, species= the template of a plant, glow=(reach m, "RRGGBB") the light it gives on a map in 2D."""
        self.entities.append((asset, x, y, z, yaw, scale, variant, name or asset, floating, extra))

    # Ground: per column blocks from the terrain up to the ground height; the top layers grass, stone in the depth.
    # Borders left and right: high stone walls (walls=False: the level brings its own ends, e.g. hills). Object names
    # (Boden, Wand, Ziel, ...) are shown in the editor and stay German like the rest of the examples
    def blocks(self, top_layers=2, walls=True):
        for n, height in enumerate(self.ground):
            for level in range(height):
                look = "block.grass" if level >= height - top_layers else "block.stone"
                self.add(look, x_of(self.column(n)), level * BLOCK, name="Boden")
        for i in (self.first - 1, self.first + len(self.ground)) if walls else ():
            for level in range(8):
                self.add("block.stone", x_of(i), level * BLOCK, name="Wand")

    def write(self, name, target, time, seed, flat=False):
        # Order in the scene tree: first what one looks for (start, goal, enemies, ...), then the blocks and the
        # trees each in a group (group at 0/0: the coordinates of the children stay as they are)
        is_block = lambda e: e[0].startswith("block.")
        is_tree = lambda e: e[0] == "plant"
        is_decor = lambda e: e[7] == "Deko"
        ordered = [(e, 0) for e in self.entities if not is_block(e) and not is_tree(e) and not is_decor(e)]
        for title, pick in (("Blöcke", is_block), ("Bäume", is_tree), ("Deko", is_decor)):
            if not any(pick(e) for e in self.entities):
                continue
            group = len(ordered) + 1
            ordered.append((("group", 0, 0, 0, 0, 1, 0.5, title, False, {}), 0))
            ordered += [(e, group) for e in self.entities if pick(e)]
        lines = ["scene 1", f"name {name}", "terrain custom 127.5 flat 0", f"seed {seed}", f"time {time}"]
        if flat:
            lines.append("view 2d")
        lines += [f"backdrop {file}" for file in self.backdrops]
        lines += self.lines
        templates, floating_lines, box_lines, contact_lines, picture_lines = [], [], [], [], []
        for number, ((asset, x, y, z, yaw, scale, variant, label, floating, extra), parent) in enumerate(ordered, 1):
            lines.append(f"object {number} {parent} {asset} {x:g} {y:g} {z:g} {yaw:g} {scale:g} {variant:g} {label}")
            if floating:
                floating_lines.append(f"floating {number}")
            if asset == "enemy":
                templates.append(f"template {number} {self.templates[label]}")
            if "species" in extra:
                templates.append(f"template {number} {extra['species']}")
            if label in self.contact:
                contact_lines.append(f"{self.contact[label]} {number}")
            if asset == "volume":
                box_lines.append("box {} {:g} {:g} {:g}".format(number, *self.boxes[label]))
            if "box" in extra:
                box_lines.append("box {} {:g} {:g} {:g}".format(number, *extra["box"]))
            if extra.get("ghost"):
                contact_lines.append(f"ghost {number}")
            if "picture" in extra:
                picture_lines.append(f"picture {number} {extra['picture']}")
            if "glow" in extra:
                picture_lines.append("glow {} {:g} {}".format(number, *extra["glow"]))
        with open(target, "w", encoding="utf-8", newline="\n") as out:
            out.write("\n".join(lines + floating_lines + box_lines + contact_lines + picture_lines + templates) + "\n")
        if self.ground:
            print(f"written: {target}, {len(self.entities)} objects, {len(self.ground)} columns "
                  f"(x {self.first * BLOCK:g} to {(self.first + len(self.ground)) * BLOCK:g} m)")
        else:
            print(f"written: {target}, {len(self.entities)} objects")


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
    add("model.crystal", x_of(42), top(42), name="Zielkristall")
    add("volume", x_of(42), top(42), name="Ziel")
    level.boxes["Ziel"] = (4, 6, 4)  # m: width, height, depth of that volume
    for i in (-20, 5, 24):
        add("enemy", x_of(i), top(i), yaw=-90, name="Wurzelwicht")
    level.templates["Wurzelwicht"] = "Wurzelwicht"
    add("pickup.spring", x_of(9), top(9), name="Sprungfeder")  # right in front of the wall: impossible to miss

    # Trees: some stand at the back of the blocks (the figure walks past in front), many behind them on the meadow
    for i, species, variant in ((-40, "Birke", 0.3), (-22, "Eiche", 0.7), (-12, "Birke", 0.6),
                                (2, "Kiefer", 0.4), (12, "Eiche", 0.5), (22, "Birke", 0.8),
                                (33, "Kiefer", 0.7), (40, "Eiche", 0.3)):
        add("plant", x_of(i) + 0.3, top(i), z=-1.4, yaw=(i * 37) % 360, scale=0.8, variant=variant, name="Baum",
            floating=True, species=species)
    for n in range(22):  # far enough back so the figure in front stays easy to see
        x = -100 + n * 9.4 + (n * 7919 % 5) - 2
        z = -30 - (n * 104729 % 40)
        species = ("Fichte", "Eiche", "Kiefer", "Birke")[n * 31 % 4]
        add("plant", x, 0, z=z, yaw=(n * 53) % 360, scale=1.5 + (n * 17 % 6) * 0.1, variant=(n * 29 % 10) / 10.0,
            name="Wald", species=species)
    level.write("Sprunglauf", target, 15.5, 4711)
    write_plants(os.path.join(PROJECTS, "sprunglauf", "templates.txt"), ALL)
    write_air(os.path.join(PROJECTS, "sprunglauf", "templates.txt"), "Landschaft")


def pixelsprung(target):
    # A level in 2D: the camera sees ~22 m high. Sections from left to right: (number of columns, ground height in
    # blocks). At both ends a wooded hill closes the world: a first step of 4 blocks (8 m, higher than the double
    # jump reaches) with ivy hanging over its ledge, then two terraces with trees, low enough to be seen - the camera
    # stops at the outermost blocks (game/FlatView levelBounds), so there is no empty space beside the world
    hill = [8, 8, 8, 8, 7, 7, 7, 7, 6, 6, 6, 6]
    level = Level([(1, h) for h in hill] + [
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
    ] + [(1, h) for h in reversed(hill)], first=-36 - len(hill))
    add, top = level.add, level.top
    level.blocks(top_layers=1, walls=False)  # (one layer of grass: the stone below reads as a clear second color)
    # Floating platforms above the wide pit (columns -6 to 1), level with the landing before it (top edge 8 m)
    for i in (-5, -4, -1, 0):
        add("block.stone", x_of(i), 3 * BLOCK, name="Plattform")
    dress(level)

    add("spawn", x_of(-34), top(-34), yaw=90, name="Start")
    add("model.crystal", x_of(31), top(31), name="Zielkristall")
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
        add("loose.crate", i * BLOCK + 1, top(i) + height, name="Feste Kiste", picture="kiste_fest.png")
    for i, height in ((33, 0), (34, 0), (33.5, 0.8)):
        add("loose.crate", i * BLOCK + 1, top(int(i)) + height, name="Deko-Kiste", picture="kiste_deko.png")
    level.contact.update({"Feste Kiste": "fixed", "Deko-Kiste": "ghost"})

    level.write("Pixelsprung", target, 17.6, 1987, flat=True)


# --- The look of "Pixelsprung": pictures of the project (tools/pixel_art.py, its folder "images") on the blocks, and
# decorations - shapes without collision that only show a picture. Four stretches: a meadow at the start, a forest,
# ruins around the wall, a meadow with crystals at the goal. The collision of the level stays as it is.
IMAGES = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "assets", "projects", "pixelsprung", "images")


def picture_size(file):
    """Width and height of a PNG of the project in m (8 pixels are 1 m)."""
    with open(os.path.join(IMAGES, file), "rb") as f:
        width, height = struct.unpack(">II", f.read(24)[16:24])
    return width / 8, height / 8


def variant(name, count, i, step):
    """One of the variants of a tile (NAME.png, NAME_2.png ...), mixed by the place - no pattern every 2 m."""
    k = (i * 7 + step * 3 + (i * i) % 5) % count
    return name + ("" if k == 0 else f"_{k + 1}") + ".png"


def theme(i):
    return "wiese" if i < -14 else "wald" if i < 10 else "ruine" if i < 25 else "wiese"


def dress(level):
    entities = level.entities
    level.entities = []
    heights = {level.column(n): h for n, h in enumerate(level.ground)}
    for asset, x, y, z, yaw, scale, seed, name, floating, extra in entities:
        if not asset.startswith("block."):
            level.entities.append((asset, x, y, z, yaw, scale, seed, name, floating, extra))
            continue
        i = int((x - BLOCK / 2) // BLOCK)
        step = round(y / BLOCK)
        look = theme(i)
        if name == "Wand":
            file = "mauer.png"
        elif name == "Plattform":
            file = "schwebestein.png"
        elif step == heights.get(i, 0) - 1:  # the top: grass or moss, wrapping down where the ground falls away
            left, right = heights.get(i - 1, 99) < heights[i], heights.get(i + 1, 99) < heights[i]
            file = look + "_links.png" if left else look + "_rechts.png" if right else variant(look, 2, i, step)
        elif step == 0:  # (repeated down into the depth)
            file = variant("mauerwerk", 2, i, step) if look == "ruine" else variant("fels", 3, i, step)
        else:
            file = variant("mauerwerk", 2, i, step) if look == "ruine" else variant("erde", 3, i, step)
        level.entities.append((asset, x, y, z, yaw, scale, seed, name, floating, dict(extra, picture=file)))

    # What glows: the lanterns of the ruins (lamplight) and the crystals at the goal
    GLOW = {"laterne.png": (8, "FFD890"), "kristalle.png": (3.5, "70F0E0")}

    def decor(file, x, at=None):
        width, height = picture_size(file)
        i = int(x // BLOCK)
        assert at is not None or level.top(i) > 0, f"{file} at x {x} would stand in a pit"
        extra = {"glow": GLOW[file]} if file in GLOW else {}
        level.add("shape.box", x, level.top(i) if at is None else at, name="Deko", picture=file,
                  box=(width, height, 1), ghost=True, **extra)
    # (x in m; on the ground of the column there)
    for file, x in (("birke.png", -69), ("blumen.png", -66.5), ("wegweiser.png", -64), ("zaun.png", -60.5),
                    ("grasbuschel.png", -57.3), ("blumen.png", -51), ("birke.png", -41), ("grasbuschel.png", -39),
                    ("busch.png", -36), ("kiefer.png", -28),
                    # forest
                    ("farn.png", -20.5), ("eiche.png", -17), ("pilze.png", -14.8), ("kiefer.png", -13.5),
                    ("kiefer.png", 5.5), ("eiche.png", 8.5), ("pilze.png", 13), ("farn.png", 15.5),
                    ("felsbrocken.png", 17.3),
                    # ruins
                    ("saeule.png", 21.5), ("laterne.png", 27.5), ("saeule.png", 40.5), ("grasbuschel.png", 42.3),
                    ("laterne.png", 49), ("felsbrocken.png", 52.5),
                    # the goal
                    ("kristalle.png", 59.5), ("blumen.png", 61.5), ("kristalle.png", 65.5), ("busch.png", 70),
                    # the hills at the ends of the world
                    ("birke.png", -94.5), ("kiefer.png", -91), ("eiche.png", -86), ("kiefer.png", -82.5),
                    ("farn.png", -78.8), ("busch.png", -76), ("grasbuschel.png", -73),
                    ("grasbuschel.png", 73), ("busch.png", 76), ("farn.png", 78.8), ("kiefer.png", 82.5),
                    ("eiche.png", 86), ("kiefer.png", 91), ("birke.png", 94.5)):
        decor(file, x)
    # Ivy over the ledges of the hills (hanging from the top of the first step down its face)
    for x, length in ((-73, 40), (-75.2, 28), (73, 40), (75.2, 28)):
        file = "ranken.png" if length == 40 else "ranken_kurz.png"
        top = level.top(int(x // BLOCK))
        level.add("shape.box", x, top - length / 8, name="Deko", picture=file, box=(2, length / 8, 1), ghost=True)
    # Roots under the floating stones (hanging from their bottom edge): what holds them up
    for k, (asset, x, y, z, yaw, scale, seed, name, floating, extra) in enumerate(list(level.entities)):
        if name == "Plattform":
            file = "wurzeln.png" if k % 2 == 0 else "wurzeln_2.png"
            length = picture_size(file)[1]  # (m)
            level.add("shape.box", x, y - length, name="Deko", picture=file, box=(2, length, 1), ghost=True)
    level.backdrops = ["berge.png", "wald_fern.png", "huegel.png"]


# --- The second level of "Pixelsprung": no blocks, a ground of pixels (world/PixelGround.h, lines "ground",
# "material", "groundrow" of the scene) - hills with slopes, caves inside them, chasms down to the abyss. 8 pixels are
# 1 m like the pictures. Figures walk up and down its slopes, and the ground can be dug away (it is one mask of
# materials, not a grid of blocks). Everything of it can be painted by hand in the editor too.
PX = 8  # pixels per m


class Ground:
    """A mask of materials, row 0 at the top (0 = air). left / bottom in m."""
    def __init__(self, left, bottom, width_m, height_m):
        self.left, self.bottom = left, bottom
        self.w, self.h = int(width_m * PX), int(height_m * PX)
        self.cells = [bytearray(self.w) for _ in range(self.h)]
        self.materials = []  # (fill picture, top picture or None, hard: cannot be dug, hits: blows to dig it)

    def col(self, x):
        return int((x - self.left) * PX)

    def row(self, y):  # the row whose pixels lie at height y (m)
        return self.h - 1 - int((y - self.bottom) * PX)

    def x_of(self, c):
        return self.left + (c + 0.5) / PX

    def y_of(self, r):
        return self.bottom + (self.h - r - 0.5) / PX

    def solid(self, c, r):
        return 0 <= c < self.w and 0 <= r < self.h and self.cells[r][c] != 0

    def surface(self, x, below=1e9):
        """The height (m) of the top of the first solid pixel under the height below at x (None: nothing)."""
        c = self.col(x)
        for r in range(max(0, self.row(below) if below < 1e8 else 0), self.h):
            if self.solid(c, r):
                return self.bottom + (self.h - r) / PX
        return None

    def stand(self, x, below=1e9, half=0.3):
        """Where something of a width stands: the lowest surface under its foot (no part of it hangs in the air)."""
        tops = [self.surface(x + d, below) for d in (-half, 0, half)]
        return min(t for t in tops if t is not None)

    def carve(self, x, y, r):
        for row in range(max(0, self.row(y + r)), min(self.h, self.row(y - r) + 1)):
            for c in range(max(0, self.col(x - r)), min(self.w, self.col(x + r) + 1)):
                if (self.x_of(c) - x) ** 2 + (self.y_of(row) - y) ** 2 <= r * r:
                    self.cells[row][c] = 0

    def tunnel(self, points, r):
        """A passage along a line of points (m), r its half height: carved as circles a pixel apart."""
        for (x0, y0), (x1, y1) in zip(points, points[1:]):
            steps = max(1, int(math.hypot(x1 - x0, y1 - y0) * PX))
            for k in range(steps + 1):
                t = k / steps
                self.carve(x0 + (x1 - x0) * t, y0 + (y1 - y0) * t, r)

    def lines(self):
        out = [f"ground {self.left:g} {self.bottom:g} {self.w} {self.h}"]
        for fill, top, hard, hits in self.materials:
            out.append(f"material {fill}")
            if top:
                out.append(f"materialtop {top}")
            if hard:
                out.append("materialhard")
            if hits > 1:
                out.append(f"materialhits {hits}")
        for row in self.cells:
            end = len(row)
            while end > 0 and row[end - 1] == 0:
                end -= 1
            parts, c = [], 0
            while c < end:
                n = 1
                while c + n < end and row[c + n] == row[c]:
                    n += 1
                parts.append(f"{n} {row[c]}")
                c += n
            out.append("groundrow" + ("" if not parts else " " + " ".join(parts)))
        return out


def smooth(points, x):
    """The height of a profile of points (x, height) at x: cosine between neighbours (round hills, no corners)."""
    for (x0, h0), (x1, h1) in zip(points, points[1:]):
        if x0 <= x <= x1:
            if x1 - x0 < 1e-6:
                return h1
            t = (1 - math.cos(math.pi * (x - x0) / (x1 - x0))) / 2
            return h0 + (h1 - h0) * t
    return points[-1][1]


def wobble(x, seed):
    """A little unevenness of a surface (m): two soft waves, so slopes are not perfectly smooth."""
    return 0.25 * math.sin(x * 0.9 + seed) + 0.15 * math.sin(x * 2.3 + seed * 1.7)


def pixelsprung_caves(target):
    # The surface from left to right (x m, height m). Steep cliffs close the world at both ends (higher than the
    # double jump: the camera stops at the ends of the ground, there is no empty space beside it); chasms are where
    # the ground is missing down to the abyss (Character.rune: whoever falls below 1.5 m is defeated)
    profile = [(-104, 44), (-96, 44), (-93, 14), (-78, 14), (-70, 19.5), (-61, 15), (-48, 15), (-40, 23),
               (-31, 16), (-15, 16), (-9, 11), (-2, 16), (6, 16), (6, 19.9),  # (a straight step of 3.9 m: only the double jump of the spring)
               (30, 18), (35, 21), (41, 17.5),
               (47, 19), (60, 15), (80, 15), (83, 44), (104, 44)]
    chasms = [(-60.5, -57), (13.5, 17), (52.5, 56)]  # (from, to) in m: 3.5 m, a jump goes a good 5 m
    ground = Ground(-104, 0, 208, 48)  # (from y = 0 like the blocks of the first level: below it the abyss)
    # (the bottom 2 m are bedrock that cannot be dug - above the abyss line of 1.5 m: a shaft dug down stops above
    # the depth, a figure that comes
    # back at the start does not fall through its own hole again and again)
    # (stone takes two blows: the first cracks it, the look shows the cracks)
    ground.materials = [("rasen.png", "halme.png", False, 1), ("erde.png", None, False, 1), ("fels.png", None, False, 2),
                        ("grundfels.png", None, True, 1)]
    GRASS, EARTH, STONE, BEDROCK = 1, 2, 3, 4
    for c in range(ground.w):
        x = ground.x_of(c)
        if any(a <= x < b for a, b in chasms):
            continue
        top = smooth(profile, x) + (wobble(x, 3) if abs(x) < 90 else 0)  # (the cliffs at the ends stay straight)
        earth = 3.0 + 1.2 * math.sin(x * 0.31) + 0.6 * math.sin(x * 0.77 + 1)  # (m of earth over the rock)
        for r in range(max(0, ground.row(top)), ground.h):
            depth = top - ground.y_of(r)
            ground.cells[r][c] = EARTH if depth < earth else STONE if ground.y_of(r) > 2.0 + 0.25 * math.sin(x * 1.3) else BEDROCK
    # Caves: a passage through the hill at x -40 (both its mouths at the foot of the hill), a large cave under the
    # middle with a slanting way down and one up again, small hollows deep in the rock
    ground.tunnel([(-49.5, 16.4), (-44, 17.2), (-40, 17.6), (-35, 17.0), (-31.5, 17.3)], 1.3)
    ground.tunnel([(21, 19.5), (23.5, 15.5), (26, 12.5), (30, 11.0)], 1.3)
    cave = lambda x: 10.4 + 0.8 * math.sin(x * 0.7)  # (the middle of the large cave at x, m)
    for x in range(26, 45):
        ground.carve(x, cave(x), 1.9 + 0.5 * math.sin(x * 0.45))
    ground.tunnel([(44, 11.0), (46.5, 14.0), (48.5, 17.5), (50, 19.5)], 1.3)
    for x, y, r in ((-80, 6, 1.2), (-66, 8, 0.9), (-20, 6.5, 1.4), (-8, 4.5, 1.0), (66, 7, 1.3), (73, 9.5, 0.8)):
        ground.carve(x, y, r)
    # Grass: the first three pixels of a column from the sky down (a cave's floor stays bare soil and rock)
    for c in range(ground.w):
        for r in range(ground.h):
            if ground.cells[r][c]:
                for k in range(3):
                    if r + k < ground.h and ground.cells[r + k][c]:
                        ground.cells[r + k][c] = GRASS
                break

    level = Level([], first=0)
    add = level.add
    stand = ground.stand
    level.lines = ground.lines()
    add("spawn", -86, stand(-86), yaw=90, name="Start")
    for x in (-22, 25, 66):
        add("enemy", x, stand(x), yaw=-90, name="Schleimling")
    level.templates["Schleimling"] = "Schleimling"
    add("enemy", 36, stand(36, below=cave(36)), yaw=-90, name="Schleimling")  # (in the large cave)
    add("pickup.spring", 3, stand(3), name="Sprungfeder")  # right in front of the step
    add("model.crystal", 74, stand(74), name="Zielkristall")
    add("volume", 74, stand(74), name="Ziel")
    level.boxes["Ziel"] = (4, 6, 4)

    GLOW = {"laterne.png": (8, "FFD890"), "kristalle.png": (3.5, "70F0E0")}

    def decor(file, x, below=1e9):
        width, height = picture_size(file)
        extra = {"glow": GLOW[file]} if file in GLOW else {}
        add("shape.box", x, stand(x, below, min(width / 2, 0.5)), name="Deko", picture=file, box=(width, height, 1),
            ghost=True, **extra)
    for file, x in (("birke.png", -89), ("grasbuschel.png", -83), ("busch.png", -80), ("kiefer.png", -74),
                    ("eiche.png", -66), ("blumen.png", -63), ("farn.png", -52), ("kiefer.png", -44),
                    ("eiche.png", -37), ("grasbuschel.png", -27), ("busch.png", -18), ("felsbrocken.png", -9),
                    ("farn.png", -5), ("birke.png", 9), ("blumen.png", 11.5), ("kiefer.png", 28), ("eiche.png", 39),
                    ("busch.png", 44), ("grasbuschel.png", 58.5), ("birke.png", 62), ("kristalle.png", 71.5),
                    ("blumen.png", 77), ("kristalle.png", 78.5), ("kiefer.png", 87), ("eiche.png", 95)):
        decor(file, x)
    # In the caves: lanterns, mushrooms, crystals (on the floor of the cave: below its roof)
    for file, x in (("laterne.png", -40), ("pilze.png", -45)):
        decor(file, x, below=17.5)
    for file, x in (("laterne.png", 31), ("pilze.png", 34), ("kristalle.png", 39), ("laterne.png", 42)):
        decor(file, x, below=cave(x))
    level.backdrops = ["berge.png", "wald_fern.png", "huegel.png"]
    level.write("Pixelsprung Höhlen", target, 15.0, 2024, flat=True)


LEVELS = {"sprunglauf": sprunglauf, "pixelsprung": pixelsprung, "pixelsprung_hoehlen": pixelsprung_caves}
which = sys.argv[1] if len(sys.argv) > 1 else "all"
for key, build in LEVELS.items():
    if which in ("all", key):
        build(sys.argv[2] if len(sys.argv) > 2 and which != "all" else f"assets/scenes/{key}/scene.txt")
