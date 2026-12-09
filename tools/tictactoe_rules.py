#!/usr/bin/env python3
"""Writes the runes GameMode, Hud and Brett of the example project "TicTacToe" (assets/projects/tictactoe/runes).

The runes are graphs like any other - they can be edited in the editor (tab of the rune). They are written by this
script because the board repeats (nine fields, eight lines) and the canvas stays tidy that way: every rule lies in a
comment frame of its own. Rebuild the program afterwards (the project is embedded).

    python tools/tictactoe_rules.py

A game in 2D, made only of building blocks of the engine:

  - The camera "Brett" has the view "Only the screen (2D)": no picture of the world, only what the screen rune draws.
  - The board is the list variable "Brett" (nine entries: 0 empty, 1 X, 2 O), shown "for a screen rune". "Zug" says who
    is to move (1 X, 2 O), "Sieger" how the round ended (0 still running, 1 X, 2 O, 3 a draw).
  - The screen rune draws the board as nine buttons "Feld" 1..9 (node "Draw button"; the rune turns on the mouse pointer)
    and the signs on them; a click becomes the event "Player pressed a button" of the rules on the server.
  - Players: the first one plays X, the second O, everyone else watches (value "Zeichen" of the player). Whoever is
    alone sets both signs in turn. After a round the button "Neue Runde" starts the next one; the beginner alternates.
"""
import os


lines, comments = [], []
next_node = [1]
RUNES = os.path.join(os.path.dirname(__file__), "..", "assets", "projects", "tictactoe", "runes")

def write(name, head):
    """Writes what was built so far as the rune NAME of the project and starts the next one."""
    out = os.path.join(RUNES, name + ".rune")
    with open(out, "w", encoding="utf-8", newline="\n") as f:
        f.write(head + "\n".join(comments) + ("\n" if comments else "") + "\n".join(lines) + "\n")
    print(f"{out}: {next_node[0] - 1} nodes, {len(comments)} comments")
    lines.clear()
    comments.clear()
    next_node[0] = 1

COL, ROW = 270, 120   # units between two nodes side by side, and from an action down to the values it reads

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

def compare(kind, x, y, left=None, right=None, **fixed):
    """A comparison or math node: left and right go to its pins A and B - (node, output) pairs, or None where a fixed
    value (keyword a=, b=) applies."""
    n = node(kind, x, y, **fixed)
    if left:
        data(left[0], left[1], n, "a")
    if right:
        data(right[0], right[1], n, "b")
    return n

def get(name, x, y):
    return node("variable.get", x, y, variable=name)

def entry(list_name, x, y, index):
    """'Entry of a list' (rules) at the index (node, output)."""
    n = node("list.get", x, y, variable=list_name)
    data(index[0], index[1], n, "index")
    return n

# =============================================================================================================== rules
lines.append("variable \"Brett\" number 0 list=9 saved show=screen")
lines.append("variable \"Zug\" number 1 saved show=screen")
lines.append("variable \"Sieger\" number 0 saved show=screen")
lines.append("variable \"Zuege\" number 0 saved")
lines.append("variable \"Beginnt\" number 1 saved")
lines.append("variable \"HatX\" number 0")
lines.append("variable \"HatO\" number 0")

section("New match: the phase, then the first round (X begins: \"Neue Runde\" switches the beginner)")
y = 60
frame("Neue Partie: die erste Runde beginnt X", 20, y - 40, 5 * COL, 150, 2)
start = node("event.match_start", 40, y)
phase = node("match.set_phase", 40 + COL, y, phase="Spiel")
first = node("variable.set", 40 + 2 * COL, y, variable="Beginnt", value=2)
chain(start, phase, first, node("flow.trigger", 40 + 3 * COL, y, name="Neue Runde"))

