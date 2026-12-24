#!/usr/bin/env python3
"""Writes what the example project "Verteidigung" says about rounds, the vote, the nexus and the beds
(assets/projects/verteidigung/runes).

None of it is code of the engine: the round, the vote "ready", the nexus, the key that sets up a bed and the messages
of the phases are rules and a HUD like those of any project. The script writes

  - the rune "Hud" (kind HUD, the built-in HUD stays on): the box at the top with round, phase, clock, vote and the
    health of the nexus; victory and defeat large in the middle;
  - the lower part of the rune "GameMode", after the line that names this script (the nodes above it are written by
    hand and keep their numbers): what a phase tells the HUD and the players, and the vote – the action "Bereit" of
    the character "Verteidiger" flips the value "Bereit" of a player; when all players have it the custom event
    "Alle bereit" starts the attack. And the nexus: a structure of the template "Nexus" the rules place at the start
    place, the enemies of a wave get the order to attack it, its health goes to the screen rune, and the action "Nexus
    versetzen" moves it once before the first round. And the bed: the action "Bett" lets the player place a structure
    of the template "Bett" in front of them (the template limits it to one per player: a second one moves it); whether
    a player has one goes to the screen rune as their value "Bett".

Both are graphs like any other and can be edited in the editor. Rebuild the program afterwards (the project is
embedded).

    python tools/defense_rules.py
"""
import os


RUNES = os.path.join(os.path.dirname(__file__), "..", "assets", "projects", "verteidigung", "runes")
MARK = "# === From here on written by tools/defense_rules.py (the nodes above are written by hand) ==="
PHASES = ["Aufbau", "Vorbereitung", "Angriff", "Gewonnen", "Verloren"]   # the variable "Phase" counts them from 0
COL, ROW = 270, 110

lines, comments = [], []
next_node = [1]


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
    for a, b in zip(nodes, nodes[1:]):
        flow(a, b)
    return nodes[-1]


def frame(title, x, y, w, h, color):
    comments.append(f"comment {len(comments) + 1} {x} {y} {w} {h} {color} {text(title)}")


def section(title):
    lines.append("")
    lines.append(f"# --- {title} ---")


# ---------------------------------------------------------------------------------------------------------------------
# GameMode: the part below the mark
# ---------------------------------------------------------------------------------------------------------------------
path = os.path.join(RUNES, "GameMode.rune")
with open(path, encoding="utf-8") as f:
    head = f.read()
assert MARK in head, "GameMode.rune has lost the line that names this script"
head = head[:head.index(MARK)]
next_node[0] = 1 + max(int(line.split()[1]) for line in head.splitlines() if line.startswith("node "))
first = next_node[0]
Y = 3000  # below the rules written by hand

# Whether players vote right now: in the phases Aufbau and Vorbereitung
section("Voting runs in the phases Aufbau and Vorbereitung (asked by the rules below)")
phase = node("match.phase", 40, Y)
setup = node("match.phase_is", 40 + COL, Y, **{"is": "Aufbau"})
data(phase, "phase", setup, "phase")
prepare = node("match.phase_is", 40 + COL, Y + ROW, **{"is": "Vorbereitung"})
data(phase, "phase", prepare, "phase")
voting = node("compare.or", 40 + 2 * COL, Y)
data(setup, "result", voting, "a")
data(prepare, "result", voting, "b")

# What a phase tells the screen rune (variable "Phase") and the players (a line in the chat)
section("A phase begins: its number for the screen rune, a message to everyone, the vote starts anew or ends")
y = Y + 3 * ROW
SAY = {
    "Aufbau": ("Aufbau: Bett aufstellen, sammeln und bauen - dann abstimmen. {} Runden.", "Runden"),
    "Vorbereitung": ("Geschafft! Alle sind geheilt - Vorbereitung auf Runde {}.", "Runde"),
    "Angriff": ("Runde {}: Der Angriff beginnt!", "Runde"),
    "Gewonnen": ("Gewonnen! Der Nexus hat alle {} Runden überstanden.", "Runden"),
    "Verloren": ("Verloren - der Nexus ist in Runde {} gefallen.", "Runde"),
}
for number, name in enumerate(PHASES):
    begins = node("event.phase_begin", 40, y, phase=name)
    remember = node("variable.set", 40 + COL, y, variable="Phase", value=number)
    words, counted = SAY[name]
    say = node("match.announce", 40 + 2 * COL, y, text=words)
    data(node("variable.get", 40 + 2 * COL, y + ROW, variable=counted), "value", say, "number")
    chain(begins, remember, say)
    if number < 2:   # a phase in which the players vote
        flow(say, node("flow.trigger", 40 + 3 * COL, y, name="Abstimmung beginnt"))
    else:
        flow(say, node("flow.stop_timer", 40 + 3 * COL, y, name="Bereit"))
    y += 2 * ROW

