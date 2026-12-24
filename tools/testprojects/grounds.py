#!/usr/bin/env python3
"""Writes the two test projects "desert" and "ice" next to this file: landscapes with a ground of their own.

They prove that what the ground looks like is data of a project (templates "landscape" and "material", nothing in the
engine), and they are the pictures to look at after a change to shaders/terrain.frag (docs/testing/game.md). Every image
is computed here - tiles without seams, public domain. Run it with numpy and Pillow (tools/requirements.txt):

    python tools/testprojects/grounds.py
"""
import numpy as np
from pathlib import Path
from PIL import Image

HERE = Path(__file__).resolve().parent
N = 512  # pixels per edge of an image


# --- Patterns that repeat without a seam (periodic over the unit square) ------------------------------------------------

def noise(seed, cells, octaves=5, fall=0.5):
    """Smooth value noise 0..1, `cells` per edge in the coarsest layer (a number or one per axis: x, y)."""
    rng = np.random.default_rng(seed)
    cx, cy = (cells, cells) if np.isscalar(cells) else cells
    total, weight, amplitude = np.zeros((N, N)), 0.0, 1.0
    for _ in range(octaves):
        if max(cx, cy) > N // 2:
            break
        grid = rng.random((cy, cx))
        y, x = np.meshgrid(np.arange(N) * cy / N, np.arange(N) * cx / N, indexing="ij")
        ix, iy = x.astype(int), y.astype(int)
        fx, fy = x - ix, y - iy
        fx, fy = fx * fx * (3 - 2 * fx), fy * fy * (3 - 2 * fy)
        a, b = grid[iy % cy, ix % cx], grid[iy % cy, (ix + 1) % cx]
        c, d = grid[(iy + 1) % cy, ix % cx], grid[(iy + 1) % cy, (ix + 1) % cx]
        total += amplitude * ((a * (1 - fx) + b * fx) * (1 - fy) + (c * (1 - fx) + d * fx) * fy)
        weight += amplitude
        amplitude *= fall
        cx, cy = cx * 2, cy * 2
    total /= weight
    return (total - total.min()) / (total.max() - total.min())


def cells(seed, count, warp=0.0):
    """Stones or plates: distance to the edge between two cells (0 = on it), a random number per cell, and how far
    from the middle of its cell a pixel lies."""
    rng = np.random.default_rng(seed)
    px, py = rng.random(count), rng.random(count)
    tone = rng.random(count)
    y, x = np.meshgrid((np.arange(N) + 0.5) / N, (np.arange(N) + 0.5) / N, indexing="ij")
    if warp:
        x = x + warp * (noise(seed + 1, 6) - 0.5)
        y = y + warp * (noise(seed + 2, 6) - 0.5)
    first, second = np.full((N, N), 9.0), np.full((N, N), 9.0)
    owner = np.zeros((N, N), int)
    for i in range(count):
        dx = np.abs(x - px[i]) % 1.0
        dy = np.abs(y - py[i]) % 1.0
        d = np.hypot(np.minimum(dx, 1 - dx), np.minimum(dy, 1 - dy))
        nearer = d < first
        second = np.where(nearer, first, np.minimum(second, d))
        owner = np.where(nearer, i, owner)
        first = np.where(nearer, d, first)
    scale = np.sqrt(count)
    return (second - first) * scale, tone[owner], first * scale


def step(low, high, value):
    t = np.clip((value - low) / (high - low), 0, 1)
    return t * t * (3 - 2 * t)


def colors(value, stops):
    """Color ramp: stops of (position, 0xRRGGBB)."""
    at = [s[0] for s in stops]
    parts = [np.interp(value, at, [(s[1] >> shift & 255) for s in stops]) for shift in (16, 8, 0)]
    return np.stack(parts, -1)


def shade(picture, factor):
    return picture * factor[..., None]


def write(folder, name, picture, height):
    """Color image and height image (white = the surface) of a material."""
    folder.mkdir(parents=True, exist_ok=True)
    Image.fromarray(np.clip(picture, 0, 255).astype(np.uint8)).save(folder / f"{name}.jpg", quality=88)
    Image.fromarray((np.clip(height, 0, 1) * 255).astype(np.uint8)).save(folder / f"{name}_height.jpg", quality=90)


# --- Desert ---------------------------------------------------------------------------------------------------------------

def sand():
    """Ripples the wind has blown: long, slightly winding ridges, steep on one side."""
    y = np.arange(N)[:, None] / N
    phase = (y * 9 + 0.9 * (noise(3, 3, 3) - 0.5) + 0.25 * (noise(4, 9, 2) - 0.5)) % 1.0
    ridge = np.where(phase < 0.68, phase / 0.68, (1 - phase) / 0.32)
    ridge = ridge * ridge * (3 - 2 * ridge)
    broad, grain = noise(5, 4), noise(6, 128, 2)
    height = 0.2 + 0.5 * ridge * (0.5 + 0.5 * broad) + 0.12 * broad + 0.05 * grain
    tone = 0.5 * ridge + 0.35 * broad + 0.15 * grain
    return colors(tone, [(0, 0xA8622F), (0.35, 0xC27C42), (0.7, 0xD69A5C), (1, 0xE6B57A)]), height


