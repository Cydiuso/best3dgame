---
name: game-effects
description: How to make visual effects in best3dgame look good and fit the game - teleport, spell, portal, pickup, crate or chest opening, level up, heal, explosion, impact, magic aura, muzzle flash, anything that glows or bursts - its phases (anticipation, burst, decay), timing in ms, colour ramps and shapes, light cast on the surroundings, shock rings, dust and grass, sound in step, budgets, and how to film and judge an effect. Use it before designing, drawing, coding or judging any effect of a screen rune (images, models, screen.light) or of a world, and whenever the user says an effect looks silly, cheap, flat, weak, plain, noisy or that it "does nothing to the surroundings". For blows and hits of a game in 2D of pixel pictures use pixel-attacks; for frames of a pixel sheet pixel-animation.
---

# Effects that are a pleasure to watch

A method, with what this engine offers and what it does not. Rules marked with a source number come from a page that
was read (end of file); the others are conclusions from the engine's code or from filming effects, and are a start to
tune, not laws. Add new ones the same way, not from memory.

## Method

1. **Say in one sentence what happens and what the player must read** ("the ball leaves here and arrives there").
   The effect serves that sentence; what does not, goes (1, 2).
2. **Film what there is**, with the same steps you will use afterwards, at noon, at night and in a dark place.
3. **Write the timeline before code**: acts with start and end in seconds, and for each the shape, the colour, the
   light, the sound and what the surroundings do. The rules of the game keep their own time: the picture's tail may be
   longer, the moment the player can act again may not move by accident.
4. **Build the big shapes first** (one primary shape per act), film, then add secondary motion, then light, then sound.
5. **Film, compare side by side, iterate.** Three rounds is normal.

## Phases