section("The vote begins: nobody is ready yet; once per second the rules look who is (players may leave)")
begin = node("event.custom", 40, y, name="Abstimmung beginnt")
each = node("flow.for_each_player", 40 + COL, y)
flow(begin, each)
clear = node("player.set_value", 40 + 2 * COL, y, name="Bereit", value=0)
data(each, "player", clear, "player")
flow(each, clear, "loop")
timer = flow(each, node("flow.start_timer", 40 + 2 * COL, y + ROW, name="Bereit", seconds=1, repeat=1), "done")
flow(timer, node("flow.trigger", 40 + 3 * COL, y + ROW, name="Bereit prüfen"))
y += 3 * ROW

section("A player presses the action \"Bereit\" of the character: ready, or no longer")
pressed = node("event.player_action", 40, y, name="Bereit")
allowed = node("flow.branch", 40 + COL, y)
data(voting, "result", allowed, "condition")
flow(pressed, allowed)
before = node("player.value", 40 + COL, y + ROW, name="Bereit")
data(pressed, "player", before, "player")
flipped = node("math.sub", 40 + 2 * COL, y + ROW, a=1)
data(before, "value", flipped, "b")
flip = node("player.set_value", 40 + 2 * COL, y, name="Bereit")
data(pressed, "player", flip, "player")
data(flipped, "result", flip, "value")
flow(allowed, flip, "true")
flow(flip, node("flow.trigger", 40 + 3 * COL, y, name="Bereit prüfen"))
y += 3 * ROW

section("Who is ready? The screen rune shows the count; all of them: the custom event \"Alle bereit\" (the attack begins)")
check = node("event.custom", 40, y, name="Bereit prüfen")
zero = node("variable.set", 40 + COL, y, variable="Zahl", value=0)
each = node("flow.for_each_player", 40 + 2 * COL, y)
chain(check, zero, each)
own = node("player.value", 40 + 2 * COL, y + ROW, name="Bereit")
data(each, "player", own, "player")
add = node("variable.change", 40 + 3 * COL, y, variable="Zahl")
data(own, "value", add, "by")
flow(each, add, "loop")
count = node("variable.get", 40 + 3 * COL, y + 2 * ROW, variable="Zahl")
everyone, bots = node("player.count", 40 + 2 * COL, y + 3 * ROW), node("match.bots", 40 + 2 * COL, y + 4 * ROW)
players = node("math.sub", 40 + 3 * COL, y + 3 * ROW)   # (computer players do not vote)
data(everyone, "count", players, "a")
data(bots, "count", players, "b")
show = node("variable.set", 40 + 4 * COL, y + ROW, variable="Bereite")
data(count, "value", show, "value")
flow(each, show, "done")
show_players = node("variable.set", 40 + 5 * COL, y + ROW, variable="Spieler")
data(players, "result", show_players, "value")
flow(show, show_players)
enough = node("compare.greater_equal", 40 + 4 * COL, y + 2 * ROW)
data(count, "value", enough, "a")
data(players, "result", enough, "b")
anyone = node("compare.greater", 40 + 4 * COL, y + 3 * ROW, b=0)
data(players, "result", anyone, "a")
both = node("compare.and", 40 + 5 * COL, y + 2 * ROW)
data(enough, "result", both, "a")
data(anyone, "result", both, "b")
now = node("compare.and", 40 + 6 * COL, y + 2 * ROW)   # ... and only while the vote runs
data(both, "result", now, "a")
data(voting, "result", now, "b")
decide = node("flow.branch", 40 + 6 * COL, y + ROW)
data(now, "result", decide, "condition")
flow(show_players, decide)
flow(decide, node("flow.trigger", 40 + 7 * COL, y + ROW, name="Alle bereit"), "true")
y += 5 * ROW

