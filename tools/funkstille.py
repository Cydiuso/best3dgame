#!/usr/bin/env python3
"""Writes the built-in example "Funkstille": a survival game in the rain - an abandoned village in the valley from the
seed, infected that roam it, a dead radio tower on the ridge.

The story (the content of the project, German like the other examples): the radio has been silent for 41 days. The
transmitter on the ridge needs power - three batteries still lie in the village (in the store, in the greenhouse, in
the barn). Whoever finds all three gives the breaker box at the tower power; then the transmitter needs 90 seconds,
and the infected come for the noise. Shots cost bullets of the magazine (R reloads from the reserve), boxes of
ammunition lie about. Everything is made of what the editor makes: shapes, templates, runes - nothing of it is C++.

    python tools/funkstille.py [--image PICTURE [--hide X,Y,W,H ...]]
        PICTURE: the title screen (cut to 1280 x 720, JPG; needs ImageMagick), --hide blurs a region of it away (a
        HUD painted into the picture); without --image the image already there stays. The one built in:
        --image 01-Radio-Ridge.png --hide 1060,600,180,95 --hide 120,338,270,40

Writes assets/projects/funkstille (project.txt, templates.txt, runes, images) and assets/scenes/funkstille. Its menu
and title screen are written by tools/menu_rules.py like those of the other examples. Rebuild afterwards (everything
is embedded).
"""
import argparse
import os
import shutil
import subprocess
import sys

from plant_templates import ALL, write_details, write_plants

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
PROJECT = os.path.join(ROOT, "assets", "projects", "funkstille")
SCENE = os.path.join(ROOT, "assets", "scenes", "funkstille")

MAGAZINE = 9        # bullets in a full magazine of the pistol
RESERVE = 18        # bullets in reserve at the start
AMMO_BOX = 12       # bullets in a box of ammunition
SEND_SECONDS = 90   # how long the transmitter needs once it has power
COL, ROW = 270, 130 # units between two nodes on the canvas of the editor
BATTERIES = ("Batterie im Laden", "Batterie im Gewächshaus", "Batterie in der Scheune")  # objects of the map


def text(value):
    return '"' + str(value).replace('\\', '\\\\').replace('"', '\\"') + '"'


class Rune:
    """A rune being written: nodes with values, flows and data wires, as the editor saves them."""

    def __init__(self, head):
        self.head, self.lines, self.variables, self.comments, self.next = head, [], [], [], 1

    def node(self, what, at_x, at_y, param=None, /, **values):
        i = self.next
        self.next += 1
        self.lines.append(f"node {i} {what} {at_x} {at_y}" + (f" {text(param)}" if param else ""))
        for pin, value in values.items():
            self.lines.append(f"value {i} {text(pin)} {text(value) if isinstance(value, str) else value}")
        return i

    def flow(self, a, b, out="out"):
        self.lines.append(f"flow {a} {text(out)} {b}")
        return b

    def chain(self, first, *rest):
        """first -> rest[0] -> rest[1] ... along "out"; a step given as (node, pin) leaves that node by the pin
        (a branch: (node, "true")). Returns the last."""
        last = first
        for step in rest:
            node, out = step if isinstance(step, tuple) else (step, "out")
            last_node, last_out = last if isinstance(last, tuple) else (last, "out")
            self.flow(last_node, node, last_out)
            last = step
        return last

    def data(self, a, out, b, pin):
        self.lines.append(f"data {a} {text(out)} {b} {text(pin)}")

    def comment(self, title, x, y, w, h, color=2):
        self.comments.append(f"comment {len(self.comments) + 1} {x} {y} {w} {h} {color} {text(title)}")

    def write(self, path):
        out = os.path.join(PROJECT, "runes", path + ".rune")
        os.makedirs(os.path.dirname(out), exist_ok=True)
        with open(out, "w", encoding="utf-8", newline="\n") as f:
            f.write(self.head + "\n".join(self.variables + self.comments + self.lines) + "\n")
        print(f"{out}: {self.next - 1} nodes")


HEAD = "# best3dgame rune: a graph of visual logic (edit it in the editor: double click in the asset browser, tab Runes)\n"