section("A new round: empty board, the other one begins")
y = 260
frame("Neue Runde: leeres Brett, der andere beginnt", 20, y - 40, 8 * COL, 280, 4)
begin = node("event.custom", 40, y, name="Neue Runde")
board = node("variable.set", 40 + COL, y, variable="Brett", value=0)  # (a list: every entry)
winner = node("variable.set", 40 + 2 * COL, y, variable="Sieger", value=0)
moves = node("variable.set", 40 + 3 * COL, y, variable="Zuege", value=0)
other = compare("math.sub", 40 + 4 * COL, y + ROW, None, (get("Beginnt", 40 + 3 * COL, y + 2 * ROW), "value"), a=3)
beginner = node("variable.set", 40 + 4 * COL, y, variable="Beginnt")
data(other, "result", beginner, "value")
turn = node("variable.set", 40 + 5 * COL, y, variable="Zug")
data(get("Beginnt", 40 + 5 * COL, y + ROW), "value", turn, "value")
x_begins = compare("compare.equal", 40 + 6 * COL, y + ROW, (get("Beginnt", 40 + 5 * COL, y + 2 * ROW), "value"), None, b=1)
say = node("flow.branch", 40 + 6 * COL, y)
data(x_begins, "result", say, "condition")
chain(begin, board, winner, moves, beginner, turn, say)
flow(say, node("match.announce", 40 + 7 * COL, y, text="Neue Runde - X beginnt."), "true")
flow(say, node("match.announce", 40 + 7 * COL, y + ROW, text="Neue Runde - O beginnt."), "false")

section("A player joins: X if nobody plays X, otherwise O if nobody plays O, otherwise they watch")
y = 640
frame("Spieler kommt dazu: wer X und O spielt (Wert \"Zeichen\" des Spielers, 0 = schaut zu)", 20, y - 40, 9 * COL, 560, 6)
joined = node("event.player_joined", 40, y)
none = node("player.set_value", 40 + COL, y, name="Zeichen", value=0)
data(joined, "player", none, "player")
no_x = node("variable.set", 40 + 2 * COL, y, variable="HatX", value=0)
no_o = node("variable.set", 40 + 3 * COL, y, variable="HatO", value=0)
each = node("flow.for_each_player", 40 + 4 * COL, y)
chain(joined, none, no_x, no_o, each)
look = node("flow.sequence", 40 + 5 * COL, y)
flow(each, look, "loop")
sign = node("player.value", 40 + 5 * COL, y + 2 * ROW, name="Zeichen")
data(each, "player", sign, "player")
for k, (value, has) in enumerate(((1, "HatX"), (2, "HatO"))):
    is_it = compare("compare.equal", 40 + 6 * COL, y + (1 + 2 * k) * ROW, (sign, "value"), None, b=value)
    branch = node("flow.branch", 40 + 6 * COL, y + 2 * k * ROW)
    data(is_it, "result", branch, "condition")
    flow(look, branch, f"then{k + 1}")
    flow(branch, node("variable.set", 40 + 7 * COL, y + 2 * k * ROW, variable=has, value=1), "true")
x_free = compare("compare.equal", 40 + 5 * COL, y + 4 * ROW - 40, (get("HatX", 40 + 4 * COL, y + 4 * ROW - 40), "value"), None, b=0)
give_x = node("flow.branch", 40 + 5 * COL, y + 3 * ROW)
data(x_free, "result", give_x, "condition")
flow(each, give_x, "done")
set_x = node("player.set_value", 40 + 6 * COL, y + 3 * ROW + 20, name="Zeichen", value=1)
data(joined, "player", set_x, "player")
flow(give_x, set_x, "true")
o_free = compare("compare.equal", 40 + 7 * COL, y + 4 * ROW + 20, (get("HatO", 40 + 6 * COL, y + 4 * ROW + 60), "value"), None, b=0)
give_o = node("flow.branch", 40 + 7 * COL, y + 3 * ROW + 20)
data(o_free, "result", give_o, "condition")
flow(give_x, give_o, "false")
set_o = node("player.set_value", 40 + 8 * COL, y + 3 * ROW + 20, name="Zeichen", value=2)
data(joined, "player", set_o, "player")
flow(give_o, set_o, "true")

