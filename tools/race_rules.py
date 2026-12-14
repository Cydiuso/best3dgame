#!/usr/bin/env python3
"""Writes the runes GameMode, Hud and Verfolger of the example project "Rennen" (assets/projects/rennen/runes).

The rune is a graph like any other – it can be edited in the editor (tab of the rune). It is written by this script
because its rules repeat (four checkpoints, three items) and the canvas stays tidy that way: every rule lies in a
comment frame of its own. Rebuild the program afterwards (the project is embedded).

    python tools/race_rules.py

What the rules do (nothing of it is racing code in the engine – only its building blocks):

  - A race: first every human chooses their vehicle (phase "Wahl", at most CHOICE_MAX s; the value "Wartet" tells
    the HUD how many are still choosing), then the countdown (phase "Start"; the cars are held in both), then the
    phase "Rennen". LAPS laps over the checkpoints
    CP1..CP4 and "Ziel" in order. Who finishes is named; some seconds after the first one the next race begins.
  - Computer players (node "Set computer players"): BOTS of them join when the first human does.
  - The place: four times per second every player's way driven (lap + share of the road) becomes the value
    "Fortschritt", the rank by it the value "Platz" (the screen rune shows it).
  - Items: an item box gives one of three (value "Item": 1 Turbo, 2 Rakete, 3 Schild), the action "Einsatz" of the
    character uses it. The rocket spins out the car it hits unless that has a shield. Boost strips on the road.
"""
import os


LAPS = 3
BOTS = 5
COUNTDOWN = 4      # s the cars are held before the start
CHOICE_MAX = 20    # s the others wait at most for a player who is still choosing a vehicle
AFTER_FIRST = 20   # s after the first car finished until the next race begins
POWER_BOOST, POWER_SPIN, POWER_HOLD, POWER_SHIELD = 2, 3, 4, 5

lines, comments = [], []
next_node = [1]

def write(name, head):
    """Writes what was built so far as the rune NAME of the project and starts the next one."""
    out = os.path.join(os.path.dirname(__file__), "..", "assets", "projects", "rennen", "runes", name + ".rune")
    with open(out, "w", encoding="utf-8", newline="\n") as f:
        f.write(head + "\n".join(comments) + "\n" + "\n".join(lines) + "\n")
    print(f"{out}: {next_node[0] - 1} nodes, {len(comments)} comments")
    lines.clear()
    comments.clear()
    next_node[0] = 1

COL, ROW = 270, 110   # units between two nodes side by side, and from an action down to the values it reads

def text(value):
    return '"' + str(value) + '"'

def node(what, at_x, at_y, /, variable=None, **values):
    """A node with fixed values of its pins; returns its number."""
    i = next_node[0]
    next_node[0] += 1
    lines.append(f"node {i} {what} {at_x} {at_y}" + (f" {text(variable)}" if variable else ""))
    for pin, value in values.items():
        lines.append(f"value {i} {text(pin)} {text(value) if isinstance(value, str) else value}")
    return i

def flow(a, b, out="out"):
    lines.append(f"flow {a} {text(out)} {b}")
    return b

def data(a, out, b, pin):
    lines.append(f"data {a} {text(out)} {b} {text(pin)}")

def chain(*nodes):
    """Flow from each node to the next (their output "Out")."""
    for a, b in zip(nodes, nodes[1:]):
        flow(a, b)
    return nodes[-1]

def frame(title, x, y, w, h, color):
    comments.append(f"comment {len(comments) + 1} {x} {y} {w} {h} {color} {text(title)}")

def section(title):
    lines.append("")
    lines.append(f"# --- {title} ---")

def set_value(x, y, player, name, value=None, source=None):
    """"Set value of the player" for the player of node `player` (its output "player" unless a pair is given)."""
    n = node("player.set_value", x, y, name=name, **({"value": value} if value is not None else {}))
    who, pin = player if isinstance(player, tuple) else (player, "player")
    data(who, pin, n, "player")
    if source:
        data(source[0], source[1], n, "value")
    return n

def get_value(x, y, player, name):
    n = node("player.value", x, y, name=name)
    who, pin = player if isinstance(player, tuple) else (player, "player")
    data(who, pin, n, "player")
    return n

# ----------------------------------------------------------------------------------------------- the next race begins
section("New match: the first race")
y = 60
frame("Neue Partie", 20, y - 40, 3 * COL, 150, 2)
start = node("event.match_start", 40, y)
flow(start, node("flow.trigger", 40 + COL, y, name="Neues Rennen"))

