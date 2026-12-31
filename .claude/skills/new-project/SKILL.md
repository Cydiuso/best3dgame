---
name: new-project
description: How to create a new game project for best3dgame from nothing (no template) or from a built-in example - where the folder lives, project.txt, templates, runes of the kinds logic/character/camera/screen, a map built of shapes (a blockout), a generator script in the project, computer opponents - and how to test it alone and online. Use it whenever the user wants a new project, game, level or prototype ("leg ein Projekt an", "a new game in the style of ...", "a blockout level", "a first playable version"), wants an existing project of theirs extended with a new mechanic, or asks how projects are made.
---

# Creating a new project

A project is a game: its map, rules, HUD, menu, characters and items. The engine stays generic (CLAUDE.md rule 11): a
project uses building blocks any project can use, and what it needs that the engine lacks becomes a new **building
block** (a node, a property of a character or template, a shape, a look) - never code that knows the game. Read
docs/TODO.md first (open work in that direction) and add what the new project leaves open.

## 1. Where it lives

- **Projects folder**: `userDataDir()/best3dgame/projects/NAME` (Linux `~/.local/share/best3dgame/projects`), or the
  folder named in `projects-folder.txt` there (chosen in the editor). A project is found by its **folder name** -
  case-sensitive on Linux.
- A project of the user that lives elsewhere (e.g. `~/best3dgame_projects/NAME`, a folder of the workspace, maybe its
  own git repository): add it in the project selection of the editor ("Add project", or drop
  its folder onto the window), or write its path as a line into `userDataDir()/best3dgame/added-projects.txt`. Game,
  server and editor then find it by the `name` in its project.txt, whatever its folder is called.
- The engine's examples are whole projects in assets/projects/NAME (project.txt, runes, scenes, images, models,
  cover.jpg), copied to `examples/` beside the programs at every build and found there without any entry in the code,
  written by a generator in tools/ (tools/funkstille.py is the newest and fullest one) and described in
  docs/testing/examples.md. Only make one when the user asks for an example.

## 2. Start it

- **Empty** (no template - what the user means by "ganz neu"): the editor writes it.
  ```sh
  XDG_DATA_HOME=$SCRATCH best3dgame_editor --hidden --frames 60 --novsync --script 'new-project "NAME"; save-project'
  ```
  Then copy the folder to where the project lives. It has: project.txt (`landscape none`, `screen "Screen"`, one
  phase, `use "Standard"`), runes/GameMode.rune (empty logic), runes/Screen.rune (`use "@Standard/Menu"`), an empty
  templates.txt.
- **From an example**: `new-project "NAME" EXAMPLE` (the name of a built-in example, e.g. `Funkstille`).
- Folder name = `name` in project.txt; keep them equal.

## 3. The files (all text; the editor reads and rewrites them)

**project.txt** - one setting per line:
```
name "qmatch"
landscape none            # the world is the map ("NAME" = a template "landscape": from the seed)
map "Arena"               # scenes/Arena/scene.txt of the project
character "Schütze"       # runes/Schütze.rune (kind character) - the default for every player
camera "Ego"              # runes/Ego.rune (kind camera)
screen "Screen"           # runes/Screen.rune (kind screen): HUD and menu
mode "qmatch"
features
phase "Kampf" attack      # phases: setup, prepare, attack, won, lost
area 0                    # player area radius (0 = none)
opponents 1               # computer opponents while humans play (on a side against the first human)
spawn far                 # start and come back at the spawn point farthest from opponents (else: random)
rune "GameMode"           # runes every match runs
use "Standard"            # the built-in package: menu, HUD parts
use "Natur"               # built in too: plants and landscapes, named "@Natur/Eiche", landscape "@Natur/Tal"
assets 1
```
Optional: `text "You have fallen" "Out of the race"` (a text of the game or of a package's screen runes in the project's
own words, `""` = say nothing), `content installed` (every player has the project: nothing is downloaded - large models; else the server
sends map and files within 6 MB per model, 16 MB in all), `setting NAME STANDARD "TEXT = NUMBER, ..."`, `sides
factions`.

