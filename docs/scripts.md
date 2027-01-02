# Scripts: the rules of a match and the screen as text

The rules and the screen of a project are runes: graphs put together in the editor. A part of them can be a **script** instead, a
text file in [Luau](https://luau.org), the small typed Lua made by Roblox. A part is one or the other, never a mixture.
Both hear the same events, have the same kinds of variables and call the same functions of the engine, and one project
can have both. The engine side is described in [architecture.md](architecture.md) (src/logic) and `src/logic/Script.h`.

A script is a file `runes/FOLDER/NAME.luau` of the project. It shares its name space with the runes: `Rules/Score` is
either `Rules/Score.rune` or `Rules/Score.luau`; with both files the project does not load and says so. Everything that
names a logic rune by its path can name a script: `rune "Rules/Score"` in project.txt (runs in every match), the rune
of a map, the rune of an object, the property "behavior" of an enemy template. In the editor a script is
made with a right click in the tab Project ("Script (rules as text)"); its tab has the text with the mistakes marked at
their lines and a list of all events and functions. Characters and cameras are runes only, so far. The rules run on
the server and the clients never get them; what [draws the screen](#the-screen) runs on every client.

```lua
-- Ten goblins win the round
var "Kills" { value = 0, saved = true, show = true }
var "Best"  { size = 64, kept = true }
local goal = 10

local function win(player)
    match.announce_player("{name} has won after {} seconds", player, match.time())
    match.set_phase("Break", 20)
end

on("match_start", function()
    match.set_phase("Fight", -1)
    flow.start_timer("Wave", 15, true)
end)

on("timer", { name = "Wave" }, function()
    enemy.start_wave("Goblin", 3 + player.count())
end)

on("enemy_defeated", { template = "Goblin" }, function(enemy, player)
    Kills += 1
    Best[player + 1] = math.max(Best[player + 1], Kills)
    if Kills == goal then win(player) end
end)
```

## Variables

`var "NAME"` declares a variable at the top of the script. Below it is a plain global: `Kills += 1`. The options:

| Option | Meaning |
| --- | --- |
| `value` | start value (without: 0). Its kind is the kind of the variable |
| `type` | `"number"`, `"bool"`, `"text"`, `"player"`, `"enemy"`, `"place"`, `"vector"` - only needed if `value` does not say it |
| `size` | number of entries (up to 1024): a list |
| `values` | start values of the entries one by one, the rest have `value`; without `size` the list is that long |
| `saved` | saved with the match |
| `kept` | kept for the next worlds of the project |
| `show` | the players' screen runes can read it ("Value of the match") |

- **Only declared variables are saved, shown, or reachable from outside** (server API `variable`). A `local` at the top of
  the script lasts between events, but it is gone when the match begins anew **or is loaded from a save**. Constants and
  things that can be computed again belong into locals, everything the match must remember into a `var`.
- A variable never changes its kind. `saved`, `kept` and `show` work for numbers and true/false.
- A list counts from 1. As in runes, an entry outside of it reads 0 and writing it does nothing. `#Best` is its size,
  `for i, value in Best do` walks over it. Set its entries, not the list.
- A player is a number, -1 = nobody. An enemy is a number, 0 = none. In Lua both count as true: write `if who >= 0`.
- A name that is neither declared nor known is an error with its line when the project loads, not a silent `nil`.

## Events

`on("EVENT", function(...) end)` or, for certain ones only, `on("EVENT", { filter = value }, function(...) end)`. The name
is the key of the event node without `event.`, the values are its outputs in their order, the filters its inputs.
Several rules for the same event run in the order they are written. `on` stands at the top of the script, not inside
an event.

## Functions of the engine

Every node that does or asks something is a function named by its key: "Play sound" is `sound.play(...)`. The values are
its inputs in their order; those left out (or `nil`) have the default of the node. Its outputs are the results:

```lua
local place = player.place(who)              -- a vector
local enemy, distance = enemy.nearest(place) -- several results
```

`build/Release/test_script --functions` (target `test_script`) lists all events and functions of this version with
their values, those for the screen below `--!screen`; in the sources they stand in `src/logic/LogicNodes.cpp`.

- Names of templates, phases, items and settings are strings: `match.phase() == "Fight"`. A name the project does not
  have is an error; written as a fixed text already when the project loads. No item is `nil`.
- What a template of the project says (e.g. a type "weapon" of its own): `template.property("Drill", "damage")` is a number,
  `template.text("Drill", "launch" .. n)` a text or the file of an image, without a property the name.
  `template.link("Truck", "gun")` is the other template that field names (`nil`: none). `template.number("weapon", 2)` is
  the second weapon (`nil` beyond the last), `template.count("weapon")` how many there are, `template.place("Drill")` its place. These texts work in every function. Unlike the other functions these may stand at the top of a script.
- Another scene of the project as a plan of a level: `match.load_ground("Harbour")` puts its painted ground into the match, 
  `scene.count("Harbour", "Barrel")` counts the things of a template (or type, or name) that stand on it, and
  `local found, at, width, height, left = scene.object("Harbour", "Barrel", 1)` is the first one: `at.x`, `at.y` its foot in m.
  `scene.ground("Harbour")` gives the size of its ground, `scene.is_tried("Harbour")` whether the editor plays just this scene.
  What stands there are templates of a type with "Stands on maps"; the game shows what the rules make of them. A screen script may
  read the 2D scenes a template of the project names with `scene.count`, `scene.object` and `scene.ground` too, and
  `screen.scene_model{ scene = "Harbour", ... }` draws the ground of one as a small body (a map of the levels).
- **Values of templates can change while the match runs** (changed in the editor that plays it, or by the server API `template`). A
  function that reads a value when it needs it has the new one at once - rules, screen, camera and character, for every player. What a
  script has read before stays: a `local` at the top, a number worked out from one, the health of an enemy that is there already.
  The top of a script runs again when the match begins anew. A script that keeps copies can take them again in an event -
  `on("templates_changed", function() ... end)` in the rules, `on("screen.templates_changed", ...)` in the screen (nothing can be drawn in it):

  ```lua
  local damage
  local function read() damage = template.property("Drill", "damage") end
  read()
  on("templates_changed", read)
  ```
- **Texts given to the engine must be written in the script or come from a template**: `sound.play("a" .. n)` is an error, because
  the texts of a match have fixed numbers. Numbers and names go into a text with the marks of the node (`"{} points"`).
- Places and vectors are the vectors of Luau: `vector.create(x, y, z)`, metres, y is up. A place ignores y and comes back
  with y = 0. Their parts have the accuracy of a `float`.
- Angles of engine functions are degrees (0 = north, clockwise); those of `math.sin` are radians, as in Lua.
- Arithmetic is that of Luau. From the computing nodes come `math.approach`, `math.animation`, `math.noise(x, seed)` (in place of that of Luau), `place.distance`,
  `place.offset`, `vector.offset`, `vector.direction` and `vector.angles`.
- `for who in players() do` walks over all players.
- `math.random()` (0..1), `math.random(n)`, `math.random(a, b)` as in Lua, from the random numbers of the match.
- Land with a curved edge: `match.outline_point(x, y, corner)` for every point of a closed line, then
  `match.fill_outline(true, roughness, seed)` fills it (`false` cuts it out). The line swings through its points; one with `corner` = true
  stays pointed. `match.stamp_ground` does an ellipse, `match.clear_crumbs(area)` takes away small loose pieces.
- **Masonry**: a skin gives ground another look, `match.outline_point` ... then `match.skin_outline(1, seed)` (1 to 7, 0 = rock again).
  It takes what is solid at that moment, so fill first, cut the rooms, then give the skin; outline a floor as you filled it, because its
  boards follow the edges. A wall behind the rooms is `match.back_outline(true, skin, roughness, seed)`, windows in it
  `match.back_outline(false)`, a hole `match.carve_back(x, y, radius)` beside `match.carve_ground` where a shot goes off in a room;
  `match.back_probe(x, y)` (and `screen.back_probe`) asks for it. It is never solid. What is dug shows torn stones and rubble, what
  `match.fill_outline(false)` cuts out has clean edges: doors, stairs, shafts. Skins are saved, sent, kept and fall with pieces
  like the ground itself. The screen says what they look like, in every picture before `screen.ground_relief`:

  ```lua
  screen.ground_skin({ skin = 1, pattern = "courses", block_width = 1.5, block_height = .7, rock = 0x9a8f7c, rock_low = 0x6f675c })
  screen.ground_skin({ skin = 2, pattern = "planks", block_width = 1.3, block_height = .3, rock = 0x8a5f38, rock_low = 0x5c3d24 })
  screen.ground_skin({ skin = 3, pattern = "panels", block_width = 2.8, block_height = 2, rock = 0x7d9aa0, rock_low = 0x4f6b75, rim = 0xa8603a })
  screen.ground_skin({ skin = 4, pattern = "grating", block_width = 1.3, block_height = .17, rock = 0x7c8b90, rock_low = 0x4f5d64, rim = 0xa8693a })
  screen.ground_skin({ skin = 5, pattern = "studs", block_width = 2.4, block_height = 1.1, rock = 0xa9473a, rock_low = 0x8f3c38, groove = 0x3a1414,
      rim = 0xb56a3a, roughness = .1, cover_share = 0, blades = 0, leaves = 0 })
  screen.light({ x = 46, y = 21, radius = 7, strength = 1.5, color = "ffa04c" }) -- its light ends at walls and floors
  screen.light({ x = 40, y = 24, along_x = 8, radius = 3.5, strength = 2, color = "ff3090" }) -- a tube from x 40 to 48
  screen.ground_relief({ back_distance = 2.6, back_shade = .7, inside_light = 0x6E5E50, back_dim = .8, ... })
  -- (back_dim: the back of floors and the wall behind get darker, so what one stands on, in the plane, is what is bright)
  ```

  Patterns: `courses`, `planks`, `tiles`, `plaster` (with `roughness` 0 nothing has come off it: cast concrete), `rock`, and for what is built of metal:
  - `panels`: painted plates of uneven size with soft seams, some with rivets, slots, waves or a raised middle. `block_width` and
    `block_height` are those of an average plate (2 to 3 m), `roughness` how uneven their sizes are, how dented and worn they are, `variety` how
    much their colors differ, `edges` how bright bare steel shows at worn edges, `rim` paints a band under what one walks on. With a plate
    below 0.8 m they are tiles instead: no rivets, nearly all alike with `roughness` .1, and rubble behind them.
  - `grating`: a catwalk. A floor shows two rails (the upper one in the color `rim`) with struts between them every `block_width` metres and
    dark behind bars every `block_height` metres; what is higher than wide is a mast; as a wall behind it is a calm fence of bars.
  - `casing`: a pipe or hose, round, with a rib every `block_height` metres and a clamp (in the color `rim`) every `block_width` metres. What is
    wider than 2.5 m gets upright ribs, like cladding.

  Where plates are torn open they bend outward with bright edges or are missing, and one sees wool between ribs of steel instead of rubble.
  All fade to their mean color from afar, and none of them costs more than `courses`.

  What somebody made by hand or in a factory (give these `cover_share`, `blades` and `leaves` 0; `roughness` also says how stained they are,
  below .2 they are clean; the light of a sunny day makes colors a good deal brighter than their numbers):
  - `cardboard`: smooth brown board, in pieces of about `block_width` x `block_height` (4 x 3 m) with folds and a printed arrow here and there,
    some seams taped over (the tape in the color `rim`, without one a paler brown). A wound tears off the upper sheet, so the waves of the
    core show; cut through it is sheet, waves, sheet.
  - `paper`: coloured sheets one before the other like the hills of a paper theatre, each lower one throws a soft shadow on the next.
    `block_width` is the length of their waves (7 to 12 m), `block_height` the distance from edge to edge (1 to 2 m); they take tones between
    `rock` and `rock_low`, every third or so is `rim`. Torn paper is white, sheet after sheet.
  - `studs`: bricks of plastic in rows of `block_height` (.8 to 1.5 m), about `block_width` long, in the colors `rock`, `rock_low` and `rim` (give it
    neighbours: with `variety` 0 they are all one). From stud to stud it is `block_height` / 1.2. Wherever the top is level and free the body
    carries real studs (nobody bumps into them); the wall behind is a plate full of them. Ground looks best with a height of whole rows: y a
    multiple of `block_height`. Around a wound whole bricks are missing, one looks into the hollow ones behind.
  - `blocks`: blocks or boards of wood, each painted in one of the three colors, the grain under the paint, edges worn with `roughness`. 3 x .9 m are
    blocks, 5 x .35 m boards. Broken: raw wood.
  - `board`: fields of `block_width` x `block_height` in `rock` and `rock_low`, each begins at a multiple of its size from 0, 0, so begin the ground there too.
    A frame in the color `rim` runs along its edge. `roughness` .2 and more is inlaid wood, below .1 printed card. As a wall behind it is paler.
  - `felt`: soft pieces of about `block_width` x `block_height` sewn together, a hem along the edge, thread in the color `rim`; white wool comes out of wounds.
  - `glazing`: the front of a high-rise with a band of windows in every floor: `block_width` is a window (1.2 to 2.4 m), `block_height` a floor (3 to 4 m,
    they begin at multiples of it from y = 0), `groove` the color of the dark glass. By night some rooms are lit, warm (in the color `rim`) or cool, more
    of them with `variety`; they shine themselves, but light nothing around: put a `screen.light` there. Nothing blinks. Broken: dark rooms,
    slabs of concrete, steel and pipes.

  A ground with one of these gets a variant of the shader of its own, all others pay nothing for them.
- Rock that collapses: `match.anchor_point(x, y, radius)` for every place that holds the ground (up to 256; without any only its foot
  does), then `local pieces, pixels = match.loosen_ground(depth, area)`. What hangs together neither with the lowest `depth` metres
  nor with such a place comes out of the ground: smaller than `area` m² it is gone, larger it is a loose piece with a number from 1
  to 24. The rules move the pieces, in every tick a little, and say when one is ground again (or gone):

  ```lua
  for n = 1, 24 do
      if match.ground_piece(n) then           -- found, x, y, left, right, bottom, top, area
          speed[n] += 20 / 60
          local _, _, blocked = match.move_ground_piece(n, 0, -speed[n] / 60)
          if blocked then speed[n] = 0; match.set_ground_piece(n, true) end
      end
  end
  ```

  Nothing solid lets a piece through, neither the ground nor another piece; players and shots do not notice it by themselves:
  `match.piece_contact(n, x, y, radius)` and `match.piece_probe(n, x, y, depth)` tell the rules. The pieces are part of the match
  (saved, kept by `match.keep_moment`, gone after `match.reset_ground`), and every player sees them without a word of the screen;
  `screen.ground_piece(n)` says where. They glide between two places the rules moved them to, about one move behind the rules, so ten
  moves a second are enough. `screen.sway_ground_piece(n, angle, right, up)` in every picture tilts one or lets it tremble (only in
  depth); end that before it becomes ground again. Looking for loose ground takes a few milliseconds on the largest ground, so ask after something
  was dug and not in every tick.
- `match.reset_ground()` empties it again: the ground is as the map has it. `match.reset_ground(144)` also makes it 144 m high (from
  its lower edge, above the map is air to build in), until it is reset with another height; without one it is as high as the map.
  Ask for the height a match needs and no more: it costs memory, network and time when a player joins. `local left, bottom,
  width, height = match.ground_size()` says how large it is now, `screen.ground_size()` the same for the screen.
- `match.keep_moment(1)` remembers the match under a place from 1 to 4: the ground of pixels, all variables with `saved` and the
  random numbers. `match.show_moment(1)` brings it back, so the rules can play a scene once more and it ends as it did;
  `match.leave_moment()` returns to the present, which waits meanwhile and is also what gets saved. A variable without
  `saved` and a local stay as they are: what runs the replay belongs there, what decides a scene must be saved.
- **Saving by hand**: `match.save_copy()` keeps the running world as it is now as a saved world of its own beside the one that goes
  on by itself, and says whether it worked. In the list of the title `screen.save(place)` tells such a copy by its third value.
  Going on with one plays a new world made from it, so the copy stays as it was saved. Only for a game at this computer.
- **A ground a player has built**: `match.keep_ground(5)` keeps the ground of pixels as it is now - dug, filled, with its pictures -
  under a place from 1 to 64 for every later match of the project on this computer (that of the server), `match.show_ground(5)`
  puts it into a match again, `match.has_ground(5)` says whether there is one that fits the map, `match.forget_ground(5)` empties the
  place. Places 0 to -15 live only in memory: keep one before each step to undo them. Shown, it is a change like a crater - every player gets it,
  the match is saved with it. `local removed, frame = match.remove_picture(x, y)` takes the topmost picture of `match.stamp_picture`
  at a point out again, as if it had never been there.
- `print(...)` writes into the log of the server (at most 20 lines per event and 1000 per match).

- A function takes its values in their order or, better to read when it has many, **by name in one table**:
  `sound.play({ sound = "Horn", loudness = .5 })`. The names are the keys of the inputs; a wrong one is an error.
  Only the functions `template.*` have no such form.

## The screen

A script whose first line is `--!screen` draws the screen in place of a screen rune: the HUD of a match, its menu and
the title. The first line `--!screen pointer` also gives the player a mouse pointer. A screen that measures the
window (`screen.size`) and scales what it draws itself says `fits` there too: then the options do not offer "Interface
size", which would change nothing. In the editor: right click in the
tab Project, "Script (screen as text)", then "Is the screen of the project" in its tab (project.txt: `screen "Hud"`).

```lua
--!screen pointer
local MINT = "a4f5d3"
local open = false

local function press(label, y)                    -- a building block of your own
    local hovered, pressed, focused = screen.button({ text = label, y = y, width = 200, height = 40 })
    return pressed
end

on("screen.frame", function(delta, time)
    screen.text({ text = "{} points", number = screen.value("Points"), y = 20, anchor = 2, color = MINT })
    if press("Bag", 60) then open = not open end
    if open then
        screen.grid({ count = 12, columns = 4, cell_width = 60, cell_height = 60, gap = 6 }, function(number, width, height)
            screen.box({ width = width, height = height, radius = 8, opacity = .6 })
            screen.text({ text = "{}", number = number, anchor = 5 })
        end)
    end
end)
```

- It runs anew for **every picture** on the computer of each player, who gets its source with the project. It cannot change the
  match: it reads what the rules show (`screen.value("Points")`, of a list `screen.entry("Best", 3)`) and sends clicks, which the rules hear as
  "Button of the screen pressed". Its own variables and locals live as long as the screen and are never saved.
- Its events are `screen.frame`, `screen.menu`, `screen.title`, `screen.loading`, `screen.signal` and `screen.character`; its functions are
  those of the screen nodes. `call`, `use`, `export` and `trigger` work as among the rules, with screen runes too.
- `screen.area`, `screen.strip` and `screen.grid` take a function as their last value, which draws inside, once per cell; it
  gets the number of the cell and its width and height (an area only the size).
- A button is recognized by the lines that call it, its name and its number. In a loop give each one another `number`.
- Texts and images must be written in the script or come from a template, as everywhere; names of buttons and text
  fields must be written in it. All texts written in it are
  offered for translation in the editor.
- **Keys are pictures**: `{key Jump}` in a text draws the key or button the player has for the action Jump of their character (or a
  command of the game), `{key_1}` to `{key_3}` those of the values key 1 to key 3, `{button space}` a certain key and
  `{button esc pad-b}` of two the one of what the player uses right now. They have the size and the color of the text.
- `screen.no_pause()` in every picture: Alt+Tab opens no menu and pauses nothing, and the mouse works at once afterwards.
- `local loading, share = screen.ground_loading()`: the ground of the map is still on its way, or another one takes its place and
  its rock and plants are being built; share goes from 0 to 1, for a bar. A crater does not count.
- `screen.gamepad()` says first whether the player uses a gamepad, `screen.pointer_position()` last (`mouse`) whether the mouse
  is in use. From the first use of a gamepad until the mouse is really moved the game hides the cursor of the system.
- `local percent, charging = screen.gamepad_battery()`: the battery of the gamepad, -1 while it is not known. Coarse steps: warn at 15, not at 10.
- Several people at one computer, each with a gamepad: `local connected, which, touched, percent, charging = screen.gamepad_number(n)`
  (1 to 8, 0 = the one in use; a gamepad keeps its number). In every picture of a turn `screen.use_gamepad(n)` lets only that one
  count, `screen.ignore_gamepad(n)` leaves one out; without them all count. `screen.gamepad_light(n, "3366cc")` colors its lamp (the color as on the screen; only lamps that have colors). In a
  menu of the game everybody's count.
- A memory of the player's own computer: `screen.remember("Seen", 3, 1)` writes a number that stays beyond the match, for host and
  guest alike and also on the title, `screen.remembered("Seen", 3)` reads it (0: nothing); `{remembered_letters NAME COUNT}` writes
  entries as letters. The rules never see it. `local year, month, day, hour, minute = screen.date()` is the clock of the computer.
- Small films: `local shown = screen.film({ film = "Ball", width = 480, time = seconds })` shows `films/Ball.mjpg` of the project, JPEG
  pictures one after the other (up to 960 x 540, 12 a second unless `rate` says otherwise), one film at a time. The server sends none.
- An event of a screen has a tenth of a second at most. One drawing costs about a quarter of a microsecond, more with values by
  name (0.4) than in their order (0.15).

## Runes and scripts together

A script offers a function to runes:

```lua
export("AddPoints", "who: player, points -> total", function(who, points)
    Score += points
    return Score
end)
```

The text in the middle says what it takes and gives back, as for custom events: names, with a kind behind a colon if it
is not a number (number, bool, text, player, enemy, place, vector). In a rune the node "Call a function of a script"
(`flow.call_script`, text `"Rules/Score#AddPoints"`) has these values as pins. The function works on the script that
runs in the match, so the script must be one of the runes of the match or belong to the rune that calls; that of a single object
cannot be called.

The other way `call("PATH", { input = value })` runs a rune as "Run a rune" does and returns its outputs in the order they
stand in the rune. The path must be written as a fixed text. A list is a table. The rune becomes a part of the script, with
its variables; its exits lead nowhere.

## Several parts, one set of rules

Large rules are split into parts that share their variables and events. A rune lists its parts under "Uses the runes" - scripts
stand in that list too - and a script says at its top what belongs to it:

```lua
use "Battle"                          -- a rune: its variables and custom events are known here
local Common = use "Battle/Common"    -- a script: what it returns at its end, usually a table of helpers

export("Fire", function()             -- runes reach it with "Trigger custom event"
    if not Common.owned(Weapon) then return end
    Status = 1                        -- a variable of the rune
    local left = trigger("Spend", 1)  -- a custom event of a rune, or an export of any script of these rules
end)
```

- All of them are **one program**: whichever part the project names, everything it uses (and what that uses) runs with it, each
  part once. Parts may use each other; only a script that needs another one *while it begins* must not be needed by that one.
- The variables of a rune are known without `var`; an unknown name is still an error. `var "Name"` without options may repeat
  one; what it is (saved, shown, its start) only the rune says. They can be read in events, not at the top of a script. Names with spaces or like a function of the engine stay
  among the runes. Another `var` in the scripts must have a name of its own.
- `trigger("NAME", values ...)` runs a custom event of the runes and returns what it gives back; values left out are 0, nobody or an
  empty text. All events of that name run. It calls an `export` just as well (values left out are `nil` there), and a rune reaches
  an export with "Trigger custom event" or "Call a function of a script". A name belongs to runes or to a script, not both.
- An event with values must not be triggered again while it still runs (from an export it called): both would share its values.
- Names in `use`, `export` and `call` must be written as fixed texts, because they are read without running the script.
- Rules and screen are two programs. A script whose first line is `--!shared` may be used by both: a table of numbers, helpers
  that only calculate. Each side has a copy of its own, and it can call only what both sides know (`template.*`, `math.*`).
- Shared helpers that need no game (`Common.owned`) belong into the returned table, what runes call into an `export`.

## Writing in the editor

- **Suggestions** open while typing (or with Ctrl+Space): functions of the engine with their values, events, variables, local
  names, what another script returns (`Common.`), and inside a text what belongs there - images, sounds, templates, scripts,
  events. Tab or Enter takes one, Esc closes the list. Above a call its values are named, at the right stands what the name
  at the caret is: the comment above a function (or behind a value) is its help.
- **Finding**: F12 or Ctrl+click goes to where a name was made, in another script too, Alt+Left back; Shift+F12 lists
  every use. Ctrl+Shift+O: functions of the script, Ctrl+T: of all, Ctrl+P: open a script, Ctrl+G: to a line,
  Ctrl+F, F3 and Ctrl+H: find and replace here. A right click lists them.
- **Finding in the whole project**: Ctrl+Shift+F, in every tab, finds a text in scripts, runes, values of templates and types.
  A click leads there, F4 and Shift+F4 go on; "Replace" changes scripts and texts of templates, Ctrl+Z takes it back at once.
- **All scripts** stand left of the text in their folders, red ones have mistakes. A right click opens, renames or
  deletes one. "Play" opens the line that keeps a match from starting.
- **Lines**: Ctrl+# (or Ctrl+/) comment, Alt+Up/Down move, Ctrl+D or Shift+Alt+Up/Down double, Ctrl+Shift+K delete, Tab and Shift+Tab
  indent; Enter keeps the indent and closes a block with `end`.
- **Mistakes while playing**: when a script fails in a match played in the editor (or runs too long), a strip names file and
  line; a click opens it there. All of them stand below the script.
- **Changing the screen while playing**: saving (Ctrl+S) puts changed screen scripts into the running match (played in the
  editor, not in a window of its own). What the rules have told stays, variables of the screen begin anew; images and
  button names that are new come with the next start - as do changed rules. Values of templates act without saving (above).

## Errors and limits

- Mistakes in the source keep the script from running; the server log names script and line (the editor names the script if it is another part), the players are told that
  a rune has errors. The rest of the project runs.
- An error while an event runs ends that event only: what it did before stays done. The first one is logged and the
  players are told once.
- An event has 150,000 steps (rounds of a loop, calls and returns), the same on every machine, and may compute for
  2.5 seconds at most, a screen for 0.25 (waiting for a busy machine does not count). A script has 32 MB. `pcall` catches errors, but not the end of the steps.
- `string.find`, `match`, `gmatch`, `gsub` and `split` take texts of 64 KB and patterns of 256 bytes at most.
- There is `table`, `string`, `math`, `bit32`, `buffer`, `vector`, `utf8` and the basic functions of Luau. There are no files,
  no `os`, `io`, `debug`, `require`, `coroutine`, `getfenv` or `loadstring`: a script of a project from someone else can
  do no more than its runes.
- A rule costs a few microseconds. Reading a variable is a call into the engine: in long loops keep a value that is
  needed several times in a local.

## Where the time goes

A screen rune runs anew for every picture, so it pays to know what it costs. With the variable
`B3D_SCRIPT_PROFILE=N` in the environment, game and server tell at their end, per script program, what its runs after the
first N (of the handler that runs most often: pictures, ticks) cost on average: the time and the steps (loop rounds,
calls, returns) of each function of the script without what it calls, the time and number of the calls of each function
of the engine, and what the script allocates. A function is named by its script and the line of its head. The times are
comparable with each other, not with a run without the variable: looking costs time itself. `B3D_SCRIPT_TIME=N` tells
only what a run costs as a whole and what it allocates, and costs next to nothing.

    B3D_SCRIPT_PROFILE=300 build/linux-Release/best3dgame --project P --alone --frames 900 ...
