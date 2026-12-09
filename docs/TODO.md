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
- Runes use runes (Rune::uses, Project::graphOf) and projects use projects as packages (Project::packages,
  "@NAME/PATH"); every example has its menu in a rune "Menu" of its own.
- Language files of a project (lang/CODE.txt) translate the texts of its screen rune; the package "Standard" is English
  with a German file.
- "Show a part of the built-in HUD": a screen without the built-in HUD keeps single parts of it.
- The lines at the top left: only the performance in a project (Game::drawPerformance).

## Next steps towards the generic engine (in this order)

1. **Parts with inputs and outputs.** A used rune is merged whole; values reach it only through shared variables, and
   texts and colors not at all (they are fixed in the nodes). So the package menu has one look and one set of entries.
   Wanted: a node "Run a rune" whose pins are the inputs and outputs the part declares (variables marked input/
   output; text and color among them) – needs nodes with pins per instance in the editor (NodeDef is static today)
   and text variables in LogicProgram. With it "a button with what it does", "an options page" become real building
   blocks and the five menus shrink to their look.
2. **The built-in HUD as building blocks.** The parts can only be switched (ScreenGraph::part) and stand where the
   engine puts them. Next: nodes that draw one at a place and size ("Draw the map", "Draw the quick bar": the
   functions in GameUi.cpp take a rectangle), then a package "Hud" with a standard screen made of them, and
   ScreenStyle::builtin goes.
3. **Free play becomes a project.** Its menu already is a rune. Still in C++: the standard items (rules/Equipment.h),
   the NPC, chopping and what `!worldSettings_.isMatch()` switches in Game and Server. A built-in project "Freies
   Spiel" from templates and runes, then mode 0 is "a world with that project" and the special cases go.
4. **The other screens the engine draws for a game** (src/game/GameUi.cpp): drawDeathScreen, drawCharacterChoice
   ("Choose your vehicle"/figure), drawSideHud, drawMatchHud, drawActionBar + drawBuildHud + drawCrafting,
   drawPlayerList, the notices; the character screen (ui/CharacterScreen) and the main menu page "Character" assume a
   figure with equipment – a project without one (TicTacToe) should not offer them (no item templates -> no bag).
5. **A title screen of a project** for a game started alone (`--project X`, later an exported game): an event "Draw
   the title screen" with nodes "Start a world", "Join a server". The main menu of the engine stays its launcher.

## Editing the screen in the editor (the user asked; not built)

- **A visual editor for the screen rune makes sense and fits the resolutions**, because positions already are
  resolution independent: units of the interface from one of nine anchors. So the editor can let the user drag what a
  node drew and write the result back as anchor + x/y of that node. Begin with the page "Screen" of the editor
  (Editor::drawScreenPage runs a ScreenGraph on a 16:9 picture): remember per drawn thing the node that drew it
  (LogicVm knows the running node: LogicWatch), click selects that node, dragging changes its fixed x/y (only where
  the pin is not connected), snapping picks the nearest anchor. Show the picture in several shapes and sizes (16:9,
  21:9, 4:3, a phone upright; 50 % and 130 %) – that is the check the user cannot do by eye today. The menu needs a
  switch "show the menu, page N" there.
- **Things on the screen as assets (the fields of TicTacToe)**: possible, but it is a second model beside the nodes –
  a "screen scene" of placed elements (a template of a base type "screen element": box/image/text, clickable, a
  number), which runes address by name ("Set text of element", "Element was clicked"), like objects of a map. Worth
  it for games on the screen with many pieces (cards, boards, inventories); not for a HUD. Decide after the visual
  editor exists: it is the same tool with a list of elements instead of nodes. Until then a board is a loop of
  "Draw button" (as TicTacToe does).

## Menus: what is still missing

- **A new project gets the menu of the package without saying so.** The editor could add `use "Standard"` and a
  screen rune that uses "@Standard/Menu" to a new project, with "Make it my own" (copy the rune into the project) –
  packages are referenced, copying is the user's step.
- **Packages in the editor are a text field** (project page "Packages"); their runes can be used and chosen but not
  opened. Wanted: a list with the projects there are, the runes of a package in the asset browser (read-only), and
  the copy above. Packages of packages are not loaded (one level).
- **The key bindings are still a page of the engine** (drawn in the colors of the menu). As a building block: "Draw
  a key binding" (a row per command or action). The page also lists commands a project may not have (chop, build):
  show only what its character and templates use.
- **Missing building blocks for menus**: a frame/outline node, the serif title font as a choice of "Draw text", text
  that wraps, a list that scrolls, a text field, "Value of a setting" for a control a rune draws itself. The key of
  "Draw a setting" is typed as text – a drop-down with the keys in the editor.
- **The examples are German without language files**, their settings rows are in the language of the player. Make
  them English with `lang/de.txt` like the package (their rules announce texts too: those go through the server –
  translate them on the client as the engine's packed texts).
- **The editor does not write language files** and has no page for them; they are edited as files.
- **Existing copies of the examples keep their old screen rune** (e.g. the user's `projects/Sprunglauf`): they get
  the menu of the package. The editor could offer "Take the runes of the example".

## Sharing building blocks ("plugins"): decided so far

Packages are referenced, not copied: a project names the projects it uses, the server needs them installed and sends
the merged graphs to the clients as before. A package is a project like any other (no folder type of its own). Not
wanted: code plugins (DLLs/scripts) – they break "the server is authoritative, the client predicts with the same
rules", the two platforms and the phone; runes are the extension language.

## Smaller things left open

- The menu of a project cannot be checked with a real gamepad or mouse in the test mode – ask the user to try Esc,
  stick + A, and a click on every entry once (all five examples, alone and when hosting).
- "Max. FPS" as a setting of a menu steps through usual limits (30 ... 240, unlimited); only the options page of the
  engine takes any number. Fine unless someone misses a value.
- The menu of a project while playing inside the editor (a second Esc opens it there: Game::pauseMenu_) was not
  run by a test – the editor script has no step for a key of the game. Add one (`game-key esc`) and check it.
- `tools/server-ui`: nothing to do for the menu (client only). A server needs the packages of its project installed (the projects it uses): the server UI does not show or check that yet.
