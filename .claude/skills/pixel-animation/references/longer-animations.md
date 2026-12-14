# Longer animations: recipes with the numbers of the pages

For animations of more cells or other states than a map in 2D plays (SKILL.md, "What the engine plays today").
They can play today as the sheet of a screen rune ("Draw image" with "Frame of a state of an image": the cells and
times of a line `anim` of its `.pix`; or "Frame of an animation": every cell equally long, a hold is a cell drawn
twice); a state a map does not pick (an attack, a wind-up) needs engine work first. The rules of SKILL.md hold for all of them; this file adds how
many frames, how long and in which order - as the pages say it, each with its page (the list is at the end of
SKILL.md). Numbers are those of one artist for one figure: a start, not a law.

Contents: Idle - Walk and run of more frames - Jump of more cells - Attacks - A hit: what code adds - Loops of
scenery (water, wind, fire) - Motion by shades - Closing a loop

## Idle

- **What it needs:** movement at all. Old role-playing games reused the walk of two frames; the most common idle is a
  breathing that bounces; its effort should fit the size of the project (Slynyrd 8).
- **Small sprites:** an idle action (a tapping foot) suits them better than breathing; on a large sprite breathing
  that is missing gets noticed (Breathing Life Into Your Sprites). "Just be bold, make the breathing 1px big!"
  (Hapiel) - at this size there is nothing between a pixel and nothing.
- **Frames:** two or three states are enough (WigglyPaint). One of three frames: hands up one pixel and head down
  one, then the body down one (JIK-A-4). One built from two keys - upright, and the knees bent a little with the
  upper body moved down: two frames were "not enough", a third in between helped, four read "smooth enough" (imonk).
- **A blink** every eight frames; every four is "too often and unnatural for me" (imonk).
- **Time:** 200 ms a frame for a game of turns, 125 ms for an action game (imonk); 120 ms a frame for idle and walk
  (Slynyrd 60). Hold the ends: at the top of a breath "the frame is shown for twice as long as the 'transition'
  frames". In fast and out slowly reads as out of breath, the other way round as calm (Breathing Life Into Your
  Sprites).
