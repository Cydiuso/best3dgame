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
def hex_rgb(text):
    text = text.lstrip("#")
    return tuple(int(text[i:i + 2], 16) for i in (0, 2, 4))


def mix(a, b, t):
    return tuple(round(x + (y - x) * t) for x, y in zip(a, b))


def ramp(*colors):
    """A list of colours from dark to light (the shades a material is painted with)."""
    return [hex_rgb(c) for c in colors]


BAYER = [[0, 8, 2, 10], [12, 4, 14, 6], [3, 11, 1, 9], [15, 7, 13, 5]]  # ordered dithering, 4 x 4


def dither(value, x, y):
    """Rounds a shade value (float) to a whole one, the fraction by the 4 x 4 pattern: soft gradients in pixel art."""
    base = math.floor(value)
    return base + (1 if (value - base) * 16 > BAYER[y % 4][x % 4] + 0.5 else 0)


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

    def set(self, x, y, color):
        if 0 <= x < self.w and 0 <= y < self.h and color is not None:
            self.px[y][x] = tuple(color)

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
            self.px[y][x] = mix(self.px[y][x], shadow, darker)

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
        body = math.sqrt(inside[p] / 3.0)  # (round: steep at the rim, flat inside)
        height[p] = 0.55 * body + 0.45 * ((l - low) / max(high - low, 1e-6))
    at = lambda x, y: height.get(clamp(x, y), 0.0)
    out = Picture(w, h)
    for (x, y) in lum:
        dx = (at(x + 1, y) - at(x - 1, y)) * 0.5
        dy = (at(x, y - 1) - at(x, y + 1)) * 0.5  # (rows go down, y of the normal up)
        n = (-dx * strength, -dy * strength, 1.0)
        length = math.sqrt(sum(v * v for v in n))
        out.set(x, y, tuple(int(round((v / length * 0.5 + 0.5) * 255)) for v in n))
    return out


def shade(colors, value, x, y):
    """The colour of a ramp at the shade value 0..len-1 (dithered between two)."""
    return colors[max(0, min(len(colors) - 1, dither(value, x, y)))]


# ------------------------------------------------------------------------------------------------------- materials
DIRT = ramp("#3A2418", "#4E3020", "#653F28", "#7C5232", "#93683E")
ROCK = ramp("#262A38", "#363C4E", "#4A5266", "#606A80", "#7A869C", "#98A4B6")
STONE = ramp("#2E3140", "#40465A", "#565E74", "#6E788E", "#8A94A8", "#A8B2C2")
GRASS = ramp("#1E4A2E", "#2C6634", "#3E8438", "#5AA23E", "#7CBE48", "#A6D45C")
FOREST = ramp("#16362C", "#1F4A34", "#2A5E3A", "#3A7440", "#4E8C48", "#6AA454")
MOSS = ramp("#1E3A2C", "#2A5034", "#3C6A3A", "#548444", "#70A050")
WOOD = ramp("#3A2214", "#52321C", "#6C4426", "#885A32", "#A87642")
LEAVES = ramp("#163A2E", "#215034", "#2E683A", "#428242", "#5C9C4A", "#80B858")
PINE = ramp("#10302C", "#173E32", "#215238", "#2E6840", "#428048")
BIRCH = ramp("#5E6268", "#A8A49A", "#D4CEC0", "#ECE6D8")
CRYSTAL = ramp("#1E3C6E", "#2E5C9C", "#4686C8", "#6EB4E6", "#A8DCF6", "#E2F6FF")
SHADOW = hex_rgb("#1A2A30")  # blue-green: what shadows lean to


def lit(x, y, w, h):
    """0..1: how much light a spot of a body gets (from the upper left)."""
    return max(0.0, min(1.0, 1.0 - (x / max(w - 1, 1)) * 0.45 - (y / max(h - 1, 1)) * 0.55))


# ----------------------------------------------------------------------------------------------------------- tiles
TILE = 16