section("A race begins: computer players, everyone to the start and held; the countdown once all have chosen")
y = 260
frame("Neues Rennen: alle an den Start, warten auf die Fahrzeugwahl", 20, y - 40, 11 * COL, 300, 4)
begin = node("event.custom", 40, y, name="Neues Rennen")
bots = node("match.set_bots", 40 + COL, y, count=BOTS, character="Auto")
finished = node("variable.set", 40 + 2 * COL, y, variable="Im Ziel", value=0)
each = node("flow.for_each_player", 40 + 3 * COL, y)
chain(begin, bots, finished, each)
x = 40 + 4 * COL
to_start = node("player.to_start", x, y)
data(each, "player", to_start, "player")
take = node("player.take_powers", x + COL, y)
data(each, "player", take, "player")
hold = node("player.give_power", x + 2 * COL, y, power=POWER_HOLD, seconds=0)
data(each, "player", hold, "player")
flow(each, to_start, "loop")
last = chain(to_start, take, hold)
for k, (name, value) in enumerate((("Runde", 1), ("Checkpoint", 0), ("Item", 0), ("Ziel", 0))):
    last = flow(last, set_value(x + (3 + k) * COL, y, each, name, value))
phase = node("match.set_phase", 40 + 4 * COL, y + 150, phase="Wahl", duration=CHOICE_MAX)
flow(each, phase, "done")
timer = flow(phase, node("flow.start_timer", 40 + 5 * COL, y + 150, name="Platz", seconds=0.25, repeat=1))
flow(timer, node("flow.trigger", 40 + 6 * COL, y + 150, name="Wahl prüfen"))

# Right of it: the choice of the vehicles and the countdown
X = 40 + 12 * COL
section("Who is still choosing: everyone learns it (value \"Wartet\" for the HUD); all have chosen - the countdown")
y = 260
frame("Wahl prüfen: wie viele wählen noch? Alle fertig: Countdown", X - 20, y - 40, 6 * COL, 300, 2)
check = node("event.custom", X, y, name="Wahl prüfen")
all_chosen = node("match.all_chosen", X + COL, y + ROW)
each = node("flow.for_each_player", X + COL, y)
flow(check, each)
tell = set_value(X + 2 * COL, y, each, "Wartet", source=(all_chosen, "waiting"))
flow(each, tell, "loop")
branch = node("flow.branch", X + 2 * COL, y + 150)
data(all_chosen, "result", branch, "condition")
flow(each, branch, "done")
flow(branch, node("flow.trigger", X + 3 * COL, y + 150, name="Countdown"), "true")

section("A player confirmed a vehicle while the others wait: check again; the time for the choice is up: start anyway")
y = 640
frame("Fahrzeug gewählt / Zeit zum Wählen um", X - 20, y - 40, 6 * COL, 330, 2)
chose = node("event.figure_chosen", X, y)
phase = node("match.phase", X, y + ROW)
choosing = node("match.phase_is", X + COL, y + ROW, **{"is": "Wahl"})
data(phase, "phase", choosing, "phase")
branch = node("flow.branch", X + COL, y)
data(choosing, "result", branch, "condition")
flow(chose, branch)
flow(branch, node("flow.trigger", X + 2 * COL, y, name="Wahl prüfen"), "true")
late = node("event.phase_time_up", X, y + 220, phase="Wahl")
flow(late, node("flow.trigger", X + COL, y + 220, name="Countdown"))

section("The countdown: nobody waits any more, the cars stay held for COUNTDOWN s")
y = 1060
frame("Countdown", X - 20, y - 40, 5 * COL, 200, 3)
countdown = node("event.custom", X, y, name="Countdown")
each = node("flow.for_each_player", X + COL, y)
flow(countdown, each)
flow(each, set_value(X + 2 * COL, y, each, "Wartet", 0), "loop")
flow(each, node("match.set_phase", X + 2 * COL, y + 120, phase="Start", duration=COUNTDOWN), "done")

section("The countdown is over: the phase of the race, the cars are free, the clocks start")
y = 640
frame("Start: Countdown vorbei", 20, y - 40, 7 * COL, 270, 3)
go = node("event.phase_time_up", 40, y, phase="Start")
race = node("match.set_phase", 40 + COL, y, phase="Rennen", duration=-1)
each = node("flow.for_each_player", 40 + 2 * COL, y)
chain(go, race, each)
now = node("match.time", 40 + 3 * COL, y + ROW)
free = node("player.take_power", 40 + 3 * COL, y, power=POWER_HOLD)
data(each, "player", free, "player")
flow(each, free, "loop")
a = flow(free, set_value(40 + 4 * COL, y, each, "Rundenstart", source=(now, "seconds")))
flow(a, set_value(40 + 5 * COL, y, each, "Rennstart", source=(now, "seconds")))

# ------------------------------------------------------------------------------------------------------ player joins
section("A player joins: start values; the first human starts a race, while the others choose or count down they are "
        "held too (and the others wait for their choice)")
y = 980
frame("Spieler kommt dazu", 20, y - 40, 11 * COL, 330, 5)
joined = node("event.player_joined", 40, y)
now = node("match.time", 40, y + 2 * ROW)
last = joined
for k, (name, value) in enumerate((("Runde", 1), ("Checkpoint", 0), ("Item", 0), ("Ziel", 0))):
    last = flow(last, set_value(40 + (1 + k) * COL, y, joined, name, value))
