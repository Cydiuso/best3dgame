# CLAUDE.md – guide for best3dgame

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
   under Linux there are so far only SDL3, FreeType, fontconfig; plus stb_image (third_party/stb, one header file,
   public domain) for reading image files and Jolt Physics (MIT, loaded via CMake FetchContent v5.5.0, in b3d_common:
   physics of felled trunks, world/LogPhysics).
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
   building blocks any project can use (nodes, values of characters and cameras, HUD runes, assets, templates). Every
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
   of its project and no others. The engine knows no nexus, bed, wall, workbench, wood or stone axe any more, only
   built-in looks a template may choose, and the standard items of free play (worlds without a project). There is no
   list of systems a project switches on any more – what a project has follows from its templates and runes; never
   bring one back. The settings of a world that only the example read went the same way afterwards: rounds,
   difficulty and preparation time are settings its project defines (logic/Project.h ProjectSetting: a name and
   options with numbers; the menu "New world" shows those of the chosen project, the node "Setting of the world"
   reads what was chosen) – the engine has no setting of a world that only one kind of game needs.

## Building and testing

```sh
./build.sh                 # Linux Release -> build/linux-Release/  (build.bat under Windows)
./build.sh Debug           # with Vulkan validation, if installed
build-android.bat          # build the Android APK, install it on the phone and start it (./build-android.sh; android/README.md)
```

There are no automatic tests; checking is done with the test mode (runs headless without input). Add `--hidden` to
every test run of game and editor (not written out in the examples below): then no window appears on the screen
(Linux: SDL's "offscreen" video driver, Windows: the window is never shown) and nothing pops up over what the user is
doing – rendering and `--screenshot` work as usual, and the window has exactly the size of a test run (1280 x 720,
editor 1600 x 900; a desktop with window rules may resize a visible one). Leave it out when the window itself is the
subject (`--fullscreen`, display mode, presentation, several windows) and **when measuring**: a hidden run draws to a
surface without a screen, and not every GPU offers that – on the developer's machine it then runs on the integrated GPU
instead of the NVIDIA card (the log line "GPU: ..." says which one), so its frame times say nothing about the real one:

```sh
B=build/linux-Release
$B/best3dgame --frames 200 --screenshot /tmp/shot.bmp      # local; exit 2 = validation errors
$B/best3dgame --frames 60 --menu --screenshot /tmp/menu.bmp
$B/best3dgame --frames 60 --menu --page character --screenshot /tmp/page.bmp  # also multiplayer, options
                                                                    # (tabs: options-display, options-sound, options-controls)
$B/best3dgame --frames 60 --menu --page pause-options --screenshot /tmp/p.bmp # local, pause menu (also: pause,
                                                                               # debug = debug panel on the right)
# Time of day: --time HOURS (e.g. 22.5), --moon PHASE (0..1), --clouds B (0..1 fixed, -1 = weather changes),
# --cirrus M (cirrus clouds 0..1 fixed, -1 = change), --wind S (wind strength 0..1 fixed, 1 = storm, -1 = weather); with
# --connect the server sets it for everyone
# Mountains and far view: free camera above the valley, e.g. view across the forest to the mountains or at the foot
$B/best3dgame --frames 120 --novsync --stop-npcs --time 13 --clouds 0.5 --cam 0 60 200 0 8 --screenshot /tmp/valley.bmp
$B/best3dgame --frames 120 --novsync --stop-npcs --time 14 --cam 700 40 -700 40 2 --screenshot /tmp/foot.bmp
# Graphics levels for one run: --aa 1|2|4, --shadows 0|1|2|3 (off/ray tracing/shadow maps/shadow maps low),
# --render-scale P (render resolution 40..100 %, 0 = automatic: scene ~0.75 MPixel, upscaled + sharpened),
# --reflections 0|1|2 (water reflection off/simple/high), --cloud-quality 0|1|2 (clouds low/medium/high),
# --shafts 0|1|2 (light shafts off/simple/high; in the morning --time 8 look against the sun)
# Post-processing: --bloom 0|1, --ssao 0|1 (ambient occlusion), --grading 0|1 (color grading/LUT); look at them one by
# one with --post-view 1 (only occlusion) or 2 (only bloom), also debug panel "Image". Bloom at night at test torches:
$B/best3dgame --frames 60 --novsync --stop-npcs --time 22.5 --pos -16 37 --view 0 -5 --lights 16 --screenshot /tmp/b.bmp
# Editing color tables: --grading-export FOLDER writes the built-in ones per mood as strips (1024x32:
# grading.bmp = day, grading-golden-hour.bmp, grading-night.bmp); tune them in an image editor together with a game
# image, put them as textures/<same name>.png|.bmp next to the program; the log names at startup which tables apply.
# Compare moods over the day: --time 6.8 (morning), 13, 19.3 (evening, --view -80 3 against the sun), 22.5
$B/best3dgame_server --world /tmp/testworld --port 27999 &  # network test
$B/best3dgame --connect 127.0.0.1:27999 --bot --frames 400 # reports prediction corrections and ping
# Combat: two factions next to each other, one attacks (server reports "... defeated ...")
$B/best3dgame --connect 127.0.0.1:27999 --faction grove --pos 0 0 --frames 1500 &
$B/best3dgame --connect 127.0.0.1:27999 --faction iron --pos 1.2 0 --view -90 0 --attack --frames 1300
# Trunk physics: fell tree 1916 on the slope (falls along the contour line, rolls ~11 m down, still from frame ~800);
# the output names per lying trunk the lower end, distance to the stump, tilt, and every billet with position and
# height above the ground (8/9 = from the crown). Billets from chopping up: tree 501 (--pos -11.76 -8.4 --view -90 5
# --chop, frame 700).
# Trees fell trees (test world): --testworld --pos 28.8 5 --view 90 5 --chop (a spruce knocks over two pines, output
# "Tree 8 hits tree ... while falling"), --pos 28.8 16 (a birch gets stuck at the oak); on the slope (tree 1916) the
# rolling trunk knocks over tree 2057 ("Physics: rolling trunk ... fells tree ...").
# Locally with --screenshot the game time also runs in fixed 1/60 s (reproducible); online real time (--frames 5500
# without --novsync or similar)
$B/best3dgame --pos 83.66 -1095.6 --view 60 0 --chop --stop-npcs --frames 700 --novsync --time 13 \
  --cam 96 137 -1074 -30 -14 --screenshot /tmp/trunk.bmp
# Collision: fell tree 501, a second player walks towards the trunk (gets stuck at the crown at z ≈ -6.3)
$B/best3dgame --connect 127.0.0.1:27999 --pos -11.76 -8.4 --view -90 5 --chop --stop-npcs --frames 1500 &
sleep 6; $B/best3dgame --connect 127.0.0.1:27999 --pos -16 -1 --view 0 0 --walk --frames 700
# Defense (docs/CONCEPT.md): --defense creates new worlds in this mode, --ready taps the first action of the character
# once (in the example "Verteidigung" that is "Bereit", the vote: alone the attack begins),
# --setting NAME=NUMBER gives a new world this number for a setting of its project (the example: Runden 5|10|15|20,
# Schwierigkeit 0.75|1|1.3|1.6, Vorbereitung 120..300 s – the server names "Settings of the world: Runden = 10 ..."),
# --debug-defense 1|2|3 (as if the time of the phase were up, defeat all enemies, restart the match); the output at
# the end names phase, gold/wood/stone/ore, every structure with its health ("Structure 1 (Nexus): 100 of 100 health
# at ...", of those in the grid the first twelve and how many there are, "Own start: Bett at ..., lying in it") and
# every forest creature (round and vote: `logic`, its variables). --act 1 presses the second action of the
# character once per second (in the example: "Nexus versetzen" – the nexus moves 3 m in front of the figure, once, only
# in the phase Aufbau; --act 2 = "Bett": the own bed in front of the figure, again and again). --gather picks up
# everything within reach, --craft N crafts recipe N (collect over several runs with --key), --place NAME places a
# structure of the template NAME (one players place) in front of the figure as soon as the bag pays for it ("Placing
# Holzwand at ..." or "Placing not possible: ..."), --tear-down tears down the one the figure looks at,
# --debug-defense 4 gives 50 of every resource of the project (also debug panel F2). Build and walk against it:
# --debug-defense 4 --place Holzwand --pos 10 -55 --view 0 -5 --walk
# Several commands: --debug-defense 5,1,6 walls in the first structure (the nexus; 5 – with the first wall template of
# the project), starts the attack (1) and brings the enemies to 40 m (6) – the server names "A structure (Holzwand) was
# destroyed", `structures` the health of the nexus (check pathfinding, ~90 s real time, --realtime);
# --debug-defense 1,8 summons ten enemies 40 m in front of it (check
# spreading and collision of the group; after ~25 s --realtime the nexus has lost health);
# 7 halves the own health (check healing). Lying in a bed: --rest lies down as soon as a structure one can rest in is
# within reach; e.g. --world H --defense --place Bett --rest --debug-defense 7 --frames 480 (full again in bed, ~50
# without --rest; the server API `player 0` names "start", "lying")
# Fight against the first wave (the village lies around (-292, -39) at seed 1337):
XDG_DATA_HOME=/tmp/b3d $B/best3dgame --world V --defense --ready --pos -245 -36 --view -90 0 --attack --frames 2500 --novsync
$B/best3dgame_server --world /tmp/vworld --port 27999 --mode 1 &   # dedicated server in defense mode
# Chat and AI (tools/mcp): --chat TEXT sends a chat line after connecting, received ones stand as "Chat: ..." in the
# output. Admin commands directly: printf 'B3DAI 1 state' | nc -u -w1 127.0.0.1 27999 (also spawn/killall/say ...)
$B/best3dgame --connect 127.0.0.1:27999 --chat "/ki spawn zwei Gegner vor mir" --frames 900
# NPC: stands still at first for now (debug switch, F9); --run-npcs lets it walk, then it comes out of the enemy camp
# after ~20 s. The output at the end names its health (locally the same without --connect)
$B/best3dgame --frames 3000 --attack --run-npcs   # fight against the NPC
# Test world with known positions (local only): trees fixed around the pond (table placeTestTrees in Trees.cpp),
# pond center (4, -32), radius ~13 m. --cam X Y Z YAW PITCH shows the picture of a free camera (m, degrees;
# ground there at y ~ -1.5) – e.g. water reflection with an oak crown in the foreground:
$B/best3dgame --testworld --frames 30 --novsync --stop-npcs --cam 3 2.5 -7 10 -12 --screenshot /tmp/pond.bmp
# View models one by one (model viewer, also in the main menu under "Models"): figure per race with animation, tree
# species (a free-standing real tree of the world), camp banner or bed (--viewer bed) – check new models there
$B/best3dgame --frames 40 --novsync --time 14 --viewer mossling --anim strike --screenshot /tmp/model.bmp
# only the model in front of white (--studio), view angle --view YAW PITCH (0 0 = from the front), --zoom < 1 closer (face)
$B/best3dgame --frames 20 --novsync --time 13 --viewer sprout --studio --view 15 -2 --zoom 0.22 --screenshot /tmp/g.bmp
# Examining water: --water-view 1|2|3|4 shows on the pond only Fresnel (gray), normals (color), only the reflection
# or where it comes from (green SSR or planar, red probe/sky)
# (also debug panel "Water"), e.g. --pos 4 -20.3 --view 0 -8 --water-view 1
# Looking at the ground without grass (ground textures): --no-grass, e.g. forest floor and meadow at the camp
$B/best3dgame --frames 60 --novsync --stop-npcs --time 15 --pos -16 37 --view 0 -25 --no-grass --screenshot /tmp/ground.bmp
# Atmosphere: the output at the end counts the particles per kind ("Ambience: fog ..., leaves ..."); --no-ambience
# turns them off (compare performance). Fog in the morning/at night (--time 6), fireflies at night (--time 23)
# Torches and point lights: --equip 28 equips the torch (also online), --lights N places N test torches in a 7 m grid
# around the start point (measure performance: 0/16/64/256); the output names "Point lights: N"
$B/best3dgame --frames 60 --novsync --stop-npcs --time 22.5 --pos -16 37 --view 0 -12 --equip 28 --screenshot /tmp/f.bmp
# Sound: test runs are silent; --audio-out records the mix as WAV (check without speakers),
# --sound really outputs it. The output names length and peak level (< 1 = nothing clips)
$B/best3dgame --frames 400 --pos -11.76 -8.4 --view -90 5 --chop --stop-npcs --audio-out /tmp/sound.wav
# Worlds (single player and hosting): test runs always with XDG_DATA_HOME into a test folder, otherwise test worlds end
# up with the real ones. Test runs have a new player key per run – to continue playing give --key 32HEX.
# Pages: --page singleplayer | new-world; --world NAME plays a world alone (creates it with --seed if new)
XDG_DATA_HOME=/tmp/b3d $B/best3dgame --frames 400 --menu --ui "click Singleplayer; click New world ...; click Name; \
  type Bergsee; next Mountains; next Lakes; click Create and play"
XDG_DATA_HOME=/tmp/b3d $B/best3dgame --frames 60 --world Bergsee --key 0123456789abcdef0123456789abcdef
# Waters: the output when loading names every lake and river with its position ("Lake at (454, -614), radius 214 m
# ...") – use it to set --cam/--pos deliberately. Any world without a save state: --world-code CODE (at the top left in
# the game as "Welt SEED-BTSFWW-DAY-NIGHT": seed, levels mountains/mountains in the valley/lakes/rivers/forest/weather,
# minutes), e.g. --world-code 1337-223310-15-5. Without --screenshot frames run in real time (paths with --walk are
# shorter then) – always measure movement with --screenshot
# Hosted game (server inside the game), world into a test folder instead of the user folder:
XDG_DATA_HOME=/tmp/b3d $B/best3dgame --host --frames 1500 &
$B/best3dgame --connect 127.0.0.1 --bot --frames 500
```

Editor (scenes into a test folder: XDG_DATA_HOME): without arguments it starts with the project selection
(`--frames 30 --screenshot F` shows it); --new custom|seed creates a scene, --scene NAME opens one, --project NAME /
--workspace W / --script go straight into a project (the example "Verteidigung" if none is named).
--script "place ASSET X Z; place enemy X Z TEMPLATE; browse FOLDER; sculpt raise|lower|smooth|flatten X Z RADIUS S;
parent ID PARENT; move ID PARENT [BEFORE] (list of the objects: below PARENT, in front of BEFORE; 0 = top level / last);
color ID N (color of its row, 0..8); fold ID / hide ID / lock ID (toggle the arrow, the eye, the lock of a row);
tree-search [TEXT]; copy; cut; paste (the selection; pasted 2 m next to where it was copied); undo; redo; rotate ID DEG; scale ID F; height ID M; ground ID 0|1; select ID [ID ...]; group; duplicate; delete;
box ID WIDTH HEIGHT DEPTH (size of a volume or shape); solid ID 0|1 (collision of a shape or block); look ID N;
steps ID N; corners ID A B C D (top face of a box, 0..1); resize ID SIDE M [both] (SIDE +x -x +y -y +z -z) and
corner ID K DX DY DZ [both] (like dragging the side/corner handles); part ID side|corner N [ARROW M] (choose a side
0..5 = +x -x +y -y +z -z or corner of a volume/shape as with a second click on it, optionally drag arrow ARROW of its
gizmo M m outwards); `road ID WIDTH CLOSED` and `road-point ID` (width and loop of a road, "Add point" at it);
gizmo move|rotate|scale; snap 0|1 [METRES [DEGREES]] (the setting of the strip above the scene); `place` lands on the top object at that spot (like a click from above);
panel left|right|bottom SIZE; save; play" edits it (play = F5: starts the game as a separate window, output in
editor/play.log – end it afterwards; if the scene is the map of the loaded project, as a match with its character and camera,
otherwise as a scene alone; when opening a scene by --scene or `open` the editor loads the project whose map it is;
`play-mode editor|window|fullscreen|two-players` chooses how (`play-stop` ends playing in the editor) – two-players starts best3dgame_server on port 8191 with
`--exit-when-empty` and two clients, output in editor/play-server.log, play.log, play-2.log; a hidden test run of the
editor starts the games with --hidden --frames 900) (3 frames per step); the output lists the scene tree at the end. `browse FOLDER` shows a folder of the asset browser
(`category` means the same): a folder of the project, else a category of the engine (Geometry: "Trees", "Models",
"Light", "Jump and run", "Shapes", "Roads", "Physics objects"; Gameplay: "General",
"Templates", "Jump and run"), else a tab by name; as named or in the chosen language (a project that does not list its
assets yet puts its templates into the folder "Templates"). `asset-tab geometry|gameplay|project|favorites` chooses the
tab, `asset-favorite PATH` adds a card to the favorites or removes it, `asset-favorites [recent]` shows them (or what was
used last).
Asset browser: `asset-folder PATH`, `asset-choose PATH` (folder with '/' at
the end; an asset of the engine by its key), `asset-rename PATH NAME`, `asset-move PATH FOLDER|-`, `asset-delete PATH`, `asset-duplicate PATH` (a scene; names
with spaces in quotes),
`asset-template FOLDER|- [BASE_TYPE]`, `asset-prefab` (the selection becomes a prefab in the folder shown), `asset-models` (every .glb in the
folder "models" of the project becomes an asset), `asset-import FILE.glb`, `asset-place PATH X Z` (place an asset,
template or prefab; an asset of the engine by its key, e.g. tree.oak), `asset-search [TEXT]`, `asset-filter
all|scenes|runes|templates|prefabs|models`, and to
look at them `asset-menu [PATH]`, `asset-rename-field PATH`, `asset-tip [PATH]` (the explanation of a card as under the
resting mouse, at the top left), `asset-back` / `asset-forward` (the folder shown before / after, as the side buttons of
the mouse), `asset-sort name|name-down|kind` (order of the cards), `tree-menu ID`, `rename-object ID`
(a menu opened by a script appears at the top left). Steps for the frame of the editor: `projects`
(project selection; a test run without a script starts there, in its small window 1080 x 680),
`new-project NAME [empty|defense|side|runes|race]` (without: empty) and `open-project NAME` (as on that page),
`project-search TEXT`, `project-menu NAME` (the right click menu of a card), `project-picture NAME FILE|-` (as an image
file dropped onto its card; `-` removes its own picture), `project-picture view` (in a project: the view of the scene
becomes its picture), `projects-folder PATH|-` (the folder of the projects; `-` = the standard one), `scenes` (list of the scenes),
`save-all` (button "Save": scene and project), `wait N` (N steps in which nothing happens, 3 frames each – e.g. after
`play-mode editor; play` until the match runs: `wait 100; rune GameMode` then shows what ran), `size NAME UNITS` (size of an area: scene-left, scene-right,
scene-bottom, logic-left, logic-right, logic-problems, logic-variables, templates-list, templates-values, assets-tree),
`theme KEY`,
`menu` (open the menu of the title bar), `options` (open the options), `ui-scale PERCENT` (50..200), `font-size PERCENT`
(80..125), `graphics NAME LEVEL` (shadows, antialiasing, render-scale, reflections, clouds, light-shafts, bloom,
occlusion). Check new editor pages also with `ui-scale 150; font-size 125`. The interface of the editor has a fixed
size (one unit = one pixel at 100 %, times the scale of the display; test runs: 1) – a test window of 1600 x 900 or
larger shows the areas small, crop the screenshot instead of shrinking it.
Colors: `--theme graphite|slate|light|bronze` (test runs use graphite) – check new editor pages in a dark and in the
light theme, never use fixed colors there (editor/ui/EditorTheme.h, `th()`). Frames and script steps of a test run count from the
moment the thumbnails are done (a new data folder renders them first).
```sh
XDG_DATA_HOME=/tmp/ed $B/best3dgame_editor --new custom --frames 90 --novsync --cam 0 22 45 0 -20 \
  --script "sculpt raise 0 -10 25 6; place tree.oak -8 -4; place light.torch 2 16; save" --screenshot /tmp/e.bmp
XDG_DATA_HOME=/tmp/ed $B/best3dgame --scene Testkarte --frames 60 --novsync --cam 0 32 28 0 -32 --screenshot /tmp/s.bmp
```