section("Once per second while the vote runs, and when a player joins")
tick = node("event.timer", 40, y, name="Bereit")
flow(tick, node("flow.trigger", 40 + COL, y, name="Bereit prüfen"))
joined = node("event.player_joined", 40, y + ROW)
during = node("flow.branch", 40 + COL, y + ROW)
data(voting, "result", during, "condition")
flow(joined, during)
flow(during, node("flow.start_timer", 40 + 2 * COL, y + ROW, name="Bereit", seconds=1, repeat=1), "true")
y += 3 * ROW

# The nexus is no part of the engine: a structure (a thing with health) of the template "Nexus" of this project
section("The nexus: placed at the start place unless the map brought one (\"New match begins\" triggers this)")
set_up = node("event.custom", 40, y, name="Nexus aufstellen")
there = node("structure.health", 40, y + ROW, name="Nexus")
exists = node("flow.branch", 40 + COL, y)
data(there, "exists", exists, "condition")
flow(set_up, exists)
start = node("match.start_place", 40 + COL, y + ROW)
place = node("structure.place", 40 + 2 * COL, y, template="Nexus", name="Nexus")
data(start, "place", place, "place")
flow(exists, place, "false")
health = node("structure.health", 40 + 2 * COL, y + ROW, name="Nexus")
show = node("variable.set", 40 + 3 * COL, y, variable="Nexus")
data(health, "health", show, "value")
flow(exists, show, "true")
flow(place, show)
chain(show, node("variable.set", 40 + 4 * COL, y, variable="Versetzt", value=0),
      node("variable.set", 40 + 5 * COL, y, variable="Gewarnt", value=0))
y += 3 * ROW

section("Every enemy that appears gets the order to attack the nexus (guards of the map keep their spot)")
appears = node("event.enemy_spawned", 40, y)
guard = node("flow.branch", 40 + COL, y)
data(appears, "guard", guard, "condition")
flow(appears, guard)
order = node("enemy.attack_structure", 40 + 2 * COL, y, name="Nexus")
data(appears, "enemy", order, "enemy")
flow(guard, order, "false")
y += 2 * ROW

section("The nexus is hit: its health for the screen rune; badly damaged: a warning, once per match")
hit = node("event.structure_hit", 40, y, name="Nexus")
show = node("variable.set", 40 + COL, y, variable="Nexus")
data(hit, "health", show, "value")
flow(hit, show)
low = node("compare.less_equal", 40 + COL, y + ROW, b=30)
data(hit, "health", low, "a")
unwarned = node("compare.equal", 40 + COL, y + 2 * ROW, b=0)
data(node("variable.get", 40, y + 2 * ROW, variable="Gewarnt"), "value", unwarned, "a")
both = node("compare.and", 40 + 2 * COL, y + ROW)
data(low, "result", both, "a")
data(unwarned, "result", both, "b")
warn = node("flow.branch", 40 + 2 * COL, y)
data(both, "result", warn, "condition")
flow(show, warn)
say = node("match.announce", 40 + 3 * COL, y, text="Der Nexus ist schwer beschädigt!")
flow(warn, say, "true")
flow(say, node("variable.set", 40 + 4 * COL, y, variable="Gewarnt", value=1))
y += 4 * ROW

section("The nexus falls: the screen rune shows 0 (the rule above by hand ends the match)")
fallen = node("event.structure_destroyed", 40, y, name="Nexus")
flow(fallen, node("variable.set", 40 + COL, y, variable="Nexus", value=0))
y += 2 * ROW

section("A player joins: the health of the nexus for the screen rune as it is now (a match from a save state, the server API)")
joined = node("event.player_joined", 40, y)
refresh = node("variable.set", 40 + COL, y, variable="Nexus")
data(node("structure.health", 40, y + ROW, name="Nexus"), "health", refresh, "value")
flow(joined, refresh)
y += 3 * ROW

