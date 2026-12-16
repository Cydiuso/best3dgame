"""Rebuild Funkstille's tenement GLB with Python, Pillow and NumPy. Metres, Y up, street at -Z."""
import io
import json
import math
import random
import struct
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

out = Path(__file__).resolve().parents[1] / "assets/projects/funkstille/models/Wohnhaus.glb"
rng = random.Random(4711)
noise = np.random.default_rng(4711)
size = 1024
tiles = {"brick": (2, 2, 508, 508)}
palette = {
    "stone": (174, 158, 133), "iron": (58, 55, 51), "roof": (88, 87, 77), "wood": (120, 87, 60),
    "rust": (108, 65, 45), "shade": (43, 36, 32), "sage": (107, 129, 58), "ivy": (56, 83, 43),
    "zinc": (138, 146, 136), "moss": (75, 96, 43), "cream": (206, 186, 152), "teal": (48, 77, 75),
}


def field(w, h):
    grid = noise.normal(size=(h, w)).astype("f")
    return np.asarray(Image.fromarray(grid).resize((size, size), Image.Resampling.BICUBIC))


def textures():
    # Mortar relief, chipped edges, soot below the sill and long rain marks.
    base = Image.new("RGB", (size, size), (123, 108, 92))
    height = Image.new("L", base.size, 110)
    orm = Image.new("RGB", base.size, (212, 224, 0))
    paint, bump, mask = map(ImageDraw.Draw, (base, height, orm))
    for j in range(32):
        for i in range(-1, 13):
            x, y = round((i + .5 * (j % 2)) * 512 / 12), j * 16
            rect = (x + 1, y + rng.randint(1, 2), x + 40, y + 15)
            tone = rng.randint(-24, 21)
            color = (146 + tone, 78 + tone + rng.randint(-8, 8), 54 + tone)
            paint.rounded_rectangle(rect, 2, color)
            bump.rounded_rectangle(rect, 2, rng.randint(132, 152))
            mask.rounded_rectangle(rect, 2, (252, 206, 0))
    for i, (name, color) in enumerate(palette.items()):
        x, y = i % 4 * 256, 512 + i // 4 * 170
        tiles[name] = x + 5, y + 5, 246, 160
        rect = x, y, x + 255, y + 169
        paint.rectangle(rect, color)
        bump.rectangle(rect, 128)
        mask.rectangle(rect, (250, 145, 190) if name in ("iron", "zinc", "rust") else (250, 222, 0))
        if name == "wood":
            for u in range(x, x + 256, 32):
                paint.line((u, y, u, y + 169), (61, 43, 29), 3)
                bump.line((u, y, u, y + 169), 100, 3)
    # Tarred felt in overlapping strips. Damp low spots are darker and less rough.
    x0, y0, w, h = tiles["roof"]
    for u in range(x0+10, x0+w, 18):
        paint.line((u, y0, u, y0+h), (46, 46, 44), 1)
        paint.line((u+1, y0, u+1, y0+h), (114, 109, 94), 1)
        bump.line((u, y0, u, y0+h), 155, 2)
    for x, y in ((22, 38), (76, 134), (158, 95), (214, 27)):
        paint.rectangle((x0+x, y0+y, x0+x+15, y0+y+11), (60, 59, 52))
    # Reuse the same sash with different blinds, reflections and broken panes.
    for i in range(4):
        x, y = 512 + i % 2 * 256, i // 2 * 256
        rect = x, y, x + 255, y + 255
        paint.rectangle(rect, (32, 35, 33))
        mask.rectangle(rect, (247, 66, 45))
        bump.rectangle(rect, 135)
        for u in (x + 13, x + 132):
            for v in (y + 9, y + 133):
                glass = u, v, u + 110, v + 113
                for k in range(114):
                    t = int(38 - k * .19 + 10 * math.sin(u + k / 31))
                    paint.line((u, v + k, u + 110, v + k), (25 + t, 36 + t, 41 + t))
                if i == 1 or (i == 2 and v < y + 130):
                    for k in range(0, 110, 6):
                        paint.line((u, v + k, u + 110, v + k), (124, 112, 90), 5)
                if i == 3 and u < x + 120:
                    paint.polygon([(u + a, v + b) for a, b in
                                   [(0, 32), (51, 8), (84, 36), (110, 0), (101, 75), (110, 113),
                                    (47, 105), (10, 113), (31, 63)]], (14, 17, 18))
                bump.rectangle(glass, 113)
    for y in (0, 256):
        for sheet in (base, height, orm):
            strip = sheet.crop((512, y, 1024, y+256)).resize((384, 256), Image.Resampling.LANCZOS)
            sheet.paste(strip, (512, y))
    for i in range(4):
        tiles[str(i)] = 514 + i % 2 * 192, 2 + i // 2 * 256, 188, 252
    # Reserve the last column for painted details. Hand-drawn masks avoid a system font dependency.
    tiles.update(plaque=(898, 2, 124, 92), paper=(898, 100, 124, 180),
                 fan=(898, 286, 124, 124), vent=(898, 416, 124, 92))
    paint.rectangle((896, 0, 1023, 511), (42, 48, 47))
    bump.rectangle((896, 0, 1023, 511), 128)
    mask.rectangle((896, 0, 1023, 511), (255, 166, 68))
    brass = (223, 188, 118)
    paint.rounded_rectangle((904, 7, 1015, 88), 8, (35, 67, 60), brass, 3)
    for path in [[(939,24), (919,55), (952,55)], [(944,24), (944,72)], [(959,24), (993,24), (971,72)]]:
        paint.line(path, brass, 7)
        bump.line(path, 156, 7)
    for u in (912, 1007):
        paint.ellipse((u-2,45,u+2,49), brass)
    paint.rectangle((896, 97, 1023, 282), (202, 180, 132))
    paint.rectangle((905, 107, 1014, 137), (127, 48, 33))
    paint.rectangle((912, 148, 966, 211), (63, 63, 54))
    paint.ellipse((927, 155, 951, 186), (179, 152, 109))
    paint.ellipse((919, 188, 959, 209), (146, 122, 91))
    for j in range(10):
        paint.line((975, 150+j*6, 1009-j%3*3, 150+j*6), (83, 68, 51), 2)
        paint.line((909, 221+j*5, 1007-j%4*6, 221+j*5), (86, 74, 56), 2)
    for j in range(8):
        paint.line((911+j*13, 114, 911+j*13, 130), (227, 210, 170), 7)
    for r in range(58, 8, -5):
        paint.ellipse((960-r, 348-r, 960+r, 348+r), outline=(119, 125, 115), width=2)
    for i in range(8):
        a = i*math.pi/4
        paint.line((960,348,960+57*math.cos(a),348+57*math.sin(a)), (145,146,136), 3)
    paint.ellipse((950,338,970,358), (105, 94, 86))
    for j in range(10):
        paint.line((903, 424+j*8, 1016, 424+j*8), (117, 128, 120), 4)
        bump.line((903, 424+j*8, 1016, 424+j*8), 143, 4)
    grain = field(1024, 1024)
    grime = field(18, 18) * 7 + field(92, 95) * 6 + field(320, 8) * 5 + grain * 5
    y, x = np.mgrid[:512, :512]
    grime[:512, :512] -= 29 * np.exp(-((x - 256) / 140)**6 - ((y - 396) / 55)**2)
    # Water runs down from the ends of the lintel. Pale mineral blooms break up the red courses.
    streaks = np.exp(-((abs(x-256)-120) / 30)**2) * np.exp(-abs(y-96)/135)
    grime[:512, :512] -= streaks * (32 + field(155, 7)[:512, :512] * 11)
    grime[:512, :512] += np.maximum(field(28, 26)[:512, :512] - .85, 0) * 15
    grime[:512, 512:896] *= .48
    rgb = np.asarray(base) + grime[:, :, None]
    surface = rgb[y0:y0+h, x0:x0+w]
    ry, rx = np.mgrid[:h, :w]
    edge = np.minimum.reduce([rx, w-rx, ry, h-ry])
    patches = field(82, 91)[:h,:w] + field(323, 303)[:h,:w]*.42
    moss = np.clip(1.3 + patches*.62 - edge*.074, 0, 1)[:, :, None]
    surface += moss * ((69, 84, 37) - surface + grain[:h,:w,None]*10)
    wet = (patches < -1.16) & (edge > 15)
    surface[wet] *= (.58, .62, .68)
    material = np.array(orm)
    material[y0:y0+h, x0:x0+w, 1][wet] = 62
    h = np.asarray(height.filter(ImageFilter.GaussianBlur(1.1))) + grain * 1.5
    dy, dx = np.gradient(h)
    normal = np.stack((-dx, dy, np.full_like(h, 23)), axis=2)
    normal /= np.linalg.norm(normal, axis=2, keepdims=True)
    return [Image.fromarray(np.clip(a, 0, 255).astype('uint8')) for a in
            (rgb, 127.5 + normal * 127.5, material)]