section("A field is clicked: only an empty one, while the round runs, by whoever is to move (alone: both signs)")
y = 1300
frame("Feld geklickt: leer, Runde läuft, der Spieler ist am Zug (allein: beide Zeichen)", 20, y - 40, 11 * COL, 760, 5)
press = node("event.button_pressed", 40, y, name="Feld")
field = entry("Brett", 40 + COL, y + 2 * ROW, (press, "number"))
free = compare("compare.equal", 40 + 2 * COL, y + 2 * ROW, (field, "value"), None, b=0)
running = compare("compare.equal", 40 + 2 * COL, y + 3 * ROW, (get("Sieger", 40 + COL, y + 3 * ROW), "value"), None, b=0)
mine_sign = node("player.value", 40 + COL, y + 4 * ROW, name="Zeichen")
data(press, "player", mine_sign, "player")
mine = compare("compare.equal", 40 + 2 * COL, y + 4 * ROW, (mine_sign, "value"), (get("Zug", 40 + COL, y + 5 * ROW), "value"))
count = node("player.count", 40 + COL, y + 6 * ROW)
alone = compare("compare.less_equal", 40 + 2 * COL, y + 6 * ROW, (count, "count"), None, b=1)
may = compare("compare.or", 40 + 3 * COL, y + 5 * ROW, (mine, "result"), (alone, "result"))
open_field = compare("compare.and", 40 + 3 * COL, y + 2 * ROW, (free, "result"), (running, "result"))
allowed = compare("compare.and", 40 + 4 * COL, y + 3 * ROW, (open_field, "result"), (may, "result"))
check = node("flow.branch", 40 + COL, y)
data(allowed, "result", check, "condition")
flow(press, check)
put = node("list.set", 40 + 2 * COL, y, variable="Brett")
data(press, "number", put, "index")
data(get("Zug", 40 + 2 * COL, y + ROW), "value", put, "value")
flow(check, put, "true")
count_move = node("variable.change", 40 + 3 * COL, y, variable="Zuege", by=1)
click = node("sound.play", 40 + 4 * COL, y, sound="ui_click", loudness=1)
data(press, "player", click, "player")
judge = node("flow.trigger", 40 + 5 * COL, y, name="Pruefen")
chain(put, count_move, click, judge)
still = compare("compare.equal", 40 + 6 * COL, y + ROW, (get("Sieger", 40 + 5 * COL, y + ROW), "value"), None, b=0)
after = node("flow.branch", 40 + 6 * COL, y)
data(still, "result", after, "condition")
flow(judge, after)
next_turn = compare("math.sub", 40 + 7 * COL, y + ROW, None, (get("Zug", 40 + 6 * COL, y + 2 * ROW), "value"), a=3)
switch = node("variable.set", 40 + 7 * COL, y, variable="Zug")
data(next_turn, "result", switch, "value")
flow(after, switch, "true")
draw = compare("compare.equal", 40 + 7 * COL, y + 4 * ROW, (get("Sieger", 40 + 6 * COL, y + 4 * ROW), "value"), None, b=3)
ended = node("flow.branch", 40 + 7 * COL, y + 3 * ROW)
data(draw, "result", ended, "condition")
flow(after, ended, "false")
flow(ended, node("match.announce", 40 + 8 * COL, y + 3 * ROW, text="Unentschieden!"), "true")
won = node("match.announce_player", 40 + 8 * COL, y + 5 * ROW, text="{name} gewinnt!")
data(press, "player", won, "player")
wins = node("player.change_value", 40 + 9 * COL, y + 5 * ROW, name="Siege", amount=1)
data(press, "player", wins, "player")
flow(ended, won, "false")
flow(won, wins)

section("Judge the board: three equal signs in one of the eight lines win; a full board without them is a draw")
y = 2160
frame("Pruefen: die acht Linien (Zeilen, Spalten, Diagonalen) - drei gleiche gewinnen, volles Brett = unentschieden",
      20, y - 40, 12 * COL, 1000, 3)
judge_begin = node("event.custom", 40, y, name="Pruefen")
lines_loop = node("flow.repeat", 40 + COL, y, count=8)
flow(judge_begin, lines_loop)
k = (lines_loop, "index")
# Line k: its first field and the step to the next one. Rows 1..3: 3k-2, step 1; columns 4..6: k-3, step 3;
# diagonal 7: 1, step 4; diagonal 8: 3, step 2
row = compare("compare.less_equal", 40 + COL, y + 2 * ROW, k, None, b=3)
column = compare("compare.less_equal", 40 + COL, y + 3 * ROW, k, None, b=6)
diagonal = compare("compare.equal", 40 + COL, y + 4 * ROW, k, None, b=7)
row_start = compare("math.sub", 40 + 2 * COL, y + 5 * ROW, (compare("math.mul", 40 + COL, y + 5 * ROW, k, None, b=3), "result"), None, b=2)
column_start = compare("math.sub", 40 + 2 * COL, y + 6 * ROW, k, None, b=3)

def pick(x, yy, condition, if_true, otherwise):
    """'Select': if_true / otherwise are (node, output) pairs or numbers."""
    fixed = {}
    if not isinstance(if_true, tuple):
        fixed["if_true"] = if_true
    if not isinstance(otherwise, tuple):
        fixed["otherwise"] = otherwise
    n = node("math.select", x, yy, **fixed)
    data(condition, "result", n, "condition")
    if isinstance(if_true, tuple):
        data(if_true[0], if_true[1], n, "if_true")
    if isinstance(otherwise, tuple):
        data(otherwise[0], otherwise[1], n, "otherwise")
    return n

