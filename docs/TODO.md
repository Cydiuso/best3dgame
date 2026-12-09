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
- "Show a part of the built-in HUD": a screen without the built-in HUD keeps single parts of it.
- The lines at the top left: only the performance in a project (Game::drawPerformance).
- The page "Screen" of the editor arranges the screen rune with the mouse (EditorScreen.cpp).

## Next steps towards the generic engine (in this order)

1. **Free play becomes a project.** Done: its screen is a rune ("FreePlay" of the package "Standard": the parts of
   the built-in HUD drawn by nodes, the menu). Still in C++ and switched by `isMatch()` / `matchMode()` in about 70
   places (Server.cpp 26, ServerChat.cpp 18, GameUi.cpp 9, Game.cpp 8, PlayerMovement.cpp 3, a few more): the
   standard items (rules/Equipment.h), the NPC, chopping and firewood, respawn, flying and the debug switches, what a
   server sends and saves. The way: a built-in project "Freies Spiel" whose templates are the standard items and
   whose rune holds what free play does; then world mode 0 means "a world with that project" (old save files: read
   mode 0 as that project) and the special cases go one by one - each needs a building block (a template, a node, a
   setting) where free play does something a project cannot say yet. Go through the places file by file, not at once.
2. **The built-in HUD as building blocks, further.** Done: "Draw a part of the built-in HUD" places a part (anchor,
   x, y, size), "Show a part ..." keeps one at its place; free play is drawn that way. Missing: a part is one block -
   its look (colors, how many slots, the shape of the map) is the engine's; "builtin 1" and the built-in path in
   Game::drawHud still exist for projects without a screen rune (they should get a rune of the package like the
   menu, then ScreenStyle::builtin goes); the marks of a match (health of enemies and structures) and the side HUD
   are not placeable.
3. **More kinds of pins for building blocks.** "Run a rune" passes numbers, truths and texts, and a building block
   hands flows back (its nodes "Run an exit" are flow pins of the caller: what a button does). Missing:
   players/places/vectors as pins (a variable is a number, a truth or a text), lists, and values an exit gives its
   flow (the index of a row that was clicked: today the block sets an output variable before it runs the exit).
4. **The other screens the engine draws for a game** (src/game/GameUi.cpp): drawDeathScreen, drawCharacterChoice
   ("Choose your vehicle"/figure), drawSideHud, drawMatchHud, drawActionBar + drawBuildHud + drawCrafting,
   drawPlayerList, the notices; the character screen (ui/CharacterScreen) and the main menu page "Character" assume a
   figure with equipment – a project without one (TicTacToe) should not offer them (no item templates -> no bag).
5. **A title screen of a project** for a game started alone (`--project X`, later an exported game): an event "Draw
   the title screen" with nodes "Start a world", "Join a server". The main menu of the engine stays its launcher.

## The page "Screen" of the editor: what is still missing

Built: the screen rune in several shapes and sizes of the window, with its menu on a page; a click picks the node
that drew a thing, dragging/arrow keys/numbers move it, the anchor can be changed (EditorScreen.cpp). Missing:

- Only the place: width, height, size of the text, color and the text itself are edited in the graph ("Show in the
  rune"). A panel with all fixed values of the picked node would save the way.
- Nothing can be added or deleted on the page (a text, a box, a button: "add here" would create the node and link it
  behind the last one of the event).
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

- **A new project gets the menu of the package without saying so.** The editor could add `use "Standard"` and a
  screen rune that uses "@Standard/Menu" to a new project, with "Make it my own" (copy the rune into the project) –
  packages are referenced, copying is the user's step.
- **Packages in the editor are a text field** (project page "Packages"); their runes can be used, run and chosen
  but not opened. Wanted: a list of the installed packages, their runes in the asset browser (read-only), "Make it
  my own" (copy a rune into the project), and making a package from runes of a project. Packages of packages are not
  loaded (one level).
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
merged graphs to the clients as before. Open: the editor cannot make or open a package yet (they are written as
files or by a tool), there is no list of installed packages, no version, and a package holds only runes and language
files (templates, images, models: later). Pins of "Run a rune" are numbers, truths and texts - no players, places or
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