**Own types** - values somebody will want to tune (weapons, tools, vehicles, waves) belong in templates of a type of
the project, not in runes or generators: the editor makes a form and a table of all of them. In front of the templates:
`type weapon "Weapon"`, then per field `field radius number 2.5 0 20 "m" "Crater radius" "What it does"` (STANDARD MIN MAX
UNIT NAME HELP; kinds number, flag, choice with `option KEY NAME [#RRGGBB]` lines, text, image, color, sound, model, template with
`option TYPE NAME` = which type; `share "LIST"` below a number: a weight among all fields with that list, the editor shows
their shares on one page - for drops, shops, spawns), then
`template "Ball" weapon`. Runes of every kind read them with the nodes "Templates" (`template.property`,
`template.text` = also the file of an image or sound, `template.link` = the template a field names, `template.number` = the
Nth of a type); `object.model` shows a live object with the model a field names.

**templates.txt** - `template "NAME" BASE` then `property "KEY" VALUE` lines (`replaces "@PACKAGE/NAME"` below the first
one: it stands in for that template of a package and says only what differs). Bases: enemy (no word), structure, item,
recipe, gather, race, faction, figure. The keys: docs/testing/projects.md ("property TEMPLATE KEY VALUE"). An item a
player starts with in the hand: `property "start" worn`. Gun looks: `pistol`, `rifle`, `flashlight`, `crowbar`.

**Runes** - `runes/PATH.rune`, first line after comments `rune 1 KIND` (logic) / `rune 1 character` / `rune 1 camera`
/ `rune 2 screen`:
- character: `movement free|side|drive`, `figure race|choice|person|"NAME"|...` (NAME: a template "figure"), `speed`, `jump`, `stamina` (0 = endless),
  `no fly` (F4 off), `action "NAME" KEY ALT PAD` (keys as in core/InputCode.cpp: `mouse-left`, `r`, `pad-rt`, `-`),
  `bot "ACTION" RANGE` (its computer players attack from afar with that action instead of a blow).
