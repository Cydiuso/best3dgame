#!/usr/bin/env python3
"""The menus of the built-in example projects: every project draws its own (event "Draw the menu" of its screen rune).

A menu is a part of the screen rune like any other - a ground, a title, buttons, and behind every button a branch on
its output "Clicked" with what the entry does (nodes of the category Menu). Its pages - the entries, the options, the
connection - are drawn behind a comparison with "Page of the menu"; the options are rows "Draw a setting" with the
settings of the program this game needs (a game on the screen has no shadows to set). It can all be edited in the
editor. This script only saves writing the same nodes five times by hand:

  - add_menu() appends a menu to a graph that is being written.
  - Run by itself it writes the rune "Menu" of each of the five examples - a screen rune with nothing but the menu,
    which the screen rune of the project uses (line "use") -, the screen runes "Hud" of "Runen" and "Sprunglauf", and
    the built-in package "Standard" (assets/projects/standard): the plain menu for a project that draws none and the
    screen of free play, in English with a German language file. Rebuild afterwards (everything is embedded).

    python tools/menu_rules.py

The engine brings no menu of a game: only pages every program needs alike and that a project may open (the key
bindings, the bag). The looks differ on purpose - a menu belongs to its game.
"""
import os

COL, ROW = 270, 120  # units between two nodes side by side and between two rows of the menu on the canvas
LINE = 16            # height of a line of text of the size 1 in units of the interface (Overlay::kLineHeight)

# What a button does: the node and its fixed values
CONTINUE = ("screen.close_menu", {})
CHARACTER = ("screen.open_page", {"page": 3})
DEBUG = ("screen.open_page", {"page": 4})
CONTROLS = ("screen.open_page", {"page": 5})
LEAVE = ("screen.leave", {})
QUIT = ("screen.quit", {})


def page(number):
    """A button that shows this page of the menu (0 = the first)."""
    return ("screen.show_menu_page", {"page": number})


# The settings of the program by what they are for (keys of the node "Draw a setting")
DISPLAY = ["language", "display_mode", "vsync", "max_fps", "background_fps", "interface_size", "volume"]
GRAPHICS = ["render_scale", "shader_detail", "antialiasing", "shadows", "water_reflection", "clouds", "light_shafts",
            "bloom", "occlusion", "color_grading"]

# Rows of a page (from top to bottom):
#   ("text", words, color, size, {...})     a line; in the dict: "when": "hosting" | "client" | "local" (only for the
#                                            host, for who is connected to a server, for who plays alone), "number":
#                                            "players" | "ping" (what {} names), "share": True (it stands where the
#                                            row before it stands: one of them shows)
#   ("setting", key)                        a setting of the program
#   ("button", label, what)                 what = CONTINUE, page(1), ...
#   ("gap", units)


GERMAN = dict(hosting="Du hostest {world} · Port {port} UDP", internet="Internet (IPv6): {internet}",
              network="Heimnetz: {network}", client="Server {world} · {address} · {} ms", local="Einzelspieler · {world}",
              players="Spieler online: {}", back="Zurück")
ENGLISH = dict(hosting="You are hosting {world} · port {port} UDP", internet="Internet (IPv6): {internet}",
               network="Home network: {network}", client="Server {world} · {address} · {} ms",
               local="Singleplayer · {world}", players="Players online: {}", back="Back")


def connection_rows(text, dim, back=0, words=GERMAN):
    """The rows of a page "connection": who hosts, the addresses for friends, the players, the host's switch."""
    return [("text", words["hosting"], text, 1, {"when": "hosting"}),
            ("text", words["client"], text, 1, {"when": "client", "number": "ping", "share": True}),
            ("text", words["local"], text, 1, {"when": "local", "share": True}),
            ("text", words["internet"], text, 1, {"when": "hosting"}),
            ("text", words["network"], text, 1, {"when": "hosting"}),
            ("text", words["players"], dim, 1, {"number": "players"}),
            ("gap", 8),
            ("setting", "ai_chat"),
            ("button", words["back"], page(back))]