first_field = pick(40 + 4 * COL, y + 3 * ROW, row, (row_start, "result"),
                   (pick(40 + 3 * COL, y + 4 * ROW, column, (column_start, "result"),
                         (pick(40 + 2 * COL, y + 4 * ROW, diagonal, 1, 3), "result")), "result"))
step = pick(40 + 4 * COL, y + 6 * ROW, row, 1,
            (pick(40 + 3 * COL, y + 7 * ROW, column, 3, (pick(40 + 2 * COL, y + 7 * ROW, diagonal, 4, 2), "result")), "result"))
second_field = compare("math.add", 40 + 5 * COL, y + 5 * ROW, (first_field, "result"), (step, "result"))
third_field = compare("math.add", 40 + 5 * COL, y + 6 * ROW, (second_field, "result"), (step, "result"))
a = entry("Brett", 40 + 6 * COL, y + 3 * ROW, (first_field, "result"))
b = entry("Brett", 40 + 6 * COL, y + 5 * ROW, (second_field, "result"))
c = entry("Brett", 40 + 6 * COL, y + 6 * ROW, (third_field, "result"))
taken = compare("compare.not_equal", 40 + 7 * COL, y + 3 * ROW, (a, "value"), None, b=0)
ab = compare("compare.equal", 40 + 7 * COL, y + 4 * ROW, (a, "value"), (b, "value"))
bc = compare("compare.equal", 40 + 7 * COL, y + 5 * ROW, (b, "value"), (c, "value"))
three = compare("compare.and", 40 + 8 * COL, y + 4 * ROW,
                (compare("compare.and", 40 + 8 * COL, y + 3 * ROW, (taken, "result"), (ab, "result")), "result"), (bc, "result"))
line_won = node("flow.branch", 40 + 2 * COL, y)
data(three, "result", line_won, "condition")
flow(lines_loop, line_won, "loop")
set_winner = node("variable.set", 40 + 3 * COL, y, variable="Sieger")
data(a, "value", set_winner, "value")
flow(line_won, set_winner, "true")
no_winner = compare("compare.equal", 40 + 9 * COL, y + ROW, (get("Sieger", 40 + 8 * COL, y + ROW), "value"), None, b=0)
full = compare("compare.greater_equal", 40 + 9 * COL, y + 2 * ROW, (get("Zuege", 40 + 8 * COL, y + 2 * ROW), "value"), None, b=9)
is_draw = node("flow.branch", 40 + 9 * COL, y)
data(compare("compare.and", 40 + 10 * COL, y + ROW, (no_winner, "result"), (full, "result")), "result", is_draw, "condition")
flow(lines_loop, is_draw, "done")
flow(is_draw, node("variable.set", 40 + 11 * COL, y, variable="Sieger", value=3), "true")

section("The button \"Neue Runde\": only when the round is over")
y = 3260
frame("Knopf \"Neue Runde\": nur wenn die Runde vorbei ist", 20, y - 40, 4 * COL, 300, 7)
again = node("event.button_pressed", 40, y, name="Neu")
over = compare("compare.not_equal", 40 + COL, y + ROW, (get("Sieger", 40, y + ROW), "value"), None, b=0)
may_again = node("flow.branch", 40 + COL, y)
data(over, "result", may_again, "condition")
flow(again, may_again)
flow(may_again, node("flow.trigger", 40 + 2 * COL, y, name="Neue Runde"), "true")

write("GameMode", "# best3dgame rune: a graph of visual logic (edit it in the editor: double click in the asset browser, tab Runes)\n"
      "# The rules of the example \"TicTacToe\" (written by tools/tictactoe_rules.py): who plays X and O, a click on a\n"
      "# field, three in a line, a new round\n"
      "rune 1\n")

# ================================================================================================================= HUD
BACKGROUND, CELL = "#14232B", "#26363F"
GOLD, TEAL, PALE = "#E8BE6A", "#8FD0C8", "#F2D8A0"
# Units of the HUD: a field and the gap between two. The screen is at least 771 units high (the interface never grows
# beyond 540 units of the menus, the HUD is 0.7 of those): the board, the title and the line below fit into that
# The board fits the smallest layout of the interface (960 x 540 units): title above, status and button below
SIZE, GAP = 100, 10
RING, RING_WIDTH = 58, 9  # the O: diameter and width of its ring (units)
PITCH = SIZE + GAP
BOARD_Y = -24  # middle of the board above the middle of the screen (units)