vertices, indices = [], []
side = 0


def rotate(p):
    x, y, z = p
    return ((-x, y, -z), (z, y, -x), (x, y, z), (-z, y, x))[side]


def unit(v):
    return v / np.linalg.norm(v)


def face(tile, points, uv=None):
    a, b, c = np.array(points[:3], dtype=float)
    tangent = unit(b - a)
    normal = unit(np.cross(tangent, c - a))
    u, v, w, h = tiles[tile]
    start = len(vertices)
    for p, (s, t) in zip(points, uv or [(0, 1), (1, 1), (1, 0), (0, 0)]):
        vertices.append((*rotate(p), *rotate(normal), *rotate(tangent), -1, (u + s*w)/size, (v + t*h)/size))
    indices.extend([start, start+1, start+2])
    if len(points) == 4:
        indices.extend([start, start+2, start+3])


def panel(tile, x, y, z, w, h):
    face(tile, [(x, y, z), (x+w, y, z), (x+w, y+h, z), (x, y+h, z)])


def beam(tile, p, q, width, depth=None):
    a, b = np.array(p), np.array(q)
    axis = unit(b-a)
    across = unit(np.cross(axis, (0, 0, 1) if abs(axis[2]) < .95 else (1, 0, 0)))
    u, v = across * width/2, np.cross(axis, across) * (depth or width)/2
    offsets = [-u-v, u-v, u+v, -u+v]
    face(tile, [a+r for r in reversed(offsets)])
    face(tile, [b+r for r in offsets])
    for i, r in enumerate(offsets):
        s = offsets[(i+1) % 4]
        face(tile, [a+r, a+s, b+s, b+r])


