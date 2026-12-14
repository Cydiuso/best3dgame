#!/usr/bin/env python3
"""Lays the frames of a pixel animation out as stills, for a review without seeing it move.

A session that reviews an animation sees pictures, not motion. This tool turns a strip of frames into one PNG:

  row 1  every frame enlarged, between a line at the highest pixel of all frames and the bottom edge of the cell
         (a map in 2D puts that edge on the ground; the tick under it is where the feet are) - a frame that sinks,
         hops, hangs in the air or sits beside its feet shows at once
  row 2  under every frame what changed from the frame shown before it: green = new pixel, red = pixel gone,
         yellow = other colour, dim = the same; the last picture lays all frames over each other (white = a pixel
         every frame has, grey = only some)
  row 3  the frames at the size of the game, standing on a light and on a dark ground

and prints what a still can say in numbers: pixels, box, highest and lowest row per frame, and per step how many
pixels change. The notes under the tables are hints to look at, not verdicts (their limits - 6 % for a step, 12 % for
the size - are rules of thumb of this tool, from no source).

    python frame_sheet.py --look figure --cells 2,3 --out run.png            a built-in look (assets/pixel/looks.txt)
    python frame_sheet.py projects/X/images/hero.png --frames 4 --out h.png  a PNG strip (it does not say its frames)
    python frame_sheet.py projects/X/images/bat.pix --out bat.png            a text picture says its frames itself
    python frame_sheet.py ui.png --grid 4 2 --cells 1,2,3,4 --once --out a.png   a sheet of a screen rune
    python frame_sheet.py --look figure --state run --out run.png           the cells of a state ("anim" line)

Cells count from 1, row by row, as the node "Draw image" counts them. With --grid the picture is taken as a sheet of
a screen rune: the bottom edge of its cells is no ground, so nothing is said about cells that end above it.

A second use lays the same cut of several screenshots of the game side by side, enlarged (in rows if they are many) -
stills of one motion as the game really shows it (light, ground shadow, torch, the level behind):

    python frame_sheet.py --shots a.bmp b.bmp c.bmp --crop 520 300 240 200 --out strip.png

Only the standard library is used (the project adds no Python packages).
"""

import argparse
import os
import struct
import sys
import zlib

CLEAR = (0, 0, 0, 0)

# Colours of the sheet (R, G, B)
PAPER = (38, 44, 54)        # the sheet
CELL = (88, 98, 110)        # behind an enlarged frame
GUIDE = (140, 152, 166)     # the line at the highest pixel of all frames
GROUND_LINE = (236, 240, 244)
NEW, GONE, RECOLOURED = (55, 214, 122), (240, 82, 79), (255, 210, 63)
LIGHT_SKY, LIGHT_GROUND = (154, 200, 235), (92, 140, 58)
DARK_SKY, DARK_GROUND = (24, 32, 48), (30, 50, 40)

DIGITS = {  # 3 x 5 pixels each, for the numbers over the frames
    "0": "111101101101111", "1": "010110010010111", "2": "111001111100111", "3": "111001111001111",
    "4": "101101111001001", "5": "111100111001111", "6": "111100111101111", "7": "111001001001001",
    "8": "111101111101111", "9": "111101111001111", ">": "100010001010100",
}


def decode_text_picture(text):
    """A text picture as the engine reads it (decodePixelPicture, src/renderer/image/ImageFile.cpp): rows of RGBA
    pixels and the number of frames lying side by side."""
    width = height = 0
    frames = 1
    colors = {}
    rows = []
    for line in text.splitlines():
        if line.startswith("pixels "):
            words = line[7:].split()
            width, height = int(words[0]), int(words[1])
            frames = int(words[2]) if len(words) > 2 else 1
        elif line.startswith("color ") and len(line) >= 15 and line[7] == " " and line[8] == "#":
            if line[6] != ".":  # ('.' is always transparent)
                value = int(line[9:15], 16)
                colors[line[6]] = (value >> 16 & 255, value >> 8 & 255, value & 255, 255)
        elif line.startswith("row "):
            rows.append(line[4:])
    if width < 1 or height < 1:
        raise SystemExit("the text picture has no line 'pixels W H [FRAMES]'")
    image = [[CLEAR] * (width * frames) for _ in range(height)]
    for y in range(min(height, len(rows))):
        for x in range(min(width * frames, len(rows[y]))):
            image[y][x] = colors.get(rows[y][x], CLEAR)
    return image, frames