section("A player presses the action \"Nexus versetzen\": 3 m in front of them - only before the first round, once")
pressed = node("event.player_action", 40, y, name="Nexus versetzen")
in_setup = node("compare.equal", 40 + COL, y + ROW, b=0)
data(node("variable.get", 40, y + ROW, variable="Phase"), "value", in_setup, "a")
unmoved = node("compare.equal", 40 + COL, y + 2 * ROW, b=0)
data(node("variable.get", 40, y + 2 * ROW, variable="Versetzt"), "value", unmoved, "a")
may = node("compare.and", 40 + 2 * COL, y + ROW)
data(in_setup, "result", may, "a")
data(unmoved, "result", may, "b")
allowed = node("flow.branch", 40 + COL, y)
data(may, "result", allowed, "condition")
flow(pressed, allowed)
stands = node("player.place", 40 + 2 * COL, y + 2 * ROW)
data(pressed, "player", stands, "player")
looks = node("player.view", 40 + 2 * COL, y + 3 * ROW)
data(pressed, "player", looks, "player")
spot = node("place.offset", 40 + 3 * COL, y + 2 * ROW, distance=3)
data(stands, "place", spot, "place")
data(looks, "yaw", spot, "direction")
move = node("structure.place", 40 + 3 * COL, y, template="Nexus", name="Nexus")
data(spot, "place", move, "place")
flow(allowed, move, "true")
worked = node("flow.branch", 40 + 4 * COL, y)
data(move, "placed", worked, "condition")
flow(move, worked)
fixed = node("variable.set", 40 + 5 * COL, y, variable="Versetzt", value=1)
flow(worked, fixed, "true")
begin_here = node("match.set_start", 40 + 6 * COL, y)   # (who has no bed starts around the nexus)
data(spot, "place", begin_here, "place")
told = node("match.announce_player", 40 + 7 * COL, y, text="{name} hat den Nexus versetzt - sein Platz steht jetzt fest.")
data(pressed, "player", told, "player")
chain(fixed, begin_here, told)
refused = node("match.announce_player", 40 + 5 * COL, y + ROW, text="{name}: Hier kann der Nexus nicht stehen.")
data(pressed, "player", refused, "player")
flow(worked, refused, "false")
y += 5 * ROW

# The bed is no part of the engine either: a structure of the template "Bett" - one per player, its owner starts at it
# and can lie in it (all of that says the template). The build mode offers it like the walls; this key is the short way
section("A player presses the action \"Bett\": their bed in front of them (they have one already: it moves there)")
pressed = node("event.player_action", 40, y, name="Bett")
bed = node("player.place_structure", 40 + COL, y, template="Bett")
data(pressed, "player", bed, "player")
flow(pressed, bed)
worked = node("flow.branch", 40 + 2 * COL, y)
data(bed, "placed", worked, "condition")
flow(bed, worked)
refused = node("match.announce_player", 40 + 3 * COL, y, text="{name}: Hier kann kein Bett stehen.")
data(pressed, "player", refused, "player")
flow(worked, refused, "false")
y += 2 * ROW

section("Whether a player has a bed, for the screen rune (their value \"Bett\"): when one is placed or torn down, when they join")
for row, (event, values) in enumerate([("event.structure_built", {"template": "Bett"}),
                                       ("event.structure_torn_down", {"template": "Bett"}),
                                       ("event.player_joined", {})]):
    happened = node(event, 40, y + 2 * row * ROW, **values)
    beds = node("player.structure_count", 40, y + (2 * row + 1) * ROW, template="Bett")
    data(happened, "player", beds, "player")
    remember = node("player.set_value", 40 + COL, y + 2 * row * ROW, name="Bett")
    data(happened, "player", remember, "player")
    data(beds, "count", remember, "value")
    flow(happened, remember)

section("Debug: the buttons \"debug\" of the debug page of the menu (Menu.rune, page 4) - 1 the phase is over now, "
        "2 all enemies gone, 3 a new match, 4 50 of every resource for the one who pressed")
pressed = node("event.button_pressed", 40, y, name="debug")
do = [node("match.end_phase", 40 + 3 * COL, y), node("enemy.remove_all", 40 + 3 * COL, y + ROW),
      node("match.restart", 40 + 3 * COL, y + 2 * ROW)]
gifts = [node("player.give", 40 + (3 + k) * COL, y + 3 * ROW, item=item, count=50)
         for k, item in enumerate(["Holz", "Stein", "Eisenerz", "Gold"])]
for gift in gifts:
    data(pressed, "player", gift, "player")
