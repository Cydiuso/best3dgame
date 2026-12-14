---
name: pixel-art
description: How to make and review pixel pictures for maps in 2D of best3dgame - tiles, props (trees, rocks, crates, lanterns), figures, enemies, pickups, backdrops, their frames and normal maps - and how to judge whether a level in 2D reads well. Use it before drawing, generating (tools/pixel_art.py, assets/pixel/looks.txt, .pix or PNG files of a project) or judging any pixel art or screenshot of a map in 2D, and whenever the user wants 2D graphics that look better, clearer or more consistent - also when they only say a level looks noisy, flat, muddy or hard to read.
---

# Pixel art for maps in 2D

Rules for the pictures of a map in 2D (game/FlatView): what the engine fixes, how pictures must look, how to check
them. They join CLAUDE.md (art design: stylized, painted, a Valheim-like palette, no neon, no kitsch) with what
experienced pixel artists agree on. The rules come from pages that were read (sources at the end) and from the
engine's code; a few are conclusions drawn from both (the ceiling for light values, one polarity per level). Add
new ones the same way, not from memory.

When rules collide: first the play space must read at a glance (where can I stand, what hurts, what can I take),
then the picture must hold under the engine's light at every hour, then it should be pretty. Readability beats
realism.

## Where pictures come from

- **Images of a project:** PNG or `.pix` files in its folder `images` (a built-in example: assets/projects/NAME/images,
  embedded - rebuild afterwards). The map names one per object (`picture ID FILE`, inspector "Picture in 2D"), a
  character rune with `picture FILE`, an enemy template with its picture, the scene up to three `backdrop FILE` lines.
- **Pixelsprung's pictures** are drawn by `python tools/pixel_art.py` (from fixed seeds: the same every run), then
  `python tools/jump_level.py pixelsprung` if the level uses new ones. Change the generator, never the PNGs by hand.
- **Building blocks of pixel_art.py:** `stones()` (chiseled rock that tiles), `soil()` + `pebble()`, `bricks()` (rows
  that add up to the tile), `grass_cap()`, `blob()` (a crown of leaf clumps), `facets()` (a body of flat facets with
  their normals), `trunk()`, `blade()`, `frond()`; `tone(ramp, step)` picks one shade; `near(colour)`
  gives the nearest colour of the palette (for a rim or a shadow: mixing would add a near-twin). All greens are
  stretches of `GREEN`, all greys of `GREY`. A drawing says its
  form with `pic.rise(x, y, height)` or `pic.face(x, y, normal)`; `pic.tidy()` removes orphan pixels;
  `pic.outline()` tints the rim of a prop.
- **Built-in looks of the engine** (figures, slime, crate, crystal, pickups, torch, cloud, the two blocks): text
  pictures in assets/pixel/looks.txt (format in its header: `pixels W H [FRAMES]`, `color C #RRGGBB`, `row ...`; `.`
  is transparent; `picture NAME like OTHER` recolours one). A project's `.pix` file uses the same format. The looks
  have no normal maps: they are lit as flat cut-outs.
- After any change to an example: rebuild, then `python tools/example_projects.py` (it takes the editor of
  build/Release; `--build build/Debug` if only that one is current) - it rewrites the user's projects
  "NAME (wird ersetzt)".

## What the engine fixes

Know these before drawing - most of them decide what a picture may and may not contain.

- **Scale:** 8 pixels are 1 m; a block (2 m) is a tile of 16 x 16. The view shows about 22 m of height - at 1280 x 720
  that is 320 x 180 picture pixels, each a square of 4 x 4 screen pixels (6 x 6 at 1080 lines). Judge every picture
  at that size: what is subtle in an editor at 800 % is either invisible or a visible checkerboard here.
- **Pixel for pixel, never scaled.** "Faces left" mirrors a picture (its normal map with it). The exception are
  crates: any picture of a crate is fitted into a square of 0.8 m - 6.4 picture pixels, so even the built-in 8 x 8
  crate comes out with uneven pixels -, and a loose one turns with the physics. A PNG with a side over 1024 pixels
  is halved and blurred: keep pixel art small.
