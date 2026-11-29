# best3dgame – game concept "defense" (Verteidigung)

3D tower defense · survival · base building · coop (later PvP). A match lasts 30 minutes to 2 hours.
Next to the existing "free play" this is its own game mode, selectable when creating a world.

Cycle: **gather → build → prepare → defend → improve**

## 1. Goal

- Every player faction has a **nexus** with 100 health.
- **Victory:** all set rounds survived, the nexus still stands.
- **Defeat:** the nexus is destroyed (immediately, for the whole faction).

## 2. Start and preparation

- Settings when creating: number of rounds (5/10/15/20), difficulty, map size (player area), preparation time,
  game mode (coop, later PvP). (Rounds, difficulty and preparation time are settings the project "Verteidigung"
  defines for its worlds – the engine itself has none of them.)
- All players of a match belong to the same faction, the enemies to their own (the faction system stays open for
  PvP).
- The nexus stands at the spawn point; before the first round the faction may move it **once**.
- Every player places a **bed** (personal spawn point, never inside walls/objects); before round 1 at the latest.
  At the beginning of every round the players appear at their beds.
- The first round only starts after a **vote** of all players.

## 3. Resources

| Resource | Obtained by | Used for |
|---|---|---|
| Wood | felling trees, picking up branches | buildings, tools, defense |
| Stone | picking up loose stones, mining rocks | buildings, walls, tools |
| Iron | ore veins | weapons, tools, advanced buildings |
| Gold | defeated enemies | special items, upgrades |

Start without items. With bare hands: pick up **branches** (wood) and **loose stones**. From them the first tools.

## 4. Crafting and building

- Simple recipes (first tools) anywhere from the inventory, everything else at a built **workbench**.
- Building pieces on a **2 m grid with snapping**, rotating in 90° steps: foundations/floors, walls, doors, roofs,
  stairs, obstacles, later whole buildings from blueprints.
- Buildings divert the enemies (bottlenecks, detours).
- Blueprints from chests unlock recipes; special objects have a maximum number. Plus a fixed building limit per
  faction (performance).

## 5. Rounds

- Every round: preparation, then attack.
- **Preparation:** adjustable 2–5 min (first round without a time limit), end it earlier by vote. Gather, build,
  repair, craft.
- **Attack:** outside the player area (invisible border) an enemy village appears; from there the enemies march to
  the nexus. At most **10 min**.
- **End:** all enemies defeated or 10 min over (round survived; the remaining enemies disappear, less gold for it).
  Nexus destroyed = match lost.
- Afterwards all players are fully healed; equipment, resources and base stay.
- **Difficulty:** per round 1–2 more enemies and +15 % health and damage; later new enemy types (fast, ranged,
  armored, wall breakers).

## 6. Enemies

- First enemy type: **forest creature** (Waldwesen) made of roots, bark and moss with glowing eyes.
- The goal is the nexus: a path as direct and passable as possible; go around obstacles; attack players nearby, then
  continue to the nexus.
- No permanent getting stuck: without progress (and without combat) search a new path or free themselves.
- If there is no way to the nexus anymore (walled in), they attack the blocking buildings.

## 7. Death and respawn

Whoever dies appears again at their bed after 10 s (without a bed at the nexus).

## 8. HUD

- Attack: round x/y, remaining time, remaining enemies, health of the nexus, own health, quick access.
- Preparation: phase and time left, state of the vote, resources, building and crafting menus.

## 9. Implementation in steps

Status: steps 1–5 implemented (order 1, 2, 3, 5, 4 – the pathfinder needs the building pieces). Open: blueprints and
chests, more enemy types, repairing, roofs and stairs, PvP.

1. Flow of the game: nexus, rounds with timer and vote, waves, victory/defeat, HUD
2. Beds, respawn, moving the nexus once
3. Resources (stone, iron, gold, picking up branches/stones) and crafting, start without equipment
4. Enemy management (many enemies without player slots) and pathfinder (flow field to the nexus), forest creature model
5. Building system (grid, walls, floors, doors, obstacles); enemies go around or destroy buildings
6. Afterwards: blueprints and chests, more enemy types, PvP