def strata():
    """Layered rock: bands of ochre and rust with ledges, cut by upright cracks."""
    y = np.arange(N)[:, None] / N
    bend = 0.10 * (noise(11, 3, 4) - 0.5)
    layers = noise(12, (1, 11), 4, 0.6)
    rows = ((y + bend) % 1.0 * N).astype(int) % N
    band = layers[rows, np.arange(N)[None, :]]
    rough = noise(13, 12, 5)
    edge, tone, _ = cells(14, 26, 0.12)
    crack = 1 - step(0.02, 0.16, edge)
    height = np.clip(0.25 + 0.5 * band + 0.25 * rough + 0.08 * tone - 0.35 * crack, 0, 1)
    picture = colors(0.65 * band + 0.2 * rough + 0.15 * tone,
                     [(0, 0x7A3A20), (0.3, 0xA2522B), (0.5, 0xB9713A), (0.7, 0xC98B4E), (1, 0xDDB07A)])
    return shade(picture, 1 - 0.45 * crack), height


def clay():
    """Dried clay: plates with raised rims, dark gaps between them."""
    edge, tone, middle = cells(21, 34, 0.10)
    fine, _, _ = cells(22, 130, 0.08)
    gap = 1 - step(0.03, 0.13, edge)
    thin = (1 - step(0.02, 0.09, fine)) * 0.35
    rough = noise(23, 10, 5)
    height = np.clip(0.55 + 0.12 * step(0.1, 0.5, middle) + 0.15 * rough + 0.06 * tone - 0.55 * gap - 0.2 * thin, 0, 1)
    picture = colors(0.5 * tone + 0.5 * rough, [(0, 0xA5673C), (0.5, 0xBE8250), (1, 0xD6A170)])
    return shade(picture, (1 - 0.6 * gap) * (1 - 0.35 * thin)), height


def rubble(seed, stops, count=150, gap=0.55):
    """Broken stones of several sizes, light on top and dark in the gaps."""
    edge, tone, middle = cells(seed, count, 0.05)
    small, small_tone, _ = cells(seed + 5, count * 4, 0.03)
    stone = step(0.04, 0.4, edge)
    pebble = step(0.03, 0.35, small)
    rough = noise(seed + 9, 16, 4)
    large = tone > 0.35
    height = np.where(large, stone * (0.6 + 0.4 * tone), 0.45 * pebble * (0.5 + 0.5 * small_tone)) * (0.85 + 0.15 * rough)
    pick = np.where(large, tone, small_tone) * 0.7 + 0.3 * rough
    light = np.where(large, stone, 0.8 * pebble)
    return shade(colors(pick, stops), 1 - gap * (1 - light)), height


# --- Ice land --------------------------------------------------------------------------------------------------------------

def snow():
    """Snow the wind has packed: soft drifts, bluish in the hollows."""
    y, x = np.meshgrid(np.arange(N) / N, np.arange(N) / N, indexing="ij")
    drift = 0.5 + 0.5 * np.sin(2 * np.pi * (2 * x + 3 * y + 0.7 * noise(31, 3, 3)))
    broad, grain = noise(32, 4, 5), noise(33, 100, 2)
    height = 0.2 + 0.35 * drift * broad + 0.35 * broad + 0.06 * grain
    tone = 0.35 * drift + 0.5 * broad + 0.15 * grain
    return colors(tone, [(0, 0xB4BEDC), (0.4, 0xD3D9EC), (0.75, 0xEAECF7), (1, 0xFCFBFF)]), height


def ice():
    """Bare ice: deep blue with white cracks and trapped air."""
    edge, tone, _ = cells(41, 20, 0.22)
    fine, _, _ = cells(42, 90, 0.16)
    crack, hair = 1 - step(0.0, 0.10, edge), (1 - step(0.0, 0.06, fine)) * 0.5
    cloud = noise(43, 5, 5)
    height = np.clip(0.5 + 0.12 * tone + 0.12 * cloud - 0.25 * crack - 0.08 * hair, 0, 1)
    picture = colors(0.65 * cloud + 0.35 * tone, [(0, 0x3C6296), (0.45, 0x6B92C4), (0.8, 0x9DB9DF), (1, 0xC6D6EF)])
    white = np.clip(0.8 * crack + 0.6 * hair, 0, 1)[..., None]
    return picture * (1 - white) + np.array([232, 243, 248]) * white, height