last = flow(last, set_value(40 + 5 * COL, y, joined, "Rundenstart", source=(now, "seconds")))
# The first human: a race for them and the computer players (a computer player joining never starts one)
is_bot = node("player.is_bot", 40 + 5 * COL, y + ROW)
data(joined, "player", is_bot, "player")
human = node("compare.not", 40 + 6 * COL, y + ROW)
data(is_bot, "result", human, "a")
count = node("player.count", 40 + 5 * COL, y + 2 * ROW)
alone = node("compare.equal", 40 + 6 * COL, y + 2 * ROW, b=1)
data(count, "count", alone, "a")
first = node("compare.and", 40 + 7 * COL, y + ROW)
data(human, "result", first, "a")
data(alone, "result", first, "b")
branch = node("flow.branch", 40 + 7 * COL, y)
data(first, "result", branch, "condition")
flow(last, branch)
flow(branch, node("flow.trigger", 40 + 8 * COL, y, name="Neues Rennen"), "true")
# ... otherwise: whoever joins during the choice or the countdown waits with the others
phase = node("match.phase", 40 + 8 * COL, y + 2 * ROW)
counting = node("match.phase_is", 40 + 9 * COL, y + 2 * ROW, **{"is": "Start"})
data(phase, "phase", counting, "phase")
choosing = node("match.phase_is", 40 + 9 * COL, y + 3 * ROW, **{"is": "Wahl"})
data(phase, "phase", choosing, "phase")
either = node("compare.or", 40 + 10 * COL, y + 2 * ROW)
data(counting, "result", either, "a")
data(choosing, "result", either, "b")
branch2 = node("flow.branch", 40 + 9 * COL, y + ROW)
data(either, "result", branch2, "condition")
flow(branch, branch2, "false")
hold = node("player.give_power", 40 + 10 * COL, y + ROW, power=POWER_HOLD, seconds=0)
data(joined, "player", hold, "player")
flow(branch2, hold, "true")
# ... and while the others choose, they wait for this one too
branch3 = node("flow.branch", 40 + 11 * COL, y + ROW)
data(choosing, "result", branch3, "condition")
flow(hold, branch3)
flow(branch3, node("flow.trigger", 40 + 12 * COL, y + ROW, name="Wahl prüfen"), "true")

# ------------------------------------------------------------------------------------------------------- checkpoints
y = 1400
frame("Checkpoints: nur in der Reihenfolge CP1 .. CP4", 20, y - 40, 5 * COL, 4 * 200 + 20, 6)
for k in range(1, 5):
    section(f"CP{k}: counts only after checkpoint {k - 1}")
    entered = node("event.volume_entered", 40, y, volume=f"CP{k}")
    passed = get_value(40 + COL, y + ROW, entered, "Checkpoint")
    right = node("compare.equal", 40 + 2 * COL, y + ROW, b=k - 1)
    data(passed, "value", right, "a")
    branch = node("flow.branch", 40 + 2 * COL, y)
    data(right, "result", branch, "condition")
    flow(entered, branch)
    flow(branch, set_value(40 + 3 * COL, y, entered, "Checkpoint", k), "true")
    y += 200