chain(*gifts)
do.append(gifts[0])
starts = []
for number, first in enumerate(do, 1):
    which = node("compare.equal", 40 + COL, y + (number - 1) * ROW + 40, b=number)
    data(pressed, "number", which, "a")
    branch = node("flow.branch", 40 + 2 * COL, y + (number - 1) * ROW)
    data(which, "result", branch, "condition")
    flow(branch, first, "true")
    starts.append(branch)
sequence = node("flow.sequence", 40 + COL, y - ROW)
flow(pressed, sequence)
flow(sequence, starts[0], "then1")
flow(sequence, starts[1], "then2")
more = node("flow.sequence", 40 + COL, y + 4 * ROW)
flow(sequence, more, "then3")
flow(more, starts[2], "then1")
flow(more, starts[3], "then2")
y += 5 * ROW

with open(path, "w", encoding="utf-8", newline="\n") as f:
    f.write(head + MARK + "\n" + "\n".join(lines).lstrip("\n") + "\n")
print(f"{path}: nodes {first}..{next_node[0] - 1} written")
lines.clear()

# ---------------------------------------------------------------------------------------------------------------------
# Hud: the box at the top (round, phase, clock, vote, nexus), victory and defeat in the middle
# ---------------------------------------------------------------------------------------------------------------------
next_node[0] = 1
TEXT, DIM, GOLD, OK, BAD = "#E8E0D0", "#A8A090", "#F2D8A0", "#9CD88C", "#F0A090"
TOP, WIDTH = 8, 300   # the box: units from the top, and its width (centered)


def value(x, y, name):
    return node("screen.value", x, y, name=name)


def draw(x, y, words, py, size, color, first=None, second=None, anchor=8):
    n = node("screen.text", x, y, text=words, x=0, y=py, anchor=anchor, size=size, color=color)
    if first:
        data(first[0], first[1], n, "number")
    if second:
        data(second[0], second[1], n, "number2")
    return n


def when(x, y, condition, pin="result"):
    n = node("flow.branch", x, y)
    data(condition, pin, n, "condition")
    return n


section("Every picture: the ground of the box, then its rows")
frame("Jedes Bild: Kasten oben in der Mitte", 20, 20, 5 * COL, 3 * ROW, 4)
frame_event = node("screen.frame", 40, 60)
phase = value(40, 60 + ROW, "Phase")
round_now, rounds = value(40, 60 + 2 * ROW, "Runde"), value(40, 60 + 3 * ROW, "Runden")
match = node("screen.match", 40, 60 + 4 * ROW)
nexus = value(40, 60 + 5 * ROW, "Nexus")
ground = node("screen.box", 40 + COL, 60, x=0, y=TOP, width=WIDTH, height=104, anchor=8, color="#000000", opacity=0.5)
flow(frame_event, ground)
parts = node("flow.sequence", 40 + 2 * COL, 60)
flow(ground, parts)
more = node("flow.sequence", 40 + 3 * COL, 60)   # (a sequence has three outputs: the third leads on)
flow(parts, more, "then3")

section("Row 1: the round - or the end of the match")
y = 60 + 7 * ROW
frame("Zeile 1: Runde, am Ende Sieg oder Niederlage", 20, y - 40, 7 * COL, 4 * ROW, 1)
running = node("compare.less_equal", 40, y, b=2)
data(phase, "value", running, "a")
is_running = when(40 + COL, y, running)
flow(parts, is_running, "then1")
flow(is_running, draw(40 + 2 * COL, y, "Runde {} von {}", TOP + 6, 1.25, TEXT, (round_now, "value"), (rounds, "value")), "true")
won = node("compare.equal", 40 + 2 * COL, y + ROW, b=3)
data(phase, "value", won, "a")
is_won = when(40 + 3 * COL, y + ROW, won)
flow(is_running, is_won, "false")
title = draw(40 + 4 * COL, y + ROW, "Gewonnen", TOP + 6, 1.25, OK)
flow(is_won, title, "true")
info = flow(title, draw(40 + 5 * COL, y + ROW, "Alle {} Runden überstanden", TOP + 30, 1.0, OK, (rounds, "value")))
flow(info, draw(40 + 6 * COL, y + ROW, "Sieg!", -150, 3.0, "#F2E2A8", anchor=5))
title = draw(40 + 4 * COL, y + 2 * ROW, "Verloren", TOP + 6, 1.25, BAD)
flow(is_won, title, "false")
info = flow(title, draw(40 + 5 * COL, y + 2 * ROW, "Der Nexus fiel in Runde {}", TOP + 30, 1.0, BAD, (round_now, "value")))
flow(info, draw(40 + 6 * COL, y + 2 * ROW, "Der Nexus ist gefallen", -150, 3.0, "#F0B0A0", anchor=5))