def slab(tile, x, y, z, w, h, d):
    beam(tile, (x, y, z), (x, y+h, z), w, d)


def window(x, y, z, top):
    # The brickwork stops at the opening. Return the edges into the dark inset frame.
    for l, b, r, t in [(0, 0, .9, 3), (2.1, 0, 3, 3), (.9, 0, 2.1, .65), (.9, 2.45, 2.1, 3)]:
        face("brick", [(x+a-1.5, y+c, z) for a, c in [(l,b), (r,b), (r,t), (l,t)]],
             [(l/3, 1-b/3), (r/3, 1-b/3), (r/3, 1-t/3), (l/3, 1-t/3)])
    corners = [(x-.6,y+.65), (x+.6,y+.65), (x+.6,y+2.45), (x-.6,y+2.45)]
    for i, (a,b) in enumerate(corners):
        c,d = corners[(i+1)%4]
        face("shade", [(a,b,z), (c,d,z), (c,d,z-.19), (a,b,z-.19)])
    panel(rng.choice("000123"), x-.6, y+.65, z-.19, 1.2, 1.8)
    slab("iron", x, y+1.5, z-.15, 1.2, .066, .08)
    slab("stone", x, y+.54, z, 1.49, .12, .43)
    # Raised sash, sill drip edge and worn stone keys.
    panel("iron", x-.022, y+.65, z-.12, .044, 1.8)
    panel("shade", x-.66, y+.49, z+.01, 1.32, .05)
    if top:
        for i in range(1, 6):
            t = math.pi*i/6
            beam("iron", (x,y+2.18,z+.045), (x+.59*math.cos(t),y+2.18+.4*math.sin(t),z+.045), .033)
        for i in range(12):
            a, b = i*math.pi/12, (i+1)*math.pi/12
            def arc(t, r, depth):
                return x+r*math.cos(t), y+2.18+.68*r*math.sin(t), z+depth
            face("teal", [(x,y+2.18,z+.012), arc(a,.61,.012), arc(b,.61,.012)])
            face("cream" if i in (5,6) else "stone",
                 [arc(a,.60,.09), arc(a,.79,.09), arc(b,.79,.09), arc(b,.60,.09)])
            face("stone", [arc(a,.79,.09), arc(a,.79,0), arc(b,.79,0), arc(b,.79,.09)])
    else:
        slab("stone", x, y+2.45, z, 1.47, .17, .24)
        face("cream", [(x-.085,y+2.43,z+.13), (x+.085,y+2.43,z+.13),
                       (x+.14,y+2.66,z+.13), (x-.14,y+2.66,z+.13)])
        if y == 0:
            slab("stone", x, 2.62, z, 1.65, .075, .38)
            for u in (-.69, .69):
                slab("stone", x+u, .6, z, .13, 1.86, .16)
            for i in range(7):
                slab("iron", x-.51+.17*i, .66, z+.025, .023, .88, .025)
            slab("iron", x, 1.49, z+.025, 1.23, .046, .05)
        if rng.random() < .13:
            slab("zinc", x, y+.67, z+.13, .86, .42, .61)
            panel("vent", x-.39, y+.73, z+.44, .42, .3)
            panel("fan", x+.06, y+.73, z+.44, .3, .3)
        elif rng.random() < .085:
            for k in range(2):
                beam("wood", (x-.77,y+.82+k*.84,z+.06), (x+.74,y+1.26+k*.67,z+.06), .2, .065)