- **Tiles** are exactly 16 wide; a top tile may be taller (grass or moss reaching above the block, the collision
  stays the block). A block that stands on y = 0 is repeated downwards with its own picture to the bottom of the
  view: the lowest row of a level takes fill tiles, never a top tile. **Props** stand on their bottom middle: no
  empty rows below them, or they float. Hanging things (ivy, roots) are placed by their height below a ledge.
- **Alpha is 0 or 255.** A half-transparent pixel would mix with whatever lies behind it - and that changes with the
  hour, the backdrop and the haze -, and only pixels with an alpha of 128 or more cast a shadow.
- **Frames:** a figure's own picture has four frames side by side, each a quarter of its width: standing, two
  steps, in the air (the built-in figures: 16 x 16 per frame, the body about 7 wide and 15 high). The two steps
  alternate, a new one every 0.6 m of way. An enemy's picture has two frames if a `.pix` file says so (a PNG: one);
  they alternate, a quarter of a second each, while it moves. The torch has three. An object of the map shows one
  picture.
- **Motion the engine adds - do not paint it:** pickups bob by one pixel; a figure or enemy that is hit blinks red
  (0.3 s); a defeated enemy is squashed flat and fades (0.8 s).
- **Order:** sky and backdrops, then what stands still (tiles, decorations, fixed crates), then what moves (pickups,
  loose crates, enemies, figures), then the haze of the depth. Nothing of the map lies in front of the figures:
  there is no foreground layer, a decoration is always behind the play plane.
- **Backdrops** (up to three, far to near) repeat to the sides and scroll with 15 %, 35 % and 55 % of the level's
  speed (one alone: a third). They get no normal map (`BACKDROPS` in pixel_art.py); the engine tints each towards
  the sky's horizon colour (45 %, 27 % and 10 % of the way) and multiplies it with the light of the hour. Their
  lowest 12 rows fade into the average colour of the bottom row, which also fills the view below. So paint a
  backdrop for a neutral noon, bake no time of day into it, and keep its bottom rows one calm colour.
- **The depth:** from 2.5 m above y = 0 downwards the engine lays haze over the map and lets the light of the sky
  fade - 7 m below y = 0 it is nearly black. Tiles down there need no painted darkness, and nothing the player must
  see belongs into a pit without a light.

## The light is the engine's - paint form, not lighting

The map is lit at run time: the sun rises at 6 on the left and sets at 18 on the right, the moon follows at night,
torches and glowing objects (`glow`) light their surroundings; blocks and fixed crates shade the sun and use up
the light of a lamp that has to pass through them, a decoration taller than 2 m (more than 16 pixels: a tree, a
pillar) throws a softer shadow of the sun on the ground and on lower decorations, and what moves (figures, enemies, loose crates) gets a small
shadow on the ground below it instead (flatlight.frag and flat.frag lightAt, FlatView::groundShadow). The light is computed
per picture pixel in 20 dithered steps: soft gradients are the engine's job, not the picture's.

- **The light multiplies the picture.** By day a surface that faces the viewer is shown about as painted and a
  facet turned to the sun about a tenth brighter: values above ~230 burn out there, so keep the lightest shade of a
  lit material below that. At night everything falls to about 40 % of its values (blue: 60 %) - neighbouring dark
  shades merge and all hues move towards blue.
- **Paint the material and its form, not a fixed light.** Keep baked shading gentle: a slightly lighter upper left
  rim and a darker lower right are fine, deep painted shadows and highlights fight the real light (at noon the sun is
  above, in the morning left, in the evening right). Painted light also spoils the normal map: the survey of
  normal-map methods calls shading in the picture "a source of noise".
- **Every lit picture gets a normal map** `NAME_n.png` (RGB = normal: x right, y up, z towards the viewer; flat is
  128, 128, 255). Three ways, best first: the drawing names its facets (`pic.face`) or the map is painted by hand;
  the drawing gives heights (`pic.rise` - a height map is the method the survey rates good for pixel art); or
  `normal_map()` guesses from brightness. The guess is the weak one - painted shading becomes grooves with the
  volume inside out - and is tolerable only for texture-like bits (blades of grass, ivy). So every picture with a
  form says its form.
- **Normals sculpt the large form, never the detail.** On a 16 x 16 tile a normal per pebble or crack gave the
  artists of The Siege and the Sandfox "a noisy mess"; a pixel can hold only one angle. So draw the form chunkier
  than the picture - a facet covers several pixels - and prefer hard angles to smooth domes: a rock of four planes,
  an octagonal barrel. Smooth normals look like plastic.