section("Row 2: the phase - who is ready, or how many enemies are left")
y += 5 * ROW
frame("Zeile 2: Phase, Abstimmung oder Gegner", 20, y - 40, 7 * COL, 4 * ROW, 2)
ready, voters = value(40, y + ROW, "Bereite"), value(40, y + 2 * ROW, "Spieler")
for number, words in enumerate(["Aufbau · bereit: {} von {}", "Vorbereitung · bereit: {} von {}"]):
    here = node("compare.equal", 40 + COL, y + number * ROW, b=number)
    data(phase, "value", here, "a")
    branch = when(40 + 2 * COL, y + number * ROW, here)
    flow(parts if number == 0 else previous, branch, "then2" if number == 0 else "false")
    flow(branch, draw(40 + 3 * COL, y + number * ROW, words, TOP + 30, 1.0, TEXT, (ready, "value"), (voters, "value")), "true")
    previous = branch
attack = node("compare.equal", 40 + COL, y + 2 * ROW, b=2)
data(phase, "value", attack, "a")
is_attack = when(40 + 2 * COL, y + 2 * ROW, attack)
flow(previous, is_attack, "false")
flow(is_attack, draw(40 + 3 * COL, y + 2 * ROW, "Angriff · {} Gegner übrig", TOP + 30, 1.0, GOLD, (match, "enemies")), "true")

section("Row 3: the key of the vote and the clock of the phase")
y += 5 * ROW
frame("Zeile 3: Taste der Abstimmung, Uhr der Phase", 20, y - 40, 8 * COL, 5 * ROW, 3)
voting = node("compare.less_equal", 40, y, b=1)
data(phase, "value", voting, "a")
is_voting = when(40 + COL, y, voting)
flow(more, is_voting, "then1")
mine = value(40 + COL, y + ROW, "Bereit")
am_ready = node("compare.greater", 40 + 2 * COL, y + ROW, b=0)
data(mine, "value", am_ready, "a")
timed = node("compare.greater_equal", 40 + 2 * COL, y + 2 * ROW, b=0)
data(match, "seconds", timed, "a")
is_ready = when(40 + 2 * COL, y, am_ready)
flow(is_voting, is_ready, "true")
for row, (out, color, plain, clocked) in enumerate([
        ("true", OK, "Du bist bereit · {key Bereit}: doch nicht", "{m:ss} · Du bist bereit · {key Bereit}: doch nicht"),
        ("false", DIM, "{key Bereit}: bereit für die Runde", "{m:ss} · {key Bereit}: bereit für die Runde")]):
    clock = when(40 + 3 * COL, y + row * ROW, timed)
    flow(is_ready, clock, out)
    flow(clock, draw(40 + 4 * COL, y + row * ROW, clocked, TOP + 50, 0.9, color, (match, "seconds")), "true")
    flow(clock, draw(40 + 5 * COL, y + row * ROW, plain, TOP + 50, 0.9, color), "false")
# (attack: only the clock; after the match nothing)
during = when(40 + 2 * COL, y + 3 * ROW, attack)
flow(is_voting, during, "false")
clock = when(40 + 3 * COL, y + 3 * ROW, timed)
flow(during, clock, "true")
flow(clock, draw(40 + 4 * COL, y + 3 * ROW, "noch {m:ss}", TOP + 50, 0.9, GOLD, (match, "seconds")), "true")