def add_menu(node, flow, data, x, y, pages, *, colors, button, ground="#000000", dim=0.45, boxes=(), anchor=5,
             at=(0, 0), size=(240, 36), gap=8, setting_width=420, frame=None, frame_color=3):
    """Appends the menu to the graph that node/flow/data (the helpers of a generator) are writing, from x, y on the
    canvas downwards. Returns the y below it.

    pages:   one dict per page of the menu, page 0 first: title, title_size, title_color, rows (see above), and for a
             page that differs from the rest anchor, at, row, boxes, size.
    colors:  text, accent, field, border - the pins of "Colors of the menu"; button = the ground of the buttons.
    anchor:  where the menu sits, as on the number pad. A column below the title: 4 = left, 5 = center, 6 = right
             (around the middle of the height). A page with row=True: its buttons side by side at the bottom
             (anchor 2), the rest above them.
    at:      (x, y) in units of the interface: x = distance from the edge of the anchor (center: offset to the right),
             y = a column moves down by it, a row stands that far above the lower edge.
    ground:  color of the box over the whole picture, dim its opacity. boxes: more boxes behind the menu, each the pins
             of "Draw box"; "full_height": True makes one as high as the screen (a strip at the side), "full_width" as wide.
    """
    def hang(source, out, starts, sx):
        """Runs all these sub-flows - (first node, y on the canvas) - from one output: sequences of three."""
        if len(starts) == 1:
            flow(source, starts[0][0], out)
            return
        sequence = node("flow.sequence", sx, starts[0][1])
        flow(source, sequence, out)
        for index, (first, _) in enumerate(starts[:2] if len(starts) > 3 else starts):
            flow(sequence, first, f"then{index + 1}")
        if len(starts) > 3:
            hang(sequence, "then3", starts[2:], sx)

    def draw_boxes(last, some, bx, by, screen):
        """A chain of "Draw box" after `last` (None: a chain of its own). Returns (first, last, the x after it)."""
        first = None
        for pins in some:
            box = node("screen.box", bx, by, **{k: v for k, v in pins.items() if not k.startswith("full_")})
            if pins.get("full_height"):
                data(screen, "height", box, "height")
            if pins.get("full_width"):
                data(screen, "width", box, "width")
            last = flow(last, box) if last else box
            first = first or box
            bx += COL
        return first, last, bx

    event = node("screen.menu", x, y)
    # Every picture: the colors, a box as large as the screen, the boxes of the look
    look = node("screen.colors", x + 2 * COL, y, **colors)
    screen = node("screen.size", x + 3 * COL, y + ROW)
    over = node("screen.box", x + 3 * COL, y, x=0, y=0, anchor=7, color=ground, opacity=dim)
    data(screen, "width", over, "width")
    data(screen, "height", over, "height")
    flow(look, over)
    draw_boxes(over, boxes, x + 4 * COL, y, screen)
    shown = node("screen.menu_page", x, y + 2 * ROW)
    session = node("screen.session", x + COL, y + 2 * ROW)
    if frame:
        frame("Menü (Esc): Farben und Grund, dann die Seite", x - 20, y - 40, (5 + len(boxes)) * COL, 3 * ROW, frame_color)

    starts = [(look, y)]
    block_y = y + 3 * ROW + 80
    for number, spec in enumerate(pages):
        p_anchor, (ax, ay) = spec.get("anchor", anchor), spec.get("at", at)
        in_row = spec.get("row", False)
        width, height = spec.get("size", size)
        rows = list(spec["rows"])
        title = spec.get("title", "")
        if title:
            rows.insert(0, ("text", title, spec.get("title_color", colors["text"]), spec.get("title_size", 2.2)))
            rows.insert(1, ("gap", 8))

        # How high every row is; the buttons of a page with row=True stand side by side on one
        def tall(row):
            kind = row[0]
            if kind == "text":
                return LINE * row[3] + 6
            if kind == "setting":
                return 30 + 4
            if kind == "button":
                return height + gap
            return row[1]
        buttons = [r for r in rows if r[0] == "button"]
        total = sum(tall(r) for r in rows if not (in_row and r[0] == "button")) + (height if in_row else 0)

        def down(t, h):
            """"y" of a thing of the height h whose top edge lies t units below the top of the page."""
            return round(ay + total - t - h) if in_row else round(ay - total / 2 + t + h / 2)

        # On the canvas: the branch "is it this page", then one row per sub-flow
        is_page = node("compare.equal", x + COL, block_y + ROW, b=number)
        data(shown, "page", is_page, "a")
        branch = node("flow.branch", x + COL, block_y)
        data(is_page, "result", branch, "condition")
        starts.append((branch, block_y))
        # ("plain": boxes, texts and settings run in one chain; a button or a text of the host is a sub-flow of its own)
        subs, row_y, t = [], block_y, 0
        first_plain, plain, plain_x = draw_boxes(None, spec.get("boxes", ()), x + 3 * COL, row_y, screen)
        widest = plain_x
        for row in rows:
            kind, options = row[0], (row[-1] if isinstance(row[-1], dict) else {})
            h = tall(row)
            if kind == "gap":
                t += h
                continue
            if options.get("share"):
                t -= h
            if kind == "text":
                words, color, text_size = row[1], row[2], row[3]
                when = options.get("when")
                at_x = plain_x if not when else x + 4 * COL
                at_y = row_y if not when else block_y + (len(subs) + 1) * ROW
                drawn = node("screen.text", at_x, at_y, text=words, x=ax, y=down(t, LINE * text_size), anchor=p_anchor,
                             size=text_size, color=color)
                if options.get("number"):
                    data(session, options["number"], drawn, "number")
                if when:  # only for the host, a client or who plays alone: branches of its own
                    cond = node("flow.branch", x + 2 * COL + 135, at_y)
                    data(session, "online" if when == "local" else "hosting", cond, "condition")
                    if when == "client":  # not the host, but online
                        online = node("flow.branch", x + 3 * COL, at_y)
                        data(session, "online", online, "condition")
                        flow(cond, online, "false")
                        flow(online, drawn, "true")
                    else:
                        flow(cond, drawn, "true" if when == "hosting" else "false")
                    subs.append((cond, at_y))
                else:
                    plain = flow(plain, drawn) if plain else drawn
                    first_plain = first_plain or drawn
                    plain_x += COL
            elif kind == "setting":
                drawn = node("screen.setting", plain_x, row_y, setting=row[1], x=ax, y=down(t, 30), width=setting_width,
                             height=30, anchor=p_anchor)
                plain = flow(plain, drawn) if plain else drawn
                first_plain = first_plain or drawn
                plain_x += COL
            else:  # a button: -> branch on "Clicked" -> what it does
                label, (what, values) = row[1], row[2]
                at_y = block_y + (len(subs) + 1) * ROW
                if in_row:
                    count, index = len(buttons), buttons.index(row)
                    bx, by = round(ax + (index - (count - 1) / 2) * (width + gap)), down(total - height, height)
                else:
                    bx, by = ax, down(t, height)
                drawn = node("screen.button", x + 3 * COL, at_y, text=label, x=bx, y=by, width=width, height=height,
                             anchor=p_anchor, color=button, size=1)
                clicked = node("flow.branch", x + 4 * COL, at_y)
                data(drawn, "pressed", clicked, "condition")
                flow(drawn, clicked)
                flow(clicked, node(what, x + 5 * COL, at_y, **values), "true")
                subs.append((drawn, at_y))
                if in_row:
                    continue
            widest = max(widest, plain_x)
            t += h
        if first_plain:
            subs.insert(0, (first_plain, row_y))
        hang(branch, "true", subs, x + 2 * COL)
        bottom = block_y + (len(subs) + 1) * ROW
        if frame:
            frame(f"Menü, Seite {number}: {title or 'Einträge'}", x - 20, block_y - 40, max(widest - x, 6 * COL) + 40,
                  bottom - block_y + 20, frame_color)
        block_y = bottom + 80
    hang(event, "out", starts, x + COL)
    return block_y