def slate():
    """Dark blue-grey rock, split along slanting planes, with rime on its ledges."""
    y, x = np.meshgrid(np.arange(N) / N, np.arange(N) / N, indexing="ij")
    split = (3 * x + 7 * y + 0.8 * (noise(51, 4, 4) - 0.5)) % 1.0
    edge, tone, _ = cells(52, 30, 0.14)
    crack = 1 - step(0.02, 0.15, edge)
    rough = noise(53, 10, 5)
    height = np.clip(0.2 + 0.4 * split + 0.2 * rough + 0.2 * tone - 0.3 * crack, 0, 1)
    picture = colors(0.35 * split + 0.35 * rough + 0.3 * tone, [(0, 0x313C49), (0.45, 0x4B5A69), (0.8, 0x6B7C8B), (1, 0x8C9BA8)])
    rime = (step(0.72, 0.95, split) * step(0.4, 0.75, noise(54, 14, 4)))[..., None] * 0.8
    return shade(picture, 1 - 0.5 * crack) * (1 - rime) + np.array([214, 228, 238]) * rime, height


# --- The projects ----------------------------------------------------------------------------------------------------------

def material(name, image=None, tile=2.0, tint=0xFFFFFF, roughness=0.9, relief=40):
    lines = [f'template "{name}" material']
    if image:
        lines += [f'property "color_map" "{image}.jpg"', f'property "height_map" "{image}_height.jpg"']
    lines += [f'property "tile" {tile}', f'property "tint" #{tint:06X}', f'property "roughness" {roughness}',
              f'property "relief" {relief}']
    return "\n".join(lines) + "\n"


def stones(colors, top=None, boulders=0.12):
    """Two details of the landscape: stones and boulders in its colors (light, dark), top = what lies on some of them."""
    text = ""
    for name, look, smallest, largest, scattered in (("Stone", "stone", 0.1, 0.5, 1), ("Boulder", "boulder", 0.7, 1.6, boulders)):
        text += (f'template "{name}" detail\nproperty "look" {look}\nproperty "color" #{colors[0]:06X}\n'
                 f'property "second_color" #{colors[1]:06X}\nproperty "top_color" #{top or colors[0]:06X}\n'
                 f'property "top_share" {0.7 if top else 0}\nproperty "size_min" {smallest}\nproperty "size_max" {largest}\n'
                 f'property "scattered" {scattered}\nproperty "slopes" {2 if look == "stone" else 0}\n')
    return text


def plant(name, **values):
    """A species (base type plant); a text in quotes, a color as "#RRGGBB"."""
    return f'template "{name}" plant\n' + "".join(f'property "{key}" {value}\n' for key, value in values.items())


# What grows in the desert - three plants that are no trees (docs/testing/projects.md "Plants")
DESERT_PLANTS = [
    # A tall ribbed column with a few arms that turn upwards like a candelabra
    plant("Cactus", shapes=4, shape_seed=2, trunk_min=3.2, trunk_max=5, trunk_radius=0.27, trunk_tip=0.86, lean=2, crooked=0.008,
          roots=0, round_tips=1, crown_start=0.36, branches=3, branch_angle=74, branch_angle_top=66, branch_length=0.46,
          taper=0.5, branch_thickness=0.74, branch_tip=0.92, gnarl=0.01, rise=0, droop=0, turn_up=1, side_branches=0,
          leaf="none", bark="ribs", bark_color="#7F8A4C", furrow_color="#3D4A2B", spines=1, moss=0, wood_color="#B9B98A",
          size_min=0.6, size_max=1.3, shade=0.8, fellable=0),
    # A knee-high tangle of bare, sun-bleached twigs
    plant("Dry bush", shapes=3, shape_seed=1, trunk_min=0.4, trunk_max=0.6, trunk_radius=0.045, trunk_tip=0.5, lean=6, crooked=0.12,
          roots=0.5, stems=5, stem_spread=54, blocks=0, crown_start=0.45, branches=3, branch_angle=34, branch_angle_top=30,
          branch_length=0.75, taper=0.3, branch_thickness=0.8, gnarl=0.16, rise=0.03, droop=0, side_branches=3, side_angle=36,
          side_length=0.65, side_start=0.25, twigs=2, twig_angle=34, twig_length=0.6, leaf="none", bark="furrows",
          bark_color="#BD9C70", furrow_color="#84643F", moss=0, size_min=0.7, size_max=1.6, shade=0.9, fellable=0),
    # A slender leaning trunk under a rosette of long arching fronds
    plant("Palm", shapes=3, shape_seed=4, trunk_min=5.5, trunk_max=8, trunk_radius=0.2, trunk_tip=0.68, lean=9, crooked=0.05,
          roots=1.1, rise=0.03, branches=0, leaf="fronds", leaf_size=3.1, leaf_cards=10, droop=0.42, leaf_color="#55752F",
          through_color="#8C9A38", drops_leaves=0, bark="bands", bark_color="#8C6F4E", furrow_color="#4C3826", moss=0,
          size_min=0.8, size_max=1.25, shade=2.4, fellable=0),
]


