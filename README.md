# best3dgame

First-person game through a grassland with forest and pond – alone or in multiplayer via a dedicated server. Trees can
be felled with the axe, the wood lands in the bag, equipment is put on in the character view.

Own engine in C++20 with **Vulkan 1.3** (dynamic rendering, synchronization2); sun shadows via **ray tracing** (ray
queries, if the GPU can do it) or **shadow maps**. Runs under **Windows** and **Linux** (X11 and Wayland).

The interface of game and editor is available in English and German: at the first start it follows the language of
the system, afterwards the one chosen under **Optionen → Anzeige → Sprache** (Options → Display → Language; in the
editor the options in the menu of the title bar). Further languages are one text file each: copy
`lang/de.txt` next to the program to e.g. `lang/fr.txt`, translate the right side of every line and set the name in
the line `language "..."` – it then appears in the options. This README names the menu entries as they appear in
German.

## Building

### Linux

Packages (Arch/CachyOS):

```sh
sudo pacman -S --needed base-devel cmake ninja vulkan-headers vulkan-icd-loader shaderc sdl3 freetype2 fontconfig
# optional for debug builds with validation:
sudo pacman -S --needed vulkan-validation-layers
```

Debian/Ubuntu: `build-essential cmake ninja-build libvulkan-dev glslc libsdl3-dev libfreetype-dev libfontconfig-dev`

```sh
./build.sh            # Release -> build/linux-Release/
./build.sh Debug      # Debug   -> build/linux-Debug/
```

### Windows