def fill_texture(pic, colors, seed, top=0, scale=4.0, pebbles=None, cracks=False, base=0.0):
    """Fills rows top.. with a material that tiles (noise repeats every tile): shades by noise, some pebbles."""
    rng = random.Random(seed)
    period = (round(TILE / scale), round(TILE / scale))
    for y in range(top, pic.h):
        for x in range(pic.w):
            n = noise(x / scale, y / scale, seed, period) * 0.7 + hash2(x, y, seed) * 0.3
            pic.set(x, y, shade(colors, base + n * (len(colors) - 1.6), x, y))
    if pebbles:
        for _ in range(pebbles):
            px, py = rng.randrange(pic.w), rng.randrange(top + 1, pic.h)
            size = rng.choice((1, 1, 2))
            color = rng.choice((ROCK[3], ROCK[2], DIRT[4]))
            for dx in range(size):
                pic.set((px + dx) % pic.w, py, color)
                pic.set((px + dx) % pic.w, py + 1, mix(color, SHADOW, 0.45))
            pic.set(px % pic.w, py - 1, mix(color, (255, 236, 200), 0.3))
    if cracks:
        for _ in range(2):
            x, y = rng.randrange(pic.w), rng.randrange(top, pic.h)
            for _ in range(rng.randrange(3, 7)):
                pic.set(x % pic.w, y, colors[0])
                x += rng.choice((-1, 0, 1))
                y += 1


def bricks(pic, colors, seed, top=0, rows=(5, 5, 6), moss=0.0):
    """Stone bricks: rows of blocks with mortar, each brick shaded by itself (lit upper left edge, dark lower right)."""
    rng = random.Random(seed)
    y = top
    row = 0
    while y < pic.h:
        height = rows[row % len(rows)]
        offset = 0 if row % 2 == 0 else 5
        x = -offset
        while x < pic.w:
            width = rng.choice((7, 8, 9))
            tone = rng.uniform(1.4, 3.2)
            for by in range(height):
                for bx in range(width):
                    px, py = x + bx, y + by
                    if not (0 <= px < pic.w and top <= py < pic.h):
                        continue
                    if bx == width - 1 or by == height - 1:
                        pic.set(px, py, colors[0])  # mortar
                        continue
                    value = tone + (0.9 if by == 0 or bx == 0 else 0) - (0.6 if by == height - 2 else 0)
                    value += (hash2(px, py, seed) - 0.5) * 0.8
                    pic.set(px, py, shade(colors, value, px, py))
            x += width
        y += height
        row += 1
    if moss:
        for x in range(pic.w):
            reach = int(noise(x / 3.0, 0, seed + 7) * 6 * moss)
            for y in range(top, min(pic.h, top + reach)):
                pic.set(x, y, shade(MOSS, 3.4 - (y - top) * 0.6 + hash2(x, y, seed) * 0.8, x, y))


def grass_cap(pic, colors, seed, rise, depth=5, flowers=0, left_edge=False, right_edge=False):
    """The top of a tile: a band of grass (or moss) over its first rows, blades reaching rise pixels above the block,
    a dark lip below it. With an edge the grass wraps down that side (the neighbour there is lower)."""
    rng = random.Random(seed)
    top = rise  # the row where the block begins
    for x in range(pic.w):
        band = depth + int(noise(x / 2.5, 0, seed) * 3)  # how far the grass hangs down at this column
        for y in range(top, top + band):
            value = (len(colors) - 1.2) - (y - top) * 0.75 + (hash2(x, y, seed) - 0.5) * 0.9
            pic.set(x, y, shade(colors, value, x, y))
        pic.set(x, top + band, mix(colors[0], SHADOW, 0.35))  # the shadow it casts on the soil
        # blades above the edge of the block
        if hash2(x, 3, seed) < 0.55:
            height = 1 + int(hash2(x, 9, seed) * rise)
            for y in range(top - height, top):
                pic.set(x, y, colors[-2] if y > top - height else colors[-1])
    for _ in range(flowers):
        x = rng.randrange(1, pic.w - 1)
        color = rng.choice((hex_rgb("#E8C858"), hex_rgb("#D86A5A"), hex_rgb("#C8A0E0"), hex_rgb("#F2EEDC")))
        pic.set(x, top - 2, color)
        pic.set(x, top - 1, colors[2])
    for edge, side in ((left_edge, 0), (right_edge, pic.w - 1)):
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
                    pic.set(x, y, shade(colors, 2.2 - k * 0.6 + hash2(x, y, seed), x, y))
                elif k == 0:
                    pic.set(x, y, mix(pic.get(x, y) or DIRT[1], SHADOW, 0.5))
        pic.px[top][side] = None  # (a rounded corner)