def services(x, z):
    # A service entrance on the end wall, with meter boxes and a loop of conduit.
    slab("teal", x, .58, z+.13, .59, .93, .26)
    panel("vent", x-.24, .69, z+.265, .48, .29)
    panel("paper", x-.17, 1.06, z+.27, .16, .28)
    for k in range(2):
        u = x-.16+k*.32
        slab("zinc", u, 1.65, z+.09, .27, .38, .18)
        panel("iron", u-.087, 1.79, z+.19, .174, .16)
        slab("iron", u, 1.5, z+.11, .047, .16, .047)
        slab("rust", u, 0, z+.12, .06, .58, .06)
        for i in range(8):
            def lead(t):
                return u+.49*t, 2.03+.7*t-.31*math.sin(math.pi*t), z+.12+.12*math.sin(math.pi*t)
            beam("iron", lead(i/8), lead((i+1)/8), .03)
        beam("iron", (u+.49,2.73,z+.12), (u+.49,2.73,z), .04)


def entrance(z):
    panel("brick", -1.5, 0, z, 3, 3)
    panel("teal", -.94, .15, z+.075, 1.88, 2.45)
    for sign in (-1, 1):
        x = sign*.47
        panel("0", x-.37, 1.11, z+.085, .74, 1.22)
        panel("iron", x-.36, .34, z+.085, .72, .62)
        slab("cream", sign*.13, .86, z+.1, .035, .36, .06)
        slab("stone", sign*1.03, 0, z+.14, .21, 2.57, .41)
        slab("teal", x, .39, z+.095, .61, .5, .04)
        slab("rust", x, .75, z+.125, .32, .07, .04)
        for h in (.18, 2.34):
            slab("cream", sign*1.03, h, z+.15, .31, .14, .49)
        beam("iron", (sign,2.52,z+1.04), (sign,2.94,z), .04)
        # Caged lights on short projecting brackets.
        slab("iron", sign*1.03, 1.95, z+.43, .06, .06, .29)
        slab("cream", sign*1.03, 1.69, z+.54, .12, .25, .12)
        for h in (1.66, 1.93):
            slab("iron", sign*1.03, h, z+.54, .19, .04, .19)
        slab("iron", sign*1.03, 1.7, z+.61, .016, .24, .018)
        for h in (.12, .85):
            beam("iron", (sign*1.1,h,z+.39), (sign*1.1,h-.14,z+1.06), .045)
        slab("iron", sign*1.1, 0, z+1.06, .045, .74, .045)
    slab("teal", 0, 2.53, z+.55, 2.56, .12, 1.17)
    slab("stone", 0, -.26, z+.28, 2.48, .44, .7)
    slab("stone", 0, -.35, z+.88, 2.48, .42, .5)
    slab("teal", 0, 2.42, z+1.13, 2.62, .2, .1)
    slab("cream", 0, 2.43, z+1.19, 2.62, .025, .025)
    panel("plaque", -.24, 2.34, z+1.21, .48, .36)
    for x, y, tilt in [(-.58,1.31,-.05), (-.34,1.12,.03), (1.22,1.06,.02)]:
        d = z+.1 if x < 0 else z+.01
        face("paper", [(x,y,d), (x+.22,y+tilt,d), (x+.22-tilt,y+.32+tilt,d), (x-tilt,y+.32,d)])