- camera: `view first|third|side|screen`, `distance`, `height`, `shoulder`, `fov 0` (= the player's option).
- screen: `use "@Standard/Menu"` and `use "@Standard/Hud"` (health, crosshair, quick bar, map), then own nodes.
- graphs: `node N TYPE X Y ["VARIABLE"]`, `value N "PIN" VALUE`, `flow A "OUT" B`, `data A "OUT" B "PIN"`,
  `comment ...`. Node types, pin keys and what they do: src/logic/LogicNodes.cpp (`grep -n '"player.shoot"' -A 6`).
  Outputs of a branch: `true`/`false`; of a loop over players: `loop`; most actions continue on `out`.

**Map** - `scenes/MAP/scene.txt`:
```
scene 1
name Arena
terrain custom 80 none       # a custom map ±80 m without any ground: the level hangs in the air, whoever falls 10 m
                             # below its lowest part has fallen off ("Player fell off") and is defeated; heights of
                             # objects "on the ground" count from y = 0 (with a ground: `terrain custom 80 flat H`)
time 15
object ID PARENT ASSET X Y Z YAW SCALE VARIANT NAME   # YAW in degrees
floating ID                  # Y is absolute (above y = 0 / the parent), not above the ground
box ID W H D                 # size of a shape or volume (it stands on its foot point = bottom middle)
shape ID LOOK STEPS C0 C1 C2 C3   # look 0 stone 1 wood 2 grass 3 sand 4 metal 5 plaster 6 brick 7 asphalt 8 red paint
surface ID NAME              # instead of the look: a material of the project (a template `material` in templates.txt,
                             # `property "color_map" "wall.png"`, "normal_map", "height_map", "tile" m, "relief" mm;
                             # the images in the folder images/)
```
A model file (`.glb`) shows a material of the project the same way: name its glTF material like the template and
leave the images out of the file - one set of images for every model and shape that shows it.
Assets: `group`, `spawn`, `volume`, `light.torch`, `shape.box|wedge|stairs|sphere`, `enemy`, `structure`, `gather`,
`pickup.box`, `model.file` (+ `model ID FILE.glb`), `road`. Corners C0..C3 = height share of the top at (-x,-z),
(+x,-z), (+x,+z), (-x,+z): a wedge `0 0 1 1`; stairs rise from local -z (low) to +z (high).

Rotation (scene/Scene.cpp rotateYaw): local +x points to world (cos yaw, sin yaw), local +z to (-sin yaw, cos yaw).
So a wall along the side of a ring at polar angle phi (position r·(cos phi, sin phi)) has yaw = phi + 90; stairs
rising outwards there have yaw = phi - 90; a spawn point looking at the middle has yaw = phi - 90 (the view of a
figure is (sin yaw, -cos yaw)). An octagon of inradius R as 8 boxes: each side k at phi = 45·k, radial depth from r_in
to r_out, length 2·r_out·tan 22.5° - their union is exactly the octagonal ring, holes included. Neighbors overlap
in the corners with their tops in one plane; the engine draws every shape 0-3 mm larger by its id (as it shades
it), so that does not flicker. Stairs: steps of 25 cm rise, at least ~0.2 m deep (a figure is 0.7 m wide).
A shot of "Shoot projectile" is a ball of fire unless its input `look` is 1 (a bullet: `value N "look" 1`); it comes
out of the muzzle of the gun in the hand with a flash. A weapon belongs in a logic rune of its own (`rune "NAME"` in
project.txt beside GameMode) whose numbers are variables (`variable "Tempo" number 400`, read with `variable.get`):
the user tunes it in the editor without wiring (qmatch: rune "Pistole" - fire pause via `match.time` minus a player
value). A hit on a player: "Hurt player by" (`player.hurt_by`, by = the shooter) - the one hit sees red on the edge of
the screen on the side of the shot, and "Player was defeated" gives `by`/`by_player` for counting frags.
Who fights whom is a rule, not a setting: `player.set_team` (team -1 = alone, against everyone: hang it at
`event.player_joined` for free for all; 1, 2, ... = teams) - computer players go for those of other teams.
Computer players in the match: `opponents N` joins N with the first human; after that the rules decide (`match.set_bots`,
`match.bots`). They go only for those they see or hear (else they roam the spawn points) and shoot from a share of
their range; how far they see and hear, how long they remember, that distance and how well they aim a rule sets:
`player.bot_behavior` at `event.player_joined` behind `player.is_bot` (qmatch: rune "Bots" with these numbers as
variables - the place for a difficulty; API `botbehavior ID [SIGHT HEARING MEMORY FROM TO SPREAD]`). qmatch lets the players change it: its screen rune draws, while the key of the list is held (Tab:
`screen.lines` output `list`), `screen.pointer` (the mouse is a pointer for this picture) and two `screen.button`s
named "Bots" with numbers -1/+1; GameMode answers `event.button_pressed` "Bots" with `match.set_bots` and keeps the
count in a variable `show=screen` for the screen. Test it with the API: `button 0 Bots 1`.
What stands over the other players is the camera's (camera rune lines `names aimed|never` and `health 0`; editor: camera,
"Over the other players"): qmatch shows a name only while one aims at it, faded in and out, without health.
A table of the scores (qmatch, Tab): the rules keep lists per player - `variable "Kills" number 0 list=32 show=screen`,
entry = `player.number` + 1 - and the screen reads them with `screen.entry` for each `screen.player` (output `number`,
`me` for the own row); it sorts by a loop in a loop (a list "Genommen" marks who is drawn). Its screen rune declares
`variable "Own player list" number 1`: the rune Lines of Standard shares it and leaves its own list out.
Do not compute the places of cards and rows: `screen.area` (a card; `scale` and `fit` for a page that must fit every
window), `screen.strip` (a head or a side bar, the rest stays for what follows) and `screen.grid` (one run of its flow
`inside` per cell, output `number`; `scroll 1` makes it a list with wheel, bar and keys). What `inside` draws, also in
a custom event triggered there, counts from the cell. For the number of a row use the pin `number` of a button.

## 4. Write it with a generator when it is large

A blockout is hundreds of boxes: write them with a Python script **inside the project** (`tools/NAME.py`, like
~/best3dgame_projects/qmatch/tools/qmatch.py - a `Map` class with `side()`/`ring()` for octagons, a `Rune` class
that writes nodes/flows/data like the editor). Say at its top that running it again overwrites what the editor
changed. Run it, then open the project once in the editor and `save-project` in a scratch copy to see that it loads
(`Rune "X": N nodes ... 0 errors`) - the editor adds its own comments and defaults, nothing more. Small changes
after that: the editor (or its `--script` steps, docs/testing/projects.md and editor.md).

