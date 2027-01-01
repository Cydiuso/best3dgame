# CLAUDE.md – guide for best3dgame

@AGENTS.md

Own engine in C++20 + Vulkan 1.3, game and dedicated server, Windows and Linux.
Source code, comments, logs, file formats, command line, server API, documentation and commit messages are
**in English**. The user interface (everything the player sees: menus, HUD, chat messages of the game, editor) is
multilingual: the English text stands in the source and is the key, every further language is one file
(assets/lang, so far German; core/Text.h). For users see [README.md](README.md).

## Project rules (always follow)

1. **Multiplayer in every feature.** Everything that changes the game state must work online:
   the server is authoritative, the client predicts and reconciles. A feature is only done when it runs
   locally *and* with `best3dgame_server` (protocol, server logic, saving in the `WorldStore`).
   Pure visuals (particles, animation) may stay client-side but must look the same for all players.
2. **Windows and Linux must both work.** Prefer standard C++ and functions that exist on both platforms
   (`std::filesystem`, `std::chrono`, `std::thread`, Vulkan without platform extensions).
   Platform code only where there is no other way – then encapsulated (`core/System`, `platform/Window*`,
   `net/Socket`) and with `#ifdef _WIN32` both branches complete. No new dependencies without asking;
   under Linux there are so far only SDL3, FreeType, fontconfig, under Windows SDL3 for the gamepads alone (zlib licence,
   FetchContent, platform/Gamepads); plus stb_image (third_party/stb, one header file,
   public domain) for reading image files and Jolt Physics (MIT, loaded via CMake FetchContent v5.5.0, in b3d_common:
   physics of felled trunks, world/LogPhysics) and Luau (MIT, FetchContent 0.751, only VM and compiler, in b3d_common:
   scripts of projects, logic/Script).
3. **Understandable for humans.** Clear names, short functions, comments explain the *why* and units
   (m, s, radians). No trick code without explanation. Follow the style of the existing files. Everything in the
   source is English, also the texts the player sees – they go through `tr()` (rule 9).
4. **Performance must always be good.** Goal: well below 16 ms per frame also on mid-range GPUs,
   server tick (60 Hz) without spikes, packets ≤ `kMaxPacketSize` (1400 B).
   **Warn** before building in something that can noticeably cost performance (e.g. geometry built anew per frame,
   many draw calls, large allocations in the frame, overdraw, O(n²) over players/trees, more network traffic), and
   name alternatives. Measure with `--frames` after changes to the renderer.
5. **Consistent visual design.** New content must fit the rest: colors, light, fog, proportions,
   UI colors from `UiColor` (src/ui/Ui.h).
6. **Art design:** stylized, comic-like, a bit like Diablo 3 – but somewhat more serious. Strong but not garish
   colors, clear silhouettes, surfaces that look hand-painted instead of photorealism, slightly exaggerated
   proportions of equipment, rich shadows. No kitsch, no neon. The colors may be strong, varied and imaginative
   (palette roughly like Valheim: golden lights, blue-green shadows, blue haze in the distance, violet evenings,
   deep blue nights – via the color grading per time of day, ColorGrading).
7. **The interface is scalable.** All UI dimensions in units of `uiScale()` (continuous: window height / 720 times
   the setting "Interface size" 50–130 %, never larger than the layout fits into the window – 960 x 540 units). Check
   new pages at 50 % and 130 % (`--ui "next Interface size; ..."`), nothing may run over panels; no fixed pixel
   sizes, no assumption of integer scales. Texts differ in length per language: check both (`--lang de`), size
   buttons by their label where it matters.
8. **Server API for everything.** What the server can do (game mechanic, debug function, setting) and what it knows
   (health, resources, time of day, enemies, match ...) gets a command or a query in the server API where possible
   (table `Server::adminCommands` in src/server/ServerChat.cpp, with arguments and description). That way the AI in
   the chat (tools/mcp, tool `server_command`) and later a mod can use it.

