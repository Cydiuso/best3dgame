# Testing the editor

The test mode of best3dgame_editor and its script steps (`--script`). Projects, runes and templates in the editor:
[projects.md](projects.md).

```sh
B=build/linux-Release
```

Editor (scenes into a test folder: XDG_DATA_HOME): without arguments it starts with the project selection
(`--frames 30 --screenshot F` shows it); --new custom|seed|flat creates a scene (flat: a map in 2D, EditorFlat.cpp), --scene NAME opens one, --project NAME /
--workspace W / --script go straight into a project (the example "Verteidigung" if none is named).
The editor keeps the last view per project, scene and 2D/3D mode in the user's `editor/panels.txt`.
Switching scenes or closing the project or editor remembers the view without saving scene edits.
The same file keeps how each project was left (tabs, scene, folder of the asset browser). A test run does not read it for the
project it begins with, but `open-project NAME` and back shows it; the step `session` logs how the project would be left now and
checks that these lines read back the same.
Explicitly saving a scene also supplies the starting view for users without a local one
(`editor-view X Y Z YAW PITCH`, or `editor-view-2d` for the center and zoom of a flat map).
An explicit `--cam` overrides the initial 3D view. Test runs leave the settings file untouched.

To test switching without a save, open a project with two scenes A and B in an isolated data folder.
Run `--scene A --cam 12 7 -3 25 -15 --script "open B; open A" --frames 10 --hidden`.
The last `Editor view` log line should report `12 7 -3` and angles near `0.4363 -0.2618` radians.
Check that A's scene file did not change. With no saved or local view a groundless 3D scene
should start at `0 20 30`. For a normal session, move the view, close without saving, then reopen
the same scene and check that the view returns. A different project with the same scene name
must have its own view.

To check input during embedded play, use a project with a large logic graph and run
`--hidden --novsync --frames 390 --script "play-mode editor; play; wait 30; press-at 780 300; wait 30; move-at 820 280; wait 40; release-at 820 280; wait 10; play-stop"`.
The left button stays down between press and release. While the game owns input, frame times
should stay close to idle and the editor should never serialize a history snapshot for the hold.
For an undo check, run this script with `--new flat` and prepend `place block.grass 3 0; place block.grass 7 0;`.
Append `; undo; undo; redo`. Only the first added block should remain in the scene tree.