section("Every picture: the ground, the title and who you are; then the board; then the state of the round")
y = 60
frame("Grund, Titel, eigenes Zeichen", 20, y - 40, 9 * COL, 560, 2)
hud = node("screen.frame", 40, y)
order = node("flow.sequence", 40 + COL, y)
flow(hud, order)
screen = node("screen.size", 40 + COL, y + 2 * ROW)
ground = node("screen.box", 40 + 2 * COL, y, x=0, y=0, anchor=7, color=BACKGROUND, opacity=1)
data(screen, "width", ground, "width")
data(screen, "height", ground, "height")
flow(order, ground, "then1")
title = node("screen.text", 40 + 3 * COL, y, text="Tic Tac Toe", x=0, y=20, anchor=8, size=2.2, color=PALE)
flow(ground, title)
mine = node("screen.value", 40 + 4 * COL, y + 2 * ROW, name="Zeichen")
wins = node("screen.value", 40 + 4 * COL, y + 3 * ROW, name="Siege")
score = node("screen.text", 40 + 4 * COL, y, text="Siege: {}", x=24, y=56, anchor=7, size=1.3, color=PALE)
data(wins, "value", score, "number")
flow(title, score)
for k, (value, label, color) in enumerate(((1, "Du spielst X", GOLD), (2, "Du spielst O", TEAL))):
    is_it = compare("compare.equal", 40 + (5 + 2 * k) * COL, y + ROW, (mine, "value"), None, b=value)
    branch = node("flow.branch", 40 + (5 + 2 * k) * COL, y)
    data(is_it, "result", branch, "condition")
    flow(score if k == 0 else previous, branch, "out" if k == 0 else "false")
    flow(branch, node("screen.text", 40 + (6 + 2 * k) * COL, y, text=label, x=24, y=24, anchor=7, size=1.3, color=color), "true")
    previous = branch
flow(previous, node("screen.text", 40 + 8 * COL, y + ROW, text="Du schaust zu", x=24, y=24, anchor=7, size=1.3,
                    color="#B5AA96"), "false")

section("The board: nine buttons \"Feld\" 1..9 in three rows, the sign of each field on it")
y = 720
frame("Brett: neun Knöpfe \"Feld\" 1..9, darauf X oder O", 20, y - 40, 8 * COL, 720, 4)
fields = node("flow.repeat", 40, y, count=9)
flow(order, fields, "then2")
i = (fields, "index")
place = compare("math.sub", 40 + COL, y + 3 * ROW, i, None, b=1)   # 0..8
column = compare("math.mod", 40 + 2 * COL, y + 3 * ROW, (place, "result"), None, b=3)
row = compare("math.floor", 40 + 2 * COL, y + 4 * ROW)
data(compare("math.div", 40 + COL, y + 4 * ROW, (place, "result"), None, b=3), "result", row, "number")
# From the middle of the screen: the middle field at (0, BOARD_Y), the others PITCH units beside, above and below it
x_at = compare("math.mul", 40 + 4 * COL, y + 3 * ROW, (compare("math.sub", 40 + 3 * COL, y + 3 * ROW, (column, "result"), None, b=1), "result"), None, b=PITCH)
y_at = compare("math.add", 40 + 4 * COL, y + 5 * ROW,
              (compare("math.mul", 40 + 4 * COL, y + 4 * ROW,
                       (compare("math.sub", 40 + 3 * COL, y + 4 * ROW, (row, "result"), None, b=1), "result"), None,
                       b=PITCH), "result"), None, b=BOARD_Y)
button = node("screen.button", 40 + COL, y, name="Feld", text="", width=SIZE, height=SIZE, anchor=5, color=CELL)
data(fields, "index", button, "number")
data(x_at, "result", button, "x")
data(y_at, "result", button, "y")
flow(fields, button, "loop")
sign = node("screen.entry", 40 + 5 * COL, y + 3 * ROW, name="Brett")  # (below the text "O")
data(fields, "index", sign, "index")
previous = button
for k, (value, label, color) in enumerate(((1, "X", GOLD), (2, "O", TEAL))):
    is_it = compare("compare.equal", 40 + (2 + 2 * k) * COL, y + ROW, (sign, "value"), None, b=value)
    branch = node("flow.branch", 40 + (2 + 2 * k) * COL, y)
    data(is_it, "result", branch, "condition")
    flow(previous, branch, "out" if k == 0 else "false")
    if label == "X":
        shown = node("screen.text", 40 + (3 + 2 * k) * COL, y, text=label, anchor=5, size=3.1, color=color)
    else:  # the O is a ring: a circle, and a smaller one in the color of the field on it
        shown = node("screen.circle", 40 + (3 + 2 * k) * COL, y, size=RING, anchor=5, color=color)
        hole = node("screen.circle", 40 + (4 + 2 * k) * COL, y, size=RING - 2 * RING_WIDTH, anchor=5, color=CELL)
        data(x_at, "result", hole, "x")
        data(y_at, "result", hole, "y")
        flow(shown, hole)
    data(x_at, "result", shown, "x")
    data(y_at, "result", shown, "y")
    flow(branch, shown, "true")
    previous = branch