# Per-axis attachment of each piece to the source grid. Positive indices and zero
# are cells. Rotate local bay indices and edge anchors with the four facades.
LOW, HIGH, FIXED, STRETCH = -1, -2, -3, -4
ranges = []


def piece(x, y, z):
    ranges.append([len(vertices), len(indices), x, y, z])


def facade(slot, floor):
    bays = 5 if side % 2 == 0 else 4
    if side in (0, 1):
        if slot >= 0:
            slot = bays-1-slot
        elif slot in (LOW, HIGH):
            slot = HIGH if slot == LOW else LOW
    piece(*[(slot, floor, LOW), (HIGH, floor, slot),
            (slot, floor, HIGH), (LOW, floor, slot)][side])


def escape():
    # Landings flank the ladder opening. Alternate the steep flights.
    for floor in range(1, 6):
        y = floor*3+.46
        slab("iron", -4.5, y-.1, 6.35, 4.65, .1, .7)
        for x in (-6.25, -2.75):
            slab("iron", x, y-.1, 7.04, 1.16, .1, .68)
            beam("iron", (x,y-1,6), (x,y,7.27), .08)
        for h in (0, .96):
            slab("iron", -4.5, y+h, 7.36, 4.65, .055, .065)
        for i in range(21):
            slab("iron", -6.8+i*.23, y, 7.36, .03, 1, .03)
        for x in (-6.8, -2.2):
            slab("iron", x, y+.96, 6.68, .06, .055, 1.36)
            for i in range(5):
                slab("iron", x, y, 6.1+i*.25, .035, 1, .035)
        if floor < 5:
            sign = (-1)**floor
            for z in (6.74, 7.29):
                beam("rust", (-4.5-1.25*sign,y,z), (-4.5+1.25*sign,y+3,z), .11, .065)
            for i in range(1, 13):
                slab("iron", -4.5+sign*2.5*(i/13-.5), y+3*i/13, 7, .23, .055, .62)
        facade(LOW, floor)


def vines(center, z, length):
    for branch in range(-4, 5):
        x = center + branch*.26
        for i in range(int(length*rng.uniform(.36, 1)/(1+.42*abs(branch))*9)):
            x += rng.uniform(-.09, .09)
            y = 18.73-i*.11
            d = z+(.26 if i < 9 else .10)+rng.random()*.09
            r = rng.uniform(.09,.21)
            for sign in (-1, 1):
                a = x+sign*r*.7
                face(rng.choice(["ivy", "moss", "ivy", "sage"]),
                     [(a,y-r,d), (a+r,y+.03,d+.033), (a,y+r*.73,d-.04), (a-r,y+.06,d)])


