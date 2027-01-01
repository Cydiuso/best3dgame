# best3dgame

An own game engine in C++20 with **Vulkan 1.3**: a game, an editor and a dedicated server for **Windows** and
**Linux** (X11 and Wayland); the game also runs on [Android](android/README.md).

![The editor: a scene in a landscape from a seed, with inspector and asset browser](docs/editor.jpg)

A game is a **project**: its rules, figures, cameras, HUD and menus are made in the editor from nodes ("runes") and
templates, without C++. Every project plays alone and online – the server decides, the client predicts. Seven examples
are built in:

| Project          | What it is                                                                                     |
|------------------|------------------------------------------------------------------------------------------------|
| **Verteidigung** | defend a nexus together against waves of creatures: gather, craft, build ([concept](docs/CONCEPT.md)) |
| **Sprunglauf**   | a jump and run seen from the side, in a level of blocks                                         |
| **Pixelsprung**  | a jump and run in 2D of pixel pictures: a ground with slopes and caves that can be dug away, slimes, crates |
| **Rennen**       | an arcade race over three laps against five computer players: car or kart, drifting, items     |
| **Runen**        | a small map that shows what runes can do: a door, a lift, a trap, an archer, a dash, a fireball |
| **TicTacToe**    | a game on the screen only, without a world                                                     |
| **Funkstille**   | survival in the rain: find batteries in an abandoned village, power the radio tower, hold out against the infected |

A project brings a map of its own or lets the seed of a world make its landscape (about 2 x 2 km between mountains, with
lakes and rivers as its template says), with day and night, weather and wind that are the same for all players. Sun shadows come from ray tracing
(if the GPU can do it) or shadow maps. The interface is English or German (Options → Display → Language).

## Building

**Linux** – packages for Arch/CachyOS:

```sh
sudo pacman -S --needed base-devel cmake ninja vulkan-headers vulkan-icd-loader shaderc sdl3 freetype2 fontconfig
sudo pacman -S --needed vulkan-validation-layers    # optional: debug builds with validation
```

Debian/Ubuntu: `build-essential cmake ninja-build libvulkan-dev glslc libsdl3-dev libfreetype-dev libfontconfig-dev`

```sh
./build.sh            # Release -> build/linux-Release/     (./build.sh Debug -> build/linux-Debug/)
```

