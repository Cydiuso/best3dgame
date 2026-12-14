"""Draws the pixel pictures of the example "Pixelsprung" into assets/projects/pixelsprung/images (PNG files of the
project, as a user would paint them: the map names them per object, "Picture in 2D" in the editor). Usage:
python tools/pixel_art.py [TARGET_FOLDER]. Rebuild afterwards (a built-in example's images are embedded).

8 pixels are 1 m: a block of the map (2 m) is a tile of 16 x 16. A tile of a top layer is a little higher (its grass or
moss reaches above the block, the collision stays the block). Decorations stand on their bottom middle. A backdrop is a
strip that repeats to the sides; the map draws up to three of them, far to near (Scene::backdrops).

Look (CLAUDE.md, art design): painted rather than real - light from the upper left in warm gold, shadows blue-green,
outlines one shade darker than the colour they hold, no pure black, no neon. Everything is drawn from a fixed seed, so
the pictures come out the same every time.
"""
import math
import os
import random
import struct
import sys
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
TARGET = sys.argv[1] if len(sys.argv) > 1 else os.path.join(HERE, "..", "assets", "projects", "pixelsprung", "images")
BACKDROPS = ("berge.png", "wald_fern.png", "huegel.png")  # pictures behind the level: not lit, no normal map


# ----------------------------------------------------------------------------------------------------------- basics
PALETTE = []  # every colour the pictures of the level are painted with (not the backdrops: they have their own)


def hex_rgb(text, keep=True):
    text = text.lstrip("#")
    color = tuple(int(text[i:i + 2], 16) for i in (0, 2, 4))
    if keep and color not in PALETTE:
        PALETTE.append(color)
    return color


def near(color):
    """The colour of the palette nearest to this one: what is mixed (a rim, a shadow) must not add a near-twin of a
    colour that is there already - few distinct colours tie the pictures together."""
    return min(PALETTE, key=lambda c: sum((a - b) ** 2 for a, b in zip(c, color)))


def mix(a, b, t):
    return tuple(round(x + (y - x) * t) for x, y in zip(a, b))


def ramp(*colors):
    """A list of colours from dark to light (the shades a material is painted with)."""
    return [hex_rgb(c) for c in colors]


def hash2(x, y, seed):
    n = (x * 374761393 + y * 668265263 + seed * 2147483647) & 0xFFFFFFFF
    n = ((n ^ (n >> 13)) * 1274126177) & 0xFFFFFFFF
    return ((n ^ (n >> 16)) & 0xFFFF) / 65535.0


def noise(x, y, seed, period=None):
    """Smooth value noise 0..1 at x, y (cells of 1); with period it repeats every period cells (a tile that tiles)."""
    x0, y0 = math.floor(x), math.floor(y)
    fx, fy = x - x0, y - y0
    fx, fy = fx * fx * (3 - 2 * fx), fy * fy * (3 - 2 * fy)

    def corner(cx, cy):
        if period:
            cx, cy = cx % period[0], cy % period[1]
        return hash2(cx, cy, seed)
    top = corner(x0, y0) + (corner(x0 + 1, y0) - corner(x0, y0)) * fx
    bottom = corner(x0, y0 + 1) + (corner(x0 + 1, y0 + 1) - corner(x0, y0 + 1)) * fx
    return top + (bottom - top) * fy


class Picture:
    def __init__(self, width, height):
        self.w, self.h = width, height
        self.px = [[None] * width for _ in range(height)]  # None = transparent, else (r, g, b)
        # What a drawing knows of its form (normal_map uses it instead of guessing from brightness): a height 0..1 per
        # pixel, or a whole normal (x right, y up, z out) for flat facets
        self.height = {}
        self.normal = {}

    def set(self, x, y, color):
        if 0 <= x < self.w and 0 <= y < self.h and color is not None:
            self.px[y][x] = tuple(color)

    def rise(self, x, y, height):
        if 0 <= x < self.w and 0 <= y < self.h:
            self.height[(x, y)] = height

    def face(self, x, y, normal):
        if 0 <= x < self.w and 0 <= y < self.h:
            length = math.sqrt(sum(v * v for v in normal))
            self.normal[(x, y)] = tuple(v / length for v in normal)

    def tidy(self, wrap=False):
        """Removes orphan pixels: one with no neighbour (left, right, up, down) of its colour takes the colour most of
        its neighbours have - single specks read as noise (with wrap the picture is a tile: it continues itself)."""
        changes = []
        for y in range(self.h):
            for x in range(self.w):
                c = self.px[y][x]
                if c is None:
                    continue
                around = []
                for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                    nx, ny = x + dx, y + dy
                    if wrap:
                        nx, ny = nx % self.w, ny % self.h
                    elif not (0 <= nx < self.w and 0 <= ny < self.h):
                        continue
                    around.append(self.px[ny][nx])
                if len(around) < 4 or None in around or c in around:
                    continue
                best = max(set(around), key=around.count)
                if around.count(best) >= 2:
                    changes.append((x, y, best))
        for x, y, c in changes:
            self.px[y][x] = c

    def get(self, x, y):
        return self.px[y][x] if 0 <= x < self.w and 0 <= y < self.h else None

    def outline(self, darker=0.45, shadow=(26, 40, 46)):
        """A rim one shade darker around what is drawn (only where it borders transparency)."""
        rim = []
        inside = lambda x, y: 0 <= x < self.w and 0 <= y < self.h
        for y in range(self.h):
            for x in range(self.w):
                if self.px[y][x] is not None and any(inside(x + dx, y + dy) and self.px[y + dy][x + dx] is None
                                                     for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1))):
                    rim.append((x, y))
        for x, y in rim:
            self.px[y][x] = near(mix(self.px[y][x], shadow, darker))

    def save(self, name):
        rows = b""
        for row in self.px:
            rows += b"\0" + b"".join(bytes((*c, 255)) if c else b"\0\0\0\0" for c in row)

        def chunk(kind, data):
            return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)
        png = (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", self.w, self.h, 8, 6, 0, 0, 0)) +
               chunk(b"IDAT", zlib.compress(rows, 9)) + chunk(b"IEND", b""))
        with open(os.path.join(TARGET, name), "wb") as f:
            f.write(png)
        return len(png)


