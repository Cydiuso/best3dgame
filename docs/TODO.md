# TODO – open work

What is left to do, so that a later session (or another chat) can pick it up. Keep it current: strike what is done
(delete the entry, the git history remembers), add what a task leaves open. Short entries: what, why, where to begin.

The long goal behind most of it (CLAUDE.md rule 11): **the engine is generic.** A game – its rules, its HUD, its
menus, its look – lives in its project and is made of building blocks any project can use. Whenever something of one
kind of game sits in C++, it is a missing building block.

## Done so far (for orientation)

- The defense left the engine in four steps (rounds and vote, nexus, beds and building pieces, items/recipes/gathering),
  then the settings of a world (CLAUDE.md rule 11).
- The menu of a match (Esc) is always a screen rune: event "Draw the menu", nodes of the category "Menu", pages
  ("Page of the menu"), options as rows "Draw a setting" (Game::setting), the connection as texts with placeholders
  and "Session", the look by "Colors of the menu". The engine has no menu in C++ any more – a project without one and
  the bare valley get runes of the built-in package "Standard" (Game::menuGraph). Pages of the engine a menu opens (key
  bindings) are drawn in its colors.
- A rune is made of runes: it uses them (Rune::uses) or runs them as building blocks with values ("Run a rune": the
  pins are the variables the rune marks as input/output, text variables, and its exits as flow pins). Packages hold runes for several projects
  (folder "packages" beside "projects", built in: assets/packages/standard) - a package is no project. The menus of
  the five examples are put together from the building blocks of "Standard" (33-55 nodes each instead of ~100).
- Language files of a project (lang/CODE.txt) translate the texts of its screen rune; the package "Standard" is English
  with a German file.
- What the game draws into the picture are parts a screen rune shows ("Show a part of the built-in HUD", the runes
  "Hud" and "Basics" of the package "Standard"); the switch "built-in HUD" of a screen rune is gone.
- The lines at the top left: only the performance in a project (Game::drawPerformance).
- The page "Screen" of the editor arranges the screen rune with the mouse (EditorScreen.cpp).

## A project without a world (the empty project) - what is still there

A new empty project has no map and "landscape none" (Project::hasWorld): no valley, no trees, no tree models, no
model files of the engine, no items of another project, no HUD; the picture is its screen rune. Decided by the user
(2026-12-10): "Freies Spiel" is no base for new projects (the defense has all of it; since 2026-12-11 there is no free
play at all), and an empty project must leave nothing of other projects, also nothing loaded in the
background. Still there in such a world:

- **Every player has a figure** on the server (position, health, a faction, a bag) - nobody sees it. Its traffic
  is gone (done): in a world without a landscape the client sends an input only when its keys or an action
  change, otherwise 4 times a second, the server snapshots 4 times a second (NetClient::sendInput sparse,
  kScreenSnapshotInterval). TicTacToe with one player: 4 instead of 60 packets a second to the server (0.3
  instead of about 3.6 KB/s), 4 instead of 30 snapshots back (0.5 instead of about 3.6 KB/s; the numbers before are
  those of the former free play, which sent at the same rates, its snapshots a bit larger). Done (2026-12-15): no
  forest message in a world without trees, no resources message without gathering spots, no structures message
  while no structure ever existed (Server::structuresEver_). Left: the match message (1/s), the inventory (1/s per
  player) and the figure itself on the server (a world of screens could have players without one: health, faction
  and bag only where a project uses them) - looked at on 2026-12-15 and left as it is, because what remains is
  small and the figure's data are used: a snapshot entry is about 59 bytes (4/s: about 0.24 KB/s per player for
  every client); the graph of the character runs inside simulatePlayer and the keys of its actions are told apart
  there (PlayerState::actionsHeld, Server::stepClient), so the step cannot be left out; health, lives, the time until
  a player is back, the bag and the sides may be used by a project without a world ("Defeat player", "Own defeat",
  items, "sides factions"), and the messages "X defeated Y" come from the entries of the others - a world without a
  landscape cannot tell which of them its project uses. What could still go: the movement in the flat World (no
  cost anyone sees) and the position in the entries (a new format of the snapshot, about 32 of the 59 bytes); worth
  it only together with a project's own statement that it has no figure. Not tried: the keys of a character's actions in such a world (they go with the
  commands where the keys change - a press and its release are each sent at once and three ticks long).
- **A world without a landscape still has the flat World of the rules** on server and client (heights, positions
  of the figures; made in 5 ms). The game builds and uploads no ground for it (Game::finishWorldLoad; it is never
  drawn: FrameData::screenOnly), the server prints "Generating terrain ..." only for a world with a landscape.