## 5. Test it (never in the user's data)

Copy the project into a scratch data folder; worlds, settings and saves go there:
```sh
S=$SCRATCHPAD; mkdir -p $S/t/best3dgame/projects; cp -r PROJECT_DIR $S/t/best3dgame/projects/
XDG_DATA_HOME=$S/t XDG_CONFIG_HOME=$S/t/cfg $B/best3dgame --hidden --world w1 --match --project NAME \
  --frames 300 --screenshot $S/a.bmp        # look at it: magick $S/a.bmp $S/a.png
... --cam X Y Z YAW PITCH --stop-npcs       # views of the map (top down: --cam 0 75 0 0 -89)
... --pos X Z Y --view YAW PITCH --walk     # start on a floor at height Y (without Y: on the ground below it) and
                                            # walk ahead - stairs, ledges; the view is (sin yaw, -cos yaw)
```
The log names what loaded: `Map: scene ... N spawn points`, `Rune "GameMode": N nodes -> ... rules`, `Map: ways of
the computer players ...`, `Computer player NAME joins`, and an ERROR line for a project that cannot be loaded (an
unknown line in a rune: the whole project runs without its rules).

Online (rule 1 - every feature works with the dedicated server): the server takes `--mode 1 --project NAME` (not
`--match`), ports 8172-8191, end it with SIGINT by PID (`pkill -INT -x` does not match the long name):
```sh
(XDG_DATA_HOME=$S/t XDG_CONFIG_HOME=$S/t/cfg $B/best3dgame_server --world ws --mode 1 --project NAME --port 8186 > $S/srv.log 2>&1 &)
(XDG_DATA_HOME=$S/t XDG_CONFIG_HOME=$S/t/cfgc timeout 60 $B/best3dgame --hidden --connect 127.0.0.1:8186 --frames 30000 &)
for p in $(pgrep -f "best3dgame_server --world ws"); do kill -INT $p; done
```
There is no `nc`: ask the server API with Python - the answer is `B3DAI 1 {json}`:
```python
import socket, json
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.settimeout(1.5)
s.sendto(b"B3DAI 1 player 1", ("127.0.0.1", 8186))
print(json.loads(s.recvfrom(65535)[0].decode().split(" ", 2)[2]))   # name, health, x, y, z, deaths, equipment
```
`hurt 0 1 1` (player 0 loses 1, caused by player 1) shows the red edge of a hit on the side of player 1 - send it
every 0.2 s while a client with `--screenshot` runs. Poll `player 0` / `player 1` every few seconds to watch a fight (health, position, deaths); `grep Chat: srv.log` shows
the messages of the rules. Check UI texts of new engine parts at 50 %/130 % and `--lang de`; `python tools/lang.py`.

## 6. Lessons that cost time

- A spawn point above the ground (a floor of shapes) puts the figure on it - but only since the spawn takes the
  height of the point; check that players do not start in the pit or under the floor.
- Computer players on foot need someone they may hurt: `opponents N` (they are on the side against the first human)
  or sides. On a map of shapes they walk the WalkGrid (stairs yes, jumps over gaps no; with nobody known they roam
  the spawn points - keep spawn points out of blocks); a difficulty is a rule: a variable shown on the screen, buttons
  that change it and "Behavior of a computer player" for every bot (qmatch: rune "Bots"); a character with
  `bot "ACTION" RANGE` makes them shoot with the same action the humans press - the rules decide what it does.
- Projectiles of players hurt other players only through a rule: "Projectile hits a player" -> "Hurt player"; frags:
  after the hurt, "Health of the player" of the hit one <= 0 -> "Change value of the player" of the shooter.
- A volume far below the floors with "Player enters a volume" -> "Defeat player" is the abyss; "Player was defeated"
  -> "Bring the player back after" for quick respawns.
- New lines in a rune file must also be listed where Project.cpp reads rune files (the key list of the kind), or
  loading fails with `unknown line`.
- Content of a project (names, messages) is data and not translated; the editor texts of a new building block are
  (tr(), assets/lang/de.txt, `python tools/lang.py` = 0 missing).
- Commit engine changes in the repo; the project itself lives where the user keeps it (its own repository or none -
  ask before making one).