def normal_map(pic, strength=2.2):
    """The normal map of a picture (NAME_n.png beside NAME.png; game/FlatView lights a map in 2D with it): a height
    from how bright a pixel is and how far it lies inside its body (bodies are round at their silhouette, tiles have
    none - the border of the picture continues itself, so tiles stay seamless), normals from its slopes. x right, y up,
    z towards the viewer, each as 0..255; transparent where the picture is."""
    w, h = pic.w, pic.h
    lum = {}
    for y in range(h):
        for x in range(w):
            c = pic.px[y][x]
            if c is not None:
                lum[(x, y)] = (0.299 * c[0] + 0.587 * c[1] + 0.114 * c[2]) / 255.0
    if not lum:
        return Picture(w, h)
    low, high = min(lum.values()), max(lum.values())
    clamp = lambda x, y: (min(max(x, 0), w - 1), min(max(y, 0), h - 1))
    # Distance into the body (in pixels, up to 3): rings around what is transparent inside the picture
    inside = {}
    for (x, y) in lum:
        d = 3
        for r in range(1, 4):
            if any(pic.px[cy][cx] is None for cx, cy in (clamp(x + dx, y + dy) for dx in range(-r, r + 1)
                                                          for dy in range(-r, r + 1) if max(abs(dx), abs(dy)) == r)):
                d = r - 1
                break
        inside[(x, y)] = d
    height = {}
    for p, l in lum.items():
        if p in pic.height:  # (the drawing knows its form)
            height[p] = pic.height[p]
            continue
        body = math.sqrt(inside[p] / 3.0)  # (round: steep at the rim, flat inside)
        height[p] = 0.55 * body + 0.45 * ((l - low) / max(high - low, 1e-6))
    at = lambda x, y: height.get(clamp(x, y), 0.0)
    out = Picture(w, h)
    for (x, y) in lum:
        if (x, y) in pic.normal:  # (a flat facet)
            out.set(x, y, tuple(int(round((v * 0.5 + 0.5) * 255)) for v in pic.normal[(x, y)]))
            continue
        dx = (at(x + 1, y) - at(x - 1, y)) * 0.5
        dy = (at(x, y - 1) - at(x, y + 1)) * 0.5  # (rows go down, y of the normal up)
        n = (-dx * strength, -dy * strength, 1.0)
        length = math.sqrt(sum(v * v for v in n))
        out.set(x, y, tuple(int(round((v / length * 0.5 + 0.5) * 255)) for v in n))
    return out


def shade(colors, value, x, y):
    """The colour of a ramp at the shade value 0..len-1, rounded to the nearest shade (never dithered: at the size a
    picture pixel has on the screen a pattern reads as grain)."""
    return colors[max(0, min(len(colors) - 1, int(round(value))))]


def tone(colors, step):
    """One shade of a ramp by its number (clamped)."""
    return colors[max(0, min(len(colors) - 1, int(step)))]


# ------------------------------------------------------------------------------------------------------- materials
# (Hue-shifted: the dark shades lean to violet / blue-green, the light ones to warm yellow - pixel-art skill)
# One ramp of greens and one of greys for all of the level: a material is a stretch of it, so neighbours share colours
GREEN = ramp("#12302C", "#1B4432", "#275C38", "#38763C", "#4E9040", "#6CAA46", "#90C452", "#B4D866")
GREY = ramp("#22233A", "#32374C", "#464F60", "#5E6A70", "#7C8784", "#A0A898", "#BCC0AC")
DIRT = ramp("#2B1C27", "#45282B", "#5F3A2E", "#7B5034", "#966B40")
WOOD = ramp("#3A2214", "#52321C", "#6C4426", "#885A32", "#A87642")
ROCK = GREY[:6]
STONE = GREY[1:]
IRON = GREY[:4]
GRASS = GREEN[2:]
FOREST = GREEN[1:7]
MOSS = GREEN[1:6]
LEAVES = GREEN[1:7]
PINE = GREEN[:5]
FERN = GREEN[2:7]
ROOT = WOOD[:4]
BIRCH = [GREY[3], GREY[5]] + ramp("#D4CEC0", "#E2DCCC")
CRYSTAL = ramp("#1E3C6E", "#2E5C9C", "#4686C8", "#6EB4E6", "#A8DCF6", "#E2F6FF")
CAP = ramp("#6A1E22", "#94302C", "#C04838", "#DC6A50")                 # a mushroom's cap, berries
FLOWER = [hex_rgb("#E8C858"), CAP[3], hex_rgb("#B890E0"), BIRCH[3], hex_rgb("#F8C870")]  # four blossoms, their centre
LAMP = [hex_rgb("#F0A040"), FLOWER[4], hex_rgb("#FFE6A0")]                           # a lantern's glass (it glows: Level glow)
SHADOW = GREEN[0]  # blue-green: what shadows lean to


TILE = 16


def wrapped(a, b, period):
    """The signed shortest distance from b to a on a circle of period (tiles continue themselves)."""
    d = (a - b) % period
    return d - period if d > period / 2 else d


def stones(pic, colors, seed, top=0, count=6, light=2.0):
    """Rock of chiseled stones that tiles (in x and y): each stone a flat shade, its upper left rim one lighter, its
    lower right rim one darker, dark cracks between the stones; a facet normal per rim."""
    rng = random.Random(seed)
    w, h = pic.w, pic.h - top
    points = [(rng.uniform(0, w), rng.uniform(0, h), light + rng.choice((-0.6, 0, 0, 0.5))) for _ in range(count)]
    for y in range(h):
        for x in range(w):
            near = sorted((math.hypot(wrapped(x + 0.5, px, w), wrapped(y + 0.5, py, h)), i)
                          for i, (px, py, _) in enumerate(points))
            (d1, i), (d2, _) = near[0], near[1]
            px, py, base = points[i]
            ox, oy = wrapped(x + 0.5, px, w), wrapped(y + 0.5, py, h)
            gap = d2 - d1
            if gap < 0.9:  # a crack between two stones
                pic.set(x, top + y, tone(colors, 0 if base < light + 0.4 else 1))
                pic.rise(x, top + y, 0.1)
                continue
            if gap < 2.3:  # the rim of the stone: lit up left, dark down right
                facing = -(ox * 0.6 + oy * 0.8) / max(d1, 0.01)
                step = base + (1 if facing > 0.2 else -1 if facing < -0.3 else 0)
                pic.set(x, top + y, tone(colors, round(step)))
                pic.face(x, top + y, (ox / max(d1, 0.01) * 0.7, -oy / max(d1, 0.01) * 0.7, 1.0))
                continue
            pic.set(x, top + y, tone(colors, round(base)))
            pic.face(x, top + y, (0.0, 0.0, 1.0))


