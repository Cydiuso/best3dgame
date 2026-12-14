---
name: pixel-art
description: How to make and review pixel pictures for maps in 2D of best3dgame - tiles, props (trees, rocks, crates, lanterns), figures, enemies, backdrops and their normal maps. Use it before drawing, generating (tools/pixel_art.py, assets/pixel/looks.txt, .pix files) or judging any pixel art of a project or of the engine, and when the user asks for better looking 2D graphics.
---

# Pixel art for maps in 2D

Rules for pictures of a map in 2D (game/FlatView): how they are made, how they must look, and how to check them.
They join the rules of CLAUDE.md (art design: stylized, painted, Valheim-like palette, no neon, no kitsch) with
what experienced pixel artists agree on (sources at the end).

## Where pictures come from

- **Images of a project:** PNG or `.pix` files in its folder `images` (a built-in example: assets/projects/NAME/images,
  embedded - rebuild afterwards). The map names one per object (`picture ID FILE`, inspector "Picture in 2D"), a
  character rune with `picture FILE` (four frames: standing, two steps, in the air), an enemy template with its
  picture, the scene up to three `backdrop FILE` lines (far to near).
- **Pixelsprung's pictures** are drawn by `python tools/pixel_art.py` (from fixed seeds: the same every run), then
  `python tools/jump_level.py pixelsprung` if the level uses new ones. Change the generator, never the PNGs by hand.
- **Building blocks of pixel_art.py:** `stones()` (chiseled rock that tiles), `soil()` + `pebble()`, `bricks()` (rows
  that add up to the tile), `grass_cap()`, `blob()` (a crown of leaf clumps), `facets()` (a body of flat facets with
  their normals), `trunk()`, `blade()`, `frond()`; `tone(ramp, step)` picks one shade, `shade(..., soft=True)` dithers
  (backdrops only). A drawing says its form with `pic.rise(x, y, height)` or `pic.face(x, y, normal)` - normal_map()
  takes those instead of guessing from brightness; `pic.tidy()` removes orphan pixels.
- **Built-in looks of the engine** (figures, slime, crate, crystal, pickups, torch, the two blocks): text pictures
  in assets/pixel/looks.txt (format in its header: `pixels W H [FRAMES]`, `color C #RRGGBB`, `row ...`; `.` is
  transparent; `picture NAME like OTHER` recolours one). A project's `.pix` file uses the same format.
- After any change to an example: rebuild, then `py -I tools/example_projects.py --build build/Debug` (memory
  "beispielprojekte-aktuell-halten").

## Fixed sizes of this engine

- **8 pixels are 1 m.** A block (2 m) is a tile of 16 x 16. A figure is about 8 x 16 (2 m). Never scale a picture
  up or down in the map: every picture pixel is one square of `FlatCamera::pixels` screen pixels.
- **Tiles** are exactly 16 wide; a top tile may be taller (grass or moss reaching above the block, the collision
  stays the block). Tiles must tile seamlessly left-right; give tiles that cover much of the level 2-3 variants
  (`NAME.png`, `NAME_2.png`, ...) and edge tiles (`_links`, `_rechts`) where the ground falls away.
- **Props** stand on their bottom middle; no empty rows below them (or they float). A PNG larger than 1024 pixels
  is halved and blurred: keep pixel art small.
- **Backdrops** repeat to the sides; they are not lit and get no normal map (`BACKDROPS` in pixel_art.py).

## The light is the engine's - paint form, not lighting

The map is lit at run time: sun and moon wander with the time of day, torches and glowing objects (`glow`) light
their surroundings, solid things cast shadows (hud.frag lightAt). Therefore:

- **Paint the material and its form, not a fixed light.** Keep baked shading gentle: a slightly lighter top-left
  rim and darker bottom-right are fine, deep painted shadows and highlights fight the dynamic light (at noon the
  sun is above, in the morning left, in the evening right).
- **Every lit picture gets a normal map** `NAME_n.png` (RGB = normal: x right, y up, z towards the viewer;
  pixel_art.py `normal_map()` derives it from brightness and distance into the body). Prefer chiseled planes over
  smooth domes: a rock of three or four flat facets, an octagonal barrel - smooth normals look like plastic in
  pixel art. For important shapes (rocks, bricks, trunks) write the normals by hand or give the generator a height
  per facet instead of brightness.
- **Glowing parts are not lit:** a flame, a lamp glass, a crystal's core. Give the object `glow` (reach, colour)
  instead of painting a halo into the picture; keep its brightest colour small.
- **Check every picture at three hours:** 8 (low sun from the left), 13 (sun above), 23 (night, only torches).

## Palette

- **Few colours, organised in ramps.** About 16 colours for a whole set of tiles is plenty; a single sprite rarely
  needs more than 8-12, a small one 3-5. Reuse ramps across objects (wood of the fence = wood of the sign).
- **Ramps of 4-6 shades, hue-shifted:** as brightness rises the hue moves towards warm (yellow), as it falls towards
  cool (blue-green, violet) - about 10-20 degrees per step, never more than 20. Shadows lean blue-green (the
  palette of the game: golden light, blue-green shadows, blue haze in the distance).
- **Saturation peaks in the middle of a ramp** and drops towards the lightest and darkest shade; never 0 % or 100 %.
  The most common mistake: high saturation together with high brightness (neon). No pure black, no pure white.
- **No straight ramps** (only brightness changes, same hue) - they look dull and do not harmonise. No ramps made by
  mixing in black or white (muddy). Avoid "local colour" only (grass pure green, sky pure blue): shift hues, add a
  desaturated neutral.
