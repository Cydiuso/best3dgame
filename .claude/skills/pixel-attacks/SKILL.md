---
name: pixel-attacks
description: How attacks in a game in 2D of pixel pictures should look and feel in best3dgame - a blow with a weapon (melee), a shot or an arrow (ranged), a spell (magic) - and how a hit is made to land - its phases (wind-up, strike, hit, follow-through, recovery), timing in ms, weight, smears, the flash, knockback, hit-stop, shake, sound, the warning of an enemy and how readable shots and effects are. Use it before designing, drawing, timing or judging any attack, shot, spell, hit effect or the telegraph of an enemy (cells `attack` of a picture, the rules attack_damage / attack_reach / attack_seconds of a character, "Shoot projectile", a sheet of a screen rune), and whenever the user says a blow has no punch, feels weak, floaty, laggy or sticky, that a hit is not felt, that they cannot see what hit them or that the screen is too busy in a fight. For the drawing of the cells themselves (states, `anim` lines, the frame tool) use the skill pixel-animation; for how one picture must look, pixel-art.
---

# Attacks in 2D: melee, ranged, magic

What makes a blow, a shot or a spell look and feel good in a game of pixel pictures, and how that fits what the engine
does on a map in 2D (game/FlatView, rules/SideScroller, ServerMatch). The rules come from pages that were read
(sources at the end); where a rule is a conclusion drawn from them or from the engine's code, it says so. Add new ones
the same way, not from memory. The skill pixel-animation says how cells are drawn and named (`anim attack ...`) and
how to look at them with its frame tool; its reference
[longer-animations.md](../pixel-animation/references/longer-animations.md) has the numbers of the pages for the frames
of an attack ("Attacks") and for what code adds to a hit ("A hit: what code adds") - read them there, they are not
repeated here.

Three things decide everything here:

- **An attack is a question and an answer.** The attacker asks ("can you avoid my damage?" - Stout), the hit answers.
  The player's own attack must answer the key at once; an enemy's attack must ask clearly before it answers. Most of
  what feels wrong is one of the two the wrong way round.
- **Weight is time, not pixels.** A heavy blow is one whose wind-up and hold are longer and whose strike is still
  short; "the smear frames should always be few and fast" (Slynyrd 9). The strike itself is never slow.
- **Most of the punch is not in the attacker's cells.** It is in the hit: what the one that is hit does, the flash, the
  push, a short stop, the sound (Massoudi; Boghog; GDQuest). An attack that "has no punch" is usually a hit that shows
  nothing.

## What the engine does today (map in 2D)

| What | There today | Not there (engine work, CLAUDE.md: a building block for every project) |
|---|---|---|
| A blow of the player's figure | The key "attack" (mouse left, J, RT) strikes ahead when the character rune has `rule attack_damage` > 0; `attack_reach` (m ahead, plus the enemy's radius), `attack_seconds` (the least pause between blows, default 0.4 s). Never while crouching. The picture plays its state `attack` once, on the ground and in the air; others see it from the counter of blows. A sound of a swing at the start. | A wind-up the key waits for, a second blow (combo), a blow up or down, a blow in the air of its own |
| Where the blow hits | The server (Server::handleSideSwing): every enemy in front within reach whose body overlaps the figure's height, **at the moment the action arrives** - not on a cell of the picture | A moment of the hit later than the key (an active cell), a hit box drawn from the picture |
| An enemy that is hit | Its state `hurt` once, and the engine's red blink (0.3 s, red every other 0.075 s: FlatView::hurtTint); `defeat`, then gone after 0.8 s. A push back: `attack_push` m (default 0.5), fast at first, then braked; it does not patrol for 0.3 s; one the blow defeats slides too (the server: all see it). A hit-stop of the pictures (FlatView::kHitStop, 80 ms: the enemy holds its first cell and shakes a pixel, the own blow holds too; the server goes on), the red blink also on the defeating blow, a spark on the side of the figure (look `hit.spark`, state `burst`, unlit), the hit sound of the game | A shake of the view, a sound of the hit per weapon or enemy |
| A player that is hit | By touching an enemy or by its blow: damage of its template, knockback, 1.2 s invulnerable (rules/Match.h); `hurt` and the red blink | - |
| An enemy's attack | A template with "Strikes in 2D" (`strikes_2d`): a player ahead within its `reach` (m between the middles) and at the height of its body makes it stop, turn to that one and wind up; 0.95 s later (kMonsterStrikeAt) every player still ahead within reach + 0.3 m is hit - who stepped back or jumped over it is missed, and never through solid ground or a block between them; again after `swing_pause`. The picture plays its state `attack` from the start (the built-in slime: gather, coil, lunge). Others hurt by touch only | Shots of an enemy drawn in 2D, an attack up or down |
| Shots, arrows, spells | The logic has "Shoot projectile" and "Enemy shoots" (server, ProjectilesMsg, at most 32 in flight); in 3D a ball of fire is drawn for each | **On a map in 2D FlatView draws no projectile** (a conclusion from the code: nothing of it there) - a picture of a shot, a muzzle flash, an impact |
| Shake of the view | The camera runes of 3D have a shake of their own; a setting `screen_shake` of the options | A shake of the camera of a map in 2D (FlatFollow) |
| A screen rune | Any sheet: an attack with a wind-up, a spell, an impact, played by "Frame of a state of an image" | - |