section("The nexus: its bar in the color of the crystal (badly damaged: red) and the number")
y += 6 * ROW
frame("Nexus: Balken und Zahl", 20, y - 40, 6 * COL, 3 * ROW, 5)
share = node("math.div", 40, y + ROW, b=100)
data(nexus, "value", share, "a")
healthy = node("compare.greater", 40 + COL, y + ROW, b=0.35)
data(share, "result", healthy, "a")
is_healthy = when(40 + 2 * COL, y, healthy)
flow(more, is_healthy, "then2")
for out, color, row in [("true", "#6FD3FF", 0), ("false", "#FF7A4A", 1)]:
    bar = node("screen.bar", 40 + 3 * COL, y + row * ROW, x=0, y=TOP + 72, width=WIDTH - 24, height=8, anchor=8, color=color)
    data(share, "result", bar, "share")
    flow(is_healthy, bar, out)
    flow(bar, draw(40 + 4 * COL, y + row * ROW, "Nexus {} / 100", TOP + 84, 0.9, DIM, (nexus, "value")))

section("Below the box: what there is to do - the key for the nexus, the key for the bed")
y += 4 * ROW
frame("Unter dem Kasten: Tasten für Nexus und Bett", 20, y - 40, 7 * COL, 7 * ROW, 6)
hints = node("flow.sequence", 40 + COL, y - 30)   # (first the nexus, then the bed)
flow(more, hints, "then3")
at_setup = node("compare.equal", 40, y + ROW, b=0)
data(phase, "value", at_setup, "a")
unmoved = node("compare.equal", 40, y + 2 * ROW, b=0)
data(value(40, y + 3 * ROW, "Versetzt"), "value", unmoved, "a")
movable = node("compare.and", 40 + COL, y + ROW)
data(at_setup, "result", movable, "a")
data(unmoved, "result", movable, "b")
is_movable = when(40 + 2 * COL, y, movable)
flow(hints, is_movable, "then1")
below = node("screen.box", 40 + 3 * COL, y, x=0, y=TOP + 108, width=WIDTH, height=24, anchor=8, color="#000000", opacity=0.5)
flow(is_movable, below, "true")
flow(below, draw(40 + 4 * COL, y, "{key Nexus versetzen}: Nexus hierher versetzen (nur einmal)", TOP + 113, 0.9, DIM))
# While the players prepare and the own player has no bed yet: the key for it (one row lower while the row of the
# nexus stands)
y += 4 * ROW
no_bed = node("compare.equal", 40, y, b=0)
data(value(40, y + ROW, "Bett"), "value", no_bed, "a")
wanted = node("compare.and", 40 + COL, y)
data(no_bed, "result", wanted, "a")
data(voting, "result", wanted, "b")
is_wanted = when(40 + 2 * COL, y, wanted)
flow(hints, is_wanted, "then2")
lower = when(40 + 3 * COL, y, movable)
flow(is_wanted, lower, "true")
for out, top, row in [("true", TOP + 134, 0), ("false", TOP + 108, 1)]:
    below = node("screen.box", 40 + 4 * COL, y + row * ROW, x=0, y=top, width=WIDTH, height=24, anchor=8, color="#000000",
                 opacity=0.5)
    flow(lower, below, out)
    flow(below, draw(40 + 5 * COL, y + row * ROW, "{key Bett}: Bett aufstellen (dort wachst du auf)", top + 5, 0.9, DIM))

out = os.path.join(RUNES, "Hud.rune")
with open(out, "w", encoding="utf-8", newline="\n") as f:
    f.write("# best3dgame rune (screen; edit it in the editor: asset browser, tab Runes)\n"
            "# Written by tools/defense_rules.py. In addition to the built-in HUD (health, bag, minimap): the box at the top\n"
            "# with round, phase, clock, the vote and the health of the nexus; victory and defeat large in the middle. What it\n"
            "# shows it reads from the variables the rune GameMode shows \"for a screen rune\" (Phase, Runde, Runden, Bereite,\n"
            "# Spieler, Nexus, Versetzt) and from the own values \"Bereit\" and \"Bett\". The menu of the project (Esc) is the\n"
            "# rune \"Menu\" (tools/menu_rules.py), which this one uses; the built-in HUD stays (the rune \"Hud\" of the package\n"
            "# \"Standard\" shows all its parts).\n"
            "rune 2 screen\nuse \"Menu\"\nuse \"@Standard/Hud\"\n" + "\n".join(comments) + "\n" + "\n".join(lines) + "\n")
print(f"{out}: {next_node[0] - 1} nodes, {len(comments)} comments")