- **Strong colours sparingly**, in proportion to how rarely they appear: a red mushroom cap, a flower, a lamp.

## Shading and pixels

- **One light direction for the painted form: from the upper left** (all pictures of the game agree on it, also the
  generator's `lit()`), mirrored pictures excepted - the normal map turns with them.
- **Clusters, not noise.** Shapes of a few pixels of one colour that read as something (a stone, a leaf clump, a
  plank). Avoid orphan single pixels, salt-and-pepper texture and dithering used as texture. Dithering only for a
  soft transition between two shades of a large, calm surface (sky, far mountains), and sparingly even there - at
  game scale a 50 % checkerboard reads as grain.
- **Negative space:** leave calm areas between busy ones; a tile full of detail everywhere becomes mush when it
  repeats 50 times. Make two versions of a frequent tile, a busy one and a quiet one.
- **No pillow shading** (shading that follows the outline inward in rings) and **no banding** (lines of equal length
  lying parallel, steps that line up with the grid). Shade by form: the light side, the terminator, the core shadow.
- **Lines and curves:** stepped curves change step length smoothly (1-1-2-3 or 3-2-1-1, or 2-1-2), no single-pixel
  jags in a straight run. Anti-aliasing only by hand, inside the silhouette, and only on long edges ("the longer the
  segment, the longer the AA"); on small sprites skip it - it reads as blur.
- **Outlines:** characters, enemies, pickups - everything the player interacts with - get a clear, dark outline
  (one shade darker than the colour it encloses, darkest on the shadow side, lighter on the lit top-left: "sel-out").
  Scenery (trees, ruins, bushes) without a full outline, separated by value contrast. No outline along the bottom
  where a thing stands on the ground.
- **Ground tiles:** the walkable top must read at once - the lightest values of the tile at its upper edge, grass or
  moss hanging a few pixels over the face so the flat collision edge is not a ruler line. The face below is calmer
  and darker than the top.

## Readability of the scene

- **Silhouette first:** a prop must be recognisable as a solid shape in one colour. Check it by filling it black.
- **Foreground vs background:** what the player touches (blocks, crates, enemies, pickups, the figure) has the
  strongest contrast and saturation; decorations behind the play plane are a little darker or bluer; backdrops are
  calm, low in contrast and bluer the farther they are (haze). Several simple backdrop layers beat one detailed one.
- **Support:** a floating platform needs a reason (chains, a root, a stone underneath) or a clearly magic look.
- **Judge at game scale and in motion**, not zoomed in: take screenshots of the level (see below) and look at them
  at 100 %.
- **Originality:** nothing that recreates a specific existing game (its characters, its iconic blocks or items,
  e.g. a yellow "?" box). Generic genre elements are fine.

## Workflow

1. Decide the object's size in metres (8 px = 1 m), its role (interactive / scenery / backdrop) and its ramps.
2. Block in the silhouette in one or two colours; check it reads.
3. Fill colour fields per material, then shade by form (light from the upper left, gently).
4. Add a few highlights and details in clusters; remove orphan pixels and noise.
5. Make the normal map (generator or by hand); make variants for frequent tiles.
6. Review (below) and iterate.

## Review checklist

Make a contact sheet of the pictures (scaled up without filtering, with names, on a mid blue-grey background) and
screenshots in the game at 8, 13 and 23 o'clock:

```sh
# a server with the example and a client teleported to x, the hour set over the API (docs/testing/examples.md)
build/Release/best3dgame_server --world W --port 8190 --project Pixelsprung
build/Release/best3dgame --connect 127.0.0.1:8190 --realtime --frames 300 --hidden --screenshot shot.bmp
#   then over the API: players; teleport ID X 0 14; time 8
```

For each picture ask:

- [ ] Silhouette clear? Size right (8 px = 1 m)? Stands on its bottom row?
- [ ] Colours from hue-shifted ramps, no neon, no pure black or white, no straight ramp?
- [ ] Clusters instead of noise; no orphan pixels; dithering only where a large calm gradient needs it?
- [ ] No pillow shading, no banding, clean stepped curves?
- [ ] Outline right for its role (interactive: yes; scenery: by value; none at the ground)?
- [ ] Tiles seamless left-right, with variants, top edge clearly walkable?
- [ ] Normal map present and believable (facets, not domes); looks right at 8, 13 and 23 o'clock?
- [ ] In the scene: foreground stands out, backdrops calm, nothing looks like a copy of a known game?

## Sources

- SLYNYRD, Pixelblog 1 - Color Palettes: https://www.slynyrd.com/blog/2018/1/10/pixelblog-1-color-palettes
- SLYNYRD, Pixelblog 28 - Side View Tiles: https://www.slynyrd.com/blog/2020/5/21/pixelblog-28-side-view-tiles
- Pixel Parmesan, Anti-Aliasing Fundamentals: https://pixelparmesan.com/anti-aliasing-fundamentals-for-pixel-artists
- AndroidArts, Pixel art tutorial: https://www.androidarts.com/pixtut/pixelart.htm
- Game Developer, hand-drawn normal maps in The Siege and the Sandfox:
  https://www.gamedeveloper.com/art/adding-depth-to-2d-with-hand-drawn-normal-maps-in-i-the-siege-and-the-sandfox-i-
- GameDev.net, Color Palettes: https://www.gamedev.net/articles/visual-arts/color-palettes-r4964/
- bugnet, How to make pixel art that reads clearly: https://bugnet.io/blog/how-to-make-pixel-art-that-reads-clearly
- GDQuest, Lighting with 2D normal maps: https://www.gdquest.com/library/lighting_with_normal_maps
