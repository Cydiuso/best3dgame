# TODO – open work

What is left to do, so that a later session (or another chat) can pick it up. **Only open work belongs here**: when
something is done, delete its entry (the git history remembers - `git log -p docs/TODO.md`), add what a task leaves
open. Short entries: what, why, where to begin.

The long goal behind most of it (CLAUDE.md rule 11): **the engine is generic.** A game – its rules, its HUD, its
menus, its look – lives in its project and is made of building blocks any project can use. Whenever something of one
kind of game sits in C++, it is a missing building block. Where things stand: menus, title screens, HUD, death
screen, action bar, build mode, recipes, vitals, pouch, cross, figure choice, races and factions are the projects'
(runes of the package "Standard" or of the project); there is no free play; the debug panel has nothing of a match.

## Generic engine: still the engine's

- **Vitals** (the character says them, rules/Combat.h VitalRules): what stays the engine's is the life of an enemy
  (its template), the computer players' sense of when a jump is worth it (NpcAi), the 0.4 s no dexterity goes below,
  the corpse time and the protection after a touch in 2D. The names of the four attributes of items are fixed.
  Nothing counts down to the revival on screen, and a character that never comes back has no spectator view. Under
  a changed "Stamina use" factor other than 0 or 1 sprinting now costs exactly that factor (it was rounded).
- **Looks of the engine's parts**: the minimap (part 2: a picture of the terrain rendered for it, a rune can only
  place it), the line where the chat is typed (part 12), Game::drawPlayerList and the notices for older runes. Parts 4
  to 11 cannot be placed (only 1 to 3, "Draw a part ...").