- **What glows:** only a torch is drawn unlit (the one a figure carries and the object `light.torch`, also with a
  picture of its own): it keeps its colours at night. Every other picture is lit like the rest, a lamp or a crystal
  too - it is bright at night only by the light its `glow` gives (`glow ID REACH RRGGBB` in the map, from three
  quarters of its height). So paint no halo and no light on the surroundings into a picture, and keep its brightest
  colour small.
- **Check every picture at three hours:** 8 (low sun from the left), 13 (sun above), 23 (night). At night only
  lights show things: what the player must find then needs a light near it or a glow of its own.

## Palette

- **Few colours, organised in ramps.** A whole side-view tile set gets by with 16 colours and a landscape backdrop
  with 15 (SLYNYRD); a sprite rarely needs more than 8-12, a small one 3-5. A count far above that means near-twin
  shades. Fewer colours repeat across the pictures and tie them together.
- **Every colour has an identity.** If two shades cannot be told apart at game scale, merge them and raise the
  contrast between the rest - few distinct colours read better than many similar ones. Close colours on purpose
  only where something should recede (a backdrop).
- **Ramps share colours:** the darkest and the lightest shade can serve several ramps, a mid-tone two. A colour that
  sits on no ramp "punches through" the picture. In the generator take shades with `tone()`: every `mix()` result is
  one more near-twin in the palette.
- **Ramps of 4-6 shades, hue-shifted:** as brightness rises the hue moves towards warm (yellow), as it falls towards
  cool (blue-green, violet) - about 10-20 degrees per step, never more than 20. Shadows lean blue-green (the
  palette of the game: golden light, blue-green shadows, blue haze in the distance).
- **Saturation peaks in the middle of a ramp** and drops towards the lightest and darkest shade; never 0 % or 100 %.
  The most common mistake: high saturation together with high brightness (neon). No pure black, no pure white.
- **No straight ramps** (only brightness changes) and none made by mixing in black or white (muddy). No naive
  colours either - leaves pure green, rock pure grey: real colour is never pure, light from the surroundings mixes in.
- **Values first.** Value matters more than hue: a picture must still read in greyscale, with a wide range from its
  darkest to its lightest shade. Too little contrast is the commonest beginner's fault.

## Shading and pixels

- **One light direction for the painted form: from the upper left.** What the engine mirrors (figures and enemies
  facing left, "Faces left") keeps its painted shading minimal - the normal map turns with the picture, painted rims
  do not. For the same reason never mirror a tile to get a variant.
- **Clusters, not noise.** Shapes of a few pixels of one colour that read as something (a stone, a leaf clump, a
  plank). A lone pixel is noise - unless it is a specular highlight, an eye, a star, or a detail a very small sprite
  cannot do without.
- **Texture is a few simple clusters, repeated, their spacing varied.** Put detail in some places and only imply it
  in others; a surface textured evenly everywhere looks unnatural and busy. Leave calm areas between busy ones
  ("negative space is your friend"); too much variation of clusters becomes noise too.
- **No dithering in pictures.** It is rarely needed at all, it is not a texture, and its pattern shows the more the
  larger a pixel is displayed - here every picture pixel is 4 x 4 screen pixels, so a checkerboard reads as grain
  even on far mountains. Use flat bands of a few tones; to soften a step add one in-between colour. (The engine's
  light is dithered already.)
- **Think in volumes, not outlines.** A treetop is a few spheres stuck together, a rock a few planes; exaggerate the
  character of each thing instead of following the grid (the grid pulls towards straight "cardboard" shapes).
- **Nothing that matters is one pixel thin.** Branches, stems, legs, posts, ropes: at one pixel they cannot be shaded
  and look flat and flimsy - make them two or leave them out.
- **No pillow shading** (shading that follows the outline inward in rings) and **no banding**: where neighbouring
  rows of pixels end at the same place the grid shows and the picture looks coarser. Its forms: a band of shade
  hugging an outline or another band, "fat pixels" (lines or steps doubled so they read as bigger pixels), even
  diagonal staircases, bands with a one-pixel gap between them. Shade by form - light side, terminator, core shadow -
  and let bands differ in length.