def project(folder, name, about, landscape, materials, images):
    path = HERE / folder
    path.mkdir(exist_ok=True)
    (path / "project.txt").write_text(
        f"# best3dgame project for test pictures, written by tools/testprojects/grounds.py: {about}\n"
        "# Played by its path and without rules:\n"
        f"#   best3dgame --project tools/testprojects/{folder} --alone --cam 0 30 0 0 -8 --screenshot {folder}.bmp\n"
        f'name "{name}"\nlandscape "Land"\narea 0\nfeatures\n', encoding="utf-8", newline="\n")
    text = f"# Written by tools/testprojects/grounds.py: {about}\n" + 'template "Land" landscape\n'
    text += "".join(f'property "{key}" {value}\n' for key, value in landscape)
    (path / "templates.txt").write_text(text + "".join(materials), encoding="utf-8", newline="\n")
    for image, (picture, height) in images.items():
        write(path / "images", image, picture, height)


def main():
    project("desert", "Testwüste", "a red desert of dunes, with a ground of its own and no grass",
            [("mountains", "range"), ("mountains_from", 1700), ("mountain_height", 70), ("hills", "dunes"),
             ("hill_height", 22), ("hill_length", 170), ("inner_mountains", "single"), ("lakes", "none"), ("rivers", "none"), ("pond", 1),
             ("grass", 0), ("plant_density", "sparse"), ("weather", "sunny"),
             ("ground_flat", '"Sand"'), ("ground_bare", '"Clay"'), ("ground_plants", '"Dry ground"'),
             ("ground_steep", '"Red rock"'), ("ground_loose", '"Rubble"'), ("ground_shore", '"Wet clay"'),
             ("high_ground", 10000), ("far_plants", 0), ("water_color", "#2F6F66"), ("details", '"Stone 0.5, Boulder"'),
             ("plants", '"Dry bush 5, Cactus 2 | Cactus 3, Dry bush | Palm 4, Dry bush | Dry bush 4, Cactus | Dry bush"')],
            [stones((0xB4703F, 0x7E4424)), *DESERT_PLANTS,
             material("Sand", "sand", 3.2, relief=70),
             material("Clay", "clay", 3.0, relief=50),
             material("Dry ground", "clay", 2.4, 0xD9C2A6, relief=40),
             material("Red rock", "strata", 7.0, relief=260, roughness=0.85),
             material("Rubble", "rubble", 2.4, relief=120),
             material("Wet clay", "clay", 3.0, 0x9A7E68, roughness=0.4, relief=40)],
            {"sand": sand(), "strata": strata(), "clay": clay(),
             "rubble": rubble(61, [(0, 0x8A4A28), (0.4, 0xAE6C3C), (0.75, 0xC99056), (1, 0xDDB284)])})
    project("ice", "Testeis", "a land of snow and ice",
            [("mountains", "high"), ("hill_height", 26), ("hill_length", 230), ("step_height", 9), ("inner_mountains", "hills"), ("lakes", "some"), ("rivers", "none"), ("pond", 1),
             ("grass", 0), ("plant_density", "sparse"), ("weather", "changeable"),
             ("ground_flat", '"Snow"'), ("ground_bare", '"Ice"'), ("ground_plants", '"Trodden snow"'),
             ("ground_steep", '"Slate"'), ("ground_loose", '"Broken ice"'), ("ground_high", '"Fresh snow"'),
             ("ground_shore", '"Ice"'), ("high_ground", 260), ("far_plants", 0), ("water_color", "#2A5680"), ("details", '"Stone, Boulder"')],
            [stones((0x64748A, 0x3E4A5C), 0xF2F6FC),
             material("Snow", "snow", 4.0, relief=60, roughness=0.7),
             material("Ice", "ice", 3.5, relief=15, roughness=0.25),
             material("Trodden snow", "snow", 2.2, 0xC6CAD8, relief=60),
             material("Slate", "slate", 6.0, relief=220, roughness=0.75),
             material("Broken ice", "shards", 2.6, relief=130, roughness=0.5),
             material("Fresh snow", None, tint=0xF6F6FD, roughness=0.7)],
            {"snow": snow(), "ice": ice(), "slate": slate(),
             "shards": rubble(71, [(0, 0x7088B4), (0.4, 0x9DB0D3), (0.75, 0xC8D2E8), (1, 0xECEFFA)], 110, 0.45)})


if __name__ == "__main__":
    main()