section("Below the board: who is to move or how the round ended; the button for the next round")
y = 1560
frame("Unten: wer am Zug ist oder wie die Runde endete; Knopf \"Neue Runde\"", 20, y - 40, 8 * COL, 740, 6)
below = node("flow.sequence", 40, y)
flow(order, below, "then3")
winner = node("screen.value", 40, y + 2 * ROW, name="Sieger")
turn = node("screen.value", 40, y + 4 * ROW, name="Zug")
running = compare("compare.equal", 40 + COL, y + ROW, (winner, "value"), None, b=0)
during = node("flow.branch", 40 + COL, y)
data(running, "result", during, "condition")
flow(below, during, "then1")
x_turn = compare("compare.equal", 40 + 2 * COL, y + 4 * ROW, (turn, "value"), None, b=1)
whose = node("flow.branch", 40 + 2 * COL, y + 3 * ROW)
data(x_turn, "result", whose, "condition")
flow(during, whose, "true")
STATUS = dict(x=0, y=92, anchor=2, size=1.6)
flow(whose, node("screen.text", 40 + 3 * COL, y + 3 * ROW, text="X ist am Zug", color=GOLD, **STATUS), "true")
flow(whose, node("screen.text", 40 + 3 * COL, y + 4 * ROW, text="O ist am Zug", color=TEAL, **STATUS), "false")
was_draw = compare("compare.equal", 40 + 2 * COL, y + ROW, (winner, "value"), None, b=3)
draw = node("flow.branch", 40 + 2 * COL, y)
data(was_draw, "result", draw, "condition")
flow(during, draw, "false")
flow(draw, node("screen.text", 40 + 3 * COL, y, text="Unentschieden!", color=PALE, **STATUS), "true")
x_won = compare("compare.equal", 40 + 3 * COL, y + 2 * ROW, (winner, "value"), None, b=1)
who_won = node("flow.branch", 40 + 3 * COL, y + ROW)
data(x_won, "result", who_won, "condition")
flow(draw, who_won, "false")
flow(who_won, node("screen.text", 40 + 4 * COL, y + ROW, text="X gewinnt!", color=GOLD, **STATUS), "true")
flow(who_won, node("screen.text", 40 + 4 * COL, y + 2 * ROW, text="O gewinnt!", color=TEAL, **STATUS), "false")
over = compare("compare.not_equal", 40 + COL, y + 6 * ROW, (winner, "value"), None, b=0)
show_again = node("flow.branch", 40 + COL, y + 5 * ROW)
data(over, "result", show_again, "condition")
flow(below, show_again, "then2")
flow(show_again, node("screen.button", 40 + 2 * COL, y + 5 * ROW, name="Neu", text="Neue Runde", x=0, y=24, width=240,
                      height=56, anchor=2, color="#3A2A18", size=1.5), "true")

write("Bildschirm", "# best3dgame rune (screen; edit it in the editor: asset browser, tab Runes)\n"
      "# The whole picture of the example \"TicTacToe\" (written by tools/tictactoe_rules.py): ground, title, the board as\n"
      "# nine buttons, the state of the round. The mouse is a pointer (\"pointer 1\") for the buttons. And the menu of the\n"
      "# project (Esc) is the rune \"Menu\" (tools/menu_rules.py), which this one uses. Of what the game itself draws it\n"
      "# shows the messages, the chat and the like (the rune \"Basics\" of the package \"Standard\"), no HUD of a figure\n"
      "rune 2 screen\n"
      "pointer 1\n"
      "use \"Menu\"\n"
      "use \"@Standard/Basics\"\n")

# ============================================================================================================= camera
write("Brett", "# best3dgame rune (camera; edit it in the editor: asset browser, tab Runes)\n"
      "# A game in 2D: no picture of the world, only what the screen rune draws\n"
      "rune 1 camera\n"
      "view screen\n")
