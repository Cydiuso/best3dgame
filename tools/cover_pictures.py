#!/usr/bin/env python3
"""Takes the covers of the built-in examples from the game itself: assets/projects/FOLDER/cover.jpg, 640 x 360, shown
where projects are listed (main menu of the game, project selection of the editor; logic/Project.h projectPicture).

Each cover is a scene of the example as anyone could play it: the game runs hidden with a camera, a time of day and
lines of the server API that put everyone in place (SCENES below), and what it draws is cropped, scaled down and graded
a little. Run it again when the look of the game has changed, then rebuild (the covers are embedded):

    python tools/cover_pictures.py                          # all of them, with the game in build/Release|linux-Release
    python tools/cover_pictures.py --only Rennen Runen      # only these examples
    python tools/cover_pictures.py --sheet covers.png       # and all seven side by side, to judge them together
    python tools/cover_pictures.py --raw FOLDER             # keep the uncropped pictures and the logs of the game

The server inside the game runs in real time while the pictures follow each other at a fixed 1/60 s, so nothing here
relies on when exactly something happens: the clock stands, vehicles are held, figures stand where they were put (or
have just begun to fall), enemies have the order to stay. Needs Pillow and NumPy (python tools/setup.py).
"""
import argparse
import os
import re
import shutil
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass, field
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
WINDOWS = os.name == "nt"
SIZE = (640, 360)        # of a cover
CAPTURE = (1920, 1080)   # what the game draws: three times as fine, for smooth edges
MAX_BYTES = 80_000       # of the file
# The best look of the renderer, the same on every machine
QUALITY = ("--shading 1 --shadows 2 --aa 4 --render-scale 100 --cloud-quality 2 --shafts 2 --reflections 2 --bloom 1 "
           "--ssao 1 --grading 1").split()
SETTLE = "settle"        # a step of a scene: wait until the server has had its time (Scene.settle)


@dataclass
class Scene:
    project: str                  # the example; its folder is the name in small letters
    flags: str                    # flags of the game: light, weather, camera
    steps: list = field(default_factory=list)  # steps of --ui (docs/testing/game.md), mostly lines of the server API
    must: str = ""                # text the log of the game must have, else once more
    after: int = 40               # the picture is taken so many frames after the last step
    settle: float = 0             # s of real time the step SETTLE waits for the server (e.g. for a countdown)
    hud: bool = False             # True: a map or game in 2D, which is drawn like the HUD - crop that away
    capture: tuple = CAPTURE
    crop: tuple = (0.5, 0.5, 1.0) # middle and width of the part shown, as shares of the picture
    pixels: bool = False          # pixel art: enlarge or shrink without blending
    exposure: float = 1.0
    contrast: float = 1.0
    saturation: float = 1.0
    vignette: float = 0.12        # how much darker the corners are


def api(*lines):
    """Steps that run lines of the server API in the console of the own server."""
    return [f"server {line}" for line in lines]


# The bend before the bridge: where the six vehicles are (x, z in m, heading in degrees) and which one each is
# (1 the car, 2 to 6 the karts with a human, an elf, an orc, a mossling, a sprout)
RACE = [(90.2, -34.2, -38, 1), (90.7, -43.3, -40, 1), (81.3, -44.4, -61, 4),
        (77.8, -51.5, -74, 1), (67.6, -47.8, -97, 3), (57.9, -49.9, -111, 1)]