- **The renderer makes nothing of a world for a game of screens** (done: Renderer::init makes device, swapchain
  and HUD; Renderer::createScene - passes, pipelines, images of the scene, shadows, probe, ground textures, cloud
  noise - runs at the first upload of a part of a world or the first frame that shows one, and logs who asked).
  The sounds went the same way: each is made when it is first asked for, on another thread (SoundBank::want,
  get) - a game of screens has the two clicks of the interface, a world asks for all of them when it is first
  heard (GameAudio::startAmbience; the game starts that beside its start when it knows a world comes). Left: a
  sound the node "Play sound" names for the first time in a game without a world is missed once (it is made
  then). Done (2026-12-15): a project brings its own sounds (WAV in its folder "sounds", sent with the content;
  GameAudio::useProjectSounds). Missing: the editor lists no sounds (no tab, no preview, no choice in the pin
  "Sound"), a built-in example cannot bring one (they come only from a folder on disk), a screen rune plays no
  sound (the title screen has none), no OGG/MP3 (a new library: ask first), and the sounds of a match stay in memory
  until the game ends (the mixer keeps pointers to them; a few MB per project played).
  A game the editor starts as a program of its own shows its first picture after about 0.45 s, of which 0.2 s
  are the start of the GPU and 0.1 s the font and the start of the game. A real resize of the window after the
  change to Renderer::onWindowResized (no new swapchain when the surface kept its size) was not tried by hand.
- **The main menu of the engine shows the valley** (the game started without a project): it is the engine's
  launcher. A game started with its project alone shows the title screen of the project instead and loads no
  valley when the project has no world (Game::loadTitle, bareTitle) - see "A title screen of a project" below.
- **The bare valley alone** loads the valley twice at its start (the background of the menu, then the same valley
  without an area: Game::startLocal).

## The start of a game with a world - what was done and what is left

Measured on the developer's machine (Radeon 890M, visible window, `--menu --frames 20`): the valley behind the main
menu was loaded 2.6 s after the start, now after about 1.1 s. Done: the model files of the engine are read on
another thread from the start on and their textures decoded in parallel (preloadImportedModels), the valley of
the main menu is computed beside the start of window and GPU (Game::prepareWorld), the heights of the terrain
(most of a second on all cores) are kept in the user's data (cache/heightmap-SEED-....bin, 16 MB, the newest four;
Heightmap::loadCache takes a file only if 256 points computed anew are bit for bit what it holds), and the window
of the game appears with its first picture (Window::setShowLater, reveal - Windows only: SDL shows it at once).
Left:

- **A pipeline cache on disk brought nothing** on this machine (tried: the passes of a world take 135 ms with and
  without it - the driver keeps its own) and was taken out again. Worth a second look on a GPU whose driver keeps
  none (phones).
- **The rest of the 1.1 s**: start of the GPU 0.2 s, the passes of a world 0.14 s, terrain data, trees and their
  upload about 0.5 s (World, Terrain::buildRenderData, Renderer::uploadWorld) - the terrain data could be prepared
  beside the start like the World itself.
- **The server and the client of a game alone each make their World**; the cache makes the second one cheap, but
  trees and water are still computed twice.
- The mouse of a game whose window appears late (capture at the start) and the editor starting the game minimized
  were not tried by hand.

## Next steps towards the generic engine (in this order)