# ======================================================================================================================
# Run by itself: the runes "Menu" of the five examples, the screen runes of "Runen" and "Sprunglauf", the package
# "Standard"
# ======================================================================================================================
ASSETS = os.path.join(os.path.dirname(__file__), "..", "assets", "projects")
lines, comments = [], []
next_node = [1]


def text(value):
    return '"' + str(value).replace('"', '\\"') + '"'


def node(what, at_x, at_y, /, **values):
    i = next_node[0]
    next_node[0] += 1
    lines.append(f"node {i} {what} {at_x} {at_y}")
    for pin, value in values.items():
        lines.append(f"value {i} {text(pin)} {text(value) if isinstance(value, str) else value}")
    return i


def flow(a, b, out="out"):
    lines.append(f"flow {a} {text(out)} {b}")
    return b


def data(a, out, b, pin):
    lines.append(f"data {a} {text(out)} {b} {text(pin)}")


def frame(title, x, y, w, h, color):
    comments.append(f"comment {len(comments) + 1} {x} {y} {w} {h} {color} {text(title)}")


def write(project, name, head):
    """Writes what was built as the rune NAME of the project (head: its comment and the lines before the graph)."""
    out = os.path.join(ASSETS, project, "runes", name + ".rune")
    os.makedirs(os.path.dirname(out), exist_ok=True)
    with open(out, "w", encoding="utf-8", newline="\n") as f:
        f.write(head + "\n".join(comments) + ("\n" if comments else "") + "\n".join(lines) + ("\n" if lines else ""))
    print(f"{out}: {next_node[0] - 1} nodes, {len(comments)} comments")
    lines.clear()
    comments.clear()
    next_node[0] = 1