# ------------------------------------------------------------------------------------------------------- finish line
section("Finish line after CP4: the lap counts - its time, the next lap; after the last one the car has finished")
y = 2300
frame("Ziellinie: Runde zählt, nach der letzten Runde im Ziel", 20, y - 40, 14 * COL, 480, 1)
line = node("event.volume_entered", 40, y, volume="Ziel")
passed = get_value(40 + COL, y + ROW, line, "Checkpoint")
all_four = node("compare.equal", 40 + 2 * COL, y + ROW, b=4)
data(passed, "value", all_four, "a")
done = get_value(40 + COL, y + 2 * ROW, line, "Ziel")
racing = node("compare.equal", 40 + 2 * COL, y + 2 * ROW, b=0)
data(done, "value", racing, "a")
counts = node("compare.and", 40 + 3 * COL, y + ROW)
data(all_four, "result", counts, "a")
data(racing, "result", counts, "b")
branch = node("flow.branch", 40 + 3 * COL, y)
data(counts, "result", branch, "condition")
flow(line, branch)
# Time of the lap in tenths of a second
now = node("match.time", 40 + 4 * COL, y + 2 * ROW)
began = get_value(40 + 4 * COL, y + 3 * ROW, line, "Rundenstart")
lap = node("math.sub", 40 + 5 * COL, y + 2 * ROW)
data(now, "seconds", lap, "a")
data(began, "value", lap, "b")
tenths = node("math.mul", 40 + 6 * COL, y + 2 * ROW, b=10)
data(lap, "result", tenths, "a")
whole = node("math.round", 40 + 7 * COL, y + 2 * ROW)
data(tenths, "result", whole, "number")
seconds = node("math.div", 40 + 8 * COL, y + 2 * ROW, b=10)
data(whole, "result", seconds, "a")
a = flow(branch, set_value(40 + 4 * COL, y, line, "Rundenzeit", source=(seconds, "result")), "true")
a = flow(a, set_value(40 + 5 * COL, y, line, "Rundenstart", source=(now, "seconds")))
a = flow(a, set_value(40 + 6 * COL, y, line, "Checkpoint", 0))
laps = node("player.change_value", 40 + 7 * COL, y, name="Runde", amount=1)
data(line, "player", laps, "player")
flow(a, laps)
over = node("compare.greater", 40 + 8 * COL, y + ROW, b=LAPS)
data(laps, "value", over, "a")
finish = node("flow.branch", 40 + 8 * COL, y)
data(over, "result", finish, "condition")
flow(laps, finish)
# Finished: its place is how many finished before it + 1; everyone reads it, the first one starts the clock of the end
place = node("variable.change", 40 + 9 * COL, y, variable="Im Ziel", by=1)
flow(finish, place, "true")
arrived = node("variable.get", 40 + 9 * COL, y + ROW, variable="Im Ziel")
a = flow(place, set_value(40 + 10 * COL, y, line, "Ziel", source=(arrived, "value")))
a = flow(a, set_value(40 + 11 * COL, y, line, "Runde", LAPS))
told = node("match.announce_player", 40 + 12 * COL, y, text="{name} ist als {}. im Ziel!")
data(line, "player", told, "player")
data(arrived, "value", told, "number")
flow(a, told)
is_first = node("compare.equal", 40 + 12 * COL, y + 2 * ROW, b=1)
data(arrived, "value", is_first, "a")
first = node("flow.branch", 40 + 13 * COL, y)
data(is_first, "result", first, "condition")
flow(told, first)
ending = node("flow.start_timer", 40 + 13 * COL, y + ROW, name="Rennende", seconds=AFTER_FIRST, repeat=0)
flow(first, ending, "true")
flow(ending, node("match.announce", 40 + 13 * COL, y + 2 * ROW + 40, text="Das nächste Rennen beginnt in {} Sekunden.", number=AFTER_FIRST))

section("Some seconds after the first car finished: the next race")
y = 2860
frame("Rennende", 20, y - 40, 3 * COL, 150, 2)
flow(node("event.timer", 40, y, name="Rennende"), node("flow.trigger", 40 + COL, y, name="Neues Rennen"))

# ---------------------------------------------------------------------------------------------------------- the place
section("Four times per second: the way every player has driven (lap + share of the road), then the place by it")
y = 3100
frame("Platzierung: Fortschritt = Runde + Anteil der Strecke, Platz = Rang danach", 20, y - 40, 11 * COL, 560, 7)
tick = node("event.timer", 40, y, name="Platz")
each = node("flow.for_each_player", 40 + COL, y)
flow(tick, each)
road = node("player.road_progress", 40 + 2 * COL, y + ROW)
data(each, "player", road, "player")
# Behind the line and not yet over it (no checkpoint passed, but near the end of the road): the share counts from -1
passed = get_value(40 + 2 * COL, y + 2 * ROW, each, "Checkpoint")
none = node("compare.equal", 40 + 3 * COL, y + 2 * ROW, b=0)
data(passed, "value", none, "a")
late = node("compare.greater", 40 + 3 * COL, y + 3 * ROW, b=0.5)
data(road, "share", late, "a")
before = node("compare.and", 40 + 4 * COL, y + 2 * ROW)
data(none, "result", before, "a")
data(late, "result", before, "b")
minus = node("math.sub", 40 + 4 * COL, y + 3 * ROW, b=1)
data(road, "share", minus, "a")
share = node("math.select", 40 + 5 * COL, y + 2 * ROW)
data(before, "result", share, "condition")
data(minus, "result", share, "if_true")
data(road, "share", share, "otherwise")
lap = get_value(40 + 5 * COL, y + 3 * ROW, each, "Runde")
way = node("math.add", 40 + 6 * COL, y + 2 * ROW)
data(lap, "value", way, "a")
data(share, "result", way, "b")
# Finished: ahead of everyone still driving, in the order they arrived
done = get_value(40 + 6 * COL, y + 3 * ROW, each, "Ziel")
arrived = node("compare.greater", 40 + 7 * COL, y + 3 * ROW, b=0)
data(done, "value", arrived, "a")
ahead = node("math.sub", 40 + 7 * COL, y + 4 * ROW, a=1000)
data(done, "value", ahead, "b")
value = node("math.select", 40 + 8 * COL, y + 2 * ROW)
data(arrived, "result", value, "condition")
data(ahead, "result", value, "if_true")
data(way, "result", value, "otherwise")
flow(each, set_value(40 + 8 * COL, y, each, "Fortschritt", source=(value, "result")), "loop")
ranks = node("flow.for_each_player", 40 + COL, y + 4 * ROW)
flow(each, ranks, "done")
rank = node("player.rank", 40 + 2 * COL, y + 5 * ROW - 30, name="Fortschritt")
data(ranks, "player", rank, "player")
a = flow(ranks, set_value(40 + 3 * COL, y + 4 * ROW, ranks, "Platz", source=(rank, "rank")), "loop")
flow(a, set_value(40 + 4 * COL, y + 4 * ROW, ranks, "Fahrer", source=(rank, "of")))