# The scenes, in the order of the start page of a fresh installation
SCENES = [
    # The nexus attacked in the evening: a player in armor with an axe (items 10 to 15, worn with the keys of the bag)
    # in front of three creatures, the camp being built behind
    Scene("Verteidigung", "--time 17.6 --clouds 0.35 --cam 8.4 1.8 -69.6 -73 2 --cam-fov 54 --no-ambience",
          steps=["wait 30", *api(*(f"give 0 {item} 1" for item in range(10, 16))), "wait 12",
                 *(f"key {slot}" for slot in range(1, 7)),
                 *api("structure place Holzwand -9 -80 A", "structure place Holzwand -7 -80 B",
                      'structure place "Tür" -5 -80 C', "structure place Werkbank -5 -76",
                      "structure place Palisade -9 -69 D", "structure place Palisade -9 -67 E",
                      "structure place Palisade -9 -65 F",
                      "teleport 0 4.4 -72.0 0 -84", "spawn 3 0 9", "order 1 hold", "order 2 hold", "order 3 hold")],
          after=30, contrast=1.12, saturation=1.12),
    # In the air (put there twice: the picture then comes just after it began to fall) between the floating stones and
    # the next enemy
    Scene("Sprunglauf", "--time 15 --clouds 0.15 --cam -7.8 10.3 5.8 51 2 --cam-fov 50", must="in the air",
          steps=["wait 40", *["key right"] * 2, "key space", "wait 30",
                 *api("teleport 0 -3.8 0 11.5 90", "teleport 0 -3.8 0 11.5 90")],
          after=4, exposure=1.08),
    # At sunset before the open gate: the archer behind it, two balls of fire on their way
    Scene("Runen", "--time 19.5 --clouds 0.35 --cam 1.9 1.7 20.8 -13 2 --cam-fov 47",
          steps=["wait 40", *api("object 0 move 0 3 0 0.2", "teleport 0 0.3 17.4 0 8", "order 2 hold"), "wait 30",
                 *api("shoot 0 1.5 0 40", "shoot 0 0.5 0 40")],
          after=10),
    # Six vehicles in the bend before the bridge, against the evening sun
    Scene("Rennen", "--time 18.5 --clouds 0.35 --cam 98 4.6 -34 -70 -12 --cam-fov 56", settle=7,
          steps=["wait 40", "key space", SETTLE, *api(*(f"power {i} {power}" for power in (0, 4) for i in range(6))),
                 *api(*(f"teleport {i} {x} {z} 0 {yaw}" for i, (x, z, yaw, _) in enumerate(RACE))),
                 *api(*(f"figure {i} {figure}" for i, (*_, figure) in enumerate(RACE)))],
          after=20),
    # A round in progress
    Scene("TicTacToe", "", steps=["wait 40", *api(*(f"button 0 Feld {field}" for field in (5, 1, 3, 7, 4, 6)))],
          after=20, hud=True, capture=(2560, 1440), crop=(0.5, 0.475, 0.36), exposure=1.35, saturation=1.1),
    # A jump over the last slime to the crystal
    Scene("Pixelsprung", "--time 18.1", must="in the air",
          steps=["wait 40", "key space", "wait 30",
                 *api("teleport 0 67.5 0 17.6 90", "teleport 0 67.5 0 17.6 90")],
          after=4, hud=True, crop=(0.434, 0.42, 2 / 3), pixels=True, exposure=1.2, saturation=1.15),
    # The village at night in the rain: infected in the light of the lamp
    Scene("Funkstille", "--time 20.8 --rain 0.8 --mist 0.35 --cam 2.6 -1.3 8.4 -41 6 --cam-fov 53",
          steps=["wait 40", *api("teleport 0 -0.2 4 0 -32", "spawn 2 0 11", "order 17 hold", "order 18 hold")],
          after=30, exposure=1.8),
]


def grade(image, scene):
    """Light and colors of the picture as the scene says, a little darker toward the corners."""
    import numpy as np
    from PIL import Image
    c = np.asarray(image, dtype=np.float32) / 255.0 * scene.exposure
    c = 0.42 + (c - 0.42) * scene.contrast
    gray = (c @ np.array([0.30, 0.59, 0.11], np.float32))[..., None]
    c = gray + (c - gray) * scene.saturation
    c = np.where(c > 0.85, 0.85 + 0.15 * np.tanh((c - 0.85) / 0.15), c)  # bright parts fade out instead of clipping
    h, w = c.shape[:2]
    y, x = np.mgrid[0:h, 0:w]
    corner = ((x / w - 0.5) ** 2 + (y / h - 0.5) ** 2) / 0.5  # 0 in the middle, 1 in the corners
    c = c * (1 - scene.vignette * corner)[..., None]
    return Image.fromarray((np.clip(c, 0, 1) * 255 + 0.5).astype(np.uint8))


def script(scene, settle):
    """The steps for --ui and the frame of the picture: `after` frames after the last step."""
    steps = ["server clockstop 1"] + [f"wait {settle}" if step == SETTLE else step for step in scene.steps]
    waits = [int(step[5:]) if step.startswith("wait ") else 6 for step in steps]  # (from frame 10, one every 6 frames)
    return "; ".join(steps), 10 + sum(waits[:-1]) + scene.after


