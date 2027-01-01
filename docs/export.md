# Exporting a project as a finished game

The editor writes a project as a folder that can be zipped and given to anybody: the game under its own name with its own
icon, without the editor, the engine's menus or the project's sources. Menu "Export game ..." or the project page, "Export".
Always for the system the editor runs on: an editor under Windows makes a game for Windows, one under Linux a game
for Linux.

A window over the workspace asks for name, icon, version, who made it and the folder that gets the folder of the game. "With a server program"
adds the dedicated server. The project is saved first, the export runs beside the editor and can be cancelled.

## What a project says

`project.txt`, all lines optional:

```text
game title "Cannon Balls"        # name of the program, its window and its saves; without: the name of the project
game icon "Icon.png"             # an image of its folder "images"; without: the middle of the picture of the project
game version "1.0"               # for people, for the properties of the program and for joining, see "Versions"
game author "Somebody"
game without "sounds/Draft*"     # stays out too: paths in the project, "*" stands for a part of a name, a folder for all in it
```

A square picture of 256 pixels or more with clear edges makes the best icon.

## What is in the folder

| | |
| --- | --- |
| `NAME.exe` (Linux: `NAME`) | the game program with name, version and icon; Linux also `icon.png` and `NAME.desktop` |
| `NAME Server.exe` | the dedicated server, if chosen; its worlds lie in `worlds` beside it |
| `game.txt` | which game this is, see below |
| `game.pak` | the project in one file, see "The pack" |
| `lang/` | further languages of the engine, if there are any |
| `plugins/` | only the plugin the project names (docs/online.md) and the library of its service |
| `licences/` | notices of the libraries in the program, and LICENCE and CREDITS files of the project |
| `*.dll` (Linux: `libs/`) | the runtime of the C++ compiler (Linux: SDL) |
| `files.txt` | the list of all this, for the next export |

## The pack

`game.pak` (`src/core/Files.h`) holds:

- `game/`: project.txt, templates.txt, `runes`, `scenes`, `models` (.glb), `images`, `sounds` (.wav), `films` (.mjpg), `lang`
- `packages/`: packages of the user the project uses; those of the engine are in the program
- `textures/`: the standard pictures of the ground, only of the places the maps and landscapes of the project show without a
  picture of their own

The program mounts it at its start: whoever reads a file of the project with the functions of `core/Files.h` gets it out of the
pack, nothing is unpacked. Code that reads files of a project must therefore use them, not `std::ifstream`. Every file has a checksum,
a damaged one counts as missing. A pack that is cut off is refused at the start.

Scripts go in without their comments; every line keeps its number, so messages about errors still fit. They stay text and
the program compiles them, as in the editor: a server sends scripts to its players, and compiled code from strangers could
not be checked. The pack keeps curious players from the files and nobody changes one by accident. It is no encryption.

Everything else in the folder of the project stays out: tools, docs, sources, `.git`, drawings in other formats, notes. The
examples of the engine stay out as well.

What lies in `images`, `models`, `sounds` and `films` of the project all goes along, also what nothing names: a script may put a name
together. `game without` keeps such a file out.

**Exporting again** into the same folder replaces exactly the files `files.txt` lists. What others put there stays, such as
the worlds of a server. A folder that is not empty and holds no earlier export of this game is never touched.

The new game is written beside the folder (`NAME.exporting`) and put in place at the end: an export that is cancelled or
fails leaves the former one as it was, and nothing beside it. The former files go to `NAME.former` while the new ones move
in and come back if one of them cannot be moved (a game that still runs, a file another program holds).

**The runtime of the compiler** lies beside the program instead of being linked in: the plugins need it too, and all share
one. The build copies Microsoft's redistributable files to `redist/`; without that folder the export takes those the editor
runs with. Export with a release build, the debug runtime may not be passed on.

## game.txt

```text
name "Cannon Balls"
project "CannonBalls"
version "1.0"
```

With this file beside it the program (`src/logic/FinishedGame.h`) plays that project and nothing else:

- It starts at the title of the project. A project that draws no title begins with its match. Quitting the title ends the
  program; no way leads to the start page of the engine, to other projects or to the projects folder of a user.
- Saves, settings and cache lie in a folder with the name of the game (Windows: `%LOCALAPPDATA%\NAME`, Linux:
  `~/.local/share/NAME` and `~/.config/NAME`). It neither reads nor changes those of the engine or of another game.
- Hosting, joining by code, address or Steam work as in the engine, also between both - with the same files of the project
  if it says "content installed", see "Versions". Started or called by an invitation, a game without a title waits for the friend's match
  and says so if it cannot join, instead of ending.
- The options for tests work (`--hidden --frames N --screenshot FILE --ui "..." --connect ADDRESS`), `--project`, `--scene`
  and the pages of the engine do not. `--fps` shows the frame times, which a finished game hides.

A program of this kind without its `game.txt` or `game.pak` or with an unreadable one says so and ends. The
usual cause is a game started inside the zip file. Programs whose names begin with `best3dgame` never ask for the file.

## Versions

Two players fit together if their programs speak the same network protocol and, for a project with "content installed",
if their packs hold the same files. The pack has an identity for that, a checksum over all its files: exporting the same project
twice gives the same one, whatever `game version` says. The number is what people read: raise it with every export you give away.

- The list "Games in the network" shows games that do not fit too, at its end: `{game_problem}` says "Other version: 1.1, you have
  1.0", "Version 1.0 as well, but with other files" or "Another version of the game than yours" (one that says no number or
  speaks another protocol without one). The node "Game in the network" says with "Can be joined" whether it fits.
- The server refuses such a player with the same words, whichever way they come (code, address, an invitation).
- The engine itself has no such identity. Between it and a finished game the files are compared one by one while joining, and
  the message names the first that differs.

This is no protection against cheating: a changed program can say what it likes. The server computes the rules for all.

## Giving it to a friend

Zip the whole folder and send it. The friend unpacks it and starts the program; nothing is installed. What they may meet:

- **Windows warns** ("Windows protected your PC"), because the program is not signed: "More info", then "Run anyway". Only a
  bought certificate for signing prevents that. A virus scanner may look at the file for a while.
- **The firewall asks** the first time somebody hosts a match for others.
- **The graphics card needs Vulkan 1.3** (roughly: NVIDIA from GTX 900, AMD from RX 400, Intel from the 11th generation, with a driver
  of the last years). Otherwise the program says which driver to install.
- **The first start takes some seconds longer** while the driver prepares the shaders.
- Joining each other needs the same version of the game on both sides, see "Versions".
- Linux: the program needs a system about as new as the one it was built on, with FreeType, fontconfig and a Vulkan driver.

## Tests

`tools/test_export.cpp` (part of `tools/dev.py test --all`). Script steps of the editor: docs/testing/editor.md
"Exporting".