def stack(x, y, z, radius, height, tile="rust"):
    """Flue with a folded rim and a dark opening."""
    def point(i, r, h):
        angle = math.tau*i/10
        return x+r*math.sin(angle), y+h, z+r*math.cos(angle)

    for i in range(10):
        for material, r, h, top, end in [(tile,radius,0,radius,height),
                                        ("stone",radius*1.14,height-.09,radius*1.14,height),
                                        ("stone",radius*1.14,height,radius*.81,height)]:
            face(material, [point(i,r,h), point(i+1,r,h), point(i+1,top,end), point(i,top,end)])
        face("shade", [point(i,radius,height-.04), point(i+1,radius,height-.04), (x,y+height-.04,z)])


def roof_details():
    # The stairwell has its own flashings, door hardware, brickwork and extractor.
    panel("brick", -5.6, 18, -.395, 3.2, 2.45)
    panel("vent", -3.09, 19.55, -.37, .46, .38)
    panel("vent", -4.37, 19.48, -.37, .74, .34)
    for x in (-4.61, -3.39):
        slab("iron", x, 18, -.355, .08, 2.19, .13)
    slab("iron", -4, 20.12, -.355, 1.29, .08, .13)
    slab("stone", -4, 18, -.26, 1.35, .12, .48)
    slab("zinc", -3.62, 18.91, -.33, .2, .04, .1)
    slab("iron", -4, 20.61, -2, 3.56, .055, 3.56)
    stack(-4.75, 20.65, -2.6, .18, .83, "zinc")
    # Aerial and drooping service line to the tank frame.
    slab("iron", -2.74, 20.65, -1.6, .055, 2.68, .055)
    beam("iron", (-3.54,23.12,-1.6), (-1.94,23.12,-1.6), .038)
    for i in range(6):
        x, r = -3.47+i*.29, .6-i*.077
        beam("zinc", (x,23.13,-1.6-r), (x,23.13,-1.6+r), .021)
    for i in range(10):
        def wire(t):
            return -2.74+4.74*t, 21.63-1.23*t-3.1*t*(1-t), -1.6+.6*t
        beam("iron", wire(i/10), wire((i+1)/10), .021)
    slab("rust", .06, 18, -3.12, 1.46, 1.44, .75)
    panel("brick", -.67, 18, -2.74, 1.46, 1.44)
    slab("stone", .06, 19.44, -3.12, 1.64, .13, .9)
    for x in (-.38,.06,.5):
        stack(x, 19.57, -3.12, .16, .6)
    # Ducts carry on behind the roof units. Hoops break up the straight runs.
    slab("zinc", -1.7, 18.15, 1.16, 3.03, .48, .47)
    slab("zinc", -3.04, 18.15, .41, .47, .48, 1.66)
    for x in (-2.67, -1.7, -.73):
        slab("iron", x, 18.12, 1.16, .045, .54, .52)
    # Tank access ladder, outlet and a shutoff wheel.
    for x in (2.76, 3.24):
        slab("iron", x, 18, -.23, .052, 5.94, .054)
        for h in (20.6, 22, 23.45):
            slab("iron", x, h, -.47, .05, .06, .48)
    for i in range(18):
        slab("rust", 3, 18.25+.31*i, -.23, .49, .034, .047)
    stack(3, 18, -2, .17, 2.55, "zinc")
    beam("zinc", (3,18.43,-2), (3,18.43,1.43), .24)
    slab("zinc", 3, 18, 1.43, .24, .54, .24)
    slab("iron", 3, 18.53, .74, .047, .28, .047)
    for i in range(8):
        def wheel(j):
            return 3+.19*math.cos(j*math.pi/4), 18.81, .74+.19*math.sin(j*math.pi/4)
        beam("rust", wheel(i), wheel(i+1), .035)
    for i in (0,2):
        beam("rust", wheel(i), wheel(i+4), .028)