| Act | Time | What it does |
| --- | --- | --- |
| Anticipation | 150-400 ms (player's own action: under 350) | motion *inwards* or upwards, rising light and pitch; the thing itself shivers, squashes, stretches. It makes the burst expected (1, 4) |
| Burst | 50-120 ms to its peak, 2-3 pictures of white | the brightest, most saturated, largest moment, within the first quarter of the effect's life (1). Nothing is seen to vanish: the flash covers the cut |
| Travel / body | as short as readable, 100-250 ms | a head with the highest value and sharpest edge, a tail that thins (1) |
| Follow-through | 200-500 ms | rings run out, shards fly and slow down, the arriving thing overshoots and settles |
| Decay | 0.5-1.5 s, faint | embers, motes, light that cools and dies. Low contrast and opacity, gone before it hides anything (1, 3) |

- **Never linear.** Out-ease what flies out (`1 - (1 - q) ^ 3`), in-ease what is drawn in (`q * q`), let light fall
  exponentially (`math.exp(-t * 6)`) with a slower, weaker second light under it (1).
- **Offset the parts** by 20-80 ms: flash, ring, shards, dust, embers, grass. All at once reads as one blob.

## Value, colour, shape

- **Ramp:** warm white core, a light tint, the saturated hue, a darker neighbouring hue at the rim (e.g. white, mint,
  teal, blue violet). Pure white only for the instant of the flash; body in middle values (1). One hue leads, the
  second is small (1, 2).
- **No additive blending in screen runes:** `screen.image` draws with ordinary alpha, overlapping glows do not add up
  to white (5 describes what additive would do). So **bake the ramp into the picture** (white core, coloured rim) rather
  than tinting a white blob, and check against the brightest sky: there only the rim and the dark around carry it.
- **Contrast on a bright background:** a soft dusk behind the flash, as a **ring that is clear in the middle** - pictures
  of a screen rune lie over all 3D models, so a dark disc muddies the thing the effect is about.
- **Shapes tell the motion:** streaks point where they go, spiral arms for gathering, rings for a shock, shards and a
  four-point glint for the burst, soft dots for what is left. Mix hard and soft edges; a handful of clear shapes beat a
  cloud of equal dots (1, 2). Plain boxes and evenly thick circles look like a debug view.
- **Vary** size, speed, delay and life per particle from a hash of its number, not from `math.random` (the same
  picture every frame, and on every computer): `v = math.sin(k * 12.9898 + n * 78.233) * 43758.5453; v - math.floor(v)`.

## What this engine can do

### Screen runes (Luau `--!screen`, or nodes): over a ground in depth (`screen.ground` + `screen.ground_relief`)

| Want | Use |
| --- | --- |
| Glows, streaks, rings, shards | `screen.image` with `columns`/`frame` from one sheet, `turn` (degrees clockwise), `opacity`; a generator in the project (`tools/*.py`, Pillow) paints the sheet |
| A ring lying on the ground | the ring picture with a height of about a fifth of its width, at the feet |
| **Light on ground, rock, growth and models** | `screen.light({x, y, radius, strength, color})`, metres of the map |
| Water that glitters with it | call `screen.light` after `screen.ground` and *before* the front pass of `screen.water` |
| The thing itself glows, stretches | `screen.model` with `glow`, `squash`, `squash_direction`, `stretch`, `color`, `opacity` |
| Grass, plants and crowns bow | `screen.ground_shock({x, y, reach, strength, elapsed, speed})`, every frame with a rising `elapsed` |
| Burnt ground that stays | `screen.scorch` (before `screen.ground`, every frame) |
| Fire | `screen.fire` (it lights nothing: add a `screen.light`) |
| Broken rock flying | `screen.ground_debris` |
| Is there ground below? | `screen.ground_probe(x, y, radius, depth)` -> solid, found, height, frame |
| A place in the scene's depth on the screen | `screen.depth_point` |
| Sound, rumble | `screen.sound` (or the rules' `sound.play_at`), `screen.vibrate` |

**Light is what makes an effect belong to the world.** Facts (game/ScreenGraph.cpp, shaders/relief.frag):

- It needs a ground drawn with `fill_scale` > 0; without one the call does nothing.
- It falls off with `(1 - distance / radius)^2`: at half the radius a quarter is left. Take 2-3 times the radius you
  would guess: 8-16 m for a spell, strength 3-6 for a flash (0..8), 1-2.5 for an afterglow.
- It adds to sun and sky. At noon it needs about twice the night's strength to be seen (scale it by the daylight the
  rune knows); at night too much turns grey rock white. A light colour with a low red channel stays coloured
  (`3fdcb4`, not `a8f1ff`).
- 24 lamps a picture, further ones are merged with neighbours (docs/architecture.md still says 16: plan with that).
  One flash and one afterglow per place is enough; a travelling effect carries one light.
- Balls, crates and other `screen.model`s of the scene are lit too: no tinting by hand.

`screen.light` also lights a painted (flat) ground of a screen rune, the same call.

### Maps in 2D and worlds in 3D

- **A rune cannot spawn a light or particles there** (no such node or function). A map in 2D has the lights of its
  light objects and of a held torch; a world in 3D those of torches and fires. A short effect light or a particle
  burst for them is engine work (CLAUDE.md: a building block for every project) - say so and name it.
- What works: a screen rune drawing over the picture (`screen.depth_point` or the camera's own numbers for the place),
  `sound.play_at`, a shake of the view by `player.camera_signal` with a camera rune that shakes on "Signal arrives",
  projectiles (`player.shoot`, `enemy.shoot`; not drawn on a map in 2D, see pixel-attacks), and the engine's hit
  effects. For pixel sheets and hit feedback: pixel-animation, pixel-attacks.

## Sound

- Same acts, same instants: a rising layer through the anticipation that stops *at* the burst, one soft transient on
  the burst (all layers starting together, or it smears), a tail that rings out while the embers fall (6).
- The moment the thing vanishes or appears gets an audible mark, or the eye misses a fast move (6).
- Soft and low for calm games; keep high content short. A second cue for a variant with other timing beats one cue
  that is out of step.

## Budgets

- A burst: 30-120 `screen.image` calls for under a second is fine (limit 1600 draws of the whole screen; the HUD needs
  its share). One sheet for all pictures keeps them in few draw calls.
- Overdraw: a handful of large soft pictures, not dozens. Nothing draws with opacity near zero or size under a pixel.
- Compute from `age` (stateless): no tables of live particles, slow motion and replays work, joining late is right.
- Measure once at the player's resolution with the effect running (loop its age in a scratch copy of the project so
  the second half of a run is all effect) against the same run without. Under 16 ms a frame.

## Film and judge

```sh
python tools/dev.py shot NAME --project P --ui "...steps to the effect...; wait 120" --film FIRST 4 12 --size 1280 720
```

- `--film FIRST EVERY COUNT` makes a sheet (runs compute 1/60 s a picture: 4 = 67 ms). Find FIRST with a coarse film.
- The sheet shrinks every picture. For judging, a scratch script that imports tools/dev.py, replaces
  `dev.contact_sheet` with one that crops the region of the action and calls `dev.main()` shows it full size. Never
  put such a script into the repository.
- Noon, night, cave or indoors, over water; a second language if words are near.

Ask of each sheet: Where does my eye go in each picture? Is there one clear shape? Does it move *inwards* before it
bursts? Is the thing the effect is about ever hidden longer than 150 ms? Does the ground change colour? Is anything
left that looks like a sticker, a bubble, a UI ring? Are there pictures where nothing happens in the middle of the act?
Is the last quarter faint? Would it still read at half the size?

## Mistakes

- Everything appears at once and fades linearly. No anticipation: a teleport without a build-up ends abruptly (4).
- Evenly thick rings and symmetric rows of dots; a pale column of boxes as "light".
- Glow and no light on the world.
- Light tuned only at night (invisible at noon) or only at noon (white-out at night).
- A dusk behind the light that stays as strong by day: against a bright sky it is seen itself, as a dirty disc. Fade it
  with the daylight.
- A dark backing disc over the model; a big soft glow over the character for half a second.
- Particles that all start in one point on top of the thing that arrives (white speckles).
- Rings of air and ground both large, long and opaque: a soap bubble, a planet with rings.
- The tail so long or bright that the next turn is played under it (1, 2).
- A new global constant in a rune with a name another script uses for another number (a project's tests may forbid it).

## Sources

1. 10 design tips from the League of Legends VFX style guide (Riot's guide of 2017, which could not be read itself) -
   https://www.vfxapprentice.com/blog/10-league-of-legends-vfx-design-tips
2. Artistic principles of game VFX - https://www.vfxapprentice.com/blog/five-artistic-principles-gaming-vfx
3. VFX staples: shape, color and motion (anticipation, climax, dissipation) - https://80.lv/articles/vfx-staples-shape-color-and-motion/
4. A critique of a teleport without build-up - https://realtimevfx.com/t/2d-teleportation-unity/4170
5. Additive against alpha blending, a saturated layer below - https://realtimevfx.com/t/additive-alpha-blend-in-unity-shaderforge/2151
6. Sound of a teleport, its peaks on the frames of vanishing and arriving (a vendor's page, a hint) -
   https://morphic.com/resources/sounds/teleport-sound-effects