# -------------------------------------------------------------------------------------------------------------- items
section("An item box: whoever has no item gets one of three (1 Turbo, 2 Rakete, 3 Schild)")
y = 3760
frame("Itembox: ein Item, wenn man keins hat", 20, y - 40, 6 * COL, 270, 8)
box = node("event.picked_up", 40, y, kind=1)
has = get_value(40 + COL, y + ROW, box, "Item")
empty = node("compare.equal", 40 + 2 * COL, y + ROW, b=0)
data(has, "value", empty, "a")
branch = node("flow.branch", 40 + 2 * COL, y)
data(empty, "result", branch, "condition")
flow(box, branch)
dice = node("math.random", 40 + 3 * COL, y + ROW, **{"from": 1, "to": 3.999})
which = node("math.floor", 40 + 4 * COL, y + ROW)
data(dice, "result", which, "number")
got = flow(branch, set_value(40 + 4 * COL, y, box, "Item", source=(which, "result")), "true")
sound = node("sound.play", 40 + 5 * COL, y, sound="ui_click", loudness=1)
data(box, "player", sound, "player")
flow(got, sound)

section("The action \"Einsatz\" of the character uses the item: boost, a rocket straight ahead, or a shield")
y = 4100
frame("Einsatz: Turbo, Rakete oder Schild", 20, y - 40, 7 * COL, 520, 8)
use = node("event.player_action", 40, y, name="Einsatz")
item = get_value(40 + COL, y + ROW, use, "Item")
steps = node("flow.sequence", 40 + COL, y)
flow(use, steps)
effects = (
    ("player.give_power", {"power": POWER_BOOST, "seconds": 2.2}),
    ("player.shoot", {"name": "Rakete", "speed": 75, "damage": 0, "range": 170}),
    ("player.give_power", {"power": POWER_SHIELD, "seconds": 10}),
)
for k, (kind, values) in enumerate(effects):
    row = y + k * 150
    is_it = node("compare.equal", 40 + 2 * COL, row + ROW - 30, b=k + 1)
    data(item, "value", is_it, "a")
    branch = node("flow.branch", 40 + 3 * COL, row)
    data(is_it, "result", branch, "condition")
    flow(steps, branch, f"then{k + 1}")
    effect = node(kind, 40 + 4 * COL, row, **values)
    data(use, "player", effect, "player")
    flow(branch, effect, "true")
    flow(effect, set_value(40 + 5 * COL, row, use, "Item", 0))

section("A rocket hits a car: a shield takes the hit and is gone, otherwise the car spins out")
y = 4700
frame("Rakete trifft", 20, y - 40, 6 * COL, 270, 1)
hit = node("event.projectile_hit", 40, y, name="Rakete")
shielded = node("player.has_power", 40 + COL, y + ROW, power=POWER_SHIELD)
data(hit, "hit", shielded, "player")
branch = node("flow.branch", 40 + 2 * COL, y)
data(shielded, "result", branch, "condition")
flow(hit, branch)
gone = node("player.take_power", 40 + 3 * COL, y, power=POWER_SHIELD)
data(hit, "hit", gone, "player")
flow(branch, gone, "true")
spin = node("player.give_power", 40 + 3 * COL, y + ROW, power=POWER_SPIN, seconds=1.3)
data(hit, "hit", spin, "player")
flow(branch, spin, "false")
shake = node("player.camera_signal", 40 + 4 * COL, y + ROW, name="treffer", number=1)
data(hit, "hit", shake, "player")
flow(spin, shake)

section("Boost strips on the road")
y = 5040
frame("Turbostreifen", 20, y - 40, 3 * COL, 300, 3)
for k in (1, 2):
    strip = node("event.volume_entered", 40, y, volume=f"Turbo {k}")
    boost = node("player.give_power", 40 + COL, y, power=POWER_BOOST, seconds=1.4)
    data(strip, "player", boost, "player")
    flow(strip, boost)
    y += 140

head = f"""# best3dgame rune: a graph of visual logic (edit it in the editor: double click in the asset browser, tab Runes)
# The rules of the example "Rennen" (written by tools/race_rules.py): a race over {LAPS} laps against {BOTS} computer players.
# Countdown with the cars held, laps over the checkpoints CP1..CP4 and "Ziel" in order, the place of every player four
# times per second, items from the item boxes (action "Einsatz"), boost strips, and the next race some seconds after the
# first car finished.
# Values per player (the screen rune shows them): Runde, Checkpoint, Rundenzeit, Platz, Fahrer, Item, Ziel (the place it
# finished at, 0 = still driving); Fortschritt, Rundenstart and Rennstart are for the rules
rune 1
variable "Im Ziel" number 0
"""
write("GameMode", head)