def capture(game, scene, folder):
    """Lets the game draw the scene with data and settings of its own; returns the picture."""
    from PIL import Image
    name = scene.project.lower()
    data = folder / f"data-{name}"
    env = dict(os.environ, LOCALAPPDATA=str(data), XDG_DATA_HOME=str(data), XDG_CONFIG_HOME=str(data))
    shot = folder / f"{name}.bmp"
    settle = max(6, round(scene.settle * 20))  # frames: how long one takes is only known after a run
    for _ in range(3):
        shutil.rmtree(data, ignore_errors=True)
        data.mkdir(parents=True)
        shot.unlink(missing_ok=True)
        steps, frames = script(scene, settle)
        command = [str(game), "--hidden", "--novsync", "--world", "Cover", "--match", "--project", scene.project,
                   "--name", "Cover", "--random", "1",
                   "--frames", str(frames), "--ui", steps, "--screenshot", str(shot),
                   "--test-size", *map(str, scene.capture), *QUALITY, *scene.flags.split()]
        if not scene.hud:
            command += ["--skip", "hud"]
        run = subprocess.run(command, env=env, capture_output=True, text=True, encoding="utf-8", errors="replace",
                             timeout=900)
        log = run.stdout + run.stderr
        (folder / f"{name}.log").write_text(log, encoding="utf-8")
        shutil.rmtree(data, ignore_errors=True)
        speed = re.search(r"validation errors, ([\d.]+) ms per frame", log)
        # (on a busy machine the connection inside the game times out: "Network: Timeout")
        if "Network: " in log or scene.must not in log or not shot.exists() or not speed:
            continue
        if settle * float(speed[1]) >= scene.settle * 1000:
            break
        settle = round(scene.settle * 1300 / float(speed[1])) + 6  # a faster machine than thought: once more, longer
    else:
        raise RuntimeError(f"{scene.project}: no picture (exit {run.returncode})\n{log[-1500:]}")
    with Image.open(shot) as source:
        image = source.convert("RGB")
    shot.unlink()
    image.save(folder / f"{name}.png")
    return image


def cover(image, scene):
    """The part of the picture the scene names, in the size of a cover."""
    from PIL import Image
    w = round(image.width * scene.crop[2])
    h = round(w * SIZE[1] / SIZE[0])
    x = min(max(round(image.width * scene.crop[0] - w / 2), 0), image.width - w)
    y = min(max(round(image.height * scene.crop[1] - h / 2), 0), image.height - h)
    part = image.crop((x, y, x + w, y + h))
    return grade(part.resize(SIZE, Image.NEAREST if scene.pixels else Image.LANCZOS), scene)


def save(image, path):
    """As a JPEG of the best quality that keeps to the size."""
    for quality in range(94, 60, -3):
        image.save(path, quality=quality, optimize=True, subsampling=0 if quality > 85 else 2)
        if path.stat().st_size <= MAX_BYTES:
            break
    return quality


def sheet(images, path):
    """The covers side by side as the cards of the menu show them: at full size, two per row."""
    from PIL import Image
    gap, columns = 12, 2
    rows = (len(images) + columns - 1) // columns
    out = Image.new("RGB", (columns * (SIZE[0] + gap) + gap, rows * (SIZE[1] + gap) + gap), (24, 28, 34))
    for i, image in enumerate(images):
        out.paste(image, (gap + (i % columns) * (SIZE[0] + gap), gap + (i // columns) * (SIZE[1] + gap)))
    out.save(path)


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--build", type=Path, default=ROOT / "build" / ("Release" if WINDOWS else "linux-Release"))
    parser.add_argument("--only", nargs="+", metavar="EXAMPLE", help="names of examples")
    parser.add_argument("--out", type=Path, default=ROOT / "assets/projects", help="write FOLDER/cover.jpg below this")
    parser.add_argument("--raw", type=Path, help="keep the pictures of the game and its logs in this folder")
    parser.add_argument("--sheet", type=Path, help="also write all covers there are side by side")
    parser.add_argument("--jobs", type=int, default=2, help="how many games run at the same time")
    args = parser.parse_args()
    game = args.build.resolve() / ("best3dgame.exe" if WINDOWS else "best3dgame")
    if not game.exists():
        sys.exit(f"no game at {game}: build it first (or --build DIR)")
    wanted = {name.lower() for name in args.only or []}
    if unknown := wanted - {scene.project.lower() for scene in SCENES}:
        sys.exit(f"no such example: {', '.join(sorted(unknown))}")
    scenes = [scene for scene in SCENES if not wanted or scene.project.lower() in wanted]

    with tempfile.TemporaryDirectory() as scratch:
        folder = args.raw.resolve() if args.raw else Path(scratch)
        folder.mkdir(parents=True, exist_ok=True)

        def make(scene):
            path = args.out / scene.project.lower() / "cover.jpg"
            path.parent.mkdir(parents=True, exist_ok=True)
            quality = save(cover(capture(game, scene, folder), scene), path)
            print(f"{scene.project}: {path} ({path.stat().st_size // 1000} KB, quality {quality})", flush=True)

        with ThreadPoolExecutor(args.jobs) as pool:
            for job in [pool.submit(make, scene) for scene in scenes]:
                job.result()
    if args.sheet:
        from PIL import Image
        paths = [args.out / scene.project.lower() / "cover.jpg" for scene in SCENES]
        sheet([Image.open(path).convert("RGB") for path in paths if path.exists()], args.sheet)
    return 0


if __name__ == "__main__":
    sys.exit(main())