Requirements: Visual Studio 2022 (C++ workload, contains CMake and Ninja) and the
[Vulkan SDK](https://vulkan.lunarg.com/).

```bat
build.bat             :: Release -> build\Release\
build.bat Debug       :: Debug   -> build\Debug\
```

The shaders are compiled with `glslc` while building and compiled directly into the program – there are no files that
have to lie next to the executable.

## Playing

```sh
./build/linux-Release/best3dgame          # Windows: build\Release\best3dgame.exe
```

The main menu has on the left the entries **Einzelspieler** (single player: choose or create a world),
**Mehrspieler** (multiplayer: enter a server address and **Verbinden**, or **Spiel hosten ...**), **Charakter** (name
and race), **Optionen** (anti-aliasing, shadows, water reflection, clouds, light shafts, volume), **Modelle** (model
viewer: figures of every race with animations and equipment, tree species, camp banner, forest creature, nexus;
dragging the mouse rotates) and **Beenden** (quit).

### Worlds

**Einzelspieler** shows your worlds (the one played last at the top); each is its own save state with felled trees,
time of day and your figure (position, equipment, bag). It saves every minute and when leaving.
**Neue Welt ...** creates one: name, seed (empty = random landscape, same seed and same settings = same world) and

| Setting (in the game)  | Levels                                                   |
|------------------------|----------------------------------------------------------|
| Mountains (Berge)      | hill country, low mountains, **mountains**, high mountains |
| Mountains in the valley (Berge im Tal) | **none**, hills, single mountains, many mountains (massifs with side peaks) |
| Lakes (Seen)           | **none**, few, some, many (one large up to ~450 m, the others mixed; the pond at the start always stays) |
| Rivers (Flüsse)        | **none**, brooks, brooks and rivers ("Bäche, Flüsse"), plus a large stream ("Mit Strom") (from the valley edge into lakes, other rivers or across the valley) |
| Forest (Wald)          | sparse, **normal**, dense, primeval forest (costs some performance) |
| Weather (Wetter)       | **changeable**, mostly sunny, mostly overcast, stormy    |
| Day / night (Tag / Nacht) | 5 min to 12 h in 5 min steps (slider); **15** min day, **5** min night |

Bold is the default (that is what every world looked like before these settings); "Neue Welt" suggests few lakes and
brooks. Settings only apply when creating. In deep water you swim (half speed, faster with Shift at the cost of
stamina, no jumping); at flat shores you wade out, steep banks are too steep just like on land.
The same worlds are listed under **Mehrspieler → Spiel hosten ...** – so a single-player world can be continued with
friends, your save state in it stays the same.

### Defense

When creating a world, you choose the **Projekt** it plays – the included project **Verteidigung** (defense, concept: [docs/CONCEPT.md](docs/CONCEPT.md)) is the
default: all players defend a **nexus** (100 health) together against waves of **forest creatures** (Waldwesen).
On top of that come the settings the chosen project defines for its worlds – other projects have others, or none
(in the editor: page *Projekt*, "Einstellungen einer Welt"):

| Setting of *Verteidigung*   | Options                                        |
|-----------------------------|------------------------------------------------|
| Runden                      | 5, **10**, 15, 20                              |
| Schwierigkeit               | Leicht, **Normal**, Schwer, Sehr schwer        |
| Vorbereitung                | 2, **3**, 4, 5 min between the rounds          |
| Gebiet                      | Klein (150 m), **Mittel** (250 m), Groß (400 m), Riesig (600 m): radius of the player area around the center – an invisible border. A project says how large its area is: a fixed radius or, as here, one of its settings |

You start without equipment. With **E** you pick up branches (wood) and loose stones; from them the first tools are
made in the character window (**C**, "Herstellen" on the left): **stone axe** (3 wood, 2 stone – fells trees) and
**stone pickaxe** (3 wood, 3 stone – mines rocks and rust-red **ore veins**, several blows per spot), plus torches. Iron
tools, armor and the battle axe are made at a workbench (iron ore, partly gold). What has been mined grows back after a
few minutes.

**G** switches the **building mode**: what you build snaps onto a 2 m grid, a preview shows green (works) or red
(does not work – the reason stands at the bottom). **Tab** chooses what to build, **R** rotates, left click builds,
right click tears down (not during the attack, half the cost back). What there is to build are **templates of the
project** (see the editor below) – in *Verteidigung* these:

| Template    | Cost            | Health      | Effect                                     |
|-------------|-----------------|-------------|--------------------------------------------|
| Holzwand    | 4 wood          | 150         | holds them up                              |
| Steinwand   | 6 stone         | 400         | holds them up for a long time              |
| Tür         | 4 wood          | 120         | players go through, enemies do not         |
| Holzboden   | 2 wood          | –           | floor for the camp                         |
| Palisade    | 3 wood          | 100         | sharpened stakes on a field                |
| Werkbank    | 6 wood, 3 stone | 200         | iron tools, armor (at most four)           |
| Bett        | –               | –           | one per player: you start there, lying in it (E) heals |

Before the first round there is time without a limit. Everyone places their **bed** with **B** (2 m in front of them;
pressing again moves it) – there you begin every round and wake up after death. **N** moves the nexus 3 m in
front of your own figure, that only works before the first round and only once. **V** votes "ready"
– when everyone is ready, the attack begins (later also when the preparation runs out). The forest creatures come from
a village behind the border, attack players near them and otherwise march to the nexus – around walls if there is a
way; if the nexus is walled in, they fight their way through the weakest spot. No blow goes through walls, neither
theirs nor the players'. A round ends when all are defeated or after 10 minutes (the remaining ones disappear);
afterwards everyone is healed. Every round brings more enemies with more health and damage, and they get faster
(leisurely at first). Defeated forest creatures drop gold. Whoever falls gets up again at their bed after 10 s. If the
nexus survives all rounds, the match is won; if it falls, it is lost. At the top center stand round, phase, time,
enemies or the vote and the health of the nexus. In single player a world with a match runs via a server inside the game
(like "Spiel hosten", only for you).

### Sound

All sounds (axe, falling trees, combat, footsteps, wind, birds, pond, menu) are generated procedurally at startup –
there are no sound files. Whoever wants their own recordings puts WAV files (PCM or float, mono or stereo) into a
folder `sounds/` next to the program; a file replaces the variant of the same name, e.g. `axe_wood_1.wav` to
`axe_wood_4.wav`, `step_1.wav` … `step_6.wav` or `wind.wav` (`storm.wav`, `leaves_rustle.wav` for strong wind and
leaves). The names are in `src/audio/SoundBank.cpp`. Windows outputs the sound via WASAPI, Linux via SDL3
(PipeWire/PulseAudio).

The ground textures lie in `textures/terrain/` next to the program (photo scans from [ambientCG](https://ambientcg.com),
CC0, list in `assets/terrain/SOURCES.txt`). Own images with the same name (1024², normals in OpenGL format) replace
them; if a file is missing, the game generates the material itself.

### Races

Under **Charakter** in the main menu you choose the figure by clicking its card. The engine has four:

| Figure   | Look                                                                       |
|----------|----------------------------------------------------------------------------|
| Human (Mensch) | the familiar figure                                                  |
| Elf      | slim, somewhat taller, long pointed ears, long hair                        |
| Orc      | broad, slightly bent, green skin, tusks, mohawk                            |
| Mossling (Moosling) | small (~1.15 m), large head, bark skin, hood of moss with twigs |

What a race can do is said by the project of a world: its templates of the base type **race** (editor: "+ Race")
each name the figure they apply to, their name, a description and their values – speed, jump, stamina coming back,
chopping and extra wood per tree. A project without race templates has no races: every figure computes with the
same values. A project with races only has those: whoever chose a figure it does not offer plays its first race.
The example **Verteidigung** has four, one per figure:

| Race (template) | Advantage                                       |
|-----------------|-------------------------------------------------|
| Mensch          | +1 wood per felled tree                         |
| Elf             | 10 % faster, jumps higher                       |
| Ork             | stronger blows: trees fall after ⅔ of the blows |
| Moosling        | stamina comes back 1.5 times as fast            |

The race is stored in the save state when **entering a world for the first time** (alone as on a server) and stays
fixed there – whoever has been in a world before keeps their race, even if another one is set in the menu by now.
Save states from before the races are humans.

### Factions and combat

Factions are the data of a project too: its templates of the base type **faction** (editor: "+ Faction") each have
a name, a color, a description and where the camp lies (direction and distance from the middle of the world). A
project with factions lets them fight each other; the server puts a new player on the side with the fewest players,
the save state keeps it, and the rules may move a player to another side (node "Put player on a side", server API
`faction PLAYER_ID NUMBER`). Every camp has a banner in the faction color. There you start and there you are revived
after death (after 5 s). (Older projects with the line "sides factions" get the three factions the engine once had
as templates: Grove League in the north, Iron Watch in the southeast, Ember Clan in the southwest.)

- You can attack players of **other** factions (left click when the crosshair turns red), players of your own
  faction not. Enemies have reddish names; below every name stands the health.
- **Health**: 100 + 10 per point of *stamina* of the equipment. After 8 s without a hit it heals slowly.
- **Damage**: weapon in the hand (fist 4, lumberjack axe 12, battle axe 18) × (1 + 6 % per point of *strength*),
  divided by the armor of the target (40 armor halves the damage).
- **Attack speed**: +3 % per point of *agility*.
- **Stamina** (golden bar): sprinting and jumping cost it, otherwise it recharges.
- **Hotbar**: the top row of the bag, keys **1–6** equip the item (the battle axe lies on 1 at the start). Only the
  lumberjack axe fells trees.

Health and hits are decided by the server alone (in the local game by the game itself, with the same rules).
After being revived you are invulnerable for 5 s.

Hits are visible: blood splashes in the direction of the blow and stays on the ground for a while, the one who is hit
flinches back, damage numbers rise above your own hits (golden for the lethal one), and whoever gets hit sees the
picture shake briefly (can be turned off under **Optionen**).

### Collision and felled trees

Figures (players and NPC) cannot walk through each other. A felled tree tips over around its stump, hits the
terrain, bounces back briefly and then **lies for 60 s** – as a real obstacle: over the trunk in front of the crown
you step (thin ones) or jump (thick ones), you can walk on top of it; you cannot get through the branches of the crown,
you have to go around. Whoever stands in the way when the tree hits gets pushed aside. Afterwards the trunk
disappears, the stump stays until the tree grows back.

### NPC enemies

As soon as someone plays, a computer-controlled warrior appears in the camp of an **enemy faction** (e.g.
"Eisenwacht-Krieger"). It walks to the nearest enemy, strikes within reach and returns to its camp without a target.
It has the same starting equipment and the same rules as a player, so it also dies and is revived in its camp.
Locally and online there is one each; online it disappears when nobody is there anymore.

**Debug:** for now the NPC stands still at first (locally and on every server). In the debug panel (or with **F9**)
it can be set walking and stopped again. Online the switch applies to all players; at the top left stands
"Debug: NPC angehalten" as long as it stands still.

### The world

A forested valley of a good 2 × 2 km with the pond in the middle, mountains up to almost 2 km high all around – ridges,
snowfields, forests on the lower slopes –, visible up to the horizon (about 8 km). Everything comes from the seed;
game and server compute the same. You cannot get up steep slopes (above ~42°), at flatter spots you can.
Clouds move over the valley; the cloud cover changes about every quarter of an hour between clear and overcast (the
same for all players), clouds cast shadows. Cumulus clouds hang at the mountains, high above them cirrus clouds move
(their own weather: they change about every 20 min, sometimes the sky up there is clear).

Wind: one shared wind direction for clouds, trees, grass, fog and leaves. The strength changes about every 12 min
(mostly a breeze, rarely calm or storm), the direction turns slowly and swings slightly. The clouds move with 3 m/s
(calm) to 25 m/s (storm) depending on the strength – they never stand completely still. Gusts move over the land as
patches: grass and trees bend one after the other, falling leaves drift along, from medium wind on gusts whirl leaves
up from the ground, strong wind blows the fog away; on the pond waves run in the wind direction (mirror-smooth when
calm, slightly choppy in a storm). Through shallow water you see the ground, distorted by the waves; at the shore the
water runs out softly, the ground just above it is wet and shiny. The sound follows the wind at the listener (rustling,
howling in a storm, leaves rustling under broadleaf trees). Everything from server time and seed, so the same for all
players; the strength can be fixed in the debug panel (F2) or with `--wind` (online the server sets it for everyone).

### Day and night

The sun moves: one cycle takes 20 minutes (15 min day from 6 am to 8 pm, 5 min night). In the morning and evening sky
and light turn warm, at night stars and the moon shine – its light casts weak, cool shadows and depends on the phase,
which moves on by a tenth every night. The server keeps the clock and saves it with the world (`sky.txt`); all players
see the same sky.

**Atmosphere:** in the morning and at night fog drifts through hollows and over the pond, leaves fall from broadleaf
trees, flocks of birds fly by during the day, butterflies flutter over the meadow, midges dance at the pond, fireflies
glow at night. Everything follows from place and server time – other players see the same without anything being
transmitted for it.

**Debug panel (F2):** narrow at the right edge, the game visibly keeps running. In it time of day, moon phase and cloud
cover as sliders, weather fixed or changing, stopping the clock (all online for all players), stopping the NPC (F9),
camera coordinates (F3, copies them together with the world code as a start command), floating (F4: the figure flies
through terrain and trees, also visible online; switched off it falls to the ground there) and ambience on/off (with
the number of particles in the picture). It shows only what the world has: on a map in 2D the NPC, the coordinates
and the collision, in a game on the screen nothing. What one game needs for trying things out is a page of its own
menu: "Verteidigung" has "Debug" (next phase, defeat all enemies, restart the match, resources). F2 or Esc closes it
again. At the top left stands the world code (seed and
settings, e.g. `1337-200010-15-5`): `best3dgame --world-code CODE` replays exactly this world, without a save state –
that way bugs at one spot can be reported and reproduced.

## Own game modes without programming

In the editor (`best3dgame_editor`) you develop a **project**: the rules of a match and the things in it – without
C++. It starts with the **project selection**: open one of your projects or an example, or create a new one – **empty**
(nothing of the built-in game: everything it is comes from its runes) or as a copy of an example. With a project open, the button **Project: NAME** at the left of the title bar opens the project menu (save,
play, project selection, the projects opened last, the folder of the project, options, quit); the bar below holds the
**tabs**, **Save** (everything that has changes, Ctrl+S) and **Play (F5)**. The arrow beside Play chooses how the game
starts – **in the editor** (the game runs in the editor's window, starts within a moment and plays your changes
without saving them – right in the area of the scene, the panels stay around it; Esc frees the mouse for the editor,
a click into the game plays on, Shift+F5 stops), in a window, in full screen, or online with two players (a server on this machine and two game windows, to
try what other players see); the choice is also what F5 does from then on. While you play, the editor rests in the
background. As in Unreal or Visual Studio every
document opens in a tab: the scene and the project are always there, runes and templates join them when you open them
(double click in the asset browser or a click on the page *Projekt*) and close with the cross. A rune can have a
**window of its own** – right click on its tab, or drag the tab down out of the bar –, e.g. on a second screen next
to the scene; "Into the main window" puts the tab back, closing that window closes the tab. Every edge between two
areas can be
dragged with the mouse. The **options** set the colors (four themes), the language, the size of the interface (50 to
200 %; a fixed size as in other tools – a larger window shows more) and of the font, and how elaborately the scene is
drawn in the editor (shadows, antialiasing, resolution ... – lower levels keep a large scene fluid while building; the
game has its own options). **Ctrl+Z** takes every change back, **Ctrl+Y** (or Ctrl+Shift+Z) brings it back – in the
scene, in runes, templates and the asset browser alike.

The **asset browser** below the scene holds everything the project consists of, in folders you make yourself: its
scenes, runes, templates and the assets of the engine it uses (trees, models, shapes ...; a new project starts with all
of them, sorted into some folders) – and your own: a **prefab** (select objects, right click in the list of the objects:
"Save as a prefab" – from then on a card that places copies of them) and your own **models** (drag a `.glb` file from
Blender onto the editor window, or put it into the folder `models` of the project and choose "+ New" -> "Model files of
the project"; placed models are only to look at, players walk through them). A click chooses a card – an asset or template is then placed with the next click into
the scene, or drag the card there –, a double click opens it, a right click renames, moves or deletes it (on empty
space: new folder, rune, template ...); dragging a card onto a folder moves it. In the **list of the objects** on the
left you drag rows to another place or into another object, rename them (F2) and give them a color (right click);
rows with children fold, the field above the list searches by name, the eye hides an object in the editor and the lock
keeps clicks into the scene from selecting it. Objects are copied with Ctrl+C/X/V (also into another scene or editor
window), a frame dragged in the scene selects what lies in it, and dragging on the letter in front of a number changes
it. Scenes are saved in the folder of their project (`projects/NAME/scenes`).
The tabs:

- **Projekt** (project) – the project as a whole: name, **map**, **character and camera**, the **game mode** with its **phases**,
  the **Einstellungen einer Welt** (settings of a world: what a player chooses when creating a world for this project
  – e.g. rounds or difficulty; each has a name and options such as "Leicht = 0.75, Normal = 1", and the rules read the
  number of the chosen option with the node "Einstellung der Welt"),
  the **runes** every match runs (in this order) and the **templates**. An empty project has no world at all (no map and no valley: the
  picture is what its screen rune draws, and nothing of a landscape is loaded) - a scene chosen as its map or "Tal aus
  dem Seed" (valley from the seed) on this page gives it one - and nothing of the defense:
  rounds, the "ready" vote and the box at the top of the picture are runes of the example *Verteidigung* (look at its
  runes *GameMode* and *Hud*), and its nexus is a **Bauwerk** (structure) of its template *Nexus*: a thing with health
  that the rules place, that enemies are ordered to attack, and whose fall the rules answer – the same building block
  any project can use for a tower, a gate or a base. Its walls, floors, the door, the palisade, the workbench and
  the beds are structures as well: their templates say that they stand in the 2 m grid, have a collision box and a
  cost, that **players place them** (the building mode appears in every project that has such templates), that a bed
  belongs to who placed it, that they start at it and can lie in it. A new structure template begins as a crystal;
  choose its *Aussehen* (look) and press "Werte passend zu diesem Aussehen setzen" to get the values of a wall, a
  door, a bed ... **Gegenstände** (items), **Rezepte** (recipes) and **Sammelstellen** (gathering spots) are templates
  too: an item says where it is worn, how it looks, its values and what it can do in the hand (fell trees, mine, give
  light), whether it is a resource in the pouch and whether trees give it; a recipe names its result, what it needs
  ("Holz 3, Stein 2") and the station it needs (a structure nearby, e.g. the *Werkbank*); a gathering spot says which
  item it gives, whether it is picked up or mined, and where the valley has them. A gathering spot and an item can
  name a model file of the project (*Modell*: a .glb in its folder "models") – the spot then looks like it, the item
  is held like it in the hand. A match has exactly the items,
  recipes and spots of its project – an empty project has none; nothing of the defense is code of the engine any
  more.
- **Runen** (runes) – all rules live in runes: graphs of **nodes** that you connect (like Blueprints in Unreal). A
  project can have any number of them, in the folders of the asset browser ("+ Neu" or a right click: new folder,
  new rune; rename, move and delete by right click). The project names the runes every match runs – the examples have the rune
  *GameMode* with the rules of their game mode –, a scene can add one more of its own for when it is the map (like the
  level blueprint of Unreal). Every event reaches all of them. A rule begins at
  an *event* (red: "Phase beginnt", "Gegner wurde besiegt", "Zeitgeber läuft ab" ...), the white flow leads through
  *actions* ("Welle starten", "Gegenstand geben", "Phase wechseln"), colored wires deliver values (green = number,
  gold = template ...). Clicking nodes on the left inserts them; dragging from pin to pin connects, right click
  disconnects; fixed values are entered on the right. Every rune has its own **variables** (e.g. the round). Errors
  appear right away at the bottom and in red at the node.
- **Vorlagen** (templates) – assets with **properties**: an enemy with so and so much health, damage, speed, reach.
  The logic can read custom properties (e.g. "Gold"). Plus the **look**: size, width, antlers and three colors (body,
  growth, eyes) – the preview next to it shows the enemy right away, as it walks and strikes in the game. Whoever has
  their own model puts it as a `.glb` (Blender: glTF binary, 1 = 1 m, foot point at the origin) into the folder
  `models` of the project and chooses it under "Modell"; it moves as a whole (still without skeleton animation).
- **Szene** (scene) – building maps (terrain, trees, objects). The button "Szene: NAME" above the picture leads to
  the list of the scenes (open another one, create a new one). One scene is the **map of the project** ("Als Karte
  verwenden" above the picture, or on the page *Projekt* under "Karte"): the match then plays there
  instead of in the valley from the seed
  – with the terrain, the trees, gathering spots and structures as placed. A *Bauwerk* (structure) of a template
  stands where you put it (name it "Nexus" and the rules of *Verteidigung* take it as theirs),
  players start at the *spawn points*, and the enemies set out from the placed *enemy villages* (round 1 from the first,
  then in turn). In the asset browser the enemies and structures of the project stand under **Vorlagen**: click them and place them in
  the scene. Such an enemy is a **guard** – it stays at its spot, attacks whoever comes
  too close (red circle = "Aufmerksamkeit" (attention) of the template), pursues up to 30 m around its spot and then
  goes back and recovers. Guards do not count towards the wave, stay standing over the rounds and after a defeat are
  only back in the next match (or earlier via the node "Wachen neu aufstellen"). At most 30 per map.

**Characters and cameras:** how a player moves and what they see are runes too. A **character** (*Charakter*) says
how the figure moves – freely in 3D or as jump and run – which **figure** (model) it is, and how fast it walks and how
high it jumps; a **camera** (*Kamera*) shows the game in first person, from behind (third person) or from the side –
and beyond that it is free: a camera rune has its own graph that runs before every picture ("Jedes Bild") and sets
position, angles (also roll) and view angle with "Kamera setzen", from the figure, the time, its own variables and
signals of the rules ("Signal an die Kamera"). That is how a project builds its own camera shake, a zoom, a view from
above or a camera on rails; the example *Verteidigung* shakes when the nexus is hit (rune *ShakeCamera*).
More kinds of runes make a game of your own without C++: a **character** has its own keys
("Aktionen") and a graph that runs in every step ("Jeder Schritt": a dash, a second jump in the air, gliding); a
**HUD** rune draws texts, bars and boxes for every picture ("HUD zeichnen") from the own figure and from values of the
rules; an object of a scene can be **live** (inspector: "Bewegliches Objekt") – the logic moves, turns and hides it
("Objekt bewegen": doors, lifts, platforms that carry the players), and with a rune of its own it does so by itself;
a template names a rune as the **behavior** of its enemies ("Gegner überlegt" and orders: go to a place, pursue, flee,
stay, shoot); and the rules have nodes for abilities ("Spieler löst eine Aktion aus", projectiles, values per player),
for sounds and for the time of day and the weather. The third built-in example *Runen* shows all of it on a small
map: a door and a sundial to use with E, a lift, a trap, an archer that keeps its distance, Q/F/R as dash, fireball
and heal. The project names the default ones (page *Projekt*), a scene can bring its own, and the logic switches them per player
during the match ("Charakter setzen", "Kamera setzen") – e.g. first person in the valley, and in a section of the map
(event "Spieler betritt ein Volumen") jump and run from the side.

**Jump and run:** instead of the free 3D view a character can play **jump and run** (character with movement
"Sprunglauf", camera "Von der Seite") – running and jumping in a plane, the camera looks from the side, as in old 2D
games. You steer with A/D or the arrow keys, jump with Space or W: a short tap = a small hop, holding = full height.
The movement is built forgiving, as known from good platformers: shortly after an edge the jump still works ("coyote
time"), pressed shortly before landing it counts too, and whoever only grazes a corner slides past. Run speed, jump
height, jump duration and the other values are set in the character ("Regeln des Sprunglaufs"). You build the level in the *Szene* from
**blocks** (tab "Sprunglauf": grass block, stone block – 2 m large, they snap in and stack), plus spawn point, enemies
from the templates (they patrol; jumping on them from above defeats them, otherwise they hurt), the **jump spring** to
pick up and a **Volumen** (volume) as the goal. What happens when falling off, picking up or at the goal is decided by the logic
(events "Spieler ist abgestürzt", "Spieler sammelt etwas auf", "Spieler betritt ein Volumen"). The included project
**Sprunglauf** shows everything in a finished level: under *Neue Welt* in the mode Verteidigung choose the project
"Sprunglauf" (or `--match --project Sprunglauf`). At the beginning you choose your **figure** – human (balanced), elf
(jumps highest), orc (fastest, jumps flat), mossling (agile, sinks slowly) or the sprout (nimble and light-footed);
**C** changes it later. **Pixelsprung** is a real **2D game**: its map is a *map in 2D*, drawn flat of pixel
pictures – grass and stone tiles, pixel figures that run and jump, slimes that patrol and lie squashed when you jump
on them, wooden crates that tumble when you run into them and carry you when you jump on them (or stand fixed like a
block, or are only decoration – "Collision" in the editor), a sky after the time
of day with hills behind – and no world in 3D at all. Online it plays like every map. In the editor a map in 2D is
edited in the same 2D view: the right button moves the view, the wheel zooms, a click places a block in the cell
under the mouse (or an enemy, a crate, the jump spring on the block below), selected objects are dragged with the
mouse, a frame drawn from an empty spot selects several, the squares at the sides of a volume size it. Make your own
under *New scene* with *Terrain: Map in 2D*. Every object can be drawn as an image of the project ("Picture in 2D":
a PNG or a pixel picture .pix in the folder "images", 8 pixels to the metre) – blocks, crates, pickups, decorations
–, an enemy template and a character rune name their own (a figure: four poses side by side), the scene up to three
backdrops (far to near: the farther, the slower it moves). The example "Pixelsprung" shows it: a meadow, a forest,
ruins and a crystal meadow of its own pictures, trees and bushes as shapes without collision.

**Racing:** a character can also **drive** (movement "Fahren"): W/S are gas and brake, A/D steer – the faster, the
more it turns –, Space is the handbrake and lets the car drift; let it go after a good half second of drifting and the
car gets a kick forward. Top speed, acceleration, steering, grip and the rest are values of the character ("Regeln des
Fahrens"). Before the start every player chooses a **vehicle**: the car, or a **kart** with one of the five figures
at the wheel – human, elf, orc, mossling or the sprout (A/D choose, Space or W starts, C changes it later). A kart is
smaller and nimbler, the car a little faster on the straight and heavier when they collide. Both are in the player's
color, lean with the road, steer with their front wheels and roll; the driver of a kart sits in it and turns the
wheel. The race waits until every player has chosen (at most 20 seconds; the others see who they wait for). The
included project **Rennen** is an arcade race over three laps on a figure-eight track with a bridge
against **five computer players** (`--match --project Rennen`, or "Neue Welt" with this project): a countdown, then
everyone starts; the HUD shows your place, the lap, the time of the last lap, your speed and your item. Drive through
an **item box** to get one of three items and use it with **F**: *Turbo* (faster for a moment, also on the grass),
*Rakete* (flies ahead along the road and spins out the car it hits) or *Schild* (takes one rocket). Light strips on the
road give a short boost. Whoever finishes is named in the chat; 20 seconds after the first car the next race begins.
All of this is the rune GameMode of the project (open it in the editor: every rule lies in a frame with its name) –
computer players, items and places are nodes any project can use. The track is a **road** (asset folder *Straßen*): a
smooth band with curbs and markings through its points – select the road, "Punkt hinzufügen" adds one, and you move the
points like any object (lift a point and the road climbs to it as a ramp; over another road it becomes a bridge);
beside the road the car is slower.

**Games in 2D:** a camera with the view *Nur der Bildschirm (2D)* shows no world at all, only what the screen rune
(*Bildschirm-Rune*: the HUD of a game in 3D, the whole picture of a game in 2D) draws, and a
screen rune with *Mauszeiger* turns the mouse into a pointer for its **buttons** (node *Knopf zeichnen*; a click reaches
the rules as *Spieler drückt einen Knopf*). A variable with several **entries** is a list – the fields of a board. *Bild zeichnen* draws an image file of the
project (drop a PNG, JPG or BMP onto the editor), *Kreis zeichnen* a game piece. A project whose cameras all show
only the screen has no world: none is generated, a match starts at once. The
included project **TicTacToe** is made of exactly these (`--match --project TicTacToe`): the first player plays X, the
second O, whoever is alone sets both; three in a line win, *Neue Runde* starts the next round. Started with the
project alone (`best3dgame --project TicTacToe`) the game opens on the **title screen** of the project instead of the
main menu of the engine: the event *Titelbildschirm zeichnen* of its screen rune draws it like its menu, and the
nodes *Welt starten* (alone or so that others can join), *Server beitreten* and *Textfeld zeichnen* (the address)
say what its buttons do. *Einstellung zeichnen* with the key `world:NAME` shows a setting of the project for the new
world (the title of *Verteidigung*: page *Neues Spiel* with rounds, difficulty, preparation and area).

**The menu of a game (Esc)** belongs to its project too: the screen rune draws it in the event *Menü zeichnen* – a
ground, a title, buttons – and behind every button a branch on its output *Angeklickt* says what the entry does (nodes
of the category *Menü*: *Menü schließen*, *Seite des Menüs zeigen*, *Seite des Spiels öffnen*, *Partie verlassen*,
*Spiel beenden*). A menu has as many pages as its project draws (*Seite des Menüs*): the **options** are rows
*Einstellung zeichnen* with the settings of the program this game needs (language, display mode, volume, shadows ... – a
game on the screen shows no shadows), the connection is texts with `{world}`, `{port}`, `{internet}`, `{network}` and
the node *Sitzung*. *Farben des Menüs* gives buttons and settings the colors of the game. Mouse, arrow keys and Enter,
or the stick and A of a gamepad, choose an entry; Esc leads back to the first page. The engine itself has no menu:
a project that draws none gets the menu of the built-in package **Standard**, a world without a project (the bare
valley of older worlds and test runs) the same – it is a rune like any other. (Factions with their camps and a computer
opponent are two switches of the project page, *Seiten*; what a new player wears and carries is the property *Am
Anfang* of the items of the project.) The engine only brings pages a menu may open (the key bindings, the bag),
shown in the colors of that menu. The lines at the top left show the performance in every game; time, weather and
connection only in worlds without a project (a project shows what it wants: nodes *Uhrzeit und Wetter*, *Sitzung*).

**Building once, using often:** a rune can be made of other runes of its kind. It *uses* them (inspector of the rune:
*Benutzt die Runen*) – their events run with it and variables of the same name are shared; every included project has
its menu in a rune *Menu* that its screen rune uses. Or it *runs* them as building blocks with values (node *Rune
ausführen*): the pins of the node are the variables that rune marks as *Eingang* or *Ausgang* (a variable can be a
number, a truth or a text – a text, a color, an image), and its flows *Diese Rune wird ausgeführt* run. A building
block can also hand a flow back: every name of its nodes *Ausgang ausführen* becomes a flow pin of the node that runs
it, and what you connect there runs when the block reaches that exit (a button says *when* it is clicked, you say
*what* happens). While that flow runs, the output pins of the node have the values the block has at that moment (a
list that says which row was clicked sets its output first, then runs the exit). **Packages**
are collections of such runes for several projects (project page, section *Pakete*: tick the ones the project uses;
their runes appear as `@NAME/PATH` and can be opened there; *Zu meiner machen* copies one into the project to change
it, *Aus diesen Runen ein Paket machen* turns a folder of your runes into a package of your own). A
package is not a project: it lies in the folder `packages` beside `projects` (`packages/NAME/runes`, `.../lang`). The
built-in package `Standard` brings the menus and what they are made of – *Entry* (a button; what a click does you connect at its flow pin *Clicked*),
*DisplayOptions*, *GraphicsOptions*, *Connection*; the menus of the included projects are put together from these.
Texts of a screen rune get translated where the project or its package brings a language file (`lang/de.txt`, lines
`"English" = "Deutsch"`). What the game itself draws into the picture – health and quick bar, map, resources, marks of a
match, but also the death screen, the list of the players, the messages, the chat, the build mode, the choice of a
figure, the crosshair – are parts a screen rune shows: the choice *Eingebautes HUD* in its inspector (*alles*,
*Meldungen und Chat*, *nichts*) uses a rune of the package *Standard* that shows them, the node *Teil des eingebauten
HUD zeigen* shows single ones (a screen that draws its own death screen – node *Eigene Niederlage* – leaves part 5
out; one that draws the list of the players, the messages or the chat itself – nodes *Zeilen des Spiels* and *Spieler
der Liste*, `{player}`, `{message}` and `{chat}` in *Text zeichnen* – leaves out parts 6, 7 and 8), *Teil des
eingebauten HUD zeichnen* puts one where the rune wants it (anchor, x, y, size).

**Arranging the screen with the mouse:** the page *Bildschirm* of the editor (a game in 2D shows it instead of the
scene; otherwise the button *Auf dem Bildschirm anordnen* in the inspector of the screen rune) draws the screen rune as
the player sees it. Click a thing to pick the node that drew it, drag it or use the arrow keys (Shift: ten units), or
type x, y and choose the anchor at the right – below them are the other values of the thing (its text, width, height,
size, color). *Hinzufügen* puts a new text, box, button, bar, circle or image in the middle (on the page of the menu
that is shown, if one is), *Entf* removes the picked thing. Above the picture you choose the shape of the window (16:9, 21:9, 4:3,
a phone upright), the size of the interface (50, 100, 130 %) and whether the menu is shown and on which page – places
are units of the interface from an anchor, so one arrangement has to fit them all.

**Speichern** (save) puts the project under `projects/NAME` in the user folder, **Spielen (F5)** starts a test world
with it. When creating a world in the mode Partie you choose the **project** (or `--project NAME`) and what it lets
you set (or `--setting NAME=NUMBER`); the included
mode *Verteidigung* is itself such a project and serves as an example – open it in the editor, change it, save it.
A project is never replaced by an example: if it is missing or one of its runes has errors, the match runs with what
works and says so in the chat.

In the game the rules cost practically nothing: the graph is compiled into a small program when loading, which only
runs on the server and only when an event occurs (a round with everything that belongs to it: around 100
instructions, below 0.2 ms in total). What has to compute all the time – enemies, pathfinding, combat – stays a fixed
part of the game and is only triggered by the nodes.

Fellow players do not need the files: whoever connects loads map and templates from the server (even the largest map
in a few seconds). Only the machine the server runs on needs the project folder (`projects/NAME`) and the scene
(`scenes/NAME`).

## Playing with friends

**Spiel hosten** starts a server directly in the game, you play along yourself. Beforehand you choose a saved world
(the same as under Einzelspieler, see [Worlds](#worlds)) or create a new one. The pause menu (Esc) shows the addresses
your friends enter under "Server" (its entry *Verbindung* / "Connection"):

- **Internet (IPv6)**, e.g. `[2001:db8::1]:8172` – the simplest way over the internet, without NAT and port
  forwarding. For it both sides need IPv6 (check on test-ipv6.com), and the host must allow incoming connections: in
  the router (FritzBox: "Freigaben → IPv6" for this machine, UDP 8172) and in the firewall of the machine (e.g.
  `sudo ufw allow 8172/udp`, Windows asks by itself the first time you host).
- **Home network (IPv4)**, e.g. `192.168.0.10:8172` – in the same network that works right away. Over the internet only
  with port forwarding of **UDP 8172** in the router and the public IPv4 (does not work with DS-Lite/CGNAT).
- Without both: a VPN like Tailscale, then enter the Tailscale address of the host.
- The address input understands `host`, `host:port`, `1.2.3.4:8172`, `2001:db8::1` and `[2001:db8::1]:8172`.
  Without a port 8172 applies.
- Every world is kept (felled trees, save states of the friends), one folder per world:
  `~/.local/share/best3dgame/worlds/NAME` or `%LOCALAPPDATA%\best3dgame\worlds\NAME`.
  Deleting or renaming works there directly in the file manager (not while the world is being hosted).
- When the host ends, it saves and all others land in the main menu with a message.
- For games without a host machine that runs permanently there is the own server (below).

| Key (standard)   | Gamepad            | Action                                       |
|------------------|--------------------|----------------------------------------------|
| W A S D / arrows | left stick         | walk                                         |
| Mouse            | right stick        | look around                                  |
| Shift            | left stick pressed | sprint (costs stamina)                       |
| Space            | A                  | jump (costs stamina)                         |
| Left click       | RT                 | attack or fell a tree (held: again and again) |
| E                | X                  | pick up, use, lie down                       |
| 1 – 6            |                    | hotbar: equip the item                       |
| C                | Y                  | character: equipment and bag                 |
| Tab              | Back               | player list (online)                         |
| Esc              | Start              | pause menu                                   |
| F2               |                    | debug panel (time of day, moon, clouds, NPC) |
| F3 / F4 / F9     |                    | debug: coordinates / floating / stop the NPC |

All keys except Esc, Enter (chat) and the F keys can be changed: **Optionen → Steuerung** lists every command with
three places – key, alternative key (keyboard or mouse, also the middle and side buttons) and gamepad button. Click a
place and press the new key; Backspace clears it, "Standardtasten" restores everything. A red line marks a key that
triggers two commands at once. The actions a project gives its character (e.g. dash, fireball in the example
"Runen") appear there too while you play it; the project only sets their standard keys.
A **gamepad** works without setup (Linux/Android via SDL, Windows via XInput): in menus the directional pad or left
stick moves, A confirms, B goes back. Walking with the stick knows eight directions and no walking speed in between;
the character and bag window still needs the mouse.

Under **Optionen** the pause menu opens the same page as the main menu: anti-aliasing (MSAA), shadows (ray tracing
with a suitable GPU, otherwise shadow maps, or off), water reflection (high: with figures; simple: only surroundings,
somewhat faster; off: only sky), clouds (high: sharper and more detailed; low: faster, especially with large windows),
light shafts (simple: shafts through gaps in the clouds and past trees when the sun is in the picture; high:
additionally shafts of light in the forest from every direction, more expensive – especially with ray-traced shadows),
screen shake and volume. Settings, name and player key lie under `~/.config/best3dgame/settings.txt` or
`%LOCALAPPDATA%\best3dgame\settings.txt`.

### Chat and AI

In the multiplayer game (also when hosting) **Enter** opens the chat; everyone on the server sees the lines. With
`/ki TEXT` you address the AI, e.g. `/ki spawn zwei Gegner vor mir`, `/ki töte alle`, `/ki starte das Level neu` (it
answers in the language you write in). The AI is Claude Code on the host's machine (no extra cost): when hosting the
server starts it by itself as soon as someone writes `/ki` (pause menu, page "Connection": "KI im Chat"; dedicated server: `--ai`).
Needed are a logged-in Claude Code and Node.js – details in [tools/mcp/README.md](tools/mcp/README.md). While it works
on a request, the chat shows "KI überlegt ..." (AI is thinking).

## Own server

```sh
./build/linux-Release/best3dgame_server [--world NAME] [--port 8172] [--seed 1337] [--max-players 16] [--name "My server"]
```

- A new world can be set up with `--mountains`, `--valley-mountains`, `--lakes`, `--rivers`, `--trees`, `--weather`
  (each level 0–3 as in the table under [Worlds](#worlds)) and `--day`, `--night` (minutes, 5–720 in steps of 5), e.g.
  `--mountains 3 --lakes 2 --rivers 3 --day 60` for high mountains with lakes, a stream and a day of one hour.
  A match of a project: `--mode 1 [--project NAME]` and one `--setting NAME=NUMBER` per setting the
  project defines for its worlds (without: its standard), e.g. `--mode 1 --setting Runden=15 --setting
  Schwierigkeit=1.3 --setting Gebiet=400` for the example *Verteidigung*; later the server API command `setting NAME NUMBER` changes one.
- Worlds lie under `worlds/NAME` next to the server program (or a path with `--world`).
  A world contains the seed, felled trees and the save states (position, equipment, bag) as text files.
- Console commands: `status`, `save`, `kick <id|name>`, `quit`, `ai on|off`, in worlds with a match `restart`. Ctrl+C saves
  and ends as well.
- Open port **8172/UDP** in the firewall. In the game enter e.g. `192.168.0.10:8172`.
- `--list-worlds` shows the existing worlds.

### Controlling the server in the browser

`tools/server-ui` is a web interface (Node.js ≥ 20.19 + React) for the own server: choose or create a world, set port,
number of players and name, start and stop, see and remove players online, read the console live and enter commands.

```sh
cd tools/server-ui
npm install          # once
npm run build        # build the interface (after changes to src/)
npm start            # -> http://127.0.0.1:8190/
```

- Uses the `best3dgame_server` built last under `build/`; another path with `npm start -- --server PATH`.
- Stopping sends `quit` to the server, so it saves as usual. Ctrl+C in the interface ends it cleanly too.
- By default only reachable on this machine. From other machines:
  `npm start -- --listen 0.0.0.0 --password SECRET` (the browser asks for the password, any user name).
  Without HTTPS the password goes through the network unencrypted – only use it in the home network or via a VPN.
- `--autostart` starts the server right away with the settings used last (e.g. as a service).
- Developing with hot reload: `npm start` and additionally `npm run dev` (-> http://localhost:8191/).

## Developer options

```text
--connect HOST[:PORT]   connect directly           --name NAME          player name
--host                  host a game directly       --world NAME|PATH    play a world alone, host it with --host
--seed N                seed for a new world       --host-menu          start with the world selection (hosting)
--race RACE             human/elf/orc/mossling     --page PAGE          main menu page (singleplayer, new-world,
                                                   multiplayer, character, options)
                                                   or locally with the pause menu (pause, pause-options) or the
                                                   debug panel (debug)
--faction N             side 1..4 of a project      --attack             turn to the enemy, attack all the time
--run-npcs              let the NPC walk (otherwise it stands still)   --stop-npcs   stop the NPC (if on online)
--walk                  walk stubbornly straight ahead
--viewer [MODEL]        model viewer (human, elf, orc, mossling, sprout, oak, birch, spruce, pine, banner,
                        creature, nexus, bed)
--anim NAME             animation there: idle, walk, run, jump, strike, hit, die
--match                 new worlds (--world, --host) are matches of a project (older name: --defense)
--project NAME          new worlds get this project (game mode as a graph, templates) instead of "Verteidigung";
                        alone (no world, server or scene named): the game starts on the title screen of the project
--setting NAME=NUMBER   new worlds get this number for a setting of their project (e.g. --setting Runden=5)
--ready                 tap the first action of the character once ("Verteidigung": the vote "ready")
--debug-match N       1 next phase, 2 defeat all, 3 restart
--gather                a match: pick up everything within reach   --craft N   craft recipe N as soon as possible
--place NAME            place a structure of the template NAME (one players place, e.g. Holzwand, Bett) in front of
                        the figure; --tear-down tears down the one in front of it; --rest lies down in a bed within
                        reach; --debug-match 4 gives 50 each of wood, stone, ore, gold
--figure NAME           side view: figure human/elf/orc/mossling/sprout   --realtime   real time per frame (online tests)
--studio                there only the model in front of white (without world and panels); --zoom F closer/further
--frames N              render N frames, exit (test mode, errors on stderr, exit code 2 on validation errors)
--screenshot FILE       last frame as BMP          --menu               show menus in test mode
--bot                   the figure walks by itself --chop               axe blows all the time
--character             character view open        --equip ID,ID,...    equip/unequip items
--aa 1|2|4              MSAA                       --shadows 0|1|2      shadows off/ray tracing/shadow maps
--reflections 0|1|2     water reflection off/simple/high    --no-ambience   without fog, leaves, birds, insects
--time HOURS            time of day (e.g. 22.5)    --moon PHASE         moon phase 0..1 (0.5 full moon)
--clouds B              cloud cover 0..1 fixed, -1 = weather changes
--cloud-quality 0|1|2   clouds low/medium/high
--shafts 0|1|2          light shafts off/simple/high
--cirrus M              cirrus clouds 0..1 fixed, -1 = change by themselves
--wind S                wind strength 0..1 fixed (0 calm, 0.3 breeze, 1 storm), -1 = changes with the weather
                        (online: set it at the server, like with the debug panel)
--novsync               do not limit the frame rate  --key HEX32        player key
--pos X Z               start position             --view YAW PITCH     view direction
--sound                 sound in test mode too     --audio-out FILE     record the sound as WAV instead of outputting it
--testworld             locally: trees at fixed spots (tests)   --cam X Y Z YAW PITCH   free camera (tests)
--world-code CODE       play the world of this code (top left in the game) without a save state
--scene NAME            play a scene from the editor locally
```

Example of a quick network test:

```sh
./build/linux-Release/best3dgame_server --world /tmp/testworld --port 27999 &
./build/linux-Release/best3dgame --connect 127.0.0.1:27999 --bot --frames 400
```

## Project structure

```text
src/core/       logging, command line, operating system helpers (System.h)
src/math/       vectors/matrices, noise, random
src/platform/   window, input and sound output: Window.cpp/AudioDevice.cpp (Win32/WASAPI), *Sdl.cpp (Linux/SDL3)
src/audio/      mixer (spatial sound), procedural sounds, WAV files
src/net/        UDP sockets, protocol, client connection, content transfer (maps, templates)
src/world/      world from the seed (terrain, mountains, trees, grass, water), felling trees, time of day } shared with
src/rules/      game rules: movement, combat, equipment, factions, races, NPC AI, matches, side view    } the server
src/logic/      visual logic and projects (templates, game mode as a graph)                              }
src/scene/      scenes/maps of the editor                                                                }
src/game/       game: main loop, menus, player, prediction, sound events
src/ui/         interface building blocks, character view, item icons
src/models/     procedural models (figures, trees), models from Blender (glTF)
src/effects/    purely visual effects (combat, falling trees, torches, ambience)
src/renderer/   Vulkan renderer: vulkan/ (basics), passes/ (terrain, trees, grass, sky, clouds, figures, HUD),
                lighting/ (shadows via ray tracing or shadow maps, water reflection), overlay/ (2D text)
src/editor/     scene and logic editor (best3dgame_editor)
src/server/     dedicated server and saving of the worlds
shaders/        GLSL shaders (compiled into the program)
```

More details on the architecture are in [docs/architecture.md](docs/architecture.md), the rules for changes and how to
test them in [CLAUDE.md](CLAUDE.md) and [docs/testing](docs/testing).