Project (visual logic and templates, src/logic): editor with `--workspace project|logic|templates` and `--project NAME`
(loads it; a name without a project begins as a copy of the example "Verteidigung" – that is what the recipes below
build on; an empty project: `new-project NAME`). Script steps: `workspace scene|project|logic|templates`
(opens that tab: logic = the first rune of the project, templates = the template chosen last), `close-tab`, `move-tab
POSITION` (the active tab to this place; 1 = right after the project), `detach-tab` (the active rune tab into a window
of its own; a test run with `--screenshot F` also writes its picture as `F.window.bmp`, the output names "Tab window:
RUNE"), `dock-tab` (the first tab window back into the main window), `tab-menu` (the right click menu of the active
tab), `project
NAME`, `node KIND X Y [VARIABLE]` (into the rune of the active tab; new nodes count from the highest number + 1, in the
rune GameMode of the example from 143),
`value NO "PIN" VALUE`, `flow FROM "OUTPUT" TO`, `data FROM "OUTPUT" TO "INPUT"` (as in a .rune file; pins by their key,
e.g. `template`, `b`, `out`), `suggest NO PIN X Y` (drop a link from this pin on the canvas: opens the list of fitting
nodes; `in` = the exec input), `suggest-pick TEXT` (choose the row with this text or node key), `delete-node NO`, `select-node NO`, `select-nodes NO [NO ...]`, `copy-nodes`, `cut-nodes`, `duplicate-nodes`,
`delete-nodes` (the selected ones), `paste-nodes X Y` (also into the rune of another tab), comments: `comment X Y W H
[TEXT]`, `comment-around [TEXT]` (around the selected nodes), `select-comment NO`, `comment-color NO 0..8`,
`delete-comment NO`, `volume-list NO` (opens the list of the volumes of the map at the pin "Volume"), `volume-pick NO` (its entry "Pick in
the scene": the map opens, a click on a volume sets the pin) and `volume-pick-name NAME` (as that click on this volume),
`drop-open ID` opens the drop-down list of a field shown (as a click on it; ids: `parent`, `template`, `figure`, `scene rune`, `name LABEL` for a choice of names such as `name Character` or `name Scene`, `name node N LABEL` for a value of node N, `option TEMPLATE KEY` and `model TEMPLATE` in a template tab), for any open drop-down list `drop-search TEXT`, `drop-pick TEXT` (label or value of an entry), `drop-close`, runes: `rune PATH`
(create if new and open it in its tab; nodes, values and links then go into it), `project-rune PATH 0|1` (runs in
every match of the project or not), `rune-folder PATH`, `scene-rune PATH|-` (rune of the open scene), `delete-rune PATH`, `rune-browse [FOLDER]`
(asset browser: this folder), `rune-choose PATH` (folder with '/' at the end), `rune-new folder|rune`, `rune-rename PATH
NAME`; characters and cameras (rules/PlayStyle.h): `character-rune PATH` / `camera-rune PATH` (create if new, open its
tab), `style PATH LINE` (a line as in the rune file: `style Lauf movement side`, `style Lauf figure sprout`, `style Lauf
rule jump_height 4`, `style Cam view third|side|first`, `style Cam distance 6`), `project-character PATH|-`,
`project-camera PATH|-`, `scene-character PATH|-`, `scene-camera PATH|-`; `style PATH action NAME KEY [KEY2 [PAD]]` (an action of a
character with its standard keys: key, alternative key, gamepad button – names as in core/InputCode.cpp, e.g. `q`,
`space`, `mouse-right`, `pad-rb`, `-` = none), `style-graph 0|1` (the tab of a character shows
its graph instead of its values; nodes go into it like into any rune), `hud-rune PATH`, `style PATH builtin 0|1`,
`project-hud PATH|-`; objects of the scene for the logic: `live ID 0|1`, `usable ID 0|1`, `object-rune ID PATH|-`;
`property TEMPLATE behavior PATH|-` (behavior rune of its enemies); `goto-rune N` (inspector of a selected volume or
live object, list "Used in runes": like a click on entry N – opens the rune at that node, Editor::drawRuneUses); `view X Y LEVEL` (scale level 0..12, 10 = 100 %), `template NAME [BASE_TYPE]` (create or select; base type enemy – without the word –, structure, item, recipe or
gather; in a template tab: open its tab),
`property TEMPLATE KEY VALUE` (keys of the base type – enemy: health, damage, structure_damage, speed, swing_pause,
reach, attention, body_radius, height, size, width, antlers, body_color, growth_color, eye_color, model; structure:
health, body_radius, height, grid free|cell|edge, box_width, box_depth, box_height, door 0|1, placeable 0|1, cost
"Wood 4, Stone 3", limit, per_player, spawn 0|1, rest, station, look crystal|floor|wood_wall|stone_wall|door|palisade|
workbench|bed, size, glow_color, model; `property T look wood_wall preset` also fills in the values that fit the look,
as the button below the preview; item: look cap|helmet|hat|necklace|tunic|armor|gloves|trousers|plated_trousers|
shoes|boots|ring|axe|double_axe|torch|stone_axe|pickaxe|logs|stones|ore|nuggets, color, accent_color, surface
cloth|leather|metal, rarity common|uncommon|rare|epic, stack, resource 0|1, armor, strength, agility, stamina, damage,
chops 0|1, mine, light 0|1, from_trees 0|1, description; recipe: result, count, needs "Holz 3, Stein 2", station;
gather: look branches|stones|rock|ore_vein, item, amount_min, amount_max, mined 0|1, hits, regrow, spread
none|scattered|under_trees|rocky|veins, density; the displayed English
name works too; colors as `#RRGGBB`, `model FILE.glb` or `-`, a text in quotes, `-` = empty), `map SCENE` (map of the project, `-` = valley from
seed), `play side|standard` (the project's character "Character" plays jump and run, with the camera "SideCamera"),
`rule KEY VALUE` (a rule of the project's character), `save-project`. The output names at the end the runes of every match, the
tabs (`*` = active), the rune shown with nodes, bytecode, rules and errors, every rune, and all templates. A script needs 3 frames per step (choose --frames generously, otherwise the saving is missing).
Projects lie in userDataDir()/best3dgame/projects (or the folder chosen in the project selection) – delete test
projects afterwards. Scenes belong to their project
(projects/NAME/scenes/SCENE; the editor saves there – in a test run without `project NAME` into the folder of the
example "Verteidigung"); a scene named alone (`--scene NAME`) is found in the project given by `--project`, in the older
shared folder userDataDir()/scenes, as a built-in example or in any project folder.
```sh
$B/best3dgame_editor --workspace logic --frames 60 --novsync --script 'project Probe; template Brocken; property Brocken \
  health 200; value 18 template Brocken; value 36 template Brocken; value 26 b 5; save-project' --screenshot /tmp/l.bmp
$B/best3dgame --world /tmp/w --defense --project Probe --debug-defense 1 --frames 600 --novsync  # "5 Brocken ... health 200"
```
The server names the project, its building blocks and the size of the program when loading, on errors in a graph every
error (that rune does not run, the rest of the project does; every player who joins reads it in the chat) and when
ending "Logic: N events, M instructions, x ms in total". Admin commands `logic` (project, map, phases, features,
problems, settings, variables, effort) and `variable NAME VALUE`.

Settings of a world (what whoever creates one chooses for its matches – the engine brings none, a project defines
them: page "Project" of the editor, section "Settings of a world"; project.txt `setting NAME STANDARD "TEXT = NUMBER,
..."`, at most 8 with at most 8 options each): script steps `setting NAME "Easy = 0.75, Normal = 1" [STANDARD]`
(create or change; an option without "=" is a number that is its own text), `rename-setting NAME NEW_NAME` (the nodes
follow), `delete-setting NAME`, `project-scroll UNITS` (the page Project scrolled down, to look at the section). The
rules read them with the node "Setting of the world" (`node match.setting X Y`, `value NO setting NAME`; a name the
project lacks is an error of the rune). The game shows the settings of the chosen project on the page "New world"
(more than fit beside game mode, project and area: the button "Settings of the match (N) ..." shows them in place of
the landscape), `--setting NAME=NUMBER` sets one for test worlds and for `best3dgame_server` (any number, also one
that is no option); the world keeps them in world.txt (`setting:NAME=NUMBER`). Server: "Settings of the world: Runden
= 10 (10 Runden), ...", API `setting` (all with their options) and `setting NAME NUMBER` (changes and saves it; the
rules read it when they ask next, the example at the start of a match: `restart`). Older things are taken over: a
rune with the nodes "match.setting_rounds", "_difficulty", "_prepare" asks for the settings "Rounds", "Difficulty",
"Preparation time", which its project gets when loaded; a world with the levels rounds/difficulty/prepare in its
world.txt keeps what they meant if the project has a setting with exactly the values of then. Test of a rule that
makes guards stronger: "Enemy appears" -> "Set strength of the enemy" with the value of a setting.
```sh
$B/best3dgame --world /tmp/s --defense --setting Runden=5 --setting Schwierigkeit=1.6 --ready --frames 400 --novsync
$B/best3dgame_editor --workspace project --frames 160 --novsync --script 'project Probe; setting Leben \
  "1 Leben = 1, 3 Leben = 3" 3; node match.setting 100 3000; value 198 setting Leben; project-scroll 400; save-project' \
  --screenshot /tmp/p.bmp
$B/best3dgame --frames 160 --menu --page new-world --ui "next Game mode; next Schwierigkeit" --screenshot /tmp/n.bmp
```

An empty project (no templates: no items, nothing to gather, craft or build; test that a project stands on its own):
the editor's `new-project NAME` writes it; played, the picture shows only health, bag and minimap, the server names
"0 templates (0 items, 0 recipes, 0 kinds of gathering spots)", and
enemies (`B3DAI 1 spawn 2 0 12`, then `monsters`) guard the place they appear at. A project that is missing or has a
rune with errors runs as far as it works and says so in the chat ("Chat: The project of this world ...").
```sh
XDG_DATA_HOME=/tmp/e $B/best3dgame_editor --frames 120 --novsync --script "new-project Leer; save-project"
XDG_DATA_HOME=/tmp/e $B/best3dgame --world wLeer --defense --project Leer --frames 300 --time 13 --screenshot /tmp/leer.bmp
```

Items, recipes and gathering spots (templates of the base types "item", "recipe", "gather"; the example "Verteidigung"
has 16 items, 12 recipes and 4 kinds of spots): an item says where it is worn and how it looks (`look`), its values,
what it can do in the hand (`chops`, `mine`, `light`), whether it is a resource in the pouch (`resource`, the first
six) and whether felling trees gives it (`from_trees`); its number in a match is its place among the item templates,
save states name items by their names. A recipe names its result, what it needs ("Holz 3, Stein 2") and the station
(a structure nearby whose template has that `station`; empty = by hand); the list in the character window shows the
recipes in template order. A gathering spot says its look, the item and the amount per pick or blow, whether it is
mined (`mined`, `hits`), `regrow` and where the valley from the seed has them (`spread`; on a map `place gather X Z
TEMPLATE`). The server names "N templates (I items, R recipes, G kinds of gathering spots)" and "Match: N gathering
spots", the game "Gathering spots: N (Ast 214, ...)" and at the end "resources: Holz 43, Stein 48, ...". Test: `--gather`,
`--debug-defense 4`, `--craft N` ("Crafting Rezept: Steinaxt"; the server "... crafted Steinaxt"), server API
`player 0` (bag and resources by name), `logic` (items, recipes, gathering_kinds, gathering_spots), `resources -1`,
`give PLAYER_ID ITEM_ID COUNT`. Older things are taken over: a project that named the features gathering or crafting
gets the templates the engine used to bring (English names), a scene with "gather.*" objects loads them with the
template "look:KEY", a player's save state with item numbers becomes the items of the project that look like the
standard items of then. Free play (a world without --defense) keeps the standard items of the engine.
```sh
$B/best3dgame --world /tmp/c --defense --frames 400 --novsync --debug-defense 4 --craft 0 --place Holzwand --pos 10 -55
$B/best3dgame_editor --workspace templates --frames 320 --novsync --script 'project Probe; template Splitter item; \
  property Splitter look nuggets; property Splitter resource 1; template Splitterader gather; property Splitterader \
  look ore_vein; property Splitterader item Splitter; property Splitterader mined 1; property Splitterader spread rocky; \
  template SplitterRezept recipe; property SplitterRezept result Splitter; property SplitterRezept needs "Stein 1"; \
  save-project' --screenshot /tmp/t.bmp
```

Structures (rules/Structure.h: what stands in a match – what the rules place, what a map brings, what players build,
what enemies get the order to attack; the nexus, the walls and the beds of "Verteidigung" are structures): a template
of the base type "structure" (`template Turm structure`; the template tab shows it in the preview) says everything –
health (0 = cannot be hurt), foot radius, height of its health bar; `grid` free | cell | edge (free: anywhere, any
direction; in the 2 m grid on a cell or an edge between two, quarter turns); its collision box (box_width, box_depth,
box_height; in the grid it stops everyone and the paths of the enemies know it, free it only stops players, who can
stand on it; `door`: players walk through); `placeable` (players place it in the build mode: G, Tab chooses among
these templates in their order, R turns, left click places, right click tears down – half the cost back) with `cost`
("Wood 4, Stone 3": English item names, at most two), `limit` (per match) and `per_player` (then it belongs to who
placed it, only they tear it down, one more replaces their oldest); `spawn` (its owner starts next to it) and `rest`
(health per second lying in it, the key "Use"); `station` ("workbench": the recipes that need one work within 4 m);
the look: `look` = a built-in model (crystal, floor, wood_wall, stone_wall, door, palisade, workbench, bed) or a .glb,
size, glow_color. `property T look bed preset` (the button "Use the values that fit this look") fills in what such a
thing usually is. On a map `place structure X Z TEMPLATE` (the rules know it by the name of the object; one of a
template in the grid snaps into it), in the rules the nodes "Place structure" / "Remove structure" / "Health of the
structure" / "Set health of the structure" / "Place of the structure" / "Let the player place a structure" (as if
they built it: in front of them, paid, with the limits) / "Structures of the player", the events "Structure is hit" /
"Structure is destroyed" / "Player places a structure" / "Player tears down a structure", the order "Order: attack a
structure" (give it in "Enemy appears"; its pin "Guard" tells the enemies the map placed), "All players to where they
start" and "Start place" / "Set start place". Enemies strike what stands in their way in the grid (one and a half
times their damage); a new match keeps what players built, takes away what the rules placed and puts back what the
map placed. Server API: `structures [TEMPLATE]` (those that stand free or have a name, per template how many; with a
template the first 40 of it: id, name, template, place, health, owner, built, attackers), `structure place TEMPLATE X
Z [NAME] | build PLAYER_ID TEMPLATE | health NAME N | remove NAME|#ID | start X Z`, `order ENEMY_ID attack NAME`,
`player ID` ("start", "structures", "lying"). The server names "Structure "Nexus" (Nexus) placed at ...", "NAME placed
a Bett at ..." and at the start every named structure with its health and how many players built; a save state from
before structures (defense.txt with nexusX/nexusHealth and bedN lines, buildings.txt) becomes structures of the
templates of the project: "Nexus", and the first with the look of each bed and building piece. Older scenes with
"piece.*" objects load as structures with the template "look:KEY" (the first template of the project with that look);
an older project that named the features beds or building gets templates "Bed", "Wooden wall" ... Test (the example,
on a server): `spawn 3 0 14` in the attack puts three enemies in front of player 0, `monsters` names the order
"attack", `structures` the falling health; `structure health Nexus 4` and the next blow ends the match ("Phase:
Verloren"), `restart` places it anew; `structure build 0 Bett` then `player 0`.
```sh
$B/best3dgame_editor --workspace templates --frames 200 --novsync --script 'project Turmprobe; template Turm structure;   property Turm health 250; property Turm glow_color #FFB040; property Turm size 1.5; save-project' --screenshot /tmp/t.bmp
$B/best3dgame_editor --new custom --frames 500 --novsync --script 'project Turmprobe; place structure 0 0 Turm;   place structure 14 -4 Nexus; place spawn 6 6; place village 90 0; save; workspace logic; map Testkarte; save-project'
$B/best3dgame --world /tmp/t --defense --project Turmprobe --frames 400 --novsync --pos 8 16 --view -20 -8  # "2 structures placed from the map"
$B/best3dgame --world /tmp/b --defense --frames 300 --novsync --debug-defense 4 --place Werkbank --pos 10 -55  # "Placing Werkbank at ..."
```

Look of the enemies (template: size, width, antlers, colors, custom model): `--workspace templates` shows the preview of
the selected template on the right (real renderer, studio) – image with `--screenshot`. A test model is written by
`python tools/test_model.py FOLDER/best3dgame/projects/NAME/models/golem.glb` (golem made of boxes, 8 KB). In the game
the output at the end names every enemy with the name of its template; the server "Content for the clients: N
templates, M models"; a client without the files loads the model from the server (folder cache/models).
```sh
$B/best3dgame_editor --workspace templates --frames 160 --novsync --script 'project Probe; template Brocken; property \
  Brocken size 1.6; property Brocken body_color #2B2B30; property Brocken antlers 0; template Golem; property \
  Golem model golem.glb; value 18 template Golem; value 36 template Golem; save-project' --screenshot /tmp/v.bmp
$B/best3dgame --world /tmp/w --defense --project Probe --debug-defense 1,6 --frames 470 --cam -5 4 -74 -49 -10 \
  --time 13 --screenshot /tmp/g.bmp   # 6 brings the village to 40 m: the enemies walk through the picture
```

Guards (enemies of a template placed on the map): `place enemy X Z TEMPLATE` (load or create the project before with
`project NAME`; `browse Templates` shows the cards of the templates in the asset browser), scene as the map of the
project. The server names "Defense: N guards placed from the map (M defeated)", the output of the game at the end every
guard with health and spot ("0 enemies left": they do not count towards the wave). Combat: stand next to the guard and
`--attack`; defeated ones stand in defense.txt (`guardsDefeated=`). Server API: `guards` (list), `guards reset`,
`monsters` names "guard".
```sh
$B/best3dgame_editor --new custom --frames 400 --novsync --cam 0 18 34 0 -24 --script 'project Wacht; template Brocken; \
  property Brocken health 120; place structure 0 0 Nexus; place spawn 4 4; place village 90 0; place enemy 14 -6 Brocken; \
  browse Templates; select 4; save; workspace logic; map Testkarte; save-project; workspace scene' --screenshot /tmp/w.bmp
$B/best3dgame --world /tmp/w --defense --project Wacht --frames 5000 --novsync --pos 9 -5 --view 100 0 --attack \
  --screenshot /tmp/k.bmp   # "... defeated a Brocken"; without --attack and further away the guard stays put
```

Jump and run (character with movement side, rules/SideScroller.h): the built-in example project "Sprunglauf" brings its level
(scene "Sprunglauf", generated by `python tools/jump_level.py` into assets/scenes/sprunglauf – rebuild afterwards, the
scene is embedded). `--bot` runs to the right there and jumps over gaps, steps and enemies (with the double jump also
over the high wall): if it reaches the goal, the level is playable. The server computes in real time – therefore check
movement online with `--realtime` (real time per frame also with --screenshot, without --novsync), otherwise the
client runs away from the server and the prediction gets corrected. The output names "Side view: figure at x ...,
height ..., powers, picked up", the server "... jumped on a Wurzelwicht", "Chat: ... Ziel erreicht!" (text of the example project).
Check falling off: `B3DAI 1 teleport 0 -53 0` (into the pit) puts the figure back at the start via the rule.
Figure choice (when entering, C changes it): test runs skip it and take `--figure human|elf|orc|mossling|sprout`
(or --race; a driving character: `--figure car|kart-human|kart-elf|kart-orc|kart-mossling|kart-sprout`); with `--ui`
it stays open (`--ui "wait 4; key left"` shows the sprout chosen, `key up` confirms; W/Space confirm too, so `--hold w`
closes it at once).
The output names "Figure chosen: ...", the server "... now plays as ...".
Own level in the editor: folder "Jump and run" of the asset browser (grass block, stone block, jump spring; `place block.grass X Z` stacks in the
column, everything else lands on the top block), project with `play side` and `rule KEY VALUE` (or a character rune
with `movement side` and a camera rune with `view side`).
Switching during the match (e.g. first person in the valley, jump and run in a section): nodes "Set character" /
"Set camera" (player.set_character, player.set_camera; the pin names the rune), or the server API `character
PLAYER_ID NAME` / `camera PLAYER_ID NAME` (`character` alone lists characters and who plays which).
A camera of your own (graph of a camera rune, game/CameraGraph.h): `camera-rune PATH`, then nodes as in a rule rune –
`node camera.frame X Y`, `node camera.view X Y`, `node vector.offset X Y`, `node camera.set X Y`, `flow`/`data`/`value`
(e.g. `value 4 roll 15`), `project-camera PATH`. The game names "Camera "X": graph with N nodes" when loading (errors
too: then the view alone applies) and at the end of a test run "Camera graph: N runs, x instructions and y
microseconds per run". Signals: node "Signal to the camera" (player.camera_signal) or the server API `signal
PLAYER_ID NAME [NUMBER]` -> event "Signal arrives" (camera.signal). The example "Verteidigung" has the camera
"ShakeCamera": first person that shakes on the signal "shake" (its GameMode sends it when the nexus is hit; test:
`B3DAI 1 signal 0 shake 8`). The server names
"... now plays the character ...", the output of the game "Side view: ..." as soon as the own character plays jump
and run. Test: server with `--project Sprunglauf`, in the editor `project-character -; camera-rune Behind; style
Behind view third; project-camera Behind; save-project` (start free, third person), then `B3DAI 1 character 0
Character` and `B3DAI 1 camera 0 SideCamera`.

Runes beyond the rules (third built-in example "Runen", assets/projects/runen + assets/scenes/runen; a new project
starts from it with `new-project NAME runes`): a door and a sundial to use (E), a lift, a trap (live objects with their
own runes), an enemy with the behavior rune "Archer" (keeps its distance, shoots), the character "Hero" with own keys
(Q dash, F fireball, R heal) and a graph (dash, a second jump in the air), the camera "ChaseCamera" and the HUD rune
"Hud". Three areas of the map (volumes with a floor plate) switch the camera while a player stands in them (rules in
its GameMode: "Player enters a volume" -> "Set camera", leaving or being defeated -> "ChaseCamera"): "Draufsicht" at
(40, 20) = TopDown (18 m above the feet, straight down, turns with the view), "Ich-Sicht" at (-40, 20) = Eyes (first
person), "Rundflug" at (40, -30) = Orbit (circles the figure). The character "Hero" has endless stamina (character
value "stamina 0" = factor on what sprinting, jumping and "Use stamina" cost). **Use this example for tests of runes and
the editor.** Note: a project of the same name in the user's folder hides a built-in example – the editor's F5 only
saves a project that changed, so playing an unchanged example leaves no copy (older copies: move them away).
Test: `B3DAI 1 teleport 0 40 20` (about 5 s after the client started, before it has not joined), `character` names
the camera of every player. The server names every rune when loading ("Rune ... as the behavior of ...", "Rune ... of objects of the map",
"Character ...: graph with N nodes", "HUD ...", "Map: N live objects"), the game at the end "Character graph: N runs,
x instructions and y microseconds per run", "HUD graph: ...", and per live object "Object "Tor": offset (...)".
`--act N` presses action N of the own character once per second (tests the graph of the character and the rules).
`--hold KEYS` holds keys and gamepad buttons while playing as if the player kept them down (names as in
core/InputCode.cpp, separated by commas: `--hold w,shift`, `--hold pad-ls-up,pad-a`, `--hold pad-rb`) – it goes
through the bindings, so it tests them: the output names the position at the end ("Lying trunks: ..., position").
Changed keys are read from settings.txt (`bind=KEY1 KEY2 PAD COMMAND`, e.g. `bind=x - pad-ls-up forward`); the
settings lie in the config folder, not the data folder: give a test folder with `XDG_CONFIG_HOME=FOLDER`
(FOLDER/best3dgame/settings.txt), otherwise a test run reads the user's own.
Server API for it: `objects` (live objects with number and state), `object NUMBER move X Y Z [SECONDS] | turn DEG
[SECONDS] | show 0|1 | use PLAYER_ID`, `action PLAYER_ID NAME` (as if the key was pressed: event "Player triggers an
action"), `value PLAYER_ID [NAME [NUMBER]]`, `order ENEMY_ID usual|hold|attack STRUCTURE|goto X Z|flee X Z [D]|pursue PLAYER_ID`
(`monsters` names the order), `shoot PLAYER_ID [SPEED DAMAGE RANGE]` (without arguments: the projectiles flying),
`sound PLAYER_ID NAME`, `teleport PLAYER_ID X Z [Y [YAW]]` (Y: onto a platform, YAW: facing/heading in degrees; `state` names y too).
```sh
$B/best3dgame --world /tmp/r --defense --project Runen --frames 700 --novsync --time 14 --screenshot /tmp/r.bmp
$B/best3dgame_server --world /tmp/rs --port 8185 --mode 1 --project Runen &
$B/best3dgame --connect 127.0.0.1:8185 --frames 1300 --realtime --act 0 &   # then e.g.:
# B3DAI 1 object 0 use 0 (door opens, "Sound of the rules: tree_creak"), action 0 Feuerball, teleport 0 12 18 1
# (rides the lift: state shows y up to 6), teleport 0 -10 18 (trap: health 85), object 3 use 0 (night, chat line)
```
```sh
$B/best3dgame --world /tmp/j --defense --project Sprunglauf --bot --realtime --frames 1700 --screenshot /tmp/j.bmp
$B/best3dgame_editor --project Sprunglauf --scene Sprunglauf --frames 200 --novsync --cam -60 12 34 0 -8 \
  --script 'browse Jump and run' --screenshot /tmp/e.bmp
$B/best3dgame_editor --new custom --frames 300 --novsync --script 'project MeinLauf; play side; place block.grass \
  -1 0; place block.grass 1 0; place block.grass 3 0; place spawn -1 0; place enemy 3 0 Waldwesen; place model.nexus \
  1 0; place volume 1 0; save; workspace logic; map Testkarte; save-project'
```

Racing (fourth built-in example "Rennen", assets/projects/rennen + assets/scenes/rennen; `new-project NAME race`): an
arcade race over three laps on a figure-eight track against five computer players, with items. Nothing of it is
racing code in the engine – only building blocks any project can use: the character "Auto" has the movement Drive
(rules/PlayStyle.h DriveRules, driveStep in rules/PlayerMovement.cpp – "rule KEY VALUE" lines with top_speed,
acceleration, steering, grip, drift_grip, wall_bounce, body_radius, body_length, boost_speed, boost_push, drift_boost
...; W/S gas
and brake, A/D steer, Space handbrake – drifting for kDriftChargeTicks and letting go gives a kick forward –; the
heading is part of the state, the mouse does not steer), the action "Einsatz" (F) and "figure choice": at the start
every player chooses the car (kFigureCar) or a kart with one of the five figures at the wheel (kFigureKart + figure,
rules/SideScroller.h; the sprout too) – a row of the six on a stage behind the own place, the camera in front of it
(Game::choiceStage, choiceCamera; the other players leave the stage while it is open, kChoiceStage); C changes it
later, the computer players choose at random (Server::setBots). A kart drives by rules/PlayStyle.h vehicleRules: a
smaller body (its outline fits the model), lighter, a little slower on the straight, quicker off the line and around
bends – everything that asks for the body or the handling of a vehicle asks there with PlayerState::figure (driveStep,
the other vehicles on server and client, pickups, projectiles, loose objects). Look: models/PlayerModel
appendVehicleModel (appendCarModel, a kart of boxes with the driver seated – PlayerPose::seated, or the sprout:
SproutModel appendSproutSeated) + CarLook; no footsteps. The camera "Verfolger" is a graph: its heading turns after
the car softly, the view angle widens with the speed, it shakes on the signal "treffer". The rune GameMode: first the
phase "Wahl" – everyone waits until every human has chosen a vehicle (event "Player chose a figure", node "All players
have chosen a figure"; at most 20 s; the value "Wartet" = how many still choose, the HUD shows it instead of the
countdown) –, then a countdown (phase "Start"; in both the cars are held by the power "hold"), then the phase
"Rennen"; laps over the volumes CP1..CP4 and "Ziel"
in order; four times per second every player's way driven (lap + "Way along the road") becomes the value
"Fortschritt" and the rank by it the value "Platz"; an item box gives one of three items (value "Item": 1 boost,
2 rocket = a projectile that spins out the car it hits, 3 shield against one rocket), boost strips on the road
(volumes "Turbo N"); who finishes is named, 20 s after the first one the next race begins. Five computer players join
with the first human (node "Set computer players"). Test of the waiting: `--ui "wait 500; key space"` keeps a second client
choosing for ~8 s (wait counts frames; Start-Process needs the argument in quotes) – `logic` names the phase "Wahl" and
`bots` speeds 0 until then. The HUD rune shows place, lap, lap time, item, speed and the
countdown instead of the built-in HUD. The track is written by `python tools/race_track.py` (a road with 28 points as
a closed loop, a bridge over the crossing, volumes, eight start places = the grid in the order of the players, item
boxes, boost strips, a slalom of cones, a pyramid of crates, trees, a gantry at the start), the runes GameMode, Hud and
Verfolger by `python tools/race_rules.py` (rebuild afterwards, scene and project are embedded). The game alone starts
the same race (the server inside the game keeps slots for computer players beyond its one human).
Test: `--hold w` drives straight ahead; the computer players show whether a lap works – `bots` names where each one
is and what it drives (figure), `state` speed, powers and figure of everyone, `value ID` the values of a player. Items by the server API: `value 0 Item 2`
then `action 0 Einsatz` (a rocket; at the start the player in the place behind – ID 2 – hits ID 0 with it: `state`
then shows the powers 12 = hold + spin), `power ID NUMBER [SECONDS]` gives a power directly, `pickups` lists the boxes.
```sh
$B/best3dgame --world /tmp/rr --defense --project Rennen --frames 300 --realtime --hold w --screenshot /tmp/race.bmp
$B/best3dgame_server --world /tmp/rs --port 8186 --mode 1 --project Rennen &
$B/best3dgame --connect 127.0.0.1:8186 --frames 5000 --realtime --hold w &   # the server names who finishes
# B3DAI 1 bots (where the computer players are; `bots 3 Auto` = three of them), state, value 1, power 0 2 3
# B3DAI 1 teleport 0 58.78 -47.55 (CP1), -70.71 50 (CP2), -70.71 -50 (CP3), 58.78 47.55 (CP4), 100 0 (Ziel); value 0
# Cones and crates (loose objects): `props` names where each one is and whether it still stands upright.
# Bridge (the first pass goes over the second at the crossing): the computer players cross it at y up to 6.5 (`bots`);
# shoving: the server ends with "Vehicles: N shoves between vehicles"; `--collision` draws the outline every vehicle
# collides with, as a box around its body (it must sit on the model – also at speed, see RemotePlayers)
```

Map in the project (scene as the world of the match): build and save a scene, set it as the map in the project, create
a world with the project. The server names "Map: scene ... N trees, spawn points, enemy villages, structures", "Content for
the clients: ... KB" and "N structures placed from the map"; the client "Map ... loaded from the server (KB in s)" – it does
not need the files (test: a client with another data folder). Under Windows `LOCALAPPDATA=FOLDER` replaces the
XDG_DATA_HOME of the examples (only set it for the game, server and editor, not for the whole shell – otherwise other
programs set themselves up there too).
```sh
XDG_DATA_HOME=/tmp/k $B/best3dgame_editor --new custom --frames 1000 --novsync --script "sculpt raise 40 -40 25 6; \
  place structure 0 0 Nexus; place spawn 6 6; place village 90 0; place village -90 20; place tree.oak -8 -4; \
  project Arena; place gather 10 4 Fels; place structure 5 0 Holzwand; save; workspace logic; map Testkarte; save-project"
XDG_DATA_HOME=/tmp/k $B/best3dgame --world /tmp/k/w --defense --project Arena --debug-defense 1 --frames 900 --novsync
XDG_DATA_HOME=/tmp/k $B/best3dgame_server --world /tmp/k/w2 --port 8180 --mode 1 --project Arena &
XDG_DATA_HOME=/tmp/empty $B/best3dgame --connect 127.0.0.1:8180 --frames 700   # loads map and templates from the server
```

- The output names ms per frame (second half) and the GPU time (timestamps) – compare before/after a change.
  "GPU per section" splits it up (shadows, scene, copy, clouds, ...; timestamps only between render passes).
  --skip sky,trees,far,props,figures,grass,terrain,water,particles leaves out object kinds (measure the share; also
  applies in the shadow maps – section "shadows"); "Real trees in the last image" names count and triangles (also
  terrain nodes, grass tufts, props); --fullscreen measures in borderless fullscreen instead of the 1280x720 window;
  with --render-scale 40 against 100 it shows whether something depends on pixels or on geometry. --shading 0|1:
  shader detail simple/full (specialization constant kSimpleShading; terrain with its own compact path simpleTerrain
  – large shaders with arrays per material become ~5x slower on phone GPUs; trees from 120 m as an image). On an
  integrated GPU without saved graphics levels (so also in every test run) the game chooses economical levels
  (Game::chooseIntegratedGpuPreset: shadow maps low, reflection simple, clouds low, without MSAA, render resolution
  automatic) – for comparisons with other machines give the levels explicitly. Test runs show a 1280x720 window; there
  the CPU often limits, for the renderer the GPU time counts.
- Measuring on the phone: `adb shell am start -n org.best3dgame.game/.B3dActivity --es args "--frames 300 --novsync
  --stop-npcs --time 13 --pos -16 37 --view 0 -5 --render-scale 100"`, result with `adb logcat -d -s best3dgame`
  (lines "GPU per section", "frames,"). Between runs end the app and wait ~30 s (throttling).
- Test runs take over the saved graphics levels of the user (settings.txt) – for comparisons always give shader
  detail, shadows and render resolution explicitly (--shading, --shadows, --render-scale).
  More switches for measuring: --prepass 0|1 (depth prepass of the trees), --vrs 0|1, --hdr32 0|1, --mobile 0|1.
- Do not pass option lists in loops as `$o` to the game: the Bash tool runs under zsh, which does not split at spaces
  there ("--ssao 0" would arrive as one unknown argument) – write such loops in `bash -c`.
- **Targeted testing only reproducibly:** if something specific is to be checked (e.g. a graphics bug at one spot), do
  not try random or guessed positions in the random forest. Build the needed scene in the test world (`--testworld`,
  table `placeTestTrees` in src/world/Trees.cpp, extend it if needed) and look there deliberately with
  `--cam X Y Z YAW PITCH`. Compare before/after with the same commands.
  Looking at collision: `--collision` (debug panel "Show collision") draws trunks (cylinders at the main trunk of
  the model, treeTrunkShapes), lying trunks, building pieces, figures and the outlines of vehicles glowing into the
  scene.
  In the game: **F2** debug panel on the right (time of day, moon, clouds, NPC, camera, floating – put new debug tools
  there), **F4** floating/noclip (WASD, Space/Q up/down, Shift fast; the figure itself flies, also online – kButtonFly
  in simulatePlayer; test: `--fly`, with `--walk` in the view direction), **F3** shows the camera as a
  `--world-code CODE --cam ...` command, copies it and writes it into the output – that way a user can pass on a spot
  exactly.
- Afterimages and unrest during movement (temporal effects like the clouds): `--cam ... --cam-turn DEG` turns the free
  camera evenly (degrees per second); compare the picture at the end with the still image at the final angle.
- Look at screenshots (BMP) to check visuals (e.g. convert them to PNG with Python/PIL). Runs with `--screenshot`
  compute with fixed 1/60 s per frame: the same command = a pixel-identical image (wind, grass, clock). Measuring
  unrest/flicker: three images with slightly shifted `--time` (e.g. 17.000/17.002/17.004), measure |c - 2b + a| per
  pixel.
- End the server with SIGINT/SIGTERM, not with `pkill -f` (it hits the own shell otherwise).
- Operating menus by script (`--ui`): steps separated by `;`, one every 6 frames – `click`, `next`, `prev`
  (arrows of a choice row) with the label as displayed (test runs are English, see below), `type TEXT` (appends at the end of the field; after a
  caret key – left, right, home, delete, backspace – at the caret), `clear`, `key left|right|up|down|enter|esc|tab|home|
  end|delete|backspace` or anything that can be bound (`key x`, `key mouse-right`, `key pad-a` – a gamepad button:
  in menus the directional pad and the left stick are the arrow keys, `pad-a` is Enter, `pad-b` Esc), `wait N`. At the end all widgets with their value stand in the log (`UI: label = value`), settings are not
  saved in test runs:
  `$B/best3dgame --frames 80 --menu --page options --ui "prev Clouds; click Display; click Max. FPS; type 90"`
- Language: test runs of game and editor are English unless `--lang CODE` is given (`--lang de`), so labels in `--ui`
  scripts and outputs are the same on every machine. With another language the output lists at the end the texts
  that were asked for and have no translation ("Language "de": N texts without translation"). All texts against all
  language files: `python tools/lang.py` (missing, unused, wrong placeholders); `python tools/lang.py new fr` begins a
  language, `add fr` appends new texts to it. In the game: options "Display" -> "Language"; in the editor the
  options (menu of the title bar).
- A real keyboard, the mouse in the game (controls) and window behavior cannot be checked in test mode – ask the user
  after changes to them. (A hidden test run never has the focus: its window counts as having the mouse, so `--hold`,
  `--walk`, `--bot` and the like work there – Window::setMouseCaptured.)

## Architecture

```text
src/core/      Log (logInfo/fatal with std::format), CommandLine (UTF-8 arguments), System (time, paths, user,
               language of the system), Text (languages: tr/trf/trn look up the English text in the table of the
               chosen language – assets/lang/CODE.txt, German embedded, further files in lang/ next to the program;
               trKey marks texts in tables; packText/trText/plainText for texts that cross the server or shared
               code; chooseStartLanguage: --lang, test runs English, saved, system. Only the client calls tr()),
               InputCode (everything a command can be bound to as one number: keys = Windows virtual key codes
               1..255 including the mouse buttons, the gamepad from 0x100 – buttons, directional pad, triggers and
               the four directions of each stick; table inputCodes() with the key for files ("w", "space",
               "mouse-right", "pad-a") and the displayed name. Esc, Enter, Backspace, the F keys and the gamepad's
               Start are not in it: they are fixed)
src/math/      Math.h (Vec3, Mat4, ...), Noise.h, Random.h – deterministic, the same on client and server
src/platform/  Window.h: one interface; Window.cpp = Win32 + raw input, WindowSdl.cpp = SDL3 (Linux)
               Further windows of the same program (createExtra, editor: a tab in its own window): with the frame of
               the system, pumped by the main window's processMessages, closeRequested() when the user closes one
               Own title bar (create ownTitleBar, editor): window without the system's frame, the program draws the
               bar and reports its strip (setTitleBarArea); Win32: WM_NCCALCSIZE/WM_NCHITTEST (the system keeps
               moving, snapping, double click), SDL: borderless + SDL_SetWindowHitTest (X11/Wayland; the double click
               is recognized by the window itself, noteTitleBarPress)
               Input.h: key state with Windows VK codes; Keys.h provides VK_* under Linux too. The middle and
               the side buttons of the mouse arrive as keys (VK_MBUTTON, VK_XBUTTON1/2). For everything that can be
               bound Input answers by InputCode (isCodeDown, wasCodePressed, pressedCode = the first one pressed in
               this frame, for "press a key").
               Gamepad: SDL (SDL_INIT_GAMEPAD, events; Linux and Android) or XInput (Win32, asked once per frame:
               Window::pollGamepad) -> Input::onPadButton / onPadAxis; a stick pushed more than halfway counts as a
               held button of its own (kPadLeftStickUp ...), the sticks are also there as numbers (padAxis, with dead
               zone). All gamepads feed the one Input. padActive(): the gamepad was used last (hints name its buttons)
               AudioDevice.h: sound output 48 kHz stereo; AudioDevice.cpp = WASAPI, AudioDeviceSdl.cpp = SDL3
src/audio/     Mixer (voices, spatial: distance/direction/muffling; audio thread; a running voice can change its
               volume and pitch: setGain, setPitch), SoundBank + SoundSynth
               (all sounds procedural, sounds/*.wav next to the program replaces them), WavFile
src/net/       Socket (UDP, non-blocking), Protocol (messages + serialization), NetClient, Content (content that
               does not come from the seed: templates of the project, their model files and the map as one block –
               ContentPack; the Welcome names size and checksum, the NetClient loads it in pieces of 1200 B before it
               passes the Welcome on: ContentRequest/Content, window of 32 pieces, missing ones again after 0.4 s;
               largest map ±1200 m = 3.6 MB, locally ~1.6 s)
--- shared (b3d_common, also in the server) ---
src/world/     World/Terrain/Trees/Grass (generated from the seed), OcclusionMap, Forest (felling trees in chop points,
               chopping up a lying trunk with kLogChops blows -> firewood billets (up to 10 per tree: 0..7 from
               chopping up, 8..9 from the crown; bit mask 16 bits in ForestMsg::billets; start point
               Forest::billetStart the same everywhere, then physics; picked up with E, action PickBillet; they give
               most of the wood, felling only 1),
               falling physics fallTilt up to the first impact (Forest::impactSeconds); there the crown breaks
               apart (TreeEffects breakCrown: leaves and bark fly up; 1-2 billets, spawnCrownBillets) and
               world/LogPhysics takes over: the trunk alone as a Jolt body, a chain of tapered capsules along its
               crooked center line (World::trunkPath from the tree skeleton, logLocalPath) – bounces, rolls, bumps
               into trees (just as crooked), stumps, rocks, building pieces; billets are boxes. Trees fell trees:
               when felling, the authority plans (Forest::planFallHits) the hits of the falling curve on neighbor
               trunks (up to kTrunkColliderHeight), chop points from ½Iω² (kJoulesPerChopPoint); if it is enough, the
               neighbor tips over too (domino, hitTree), otherwise the trunk gets stuck there (landing angle =
               Fall::hang in the network, the physics takes over); rolling trunks knock things over via a Jolt
               ContactListener from kMinHitSpeed (½mv²). Surroundings per tree: height field 64 m from
               Terrain::heightAt + trees/stumps/rocks/building pieces in it, anew when rolling out. Only the authority
               computes (server tick, locally Game in 60 Hz steps), poses in Forest (LogPose: center of the cut face or
               of the billet + rotation); clients get them via LogsMsg (moving ones 20/s, all 2/s; 17 B per trunk, 18 B
               per billet) and glide there; lying trunks -> MoveObstacles (logs(): the same capsule pieces) for
               simulatePlayer),
               Heightmap (valley ±1 km with mountains up to 8 km: formula from ridge and eroded noise, computed into an
               8 m grid when loading; the core up to 250 m is the old terrain with the pond, unchanged),
               Water (WaterSystem: lakes and rivers from seed + settings, dig themselves into the terrain – carve in
               Terrain::heightAt, queries via a 32 m grid; Terrain::waterLevelAt/shoreDistance also apply to the pond;
               rivers with a falling surface, bed and bank; the course follows a rough route (planRoute: Dijkstra on a
               16 m grid, meters more expensive the higher above the target – around mountains and heightmap massifs
               instead of through them as a gorge; targets at the valley edge in the deepest notch); on the slope the
               course follows the fall line (only where it goes downhill to the target, at most ~63° beside it), the
               surface lies just below the terrain at the node, in pools and steps (step-pool after Peytavie 2019:
               pools 2-4 nodes, cut into the slope at most kMaxPoolCut, cascades with white water in between); sources
               (RiverSource, chosen from the terrain: foot of the slope = first node flatter than 18 %): spring pot
               (small Lake with source = true, no target of other rivers, water mesh only 1 m above the shore), rock
               spring (pot in the slope, rock gate with a dark opening), mountain lake (flat spot ≥ 15 m above the
               foot; the stream flows out of a source lake in the valley), waterfall (Waterfall: wall on the slope, pot
               in front of it; carveFall keeps the slope behind the wall and digs a niche in front of it – after all
               other waters; curtain Terrain::buildWaterfallMesh + waterfall.vert/.frag, pattern in time-of-flight
               coordinates; white water in the pot radially via extra4); rocks for it in PropModels addSourceRocks,
               large boulders addBoulder (finely subdivided, jagged); river mesh never via WaterSystem::levelAt (bends
               at steps); generated from the largest to the smallest; a course that comes close to a lake
               (kLakeReach) flows into it; a course that reaches an existing river flows into it at an acute angle
               (angle by size ratio) – rivers never cross, the main river gets wider afterwards (w² = w1² + w2²), the
               mouth target draws the water (outranks); every river bed within reach lowers the terrain (minimum), only
               the nearest sets the dam; river bed at least kMinBedHalf wide (2.6 m > terrain grid 2.5 m, otherwise
               brooks disappear patchily under the drawn terrain); tributaries lie, where the water bands overlap,
               exactly on the surface of the main river (25 m transition before) and stay below the bank within its
               bank range (otherwise the edge of their water band floats); water mesh of all waters + WaterSurface
               per water in Terrain::buildWaterMesh, flow in the vertex normal -> water.frag flow map; at mouths into
               lakes (like UE water transition materials) the surface already sinks to lake level over 25 m in the
               river data (kMouthCalm), the flow runs out, equal wave phases (River::originX/Z), planar reflection
               blended softly; where the lake surface lies, water.frag discards the river band (normal.y = 0 – water
               writes no depth, two surfaces on top of each other would give edges); flow map along the river: a
               second vertex stream only for the water (MeshData::extra4, waterVertexInput, location 3: distance
               along, across, speed – center fast, banks slow –, white water); water.frag lays out patterns stretched
               lengthwise with two phases in it (riverGradient), reflection only from the coarse layer;
               normal.y 1..2 = unrest (bends, slope); rapids by slope as white water),
               PropPhysics (loose objects of a map – scene assets "loose.cone", "loose.crate", AssetKind::Loose,
               Scene::looseProps – as Jolt bodies: figures are kinematic cylinders, vehicles the box of their body (PropMover) that shove
               them and never get pushed back, so the movement stays the deterministic simulatePlayer; a fast hit
               knocks the object up and aside at most as fast as the mover and lets it fly over that mover for 1 s.
               Fixed surroundings: height field around the objects, raised roads, shapes, blocks. The server computes
               them (Server::props_, updateProps; back at their place after kReturnSeconds at rest elsewhere) and
               sends PropsMsg – moving ones 20/s, all every second; the client runs the same physics with its own
               figure where the prediction has it (Game::updateProps) and takes the server's poses over (onProps,
               moved on by half the ping; the jump glides away in propShift_/propTurn_) except for objects its own
               figure touched within 0.25 s + ping – there it is ahead. Server API `props`),
               WorldSettings (world settings when creating: mountains, mountains in the valley (heightmap massifs),
               lakes, rivers, forest, weather kind per level 0..3, day/night length in minutes 5..720; default = the
               previous world; in world.txt, in the Welcome to the clients; the clock carries weather kind and lengths
               in the snapshot. Also: the game mode (free play or a match of a project), the size of the area of
               a match in the valley, and WorldSettings::match – what was chosen for the settings the project of the
               world defines (MatchSetting: name and number; only the server needs them, they are not in the
               Welcome)),
               DayCycle (WorldClock: time of day, moon phase, fixed cloud cover/wind strength; the server keeps it;
               weather from the server time), Wind (strength, direction, gust pattern from server time + seed; the
               server keeps the cloud shift in the clock; windGust the same in common.glsl – tree.vert/grass.vert,
               water.vert/water.frag (waterwaves.glsl), Ambience, GameAudio and clouds use the same wind)
               Players stay within ±1200 m (World::kPlayerLimit); slopes above ~42° cannot be walked (PlayerMovement);
               from chest depth one swims (isSwimming, from position + world – no network field; onGround stays true)
src/logic/     Visual logic and projects – what is developed in the editor without C++ (shared, b3d_common). Project:
               templates (AssetTemplate: assets with properties; base type "enemy" with health, damage, speed, ... in
               baseTypes(), plus custom properties only the logic reads; look as properties with PropertyDef::look:
               size (also body radius and height), width, antlers, colors (PropertyKind::Color, file "#RRGGBB") and
               model (PropertyKind::Model: text, .glb in the folder models of the project) -> MonsterStyle in
               MonsterDef, rules/Defense.h; properties of the base type are stored by their key, PropertyDef::key,
               and displayed with their translated name), a game mode (GameMode: name and phases with kind =
               DefensePhase), runes (graphs with variables and rules, see below) and the map (Project::map = name of a scene, scene/Scene.h; empty = valley
               from the seed and settings of the world). LogicNodes: catalog of the nodes (events, flow, variables,
               match, players, enemies, structures, math, comparison, places) – large finished building blocks as in
               Overwatch Workshop/Halo Forge, not "code as boxes"; nodes and pins have a key for the file (NodeDef::key,
               PinDef::key, nodeExecOutputKeys) and a displayed name. LogicGraph: nodes, links, variables and the file
               format (pins by key). LogicProgram: compiler and execution – the graph is compiled into flat register
               bytecode when loading (like Blueprints: graph -> instructions -> bytecode; constants folded, math nodes
               before the action when needed, branches as jumps, loops and sequences as calls), LogicVm runs it per
               event (at most kLogicBudget instructions).
               Performance: the rules of a match only run on an event and only on the server (ServerLogic.cpp) – never
               per frame; what runs per tick over many things (AI, pathfinding, combat) stays C++ and is triggered by
               the graph (node = LogicFn). New nodes: entry in LogicNodes.cpp, if needed LogicFn/LogicEvent +
               implementation in ServerLogic.cpp; offer nothing there that would have to run per frame.
               Four sides (NodeDomain, assignDomains in LogicNodes.cpp): Match = rules on the server, Camera = the
               graph of a camera rune (client, per frame), Character = the graph of a character rune (per simulation
               step of a player, server and prediction), Hud = the graph of a HUD rune (client, per frame), Any = flow,
               variables, math, comparison, vectors, places; compileLogic(..., side) refuses nodes of another side
               (nodeDomainError), the editor only offers the fitting ones. Camera, character and HUD are the exceptions
               that run more often than on an event: each one small program (~10-20 instructions, a few microseconds;
               game/CameraGraph.h, rules/CharacterGraph.h, game/HudGraph.h) – new nodes for them must stay that cheap. PinType::Vector (x, y, z – three registers, pinSlots); math for it:
               sine/cosine, remainder, blend, noise (smooth random curve), approach (frame-rate independent following),
               vectors (make/split, add, scale, blend, "Move along the axes" of a view direction, direction from
               angles, angles to a point); evalLogicOp with up to kLogicOpInputs/kLogicOpOutputs values.
               Runes (Rune in Project.h): all visual logic lives in runes – graphs with nodes, links and their own
               variables, in folders (projects/NAME/runes/FOLDER/NAME.rune, folders as directories, also empty ones;
               Project::runes/runeFolders, sortRunes; saving removes files and folders that no longer exist). The
               project names the runes every match runs (Project::projectRunes, project.txt "rune PATH" in order; the
               examples: "GameMode" = the rules of their game mode), a scene one more as its own (Scene::rune, line
               "rune PATH", like the level blueprint of Unreal) for when it is the map (Project::matchRunes). The
               server compiles them one after the other, each with the texts of those before (compileLogic texts: the
               same numbers for timer and volume names in all programs, Server::logicTexts_), and runs one LogicVm per
               rune (Server::logics_, logicRunes_): every event goes to all, variables of all are saved and in the API
               `logic` ("runes", "map_rune")/`variable`; log "Rune ... [of the map]". A rune with errors or one that is
               named and missing does not run, the rest of the project does – no example ever takes the place of a
               project: one that is missing or unreadable runs as an empty one (Project::empty, Project::problem), and
               every player who joins is told in the chat (Server::projectProblems_). Runes stay
               on the server. Older projects had the graph in mode.txt: Project::load makes it the rune "GameMode" of
               the project, saving removes mode.txt (phases and game mode name are in project.txt now).
               Files: userDataDir()/best3dgame/projects/NAME/{project.txt, templates.txt, runes/}; the example
               "Verteidigung" (assets/projects/verteidigung = the former C++ flow as a graph) is embedded
               (cmake/EmbedText.cmake) and applies as long as no project of the same name lies in the user's folder;
               likewise the second example "Sprunglauf" (assets/projects/sprunglauf: jump and run in side view –
               its runes "Character" and "SideCamera", rules/PlayStyle.h; they go to the clients as ContentPack::rules).
               Runes that belong to something (server/ServerRunes.cpp, Server::LogicScope): the rune of one object
               of the map (SceneEntity::rune, scene line "logic ID PATH": one program per object with its own
               variables and timers; it only hears the object events of its own object, an empty pin "Object" means it;
               "New match begins" runs for it at every start of the map because objects are not saved) and the
               behavior rune of templates (property "behavior", PropertyKind::Rune: it only hears the enemy events of
               their enemies). Enemy events: appears, notices a player, loses the players, is hit, thinks (twice per s
               per enemy, only fired if a rule asks: wantsThink_), arrives; orders (Monster::Order: go to, pursue,
               flee, attack a structure, stay, as usual = guard the spot it appeared at – the movement stays C++ in
               updateMonsters), "Enemy shoots",
               remember/remembered (four numbers per enemy). Abilities: event "Player triggers an action" (a key of
               the character), values per player by name (Client::values -> HudMsg), push, teleport, item count/take,
               projectiles (Server::Projectile: straight, hurt the first enemy or player, event "Projectile lands";
               one a player shot also ends at the first other player if a rule asks for "Projectile hits a player" –
               wantsProjectileHit_, it does not hurt by itself; from a vehicle it starts at the front and follows the
               ground and the roads, Projectile::grounded; ProjectilesMsg, the client draws them as flames), hurt
               enemies (around a place).
               Computer players (Server::setBots/updateBots, Client::bot; node "Set computer players" with count,
               character and strength, server API `bots`): they take slots like the NPC – Server::clients_ has
               kMaxBots slots beyond the humans allowed, so a game alone has them too –, have no connection and no
               save state (Client::connected() = a human), but are players for the rules: "Player joined", values,
               volumes, pickups, powers, the actions of their character (pressed now and then, sooner with a vehicle
               right in front). So far they drive (rules/DriveAi.h) and stand with any other character; they leave
               with the last human. More nodes for such matches: "Rank of the player" (by a value among all players),
               "Way along the road" (share of the road of the map: a lap), "Speed of the player", "Player has the
               power" / "Take power", "Player is a computer player", "Message about a player" ({name}), the figure
               choice: event "Player chose a figure" (Client::chosen, set by the action ChooseFigure – also the same
               figure again), "Player has chosen a figure" and "All players have chosen a figure" (+ how many still
               choose; computer players and characters without a choice count as chosen: Server::hasChosen); for HUD and
               camera runes "Own movement" (a speedometer) and "Own power" / "Figure has the power". World: time of day,
               clock, clouds, wind, events day/night begins, "Play sound" (SignalMsg::Kind::Sound, GameAudio::named:
               the built-in sounds by file name; no music and no sounds of a project yet).
               Characters and cameras: runes of the kinds Character/Camera (RuneKind; file "rune 1 character" with
               lines "movement side", "figure choice", "speed", "jump", "rule KEY VALUE" / "rune 1 camera" with "view
               third", "distance", "height", "lead", "fov"). Project::characterRune/cameraRune = the default (project.txt
               "character PATH", "camera PATH"), Scene::character/camera that of a map; Project::playStyles builds the
               table of the match (PlayStyles: [0] = the default, then every rune of the kind). Older projects with
               "play side" become the runes "Character" and "SideCamera" when loading (migratePlayStyle).
               Items, recipes, gathering spots: templates too (base types "item", "recipe", "gather"; there is no list
               of systems a project switches on – what a match has follows from its templates). Items (rules/
               Equipment.h): Project::itemCatalogOf builds the ItemCatalog of a match – ItemId = place among the
               item templates + 1; an ItemDef has the look (ItemLook: one of the built-in models and icons, which
               also decides where it is worn), colors, values, what it can do in the hand (chops, mine, light),
               whether it is a resource (it lies in the pouch: the first kPouchSlots such items) and whether trees
               give it. Every thread names the catalog it computes with (useItems; findItem, addItem ... read it):
               the server the one of its project (Server::items_, set in loadProject and at the start of run – the
               server inside the game runs in its own thread), the game the one from the content of its server
               (Game::items_), and without one – free play, the menus – the standard items of the engine
               (standardItems). Save states name items by their names (WorldStore players: "items=", "pouch="); the
               numbers of older ones are standard items and become the items of the project that look like them
               (ItemCatalog::like). Recipes (rules/Crafting.h, Project::recipesOf: result, count, up to three
               ingredients, station = StructureDef::station of a structure nearby, empty = by hand; action Craft =
               place among the recipe templates). Gathering spots (rules/Resources.h, Project::gatherDefsOf ->
               GatherDef, index = number of the template): look, item, amount per pick or blow, mined with a tool or
               picked up by hand, blows it holds, regrowth, and where the valley from the seed has them (GatherSpread
               – generateResources; a map places them as the asset "gather" with a template). An older project that
               named the features gathering or crafting gets these templates when loaded (Project.cpp addOldItems,
               addOldGathering, addOldRecipes), and project.txt keeps an empty line "features" that tells a project
               of today from one of then. A match always is in one of its phases: a new match enters the first before
               "New match begins" runs.
               Structures (rules/Structure.h, server/ServerStructures.cpp): what stands in a match. A template of the
               base type "structure" says everything about one (Project::structureDefs -> StructureDef, index = number
               of the template like MonsterDef; properties of the kinds Choice, Flag and Text besides numbers:
               PropertyKind): health – 0 = cannot be hurt –, foot radius, height, look (StructureLook: a built-in
               model – crystal on a stone base, wooden floor, walls, door, palisade, workbench, bed – or a .glb, size,
               glow color); where it stands (StructureGrid: free with any direction, or in the 2 m grid on a cell or
               an edge, quarter turns); its collision box (in the grid a BoxCollider for everyone – a door lets
               players through – that the paths of the enemies know, free a TurnedBox only for players:
               appendStructureColliders, the same on server and client); whether players place it (placeable, cost,
               limit per match and per player), whether its owner starts at it (spawn) and can lie in it (rest), and
               what it serves as (station: the recipes of the engine ask for "workbench"). Project::structurePreset
               gives the values that fit a built-in look (the editor: "Use the values that fit this look").
               An instance gets into the match by a rule ("Place structure": template, place, name – one that has
               the name moves and keeps its health), by the map (scene asset "structure", AssetKind::Structure,
               SceneEntity::templateName, Scene::structures; Server::placeMapStructures at every new match – what
               players built stays, Structure::built) or by a player: the build mode of the game (Game::
               updateBuilding – the templates with "placeable" in their order, a preview, structureInFront; actions
               PlaceStructure / RemoveStructure) or the node "Let the player place a structure"
               (Server::buildStructure: near the player, the spot – structureSpotProblem, the same on client and
               server: ground, area, tree, nothing else there, nobody in the way, limits –, the cost from the bag;
               one more than "per_player" replaces the oldest of the player, replacedStructure; events "Player places
               a structure" / "Player tears down a structure"). One limited per player belongs to who placed it
               (Structure::ownerKey, for the clients StructureView::owner). The rules know one by its name (text
               pins, like volumes; those players build have none). Enemies do nothing to them by themselves: an
               enemy without an order guards the spot it appeared at (Monster::home); with the order "attack a
               structure" (Monster::Order::Attack, orderStructure) it marches there along a flow field of its own
               (Server::flowTo: one FlowField per structure under attack, built when first asked, anew when
               structures change) and strikes with the "structure_damage" of its template; a structure in the grid
               that blocks its way it strikes with one and a half times its damage (strikeBlocker). Events "Structure
               is hit" (name, health, enemy) and "Structure is destroyed" (name, place) – after the rules ran, what
               has no health left is removed (Server::sweepStructures in runLogic). At most kMaxStructures (640); all
               go to the clients as StructuresMsg on a change and every 2 s, in parts with a revision (one in the
               grid 10 B: its cell, one that stands free 19 B), saved in defense.txt (structureN=..., with owner and
               "built"). The clients draw them from the templates of the content (game/SceneObjects appendStructure):
               the building pieces in the fixed mesh of the game (structureIsStatic, Game::uploadBuildingMesh –
               uploaded anew only when one is added, removed or visibly worn), the others per frame (DefenseView),
               with a health bar while damaged and a mark on the minimap for those that stand free. Lying in one:
               action LieDown (the key "Use" next to it), PlayerState::lying – simulatePlayer keeps still,
               walking/jumping = standUpFromBed, a hit wakes up (server wakeUp), healing by StructureDef::rest right
               away (Client::restRegen). The start place (Server::start_, nodes "Start place" / "Set start place",
               defaultStart in rules/Defense): where players start who have no spawn point of the map and no
               structure of their own to start at (Server::ownSpawn).
               The nexus of "Verteidigung" is the structure "Nexus" of its template "Nexus": its rules place it at
               the start place ("Nexus aufstellen", unless the map brought one of that name), give every enemy that
               appears and is no guard the order to attack it, copy its health into the variable "Nexus" for the HUD
               rune, warn once at 30, end the match when it is destroyed, and move it once in the phase Aufbau on the
               action "Nexus versetzen" (N) of the character, 3 m in front of the player (then that is the start
               place). Its walls, floor, door, palisade and workbench are templates players place, its bed too
               (one per player, the owner starts at it, lying in it heals); the action "Bett" (B) of the character
               lets the player place it ("Let the player place a structure"), and the rules keep the value "Bett" of
               every player (how many they own) for the hint of the HUD rune.
               Settings of a world (Project::settings, ProjectSetting: a name, options = a text for the player and
               the number the rules get, the standard): what a project lets the creator of a world choose. The
               server resolves them when the project loads (Server::resolveSettings -> settingValues_: the number
               saved with the world, else the standard), the node "Setting of the world" (pin of the kind
               PinType::Setting – a name, compiled to its index) reads them, the server API `setting` lists and
               changes them (WorldStore::saveMatchSettings). The example "Verteidigung" has "Runden",
               "Schwierigkeit" and "Vorbereitung"; its rules scale the waves with them. Nothing in the engine reads
               a setting by its name.
               Rounds and the vote are no engine code: the example "Verteidigung" counts its rounds in variables of
               its rune GameMode shown "for a HUD rune" (Runde, Runden, Phase, Bereite, Spieler), the vote is the
               action "Bereit" (V) of its character "Verteidiger" – the rules flip the value "Bereit" of the player
               and trigger the custom event "Alle bereit" when all have it (checked on the key, once per second while
               the vote runs, when a player joins) –, the messages of the phases are "Message to everyone", and its
               HUD rune "Hud" draws the box at the top (round, phase, clock, vote, bar of the nexus), victory and
               defeat. tools/defense_rules.py writes the rune Hud and the lower part of GameMode (nodes from 83, also
               the rules of the nexus; the
               upper part is written by hand – the test recipes name its nodes 18, 26, 36). The server API `phase`
               and the debug panel act as if the time of the phase were up (Aufbau has a rule for it).
               World -> project: world.txt "project" (WorldStore::project, --project, "New world" – if the project
               brings a map, the page shows only weather and time instead of the landscape). Clients do not need the
               files: everyone loads templates and map from the server when connecting (net/Content,
               Game::monsterDefs_); the rules stay on the server. Open: looks of items and gathering spots
               from model files of a project (so far the built-in ones), skeleton animation
               for custom models (rigid so far), behavior in the side view (enemies only patrol there), sounds and
               music of a project, switching the HUD per player; items are named in the logic by the name of their template.
src/rules/     PlayStyle (how a player plays: CharacterStyle = movement free, jump and run or drive (a vehicle:
               DriveRules, driveStep in PlayerMovement.cpp – gas, brake, steering by speed, grip and drift, bouncing
               off walls; MoveObstacles::drive. A vehicle collides with the outline of its body, not a circle
               (PlayerMovement.h VehicleOutline: a box along its heading with rounded corners, from the rules
               body_radius = half its width and body_length): against other vehicles exactly (outlinesOverlap – out
               the shortest way, sideways or back), against everything fixed at circles of its half width along the
               body (resolveVehicle: front, middle, rear; on a ramp each at the height of the deck there), pickups
               and projectiles by outlineDistance. Other vehicles are MoveObstacles::vehicles –
               VehicleBody with heading, size, mass and motion: bumpVehicles exchanges motion along the way out
               (rules "mass", "bump"), the own share at once, the other's share as a VehicleHit the server applies to
               the shoved one (Server::applyVehicleHits; its client glides there with the correction); the client
               collides with the others where they are on the server now – and shows them there: RemotePlayers
               moves a vehicle on from its interpolated state by its motion and turning over 100 ms + ping
               (Game::remoteLead), so the model is what one collides with (at 108 km/h the past is 3 m behind)),
               figure (also kFigureCar and the karts kFigureKart + driver: vehicleRules), factors on
               speed and jump, SideRules, own actions (CharacterAction: a name and its standard keys – key,
               alternative key, gamepad button –, "action NAME KEY [KEY2 [PAD]]"; whether they are held travels as
               PlayerCommand::actions; the logic only ever asks for the action, the player chooses the keys in the
               options of the game: game/Bindings) and a graph; CameraStyle = first person, third person, from the side with
               distance, height, lead, view angle and a graph; HudStyle = the HUD rune of the project (graph, built-in
               HUD on/off); PlayStyles = the table of a match, text for the content.
               CharacterGraph (CharacterGraphs, a MoveScript: simulatePlayer calls MoveObstacles::script at the start
               of every step – events "Every step" and "Action pressed", nodes read keys, movement, stamina and tune
               the step (StepTuning: speed, jump, gravity, jump now) or push. Server and prediction run the same
               program on the same state: the variables of the rune are PlayerState::memory (at most
               kCharacterMemory numbers, in the snapshot only those not 0), "pressed" compares with
               PlayerState::actionsHeld, a random number follows from the number of the command. One instance per
               thread: Server::characterGraphs_, Game::characterGraphs_.) PlayerState::character
               and ::camera are the numbers in it – they go with the snapshot, the server keeps them per client
               (Server::Client::character, applyStyle copies them into the state every tick and before the snapshot,
               since a spawn replaces the state); obstaclesFor gives simulatePlayer the player's own side rules,
               speedFactor and jumpFactor. The match itself (spawn without a player, patrolling enemies) follows the
               default character: Server::sideRules(); per player sideOf, startSpawn(&client). Logic: "Set character",
               "Set camera" (Server::setCharacter: into the play plane, a jump for the others), server API
               `character`, `camera`. Client: Game::ownCharacter/ownCamera, Player::setStyle; camera by
               CameraView: first person, Game::thirdPersonCamera (behind along the view, above the terrain),
               Game::sideCamera; the own figure is drawn as soon as the camera is not first person or the graph moved
               it away from the eyes (ownBodyShown). The camera is free beyond these views: CameraStyle::graph (the
               graph of the camera rune, sent with the content) runs before every picture – game/CameraGraph.h
               CameraGraphs (a LogicHost on the client): event "Every frame" (seconds, time), values "Camera of the
               view" (what the view above gives), position/view/movement/health of the figure, action "Set camera"
               (position, yaw, pitch, roll, view angle; Camera::roll, values clamped and never NaN), own variables as
               state. The rules of the match reach it with "Signal to the camera" (Server::sendSignal -> SignalMsg,
               repeated with five snapshots, numbers ascending so each counts once -> Game::onSignals -> event "Signal
               arrives"): shake after a hit, zoom, a camera on rails are graphs of the project, not engine code),
               SideScroller (jump and run as in 2D games. SideRules = rules of the movement, in a character rune ("rule
               KEY VALUE", table sideFields(), lane_z = the play plane); PlayRules only for older project.txt files;
               simulatePlayer computes with them as soon as MoveObstacles::side is set (PlayerMovement.cpp sideStep):
               only in the plane z = laneZ, keys left/right/jump; fixed acceleration and braking, jump from height and
               duration, variable height (releasing cuts it), half gravity at the apex, stronger when falling, coyote
               time, jump buffer, corner correction and lifting up at edges; boxes (BoxCollider = blocks of the map)
               carry you from above, other figures do not push. Counters and flags for it are in PlayerState
               (airTicks, jumpBuffer, sideFlags, powers – they go with the snapshot, otherwise the prediction would
               deviate). Server (ServerDefense.cpp updateSideGame/updateSideMonster): enemies patrol (turn around at
               edges and walls), from above you defeat them and bounce off, otherwise they hit on contact; pickups
               (Scene::pickups, DefenseState::pickupsTaken, come back after kPickupSeconds); the goal of a level is a
               volume of its map (the example: "Ziel", around a crystal that is only a model).
               What follows from it is up to the graph: events "Player fell off" (event.player_fell, below
               SideRules::abyss), "Player enters a volume" (event.volume_entered), "Player picks something up"
               (event.picked_up); nodes "Put player at the start" (player.to_start), "Defeat player" (player.defeat),
               "Give power"/"Take powers"
               (kPowerDoubleJump), "Hurt player" (player.hurt). Client: Game::sideView() (the own character plays
               jump and run) – keys A/D or arrows and Space/W (Player::setStyle), camera from the side with look-ahead
               and calm height (Game::sideCamera, values of the camera rune), own figure in the picture, HUD only
               health/power/goal (drawSideHud).
               Figures: sideCharacter (factors on speed, jump height, fall gravity, control), 0..3 like the races,
               4 = sprout (models/SproutModel: cel shading in FrameData::toonObjects, built anew per frame in the pose
               from PlayerAnimation – sproutPoseFrom, joints at shoulder/elbow/hip/knee). Chosen in
               Game::updateCharacterChoice (figure choice at the start if the character says "figure choice", C), action
               ChooseFigure -> PlayerState::figure
               (goes with the snapshot; Player::setFigure predicts it until confirmed); the race stays untouched),
               Structure (structures: StructureDef, StructureView, the grid, their collision, structureSpotProblem,
               structureInFront, restingState – see src/logic),
               Defense (building blocks of the game mode defense, docs/CONCEPT.md – the flow itself (phases, rounds,
               waves, reward, victory/defeat) stands as a graph in the project, src/logic; kinds of the phases
               Setup/Prepare/Attack/Won/Lost, enemy village behind the border, player area – clampToArea in
               simulatePlayer, enemies with MoveObstacles::roamFree/speedFactor, blow with wind-up: the hit only after
               kMonsterStrikeAt in the direction fixed at the wind-up (dodge); state DefenseState -> DefenseMsg,
               enemies MonsterView -> MonstersMsg; guards = enemies the map puts at a spot
               (Server::placeGuards from Scene::enemies, Monster::guard): they guard it (attention of the template, pursuit up to kGuardLeash around the spot, whoever hits them twice as
               far; back at the spot they rest – restGuard: nothing to simulate, recovery), do not count towards the
               wave (waveMonsters), at most kMaxGuards; defeated ones in defense.txt (guardsDefeated), a new match or
               the node "Reset guards" (enemy.reset_guards) puts all back; if all rest, the MonstersMsg goes
               out only 2 times per s; groundProblem: solid, dry, not too steep ground inside the player area),
               Resources (gathering spots of the templates of the project, from seed + terrain or placed by the map:
               picked up by hand or mined with a tool; ResourceField like Forest, ResourcesMsg, resources.txt; the
               client only draws nearby spots every frame, appendResourceNode), Crafting (the recipes of the
               project, by hand or near a structure that serves as their station; craftSupply/canCraft/craft),
               Pathing (FlowField: Dijkstra from a goal – a structure under attack – on the 2 m grid, the structures
               there with a box cost by their health instead of blocking – around them or through the weakest spot;
               server: steerNpc follows the field, a structure in the next step or after 4 s without progress towards
               the goal gets attacked; attackBlocked in rules/Structure: no blow through a box),
               PlayerMovement (deterministic movement including stamina), Combat (health, damage, attack speed – the
               server decides), Equipment (items: ItemDef, ItemCatalog – the items of the project or the standard ones –,
               inventory, the pouch of the resources), Faction (factions, camps; keys grove/iron/ember),
               Race (human/elf/orc/mossling: values and eye height in RaceDef, look in PlayerModel.cpp, stored in the
               save state by key; at most 4, 2 bits in the network),
               NpcAi (enemy AI; server: the NPC takes a player slot, locally: Game::tickLocalWorld),
               DriveAi (a computer player at the wheel, movement Drive: which keys it presses in a step –
               driveAlongRoad follows the pieces of the roads from the one it is on (so a road that crosses itself
               stays the right pass), steers at a point ahead beside the middle by its own line, passes vehicles in
               front beside them, brakes before a bend its speed does not allow (steering rad/s limits speed x bend),
               backs up when stuck and reports "lost" – the server then puts it back on the road. roadUnder: the pass
               of a road a figure is on, by distance and height),
               powers (rules/SideScroller.h SidePower, PlayerState::powers – part of the state, so the prediction moves
               by them and every client sees them at every figure; numbered from 1 in the nodes): 1 double jump (side
               view), 2 boost (a vehicle: top speed x DriveRules::boostSpeed also off the road, boostPush on top of the
               gas), 3 spin (a vehicle does not obey and brakes; the model whirls – CarLook::whirl – while the heading
               stays), 4 hold (no figure moves by its keys: simulatePlayer drops the buttons), 5 shield (no effect on
               the movement: the rules ask for it, the others see a ring of light). The server gives and takes them
               (Server::givePower/takePower, each with its own time: Client::powerUntil)
--- game only ---
src/game/      Game (main loop, screens), GameUi.cpp (menus, HUD, debug panel), Player, PlayerInventory (prediction),
               Bindings (keys the player can change: the game never asks Input for a fixed key but bindings_ for a
               command – held(Command::Jump), pressed(Command::Use), actionHeld(i) for the actions of the character
               played, label(command) for hints, which names the gamepad's button while the gamepad is in use. Every
               command and every action has three places: key, alternative key (keyboard or mouse) and gamepad; the
               standard comes from the table kCommands or from the character rune, what the player changed is
               saved in settings.txt ("bind=KEY1 KEY2 PAD COMMAND", actions as "action NAME"). Options "Controls"
               (Game::drawControlsOptions: section by section, a click on a place waits for the next key –
               updateBindCapture takes it first in the frame; a red line = the key triggers another command of the
               same context too). New keys of the game: a Command with its standard, never Input::wasKeyPressed
               with a letter; fixed are only Esc/Start (menu), Enter (chat) and the F keys of the debug tools.
               Gamepad: left stick = the walk commands (digital, eight directions – the protocol only knows keys),
               right stick looks (Player::update), in menus the directional pad and stick are the arrow keys, A =
               Enter, B = Esc (Game::padMenuKeys). Nodes "Action is held" for camera and HUD runes
               (camera.action_held, hud.action_held: LogicFn::OwnActionHeld) read the own actions on the client),
               TouchControls (phone: stick on the left, swiping on the right, buttons -> hold commands of the
               bindings (Bindings::force); fingers come via WindowSdl, android/README.md),
               SkyLight (clock -> Environment: sun/moon, light and sky colors, clouds, ground fog; haze and ground fog
               are computed by fogAmount in common.glsl, haze color warmer towards the sun: fogColorToward),
               GrassField (no grass under shapes and blocks lying on the ground: Scene::grassBare -> setBare;
               grass in 8 m pieces reloaded around the camera – the valley is too large for everything at
               once; tuft kinds short/medium/tall bunches/flowers by noise masks in world/Grass.cpp, GrassKind; thins
               out tuft by tuft from 15 to 75 m (fixed rank, GrassData.h grassKeep), the ground becomes turf to the
               same degree (terrain.frag); density by grassMask – the terrain gets the same mask per grid point: forest
               floor/dirt exactly where grass is missing),
               RemotePlayers (interpolation; vehicles moved on to the present), DefenseView (defense: match and forest creatures from the server,
               interpolated, animation; drawDefenseHud: what a structure to rest in offers, health bars of enemies and damaged
               structures – round, phase and the health of its nexus are drawn by the HUD rune of the project), resource pouch (Inventory::materials without
               a limit, not in the bag – addItem/countItem/removeItems route the resources of the match there; bottom right
               drawMaterials), action bar (drawActionBar, icons drawActionIcon: gathering, crafting, building while the
               project has gathering spots, recipes, templates players place), minimap (GameUi
               drawMinimap: north up, option "Minimap turns with you"; players, forest creatures, structures, the own start, village,
               area border from overlay rectangles), GameAudio (events -> sounds; only from data every client knows;
               footsteps by ground: world/GroundSurface surfaceAt – grass, leaves, dirt, scree, rock, snow, mud, water,
               wood; atmosphere by time of day: birds by day, at night a cricket loop, owl, frogs at the water;
               vehicles: per car an engine loop whose pitch and volume follow its speed and a loop of sliding tires,
               the own one centered, the others from where they are up to 110 m – trackVehicles, fed by
               Game::updateVehicles together with effects/VehicleEffects),
               ModelViewer (main menu "Models", --viewer: figures/trees/banner one by one with the real renderer),
               HudGraph (the graph of the HUD rune per frame in Game::drawHud: texts, bars, boxes into the overlay,
               positions in units of the interface from an anchor 1..9 as on the number pad; a text takes up to two
               numbers ("{}", "{m:ss}" = minutes:seconds) and names keys ("{key NAME}" = what the player presses for
               the action NAME of their character, Bindings::actionLabel); values of the rules by name from HudMsg; HudStyle::builtin off hides the built-in HUD – vitals, action bar, minimap)
src/ui/        Ui (immediate mode widgets, UiColor; focus(-1) = nothing selected, typing(); textField with caret and
               selection: arrow keys, Home/End, Ctrl = by words, Shift selects, click/drag/double click, Ctrl+A/C/X/V,
               long text scrolls with the caret – state of the one field with the keyboard in Ui: textOwner_ and text_;
               focusNextText for renaming in place), TextEdit (the editing of one line itself: caret, selection,
               clipboard, mouse, scrolling, drawing – Ui::textField uses it, and so does a field that must read the
               keys before the widgets, e.g. the search of the editor's drop-down list), CharacterScreen, ItemIcons
src/scene/     LiveObjects (what the logic of a match moves, turns, hides: SceneEntity::live/usable/rune, scene lines
               "live ID", "usable ID", "logic ID PATH"; an object takes everything below it in the tree along. Shared:
               the server decides the state – offset from the place in the scene, turn, hidden – and sends it
               (ObjectsMsg: 20/s while one moves, otherwise 1/s and on a change), both apply it to their copy of the
               scene and collide with the same boxes/shapes (LiveObjects::boxes/shapes with their velocity:
               rideAlong in PlayerMovement.cpp carries who stands on them; free movement stands on shapes, the side
               view on blocks). The fixed parts leave live objects out (SceneEntity::moves; Scene::blocks/shapes,
               appendSceneStatic), the client draws them per frame (appendSceneLive – geometry built anew per frame,
               so keep live objects few and small). Events "Player uses an object" (E, action UseObject, within
               reach), "Player touches an object" (only computed if a rule asks: wantsTouch_), "Object arrives";
               not saved: every start of the map begins with the objects as built. At most kMaxLiveObjects (64).)
               Scene (shared, b3d_common): scene/map as in Unreal/Unity – terrain as its own map (HeightGrid,
               world/HeightGrid.h, 2.5 m grid like the fine terrain grid; Terrain/World have their own constructors for
               it: without mountains around, pond, waters and seed forest) or seed mode (valley as before), plus placed
               objects in the scene tree (parent, position x/z + rotation relative, height above the ground – the
               heights of grounded parents add up, so lifting a group lifts everything in it; not grounded = fixed height
               above the parent; Scene::setGrounded passes the kind on to everything below the object, which keeps its
               height as a number: a group off the ground has the shape it was built in, whatever the terrain). Asset
               catalog assetCatalog(): trees per species (tree.oak, tree.birch, tree.pine, tree.spruce), models
               (model.bed, model.banner, model.nexus = a crystal on a stone base, only to look at), torch (light.torch),
               spawn point (spawn), enemy village (village), structure (AssetKind::Structure, key "structure": a thing
               with health from a template of the project, rules/Structure.h – see src/logic),
               enemy (AssetKind::Enemy, key "enemy": names a template of the project by name,
               SceneEntity::templateName, line "template ID NAME" – values and look come from the project; editor and
               scene alone show it as a standing figure, game/SceneObjects appendSceneEnemies, in the match it is a
               guard of the server), gathering spot (AssetKind::Resource, key "gather": a template of the project too,
               rules/Resources PlacedGather), group, blocks (AssetKind::Block, block.grass/block.stone: cubes of
               2 m in the grid, sceneBlock/Scene::blocks -> BoxCollider at server and client; level of the side view),
               pickups (AssetKind::Pickup, pickup.spring and pickup.box = an item box, Scene::pickups; whoever
               touches one – any movement, a vehicle with any part of its body – takes it, Server::updatePickups: event
               "Player picks something up" with its kind, back after kPickupSeconds / kPickupBoxSeconds; what it gives
               is up to the rules), volumes (AssetKind::Volume, key "volume":
               invisible box, SceneEntity::size = width/height/depth, file line "box ID W H D"; Scene::volumes ->
               SceneVolume with contains(); the logic names a volume by the name of its object: the server
               (ServerDefense.cpp updateVolumes, one bit per player and volume, at most kMaxVolumes) reports
               event.volume_entered / event.volume_left, node player.in_volume asks; e.g. with player.defeat a zone in
               which players die. Only the editor draws their edges; server API `volumes`; in the logic inspector the pin
               "Volume" is a list of the volumes of the map, the one selected in the scene first: Editor::volumePicker),
               roads (AssetKind::Road, folder "Roads"; Scene::roads -> SceneRoad: a centripetal Catmull-Rom spline
               (roadSplinePoint: no overshoot where points stand unevenly far apart; an open road runs straight beyond
               its ends) through the
               objects "road.point" below the road in the tree, in their order – fewer than two: a straight piece –,
               sampled every kRoadStep, on the terrain plus a lift, a little more where it passes over itself again at the
               same height (a level crossing: no flicker); file line "road ID WIDTH CLOSED". The height of its points
               above the ground lifts it: a monotone cubic curve along the road through those heights (roadSlopes,
               Fritsch-Carlson – the slope never jumps and the curve never overshoots: ramps begin and end gently, the
               top of a bridge is a crest; SceneRoad::raised). A raised
               road carries players and vehicles (groundHeight), has rails from kRoadRailFrom and below it a dam nobody
               passes – except where a lower road runs beneath (SceneRoad::underpass; PlayerMovement resolveRaisedRoads,
               the same rule): a bridge; appendRoadDam draws dam, deck, rails and the faces at the opening. Where a spot
               lies relative to the roads is asked per pass (rules/PlayerMovement.h roadSpots -> RoadSpot: the nearest
               point of the center line of every run of pieces within reach; RoadSegment::road/along tell the pieces of
               one road and the way along it) – never against single pieces: the piece ahead on a ramp lies higher and
               would count as a wall or lift the figure in steps. game/SceneObjects appendRoad
               draws one ribbon with curbs, edge lines and a dashed center line; Scene::roadSegments -> MoveObstacles::
               roads on server and client: driving beside every road is slower (DriveRules::offroad, "rule offroad");
               no grass under roads, shapes and blocks on the ground: Scene::grassBare. Editor: "Add point" in the
               inspector of the road (Editor::addRoadPoint), the points as posts in the picture, moved like objects),
               shapes (AssetKind::Shape, folder "Shapes" of the asset browser: shape.box/wedge/stairs/sphere, ShapeKind = sub; blockout bodies of
               any size: SceneEntity::size, look (ShapeLook), steps, corners = height of the top face at its four corners
               as a share 0..1 – a wedge is a box with the front corners at 0 –, solid; file lines "box", "shape ID LOOK
               STEPS C0..C3", "ghost ID" = without collision, also for blocks. sceneShape gives the parts (stairs one per
               step) as rules/PlayerMovement ShapeCollider: drawn by game/SceneObjects appendShape (top face as the same
               two triangles 0-1-2/0-2-3 as shapeTopAt) and collided with via MoveObstacles::shapes – only players (like
               the beds; enemies and their pathfinder do not know them yet, nor does the side view): low edges up to
               kStepUp and gentle slopes are walked onto, you stand on top; Scene::shapes on server (Server::shapes_,
               log "N shape parts with collision", server API `shapes`) and client (Game::sceneShapes_)). Built-in example scene "Sprunglauf"
               (assets/scenes, embedded; loadSceneNamed/listScenes know it as long as none of the same name lies in
               the folder); "terrain custom EDGE flat H" = flat map without heights.bin. File:
               userDataDir()/best3dgame/projects/PROJECT/scenes/NAME/scene.txt (+ heights.bin; sceneDirFor(name, project),
               loadSceneNamed(name, error, project): the project's own, then the older shared folder userDataDir()/scenes,
               the built-in examples, any other project). Game: best3dgame --scene NAME (locally,
               Game::loadScene; trees in the World, the other objects from game/SceneObjects – shared with the editor:
               the unmoving uploaded once, torches/models per frame; start at the first spawn point). The editor's
               "Play (F5)" saves and starts the game like that (output in editor/play.log).
               Map of a match (defense): if the project of the world names a scene (Project::map), the server builds
               the world from it (Server::scene_, Scene::makeWorld: own map or valley from the seed of the scene + placed
               trees; settings of the match from world.txt, area at most as large as the map) and reads what it
               prescribes for the match: spawn points, enemy villages (World::places = MapPlaces –
               defaultStart/villageFor in rules/Defense, round 1 the first village, then in turn; startSpawn), structures
               (Scene::structures -> Server::placeMapStructures), guards
               (Scene::enemies -> Server::placeGuards) and gathering spots (Scene::resources -> generateResources(world,
               placed); own map: only these). New world: time of day of the scene. The clients load the scene from the
               server when connecting (net/Content) and build the same world with the same code – therefore only fix
               the order of trees and gathering spots (numbers in the network) in Scene. In the picture the client
               then leaves out what is state of the match (appendSceneStatic/Dynamic with match: structures, gathering
               spots, village and placed enemies come from the server); the unmoving of the scene and the structures
               that are building pieces share one mesh (Game::uploadBuildingMesh). If the scene is missing: message, the valley
               from the seed applies
src/editor/    Editor (program best3dgame_editor), one class in several files. It starts with the project selection
               in a small window of its own (kLauncherW x kLauncherH units, like the launchers of other engines;
               Editor::fitWindowToPage makes the one window small while the selection is shown and gives it back the
               size of the editor – maximized as it was, "editor-size" in panels.txt – when a project opens;
               platform/Window::resize; a start straight into a project keeps the editor's size meanwhile). EditorProjects.cpp: the projects as cards with a picture and their name (the
               ones opened last first), a search above them, a right click (or "More ...") = menu: open, show the
               folder, duplicate (the whole folder), remove its own picture, delete / reset to the example; new
               project: empty (Project::empty, the default) or a copy of an example (a map it brings is copied as a
               scene of the project's name); button to the options; at the bottom the folder of the projects with
               "Change ..." (logic/Project.h setProjectsDir: kept in userDataDir()/best3dgame/projects-folder.txt,
               so game and server find the projects there too; a folder dropped onto the window does the same).
               Pictures of the projects: the user's own (an image file dropped onto a card, or "This view as the
               picture of the project" in the inspector of the scene: preview.png/.jpg/.bmp in the folder of the
               project) or else the view of its scene the editor takes on Ctrl+S, when the project is closed and
               when the editor is left (Editor::wishPicture/updatePicture: a capture of the frame without the
               interface, cut to the scene; userDataDir()/editor/previews, keyed by the place of the project); they
               lie in the image atlas from kPreviewStripTop (cells kPreviewW x kPreviewH, 30 of them; the atlas is
               2048² since). Everything else needs an open project.
               Building blocks of its interface lie in src/editor/ui (theme, icons and their SVG reader, dimensions
               and text helpers, context menus/explanations/key wait, drop-down list); the workspaces and pages that use
               them stay in src/editor.
               Frame of the window (EditorChrome.cpp, dimensions ui/EditorLayout.h): own title bar (drawTitleBar: on the
               left the button "Project: NAME", "*" = unsaved – it opens the project menu, EditorMenu.cpp: save, undo,
               redo, play, project selection, projects opened last, folder of the project, options, quit; while the menu is open
               Input::swallowFrame hides mouse and keys from everything below, so updateMenu runs first in the frame
               and drawMenu last), main bar (tabs – EditorTabs.cpp –, "Save" = scene and project
               (saveAll, Ctrl+S), "Play (F5)" = play(); the arrow beside it chooses how the game starts – Editor::PlayMode: in
               the editor, a window, full screen, or online with a local server and two players – and that choice is what F5 does
               (saved as "play-mode"); while a game it started has the focus the editor draws ~15 pictures per s), the workspace between contentTop() and contentBottom(), status bar (say() = message,
               hint_ = what mouse and keys do here, figures_ on the right). Areas have a title strip (panelHeader); every
               edge between two areas is a divider() the user drags – sizes per kind of tab in size_[] (Editor::Size),
               saved by name in userDataDir()/editor/panels.txt together with the options, the projects opened last,
               "maximized" and "monitor" (not in test runs). Options (EditorMenu.cpp drawOptionsPage, a page of its own
               with the scene running next to it): theme, language, interface size (50..200 %; Editor::s() is a fixed
               size like in other tools: Window::displayScale times this option, one unit = one pixel at 100 % – a
               larger window shows more, only a window too small for the layout shrinks it; key "interface-size"),
               font size (Overlay::setTextScale – rows keep their height, so texts must be fitted: fitText/wrappedText), graphics
               of the scene in the editor (Editor::Gfx: shadows, antialiasing, render resolution, reflection, clouds,
               light shafts, bloom, occlusion; -1 = as the renderer starts), "open the last project at the start". Steps that would discard unsaved work need a second click
               (confirmed()). Colors: ui/EditorTheme.h – themes graphite (default), slate, light, bronze (= the look of
               the game); all editor code takes colors from th(), the widgets from UiTheme (Ui::setTheme); the editor
               draws text without shadows except in bronze (Overlay::setShadows).
               Icons (ui/EditorIcons.h, enum Icon; Editor::icon/iconCentered with a color of the theme): drawings are SVG
               files in assets/icons (24 x 24 grid, outlines of width 2 – as Lucide/Feather, README there), embedded by
               CMake (EDITOR_ICONS) and read by an own small reader (ui/SvgIcon.h: path, line, circle, rect ...; no
               library). They are rasterized in the pixel size of the interface (kIconSize units; anew when it
               changes) into the strip of the image atlas below the thumbnails – do not build symbols from rectangles.
               The strip has 64 cells: every icon small, and large only those the cards of the asset browser show
               (kLargeIcons in ui/EditorIcons.cpp; an icon without a large picture is drawn small there). What an
               object is shows an icon of its kind (Editor::kindIcon(AssetKind): tree, light, spawn point, volume,
               group, gathering spot, building piece, road, pickup, structure, village, loose object ...) – in front of
               every row of the list of the objects and on the cards of assets without a thumbnail (group, volume).
               Bars are compact (ui/EditorLayout.h: title 24, bars 26, rows 22 units; buttons in a bar leave kBarGap,
               their label kButtonPad; Editor::dropButton = a button that opens a list). The mouse cursor shows what
               dragging does (Window::setCursor, CursorShape: double arrow over a divider, four arrows while a row, card
               or tab is moved).
               Linked prefabs (scene/Prefabs.h, shared; editor: EditorPrefabs.cpp): a prefab of the project
               (ProjectAsset "prefab", file runes/PATH.prefab = its objects as a small scene) is placed as an instance
               – a group that names it (SceneEntity::prefab = path, prefabStamp = FNV-1a of the state of the prefab
               its objects are; scene line "prefab ID STAMP PATH") with the objects below it. The scene file holds the
               objects too, so a scene alone is complete. syncPrefabs fills every instance whose stamp is not that of
               the prefab anew (new numbers for its objects; instances inside a prefab too): the editor for the open
               scene (opening it, after "Update the prefab from this"), the server for the map of a match when it
               loads it (Server.cpp loadMap, log "Map: N prefab instances filled anew") – the clients get the map like
               that. Making a prefab ("+ New" in the asset browser, script `asset-prefab`) turns the selection into
               its first instance; its card places more. Changes inside an instance stay local until the prefab
               changes; the inspector of an instance: "Update the prefab from this" (the instance becomes the prefab,
               Editor::prefabTextOf), "Reset", "Unlink". Script steps: `prefab-update ID`, `prefab-reset ID`,
               `prefab-unlink ID`. Renaming or moving the card keeps the instances of the open scene
               (Editor::prefabPathChanged); instances in other scenes then name a prefab that is gone and keep their
               objects.
               Keys and mouse (EditorHelp.cpp): F1 shows one page above everything with what mouse and keys do in
               the scene, the asset browser, on the canvas of a rune and everywhere (updateHelp first in the frame,
               drawHelp last; F1, Esc or a click close it; script step `help`). It lists the hints of the status bar
               part by part – a hint that belongs there is a constant in ui/EditorHints.h (trKey, parts separated by
               "  ·  ") used by both. The inspector of the scene only has a button for it.
               Autosave and recovery (EditorRecovery.cpp): while there is unsaved work a copy of the project and
               the open scene is written every two minutes into userDataDir()/editor/recovery/PROJECT (only when a
               step of the history was added since the last copy – Editor::editCount_ – and nothing is being dragged
               or typed; ~35 ms for the example "Runen"); the files of the project stay untouched. Saving, closing the
               project or leaving the editor removes the copy, so it only remains after a crash: a project opened with
               one shows a strip at the top of the workspace (updateRecoveryBanner first in the frame, drawn last) –
               "Restore" takes the copy as the unsaved state, "Discard" deletes it; until then nothing overwrites it.
               Test runs write no copy on their own and end like a crash: script steps `autosave`, `recover`,
               `recover-discard`.
               Asset browser (EditorAssets.cpp): three tabs at the left of its strip (Editor::AssetTab, saved as
               "asset-tab"). "Geometry" and "Gameplay" are the assets of the engine – the same in every project, not
               stored in it – in the fixed categories of the catalog (AssetDef::category; Editor::engineTabOf: spawn,
               volume, village, group, pickups, the enemies and the structures go to Gameplay, the rest to Geometry; the category
               "Templates" there shows the templates of the project (a card places an enemy or a structure, by its base type); cards AssetEntry Engine, path "engine:KEY",
               Editor::engineEntries, in the order of the catalog). "Project" is what the project itself consists of,
               in its folders (Project::runeFolders): runes, templates (AssetTemplate::folder), scenes, prefabs and model
               files (Project::assets = ProjectAsset: path in the project + key; project.txt "assets 1", "asset PATH
               KEY", "template-folder NAME FOLDER"). Older projects listed the engine's assets there too: loading drops
               them and the folders that only held them (Editor::dropEngineAssets; saved so with the next save). Left of
               the cards the folders as a tree (Editor::drawAssetTree; in the project with arrows to fold, a card dropped
               on a row moves there, right click = menu of the folder; in an engine tab "All" and the categories; its
               width is the size "assets-tree"). Strip: tabs, the path (every part a button), search, in the project
               filter, order and "+ New"; below it the cards (AssetEntry: Folder/Rune/Template/Asset/Scene/Engine; names
               unique within a folder):
               click = choose (the inspector shows it: drawAssetInspector/drawRuneInspector) and arm an asset or
               template for placing, double click = open, right click = menu (rename, move to, delete; on empty space:
               new folder, rune, character, camera, HUD, enemy template), dragging a card onto a folder card or a part
               of the path moves it, into the scene places it; F2 renames in place, Del deletes. Editor::renameEntry/
               moveEntry/deleteEntry do it for every kind of the project (moveFolder, moveRune, renameTemplate:
               references follow); an asset of the engine is only placed. A scene is a folder on disk:
               renaming, duplicating and deleting it (EditorSceneFiles.cpp: Editor::renameScene/duplicateScene/
               deleteScene) work on that folder right away and are not undone with Ctrl+Z – deleting asks with a second
               click and refuses the map of the project and built-in examples; the map of the project, the folder of
               the card and the open scene follow a new name. A fourth tab "Favorites" shows the cards the user
               marked with the star in a corner of a card (or the menu of the card) and, as its second list, what was
               used last (placed or opened, the newest first, Editor::noteAssetUsed) – cards of any tab, per project,
               kept with the settings of the editor (dropUsed_ "asset-favorites:PROJECT" / "asset-recent:PROJECT",
               keys as cardChosen_; renaming and moving keep them: Editor::assetPathChanged). F2 and Del only act in
               the tab of the project. Objects placed from an asset are named like
               it (placingName_). Search and filter in the strip: with a text in the field or a kind chosen (AssetFilter)
               the cards are everything of the tab that fits – in the project from all folders (Editor::searchEntries;
               the folder or category of a result stands on its card). Order of the cards in the project: name A-Z, Z-A
               or kind (Editor::sortEntries, folders always first; saved as "asset-sort").
               The mouse resting on a card shows its whole name and what it is (Editor::entryTip: content of a folder,
               nodes and use of a rune, values of a template, key and purpose of an engine asset, objects of a prefab,
               size of a model file, kind of map and objects of a scene). Explanations at the mouse in general:
               Editor::tip(key, title, lines) in every frame the mouse is over the thing, drawn last by drawTip
               (ui/EditorPopup.cpp; after kTipDelay, at once when coming from another explanation).
               The folders shown before are a history as in a file manager (assetBack_/assetForward_; drawAssets
               notices a change of assetFolder_ itself): the side buttons "back"/"forward" of the mouse over the area
               or Alt + left/right go through it (Editor::assetGo); "back" leaves a search. The side buttons arrive
               as the keys VK_XBUTTON1/VK_XBUTTON2 (platform/Window*, Input::wasKeyPressed).
               Assets of the project itself (ProjectAsset::key/data): a prefab (kPrefabKey; "Save as a prefab" in the menu
               of a row or "+ New": the selected objects with everything below them as the text of a small scene,
               file runes/PATH.prefab; placing puts copies into the scene – they are not linked) and a model file
               (kModelFileKey, data = its name in the folder "models": drag a .glb onto the window – Window::
               takeDroppedFiles, Editor::importModelFile copies it there – or "+ New" -> "Model files of the project";
               placed as an object of the kind ModelFile with SceneEntity::model; drawn by appendSceneDynamic with the
               list of loaded model files (templates first, then the scene's: Editor::reloadProjectModels, Game::
               loadProjectModels/loadSceneModels, Server::buildContent sends them to the clients); without collision).
               The scenes of the project are cards too (EntryKind::Scene: open, use as the map, move to a folder –
               Project::sceneFolders; "+ New" -> "Scene ..." leads to the page with the form).
               Drop-down lists (ui/EditorDropList.cpp, Editor::dropField + DropItem): the building block for choosing one
               of many values, as the <select> of a web page – the field shows the value, the list opens below it over
               everything (updateDropList first in the frame, drawDropList last, also in tab windows), check mark at the
               value that applies, a search field on top, keys, wheel; entries marked as an action (with an icon)
               stand above the values, then "Recently used" (the last 3 values chosen in lists of the same usedKey –
               the volumes: per project –, saved in panels.txt as "used KEY<tab>VALUE"). Use it for new choices instead of rows of buttons; Editor::dropRow is the same as a framed row with its label like Ui::choice – every choice among names (runes, templates, objects, model files, the options of a property, figures; Editor::pickName) is one, the arrows of Ui::choice stay for a few fixed levels (brush, movement, view, kind of a phase, options of the editor). The pin "Volume" of the
               logic uses it (EditorRunes.cpp) with the action "Pick in the scene" (opens the map, the volume under
               the mouse glows, a click sets the pin and the rune tab comes back).
               Context menus and renaming in place (ui/EditorPopup.cpp): openPopup(items) at the mouse (PopupItem: label,
               shortcut, action; a heading; a row of colors), updatePopup first in the frame / drawPopup last (it takes
               the input like the menu of the title bar); beginRename(key, text) + renameField(key, ...) where the name
               stands. Names in the inspector: Editor::nameField (keeps what is typed until Enter or leaving the field).
               Numbers: Editor::numberField – dragging left/right on its label changes the value (faster for large
               values, Shift x10, Ctrl x0.1; the mouse cursor shows it); vectorRow puts three of them into one row
               (position X/Y/Z – Y is the height –, width/height/depth of a volume or shape).
               List of the objects (EditorSceneTree.cpp): rows can be dragged – onto the edge of a row = in front of or
               behind it, onto its middle = into it (Scene::moveInTree; several selected rows move together) –,
               renamed in place (F2) and colored (right click; SceneEntity::color, kRowColors in ui/EditorTheme.h). Rows
               with children fold (treeFolded_), a field above the list filters by name, and every row has an eye and
               a lock: hidden objects are left out of the picture (Editor::shownScene = a copy without them, also for
               the trees), locked ones are not selected by a click into the scene – both with everything below them
               (updateTreeFlags) and only for the session (not saved, not undone). An object selected in the scene
               comes into view in the list (revealInTree).
               Copying objects (EditorClipboard.cpp; Ctrl+C/X/V, menu of a row): the selection with everything below
               it becomes a small scene of its own (Editor::clipOf: top objects with their pose in the world), its
               text goes to the clipboard of the system – pasting works across scenes, projects and editor windows
               (insertClip; at the mouse if it points into the scene). A frame dragged in the scene selects what lies
               in it (updateMarquee; not groups, hidden or locked objects).
               Undo and redo (EditorHistory.cpp; Ctrl+Z, Ctrl+Y / Ctrl+Shift+Z, project menu): no tool reports its
               changes – whenever input has come to rest (updateHistory: not during a drag or while typing) the editor
               compares Scene::text() and Project::text() with the last step and keeps the state before (HistoryStep:
               scene and project as shared copies; heights of a custom map as the patch sculpting changed,
               terrainTouched_). So new tools are covered without doing anything; what is neither in the scene nor in
               the project (camera, selection, options) is not undone. Another scene or project (documents_) starts
               the history anew.
               Tabs (EditorTabs.cpp, Editor::DocTab, tabs_/activeTab_): documents in the main bar as in Unreal or
               Visual Studio – "Project" always first and only as its icon (its name under the mouse; the button of
               the title bar only says "Project", the window title names it), "Scene" always, every rune and template
               opened with a cross to close (or the middle mouse button on the tab); all but the project can be dragged to another place (tabDrag_, moveTab); the kind of the active tab is the workspace (workspace_: Scene, Project, Logic = its rune
               runeOpen_, Templates = its template); a rune tab keeps the section of its canvas, and a rune opened again
               shows the spot it was left at (Editor::runeViews_, per project and rune, saved in panels.txt as "rune-view").
               Tabs in their own window (EditorWindows.cpp, Editor::TabWindow): a rune tab leaves the main window by
               "Open in its own window" (right click on the tab) or by dragging it down out of the bar, and comes back
               by "Into the main window"; closing its window closes the tab. It is the same process – one project, one
               history: platform/Window::createExtra makes a further window (the main window keeps pumping the messages
               and hands every window its events; Win32: each has its own window procedure), Renderer::
               addOverlayWindow gives it a swapchain of its own that shows only an overlay (FrameData::windowOverlays;
               drawn into the frame of the main window, one submit and one present for all, MAILBOX so a hidden window
               never blocks – hence only runes: scene and template preview need the 3D picture of the main window).
               The editor code draws into "the current window": window_, overlay_ and ui_ are pointers that
               drawTabWindows sets to the tab window's while it is drawn, and the state of the logic workspace
               (LogicView: rune, section, selection, drags, errors ...) is swapped into the members for that time.
               Code that changes what the main window shows (openTab, enterTab, undo) takes the main window's set back
               for its scope (MainViewScope). A new member that belongs to the canvas of a rune goes into LogicView
               and swapLogicView; every window compiles anew when the project changed elsewhere (projectRevision_).
               Playing in the editor (EditorPlay.cpp, PlayMode::Editor, as Unreal's "Play in Editor"): no second
               program – Game runs embedded (Game(Window&, Renderer&), begin / frame(view, FrameData&) / end; the
               program best3dgame runs the same through Game::run) with the editor's window and renderer in the area
               of the scene, exactly as large as it is shown there (another tab: the whole workspace) – the panels
               around it stay usable; the rules run on its server thread as in single player. In and out quickly: the
               game starts with the mouse; Esc frees it for the editor (the game runs on, Game::pauseMenu_ only on a
               second Esc), a click into the game takes it back (Game::frame); while the game has the mouse the editor
               sees no input (swallowFrame after the game's frame). The game draws its HUD into
               its own overlay from 0, 0 (viewWidth/viewHeight instead of the client size), the editor appends it moved
               into the section (Overlay::append) and gives the game the mouse from that corner (Input::setOrigin).
               Meanwhile the editor draws only its bars; Shift+F5 or "Stop" ends it (also the game's "Quit" / leaving
               the session), then the editor loads its scene, models and graphics levels into the renderer again.
               It plays what the editor has, unsaved changes included: Project::setInMemory / setSceneInMemory hand
               copies to Project::forName and loadSceneNamed in this process (server thread and game) while it runs.
               New code in Game: never window_.clientWidth() (viewWidth), never window_.requestClose() (quitGame).
               Page Project
               (EditorProjectPage.cpp, three columns, scrolls as a whole): name, map, character and camera
               (choice, open, new; EditorStyleRunes.cpp: the tab of a character is a form – movement, figure, values –
               with "used by": project, open scene; the tab of a camera is the canvas with the nodes of the camera
               side, its view and values in the inspector while no node is selected: drawCameraInspector); game mode name and phases; runes of the project (state of their compilation, add, remove,
               new; the rune of the map if the open scene is it) and templates – a click opens them in a tab.
               Editor::compileProject compiles the rune shown (errors at the canvas) and every rune of a match
               (matchRuneErrors_, projectPlayable: F5 only plays without errors).
               Workspaces: "Scene" (EditorScenePanels.cpp, as follows; the strip above the scene names the scene –
               a click opens the list of the scenes: open, new, "use as the map of the project"; without a scene the
               list is shown), rune and template tabs (EditorLogic.cpp, shared helpers EditorLogicDetail.h: canvas with nodes from the catalog, connect pins by dragging – color =
               kind, right click disconnects; a link dropped on empty canvas opens a list of the nodes with a fitting
               pin, the chosen one is inserted there and connected: EditorLogicSuggest.cpp –; several nodes at once
               (EditorLogicSelect.cpp: logicSelected_ = the one the inspector shows, logicAlso_ the others – Shift or
               Ctrl + click, a frame dragged on empty canvas (LogicDrag::Frame), Ctrl+A; dragging moves them all, Del
               deletes, Ctrl+D duplicates with the links among them; Ctrl+C/X/V: the nodes, their links and the
               variables they name as text of a .rune file in the clipboard of the system (Editor::nodeClipOf/
               insertNodeClip) – pasted at the mouse, also into another rune or project; nodes of another side are left
               out, missing variables come along); the right mouse button moves the section; comments
               (EditorLogicComments.cpp, LogicGraph::comments = LogicComment: frame with a title and a color around
               nodes, rune file line "comment NO X Y W H COLOR TEXT"; only for the reader – the compiler does not know
               them and the styles packed for the clients leave them out, appendText(out, false)): C puts one around
               the selected nodes, a click on its title selects it (commentSelected_, instead of nodes), dragging the
               title moves it with the nodes and comments that lie in it, the corner at the bottom right resizes, a
               second click on the title renames, Del deletes it alone, Ctrl+C/X/D take it with its nodes;
               watching a match played in the editor (logic/LogicWatch.h: a handoff inside the process like
               Project::setInMemory – Editor::startPlayInEditor turns it on, the server notes per rune which nodes ran
               in an event and the values of its variables, Server::noteWatched; LogicProgram::origin/originAlso name
               the node of every instruction, Entry::node/bodyPc the event once its filters are passed;
               LogicVm::setWatched – off everywhere else, one branch per instruction): on the canvas the nodes that
               just ran glow with the flow between them, a number above each counts the events it ran in, the variables
               show their values (Editor::updateLogicWatch, watch_). A rune tab of the main window therefore shows its
               canvas while the game plays (the game runs on behind it without input and picture,
               Editor::updatePlayInEditor); a rune in its own window shows it next to the game. The numbers stay
               after the match until the graph is edited. Only the rules on the server so far (runes of the match, of
               the map, of objects, behavior) – not the graphs of cameras, characters and HUDs;
               fixed values in the inspector on the right (nothing selected: name and use of
               the rune), variables of the rune on the left, compile errors red at the node and as a list below the canvas while there are any; templates with properties – the values on
               the left, next to them "Look" (color fields with suggestions, model from the folder models) and the
               preview: the real renderer draws the model in the studio into a section (setSceneRect,
               previewMesh_/previewModels_), it walks and strikes; the explanation of a property appears under the
               mouse; saving into the project, "Play (F5)" starts a new test world with the project). Scene:
               strip of tools, scene tree, inspector, asset browser (per enemy template of the project a card
               with an icon in its colors, drawTemplateIcon – an enemy of this template gets placed, in the picture with
               its look; selected it shows its attention in red and kGuardLeash outside, in the inspector you change
               the template; the scene is only computed in between: Renderer::setSceneRect – all scene targets in this size, created anew only after 8
               frames of the same size, stretched until then), gizmo at the selected object (EditorGizmo.cpp: drawn in
               screen space via the overlay, W/E/R move/rotate/scale, Shift snaps, Esc while dragging aborts; snapping is also
               a setting at the right end of the strip above the scene (Editor::snapOn_, snapMove_ in m, snapTurn_ in
               degrees; saved as "snap", "snap-move", "snap-turn"): on = the gizmo and placing by click snap to these
               steps and Shift drags freely, off = Shift snaps to them; heights and sizes use half the step, corners of
               a shape a quarter; blocks and building pieces keep their own grid; at a volume
               or shape alone "Scale" shows squares at its sides and corners instead of the axes (as Unity's
               BoxBoundsHandle / the corner mode of Unreal's CubeGrid; Editor::sizeBox, updateSizeDrag ->
               applySizeGrowth): a side moves alone, the opposite one stays, Alt = both; a corner follows the mouse in
               the screen plane and moves its three sides; Ctrl at a golden top corner of a box/wedge raises only that
               corner (SceneEntity::corners); a second click on the selected volume/shape chooses the side or corner
               there (Editor::part_, pickPart): it glows light blue and the gizmo sits at it with arrows along the axes
               of the object (Handle::Part, applyPartMove – a side one arrow, a corner three; the height arrow of a top
               corner of a box/wedge raises only it), Esc goes back to the whole object; the inspector scrolls with the
               mouse wheel when it is longer; placing and moving on the ground land on any object of the scene, not only
               on the terrain (groundUnderCursor: ray against the triangles of meshes_ by object, sceneParts_, the
               selection left out when dragging it; on a wall the object sits at that height, sticking in it), the marker lies on that
               surface; no ring on the ground under the selection (the outline shows it); dragged
               trees stand at the new spot via TreeMotion::placed, the forest is only set up anew when releasing – only
               the positions: Renderer::updateTreePlacements), viewport with fly camera (RMB + WASD/Q/E; no collision:
               it flies through ground and objects), selection of one or several objects (EditorSelection.cpp: Shift + click
               in the picture adds or removes one, in the list Ctrl + click one and Shift + click a range; selected_ =
               the one the inspector shows and the gizmo sits at, alsoSelected_ the others; the gizmo applies its change
               to all of them around that pivot – Editor::grabs_ –, delete/duplicate/"On the ground" to all, "Put into a
               new group" makes them one object), outline around the selection and everything below it in the tree
               (Editor::buildOutline -> FrameData::outline; SceneParts tells which object produced which triangles),
               selecting/dragging, placing by click, terrain brush (raise, lower, smooth, flatten; only the
               rectangle it changed is computed and loaded anew – Editor::noteTerrainChange/uploadTerrain ->
               World::updateTerrainData -> Renderer::updateTerrain: the rows go into a staging buffer and are copied at
               the start of the next frame (TerrainRenderer::recordUpdates), nothing waits for the GPU: < 1 ms instead
               of 60–80 ms for the whole terrain; grass, placed trees and the mesh for ray-traced shadows follow when
               the mouse is released; a change at the edge of the map still loads everything). Thumbnails in the asset browser (EditorThumbnails.cpp): every
               asset on its own on a small map pictured with the real renderer (Renderer::requestCapture/takeCapture:
               grabbed before the HUD), saved in userDataDir()/editor/thumbnails.bin one by one with a key per asset
               (thumbKey: AssetDef + kThumbVersion) – they survive restarts and builds, only a new or changed asset is
               rendered (5 frames), and that behind the project selection (updateThumbnails; steps that build a world
               wait via whenReady). After changed models: increase Editor::kThumbVersion, or --new-thumbnails, or the
               button in the options. 128² into the image atlas of the interface (HudRenderer binding 1, Renderer::uploadUiImages,
               Overlay::image: u from 2 = image atlas); a test run with --screenshot writes it as FILE.thumbnails.bmp.
               Game and editor share everything except main (CMake library b3d_client)
src/models/    PlayerModel/TreeModels (procedural meshes; vehicles: appendVehicleModel – the car, or a kart with its
               driver sitting at the wheel (PlayerPose::seated: pelvis on the seat, tilted with the kart, hands on the
               wheel turned by the steering; the sprout: SproutModel appendSproutSeated – built once per step of the
               wheel at 40 % of her segments, SproutModel gDetail/seg, then only moved: ~0.4-0.8 ms per sprout kart in
               the picture instead of 7-20 ms) – with a CarLook per vehicle: it
               leans by the ground under its four wheels (Game::standingAt at carWheelSpot: up a ramp, across a
               slope), out of a bend and with gas and brake, the front wheels turn into the bend and against a slide,
               all wheels roll, flames at the back with a boost, a ring of lights with a shield; computed per frame on
               every client from the states it shows, nothing of it in the network), MonsterModel (forest creature with animation, the crystal on a stone base = the built-in look of a structure, enemy
               village; eyes and crystal in the material "glow" 8 of character.frag; the building pieces among the built-in
               looks of structures are models/StructureModels: floor, walls, door, palisade, workbench on the terrain,
               darker when damaged; recolored and reshaped per enemy
               kind via MonsterPose::style = MonsterStyle of the template – bark/moss in shades of the two base colors,
               the eye color wanders in hue per individual; enemies with a custom model: monsterModelInstance, the rigid
               model bobs, lunges at the blow and sinks at death), PropModels (props: stones, ferns, branches, reeds at
               the pond – from seed and terrain, one fixed mesh up to 180 m around the start; props.vert with wind +
               character.frag material plant/stone, stones at the pond wet; shadow maps without wind, not in the
               ray-tracing scene), ModelKit (shared parts: lofts, tubes along curves, winding and outline hull for
               culled toon meshes), SproutModel (anime figure after a concept image, only in the model viewer;
               toon.vert/toon.frag: cel shading with outline, FrameData::toonObjects),
               ImportedModels (models from Blender as glTF: source assets/models, CMake copies to models/ next to the
               program; table kSources assigns file and ModelId; GltfFile = own reader for .gltf/.glb without a
               library; if the file is missing, the game draws the fallback model, e.g. appendBed). Models of a project
               (custom enemies): loadProjectModels, uploaded behind the fixed ones (Renderer::uploadModels(models,
               ModelId::Count) – the ones before stay), index = ModelId::Count + number; at most 6 MB per .glb, at the
               client from the content of the server (Game::loadProjectModels). Bed: models/bed, blanket (material
               whose name ends in "Blanket") in the player color via ModelInstance::tint (name the materials in Blender
               in English too: Blanket, Frame, Pillow, Mattress, Straw); one part per material (ModelPart, one draw per
               part) with textures base color, normal map and ORM (Blender bake; factors of the material included),
               reduced to at most 1024² when loading. If the dimensions of a model change, adjust the collision too
               (bed: kBed* in rules/Defense.h)
src/effects/   TorchFire (flame, sparks and point light of a torch from position + server time; who carries a torch
               stands in the equipment), CombatEffects, TreeEffects, VehicleEffects (smoke from the rear tires of a
               vehicle that slides, dust off the road, sparks of a boost – from the states of all vehicles), GrassTrail (grass gives way to all figures: trail,
               straightens up in ~3.5 s; FrameLight.grassBenders -> grass.vert), Ambience (fog, leaves, birds, insects,
               fireflies: particles from world cells + server time, therefore the same for everyone without network) –
               purely visual, client-side
src/renderer/  Renderer (2 frames in flight; split up: Renderer.cpp setup/settings, RendererFrame.cpp flow of a frame,
               RendererLight.cpp FrameLight, RendererViews.cpp shadow maps/probe/mirror, RendererScreenshot.cpp;
               shared helpers RendererDetail.h), Camera, Frustum, SceneConstants, *Data,
               ColorGrading (color table 32³: built in from sliders or textures/grading.* next to the program)
               Depth is reversed (reversed Z: 1 = near, 0 = far, depth test "greater"; perspectiveVk, viewDepth() in
               the shaders), view distance 20 km; shadow maps keep the normal depth
  vulkan/      VulkanContext, Swapchain, Pipeline (shaderFor: shadow variant), Buffer, DynamicBuffer, Mesh, ...
  passes/      *Renderer per object kind (sky, world/water/figures, trees, grass, particles, HUD); ModelRenderer: models
               from files (ModelData.h) fixed in GPU memory with textures (set 2: base color, normal map, ORM), per
               placement an instance with position, rotation, color and size (ModelInstance::scale, also in the
               ray-tracing scene)
               (FrameData::models, one draw per model, up to 250 m), light like the figures (characterlight.glsl,
               model.frag), shadows in all three modes (fixed BLAS per model in ShadowScene); ParticleRenderer:
               one instanced draw, premultiplied alpha, fog reads the depth from SceneCopy (soft particles)
               Phone GPUs (tile-based, Adreno/Mali): discard turns off early rejection, branches per pixel are often
               computed "flat" (both sides always), every triangle runs through the vertex shader twice, and the device
               throttles by ~20 % when warm (measuring runs: pause in between, otherwise they drift).
               Therefore: terrain nodes completely below 30 m with a shader variant without the mountain branch
               (GraphicsPipelineDesc::shaderVariant = specialization constant 2, terrain.frag kTerrainZone); props
               sorted into 32 m cells when uploading and per pass only the cells in the view cone drawn
               (WorldRenderer::recordProps); with shader detail "simple" the full tree level only up to 28 m
               (kSimpleLodDistance).
               Lean path for phone GPUs (Renderer::mobilePath, TargetFormat::mobile; by GPU – Adreno, Mali, PowerVR –,
               on the PC for testing with --mobile 1; the PC path stays untouched): own preset once
               (Game::chooseMobileGpuPreset, mark "mobilepreset" in the settings: without ambient occlusion and light
               shafts, otherwise like integrated GPUs, but full resolution); scene in 32 instead of 64 bits
               (Renderer::kCompactHdrFormat, --hdr32; without alpha if the GPU can draw into it); shading per 2x2
               pixels (VK_KHR_fragment_shading_rate per pipeline, GraphicsPipelineDesc::coarseShading, --vrs: terrain,
               props, grass, leaves and bark after the prepass – edges and depth stay fine); terrain levels with half
               the range (kMobileLodRange, terrain.vert kTerrainVariant bit 1); real trees only up to 70 m
               (kMobileFarStart, treefar.vert kTreeVariant); shadow cascades alternating per frame (near only every
               second). Adreno 750, 3120 x 1440, forest: 54 -> 19 ms.
               TerrainRenderer: CDLOD quadtree up to the horizon, terrain.vert reads heights from two storage buffers
               (set 2, shaders/terrain.glsl), morphing against cracks; normal per pixel from normal grids. Contact
               without screen-space methods: trunk foot grid (TerrainData::trunkCells, trunkFootOcclusion) and grass
               mask only darken the indirect light (lighting(..., indirect) in common.glsl), likewise the trunk foot
               (bark.frag) and blade roots.
               Below every grass tuft: lighting/GrassContact (map 1024² R8 over ±18 m around the camera, a soft spot
               per tuft – grasscontact.vert/.frag, added; redrawn after 2 m of travel or new grass; set 0 binding 3,
               FrameLight.grassContact), terrain.frag takes sky light and sun there up to 15 m (grass casts no shadows
               in shadow maps/RT scene). SSAO hardly hits thin blades and flickered there.
               TerrainTextures: ground materials (meadow, dirt, forest floor, rock, scree, snow, mud) from
               textures/terrain/*.jpg next to the program (source assets/terrain, ambientCG CC0, see SOURCES.txt; CMake
               copies them), missing ones are baked (terrainbake.frag); texture arrays 1024² with mipmaps;
               terrain.frag decides where which lies (large-scale color), the tiles only provide the detail, transitions
               by height.
               PatternAtlas: leaf patterns of the leaf cards (leafpattern.glsl) and blade patterns of the grass tufts
               (grasspattern.glsl), both procedural, baked into texture arrays once at startup (atlasbake.vert +
               leafbake.frag: 4 leaf kinds x 1024², set 0 binding 4; grassbake.frag: 4 tuft kinds x 8 variants x
               256², binding 6; RGBA8 with mipmaps, edges as a ramp like a distance field, therefore sharp up close
               too); leaves.frag, treeshadow.frag, treedepth.frag, grass.frag and the shadow ray only read the texture
               (computing the pattern per pixel cost ~6 of 15 ms on a Radeon 890M). Shadow casters bind set 0 for it
               (casterLayout_). Trees in the picture without MSAA with a depth prepass (treedepth.frag writes only
               depth, then leaves and bark with depth test "equal" and without discard: GraphicsPipelineDesc::
               depthEqual, kAfterPrepass; --prepass 0 turns it off for measuring). Far tree level (from 45 m): branches
               with half as many rings, twigs of the spruce gone completely (Skeleton::farTwigRadius). In the picture
               the trees are drawn from front to back (near crowns already hide the ones behind in the depth test).
               NoiseLattice: random values of the value noise as a texture (2048² R8, set 0 binding 5); latticeNoise()
               / latticeFbm() in common.glsl read the four corners of a cell with one textureGather – the same pattern
               as valueNoise, without integer hashes (terrain, water, haze, cloud shadows, particles). valueNoise stays
               for bake shaders without set 0 and for everything that must match the C++ code exactly (wind).
               TreeRenderer: search in a 64 m grid, parts stump/trunk/branches/leaves (TreeModelRanges; felled: per
               part rotation + offset around the cut face, TreeInstance turn/shift), from 300 m trees only as an image
               (treefar.*, all trees fixed in GPU memory). CloudRenderer: volumetric clouds after Nubis (Guerrilla):
               cumulus 900–3800 m (mountains reach into them, more above the mountains), Perlin-Worley base shape
               with erosion, adaptive steps; up to half overcast loose, white fair-weather clouds, only with a lot of
               cover high, dark towers (cloudHeaviness); rays in 1/4 resolution (at most 480 wide), temporally upscaled
               to 1/2 (cloudresolve.frag, reprojection with FrameLight.cloudPrevViewProj, Catmull-Rom, variance
               clamping); detail level CloudQuality (options "Clouds", --cloud-quality); mixed into the picture with
               correct depth (cloudcomposite.frag), there also the cirrus clouds at 9 km in full resolution
               (cloudshared.glsl); cloud shadows via sunVisibility() (common.glsl cloudShade). LightShaftRenderer:
               light shafts (options "Light shafts", --shafts 0|1|2): screen space towards the sun from sky x cloud
               transmittance, on "high" additionally volumetric (sunVisibility per step, lightshafts.frag in all three
               shadow variants; off when a cloud stands in front of the sun); fixed 4x4 pattern of the steps, smoothed
               in the small image (lightshaftblur.frag)
  lighting/    TerrainShadow: terrain shadow map (shadows of the mountains – shadow maps reach ~500 m, the RT scene only
               over the valley): 1024² RG16F over ±4 km around the camera, per pixel the height from which the sun comes
               over the mountains (terrainshadow.frag marches with terrainHeight towards the sun), plus the distance of
               the mountain for the penumbra; recomputed in 16 strips over 16 frames (into the second image, then
               swapped) when the sun has moved > 0.2°, the camera walked > 1.2 km or a new terrain is loaded (~0.08 ms
               per strip on an RTX 5080). Reading: terrainShade() in common.glsl (set 0 binding 2,
               FrameLight.terrainShadow), included in sunVisibility() – also light shafts, water, far trees
               (treefar.vert, bark.frag far); not computed in shadow mode "off". That way the valley lies in the shadow
               of the ridge in the morning, in the evening only the peaks glow. Test:
               --world-code 1137344796-201110-15-5 --cam -29.81 90 42.59 86.7 -12 --time 7.2|7.6|8.6|18.8
  lighting/    LightClusters: point lights (FrameData::lights, PointLight in LightData.h) via clustered forward
               shading – 16 x 9 tiles x 24 exponential depth slices (0.5–300 m), assignment on the CPU (after
               Persson/Avalanche), set 0 binding 1; shaders: pointLighting() + addLocalLight() in common.glsl (torch
               light is not desaturated at night). Still without shadows for point lights (PointLight::shadow is meant
               for it: rooms, caves)
               ShadowScene (BLAS/TLAS, ray-traced shadows), ShadowMaps (3 cascades up to ~130 m + far view up to
               ~500 m with trees as cone/ellipsoid, treefarshadow.*; without ray tracing),
               Water: fine grid (0.2 m), water.vert lifts it with wind waves (waterwaves.glsl, deliberately weak: pond);
               shore soft via depth (grid, vertex color r = depth in m); with a valid SceneCopy (scene.sunDir.w)
               refraction (ground from the copy, offset by normal, foreground protection) and turbidity by water
               thickness, otherwise alpha; wet shore strip in the terrain (terrain.frag, FrameLight.pond);
               reflection on "high": PlanarReflection (scene from the camera mirrored at the water surface, half
               resolution, recordMirror; below the surface gl_ClipDistance cuts off: mirrorclip.glsl in the vertex
               shaders, scene.sunDir.w = -2, FrameLight.mirror; one plane per frame – with several waters the most
               important one). SSR from SceneCopy + ReflectionProbe (cube texture with depth at the pond, the ray is
               traced through it) stay as fallback or level "simple"; levels Reflections::High/Simple/Off (options)
  overlay/     Overlay (2D text/rectangles), Font (system font rasterized into an atlas: FreeType/fontconfig or GDI)
src/server/    Server (60 Hz tick, snapshots 30 Hz; ServerDefense.cpp: building blocks of a match – enemy AI
               with thinkNpc and simulatePlayer, combat against players and structures, gathering spots and recipes;
               ServerStructures.cpp: the structures – placing by rules, map and players, owners, lying in one,
               collision, paths; ServerLogic.cpp: loads the project
               of the world (its map already the constructor: Server::scene_ before world_; buildContent packs
               templates and map for the clients), reports the events to the logic (fireLogic queues, runLogic runs at
               fixed spots of the tick – never in the loop over the enemies) and implements the nodes (logicCall);
               phase, variables, start place and structures saved in defense.txt, a fight not (after loading the phase before applies).
               The defense only exists on the server: the single-player game starts a server inside the game for it,
               Game::startHosting with solo), WorldStore (text files, atomic saving, lock; also the save state in
               single player: Game::startLocal/saveLocal, the same worlds as when hosting),
               HostedServer ("Host a game": server in its own thread in the game, the host connects via 127.0.0.1),
               ServerChat.cpp (chat: ChatSendMsg/ChatMsg, the newest lines to everyone; "/ki" queue and admin commands
               for tools/mcp, "AI is thinking" in the ChatMsg; AiRunner starts Claude Code without a
               window with only this MCP server on "/ki" – ServerConfig::ai, pause menu when hosting, --ai, console
               "ai on|off"; child processes via core/System startProcess)
shaders/       GLSL; common.glsl (push constants = SceneConstants.h, set 0 = FrameLight: light of the frame),
               shadow.glsl (set 1: -DRAY_SHADOWS or -DMAP_SHADOWS), water.frag set 2 = SceneCopy
tools/mcp/     MCP server (Node, without packages) for the AI in the game chat: "/ki TEXT" of the players -> server queue ->
               Claude Code of the host (.mcp.json, command /game-ai) -> tools (spawn enemies, kill all, restart the
               match, ...) via admin packets "B3DAI ..." on the game port, only from loopback (server/ServerChat.cpp);
               README there
tools/server-ui/  Web interface for best3dgame_server: server.mjs (Node, without packages; starts the server, controls it
               via its console, reads players from its log lines), src/ (React, Vite). Not part of the CMake build.
```

`b3d_common` (CMake) contains everything game **and** server need – no Vulkan, no window there.
`b3d_server` (Server, WorldStore, HostedServer) is linked by `best3dgame_server` and by the game.
When hosted the server runs in a second thread: server code must not share global state with the game.

### Network model (details: header comment in src/net/Protocol.h)

- UDP, own messages, increase `kProtocolVersion` on every format change. Default port 8172 (the user only has
  8172–8191 available). Dual-stack socket: IPv6 and IPv4, IPv4 internally as `::ffff:a.b.c.d`.
- The client sends commands (`PlayerCommand`, 60/s) including all unconfirmed ones; the server simulates with the
  **same** `simulatePlayer()` and sends snapshots. The client reconciles and simulates open commands anew.
- Actions (move an item, axe blow) run as `InventoryAction` with a sequence number, are repeated until confirmed; the
  server sends the complete state back. No reliability layer.
- Therefore build new game mechanics like this: rules in shared code (`src/rules`, `src/world`, part of `b3d_common`),
  the server executes and distributes, the client predicts (if needed) and shows; the local game uses the same rules.
- The world comes completely from the seed (`World`), only the changing state is transmitted (e.g. `ForestMsg`).
  Exception: worlds with a project – templates and map (scene) the client loads once when connecting (`net/Content`).

### Renderer

- Vulkan 1.3 without render passes (dynamic rendering), synchronization2. MSAA 1/2/4. sRGB swapchain, colors linear.
  The scene goes into an HDR intermediate image (`Renderer::kHdrFormat` = RGBA16F, linear; likewise scene copy,
  mirror, probe). Every world shader only does the color grading at the end (`grade()` = `gradeLinear` in
  common.glsl: saturation, paler at night except in torch light); premultiplied colors (clouds) via
  `gradePremultiplied`. Self-luminous things (flames, fireflies) without `grade`, may go above 1. Afterwards
  passes/PostProcess: bloom (mip chain, bloomdown/bloomup.frag, threshold 1.0) and the final post.frag into the sRGB
  swapchain image: shoulder from 0.72 (tonemap.glsl), color grading from three tables (ColorGrading: day, golden hour,
  night – mixed by the sun position, sliders per mood in ColorGrading.cpp kLooks), very light vignette, dithering;
  the HUD comes afterwards and stays untouched. Model viewer: background cleared with alpha 0, stays raw.
  passes/OutlineRenderer (editor: outline of the selection, FrameData::outline = OutlineData.h): the chosen objects are
  drawn once more from the camera into a depth image of their own with the depth-only pipelines of the shadow maps
  (Renderer::recordOutlineMask; trees TreePass::Outline, parts of the dynamic mesh, models), outline.frag colors the
  pixels next to that mask over the finished image, before the HUD – also where something stands in front. A new kind of
  object that can be selected needs its draw in recordOutlineMask.
  passes/AmbientOcclusion (SSAO, half resolution from the depth of the scene copy, between the two passes; in the
  second first multiplied onto the opaque, before water/clouds/particles; it recognizes leaves and grass by the depth
  and holds back there; every thing counts as at most 15 cm thick – otherwise leaf cards would give dark edges that
  move through crowns as stripes when jumping; check: three images with --cam ... 2.50/2.53/2.56 ... --wind 0, unrest
  |c - 2b + a| with and without --ssao). NaN/infinity from a shader did not stand out in the old 8-bit image, now they
  would give black or bloom-smeared bright spots (post.frag/bloomdown.frag catch them; fix the cause anyway: no
  `normalize(0)`, `mod(x, 0)`, `pow(<0, y)`). Light shafts are added, damped by the brightness of the scene (acts like
  brightening, also above 1).
- Two passes of the scene (as soon as clouds, occlusion, fog, light shafts or water need the scene copy): without MSAA
  the first draws directly into the scene copy (lighting/SceneCopy, no copying), the second into the HDR image – its
  first draw transfers the color including ambient occlusion (ssaoapply.frag, FrameLight.debug.zw), the depth of the
  copy is at the same time depth buffer (read only) and texture (SceneCopy::kDepthLayout; whoever writes it into a
  descriptor set must give this layout). Therefore nothing may write depth in the second pass. With MSAA it is resolved
  into the copy as before and the occlusion is mixed onto the image.
- Shaders are compiled by CMake into `<name>.inc` (SPIR-V as a list of numbers) and embedded via `#include`.
  Enter new shaders in `SHADERS` (and if needed `RAY_SHADOW_SHADERS`) in CMakeLists.txt.
- Shadows: ShadowMode Ray (ray query, optional), Map (shadow maps, everywhere) or Off. Shaders with shadows exist in
  three variants (`*.inc`, `*.sm.inc` with -DMAP_SHADOWS, `*.rt.inc` with -DRAY_SHADOWS; selection via `shaderFor`),
  `sunVisibility()` in shadow.glsl is the shared interface. It must look good in all three modes.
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
  built-in example projects are German.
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