def menu(project, about, pages, **look):
    """The rune "Menu" of a project: a screen rune with nothing but the menu. The screen rune of the project uses it."""
    add_menu(node, flow, data, 40, 40, pages, frame=frame, **look)
    write(project, "Menu", "# best3dgame rune (screen; edit it in the editor: asset browser, tab Runes)\n"
          f"# Written by tools/menu_rules.py. The menu of the project (Esc): {about}.\n"
          "# The screen rune of the project uses this rune (its line \"use\"): the event \"Draw the menu\" here runs with it\n"
          "rune 1 screen\nbuiltin 1\n")


def options_pages(title_look, boxes, back, extra=(), texts=("Optionen", "Grafik", "Steuerung", "Zurück"), first=1):
    """The pages "options" (display and sound, plus extra settings) and "graphics" of a game with a world."""
    options, graphics, controls, back_word = texts
    return [dict(title=options, boxes=boxes(0), rows=[
                *[("setting", key) for key in DISPLAY + list(extra)], ("gap", 8),
                ("button", graphics, page(first + 1)), ("button", controls, CONTROLS), ("button", back_word, page(back))],
                 **title_look),
            dict(title=graphics, boxes=boxes(1), rows=[
                *[("setting", key) for key in GRAPHICS], ("gap", 8), ("button", back_word, page(first))], **title_look)]