- **Lines and curves:** stepped curves change step length smoothly (1-1-2-3 or 3-2-1-1, or 2-1-2), no single-pixel
  jags in a straight run. Anti-aliasing only by hand, only inside the silhouette, only on long edges, never too much
  (it blurs) - and never outwards: softening an outline towards the background only works on one known background,
  and here it changes with the hour.
- **Outlines by role.** Characters, enemies, pickups - everything the player interacts with - get a clear dark
  outline, shaded by the light (lighter on the lit upper left, darkest on the shadow side). Scenery gets no line,
  only a rim tinted a little towards the shadow colour (`pic.outline()`): enough to lift it off the backdrop, too
  weak to compete with what matters. No rim along the bottom where a thing stands on the ground.

## Materials

- **Rock:** angular lines and hard planes - block in a blob, then chisel it. Its palette fits the ground around it.
- **Brick and masonry:** solid groups of blocks with some areas left empty; do not stress every joint, give a light
  or dark edge to a few bricks only.
- **Foliage:** overlapping round masses of different sizes; block in the broad light and shadow areas first, then
  texture with a few repeated leaf-shaped clusters. Not every leaf: the viewer fills the gaps.
- **Grass:** abstract it. Single blades only at the walkable edge and in tufts, never across a surface.

## Tiles

- **The walkable top reads at once:** the lightest values of the tile at its upper edge, grass or moss hanging a few
  pixels over the face so the flat collision edge is not a ruler line. The face below is calmer and darker.
- **Seamless in both directions.** A fill tile repeats to the sides and downwards, a top tile to the sides and onto
  the fill below: let clusters run over the edges and wrap around. Test by laying 3 x 3 of the tile, and every pair
  that meets (top over fill, soil over rock, variant beside variant).
- **Even visual weight.** One dominant spot (a big light stone, a lone pebble) makes the repeat obvious. Key
  clusters may touch corner to corner, not edge to edge - that gives clumps.
- **Variants** (`NAME.png`, `NAME_2.png`, ...) for every tile that is strung together in rows; a good set needs few.
  Make one of them the quiet one. Edge tiles (`_links`, `_rechts`) where the ground falls away.
- **Break the flat top with decorations** (tufts, flowers, bushes) that overlap the edge - the collision stays clean.
- **A floating platform needs support** drawn behind it (roots, chains, a stone underneath) or a clearly magic look.
- Order of work: colour fields, rough clusters, then fine detail - and stop while the clusters are still chunky.

## Readability of the scene

- **Three tiers of contrast** (Dead Cells): solid ground against what is behind it - the strongest separation in
  value, the backdrop's colours running into each other without a hard break; things to use (platforms, crates,
  pickups) in between; threats (enemies, projectiles) the highest saturation, contrast and brightness on screen.
  Choose one polarity for a level and keep it: here solid tiles are darker than the backdrop and their walkable edge
  is the lightest band.
- **The squint test:** a screenshot in greyscale, shrunk to an eighth and enlarged again. Ground, gaps, figure,
  enemies and pickups must still be found; nothing of a backdrop may be the brightest or sharpest thing in it.
- **What looks alike must behave alike.** A crate one can push, one that stands like a block and one that is only
  decoration need three looks (the engine only draws a decoration crate a little darker and bluer); a trunk in the
  background must not look like a solid stump. Decorations are a little darker, bluer and lower in contrast than
  what is solid.
- **Never by hue alone.** Tell kinds apart by shape or value as well (a band, a mark, another silhouette): about
  8 % of men see red and green poorly apart, and red often looks darker to them.
- **A threat never shares its colour with what is behind it.** A green slime on a green meadow is found by its
  outline only (the makers of a known platformer moved a stage of red lanterns from a red evening sky to a black
  cave for that reason). Test interactive things against every backdrop and hour they appear in.
- **Silhouette first:** a prop must be recognisable as a solid shape in one colour. Check it by filling it black.
- **Decorations may point:** frame a pickup or the way on with them, never fake a platform.
- **Judge at game scale and in motion**, not zoomed in, and nothing that recreates a specific existing game (its
  characters, iconic blocks or items, e.g. a yellow "?" box). Generic genre elements are fine.

## Backdrops