# ======================================================================================================================
# The screen rune: place, lap and lap time at the top left, the item at the bottom left, the speed at the bottom right,
# the countdown and the place at the finish in the middle
# ======================================================================================================================
def hud_text(x, y, words, px, py, anchor, size, color, number=None):
    n = node("screen.text", x, y, text=words, x=px, y=py, anchor=anchor, size=size, color=color)
    if number:
        data(number[0], number[1], n, "number")
    return n

def hud_value(x, y, name):
    return node("screen.value", x, y, name=name)

section("Top left: place, lap, time of the last lap")
TOP = 86  # units from the top: below the lines of the game about its speed and the world
y = 60
frame("Oben links: Platz, Runde, letzte Runde", 20, y - 40, 8 * COL, 290, 4)
draw = node("screen.frame", 40, y)
parts = node("flow.sequence", 40 + COL, y)
flow(draw, parts)
ground = node("screen.box", 40 + 2 * COL, y, x=4, y=TOP, width=236, height=104, anchor=7, color="#101418", opacity=0.65)
flow(parts, ground, "then1")
place = hud_text(40 + 3 * COL, y, "Platz {}", 16, TOP + 4, 7, 2.0, "#F2D8A0", (hud_value(40 + 3 * COL, y + 170, "Platz"), "value"))
of = hud_text(40 + 4 * COL, y, "von {}", 160, TOP + 22, 7, 1.0, "#B8C4D0", (hud_value(40 + 4 * COL, y + 170, "Fahrer"), "value"))
lap = hud_text(40 + 5 * COL, y, f"Runde {{}} / {LAPS}", 16, TOP + 52, 7, 1.1, "#D8E4F0", (hud_value(40 + 5 * COL, y + 170, "Runde"), "value"))
last = hud_text(40 + 6 * COL, y, "Letzte Runde: {} s", 16, TOP + 76, 7, 1.0, "#9FE8B0", (hud_value(40 + 6 * COL, y + 170, "Rundenzeit"), "value"))
chain(ground, place, of, lap, last)

section("Bottom right: the speed in km/h; a word while the boost lasts")
y = 400
frame("Unten rechts: Tempo", 20, y - 40, 8 * COL, 300, 3)
more = node("flow.sequence", 40 + COL, y)
flow(parts, more, "then2")
ground = node("screen.box", 40 + 2 * COL, y, x=12, y=12, width=176, height=58, anchor=3, color="#101418", opacity=0.65)
flow(more, ground, "then1")
motion = node("screen.motion", 40 + 2 * COL, y + 170)
kmh = node("math.mul", 40 + 3 * COL, y + 170, b=3.6)
data(motion, "speed", kmh, "a")
whole = node("math.round", 40 + 4 * COL, y + 170)
data(kmh, "result", whole, "number")
flow(ground, hud_text(40 + 4 * COL, y, "{} km/h", 26, 22, 3, 1.8, "#F2F2F2", (whole, "result")))
boosted = node("screen.power", 40 + 5 * COL, y + 170, power=POWER_BOOST)
branch = node("flow.branch", 40 + 5 * COL, y)
data(boosted, "result", branch, "condition")
flow(more, branch, "then2")
flow(branch, hud_text(40 + 6 * COL, y, "TURBO", 0, 96, 2, 1.8, "#FFB040"), "true")

section('Bottom left: the item the player holds (the key is the standard of the action "Einsatz" of the character)')
y = 760
frame("Unten links: Item", 20, y - 40, 6 * COL, 540, 8)
items = node("flow.sequence", 40 + COL, y)
flow(more, items, "then3")
item = hud_value(40 + COL, y + 170, "Item")
for k, (words, color) in enumerate((("[F] Turbo", "#FFB040"), ("[F] Rakete", "#FF7060"), ("[F] Schild", "#7FD8FF"))):
    row = y + k * 160
    is_it = node("compare.equal", 40 + 2 * COL, row + 100, b=k + 1)
    data(item, "value", is_it, "a")
    branch = node("flow.branch", 40 + 3 * COL, row)
    data(is_it, "result", branch, "condition")
    flow(items, branch, f"then{k + 1}")
    ground = node("screen.box", 40 + 4 * COL, row, x=12, y=12, width=190, height=50, anchor=1, color="#101418", opacity=0.65)
    flow(branch, ground, "true")
    flow(ground, hud_text(40 + 5 * COL, row, words, 26, 22, 1, 1.5, color))

