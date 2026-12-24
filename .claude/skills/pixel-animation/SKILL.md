---
name: pixel-animation
description: How to animate pixel pictures in best3dgame and how to review an animation without seeing it move - the states of a figure (stand, walk, run, rise, fall, land, crouch, crawl, attack, hurt, defeat), of an enemy (idle, move, hurt, defeat), of a flame and of anything else of a map, and sprite sheets a screen rune plays (idle, attack, effects). Use it before drawing, changing or judging any frames (assets/pixel/looks.txt, a .pix or PNG strip of a project, a sheet for "Draw image"), whenever the user asks for a walk, run, jump, idle, attack, hit or death animation or wants a character, enemy or effect to move, and when they say a motion looks stiff, choppy, jittery, floaty or flickering, that feet slide, a jump has no weight or a loop pops - the first question is always which states the engine picks.
---

# Pixel animation

Rules for pictures that change over time: the cells of a figure, an enemy or a flame on a map in 2D (game/FlatView)
and the sheets a screen rune plays. The skill pixel-art says how one picture must look (palette, clusters, outlines,
the engine's light) - every cell is such a picture and follows it; this skill says what may change from one cell to
the next. The rules come from pages that were read (sources at the end) and from the engine's code; where a rule is
a conclusion drawn from both, it says so. Add new ones the same way, not from memory.

Two things decide everything here:

- **The engine picks the state, the picture says it.** A picture names its states in lines `anim` - which cells, how
  long each, by the time or by the way walked - and the engine picks one from what happens: a figure stands, walks,
  runs, rises, falls, lands, is hit, is defeated; an enemy rests, moves, is hit, is defeated; anything else of a map
  plays its idle. What the engine never picks (an attack, a wind-up) never shows on a map. Know the table below
  before drawing.
- **A session cannot watch.** It sees stills and numbers, never motion. Review what stills can prove - poses,
  anchors, volume, what changes per step - and leave the feel (pace, flicker, weight) to the user, with a precise
  question.

When rules collide: first the play (a key is answered by the next picture, an enemy's move can be read), then the
pose must read at the size of the game, then the motion may be smooth. "The first purpose it has to serve is for
gameplay" (Jonathan Kim, sprite animator, in Caoili's 5 tips).

## What the engine plays today

| What | States the engine picks | What picks the cell in a state | A picture without states |
|---|---|---|---|
| Figure of a player on a map in 2D (the own one and the others alike) | stand, walk, run, rise, top, fall (or air), land, crouch, crawl, attack, hurt, defeat | the time since the state began; a step by the way walked (`m`) | 4 cells: standing, two steps of 0.6 m, in the air |
| Enemy on a map in 2D | idle, move, hurt, defeat | the same; idle and move at a phase of its own per enemy | all its cells a quarter of a second each, as long as it lives |
| Anything else of a map: the tile of a block, a decoration, a torch (carried or `light.torch`), a pickup | idle | the clock: tiles of blocks in step, everything else at a phase of its own (by its place - the same on every client) | a `.pix` of several cells: 8 a second; a PNG: one picture |
| Image of a screen rune | the rune's: "Frame of a state of an image" plays a state of the `.pix` with its times | the rune | "Frame of an animation": every cell the same time |

### The lines of a picture (src/renderer/image/ImageFile.h)

```
pixels 16 16 11              a cell is 16 x 16; 11 cells lie side by side
anim stand 1 2 ms 700 500    a state: its cells from 1 (also ranges "3-6" and repeats "1 2 3 2"), how long each
anim run 3-6 m 0.6           a step: the next cell after 0.6 m of way instead of after a time
anim walk 12-15 m 0.4 below 3    a walk shows below 3 m/s (without "below": 3, FlatView::kWalkBelow), the run above
anim land 9 ms 110 once      once: it plays one time and stays on its last cell
hand 3 13 8                  the hand in cell 3: x 13, y 8 - a pixel of the cell, counted from 0 at its top left
hand 13 9                    without a cell: every cell that has no line of its own
hand 16 13 8 turn 45         the torch of cell 16 turned 45 degrees clockwise about the hand (90: level ahead)
image hero.png               the pixels are this PNG strip beside it (no rows): a picture drawn elsewhere
```

- `ms` takes one value for every cell or one per cell (default 100 ms). A cell beyond the strip is dropped; a state
  left without cells does not exist.
- A PNG says nothing of its cells. To give a PNG strip states, put a `.pix` beside it with `pixels W H N`,
  `image NAME.png` and its lines `anim` and `hand`, and name the `.pix` where the PNG was named (its normal map
  stays `NAME_n.png`).
- A state the engine does not pick (an attack, say) is kept, but no map plays it - only a screen rune can.

### A figure (FlatView::figure)

- **The state, in this order** - each one the picture lacks falls back to the next:
  1. **defeat** - no health left, from the moment of defeat. Without it the figure is not drawn at all.
  2. **hurt** - after a hit, as long as its cells last once; the engine's red blink comes on top.
  3. **attack** - a blow ahead (key "attack", when its character has `attack_damage`), as long as its cells last
     once, on the ground and in the air; never while crouching. Other players see it from the counter of blows. Make
     it short (the built-in: 70, 90, 160 ms - the pause between blows is 0.4 s): raised, struck through with a smear
     along the way of the weapon, followed through.
  4. In the air: faster up than 1.5 m/s (FlatView::kTopSpeed) **rise**, faster down **fall**, between them **top**
     (else rise or fall); each of them falls back to **air**.
  5. Crouching (the key down on the ground; PlayerState::sideFlags kSideCrouched, every client knows it): faster
     than 0.2 m/s **crawl** (else **crouch**), each falling back to crouch, then to **land**. The body is then
     `crouch_height` high (rule of the character, 1.25 m = 10 pixels): draw the crouch no higher, it fits under
     what that is high.
  6. **land** - after coming down from more than 0.12 s in the air, as long as its cells last once.
  7. Faster than 0.4 m/s: **walk** below its `below`, **run** above it; a picture with only one of them shows that.
  8. **stand**.
- **A state with `m` follows the way walked on the ground**, counted per figure: the legs go as fast as the figure,
  and a figure that stops and goes on continues its step. A move of more than 4 m at once (a start, a revival) is
  not counted as way.
- **A state with times begins when it is first shown** and loops (stand, rise, top, fall); land, hurt and defeat
  count from what began them.
- **So the pace of a step is the speed:** a cell shows for `m` / speed. Pixelsprung's character runs 7.5 m/s (`rule
  run_speed` in its character rune): with 0.6 m a cell shows 80 ms, about 5 pictures of the game, and the four cells
  of the built-in run take 2.4 m. For comparison: pages give a pose 160 ms in a run of four frames and 80 ms in one
  of eight (Slynyrd 8).
- **Where a cell stands:** its bottom edge on the ground, its middle on the place of the figure. Facing left mirrors
  the cell about its middle. So every cell stands on its bottom row (only cells in the air and the flight of a run
  may leave it), and head and torso sit on the middle of the cell: a body 1.5 pixels beside it jumps 3 pixels when
  the figure turns round.
- **The hand:** a character that carries a light (`light N`) holds the torch with its handle through the hand pixel
  of the cell shown, the foot of the torch a pixel below it, mirrored with the figure. Without a line `hand` it hangs
  0.4 m ahead and 0.55 m up - beside the pixel grid, the same in every cell (often over the face of a figure made
  for a hand).
- **Other players** are drawn the same way, from what every client knows (place, speed, on the ground or not, the
  hit, defeat): what one player sees of a figure, all see. The clock of the map is the server's: a flame, a tile or
  an enemy at rest shows the same cell on every client.
- **What the engine draws with it - do not paint it:** a shadow on the ground below the figure (also below a jump,
  up to 3 m; none when defeated), the red blink of a hit (0.3 s), the torch (the look `torch.held`, 13 x 9 pixels - the torch in its middle, room for the trail of a swing -, leaning forward; without it the upright `torch`), and on an enemy that is hit an 80 ms stop with a shake and the spark `hit.spark`. A figure defeated with "Falls apart"
  (node "Defeat player") is not drawn in its `defeat`: the engine cuts its first cell of `fall` (or `air`, `stand`) into
  five pieces - the top 35 % as the head, then two halves of the body and two legs - that fly and tumble, with blood
  (FlatView::burst): keep the head in the top third of that cell and the body and legs in the halves left and right.
- **The built-in `figure`** (assets/pixel/looks.txt; the figures and races of a project have it in their colors of hair, skin and trousers): 16 x 16 a
  cell, 17 cells - stand 1 2 (3200 and 140 ms: a blink - no breath, see Standing), run 3-6 (0.6 m each: contact,
  pass, contact with the other leg, pass), rise 7, fall 8, land 9 (110 ms), hurt 10 (250 ms), defeat 11, crouch 12,
  crawl 13 14 (0.35 m each: the feet shuffle), attack 16 15 17 (80, 170, 70 ms: the strike with the torch turned
  45 degrees, the torch playing its trail `swing` (`hold swing`), the thrust level ahead, back; skill pixel-attacks) - and a hand in every cell but 11 (x 11 standing: an arm of three
  pixels in front of the body - a longer one, held far ahead, looks stiff). Its details at 16 pixels: a lit streak
  in the hair, the lit side of the shirt, a belt with a buckle and a scarf whose loose end flutters behind it in the
  run, the rise and the fall (secondary motion that costs no pixel of the body). A recoloured look names its own
  colours for hair, its light, skin, shirt, its light, pants and scarf. It has no walk: the run shows at any speed.
  A project names its own with `picture FILE` in the character rune or as the picture of a figure template
  (docs/testing/examples.md).
- **No state for:** an attack or an action, a wind-up, climbing, swimming - nothing on a map tells the engine of them.

### An enemy (FlatView::enemy)

- **The state:** **defeat** from the defeat (0.8 s later it is gone, fading over the last 0.4 s; without the state
  the engine squashes its cell of rest to 0.35 of the height), **hurt** after a hit as long as its cells last once,
  **attack** from the start of its blow as long as its cells last once (only a template with "Strikes in 2D": the
  server's hit lands 0.95 s after the start - kMonsterStrikeAt -, so the wind-up fills those 0.95 s and the strike
  cell comes at that moment; it stands still meanwhile; keep the state under 1.45 s, the client forgets a blow then),
  **move** while it walks (else idle), **idle**.
- **Idle and move loop at a phase of their own per enemy** (by its number), so a group does not pulse in step. A
  `move` with `m` follows the way it went - its body keeps pace with its speed.
- The first cell of idle is the pose of rest: the editor shows it.
- **What the engine adds - do not paint it:** the red blink of a hit (0.3 s), the fade of defeat, a shadow on the
  ground as wide as the box of its template, mirroring by its direction.
- **The box of the template decides what a jump hits**, not the picture (Pixelsprung's slime: a box of 1.6 x
  1.0 m). Keep every cell inside it - and let it be a little lower than the body: a stomp then sinks the feet
  into the slime instead of leaving a gap above it.
- **The built-in slime** is two pictures with the same cells: `enemy` (greys, tinted with the colour of the
  template) and `enemy.eyes` (not tinted) - 16 x 16, 11 cells: idle 1 2 (600 and 450 ms), move 3 4 1 (0.25 m each:
  stretch, squash, rest), hurt 5 (300 ms), defeat 6 7 8 (100, 150 and 550 ms: flattened with the eyes shut, a
  splat, a puddle), attack 9 10 11 4 (450, 500, 150, 200 ms: it gathers back and up with a brow over its eyes - the
  warning, its own sign and not the red of a hit -, lunges ahead low and wide on the hit, settles). Every cell keeps
  its dark outline on both sides: a body one pixel too wide loses it there.
- On a map in 2D enemies patrol (the server, ServerMatch); only a template with "Strikes in 2D" winds up and strikes
  (Server::sideStrikeStart / sideStrikeLand), the others hurt by touch only.
- **Pixelsprung puts a defeated figure back at the start at once** (its rune GameMode: "Player was defeated" -> "Put player at
  the start"): its defeat cells do not show there - test them in a project whose figure stays down.

### A flame and everything else on a map

- **Idle, by the clock:** a torch (the built-in look `torch`: 3 x 9 pixels, 4 cells of 200, 150, 230 and 160 ms - a flame of a few pixels that
  changes faster than about five times a second flickers nervously; or a
  picture of its own), a decoration, a pickup, the tile of a block. The tiles of blocks go in step (water tiles flow
  as one surface); every other thing has a phase of its own from its place, the same on every client.
- The flame is drawn unlit (it keeps its colours at night) and the light it gives flickers by itself: paint no glow.
- A pickup also bobs a pixel up and down, a loose crate turns with the physics - neither is a cell.

### A sheet of a screen rune (game/ScreenGraph)

- The node "Draw image" cuts an image of the project into columns x rows and draws the cell `frame` (1 = top left,
  row by row). Two nodes give that frame for a time: "Frame of an animation" (how many frames, how many a second,
  every cell the same time, again and again or staying on the last) and "Frame of a state of an image" - a state of
  the image's `.pix` with its own cells and times (1 if it has no such state). With the second a pose holds longer
  without being drawn twice.
- A rune draws images with a soft filter, in units of the interface: leave a transparent pixel around every cell
  (the neighbours bleed in), and expect even pixels only at whole multiples of the picture's size.
- Here an attack with a wind-up or an effect that loops can play today: on a title, in a menu, in a game its rune
  draws. The recipes with the numbers of the pages: [references/longer-animations.md](references/longer-animations.md).

## Sort the wish first

1. **The engine picks a state for it** - a stride that reads, a jump, a landing, a hit, a slime that crawls, a
   livelier flame, a tile of water that flows: draw the cells and name them in lines `anim` (the sections below).
2. **The engine picks no state for it** - an attack or a wind-up of a figure or an enemy, a climb, a thing of a map
   that answers a touch or the wind: say so before drawing a frame, name the engine work (docs/TODO.md, "Games
   in 2D") and what the existing states can do meanwhile. Engine work follows CLAUDE.md: a
   building block every project can use (the picture or the project says which states it has, how many cells, their
   pace), the same for all players, never a case for one example.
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
  faster action" (Totten). A line `anim ... ms` gives every cell its own time, on a map and ("Frame of a state of an
  image") in a rune.
- **One thing that follows.** Hair, a scarf, a tail, a blink - one of them, a pixel behind the body: "Five details
  can make it hard to read" (WigglyPaint), and it must "support and not muddy" the main action (Cooper).
- **Not stiff, not cut out.** When a limb moves, the body answers (a lean, a bob): "If just the pant leg moved it
  would make the rest of her look frozen in stone" (Animating a Basic Attack); parts that are only shifted and never
  redrawn give "stiffly animated cardboard cut-outs" (Animating 2D Sprites). No mirror symmetry in a pose: "avoid
  twinning, where a character over-relies on symmetrical posing" (Totten).
- **A mirrored cell swaps its sides.** A sword on one hip changes to the other when the figure turns (Animating a
  Basic Attack; Slynyrd 50). Design for it or keep such details out.

## The cells of a map in 2D, one by one

### Standing (stand)

The pose everything returns to; the editor and the choice of a figure show its first cell. A large figure can
breathe: the pose of rest and the same with the chest a pixel up or down, the rest held longer ("make the breathing
1px big", Hapiel; the ends of a motion held longer, Breathing Life Into Your Sprites). A figure of about 16 pixels
cannot: a pixel is too much of it. The built-in first moved its upper body, then its head alone a pixel down - the
user found both too strong. It now blinks: the same pose with the eye shut, 3200 and 140 ms ("an idle action suits
small sprites better than breathing", Breathing Life Into Your Sprites; the flame of its torch moves as well).
The pose itself has to live too: weight on one leg, arms that are not mirror images, the head turned the way it
looks (a conclusion from the rule on twinning).

### The run and the walk (run, walk)

- **Four cells are two steps:** contact, pass, contact with the other leg in front, pass. Slynyrd 8 calls contact
  and pass the crucial key frames and builds its run from stride poses and a neutral pass, with a bounce up and down.
  The second contact is the first with the legs swapped, not mirrored - the far leg a darker colour, so the eye can
  follow the legs (eishiya). With two cells only the same leg leads in every step - "just 2 or 4 frames (in the
  4-frame cycles, only 3 distinct frames are often used)" (eishiya).
- **Decide: a walk or a run - and draw that one.** A picture may have both (`walk` with `below`).
  - A walk always has a foot on the ground (the reverse of eishiya's sentence below - no page says it in these
    words). Its body is lowest when the legs are wide apart and highest when they pass (Slynyrd 50; Hapiel: a tiny
    walker "will feel more natural if he goes down when his legs are wide apart immediately!").
  - "Without both feet in the air for a bit, a motion is not a run" (eishiya): his key frames have the contact as
    the lowest point and the top with both legs off the ground.
- **A bob of one pixel**, the right way round for the choice above. The tool shows it as the line over the cells.
- **Legs are shapes, not lines:** "block in the entire leg", thicker than one pixel (eishiya). Arms swing with the
  legs, opposite sides together (Slynyrd 50) - also a hand that holds the torch: the torch follows the hand pixel.
- **The way per cell (`m`) and the feet** (a conclusion from the engine's numbers): a planted foot seems to keep its
  place when it moves back by `m` x 8 pixels from one cell to the next (8 picture pixels are 1 m). A larger `m`
  slows the legs at the same speed, a smaller one quickens them.
- **The hand of every cell** (`hand CELL X Y`) is the pixel of the fist that holds the torch. The torch is 3 pixels
  wide and 9 high and stands from a pixel below that point upwards: keep the face clear of it in every cell. `turn
  DEGREES` turns it about the hand (clockwise facing right, mirrored facing left): a swing or a thrust without a
  picture of the torch for each direction. 90 and 0 keep its pixels square; other angles stair its edges - use them
  only in a short cell (the strike). `hold STATE` makes the held picture play one of its states in that cell (the
  built-in strike: `hold swing`, the trail of the flame): a smear of a held weapon belongs to its picture, so it turns
  and sits with it.

### In the air (rise, top, fall, land)

- **No wind-up before rise:** the jump answers the key at once (Slynyrd 9, Totten - "Rules for every animation").
- **Rise and fall differ:** going up the limbs gather or reach up, coming down the arms go up and the legs reach for
  the ground; a figure with one cell for all of it gives `air` (the jump of one frame of Slynyrd 60: limbs tucked;
  legs together read as a stronger jump than legs apart, eishiya). `top` is a held pose at the turn, optional.
- **Every cell in the air must differ from standing at a glance** - it is the sign that the figure left the ground.
- **The landing is short:** one crouched cell, the knees bent and the body a pixel or two lower and as much wider,
  for about a tenth of a second (the built-in: 110 ms). It is shown while the player may already run, so a longer
  one looks like the figure sticks to the ground. (A conclusion from the rules on volume and on the answer to a key;
  no page gives its length.)
- **Head and torso on the middle of the cell** like every cell: turning in the air is common.

### Hit and defeat (hurt, defeat)

- **hurt** is one pose thrown back from the blow, played once for about a quarter of a second (the built-in: 250
  ms); the engine blinks red over it. Longer and it hides what the player does next (a conclusion).
- **defeat** plays once and stays on its last cell: a figure falls and lies; an enemy splats and leaves a puddle.
  An enemy is gone 0.8 s after its defeat and fades from 0.4 s on: a longer defeat is cut off.
- Both keep to the ground and the middle of the cell like every cell.

### An enemy (idle, move)

- **Say its motion in one sentence** before drawing ("The slime is breathing", WigglyPaint): the idle a breath,
  the move a crawl - stretch, squash, rest.
- **The area stays:** "when slimes stretch outward, their slime distribution has to squash inward to compensate for
  the stretch" (imonk). The built-in slime has 92 to 102 pixels in its cells of idle and move.
- **The base keeps to the ground and drags:** a slime that crawls has "drag and friction involved at the base"
  (imonk). The page says no more; a conclusion from the drag: what touches the ground lags behind the mass above it,
  and eyes travel with the mass they sit in.
- **A move by way (`m`)** keeps the crawl in step with the speed: the body does not slide over the ground when the
  template is faster or slower. For an enemy with legs the cells are those of a figure's run or walk.
- What a player needs most from an enemy that attacks - a wind-up before it acts - has no state on a map: enemies
  there only patrol (engine work if they ever act).

### The flame (idle of the torch)

- **The foot of the flame stays, the tip moves.** A fire's core "doesn't really move"; shapes rise from it, break
  off, "shrink and dissipate and pop away" (Flash FX). Another animator names the order "Ascent - Swelling - Division
  - Reduction" (Clip Studio tip). In 3 x 4 pixels that is: the lowest pixels and the handle the same in all cells,
  the tip elsewhere in each.
- **The tips change sides:** "the tips point the opposite direction from the previous frame" (Flash FX) - the
  built-in flame goes middle, right, low, left.
- **Uneven times:** a flame that flickers by the same beat looks mechanical; the built-in holds its cells 200, 150,
  230 and 160 ms (faster read as nervous) (a conclusion from the rule on uneven time).
- **A strong base that thins towards the top** (VFX Apprentice) - never a blob of one width.
- **The loop:** the step from the last cell to the first must be a step like the others, and no cell larger than the
  first ("don't go bigger than your original drawing", Flash FX). First and last are the hard ones.

## Review: stills, numbers, then the user's eye

Take the "before" pictures first, with the same commands.

### 1. The cells as stills

```sh
T=.claude/skills/pixel-animation/scripts/frame_sheet.py      # only the standard library; writes one PNG
python $T --look figure --out /tmp/figure.png                 # a built-in look: figure, enemy, enemy.eyes, torch
python $T --look figure --state run --out /tmp/run.png       # the cells of a state, as its line anim plays them
python $T --look figure --cells 7,8,9 --once --out /tmp/j.png # any cells in any order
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

The cells alone do not show the torch, the shadow, the light or the level behind. `--screenshot-from N` saves every
picture from N to the last (`--frames`) as `NAME_NNNN.bmp` beside the name of `--screenshot`, at a fixed 1/60 s per
picture - a film of the game in stills, reproducible:

```sh
B=build/Release                 # Linux: build/linux-Release
D=/tmp/anim; mkdir -p $D        # a test folder outside the repository
XDG_DATA_HOME=$D LOCALAPPDATA=$D $B/best3dgame --world $D/w --match --project Pixelsprung --hold d \
  --frames 60 --screenshot-from 20 --screenshot $D/s.bmp --hidden
python $T --shots $D/s_0020.bmp $D/s_0025.bmp $D/s_0030.bmp $D/s_0035.bmp --out $D/whole.png
python $T --shots $D/s_00[2-5]?.bmp --crop 540 316 112 124 --out $D/run.png
```

- `--hold d` runs to the right from the first picture on (Pixelsprung starts at x -67 and reaches its first pit after
  about 90 pictures); `--hold d,space` jumps once at once - rise, fall, landing and the run again lie between pictures
  20 and 90 (the cut of the air: `--crop 500 300 200 200`). `--hold a` runs only 39 pictures to the wall at the left.
- **An enemy:** over a server (docs/testing/examples.md, `--mode 1 --project Pixelsprung`), the client with
  `--realtime --frames 520 --screenshot-from 400`, and the figure put beside a slime over the API (`teleport 0 -44 0
  6`): the slime on the hill to its right crawls back and forth. With `--realtime` the pictures follow the clock,
  not 1/60 s each - a sample, so order them by what they show.
- **Other players:** two clients over a server, one with `--hold d,space`, the other saving pictures: its figure
  must run, jump and land as the own one does.
- Writing a BMP takes time: about 0.4 s a picture, also in the release build - a film of 40 pictures is 15 s.
- `--crop X Y W H` cuts the same field out of every screenshot (1280 x 720); a picture pixel is 4 screen pixels
  there. The camera follows softly and looks ahead, so the figure is not at one place of the screen: look at whole
  screenshots first, then choose the cut.
- Look at day and night as pixel-art says (hour with `--time H`, or over the server API): the flame and its light
  matter at night.

### 3. What only the user can see

Pace, flicker, sliding and weight show only in motion. After a change build, then ask the user to play and answer
questions a still cannot: Do the legs read as steps at full speed, or as a flicker? Do the feet seem to slide? Does
the figure jump sideways when it turns? Does the jump read from the first picture? Say in the report which of these
are unanswered.

## When the user says it looks wrong

| They say | Look at | In the pictures | In the engine |
|---|---|---|---|
| the legs flicker, the run is hectic | `m` / `run_speed`: the time of a cell | four poses of large, simple shapes; nothing changes but legs, arms and one pixel of bob; a larger `m` | - |
| the feet slide | the planted foot against `m` x 8 pixels a cell | `m` that fits how far the foot moves back | - |
| it stands there stiffly | the cells of stand | a breath of one pixel, held longer at rest; weight on one leg | - |
| it jumps sideways when it turns | "right of middle" per cell | head and torso on the middle of every cell | - |
| the jump floats, has no weight | the rules of the character first | rise and fall that differ; a short landing | - |
| it sticks to the ground after a jump | the `ms` of land | one cell, about 0.1 s | - |
| it feels sluggish or slippery | `rule acceleration`, `braking` | - | - |
| the torch floats or hides the face | the lines `hand` | the hand pixel on the fist in every cell, the face clear of the torch | - |
| the slime slides while it crawls | `m` of its move against its speed | a crawl whose base drags | - |
| the defeated enemy looks crushed | does it have `defeat`? | a splat and a puddle of its own | without it the engine squashes |
| a hit or a defeat is not seen | the `ms` of hurt and defeat | hurt about 0.25 s; defeat within 0.8 s for an enemy | the blink and fade are the engine's |
| a loop pops | the step from the last cell to the first | a step like the others | - |
| pixels shimmer while it moves | row 2 of the sheet, colours per cell | clusters, outline and colours steady | - |
| cells of a rune look blurred or bleed | - | a transparent pixel around every cell | the soft filter of the interface |

## Checklist

- [ ] Does the engine pick these states at all (table)? If not: the engine work named, nothing drawn that cannot show?
- [ ] Every state the picture has is named in a line `anim`, with its times or its way; land and hurt `once`?
- [ ] Every cell reads alone at the size of the game, also as a black shape; contact and pass can be told apart?
- [ ] Every cell on the ground stands on the bottom row; only cells in the air and the flight of a run leave it?
- [ ] Head and torso on the middle of every cell?
- [ ] A bob of one pixel, the right way round for a walk or for a run?
- [ ] Volume kept: the numbers of pixels close, a squash as much wider as it is lower?
- [ ] Clusters, outline and colours steady where nothing moves; no colour that only one cell has?
- [ ] One thing that follows at most, a pixel behind?
- [ ] Nothing painted that the engine adds: shadow, red blink, the bob of a pickup, the fade of defeat, the light of a flame?
- [ ] A torch bearer: a hand in every cell, on the fist, the face clear of the torch?
- [ ] A loop: the step from the last cell to the first like the others?
- [ ] Stills of the game looked at (`--screenshot-from`) - and the user asked what only motion shows?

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
