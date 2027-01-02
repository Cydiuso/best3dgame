# Testing projects

Projects in the editor and in the game: visual logic, templates, settings of a world, an empty project, items/recipes/
gathering spots, structures, the look of enemies, guards, a map in the project. Editor basics: [editor.md](editor.md).

```sh
B=build/linux-Release
```

Project (visual logic and templates, src/logic): editor with `--workspace project|logic|templates` and `--project NAME`
(loads it; a name without a project begins empty). The script step `project NAME [EXAMPLE]` does the same, and a new
one begins as a copy of the example it names - the recipes below build on "Verteidigung"). Script steps: `workspace scene|project|logic|templates|translations`
(opens that tab: logic = the first rune of the project, templates = the template chosen last), `close-tab`, `move-tab
POSITION` (the active tab to this place; 1 = right after the project), `detach-tab` (the active rune tab into a window
of its own; a test run with `--screenshot F` also writes its picture as `F.window.bmp`, the output names "Tab window:
RUNE"), `dock-tab` (the first tab window back into the main window), `tab-menu` (the right click menu of the active
tab), `project
NAME`, `node KIND X Y [VARIABLE]` (into the rune of the active tab; new nodes count from the highest number + 1, in the
rune GameMode of the example from 143),
`formula NO "TEXT"` (the text of a node "Formula", as typed in the inspector),
`event-values NO "x, y, who: player -> hits"` (the values of a node "Custom event", likewise), `value NO "PIN" VALUE`, `flow FROM "OUTPUT" TO`, `data FROM "OUTPUT" TO "INPUT"` (as in a .rune file; pins by their key,
e.g. `template`, `b`, `out`), `suggest NO PIN X Y` (drop a link from this pin on the canvas: opens the list of fitting
nodes; `in` = the exec input), `suggest-pick TEXT` (choose the row with this text or node key), `delete-node NO`, `select-node NO`, `select-variable NAME` (its values in the inspector), `select-nodes NO [NO ...]`, `copy-nodes`, `cut-nodes`, `duplicate-nodes`,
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
rule jump_height 4`, `style Schütze bot "Schießen" 28` - its computer players attack from 28 m with that action, the
editor: section "Computer players" of the character -, `style Cam view third|side|first`, `style Cam distance 6`, `style Cam names aimed|never|always`, `style Cam health 0` - the names over the other players
only while aimed at, none, or always; their health under the name or not), `project-character PATH|-`,
`project-camera PATH|-`, `scene-character PATH|-`, `scene-camera PATH|-`; `style PATH action NAME KEY [KEY2 [PAD]]` (an action of a
character with its standard keys: key, alternative key, gamepad button – names as in core/InputCode.cpp, e.g. `q`,
`space`, `mouse-right`, `pad-rb`, `-` = none), `style-graph 0|1` (the tab of a character shows
its graph instead of its values; nodes go into it like into any rune), `screen-rune PATH`, `style PATH builtin 1|0|none` (which parts of the built-in HUD it shows: all, messages and chat, none),
`project-screen PATH|-`; objects of the scene for the logic: `live ID 0|1`, `usable ID 0|1`, `hint ID TEXT|-` (what using it does: "Breaker: switch on" at the cross), `object-rune ID PATH|-`;
`property TEMPLATE behavior PATH|-` (behavior rune of its enemies); `goto-rune N` (inspector of a selected volume or
live object, list "Used in runes": like a click on entry N – opens the rune at that node, Editor::drawRuneUses); `view X Y LEVEL` (scale level 0..12, 10 = 100 %), `translate CODE "ENGLISH" "TEXT"` (the
project's own translation, as in the tab "Translations"; "" takes it away - saved to lang/CODE.txt), `translations [CODE [all|missing ["SEARCH"]]]` (opens that tab with this language, filter and search; the log at the
end says how many texts there are, are missing and are shown, which row has the keyboard and how far it is scrolled),
`template NAME [BASE_TYPE]` (create or select; base type enemy – without the word –, structure, item, recipe,
gather, plant, detail, race, figure ...; in a template tab: open its tab),
`new-type NAME` (an own type of the project, its key follows from the name, with its first template), `type-field TYPE KEY KIND
STANDARD MIN MAX UNIT NAME [HELP [OF_TYPE]]` (a new field or a change of one; kinds number, flag, choice, text, image, color, sound, model,
scene, template - with OF_TYPE only templates of that type), `type-share TYPE KEY LIST|-` (the number is a weight in this list: "Weight in"), `type-listed TYPE KEY 0|1` (the number is a column of the overview),
`shares ["NAME"]` (the overview of all weights whose field has this name, "In crates"; without NAME the first), `shares-sort 0|1|2`
(name, choice, share), `shares-scroll UNITS`, `shares-list TEMPLATE KEY [OPTION]` (opens the list of a choice there, e.g. the rarity, or chooses the option with this key), `type-placed TYPE 0|1` (its templates stand on maps: "Stands on maps"),
`script PATH [screen]` (opens a script, new if there is none; `screen`: one that draws the screen), `script-type "TEXT"` (`\\n` = new line), `script-line N`, `script-find
TEXT`, `script-search TEXT` (the list at the right), `script-undo`, `script-save` (Ctrl+S), `script-log` (lines, rules, mistakes),
the steps for names, lists and mistakes of a script stand in [editor.md](editor.md) "Scripts",
`type-page table|fields` and `type-column N` (what stands beside the form; the server API `templates [TYPE]` names the
values a server uses), `property TEMPLATE KEY VALUE` (keys of the base type – enemy: health, damage, structure_damage, speed, swing_pause,
reach, attention, body_radius, height, size, width, antlers, body_color, growth_color, eye_color, model; structure:
health, body_radius, height, grid free|cell|edge, box_width, box_depth, box_height, door 0|1, placeable 0|1, cost
"Wood 4, Stone 3", limit, per_player, spawn 0|1, rest, station, look crystal|floor|wood_wall|stone_wall|door|palisade|
workbench|bed, size, glow_color, model; `property T look wood_wall preset` also fills in the values that fit the look,
as the button below the preview; item: look cap|helmet|hat|necklace|tunic|armor|gloves|trousers|plated_trousers|
shoes|boots|ring|axe|double_axe|torch|stone_axe|pickaxe|logs|stones|ore|nuggets, color, accent_color, surface
cloth|leather|metal, rarity common|uncommon|rare|epic, stack, resource 0|1, armor, strength, agility, stamina, damage,
work N, mine, light 0|1, start none|worn|quick|bag, pouch_place, translated 0|1, description, model, size; recipe: result, count, needs "Holz 3, Stein 2", station;
gather: look branches|stones|rock|ore_vein, item, amount_min, amount_max, mined 0|1, hits, regrow, draw_distance (m, 0 = by its look), spread
none|scattered|under_plants|rocky|veins|shore, density, model; detail: look stone|boulder|fern|branch|reed, color,
second_color, top_color, top_share, model, size_min, size_max, wind, scattered, under_plants, slopes, shore, groups 0|1,
sources 0|1; landscape: ..., day_minutes, night_minutes, sunrise and sunset (hours of the clock, 6 and 20), details "Stone, Fern 0.5", fog_banks, birds, bird_color, butterflies, butterfly_color, beetles,
midges, fireflies, firefly_color, frogs; the displayed English
name works too; colors as `#RRGGBB`, `model FILE.glb` or `-`, a text in quotes, `-` = empty), `map SCENE` (map of the project, `-` =
none), `landscape TEMPLATE|none` (the landscape of the project), `setting NAME "TEXT = NUMBER, ..." [STANDARD ["TEMPLATE.field"]]`
(a setting of its worlds, and the value it sets), `play side|standard` (the project's character "Character" plays jump and run, with the camera "SideCamera"),
`rule KEY VALUE` (a rule of the project's character), `save-project`. The output names at the end the runes of every match, the
tabs (`*` = active), the rune shown with nodes, bytecode, rules and errors, every rune, and all templates. A script needs 3 frames per step (choose --frames generously, otherwise the saving is missing).
Projects lie in userDataDir()/best3dgame/projects (or the folder chosen in the project selection), or anywhere if their
folder stands in userDataDir()/best3dgame/added-projects.txt (one path per line) – delete test projects afterwards. Scenes belong to their project
(projects/NAME/scenes/SCENE; the editor saves there – in a test run without `project NAME` into the folder of the
example "Verteidigung"); a scene named alone (`--scene NAME`) is found in the project given by `--project`, in the older
shared folder userDataDir()/scenes, as a built-in example or in any project folder.
```sh
$B/best3dgame_editor --workspace logic --frames 60 --novsync --script 'project Probe Verteidigung; template Brocken; property Brocken \
  health 200; value 18 template Brocken; value 36 template Brocken; value 26 b 5; save-project' --screenshot /tmp/l.bmp
$B/best3dgame --world /tmp/w --match --project Probe --debug-match 1 --frames 600 --novsync  # "5 Brocken ... health 200"
```
The server names the project, its building blocks and the size of the program when loading, on errors in a graph every
error (that rune does not run, the rest of the project does; every player who joins reads it in the chat) and when
ending "Logic: N events, M instructions, x ms in total". Admin commands `logic` (project, map, phases, features,
problems, settings, variables, effort) and `variable NAME VALUE` (without VALUE it says what the variable is now, also where
`logic` is too long for one answer).

Settings of a world (what whoever creates one chooses for its matches – the engine brings none, a project defines
them: page "Project" of the editor, section "Settings of a world"; project.txt `setting NAME STANDARD "TEXT = NUMBER,
..."`, at most 8 with at most 8 options each): script steps `setting NAME "Easy = 0.75, Normal = 1" [STANDARD]`
(create or change; an option without "=" is a number that is its own text), `rename-setting NAME NEW_NAME` (the nodes
follow), `delete-setting NAME`, `area METRES|SETTING` (the player area of the project: a fixed radius, 0 = no border,
or the setting whose number is the radius – the example: "Gebiet"; the server API `match` names "area_radius_m"), `project-scroll UNITS` (the page Project scrolled down, to look at the section), `content send|installed` (who brings
map, models, images and sounds to a player who joins: the server - limited, a model 6 MB, an image or a sound 2 MB,
all 16 MB - or every player's own copy of the project: nothing is sent, project.txt "content installed"; save with
`save-project`). The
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
$B/best3dgame --world /tmp/s --match --setting Runden=5 --setting Schwierigkeit=1.6 --ready --frames 400 --novsync
$B/best3dgame_editor --workspace project --frames 160 --novsync --script 'project Probe Verteidigung; setting Leben \
  "1 Leben = 1, 3 Leben = 3" 3; node match.setting 100 3000; value 198 setting Leben; project-scroll 400; save-project' \
  --screenshot /tmp/p.bmp
$B/best3dgame --frames 160 --menu --page new-world --ui "next Game mode; next Schwierigkeit" --screenshot /tmp/n.bmp
```

Values of templates while playing (Server::changeTemplates, docs/scripts.md "Functions of the engine"): the project
`tools/testprojects/live` has rules that say into the log of the server what they read (`now`: when they need it, `copy`: kept
at the top, `own`: taken again in the event) and a screen that shows its two tools with name, label, damage, bar in their color
and picture. In the editor, where the game goes on beside the values, and on a server (a second client that joins later
must show the same; `--net-trouble 60 40 25` loses packets):

```sh
$B/best3dgame_editor --project tools/testprojects/live --frames 5500 --novsync --script "play-start map; play-mode editor; \
  play; wait 40; workspace templates; template Drill; wait 300; property Drill damage 80; property Drill picture blue.png; \
  property Wall box_height 2; property Hammer damage 5; wait 300; undo; wait 1000" --screenshot /tmp/live.bmp
$B/best3dgame_server --world /tmp/live --project tools/testprojects/live --port 28431 &
$B/best3dgame --connect 127.0.0.1:28431 --realtime --frames 1300 --screenshot /tmp/client.bmp &
printf 'B3DAI 1 template Drill damage 77' | nc -u -w1 127.0.0.1 28431      # without a value: what it is
```

Expected: every value named acts at once, the box of the wall is refused ("counts from the next start", the editor counts it in the
status bar), "copy of the first" stays 30 until the match begins anew. In a game with a world of its own `--ui "server template NAME FIELD VALUE"`
does the same. A character whose graph reads a value corrects its prediction once, for the moment until the client has it.
The way over the network runs without a window: target `test_templates` (tools/test_templates.cpp) has a server and two players
on a line that loses every fifth packet - the API, changes of the editor, a player who joins later, what is refused, and that
nothing is sent once everybody has it.

The same target tests the grounds the rules keep with `tools/testprojects/ground`: a server that stops and a second world, a player on a
bad line. Its rules do one thing at a time - set `A`, `B`, `C` and then `Do` by the API `variable` (the last digit, another number each time; runes/Rules.luau: 1 stamps a picture,
2 fills, 3 digs, 4 to 7 keep, show, forget, has, 8 takes a picture out) and read `Result` with `logic`. By hand the API
`kept_ground keep|show|forget|has PLACE` and `remove_picture X Y` do the same on any map with a ground of pixels.

Masonry (skins of the ground and the wall behind it): `tools/testprojects/masonry` builds a small castle. `View` 1 to 5 chooses the
place (all, hall, tower, far away, foot of the tower), `Night` 1 lights the lamps, `Turn` the degrees the eye turns, `Break` 1 blows the foot
of the tower away - its upper part falls, its floors stay bare, its fragments are stone and timber. `Style` says what the same castle is built of:
0 stone and timber, 1 plates, gratings, pipes and tiles, 2 toys (cardboard, painted wood, bricks, paper, board, felt), 3 a high-rise. `Samples` 1 shows no
castle but a large piece of each of the seven skins, with holes and a wall behind it (`View` 6 to 12 each from near by, 13 to 15 a few, 16 all):

```sh
python tools/dev.py shot hall --project tools/testprojects/masonry --ui "server variable View 2; server variable Night 1; wait 200" --frames 220
python tools/dev.py shot steel --project tools/testprojects/masonry --ui "server variable Style 1; server variable View 2; wait 200" --frames 220
python tools/dev.py shot toys --project tools/testprojects/masonry --ui "server variable Style 2; server variable Samples 1; server variable View 13; wait 200" --frames 220
python tools/dev.py shot fall --project tools/testprojects/masonry --ui "server variable View 5; wait 120; server variable Break 1" --film 125 15 9
python tools/dev.py online net --project tools/testprojects/masonry   # who joins later sees the same (Break there with the API: variable Break 1)
```

The rules, messages, the save and the body without a window: target `test_ground_skins`. By hand the API `ground_at X Y` says what is at a place
(solid, skin, wall behind) and `carve_back X Y [RADIUS]` breaks the wall behind.

An empty project (test that a project stands on its own): the editor's `new-project NAME` writes it - no templates
(no items, nothing to gather, craft or build), no map and `landscape none` (it has no world), a
screen rune that only uses the menu of the package "Standard". Played, the picture is black (only what its screen rune
draws; Esc opens the menu), the game loads no landscape, no trees and none of the engine's model files (the log has no
line "Model ...", and "World (seed N): 0 trees (0 models ..."), the server names "0 templates (0 items, 0 recipes, 0
kinds of gathering spots)" and the API `logic` says `"landscape":false`. In the editor its workspace Scene shows the
page "Screen" (button "Scenes": make a scene and choose it as the map on the page Project - then it has a world; or
"+ Landscape" there: a template of the base type "landscape", project.txt `landscape "NAME"`, as the defense has it). A project that is missing or has a
rune with errors runs as far as it works and says so in the chat ("Chat: The project of this world ...").
```sh
XDG_DATA_HOME=/tmp/e $B/best3dgame_editor --frames 120 --novsync --script "new-project Leer; save-project"
XDG_DATA_HOME=/tmp/e $B/best3dgame --world wLeer --match --project Leer --frames 300 --time 13 --screenshot /tmp/leer.bmp
```

Items, recipes and gathering spots (templates of the base types "item", "recipe", "gather"; the example "Verteidigung"
has 16 items, 12 recipes and 4 kinds of spots): an item says where it is worn and how it looks (`look`), its values,
what it can do in the hand (`work`: work points per blow on a plant, `mine`, `light`: a torch burns; the looks `flashlight`, `pistol` and `rifle`
with light shine where one looks - "Point lights: N" of the game counts the lamp, it stops at walls; `crowbar` is held
forward like them; the example "Funkstille" has a pistol with a lamp), whether it is a resource in the pouch (`resource`, the first
six); its number in a match is its place among the item templates,
save states name items by their names. A recipe names its result, what it needs ("Holz 3, Stein 2") and the station
(a structure nearby whose template has that `station`; empty = by hand); the list in the character window shows the
recipes in template order. A gathering spot says its look, the item and the amount per pick or blow, whether it is
mined (`mined`, `hits`), `regrow` and where a landscape from the seed has them (`spread`; on a map `place gather X Z
TEMPLATE`). The server names "N templates (I items, R recipes, G kinds of gathering spots)" and "Match: N gathering
spots", the game "Gathering spots: N (Ast 214, ...)" and at the end "resources: Holz 43, Stein 48, ...". Test: `--gather`,
`--debug-match 4`, `--craft N` ("Crafting Rezept: Steinaxt"; the server "... crafted Steinaxt"), server API
`player 0` (bag and resources by name), `logic` (items, recipes, gathering_kinds, gathering_spots), `resources -1`,
`give PLAYER_ID ITEM_ID COUNT`. Older things: a scene with "gather.*" objects loads them with the template
"look:KEY"; a player's save state with item numbers (the items of the former free play) starts with an empty bag. A
world without a project (without --match) has no items at all. What a new player
wears and carries is the property `start none|worn|quick|bag` of the items (`property "Steinaxt" start worn` in the
defense: every new player has a stone axe in the hand; API `player 0` shows the bag), `pouch_place N` orders the
resources in the pouch.
Plants (templates of the base type "plant", world/Plants.h; at most 32 species): a new template is a plain broadleaf
tree. `growth forking|tiers` is the way it grows: a trunk that forks into `branches`, `side_branches` and `twigs`, or a
straight trunk with tiers of branches (`tier_spacing`, `even_tiers`, `crown_curve`, `tips_up`, `stubs`: spruce and pine
of the examples are both of these); the page shows only the fields of the way chosen, and the preview grows anew with
every change. `leaf`, `bark` and the colors are its look, `size_min`/`size_max` how large it is where it grows by
itself. Not only trees: `leaf none` is a bare plant (dead wood, a cactus), `stems 1..8` with `stem_spread` (degrees they
lean outwards) a bush or a clump - it stays one plant with the stem in the middle as its trunk -, `blocks 0` lets
players and vehicles through, `bark ribs` with `spines`, `round_tips 1`, `roots 0` (no wider foot), `branch_tip` (how
thick the branches still are at their end) and `turn_up` (they turn upwards soon after the trunk, like a candelabra)
make a fleshy one, and `leaf fronds` a rosette of long feather leaves (`leaf_size` = their length, `leaf_cards` = pairs
of them, `droop` = how much they arch) at the end of every branch or, with `branches 0`, of the trunk: palms, tree
ferns. All standards are those of a tree. Examples: Cactus, Dry bush and Palm of tools/testprojects/desert (written by
grounds.py), "@Natur/Busch". Felling: `fellable`, `work` (points at size 1), `item`, `yield`, `pieces`, `piece_yield`, `regrow` (s). Which of
them grow by themselves says the field `plants` of the landscape: `property "plants" "Birke 3, Eiche 7 | Kiefer 35, Fichte 65"`
(groups divided by | are groves of their own, the numbers shares in them; empty = nothing); on a map `place plant X Z TEMPLATE`. The four trees of the examples are
those of the package "Natur" (tools/plant_templates.py: change them there and run it). Test: the
server API `plants [NAME [X Z]]`, `--viewer NAME --project PROJECT` (without --alone; only this plant in front of a plain
background, with --studio without the panels); tests in tools/test_projects.cpp (`plants`, `otherPlants`).
Races (templates of the base type "race", rules/Race.h; "Verteidigung" has four, at most 8): what a race can do
(`speed`, `jump`, `stamina_regen`, `work_power`, `extra_yield`, `description`) and what it looks like, put together from
building blocks: build (`height width depth legs arms hunch eye_height`), head (`head_height head_width head_depth
eye_size ears ear_size brows nose mouth teeth hair beard horns`), clothes (`clothes underwear|plain|tunic`, `headgear
none|cap|hat|helmet`) and colors (`skin_colors`, `hair_colors`, `eye_colors`: up to 8 each, a player gets one by their
number; `trousers_color` ...). What a template does not name is as on the neutral figure, which also is what players
look like in a project without races. The base type "figure" (figures to choose from, "Choose a figure") has the same
values with the looks `person` and `kart` (its driver); its other looks are `car`, `sprout`, `kart-sprout`. A
character rune gives everyone the same one with `figure "NAME"`. The page of the template shows it in motion
(`best3dgame_editor --project NAME --workspace templates --script "template Ork"`); a look at it alone:
`best3dgame --project NAME --viewer Ork --studio --anim run`, the face with `--view 20 -3 --zoom 0.33`.
The race a test run plays is `race=NAME` in its settings.txt (or `--race NAME`, also its number from 1): the server gives
it to a new player if the project has it, otherwise the first; its line "NAME (...) joined ... - RACE, new in this
world" and the API `players` name it ("race":"Ork"), and the world saves it by name. Test: a project whose only race has
`speed 1.5`, and `--bot --realtime` reports a prediction correction of 0 m (client and server compute with the same
speed).
Choosing a race or a side in a world (only where the character rune says `choose race`, `choose side` or `choose race
side` - the editor's checkboxes "Players choose their race / side in a world"; otherwise the nodes offer none and the
server ignores the action): the nodes "Races to choose" / "Choose a race" and "Sides to choose" / "Choose a
side" of a screen rune (Verteidigung: page "Race" of its menu - `--connect ... --menu --page pause --ui "click Race;
click Elf"`, the server logs "NAME plays as Elf now"); the API `race ID NAME` and `faction ID N`
do the same. A test project with sides: a copy of Verteidigung with the line `sides factions` (it gets the three
former factions; a spawn point of its map named "Iron Watch" is then the camp of the second: API `faction 0 2`, `player 0`
names x, z near it) - a row ("choose", "side", ...) of its menu, the server logs "NAME fights for ... now" and moves the
player to the camp.
Model files: a gathering spot and an item can name a .glb of the project (`property Fels model golem.glb`, `property
Steinaxt model golem.glb; property Steinaxt size 0.3`): the spot is drawn with it in its size (smaller while mined;
what blocks stays what its look says), the item with it in the hand of every figure (+y along the handle, -z where
the edge points) – its icon and what is worn stay the built-in look. A model instance can be turned freely for that
(ModelInstance::turn, model.vert turns by a quaternion; also in the ray-tracing scene). Test: build a map with
`place gather 4 0 Fels`, craft and equip in two runs with the same --key (`--debug-match 4 --craft 0`, then
`--equip 5`), look with --shadows 1 and 2.
```sh
$B/best3dgame --world /tmp/c --match --frames 400 --novsync --debug-match 4 --craft 0 --place Holzwand --pos 10 -55
$B/best3dgame_editor --workspace templates --frames 320 --novsync --script 'project Probe Verteidigung; template Splitter item; \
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
these templates in their order, R turns, left click places, right click tears down) with `cost`
("Wood 4, Stone 3": English item names, at most two), `refund` (share of it that comes back when it is torn down, 0.5), `limit` (per match) and `per_player` (then it belongs to who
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
a Bett at ..." and at the start every named structure with its health and how many players built. Older scenes with
"piece.*" objects load as structures with the template "look:KEY" (the first template of the project with that look);
an older project that named the features beds or building gets templates "Bed", "Wooden wall" ... Test (the example,
on a server): `spawn 3 0 14` in the attack puts three enemies in front of player 0, `monsters` names the order
"attack", `structures` the falling health; `structure health Nexus 4` and the next blow ends the match ("Phase:
Verloren"), `restart` places it anew; `structure build 0 Bett` then `player 0`.
```sh
$B/best3dgame_editor --workspace templates --frames 200 --novsync --script 'project Turmprobe Verteidigung; template Turm structure;   property Turm health 250; property Turm glow_color #FFB040; property Turm size 1.5; save-project' --screenshot /tmp/t.bmp
$B/best3dgame_editor --new custom --frames 500 --novsync --script 'project Turmprobe Verteidigung; place structure 0 0 Turm;   place structure 14 -4 Nexus; place spawn 6 6; place enemyspawn 90 0; save; workspace logic; map Testkarte; save-project'
$B/best3dgame --world /tmp/t --match --project Turmprobe --frames 400 --novsync --pos 8 16 --view -20 -8  # "2 structures placed from the map"
$B/best3dgame --world /tmp/b --match --frames 300 --novsync --debug-match 4 --place Werkbank --pos 10 -55  # "Placing Werkbank at ..."
```

Details of a landscape (base type `detail`, world/Details.h) and what lives in it: a landscape has only what its template
names - `details "Stone, Fern 0.5"` (the number is a factor), `birds 1`, `fireflies 2` ... Nothing of it is in the rules or
the network. The test project `tools/testprojects/crystals` has no plant and no animal but crystals and bones (models,
made by `python tools/test_model.py FILE.glb --crystal` / `--bone`) and snowy stones; the output must say "0 trees",
"props N triangles" and only zeros after "Ambience:". The examples get theirs from `tools/plant_templates.py`. In the
editor a detail has a preview (five pieces from the largest to the smallest), and a changed value is seen in a scene from
a seed at once.
```sh
$B/best3dgame --project tools/testprojects/crystals --alone --frames 60 --novsync --stop-npcs --seed 1337 --time 13 --cam 4 2 -8 180 -12 --screenshot /tmp/c.bmp
$B/best3dgame --project tools/testprojects/crystals --alone --frames 60 --setting Waste.birds=1 --setting Waste.fireflies=1 --time 23  # animals after all
$B/best3dgame_editor --project Probe --workspace templates --frames 120 --novsync --script "template Farn" --screenshot /tmp/e.bmp
$B/best3dgame_editor --project Probe --new seed --frames 200 --novsync --script "workspace scene; property Farn under_plants 11" --screenshot /tmp/e.bmp
```

Look of the enemies (template: size, width, antlers, colors, custom model): `--workspace templates` shows the preview of
the selected template on the right (real renderer, studio) – image with `--screenshot`. A test model is written by
`python tools/test_model.py FOLDER/best3dgame/projects/NAME/models/golem.glb` (golem made of boxes, 8 KB). In the game
the output at the end names every enemy with the name of its template; the server "Content for the clients: N
templates, M models"; a client without the files loads the model from the server (folder cache/models).
```sh
$B/best3dgame_editor --workspace templates --frames 160 --novsync --script 'project Probe Verteidigung; template Brocken; property \
  Brocken size 1.6; property Brocken body_color #2B2B30; property Brocken antlers 0; template Golem; property \
  Golem model golem.glb; value 18 template Golem; value 36 template Golem; save-project' --screenshot /tmp/v.bmp
$B/best3dgame --world /tmp/w --match --project Probe --debug-match 1 --server "spawn 5 0 30" --frames 470 \
  --cam -5 4 -74 -49 -10 --time 13 --screenshot /tmp/g.bmp   # five enemies 30 m in front of the figure walk through the picture
```

Materials (a project's own surfaces for the shapes of a map; models/Materials.h): image files (PNG, JPG, BMP) in the
folder `images` of the project, a template of the base type `material` that names them (`property NAME color_map FILE`,
likewise `normal_map`, `height_map`, `roughness_map`, `occlusion_map`, `metal_map`; `tile` m per repeat, `tint #RRGGBB`,
`roughness`, `metal 0|1`, `relief` mm, `glow 0|1`), and `surface ID NAME` on a shape (`surface ID -`: its look again).
`--workspace templates` shows the preview of the material (a block and a ball), the scene its shapes; the outline of a
selected shape must follow it. The game names "Materials: N of the project, M images put together" and "Map: N shapes
covered with M materials (... one draw per material)", the renderer "Models and materials: N images in video memory
(X MB)"; a missing or unreadable image is named in the log and the material shows without it, a shape whose material
the project lacks shows its look (the server: "ERROR: the map names the material ..."). Online the server counts the
images in "Content for the clients: ... N images", the API `materials` lists them with the number of shapes; check a
client with another data folder (it gets the images), `content installed`, all three kinds of shadows (`--shadows
1|2|0`) and a live shape (`live ID 1`: drawn per frame, its picture moves with it).
A model file shows a material of the project by naming one of its materials like it (no images in the file then): the
log says "Model FILE: part NAME (material of the project) - ... textures color WxH ...", the API `materials` counts
the files in "models". In the editor a changed value of such a material (`property NAME tint #B03020`) must show on
the model at once ("Model FILE: ..." is logged again). The project qmatch is built that way (its tools/arena_art.py).
```sh
mkdir -p /tmp/m/best3dgame/projects/Mat/images && cp brick.png brick_h.png /tmp/m/best3dgame/projects/Mat/images/
XDG_DATA_HOME=/tmp/m $B/best3dgame_editor --workspace templates --frames 120 --novsync --script 'new-project Mat; \
  template Ziegel material; property Ziegel color_map brick.png; property Ziegel height_map brick_h.png; property \
  Ziegel relief 40; save-project' --screenshot /tmp/m1.bmp
XDG_DATA_HOME=/tmp/m $B/best3dgame_editor --project Mat --new custom --frames 200 --novsync --cam 0 9 22 0 -18 --script \
  'place shape.box -6 0; box 1 6 4 1; place shape.box 0 0; box 2 6 4 1; place spawn 0 14; surface 1 Ziegel; surface 2 \
  Ziegel; select 2; save; workspace logic; map Testkarte; save-project; workspace scene' --screenshot /tmp/m2.bmp
XDG_DATA_HOME=/tmp/m $B/best3dgame --scene Testkarte --project Mat --frames 90 --time 9 --cam -1 2.5 -7 170 -6 --screenshot /tmp/m3.bmp
XDG_DATA_HOME=/tmp/m $B/best3dgame_server --world /tmp/m/w --port 8185 --mode 1 --project Mat &   # then: B3DAI 1 materials
```

Guards (enemies of a template placed on the map): `place enemy X Z TEMPLATE` (load or create the project before with
`project NAME`; `browse Templates` shows the cards of the templates in the asset browser), scene as the map of the
project. The server names "Match: N guards placed from the map (M defeated)", the output of the game at the end every
guard with health and spot ("0 enemies left": they do not count towards the wave). Combat: stand next to the guard and
`--attack`; defeated ones stand in match.txt (`guardsDefeated=`). Server API: `guards` (list), `guards reset`,
`monsters` names "guard".
```sh
$B/best3dgame_editor --new custom --frames 400 --novsync --cam 0 18 34 0 -24 --script 'project Wacht Verteidigung; template Brocken; \
  property Brocken health 120; place structure 0 0 Nexus; place spawn 4 4; place enemyspawn 90 0; place enemy 14 -6 Brocken; \
  browse Templates; select 4; save; workspace logic; map Testkarte; save-project; workspace scene' --screenshot /tmp/w.bmp
$B/best3dgame --world /tmp/w --match --project Wacht --frames 5000 --novsync --pos 9 -5 --view 100 0 --attack \
  --screenshot /tmp/k.bmp   # "... defeated a Brocken"; without --attack and further away the guard stays put
```

Map in the project (scene as the world of the match): build and save a scene, set it as the map in the project, create
a world with the project. The server names "Map: scene ... N trees, spawn points, enemy spawn points, structures", "Content for
the clients: ... KB" and "N structures placed from the map"; the client "Map ... loaded from the server (KB in s)" – it does
not need the files (test: a client with another data folder). A project with "content installed": the server says "...
- the players have the project: map and files are only checked (N of them)", the client "Content of the server: map and
N files of the project ... from the own copy, all the same" and "Map ... loaded from the own copy of the project"; a client
whose data folder lacks the project leaves with "This server plays the project ...", one with a changed file (append a
byte to a copy of the project in its data folder) with "Your copy of the project ... differs from that of the server
(FILE)". Under Windows `LOCALAPPDATA=FOLDER` replaces the
XDG_DATA_HOME of the examples (only set it for the game, server and editor, not for the whole shell – otherwise other
programs set themselves up there too).
```sh
XDG_DATA_HOME=/tmp/k $B/best3dgame_editor --new custom --frames 1000 --novsync --script "sculpt raise 40 -40 25 6; \
  place structure 0 0 Nexus; place spawn 6 6; place enemyspawn 90 0; place enemyspawn -90 20; \
  project Arena Verteidigung; template Eiche plant; workspace scene; place plant -8 -4 Eiche; place gather 10 4 Fels; place structure 5 0 Holzwand; save; workspace logic; map Testkarte; save-project"
XDG_DATA_HOME=/tmp/k $B/best3dgame --world /tmp/k/w --match --project Arena --debug-match 1 --frames 900 --novsync
XDG_DATA_HOME=/tmp/k $B/best3dgame_server --world /tmp/k/w2 --port 8180 --mode 1 --project Arena &
XDG_DATA_HOME=/tmp/empty $B/best3dgame --connect 127.0.0.1:8180 --frames 700   # loads map and templates from the server
```

Runes made of runes, packages, language files: a rune file names the runes whose graphs belong to it (`use "PATH"`,
editor: inspector of the rune, "Uses the runes") and runs others as building blocks (`node N flow.run_rune X Y
"PATH"`, its pins by the names of the variables that rune marks: `value N "Text" "Weiter"`, `data N "Twice" M "Top"`;
the rune that is run: `variable "Text" text "" in`, `variable "Twice" number 0 out`, `node 1 event.run X Y`). A
building block hands a flow back by `node N flow.run_exit X Y` + `value N "name" "Clicked"`: the node that runs it then
has the flow output `flow N "exit:Clicked" M` (what is connected there runs when the rune reaches the exit; a test:
count in a variable how often an exit ran and read it with the API command `logic`).
project.txt names the packages (`use "NAME"`, editor: project page "Packages"; their runes and templates are
`@NAME/PATH`, their files `@NAME/FILE`). A package is a folder `packages/NAME` beside the folder `projects` in the test
data (`runes/*.rune`, `templates.txt`, `images/`, `models/`, `sounds/`, `lang/CODE.txt`) - never a project. In the editor: `package NAME 0|1` (the project uses it or not, the checkbox of the project page),
`rune @NAME/PATH` opens a rune of a package (changes are saved with `save-project` if the package has a folder, never
for the built-in one), `take-rune @NAME/PATH` makes it a rune of the project ("Make it my own": a copy, and the runes
of the project use the copy), `take-template @NAME/TEMPLATE` makes a template of the project that stands in for the one
of the package, `make-package NAME [FOLDER]` writes the runes and templates of that folder of the project (without:
all) and the files they name as a new package and uses it (the log says how many and how many they need lie outside). A new empty
project (`new-project NAME`) has `use "Standard"` and a screen rune "Screen" with `use "@Standard/Menu"`.
The built-in package "Standard" brings the menus: a project with `use "Standard"` and a screen rune
with `use "@Standard/Menu"` shows the plain one (`--menu --page pause`), `--lang de` its German texts from the
language file of the package (a project brings its own in `lang/de.txt`: lines `"English" = "Deutsch"` for the texts
its screen rune draws; they come before those of its packages, and saving the project writes only its own - the
example Verteidigung has one for its debug page: `new-project Probe Verteidigung; save` gives `projects/Probe/lang/de.txt`
with those four lines). The log of a run counts the nodes of the merged graph ("Screen rune ...: graph with N nodes").
A project says texts of the game in its own words, or not at all, with lines `text "ENGLISH" "OWN"` in project.txt (project
page "Texts of the game", script step `project-text "ENGLISH" "OWN"`, `-` takes it away): what the engine says (the English
text as in the source, with its values: `text "{} defeated {}." "{0} knocks {1} out"`) and what the screen runes of a package
draw (`text "You have fallen" "Out"`, `text "Defeated by {killer}" ""`). `""` = say nothing: a message does not come, a line
of the death screen is left out, without its title the picture is not darkened either. They apply while the project is played,
for every client (sent with the content), are translated by `lang/CODE.txt` (`"Out" = "Raus"`), and the editor around a match
played in it keeps its own words. The log names a text nobody has once ("Texts of the project: neither the game nor the
screen has a text ..."). To look at the death screen: `--match --project NAME --ui "wait 60; server hurt 0 1000; wait 30"`.
What the game itself draws into the picture are parts a screen rune shows: nodes `screen.show_part` (`value N
"part" 1` .. 11: 1 health and quick bar, 2 map, 3 resources, 4 marks of a match, 5 death screen, 6 list of the
players, 7 messages, 8 chat, 9 build mode and recipes, 10 nothing any more - the choice of a figure is the rune "FigureChoice" -, 11 crosshair and
names), or a line
`use "@Standard/Hud"` (all of them) / `use "@Standard/Basics"` (5 to 11) in the rune file - the choice "Built-in HUD"
in the inspector of a screen rune, `style PATH builtin 1|0|none` in a script. A screen rune of an older file (`rune
1 screen`, with `builtin 0|1`) gets that line when it is loaded; one saved now says `rune 2 screen`. A project
without a screen rune gets "Hud" of the package (the log of the game: 'Screen rune "Hud"'). The node `screen.defeat`
(defeated, seconds) and `{killer}` in a text are for a death screen of one's own. A project without any menu
gets "Menu" of the package by itself; a folder `packages/Standard` replaces the built-in package.

Templates of packages: a project names them with the mark wherever a template is named - `landscape "@Natur/Tal"`,
`setting ... sets "@Natur/Tal.mountains"`, `property "plants" "@Natur/Eiche 7, @Natur/Birke"`, pins of nodes, scripts,
`template 5 @Natur/Kiefer` in a scene.txt. The server API and `--setting` also find them without it (`plants Eiche`,
`--setting Tal.mountains=3`). In the file of the package they name each other without the mark. A template of the
project that stands in for one, in its templates.txt - only what differs, the rest comes from the package:

```text
template "Eiche" plant
replaces "@Natur/Eiche"
property "fellable" 1
property "item" "Holz"
```

Whoever names "@Natur/Eiche" (also the landscape of the package) means it then. The built-in package "Natur"
(`python tools/plant_templates.py`, rebuild afterwards) has the plants Eiche, Birke, Fichte, Kiefer and Busch (none of its landscapes names the bush), what lies
between them (Farn, Schilf, Uferstein, Zweig, Feldstein, Quellfels) and the landscapes Tal, Hügelland and Wiese. Cases for all of it (references, stand-in, what is missing, files, types): `packages()` in
tools/test_projects.cpp. A new project with a landscape from it, in the editor:

```sh
XDG_DATA_HOME=/tmp/ed $B/best3dgame_editor --hidden --script "new-project Wiese; package Natur 1; landscape @Natur/Hügelland; save-project" ...
```

## Background music

Put a loopable PCM WAV in the project's `sounds/` folder. Add `screen.music` to the flow from
`screen.title` or `screen.frame` and set `sound` to the filename without `.wav`. Keep the node
in the flow every frame. Repeating the same name preserves the playback position, including
at `loudness` zero. Omitting the node stops the track. The last choice in the frame wins, so
`screen.menu` can lower the level of the same track while the pause menu is open.

The title uses local files. A match uses the project's verified or downloaded sounds. For
longer WAVs use `content installed` and keep the clients' copies in sync. Music plays locally
and needs no timer or server messages. The player's Sound options include a separate music
volume. Custom options pages can use `screen.setting` with the key `music_volume`.

`screen.loop` keeps further WAVs going beside the music in the same way (wind, surf, a fire): run it in every frame,
it fades out when it is not run any more.

`screen.speech` says one clip (a narrator, a line of a dialogue) in the language of the player: `Line.wav`, and `Line.de.wav`
for German. Run it in every frame as long as it may be heard. It breaks off when it is not run any more or names another
clip, ends by itself, and tells how loud the voice is at this moment - for a mouth that moves with it.

Record a full loop with `--audio-out` and mute music in the Sound options to check that effects
remain audible. At 48 kHz, a loop of N samples should repeat every N stereo frames in the recording.

## Rotating parts of imported models

Put each rotating assembly in its own glTF mesh node. Author its vertices relative to the axle
and place the node origin at the axle with the normal glTF transform. For example, a node with
these fields turns around its local Z axis every two seconds.

```json
{
  "mesh": 1,
  "translation": [0, 1.2, -0.18],
  "extras": { "b3dSpin": { "axis": [0, 0, 1], "rpm": 30 } }
}
```

Axis components use glTF coordinates. Negative rpm reverses the direction and zero stops motion.
All primitives on the node share the rotation. Children inherit the original node transform only.
Use rigid meshes with applied scale. Grid resizing and animation clips are separate from this feature.
Up to 256 moving nodes can be loaded across the models. Extra assemblies stay in their authored pose.
Collision and editor picking use the rest pose. The selection outline, reflections and shadows follow
the moving geometry. Rotation is visual and uses the local frame clock.

The importer also multiplies the material base colour by the linear RGB channels of `COLOR_0`
(`VEC3` or `VEC4`). Opacity still comes from the material and texture.

Build and run `test_model_motion` for the CPU import, placement, shadow ranges and partial reloads.
In the editor, select, rotate and scale a model with a fixed casing and a moving wheel. The axle
should stay centred in the casing. Compare the same placement in a match with both shadow modes.

## Articulated humanoid models

A `figure` template can name a rigid multipart GLB in `models/` with the `model` property.
A picked humanoid uses its own template. For humanoids without a pick, set `default` to 1
on one template. This changes their visible body only. Movement, collisions, race and inventory
rules stay in the project. Worn clothing must be part of this body. An equipped tool still
uses the item model at the hand. Sprouts, vehicles and seated drivers keep their built-in models.

Use metres, +Y up, −Z forward and +X for the character's right. Use a separate mesh node per
joint with the origin at the pivot, limbs hanging down and rotations applied to the mesh.
The importer subtracts the transformed pivot from each vertex. The runtime supplies the pose
and bone lengths. Node order is free. Missing joints fall back to the built-in body.

| Node | Neutral pivot in metres |
| --- | --- |
| Pelvis | 0, 0.93, 0 |
| Chest | 0, 1.05, 0 |
| Head | 0, 1.565, 0.012 |
| UpperArm.L / UpperArm.R | ±0.185, 1.455, 0 |
| Forearm.L / Forearm.R | ±0.185, 1.175, 0 |
| Hand.L / Hand.R | ±0.185, 0.92, 0 |
| Thigh.L / Thigh.R | ±0.09, 0.87, 0 |
| Shin.L / Shin.R | ±0.09, 0.45, 0 |
| Foot.L / Foot.R | ±0.09, 0.05, 0 |

Check the whole body with `--match --project NAME --character --skip hud`, then use a third-person
camera with `--walk` and inspect the support foot in consecutive frames. Check the first-person
grip with an equipped pistol. Fire a projectile and check the kick on the shooter and another
client. To check fallback, rename one joint in a test copy and restart the match.

### Bullet impacts

In a 3D match, equip a weapon whose **Shoot projectile** node uses the bullet look.
Fire at a wall, a stair edge and the floor. Walk past each mark and check that it stays
on the surface and ends at its edge. Try a model at a different yaw and scale, or place
a visual model just in front of a collision-only shape. Only opaque, fixed geometry near
a confirmed hit receives a mark. On a rotating assembly, check the stationary housing.
A hit on a player, a shot into the sky and a fireball should leave no mark.

A second client already in the match should see the same new marks. In test runs the
log reports the count under `Bullet holes`. Repeated shots at the same spot renew one
mark. Loading a new map clears them. Checks for the packet format, triangle tests,
terrain and mark limit run without a GPU.

```sh
cmake --build build/linux-Release --target test_bullet_holes
build/linux-Release/test_bullet_holes
```

### Checking humanoid motion

The client poses these joints procedurally. It uses the displayed position and heading, with
the movement speed as a limit. The feet follow the supporting surface independently within
one step of the root. A foot in contact holds its place until toe-off or the limit of its
reach. The contact also triggers its sound. Jumps use vertical velocity to choose between
tucking and reaching for the ground. A shot raises the arms over the current stride.
None of these poses moves the collision body or changes the direction of a shot.

These commands run the CPU checks in a Linux Release build without starting a game or loading a project.

```sh
cmake --build build/linux-Release --target test_humanoid
build/linux-Release/test_humanoid
```

In the game, use a project with an equipped pistol. Record a side view with
`--hold w,shift --frames 100 --screenshot-from 15 --screenshot /tmp/run.bmp`.
Use an open stretch of level ground, then try stairs. Repeat with `--hold d` and
`--hold s`. Check the first-person grip and the other player's view during a jump and a
shot. On landing, listen for a single impact as the knees bend. The upper body should
recover while the feet continue their stride.

### Surface lighting on imported models

Set a Blender material's custom string property `b3dSurface` to `skin` or `hair` and export
with **Custom Properties** enabled. The GLB material's `extras.b3dSurface` selects the corresponding
character lighting, including warm light at the skin's shadow boundary. Base colour, normal and
ORM maps still apply. Unlit materials ignore the setting. Omitted or unknown values keep standard
model lighting. Inspect the exported GLB in a match as Blender uses its own lighting model.

For directional highlights on hair, unwrap each lock with increasing U from root to tip
and export glTF tangents. Rotate a point light around the model and check that the highlights
follow the locks. The sun uses the same strand direction. Without tangents the material
keeps the ordinary hair gloss. This setting does not change opacity, geometry or animation.

### Translucent parts of imported models

Use glTF `alphaMode: BLEND` for thin panes. The base color factor's alpha multiplies the
base color texture's alpha. Opaque parts ignore both. The renderer sorts blended parts by
the depth of their centers for each view. Use distinct materials for separate layers in a
model because triangles sharing a material are drawn together. Intersecting surfaces can
show ordering artifacts. These panes receive lighting but cast no shadows. The renderer
does not simulate refraction or support alpha cutouts (`MASK`) on imported meshes.

Generate the golem above with `python3 tools/test_model.py golem.glb --glass` and inspect
it from the front. Both eyes must be visible, one through blue glass, even though glass is
the first material in the file. Check with shadows off, shadow maps and ray tracing, then
view it from the back to verify that the opaque head hides the pane.

**A scene as a level of a project** (a template of the project names it, docs/architecture.md "Scenes as plans"): 
`--project P --match --try-scene "NAME"` starts the project with that scene, as "Play" does in the editor (the server knows the
option too); the rules see it with `scene.is_tried`. In the editor: `open NAME`, `place marker X Y TEMPLATE`, then `play`.