The table is the state of 2026-12-14 (the blow ahead, then its push and the turned torch): read
FlatView::figure, Server::handleSideSwing and SideRules before relying on it.

**The central fact of timing here** (a conclusion from the code): the damage comes when the server gets the action,
so on a hosted game at once, over a network half a ping later. The picture shows its first cell meanwhile. So the
first cell of `attack` is the moment of the hit for the player who is hosting - draw it as the strike or a very short
start of it (the built-in begins with its strike), not a long wind-up: a wind-up drawn before a hit
that has already landed looks like lag the other way round (the enemy blinks before the blow comes). A real wind-up of
the player needs engine work (an active moment of the attack the server waits for).

## Sort the wish first

1. **Timing and weight of the own blow** - the cells `attack` and their `ms`, `attack_seconds`, `attack_reach`: this
   skill and pixel-animation; nothing to build.
2. **The hit should land harder** - the enemy's `hurt` cells (thrown back, a pose of its own), a sound, the push
   (`attack_push`), the spark `hit.spark`; a shake of the view is engine work: say so and name it.
3. **Shots, arrows, spells on a map in 2D, an enemy that attacks** - engine work first (the table). Design it with the
   rules below so the work has a target; until then a screen rune can show it (a game its rune draws, a title).
4. **The fight is hard to read** - "Readable in a fight" below; often it is the colours, not the motion.

## The phases of every attack

| Phase | What it does | The player's own attack | An enemy's attack |
|---|---|---|---|
| Wind-up (anticipation, startup) | says what comes and from where | none or one short frame - "Too much anticipation will give a nasty feeling of input lag" (Slynyrd 9) | the warning - long enough to react, longer the stronger the blow (Cooper, Totten) |
| Strike (smear) | the motion itself | one or two fast frames | the same: fast - the warning was before it |
| Hit (impact, active) | where it lands | held a little longer: "slightly longer to enhance the sense of impact" (Slynyrd 53) | the same |
| Follow-through | the weight: the body carried on by the blow | the full reach, a pixel more, held | held: the opening for the player |
| Recovery | back to the stance | short - "too much recovery will make your character feel sticky and vulnerable" (Slynyrd 9) | the window to punish: as long as the reward of using it (Kubodera) |