- **What may move:** hair, a blink, the breath, arms or a weapon that sway, knees that bend (imonk's list) - pick one
  or two. The chest keeps its shape, only its top shifts by a pixel (Breathing Life Into Your Sprites).

## Walk and run of more frames

- **How many:** eight is the "optimum fluid animation", six "a nice middle ground", four show the key poses but the
  cycle "feels somewhat lacking on it's own" (Slynyrd 50). Six "work well in most cases", too many in-betweens make
  it "sluggish" (Slynyrd 8). Begin with about six and rough the motion in the lowest number that works (Powerhoof).
  A small sprite may have no room for more than a few (Slynyrd 60 - its figure is 8 x 16, the size of the built-in
  one).
- **Key poses of a walk, in order:** contact (heel down, limbs at their extremes, the body lowest), down (the foot
  flat, the weight moving over it), pass (the legs cross, the tallest point), up (the leading leg farthest forward
  and off the ground). The second half mirrors the first (Slynyrd 50 and 60).
- **Fewer frames:** from eight take out the recoil frame for six, then the high point for four (Slynyrd 8).
- **Time:** 80 ms a pose with eight frames and 160 ms with four - the same energy (Slynyrd 8). A walk 120 ms a
  frame, a run 60 ms (Slynyrd 60).
- **A run** is the walk with head and torso leaned forward, a longer stride, more bounce and a faster pace, the head
  "slightly down" (Slynyrd 60). Its key frames: a leg meets the ground (the lowest point), the other leg passes it,
  the top with both legs off the ground, then the same for the other leg; at small sizes neighbours among these merge
  into one frame (eishiya). One run of eight frames: a ready pose with both legs bent, a small hop with the raised
  foot kicked out, the second half mirrored (imonk).
- **The head** follows a wave of triangles, not a sine - that feels more alive (Slynyrd 50).
- **Arms** swing with the legs, opposite sides together: a foot going back, its hand going forward (Slynyrd 50,
  JIK-A-4).
- **Carrying something:** copy the cycle and replace only the arms (the gun of Slynyrd 60).
- **Clothes:** few lines of folds, their anchor points and direction the same in every frame (Slynyrd 50).
- **Order of work:** silhouettes in flat colour before any detail; body and head first, then legs, then arms, then
  small things; keep spare frames for the end so that a change of timing does not mean new drawings (Powerhoof).

## Jump of more cells

- At the least one frame with the limbs tucked; poses of their own for up and down add life and show the top; no
  wind-up, because it delays the answer to the key (Slynyrd 60).
- **The squash without the wait:** a squash frame at the very start while the figure leaves the ground at once, then
  the stretch (Pedro Medeiros' way, as Totten tells it).
- Stretch during the fast part, squash at the top and on impact (Cooper).
- **Landing:** a quiet pose that reuses the crouch, head and arms dipped on its first frame - or a bend of the knees
  shown for a split second (Slynyrd 60).
- **The top holds longer** (its frame doubled with small changes), so that what trails can catch up; legs together on
  the way up make the jump stronger; loose parts drag - ears flat on the way up and stretched on the way down, a tail
  that stays where it was until the body pulls it (eishiya).
- The curve is code, not drawing (SKILL.md, "Sort the wish first").

## Attacks

- **The player's figure:** the strike itself is quick, the weight sits after it, in the follow-through (Cooper: a
  sword that swings at once looks light without it). "Too much anticipation will give a
  nasty feeling of input lag, and too much recovery will make your character feel sticky and vulnerable" (Slynyrd 9).
  A jab "should strike quick without any wind up" (Slynyrd 53). Where a wind-up is wanted, one frame does much:
  "Having even a frame of anticipation will make your move much better in terms of readability" (Cartwright).
  Anticipation is "a controversial topic in video games" - designers want as little as possible, animators as many
  frames as possible (Cooper).
- **An enemy:** the wind-up is longer, it is the warning; the stronger the blow, the longer (Cooper, Totten).
- **Phases of one attack of six frames** (Slynyrd 56, a figure seen from above): anticipation (one frame, the longer
  the heavier the weapon), a smear over several short frames, follow-through (one frame: the full reach, "moving into
  the target 1 more pixel without any smear effects", held longer), recover (one frame, between follow-through and
  the idle); a hammer adds one short frame of rebound. Its times in ms, frame by frame as the page lists them
  (it does not say which number is which phase): sword 100, 50, 50, 50, 100, 50 (400 in all); spear 200, 50, 50, 50,
  150, 50 (550); hammer 250, 50, 50, 50, 300, 100 (800). A longer wind-up feels stronger "but results in more input
  delay in the context of gameplay".
- **Smears:** "Usually a single smear frame can get the job done"; heavy weapons take a slower wind-up and recovery,
  but "the smear frames should always be few and fast" (Slynyrd 9). Only on the strike: "refrain from using smear
  effects" on the jumps into the wind-up and out of the recovery (Slynyrd 56). A smear follows the path from stance
  to follow-through and keeps its colours simple (Slynyrd 9, 53). A good smear instead of more in-betweens (Caoili).
- **Overshoot:** after the recovery the stance moves "one pixel to the left for one frame" - "The faster the object
  is moving the greater the overshoot" (Slynyrd 9); one frame past the target, then back (Cartwright).
- **Holds:** the pose of the wind-up, and at times the frame of the impact, "for a few extra frames" - it "should be
  subtle, and not held for too long" (Slynyrd 9). The frame of the hit a little longer (Slynyrd 53). Hold the pose
  after a sword swing "so the player sees it" (Cooper).
- **When control returns** is a frame the animator sets: the follow-through plays out only "if no new input is given"
  (Cooper). Or the swing is an object of its own that "can last longer than the character's movement" (Totten).
- **Few frames are enough:** a punch reads faster "over 2 frames than it does over 5" (Cooper); the arc of a sword
  takes "only 2 frames" (Zheng); Dead Cells animates attacks pose to pose and lets effects carry the rest - "we
  utilize VFX to give a sense of movement, impact and strength". "You don't have to make every frame perfect as long
  as your motion is readable" (Cartwright).
- **The area it hits** stays balanced whichever way the figure faces - Slynyrd 56 varies the poses on purpose for
  that.

## A hit: what code adds

None of this is drawn into a frame; it would be engine work here (a node or a value every project can use, the same
for all players).

- **A flash** of the one that is hit: the engine blinks red; GDQuest's example blinks white.
- **A push back** that starts strong and fades (GDQuest).
- **A short freeze (hit-stop):** "freezes the characters for a single frame" (Zheng); "one to several frames", or
  only for critical hits (GDQuest). Two posts by makers of add-ons for Godot give numbers: "60–120 ms is plenty",
  because longer "feels laggy instead of punchy". (A conclusion for this engine: the server runs the game for all
  players and cannot stand still for one hit - a freeze could only hold the pictures of one client.)
- **A shake of the view** that grows with the square of its strength - "small hits stay subtle, a big hit is a real
  jolt" (both posts) - and at most one shake and one freeze a frame, however many hits it had (the forum post).

## Loops of scenery

**Water** (Slynyrd 10):
- A wave starts as a chain of ovals; a chain of the same ovals "can be tiled" and shows before any frame is drawn
  whether the loop closes. Circles for short, deep waves, wide ovals for shallow ones; crests are "slightly steeper
  than the inverse dips". Get the shape right, then move it.
- A waterfall has three parts: the mouth (the brightest), the flow (bands that "sag and darken as they move
  downward" and break up at the bottom) and the splash, which loops "in sync with the flow".
- A surface that sparkles: a loop of six frames, "All the motion is simple linear movements".

**Wind** (Slynyrd 33):
- Cloth and hair: points along the edges the wind moves, waves that start small and grow as they leave the form, all
  the same distance apart and at one speed - that closes the loop. The example: points 12 pixels apart that move 2
  pixels a frame, a loop of six frames. "Flat color works fine for most small sprites and keeps the motion pure."
- A small tree: "one wave per loop"; each ball of leaves goes one pixel up and right, one down, one left, back to
  where it began; 0.2 s a frame.
- Leaves that rustle: one leaf at a time in the direction of the wind, each two to four positions; for a moderate
  breeze "4 frames should be sufficient".
- Things that fall: a particle of 2 x 2 pixels that moves one pixel a frame.

**Fire of more frames** (Flash FX):
- A base that stays (in a calm fire most of its volume); shapes that rise from it, break off, shrink and pop away;
  curves that go from an S to a C and back.
- Build the loop from its seam: draw the first and largest frame, copy the first two drawings to the end of the
  loop and delete them at its start, then draw the frames in between; no frame larger than the first one.
- The outline: an S for the direction, bites taken out with C shapes, hooks for the sharp points, in several sizes -
  not "a glob of toothpaste" (VFX Apprentice).

## Motion by shades (sub-pixel animation)

- **What it is:** "animating your anti-aliasing" - "don't move the sprite — move its colors" (2D Will Never Die):
  shades change so that an edge seems to move by less than a pixel.
- **What it needs:** room and colours. Its examples are figures of 34 to 50 pixels with many shades; "more subtle
  movement requires more color" (2D Will Never Die), and it "works better for sprites that are larger" (Tiny Warrior
  Games). On a tiny figure the critics of Pixel Joint advise against it: it needs an asset that is big enough for
  it, and every pose must be done that way or one of them "could just end up reading blurry in gameplay" (jalonso).
- **Here** (a conclusion): not for the pictures of a map. A figure of 15 pixels has 8 colours, alpha is 0 or 255, and
  pixel-art forbids softening an outline towards a background that changes with the hour.

## Closing a loop

- The step from the last frame to the first must be a step like every other: a loop that "snaps back to the start" is
  one of the common faults (WigglyPaint). Matching the last frame to the first is "not simply enough" - what was
  moving must still be moving across the seam (Zheng).
- Build it from the seam (the fire above), or make the motion a whole number of equal steps (the wind above).
- Check it with the frame tool: the step back to the first cell is the last line of its table.