def top_tile(colors, soil, seed, rise=3, depth=5, flowers=0, edges=(False, False), ruin=False):
    pic = Picture(TILE, TILE + rise)
    if ruin:
        bricks(pic, soil, seed, top=rise)
    else:
        fill_texture(pic, soil, seed, top=rise, pebbles=4)
    grass_cap(pic, colors, seed + 1, rise, depth, flowers, *edges)
    return pic


def fill_tile(colors, seed, **kw):
    pic = Picture(TILE, TILE)
    fill_texture(pic, colors, seed, **kw)
    return pic


# ------------------------------------------------------------------------------------------------------ decorations
def blob(pic, cx, cy, rx, ry, colors, seed, rough=0.25, light=(-0.6, -0.8)):
    """A rounded mass (a bush, a crown of leaves): lit from the upper left, edge broken up by noise."""
    for y in range(int(cy - ry - 2), int(cy + ry + 3)):
        for x in range(int(cx - rx - 2), int(cx + rx + 3)):
            dx, dy = (x - cx) / rx, (y - cy) / ry
            d = math.hypot(dx, dy) + (noise(x / 2.0, y / 2.0, seed) - 0.5) * rough * 2
            if d > 1:
                continue
            value = (len(colors) - 1) * (0.55 - (dx * light[0] + dy * light[1]) * 0.35 - d * 0.25)
            value += (hash2(x, y, seed) - 0.5) * 0.9
            pic.set(x, y, shade(colors, value + 0.6, x, y))


def trunk(pic, cx, bottom, top, width, colors, seed):
    for y in range(top, bottom):
        for k in range(width):
            x = cx - width // 2 + k
            value = (len(colors) - 1) * (0.75 - k / max(width - 1, 1) * 0.6) + (hash2(x, y, seed) - 0.5)
            pic.set(x, y, shade(colors, value, x, y))


def bush():
    pic = Picture(26, 15)
    blob(pic, 8, 9, 7, 5.5, LEAVES, 11)
    blob(pic, 17, 8, 8, 6.5, LEAVES, 12)
    for x, y in ((6, 6), (15, 5), (19, 9)):
        pic.set(x, y, hex_rgb("#D86A5A"))  # berries
    pic.outline(0.35)
    return pic


def tuft():
    pic = Picture(14, 9)
    rng = random.Random(21)
    for x in range(1, 13):
        height = rng.randrange(3, 9)
        bend = rng.choice((-1, 0, 1))
        for k in range(height):
            y = 8 - k
            pic.set(x + (bend if k > height * 0.6 else 0), y, shade(GRASS, 1.5 + k / height * 3.2, x, y))
    return pic


def flowers():
    pic = Picture(18, 10)
    rng = random.Random(31)
    for x in range(1, 17, 2):
        height = rng.randrange(3, 8)
        for y in range(10 - height, 10):
            pic.set(x, y, GRASS[2 + (y % 2)])
        color = rng.choice((hex_rgb("#E8C858"), hex_rgb("#D86A5A"), hex_rgb("#B890E0"), hex_rgb("#F2EEDC")))
        top = 10 - height
        for dx, dy in ((0, -1), (-1, 0), (1, 0), (0, 0)):
            pic.set(x + dx, top + dy, color if (dx, dy) != (0, 0) else hex_rgb("#F0D070"))
    return pic


def mushrooms():
    pic = Picture(14, 10)
    for cx, height, r in ((4, 7, 3), (10, 5, 2)):
        for y in range(10 - height, 10):
            pic.set(cx, y, hex_rgb("#E6DCC8"))
            pic.set(cx + 1, y, hex_rgb("#BFB4A0"))
        top = 10 - height
        for y in range(top - r, top + 1):
            for x in range(cx - r - 1, cx + r + 3):
                if ((x - cx - 0.5) / (r + 1.5)) ** 2 + ((y - top) / (r + 0.5)) ** 2 <= 1 and y <= top:
                    value = 3.2 - (x - cx + r) * 0.35 - (y - top + r) * 0.2
                    pic.set(x, y, shade(ramp("#6A1E22", "#94302C", "#C04838", "#DC6A50"), value, x, y))
        pic.set(cx - 1, top - r + 1, hex_rgb("#F2E8D8"))
        pic.set(cx + 2, top - 1, hex_rgb("#F2E8D8"))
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
                value = (len(PINE) - 1) * (0.85 - (x - 17 + half) / (2 * half) * 0.7 - t * 0.2) + hash2(x, y, 44) - 0.5
                pic.set(x, y, shade(PINE, value + 0.3, x, y))
    pic.set(17, 1, PINE[3])
    pic.outline(0.4)
    return pic