def states_of(text):
    """The lines "anim NAME CELLS... [ms T...] [m WAY] [below SPEED] [once]" of a text picture (PictureState,
    src/renderer/image/ImageFile.h): name -> (cells from 1, milliseconds per cell, way per cell or 0, once)."""
    states = {}
    for line in text.splitlines():
        words = line.split()
        if len(words) < 3 or words[0] != "anim":
            continue
        cells, times, way, once, key = [], [], 0.0, False, None
        for word in words[2:]:
            if word in ("ms", "m", "below"):
                key = word
            elif word == "once":
                once = True
            elif key == "ms":
                times.append(int(float(word)))
            elif key == "m":
                way = float(word)
            elif key is None:
                first, _, last = word.partition("-")
                cells += list(range(int(first), int(last or first) + 1))
        times = times if len(times) == len(cells) else [times[0] if times else 100] * len(cells)
        states[words[1]] = (cells, times, way, once)
    return states


def look_text(path, name):
    """The lines of one picture of the looks file. "picture NAME like OTHER" starts with the lines of OTHER, its own
    colour lines come after them and win (flatLooks, src/game/FlatView.cpp)."""
    texts = {}
    current = None
    with open(path, encoding="utf-8") as f:
        for line in f.read().splitlines():
            if line.startswith("picture "):
                words = line[8:].split()
                current = words[0]
                texts[current] = texts.get(words[2], "") if len(words) >= 3 and words[1] == "like" else ""
            elif current is not None:
                texts[current] += line + "\n"
    if name not in texts:
        raise SystemExit("no picture '%s' in %s - it has: %s" % (name, path, ", ".join(texts)))
    return texts[name]