**Windows** – Visual Studio 2022 (C++ workload, contains CMake and Ninja) and the
[Vulkan SDK](https://vulkan.lunarg.com/):

```bat
build.bat             :: Release -> build\Release\          (build.bat Debug -> build\Debug\)
```

**Android** – `build-android.bat` or `./build-android.sh`, see [android/README.md](android/README.md).

The first build downloads Jolt Physics and Luau (CMake FetchContent; both MIT licence), under Windows also SDL3 (zlib licence) for
the gamepads.
Playing with friends over Steam is an optional plugin that needs the Steamworks SDK: [docs/online.md](docs/online.md). Shaders are compiled into the programs. The build
folder holds `best3dgame`, `best3dgame_editor` and `best3dgame_server`.

## Playing

```sh
./build/linux-Release/best3dgame                      # Windows: build\Release\best3dgame.exe
./build/linux-Release/best3dgame --project Rennen     # straight to the title screen of a project
```

The main menu: **Singleplayer** (your worlds, **New world ...**), **Multiplayer** (connect to a server or
**Host a game ...**), **Character** (your name), **Options** (graphics, display,
sound, controls) and **Models** (a viewer for the built-in models). Until you choose a page it shows the worlds you
played last (one click continues) and your projects (a click starts a new world of one). A project's card shows the
picture `preview.png` / `preview.jpg` of its folder, otherwise the one the editor took of its scene (the built-in
examples come with one).

**New world** asks for the **project** the world plays, a name, a seed if the project makes its landscape from it (empty =
random; the same seed and settings give the same world), with the settings that project defines – *Verteidigung*, for example, has rounds,
difficulty, preparation time, the size of the area, the landscape (mountains, lakes, rivers, plants), the weather and
the length of day and night.
A world is its own save state (the world, your figure, equipment and bag); it saves every minute and when you leave.

### Controls

| Key              | Gamepad            | Action                                                     |
|------------------|--------------------|------------------------------------------------------------|
| W A S D / arrows | left stick         | walk                                                       |
| Mouse            | right stick        | look around                                                |
| Shift            | left stick pressed | sprint                                                     |
| Space            | A                  | jump                                                       |
| Left click       | RT                 | attack, fell a plant, build                                 |
| E                | X                  | pick up, use, lie down                                     |
| 1 – 6            |                    | quick bar                                                  |
| C                | Y                  | character: equipment, bag, crafting                        |
| G                | D-pad up           | build mode (Tab: next structure, R: turn, right click: tear down) |
| Tab              | Back               | player list (online)                                       |
| Enter            |                    | chat (online)                                              |
| Esc              | Start              | open the menu and pause single-player games                |
| F2, F3, F4, F9   |                    | debug: panel, coordinates, flying, stop the NPC            |
| F8               |                    | save a report of what is on the screen (picture, log, copy of the world) |

A project adds the keys of its character – in *Verteidigung* **V** votes "ready", **B** places your bed and **N**
moves the nexus; in *Runen* Q, F and R are dash, fireball and heal. What a key does depends on the project: a jump
and run steers with A/D and jumps with Space or W, a race drives with W/S, A/D and Space as the handbrake.
**Options → Controls** changes every key (key, alternative key, gamepad button). Xbox, PlayStation and
Switch Pro controllers and most generic ones work without setup, by cable or Bluetooth; hints show the buttons of the
controller in use (**Button pictures** there chooses others). One that is not recognised: put the public
[gamecontrollerdb.txt](https://github.com/mdqinc/SDL_GameControllerDB) beside the program.

The debug panel (F2) sets time of day, moon, clouds and wind – online for all players –, F3 copies
the command line that shows exactly this spot of this world again (project, seed, settings, camera), to report a bug.

### Files

| What                    | Where (Linux / Windows)                                                      |
|-------------------------|------------------------------------------------------------------------------|
| Settings, player key    | `~/.config/best3dgame/settings.txt` / `%LOCALAPPDATA%\best3dgame\settings.txt` |
| Worlds                  | `~/.local/share/best3dgame/worlds/NAME` / `%LOCALAPPDATA%\best3dgame\worlds\NAME` |
| Projects and packages   | `projects/NAME` and `packages/NAME` beside `worlds`                          |
| Further languages       | `lang/CODE.txt` next to the program: copy `lang/de.txt`, translate the right side of every line, name it in the line `language "..."` |
| Own sounds              | `sounds/NAME.wav` next to the program replaces the generated sound of that name (names: `src/audio/SoundBank.cpp`) |
| Own ground textures     | `textures/terrain/` next to the program (list: `assets/terrain/SOURCES.txt`)  |

## Making a game: the editor

```sh
./build/linux-Release/best3dgame_editor
```

The editor starts with the project selection: open a project of yours, or create one – empty or as a copy of an
example. Every document opens in a tab; **Save** (Ctrl+S) writes everything that changed, **Play (F5)** starts the game
with your changes – in the editor's window, in a window of its own, in full screen, or online with two players.
Ctrl+Z and Ctrl+Y undo and redo everywhere.

- **Project** – name, map (a scene, a landscape from the seed, or no world at all), the default character, camera and
  screen, the phases of the game mode, the settings a player chooses for a new world, the runes every match runs, and
  the packages it uses.
- **Scene** – a map in 3D (terrain, trees, models, blocks, roads, volumes, spawn points) or a map in 2D of pixel
  pictures. Enemies and structures of the project's templates are placed like any other asset.
- **Runes** – graphs of nodes you connect, like Blueprints in Unreal: a rule begins at an event, the white flow leads
  through actions, colored wires carry values. There are runes for the rules of a match (they run on the server), for
  a **character** (how the figure moves – on foot, as jump and run, or driving –, its keys and abilities), for a
  **camera** (first person, from behind, from the side, or a path of its own), for the **screen** (the HUD, the menu
  on Esc, the title screen – or the whole picture of a game in 2D), for moving objects of a scene and for the behavior
  of enemies. A rune can use and run other runes as building blocks.
- **Templates** – the things of a game as data: enemies, structures (with health, a cost, whether players place
  them), items, recipes, gathering spots, races and factions. A match has exactly the things of its project.
  **Materials** are templates too: your own images (color, normal map, height, roughness ...) as the surface of the
  shapes of a map - walls, floors, stairs - with a tile size in metres, so a plate is as large on every shape.
- **Screen** – arrange what the screen rune draws with the mouse, for several window shapes and interface sizes.
- **Asset browser** – everything the project consists of, in folders of your own: scenes, runes, templates, the
  assets of the engine, prefabs, your own models (`.glb` from Blender) and images (PNG, `.pix`).

**Packages** hold building blocks for several projects: runes, templates and their files. The built-in package
*Standard* brings the menus and the parts of the HUD (a project that draws no menu gets the one of *Standard*), *Natur*
brings trees and landscapes. The examples are projects like any other – to see how
something is made, open one in the editor.

Fellow players do not need the files of a project: whoever connects loads map, templates and images from the server.

**A finished game** for people without the editor: "Export game ..." in the menu writes a folder with the program under the
name of your game, its icon and everything it needs in one file. Zip it and send it: [docs/export.md](docs/export.md).

## Playing with friends

**Multiplayer → Host a game ...** starts a server inside the game for one of your worlds; you play along. The menu
of the game (Esc → Connection) shows the addresses your friends enter under Multiplayer:

- **Internet (IPv6)**, e.g. `[2001:db8::1]:8172` – without port forwarding, if both sides have IPv6 and the host
  allows incoming UDP 8172 in the router and the firewall (e.g. `sudo ufw allow 8172/udp`).
- **Home network (IPv4)**, e.g. `192.168.0.10:8172` – works right away in the same network; over the internet only
  with port forwarding of UDP 8172 (not with DS-Lite/CGNAT).
- Otherwise a VPN such as Tailscale: enter the VPN address of the host.

Without a port, 8172 applies. When the host ends, the world is saved and the others return to the main menu.

**Chat and AI:** Enter opens the chat. `/ki TEXT` addresses the AI, e.g. `/ki spawn two enemies in front of me` – it
is Claude Code on the host's machine and carries the request out through the server API. It needs a logged-in
Claude Code and Node.js: [tools/mcp/README.md](tools/mcp/README.md).

## Dedicated server

```sh
./build/linux-Release/best3dgame_server --world NAME --mode 1 --project Verteidigung --setting Runden=15 \
    [--port 8172] [--seed 1337] [--max-players 16] [--name "My server"] [--ai]
```

- `--mode 1 --project NAME` makes a new world a match of that project, `--setting NAME=NUMBER` chooses one of its
  settings - landscape, weather and length of the day are settings of the project too (`--setting Seen=3`) - or a
  value of a template (`--setting "Tal.lakes=3"`). `--help` lists everything, `--list-worlds` the worlds.
- Worlds lie under `worlds/NAME` next to the server (or at the path given to `--world`). For a project of your own
  the machine needs its folder `projects/NAME`.
- Console: `status`, `save`, `kick <id|name>`, `restart`, `ai on|off`, `quit`; `api help` lists the commands of the
  server API (state, spawning, time of day, settings ...). Ctrl+C saves and ends too.
- Open **UDP 8172** in the firewall.

**In the browser:** `tools/server-ui` (Node.js ≥ 20.19) chooses or creates a world, starts and stops the server,
shows the players and the console.

```sh
cd tools/server-ui && npm install && npm run build && npm start     # -> http://127.0.0.1:8190/
```

By default it is reachable only on this machine; `npm start -- --listen 0.0.0.0 --password SECRET` opens it to
others (without HTTPS: only in the home network or via a VPN). `--autostart` starts the server with the last settings,
`--server PATH` names another server program.

## Developing

Run `python tools/quality.py --only check` after configuring Release. See the [quality workflow](docs/quality.md)
for project tests, screenshot comparisons, frame budgets and shared Claude Code and Codex roles.
For individual checks, game, editor and server also support test mode.

```sh
./build/linux-Release/best3dgame --hidden --frames 200 --screenshot /tmp/shot.bmp
./build/linux-Release/best3dgame_server --world /tmp/testworld --port 8180 &
./build/linux-Release/best3dgame --hidden --connect 127.0.0.1:8180 --bot --frames 400
```

| Where                                        | What                                                          |
|----------------------------------------------|---------------------------------------------------------------|
| [CLAUDE.md](CLAUDE.md)                       | rules for changes, conventions, overview of the source folders |
| [docs/architecture.md](docs/architecture.md) | the architecture per folder: classes, data flow, formats      |
| [docs/scripts.md](docs/scripts.md)           | rules as a script (Luau) instead of a rune: the language, functions, limits |
| [docs/testing](docs/testing)                 | every flag of the test mode, for game, editor, projects and examples |
| [docs/TODO.md](docs/TODO.md)                 | open work                                                     |

```text
src/core, math, platform, audio, net     basics: system, window and input, sound, UDP protocol
src/world, rules, logic, scene           shared with the server: world from the seed, rules, runes and projects, maps
src/game, ui, models, effects, renderer  the game: main loop, prediction, interface, models, Vulkan renderer
src/editor                               best3dgame_editor
src/server                               server (60 Hz), saving of the worlds, server API
shaders, assets, tools                   GLSL, example projects and languages, MCP server, web interface, generators
```