--script "place ASSET X Z; place enemy X Z TEMPLATE; browse FOLDER; sculpt raise|lower|smooth|flatten X Z RADIUS S;
parent ID PARENT; move ID PARENT [BEFORE] (list of the objects: below PARENT, in front of BEFORE; 0 = top level / last);
color ID N (color of its row, 0..8); fold ID / hide ID / lock ID (toggle the arrow, the eye, the lock of a row);
tree-search [TEXT]; copy; cut; paste (the selection; pasted 2 m next to where it was copied); undo; redo; rotate ID DEG; scale ID F; height ID M; ground ID 0|1; select ID [ID ...]; focus (key F: the view to the selection); hours H (time of day of the scene); group; duplicate; delete;
picture ID FILE|- and backdrop FILE|- (a map in 2D: an image of the project an object is drawn as; one more image
behind the level, up to three far to near, - removes them); glow ID REACH [RRGGBB] (light from a 2D object or a 3D light.point, m, 0 = none); flat-frame X0 Y0 X1 Y1 [add] (a map in 2D: select what touches this box of the plane, as a frame drawn
from an empty spot; the log says how many); the ground of pixels of a map in 2D (positions and sizes in m of the plane):
ground-tool [brush|line|shape|fill|smooth|rough|select|clean] (the tool "Paint ground", with a name one of its tools),
ground-add (as its button: 64 x 16 m where the view is, the bottom 4 m solid), ground-size LEFT BOTTOM WIDTH HEIGHT
(what overlaps stays), ground-material N FILL|- [TOP|-] (pictures of material N; N = one more adds one), ground-hard N
0|1 (material N cannot be dug), ground-hits N 1|2 (blows material N takes: 2 = cracked by the first), ground-paint X Y
RADIUS MATERIAL (0 = air: one dab of the brush), ground-mode add|erase, ground-pick N (material), ground-option
size|strength|jagged|edge|curved|crumbs VALUE, ground-stroke X Y [X Y ...] (brush, smooth or rough along this way),
ground-line X0 Y0 X1 Y1, ground-point X Y and ground-close (a shape), ground-fill X Y, ground-select X0 Y0 X1 Y1 [add]
(the same point twice: the piece there), ground-move DX DY, ground-copy DX DY, ground-mirror, ground-delete,
ground-clipboard copy|paste [X Y], ground-clean [apply]; each logs its time and the bytes its undo step keeps.
The tools with the mouse: press-at X Y, move-at X Y, release-at X Y (pixels of the window; a screenshot between them
shows the preview), press LETTER|[|]|delete|backspace|enter (keys of the tools), hold|let-go shift|ctrl; box ID WIDTH HEIGHT DEPTH (size of a volume or shape); solid ID 0|1 (collision of a shape or block); look ID N; surface ID NAME|- (the material of the project a shape is covered with, - = its look again);
steps ID N; corners ID A B C D (top face of a box, 0..1); resize ID SIDE M [both] (SIDE +x -x +y -y +z -z) and
corner ID K DX DY DZ [both] (like dragging the side/corner handles); part ID side|corner N [ARROW M] (choose a side
0..5 = +x -x +y -y +z -z or corner of a volume/shape as with a second click on it, optionally drag arrow ARROW of its
gizmo M m outwards); `road ID WIDTH CLOSED` and `road-point ID` (width and loop of a road, "Add point" at it);
gizmo move|rotate|scale; snap 0|1 [METRES [DEGREES]] (the setting of the strip above the scene); `place` lands on the top object at that spot (like a click from above);
panel left|right|bottom SIZE; save; play" edits it (play = F5: starts the game as a separate window, output in
editor/play.log – end it afterwards; if the scene is the map of the loaded project, as a match with its character and camera,
otherwise as a scene alone; when opening a scene by --scene or `open` the editor loads the project whose map it is;
`play-start map|title [PAGE]|save NAME` sets where playing starts for the loaded project (its setting "Play starts" on the project page, project.txt `play ...`: map = a test world on the map being edited, title = the project's title screen as the game starts, PAGE = a page of its menu, save = continues a saved world of the project; in the editor "Back to title" stays in the game, "Quit" on the title returns to the editor); `play-mode editor|window|fullscreen|two-players` chooses how (`play-stop` ends playing in the editor; fullscreen plays in the editor too, its window borderless over the whole screen and nothing of the editor drawn - only window and two-players start programs) – two-players starts best3dgame_server on port 8191 with
`--exit-when-empty` and two clients, output in editor/play-server.log, play.log, play-2.log; a hidden test run of the
editor starts the games with --hidden --frames 900) (3 frames per step); the output lists the scene tree at the end. `browse FOLDER` shows a folder of the asset browser
(`category` means the same): a folder of the project, else a category of the engine (Geometry: "Plants" - a card per plant template, only
if the project has any -, "Models",
"Light", "Jump and run", "Shapes", "Roads", "Physics objects"; Gameplay: "General",
"Templates", "Jump and run"; and in both, for the types of templates that are not placed from there, one category per type the
project has templates of - Geometry: landscapes, details, materials, Gameplay: items, recipes, races ... and the project's own
types), else a tab by name; as named or in the chosen language (a project that does not list its
assets yet puts its templates into the folder "Templates"). `asset-tab geometry|gameplay|project|favorites` chooses the
tab, `asset-favorite PATH` adds a card to the favorites or removes it, `asset-favorites [recent]` shows them (or what was
used last).
Asset browser: `asset-folder PATH`, `asset-choose PATH` (folder with '/' at
the end; an asset of the engine by its key), `asset-rename PATH NAME`, `asset-move PATH FOLDER|-`, `asset-delete PATH`, `asset-duplicate PATH` (a scene; names
with spaces in quotes),
`asset-template FOLDER|- [BASE_TYPE]`, `asset-prefab` (the selection becomes a prefab in the folder shown), `asset-models` (every .glb in the
folder "models" of the project becomes an asset), `asset-import FILE.glb|FILE.png|FILE.wav` (as dropping it onto the window), `grid ID X Y Z` (cell counts for grid models; in the inspector the rows Floors, Width and Length step with the arrows, and a click on the value between them makes the row a text field - Enter or a click on another row takes the number, metres to the nearest whole cell, held within what the model allows: Editor::typedChoice), `pick-center` (select by a ray from the centre of the viewport), `asset-place PATH X Z` (place an asset,
template or prefab; an asset of the engine by its key, e.g. light.torch), `asset-search [TEXT]`, `asset-filter
all|scenes|runes|templates|prefabs|models|images|sounds`, and to
look at them `asset-menu [PATH]`, `asset-rename-field PATH`, `asset-tip [PATH]` (the explanation of a card as under the
resting mouse, at the top left), `asset-back` / `asset-forward` (the folder shown before / after, as the side buttons of
the mouse), `asset-sort name|name-down|kind` (order of the cards), `tree-menu ID`, `rename-object ID`
(a menu opened by a script appears at the top left). Steps for the frame of the editor: `projects`
(project selection; a test run without a script starts there, in its small window 1080 x 680),
`new-project NAME [EXAMPLE]` (the name of a built-in example, e.g. `Runen`; without: empty; a name with spaces in quotes) and `open-project NAME` (as on that page),
`project-search TEXT`, `projects-templates [0]` (into the folder of the built-in examples; 0 = back), `projects-scroll UNITS` (its cards, this far down), `loading-screen NAME` (as it looks while this project opens; it stays), `project-menu NAME` (the right click menu of a card), `project-picture NAME FILE|-` (as an image
file dropped onto its card; `-` removes its own picture), `project-picture view` (in a project: the view of the scene
becomes its picture; with a map in 2D without grid and frames), `projects-folder PATH|-` (the folder of the projects; `-` = the standard one), `add-project PATH` / `forget-project NAME`
(a project that lies elsewhere into the list and out of it, its files stay), `add-project-field` (the field for its path), `add-project-dialog` (the button "Add project": the dialog
of the system, in a hidden run the field),
`project-name NAME` (renames the open project, as typed on its page), `online [PLUGIN NUMBER]` (the service for playing with friends; nothing: none), `scenes` (list of the scenes),
`save-all` (button "Save": scene and project), `wait N` (N steps in which nothing happens, 3 frames each – e.g. after
`play-mode editor; play` until the match runs: `wait 100; rune GameMode` then shows what ran), `size NAME UNITS` (size of an area: scene-left, scene-right,
scene-bottom, logic-left, logic-right, logic-problems, logic-variables, templates-list, templates-values, assets-tree),
`theme KEY`,
`menu` (open the menu of the title bar), `options` (open the options), `ui-scale PERCENT` (50..200), `font-size PERCENT`
(80..125), `graphics NAME LEVEL` (shadows, antialiasing, render-scale, reflections, clouds, light-shafts, bloom,
occlusion). Check new editor pages also with `ui-scale 150; font-size 125`. The interface of the editor has a fixed
size (one unit = one pixel at 100 %, times the scale of the display; test runs: 1) – a test window of 1600 x 900 or
larger shows the areas small, crop the screenshot instead of shrinking it.
Exporting (docs/export.md): `export-page` (opens its window), `game title|icon|version|author TEXT` (`-` = none),
`game without PATH` (one more that stays out; `-` = none at all), `export FOLDER [server] [go-on]` (writes the game into
FOLDER/NAME; the steps after it wait until it is done, with `go-on` they do not), `export-wait`. The log says "Export: N
files (M of the project in game.pak), X MB in ..." or "Export failed: ...". Start the exported program with an own data folder and
`--hidden --frames N --screenshot FILE`.
Colors: `--theme graphite|slate|light|bronze` (test runs use graphite) – check new editor pages in a dark and in the
light theme, never use fixed colors there (editor/ui/EditorTheme.h, `th()`). Frames and script steps of a test run count from the
moment the thumbnails are done (a new data folder renders them first).
```sh
XDG_DATA_HOME=/tmp/ed $B/best3dgame_editor --new custom --frames 90 --novsync --cam 0 22 45 0 -20 \
  --script "sculpt raise 0 -10 25 6; template Eiche plant; workspace scene; place plant -8 -4 Eiche; place light.torch 2 16; save" --screenshot /tmp/e.bmp
XDG_DATA_HOME=/tmp/ed $B/best3dgame --scene Testkarte --frames 60 --novsync --cam 0 32 28 0 -32 --screenshot /tmp/s.bmp
```