def read_png(path):
    """Rows of RGBA pixels of a PNG file (8 or 16 bits per channel, palettes of any depth; not interlaced)."""
    with open(path, "rb") as f:
        data = f.read()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise SystemExit("%s is no PNG file" % path)
    position = 8
    packed = b""
    palette = transparency = None
    width = height = depth = kind = interlace = 0
    while position + 8 <= len(data):
        length, name = struct.unpack(">I4s", data[position:position + 8])
        body = data[position + 8:position + 8 + length]
        position += 12 + length
        if name == b"IHDR":
            width, height, depth, kind, _, _, interlace = struct.unpack(">IIBBBBB", body)
        elif name == b"PLTE":
            palette = body
        elif name == b"tRNS":
            transparency = body
        elif name == b"IDAT":
            packed += body
        elif name == b"IEND":
            break
    if interlace:
        raise SystemExit("%s is an interlaced PNG - save it without interlacing" % path)
    channels = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}[kind]
    bits = channels * depth
    step = max(1, bits // 8)             # bytes from a pixel to the one left of it (the filters use it)
    stride = (width * bits + 7) // 8     # bytes of one row
    raw = zlib.decompress(packed)
    rows = []
    before = bytearray(stride)
    at = 0
    for _ in range(height):
        mode = raw[at]
        line = bytearray(raw[at + 1:at + 1 + stride])
        at += 1 + stride
        for x in range(stride):
            left = line[x - step] if x >= step else 0
            up = before[x]
            corner = before[x - step] if x >= step else 0
            if mode == 1:
                line[x] = (line[x] + left) & 255
            elif mode == 2:
                line[x] = (line[x] + up) & 255
            elif mode == 3:
                line[x] = (line[x] + ((left + up) >> 1)) & 255
            elif mode == 4:  # Paeth: the neighbour nearest to left + up - corner
                guess = left + up - corner
                nearest = min((abs(guess - left), 0, left), (abs(guess - up), 1, up), (abs(guess - corner), 2, corner))
                line[x] = (line[x] + nearest[2]) & 255
        rows.append(line)
        before = line

    def values(line):
        """The samples of one row as numbers 0..255 (a palette index stays an index)."""
        if depth == 8:
            return list(line)
        if depth == 16:
            return list(line[0::2])  # (the high byte)
        out = []
        for x in range(width * channels):
            byte = line[x * depth // 8]
            shift = 8 - depth - (x * depth) % 8
            value = (byte >> shift) & ((1 << depth) - 1)
            out.append(value if kind == 3 else value * 255 // ((1 << depth) - 1))
        return out

    image = []
    for line in rows:
        v = values(line)
        row = []
        for x in range(width):
            if kind == 6:
                row.append(tuple(v[x * 4:x * 4 + 4]))
            elif kind == 2:
                row.append((v[x * 3], v[x * 3 + 1], v[x * 3 + 2], 255))
            elif kind == 4:
                row.append((v[x * 2], v[x * 2], v[x * 2], v[x * 2 + 1]))
            elif kind == 0:
                row.append((v[x], v[x], v[x], 255))
            else:
                index = v[x]
                alpha = transparency[index] if transparency and index < len(transparency) else 255
                row.append((palette[index * 3], palette[index * 3 + 1], palette[index * 3 + 2], alpha))
        image.append(row)
    return image


def read_bmp(path, crop):
    """A cut (x, y, w, h; None = all) of a BMP as --screenshot of the game writes it: rows of RGBA pixels. 24 or 32
    bits, not compressed."""
    with open(path, "rb") as f:
        data = f.read()
    if data[:2] != b"BM":
        raise SystemExit("%s is no BMP file" % path)
    start = struct.unpack("<I", data[10:14])[0]
    width, height = struct.unpack("<ii", data[18:26])
    bits, packing = struct.unpack("<HI", data[28:34])
    if bits not in (24, 32) or packing not in (0, 3):
        raise SystemExit("%s: only BMP files of 24 or 32 bits without compression" % path)
    step = bits // 8
    stride = (width * step + 3) & ~3  # (rows are padded to 4 bytes)
    x0, y0, w, h = crop or (0, 0, width, abs(height))
    x0, y0 = max(0, min(x0, width - 1)), max(0, min(y0, abs(height) - 1))
    w, h = min(w, width - x0), min(h, abs(height) - y0)
    image = []
    for y in range(y0, y0 + h):
        row = y if height < 0 else height - 1 - y  # (a BMP begins with its bottom row unless its height is negative)
        line = data[start + row * stride + x0 * step:start + row * stride + (x0 + w) * step]
        image.append([(line[x * step + 2], line[x * step + 1], line[x * step], 255) for x in range(w)])
    return image


def sheet_of_shots(paths, crop, zoom, out):
    """The same cut of several screenshots side by side, enlarged: stills of one motion in the game."""
    cuts = []
    for path in paths:
        if path.lower().endswith(".png"):
            image = read_png(path)
            if crop:
                image = [line[crop[0]:crop[0] + crop[2]] for line in image[crop[1]:crop[1] + crop[3]]]
        else:
            image = read_bmp(path, crop)
        cuts.append(image)
    width, height = max(len(cut[0]) for cut in cuts), max(len(cut) for cut in cuts)
    zoom = zoom or max(1, min(4, 1500 // width))  # (4: a picture pixel of 4 screen pixels shows as 16)
    margin, label, gap = 10, 16, 6
    per_row = max(1, min(len(cuts), (1500 + gap) // (width * zoom + gap)))  # (more stills go on in further rows)
    rows = (len(cuts) + per_row - 1) // per_row
    canvas = Canvas(2 * margin + per_row * width * zoom + (per_row - 1) * gap,
                    2 * margin + rows * (label + height * zoom) + (rows - 1) * gap, PAPER)
    for i, cut in enumerate(cuts):
        x = margin + (i % per_row) * (width * zoom + gap)
        y = margin + (i // per_row) * (label + height * zoom + gap)
        canvas.text(x, y, str(i + 1), GROUND_LINE)
        draw_cell(canvas, cut, x, y + label, zoom, PAPER)
    write_png(out, canvas)
    print("%d screenshot(s), cut %d x %d, enlarged %d times, %d in a row: %s (%d x %d)" % (
        len(cuts), width, height, zoom, per_row, out, canvas.w, canvas.h))


def write_png(path, canvas):
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)

    raw = b"".join(b"\x00" + bytes(row) for row in canvas.rows)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", canvas.w, canvas.h, 8, 2, 0, 0, 0)) +
                chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


class Canvas:
    """The sheet: rows of RGB bytes."""

    def __init__(self, width, height, color):
        self.w, self.h = width, height
        self.rows = [bytearray(bytes(color) * width) for _ in range(height)]

    def rect(self, x, y, w, h, color):
        x0, x1 = max(0, x), min(self.w, x + w)
        if x1 <= x0:
            return
        run = bytes(color) * (x1 - x0)
        for row in range(max(0, y), min(self.h, y + h)):
            self.rows[row][x0 * 3:x1 * 3] = run

    def text(self, x, y, text, color, size=2):
        for letter in text:
            bits = DIGITS.get(letter)
            if bits:
                for i, bit in enumerate(bits):
                    if bit == "1":
                        self.rect(x + (i % 3) * size, y + (i // 3) * size, size, size, color)
            x += 4 * size


def mix(a, b, share):
    """Colour a with the given share of b."""
    return tuple(int(round(a[i] + (b[i] - a[i]) * share)) for i in range(3))


def draw_cell(canvas, cell, x, y, scale, ground):
    for row, line in enumerate(cell):
        for column, pixel in enumerate(line):
            if pixel[3] > 0:
                canvas.rect(x + column * scale, y + row * scale, scale, scale, mix(ground, pixel, pixel[3] / 255.0))


def draw_change(canvas, before, cell, x, y, scale):
    """What changed from the frame before: new, gone, another colour - what stayed is dimmed, so the change shows."""
    for row, line in enumerate(cell):
        for column, pixel in enumerate(line):
            old = before[row][column]
            if pixel[3] > 0 and old[3] > 0:
                color = mix(CELL, pixel, 0.3) if pixel == old else RECOLOURED
            elif pixel[3] > 0:
                color = NEW
            elif old[3] > 0:
                color = GONE
            else:
                continue
            canvas.rect(x + column * scale, y + row * scale, scale, scale, color)


def draw_all(canvas, cells, x, y, scale):
    """All frames over each other: the more frames have a pixel, the whiter - the still parts stand out."""
    for row in range(len(cells[0])):
        for column in range(len(cells[0][0])):
            count = sum(1 for cell in cells if cell[row][column][3] > 0)
            if count:
                share = 1.0 if count == len(cells) else 0.15 + 0.5 * count / len(cells)
                canvas.rect(x + column * scale, y + row * scale, scale, scale, mix(CELL, (255, 255, 255), share))


def measure(cell):
    """What one frame says in numbers; None for an empty frame."""
    points = [(x, y) for y, line in enumerate(cell) for x, pixel in enumerate(line) if pixel[3] > 0]
    if not points:
        return None
    xs = [x for x, _ in points]
    ys = [y for _, y in points]
    lowest = max(ys)
    feet = [x for x, y in points if y == lowest]
    return {
        "pixels": len(points), "left": min(xs), "right": max(xs), "top": min(ys), "bottom": lowest,
        "feet": (min(feet), max(feet)),
        # (how far the middle of its pixels lies right of the middle of the cell, in pixels)
        "offset": sum(xs) / len(xs) + 0.5 - len(cell[0]) / 2.0,
        "colors": {pixel[:3] for line in cell for pixel in line if pixel[3] > 0},
        "soft": sum(1 for line in cell for pixel in line if 0 < pixel[3] < 255),
    }


def compare(before, cell):
    new = gone = recoloured = same = 0
    for row, line in enumerate(cell):
        for column, pixel in enumerate(line):
            old = before[row][column]
            if pixel[3] > 0 and old[3] > 0:
                if pixel == old:
                    same += 1
                else:
                    recoloured += 1
            elif pixel[3] > 0:
                new += 1
            elif old[3] > 0:
                gone += 1
    return new, gone, recoloured, same


def main():
    parser = argparse.ArgumentParser(description="Frames of a pixel animation as stills: one PNG and numbers.")
    parser.add_argument("file", nargs="?", help="a PNG or a text picture (.pix)")
    parser.add_argument("--look", help="a picture of the looks file instead of a file, e.g. figure, enemy, torch")
    parser.add_argument("--looks", help="the looks file (default: assets/pixel/looks.txt of this repository)")
    parser.add_argument("--frames", type=int, help="frames side by side in a PNG (a figure's PNG has 4)")
    parser.add_argument("--grid", type=int, nargs=2, metavar=("COLUMNS", "ROWS"),
                        help="a sheet of a screen rune (its cells stand on no ground)")
    parser.add_argument("--cells", help="which cells in which order, from 1, e.g. 2,3 (default: all)")
    parser.add_argument("--once", action="store_true", help="the cells are no loop: no step from the last to the first")
    parser.add_argument("--state", help="the cells of a state of a text picture (its line \"anim NAME ...\")")
    parser.add_argument("--mirror", action="store_true", help="as the engine shows it facing left")
    parser.add_argument("--scale", type=int, default=0,
                        help="size of a pixel in rows 1 and 2 (default: fits the sheet)")
    parser.add_argument("--game-scale", type=int, default=4, help="size of a pixel in row 3 (4 at 1280 x 720)")
    parser.add_argument("--shots", nargs="+", metavar="FILE",
                        help="screenshots of the game (BMP or PNG) instead of frames")
    parser.add_argument("--crop", type=int, nargs=4, metavar=("X", "Y", "W", "H"), help="the cut of every screenshot")
    parser.add_argument("--zoom", type=int, default=0, help="how much the cuts are enlarged (default: fits the sheet)")
    parser.add_argument("--out", required=True, help="the PNG to write (not into the repository)")
    args = parser.parse_args()

    if args.shots:
        sheet_of_shots(args.shots, args.crop, args.zoom, args.out)
        return
    if args.look:
        here = os.path.dirname(os.path.abspath(__file__))
        looks = args.looks or os.path.join(here, "..", "..", "..", "..", "assets", "pixel", "looks.txt")
        text = look_text(looks, args.look)
        image, frames = decode_text_picture(text)
        name = "look:" + args.look
    elif args.file:
        name = args.file
        text = ""
        if args.file.lower().endswith(".png"):
            image, frames = read_png(args.file), 1
        else:
            with open(args.file, encoding="utf-8") as f:
                text = f.read()
            image, frames = decode_text_picture(text)
    else:
        parser.error("give a file or --look NAME")

    columns, rows = args.grid if args.grid else (args.frames or frames, 1)
    width, height = len(image[0]) // columns, len(image) // rows
    if width < 1 or height < 1:
        raise SystemExit("the picture is %d x %d - too small for %d x %d cells"
                         % (len(image[0]), len(image), columns, rows))
    if len(image[0]) % columns or len(image) % rows:
        print("note: %d x %d pixels do not divide into %d x %d cells without a rest"
              % (len(image[0]), len(image), columns, rows))
    cells = []
    for r in range(rows):
        for c in range(columns):
            cell = [line[c * width:(c + 1) * width] for line in image[r * height:(r + 1) * height]]
            cells.append([line[::-1] for line in cell] if args.mirror else cell)
    order = [int(word) for word in args.cells.split(",")] if args.cells else list(range(1, len(cells) + 1))
    states = states_of(text) if args.look or args.file else {}
    if states:
        print("states: " + "; ".join("%s %s" % (key, ",".join(map(str, value[0]))) for key, value in states.items()))
    if args.state:
        if args.state not in states:
            raise SystemExit("no state '%s' - the picture has: %s" % (args.state, ", ".join(states) or "none"))
        order, times, way, once = states[args.state]
        args.once = args.once or once or len(order) < 2
        print("state %s: cells %s, %s ms%s%s" % (args.state, ",".join(map(str, order)), ",".join(map(str, times)),
              ", %.2f m per cell" % way if way > 0 else "", ", once" if once else ", a loop"))
    for number in order:
        if not 1 <= number <= len(cells):
            raise SystemExit("cell %d: the picture has cells 1 to %d" % (number, len(cells)))
    shown = [cells[number - 1] for number in order]
    count = len(shown)
    loop = not args.once and count > 1
    facts = [measure(cell) for cell in shown]

    # ---- the sheet ----
    scale = args.scale or max(2, min(12, 1400 // ((count + 1) * (width + 1))))
    game = max(1, args.game_scale)
    margin, label = 10, 16
    gap = max(6, scale)
    cell_w, cell_h = width * scale, height * scale
    strip_w = count * width * game + (count + 1) * 2 * game   # one strip of row 3
    strip_h = height * game + 4 * game
    sheet_w = max(2 * margin + (count + 1) * cell_w + count * gap, 2 * margin + 2 * strip_w + gap)
    y1 = margin + label
    y2 = y1 + cell_h + gap + label
    y3 = y2 + cell_h + gap + margin
    canvas = Canvas(sheet_w, y3 + strip_h + margin, PAPER)
    tops = [fact["top"] for fact in facts if fact]
    highest = min(tops) if tops else 0
    for row_y in (y1, y2):
        for i in range(count + (1 if row_y == y2 else 0)):
            canvas.rect(margin + i * (cell_w + gap), row_y, cell_w, cell_h, CELL)
        canvas.rect(margin, row_y + highest * scale - 1, sheet_w - 2 * margin, 1, GUIDE)
        canvas.rect(margin, row_y + cell_h, sheet_w - 2 * margin, 2, GROUND_LINE)
    for i, cell in enumerate(shown):
        x = margin + i * (cell_w + gap)
        canvas.text(x, margin, str(order[i]), GROUND_LINE)
        draw_cell(canvas, cell, x, y1, scale, CELL)
        canvas.rect(x + (width // 2) * scale - 1, y1 + cell_h + 2, 2, 5, GROUND_LINE)  # (where the feet are)
        if i > 0 or loop:
            before = (i - 1) % count
            canvas.text(x, y2 - label + 4, "%d>%d" % (order[before], order[i]), GUIDE)
            draw_change(canvas, shown[before], cell, x, y2, scale)
    draw_all(canvas, shown, margin + count * (cell_w + gap), y2, scale)
    for strip, (sky, ground) in enumerate(((LIGHT_SKY, LIGHT_GROUND), (DARK_SKY, DARK_GROUND))):
        x0 = margin + strip * (strip_w + gap)
        canvas.rect(x0, y3, strip_w, strip_h, sky)
        canvas.rect(x0, y3 + 2 * game + height * game, strip_w, 2 * game, ground)
        for i, cell in enumerate(shown):
            draw_cell(canvas, cell, x0 + 2 * game + i * (width + 2) * game, y3 + 2 * game, game, sky)
    write_png(args.out, canvas)

    # ---- the numbers ----
    print("%s: %d cell(s) of %d x %d pixels; shown: %s%s%s" % (
        name, len(cells), width, height, " ".join(str(n) for n in order), " (a loop)" if loop else "",
        ", mirrored" if args.mirror else ""))
    print("sheet: %s (%d x %d, a pixel is %d and %d)" % (args.out, canvas.w, canvas.h, scale, game))
    print()
    print("cell  pixels  box l  t  r  b  top row  lowest row (x..x)  right of middle  colours")
    notes = []
    for number, fact in zip(order, facts):
        if not fact:
            print("%4d  empty" % number)
            notes.append("cell %d is empty" % number)
            continue
        lowest = "%d (%d..%d)" % (fact["bottom"], fact["feet"][0], fact["feet"][1])
        print("%4d  %6d     %2d %2d %2d %2d  %7d  %-17s  %+15.1f  %7d" % (
            number, fact["pixels"], fact["left"], fact["top"], fact["right"], fact["bottom"], fact["top"], lowest,
            fact["offset"], len(fact["colors"])))
        if fact["bottom"] < height - 1 and not args.grid:
            notes.append("cell %d ends %d pixel(s) above the bottom edge of its cell: on a map in 2D that edge is the "
                         "ground, so it hangs in the air (right for the cell in the air, the flight of a run, a flyer)"
                         % (number, height - 1 - fact["bottom"]))
        if abs(fact["offset"]) >= 1.0:
            notes.append("cell %d sits %.1f pixels %s of the middle of its cell: turned round (mirrored) it jumps %.0f "
                         "pixels" % (number, abs(fact["offset"]), "right" if fact["offset"] > 0 else "left",
                                     2 * abs(fact["offset"])))
        if fact["soft"]:
            notes.append("cell %d has %d half-transparent pixel(s) - a pixel picture has none" % (number, fact["soft"]))
    steps = [(i - 1, i) for i in range(1, count)] + ([(count - 1, 0)] if loop else [])
    if steps:
        print()
        print("step    new  gone  recoloured  same   changed  pixels      top  lowest row  middle")
    for a, b in steps:
        if not facts[a] or not facts[b]:
            continue
        new, gone, recoloured, same = compare(shown[a], shown[b])
        union = new + gone + recoloured + same
        changed = 100.0 * (new + gone + recoloured) / max(1, union)
        grows = 100.0 * (facts[b]["pixels"] - facts[a]["pixels"]) / facts[a]["pixels"]
        label_text = "%d > %d" % (order[a], order[b])
        print("%-6s %4d  %4d  %10d  %4d   %6.0f%%  %+5.0f%%  %+7d  %+10d  %+6.1f" % (
            label_text, new, gone, recoloured, same, changed, grows, facts[b]["top"] - facts[a]["top"],
            facts[b]["bottom"] - facts[a]["bottom"], facts[b]["offset"] - facts[a]["offset"]))
        if new + gone + recoloured == 0:
            notes.append("%s: both cells are the same picture" % label_text)
        elif changed < 6.0:
            notes.append("%s: only %d pixel(s) change - enough for a breath or a blink, too little for a step" % (
                label_text, new + gone + recoloured))
        if abs(grows) > 12.0:
            notes.append("%s: the number of pixels changes by %+.0f%% - the body seems to %s unless this is a squash, "
                         "a stretch or a limb that comes into view"
                         % (label_text, grows, "grow" if grows > 0 else "shrink"))
    everywhere = [fact["colors"] for fact in facts if fact]
    if len(everywhere) > 1:
        for number, fact in zip(order, facts):
            if not fact:
                continue
            others = set().union(*[f["colors"] for n, f in zip(order, facts) if f and n != number])
            alone = sorted(fact["colors"] - others)
            if alone:
                notes.append("cell %d alone has the colour(s) %s - a colour that comes and goes flickers" % (
                    number, " ".join("#%02X%02X%02X" % color for color in alone)))
    if notes:
        print()
        print("notes (hints to look at, not verdicts):")
        for note in dict.fromkeys(notes):
            print(" - " + note)


if __name__ == "__main__":
    try:
        main()
    except OSError as error:  # (a file that is not there, a folder that cannot be written)
        raise SystemExit(str(error))