1. **No free play.** Done (2026-12-11, decided by the user: "only an empty project, no free play"): free play was
   once the engine, then the built-in project "Freies Spiel"; it is gone. Every new world plays a project (the menu
   "New world" has no game mode any more), a world without a project (mode 0: older worlds, a server or a test run
   without --mode 1 / --match) is the bare valley from the seed (Project::bareValley: no items, no rules, no sides;
   menu and HUD of the package "Standard"; the API says "mode":"none"). The engine has no items at all (an empty
   catalog where no project names one); older save states that named the items of free play by number start with an
   empty bag, an older project without "features" gets no items, recipes or gathering spots any more (only the
   structures). What is left:
   - **The bare valley alone runs without a server** (Game::startLocal, Mode::Local: its own forest, inventory and
     save state, localStore_; the computer opponent and the combat it had are gone). It stays because a test run
     with --screenshot is reproducible only alone (fixed 1/60 s per frame; a server inside the game runs in real
     time in a second thread), and a world without a folder (a test run, a world code, `--scene` from the editor)
     has nothing a server could open. To delete it the game would need a server it steps itself.
   - **WorldSettings::mode** stays (0 = no project) - it could become "the world names no project".
   - **The computer opponent** is a computer player now (done 2026-12-15: the NPC of its own is gone - its fixed
     name "... warrior" and its race by faction too; "opponents N" keeps N computer players of the rules, and a
     computer player on foot goes for the players it may hurt, Server::fightAsBot; done 2026-12-15: around
     structures in the grid it walks the way of a flow field to its goal, rules/Pathing.h, built anew each second or
     when the goal moved 4 m, only near structures - about 0.5 ms, one computer player per tick). Left: it uses no actions of its character in a fight, does not attack a wall that
     closes the way, and it takes the first character of the project. Factions are (done 2026-12-11: templates "faction" with name,
     color and camp by direction and distance, rules/Faction.h); a spawn point of the map named like a faction is its
     camp (done 2026-12-15: Project::factionCatalogOf with the map, Scene::spawnNamed - the editor has no choice
     "camp of" for it, the name is the link), and no built-in project uses factions or an opponent any more. (Done 2026-12-15: decoration
     leaves out small stones and branches only where the world has gathering spots - buildProps collectibles -, not
     by the mode; the death screen counts the seconds the server says, SnapshotPlayer::back.)
   - **Chopping, firewood and flying** (done 2026-12-15): felling needs an item of the project that fells trees
     (ItemDef::chops, Server::handleChop), so trunks and firewood come only where a project has one; a billet gives
     the project's item from trees and its hint names it. Flying (F4, a debug key) is a line of the character:
     "no fly" turns it off (the server takes kButtonFly away, the game does not offer it; editor: "Flying with F4") -
     Rennen, Sprunglauf and Pixelsprung have it off. Left: the trees of the valley stand in every world with a
     landscape (that is the engine's world, not a rule); the words of the hints about trees and trunks are the
     engine's unless a rune words them (node "What the key does ahead", 2026-12-15).
   - **The debug panel (F2)** has nothing of a match any more (done 2026-12-13: it shows only what the world has; the
     buttons of the defense - next phase, all enemies, restart, resources - are a page "Debug" of its menu, nodes
     "End the phase now" and "Start a new match"). The action DebugMatch and `--debug-match` (tests) keep
     only what any match has (2026-12-15: 1 phase, 2 enemies, 3 restart, 4 the pouch, 7 half health); walling in a
     structure and bringing enemies close went to the server API, which a test reaches by `--server "..."` (lines
     for the console of the own server; the console of best3dgame_server runs every API command too).
   - **The main menu's page "Character"** has only the name now (done 2026-12-15: the four cards of the built-in
     figures are gone); races and factions are the project's (templates "race" and "faction", 2026-12-11) and a
     screen rune lets the player choose them in a world (nodes "Races to choose", "Choose a race", "Sides to choose",
     "Choose a side"; actions ChooseRace and ChooseSide, the server checks; API `race ID LOOK`; Verteidigung: page
     "Race" of its menu, the row ("choose", ...) of tools/menu_rules.py). The title screen of a project offers its races too
     (done 2026-12-15: Game::titleRaces_ from its templates; "Choose a race" there sets the wish race_ the game
     brings to the server - a player who has a save state in that world keeps the race saved there; Verteidigung:
     "New game" > "Race", title_pages(races=True)). Left: the model viewer shows figures without equipment (there are no items without a project).
   - Tests in docs/testing that equipped the items of free play alone (--equip 28 for a torch, --chop) need a world
     of a project with such items now (--world W --match --project Verteidigung).