- **With every plane farther away:** less saturation, lighter, the hue nearer to the sky's - and less detail: near,
  several tones and small highlights; in the middle, chunky shapes with simple flat shading; far, silhouettes of
  two tones with nothing inside (far mountains: 2-3 cool colours). Single blades or leaves only on the nearest plane.
- **Reuse the sky's colours** in the far layers (a mountain's shadow is a band of the sky); do not paint every layer
  from the same palette - that flattens the depth. The sky meant is the engine's by day (`kSky` in
  game/FlatView.cpp: 5A8CCA at the top, B8D8EA at the horizon); it draws the sky anew every hour.
- **The engine's tint comes on top** (see "What the engine fixes"): it already moves the far layer almost half the
  way to the horizon colour. Paint the steps between the layers gentler than a picture standing alone would need,
  and judge them only in a screenshot.
- **Several simple layers beat one detailed one.** Let near shapes overlap far ones and break the horizon line:
  overlap is the strongest cue of depth. A band of haze along the foot of a far layer joins it to the next.
- **Check:** blur a screenshot slightly - near and far must still separate, and both from the play plane.

## Figures, enemies and their frames

- **Pose and silhouette carry a small figure, not detail.** Exaggerate: a much enlarged head with simple features
  (almost the size of the body) reads as likeable, an oversized gesture gives character.
- **Two run frames are the contact pose** (limbs at their extremes, body lowest, leaning forward) **and the pass
  pose** (legs crossing, body a pixel higher): the bob sells the run. The engine shows each for 0.6 m of way (about
  5 pixels) and that cannot be set per picture - look at the run in motion for feet that slide.
- **In the air:** one frame with the limbs tucked. No wind-up frames for a player's figure - they delay the answer
  to a key; anticipation belongs to enemies, whose next move the player should read.
- **Squash and stretch keep the area:** a pixel lower means a pixel wider. That is all a two-frame slime needs.
- **Between frames** keep clusters, outline and the row of the feet where they are: one misplaced pixel in a loop
  is an eyesore. Follow-through stays small: hair or a scarf that lags a pixel behind in the run and the jump.

## Workflow

1. Decide the object's size in metres (8 px = 1 m), its role (solid / to use / threat / decoration / backdrop) and
   its ramps - take existing ones first.
2. Block in the silhouette in one or two colours; check it reads, also in greyscale.
3. Fill colour fields per material, then shade by form (light from the upper left, gently).
4. Add a few highlights and details in clusters; remove orphan pixels and noise.
5. Say the form for the normal map (`rise`, `face`, or by hand); make variants for frequent tiles.
6. Review (below) and iterate. Take the "before" screenshots first, with the same commands.

## Review checklist

Make a contact sheet of the pictures (scaled up without filtering, with names, on a mid blue-grey background) and
screenshots in the game at 8, 13 and 23 o'clock, at several places:

```sh
# a server with the example and a client teleported to x, the hour set over the API (docs/testing/examples.md)
build/Release/best3dgame_server --world W --port 8190 --mode 1 --project Pixelsprung
build/Release/best3dgame --connect 127.0.0.1:8190 --realtime --frames 300 --hidden --screenshot shot.bmp
#   then over the API: players; teleport ID X 0 14; time 8
```

For each picture ask:

- [ ] Silhouette clear? Size right (8 px = 1 m)? Stands on its bottom row? Alpha only 0 or 255?
- [ ] Colours from the shared, hue-shifted ramps; no neon, no pure black or white, no near-twins, no `mix()` strays?
- [ ] Clusters instead of noise; no lone pixels without a reason; no dithering; nothing important one pixel thin?
- [ ] No pillow shading, no banding, clean stepped curves, no anti-aliasing outwards?
- [ ] Outline right for its role (to use / threat: dark; scenery: tinted rim; none at the ground)?
- [ ] Tiles: 3 x 3 seamless in both directions, even weight, variants, top edge the lightest band?
- [ ] Normal map says the large form (facets, not domes, no normal per detail); right at 8, 13 and 23 o'clock?
- [ ] Frames: feet, outline and clusters steady; contact and pass pose; nothing painted that the engine animates?

For each screenshot ask:

- [ ] Squint test passed: ground, gaps, figure, enemies and pickups found at once; the backdrop calm?
- [ ] Three tiers kept - solid / to use / threat - also at night and against every backdrop?
- [ ] Do things that behave differently look different, by more than their hue?
- [ ] Backdrop: flatter, lighter and nearer to the sky's colour with distance; no repeat or grain that catches the eye?
- [ ] Nothing that looks like a copy of a known game?