def oak():
    pic = Picture(50, 54)
    trunk(pic, 25, 54, 30, 6, WOOD, 51)
    for k, (x, y) in enumerate(((22, 36), (29, 34))):  # roots and branches
        for i in range(6):
            pic.set(x + (i if k else -i), y - i, WOOD[2])
    blob(pic, 16, 24, 12, 10, LEAVES, 52)
    blob(pic, 33, 22, 13, 11, LEAVES, 53)
    blob(pic, 25, 13, 13, 11, LEAVES, 54)
    pic.outline(0.4)
    return pic


def birch():
    pic = Picture(30, 56)
    for y in range(26, 56):
        for k in range(3):
            x = 15 + k
            color = BIRCH[3 - k] if hash2(x, y, 61) > 0.12 else BIRCH[0]
            pic.set(x, y, color)
    blob(pic, 15, 18, 11, 14, ramp("#24503A", "#346A40", "#4C8648", "#6CA452", "#94C062"), 62, rough=0.35)
    pic.outline(0.4)
    return pic


def boulder():
    pic = Picture(22, 13)
    for y in range(13):
        for x in range(22):
            dx, dy = (x - 11) / 10.5, (y - 12) / 11
            if dx * dx + dy * dy > 1 or y > 12:
                continue
            value = 4.2 - (x / 21) * 2.0 - (1 - (12 - y) / 12) * 1.2 + (hash2(x, y, 71) - 0.5)
            pic.set(x, y, shade(ROCK, value, x, y))
    for x in range(3, 12):  # moss on top
        if hash2(x, 0, 72) < 0.7:
            pic.set(x, 13 - int(math.sqrt(max(0, 1 - ((x - 11) / 10.5) ** 2)) * 11) - 1, MOSS[3])
    pic.outline(0.35)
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


def lantern():
    pic = Picture(12, 28)
    for y in range(8, 28):
        pic.set(5, y, ramp("#2A2C34")[0])
        pic.set(6, y, hex_rgb("#4A4E5A"))
    for y in range(1, 9):
        for x in range(2, 10):
            edge = x in (2, 9) or y in (1, 8)
            pic.set(x, y, hex_rgb("#3A3C46") if edge else mix(hex_rgb("#FFE6A0"), hex_rgb("#F0A040"), (y - 2) / 6))
    pic.set(5, 0, hex_rgb("#3A3C46"))
    pic.set(6, 0, hex_rgb("#3A3C46"))
    return pic


def column():
    pic = Picture(18, 46)
    for y in range(4, 46):
        for x in range(3, 15):
            if y < 9 and hash2(x, 0, 101) * 6 > y - 3:  # broken off at the top
                continue
            value = 4.4 - (x - 3) * 0.28 + (0.6 if (x - 3) % 4 == 0 else 0) + (hash2(x, y, 102) - 0.5) * 0.7
            pic.set(x, y, shade(STONE, value, x, y))
    for x in range(1, 17):  # base
        for y in range(41, 46):
            pic.set(x, y, shade(STONE, 3.6 - (x - 1) * 0.15 - (y - 41) * 0.3, x, y))
    for y in range(14, 40):  # ivy
        x = 4 + int(noise(0, y / 4.0, 103) * 9)
        pic.set(x, y, MOSS[3 if y % 3 else 4])
        if y % 4 == 0:
            pic.set(x + 1, y, LEAVES[4])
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
    pic.outline(0.3, shadow=hex_rgb("#101C3A"))
    return pic


def fern():
    pic = Picture(18, 12)
    for side in (-1, 1):
        for k in range(8):
            x, y = 9 + side * k, 11 - int(k * 1.1) + (k * k) // 10
            pic.set(x, y, FOREST[3 + (k % 2)])
            pic.set(x, y + 1, FOREST[2])
    for y in range(4, 12):
        pic.set(9, y, FOREST[2])
    return pic