section("In the middle: the countdown before the start (or who the others wait for), and the place at the finish")
y = 1360
frame("Mitte: Warten auf die Wahl, Countdown und Zieleinlauf", 20, y - 40, 7 * COL, 560, 1)
middle = node("flow.sequence", 40 + COL, y)
flow(parts, middle, "then3")
match = node("screen.match", 40 + COL, y + 170)
waiting = hud_value(40 + COL, y + 280, "Wartet")
nobody = node("compare.equal", 40 + 2 * COL, y + 280, b=0)
data(waiting, "value", nobody, "a")
ticking = node("compare.greater", 40 + 2 * COL, y + 170, b=0)
data(match, "seconds", ticking, "a")
counting = node("compare.and", 40 + 3 * COL, y + 170)
data(ticking, "result", counting, "a")
data(nobody, "result", counting, "b")
up = node("math.ceil", 40 + 3 * COL, y + 280)
data(match, "seconds", up, "number")
branch = node("flow.branch", 40 + 2 * COL, y)
data(counting, "result", branch, "condition")
flow(middle, branch, "then1")
flow(branch, hud_text(40 + 3 * COL, y, "{}", 0, -90, 5, 7.0, "#F2D8A0", (up, "result")), "true")
# Somebody still chooses their vehicle: how many, and how long the others wait at most (not over the own choice)
others = node("compare.greater", 40 + 5 * COL, y + 390, b=0)
data(waiting, "value", others, "a")
own_open = node("screen.figures", 40 + 4 * COL, y + 560)
own_done = node("compare.not", 40 + 5 * COL, y + 560)
data(own_open, "open", own_done, "a")
choosing = node("compare.and", 40 + 6 * COL, y + 560)
data(others, "result", choosing, "a")
data(own_done, "result", choosing, "b")
branch = node("flow.branch", 40 + 4 * COL, y + 390)
data(choosing, "result", branch, "condition")
flow(middle, branch, "then3")
shade = flow(branch, node("screen.box", 40 + 5 * COL, y + 390, x=0, y=-80, width=400, height=62, anchor=5, color="#101418",
                          opacity=0.7), "true")
told = flow(shade, hud_text(40 + 5 * COL, y + 470, "Warte auf die Fahrzeugwahl: {}", 0, -92, 5, 1.8, "#F2D8A0",
                            (waiting, "value")))
flow(told, hud_text(40 + 6 * COL, y + 470, "Start spätestens in {} s", 0, -60, 5, 1.2, "#C8C0B0", (up, "result")))
done = hud_value(40 + 2 * COL, y + 290, "Ziel")
arrived = node("compare.greater", 40 + 3 * COL, y + 290, b=0)
data(done, "value", arrived, "a")
branch = node("flow.branch", 40 + 4 * COL, y + 200)
data(arrived, "result", branch, "condition")
flow(middle, branch, "then2")
flow(branch, hud_text(40 + 5 * COL, y + 200, "Im Ziel: Platz {}", 0, -90, 5, 3.0, "#9FE8B0", (done, "value")), "true")

write("Hud", """# best3dgame rune (screen; edit it in the editor: asset browser, tab Runes)
# Instead of the built-in HUD (written by tools/race_rules.py): place, lap and the time of the last lap at the top left,
# the item at the bottom left, the speed at the bottom right, the countdown (or who the others wait for) and the place
# at the finish in the middle. The menu of the project (Esc) is the rune "Menu" (tools/menu_rules.py), which this one uses
# Of what the game itself draws it shows the messages, the chat, the choice of the vehicle and the like (the rune
# "Basics" of the package "Standard"), no HUD of a figure
rune 2 screen
use "Menu"
use "@Standard/Basics"
""")

# ======================================================================================================================
# The camera rune: behind the car, turning after it softly; the view widens with the speed; it shakes when hit
# ======================================================================================================================
section('A signal "treffer" of the rules (a rocket hit the car): remember how strong')
y = 60
frame("Treffer: die Kamera wackelt", 20, y - 40, 4 * COL, 260, 1)
signal = node("camera.signal", 40, y, name="treffer")
old = node("variable.get", 40, y + 140, variable="Wackeln")
stronger = node("math.max", 40 + COL, y + 140)
data(old, "value", stronger, "a")
data(signal, "number", stronger, "b")
keep = node("variable.set", 40 + 2 * COL, y, variable="Wackeln")
data(stronger, "result", keep, "value")
flow(signal, keep)