## Sources

Palette and pixels:
- SLYNYRD, Pixelblog 1 - Color Palettes: https://www.slynyrd.com/blog/2018/1/10/pixelblog-1-color-palettes
- GameDev.net, Color Palettes: https://www.gamedev.net/articles/visual-arts/color-palettes-r4964/
- cure, The Pixel Art Tutorial (Pixel Joint): https://pixeljoint.com/forum/forum_posts.asp?TID=11299
- Derek Yu, Pixel Art: Common Mistakes: https://www.derekyu.com/makegames/pixelart2.html
- Pixel Parmesan, Anti-Aliasing Fundamentals: https://pixelparmesan.com/anti-aliasing-fundamentals-for-pixel-artists
- Pixel Parmesan, Dithering for Pixel Artists: https://pixelparmesan.com/dithering-for-pixel-artists
- AndroidArts, Pixel art tutorial: https://www.androidarts.com/pixtut/pixelart.htm

Textures, tiles and backdrops:
- SLYNYRD, Pixelblog 2 - Texture: https://www.slynyrd.com/blog/2018/2/15/pixelblog-2-texture
- SLYNYRD, Pixelblog 13 - Rocks: https://www.slynyrd.com/blog/2019/1/22/pixelblog-13-rocks
- SLYNYRD, Pixelblog 15 - Plant Life: https://www.slynyrd.com/blog/2019/3/7/pixelblog-15-plant-life
- SLYNYRD, Pixelblog 28 - Side View Tiles: https://www.slynyrd.com/blog/2020/5/21/pixelblog-28-side-view-tiles
- SLYNYRD, Pixelblog 62 - Landscape Backgrounds:
  https://www.slynyrd.com/blog/2026/5/27/pixelblog-62-landscape-backgrounds
- FreeGameSprites, Why pixel art scenes look flat:
  https://freegamesprites.com/de/news/pixel-art-scene-depth-composition-tricks

Readability:
- Adam Saltsman, Sexy Tiles: Sidescrollers: https://www.gamedeveloper.com/art/sexy-tiles-sidescrollers
- GB Studio Central, Readability (parts 1 and 2): https://gbstudiocentral.com/?p=2094 and
  https://gbstudiocentral.com/?p=2101
- Game Developer, the colours of Dead Cells:
  https://www.gamedeveloper.com/production/art-design-deep-dive-giving-back-colors-to-cryptic-worlds-in-i-dead-cells-i-
- Yacht Club Games, Specter of Torment level design 4/5:
  https://www.yachtclubgames.com/blog/specter-of-torment-level-design-deep-dive-4-5
- Game accessibility guidelines, no information by colour alone: https://gameaccessibilityguidelines.com/?p=3273
- Pixel Palette Swap, Accessibility and high-contrast palettes (the share of men):
  https://pixelpaletteswap.pages.dev/guides/accessibility-high-contrast-palettes.html
- bugnet, How to make pixel art that reads clearly: https://bugnet.io/blog/how-to-make-pixel-art-that-reads-clearly

Light and normal maps:
- Moreira, Coutinho, Chaimowicz, Normal map generation techniques for pixel art (2022):
  https://arxiv.org/abs/2212.09692
- Game Developer, hand-drawn normal maps in The Siege and the Sandfox:
  https://www.gamedeveloper.com/art/adding-depth-to-2d-with-hand-drawn-normal-maps-in-i-the-siege-and-the-sandfox-i-
- GDQuest, Lighting with 2D normal maps: https://www.gdquest.com/library/lighting_with_normal_maps

Animation:
- SLYNYRD, Pixelblog 8 - Intro to Animation: https://slynyrd.com/blog/2018/8/19/pixelblog-8-intro-to-animation
- SLYNYRD, Pixelblog 50 - Human Walk Cycle: https://slynyrd.com/blog/2024/5/24/pixelblog-50-human-walk-cycle
- SLYNYRD, Pixelblog 60 - Side View Run 'N Gun: https://www.slynyrd.com/blog/2026/1/26/side-view-run-n-gun
- cxong, 12 principles of animation in a platformer: https://cxong.github.io/2023/03/12-principles-of-animation