The page "Screen" (EditorScreen.cpp: the screen rune as the player sees it, and where its things stand): a game in 2D
shows it in the workspace Scene, a project with a world opens it with `screen-page` (`screen-page off` closes it;
button "Arrange on the screen" in the inspector of the screen rune). `screen-window N` chooses the shape of the
picture (0 = 16:9, 1 = 21:9, 2 = 4:3, 3 = a phone upright), `screen-size N` the size of the interface (0 = 50 %, 1 =
100 %, 2 = 130 %), `screen-menu PAGE` shows the menu on that page (`screen-menu off`: the screen alone), `screen-choice` the figure
choice open over the screen (the figures of the project with their pictures in 2D, a vehicle without one; `screen-choice
off`), `screen-title PAGE` the title screen on that page (it stands alone: without the screen below),
`screen-pick X Y` picks the thing at that share of the picture (0..1; the log says "picked on the screen: node N of
the rune ..." - for a thing a building block of a package drew, the node "Run a rune"), `screen-pick-add X Y` picks one
more thing as Shift + click does (again: one less; the log names the node), `screen-move DX DY` moves the picked nodes
by units of the interface (to the right and down), as the arrow keys do, `screen-drag DX DY` drags them by that share
of the picture as the mouse does, snapping included (the log says "dragged on the screen, guides at x ... and y ..."
in pixels of the picture, -1 = no snap: a text added in the middle, `screen-move 40 0; screen-drag -0.02 0` ends at x 0). `screen-add
text|box|button|bar|circle|image|card|list` puts a new thing in the middle - or, with a card or list picked, inside
that one (`screen-add list; screen-add button`: a button in every row) - (the buttons "Add": a node that runs last in "Draw
the screen", or - while a page of the menu is shown - behind the branch of that page in the rune that draws the
menu; the log says "added to the screen: node N of the rune ... behind node M"; it is picked), `screen-value PIN
VALUE` sets a fixed value of the picked node (the rows of the panel: `screen-value text "Hallo"`, `screen-value size
2`), `screen-delete` removes the picked thing (Del: the flow closes around it; the nodes that only computed its values
and what hung at the exits of a building block or was drawn inside a card or list go with it). `click-at X Y`, `right-click-at X Y`, `press-at`/`move-at`/`release-at X Y` (dragging, e.g. a scroll bar), `wheel-at X Y NOTCHES` (negative = down), `type TEXT` and `press enter|esc|tab|up|down|pageup|pagedown|f1|f5` use the mouse and the keys of the editor's own interface as a person would (a click at that pixel of the window, characters into the field with focus, one key; e.g. `select 93; wait 2; click-at 1520 158; wait 2; type 4; press enter` types the floors of the apartment building of a copy of Funkstille - the inspector at 1600 x 900). `game-key
esc|enter|up|down|left|right|pad-start|pad-a ...` presses a key or a button of a gamepad in the game played inside the editor (`play-mode editor; play; wait 40;
game-key esc; wait 6; game-key esc`: the first Esc frees the mouse, the second opens the menu of the game; Start of a gamepad opens and closes it directly).
`game-server LINE` sends a line to the server of the match played inside the editor (as `--server`, e.g.
`game-server variable Wind 0`, `game-server button 0 Map 19`).

Images and sounds of the project are cards too: `browse images|sounds` shows the folder, their paths are
`:images/NAME.png` and `:sounds/NAME.wav`. `asset-choose` shows one in the inspector, `asset-open` in the large view
(`asset-close`), `asset-rename PATH NAME` renames the file and what names it (the project is saved at once; a file that is named
somewhere asks first - give the step twice),
`asset-delete PATH` asks first - give the step twice -, `asset-uses PATH` opens the menu "Used by". Thumbnails are made
on a thread of their own: `wait` a few steps before a screenshot.

`sound-play NAME` is a click on the play button of this sound (a WAV file of the project's "sounds" without its ending,
or a sound of the engine; again = stop), `sound-stop`. A test run opens the audio device: put `volume=0` into
`best3dgame/settings.txt` of the test's `XDG_CONFIG_HOME`. `drop-open name field TEMPLATE FIELD` opens the list of a
sound field, `click-at` on the triangle at the right of a row plays it.

## Separate a 3D level's collision, surface and sky

In the inspector enable **Collision only** on a solid shape. Save and reopen the scene. The file should
contain `collision-only ID`. The shape still supports players, but clicks pass through to the visible
model. Select the shape in the object list to edit it. Check both stationary and moving shapes.

Place a large enclosing GLB with a `KHR_materials_unlit` material and enable **Sky model** (`sky ID`).
Keep its radius inside the camera's far plane. Move the camera across the level and turn it. The model
follows the camera without parallax, casts no shadows, and replaces the weather clouds and sun shafts.
Check that a second ordinary instance of the same file stays in place. Add a **Point light** near an
ordinary surface, change its reach and color and save. On reload, check the `glow ID REACH RRGGBB`
line and confirm that the surface is lit without a torch mesh or flame.

## Volumetric sky

Add `atmosphere 0.695 22 8 1.65 0.176 0.025 0.019 0.048 0.105 2.45 0.44 0.075` after
`time` in a 3D scene without a sky model. The fields are cover (0–1), X/Z velocity in m/s
(−200 to 200), then horizon, zenith and cloud scattering colors in linear RGB (0–64 per channel).
Save in the editor, reopen and compare the line. In two runs of the game with the same camera
pointed slightly upwards, compare screenshots at frames 30 and 330. Clouds should drift while
the terrain stays put. Removing the line restores weather-driven cover, wind and colors.

## Model-mounted point lights

A project GLB can declare a lamp in the root extras. The offset is a local position in metres.
The reach in metres (0 exclusive to 16 inclusive) and the packed RGB integer set defaults on placement.

```json
{"extras":{"b3dLight":{"reach":6,"color":16749118,"offset":[0,0,-0.77],"lensIntensity":4}}}
```

All unlit materials on that lamp use the instance light color. Optional `lensIntensity` (0–64, default 1)
multiplies the visible lens colour in HDR. Check that changing it affects bloom while the point light
keeps the same intensity and reach. Orient the housing toward local −Z
and put its back at the origin. Click a wall or drag from the browser onto it. Check that the front
faces away from the wall. Move and rotate the instance and verify that the light follows the housing.
Select the lens by clicking it. Enter a hex color and set the reach to zero to switch off the lamp.
Save, reopen, restore the reach and check the color. An ordinary point light has a small cross in the
editor. This marker must be absent in game.

## Scripts

The tab of a script (docs/scripts.md) is opened with `script PATH`; the steps that type, find and log stand in
[projects.md](projects.md). For names, lists and mistakes there are:

- `script-caret LINE COLUMN` (both from 1) or `script-caret LINE TEXT` (behind this text), `script-where` (rune, line, column
  and the line into the log).
- `script-suggest` (Ctrl+Space), `script-suggestions` (what is offered, into the log), `script-suggest NAME` (takes this one).
  `script-type "..."` opens the list by itself, like typing. A quote cannot be written in a step: use `'`.
- `script-definition` (F12), `script-back`, `script-forward` (Alt+Left, Alt+Right), `script-menu` (right click at the caret).
- `script-list functions|all|scripts|line [TEXT]` (Ctrl+Shift+O, Ctrl+T, Ctrl+P, Ctrl+G),
  `script-list-take [N]` (the chosen row or row N). The list "Runes and scripts" left of the text is used with `click-at`.
- `script-replace TEXT WITH` (every place of this script), `script-lines comment|up|down|double|delete`.
- `script-fault` (a click on the strip that names an error of the running match), `script-problem N` (row N of the list
  below the script).

A mistake while playing: put one into a copy of a project, then
`--script "play-start map; play-mode editor; play; wait 100; script-fault; wait 10"`. A screen changed in the running match:
`... play; wait 60; script SCREEN; script-caret LINE TEXT; script-type "..."; script-save; workspace scene; wait 20`.
A value of a template in the running match: see "Values of templates while playing" in [projects.md](projects.md).
A script that does not compile keeps the match from starting: "Play" then opens it at the line
(`script-type "'"; wait 20; play`, the log says "The match cannot start: ...").
What the editor knows of names is tested without a window: `test_script`; `test_script --index FOLDER` measures one key
press in the largest script of a folder.

## Searching the project

The panel at the lower edge (EditorSearch.cpp) works in every tab:

- `search TEXT [words] [case]` (Ctrl+Shift+F; whole names, upper and lower case), `search-log` (the first 40 rows and the time
  a search takes, into the log), `search-close` (Esc).
- `search-take [N]` (a click on row N; headings count; without: the chosen one), `search-next`, `search-back` (F4, Shift+F4).
- `search-with TEXT`, then `search-replace [N]` (row N, without: everything). It changes scripts and texts of templates,
  not packages, names, numbers or nodes; `undo` takes the whole replacement back.

Every step logs how many places there are: `search damage words; search-with harm; search-replace; search-log; undo;
wait 10; search damage words` must end with the number it began with. Look at it with `size search-panel UNITS`.

## The lists of templates and scripts

`template NAME` opens a template: at the left all of them grouped by type (a click on a heading folds it, "+" makes one
more of that type, a right click has the menu), at the right the table of its type. `size templates-list UNITS` and `size
scripts-list UNITS` change their widths. While the game runs beside (`play-start map; play-mode editor; play; wait 40;
workspace templates; template NAME; wait 200; property NAME KEY VALUE; wait 40`) a changed value has a mark: green = acts
already, orange = the match began with another value and keeps it until the next start.