def main():
    # --- TicTacToe: in the middle on the ground of the board, in its colors; a game on the screen has only the
    # settings of the display and the sound
    ink, faint, pale = "#DCE8EA", "#7FA0AC", "#F2D8A0"
    menu("tictactoe", "in the middle on the ground of the board; only the settings of display and sound", [
        dict(title="Pause", title_color=pale, rows=[
            ("text", "{world}", faint, 1), ("gap", 10),
            ("button", "Weiter", CONTINUE), ("button", "Optionen", page(1)), ("button", "Verbindung", page(2)),
            ("button", "Verlassen", LEAVE), ("button", "Spiel beenden", QUIT)]),
        dict(title="Optionen", title_color=pale, rows=[
            *[("setting", key) for key in DISPLAY], ("gap", 8), ("button", "Zurück", page(0))]),
        dict(title="Verbindung", title_color=pale, rows=connection_rows(ink, faint)),
    ], colors=dict(text=ink, accent="#8FD0C8", field="#0E1A20", border="#3A5560"), button="#26363F", anchor=5,
         ground="#14232B", dim=0.94, size=(260, 40), gap=10, frame_color=3)

    # --- Rennen: a dark strip at the left edge with a red line, as on a starting grid
    chalk, grey = "#F4F0E6", "#C8B890"

    def grid(width):
        return [dict(x=0, y=0, width=width, height=10, anchor=7, color="#14161A", opacity=0.95, full_height=True),
                dict(x=width, y=0, width=5, height=10, anchor=7, color="#C8443A", opacity=1, full_height=True)]
    menu("rennen", "a dark strip at the left edge with a red line", [
        dict(title="PAUSE", title_size=2.8, boxes=grid(322), rows=[
            ("text", "{world}", grey, 1), ("gap", 10),
            ("button", "Weiterfahren", CONTINUE), ("button", "Optionen", page(1)), ("button", "Verbindung", page(3)),
            ("button", "Rennen verlassen", LEAVE), ("button", "Spiel beenden", QUIT)]),
        *options_pages(dict(title_size=2.2), lambda _: grid(492), 0, ["screen_shake"],
                       ("OPTIONEN", "GRAFIK", "Steuerung", "Zurück")),
        dict(title="VERBINDUNG", title_size=2.2, boxes=grid(492), rows=connection_rows(chalk, grey)),
    ], colors=dict(text=chalk, accent="#E0564A", field="#101216", border="#4A4E58"), button="#2A2E36", anchor=4,
         at=(36, 0), ground="#000000", dim=0.4, size=(250, 40), gap=10, frame_color=1)

    # --- Verteidigung: a dark wooden board in the middle, the title in gold
    parchment, dim, gold = "#E8E0D0", "#A8A090", "#F2D8A0"

    def board(width, height):
        return [dict(x=0, y=0, width=width + 4, height=height + 4, anchor=5, color="#5A4426", opacity=1),
                dict(x=0, y=0, width=width, height=height, anchor=5, color="#1C150E", opacity=1)]
    menu("verteidigung", "a dark wooden board in the middle, the title in gold", [
        dict(title="Verteidigung", title_color=gold, title_size=2.4, boxes=board(344, 420), rows=[
            ("text", "{world}", dim, 1), ("gap", 10),
            ("button", "Weiter", CONTINUE), ("button", "Charakter und Tasche", CHARACTER),
            ("button", "Optionen", page(1)), ("button", "Verbindung", page(3)), ("button", "Verlassen", LEAVE),
            ("button", "Spiel beenden", QUIT)]),
        *options_pages(dict(title_color=gold), lambda i: board(480, 480 if i else 520), 0,
                       ["screen_shake", "minimap_turns"]),
        dict(title="Verbindung", title_color=gold, boxes=board(480, 300), rows=connection_rows(parchment, dim)),
    ], colors=dict(text=parchment, accent="#E8BE6A", field="#120D09", border="#5A4426"), button="#3A2C1C", anchor=5,
         ground="#000000", dim=0.5, size=(280, 36), gap=8, frame_color=6)

    # --- Runen: a strip at the right edge
    violet, pale = "#E6DCF6", "#A898C8"

    def strip(width):
        return [dict(x=0, y=0, width=width, height=10, anchor=9, color="#1C1630", opacity=0.95, full_height=True),
                dict(x=width, y=0, width=3, height=10, anchor=9, color="#8A6AD0", opacity=1, full_height=True)]
    menu("runen", "a strip at the right edge", [
        dict(title="Runen", title_color="#D8C8F2", boxes=strip(300), rows=[
            ("text", "{world}", pale, 1), ("gap", 10),
            ("button", "Weiter", CONTINUE), ("button", "Charakter", CHARACTER), ("button", "Optionen", page(1)),
            ("button", "Verbindung", page(3)), ("button", "Debug-Leiste", DEBUG), ("button", "Verlassen", LEAVE),
            ("button", "Spiel beenden", QUIT)]),
        *options_pages(dict(title_color="#D8C8F2"), lambda _: strip(500), 0, ["screen_shake", "minimap_turns"]),
        dict(title="Verbindung", title_color="#D8C8F2", boxes=strip(500), rows=connection_rows(violet, pale)),
    ], colors=dict(text=violet, accent="#B090F0", field="#140F22", border="#4A3A6C"), button="#33284C", anchor=6,
         at=(40, 0), ground="#120E1C", dim=0.5, size=(220, 34), gap=8, frame_color=5)

    # ... and its screen rune: a box at the top right with what the rules count, the health as a wide bar
    frame("Jedes Bild: was die Regeln zählen, die Gesundheit als breiter Balken", 20, 0, 5 * COL + 40, 400, 2)
    start = node("screen.frame", 40, 40)
    box = node("screen.box", 40 + COL, 40, x=12, y=178, width=210, height=62, anchor=9, color="#101418", opacity=0.65)
    defeated = node("screen.text", 40 + 2 * COL, 40, text="Besiegt: {}", x=24, y=188, anchor=9, size=1, color="#F2D8A0")
    data(node("screen.value", 40 + 2 * COL, 280, name="Besiegt"), "value", defeated, "number")
    healed = node("screen.text", 40 + 3 * COL, 40, text="Heilungen: {}", x=24, y=212, anchor=9, size=1, color="#9FE8B0")
    data(node("screen.value", 40 + 3 * COL, 280, name="Heilungen"), "value", healed, "number")
    bar = node("screen.bar", 40 + 4 * COL, 40, x=0, y=118, width=260, height=10, anchor=2, color="#C8443A")
    data(node("screen.health", 40 + 4 * COL, 280), "share", bar, "share")
    for a, b in ((start, box), (box, defeated), (defeated, healed), (healed, bar)):
        flow(a, b)
    write("runen", "Hud", "# best3dgame rune (screen; edit it in the editor: asset browser, tab Runes)\n"
          "# Written by tools/menu_rules.py. Draws on top of the built-in HUD: a box at the top right with what the rules\n"
          "# count, and the health as a wide bar. The menu (Esc) is the rune \"Menu\", which this one uses\n"
          "rune 1 screen\nbuiltin 1\nuse \"Menu\"\n")

    # --- Sprunglauf: a band at the bottom with the entries side by side, its other pages a board in the middle
    white, sky = "#F4F8FF", "#A8C8E8"
    blue = [dict(x=0, y=0, width=484, height=444, anchor=5, color="#F2C84A", opacity=1),
            dict(x=0, y=0, width=480, height=440, anchor=5, color="#102A44", opacity=1)]
    menu("sprunglauf", "a band at the bottom with the entries side by side", [
        dict(title="Pause", title_color="#F2C84A", title_size=2.6, row=True, anchor=2, at=(0, 26), size=(150, 44),
             boxes=[dict(x=0, y=0, width=10, height=160, anchor=1, color="#102A44", opacity=0.95, full_width=True),
                    dict(x=0, y=160, width=10, height=3, anchor=1, color="#F2C84A", opacity=1, full_width=True)],
             rows=[("gap", 12), ("button", "Weiter", CONTINUE), ("button", "Optionen", page(1)),
                   ("button", "Verbindung", page(3)), ("button", "Verlassen", LEAVE), ("button", "Beenden", QUIT)]),
        *options_pages(dict(title_color="#F2C84A"), lambda _: blue, 0),
        dict(title="Verbindung", title_color="#F2C84A", boxes=blue, rows=connection_rows(white, sky)),
    ], colors=dict(text=white, accent="#F2C84A", field="#0A1E32", border="#3C6E9C"), button="#2C5E8A", anchor=5,
         ground="#0C1C30", dim=0.5, size=(240, 36), gap=8, frame_color=4)
    write("sprunglauf", "Hud", "# best3dgame rune (screen; edit it in the editor: asset browser, tab Runes)\n"
          "# Written by tools/menu_rules.py. The game draws its built-in HUD; the menu (Esc) is the rune \"Menu\", which\n"
          "# this one uses\n"
          "rune 1 screen\nbuiltin 1\nuse \"Menu\"\n")

    # --- The package "Standard": the look of the engine (dark panel, gold), English with a German language file.
    # "Menu" = what a project gets that draws no menu; "FreePlay" = the screen of a world without a project
    light, soft, amber = "#F2EBDD", "#B5AA96", "#E8BE6A"

    def panel(width, height):
        return [dict(x=0, y=0, width=width + 2, height=height + 2, anchor=5, color="#5A4632", opacity=1),
                dict(x=0, y=0, width=width, height=height, anchor=5, color="#0C0A08", opacity=1)]
    standard = dict(colors=dict(text=light, accent=amber, field="#0B0907", border="#5A4632"), button="#2A2118",
                    anchor=5, ground="#000000", dim=0.41, size=(300, 32), gap=8, frame_color=6)
    english = ("Options", "Graphics", "Controls", "Back")

    def standard_pages(entries, height):
        return [dict(title="Pause", title_size=2.4, boxes=panel(380, height), rows=[
                    ("text", "{world}", soft, 1), ("gap", 10), *entries]),
                *options_pages(dict(title_size=2.2), lambda i: panel(480, 470 if i else 510), 0,
                               ["screen_shake", "minimap_turns"], english),
                dict(title="Connection", title_size=2.2, boxes=panel(480, 300),
                     rows=connection_rows(light, soft, words=ENGLISH))]
    for name, entries, height, about in [
            ("Menu", [("button", "Continue", CONTINUE), ("button", "Options", page(1)), ("button", "Connection", page(3)),
                      ("button", "Leave", LEAVE), ("button", "Quit the game", QUIT)], 330,
             "# The plain menu (Esc) of the engine as a rune: what a project gets whose screen rune draws none. Use it in\n"
             "# your own (project.txt: use \"Standard\"; the screen rune: use \"@Standard/Menu\") or copy it and change it\n"),
            ("FreePlay", [("button", "Continue", CONTINUE), ("button", "Character", CHARACTER),
                          ("button", "Options", page(1)), ("button", "Connection", page(3)),
                          ("button", "Debug panel", DEBUG), ("button", "Leave", LEAVE), ("button", "Quit the game", QUIT)],
             410, "# The screen of free play (a world without a project): the built-in HUD and its menu (Esc)\n")]:
        add_menu(node, flow, data, 40, 40, standard_pages(entries, height), frame=frame, **standard)
        write("standard", name, "# best3dgame rune (screen; edit it in the editor: asset browser, tab Runes)\n"
              "# Written by tools/menu_rules.py, part of the built-in package \"Standard\". English; lang/de.txt beside the\n"
              "# runes says the texts in German.\n" + about + "rune 1 screen\nbuiltin 1\n")
    german = {"Pause": "Pause", "Continue": "Weiterspielen", "Character": "Charakter", "Options": "Optionen",
              "Graphics": "Grafik", "Controls": "Steuerung", "Connection": "Verbindung", "Debug panel": "Debug-Leiste",
              "Leave": "Verlassen", "Quit the game": "Spiel beenden", "Back": "Zurück",
              **{ENGLISH[key]: GERMAN[key] for key in ENGLISH}}
    out = os.path.join(ASSETS, "standard", "lang", "de.txt")
    os.makedirs(os.path.dirname(out), exist_ok=True)
    with open(out, "w", encoding="utf-8", newline="\n") as f:
        f.write("# best3dgame language file of a project: the texts its screen runes draw, in German\n"
                "# (written by tools/menu_rules.py; lines \"English\" = \"Translation\", as assets/lang)\n")
        for english_text, german_text in german.items():
            if english_text != german_text:
                f.write(f"{text(english_text)} = {text(german_text)}\n")
    print(out)


if __name__ == "__main__":
    main()