def overgrowth(x, z):
    # Low patches bridging the coping and the hanging vines. Keep each clump inside its own bay.
    for i in range(15):
        u, v = x+rng.uniform(-.88,.88), z+rng.uniform(-.15,.18)
        r = rng.uniform(.14,.31)
        face(rng.choice(["ivy", "moss", "sage"]), [(u-r,18.69,v), (u,18.72,v+r),
                                                  (u+r,18.7,v), (u,18.82,v-r)])
        for sign in (-1, 1):
            face("moss", [(u-.05,18.68,v), (u+.05,18.68,v), (u+sign*r,18.73+r,v-.08)])


def tank():
    for s in (-1, 1):
        for t in (-1, 1):
            slab("iron", 3+s, 18, -2+t, .16, 2.63, .16)
            beam("iron", (3+s,18,-2+t), (3-s,20.56,-2+t), .09)
            beam("iron", (3+s,18,-2+t), (3+s,20.56,-2-t), .09)

    def ring(tile, y, r, h, top):
        def point(i, height, radius):
            angle = i*math.tau/24
            return 3+radius*math.sin(angle), height, -2+radius*math.cos(angle)
        for i in range(24):
            face(tile, [point(i,y,r), point(i+1,y,r), point(i+1,y+h,top), point(i,y+h,top)])
    ring("iron",20.52,1.56,.19,1.56)
    ring("wood",20.7,1.48,2.94,1.48)
    for j in range(6):
        ring("iron",20.77+j*.54,1.515,.063,1.515)
    ring("rust",23.62,1.68,.87,.08)
    ring("iron",23.54,1.69,.09,1.69)
    for i in range(12):
        a = i*math.tau/12
        beam("rust", (3+1.68*math.sin(a),23.64,-2+1.68*math.cos(a)),
             (3+.08*math.sin(a),24.52,-2+.08*math.cos(a)), .04)
    slab("iron",3,24.45,-2,.17,.18,.17)