Fighting games count the same three parts in frames: startup (before it can hit, "vulnerable" to a faster move),
active ("can actually strike your opponent"), recovery ("you can't input another move"; a hit there is "being
punished") (DashFight). A game frame at 60 Hz is 16.7 ms: think in it when the numbers of the pages are frames.

- **The weight goes into the ends, not the middle.** Hold the wind-up and the hit "for a few extra frames", but
  "subtle, and not held for too long" (Slynyrd 9); one frame past the target and back (overshoot, Slynyrd 9 and 53).
  The numbers of Slynyrd 56 (sword 400 ms in all, spear 550, hammer 800, the smear frames 50 ms each whatever the
  weapon) are in longer-animations.md.
- **The built-in blow** (looks.txt, `figure`, `anim attack 16 15 17`): struck through, the torch turned 45 degrees
  with the trail of its flame (`hold swing`), 80 ms; thrust level ahead at chest height, the farthest reach (its flame about 1.5 m ahead,
  with `attack_reach` 1.4 m), held 170 ms; back with the hand low 70 ms - 320 ms, inside the pause of 0.4 s so the
  state never loops. The torch turns with `hand CELL X Y turn DEGREES` (clockwise, about the hand; pixel-animation):
  a picture of a held weapon needs no cells of its own for each direction. Keep a new blow shorter than
  `attack_seconds` too: a picture still in its follow-through when the next blow starts begins again from cell 1 (a
  conclusion from FlatView::figure: the state counts from the last blow).
- **When control returns** - the figure here runs and jumps during its blow (the engine never locks it): so the blow
  is the upper body; legs that stand still in the cells slide when the figure moves (a conclusion; Slynyrd 60 cuts
  legs and torso into separate layers for the shots of a running figure - a picture here has only whole cells).

## Melee: a blow with a weapon

- **Few frames, extreme poses.** Wind-up (optional), smear, hit, follow-through, recovery; "Usually a single smear
  frame can get the job done" (Slynyrd 9). A punch reads faster "over 2 frames than it does over 5" (Cooper).
- **The smear is the strike.** It follows the path from the stance to the follow-through and carries "the main key
  position" of the blow; "Keep colors simple in the smear for better legibility" (Slynyrd 53). Never on the way into
  the wind-up or out of the recovery (Slynyrd 56). Here: the smear in the colours of the weapon or of its light (the
  built-in draws its trail in the held picture: `torch.held` plays its state `swing` in the strike - `hand 16 13 8 turn
  45 hold swing` -, so the trail turns and moves with the flame instead of standing in the cell of the figure), never a
  white blur over the whole cell.
- **The body takes part.** A blow is not an arm moved alone: "the head drops 1 pixel", "The torso leans forward 2
  pixels" (Slynyrd 53); a heavier kick takes "2 prep frames" and "uses delay, screen shake, and a heavier hit effect"
  (Slynyrd 53). At 16 pixels a lean of one pixel is the most there is (pixel-animation).
- **The weapon is a little too big.** The art design of the project wants "slightly exaggerated proportions of
  equipment" (CLAUDE.md, rule 6): a blade or club a pixel or two longer than is real reads at the size of the game.
- **Reach of the picture and of the rule agree.** What the smear covers should be about `attack_reach` (8 picture
  pixels are 1 m): a smear of 6 pixels ahead with a reach of 1.4 m (11 pixels) hits what it never touched, the other
  way round it touches what it does not hit (a conclusion from the engine's numbers).
- **Heavy and light:** the same strike, a longer wind-up and hold for the heavy one (Slynyrd 9, 56); here that is the
  `ms` of the cells and a longer `attack_seconds`, with more damage, so the wait pays (Kubodera's rule for enemies, made
  for the player too: a conclusion).

## Ranged: a shot, an arrow, a throw

The pages read say less here; what follows is what they do say, and conclusions are marked.

- **The shot of the figure is short.** Slynyrd 60: "the shooting animation includes 3 frames", 60 ms each like the
  run (walk and idle 120); the arms with the gun replace the arms of every other state. A bow reads by its pose: "a
  vertical bow makes it really obvious which direction the unit is drawn to be shooting in" (Wesnoth).
- **Speed is force.** "Speed is good for conveying force and making impact feel stronger"; "A fast bullet is a
  powerful bullet, especially if you combine it with an appropriate bullet splash effect" (Boghog).
- **The length of the picture follows its speed**: "you should always consider the projectiles' travel speed when
  deciding the length of its sprite" (Boghog) - a fast shot a streak, a slow one a ball.
- **Bigger than real.** "Make big, fat projectiles"; shots of the player with large hit boxes and enemies with large
  hurt boxes make the game "feel better" (Boghog). Explosions "significantly bigger than the enemy sprite" (Boghog).
- **Every shot ends in something.** "All bullets should have a ricochet/splash effect when hitting something"
  (Molinari); "Everything that is destroyed should explode" (Molinari). A shot that vanishes silently feels like a
  miss.
- **Muzzle flash, recoil, smoke, casings** are the usual signs of a shot (Mega Cat's guide lists a muzzle flash, a
  short light per shot, smoke and casings; the knockback of the shooter "Should be subtle if present at all", more for
  slow, strong weapons). Here (a conclusion): a muzzle flash is one cell or two, unlit like a flame, so it shows at
  night; a light per shot is a point light of the map (at most 16 in view).
- **Vlambeer's talk** "The Art of Screenshake" (Nijman, 2013) turns a dull shooter into a good one by about 30 small
  changes, among them a shake of the screen against the direction of the shot and enemies that sometimes explode when
  they die (Wawro's report); its full list could not be read (see the end).

## Magic: a spell

A spell is an effect in three parts with a cast before it. The pages are about effects in 3D and in general; their
rules carry over (a conclusion), their numbers are those of other games.

- **Charge, release, dissipation.** "Anticipation / Cast: A rapid, brief wind-up window to alert the enemy" - "Impact
  / Pop: The absolute peak of value and saturation, fully activating within the first quarter of the effect's
  lifespan" - "Dissipation / Erosion: A smooth, rhythmic fade-out period" (VFX Apprentice, after Riot's style guide).
  Another artist splits it "Build-up, Launch, Projectile, Impact" (Legras, 80.lv).
- **A charge reads by what moves inward.** "The most important elements of the charge up are the magic streaks moving
  towards the center" (Geri, realtimevfx); a ring that shrinks to where it will strike is the warning (Arcane Attack
  thread). "some shake really helped enhance the energy being concentrated feeling" (Geri).
- **Fast up, slow down, never linear.** "linear timing curves ruin gameplay immersion" (VFX Apprentice); an explosion
  that grows "quickly, then slowly" lets the eye read its final size (Herrera on Halo Infinite). In cells: the largest
  cell early (first or second), then several smaller ones that last longer. An agent skill for pixel effects
  (spritefx, not a page of an artist) gives numbers in the same spirit: a flash of "1-2 frames (33-100 ms)", the peak
  in the first third, the decay at least 1.5 times the rise, a hit 100-400 ms, an explosion 0.5-1.5 s.
- **Contrast in the leading edge, not everywhere.** The tip of a moving shape "must contain the highest brightness
  value and the sharpest contrast boundaries"; no pure black or pure white in the body, the brightest values only for
  the flash (VFX Apprentice). A hot core and a cooler rim (spritefx). Here (a conclusion with pixel-art): the bright
  core of an effect is unlit like a flame, its rim a step darker so it reads on light and on dark ground.
- **A colour per kind, the same always.** "healing spells and effects will always be on the greener side, frost and
  coldness will always be more blue, and gunpowder will always have an orange-red tint" (VFX Apprentice); Halo groups
  its weapons into four elements with a palette each (Herrera). A project names its kinds once and keeps to them.
  Within the art design: strong colours, no neon (CLAUDE.md, rule 6).
- **The end is short.** "If a spell's dissipation phase drags on even a few frames past its mechanical usefulness, it
  clusters the combat zone" (VFX Apprentice). Fade by eroding the shape (a blob, a crescent, dots), not by fading it
  (spritefx) - here alpha is 0 or 255 anyway (pixel-art).
- **The caster:** the cast of the player's figure is like a blow (at once, one short frame); an enemy's cast is a
  warning (below). Until a map draws effects, a spell is the cell of the caster and what the logic does.

## The hit: what makes it land

The parts, the strongest first; three done well beat seven done badly (a sentence of a guide that was only seen in a
search, so: a rule of thumb).

1. **The one that is hit reacts.** "Enemies should react to getting hit or else they will feel like ethereal forces
   rather than objects that exist in the game's world" (Boghog); "Enemies should show some sign of being hit"
   (Molinari). Its `hurt` cell starts from a pose already thrown back: a hit reaction "should start very quick but
   ends slowly", with no blend into it ("the cross fade times should be equal to zero", Massoudi). Here: draw `hurt`
   thrown away from the blow, the engine mirrors it with the facing.
2. **A flash.** The engine blinks red 0.3 s. A white flash is the other common one (GDQuest); "The whole thing doesn't
   need to flash white" (Molinari). Do not paint a blink into `hurt`: the engine's comes on top (pixel-animation).
3. **A push.** Strong at first, then fading (GDQuest); "proportional to damage" (seen only in a search: a rule of
   thumb). In 3D the engine has it (rules/Combat.h: 4.5 m/s, fading 9 per s, about 0.5 m); on a map in 2D the rule
   `attack_push` of the character (m, default 0.5; braked by the movement, so fast at first and then slower).
4. **A short stop (hit-stop).** "When you strike the opponent, both parties momentarily freeze, emphasizing the power
   of impact"; "the more damage an attack inflicts, the longer"; projectiles get "comparatively less hitstop"; the hit
   one shakes (side to side on the ground, up and down in the air, strong at first and less at the end) while its
   hit box stays (Sakurai). In Smash a hit of 15 % freezes 8 to 15 frames (130-250 ms), at most 20 or 30 frames
   (SSBWiki). Two makers of add-ons for Godot: "60-120 ms is plenty"; GDQuest's demo exaggerates on purpose.
   **Not for the server here:** Sakurai holds his hit-stop back because of fights of many - while two are frozen "that
   creates a chance for a third player to move in and strike". The server here runs the game of all players and cannot
   stop for one hit; a stop could only hold the pictures of one client (the conclusion of longer-animations.md, now
   with Sakurai's reason). That is what the engine does: 80 ms of the pictures (FlatView::kHitStop), the enemy shakes
   side to side by a pixel, the own blow holds.
5. **A shake of the view** - for the big hits only. "Camera-shake is a privelage, not a right. The less it appears,
   the more it'll mean for the player when it does happen" (Molinari); "It's not the genre that demands more screen
   shake - It's the intensity of the moments within that genre" (Patel); a hit shakes more than a miss (Mega Cat). The
   strength with the square of the hit, at most one shake a frame (longer-animations.md). The options have a setting
   `screen_shake`: a shake must follow it (a conclusion: "Let the player decide", Patel).
6. **A spark at the point of the hit, and a sound** on the same moment. Sparks and blasts "help the hits to be felt
   better" (Massoudi); "The player needs to feel it when they're doing damage to enemies" (Boghog). Sound is half of
   the hit and only the user can hear it.

## Readable in a fight

- **The answer of an enemy is fair only after the question.** "Before the attack, we need a small delay" - by
  animation, sound, effects (Stout); a shot is announced by particles that gather at the weapon, a sound, a bright
  flash, then the shot (Stout). A warning that the player cannot see before the hit is no warning: "If a player can't
  tell something is going to kill them and it does... queue the rage compilations" (Kubodera).
- **One meaning per sign.** "if they glow red, the expected outcome should always be the same" (Kubodera);
  "Telegraphs that lie or omit are worse than no telegraph" (saschb2b). Here the engine's red blink already means
  "was hit": a warning must not be a red blink too (a conclusion).
- **Warnings scale with the fight.** An enemy that dies before its wind-up ends has a warning that is "decorative"; too
  many at once "become noise" (saschb2b). The damage must match the danger the warning shows (Kubodera).
- **Value before hue.** Shots read by light against dark: "very bright elements (the glowing cores) right next to dark
  elements", on backgrounds of "midtones" (Boghog); "The contrast between bullets and backgrounds should be high"
  (Molinari). Yellow and orange shots get lost among explosions and golden things (Boghog) - here also among torches
  and the gold of the evening light (a conclusion).
- **Enemy shots on top and different.** "Enemy bullets should always be drawn on top of other game objects";
  "Separate simultaneous bullet patterns should have different-looking bullets" (Boghog, Molinari). The player's own
  shots softer than the enemy's, so the dangerous ones stand out (a conclusion from both).
- **Effects never hide the figure.** The muzzle flashes of Halo "seldom overlap the player's crosshair" (Herrera);
  here: no effect over the face of the own figure or over an enemy's wind-up (a conclusion).
- **Shape says the source.** Muzzle flashes of different weapons differ in silhouette even with similar colours
  (Herrera). A blow, a shot and a spell of the same project should be told apart as black shapes (pixel-animation:
  every pose is a silhouette).

## Review

A session cannot feel a hit. What it can check:

1. **The cells** with the frame tool of pixel-animation (it writes one PNG; put it in the scratchpad, not the
   repository): `python .claude/skills/pixel-animation/scripts/frame_sheet.py --look figure --state attack --out
   SCRATCH/attack.png`. Each cell a clear pose as a black shape; the smear only in the strike; the follow-through the
   widest reach; head and torso on the middle; legs that fit a figure that may run during the blow.
2. **The numbers**: the sum of the `ms` of `attack` against `attack_seconds`; the reach of the smear in pixels against
   `attack_reach` x 8; the first cell against the moment of the hit (above); `hurt` against the 0.3 s of the blink.
3. **Stills of the game**: `--attack` strikes again and again (Game::updateSideAttack); with `--screenshot-from` and
   `--hold` as pixel-animation describes, beside a slime: the blow, the hurt cell and the blink of the enemy in one
   film. Test data in a test folder (CLAUDE.md).
4. **What only the user can say**, as precise questions: Does the blow come the moment the key is pressed? Does the
   hit feel like it lands, or like the enemy blinks by itself? Is the blow heavy enough for its damage, or does it
   feel slow? Can the enemy's warning be seen in time? Is the screen calm enough to see the danger?

## When the user says it is wrong

| They say | Look at | In the pictures | In the rules / engine |
|---|---|---|---|
| the blow is laggy, sluggish | the first cell and the `ms` before the strike | strike in the first or second cell; wind-up one short cell or none | the hit comes with the action - a long wind-up is drawn after it |
| it has no punch, feels weak | the hit, not the blow | `hurt` thrown back, its own pose; the hit cell held a little longer; overshoot | `attack_push`; the hit-stop (kHitStop), the spark `hit.spark` |
| it feels sticky, slow to strike again | follow-through and recovery | short recovery | `attack_seconds` |
| it hits what it never touched (or the other way) | smear against reach | the smear as long as the reach | `attack_reach` |
| the blow loops or restarts | the sum of the `ms` | shorter than the pause | `attack_seconds` |
| the legs slide while striking | the legs in the cells | a stance that also reads while running | the figure moves during its blow |
| heavy weapons feel like light ones | hold of wind-up and hit | longer ends, same fast strike | more damage for the longer wait |
| a spell looks mushy, flat | the peak and the curve | the largest cell early, a bright core and a darker rim, eroding end | - |
| I can't see what hit me | the warning, value of the shots | a wind-up pose of its own; bright cores beside dark | the 0.95 s of the wind-up are fixed (kMonsterStrikeAt) |
| the screen is too busy | effects that last, shake | short ends, fewer colours | shake only for big hits, the setting `screen_shake` |

## Checklist

- [ ] What of it can show today (table), and is the engine work named for the rest?
- [ ] The player's attack answers the key at once: strike in the first or second cell, no long wind-up?
- [ ] An enemy's attack (when there is one): a wind-up that warns, longer the stronger, a sign of its own (not red)?
- [ ] The smear only in the strike, few and fast cells, simple colours, along the path of the blow?
- [ ] Weight in the ends: the hit and the follow-through held a little, an overshoot of a pixel, recovery short?
- [ ] The sum of the `ms` shorter than `attack_seconds`; the smear about as long as `attack_reach`?
- [ ] The one that is hit reacts: `hurt` thrown back from the blow, no blink painted into it?
- [ ] Shots and effects: bright core beside dark, length by speed, a splash at the end, a colour per kind kept?
- [ ] Effects end soon after they matter; nothing covers the own figure or a warning?
- [ ] Shake only for big hits, and only with the setting; no hit-stop on the server?
- [ ] The user asked what only playing shows (timing, punch, the warning in time, the sound)?

## Sources

Pages read for this skill:
- Mike Stout, Enemy attacks and telegraphing: https://www.gamedeveloper.com/design/enemy-attacks-and-telegraphing
- Alex Kubodera, Designing for difficulty: readability in ARPGs:
  https://www.gamedeveloper.com/game-platforms/designing-for-difficulty-readability-in-arpgs
- saschb2b, Enemy intent telegraph (design notes): https://saschb2b.github.io/game-mechanics/concepts/enemy-intent-telegraph
- Masahiro Sakurai, Famitsu column on hitstop (translated):
  https://sourcegaming.info/2015/11/11/thoughts-on-hitstop-sakurais-famitsu-column-vol-490-1/
- This Week in Sakurai (the "Eight hit stop techniques" in short):
  https://nintendowire.com/news/2022/12/12/this-week-in-sakurai-12-5-12-11-fine-tuning-hit-stop-and-cheating-the-system/
- SmashWiki, Hitlag: https://www.ssbwiki.com/Hitlag
- DashFight, Fighting games essentials: frame data: https://dashfight.com/news/fighting-games-essentials-frame-data-3156
- Alex Wawro, Vlambeer co-founder shares advice on building better action games:
  https://www.gamedeveloper.com/design/vlambeer-co-founder-shares-advice-on-building-better-action-games
- Boghog's bullet hell shmup 101: https://shmups.wiki/library/Boghog's_bullet_hell_shmup_101
- Molinari, The anatomy of a shmup: https://gamedeveloper.com/design/the-anatomy-of-a-shmup
- Massoudi, The role of animations in hit effects: https://gamedeveloper.com/programming/the-role-of-animations-in-hit-effects
- Kartik Patel, The art of screen shake: https://dev.to/dat_one_dev/the-art-of-screen-shake-33bi
- Mega Cat Studios, Developer juice guide:
  https://megacatstudios.com/blogs/game-development/mega-cat-developer-juice-guide-v1-0-08-23-17
- Antonio Gil Herrera, VFX as game design tools:
  https://gamedeveloper.com/design/vfx-as-game-design-tools-the-ludology-of-vfx-in-god-of-war-ragnarok-and-halo-infinite
- Joost van Dongen, VFX breakdown: combining 2D and 3D in Blightbound:
  https://www.gamedeveloper.com/art/vfx-breakdown-combining-2d-and-3d-in-blightbound
- VFX Apprentice, 10 League of Legends VFX design tips: https://www.vfxapprentice.com/blog/10-league-of-legends-vfx-design-tips
- Geri, Magic explosion spell breakdown: https://realtimevfx.com/t/magic-explosion-spell-breakdown/19039
- Arcane attack (WIP thread): https://realtimevfx.com/t/arcane-attack-wip/11240
- Laura Legras, League of Legends inspired explosion VFX (80.lv):
  https://80.lv/articles/creating-league-of-legends-inspired-explosion-vfx-with-ue5
- spritefx, an agent skill for pixel effects (not an artist's page; its numbers are marked):
  https://raw.githubusercontent.com/HoangLong256/spritefx/main/SKILL.md
- SLYNYRD, Pixelblog 53 - Punches and Kicks: https://www.slynyrd.com/blog/2024/11/25/pixelblog-53-punches-and-kicks
- SLYNYRD, Pixelblog 60 - Side View Run 'N Gun: https://www.slynyrd.com/blog/2026/1/26/side-view-run-n-gun
- Wesnoth wiki, Making bow animations: https://wiki.wesnoth.org/Making_Bow_Animations
- GDQuest, Juicing up your game attacks: https://www.gdquest.com/library/juicy_attack

Named here from the skill pixel-animation and its reference (read there): Slynyrd 9 and 56, Cooper, Totten, Caoili,
and the two posts on hit-stop and shake by makers of add-ons for Godot.

Not readable when this was written, so nothing of them is in here: DK Liao's recreation of "The Art of Screenshake"
(the list of its steps; 404), Creating Clarity in Cuphead (403), Riot's VFX style guide as PDF (moved), Capcom's
seminar on frame data (403), a guide on screen shake at gamejuice.pages.dev (only a stub). A list of Vlambeer's steps
and numbers for hit-stop and shake per kind of hit were seen only in search summaries (gamedo-live, gamineai,
freegamesprites, uhiyama-lab) - read such a page before using its numbers.