2. **The built-in HUD as building blocks, further.** Done: everything the game draws into the picture is a part a
   screen rune shows (1 to 11: vitals, map, resources, marks, death screen, list of the players, messages, chat,
   build mode and recipes, crosshair and names); there is no switch "built-in HUD" - the runes
   "Hud" and "Basics" of the package "Standard" show the parts, a project without a screen rune gets "Hud"; parts 1
   to 3 can be placed ("Draw a part ..."). Missing: a part is one block - its look (colors, how many slots, the
   shape of the map) is the engine's; parts 4 to 11 cannot be placed; of the parts only the death screen has the
   nodes to draw it oneself ("Own defeat"), and the list of the players, the messages and the chat (done
   2026-12-11: "Lines of the game", "Player in the list", {player}/{message}/{chat} in "Draw text"; the ping of the
   others is not known on a client, a text color cannot come from a number). Done (2026-12-15): the package
   "Standard" draws the list of the players, the messages and the chat itself (its rune "Lines", node "Draw a line of
   the game": a line in the look of the game, fading and broken into lines, its height to stack them; "Lines of the
   game" says whether the key of the list is held, whether one types and where the messages end); part 12 keeps only
   the line where the chat is typed - it stays the engine's. Older runes that show parts 6 to 8 still work.
3. **More kinds of pins for building blocks.** "Run a rune" passes numbers, truths and texts, and a building block
   hands flows back (its nodes "Run an exit" are flow pins of the caller: what a button does). Done
   (2026-12-11): an exit gives its flow the outputs of the block as they are then (the block sets the row that was
   clicked, then runs the exit). Done (2026-12-15): a variable may be a player, a place or a vector (file "variable
   NAME player|place|vector 0", editor "Kind"), so these are pins of a rune too; they start empty, are no lists and
   are neither saved nor shown to a screen rune (their numbers mean nothing outside the run); a character rune has no
   places and vectors. Done (2026-12-15): enemies too (\"variable NAME enemy 0\"); an input of these kinds that a
   caller leaves open is empty in the rune (nobody, no enemy, 0) instead of an error; a list marked as a pin is a text
   input of "Run a rune" that names a list of the caller - copied in before it runs (in) or back afterwards (out), as
   many entries as both have; an output list is copied back at its end and at every exit (done 2026-12-15).
4. **The other screens the engine draws for a game** (src/game/GameUi.cpp) are parts a screen rune shows or
   leaves out now (see 2), and a project without items has no bag. Done (2026-12-14): the choice of a figure - its
   figures are templates "Figure" of the project, a screen rune draws it (nodes "Figure choice", "Figure to choose",
   "Choose a figure", "Draw a figure to choose"; the rune "FigureChoice" of the package "Standard"); the engine keeps
   the keys that move it and the row of models in a world in 3D (Game::appendChoiceModels; a project cannot place
   them). Done (2026-12-15): the cards of "FigureChoice" are buttons too (a click
   chooses, the mouse over one shows it; the mouse is a pointer while the choice is open: Game::pointerMode). Open
   there: the screen page of the editor shows the choice open ("Shows: the figure choice", 2026-12-15) but with
   pictures in 2D only (no models; vehicles without a picture) and without the keys of the player; a rune of an
   older file that showed part 10 itself instead of using "Basics" has no choice now. Done (2026-12-15): the server API and
   the node "Set the figure of a player" count as a choice (Server::setFigure: chosen), the player list says so
   (PlayerInfo::chosen) and the player's own choice closes. Done
   (2026-12-15): the death screen is the rune "Defeat" of the package "Standard" ("Own defeat" says where the figure
   comes back and whether someone defeated it, {camp} names the side, "Draw text" has a font; part 5 stays for older
   runes; the HUD of a figure stays bright above its darkened picture, the engine's darkened it too). Done
   (2026-12-15): a side view has no marks of the engine any more - the badge of the double jump and "Ziel erreicht!"
   are nodes of the runes "Hud" of Sprunglauf and Pixelsprung ("Own power", "State of the match": Won/Lost). Done
   (2026-12-15): the marks of a match in 3D (health bars above enemies and damaged structures, the hint to rest in a
   bed) are the rune "Marks" of the package "Standard" (nodes "Marks of the match", "Mark of the match";
   Game::fillMarksFrame); "Hud" uses it instead of part 4 (older runes still show it); the bars no longer fade with the
   distance (a bar has no opacity). Done (2026-12-15): the action bar and the panel of the build mode are the runes
   "Actions" (Hud uses it) and "Build" (Basics uses it) of the package "Standard" (nodes "Actions of the match",
   "Build mode", "Draw an action icon"; {build_name}, {build_cost}, {build_problem}); a rune that reads one of the
   two nodes draws that itself (ScreenGraph::drawsActions/drawsBuild: parts 3 and 9 leave it out; older runes keep
   the engine's); the key in a button has no dark ground any more and a hint does not pulse (a rune has no time
   curve for a color). Done (2026-12-15): the recipes in the character view are the rune "Craft" of the package
   "Standard" (Basics uses it; event "Draw the character view", nodes "Recipes", "Recipe", "Craft", "Draw an item
   icon"; {recipe}, {recipe_needs}, {recipe_missing}; "Draw text" has a width at which it is cut); a rune with the
   event draws them itself (older runes keep Game::drawCrafting). Done (2026-12-15): health, stamina and the quick
   bar and the pouch of resources are the runes "Vitals" and "Pouch" of the package "Standard" (building blocks
   "Hud" and Pixelsprung's HUD run; nodes "Health and quick bar", "Slot of the quick bar", "Pouch of resources",
   "Resource of the pouch"; "Draw box" has a border). The game lays them out as before (Game::vitalsLayout,
   pouchLayout: icons of whole pixels) and hands the places to the rune, so they look as the engine's did - checked
   pixel by pixel at 50, 100 and 130 %; a rune that reads one of the nodes draws that part itself
   (ScreenGraph::drawsVitals/drawsPouch: parts 1 and 3 leave it out, the messages stay above, the action bar left of
   the pouch). Still the engine's look: parts 1, 3, 4, 9 and drawCrafting for older runes, drawPlayerList, the
   notices; the minimap (part 2: a picture of the terrain rendered for it, which a rune cannot draw - a node for
   it would only place it, as "Draw a part ..." already does); the line where the chat is typed. Done (2026-12-15):
   the cross in the middle is the rune "Aim" of the package "Standard" (Basics uses it; node "Target ahead", {target}
   and {target_hint}; Game::aimTarget finds and words what it aims at, ScreenGraph::drawsAim: part 11 leaves out the
   cross and keeps names, damage numbers and the red edge of a hit). The words of the hints are the
   engine's (trees, firewood, trunks and gathering spots), but a rune may word them itself (done 2026-12-15: node "What
   the key does ahead" - pick up, chop a trunk, mine, attack, fell, with its numbers; the names of trees, firewood and
   trunks stay the engine's, they are things of its world);
   only the cross was compared pixel by pixel, the lines below it (a tree, a gathering spot) not seen. The character screen (ui/CharacterScreen) opens only where the project
   has items (Game::openCharacter) and names the faction only where it has sides (WorldSettings::factions); which
   races and factions there are a project says (templates "race" and "faction"), and its screen rune lets the player
   choose them (nodes "Races to choose", "Sides to choose"). Done (2026-12-15): the page leaves room for its list of
   recipes (CharacterScreen::draw leftRoom: the two columns of slots move closer to the figure, the hints below
   stand between list and bag and get smaller where they are wider) - before, at an "Interface size" of 130 % on a
   screen of 16:9, the list was left out and nothing could be crafted by hand. Done (2026-12-15): what does not fit
   its height pages on ("»" in its title, the variable RecipesFrom of the rune Craft; after the last page the first
   again). Open: at 130 % the list is narrow (names cut short).
5. **A title screen of a project** for a game started alone (`--project X`, later an exported game) - built:
   the event "Draw the title screen" (ScreenGraph::drawTitle, drawn like the menu with its pages, colors, buttons and
   settings), the nodes "Start a world", "Join a server" and "Draw a text field", Game::loadTitle /
   drawTitleScreen / startTitleWorld, the titles of all five examples (tools/menu_rules.py: menu(..., title=[...]),
   title_pages for a game with a world: the valley behind it) and the choice "Shows: the title screen, page N" on
   the page "Screen" of the editor. Its images and circles: Game::loadTitle reads the image files the rune names
   from the folder "images" of the project (titleSprites_) and puts them back into the renderer when a match is
   left (the match brought those of its content). The main menu of the engine stays its launcher. Missing:
   - A title screen for a world chosen in the engine's menu ("New world" of a project with one still plays at
     once).
   - Done (2026-12-15): behind the title stands the project's map in 3D, seen from its first start point (from the
     side as its camera when its character jumps and runs: Game::titleMap_, titleSide_, loadMenuWorld); a map in 2D
     is drawn behind it as its level of pictures without a figure (done 2026-12-15: Game::drawTitleFlatMap, titleFlat_
     with a small world of its own for the heights; the title's images are then all pictures of the project), and the
     node "Camera of the title" puts the camera elsewhere (x, y, z, turn, pitch; on a map in 2D x and y). Done (2026-12-15):
     the map in 2D behind the title shows its pickups and its enemies standing at their places (their idle pictures,
     looks of their templates: Game::titleEnemies_). The camera node was tried in 3D too (2026-12-15, a copy of
     Sprunglauf: place, turn and pitch move the picture). Open: the enemies behind a title do not walk, and the hour
     of the map stays.
   - Done (2026-12-11): "Draw a setting" with the key "world:NAME" shows a setting of the project on the title
     (Game::setting, titleSettings_/titleOptions_), "Start a world" plays what was chosen (the title of
     "Verteidigung" has a page "New game" for it: menu_rules.py title_pages(settings=...)).
   - Done (2026-12-15): the saved worlds of the project ("Saved worlds", "Saved world", "Continue a world", {save},
     {save_played}; Game::readTitleSaves), "Start a world" with "New world" takes the next free name
     (freeWorldName). Verteidigung: "Continue" lists the last five played, "New game" always makes a new one.
     Done (2026-12-15): the list pages on ("More saved games" after five: a variable of the rune holds the first
     place), says "No saved games yet." while it is empty, a switch "Others can join" hosts the world it continues,
     and a switch "Delete a game ..." asks on a page of its own before the node "Delete a saved world" deletes it
     (Game::deleteTitleSave: only a world of the title's project in the folder of the worlds). All of it are rows of
     tools/menu_rules.py ("saves", "open", "delete", "confirm") a project's title may use; Verteidigung's does.
   - Done (2026-12-15): `{field NAME}` in a text writes what was typed into the text field NAME (ScreenGraph
     filled), on any page and in any menu of the rune.
   - Not checked: the titles with a real mouse and gamepad (the test clicks them by script).

## The page "Screen" of the editor: what is still missing

Built: the screen rune in several shapes and sizes of the window, with its menu on a page; a click picks the node
that drew a thing, dragging/arrow keys/numbers move it, the anchor can be changed, the panel shows all its other
fixed values (text, size, color ...), "Add" puts a new thing in the middle (on the page of the menu shown), Del
removes the picked one (EditorScreen.cpp). Missing:

- "Add" offers the six things a screen rune draws, not the building blocks of the packages (a menu entry "Entry", a
  row of settings) and not a new page of the menu.
- No snapping to other things or to the edges, no guides, no multi-selection, no resizing by handles.
- The preview knows only the start values of the rules: no way to try other values (a countdown, a full bar, a won
  match) or a hosting session for the connection page. The settings rows show their keys instead of real values.
- A thing whose place is computed (a connected pin, a loop like the board of TicTacToe) cannot be moved: the page
  says so. A loop draws many things from one node - they are picked together.
- **Things on the screen as assets (the fields of TicTacToe)**: possible, but it is a second model beside the nodes –
  a "screen scene" of placed elements (a template of a base type "screen element": box/image/text, clickable, a
  number), which runes address by name ("Set text of element", "Element was clicked"), like objects of a map. Worth
  it for games on the screen with many pieces (cards, boards, inventories); not for a HUD. It would be this page with
  a list of elements instead of nodes. Until then a board is a loop of "Draw button" (as TicTacToe does).

## Menus: what is still missing

- **The translations of a project cannot be edited in the editor.** A project's lang/CODE.txt is read, kept and
  written again (Project::Language::own, done 2026-12-13), but whoever builds a project writes it by hand; the
  editor has no page that lists the texts its screen runes draw and lets them be translated.
- **Packages in the editor**: the project page lists them (checkbox, their runes with "Open" and "Make it my
  own", "New package" from a folder of runes); a new empty project uses "Standard" and has a screen rune that uses
  its menu. Missing: the runes of a package are not in the asset browser, a package cannot be renamed or deleted
  there, its language files are not copied by "New package", packages of packages are not loaded (one level), no
  version. Undo does not reach a package (its runes are no part of the project's history).
- **The key bindings are still a page of the engine** (drawn in the colors of the menu). As a building block: "Draw
  a key binding" (a row per command or action). Done (2026-12-15): while a world is played the page shows only the
  sections its project uses (building only with structures players place, the quick bar only with items); in the
  main menu all. Walking always: a character rune reads those keys ("Input") also without a world. Left: single commands inside a section (the row
  "attack, fell a tree, build" names all three in every project).
- **Menus**: done (2026-12-15): the key of "Draw a setting" (and of "Value of a setting", "Change a setting") is
  chosen from a list in the editor - the keys of the program (ScreenSettings::kKeys) and "world:NAME" of the
  project's settings. (There now: a box with a border, the serif font of "Draw text", text that wraps with its height as output, a text field, "Value of
  a setting" and "Change a setting", "Mouse wheel over an area" for a list that scrolls - the recipes of "Craft" do.)
- **The examples are German in what is theirs** (HUD texts, names of phases, templates and settings, what the rules
  announce in the chat); only their menus follow the language of the player (the words of the package "Standard").
  To translate the rest: language files per example (parseExample has no embedded lang yet) and, for the texts the
  rules send, packed texts the client translates with the project's file as it does with the engine's.
- **The editor does not write language files** and has no page for them; they are edited as files.
- **Existing copies of the examples keep their old screen rune** (e.g. the user's `projects/Sprunglauf`): they get
  the menu of the package. The editor could offer "Take the runes of the example".

## Sharing building blocks: decided so far

Packages are the only way: a project names the packages it uses, never another project (the user wanted a way of its
own, like plugins/extensions). A package is referenced, not copied; the server needs it installed and sends the
merged graphs to the clients as before. Open: no version, and a package holds only runes and language files
(templates, images, models: later). Pins of "Run a rune" are numbers, truths and texts - no players, places or
vectors yet. Names of
pins show as they are written (they go through tr() in the editor: a test run with --lang reports them as
untranslated). Not wanted: code plugins (DLLs/scripts) – they break "the server is authoritative, the client
predicts with the same rules", the two platforms and the phone; runes are the extension language.

## Games in 2D: what is there and what is missing

There: a screen rune draws texts, boxes, bars, circles, buttons and images of the project; an image can be turned,
mirrored and cut from a sprite sheet (columns x rows, frame), the math node "Frame of an animation" plays one; a
world without a landscape sends a few packets a second (inputs only when keys change, snapshots 4 times a second).
Missing for an action game in 2D (a jump and run, a shooter seen from above):

- **Things that move on the screen, decided by the server**: a 2D object with a position, a speed and an image,
  that the rules create, move and remove and every player sees the same (today only lists of numbers travel:
  ScreenMsg, at most 4 times a second in such a world - fine for a board, not for something flying). The live
  objects of a map (scene/LiveObjects, ObjectsMsg) are the 3D form of it; a 2D form could share their messages.
- **Collision in 2D**: boxes or circles that hit each other, walls of a level (the side view of the rules,
  rules/SideScroller, does that for figures in 3D - it is the model).
- **The own figure in 2D** of a game drawn only by its screen rune (no map): keys move it at once on the client
  (prediction) - with the sparse inputs of such a world there is none (a map in 2D sends every input and has it).
- An image's frames bleed a pixel into their neighbours when scaled (linear filtering in the atlas): leave a border
  of one pixel around each picture of a sheet.

**A map in 2D** (Scene::flat, scene line "view 2d"; the example "Pixelsprung") is the way for a jump and run: the
level is a map of blocks (tiles of 2 m), enemies, pickups and crates in the plane x/y, drawn flat of pixel pictures by
game/FlatView (no world in 3D); figures move with the side view (rules/SideScroller: predicted, server-authoritative),
crates with Jolt held in the plane. The editor edits it in the same 2D view (EditorFlat.cpp). Left open there:

- **Pictures**: every object of a map may name an image of the project (SceneEntity::picture, the editor's "Picture
  in 2D"), a character one with four frames (CharacterStyle::picture), the map up to three backdrops (Scene::backdrops, far to near). Left:
  the editor cannot draw a pixel picture (a .pix file is written by hand or a PNG imported); an object's picture has
  one frame (no animation of its own); a decoration is a shape without collision that shows a picture (there is no
  asset "decoration" of its own: Pixelsprung's trees and bushes are such shapes); a tile of a block knows nothing of its
  neighbours (edges and variants are chosen by whoever builds the map - tools/jump_level.py does it); the start in the
  editor shows the built-in figure, not the picture of the character. What has no picture of its own (a tree, a model,
  a shape ...) is still left out of the game (the editor frames it). A PNG has one frame (a figure's is cut into four);
  an image larger than 1024 pixels is halved and blurred (fine for a photo on a screen rune, not for pixel art).
- **Animation of the pictures of a map in 2D** (game/FlatView; lines `anim` and `hand` of a pixel picture,
  renderer/image/ImageFile.h; how to draw and review it: the skill .claude/skills/pixel-animation). The engine picks
  the states stand, walk, run, rise, top, fall, land, crouch, crawl, attack, hurt, defeat of a figure, idle, move, hurt, defeat of an enemy
  and idle of anything else of a map; a picture says its cells, their times or the way per cell, and where the hand
  is. Left open:
  - a blow ahead is the only thing a figure does that others see as a moment (the state attack, from the counter of
    blows); no state for an action of a character ("Bereit") and none for a wind-up of an enemy: on a map in 2D
    enemies only patrol (ServerMatch). A state "act" needs that moment in the snapshot (or a message);
  - a blow ahead hits enemies only, not other players (it pushes an enemy back: attack_push); the torch is the
    character's light,
    not an item - the damage is a rule of the character, not of a weapon;
  - things of a map play only their idle by the clock: no state for being touched, opened or taken (a chest, a door,
    a lever), no wind for grass or flags;
  - the built-in figure has no walk (its run shows at any speed) - a picture may bring one;
  - falling apart ("Defeat player" with "Falls apart", FlatView::burst) is only for players on a map in 2D: enemies
    cannot burst, a world in 3D shows nothing of it, the blood has fixed colours and the pieces a fixed cut (a
    picture cannot say its own pieces); the remains do not stay after the figure came back;
  - the editor has no page that shows or edits the states of a picture (they are lines of its file);
  - the screen rune's "Draw figure" shows the first cell of "stand" only.
- **Crates of a map in 2D are not drawn pixel for pixel:** their picture is fitted into a square of 0.8 m (6.4 picture
  pixels - FlatView::crate), so an 8 x 8 crate comes out with pixels of uneven size, and loose ones turn freely. A
  crate of 1 m, a picture of its own size drawn as it is, or turning in steps would keep the grid.
- **The haze of the depth of a map in 2D is fixed in the engine** (flat.frag haze: where it begins, how deep, its
  colours and thickness): a scene should be able to set it (or turn it off) - values of the scene, shown in the
  inspector. **Light in 2D**: the light of the hour is the engine's (FlatView::lighting); a scene could set its
  colours. At most 16 lights in a view (FlatLayer::kMaxLights; the farthest lanterns are left out). Where
  several lamps overlap, a surface is lit by their mean direction (the light image holds one direction per picture
  pixel, FlatRenderer) - exact for one lamp. **Drawing the map costs with the screen**: 3.4 ms of the GPU at 3840 x
  2160 on an integrated 890M (0.4 ms with the light at 720p; the light itself 0.1 ms at 3840 x 2160) - sky, three backdrops, tiles and
  the haze fill the screen layer over layer, and the haze works out its mist per pixel of the screen. Drawing the
  whole map at the size of its picture pixels and enlarging it would end that, but the view then moves in whole
  picture pixels (today in pixels of the screen); cheaper first steps: the haze from the light image, the sky and
  the far backdrops in one quad. The light image of a view grows with it and is never made smaller (RGBA16F, two
  fields of picture pixels: 0.9 MB for a window of 720p, tens of MB only for a view of thousands of picture pixels -
  the editor zoomed all the way out on a large screen). **"This view as the picture of the project" does nothing on
  a map in 2D** (the editor says "open the scene"): the renderer grabs a picture without the interface only on the
  way of a world in 3D (RendererFrame recordPostAndHud); the way of a screen alone would have to grab after the
  layer of the map (Renderer::recordOverlay). Decorations taller than 2 m (trees, pillars) shade
  the sun on the ground (FlatCast::Tall), lower ones do not - a value of the object could say it instead of the
  height of its picture; figures and enemies are not darker under a tree (kept readable on purpose).
- **Crouching has nothing to crouch under yet**: a figure in the side view crouches with the key down (rules
  crouch_height 1.25 m, crawl_speed 2 m/s), but blocks are 2 m - a ceiling between 1.25 and 1.8 m above the ground
  needs a shape or a block placed off the grid, and Pixelsprung has none; nothing flies or shoots at head height to
  duck under either. The 3D figure bends its knees (PlayerAnimation::crouch); the sprout only leans and bends them a
  little (its feet leave the ground somewhat).
- **Jumping on an enemy is not predicted**: the server decides the stomp and its bounce (ServerMatch), the client
  learns it with the next snapshot - a correction of 0.2-0.6 m each time (the largest of a run of the bot). Predicting
  it needs the enemies where the server has them (the client shows them a moment late).
- **Crates carry only at rest** (world/PropPhysics standTops: a sliding one is where the client's own physics has it,
  not where the server's is) and only lying on a side (less than 20 degrees from it). A fixed crate looks like a
  loose one (only its own picture tells them apart); a patrol turns only at a crate at rest.
- **The camera** (FlatFollow: eased, stays at the height the figure last stood on while it jumps, glides in screen
  pixels) and the hit box of the slime (its template's body_radius/height = its picture, size 1: size scales the
  hit box but not a picture in 2D) are checked by screenshots ("Show collision") and the bot - how calm it feels with real keys only a player can say.
- **The editor**: the frame to select by, the squares at the sides of a volume and its 2D view are checked by script
  (`flat-frame`) and screenshot only - dragging with a real mouse is untested. The asset browser shows its 3D pictures
  also for a map in 2D.

- **The ground of pixels of a map in 2D** (world/PixelGround, the level "Pixelsprung Höhlen"):
  - The editor paints it pixel by pixel with a round brush; there is no fill, no line, no smoothing, and no shape of
    the level made by a script (tools/jump_level.py does that outside the editor). Painting over the start leaves the
    figure inside the rock.
  - Painting with the real mouse is untested (only the script steps ground-paint and the screenshot).
  - Digging is not predicted: the hole appears when the server's message arrives (half a ping later); until then the
    figure may stand on what is gone - a small correction.
  - Crates of the physics (Jolt, world/PropPhysics) do not collide with the ground: loose objects belong on blocks.
  - What is cut off does not fall: a floating piece stays (Noita hands such pieces to its physics).
  - A material is dug by one blow, by two (`materialhits 2`: cracked first) or never (`materialhard`); there are no
    tools that dig harder materials faster. No shot or explosion of the side view digs yet (a rune can, with "Dig
    into the ground"; it counts as a blow, so rock is only cracked by it the first time).
  - What a blow meets shows before the server's answer (chips, sparks on stone, a sound: Game::strikeGround, from the
    ground as the client has it); the cracks themselves appear with the server's chunk.
  - A figure that digs a deep shaft cannot climb out (it digs only ahead and down); it stays there until the next
    match or a rune takes it out.
  - Enemies on a ground of pixels turn only at drops of more than 1.5 m (so they cross hills): one walks into a
    shallower hole a player dug and cannot climb out of it (step up 0.35 m).

## Smaller things left open

- The menu of a project cannot be checked with a real gamepad or mouse in the test mode – ask the user to try Esc,
  stick + A, and a click on every entry once (all five examples, alone and when hosting).
- "Max. FPS" as a setting of a menu steps through usual limits (30 ... 240, unlimited); only the options page of the
  engine takes any number. Fine unless someone misses a value.
- `tools/server-ui`: nothing to do for the menu (client only). A server needs the packages of its project installed (the projects it uses): the server UI does not show or check that yet.
