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
  free play get runes of the built-in package "Standard" (Game::menuGraph). Pages of the engine a menu opens (key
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
(2026-12-10): "Freies Spiel" is no base for new projects (the defense has all of it - the editor does not offer it
under "Start from" any more), and an empty project must leave nothing of other projects, also nothing loaded in the
background. Still there in such a world:

- **Every player has a figure** on the server (position, health, a faction, a bag) and the client sends its
  movement commands 60 times a second, the server snapshots of all figures 30 times - nobody sees or needs them.
  The connection lives on these messages (InputMsg carries the actions - a click on a button - and the time for
  the ping, the server drops a client it has not heard; Server::tick, NetClient::sendInput): a world without
  figures needs a slow keep-alive that still carries actions at once.
- **A bare ground is still built**, twice when the game starts straight into the world (Game::loadWorld: the
  terrain data and the shadow mesh of 2.5 km, about 0.2 s each; "World (seed N) ... loaded in"). The renderer
  expects a terrain - it would have to take none. The server still prints "Generating terrain ...".
- **What the renderer and the sound make at every start**: cloud noise (0.3 s), ground textures, leaf and grass
  atlas, the generated sounds of the engine (0.3 s, 16 MB: axe, steps, fire) - nothing of it is used without a
  world. Make them when the first world with a landscape loads (as Game::useEngineModels does for the models).
  (The sounds are made once per process, SoundBank::load: a second game played in the editor has them at once.)
- **The editor itself** loads the models of the engine (0.7 s) and builds a valley (0.3 s) at its start for a
  project without a world too: its asset browser and thumbnails show them. A game played in it reuses the models.
- **Starting such a project from the main menu of the game**: the valley of the menu was loaded before (it is the
  menu's picture); while connecting no world is drawn any more (FrameData::screenOnly), for every project.
- **The main menu shows the valley** (when the game is not started straight into a world): it is the engine's
  picture, not a project's - see "A title screen of a project" below.
- **The list "Open a scene"** of an empty project offers the scenes of the built-in examples (Rennen, Runen,
  Sprunglauf: Editor::drawScenesPage, listScenes) - they belong to their projects.
- **Free play alone** loads the valley twice at its start (the background of the menu, then the same valley with
  the area and factions of "Freies Spiel": Game::startLocal).

## Next steps towards the generic engine (in this order)

1. **Free play becomes a project.** Done: the built-in project "Freies Spiel" (assets/projects/freiesspiel) holds
   what free play is made of - its items are its templates (the engine has no table of items any more), what a new
   player wears and carries is the property "start" of the items, its screen (HUD and menu) is its rune "Screen",
   its factions with their camps and its computer opponent are lines of the project ("sides factions", "opponents
   1"; project page "Sides"). The server knows no free play any more: a world of mode 0 is a world of that project
   (projectOfWorld) - it loads it, runs its rules, saves match.txt, takes every action and API command.
   What is left, in the order to take it:
   - **The game plays free play alone without a server** (Game::startLocal: its own forest, NPC - startLocalNpc -,
     inventory and save state, localStore_; a match always runs on a server inside the game). Start a world of free
     play on the hosted server like a match, then delete the local path - the largest piece left. In the way: a
     test run with --screenshot is reproducible only alone (fixed 1/60 s per frame: Game.cpp "fixedStep && mode_ ==
     Mode::Local"; a server inside the game runs in real time in a second thread) - it needs a server the game
     steps itself; and a world without a folder (a test run, a world code, `--scene` from the editor) has nothing
     a server could open. Check the phone and the frame time too.
   - **The menu "New world" chooses a mode** (free play / match + project; GameUi.cpp, Game.cpp newWorldSettings_).
     It should list "Freies Spiel" among the projects and world.txt should name it (read mode 0 as that project;
     then WorldSettings::mode and isMatch() go: left in Game.cpp 3, GameUi.cpp 6, PropModels.cpp 1, the API's
     "mode" and a log line of the server).
   - **The lines at the top left** (time and weather, connection, "NPCs stopped": GameUi.cpp drawPerformance) are
     drawn by the engine in free play only - they belong into the rune "Screen" of "Freies Spiel" (texts with
     "Clock and weather" and "Session"; the world code and the debug switches have no node yet).
   - **The computer opponent is one kind** (rules/NpcAi: a warrior of an opposing faction, at most one) and the
     camps are the three of the valley (factionCamp) - a template for the opponent and camps placed on a map
     would make both the project's. Decoration stones differ by the mode instead of by the gathering templates
     (PropModels.cpp). The death screen guesses the seconds to the revival from the factions (5 s after a fight
     between players, 10 s in a match: the server should say them).
   - **Chopping, firewood, flying and the debug switches** are engine rules every world has; whether a project wants
     them (a race without felling) is not said anywhere.
2. **The built-in HUD as building blocks, further.** Done: everything the game draws into the picture is a part a
   screen rune shows (1 to 11: vitals, map, resources, marks, death screen, list of the players, messages, chat,
   build mode and recipes, choice of a figure, crosshair and names); there is no switch "built-in HUD" - the runes
   "Hud" and "Basics" of the package "Standard" show the parts, a project without a screen rune gets "Hud"; parts 1
   to 3 can be placed ("Draw a part ..."). Missing: a part is one block - its look (colors, how many slots, the
   shape of the map) is the engine's; parts 4 to 11 cannot be placed; of the parts only the death screen has the
   nodes to draw it oneself ("Own defeat") - the list of the players (names, ping), the messages and the chat have
   no node that hands their lines to a rune.
3. **More kinds of pins for building blocks.** "Run a rune" passes numbers, truths and texts, and a building block
   hands flows back (its nodes "Run an exit" are flow pins of the caller: what a button does). Missing:
   players/places/vectors as pins (a variable is a number, a truth or a text), lists, and values an exit gives its
   flow (the index of a row that was clicked: today the block sets an output variable before it runs the exit).
4. **The other screens the engine draws for a game** (src/game/GameUi.cpp) are parts a screen rune shows or
   leaves out now (see 2), and a project without items has no bag. Still the engine's look: drawDeathScreen,
   drawCharacterChoice ("Choose your vehicle"/figure), drawSideHud, drawMatchHud, drawActionBar + drawBuildHud +
   drawCrafting, drawPlayerList, the notices; the character screen (ui/CharacterScreen) and the main menu page
   "Character" assume a figure with equipment and factions - a project without them should not offer that page.
5. **A title screen of a project** for a game started alone (`--project X`, later an exported game). The main menu
   of the engine stays its launcher. **Next up - not begun (only read), the plan:**
   - Event "Draw the title screen" (`screen.title`, LogicEvent::ScreenTitle) of a screen rune. It is drawn like the
     menu: ScreenGraph::drawTitle beside drawMenu (the same code with the other event, `hasTitle()` like
     `hasMenu_`), so buttons, settings, pages ("Page of the menu") and "Colors of the menu" work there as they are.
   - Nodes of the category "Menu", as commands the game runs afterwards (ScreenGraph::Command, like Leave/Quit;
     Game::runScreenCommands): "Start a world" (`screen.start_world`: name as text - empty = the name of the
     project -, "others can join" as truth) and "Join a server" (`screen.join_server`).
   - The address to join is typed, and a graph has only fixed texts: a node "Draw a text field"
     (`screen.text_field`: a name, label, x, y, width, height, anchor - Ui::textField; ScreenGraph keeps what was
     typed by that name), "Join a server" names the field, `{field NAME}` in a text shows it. (This is also the
     "text field" missing among the building blocks of menus, see below.)
   - Game: with `--project X` and no world/host/connect/scene, and the screen rune of X has the event, the screen
     MainMenu shows it instead of the engine's pages (Game::drawMainMenu in GameUi.cpp; the world of the menu stays
     the background, a game in 2D covers it with a box). Leaving a match leads back there. "Start a world": as the
     command line does it (Game.cpp around line 316: hostWorldPath(name), newWorldProject_ = X, settings with
     mode 1 as cliWorldSettings, then startLocal(&dir, ...) or startHosting(dir, ...)); "Join": startOnline(address).
   - Then: a title screen for one example (TicTacToe: "Play", "Play with friends", "Join", "Options", "Quit" from
     the building block "Entry", written by tools/menu_rules.py), the page "Screen" of the editor shows it (the
     choice "Shows": the screen / the menu, page N / the title), German texts, docs/testing (a `--ui` script clicks
     it), README, and this entry.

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

- **Packages in the editor**: the project page lists them (checkbox, their runes with "Open" and "Make it my
  own", "New package" from a folder of runes); a new empty project uses "Standard" and has a screen rune that uses
  its menu. Missing: the runes of a package are not in the asset browser, a package cannot be renamed or deleted
  there, its language files are not copied by "New package", packages of packages are not loaded (one level), no
  version. Undo does not reach a package (its runes are no part of the project's history).
- **The key bindings are still a page of the engine** (drawn in the colors of the menu). As a building block: "Draw
  a key binding" (a row per command or action). The page also lists commands a project may not have (chop, build):
  show only what its character and templates use.
- **Missing building blocks for menus**: a frame/outline node, the serif title font as a choice of "Draw text", text
  that wraps, a list that scrolls, a text field, "Value of a setting" for a control a rune draws itself. The key of
  "Draw a setting" is typed as text – a drop-down with the keys in the editor.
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

## Smaller things left open

- The menu of a project cannot be checked with a real gamepad or mouse in the test mode – ask the user to try Esc,
  stick + A, and a click on every entry once (all five examples, alone and when hosting).
- "Max. FPS" as a setting of a menu steps through usual limits (30 ... 240, unlimited); only the options page of the
  engine takes any number. Fine unless someone misses a value.
- `tools/server-ui`: nothing to do for the menu (client only). A server needs the packages of its project installed (the projects it uses): the server UI does not show or check that yet.