# ======================================================================================================================
# The rules of a match (server)
# ======================================================================================================================
def game_mode():
    r = Rune(HEAD + "# Written by tools/funkstille.py. The rules of \"Funkstille\": the weather, the ammunition of the players, the\n"
             "# batteries, the breaker box at the tower and the 90 seconds the transmitter needs\n"
             "rune 1\n")
    r.variables += ['variable "Batterien" number 0 show=screen', 'variable "Nehmen" number 0']
    y = 40

    # --- A new match: the phase, the guards, the spawn point at the edge of the forest (where the waves come from),
    # evening, rain and mist; every player gets a full magazine ---
    r.comment("Neue Partie: Phase, Wachen, Dorf am Waldrand, Abend im Regen, volle Magazine", 20, y - 30, 12 * COL,
              2 * ROW + 40)
    start = r.node("event.match_start", 40, y)
    each = r.node("flow.for_each_player", 40 + 9 * COL, y)
    r.chain(start, r.node("match.set_phase", 40 + COL, y, phase="Suche"), r.node("enemy.reset_guards", 40 + 2 * COL, y),
            r.node("enemy.place_spawn", 40 + 2 * COL, y + ROW, index=1),
            r.node("world.set_time", 40 + 3 * COL, y, hours=17.5), r.node("world.set_clouds", 40 + 4 * COL, y, cover=0.95),
            r.node("world.set_rain", 40 + 5 * COL, y, amount=0.55), r.node("world.set_mist", 40 + 6 * COL, y, amount=0.3),
            r.node("match.announce", 40 + 7 * COL, y,
                   text="Seit 41 Tagen Funkstille. Der Sender auf dem Kamm braucht Strom: drei Batterien liegen noch im Dorf."),
            each)

    def full_magazine(source, out, x, at_y, pin_source, pin):
        magazine = r.node("player.set_value", x, at_y, name="Magazin", value=MAGAZINE)
        reserve = r.node("player.set_value", x + COL, at_y, name="Reserve", value=RESERVE)
        r.data(pin_source, pin, magazine, "player")
        r.data(pin_source, pin, reserve, "player")
        r.flow(source, magazine, out)
        r.flow(magazine, reserve)
    full_magazine(each, "loop", 40 + 10 * COL, y, each, "player")
    y += ROW
    joined = r.node("event.player_joined", 40, y)
    full_magazine(joined, "out", 40 + COL, y, joined, "player")

    # --- Shoot (left click): only with the pistol in the hand and a bullet in the magazine; an empty one clicks ---
    y += 2 * ROW
    r.comment("Schießen: nur mit der Pistole in der Hand und Patronen im Magazin - sonst klickt es leer", 20, y - 30,
              8 * COL, 3 * ROW + 40)
    shot = r.node("event.player_action", 40, y, name="Schießen")
    holds = r.node("player.holds", 40, y + ROW, item="Pistole")
    r.data(shot, "player", holds, "player")
    magazine = r.node("player.value", 40, y + 2 * ROW, name="Magazin")
    r.data(shot, "player", magazine, "player")
    loaded = r.node("compare.greater", 40 + COL, y + 2 * ROW, b=0)
    r.data(magazine, "value", loaded, "a")
    both = r.node("compare.and", 40 + 2 * COL, y + ROW)
    r.data(holds, "result", both, "a")
    r.data(loaded, "result", both, "b")
    can = r.node("flow.branch", 40 + COL, y)
    r.data(both, "result", can, "condition")
    r.flow(shot, can)
    fire = r.node("player.shoot", 40 + 2 * COL, y, name="kugel", speed=90, damage=30, range=70)
    spend = r.node("player.change_value", 40 + 3 * COL, y, name="Magazin", amount=-1)
    bang = r.node("sound.play", 40 + 4 * COL, y, sound="strike_stone", loudness=1)
    for n in (fire, spend, bang):
        r.data(shot, "player", n, "player")
    r.chain((can, "true"), fire, spend, bang)
    empty = r.node("flow.branch", 40 + 3 * COL, y + ROW)
    r.data(holds, "result", empty, "condition")
    r.flow(can, empty, "false")
    click = r.node("sound.play", 40 + 4 * COL, y + ROW, sound="ui_click", loudness=0.8)
    r.data(shot, "player", click, "player")
    r.flow(empty, click, "true")

    # --- Reload (R): as many as fit into the magazine and the reserve has (remembered first: the values change) ---
    y += 3 * ROW + 40
    r.comment("Nachladen: so viele, wie ins Magazin passen und die Reserve hat", 20, y - 30, 8 * COL, 3 * ROW + 40)
    reload = r.node("event.player_action", 40, y, name="Nachladen")
    magazine = r.node("player.value", 40, y + ROW, name="Magazin")
    reserve = r.node("player.value", 40, y + 2 * ROW, name="Reserve")
    r.data(reload, "player", magazine, "player")
    r.data(reload, "player", reserve, "player")
    room = r.node("math.sub", 40 + COL, y + ROW, a=MAGAZINE)
    r.data(magazine, "value", room, "b")
    take = r.node("math.min", 40 + 2 * COL, y + ROW)
    r.data(room, "result", take, "a")
    r.data(reserve, "value", take, "b")
    remember = r.node("variable.set", 40 + COL, y, "Nehmen")
    r.data(take, "result", remember, "value")
    taken = r.node("variable.get", 40 + 3 * COL, y + 2 * ROW, "Nehmen")
    some = r.node("compare.greater", 40 + 4 * COL, y + 2 * ROW, b=0)
    r.data(taken, "value", some, "a")
    holds = r.node("player.holds", 40 + 3 * COL, y + ROW, item="Pistole")
    r.data(reload, "player", holds, "player")
    ok = r.node("compare.and", 40 + 4 * COL, y + ROW)
    r.data(holds, "result", ok, "a")
    r.data(some, "result", ok, "b")
    go = r.node("flow.branch", 40 + 2 * COL, y)
    r.data(ok, "result", go, "condition")
    into = r.node("player.change_value", 40 + 3 * COL, y, name="Magazin")
    r.data(taken, "value", into, "amount")
    out_of = r.node("math.sub", 40 + 5 * COL, y + ROW, a=0)
    r.data(taken, "value", out_of, "b")
    off = r.node("player.change_value", 40 + 4 * COL, y, name="Reserve")
    r.data(out_of, "result", off, "amount")
    snap = r.node("sound.play", 40 + 5 * COL, y, sound="ui_click", loudness=1)
    for n in (into, off, snap):
        r.data(reload, "player", n, "player")
    r.chain(reload, remember, (go, "true"), into, off, snap)

    # --- The three batteries: who uses one takes it (it is gone), then they are counted ---
    for name in BATTERIES:
        y += ROW + 40 if name != BATTERIES[0] else 3 * ROW + 40
        r.comment(f"{name}: genommen ist sie weg, dann wird gezählt", 20, y - 30, 6 * COL, ROW + 40)
        used = r.node("event.object_used", 40, y, object=name)
        there = r.node("object.position", 40 + COL, y + ROW // 2, object=name)
        still = r.node("flow.branch", 40 + COL, y)
        r.data(there, "visible", still, "condition")
        told = r.node("match.announce_player", 40 + 3 * COL, y, text="{name} hat eine Batterie gefunden.")
        snap = r.node("sound.play", 40 + 4 * COL, y, sound="ui_click", loudness=1)
        r.data(used, "player", told, "player")
        r.data(used, "player", snap, "player")
        r.chain(used, (still, "true"), r.node("object.show", 40 + 2 * COL, y, object=name, visible=0), told, snap,
                r.node("flow.trigger", 40 + 5 * COL, y, name="Batterie"))

    # --- Counted: say how many there are; with three to the tower ---
    y += ROW + 60
    r.comment("Batterie gefunden: zählen, und bei dreien zum Turm schicken", 20, y - 30, 6 * COL, 2 * ROW + 40)
    found = r.node("event.custom", 40, y, name="Batterie")
    count = r.node("variable.change", 40 + COL, y, "Batterien", by=1)
    now = r.node("variable.get", 40 + COL, y + ROW, "Batterien")
    say = r.node("match.announce", 40 + 2 * COL, y, text="Batterien: {} von 3")
    r.data(now, "value", say, "number")
    enough = r.node("compare.greater_equal", 40 + 2 * COL, y + ROW, b=3)
    r.data(now, "value", enough, "a")
    all_three = r.node("flow.branch", 40 + 3 * COL, y)
    r.data(enough, "result", all_three, "condition")
    r.chain(found, count, say, (all_three, "true"),
            r.node("match.announce", 40 + 4 * COL, y, text="Alle drei Batterien beisammen. Zum Funkturm auf dem Kamm!"))

    # --- The breaker box at the tower: with three batteries the transmitter starts, otherwise it says what is missing ---
    y += 2 * ROW + 40
    r.comment("Sicherungskasten: mit drei Batterien läuft der Sender an - die Befallenen kommen", 20, y - 30, 10 * COL,
              3 * ROW + 40)
    used = r.node("event.object_used", 40, y, object="Sicherungskasten")
    phase = r.node("match.phase", 40, y + ROW)
    searching = r.node("match.phase_is", 40 + COL, y + ROW, **{"is": "Suche"})
    r.data(phase, "phase", searching, "phase")
    still = r.node("flow.branch", 40 + COL, y)
    r.data(searching, "result", still, "condition")
    have = r.node("variable.get", 40 + 2 * COL, y + 2 * ROW, "Batterien")
    ready = r.node("compare.greater_equal", 40 + 3 * COL, y + 2 * ROW, b=3)
    r.data(have, "value", ready, "a")
    power = r.node("flow.branch", 40 + 2 * COL, y)
    r.data(ready, "result", power, "condition")
    r.chain(used, (still, "true"), power)
    noise = r.node("sound.play_at", 40 + 8 * COL, y, sound="tree_creak", loudness=1)  # (at the box: who used it)
    at_box = r.node("player.place", 40 + 7 * COL, y + ROW)
    r.data(used, "player", at_box, "player")
    r.data(at_box, "place", noise, "place")
    r.chain((power, "true"), r.node("match.set_phase", 40 + 3 * COL, y, phase="Funkspruch", duration=SEND_SECONDS),
            r.node("match.announce", 40 + 4 * COL, y,
                   text=f"Strom! Der Sender läuft an - haltet die Befallenen {SEND_SECONDS} Sekunden vom Turm fern."),
            r.node("enemy.start_wave", 40 + 5 * COL, y, template="Befallener", count=8, spacing=2),
            r.node("flow.start_timer", 40 + 6 * COL, y, name="Welle", seconds=25, repeat=1),
            r.node("world.set_rain", 40 + 7 * COL, y, amount=0.9), noise)
    missing = r.node("math.sub", 40 + 3 * COL, y + ROW, a=3)
    r.data(have, "value", missing, "b")
    dead = r.node("match.announce_player", 40 + 3 * COL, y + 3 * ROW // 2,
                  text="{name}: Der Kasten ist tot - es fehlen noch {} Batterien.")
    r.data(used, "player", dead, "player")
    r.data(missing, "result", dead, "number")
    r.flow(power, dead, "false")

    # --- Every 25 s while it sends: more of them, three fast ones right away at the spawn point ---
    y += 3 * ROW + 40
    r.comment("Solange der Sender läuft: alle 25 s mehr von ihnen, drei schnelle gleich am Waldrand", 20, y - 30, 6 * COL,
              2 * ROW + 40)
    wave = r.node("event.timer", 40, y, name="Welle")
    point = r.node("enemy.place_spawn", 40 + COL, y + ROW, index=1)
    steps = [wave, point, r.node("enemy.start_wave", 40 + COL, y, template="Befallener", count=5, spacing=2)]
    for i in range(3):
        runner = r.node("enemy.spawn", 40 + (2 + i) * COL, y, template="Läufer")
        r.data(point, "place", runner, "place")
        steps.append(runner)
    r.chain(*steps)

    # --- Every enemy of a wave goes for the nearest player ---
    y += ROW + 40
    r.comment("Wer aus dem Wald kommt, sucht sich den nächsten Spieler", 20, y - 30, 5 * COL, 2 * ROW + 40)
    spawned = r.node("event.enemy_spawned", 40, y)
    guard = r.node("flow.branch", 40 + COL, y)
    r.data(spawned, "guard", guard, "condition")
    where = r.node("enemy.place", 40 + COL, y + ROW)
    r.data(spawned, "enemy", where, "enemy")
    nearest = r.node("player.nearest", 40 + 2 * COL, y + ROW, radius=500)
    r.data(where, "place", nearest, "place")
    hunt = r.node("enemy.pursue", 40 + 3 * COL, y)
    r.data(spawned, "enemy", hunt, "enemy")
    r.data(nearest, "player", hunt, "player")
    r.chain(spawned, (guard, "false"), hunt)

    # --- Sent: won; after 40 s it starts again ---
    y += 2 * ROW + 40
    r.comment("Gesendet: gewonnen - nach 40 s beginnt es von vorn", 20, y - 30, 8 * COL, 2 * ROW + 40)
    sent = r.node("event.phase_time_up", 40, y, phase="Funkspruch")
    r.chain(sent, r.node("match.set_phase", 40 + COL, y, phase="Gerettet"),
            r.node("flow.stop_timer", 40 + 2 * COL, y, name="Welle"), r.node("enemy.remove_all", 40 + 3 * COL, y),
            r.node("world.set_rain", 40 + 4 * COL, y, amount=0.15), r.node("world.set_mist", 40 + 5 * COL, y, amount=0.1),
            r.node("match.announce", 40 + 6 * COL, y,
                   text="Funkspruch gesendet. Eine Stimme antwortet: \"Wir hören euch. Haltet durch - wir kommen.\""),
            r.node("flow.start_timer", 40 + 7 * COL, y, name="Neu", seconds=40))
    r.chain(r.node("event.timer", 40, y + ROW, name="Neu"), r.node("match.restart", 40 + COL, y + ROW))

    # --- Caught: back at the start after 4 s ---
    y += 2 * ROW + 40
    r.comment("Erwischt: nach 4 s wieder am Start", 20, y - 30, 3 * COL, ROW + 40)
    caught = r.node("event.player_defeated", 40, y)
    back = r.node("player.back_after", 40 + COL, y, seconds=4)
    tell = r.node("match.announce_player", 40 + 2 * COL, y, text="{name} wurde von den Befallenen erwischt.")
    r.data(caught, "player", back, "player")
    r.data(caught, "player", tell, "player")
    r.chain(caught, back, tell)
    r.write("GameMode")


def object_runes():
    """The runes of the objects of the map: a box of ammunition, the logbook. (The batteries need none: the rules count
    them, and a custom event only reaches the nodes of its own rune.)"""
    r = Rune(HEAD + "# Written by tools/funkstille.py. A box of ammunition: bullets into the reserve of who takes it, back after\n"
             "# two minutes\n"
             "rune 1\n")
    used = r.node("event.object_used", 40, 40)
    there = r.node("object.position", 40 + COL, 40 + ROW)  # (empty object: this one - taken, it cannot be used)
    still = r.node("flow.branch", 40 + COL, 40)
    r.data(there, "visible", still, "condition")
    give = r.node("player.change_value", 40 + 2 * COL, 40, name="Reserve", amount=AMMO_BOX)
    told = r.node("match.announce_player", 40 + 3 * COL, 40, text=f"{{name}} findet Munition (+{AMMO_BOX}).")
    r.data(used, "player", give, "player")
    r.data(used, "player", told, "player")
    r.chain(used, (still, "true"), give, told, r.node("object.show", 40 + 4 * COL, 40, visible=0),
            r.node("flow.start_timer", 40 + 5 * COL, 40, name="zurück", seconds=120))
    r.chain(r.node("event.timer", 40, 200, name="zurück"), r.node("object.show", 40 + COL, 200, visible=1))
    r.write("Objects/Munition")

    r = Rune(HEAD + "# Written by tools/funkstille.py. The logbook on the table: what happened, and where the batteries are\n"
             "rune 1\n")
    used = r.node("event.object_used", 40, 40)
    read = r.node("match.announce_player", 40 + COL, 40,
                  text="{name} liest: \"Tag 41. Seit die Leitung am Turm gerissen ist, schweigt der Sender. Batterien "
                       "gibt es noch im Laden, im Gewächshaus und in der Scheune. Nachts kommen sie näher.\"")
    r.data(used, "player", read, "player")
    r.chain(used, read)
    r.write("Objects/Logbuch")


def character_and_camera():
    with open(os.path.join(PROJECT, "runes", "Überlebender.rune"), "w", encoding="utf-8", newline="\n") as f:
        f.write("# best3dgame rune (character; edit it in the editor: asset browser, tab Runes)\n"
                "# Written by tools/funkstille.py. On foot with stamina for sprinting; the left click shoots, R reloads\n"
                "# (the rules GameMode do it: only with the pistol in the hand)\n"
                "rune 1 character\nmovement free\nfigure race\nspeed 1\njump 1\n"
                "action \"Schießen\" mouse-left - pad-rt\naction \"Nachladen\" r - pad-b\n")
    with open(os.path.join(PROJECT, "runes", "Schulter.rune"), "w", encoding="utf-8", newline="\n") as f:
        f.write("# best3dgame rune (camera; edit it in the editor: asset browser, tab Runes)\n"
                "# Written by tools/funkstille.py. Close behind the right shoulder; indoors it stops before the walls\n"
                "rune 1 camera\nview third\ndistance 2.4\nheight 0.25\nshoulder 0.65\nlead 0\nfov 0\n")


def hud():
    r = Rune("# best3dgame rune (screen; edit it in the editor: asset browser, tab Runes)\n"
             "# Written by tools/funkstille.py. Over the built-in HUD: at the bottom right the pistol with magazine and\n"
             "# reserve (only while it is held), at the top what is to be done. The menu (Esc) is the rune \"Menu\"\n"
             "rune 2 screen\nuse \"Menu\"\nuse \"@Standard/Hud\"\n")
    r.comment("Jedes Bild: unten rechts die Pistole mit Magazin und Reserve, solange sie in der Hand ist", 20, 10,
              6 * COL + 40, 2 * ROW + 60)
    frame = r.node("screen.frame", 40, 60)
    each = r.node("flow.sequence", 40 + COL, 60)
    r.flow(frame, each)
    holds = r.node("screen.holds", 40 + COL, 60 + ROW, item="Pistole")
    held = r.node("flow.branch", 40 + 2 * COL, 60)
    r.data(holds, "result", held, "condition")
    r.flow(each, held, "then1")
    box = r.node("screen.box", 40 + 3 * COL, 60, x=16, y=16, width=170, height=58, anchor=3, color="#0E1012",
                 opacity=0.6)
    icon = r.node("screen.item_icon", 40 + 4 * COL, 60, item="Pistole", x=150, y=27, size=3, anchor=3)
    ammo = r.node("screen.text", 40 + 5 * COL, 60, text="{} / {}", x=30, y=30, anchor=3, size=1.6, color="#E8E4DA")
    magazine = r.node("screen.value", 40 + 5 * COL, 60 + ROW, name="Magazin")
    reserve = r.node("screen.value", 40 + 5 * COL, 60 + 2 * ROW, name="Reserve")
    r.data(magazine, "value", ammo, "number")
    r.data(reserve, "value", ammo, "number2")
    r.chain((held, "true"), box, icon, ammo)

    # At the top: the batteries while searching, the seconds while it sends
    r.comment("Oben: die Batterien während der Suche, die Sekunden, solange der Sender läuft", 20, 60 + 3 * ROW - 40,
              6 * COL + 40, 2 * ROW + 60)
    y = 60 + 3 * ROW
    match = r.node("screen.match", 40 + COL, y + ROW)
    sending = r.node("compare.greater", 40 + 2 * COL, y + ROW, b=0)
    r.data(match, "seconds", sending, "a")
    which = r.node("flow.branch", 40 + 2 * COL, y)
    r.data(sending, "result", which, "condition")
    r.flow(each, which, "then2")
    ground = r.node("screen.box", 40 + 3 * COL, y, x=0, y=14, width=300, height=30, anchor=8, color="#0E1012",
                    opacity=0.55)
    left = r.node("screen.text", 40 + 4 * COL, y, text="Sender: noch {} s", x=0, y=20, anchor=8, size=1.2,
                  color="#F0C060")
    r.data(match, "seconds", left, "number")
    r.chain((which, "true"), ground, left)
    won = r.node("flow.branch", 40 + 3 * COL, y + 2 * ROW)
    r.data(match, "won", won, "condition")
    r.flow(which, won, "false")
    ground2 = r.node("screen.box", 40 + 4 * COL, y + 2 * ROW, x=0, y=14, width=300, height=30, anchor=8,
                     color="#0E1012", opacity=0.55)
    found = r.node("screen.text", 40 + 5 * COL, y + 2 * ROW, text="Batterien: {} von 3", x=0, y=20, anchor=8,
                   size=1.2, color="#E8E4DA")
    r.data(r.node("screen.value", 40 + 5 * COL, y + 3 * ROW, name="Batterien"), "value", found, "number")
    r.chain((won, "false"), ground2, found)
    r.write("Hud")


def project_files():
    with open(os.path.join(PROJECT, "project.txt"), "w", encoding="utf-8", newline="\n") as f:
        f.write("# best3dgame project (example): survival in the rain, written by tools/funkstille.py. An abandoned village\n"
                "# in the valley, infected that roam it and a dead radio tower on the ridge: find three batteries (store,\n"
                "# greenhouse, barn), give the breaker box at the tower power and hold out until the call is sent.\n"
                "# The pistol shoots with the left click (rune Überlebender, rules GameMode: bullets of the magazine), R\n"
                "# reloads from the reserve, boxes of ammunition lie in the houses; its lamp lights where one looks.\n"
                "name \"Funkstille\"\nmap \"Funkstille\"\ncharacter \"Überlebender\"\ncamera \"Schulter\"\nscreen \"Hud\"\n"
                'asset "Wohnhaus" model.file "Wohnhaus.glb"\n'
                # (the map is made of this landscape and a seed; it also says the weather and the length of the day)
                "landscape \"Tal\"\nmode \"Funkstille\"\nfeatures\narea 300\n"
                "phase \"Suche\" attack\nphase \"Funkspruch\" attack\nphase \"Gerettet\" won\n"
                "rune \"GameMode\"\nuse \"Standard\"\nkey attack \"Strike\"\nkey use \"Search, use\"\n")
    with open(os.path.join(PROJECT, "templates.txt"), "w", encoding="utf-8", newline="\n") as f:
        f.write("# best3dgame templates of the example \"Funkstille\" (tools/funkstille.py): the infected - pale, thin, slow\n"
                "# but hard to stop, and a few fast ones -, the land and what the players carry\n"
                # the land its map is made of (scene.txt: "terrain seed 4711 Tal"): mountains around hills, a lake, brooks
                'template "Tal" landscape\nproperty "mountains" range\nproperty "inner_mountains" hills\n'
                'property "lakes" few\nproperty "rivers" brooks\nproperty "plant_density" normal\n'
                # (groves of broadleaf trees and groves of conifers, the numbers are their shares in a grove)
                'property "plants" "Birke 3, Eiche 7 | Kiefer 35, Fichte 65"\n'
                'property "weather" stormy\n')

        def enemy(name, health, damage, speed, attention, size, width, stoop, clothes, skin, hair, eyes):
            f.write(f'template "{name}" enemy\nproperty "look" figure\nproperty "health" {health}\nproperty "damage" {damage}\n'
                    f'property "structure_damage" 0\nproperty "speed" {speed}\nproperty "attention" {attention}\n'
                    f'property "size" {size}\nproperty "width" {width}\nproperty "stoop" {stoop}\n'
                    f'property "body_color" {clothes}\nproperty "skin_color" {skin}\nproperty "hair_color" {hair}\n'
                    f'property "eye_color" {eyes}\nproperty "glowing_eyes" 1\n')
        enemy("Befallener", 70, 9, 0.42, 14, 1.0, 0.95, 0.7, "#6E6A5C", "#B9BBA0", "#3A332B", "#E6DEC0")
        enemy("Läufer", 40, 7, 0.85, 22, 0.95, 0.85, 0.35, "#6E3C34", "#C6BEA8", "#2A221C", "#F0D890")

        def item(name, look, color, accent, surface, start, damage, light, description):
            f.write(f'template "{name}" item\nproperty "look" {look}\nproperty "color" {color}\n'
                    f'property "accent_color" {accent}\nproperty "surface" {surface}\nproperty "rarity" common\n'
                    f'property "stack" 1\nproperty "damage" {damage}\nproperty "light" {light}\n'
                    f'property "start" {start}\nproperty "description" "{description}"\n')
        item("Pistole", "pistol", "#3A3C40", "#5A4030", "metal", "worn", 8, 1,
             f"{MAGAZINE} Schuss im Magazin, eine Lampe unter dem Lauf. Linke Maustaste: schießen, R: nachladen.")
        item("Brecheisen", "crowbar", "#8E2E24", "#A8ACB0", "metal", "quick", 18, 0,
             "Schwer und leise - für alles, was zu nahe kommt.")
        item("Taschenlampe", "flashlight", "#2E3236", "#4A4E52", "metal", "quick", 4, 1,
             "Leuchtet, wohin man schaut.")
        # what the survivor wears: a dark jacket, a cap, worn trousers and boots (built-in looks, worn from the start)
        item("Jacke", "tunic", "#2E3A34", "#4A3C2E", "cloth", "worn", 0, 0, "Wachsjacke, längst nicht mehr dicht.")
        item("Mütze", "cap", "#2A2C2E", "#3A3C3E", "cloth", "worn", 0, 0, "Hält den Regen aus den Augen.")
        item("Hose", "trousers", "#3A3E46", "#2A2622", "cloth", "worn", 0, 0, "Arbeitshose mit Flicken.")
        item("Stiefel", "boots", "#3A2E24", "#2A2420", "leather", "worn", 0, 0, "Eingelaufen, aber trocken.")
    write_plants(os.path.join(PROJECT, "templates.txt"), ALL)
    write_details(os.path.join(PROJECT, "templates.txt"), "Tal")


# ======================================================================================================================
# The map: its landscape from a seed, a village of shapes, the tower on the ridge
# ======================================================================================================================
STONE, WOOD, GRASS, SAND, METAL, PLASTER, BRICK, ASPHALT, RED = range(9)  # ShapeLook (scene/Scene.h)


class Map:
    def __init__(self):
        self.objects, self.extra, self.next = [], [], 1

    def add(self, asset, x, z, *, y=0.0, yaw=0.0, parent=0, name="", size=None, look=None, corners=None,
            floating=False, solid=True, scale=1.0):
        i = self.next
        self.next += 1
        self.objects.append(f"object {i} {parent} {asset} {round(x, 3)} {round(y, 3)} {round(z, 3)} {round(yaw, 2)} "
                            f"{scale} 0.5 {name}".rstrip())
        if floating:
            self.extra.append(f"floating {i}")
        if size:
            self.extra.append(f"box {i} {round(size[0], 3)} {round(size[1], 3)} {round(size[2], 3)}")
        if look is not None:
            c = corners or (1, 1, 1, 1)
            self.extra.append(f"shape {i} {look} 8 {c[0]} {c[1]} {c[2]} {c[3]}")
        if not solid:
            self.extra.append(f"ghost {i}")
        return i

    def box(self, parent, x, y, z, w, h, d, look, name="", **kw):
        """A box with its bottom at y (m above the ground of its spot), its middle at x, z (of the parent)."""
        return self.add("shape.box", x, z, y=y, parent=parent, size=(w, h, d), look=look, name=name, **kw)

    def usable(self, i, hint, rune=None):
        self.extra += [f"live {i}", f"usable {i}", f"hint {i} {hint}"]
        if rune:
            self.extra.append(f"logic {i} {rune}")

    def house(self, name, x, z, yaw, w, d, h, wall, roof, door=0.0, windows=True):
        """A house: floor, four walls (a door in the front at -z, a window in each side), a gable roof. The walls reach
        0.5 m into the ground, so they stand closed on a slope too. Returns the group (children: x, z inside)."""
        g = self.add("group", x, z, yaw=yaw, name=name)
        t, low = 0.25, -0.5
        tall = h - low
        self.box(g, 0, -0.45, 0, w, 0.55, d, WOOD, "Boden")
        self.box(g, 0, low, d / 2 - t / 2, w, tall, t, wall, "Wand hinten")
        # front: left and right of the door, above it the lintel
        left, right = -w / 2, w / 2
        self.box(g, (left + door - 0.65) / 2, low, -d / 2 + t / 2, door - 0.65 - left, tall, t, wall, "Wand vorn")
        self.box(g, (door + 0.65 + right) / 2, low, -d / 2 + t / 2, right - door - 0.65, tall, t, wall, "Wand vorn")
        self.box(g, door, 2.2, -d / 2 + t / 2, 1.3, h - 2.2, t, wall, "Sturz")
        for side in (-1, 1):
            sx = side * (w / 2 - t / 2)
            if not windows:
                self.box(g, sx, low, 0, t, tall, d, wall, "Wand")
                continue
            self.box(g, sx, low, (-d / 2 - 0.6) / 2, t, tall, d / 2 - 0.6, wall, "Wand")
            self.box(g, sx, low, (d / 2 + 0.6) / 2, t, tall, d / 2 - 0.6, wall, "Wand")
            self.box(g, sx, low, 0, t, 1.0 - low, 1.2, wall, "Brüstung")
            self.box(g, sx, 1.9, 0, t, h - 1.9, 1.2, wall, "Wand über dem Fenster")
        # gable roof: two slanted boxes meeting at the ridge (along x), each from the eaves up to it
        half = d / 2 + 0.4
        self.box(g, 0, h, -half / 2, w + 0.6, 1.6, half, roof, "Dach", corners=(0, 0, 1, 1))
        self.box(g, 0, h, half / 2, w + 0.6, 1.6, half, roof, "Dach", corners=(1, 1, 0, 0))
        return g

    def write(self, header):
        os.makedirs(SCENE, exist_ok=True)
        with open(os.path.join(SCENE, "scene.txt"), "w", encoding="utf-8", newline="\n") as f:
            f.write("\n".join(header + self.objects + self.extra) + "\n")
        print(f"{SCENE}/scene.txt: {self.next - 1} objects")


def battery(m, parent, x, y, z, name):
    """A battery on a table or a shelf (y: its height above the ground of the house)."""
    b = m.box(parent, x, y, z, 0.34, 0.24, 0.22, METAL, name, floating=True)
    m.box(b, -0.09, 0.24, 0, 0.05, 0.04, 0.05, RED, "Pol", floating=True)
    m.box(b, 0.09, 0.24, 0, 0.05, 0.04, 0.05, PLASTER, "Pol", floating=True)
    m.usable(b, "Batterie: einstecken")  # (the rules GameMode take it: BATTERIES)


def ammo(m, parent, x, y, z, yaw=0.0):
    a = m.box(parent, x, y, z, 0.56, 0.3, 0.36, WOOD, "Munitionskiste", yaw=yaw, floating=y != 0)
    m.box(a, 0, 0.3, 0, 0.5, 0.04, 0.3, METAL, "Deckel", floating=True)
    m.usable(a, "Munition: nehmen", "Objects/Munition")


def scene():
    m = Map()
    # Where it all is (m in the world; yaw 0 = towards -z): the village along a road, the tower on the ridge to the north
    m.add("spawn", 2, 4, yaw=0, name="Start")

    # 1. Home (the start in front of it): the logbook and the first box of ammunition on the table
    home = m.house("Haus am Weg", -12, 6, 90, 8, 6, 2.8, PLASTER, WOOD)
    m.box(home, 1.5, 0.1, 1.4, 1.8, 0.8, 0.9, WOOD, "Tisch")
    book = m.box(home, 1.2, 0.9, 1.4, 0.32, 0.05, 0.24, RED, "Logbuch", floating=True)
    m.usable(book, "Logbuch: lesen", "Objects/Logbuch")
    ammo(m, home, 2.0, 0.9, 1.3)
    m.box(home, -2.8, 0.1, 1.8, 1.0, 0.5, 2.0, WOOD, "Bett")
    m.add("light.torch", -2.6, -1.6, parent=home, name="Lampe")

    # 2. The store across the road: shelves, the first battery on one of them
    store = m.house("Laden", 14, -14, -90, 12, 8, 3.4, BRICK, METAL, door=-2)
    for sx in (-3.5, 0, 3.5):
        m.box(store, sx, 0.1, 0.8, 0.6, 2.0, 4.6, METAL, "Regal")
        m.box(store, sx, 1.0, 0.8, 0.7, 0.05, 4.7, WOOD, "Brett", floating=True)
    m.box(store, -4.5, 0.1, -2.6, 2.0, 1.0, 0.7, WOOD, "Theke")
    battery(m, store, 3.5, 2.1, 2.0, "Batterie im Laden")
    ammo(m, store, -4.8, 1.1, -2.6)

    # 3. The greenhouse at the edge of the village: a frame of wood and metal, open between the posts
    green = m.add("group", -16, -46, yaw=20, name="Gewächshaus")
    for gx in (-4, -2, 0, 2, 4):
        for gz in (-2.5, 2.5):
            m.box(green, gx, 0, gz, 0.12, 2.4, 0.12, METAL, "Pfosten")
    for gz in (-2.5, 2.5):
        m.box(green, 0, 2.4, gz, 8.2, 0.12, 0.12, METAL, "Balken")
    m.box(green, 0, 2.4, -1.3, 8.4, 0.9, 2.7, PLASTER, "Dach", corners=(0, 0, 1, 1), solid=False)
    m.box(green, 0, 2.4, 1.3, 8.4, 0.9, 2.7, PLASTER, "Dach", corners=(1, 1, 0, 0), solid=False)
    for gx in (-2.5, 2.5):
        m.box(green, gx, 0, 0, 1.2, 0.7, 4.0, WOOD, "Beet")
        m.box(green, gx, 0.7, 0, 1.1, 0.05, 3.9, GRASS, "Erde", floating=True)
    battery(m, green, 2.5, 0.75, 1.2, "Batterie im Gewächshaus")

    # 4. The barn behind it: dark wood, a crate stack, the third battery in the back
    barn = m.house("Scheune", 14, -58, -100, 10, 8, 3.6, WOOD, METAL, windows=False)
    m.box(barn, -3, 0.1, 2.4, 1.2, 1.2, 1.2, WOOD, "Kiste")
    m.box(barn, -3, 1.3, 2.4, 1.0, 1.0, 1.0, WOOD, "Kiste", floating=True)
    m.box(barn, 2.6, 0.1, 2.6, 2.4, 0.9, 1.0, WOOD, "Werkbank")
    battery(m, barn, 2.4, 1.0, 2.6, "Batterie in der Scheune")
    ammo(m, barn, -1.2, 0.1, 2.8, yaw=15)
    m.add("light.torch", 0, 0.5, parent=barn, name="Lampe")

    # 5. Two more houses, shut (no door to the inside: walls only), a fence, cars of crates and cones on the road
    # One selectable grid model, including its collision. Counts along X/Y/Z and pitch in metres.
    block = m.add("model.file", -14, -22, yaw=90, name="Wohnhaus")
    m.extra.append(f"model {block} Wohnhaus.glb")
    m.extra.append(f"grid {block} 5 6 4 3")
    m.next = 110  # Preserve the later scene IDs after retiring the old house parts (94 through 109).
    h = m.house("Altes Haus", 16, 18, -95, 9, 7, 3.0, PLASTER, WOOD)
    m.box(h, 0, 0.1, 0, 7, 2.6, 5, PLASTER, "Inneres")
    for i in range(8):
        m.box(0, -6 + i * 2.1, 0, -36, 0.12, 1.1, 0.12, WOOD, "Zaunpfahl")
    m.box(0, 1.35, 0.6, -36, 14.8, 0.1, 0.06, WOOD, "Zaunlatte")
    for (x, z) in ((3, -26), (-2.5, -40), (4, -70)):
        m.add("loose.cone", x, z, name="Leitkegel")
    for (x, z) in ((-3, -8), (5, -48)):
        m.add("loose.crate", x, z, name="Kiste")
    m.box(0, -2, 0, -82, 4.4, 1.5, 1.9, METAL, "Wrack", yaw=12)  # a dead car across the road
    m.box(0, -2.2, 1.5, -82, 2.6, 0.7, 1.7, METAL, "Wrack", yaw=12)

    # 6. The radio tower on the ridge: a mast of red and white steel, the breaker box at its foot in a small shed
    tower = m.add("group", 22, -160, yaw=0, name="Funkturm")
    for lx in (-1.6, 1.6):
        for lz in (-1.6, 1.6):
            m.box(tower, lx, -0.5, lz, 0.22, 24.5, 0.22, METAL, "Bein")
    for level in range(1, 9):
        look = RED if level % 2 else PLASTER
        ly = level * 3.0 - 0.4
        for lz in (-1.6, 1.6):
            m.box(tower, 0, ly, lz, 3.4, 0.14, 0.14, look, "Strebe", floating=True, solid=False)
        for lx in (-1.6, 1.6):
            m.box(tower, lx, ly, 0, 0.14, 0.14, 3.4, look, "Strebe", floating=True, solid=False)
    m.box(tower, 0, 24.0, 0, 3.8, 0.2, 3.8, METAL, "Plattform", floating=True)
    m.box(tower, 0, 24.2, 0, 0.12, 6, 0.12, RED, "Antenne", floating=True, solid=False)
    m.box(tower, 1.4, 22.0, 1.4, 0.5, 1.2, 0.2, PLASTER, "Richtfunk", floating=True, solid=False)
    m.box(tower, -1.4, 20.5, -1.4, 0.2, 1.0, 0.5, PLASTER, "Richtfunk", floating=True, solid=False)
    m.box(tower, 0, -0.3, 0, 6, 0.4, 6, ASPHALT, "Fundament")
    shed = m.add("group", 6, -2, yaw=0, parent=tower, name="Schaltraum")
    m.box(shed, 0, -0.5, 1.4, 3.2, 3.0, 0.25, BRICK, "Wand")
    m.box(shed, -1.5, -0.5, 0, 0.25, 3.0, 3.0, BRICK, "Wand")
    m.box(shed, 1.5, -0.5, 0, 0.25, 3.0, 3.0, BRICK, "Wand")
    m.box(shed, 0, 2.5, 0, 3.6, 0.25, 3.4, METAL, "Dach")
    box = m.box(shed, 0, 0.9, 1.15, 0.7, 0.9, 0.22, METAL, "Sicherungskasten", floating=True)
    m.box(box, 0, 0.35, -0.12, 0.5, 0.12, 0.03, RED, "Warnschild", floating=True)
    m.usable(box, "Sicherungskasten: Strom geben")
    m.add("light.torch", -0.9, 0.4, parent=shed, name="Notlicht")
    ammo(m, tower, 4.2, 0, 3.0, yaw=-20)

    # 7. The infected: guards in the village and at the tower, the edge of the forest where the waves come from
    for (x, z, yaw, kind) in ((6, -30, 40, "Befallener"), (-8, -52, 120, "Befallener"), (20, -40, -60, "Befallener"),
                              (12, -64, 200, "Befallener"), (-20, -12, 10, "Befallener"), (28, -150, 90, "Befallener"),
                              (16, -166, -30, "Befallener"), (-6, -100, 0, "Läufer")):
        e = m.add("enemy", x, z, yaw=yaw, name=kind)
        m.extra.append(f"template {e} {kind}")
    m.add("enemyspawn", -40, -150, name="Waldrand")
    m.write(["scene 1", "name Funkstille", "terrain seed 4711 Tal", "time 17.5"])


def title_image(picture, hide):
    os.makedirs(os.path.join(PROJECT, "images"), exist_ok=True)
    out = os.path.join(PROJECT, "images", "titel.jpg")
    magick = shutil.which("magick") or shutil.which("convert")
    if not magick:
        sys.exit("ImageMagick is needed for --image")
    # (hide: regions of the picture to blur away - a HUD painted into a concept picture, in pixels of 1280 x 720)
    blur = [arg for x, y, w, h in hide for arg in ("-region", f"{w}x{h}+{x}+{y}", "-blur", "0x14")]
    subprocess.run([magick, picture, "-resize", "1280x720^", "-gravity", "center", "-extent", "1280x720",
                    "+gravity", *blur, "+region", "-strip", "-quality", "84", out], check=True)
    print(f"{out}: {os.path.getsize(out) // 1024} KB")


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--image", help="the picture of the title screen (any size; cut to 16:9)")
    parser.add_argument("--hide", action="append", default=[], metavar="X,Y,W,H",
                        help="a region of the picture (pixels of 1280 x 720) to blur away, e.g. a HUD painted into it")
    args = parser.parse_args()
    os.makedirs(os.path.join(PROJECT, "runes"), exist_ok=True)
    project_files()
    game_mode()
    object_runes()
    character_and_camera()
    hud()
    scene()
    if args.image:
        title_image(args.image, [tuple(int(v) for v in h.split(",")) for h in args.hide])


if __name__ == "__main__":
    main()