def pebble(pic, x, y, width, height, colors, top=0):
    """A small stone in soil: one cluster with a lit top left and a dark bottom right, a shadow under it."""
    for dy in range(height):
        for dx in range(width):
            corner = (dx in (0, width - 1)) and (dy in (0, height - 1)) and width > 2
            if corner:
                continue
            step = 3 if dx + dy == (1 if width > 2 else 0) else 1 if dx == width - 1 or dy == height - 1 else 2
            px, py = (x + dx) % pic.w, y + dy
            if py >= top:
                pic.set(px, py, tone(colors, step))
                pic.rise(px, py, 0.75 if step != 1 else 0.6)
    for dx in range(1, width):
        px, py = (x + dx) % pic.w, y + height
        if top <= py < pic.h:
            pic.set(px, py, tone(DIRT, 0))
            pic.rise(px, py, 0.2)


def soil(pic, colors, seed, top=0, pebbles=3):
    """Soil that tiles (in x and y): two shades lying in soft patches (no noise), a few pebbles and dark specks."""
    rng = random.Random(seed)
    w, h = pic.w, pic.h - top
    for y in range(h):
        for x in range(w):
            n = noise(x / 4.0, y / 4.0, seed, (w // 4, h // 4)) * 0.75 + noise(x / 2.0, y / 2.0, seed + 1, (w // 2, h // 2)) * 0.25
            step = 2 if n > 0.58 else 1 if n > 0.2 else 0  # (light patches, the soil, dark hollows)
            pic.set(x, top + y, tone(colors, step))
            pic.rise(x, top + y, 0.3 + 0.1 * step)
    pic.tidy(wrap=True)
    for _ in range(pebbles):
        size = rng.choice(((2, 2), (3, 2), (3, 2), (4, 3)))
        pebble(pic, rng.randrange(w), top + rng.randrange(1, h - size[1] - 1), *size, ROCK, top)


def bricks(pic, colors, seed, top=0, rows=(5, 5, 6), moss=0.0, light=2.0):
    """Stone bricks that tile: rows of blocks whose widths add up to the tile, each brick one flat shade with a lit
    upper left rim and a darker lower edge, mortar between, now and then a chipped corner or a crack."""
    rng = random.Random(seed)
    w = pic.w
    y = top
    row = 0
    splits = ((8, 8), (7, 9), (9, 7), (5, 6, 5), (6, 5, 5))
    while y < pic.h:
        height = rows[row % len(rows)]
        widths = rng.choice(splits)
        x = rng.randrange(w)  # (where the row begins: rows are offset against each other)
        for width in widths:
            base = light + rng.choice((-1, 0, 0, 0, 0, 0))  # (a few darker bricks: calm, not a checkerboard)
            chip = rng.random() < 0.2
            crack = rng.random() < 0.2
            for by in range(height):
                for bx in range(width):
                    px, py = (x + bx) % w, y + by
                    if py >= pic.h:
                        continue
                    if bx == width - 1 or by == height - 1:
                        pic.set(px, py, tone(colors, 0))  # mortar
                        pic.rise(px, py, 0.1)
                        continue
                    if chip and bx == 0 and by == 0:
                        pic.set(px, py, tone(colors, 1))
                        pic.rise(px, py, 0.4)
                        continue
                    step = base + (1 if by == 0 or bx == 0 else 0) - (1 if by == height - 2 or bx == width - 2 else 0)
                    if crack and bx == by + 1 and 1 < bx < width - 2:
                        step = 1
                    pic.set(px, py, tone(colors, step))
                    pic.rise(px, py, 0.85 if by == 0 or bx == 0 or by == height - 2 or bx == width - 2 else 1.0)
            x += width
        y += height
        row += 1
    if moss:
        for x in range(w):
            reach = int(noise(x / 4.0, 0, seed + 7, (w // 4, 1)) * 6 * moss)
            for y in range(top, min(pic.h, top + reach)):
                pic.set(x, y, tone(MOSS, 4 if y == top else 3 if y < top + reach - 2 else 2))
                pic.rise(x, y, 1.0)


def grass_cap(pic, colors, seed, rise, depth=5, flowers=0, left_edge=False, right_edge=False):
    """The top of a tile: a band of grass (or moss) over its first rows - lightest at the walkable edge, hanging down
    unevenly with a few drips into the soil -, blades in clumps reaching rise pixels above the block, a dark lip under
    the grass. With an edge the grass wraps down that side (the neighbour there is lower)."""
    rng = random.Random(seed)
    w = pic.w
    top = rise  # the row where the block begins
    n = len(colors)
    bands = []
    for x in range(w):
        band = depth - 1 + int(noise(x / 4.0, 0.5, seed, (w // 4, 1)) * 2.4 + noise(x / 2.0, 0.5, seed + 3, (w // 2, 1)))
        bands.append(band)
    drips = [0] * w
    for x in range(w):
        if hash2(x, 1, seed) < 0.16:
            drips[x] = 2 + int(hash2(x, 2, seed) * 3)
    for x in range(w):  # (a drip tapers: its neighbours hang one less)
        drips[x] = max(drips[x], drips[(x - 1) % w] - 3, drips[(x + 1) % w] - 3, 0)
    for x in range(w):
        band = bands[x] + drips[x]
        wobble = int(noise(x / 2.0, 9.5, seed + 5, (w // 2, 1)) * 2.99)  # (shifts the shades per column: no stripes)
        for y in range(top, top + band):
            r = y - top - wobble
            step = n - 1 if r <= -1 else n - 2 if r < 2 else n - 3 if y < top + bands[x] - 1 else n - 4
            if y >= top + bands[x]:
                step = n - 4 if y < top + bands[x] + drips[x] - 1 else n - 5
            pic.set(x, y, tone(colors, step))
            pic.rise(x, y, 1.0 - 0.06 * (y - top))
        below = top + band
        if below < pic.h:
            c = pic.get(x, below)
            pic.set(x, below, near(mix(c, SHADOW, 0.45)) if c else SHADOW)  # the shadow it casts on the soil
    # blades above the edge of the block, in clumps
    x = 0
    while x < w:
        if hash2(x, 3, seed) < 0.7:
            clump = rng.choice((2, 3, 3, 4))
            for k in range(clump):
                # (the middle of a clump is tallest, its sides lower: a tuft, not teeth)
                height = max(1, round(rise * (1 - abs(k - (clump - 1) / 2) / clump) - rng.random() * 1.2))
                for y in range(top - height, top):
                    pic.set((x + k) % w, y, colors[-1] if y == top - height else colors[-2] if k % 2 else colors[-3])
                    pic.rise((x + k) % w, y, 1.0)
            x += clump + rng.randrange(1, 3)
        else:
            x += 2
    for _ in range(flowers):
        x = rng.randrange(1, w - 1)
        color = rng.choice(FLOWER[:4])
        pic.set(x, top - 2, color)
        pic.set(x, top - 1, colors[2])
    for edge, side in ((left_edge, 0), (right_edge, w - 1)):
        if not edge:
            continue
        step = 1 if side == 0 else -1
        for y in range(top - rise, pic.h):
            reach = 3 if y < top + depth + 2 else (2 if y < top + depth + 6 else 1)
            for k in range(reach):
                x = side + step * k
                if y < top:  # no blades over the edge: round it off
                    pic.px[y][x] = None
                elif y < top + depth + 2:
                    pic.set(x, y, tone(colors, n - 3 - k if k else n - 4))
                elif k == 0:
                    pic.set(x, y, near(mix(pic.get(x, y) or DIRT[1], SHADOW, 0.5)))
        pic.px[top][side] = None  # (a rounded corner)


def top_tile(colors, soil_colors, seed, rise=3, depth=5, flowers=0, edges=(False, False), ruin=False):
    pic = Picture(TILE, TILE + rise)
    if ruin:
        bricks(pic, soil_colors, seed, top=rise)
    else:
        soil(pic, soil_colors, seed, top=rise, pebbles=1)
    grass_cap(pic, colors, seed + 1, rise, depth, flowers, *edges)
    return pic


# ------------------------------------------------------------------------------------------------------ decorations
def blob(pic, cx, cy, rx, ry, colors, seed, rough=0.25, light=(-0.6, -0.8)):
    """A crown of leaves (or a bush): many leaf clumps of three shades each - lit on their own upper left, the whole
    crown lighter at its upper left -, drawn from the lower right forwards so the lit clumps lie on top. The clumps
    give the edge its lumpy outline; no noise."""
    rng = random.Random(seed)
    n = len(colors)
    clumps = []
    count = int(rx * ry / 6) + 4
    while len(clumps) < count:
        u, v = rng.uniform(-1, 1), rng.uniform(-1, 1)
        if u * u + v * v <= 1:
            clumps.append((cx + u * max(rx - 2.5, 1), cy + v * max(ry - 2.5, 1), rng.uniform(2.4, 3.6 + rough * 2)))
    where = lambda c: ((c[0] - cx) / rx * -light[0] + (c[1] - cy) / ry * -light[1])  # -1 lit .. 1 in shadow
    clumps.sort(key=where, reverse=True)
    for c in clumps:
        px, py, r = c
        base = (n - 1) * (0.5 - where(c) * 0.32)  # (the clump's shade by where it sits in the crown)
        for y in range(int(py - r - 1), int(py + r + 2)):
            for x in range(int(px - r - 1), int(px + r + 2)):
                dx, dy = x + 0.5 - px, (y + 0.5 - py) * 1.15
                d = math.hypot(dx, dy)
                if d > r:
                    continue
                facing = (dx * light[0] + dy * light[1]) / r  # 1 = the clump's upper left
                step = base + (1 if facing > 0.3 else -1 if facing < -0.35 else 0)
                pic.set(x, y, tone(colors, round(step)))
                pic.rise(x, y, 0.55 + 0.45 * math.sqrt(max(0.0, 1 - (d / r) ** 2)))


def trunk(pic, cx, bottom, top, width, colors, seed):
    """A trunk: flat shades in strips (lit left, dark right) and short dark marks of bark, a normal per strip."""
    for k in range(width):
        x = cx - width // 2 + k
        u = (k + 0.5) / width * 2 - 1  # -1 left .. 1 right
        step = round((len(colors) - 1) * (0.8 - (k / max(width - 1, 1)) * 0.65))
        for y in range(top, bottom):
            mark = hash2(x, y // 3, seed) < 0.12 and 0 < k < width - 1
            pic.set(x, y, tone(colors, step - 1 if mark else step))
            pic.face(x, y, (u * 0.8, 0.0, 1.0))


def bush():
    pic = Picture(26, 15)
    blob(pic, 8, 9, 7, 5.5, LEAVES, 11)
    blob(pic, 17, 8, 8, 6.5, LEAVES, 12)
    for x, y in ((6, 7), (15, 5), (19, 9), (11, 10)):  # berries: two pixels each (a lit and a dark one)
        pic.set(x, y, CAP[3])
        pic.set(x + 1, y, CAP[2])
        pic.set(x, y + 1, CAP[2])
        pic.set(x + 1, y + 1, CAP[1])
    pic.outline(0.35)
    return pic


def blade(pic, x, height, lean, colors, back=False):
    """A blade of grass from the ground (bottom row) up: two pixels wide at its foot, curving towards lean at its tip."""
    bottom = pic.h - 1
    for k in range(height):
        t = k / max(height - 1, 1)
        bx = x + round(lean * t * t)
        y = bottom - k
        step = (1 if back else 2) + (1 if t > 0.5 else 0) + (1 if t > 0.85 and not back else 0)
        pic.set(bx, y, tone(colors, step))
        if t < 0.7:
            pic.set(bx + 1, y, tone(colors, step - 1))


def blades():
    """What grows over the turf of a ground of pixels (Scene ground, its "materialtop"): blades in clumps standing on
    the bottom row, see-through between them; it tiles in x (the ground repeats it along every surface)."""
    pic = Picture(16, 5)
    rng = random.Random(23)
    x = 0
    while x < pic.w:
        clump = rng.choice((2, 3, 3, 4))
        for k in range(clump):
            height = max(1, round(5 * (1 - abs(k - (clump - 1) / 2) / clump) - rng.random() * 1.5))
            for y in range(pic.h - height, pic.h):
                pic.set((x + k) % pic.w, y, GRASS[-1] if y == pic.h - height else GRASS[-2] if k % 2 else GRASS[-3])
        x += clump + rng.randrange(1, 3)
    return pic


def bedrock():
    """The bedrock at the bottom of a ground of pixels (a material that cannot be dug): few large dark stones, darker
    and calmer than the rock above it, so a player sees where digging stops."""
    pic = Picture(TILE, TILE)
    stones(pic, GREY[:4], 341, count=3, light=1.6)
    return pic


def turf():
    """The turf of a ground of pixels: soil of greens in soft patches that tiles in x and y (its top edge is lit by
    the ground itself, FlatGroundLook)."""
    pic = Picture(TILE, TILE)
    soil(pic, GRASS[:3], 331, pebbles=0)
    return pic


def tuft():
    pic = Picture(16, 12)
    rng = random.Random(21)
    for back in (True, False):  # (the darker blades behind first)
        for x in range(1, 14, 2 if back else 3):
            blade(pic, x + (0 if back else 1), rng.randrange(5, 9 if back else 12), rng.choice((-3, -2, 2, 3)), GRASS, back)
    return pic


def facets(pic, inside, points, colors, light=(-0.55, 0.7, 0.45), crease=0.8):
    """A body of flat facets (a rock, a cut stone): inside(x, y) says what belongs to it, points are (x, y, normal) -
    each pixel takes the facet of its nearest point; a facet is one shade by how much it faces the light (from the
    upper left and the front), a dark crease where two facets meet. The normal map gets the facet normals."""
    for y in range(pic.h):
        for x in range(pic.w):
            if not inside(x, y):
                continue
            near = sorted((math.hypot(x + 0.5 - px, y + 0.5 - py), i) for i, (px, py, _) in enumerate(points))
            (d1, i), (d2, _) = near[0], near[1]
            normal = points[i][2]
            length = math.sqrt(sum(v * v for v in normal))
            normal = tuple(v / length for v in normal)
            lit_by = sum(a * b for a, b in zip(normal, light))
            step = 1 + lit_by * (len(colors) - 1.5)
            if d2 - d1 < crease:
                step -= 1
            pic.set(x, y, tone(colors, round(step)))
            pic.face(x, y, normal)


def boulder():
    pic = Picture(22, 13)
    inside = lambda x, y: ((x + 0.5 - 11) / 10.5) ** 2 + ((y + 0.5 - 13) / 12.5) ** 2 <= 1
    facets(pic, inside, [(6, 5, (-0.7, 0.6, 0.8)), (13, 3, (0.1, 1.0, 0.7)), (18, 8, (0.8, 0.2, 0.7)),
                         (5, 11, (-0.8, -0.1, 0.7)), (12, 10, (0.1, -0.1, 1.0))], ROCK)
    for x in range(3, 12):  # moss on top
        top = next((y for y in range(13) if pic.get(x, y)), None)
        if top is not None and hash2(x, 0, 72) < 0.75:
            pic.set(x, top, MOSS[3])
            if hash2(x, 1, 72) < 0.5:
                pic.set(x, top + 1, MOSS[2])
    pic.outline(0.35)
    return pic


def mushrooms():
    pic = Picture(14, 10)
    for cx, height, r in ((4, 7, 3), (10, 5, 2)):
        for y in range(10 - height, 10):
            pic.set(cx, y, BIRCH[3])
            pic.set(cx + 1, y, BIRCH[1])
        top = 10 - height
        for y in range(top - r, top + 1):
            for x in range(cx - r - 1, cx + r + 3):
                if ((x - cx - 0.5) / (r + 1.5)) ** 2 + ((y - top) / (r + 0.5)) ** 2 <= 1 and y <= top:
                    value = 3.2 - (x - cx + r) * 0.35 - (y - top + r) * 0.2
                    pic.set(x, y, shade(CAP, value, x, y))
        for dx, dy in ((-1, 1 - r), (0, 1 - r), (2, -1), (3, -1)):  # two light spots, two pixels each
            pic.set(cx + dx, top + dy, BIRCH[3])
    pic.outline(0.3)
    return pic


def pine():
    pic = Picture(34, 62)
    trunk(pic, 17, 62, 44, 4, WOOD, 41)
    for layer in range(7):
        top = 2 + layer * 7
        width = 4 + layer * 2.3
        for y in range(top, top + 11):
            t = (y - top) / 10
            half = width * t + 1
            for x in range(int(17 - half), int(17 + half) + 1):
                jag = hash2(x, y, 43 + layer) < 0.2 and abs(x - 17) > half - 1.5
                if jag:
                    continue
                u = (x + 0.5 - 17) / half  # -1 left .. 1 right
                step = 3 if u < -0.25 else 2 if u < 0.45 else 1
                if t > 0.82:  # (the lower edge of the layer: in its own shadow)
                    step -= 1
                if t < 0.25 and u < 0.2:
                    step = 4
                pic.set(x, y, tone(PINE, step))
                pic.face(x, y, (u * 0.6, 0.5 - t * 0.6, 1.0))
    pic.set(17, 1, PINE[3])
    pic.outline(0.4)
    return pic


def birch():
    pic = Picture(30, 56)
    for y in range(26, 56):
        for k in range(3):
            x = 15 + k
            color = BIRCH[3 - k] if hash2(x, y, 61) > 0.12 else BIRCH[0]
            pic.set(x, y, color)
    blob(pic, 15, 18, 11, 14, GREEN[3:], 62, rough=0.35)
    pic.outline(0.4)
    return pic


def fence():
    pic = Picture(34, 15)
    for x in (2, 16, 30):
        for y in range(1, 15):
            pic.set(x, y, WOOD[3])
            pic.set(x + 1, y, WOOD[1])
        pic.set(x, 0, WOOD[4])
    for y in (4, 9):
        for x in range(0, 34):
            pic.set(x, y, shade(WOOD, 3.0 + hash2(x, y, 81), x, y))
            pic.set(x, y + 1, WOOD[1])
    pic.outline(0.3)
    return pic


def signpost():
    pic = Picture(18, 24)
    for y in range(6, 24):
        pic.set(8, y, WOOD[3])
        pic.set(9, y, WOOD[1])
    for y in range(2, 9):
        for x in range(1, 17):
            if x == 16 and y in (2, 8):
                continue
            pic.set(x, y, shade(WOOD, 3.4 - (y - 2) * 0.25 + hash2(x, y, 91) * 0.6, x, y))
    for x in range(4, 13, 2):  # an arrow scratched into it
        pic.set(x, 5, WOOD[0])
    pic.set(12, 4, WOOD[0])
    pic.set(12, 6, WOOD[0])
    pic.outline(0.3)
    return pic


def column():
    pic = Picture(18, 46)
    for y in range(4, 46):
        for x in range(3, 15):
            if y < 9 and hash2(x, 0, 101) * 6 > y - 3:  # broken off at the top
                continue
            flute = (x - 3) // 3  # four flutes, each a flat facet turned a little further from the light
            u = (flute - 1.5) / 2.0
            step = (4, 3, 2, 1)[flute] + (1 if (x - 3) % 3 == 0 and flute < 3 else 0)
            if hash2(x, y // 4, 102) < 0.06 and 0 < y - 9:  # (a chip)
                step -= 1
            pic.set(x, y, tone(STONE, step))
            pic.face(x, y, (u, 0.0, 1.0))
    for x in range(1, 17):  # base: a top lit, a front in two facets
        for y in range(41, 46):
            step = 4 if y == 41 else 3 if x < 9 else 2
            pic.set(x, y, tone(STONE, step))
            pic.face(x, y, (0.0, 0.8, 0.6) if y == 41 else (-0.3 if x < 9 else 0.4, 0.0, 1.0))
    for y in range(14, 40):  # ivy
        x = 4 + int(noise(0, y / 4.0, 103) * 9)
        pic.set(x, y, MOSS[4])
        pic.set(x + 1, y, MOSS[2])
        if y % 4 == 0:
            pic.set(x + 2, y, LEAVES[4])
            pic.set(x + 2, y + 1, LEAVES[3])
    pic.outline(0.35)
    return pic


def crystals():
    pic = Picture(24, 22)
    for cx, height, width in ((7, 14, 5), (13, 20, 6), (19, 11, 4)):
        for y in range(22 - height, 22):
            t = (y - (22 - height)) / height
            half = width / 2 * min(1.0, t * 2.2)
            for x in range(int(cx - half), int(cx + half) + 1):
                value = 4.6 - (x - cx + half) / max(2 * half, 1) * 2.6 - t * 0.8
                pic.set(x, y, shade(CRYSTAL, value, x, y))
    pic.set(12, 4, CRYSTAL[5])
    pic.set(6, 10, CRYSTAL[5])
    pic.outline(0.3, shadow=CRYSTAL[0])
    return pic


def vines(length=40, seed=41):
    """Ivy hanging down from a ledge: strands of several lengths, each a stem two pixels wide with leaves in clusters
    of four beside it (the picture hangs from its top edge) - nothing of it is one pixel thin."""
    pic = Picture(16, length)
    rng = random.Random(seed)
    for x in (1, 5, 9, 13):
        x += rng.choice((0, 0, 1))
        end = rng.randrange(length // 3, length)
        for y in range(end):
            sway = int(round(math.sin(y * 0.3 + x) * 0.8))
            pic.set(x + sway, y, LEAVES[3])
            pic.set(x + sway + 1, y, LEAVES[1])
        for y in range(1, end - 1, 4):  # a leaf every few rows, left and right in turn
            sway = int(round(math.sin(y * 0.3 + x) * 0.8))
            side = -1 if (y // 4 + x) % 2 else 2
            bright = 5 if y < end * 0.5 else 4
            for dx, dy, step in ((0, 0, bright), (0, 1, bright - 1), (side // abs(side), 0, bright - 1),
                                 (side // abs(side), 1, bright - 2)):
                pic.set(x + sway + side + dx, y + dy, tone(LEAVES, step))
    return pic


def roots(length=14, seed=91):
    """Roots hanging under a floating stone (the picture hangs from its top edge): a few strands two pixels wide that
    end in a short tip, swinging a little, with some moss - what holds the stone up reads as alive."""
    pic = Picture(16, length)
    rng = random.Random(seed)
    for x in (2, 6, 10, 13):
        x += rng.choice((-1, 0, 0))
        end = rng.randrange(length // 2, length)
        for y in range(end):
            sway = round(math.sin(y * 0.45 + x * 1.7) * 0.9)
            pic.set(x + sway, y, tone(ROOT, 3 if y < end * 0.5 else 2))
            if y < end - 2:  # (only the last two rows are the tip)
                pic.set(x + sway + 1, y, tone(ROOT, 1))
        if rng.random() < 0.6:
            y = rng.randrange(1, max(2, end // 2))
            pic.set(x, y, MOSS[3])
            pic.set(x + 1, y, MOSS[2])
    return pic


def frond(pic, root, tip, bend, colors, seed):
    """A fern frond: a leaf that curves from root to tip, thick at the root and tapering, its lower edge toothed -
    one solid shape, lit along its upper edge."""
    (x0, y0), (x1, y1) = root, tip
    steps = int(max(abs(x1 - x0), abs(y1 - y0)) * 2) + 1
    for i in range(steps + 1):
        t = i / steps
        x = round(x0 + (x1 - x0) * t)
        y = round(y0 + (y1 - y0) * t - bend * 4 * t * (1 - t))
        thick = 1 + round(3 * (1 - t)) + (1 if x % 2 == 0 and t < 0.85 else 0)
        for k in range(thick):
            pic.set(x, y + k, tone(colors, 4 if k == 0 else 3 if k == 1 else 2))
            pic.rise(x, y + k, 1.0 - 0.2 * k)


def fern():
    pic = Picture(22, 16)
    for root, tip, bend in (((10, 13), (6, 2), 2), ((11, 13), (16, 3), 2), ((10, 13), (1, 8), 3),
                            ((11, 13), (20, 9), 3)):
        frond(pic, root, tip, bend, FERN, 0)
    for y in range(16):  # (nothing below the ground)
        for x in range(22):
            if y > 15:
                pic.px[y][x] = None
    return pic


def flowers():
    """A few flowers: stems two pixels wide, heads of three by three with a centre - no single specks."""
    pic = Picture(18, 10)
    rng = random.Random(31)
    for x, color in ((2, FLOWER[0]), (6, FLOWER[1]), (10, FLOWER[3]), (14, FLOWER[2])):
        height = rng.randrange(4, 8)
        top = 10 - height
        for y in range(top + 1, 10):
            pic.set(x, y, GRASS[3])
            pic.set(x + 1, y, GRASS[1])
        for dx in (-1, 0, 1):
            for dy in (-1, 0, 1):
                if abs(dx) + abs(dy) < 2:
                    pic.set(x + dx, top + dy, color)
        pic.set(x, top, FLOWER[4])
        if height > 5:  # a leaf at the stem
            pic.set(x + 2, top + 3, GRASS[4])
            pic.set(x + 2, top + 4, GRASS[2])
    return pic


def oak():
    pic = Picture(50, 54)
    trunk(pic, 25, 54, 30, 6, WOOD, 51)
    for k, (x, y) in enumerate(((22, 36), (29, 34))):  # branches, two pixels thick
        for i in range(6):
            pic.set(x + (i if k else -i), y - i, WOOD[3])
            pic.set(x + (i if k else -i), y - i + 1, WOOD[1])
    blob(pic, 16, 24, 12, 10, LEAVES, 52)
    blob(pic, 33, 22, 13, 11, LEAVES, 53)
    blob(pic, 25, 13, 13, 11, LEAVES, 54)
    pic.outline(0.4)
    return pic


def lantern():
    pic = Picture(12, 28)
    for y in range(8, 28):
        pic.set(5, y, IRON[0])
        pic.set(6, y, IRON[2])
    for y in range(1, 9):
        for x in range(2, 10):
            edge = x in (2, 9) or y in (1, 8)
            pic.set(x, y, IRON[1] if edge else tone(LAMP, 2 - (y - 2) // 2))  # the glass: three bands of light
    pic.set(5, 0, IRON[1])
    pic.set(6, 0, IRON[1])
    return pic


def crate(kind):
    """The two other kinds of crates of the level (the pushable one is the engine's look, braced crosswise): what
    behaves differently looks different, by its shape and not by its colour alone. "fest": framed in iron with a band
    across - it stands like a block; "deko": loose slats with gaps and a broken corner - nobody can touch it."""
    pic = Picture(8, 8)
    for y in range(8):
        for x in range(8):
            if kind == "fest":
                frame = x in (0, 7) or y in (0, 7)
                corner = (x in (0, 7)) and (y in (0, 7))
                band = y in (3, 4)
                pic.set(x, y, IRON[3] if corner else IRON[1] if frame else IRON[2] if band else WOOD[3 if y < 3 else 2])
            else:
                if (x, y) in ((6, 0), (7, 0), (7, 1)) or y in (2, 5):  # the broken corner, the gaps between the slats
                    continue
                pic.set(x, y, WOOD[1] if x in (0, 7) else WOOD[4 if y in (0, 3, 6) else 3])
    return pic


# -------------------------------------------------------------------------------------------------------- backdrops
# (Not lit and never dithered: a picture pixel is four screen pixels wide, a checkerboard reads as grain. Flat bands of
# a few tones; the farther a layer, the lighter, the paler and the nearer to the sky's colour by day - 5A8CCA above,
# B8D8EA at the horizon -, and the less there is inside it. The engine tints them towards the horizon on top of that)
def wave(x, width, parts):
    """A sum of sines that repeats every width pixels: parts = (periods per width, amplitude, phase)."""
    return sum(a * math.sin(2 * math.pi * (k * x / width) + p) for k, a, p in parts)


def rising(profile, x, reach=4):
    """Whether a silhouette rises to the right at x (its face there looks to the upper left: lit)."""
    return profile(x + reach) > profile(x - reach)


def mountains():
    """Far mountains: two tones - faces towards the light and away from it -, small caps of snow hardly lighter than
    the sky's horizon, a band of haze along their foot."""
    width, height = 320, 120
    lit, dark, haze, snow, snow_dark = (hex_rgb(c, False) for c in ("#93A9CE", "#7F97C2", "#A4B9D8", "#C2D2E6",
                                                                   "#A9BDDB"))

    def profile(x):
        x %= width
        return 62 + wave(x, width, ((1, 18, 0.3), (2, 12, 1.7), (5, 7, 0.2), (11, 3, 2.1))) + \
            max(0, 26 - abs(((x * 3) % width) - width / 2) * 0.35) * 0.6
    pic = Picture(width, height)
    for x in range(width):
        top = height - int(profile(x))
        cap = int((profile(x) - 80) * 0.45) + 1 if profile(x) > 80 else 0
        foot = height - 18 - int(wave(x, width, ((3, 2, 0.9),)))
        for y in range(top, height):
            # (the edge between a lit and a dark face runs down to the right from a peak, not straight down)
            face = rising(profile, x - (y - top) * 0.6)
            if y >= foot:
                color = haze
            elif y < top + cap:
                color = snow if face else snow_dark
            else:
                color = lit if face else dark
            pic.set(x, y, color)
    return pic


def far_forest():
    """A wood in the distance: the tips of pines in one tone with their lit sides a shade lighter, haze at its foot."""
    width, height = 320, 84
    lit, dark, haze = (hex_rgb(c, False) for c in ("#6A979A", "#5A888E", "#7BA6A8"))
    tops = {}
    rng = random.Random(211)
    x = 0
    while x < width:  # a row of pine tips at random heights
        h = rng.randrange(24, 44)
        w = rng.randrange(7, 12)
        for k in range(-w, w + 1):
            tops[(x + k) % width] = max(tops.get((x + k) % width, 0), h - abs(k) * h / (w * 1.6))
        x += rng.randrange(5, 10)

    def profile(x):
        x %= width
        return 20 + max(tops.get(x, 0) - 18, 0) * 0.9 + wave(x, width, ((2, 4, 0.4),))
    pic = Picture(width, height)
    for x in range(width):
        top = height - int(profile(x))
        face = rising(profile, x, 2)
        for y in range(top, height):
            pic.set(x, y, haze if y >= height - 14 else lit if face and y < top + 9 else dark)
    return pic


def near_hills():
    """The hills right behind the level: three tones in bands that follow the ridge, a few firs in two tones. Lighter
    than the solid ground in front, so that stands out."""
    width, height = 320, 64
    colors = [hex_rgb(c, False) for c in ("#3C6E52", "#487E58", "#58905E")]  # dark, middle, the lit ridge

    def profile(x):
        x %= width
        return 28 + wave(x, width, ((1, 7, 1.1), (3, 5, 0.6), (7, 2, 2.4)))
    pic = Picture(width, height)
    for x in range(width):
        top = height - int(profile(x))
        middle = 9 + int(wave(x, width, ((4, 3, 0.5), (9, 1.5, 1.9))))
        for y in range(top, height):
            d = y - top
            pic.set(x, y, colors[2] if d < 3 else colors[1] if d < middle and y < height - 15 else colors[0])
    rng = random.Random(221)
    for _ in range(9):
        cx = rng.randrange(width)
        base = height - int(profile(cx)) + 1
        size = rng.randrange(7, 12)
        for y in range(base - size * 2, base):
            half = (y - (base - size * 2)) / (size * 2) * size * 0.6 + 1
            for x in range(int(cx - half), int(cx + half) + 1):
                pic.set(x % width, y, colors[1] if x < cx else colors[0])
    return pic


# ------------------------------------------------------------------------------------------------------------- all
def all_pictures():
    out = {}
    # Meadow: grass on brown soil, a few flowers in it; edges where the ground falls away
    # (Of a tile that covers much of the level there are variants - NAME.png, NAME_2.png ...: the map mixes them, so
    # the eye finds no pattern repeating every 2 m)
    def variants(name, count, make):
        for k in range(count):
            out[name + ("" if k == 0 else f"_{k + 1}") + ".png"] = make(k)
    for name, edges in (("wiese", (False, False)), ("wiese_links", (True, False)), ("wiese_rechts", (False, True))):
        variants(name, 2 if not any(edges) else 1,
                 lambda k: top_tile(GRASS, DIRT, 301 + 17 * k, flowers=2 + k, edges=edges))
    def dirt(k):
        pic = Picture(TILE, TILE)
        soil(pic, DIRT, 302 + 17 * k, pebbles=k)  # (one tile without: calm areas between busy ones)
        return pic

    def rock(k):
        pic = Picture(TILE, TILE)
        stones(pic, ROCK, 303 + 17 * k, count=(5, 7, 6)[k], light=2.2)
        return pic
    variants("erde", 3, dirt)
    variants("fels", 3, rock)
    # Forest: darker moss on dark soil
    for name, edges in (("wald", (False, False)), ("wald_links", (True, False)), ("wald_rechts", (False, True))):
        variants(name, 2 if not any(edges) else 1,
                 lambda k: top_tile(FOREST, DIRT, 311 + 17 * k, rise=2, depth=4, edges=edges))
    # Ruins: stone bricks with moss on top
    for name, edges in (("ruine", (False, False)), ("ruine_links", (True, False)), ("ruine_rechts", (False, True))):
        variants(name, 2 if not any(edges) else 1,
                 lambda k: top_tile(MOSS, STONE, 321 + 17 * k, rise=2, depth=3, edges=edges, ruin=True))

    def masonry(k):
        pic = Picture(TILE, TILE)
        bricks(pic, STONE, 322 + 17 * k)
        return pic
    variants("mauerwerk", 2, masonry)
    pic = Picture(TILE, TILE)
    bricks(pic, ROCK, 323, rows=(8, 8))
    out["mauer.png"] = pic
    pic = Picture(TILE, TILE + 2)  # a floating stone: bricks with moss hanging over its top
    bricks(pic, STONE, 324, top=2, rows=(7, 9), moss=1.0)
    out["schwebestein.png"] = pic
    # Decorations
    for name, draw in (("busch", bush), ("grasbuschel", tuft), ("blumen", flowers), ("pilze", mushrooms),
                       ("kiefer", pine), ("eiche", oak), ("birke", birch), ("felsbrocken", boulder), ("zaun", fence),
                       ("wegweiser", signpost), ("laterne", lantern), ("saeule", column), ("kristalle", crystals),
                       ("farn", fern), ("ranken", vines), ("ranken_kurz", lambda: vines(28, 43)),
                       ("wurzeln", roots), ("wurzeln_2", lambda: roots(11, 97)),
                       ("kiste_fest", lambda: crate("fest")), ("kiste_deko", lambda: crate("deko")),
                       # the materials of the ground of pixels of the second level (besides erde and fels)
                       ("rasen", turf), ("halme", blades), ("grundfels", bedrock)):
        out[name + ".png"] = draw()
    # Backdrops, far to near (BACKDROPS)
    out["berge.png"] = mountains()
    out["wald_fern.png"] = far_forest()
    out["huegel.png"] = near_hills()
    return out


if __name__ == "__main__":
    os.makedirs(TARGET, exist_ok=True)
    total = count = 0
    for name, pic in all_pictures().items():
        total += pic.save(name)
        count += 1
        if name not in BACKDROPS:  # (backdrops are not lit, only tinted: no normals)
            total += normal_map(pic).save(name[:-4] + "_n.png")
            count += 1
    print(f"{TARGET}: {count} pictures (with the normal maps), {total / 1024:.1f} KB")
