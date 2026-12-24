#!/usr/bin/env python3
"""Writes a project for every built-in example into the user's projects folder, freshly from the current build.

Each one is named "EXAMPLE (wird ersetzt)": the name says that the next run replaces it - changes made to it are lost
(copy it under another name in the editor to keep them). Run it after a change to an example, so these projects show
what the examples are now. It uses the editor's test mode (new-project ...; save), so the projects are exactly what
"New project" with that example as its start would make.

    python tools/example_projects.py               # build/Release (Windows) or build/linux-Release
    python tools/example_projects.py --build DIR   # another build folder

Only folders named "... (wird ersetzt)" are touched; worlds played with these projects stay.
"""
import argparse
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

# The examples by their names (new-project NAME EXAMPLE of the editor)
EXAMPLES = ["Verteidigung", "Sprunglauf", "Pixelsprung", "Runen", "Rennen", "TicTacToe", "Funkstille"]
MARK = " (wird ersetzt)"  # what makes these projects recognizable: the next run replaces them


def data_dir() -> Path:
    """The folder the game keeps its data in (core/System.cpp userDataDir, plus "best3dgame")."""
    if os.name == "nt":
        return Path(os.environ["LOCALAPPDATA"]) / "best3dgame"
    xdg = os.environ.get("XDG_DATA_HOME", "")
    return (Path(xdg) if xdg.startswith("/") else Path.home() / ".local" / "share") / "best3dgame"


def main() -> int:
    root = Path(__file__).resolve().parent.parent
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--build", type=Path,
                        default=root / "build" / ("Release" if os.name == "nt" else "linux-Release"))
    args = parser.parse_args()
    editor = args.build / ("best3dgame_editor.exe" if os.name == "nt" else "best3dgame_editor")
    if not editor.exists():
        sys.exit(f"no editor at {editor}: build it first")

    projects = data_dir() / "projects"
    projects.mkdir(parents=True, exist_ok=True)
    # The editor runs with a data and settings folder of its own (a test run must not change the user's settings or
    # the state of their editor); what it made is moved into the user's projects afterwards
    with tempfile.TemporaryDirectory() as scratch:
        env = dict(os.environ, LOCALAPPDATA=scratch, XDG_DATA_HOME=scratch, XDG_CONFIG_HOME=scratch)
        made = Path(scratch) / "best3dgame" / "projects"
        for example in EXAMPLES:
            name = example + MARK
            # (hidden: no window pops up; the editor saves the new project and ends after a few frames)
            run = subprocess.run([str(editor), "--hidden", "--frames", "20", "--novsync",
                                  "--script", f'new-project "{name}" {example}; save'], env=env,
                                 capture_output=True, text=True, encoding="utf-8", errors="replace")
            if not (made / name / "project.txt").exists():
                print(f"{name}: FAILED", run.stdout[-2000:], run.stderr[-2000:], sep="\n")
                return 1
            shutil.rmtree(projects / name, ignore_errors=True)
            shutil.move(str(made / name), str(projects / name))
            # (the editor embeds the cover under the name of the example only: the copy gets it as its own picture)
            shutil.copyfile(root / "assets" / "projects" / example.lower() / "cover.jpg", projects / name / "preview.jpg")
            print(f"{name}: written")
    print(f"in {projects}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