9. **Every displayed text is translatable.** Write it in English and pass it through `tr("...")` / `trf("... {}", x)`
   / `trn(one, many, count)` (core/Text.h); in tables mark it with `trKey("...")` and translate where it is shown
   (`tr(def.name)`). Add the German text to assets/lang/de.txt (`"English" = "Deutsch"`) and run
   `python tools/lang.py` – it must report 0 missing. Only the client translates: the server and shared code hand
   texts for the players on as English packed text (`packText`, shown with `trText`, logged with `plainText`). Never
   build a sentence from translated fragments by `+` – one pattern with placeholders, so a language can reorder it.
   Only Latin-1 characters (the font has no others).
10. **Simple, logical folder structure – not more files than needed.** Code lives in the folder of its layer
   (src/core, ui, editor, game, ...); a subfolder only for a group of files that belong together and will grow (e.g.
   src/editor/ui: the building blocks of the editor's interface – theme, icons, dimensions, menus, drop-down list),
   not deeper than that. New code goes into the existing file of its topic first (e.g. a new kind of context menu
   entry in EditorPopup.cpp). A new file only for a topic of its own that is large enough to stand alone (several
   hundred lines), a building block several places use (ui/TextEdit, editor/ui/EditorDropList), or when a file grows
   past ~1000–1500 lines – then split it by topic. No files for a single small function, no header for one struct.
   Every file says at its top what it holds.
11. **A project stands on its own; an example is only a project.** Nothing of a genre goes into the engine – only
   building blocks any project can use (nodes, values of characters and cameras, screen runes, assets, templates). Every
   built-in example must be something a user could rebuild by hand in the editor from an empty project: its
   project.txt, runes, templates and map, nothing else – if an example needs something the editor cannot make or a
   rune cannot say, that is a missing building block, not a reason for special code, and never a switch in the
   engine that turns a genre on. Never put an example in place of a project (missing, broken, rune with errors): the
   project runs with what works and the players are told (Server::projectProblems_). What the rules of a match may
   want to do gets a node (rule 8 gives it to the server API too: the API is for tools and the AI, runes are how a
   project uses it).
   **The defense has been moved out of the engine** (it used to be the engine), in four steps: (1) rounds, the
   "ready" vote and what a phase tells the players are runes of the example "Verteidigung" (its runes GameMode and
   Hud, the action "Bereit" of its character); (2) its nexus is a structure – a thing with health from a template of
   the project that its rules place and that enemies get the order to attack (rules/Structure.h); (3) beds and
   building pieces are structures too: a template says whether it stands free or in the 2 m grid, its collision box,
   that players place it (build mode of the game) and what that costs, how many there may be, whether its owner
   starts at it and can lie in it; (4) items, recipes and gathering spots are templates of the base types "item",
   "recipe" and "gather" (rules/Equipment.h ItemCatalog, rules/Crafting.h, rules/Resources.h) – a match has the items
   of its project and no others; races and factions are templates "race" and "faction" the same way
   (rules/Race.h: the engine has one neutral figure and building blocks with neutral names – build, face, hair, clothes,
   colors –, what a race or a figure looks like and can do is the project's, no peoples in the engine; rules/Faction.h:
   names, colors and camps of the sides are the project's). Plants went the same way: a species of tree
   is a template "plant" (world/Plants.h: two generic ways to grow, the rest numbers and colors), and without one
   nothing grows. The engine knows no nexus, bed, wall, workbench, wood or stone axe any more, only
   built-in looks a template may choose - and no model file of its own. There is no free play any more (it was once the engine, then the built-in
   project "Freies Spiel"; removed on 2026-12-11): a world without a project is a flat bare ground - no
   items, no rules, no sides (Project::none; test runs) -, every new world plays a project, and
   a new project starts empty. Factions, camps and computer opponents are properties any project may name ("sides
   factions", "opponents 1"); who fights whom beyond that is a rule (node "Set team of the player"). There is no
   list of systems a project switches on any more – what a project has follows from its templates and runes; never
   bring one back. The settings of a world that only the example read went the same way afterwards: rounds,
   difficulty and preparation time are settings its project defines (logic/Project.h ProjectSetting: a name and
   options with numbers; the menu "New world" shows those of the chosen project, the node "Setting of the world"
   reads what was chosen) – the engine has no setting of a world that only one kind of game needs. The landscape
   went the same way: the shape of the land (hills, dunes, steps, mountains), lakes, rivers, plants, pond, grass, what
   the ground is made of (templates "material" per place), what lies on it (templates "detail"), the animals of the air,
   weather and the length of day and night are values of a template "landscape" the project names (Project::landscape; a scene from a seed names one too), and a setting may
   set a value of any template without a rune (project.txt: setting ... sets "TEMPLATE.field"). The size of the
   player area is said by the project too (Project::areaMeters, or one of its settings: areaSetting). What used to be
   named after the defense and means any match is named so: --match, --debug-match, MatchState, MatchView,
   rules/Match.h, ServerMatch.cpp, match.txt (the older names of the options, of the API command and of the save file
   still work). "Defense" now only names the example. The menu of a match (Esc) went the same way: it is always
   a screen rune (event "Draw the menu", nodes of the category "Menu"; game/ScreenGraph.h) – every project draws its
   own with its options and its colors, a project without one and a world without a project get runes of the built-in package
   "Standard" (assets/packages/standard). The engine has no menu in C++, only pages a rune may open (key bindings,
   bag). A building block is made once: runes use and run other runes ("Run a rune" with the
   variables a rune marks as pins), packages hold building blocks for several projects: runes, templates (plants,
   landscapes, items, types ...), the images, models and sounds they name, words (folder "packages" beside "projects";
   built in: assets/packages/standard and natur, whose plants, details and landscapes the examples share). They are named
   "@PACKAGE/NAME", and a template of the project may stand in for one (`replaces`, "Make it my own") - a package is no
   project, and a project never uses another project. What is still to do on this way stands in [docs/TODO.md](docs/TODO.md) – read it before such
   work and keep it current.

## Building and testing

```sh
./build.sh                 # Linux Release -> build/linux-Release/  (build.bat under Windows)
./build.sh Debug           # with Vulkan validation, if installed
build-android.bat          # build the Android APK, install it on the phone and start it (./build-android.sh; android/README.md)
```

See [the automated quality workflow](docs/quality.md) for engine tests, project checks, image comparisons and timings. Add `--hidden` to
every test run of game and editor (not written out in the examples below): then no window appears on the screen
(Linux: SDL's "offscreen" video driver, Windows: the window is never shown) and nothing pops up over what the user is
doing – rendering and `--screenshot` work as usual, and the window has exactly the size of a test run (1280 x 720,
editor 1600 x 900; a desktop with window rules may resize a visible one). Leave it out when the window itself is the
subject (`--fullscreen`, display mode, presentation, several windows) and **for requested on-screen measurements**: a hidden run draws to a
surface without a screen, and not every GPU offers that – on the developer's machine it then runs on the integrated GPU
instead of the NVIDIA card (the log line "GPU: ..." says which one), so its frame times say nothing about the real one.

Essential commands (`$B` = build/linux-Release; every flag and recipe is in docs/testing, see below):

```sh
B=build/linux-Release
$B/best3dgame --project Verteidigung --alone --frames 200 --screenshot /tmp/shot.bmp  # its landscape, local; exit 2 = validation errors
$B/best3dgame --frames 60 --menu --page options --screenshot /tmp/menu.bmp
$B/best3dgame --project Verteidigung --alone --frames 120 --novsync --stop-npcs --time 13 --cam X Y Z YAW PITCH --screenshot /tmp/v.bmp
$B/best3dgame_server --world /tmp/testworld --port 27999 &  # network test
$B/best3dgame --connect 127.0.0.1:27999 --bot --frames 400 # reports prediction corrections and ping
printf 'B3DAI 1 state' | nc -u -w1 127.0.0.1 27999        # server API directly (any command of adminCommands)
XDG_DATA_HOME=/tmp/ed $B/best3dgame_editor --new custom --frames 90 --novsync --script "place light.torch -8 -4; save" \
  --screenshot /tmp/e.bmp
python tools/lang.py                                        # translations: must report 0 missing
```

Rules for every test run:

- Data of test runs (worlds, projects, scenes) always into a test folder with `XDG_DATA_HOME=FOLDER` (Windows:
  `LOCALAPPDATA`, set only for game, server and editor), settings with `XDG_CONFIG_HOME` – otherwise they end up with
  the user's own. Delete test projects afterwards. A new player key per run; `--key 32HEX` continues.
- Runs with `--screenshot` compute with fixed 1/60 s per frame (pixel-identical, reproducible); without it in real time.
  Online movement with `--realtime`, otherwise the client runs away from the server.
- Test runs take over the user's saved graphics levels – for comparisons give `--shading`, `--shadows`,
  `--render-scale` explicitly. The output names ms per frame and the GPU time; use visible runs only for requested display measurements.
- Targeted testing only reproducibly: build the scene in the test project (`--project
  tools/testprojects/landscape --alone`, its scene Testland) and look there with `--cam`; compare before/after with the same commands.
- Look at screenshots (BMP, convert to PNG) to check visuals. Check UI pages at 50 % and 130 % and with `--lang de`.
- Test runs are English unless `--lang CODE`; menus by script with `--ui "click LABEL; next LABEL; ..."`.
- Loops with option lists in `bash -c` (the Bash tool runs zsh, which does not split `$o`).
- End the server with SIGINT/SIGTERM, not with `pkill -f`. Ports: only 8172–8191 are available.
- A real keyboard, the mouse in the game and window behavior cannot be checked in test mode – ask the user.

Where the details are (read the file of the topic before testing it):

- [docs/testing/game.md](docs/testing/game.md) – all flags of the game: time of day and weather, graphics levels,
  post-processing, color tables, trees and trunk physics, combat, the match flags (`--match`, `--ready`,
  `--debug-match`, `--gather`, `--craft`, `--place`, `--act`, `--rest`), chat and AI, NPC, test world, model viewer,
  water, ground, ambience, torches and lights, sound, worlds and world codes, hosting; measuring (GPU per section,
  `--skip`, phone, `--cam-turn`, flicker), `--ui` scripts, language checks.
- [docs/testing/editor.md](docs/testing/editor.md) – the editor's test mode and its `--script` steps (scene, objects,
  asset browser, project selection, panels, themes, options, playing from the editor).
- [docs/testing/projects.md](docs/testing/projects.md) – projects: logic and template script steps, settings of a
  world, an empty project, items/recipes/gathering spots, structures, the look of enemies, guards, a map in the project.
- [docs/testing/examples.md](docs/testing/examples.md) – the built-in examples "Sprunglauf" (jump and run), "Pixelsprung"
  (a jump and run in 2D: a map in 2D, game/FlatView), "Runen"
  (**use it for tests of runes and the editor**), "Rennen" (racing), "TicTacToe" (2D: a screen rune of buttons and circles, lists)
  and "Funkstille" (survival in the rain: a village of shapes, a pistol with a lamp, a title picture).
- [docs/CONCEPT.md](docs/CONCEPT.md) – the concept of the defense.
- [docs/TODO.md](docs/TODO.md) – open work towards a generic engine (what of a game still sits in the engine, how
  projects could share building blocks) and other things left open; add to it what a task leaves undone.

## Architecture

Details per folder (classes, data flow, formats, limits): [docs/architecture.md](docs/architecture.md) – read the part
of the folder you change. Every source file says at its top what it holds.

```text
src/core/      Log, CommandLine, System (time, paths, processes), Text (tr/trf/trn, languages), InputCode
src/math/      Vec3/Mat4, noise, random – deterministic, the same on client and server
src/platform/  Window (Win32 / SDL3, extra windows, own title bar), Input + gamepad, AudioDevice (WASAPI / SDL3)
src/audio/     Mixer (spatial voices, audio thread), SoundBank + SoundSynth (procedural sounds)
src/net/       Socket (UDP), Protocol (messages), NetClient, Content (templates, models and map from the server)
--- shared (b3d_common, also in the server) ---
src/world/     World from the seed: Terrain, Heightmap, Water (lakes, rivers), Trees, Grass, Felling (felled plants,
               LogPhysics with Jolt), PropPhysics (loose objects), Details (what lies on the ground and lives in the air), WorldSettings, DayCycle, Wind
src/logic/     Visual logic and projects: templates, runes (graphs compiled to bytecode, LogicVm), node catalog
               (LogicNodes), scripts in Luau instead of a graph (Script, docs/scripts.md), Project files; four sides: match (server), character, camera, screen (the HUD or a game in 2D)
src/rules/     Rules shared by server and prediction: PlayerMovement, PlayStyle (characters, cameras, driving),
               CharacterGraph, SideScroller, Structure, Match, Resources, Crafting, Equipment, Pathing, Combat,
               Race, Faction, NpcAi, DriveAi
src/scene/     Scene (maps: terrain, assets, volumes, roads, shapes, blocks, pickups), LiveObjects, Prefabs
--- game only ---
src/game/      Game (main loop, screens, HUD; GameUi), Player + prediction, RemotePlayers, Bindings, MatchView,
               GameAudio, SkyLight, GrassField, CameraGraph, ScreenGraph, ModelViewer, TouchControls
src/ui/        Ui (immediate mode widgets, UiColor), TextEdit, CharacterScreen, ItemIcons
src/editor/    best3dgame_editor: one class in files by topic (projects, tabs, scene, assets, logic, history,
               play in the editor, export as a finished game: docs/export.md ...); src/editor/ui its building blocks (theme, icons, layout, popups, drop-down list)
src/models/    Procedural models (figures, trees, vehicles, enemies, structures, props), glTF reader, project models
src/effects/   Purely visual client effects: torch fire, combat, trees, vehicles, grass trail, ambience
src/renderer/  Vulkan renderer: vulkan/ (context, pipelines, buffers), passes/ (one per object kind, post-processing),
               lighting/ (shadows, point lights, terrain shadow, scene copy), overlay/ (2D text, font)
src/server/    Server (60 Hz tick; ServerMatch, ServerStructures, ServerLogic, ServerRunes, ServerChat = server API),
               WorldStore (saving), HostedServer (server thread in the game), AiRunner
shaders/       GLSL (common.glsl, shadow.glsl), compiled by CMake into embedded .inc files
tools/         mcp (AI in the game chat), server-ui (web interface), Python generators (lang.py, race_track.py, plant_templates.py,
               race_rules.py, jump_level.py, pixel_art.py, example_projects.py, defense_rules.py, tictactoe_rules.py, menu_rules.py,
               funkstille.py, cover_pictures.py, test_model.py)
assets/        lang, the example projects with their maps, models and images (copied to examples/ beside the programs, none in
               them), packages (embedded), icons (SVG), terrain textures
```

`b3d_common` (CMake) contains everything game **and** server need – no Vulkan, no window there.
`b3d_server` (Server, WorldStore, HostedServer) is linked by `best3dgame_server` and by the game.
When hosted the server runs in a second thread: server code must not share global state with the game.

### Network model (details: header comment in src/net/Protocol.h)

- UDP, own messages, increase `kProtocolVersion` on every format change. Default port 8172 (the user only has
  8172–8191 available). Dual-stack socket: IPv6 and IPv4, IPv4 internally as `::ffff:a.b.c.d`.
- The client sends commands (`PlayerCommand`, 60/s) including all unconfirmed ones; the server simulates with the
  **same** `simulatePlayer()` and sends snapshots. The client reconciles and simulates open commands anew.
- Actions (move an item, axe blow, a click on a button) run as `PlayerAction` with a sequence number, are repeated until confirmed; the
  server sends the complete state back. No reliability layer.
- Therefore build new game mechanics like this: rules in shared code (`src/rules`, `src/world`, part of `b3d_common`),
  the server executes and distributes, the client predicts (if needed) and shows; the local game uses the same rules.
- The world comes completely from the seed (`World`), only the changing state is transmitted (e.g. `FellingMsg`).
  Exception: worlds with a project – templates and map (scene) the client loads once when connecting (`net/Content`).
  A project with "content installed" (project.txt) sends none of its map and files: every player has the project, the
  server only sends checksums to compare (no download limit then).

### Renderer (details: docs/architecture.md "Renderer" and src/renderer)

- Vulkan 1.3 without render passes (dynamic rendering), synchronization2, MSAA 1/2/4, sRGB swapchain, colors linear.
  Depth is reversed (1 = near, 0 = far, test "greater"); shadow maps keep the normal depth.
- The scene goes into an HDR image (RGBA16F, linear). Every world shader ends with `grade()`; self-luminous things
  without it. Then bloom and post.frag (tonemap, color tables, vignette, dithering), the HUD afterwards untouched.
  No `normalize(0)`, `mod(x, 0)`, `pow(<0, y)`: NaN shows as black or bloom-smeared spots.
- Two passes of the scene when the scene copy is needed: nothing may write depth in the second pass.
- Shaders are compiled by CMake into `<name>.inc` and embedded – enter new shaders in `SHADERS` (and if needed
  `RAY_SHADOW_SHADERS`) in CMakeLists.txt. Shadows: Ray, Map or Off, shaders in three variants (`shaderFor`,
  `sunVisibility()`) – it must look good in all three modes.
- Push constant layouts in C++ and GLSL must match exactly (comments point it out).

## Conventions

- C++20, `#pragma once`, 4 spaces, ~120 characters per line, classes `PascalCase`, methods `camelCase`,
  members with `_` suffix, constants `kName`. Designated initializers for Vulkan structs.
- Language: identifiers, comments, log messages, file formats (keywords and keys), command line flags, editor script
  steps, console commands and the server API are English. Texts the player sees (menus, HUD, chat messages of the
  game, UI labels such as the asset categories or the names of nodes and properties in the editor) are English in the
  source and translated when displayed (rule 9, core/Text.h; same text with another meaning: context after "##",
  e.g. `tr("Jump##stat")`). Where a thing has a key and a name, the key is for files and the name is the English
  text that gets translated (NodeDef/PinDef/PropertyDef/SideField key + name, asset keys, race/faction keys). Content
  of projects and scenes (names of templates, phases, objects, messages of the logic) is data and not translated; the
  built-in example projects are German – except the words of their menus, which are those of the package "Standard"
  (English, with its language file: a project or package translates the texts of its screen rune by lang/CODE.txt).
- Commit messages in English (older commits up to 2e078b5 are German).
- UI building blocks (src/ui/Ui.h): a few fixed levels -> `choice` with `position`/`count` (arrow buttons at fixed
  spots, dots show the level; lists ascending, stop at the ends); on/off -> `checkbox`; many values (e.g. minutes) ->
  `slider` with `step`.
- Errors: `fatal("...")` for unrecoverables (shows a dialog, exits), otherwise `logInfo`.
- Texts are UTF-8 (sources are compiled with `/utf-8` or `-finput-charset=UTF-8`).
  The HUD font can only do Latin-1 (0x20–0xFF) – use no other characters in the interface or in a language file
  (a few typographic ones are drawn as similar ones: dashes, quotes, bullet – latin1Glyph).
  Font styles: `FontStyle::Regular` (text), `Bold` (buttons, sections), `Title` (serif, large titles).
- Enter new source files in CMakeLists.txt (`COMMON_SOURCES` or `SOURCES`).
- Platform code: `#ifdef _WIN32 ... #else ... #endif`, keep both branches complete.
- Linux peculiarity: SDL text input only with a focused text field (`Window::requestTextInput`), otherwise input
  methods like IBus swallow the keys.
- `index.html` is an old three.js prototype and not part of the build.
- `tools/server-ui`: offer new server options or console commands there too (`buildLaunch` in server.mjs,
  `ServerForm.jsx`). The log lines "joined", "left the server" and "running on UDP port" in Server.cpp are read
  there – only change their format together. Check: `npm run build && npm start`.