- **Key bindings**: what a command needs is worked out from what the client knows (Game::describeCommands) - keys a
  script of the rules reads in another way are only listed once project.txt names them; the editor sets a name and the
  first standard key (alternative and gamepad only in the file); a long name is cut off in the page of the keys; the
  engine's page cuts the last rows of a character with more than 13 actions. The engine's page (page 5 of "Open a page
  of the game") is still there for older runes.
- **Computer players** (Server::fightAsBot): they press actions their character marks (never / opponent nearby /
  health low / now and then) as taps - no holding, no other conditions (ammunition, a cooldown they know of, a thing to
  use). They strike only a structure that blocks their way to a target (not one a project would want them to aim at);
  they take the character "Set computer players" names (the standard one otherwise), never one of several by chance.
- **Factions**: a spawn point named like a faction is its camp (the editor's row "Camp of" sets that name); renaming
  the faction loses the link.
- **Plants**: a plant from a model of the project (GLB, like the `model` of a detail) is missing: it needs its own two
  detail levels, a trunk for the collision and the cut, and an outline for the distance. A felled bush lies as one thin
  trunk (the physics knows only the stem in the middle), and a fallen one can be bumped into although `blocks` is off.
- **Numbers that are the same for every project** (each a constant today; a project value within the budget of the network would be better): at most
  12 computer players and opponents (Server.h kMaxBots, Project.h kMaxOpponents), 60 enemies (Match.h kMaxMonsters), 30 guards, 8 waves,
  4 factions (Faction.h, 2 bits in the network), 640 structures; the grid of structures and of the enemies' ways is 2 m (Structure.h
  kGridSize, Pathing.cpp, the built-in grid models).
- **What one can wear and carry** (Equipment.h): the nine places, the 6 x 4 bag, the quick bar of six and the six places of the pouch are fixed; a
  list of places in the project would need the messages with the equipment to follow it.
- **Kinds of phases** (Match.h): Setup, Prepare, Attack, Won, Lost. A draw or a finish has no kind of its own: a project shows it by its
  own runes (TicTacToe stays in one phase), or by a phase of the kind "Won" with another name (not tried).
- **Looks of shapes on a map** (EditorScenePanels.cpp: stone, wood, grass, sand ...) are a fixed list beside the materials of a project.
- **Words of a project** (project.txt "text ..."): they apply while its match is played, not on its title screen before
  it; a text the project words the same in every place it is used.
- **Character page** (ui/CharacterScreen): the slots of the body come all together as soon as one thing can be worn, also
  a necklace or rings no item is for; the quick bar of the HUD in 3D is there without items too.
- **Details of a landscape** (world/Details.h): they lie within 180 m of the middle and at the shore of the pond, not at
  that of lakes and rivers (PropModels buildProps goes around the pond only); a map of one's own has none
  (the editor cannot scatter them yet); the editor shows no fog banks and animals in its scene (as before).
- **Rules still fixed in the engine** after those that became fields (docs/testing/projects.md): the knock back of a touch in
  the side view (ServerMatch.cpp sideHitPlayer: 6 m/s away, 7 m/s up), the steepest slope one can walk (PlayerMovement.cpp
  kSteepNormalY, about 42 degrees); the ways of enemies and computer players are laid with the standard step of 0.4 m
  (Pathing.cpp, one net for all) and the legs of the figures reach no higher step (HumanoidMotion.cpp), whatever
  `step_height` a character has; a structure costs at most two kinds of items (Structure.h).
- **The model viewer** shows figures without equipment (there are no items without a project).
- **A landscape alone (--alone) runs without a server** (Game::startLocal, Mode::Local, WorldSettings::mode 0). Kept on
  purpose: a test run with --screenshot is reproducible only alone (a server in the game runs in real time), and a
  world without a folder (test run, `--scene`) has nothing a server could open. To delete it the game
  would need a server it steps itself.
- **A world without a landscape** still has a figure per player on the server, the match message (1/s) and the
  inventory (1/s per player) - small (about 0.24 KB/s per player); worth removing only together with a project's own
  statement that it has no figure (the character rune runs in the movement step, health/bag/sides may be used).
- **Sounds of a project**: the pin "Sound" of "Play sound" is a list (the project's WAV files, then the game's); the
  a built-in example
  cannot bring one, a screen rune plays none (the title has none), no OGG/MP3 (a new library: ask first); a sound
  "Play sound" names first in a game without a world is missed once.

## The engine's main menu

- A local game started from the command line makes its world after the start of window and GPU (before, beside it).
- Not checked with a real mouse and gamepad.

## Title screen of a project

- "New world" of a project in the engine's menu plays at once, without the project's title (decided: the main menu is
  the launcher with its own choices).
- On a map in 2D behind a title the enemies stand still and the hour stays.
- Not checked: the titles with a real mouse and gamepad.

## Editor

- **The page "Screen"**: "Add" offers only the six things a screen rune draws (not the building blocks of the
  packages, not a new page of the menu); no handles to change a size, snapping only while dragging (not to a grid, not
  for the arrow keys); the panel shows the values of the first picked thing only and does not scroll (a text at 150 %
  with font size 125 in 1600 x 900: its buttons run past the bottom); the preview knows only the
  start values of the rules (no countdown, full bar, won match to try); a thing whose place is computed cannot be
  moved; the figure choice shows pictures in 2D only (no models; vehicles without a picture).
- **Translations of a project** (tab "Translations", Editor::translationTexts): the texts are the text pins of nodes
  "Draw ..." and the text inputs of building blocks of its own screen runes - a text a rule sends or a variable holds
  is only listed once a language file names it; the table does not say which rune draws a text; saving writes a
  language file anew, comments a user wrote into it are lost.
- **Packages**: the asset browser shows each package the project uses as a folder "@NAME" with its runes (open,
  "Make it my own"; nothing is renamed, moved, deleted or made there); a package itself cannot be renamed or deleted
  in the editor, packages of packages are not loaded, no version, Undo does not reach a package.
  Templates of a package are only shown in the editor, also those of a package of the user: they are changed by a
  stand-in, in the file, or by writing the package anew; so are its types. Two packages may bring a type of the same key:
  the first one counts. A character, camera or screen of the project cannot be one of a package (as before). The server
  UI does not check that a server has the packages of its project.
- **Copies of the examples keep their old screen rune** (e.g. the user's `projects/Sprunglauf`): the editor could offer
  "Take the runes of the example".
- **Screen elements as assets** (the fields of TicTacToe as placed things runes address by name) would be a second
  model beside the nodes; worth it for games with many pieces (cards, boards). Until then a board is a loop of buttons.
- The examples are German in what is theirs (HUD texts, phases, templates, chat of the rules); only their menus follow
  the player's language. Needs language files per example (folder lang) and packed texts for
  what the rules send.

## Materials and textures as assets

Done: a material is a template of the base type "material" with its own images; the shapes of a map name it
(models/Materials.h, game/SceneObjects buildSurfaces, ModelRenderer surfaces) and a model file shows one by naming
its glTF material like it (ImportedModels convert; qmatch is built that way: 102 MB of models became 12 MB and 30 MB
of images). Open:

- **Models from Blender still embed their images.** The exporter writes them into the `.glb` even when the material
  has the name of one of the project - they are ignored then, but lie on the disk and travel with the file (6 MB
  limit). A tool or an import step of the editor that strips them (and offers "make a material of the project of
  this glTF material": write its images into images/, add the template) would close that.
- **A model's texture coordinates must fit the tile size** (they are the file's): a material made for shapes at 2 m
  per repeat shows on a model at whatever its UVs say, and the relief depth assumes they repeat every tile size.
- **The ground of a landscape** is materials of the project per place (docs/architecture.md, TerrainRenderer). Left:
  the light the ground throws up is still that of green ground (SkyLight.cpp kDayAmbientGround: warm enough for
  sand and rock, a little too warm for ice); the sound of steps knows the place but not its material (sand on the flat
  ground sounds like grass or earth, world/GroundSurface.cpp); relief (parallax) and glow of a material do not show on
  the ground; a map cannot paint which material lies where - the places follow slope, height, water and plants.
- **No compressed textures.** Every image is RGBA8 with mipmaps (a 2K picture 22 MB); BC7/ASTC would be a quarter. A
  material of three 2K images is up to 50 MB - the log line "Models and materials: N images in video memory" says it.
- **One draw per material, never culled**: the fixed mesh of all shapes of a material is drawn whole (and into every
  shadow cascade). Fine for the maps so far (600 boxes: +0.03 ms on an RTX 5080); a large map wants chunks.
- **What a material cannot say yet**: a turn or offset of the picture per shape (Unreal: world-aligned vs. per-face
  UVs), a second picture blended in (dirt, moss), anything animated (water, a screen) - fixed building blocks
  first, a graph of nodes only if they do not reach. Blocks (the 2 m grid), roads, structures and enemies cannot be
  covered with a material; a sphere wraps the picture around itself (stretched at the poles).
- **Limits**: an image of a material is sent only up to 2 MB (kMaxImageFileBytes) - a 2K PNG of a noisy picture is
  larger, JPG helps; more than 256 different combinations of images are not drawn (ModelRenderer kMaxMaterials).
- Not checked with a real mouse: dropping a material card onto a shape, the drop-down rows of the images.

## Games in 2D

**A game drawn only by its screen rune** (no map):

- Things that move on the screen, decided by the server (a 2D object with position, speed and image every player
  sees the same; today only lists of numbers travel, ScreenMsg, at most 4/s).
- Collision in 2D (boxes, circles, walls); the own figure predicted on the client (the sparse inputs of such a world
  have none).
- Frames of a sheet bleed a pixel into their neighbours when scaled: leave a border of one pixel.

**A map in 2D** (Scene::flat, "Pixelsprung"; game/FlatView, rules/SideScroller, editor EditorFlat.cpp):

- **Pictures**: the editor cannot draw a pixel picture; an object's picture has one frame; there is no asset
  "decoration" (trees are shapes without collision); a tile knows nothing of its neighbours; the editor's start shows
  the built-in figure; things without a picture are left out of the game; an image over 1024 pixels is halved.
- **Animation**: no state for an action of a character (a state "act" needs the moment in the snapshot); the wind-up
  of an enemy's blow in 2D is fixed at 0.95 s (kMonsterStrikeAt), a template cannot make it longer or shorter; a blow hits enemies only, the damage is a rule of the character, not a
  weapon; things of a map play only idle (no touched/opened/taken, no wind); only players on a map in 2D fall apart
  (fixed blood colours and pieces, remains gone when the figure is back); no editor page for the states of a picture;
  "Draw figure" of a screen rune shows the first cell of "stand" only.
- **Crates** are fitted into 0.8 m (uneven pixels), carry only at rest and lying on a side; fixed and loose crates
  look alike.
- **Boxes of mist** (AssetKind::Fog): the colour is shown as chosen (only graded) - no light of the sun, of torches or
  of point lights inside it, no shadows in it, the same at noon and at night (a rune cannot change colour or density
  yet: no node); its sides end hard where they meet open air (made for pits and shafts walled in); only boxes, turned
  about the vertical axis; on a map in 2D nothing (its depth has the haze of FlatAir).
- **Light of a map in 2D**: a scene sets its haze and the strength of sky and sun (Scene::air) but not the colours
  of the hours (FlatView::lighting); at most 16 lights in a view; overlapping lamps light by their mean direction. Decorations over 2 m shade the sun (a value of the object
  could say it).
- **Cost with the screen**: 3.4 ms of the GPU at 3840 x 2160 on an 890M (layers fill the screen; drawing at picture
  size and enlarging would end it). The light image never shrinks.
- **"This view as the picture of the project"** does nothing on a map in 2D (the grab is only on the way of 3D).
- **Crouching** has nothing to crouch under in Pixelsprung (decided: none wanted for now).
- **Jumping on an enemy is not predicted** (corrections of 0.2-0.6 m).
- **Drawing the ground of pixels in the editor** (EditorGround.cpp): no spline that stays editable, no layers (a shape
  is pixels once closed); selections are whole pixels only (no turning or scaling); objects on an island do not move
  with it; filling a hollow that touches the edge of the ground is refused. Not tried with a real mouse and keyboard.
- **The ground of pixels** (world/PixelGround): digging not predicted;
  physics crates do not collide with it; cut-off pieces do not fall; no tool digs harder materials faster, no shot
  digs; a figure in a deep shaft cannot climb out; enemies walk into shallow dug holes and stay.
- Not checked with a real mouse: dragging volumes and painting the ground in the editor; the camera's calm with real
  keys.

## Start time of a game with a world

About 1.1 s on the developer's machine (from 2.6 s): start of the GPU 0.2 s, the passes of a world 0.14 s, terrain
data, trees and upload about 0.5 s (could be prepared beside the start like the World). Server and client of a game
alone each make their World (trees and water computed twice). A
pipeline cache on disk brought nothing here (worth a look on phones).

## Smaller things

- The menus with a real gamepad and mouse (Esc, stick + A, a click on every entry; all examples, alone and hosting).
- "Max. FPS" in a menu steps through usual limits; only the engine's options page takes any number.
- **Weather**: rain has no splashes on the ground, no wet look of surfaces or puddles, and its sound is the same under a
  roof; the screen rune cannot read rain or mist (screen.sky has no outputs for them, only the API `time` says them).
  Rain stops only at the roofs of the own figure's obstacles (boxes, shapes, free structures near it), not at trees.
- **Guns and survival (left from the example "Funkstille")**: a project cannot bring sounds of its own (its shot is the
  built-in "strike_stone", its empty click "ui_click"); the muzzle flash and the bullet out of the barrel come with the
  shot's message - the own shot flashes after the round trip to the server (no prediction), a gun of a model file of
  its own has a guessed muzzle (0.25 of its size ahead of the fist; no muzzle point in a model); the rifle is held in one hand like the pistol (no two-handed pose, no aiming down the sights);
  no backpack or bedroll look for the figure; the transmitter cannot be heard (no looping sound at a place) and the tower has no blinking light (a light of
  the map cannot switch on and off by itself).
- **Figures** (rules/Race.h FigureShape): the shirt always has the color of the player; clothes are three kinds (no
  coat, dress, armor without an item), long hair and beard do not swing; the sprout is a finished figure of the
  engine (anime style, models/SproutModel), it does not fit into the building blocks - as data it would be a model
  with joints and cel shading of its own; an enemy with the look "Upright figure" has only a few of these values
  (skin, hair, eyes, width, stoop); cards of races and figures in the asset browser show an icon, not the figure.
- **Enemies**: the built-in looks are two (upright figure, brute); a figure has no worn items or weapon in its hand,
  body radius and height of a template do not follow from its look, and the camp at an enemy spawn point is one
  built-in picture (a project builds another one with structures at the place the node gives). Minimap and camp show
  one spawn point also when waves come from several.
- **Arena shooter (left from the user project "qmatch", a blockout)**: lights of a map are only torches (no colored or
  hidden light: the red glow of its abyss is paint); a shot has no sound of its own (see above), its impact is
  the same sparks on everything (no hole or mark that stays, no puff of blood on a player); no pickups of weapons, ammunition, health or armor that come back after a time (pickups of the map are taken
  once per match); no jump pads or teleporters as building blocks of a map (a rune can push and teleport, the map has
  no look for them); who fights whom the rules say with teams ("Set team of the
  player"; qmatch: everyone a team of its own) - computer players only go for the nearest one of another team they
  perceive (no sense for the leader, for revenge or for a fight already going on); what they perceive is simple: sight
  is a line of sight up to a distance (no field of view, nothing hides them in the dark), hearing a radius (no walls
  in between); a difficulty or kinds of computer players are up to the rules ("Behavior of a computer player", qmatch:
  rune "Bots" with a difficulty 1-5 on Tab) - no reaction time, no favorite distance per weapon, no strategy beyond roaming the spawn points; the WalkGrid of their ways leaves out live objects that move (a lift, a
  door) and knows no jumps across gaps; they do not pick things up on purpose. The table of the scores of qmatch is a
  screen rune that sorts the players itself every picture (a loop in a loop: fine for 32 players, a node "sort" would be
  simpler); the list of the package Standard has no columns of the rules, and the screen of a defeat lies over both.
  **Next for qmatch (asked by the user): the computer players are still too good.** The pistol shall spread: the
  faster one shoots one after the other the more (a spread that grows per shot and falls back over time), more while
  moving and still more while jumping or falling - for humans and computer players alike, as rules of the rune
  "Pistole". The building blocks are there ("Shoot projectile" input "Spread",
  "Player is on the ground"). Then make the computer players weaker: about 20 % worse (rune "Bots") - but check first how much the
  spread alone already does (they move and shoot at once too), and tune after it.
- **Content of a project**: "content installed" or everything sent - nothing in between yet: no cache of what a client
  downloaded once (it loads everything again on every join), no download of only the files a client lacks, no
  "send what is small, check what is large". The checksum is FNV-1a with 32 bits (enough to notice a different copy,
  no protection against a deliberately forged one).
- **Playing over the internet**: a host still needs a reachable address (IPv6 without a closed firewall, or a forwarded
  port), unless the project names a service like Steam (docs/online.md: friends only, no search among strangers, not
  for a dedicated server; tried so far with the simulated service only, not between two Steam accounts). The own search
  does not go beyond the own network; the join code holds only an IPv4 address of the own network. The search uses the
  broadcast of the main network interface: with several networks (VPN, virtual machines) others may not be asked.
- **Exported games** (docs/export.md): not signed, so Windows warns at the first start; only for the system the editor runs
  on; no installer and no update - friends get a new zip; the Linux side was written but never run.
- **Custom events**: they take values and give some back, but have no variables of their own (a helper value is still
  one of the rune) and cannot trigger themselves with values (the values are registers of the event, not of a call:
  LogicProgram checkEvents). Both need a stack of registers per call in LogicVm.
- **Layout of screen runes** (the nodes "Area", "Strip" and "Grid", logic/ScreenLayout): a list is not dragged with
  the finger (the bar is), scrolls only up and down, and all its cells are of one size - a cell cannot grow with its
  text. The other rows of the package "Standard" (add_menu in tools/menu_rules.py) and most pages of Cannon Balls still
  compute their places.
- **Scripts** (docs/scripts.md, logic/Script): the mistakes the compiler names are English in every language. Errors while
  playing reach the editor only from a match played inside it (not from a window of its own or a server), and only
  screens change in a running match (and values of templates). Suggestions know no types: fields of a table a function returns are not
  offered. Rules and screens can be a script; characters and
  cameras would need their variables per player and the prediction to run the script again (LogicVm is copied there).
- **Values of templates in the running match** (Server::changeTemplates) reach only a match played inside the editor; for one
  in a window of its own or with two players there is the server API `template`. Characters and cameras have no event
  "Templates changed" (they read at the moment of use). Images and model files a match has not loaded, landscapes, plants, materials
  and boxes of structures come with the next start.
- **Runes as text**: large rules and screens are scripts (Cannon Balls has no generated runes any more), but the runes of the
  built-in examples still come from Python scripts (tools/*_rules.py): the .rune file is made for the editor (places and
  node numbers). A readable text form could be compared and merged.
- **Tests of a project**: Cannon Balls has test programs of its own in C++ with a rebuilt server and screen; a generic
  one (run the runes of a project, press, wait, compare variables) is missing, and so is an automatic Windows build.
- **Screen runes, small gaps** (met by the lobby of Cannon Balls): the date of a save is one text "2026-12-22 08:46:20"
  (no separate day, none in the form of the player's language); text fields of a menu are square, with a square focus
  outline (no corner radius as "Draw button" has); "Buttons by keys" leaves out the editable texts of the HUD; the
  overlay with frame times cannot be left out of a test picture.
- Snapshots of a full server: with all 32 places taken a `SnapshotMsg` has about 1650 bytes, more than `kMaxPacketSize`
  (about 25 players fit). The check at the top of Protocol.cpp counts only the older fields of a player. Send the players
  in two messages or leave out what is at rest.
- The choice of a gamepad goes by the order of the buttons (ScreenGraph::moveKeyFocus, Ui): a button that appears or goes
  shifts it to the button after it. Runes draw such a button last; the choice could stay with node and number instead.
- `test_templates` ("who joins later sees it fall") fails now and then on Linux: with 15 % of the packets lost the second player
  can need longer to join than the piece falls. Let the piece fall further or let that player join again.
- **Temporal upscaling (FSR, DLSS)**: prepared, not built in. `Renderer::setMotionVectors` makes the motion vectors and
  `upscalerInput` hands out everything they ask for; `upscalerJitter` gives the offsets. What is left: the library itself (a new
  dependency: ask first) between scene and post-processing, mipmaps of the textures sharper by log2(size / output), a mask for
  what has no motion (water, particles, glass, plants in the wind, figures bent by the CPU), and for a game in 2D the sky and the sea
  behind the ground in depth, which are drawn on their own.