def building():
    global side
    for side in range(4):
        bays, z = (5,6) if side % 2 == 0 else (4,7.5)
        for i in range(bays):
            x = 3*(i-(bays-1)/2)
            for floor in range(6):
                if side == 0 and x == floor == 0:
                    entrance(z)
                else:
                    window(x, 3*floor, z, floor == 5)
                if side in (1, 3) and i == 0 and floor == 0:
                    services(x+.98, z)
                facade(i, floor)
            panel("stone", x-1.5, -2, z, 3, 2)
            facade(i, LOW)
            slab("rust", x, 18, z-.12, 3, .53, .24)
            facade(i, HIGH)
        for y, h, d, tile in [(0,.34,.1,"stone"), (2.91,.16,.17,"stone"), (14.91,.12,.17,"stone"),
                              (17.99,.1,.25,"stone"), (18.09,.21,.33,"iron"), (18.3,.12,.46,"stone"),
                              (18.53,.14,.41,"stone")]:
            slab(tile, 0, y, z-.025, 3*bays+d-.05, h, d)
            if y == 2.91 or y == 14.91:
                slab("teal", 0, y-.065, z-.025, 3*bays+.09, .067, .14)
            facade(STRETCH, LOW if y < 3 else HIGH)
        for i in range(5*bays):
            slab("stone", i*.6-1.5*bays+.3, 18.09, z+.14, .19, .17, .17)
            facade(i // 5, HIGH)
        if side == 0:
            escape()
            for u in (-6.14, -5.6):
                slab("iron", u, 1.65, z+1.41, .052, 1.84, .053)
            for i in range(6):
                slab("rust", -5.87, 1.7+i*.29, z+1.41, .54, .034, .046)
            facade(LOW, LOW)
        slab("rust", 1.5*bays-.32, 0, z+.08, .11, 18, .13)
        facade(HIGH, STRETCH)
        for i in range(6):
            slab("iron", 1.5*bays-.32, 3*i+.4, z+.073, .21, .075, .19)
            facade(HIGH, i)
        overgrowth(1.5*bays-1, z)
        vines(1.5*bays-1, z, 8)
        facade(HIGH, HIGH)
        overgrowth(-1.5*bays+1, z)
        vines(-1.5*bays+1, z, 4)
        facade(LOW, HIGH)
        overgrowth(.54, z)
        vines(.54, z, 2.4)
        facade(FIXED, HIGH)

    side = 0
    slab("roof", 0, 17.86, 0, 14.96, .14, 11.96)
    piece(STRETCH, HIGH, STRETCH)
    tank()
    roof_details()
    slab("rust", -4, 18, -2, 3.2, 2.45, 3.2)
    slab("stone", -4, 20.45, -2, 3.46, .16, 3.46)
    panel("teal", -4.57, 18, -.39, 1.14, 2.12)
    for x, z in [(-3, 2), (-.6, 2), (5, 3)]:
        slab("zinc", x, 18, z, 1.63, 1, 1.27)
        for i in range(8):
            panel("iron", x-.7, 18.12+i*.092, z+.64, 1.07, .047)
        for i in range(2):
            u = x-.38+i*.76
            slab("iron", u, 19, z, .61, .055, .66)
            face("fan", [(u-.3,19.06,z+.3), (u+.3,19.06,z+.3), (u+.3,19.06,z-.3), (u-.3,19.06,z-.3)])
    piece(FIXED, HIGH, FIXED)


def save(images):
    data = bytearray()
    views, accessors = [], []

    def view(blob):
        data.extend(bytes(-len(data) % 4))
        views.append(dict(buffer=0, byteLength=len(blob), byteOffset=len(data)))
        data.extend(blob)
        return len(views)-1

    def attribute(array, kind, component=5126, **extra):
        accessors.append(dict(bufferView=view(array.tobytes()), componentType=component,
                              count=len(array), type=kind, **extra))
        return len(accessors)-1

    verts = np.array(vertices, dtype='<f4')
    assert np.isfinite(verts).all()
    pos = verts[:, :3]
    attrs = dict(POSITION=attribute(pos, "VEC3", min=pos.min(0).tolist(), max=pos.max(0).tolist()),
                 NORMAL=attribute(verts[:,3:6], "VEC3"), TANGENT=attribute(verts[:,6:10], "VEC4"),
                 TEXCOORD_0=attribute(verts[:,10:], "VEC2"))
    primitive = dict(attributes=attrs, material=0, indices=attribute(np.array(indices, dtype='<u4'), "SCALAR", 5125))
    maps = []
    for im in images:
        buf = io.BytesIO()
        im.save(buf, "JPEG", quality=94, subsampling=0)
        maps.append(dict(bufferView=view(buf.getvalue()), mimeType="image/jpeg"))
    data.extend(bytes(-len(data) % 4))
    mat = dict(name="Courtyard", normalTexture=dict(index=1), occlusionTexture=dict(index=2),
               pbrMetallicRoughness=dict(baseColorTexture=dict(index=0), metallicRoughnessTexture=dict(index=2)))
    doc = dict(asset=dict(version="2.0"), scene=0, scenes=[dict(nodes=[0])], nodes=[dict(mesh=0, name="Wohnhaus")],
               meshes=[dict(primitives=[primitive])], materials=[mat], textures=[dict(source=i) for i in range(3)],
               images=maps, buffers=[dict(byteLength=len(data))], bufferViews=views, accessors=accessors)
    doc["extras"] = dict(b3dGrid=dict(pitch=3, cells=[5, 6, 4], begin=[1, 1, 1], end=[2, 5, 2],
                                       min=[4, 3, 3], max=[16, 20, 16], ranges=ranges))
    meta = json.dumps(doc).encode()
    meta += b' ' * (-len(meta) % 4)
    header = struct.pack("<4s4I", b"glTF", 2, 28+len(meta)+len(data), len(meta), 0x4e4f534a)
    glb = header + meta + struct.pack("<I4s", len(data), b"BIN\0") + data
    assert len(glb) <= 6 << 20
    out.parent.mkdir(exist_ok=True)
    out.write_bytes(glb)
    print(len(vertices), "vertices,", len(indices)//3, "triangles,", len(glb), "bytes")


if __name__ == "__main__":
    images = textures()
    building()
    save(images)
