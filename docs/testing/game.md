# Testing the game

Test runs of the game: graphics, world, network, combat, trees, match flags, chat, NPC, test world, model
viewer, water, sound, worlds, measuring. Overview and the rules for every test run: CLAUDE.md "Building and testing";
editor: [editor.md](editor.md), projects: [projects.md](projects.md), the built-in examples: [examples.md](examples.md).

See [automated checks](../quality.md) for the scripted suites. For individual checks use the test mode. Add `--hidden` to
every test run of game and editor (not written out in the examples below): then no window appears on the screen
(Linux: SDL's "offscreen" video driver, Windows: the window is never shown) and nothing pops up over what the user is
doing – rendering and `--screenshot` work as usual, and the window has exactly the size of a test run (1280 x 720,
editor 1600 x 900; a desktop with window rules may resize a visible one). Leave it out when the window itself is the
subject (`--fullscreen`, display mode, presentation, several windows) and **for requested on-screen measurements**: a hidden run draws to a
surface without a screen, and not every GPU offers that – on the developer's machine it then runs on the integrated GPU
instead of the NVIDIA card (the log line "GPU: ..." says which one), so its frame times say nothing about the real one:

```sh
B=build/linux-Release
# The landscape the recipes below were written for: that of the example "Verteidigung" (seed 1337) without its lakes and
# brooks, alone - no rules, no server, reproducible. Without a project there is only a flat bare ground
L=(--project Verteidigung --alone --setting Seen=0 --setting Flüsse=0)
$B/best3dgame --hidden --frames 60 --test-size 3840 2160 --screenshot /tmp/uhd.bmp  # request UHD, check the logged swapchain size
$B/best3dgame "${L[@]}" --frames 200 --screenshot /tmp/shot.bmp      # local; exit 2 = validation errors
$B/best3dgame --frames 60 --screenshot-from 20 --screenshot /tmp/s.bmp  # every picture from 20 on: /tmp/s_0020.bmp ... (--screenshot-every 5: every fifth)
# with --realtime too: as the player sees it, also a map in 2D whose new ground is still being built on other threads
$B/best3dgame --frames 60 --menu --screenshot /tmp/menu.bmp
# Local pause regression. Only 90 frames of play should advance the saved clock (about 1.5 s).
# The second run starts and ends in the menu. Both sky.txt times must match.
world=$(mktemp -d)
$B/best3dgame --hidden --world "$world" --menu --frames 180 --ui "wait 30; key esc; wait 90; key esc" --screenshot "$world/first.bmp"
before=$(grep '^time=' "$world/sky.txt")
$B/best3dgame --hidden --world "$world" --menu --frames 130 --screenshot "$world/second.bmp"
test "$before" = "$(grep '^time=' "$world/sky.txt")"
# In a solo match, pause for over 11 real seconds, visit Options and resume. Check
# that the timer continues from the paused value without a timeout. Repeat with
# --host and a dedicated server connection. Both multiplayer timers keep advancing.
$B/best3dgame --project CannonBalls --title-page 2 --frames 60 --screenshot /tmp/t.bmp # title of a project, page 2 of its menu
$B/best3dgame --project CannonBalls --continue "CannonBalls 3" --frames 200 --screenshot /tmp/c.bmp # continue a saved world
$B/best3dgame --frames 60 --menu --page character --screenshot /tmp/page.bmp  # also multiplayer, options
                                                                    # (tabs: options-display, options-sound, options-controls)
$B/best3dgame --frames 60 --menu --page pause-options --screenshot /tmp/p.bmp # local, pause menu (also: pause,
                                                           # debug = debug panel on the right)
# There is no free play: a world without a project (a test run without --match, a server without --project) is a flat
# bare ground - nothing from the seed, no items, no rules, no sides, no NPC; the API works as in any match (state says
# "mode":"none"). --project NAME --alone shows the landscape or map of a project without its rules, locally and
# without a server (reproducible with --screenshot): --seed N makes another landscape, --setting NAME=NUMBER chooses a
# setting of the project, --setting "TEMPLATE.field=NUMBER" sets any value of a template (--setting Tal.pond=0).
# Shapes of the land: --setting Land.hills=1 (dunes), hill_height, hill_length, step_height (table mountains),
# mountains_from, mountain_height=0 (none around) - with --project tools/testprojects/landscape --alone
# NAME may be a path to a folder with a project.txt (also of server and editor). Without --alone --project shows
# the title screen of the project. What needs items (chopping, torches, combat) needs a world of a project that has
# them: --world W --match --project Verteidigung, items with the server API "give".
# The menu of a match (Esc) is a screen rune: the project's (event "Draw the menu"), without a project and for
# a project without one "Menu" of the built-in package "Standard" (the log names them when first shown). Its buttons and settings are widgets like those of every menu: --ui
# clicks them by label, "next LABEL"/"prev LABEL" change a setting, "key down"/"key enter" choose with the keys,
# "key esc" leads from a page back to the first; the log lists them ("UI: Volume = 70 %"):
$B/best3dgame --world /tmp/t --match --project Rennen --menu --page pause --frames 200 \
  --ui "click Options; next Volume; click GRAPHICS" --screenshot /tmp/m.bmp  # also: Connection, Controls; with
                                                           # --lang de the entries are Optionen, Verbindung ...
# Time of day: --time HOURS (e.g. 22.5), --moon PHASE (0..1), --clouds B (0..1 fixed, -1 = weather changes),
# --cirrus M (cirrus clouds 0..1 fixed, -1 = change), --wind S (wind strength 0..1 fixed, 1 = storm, -1 = weather),
# --rain R (0..1 fixed: drops around the camera, darker light, its sound; -1 = weather), --mist N (0..1: one sees about
# 100 m at 1; -1 = only the morning fog); with --connect the server sets it for everyone (API rain, mist; node
# "Set rain", "Set mist"). Under a roof (boxes, shapes, free structures over the figure) no rain falls
$B/best3dgame "${L[@]}" --frames 120 --novsync --stop-npcs --time 14 --rain 1 --mist 0.5 --screenshot /tmp/rain.bmp
# Clean 3D reference captures: --skip hud omits the overlay during the 3D pass.
$B/best3dgame "${L[@]}" --hidden --frames 45 --skip hud --cam 0 60 200 0 8 --screenshot /tmp/view.bmp
# Mountains and far view: free camera above the landscape, e.g. view across the plants to the mountains or at the foot
$B/best3dgame "${L[@]}" --frames 120 --novsync --stop-npcs --time 13 --clouds 0.5 --cam 0 60 200 0 8 --screenshot /tmp/valley.bmp
$B/best3dgame "${L[@]}" --frames 120 --novsync --stop-npcs --time 14 --cam 700 40 -700 40 2 --screenshot /tmp/foot.bmp
# Graphics levels for one run: --aa 1|2|4, --shadows 0|1|2|3 (off/ray tracing/shadow maps/shadow maps low),
# --render-scale P (render resolution 40..100 %, 0 = automatic: scene ~0.75 MPixel, upscaled + sharpened),
# --reflections 0|1|2 (water reflection off/simple/high), --cloud-quality 0|1|2 (clouds low/medium/high),
# --shafts 0|1|2 (light shafts off/simple/high; in the morning --time 8 look against the sun)
# --quality 0|1|2|3 sets all of them at once (low/medium/high/very high; single flags change it), as the option
# "Graphics quality" does. A picture drawn by a screen rune (ground in depth, sea, sky) has levels of its own under the same
# flags: --render-scale 50..100, --aa, --shadows (off/very high/medium/low/high), --shading 0|1|2 (simple/full/rich),
# --reflections 0..3 (its sea), --cloud-quality, --shafts, --bloom, --ssao and --plants 0..3 (few/normal/dense/lush). Without
# saved levels: medium on an integrated GPU (the usual picture), high on others - richer than the usual picture on purpose -,
# but medium there too when older settings had turned worlds down (shader detail simple, shadows off or low). The log line "Ground in depth: N samples ..." names what is drawn
# GPU time per picture of a ground in depth at 2256 x 1504 on a Radeon 890M (island by day / ice by night, --novsync):
# low 4.6 / 4.7 ms, medium 9.2 / 8.6 ms, high 14.9 / 12.6 ms, very high 18.2 / 14.2 ms
# Post-processing: --bloom 0|1, --ssao 0|1 (ambient occlusion), --grading 0|1 (color grading/LUT); look at them one by
# one with --post-view 1 (only occlusion) or 2 (only bloom), also debug panel "Image". Bloom at night at test torches:
$B/best3dgame "${L[@]}" --frames 60 --novsync --stop-npcs --time 22.5 --pos -16 37 --view 0 -5 --lights 16 --screenshot /tmp/b.bmp
# Motion vectors for an upscaler (passes/MotionVectors.h; none is built in): --motion-vectors 1 makes them (GPU section
# "motion"), 2 shows them in place of the picture: 128 = stands, 4 steps of red to the right and of green down per pixel moved
# since the picture before. --jitter X Y moves the scene by that share of a pixel. Check: pictures of --frames N-1 and N without, N with 2;
# the first one moved by the vectors gives the second (without a server: --alone --cam ... --cam-turn DEG; with one the runs
# may be a picture apart). Mathematics: test_motion
# --pos X Z Y: the feet start at height Y at least (a floor of a map of shapes; also online and with --match), e.g.
# up a staircase: --pos 4.95 4.95 0.1 --view 135 0 --walk
# Editing color tables: --grading-export FOLDER writes the built-in ones per mood as strips (1024x32:
# grading.bmp = day, grading-golden-hour.bmp, grading-night.bmp); tune them in an image editor together with a game
# image, put them as textures/<same name>.png|.bmp next to the program; the log names at startup which tables apply.
# Compare moods over the day: --time 6.8 (morning), 13, 19.3 (evening, --view -80 3 against the sun), 22.5
$B/best3dgame_server --world /tmp/testworld --port 27999 &  # network test
$B/best3dgame --connect 127.0.0.1:27999 --bot --frames 400 # reports prediction corrections and ping
# Combat: two factions next to each other, one attacks (server reports "... defeated ..."); the world needs a project
# with at least two faction templates (--faction N: its Nth; an older project with "sides factions" gets three)
$B/best3dgame --connect 127.0.0.1:27999 --faction 1 --pos 0 0 --frames 1500 &
$B/best3dgame --connect 127.0.0.1:27999 --faction 2 --pos 1.2 0 --view -90 0 --attack --frames 1300
# Trunk physics: fell tree 1916 on the slope (falls along the contour line, rolls ~11 m down, still from frame ~800);
# the output names per lying trunk the lower end, distance to the stump, tilt, and every piece with position and
# height above the ground (8/9 = from the crown). Pieces from chopping up: tree 501 (--pos -11.76 -8.4 --view -90 5
# --chop, frame 700).
# Trees fell trees (test project, see below; hosted, because it needs the axe as an item):
# --world W --match --project tools/testprojects/landscape --realtime --server "give 0 2 1" --equip 2 --pos 28.8 5 --view 90 5 --chop
# (a spruce knocks over two pines, output "... hits ... while falling"), --pos 28.8 16 (a birch gets stuck at the oak);
# on the slope of the landscape of Verteidigung (tree 1916) the
# rolling trunk knocks over tree 2057 ("Physics: rolling trunk ... fells tree ...").
# Felling needs plants (a project with templates "plant") and in the hand an item with work points (field "work"): a
# world of a project with both (--world W --match --project Verteidigung, then the server API "give 0 5 1" and
# --equip 5 for its axe - a landscape alone has no items). The server API "plants [NAME [X Z]]" lists the plants by the
# names of their templates, the nearest first, "pieces" what lies on the ground. Locally with --screenshot the game time also runs in fixed 1/60 s
# (reproducible); online real time (--frames 5500 without --novsync or similar)
$B/best3dgame "${L[@]}" --pos 83.66 -1095.6 --view 60 0 --chop --stop-npcs --frames 700 --novsync --time 13 \
  --cam 96 137 -1074 -30 -14 --screenshot /tmp/trunk.bmp
# Collision: fell tree 501, a second player walks towards the trunk (gets stuck at the crown at z ≈ -6.3)
$B/best3dgame --connect 127.0.0.1:27999 --pos -11.76 -8.4 --view -90 5 --chop --stop-npcs --frames 1500 &
sleep 6; $B/best3dgame --connect 127.0.0.1:27999 --pos -16 -1 --view 0 0 --walk --frames 700
# A match of a project (the example "Verteidigung": docs/CONCEPT.md): --match creates new worlds as one (older name: --defense, --debug-defense), --ready taps the first action of the character
# once (in the example "Verteidigung" that is "Bereit", the vote: alone the attack begins),
# --setting NAME=NUMBER gives a new world this number for a setting of its project (the example: Runden 5|10|15|20,
# Schwierigkeit 0.75|1|1.3|1.6, Vorbereitung 120..300 s – the server names "Settings of the world: Runden = 10 ..."),
# --debug-match 1|2|3 (as if the time of the phase were up, defeat all enemies, restart the match); the output at
# the end names phase, gold/wood/stone/ore, every structure with its health ("Structure 1 (Nexus): 100 of 100 health
# at ...", of those in the grid the first twelve and how many there are, "Own start: Bett at ..., lying in it") and
# every enemy (round and vote: `logic`, its variables). --act 1 presses the second action of the
# character once per second (in the example: "Nexus versetzen" – the nexus moves 3 m in front of the figure, once, only
# in the phase Aufbau; --act 2 = "Bett": the own bed in front of the figure, again and again). --gather picks up
# everything within reach, --craft N crafts recipe N (collect over several runs with --key), --place NAME places a
# structure of the template NAME (one players place) in front of the figure as soon as the bag pays for it ("Placing
# Holzwand at ..." or "Placing not possible: ..."), --tear-down tears down the one the figure looks at,
# --debug-match 4 gives 50 of every resource of the project (Verteidigung also: Esc, "Debug"). Build and walk against it:
# --debug-match 4 --place Holzwand --pos 10 -55 --view 0 -5 --walk
# --server "A; B" sends lines to the console of the own hosted server: every command of the server API (the log
# names "API spawn: {...}"; the console of best3dgame_server takes the same lines, "api help" lists them). Walls and
# enemies for a test are API commands, not debug commands: --debug-match 1 --server "spawn 10 0 40" starts the attack
# and puts ten enemies 40 m in front of player 0 (check spreading and collision of the group; after ~25 s --realtime the
# nexus has lost health); walls with a name each (one of the same name moves): --server "structure place Holzwand 0
# -64 W1; structure place Holzwand 4 -64 W2; ..." (the nexus of Verteidigung stands at (0, -70): `structures`) - the
# server names "A structure (Holzwand) was destroyed" (check pathfinding, ~90 s real time, --realtime);
# --debug-match 7 halves the own health (check healing). Lying in a bed: --rest lies down as soon as a structure one can rest in is
# within reach; e.g. --world H --match --place Bett --rest --debug-match 7 --frames 480 (full again in bed, ~50
# without --rest; the server API `player 0` names "start", "lying")
# Fight against the first wave (the camp lies around (-292, -39) at seed 1337):
XDG_DATA_HOME=/tmp/b3d $B/best3dgame --world V --match --ready --pos -245 -36 --view -90 0 --attack --frames 2500 --novsync
$B/best3dgame_server --world /tmp/vworld --port 27999 --mode 1 &   # dedicated server with a match (the example)
# Chat and AI (tools/mcp): --chat TEXT sends a chat line after connecting, received ones stand as "Chat: ..." in the
# output. Admin commands directly: printf 'B3DAI 1 state' | nc -u -w1 127.0.0.1 27999 (also spawn/killall/say ...)
# Who may join and what the rules tell those who look for a game: printf 'B3DAI 1 let_join' (0 closes, 1 opens). Codes and
# the search in the own network: cmake --build "$B" --target test_discovery && "$B/test_discovery"
# Friends over a service (docs/online.md): --online PLUGIN NUMBER starts it in a test run too, "test" is a simulated one
$B/best3dgame --connect 127.0.0.1:27999 --chat "/ki spawn zwei Gegner vor mir" --frames 900
# NPC: only in a project that names "opponents 1" (no built-in one does; the user project qmatch does); it goes for
# the players at once - the debug switch F9 or --stop-npcs makes it stand, --run-npcs lets it walk again; it comes out of the enemy camp after ~20 s. The output at the end names its health
# Test project with known positions, named by its path: plants at fixed spots around a pond (tools/testprojects/landscape,
# its scene "Testland" - add what a check needs there, also with the editor: --project PATH --scene Testland); pond center (4, -32), radius ~13 m. --cam X Y Z YAW PITCH shows the picture of a free camera (m, degrees;
# ground there at y ~ -1.5) – e.g. water reflection with an oak crown in the foreground:
$B/best3dgame --project tools/testprojects/landscape --alone --frames 30 --novsync --stop-npcs --cam 3 2.5 -7 10 -12 --screenshot /tmp/pond.bmp
# Two landscapes whose ground is only templates and images of the project (a red desert, an ice land; made by
# tools/testprojects/grounds.py, which draws the images too - about a minute). Look at them from the ground and from
# above, at 13 and 18.5 o'clock, with --shading 0 and 1: near and far must have the same colors, nothing green
$B/best3dgame --project tools/testprojects/desert --alone --seed 1337 --frames 90 --novsync --stop-npcs --time 13 --cam 0 90 150 0 -22 --screenshot /tmp/desert.bmp
$B/best3dgame --project tools/testprojects/ice --alone --seed 1337 --frames 90 --novsync --stop-npcs --time 18.5 --cam 0 3 20 0 -12 --screenshot /tmp/ice.bmp
# For portraits move the camera back and use --cam-fov 24 (vertical degrees, 1..150).
# Only --cam uses this setting. Without it the free camera keeps its 75 degree field of view.
# View models one by one (model viewer, also in the main menu under "Models"): the neutral figure, or with --project the
# races and figures of that project by their names (--project Verteidigung --viewer Ork), with animation, camp
# banner – check new models there. It is a studio on the bare ground. The plants of a project by their
# names too: --project tools/testprojects/desert --viewer Palm (one that stands in its world, all others left out)
# The engine's main menu: no world behind it (log "World (seed ...): 0 trees"); it lists the worlds played last and the
# projects as cards (--ui "click NAME"), each with preview.png/.jpg in its folder, the picture the editor took
# or the cover of an example (python tools/cover_pictures.py takes them from the game itself: docs/testing/examples.md)
$B/best3dgame --frames 40 --novsync --time 14 --viewer figure --anim strike --screenshot /tmp/model.bmp
# only the model in front of white (--studio), view angle --view YAW PITCH (0 0 = from the front), --zoom < 1 closer (0.33: the face)
$B/best3dgame --frames 20 --novsync --time 13 --viewer sprout --studio --view 15 -2 --zoom 0.22 --screenshot /tmp/g.bmp
# Examining water: --water-view 1|2|3|4 shows on the pond only Fresnel (gray), normals (color), only the reflection
# or where it comes from (green SSR or planar, red probe/sky)
# (also debug panel "Water"), e.g. --pos 4 -20.3 --view 0 -8 --water-view 1
# Looking at the ground without grass (ground textures): --no-grass, e.g. under plants and on the meadow
$B/best3dgame "${L[@]}" --frames 60 --novsync --stop-npcs --time 15 --pos -16 37 --view 0 -25 --no-grass --screenshot /tmp/ground.bmp
# Atmosphere: the output at the end counts the particles per kind ("Ambience: fog ..., leaves ..."); --no-ambience
# turns them off (compare performance); how much of it there is says the landscape of the project. Fog in the morning/at night (--time 6), fireflies at night (--time 23)
# Torches and point lights: --equip N equips the item N of the bag (a world of a project with a torch: give it with
# the server API "give", "items" lists them), --lights N places N test torches in a 7 m grid
# around the start point (measure performance: 0/16/64/256); the output names "Point lights: N"
$B/best3dgame "${L[@]}" --frames 60 --novsync --stop-npcs --time 22.5 --pos -16 37 --view 0 -12 --lights 16 --screenshot /tmp/f.bmp
# Sound: test runs are silent; --audio-out records the mix as WAV (check without speakers),
# --sound really outputs it. The output names length and peak level (< 1 = nothing clips)
$B/best3dgame "${L[@]}" --frames 400 --pos -11.76 -8.4 --view -90 5 --chop --stop-npcs --audio-out /tmp/sound.wav
# Test music selection, gain, loop length and lifetime without a graphics or audio device
cmake --build "$B" --target test_screen_music && "$B/test_screen_music"
# The language of the runes: values of custom events, mistakes the compiler reports, limits of a run
cmake --build "$B" --target test_script && "$B/test_script"   # scripts (docs/scripts.md); --functions lists all of them, --comments PROJECT GAME.PAK compares those of an export
cmake --build "$B" --target test_logic && "$B/test_logic"
# Buttons of a screen rune chosen by keys, a click on something that has just appeared, and values that are gone after an update with all of them,
# and the loading screen of a title
cmake --build "$B" --target test_screen_buttons && "$B/test_screen_buttons"
# Gamepads of all makes, pretended by SDL: names, which one counts, several with their numbers, vibration, unknown ones
cmake --build "$B" --target test_gamepads && "$B/test_gamepads"   # --list: the real ones on this computer
# Worlds (single player and hosting): test runs always with XDG_DATA_HOME into a test folder, otherwise test worlds end
# up with the real ones. Test runs have a new player key per run – to continue playing give --key 32HEX.
# Pages: --page singleplayer | new-world; --world NAME plays a world alone (creates it with --seed if new)
XDG_DATA_HOME=/tmp/b3d $B/best3dgame --frames 400 --menu --ui "click Singleplayer; click New world ...; click Name; \
  type Bergsee; next Berge; next Seen; click Create and play"
XDG_DATA_HOME=/tmp/b3d $B/best3dgame --frames 60 --world Bergsee --key 0123456789abcdef0123456789abcdef
# Waters: the output when loading names every lake and river with its position ("Lake at (454, -614), radius 214 m
# ...") – use it to set --cam/--pos deliberately. Any world without a save state: its project, seed and
# settings, e.g. --project Verteidigung --alone --seed 1337 --setting "Berge im Tal=2" --setting Seen=3 --setting
# Flüsse=3 (F3 in the game copies that command with the camera). Without --screenshot frames run in real time (paths with --walk are
# shorter then) – always measure movement with --screenshot
# Hosted game (server inside the game), world into a test folder instead of the user folder:
XDG_DATA_HOME=/tmp/b3d $B/best3dgame --host --frames 1500 &
$B/best3dgame --connect 127.0.0.1 --bot --frames 500
```

## Measuring and hints

- Hitches of a ground in depth: measure without `--screenshot`. A run with a screenshot waits in every picture until the
  dug ground is built (the same command gives the same picture), which looks like a hold of about 60 ms per explosion that
  no player sees. "Slow frame" is logged during the whole run, and "Slow part" names what of the main loop took more
  than 8 ms (`SlowPart` in core/Log.h, test runs only). The "1 % low" of the display starts anew after a loading screen.
- A map in 2D without a loading screen (a match started from the command line) waits for what is strewn over the ground
  only in its first picture (and in every picture of a screenshot run); afterwards it appears when the builders are done,
  as behind a loading screen. During a match the builders of the ground in depth use half of the cores.

- Test runs ignore the frame limit of the options. `--max-fps 60 --novsync` measures the game as a player with that limit has
  it; the line "Evenness" says how many frames took a quarter longer than usual.
- The output names ms per frame (second half) and the GPU time (timestamps) – compare before/after a change.
  "GPU per section" splits it up (shadows, scene, copy, clouds, ...; timestamps only between render passes). With a
  ground in depth: "sun shadows", "joints" (the soft dark of its corners), "ground in depth", "glow", "Sky 2D" (what is drawn
  before it), "Map 2D" (it and what comes after). On an integrated GPU compare old and new in turn: a warm machine is slower.
  --skip sky,trees,far,props,figures,grass,terrain,water,particles leaves out object kinds (measure the share; also
  applies in the shadow maps – section "shadows"); "Real trees in the last image" names count and triangles (also
  terrain nodes, grass tufts, props); --fullscreen measures in borderless fullscreen instead of the 1280x720 window
  (`--windowed` opens a normal start in a window whatever the settings say - the editor passes it for "In a window");
  with --render-scale 40 against 100 it shows whether something depends on pixels or on geometry. --shading 0|1:
  shader detail simple/full (2 = rich, only a ground in depth; specialization constant kSimpleShading; terrain with its own compact path simpleTerrain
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
  not try random or guessed positions in a landscape from a seed. Build the needed scene in the test project (`--project
  tools/testprojects/landscape --alone`, scene Testland, extend it if needed) and look there deliberately with
  `--cam X Y Z YAW PITCH`. Compare before/after with the same commands.
  Looking at collision: `--collision` (debug panel "Show collision") draws trunks (cylinders at the main trunk of
  the model, treeTrunkShapes), lying trunks, building pieces, figures and the outlines of vehicles glowing into the
  scene. On a map in 2D (Game::drawFlatCollision) it frames over the level: blocks and fixed crates (orange), the tops
  of crates at rest that carry (yellow), loose crates (faint), volumes (cyan), pickups (green), enemies (red: radius
  and height of their template, times its size) and figures (pink) - two frames overlap exactly when the rules count a
  touch (`--project Pixelsprung --match --bot --collision --frames 330 --screenshot F`: the slime is framed by its
  picture).
  In the game: **F2** debug panel on the right (time of day, moon, clouds, NPC, camera, floating – only what the world
  has: sky, weather, water and floating in a world in 3D, NPC, coordinates and collision also on a map in 2D, a game
  on the screen none; put new debug tools of the engine there, those of one game on a page of its menu – Verteidigung:
  "Debug", buttons "debug" 1..4 that its rules hear, `--menu --page pause --ui "click Debug; click Next phase"` or
  the server API `button 0 debug 1`), **F4** floating/noclip (WASD, Space/Q up/down, Shift fast; the figure itself flies, also online – kButtonFly
  in simulatePlayer; test: `--fly`, with `--walk` in the view direction; off for a character with the line `no fly`:
  Rennen, Sprunglauf, Pixelsprung - `--project Pixelsprung --match --fly --walk` stays on the ground), **F3** shows the camera as a
  `--project NAME --alone --seed N --setting ... --cam ...` command, copies it and writes it into the output (a test run
  only writes it: `--ui "key f3"`) – that way a user can pass on a spot exactly.
- Afterimages and unrest during movement (temporal effects like the clouds): `--cam ... --cam-turn DEG` turns the free
  camera evenly (degrees per second); compare the picture at the end with the still image at the final angle.
- Look at screenshots (BMP) to check visuals (e.g. convert them to PNG with Python/PIL). Runs with `--screenshot`
  compute with fixed 1/60 s per frame: the same command = a pixel-identical image (wind, grass, clock). Measuring
  unrest/flicker: three images with slightly shifted `--time` (e.g. 17.000/17.002/17.004), measure |c - 2b + a| per
  pixel.
- End the server with SIGINT/SIGTERM, not with `pkill -f` (it hits the own shell otherwise).
- Operating menus by script (`--ui`): steps separated by `;`, one every 6 frames – `click`, `next`, `prev`
  (arrows of a choice row) with the label as displayed (test runs are English, see below) – `click` also finds a text or
  button drawn by a screen rune (the menu of a project; a label that is not there is logged with those that are) –, `type TEXT` (appends at the end of the field; after a
  caret key – left, right, home, delete, backspace – at the caret), `clear`, `key left|right|up|down|enter|esc|tab|home|
  end|delete|backspace|f2|f3|f8` or anything that can be bound (`key x`, `key mouse-right`, `key pad-a` – a gamepad button:
  in menus the directional pad and the left stick are the arrow keys, `pad-a` is Enter, `pad-b` Esc; `key esc` in a
  match opens its menu, also without `--menu`), `key-down K` and `key-up K` (holds a key in between: walking, flying; an action of a character needs this, a `key` is too short for it; `key-down mouse-right` with `move-at` drags a camera), `stick left|right X Y` (a stick of the gamepad from -1 to 1, right and down positive,
  until the next such step), `pad plug N [PERCENT [charging]]` and `pad unplug N` (one of several gamepads is there, with that much in its battery, or gone), `pad xbox|playstation|nintendo|generic` (a gamepad of this make is in use from now on: whose names and pictures
  the buttons have in hints), `pad battery PERCENT [charging]` (what its battery tells from now on, -1 = nothing), `focus away|back` (another window comes to the front of the game, and goes again), `pointer`
  (logs whether the cursor of the system is shown over the picture and whether the menu is open), `wait N`, `click-at X Y`
  (a click at that pixel of the window, e.g. a button of a screen rune), `press-at X Y`, `move-at X Y`, `release-at X Y`
  (split a left click into separate steps for holds and drags), `wheel-at X Y N` (the pointer there and the
  mouse wheel N notches, + = up), `setting KEY N` (an option of the program N steps up, or down with -N, at once and without a
  menu: `setting graphics_quality 1` during a match; the keys: LogicNodes.cpp, "Draw a setting"). At the end all widgets with their value stand in the log (`UI: label = value`), settings are not
  saved in test runs:
  `$B/best3dgame --frames 80 --menu --page options --ui "prev Clouds; click Display; click Max. FPS; type 90"`
- Building a situation instead of waiting for it: the step `server LINE` runs a line in the console of the own server
  (any command of the server API, e.g. `server variable Score 5`, `server variable LootX[1] 60`), and `--random N`
  (game and server) starts the random numbers of the rules with N, so a match draws the same map and the same targets
  every time:
  `$B/best3dgame --project CannonBalls --random 5 --frames 420 --ui "wait 60; click Training; wait 120; server state" --screenshot /tmp/t.bmp`
- Bad network: `--net-trouble DELAY_MS JITTER_MS LOSS_PERCENT` (game and server) holds back and drops the packets that
  program sends. Give it to both sides for both directions; a game that runs its own server has it in both already.
  Together with `--realtime`: `--realtime --net-trouble 120 60 15`.
- A report of a player (key F8, in the game and its menus): the folder `best3dgame/reports/DATE_TIME` in the user's data
  with `picture.png`, `log.txt`, `report.txt` (seed, camera as `--cam`, what the rules have told the screen) and, when the
  game runs its own server, `state.json`, `logic.json` and `world` – a copy to play on:
  `$B/best3dgame --world REPORT/world` (use a copy of it to keep the report as it is). The keys of
  the players are replaced by numbers there, so the report can be passed on; `--key` with 31 zeros and a 1 plays on as the first. The console of a dedicated server writes the
  server's part with `report FOLDER`.
- Language: test runs of game and editor are English unless `--lang CODE` is given (`--lang de`), so labels in `--ui`
  scripts and outputs are the same on every machine. With another language the output lists at the end the texts
  that were asked for and have no translation ("Language "de": N texts without translation"). All texts against all
  language files: `python tools/lang.py` (missing, unused, wrong placeholders); `python tools/lang.py new fr` begins a
  language, `add fr` appends new texts to it. In the game: options "Display" -> "Language"; in the editor the
  options (menu of the title bar).
- A real keyboard, the mouse in the game (controls) and window behavior cannot be checked in test mode – ask the user
  after changes to them. (A hidden test run never has the focus: its window counts as having the mouse, so `--hold`,
  `--walk`, `--bot` and the like work there – Window::setMouseCaptured.)