def vines(length=40, seed=41):
    """Ivy hanging down from a ledge: strands of leaves of several lengths (the picture hangs from its top edge)."""
    pic = Picture(16, length)
    rng = random.Random(seed)
    for x in range(1, 16, 3):
        x += rng.choice((-1, 0, 0, 1))
        end = rng.randrange(length // 3, length)
        for y in range(end):
            sway = int(round(math.sin(y * 0.35 + x) * 0.8))
            pic.set(x + sway, y, LEAVES[1 + (y // 3) % 2])
            if y % 3 == rng.randrange(3):  # a leaf beside the stem
                side = rng.choice((-1, 1))
                pic.set(x + sway + side, y, shade(LEAVES, 2.5 + rng.random() * 2.0 * (1 - y / length), x + side, y))
    pic.outline(0.3)
    return pic


# -------------------------------------------------------------------------------------------------------- backdrops
def strip(width, height, profile, colors, seed, detail=None, texture=0.45):
    """A layer behind the level: a silhouette whose top is profile(x) (pixels from the bottom), painted in colors
    lit from above; it tiles to the sides (profile must too)."""
    pic = Picture(width, height)
    for x in range(width):
        top = height - profile(x)
        for y in range(max(0, int(top)), height):
            depth = (y - top) / max(height - top, 1)
            value = (len(colors) - 1) * (0.9 - depth * 0.75) + (noise(x / 6.0, y / 6.0, seed, (width // 6, 1000)) - 0.5) * texture
            pic.set(x, y, shade(colors, value, x, y))
    if detail:
        detail(pic)
    return pic


def wave(x, width, parts):
    """A sum of sines that repeats every width pixels: parts = (periods per width, amplitude, phase)."""
    return sum(a * math.sin(2 * math.pi * (k * x / width) + p) for k, a, p in parts)


def mountains():
    width, height = 320, 120
    colors = ramp("#4A5A84", "#5A6C98", "#6E82AC", "#8698BE", "#A4B4D2")
    calm = 0.2  # (far away: hardly any texture, the shades lie in bands)

    def profile(x):
        return 62 + wave(x, width, ((1, 18, 0.3), (2, 12, 1.7), (5, 7, 0.2), (11, 3, 2.1))) + \
            max(0, 26 - abs(((x * 3) % width) - width / 2) * 0.35) * 0.6

    def snow(pic):
        for x in range(width):
            top = height - int(profile(x))
            if profile(x) > 74:
                for y in range(top, top + int((profile(x) - 74) * 0.5) + 2):
                    pic.set(x, y, mix(hex_rgb("#E8EEF8"), hex_rgb("#B8C6DE"), (x % 7) / 10))
    return strip(width, height, profile, colors, 201, snow, texture=calm)


def far_forest():
    width, height = 320, 84
    colors = ramp("#2A4A56", "#30565E", "#3A6466", "#4A7470")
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
        return 18 + max(tops.get(x, 0) - 18, 0) * 0.9 + wave(x, width, ((2, 4, 0.4),))
    return strip(width, height, profile, colors, 212)


def near_hills():
    width, height = 320, 64
    colors = ramp("#1E3C34", "#264A38", "#30583C", "#3E6A42")

    def profile(x):
        return 26 + wave(x, width, ((1, 7, 1.1), (3, 5, 0.6), (7, 2, 2.4)))

    def trees(pic):
        rng = random.Random(221)
        for _ in range(9):
            cx = rng.randrange(width)
            base = height - int(profile(cx))
            size = rng.randrange(6, 11)
            for y in range(base - size * 2, base + 1):
                half = (y - (base - size * 2)) / (size * 2) * size * 0.7 + 1
                for x in range(int(cx - half), int(cx + half) + 1):
                    pic.set(x % width, y, shade(colors, 1.2 + (cx - x) / max(half, 1) * 0.8, x, y))
    return strip(width, height, profile, colors, 222, trees)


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
    variants("erde", 3, lambda k: fill_tile(DIRT, 302 + 17 * k, pebbles=3 + k))
    variants("fels", 3, lambda k: fill_tile(ROCK, 303 + 17 * k, scale=5.0, cracks=k == 1, pebbles=1 + k, base=0.4))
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
                       ("farn", fern), ("ranken", vines), ("ranken_kurz", lambda: vines(28, 43))):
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