section("Every frame: the heading the camera looks along follows that of the car softly (the shorter way around)")
y = 400
frame("Jedes Bild: der Blick dreht dem Auto weich nach", 20, y - 40, 9 * COL, 330, 4)
tick = node("camera.frame", 40, y)
figure = node("camera.figure_view", 40, y + 130)
yaw = node("variable.get", 40, y + 230, variable="Blick")
off = node("math.sub", 40 + COL, y + 130)
data(figure, "yaw", off, "a")
data(yaw, "value", off, "b")
shifted = node("math.add", 40 + 2 * COL, y + 130, b=180)
data(off, "result", shifted, "a")
wrapped = node("math.mod", 40 + 3 * COL, y + 130, b=360)
data(shifted, "result", wrapped, "a")
shorter = node("math.sub", 40 + 4 * COL, y + 130, b=180)
data(wrapped, "result", shorter, "a")
share = node("math.approach", 40 + 4 * COL, y + 230, current=0, target=1, rate=7)
data(tick, "seconds", share, "seconds")
step = node("math.mul", 40 + 5 * COL, y + 130)
data(shorter, "result", step, "a")
data(share, "result", step, "b")
turned = node("math.add", 40 + 6 * COL, y + 130)
data(yaw, "value", turned, "a")
data(step, "result", turned, "b")
set_yaw = node("variable.set", 40 + 7 * COL, y, variable="Blick")
data(turned, "result", set_yaw, "value")
flow(tick, set_yaw)

section("... the shaking fades, the view widens with the speed")
y = 800
frame("Wackeln klingt ab, Blickwinkel wächst mit dem Tempo", 20, y - 40, 9 * COL, 330, 3)
shake = node("variable.get", 40, y + 130, variable="Wackeln")
calm = node("math.approach", 40 + COL, y + 130, target=0, rate=3)
data(shake, "value", calm, "current")
data(tick, "seconds", calm, "seconds")
set_shake = node("variable.set", 40 + 2 * COL, y, variable="Wackeln")
data(calm, "result", set_shake, "value")
flow(set_yaw, set_shake)
motion = node("camera.figure_motion", 40 + 3 * COL, y + 230)
fast = node("math.div", 40 + 4 * COL, y + 230, b=32)
data(motion, "speed", fast, "a")
limit = node("math.clamp", 40 + 5 * COL, y + 230, **{"from": 0, "to": 1.5})
data(fast, "result", limit, "number")
wide = node("variable.get", 40 + 5 * COL, y + 130, variable="Weit")
wider = node("math.approach", 40 + 6 * COL, y + 130, rate=3)
data(wide, "value", wider, "current")
data(limit, "result", wider, "target")
data(tick, "seconds", wider, "seconds")
set_wide = node("variable.set", 40 + 7 * COL, y, variable="Weit")
data(wider, "result", set_wide, "value")
flow(set_shake, set_wide)

section("... and the camera: behind and above the car along that heading, moved by the shaking, looking a little down")
y = 1200
frame("Die Kamera: hinter dem Auto, etwas von oben", 20, y - 40, 9 * COL, 720, 6)
view = node("camera.view", 40, y + 130)
place = node("camera.figure_position", 40, y + 260)
pace = node("math.mul", 40, y + 390, b=24)
data(tick, "time", pace, "a")
moves = []
for k, amount in enumerate((0.5, 0.35, 5.0)):  # m to the right, m up, degrees of roll per unit of shaking
    noise = node("math.noise", 40 + COL, y + 390 + k * 90, seed=k + 1)
    data(pace, "result", noise, "x")
    strength = node("math.mul", 40 + 2 * COL, y + 390 + k * 90, b=amount)
    data(shake, "value", strength, "a")
    move = node("math.mul", 40 + 3 * COL, y + 390 + k * 90)
    data(noise, "result", move, "a")
    data(strength, "result", move, "b")
    moves.append(move)
up = node("math.add", 40 + 4 * COL, y + 480, b=3.3)
data(moves[1], "result", up, "a")
back = node("math.mul", 40 + 4 * COL, y + 260, b=-1.2)  # a little further back when fast
data(wide, "value", back, "a")
behind = node("math.add", 40 + 5 * COL, y + 260, b=-8.5)
data(back, "result", behind, "a")
spot = node("vector.offset", 40 + 6 * COL, y + 260, pitch=0)
data(place, "feet", spot, "point")
data(turned, "result", spot, "yaw")
data(behind, "result", spot, "forward")
data(moves[0], "result", spot, "right")
data(up, "result", spot, "up")
angle = node("math.mul", 40 + 5 * COL, y + 130, b=11)
data(wide, "value", angle, "a")
fov = node("math.add", 40 + 6 * COL, y + 130)
data(view, "fov", fov, "a")
data(angle, "result", fov, "b")
cam = node("camera.set", 40 + 7 * COL, y, pitch=-9)
data(spot, "point", cam, "position")
data(turned, "result", cam, "yaw")
data(moves[2], "result", cam, "roll")
data(fov, "result", cam, "fov")
flow(set_wide, cam)

write("Verfolger", """# best3dgame rune (camera; edit it in the editor: asset browser, tab Runes)
# Behind and above the car (written by tools/race_rules.py): its heading turns after that of the car softly instead of
# being nailed to it, the view angle widens with the speed (more so with a boost) and the picture shakes when the
# rules send the signal "treffer" (a rocket hit the car)
rune 1 camera
view third
distance 8.5
height 1.6
lead 0
fov 0
variable "Blick" number 0
variable "Wackeln" number 0
variable "Weit" number 0
""")
