---
name: pixel-animation
description: How to animate pixel pictures in best3dgame and how to review an animation without seeing it move - the cells of a figure (standing, two steps, in the air), of an enemy, of a flame, and sprite sheets a screen rune plays (idle, attack, effects). Use it before drawing, changing or judging any frames (assets/pixel/looks.txt, a .pix or PNG strip of a project, a sheet for "Draw image"), whenever the user asks for a walk, run, jump, idle, attack, hit or death animation or wants a character, enemy or effect to move, and when they say a motion looks stiff, choppy, jittery, floaty or flickering, that feet slide, a jump has no weight or a loop pops - the first question is always what the engine can play at all.
---

# Pixel animation

Rules for pictures that change over time: the cells of a figure, an enemy or a flame on a map in 2D (game/FlatView)
and the sheets a screen rune plays. The skill pixel-art says how one picture must look (palette, clusters, outlines,
the engine's light) - every cell is such a picture and follows it; this skill says what may change from one cell to
the next. The rules come from pages that were read (sources at the end) and from the engine's code; where a rule is
a conclusion drawn from both, it says so. Add new ones the same way, not from memory.

Two things decide everything here:

- **The engine plays very little.** A figure has four cells and no clock of its own, an enemy two, a flame three;
  everything else on a map is one picture. Most wishes ("an idle", "a landing", "an attack") are engine work first,
  and a strip with more cells than the engine plays shows the wrong ones. Know the table below before drawing.
- **A session cannot watch.** It sees stills and numbers, never motion. Review what stills can prove - poses,
  anchors, volume, what changes per step - and leave the feel (pace, flicker, weight) to the user, with a precise
  question.

When rules collide: first the play (a key is answered by the next picture, an enemy's move can be read), then the
pose must read at the size of the game, then the motion may be smooth. "The first purpose it has to serve is for
gameplay" (Jonathan Kim, sprite animator, in Caoili's 5 tips).

## What the engine plays today

| What | Cells | What picks the cell | How long a cell shows |
|---|---|---|---|
| Figure of a player on a map in 2D | 4 side by side: standing, step 1, step 2, in the air | how it moves | a step: 0.6 m of way |
| Enemy on a map in 2D | 2 if a `.pix` says so (a PNG: 1) | the clock | 0.25 s, as long as it lives |
| Torch: carried, or `light.torch` of a map | 3 - only the built-in look `torch` | the clock | 0.125 s |
| Anything else on a map (block, crate, pickup, decoration, a torch with a picture of its own) | 1 | - | - |
| Image of a screen rune | a grid, columns x rows | the rune | what the rune says, every cell the same |

### A figure (FlatView::figure, FlatView::pose)

- **The strip:** four cells of the same width side by side. A PNG says nothing of its cells and is cut into
  quarters; a `.pix` says their number (`pixels W H 4`; with two or three the last cell stands in for the missing
  ones, cells after the fourth are never shown, and one that names a single frame is cut into quarters like a PNG).
  The built-in figures are 16 x 16 a cell, the body about 7 wide and 15 high (assets/pixel/looks.txt: `figure`,
  recoloured as `figure.human`, `figure.elf` ...). A project names its own with `picture FILE` in the character
  rune or as the picture of a figure template (docs/testing/examples.md). A normal map `NAME_n.png` has the same
  cells.
- **Where a cell stands:** its bottom edge on the ground, its middle on the place of the figure. Facing left mirrors
  the cell about its middle. So every cell stands on its bottom row (only the cell in the air and the flight of a run
  may leave it), and head and torso sit on the middle of the cell: a body 1.5 pixels beside it jumps 3 pixels when
  the figure turns round.
- **Which cell:** in the air (not on the ground, or moving up or down faster than 1 m/s) cell 4 - for rising, the
  top and falling alike. Slower than 0.4 m/s: cell 1. Otherwise cell 2 or 3 by the place: every 0.6 m of the level
  the other one. The place, not the time: a figure that stops and goes on continues its step, and the legs go as
  fast as the figure.
- **So the pace is the speed:** a step cell shows for 0.6 m / speed. Pixelsprung's character runs 7.5 m/s (`rule
  run_speed` in its character rune): 80 ms a cell, 4 or 5 pictures of the game (4.8 on average - a conclusion from
  the numbers; stills of the game showed five in a row). For comparison: pages give a pose 160 ms in a run of four
  frames and 80 ms in one of eight (Slynyrd 8). No picture can change the 0.6 m.
- **What the engine draws with it - do not paint it:** a shadow on the ground below the figure (also below a jump, up
  to 3 m); the red blink of a hit; and for a character that carries a light (`light N`) the torch: the look `torch`,
  a strip 3 pixels wide and 9 high in front of the figure, at a fixed point in every cell - about 2 to 5 pixels in
  front of the middle of the cell, from 4 pixels above the ground upwards.
- **No cell for:** an idle that moves, a walk beside the run, rising apart from falling, a landing, a wind-up, an
  attack, being hit, being defeated (a figure without health is not drawn).

### An enemy (FlatView::enemy)

- **Two cells only from a `.pix`** (`pixels W H 2`); a PNG is one picture. They alternate, a quarter of a second
  each, as long as the enemy lives - also while it stands, and all enemies in step (one clock). Cell 1 is the pose of
  rest: the editor shows it, and a defeated enemy is cell 1.
- **What the engine adds - do not paint it:** the red blink of a hit (0.3 s); defeat (cell 1 squashed to 0.35 of its
  height at once - its rows are resampled -, shown for 0.4 s, then faded out over 0.4 s); a shadow on the ground as
  wide as the box of its template; mirroring by its direction.
- **The box of the template decides what a jump hits**, not the picture (Pixelsprung's slime: 14 x 10 pixels, a box
  of 1.75 x 1.25 m). Keep both cells inside it.
- The built-in slime is two pictures with the same cells: `enemy` (greys, tinted with the colour of the template) and
  `enemy.eyes` (not tinted).

### A flame

- **Only the built-in look `torch` is played** (3 x 9 pixels, 3 cells): 8 cells a second, a loop of 0.375 s. The
  torches of a map start at different cells; a torch with a picture of its own shows its first cell only.
- **It is drawn unlit** (it keeps its colours at night), and the light it gives flickers by itself: paint no glow,
  and do not try to flicker the light with the cells.

### Everything else on a map

One picture. A pickup bobs one pixel up and down around its place (a round takes about two seconds, the rounding
lets it rest at the top and at the bottom); a loose crate turns with the physics. Water, grass in the wind, a flag,
a crystal that pulses: engine work.

### A sheet of a screen rune (game/ScreenGraph)

- The node "Draw image" cuts an image of the project into columns x rows and draws the cell `frame` (1 = top left,
  row by row). The math node "Frame of an animation" gives that frame for a time: how many frames, how many a
  second, again and again or staying on the last one.
- **Every cell shows equally long.** A pose that holds takes two cells with the same picture (or the rune picks the
  cells itself).
- A rune draws images with a soft filter, in units of the interface: leave a transparent pixel around every cell
  (the neighbours bleed in), and expect even pixels only at whole multiples of the picture's size.
- Here an idle of four cells, an attack with a wind-up or an effect that loops can play today: on a title, in a
  menu, in a game its rune draws. The recipes with the numbers of the pages:
  [references/longer-animations.md](references/longer-animations.md).

## Sort the wish first

1. **The cells exist** - a stride that reads, a jump that reads, a slime that crawls, a livelier flame: draw them
   (the sections below).
2. **The engine has no cell for it** - an idle, a landing, an attack, a hit or defeat of a figure, a second state of
   an enemy, anything on a map that should move besides the flame: say so before drawing a frame, name the engine
   work (docs/TODO.md, "Animation of the pictures of a map in 2D") and what the existing cells can do meanwhile.
   Engine work follows CLAUDE.md: a building block every project can use (the picture or the project says which
   states it has, how many cells, their pace), the same for all players, never a case for one example.
3. **It plays in a screen rune** - any sheet: references/longer-animations.md.

Much of what a user calls animation is not in the pictures at all: how heavy a figure feels is how fast it gains and
loses speed, how a jump feels is its curve (cxong: a longer time to speed up reads as heavier; a jump that reaches
its top fast, holds and falls fast has a feel of its own). Here that is the character rune (`rule acceleration`,
`braking`, `jump_height`, `jump_duration`, `fall_gravity`, `jump_cut`), not a cell.

## Rules for every animation

- **The answer to a key is the next picture.** "when a player pushes a button they expect immediate feedback"
  (Slynyrd 9); "putting anticipation on player characters risks creating input lag" (Totten); the jump of Slynyrd's
  run-and-gun figure has no wind-up for that reason. An enemy is the opposite: its wind-up is how the player reads
  it - "anticipation is vital to enemy and boss design for warning the player" (Totten).
- **Key poses first, then as few frames as work.** Dead Cells' animator calls an animation done when it is
  convincing with the "least amount of frames possible", and adds frames only before or after the keys, "Never
  in-between". "The most important thing is to have really strong and extreme key frames" (Paul Robertson); the
  motion must read "from the keyframes alone" (Slynyrd 8). Animations of one or two frames in old games "still hold
  up well" (Caoili), and "Too many frames can ruin the effect you want" (Animating a Basic Attack). With two cells
  the poses are all there is: make them differ a lot.
- **Every pose is a silhouette.** Fill it black: are head, limbs and what it holds where one expects them? It should
  read "from just looking at it against a white background" (Kim) - and at the size of the game, not enlarged.
- **One pixel is a large step here.** A sprite 20 pixels wide moved by one pixel is "visually moving 4 times as much
  as a 100 pixel sprite would" (Breathing Life Into Your Sprites). So move few things, by one pixel, and mean it:
  "Just be bold, make the breathing 1px big!" (Hapiel). No motion by shifting shades (sub-pixel animation) at this
  size - see the reference.
- **Volume stays.** Squash and stretch keep the area: a pixel lower is a pixel wider (cxong; Totten: "maintain their
  volume"). A body that only gets bigger or smaller between cells is drift - "there's a slight size difference in
  her body" is a fault the author of Animating a Basic Attack had to repair. The tool below counts pixels per cell.
- **Anchors do not move.** The feet touch the floor, the shadow stays under the body, the middle of the face does
  not wander (WigglyPaint). Clusters, outline and colours stay as they are wherever nothing moves: "a single
  misplaced pixel can create an eyesore" in a loop (Slynyrd 8).
- **Uneven time, where there is a choice.** The same time on every frame looks robotic; hold the poses at the ends
  of a motion longer than those in between - twice as long in the breathing of Breathing Life Into Your Sprites,
  longer at the top of a jump (eishiya). "more drawings creates a slower action, while fewer drawings create a
  faster action" (Totten). On a map the engine sets the time; in a rune a hold is a cell drawn twice.
- **One thing that follows.** Hair, a scarf, a tail, a blink - one of them, a pixel behind the body: "Five details
  can make it hard to read" (WigglyPaint), and it must "support and not muddy" the main action (Cooper).
- **Not stiff, not cut out.** When a limb moves, the body answers (a lean, a bob): "If just the pant leg moved it
  would make the rest of her look frozen in stone" (Animating a Basic Attack); parts that are only shifted and never
  redrawn give "stiffly animated cardboard cut-outs" (Animating 2D Sprites). No mirror symmetry in a pose: "avoid
  twinning, where a character over-relies on symmetrical posing" (Totten).
- **A mirrored cell swaps its sides.** A sword on one hip changes to the other when the figure turns (Animating a
  Basic Attack; Slynyrd 50). Design for it or keep such details out.

## The cells of a map in 2D, one by one

### Standing (cell 1)

The pose everything returns to, and what the editor and the choice of a figure show. One cell cannot breathe, so the
pose itself has to live: weight on one leg, arms that are not mirror images, the head turned the way it looks. (A
conclusion from the rule on twinning; an idle that moves needs cells the engine does not have.)

### The two steps (cells 2 and 3)

- **Two cells are two key poses:** the stride (limbs at their extremes, the body leaning forward) and the pass (limbs
  close to the body). Slynyrd 8 calls contact and pass the crucial key frames and builds its run of three frames from
  stride poses and one neutral pass, with a bounce up and down.
- **Decide: a walk or a run - and draw that one.**
  - A walk always has a foot on the ground (the reverse of eishiya's sentence below - no page says it in these
    words). Its body is lowest when the legs are wide apart and highest when they pass (Slynyrd 50; Hapiel: a tiny
    walker "will feel more natural if he goes down when his legs are wide apart immediately!").
  - "Without both feet in the air for a bit, a motion is not a run" (eishiya). With only two cells the stride is that
    moment: both feet a pixel or more above the bottom row, the body at its highest; the pass stands on one foot, the
    body a pixel lower. (No page says which of two cells is the high one - this follows from eishiya's key frames,
    where the contact is the lowest point and the top has both legs off the ground.)
- **A bob of one pixel**, the right way round for the choice above. The tool shows it as the line over the cells.
- **Legs are shapes, not lines:** "block in the entire leg", thicker than one pixel, and give the two legs different
  colours so the eye can follow them (eishiya). Arms swing with the legs, opposite sides together (Slynyrd 50) -
  except a hand that holds the torch.
- **The same leg leads in every step** with two cells. That is how old games did it - "just 2 or 4 frames (in the
  4-frame cycles, only 3 distinct frames are often used)" (eishiya). Accept it.
- **Feet that slide** (a conclusion from the engine's numbers): one step is 1.2 m of way, about 10 pixels. In a walk
  a planted foot seems to keep its place when the feet of the stride cell are about that far apart.
- **The torch hand stays.** The engine holds the torch at one point over all four cells: a hand that swings leaves it
  hanging in the air, and whatever lies under the strip (in the built-in figure the front of the face) is covered.

### In the air (cell 4)

- **One cell for the way up, the top and the way down:** a pose that fits all three - the limbs tucked, as in the
  jump of one frame of Slynyrd 60 (poses of their own for up and down would add life and show the top: engine work).
  Legs together read as a stronger jump than legs apart (eishiya).
- **It must differ from standing at a glance** - it is the only sign that the figure has left the ground.
- **It may end a pixel above the bottom row**, the others not. More than that and the figure seems to land early.
  (A conclusion: the bottom edge of the cell is where the ground is.)
- **Head and torso on the middle of the cell** like every cell: turning in the air is common.
- No wind-up and no landing can be drawn; neither is missed as long as the answer to the key is instant.

### An enemy of two cells

- **Say its motion in one sentence** before drawing ("The slime is breathing", WigglyPaint). Two cells are a pulse:
  rest and squash, or rest and stretch.
- **The area stays:** "when slimes stretch outward, their slime distribution has to squash inward to compensate for
  the stretch" (imonk). The built-in slime has 107 and 108 pixels in its two cells.
- **The base keeps to the ground and drags:** a slime that crawls has "drag and friction involved at the base"
  (imonk). The page says no more; a conclusion from the drag: what touches the ground lags behind the mass above it,
  and eyes travel with the mass they sit in.
- **It pulses while it stands too** and at one pace whatever its speed (the engine): draw cell 2 so that it reads as
  breathing as well. For an enemy with legs the two cells are stride and pass as for a figure - but its feet slide
  when it is faster or slower than its legs. (A conclusion.)
- What a player needs most from an enemy - a wind-up before it does something - cannot be drawn today: engine work.

### The flame (three cells)

- **The foot of the flame stays, the tip moves.** A fire's core "doesn't really move"; shapes rise from it, break
  off, "shrink and dissipate and pop away" (Flash FX). Another animator names the order "Ascent - Swelling - Division
  - Reduction" (Clip Studio tip). In 3 x 4 pixels that is: the lowest pixel and the handle the same in all cells, the
  tip elsewhere in each.
- **The tips change sides:** "the tips point the opposite direction from the previous frame" (Flash FX) - the
  built-in flame goes middle, right, left.
- **A strong base that thins towards the top** (VFX Apprentice) - never a blob of one width.
- **The loop:** the step from the last cell to the first must be a step like the others, and no cell larger than the
  first ("don't go bigger than your original drawing", Flash FX). First and last are the hard ones.

## Review: stills, numbers, then the user's eye

Take the "before" pictures first, with the same commands.

### 1. The cells as stills

```sh
T=.claude/skills/pixel-animation/scripts/frame_sheet.py      # only the standard library; writes one PNG
python $T --look figure --out /tmp/figure.png                 # a built-in look: figure, enemy, enemy.eyes, torch
python $T --look figure --cells 2,3 --out /tmp/steps.png      # only the two steps, as the loop they are
python $T projects/X/images/hero.png --frames 4 --out /tmp/hero.png   # a PNG strip (it does not say its cells)
python $T projects/X/images/bat.pix --mirror --out /tmp/bat.png       # a .pix says them itself; as it faces left
python $T sheet.png --grid 4 2 --cells 1,2,3,4 --once --out /tmp/s.png   # a sheet of a rune, played once
```

Look at the PNG (not into the repository), then read the numbers:

- **Row 1** - the cells enlarged between two lines: the upper one at the highest pixel of all cells, so the bob
  shows (which cell is the high one, by how much); the lower one is the bottom edge, the ground of a map, with a tick
  at the place of the figure.
- **Row 2** - what changed from the cell before: green new, red gone, yellow another colour, dim the same. A part
  that is dim in every step is frozen; pixels that flip far from any moving limb are shimmer. The last picture lays
  all cells over each other: white is what every cell has - the anchors.
- **Row 3** - the cells at the size of the game on a light and a dark ground: does each pose read, can the two steps
  be told apart at once?
- **The table** per cell: pixels (volume), box, top row (bob), lowest row and where it touches (the feet), how far
  the mass of the pixels lies beside the middle (the jump when turning - an arm or a tail shifts it too: look whether
  head and torso are centred), colours. Per step: how much changes.
- **The notes** are hints, their limits rules of thumb of the tool: a cell above the bottom edge (right for the cell
  in the air and the flight of a run only), a body beside the middle, a step in which under 6 % changes (a blink, not
  a step), a number of pixels that changes by more than 12 % (tucked or spread limbs do that honestly; a body that
  grows does not), a colour only one cell has (it flickers), two cells that are the same picture.

### 2. Stills of the game

The cells alone do not show the torch, the shadow, the light or the level behind. A test run saves only its last
picture, so every still is a run of its own:

```sh
B=build/Release                 # Linux: build/linux-Release
D=/tmp/anim; mkdir -p $D        # a test folder outside the repository
bash -c 'for n in 300 301 302 303 304 305 306 307; do
  XDG_DATA_HOME="$1" LOCALAPPDATA="$1" "$0"/best3dgame --world W$n --match --project Pixelsprung --hold d \
    --frames $n --hidden --screenshot "$1/s$n.bmp" > /dev/null 2> "$1/s$n.log"
  echo "$n: $(grep -o "position ([^)]*)" "$1/s$n.log") $(grep -o "standing\|in the air" "$1/s$n.log")"
done' $B $D
python .claude/skills/pixel-animation/scripts/frame_sheet.py --shots $D/s30?.bmp --crop 548 336 96 104 --out $D/run.png
```

- `--hold d` runs to the right from the first picture on. In Pixelsprung the figure starts at x -67, runs about 90
  pictures over flat ground, falls into the first pit and starts again at the start: pictures 225 to 310 are its
  third run (the numbers above).
- **The cell in the air:** the same run, pictures 312 to 327 - they print "in the air" while it falls. It leaves
  the cut above: `--crop 500 300 200 200` holds it.
- **The mirrored cells:** `--hold a` runs to the left, but only for pictures 5 to 39; then the figure stands at the
  wall that closes the level. The camera is still on its way there, so the cut is wider: pictures 10, 16, 22, 28
  and 34 with `--crop 600 300 200 104`.
- **Every run is a sample, not the next frame of a film.** Without `--realtime` the figure itself is reproducible,
  but a run can be a picture behind: of eight such runs one repeated the place of the run before. The line each run
  prints says where the figure was - order the stills by it. At 7.5 m/s the places lie 0.125 m apart, and the step
  cell that is due follows from the place (`fmod(|x|, 1.2) < 0.6`: cell 2).
- `--crop X Y W H` cuts the same field out of every screenshot (1280 x 720); a picture pixel is 4 screen pixels
  there. The camera follows softly and looks ahead, so the figure is not at one place of the screen: look at one
  whole screenshot (`--crop 0 0 1280 720 --zoom 1`) before choosing the cut of another run.
- Look at day and night as pixel-art says (hour over the server API, docs/testing/examples.md): the flame and its
  light matter at night.

### 3. What only the user can see

Pace, flicker, sliding and weight show only in motion. After a change build, then ask the user to play and answer
questions a still cannot: Do the legs read as steps at full speed, or as a flicker? Do the feet seem to slide? Does
the figure jump sideways when it turns? Does the jump read from the first picture? Say in the report which of these
are unanswered.

## When the user says it looks wrong

| They say | Look at | In the pictures | In the engine |
|---|---|---|---|
| the legs flicker, the run is hectic | 0.6 m / `run_speed`: the time of a cell | two poses of large, simple shapes; nothing changes but legs, arms and one pixel of bob | the step is 0.6 m for every figure |
| the feet slide | the feet of the stride cell | about 10 pixels apart in a walk | the same |
| it stands there stiffly | cell 1 | weight on one leg, no mirror symmetry | no cells for an idle |
| it jumps sideways when it turns | "right of middle" per cell | head and torso on the middle of every cell | - |
| the jump floats, has no weight | the rules of the character first | one tucked pose that differs from standing | one cell for up and down, no landing |
| it feels sluggish or slippery | `rule acceleration`, `braking` | - | - |
| the torch floats or hides the face | the fixed point of the torch | the hand there in all four cells, the face clear of the strip | no hand point per cell |
| the enemy pulses while it stands, all at once | - | a cell 2 that also reads as breathing | the clock picks the cell |
| the defeated enemy looks crushed | - | - | the squash is the engine's |
| a loop pops | the step from the last cell to the first | a step like the others | - |
| pixels shimmer while it moves | row 2 of the sheet, colours per cell | clusters, outline and colours steady | - |
| cells of a rune look blurred or bleed | - | a transparent pixel around every cell | the soft filter of the interface |

## Checklist

- [ ] Does the engine play these cells at all (table)? If not: the engine work named, nothing drawn that cannot show?
- [ ] Every cell reads alone at the size of the game, also as a black shape; the two steps can be told apart at once?
- [ ] Standing and pass stand on the bottom row; only the cell in the air and the flight of a run leave it?
- [ ] Head and torso on the middle of every cell?
- [ ] A bob of one pixel, the right way round for a walk or for a run?
- [ ] Volume kept: the numbers of pixels close, a squash as much wider as it is lower?
- [ ] Clusters, outline and colours steady where nothing moves; no colour that only one cell has?
- [ ] One thing that follows at most, a pixel behind?
- [ ] Nothing painted that the engine adds: shadow, red blink, the bob of a pickup, defeat, the light of a flame?
- [ ] A torch bearer: the hand at the fixed point in all four cells, the face clear of the flame?
- [ ] A loop: the step from the last cell to the first like the others?
- [ ] Stills of the game looked at - and the user asked what only motion shows?

## Sources

Principles for games:
- Jonathan Cooper, The 12 principles of animation in video games (a chapter of Game Anim):
  https://www.gamedeveloper.com/production/the-12-principles-of-animation-in-video-games
- Christopher Totten, 12 Principles for Game Animation:
  https://www.gamedeveloper.com/game-platforms/12-principles-for-game-animation
- Eric Caoili, 5 tips for making great animations for 2D games (Paul Robertson, Jonathan Kim):
  https://www.gamedeveloper.com/art/5-tips-for-making-great-animations-for-2d-games
- Animating 2D Sprites (Game Developer): https://www.gamedeveloper.com/art/animating-2d-sprites
- Art Design Deep Dive: Using a 3D pipeline for 2D animation in Dead Cells:
  https://www.gamedeveloper.com/production/art-design-deep-dive-using-a-3d-pipeline-for-2d-animation-in-i-dead-cells-i-
- 80 Level, Tips on Making Fluid and Powerful Animations (Mariel Cartwright's talk on Skullgirls):
  https://80.lv/articles/tips-on-making-fluid-and-powerful-animations
- Yufei Zheng, The five fundamentals of game animation (a student's notes on a book the page does not name):
  https://yufeizheng.myblog.arts.ac.uk/2021/10/24/thesis-research-week-3-the-five-fundamentals-of-game-animation/
- cxong, 12 principles of animation in a platformer: https://cxong.github.io/2023/03/12-principles-of-animation

Small sprites, cycles and jumps:
- SLYNYRD (Raymond Schlitter), Pixelblog 8 - Intro to Animation:
  https://slynyrd.com/blog/2018/8/19/pixelblog-8-intro-to-animation
- SLYNYRD, Pixelblog 50 - Human Walk Cycle: https://slynyrd.com/blog/2024/5/24/pixelblog-50-human-walk-cycle
- SLYNYRD, Pixelblog 60 - Side View Run 'N Gun: https://www.slynyrd.com/blog/2026/1/26/side-view-run-n-gun
- Breathing Life Into Your Sprites and Animating a Basic Attack (chapters 10 and 11 of a pixel artist's tutorial,
  a copy at WPI): https://web.cs.wpi.edu/~claypool/courses/frontiers-06/samples/pixel-artist/chapter10.htm and
  https://web.cs.wpi.edu/~claypool/courses/frontiers-06/samples/pixel-artist/chapter11.htm
- Aseprite Community, a walk or run cycle of 16 x 16 (eishiya):
  https://community.aseprite.org/t/does-anyone-have-a-16x16-animation-walk-run-cycle/10479
- Pixel Joint, Animating tiny player sprite (jalonso, Hapiel):
  https://pixeljoint.com/forum/printer_friendly_posts.asp?TID=16389
- Pixel Joint, Sugar Glider Jump Animation (eishiya):
  https://pixeljoint.com/Forum/printer_friendly_posts.asp?TID=26346
- imonk, pixel tutorials on itch.io - run cycle, hero idle, slimes: https://itch.io/t/2491630/pixel-tutorial-run-cycle,
  https://itch.io/t/2489389/pixel-tutorial-hero-idle-animation, https://itch.io/t/1471610/pixel-tutorial-slimes
- JIK-A-4, walk cycle and idle cycle: https://itch.io/blog/526535/pixel-art-walk-cycle-animation and
  https://itch.io/blog/559673/pixel-art-idle-cycle-animation-tutorial
- Powerhoof, a walk cycle step by step: https://www.powerhoof.com/?p=975
- WigglyPaint, Pixel Art Animation Guide (the page of an app): https://wigglypaint.com/blog/pixel-art-animation-guide/

Attacks and what code adds to a hit (used in the reference):
- SLYNYRD, Pixelblog 9 - Melee Attacks: https://slynyrd.com/blog/2018/9/8/pixelblog-9-melee-attacks
- SLYNYRD, Pixelblog 53 - Punches and Kicks: https://www.slynyrd.com/blog/2024/11/25/pixelblog-53-punches-and-kicks
- SLYNYRD, Pixelblog 56 - Top Down Character Attack Animation:
  https://www.slynyrd.com/blog/2025/5/23/pixelblog-56-top-down-character-attack-animation
- GDQuest, a juicy attack: https://www.gdquest.com/library/juicy_attack
- Two posts by makers of add-ons for Godot (hit-stop, shake):
  https://forum.godotengine.org/t/game-feel-effects-that-stack-without-fighting-your-code-trauma-shake-real-time-hit-stop-and-apply-the-difference/146379
  and https://dev.to/saltmire/godot-4-screen-shake-and-hit-stop-in-one-script-11eh

Loops and effects:
- Flash FX, #12 Fire (the blog of a library of drawn effects): https://flashfx.blogspot.com/2015/06
- Clip Studio Tips, 2D Animation in Clip Studio Paint #7 (fire): https://tips.clip-studio.com/en-us/articles/2568
- VFX Apprentice, How to draw stylized fire flames:
  https://www.vfxapprentice.com/blog/how-to-draw-stylized-fire-flames
- SLYNYRD, Pixelblog 10 - Water in Motion: https://www.slynyrd.com/blog/2018/10/12/pixelblog-10-water-in-motion
- SLYNYRD, Pixelblog 33 - Wind Effects: https://slynyrd.com/blog/2021/7/16/pixelblog-33-wind-effects

Motion by shades (sub-pixel animation):
- 2D Will Never Die, Give your sprites depth with sub-pixel animation:
  http://2dwillneverdie.com/tutorial/give-your-sprites-depth-with-sub-pixel-animation/
- Tiny Warrior Games, Sub-Pixel Animation:
  https://tinywarriorgames.com/2019/01/04/game-development-pixel-art-sub-pixel-animation/
- Animator Techniques: Sub-Pixel Animation:
  https://someanimatorwannabe.substack.com/p/animator-techniques-sub-pixel-animation

Not readable when this was written, so nothing of them is in here: Pedro Medeiros' tutorials (the page about them
shows only images; one tip is told by Totten), the run cycle on medium.com, the tutorial on moddb.com, a flame
tutorial of Wacom (gone), Creative Bloq's best practice (only its first lines).
