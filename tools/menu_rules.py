#!/usr/bin/env python3
"""The menus of the built-in example projects: every project draws its own (event "Draw the menu" of its screen rune).

A menu is a part of the screen rune like any other - a ground, a title, buttons, and behind every button a branch on
its output "Clicked" with what the entry does (nodes of the category Menu). Its pages - the entries, the options, the
connection - are drawn behind a comparison with "Page of the menu"; the options are rows "Draw a setting" with the
settings of the program this game needs (a game on the screen has no shadows to set). It can all be edited in the
editor. This script only saves writing the same nodes five times by hand:

  - add_menu() appends a menu to the graph that is being written. Its buttons, its rows of settings and the connection
    are building blocks: runes of the package "Standard" that are run with values (node "Run a rune") - "Entry",
    "DisplayOptions", "GraphicsOptions", "Connection" (standard_parts writes them).
  - Run by itself it writes the rune "Menu" of each of the five examples - a screen rune with nothing but the menu,
    which the screen rune of the project uses (line "use") -, the screen runes "Hud" of "Runen" and "Sprunglauf", and
    the built-in package "Standard" (assets/packages/standard): the plain menu for a project that draws none, in
    English with a German language file. Build afterwards.

    python tools/menu_rules.py

The engine brings no menu of a game: only pages every program needs alike and that a project may open (the key
bindings, the bag). The looks differ on purpose - a menu belongs to its game. The words of the menus are English and
those of the package "Standard", whose language file says them in German: so a menu is in one language, whichever the
player chose (the names and the HUD of the examples stay German: they are the content of these projects).
"""
import os

COL, ROW = 270, 120  # units between two nodes side by side and between two rows of the menu on the canvas
LINE = 16            # height of a line of text of the size 1 in units of the interface (Overlay::kLineHeight)
STEP = 34            # from one row of settings to the next (a row is 30 high)
PACKAGE = "@Standard/"  # the building blocks of the menus are runes of the built-in package "Standard"

# What a button does: the node that hangs at the flow pin "Clicked" of the building block "Entry" (see
# standard_parts), and its page
CONTINUE, LEAVE, QUIT = ("screen.close_menu", None), ("screen.leave", None), ("screen.quit", None)
# ... a page the engine brings ("Open a page of the game")
CHARACTER, DEBUG = ("screen.open_page", 3), ("screen.open_page", 4)
# ... the page of the key bindings: add_menu adds it to a menu that has this button (the building block "Keys"), as
# its page KEYS_PAGE, with "Back" to the page of the button
KEYS_PAGE = 50
CONTROLS = ("screen.show_menu_page", KEYS_PAGE)
DROP = 190  # units on the canvas from a node "Run a rune: Entry" down to what its click does


def page(number):
    """A button that shows this page of the menu (0 = the first)."""
    return ("screen.show_menu_page", number)


# ... of a title screen (event "Draw the title screen"): play alone, play so that others can join, join a server
PLAY, PLAY_OPEN = ("screen.start_world", dict(open=0)), ("screen.start_world", dict(open=1))
# ... always a new world (the next free name), with what the title chose for the settings of the project
PLAY_NEW, PLAY_NEW_OPEN = ("screen.start_world", dict(open=0, new=1)), ("screen.start_world", dict(open=1, new=1))
FIELD_HEIGHT = 30  # a text field (row "field")


def join(field):
    """A button that connects to the address typed into the text field of this name."""
    return ("screen.join_server", dict(field=field))


# The settings of the program by what they are for (keys of the node "Draw a setting")
DISPLAY = ["language", "display_mode", "vsync", "max_fps", "background_fps", "interface_size", "volume"]
FIGURE = ["screen_shake", "minimap_turns"]  # ... of a game with a figure in a world (the pin "Extras" counts them)
# (the color grading is only on the options page of the engine: ten rows are what fits; only what the game on the screen has
# takes a row - "plants" exists for a ground in depth alone, there the rows stand a little closer: GRAPHICS_ROWS of space)
GRAPHICS_ROWS = 10
GRAPHICS = ["graphics_quality", "render_scale", "shader_detail", "antialiasing", "shadows", "water_reflection", "clouds",
            "light_shafts", "plants", "bloom", "occlusion"]
NO_GRAPHICS = "The picture of this game is simple: there is nothing to choose for its graphics."
CONNECTION_HEIGHT = 130  # units the building block "Connection" needs

# Rows of a page (from top to bottom):
#   ("text", words, color, size)     a line
#   ("button", label, what)          what = CONTINUE, page(1), ... - the building block "Entry"
#   ("press", label, name, number)   a button the rules hear: "Player pressed a button" with this name and number
#   ("display", extras)              the settings of display and sound, plus the first `extras` of FIGURE
#   ("graphics",)                    the settings of the graphics of a world
#   ("connection", color, dim)       who hosts, the addresses for friends, the players, the host's switch
#   ("field", name, label)           a text field the player types into ("Draw a text field"; join(name) reads it)
#   ("setting", key)                 one row "Draw a setting" ("world:NAME" on a title: a setting of the project)
#   ("saves", count, color)          a title: a button for each of `count` saved worlds of the project (last played
#                                    first), a click plays it on ("Saved worlds", "Continue a world"); below them "More
#                                    saved games" when there are more (it shows the next ones), a line in `color` when
#                                    there is none yet
#   ("open",)                        a title: a switch "Others can join" - a saved world the row "saves" plays on is
#                                    hosted then
#   ("delete", page)                 a title: a switch "Delete a game ..." - while it is on, a click on a saved world
#                                    of the row "saves" shows that page (its row "confirm") instead of playing it
#   ("confirm", color, back)         a title: "Delete ... for good?" in `color`, the buttons "Delete" and "Keep it";
#                                    both lead to the page `back`
#   ("choose", "race"|"side", count, color)
#                                    a button for each of the first `count` races (or sides) the project offers, a click
#                                    chooses it ("Races to choose", "Choose a race"), and below a line in `color` which
#                                    one the player has now
#   ("keys",)                        the key bindings (the building block "Keys"; add_menu puts it on a page itself)
#   ("gap", units)

# The texts of the building block "Connection" (the package is English; its language file says them in German)
ENGLISH = dict(hosting="You are hosting {world} · port {port} UDP", internet="Internet (IPv6): {internet}",
               network="Home network: {network}", client="Server {world} · {address} · {} ms",
               local="Singleplayer · {world}", players="Players online: {}")
GERMAN = dict(hosting="Du hostest {world} · Port {port} UDP", internet="Internet (IPv6): {internet}",
              network="Heimnetz: {network}", client="Server {world} · {address} · {} ms", local="Einzelspieler · {world}",
              players="Spieler online: {}")

lines, comments, variables = [], [], []
next_node = [1]


def text(value):
    return '"' + str(value).replace('"', '\\"') + '"'


def node(what, at_x, at_y, /, param=None, **values):
    i = next_node[0]
    next_node[0] += 1
    lines.append(f"node {i} {what} {at_x} {at_y}" + (f" {text(param)}" if param else ""))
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


def pin(name, kind, start, way="in"):
    """A variable of the rune that is a pin for whoever runs it."""
    variables.append(f"variable {text(name)} {kind} {text(start) if kind == 'text' else start} {way}")


def get(name, x, y):
    return node("variable.get", x, y, param=name)


def var(name):
    """A number variable of the rune (once, however often a page asks for it)."""
    line = f"variable {text(name)} number 0"
    if line not in variables:
        variables.append(line)


def add_menu(x, y, pages, *, colors, button, ground="#000000", dim=0.45, boxes=(), anchor=5, at=(0, 0),
             size=(240, 36), gap=8, setting_width=420, frame_color=3, package=PACKAGE, event="screen.menu"):
    """Appends a menu to the graph being written, from x, y on the canvas downwards. Returns the y below it.

    pages:   one dict per page of the menu, page 0 first: title, title_size, title_color, rows (see above), and for a
             page that differs from the rest anchor, at, row, boxes, size.
    colors:  text, accent, field, border - the pins of "Colors of the menu"; button = the ground of the buttons.
    anchor:  where the menu sits, as on the number pad. A column below the title: 4 = left, 5 = center, 6 = right
             (around the middle of the height). A page with row=True: its buttons side by side at the bottom
             (anchor 2), the rest above them.
    at:      (x, y) in units of the interface: x = distance from the edge of the anchor (center: offset to the right),
             y = a column moves down by it, a row stands that far above the lower edge.
    ground:  color of the box over the whole picture, dim its opacity. boxes: more boxes behind the menu, each the pins
             of "Draw box" (or of "Draw image", with "image"); "full_height": True makes one as high as the screen (a
             strip at the side), "full_width" as wide.
    package: where the building blocks are: "@Standard/" for a project that uses the package, "" inside the package.
    event:   "screen.menu" (Esc in a match) or "screen.title" (the first screen of a game started alone).
    """
    what_it_is = "Titelbildschirm" if event == "screen.title" else "Menü (Esc)"
    short = "Titel" if event == "screen.title" else "Menü"
    def hang(source, out, starts, sx):
        """Runs all these flows - (first node, y on the canvas) - from one output: sequences of three."""
        if len(starts) == 1:
            flow(source, starts[0][0], out)
            return
        sequence = node("flow.sequence", sx, starts[0][1])
        flow(source, sequence, out)
        for index, (first, _) in enumerate(starts[:2] if len(starts) > 3 else starts):
            flow(sequence, first, f"then{index + 1}")
        if len(starts) > 3:
            hang(sequence, "then3", starts[2:], sx)

    def draw_boxes(some, bx, by, screen):
        """A chain of "Draw box". Returns (first, last, the x after it)."""
        first = last = None
        for pins in some:  # (a dict with "image": a picture of the project instead of a box, e.g. behind a title)
            box = node("screen.image" if "image" in pins else "screen.box", bx, by,
                       **{k: v for k, v in pins.items() if not k.startswith("full_")})
            if pins.get("full_height"):
                data(screen, "height", box, "height")
            if pins.get("full_width"):
                data(screen, "width", box, "width")
            last = flow(last, box) if last else box
            first = first or box
            bx += COL
        return first, last, bx

    event = node(event, x, y)
    # Every picture: the colors, a box as large as the screen, the boxes of the look
    look = node("screen.colors", x + 2 * COL, y, **colors)
    screen = node("screen.size", x + 3 * COL, y + ROW)
    over = node("screen.box", x + 3 * COL, y, x=0, y=0, anchor=7, color=ground, opacity=dim)
    data(screen, "width", over, "width")
    data(screen, "height", over, "height")
    flow(look, over)
    first, last, _ = draw_boxes(boxes, x + 4 * COL, y, screen)
    if first:
        flow(over, first)
    shown = node("screen.menu_page", x, y + 2 * ROW)
    frame(f"{what_it_is}: Farben und Grund, dann die Seite", x - 20, y - 40, (5 + len(boxes)) * COL, 3 * ROW, frame_color)

    # A button CONTROLS: the page of the keys, in the look of the page of the button, "Back" to it
    pages = list(pages)
    for number, spec in enumerate(list(pages)):
        controls = next((r for r in spec["rows"] if r[0] == "button" and r[2] == CONTROLS), None)
        if controls:
            back_word = [r for r in spec["rows"] if r[0] == "button"][-1][1]
            keys_page = {k: v for k, v in spec.items() if k not in ("rows", "title")}
            pages.append(dict(keys_page, number=KEYS_PAGE, title=controls[1],
                              rows=[("setting", "mouse_sensitivity"), ("setting", "mouse_vertical"), ("setting", "vibration"), ("gap", 4),
                                    ("keys",), ("gap", 8), ("button", back_word, page(number))]))
            # (a board in the middle made for a page with fewer rows grows with its frame)
            need = round(LINE * spec.get("title_size", 2.2) + 6 + 8 + 3 * STEP + 4 + KEYS_HEIGHT + 8 + size[1] + gap + 8)
            boards = [b["height"] for b in spec.get("boxes", ()) if b.get("anchor") == 5 and not b.get("full_height")]
            if boards and min(boards) < need:
                pages[-1]["boxes"] = [dict(b, height=b["height"] + need - min(boards)) if b.get("anchor") == 5 else b
                                      for b in spec["boxes"]]
            break
    starts = [(look, y)]
    block_y = y + 3 * ROW + 80
    for number, spec in enumerate(pages):
        number = spec.get("number", number)
        p_anchor, (ax, ay) = spec.get("anchor", anchor), spec.get("at", at)
        in_row = spec.get("row", False)
        width, height = spec.get("size", size)
        rows = list(spec["rows"])
        title = spec.get("title", "")
        if title:
            rows.insert(0, ("text", title, spec.get("title_color", colors["text"]), spec.get("title_size", 2.2)))
            rows.insert(1, ("gap", 8))

        def tall(row):  # how high a row is; the buttons of a page with row=True stand side by side on one
            kind = row[0]
            if kind == "text":
                return LINE * row[3] + 6
            if kind in ("button", "press"):
                return height + gap
            if kind == "display":
                return (len(DISPLAY) + row[1]) * STEP
            if kind == "graphics":
                return GRAPHICS_ROWS * STEP
            if kind == "connection":
                return CONNECTION_HEIGHT
            if kind == "keys":
                return KEYS_HEIGHT
            if kind == "field":
                return FIELD_HEIGHT + gap
            if kind == "setting":
                return STEP
            if kind == "saves":
                return (row[1] + 1) * (height + gap)
            if kind in ("open", "delete"):
                return height + gap
            if kind == "confirm":
                return LINE + 6 + 2 * (height + gap)
            if kind == "choose":
                return row[2] * (height + gap) + LINE + 6
            return row[1]
        buttons = [r for r in rows if r[0] == "button"]
        total = sum(tall(r) for r in rows if not (in_row and r[0] == "button")) + (height if in_row else 0)

        def down(t, h):
            """"y" of a thing of the height h whose top edge lies t units below the top of the page."""
            return round(ay + total - t - h) if in_row else round(ay - total / 2 + t + h / 2)

        # On the canvas: the branch "is it this page", then its rows as one chain to the right
        is_page = node("compare.equal", x + COL, block_y + ROW, b=number)
        data(shown, "page", is_page, "a")
        branch = node("flow.branch", x + COL, block_y)
        data(is_page, "result", branch, "condition")
        starts.append((branch, block_y))
        first, last, at_x = draw_boxes(spec.get("boxes", ()), x + 2 * COL, block_y, screen)
        t, after = 0, "out"  # (the flow pin of the last row that leads on: a repeat goes on at "done")
        for row in rows:
            kind, h = row[0], tall(row)
            if kind == "gap":
                t += h
                continue
            if kind == "text":
                drawn = node("screen.text", at_x, block_y, text=row[1], x=ax, y=down(t, LINE * row[3]), anchor=p_anchor,
                             size=row[3], color=row[2])
            elif kind == "button":
                if in_row:
                    count, index = len(buttons), buttons.index(row)
                    bx, by = round(ax + (index - (count - 1) / 2) * (width + gap)), down(total - height, height)
                else:
                    bx, by = ax, down(t, height)
                drawn = node("flow.run_rune", at_x, block_y, param=package + "Entry", Text=row[1], X=bx, Y=by,
                             Width=width, Height=height, Anchor=p_anchor, Color=button)
                what, shows = row[2]  # what the click does: a node at the flow pin "Clicked" of the building block
                does = node(what, at_x, block_y + DROP,
                            **({} if shows is None else shows if isinstance(shows, dict) else {"page": shows}))
                flow(drawn, does, "exit:Clicked")
            elif kind == "press":  # "Draw button" with a name: the click goes to the rules of the match
                drawn = node("screen.button", at_x, block_y, name=row[2], number=row[3], text=row[1], x=ax,
                             y=down(t, height), width=width, height=height, anchor=p_anchor, color=button)
            elif kind == "field":
                drawn = node("screen.text_field", at_x, block_y, name=row[1], text=row[2], x=ax, y=down(t, FIELD_HEIGHT),
                             width=setting_width, height=FIELD_HEIGHT, anchor=p_anchor)
            elif kind == "setting":
                drawn = node("screen.setting", at_x, block_y, setting=row[1], x=ax, y=down(t, 30), width=setting_width,
                             height=30, anchor=p_anchor)
            elif kind == "display":
                drawn = node("flow.run_rune", at_x, block_y, param=package + "DisplayOptions", X=ax, Y=down(t, 30),
                             Width=setting_width, Anchor=p_anchor, Extras=row[1])
            elif kind == "graphics":
                drawn = node("flow.run_rune", at_x, block_y, param=package + "GraphicsOptions", X=ax, Y=down(t, 30),
                             Width=setting_width, Anchor=p_anchor)
            elif kind == "keys":  # (Y: the middle of its first row, 28 high; the text dim: a third toward the field)
                ink, ground = colors["text"], colors["field"]
                dim_ink = "#" + "".join(f"{round(int(ink[i:i + 2], 16) * 0.68 + int(ground[i:i + 2], 16) * 0.32):02X}"
                                        for i in (1, 3, 5))
                drawn = node("flow.run_rune", at_x, block_y, param=package + "Keys", X=ax, Y=down(t, 28), Width=setting_width, Anchor=p_anchor, Color=button,
                             Text=ink, Dim=dim_ink, Accent=colors["accent"])
            elif kind == "saves":  # a button per saved world: "Entry" with {save} and the place as its number
                var("SavesFrom")  # (the place before the first button: "More saved games" moves it on)
                var("SavesOpen")  # (1: the row "open" is on - the world is hosted)
                deleting = next((r[1] for r in rows if r[0] == "delete"), None)  # (the page that asks, or none)
                n, step = row[1], height + gap
                saves = node("screen.saves", at_x, block_y + ROW)
                raw = get("SavesFrom", at_x, block_y + 4 * ROW)  # (worlds gone meanwhile: from the first again)
                inside = node("compare.less", at_x + COL, block_y + 4 * ROW)
                data(raw, "value", inside, "a")
                data(saves, "count", inside, "b")
                start = node("math.select", at_x, block_y + 3 * ROW, otherwise=0)
                data(inside, "result", start, "condition")
                data(raw, "value", start, "if_true")
                left = node("math.sub", at_x, block_y + 2 * ROW)
                data(saves, "count", left, "a")
                data(start, "result", left, "b")
                fewer = node("math.min", at_x + COL, block_y + 2 * ROW, b=n)
                data(left, "result", fewer, "a")
                drawn = node("flow.repeat", at_x, block_y)
                data(fewer, "result", drawn, "count")
                place = node("math.add", at_x + COL, block_y + 3 * ROW)
                data(drawn, "index", place, "a")
                data(start, "result", place, "b")
                by = node("math.mul", at_x + COL, block_y + ROW, b=step)
                data(drawn, "index", by, "a")
                y_of = node("math.add", at_x + 2 * COL, block_y + ROW, b=down(t, height) - step)
                data(by, "result", y_of, "a")
                entry = node("flow.run_rune", at_x + COL, block_y, param=package + "Entry", Text="{save}", X=ax,
                             Width=width, Height=height, Anchor=p_anchor, Color=button)
                data(place, "result", entry, "Number")
                data(y_of, "result", entry, "Y")
                flow(drawn, entry, "loop")
                go = node("screen.continue_world", at_x + COL, block_y + DROP)
                data(place, "result", go, "place")
                if deleting:  # (the switch "Delete a game" is on: the click asks on the page of the row "confirm")
                    var("SavesDelete")
                    var("SavesChosen")
                    delete_on = node("compare.greater", at_x + 2 * COL, block_y + 3 * ROW, b=0)
                    data(get("SavesDelete", at_x + 2 * COL, block_y + 4 * ROW), "value", delete_on, "a")
                    ask = node("flow.branch", at_x + COL, block_y + DROP - ROW)
                    data(delete_on, "result", ask, "condition")
                    flow(entry, ask, "exit:Clicked")
                    chosen = node("variable.set", at_x + 2 * COL, block_y + DROP - ROW, param="SavesChosen")
                    data(place, "result", chosen, "value")
                    flow(ask, chosen, "true")
                    flow(chosen, node("screen.show_menu_page", at_x + 3 * COL, block_y + DROP - ROW, page=deleting))
                    flow(ask, go, "false")
                hosted = node("compare.greater", at_x + 2 * COL, block_y + DROP + ROW, b=0)  # (a number: on = 1)
                data(get("SavesOpen", at_x + 2 * COL, block_y + DROP + 2 * ROW), "value", hosted, "a")
                data(hosted, "result", go, "open")
                if not deleting:
                    flow(entry, go, "exit:Clicked")
                at_x += 2 * COL
                # after the buttons: a line while there is no saved world, "More saved games" while there are more
                then = node("flow.sequence", at_x, block_y + DROP)
                flow(drawn, then, "done")
                none = node("compare.equal", at_x, block_y + DROP + 2 * ROW, b=0)
                data(saves, "count", none, "a")
                empty = node("flow.branch", at_x + COL, block_y + DROP)
                data(none, "result", empty, "condition")
                flow(then, empty, "then1")
                flow(empty, node("screen.text", at_x + 2 * COL, block_y + DROP, text="No saved games yet.", x=ax,
                                 y=down(t, LINE), anchor=p_anchor, size=1, color=row[2]), "true")
                many = node("compare.greater", at_x, block_y + DROP + 3 * ROW, b=n)
                data(saves, "count", many, "a")
                more = node("flow.branch", at_x + COL, block_y + DROP + ROW)
                data(many, "result", more, "condition")
                flow(then, more, "then2")
                button_more = node("flow.run_rune", at_x + 2 * COL, block_y + DROP + ROW, param=package + "Entry",
                                   Text="More saved games", X=ax, Y=down(t + n * step, height), Width=width,
                                   Height=height, Anchor=p_anchor, Color=button)
                flow(more, button_more, "true")
                ahead = node("math.add", at_x + 3 * COL, block_y + DROP + 3 * ROW, b=n)  # the next ones, or the first
                data(start, "result", ahead, "a")
                still = node("compare.less", at_x + 3 * COL, block_y + DROP + 4 * ROW)
                data(ahead, "result", still, "a")
                data(saves, "count", still, "b")
                wrap = node("math.select", at_x + 4 * COL, block_y + DROP + 3 * ROW, otherwise=0)
                data(still, "result", wrap, "condition")
                data(ahead, "result", wrap, "if_true")
                move_on = node("variable.set", at_x + 3 * COL, block_y + DROP + ROW, param="SavesFrom")
                data(wrap, "result", move_on, "value")
                flow(button_more, move_on, "exit:Clicked")
                at_x += 4 * COL
            elif kind in ("open", "delete"):  # a switch: two buttons of "Entry", one shown, each turns it over
                name = "SavesOpen" if kind == "open" else "SavesDelete"
                var(name)
                is_open = get(name, at_x, block_y + 2 * ROW)
                on = node("compare.greater", at_x, block_y + ROW, b=0)
                data(is_open, "value", on, "a")
                drawn = node("flow.sequence", at_x, block_y)
                shows = node("flow.branch", at_x + COL, block_y)
                data(on, "result", shows, "condition")
                flow(drawn, shows, "then1")
                labels = ("Others can join: yes", "Others can join: no") if kind == "open" else \
                    ("Cancel deleting", "Delete a game ...")
                for out, label, value, dy in (("true", labels[0], 0, 0), ("false", labels[1], 1, DROP)):
                    switch = node("flow.run_rune", at_x + 2 * COL, block_y + dy, param=package + "Entry", Text=label,
                                  X=ax, Y=down(t, height), Width=width, Height=height, Anchor=p_anchor, Color=button)
                    flow(shows, switch, out)
                    flow(switch, node("variable.set", at_x + 3 * COL, block_y + dy, param=name, value=value),
                         "exit:Clicked")
                at_x += 3 * COL
            elif kind == "confirm":  # "Delete {save} for good?" and two buttons, both back to the list
                var("SavesDelete")
                var("SavesChosen")
                which = get("SavesChosen", at_x, block_y + 2 * ROW)
                drawn = node("screen.text", at_x, block_y, text="Delete {save} for good?", x=ax, y=down(t, LINE),
                             anchor=p_anchor, size=1, color=row[1])
                data(which, "value", drawn, "number")
                last_button = drawn
                for i, label in enumerate(("Delete", "Keep it")):
                    button_y = down(t + LINE + 6 + i * (height + gap), height)
                    choice = node("flow.run_rune", at_x + (i + 1) * COL, block_y, param=package + "Entry", Text=label,
                                  X=ax, Y=button_y, Width=width, Height=height, Anchor=p_anchor, Color=button)
                    flow(last_button, choice)
                    last_button = choice
                    done = node("variable.set", at_x + (i + 1) * COL, block_y + DROP, param="SavesDelete", value=0)
                    if label == "Delete":
                        gone = node("screen.delete_world", at_x + (i + 1) * COL, block_y + DROP + ROW)
                        data(get("SavesChosen", at_x + (i + 1) * COL, block_y + DROP + 2 * ROW), "value", gone, "place")
                        flow(choice, gone, "exit:Clicked")
                        flow(gone, done)
                    else:
                        flow(choice, done, "exit:Clicked")
                    flow(done, node("screen.show_menu_page", at_x + (i + 1) * COL + COL // 2, block_y + DROP + 3 * ROW,
                                    page=row[2]))
                at_x += 3 * COL
            elif kind == "choose":  # a button per race or side: "Entry" with {race} / {side} and its place
                race = row[1] == "race"
                offered = node("screen.races" if race else "screen.sides", at_x, block_y + ROW)
                fewer = node("math.min", at_x, block_y + 2 * ROW, b=row[2])
                data(offered, "count", fewer, "a")
                drawn = node("flow.repeat", at_x, block_y)
                data(fewer, "result", drawn, "count")
                step = height + gap
                by = node("math.mul", at_x + COL, block_y + ROW, b=step)
                data(drawn, "index", by, "a")
                y_of = node("math.add", at_x + COL, block_y + 2 * ROW, b=down(t, height) - step)
                data(by, "result", y_of, "a")
                entry = node("flow.run_rune", at_x + COL, block_y, param=package + "Entry",
                             Text="{race}" if race else "{side}", X=ax, Width=width, Height=height, Anchor=p_anchor,
                             Color=button)
                data(drawn, "index", entry, "Number")
                data(y_of, "result", entry, "Y")
                flow(drawn, entry, "loop")
                go = node("screen.choose_race" if race else "screen.choose_side", at_x + COL, block_y + DROP)
                data(drawn, "index", go, "place")
                flow(entry, go, "exit:Clicked")
                at_x += COL
                # below the buttons: which one the player has now
                own = node("screen.text", at_x + COL, block_y, text="You play as {race}." if race else
                           "You fight for {side}.", x=ax, y=down(t + row[2] * step, LINE), anchor=p_anchor, size=1,
                           color=row[3])
                data(offered, "own", own, "number")
                then = node("flow.sequence", at_x, block_y + DROP)  # (the line only while there is one: own > 0)
                flow(drawn, then, "done")
                some = node("compare.greater", at_x + COL, block_y + DROP + ROW, b=0)
                data(offered, "own", some, "a")
                shows = node("flow.branch", at_x + COL, block_y + DROP)
                data(some, "result", shows, "condition")
                flow(then, shows, "then1")
                flow(shows, own, "true")
                at_x += COL
            else:  # the connection
                drawn = node("flow.run_rune", at_x, block_y, param=package + "Connection", X=ax, Y=down(t, LINE),
                             Width=setting_width, Anchor=p_anchor, Color=row[1], Dim=row[2])
            last = flow(last, drawn, after) if last else drawn
            after = "out"
            if kind == "choose":  # (the chain goes on after the buttons and the line below them)
                last, after = then, "then2"
            elif kind == "saves":  # (... after the buttons, the line and "More")
                last, after = then, "then3"
            elif kind in ("open", "delete"):
                last, after = drawn, "then2"
            elif kind == "confirm":
                last, after = last_button, "out"
            first = first or drawn
            at_x += COL
            if not (in_row and kind == "button"):
                t += h
        flow(branch, first, "true")
        frame(f"{short}, Seite {number}: {title or 'Einträge'}", x - 20, block_y - 40, max(at_x - x, 6 * COL) + 40,
              DROP + ROW + 20, frame_color)
        block_y += DROP + ROW + 100
    hang(event, "out", starts, x + COL)
    return block_y


# ======================================================================================================================
# Run by itself: the runes "Menu" of the five examples, the screen runes of "Runen" and "Sprunglauf", the package
# "Standard" with the building blocks all of them are made of
# ======================================================================================================================
ASSETS = os.path.join(os.path.dirname(__file__), "..", "assets", "projects")
PACKAGES = os.path.join(os.path.dirname(__file__), "..", "assets", "packages")  # (a package is no project)


def write(project, name, head):
    """Writes what was built as the rune NAME of the project (head: its comment and the lines before the graph)."""
    out = os.path.join(PACKAGES if project == "standard" else ASSETS, project, "runes", name + ".rune")
    os.makedirs(os.path.dirname(out), exist_ok=True)
    body = variables + comments + lines
    with open(out, "w", encoding="utf-8", newline="\n") as f:
        f.write(head + "\n".join(body) + ("\n" if body else ""))
    print(f"{out}: {next_node[0] - 1} nodes, {len(comments)} comments")
    lines.clear()
    comments.clear()
    variables.clear()
    next_node[0] = 1


PART = ("# best3dgame rune (screen; edit it in the editor: asset browser, tab Runes)\n"
        "# Written by tools/menu_rules.py, a building block of the built-in package \"Standard\": another screen rune runs\n"
        "# it with the node \"Run a rune\" - its variables marked \"in\" are the pins there.\n")


def lines_rune():
    """Lines: the messages of the game and the chat at the bottom left (the newest at the bottom, each line above the
    one before: "Draw a line of the game" says the height it took) and, while the key of the list is held, the list of
    the players in a panel at the top - as the game drew them itself (parts 6 to 8; 12 keeps the line where the chat
    is typed)."""
    variables.append('variable "Y" number 0')
    variables.append('variable "People" number 0')
    # A screen that draws its own list (a table of scores) declares this variable with 1: the runes it uses share it
    variables.append('variable "Own player list" number 0')
    accent, dim = "#E8BE6A", "#9A9284"
    start = node("screen.frame", 40, 60)
    of = node("screen.lines", 40, 300)
    size = node("screen.size", 40, 520)
    # The messages from where the game says they end, upwards
    from_bottom = node("variable.set", 40 + COL, 60, param="Y")
    data(of, "bottom", from_bottom, "value")
    flow(start, from_bottom)
    wide = node("math.mul", 40 + COL, 520, b=0.42)  # (the chat: 42 % of the screen, at most 520)
    data(size, "width", wide, "a")
    width = node("math.min", 40 + 2 * COL, 520, b=520)
    data(wide, "result", width, "a")
    each_message = node("flow.repeat", 40 + 2 * COL, 60)
    data(of, "messages", each_message, "count")
    flow(from_bottom, each_message)
    message = node("screen.draw_line", 40 + 3 * COL, 60, list=2, x=8, anchor=1)
    data(each_message, "index", message, "place")
    data(get("Y", 40 + 3 * COL, 300), "value", message, "y")
    data(width, "result", message, "width")
    flow(each_message, message, "loop")
    up = node("variable.change", 40 + 4 * COL, 60, param="Y")
    data(message, "height", up, "by")
    flow(message, up)
    # The chat above them: a gap, the line where one types (the game draws it: part 12), then the newest line first
    gap = node("variable.change", 40 + 3 * COL, -140, param="Y", by=8)
    flow(each_message, gap, "done")
    typing = node("flow.branch", 40 + 4 * COL, -140)
    data(of, "typing", typing, "condition")
    flow(gap, typing)
    room = node("variable.change", 40 + 5 * COL, -260, param="Y", by=LINE + 16)
    flow(typing, room, "true")
    each_line = node("flow.repeat", 40 + 6 * COL, -140)
    data(of, "chat", each_line, "count")
    flow(room, each_line)
    flow(typing, each_line, "false")
    chat = node("screen.draw_line", 40 + 7 * COL, -140, list=3, x=8, anchor=1)
    data(each_line, "index", chat, "place")
    data(get("Y", 40 + 7 * COL, -380), "value", chat, "y")
    data(width, "result", chat, "width")
    flow(each_line, chat, "loop")
    higher = node("variable.change", 40 + 8 * COL, -140, param="Y")
    data(chat, "height", higher, "by")
    flow(chat, higher)
    frame("Every picture: the messages of the game from where the game says they end (above health and stamina) "
          "upwards, the chat above them - the newest at the bottom", 20, -420, 9 * COL, 3 * ROW + 300, 2)
    # The list of the players while its key is held: a panel at the top, 420 wide (or the screen less 32)
    held = node("flow.branch", 40 + 3 * COL, 760)
    own = node("compare.equal", 40 + 2 * COL, 880, b=0)
    data(get("Own player list", 40 + COL, 880), "value", own, "a")
    listed = node("compare.and", 40 + 3 * COL, 880)
    data(of, "list", listed, "a")
    data(own, "result", listed, "b")
    data(listed, "result", held, "condition")
    flow(each_line, held, "done")
    narrow = node("math.sub", 40 + 2 * COL, 1000, b=32)
    data(size, "width", narrow, "a")
    panel_w = node("math.min", 40 + 3 * COL, 1000, b=420)
    data(narrow, "result", panel_w, "a")
    rows = node("math.mul", 40 + 2 * COL, 1200, b=LINE + 8)
    data(of, "players", rows, "a")
    panel_h = node("math.add", 40 + 3 * COL, 1200, b=54)
    data(rows, "result", panel_h, "a")
    spare = node("math.sub", 40 + 4 * COL, 1200)
    data(size, "height", spare, "a")
    data(panel_h, "result", spare, "b")
    third = node("math.mul", 40 + 5 * COL, 1200, b=0.35)
    data(spare, "result", third, "a")
    top = node("math.max", 40 + 6 * COL, 1200, b=16)
    data(third, "result", top, "a")
    box = node("screen.box", 40 + 4 * COL, 760, x=0, anchor=8, color="#14100C", opacity=0.94)
    data(panel_w, "result", box, "width")
    data(panel_h, "result", box, "height")
    data(top, "result", box, "y")
    flow(held, box, "true")
    # (its left edge: the middle less half the panel)
    half_screen = node("math.mul", 40 + 4 * COL, 1400, b=0.5)
    data(size, "width", half_screen, "a")
    half_panel = node("math.mul", 40 + 4 * COL, 1560, b=0.5)
    data(panel_w, "result", half_panel, "a")
    left = node("math.sub", 40 + 5 * COL, 1400)
    data(half_screen, "result", left, "a")
    data(half_panel, "result", left, "b")
    text_x = node("math.add", 40 + 6 * COL, 1400, b=14)
    data(left, "result", text_x, "a")
    text_y = node("math.add", 40 + 7 * COL, 1200, b=12)
    data(top, "result", text_y, "a")
    server = node("screen.text", 40 + 5 * COL, 760, text="{server}", anchor=7, color=accent)
    data(text_x, "result", server, "x")
    data(text_y, "result", server, "y")
    flow(box, server)
    # Each player: a row from 40 below the top; the people (not the computer players) are counted for the head
    none = node("variable.set", 40 + 6 * COL, 760, param="People", value=0)
    flow(server, none)
    each = node("flow.repeat", 40 + 7 * COL, 760)
    data(of, "players", each, "count")
    flow(none, each)
    step = node("math.sub", 40 + 7 * COL, 1000, b=1)
    data(each, "index", step, "a")
    down = node("math.mul", 40 + 8 * COL, 1000, b=LINE + 8)
    data(step, "result", down, "a")
    first_row = node("math.add", 40 + 8 * COL, 1200, b=40)
    data(top, "result", first_row, "a")
    row_y = node("math.add", 40 + 9 * COL, 1000)
    data(first_row, "result", row_y, "a")
    data(down, "result", row_y, "b")
    row_w = node("math.sub", 40 + 9 * COL, 1200, b=12)
    data(panel_w, "result", row_w, "a")
    row = node("screen.draw_line", 40 + 8 * COL, 760, list=1, x=0, anchor=8)
    data(each, "index", row, "place")
    data(row_y, "result", row, "y")
    data(row_w, "result", row, "width")
    flow(each, row, "loop")
    who = node("screen.player", 40 + 9 * COL, 500)
    data(each, "index", who, "place")
    computer = node("flow.branch", 40 + 9 * COL, 760)
    data(who, "computer", computer, "condition")
    flow(row, computer)
    one_more = node("variable.change", 40 + 10 * COL, 760, param="People", by=1)
    flow(computer, one_more, "false")
    # The head at the right: "1 player" / "N players"
    right_x = node("math.add", 40 + 9 * COL, 1400, b=14)
    data(left, "result", right_x, "a")
    alone = node("compare.equal", 40 + 10 * COL, 1000, b=1)
    data(get("People", 40 + 10 * COL, 1200), "value", alone, "a")
    which = node("flow.branch", 40 + 11 * COL, 760)
    data(alone, "result", which, "condition")
    flow(each, which, "done")
    for i, (out, words) in enumerate([("true", "{} player"), ("false", "{} players")]):
        count = node("screen.text", 40 + 12 * COL, 640 + i * 2 * ROW, text=words, anchor=9, color=dim)
        data(get("People", 40 + 12 * COL, 640 + i * 2 * ROW + ROW + 60), "value", count, "number")
        data(right_x, "result", count, "x")
        data(text_y, "result", count, "y")
        flow(which, count, out)
    frame("While the key of the list is held (online): a panel at the top with the name of the server, a row per "
          "player and how many people play", 20, 480, 13 * COL, 1200, 3)
    write("standard", "Lines", "# best3dgame rune (screen; edit it in the editor: asset browser, tab Runes)\n"
          "# Written by tools/menu_rules.py, part of the built-in package \"Standard\": the rune \"Basics\" uses it.\n"
          "# The messages of the game, the chat and the list of the players, drawn with \"Draw a line of the game\"\n"
          "rune 2 screen\n")


def actions_rune():
    """Actions: the bar of a match at the bottom right, left of the pouch of resources - a button for gathering,
    crafting and building where the project has them (their key at the top left, their name below), lit while it asks
    for it or is on, pale when the match is over - as the game drew it itself (part 3 draws it for older runes)."""
    variables.append('variable "X" number 0')
    accent, border, text_color = "#E8BE6A", "#5A4632", "#F2EBDD"
    start = node("screen.frame", 40, 60)
    of = node("screen.actions", 40, 300)
    size = node("screen.size", 40, 540)
    # (the boxes stand 66.8 above the bottom: 14 below, the name 12.8 high, 2 between, the box 38 high)
    top = node("math.sub", 40 + COL, 540, b=66.8)
    data(size, "height", top, "a")
    half = node("math.mul", 40 + COL, 700, b=0.5)
    data(size, "width", half, "a")
    begin = node("math.sub", 40 + COL, 300, b=10)
    data(of, "pouch", begin, "a")
    last = flow(start, node("variable.set", 40 + COL, 60, param="X"))
    data(begin, "result", last, "value")
    out = "out"
    x0 = 40 + 2 * COL
    # From the right: build, craft, gather - each 60 wide (its box 38 in the middle), 6 between
    for index, (look, icon, key, label) in enumerate([("build", 3, "{key build}", "Build"),
                                                      ("craft", 2, "{key character}", "Craft"),
                                                      ("gather", 1, "{key use}", "Gather")]):
        y0 = 60 + index * 900
        there = node("compare.greater", x0, y0 + 240, b=0)
        data(of, look, there, "a")
        has = flow(last, node("flow.branch", x0, y0), out)
        data(there, "result", has, "condition")
        # Its width: the box or its name, whichever is wider (as the game did: the name 4 wider than its words)
        words = node("screen.text_width", x0 + COL, y0 - 300, text=label, size=0.8, font=1)
        padded = node("math.add", x0 + COL, y0 - 140, b=4)
        data(words, "width", padded, "a")
        wide = node("math.max", x0 + COL, y0 + 560, b=38)
        data(padded, "result", wide, "a")
        back = node("math.mul", x0 + COL, y0 + 640, b=-1)
        data(wide, "result", back, "a")
        room = flow(has, node("variable.change", x0 + COL, y0, param="X"), "true")
        data(back, "result", room, "by")
        spare = node("math.sub", x0 + COL, y0 + 720, b=38)  # (the box in the middle of its width)
        data(wide, "result", spare, "a")
        inset = node("math.mul", x0 + COL, y0 + 800, b=0.5)
        data(spare, "result", inset, "a")
        left = node("math.add", x0 + COL, y0 + 240)  # (the left edge of the box)
        data(get("X", x0 + COL, y0 + 400), "value", left, "a")
        data(inset, "result", left, "b")
        # Lit (asks for it or is on): an accent edge 2 wide; on: a bronze ground
        asks = node("compare.greater_equal", x0 + 2 * COL, y0 + 240, b=2)
        data(of, look, asks, "a")
        below_off = node("compare.less", x0 + 2 * COL, y0 + 400, b=4)
        data(of, look, below_off, "a")
        lit_now = node("compare.and", x0 + 3 * COL, y0 + 320)
        data(asks, "result", lit_now, "a")
        data(below_off, "result", lit_now, "b")
        lit = flow(room, node("flow.branch", x0 + 2 * COL, y0))
        data(lit_now, "result", lit, "condition")

        def box(source, pin, at_x, at_y, inset, color, opacity, the_size):
            drawn = node("screen.box", at_x, at_y, width=the_size, height=the_size, anchor=7, color=color,
                         opacity=opacity)
            bx = node("math.add", at_x, at_y + 160, b=inset)
            data(left, "result", bx, "a")
            by = node("math.add", at_x, at_y + 240, b=inset)
            data(top, "result", by, "a")
            data(bx, "result", drawn, "x")
            data(by, "result", drawn, "y")
            flow(source, drawn, pin)
            return drawn
        edge_lit = box(lit, "true", x0 + 3 * COL, y0 - 300, 0, accent, 1, 38)
        on = node("compare.equal", x0 + 4 * COL, y0 - 60, b=3)
        data(of, look, on, "a")
        is_on = flow(edge_lit, node("flow.branch", x0 + 4 * COL, y0 - 300))
        data(on, "result", is_on, "condition")
        ground_on = box(is_on, "true", x0 + 5 * COL, y0 - 400, 2, "#6E4424", 0.88, 34)
        ground_hint = box(is_on, "false", x0 + 5 * COL, y0 - 120, 2, "#14100C", 0.78, 34)
        edge = box(lit, "false", x0 + 3 * COL, y0 + 500, 0, border, 1, 38)
        ground = box(edge, "out", x0 + 4 * COL, y0 + 500, 1, "#14100C", 0.78, 36)
        # The icon in the middle of the box, pale when it is not possible now
        picture = node("screen.action_icon", x0 + 6 * COL, y0, icon=icon, size=2, anchor=7)
        ix = node("math.add", x0 + 6 * COL, y0 + 240, b=7)
        data(left, "result", ix, "a")
        iy = node("math.add", x0 + 6 * COL, y0 + 320, b=7)
        data(top, "result", iy, "a")
        data(ix, "result", picture, "x")
        data(iy, "result", picture, "y")
        off = node("compare.equal", x0 + 6 * COL, y0 + 400, b=4)
        data(of, look, off, "a")
        data(off, "result", picture, "faded")
        for drawn in (ground_on, ground_hint, ground):
            flow(drawn, picture)
        # Its key at the top left in the box, its name below it
        key_text = node("screen.text", x0 + 7 * COL, y0, text=key, size=0.8, anchor=7, color=accent)
        kx = node("math.add", x0 + 7 * COL, y0 + 240, b=3)
        data(left, "result", kx, "a")
        ky = node("math.add", x0 + 7 * COL, y0 + 320, b=1)
        data(top, "result", ky, "a")
        data(kx, "result", key_text, "x")
        data(ky, "result", key_text, "y")
        flow(picture, key_text)
        name = node("screen.text", x0 + 8 * COL, y0, text=label, size=0.8, anchor=8, font=1, color=text_color)
        nx = node("math.add", x0 + 8 * COL, y0 + 240, b=19)  # (the middle of the box, from the middle of the screen)
        data(left, "result", nx, "a")
        centered = node("math.sub", x0 + 8 * COL, y0 + 320)
        data(nx, "result", centered, "a")
        data(half, "result", centered, "b")
        ny = node("math.add", x0 + 8 * COL, y0 + 400, b=40)
        data(top, "result", ny, "a")
        data(centered, "result", name, "x")
        data(ny, "result", name, "y")
        flow(key_text, name)
        gap = flow(name, node("variable.change", x0 + 9 * COL, y0, param="X", by=-6))
        # Without it the next one goes on from here; with it after its gap
        nxt = node("flow.sequence", x0 + 10 * COL, y0 + 120)
        flow(has, nxt, "false")
        flow(gap, nxt)
        last, out = nxt, "then1"
    frame("Bottom right, left of the pouch of resources: a button per action the match has, from the right - build, "
          "craft, gather", 20, -460, 13 * COL, 3 * 900 + 200, 2)
    write("standard", "Actions", "# best3dgame rune (screen; edit it in the editor: asset browser, tab Runes)\n"
          "# Written by tools/menu_rules.py, part of the built-in package \"Standard\": the rune \"Hud\" uses it.\n"
          "# The action bar of a match, drawn with \"Actions of the match\" and \"Draw an action icon\"\n"
          "rune 2 screen\n")


def vitals_rune():
    """Vitals: health (red, with its numbers), stamina (golden) and the quick bar - the hand framed in gold, then the
    slots 1 to 6 with their key, item and count - at the bottom center, where and as the game drew them (part 1 draws
    them for older runes). In a side view only the health. A building block: the rune "Hud" runs it."""
    accent, border, text_color, dim = "#E8BE6A", "#5A4632", "#F2EBDD", "#B5AA96"
    start = node("event.run", 40, 60)
    of = node("screen.vitals", 40, 300)
    health = node("screen.health", 40, 700)
    stamina = node("screen.stamina", 40, 900)
    size = node("screen.size", 40, 1100)
    shown = flow(start, node("flow.branch", 40 + COL, 60))
    data(of, "shown", shown, "condition")

    def at(value_node, pin, by, at_x, at_y):
        """A number of a node plus `by` (a math node)."""
        added = node("math.add", at_x, at_y, b=by)
        data(value_node, pin, added, "a")
        return added

    # The dark ground behind health and stamina (in a side view behind the health alone), a unit wider all round
    bar_x = at(of, "x", -1, 40 + COL, 300)
    bar_y = at(of, "y", -1, 40 + COL, 460)
    bar_w = at(of, "width", 2, 40 + COL, 620)
    items = flow(shown, node("flow.branch", 40 + 2 * COL, 60), "true")
    data(of, "quick_bar", items, "condition")
    grounds = []
    for i, (pin, high) in enumerate([("true", 16 + 6 + 3 + 2), ("false", 16 + 2)]):
        ground = flow(items, node("screen.box", 40 + 3 * COL, 60 + i * 2 * ROW, height=high, anchor=7,
                                  color="#000000", opacity=round(0xA8 / 255, 3)), pin)
        data(bar_x, "result", ground, "x")
        data(bar_y, "result", ground, "y")
        data(bar_w, "result", ground, "width")
        grounds.append(ground)

    def fill(source, pin, share, y_node, y_pin, height, colors, low, at_x, at_y, gloss=False):
        """A bar filled to `share` of the width (nothing when empty), in colors[1] below `low`, else colors[0]."""
        width = node("math.mul", at_x, at_y + 3 * ROW)
        data(of, "width", width, "a")
        data(share, "share", width, "b")
        some = node("compare.greater", at_x, at_y + 4 * ROW, b=0)
        data(share, "share", some, "a")
        has = node("flow.branch", at_x, at_y)
        for s in source:
            flow(s, has, pin)
        data(some, "result", has, "condition")
        is_low = node("compare.less", at_x + COL, at_y + 4 * ROW, b=low)
        data(share, "share", is_low, "a")
        which = flow(has, node("flow.branch", at_x + COL, at_y), "true")
        data(is_low, "result", which, "condition")
        drawn = []
        for i, (branch_pin, color) in enumerate([("false", colors[0]), ("true", colors[1])]):
            box = flow(which, node("screen.box", at_x + 2 * COL, at_y + i * 2 * ROW, height=height, anchor=7,
                                   color=color, opacity=1), branch_pin)
            data(of, "x", box, "x")
            data(y_node, y_pin, box, "y")
            data(width, "result", box, "width")
            drawn.append(box)
        if gloss:  # a light edge at the top (half see-through)
            shine = node("screen.box", at_x + 3 * COL, at_y, height=2, anchor=7, color="#E06050", opacity=0.5)
            for d in drawn:
                flow(d, shine)
            data(of, "x", shine, "x")
            data(y_node, y_pin, shine, "y")
            data(width, "result", shine, "width")
            drawn = [shine]
        return has, drawn

    has_health, health_drawn = fill(grounds, "out", health, of, "y", 16, ("#A8302A", "#D0382E"), 0.3,
                                    40 + 4 * COL, 60, gloss=True)
    # Its numbers in the middle of it ("{} / {}": the health and its maximum)
    numbers = node("screen.text", 40 + 8 * COL, 60, text="{} / {}", size=0.85, anchor=8, color=text_color)
    data(health, "health", numbers, "number")
    data(health, "max", numbers, "number2")
    middle = node("math.mul", 40 + 8 * COL, 60 + 2 * ROW, b=0.5)
    data(of, "width", middle, "a")
    centre = node("math.add", 40 + 8 * COL, 60 + 3 * ROW)
    data(of, "x", centre, "a")
    data(middle, "result", centre, "b")
    half_screen = node("math.mul", 40 + 8 * COL, 60 + 4 * ROW, b=0.5)
    data(size, "width", half_screen, "a")
    from_middle = node("math.sub", 40 + 9 * COL, 60 + 3 * ROW)
    data(centre, "result", from_middle, "a")
    data(half_screen, "result", from_middle, "b")
    data(from_middle, "result", numbers, "x")
    # (centered in the 16 of the bar: a line of the size 0.85 is 13.6 high)
    data(at(of, "y", 1.2, 40 + 9 * COL, 60 + 4 * ROW), "result", numbers, "y")
    for d in health_drawn:
        flow(d, numbers)
    flow(has_health, numbers, "false")

    # Below it the stamina, then the slots - with a quick bar only
    slots_too = flow(numbers, node("flow.branch", 40 + 10 * COL, 60))
    data(of, "quick_bar", slots_too, "condition")
    has_stamina, stamina_drawn = fill([slots_too], "true", stamina, of, "stamina_y", 6, ("#D9A441", "#9A7A3A"), 0.15,
                                      40 + 11 * COL, 60)
    previous = stamina_drawn + [has_stamina]
    pins = ["out"] * len(stamina_drawn) + ["false"]
    x0, y0 = 40, 60 + 8 * ROW
    for place in range(7):
        sx = x0 + place * 3 * COL
        slot = node("screen.quick_slot", sx, y0 + 2 * ROW, place=place)
        box = node("screen.box", sx, y0, anchor=7, color="#14100C", opacity=round(0xD0 / 255, 3), border=1,
                   border_color=accent if place == 0 else border)
        for p, pin in zip(previous, pins):
            flow(p, box, pin)
        data(slot, "x", box, "x")
        data(slot, "y", box, "y")
        data(slot, "size", box, "width")
        data(slot, "size", box, "height")
        icon = flow(box, node("screen.item_icon", sx + COL, y0, size=3, anchor=7))
        data(slot, "item", icon, "item")
        data(at(slot, "x", 5, sx + COL, y0 + 2 * ROW), "result", icon, "x")
        data(at(slot, "y", 5, sx + COL, y0 + 3 * ROW), "result", icon, "y")
        last = icon
        if place > 0:  # the key of the slot at its top left (cut to the slot)
            key = flow(icon, node("screen.text", sx + 2 * COL, y0, text=f"{{key hotbar{place}}}", size=0.8, anchor=7,
                                  color=dim, font=1))
            data(at(slot, "x", 4, sx + 2 * COL, y0 + 2 * ROW), "result", key, "x")
            data(at(slot, "y", 2, sx + 2 * COL, y0 + 3 * ROW), "result", key, "y")
            data(at(slot, "size", -8, sx + 2 * COL, y0 + 4 * ROW), "result", key, "width")
            last = key
        # Its count at the bottom right when there is more than one
        many = node("compare.greater", sx + COL, y0 + 5 * ROW, b=1)
        data(slot, "count", many, "a")
        more = flow(last, node("flow.branch", sx + COL, y0 + 4 * ROW))
        data(many, "result", more, "condition")
        count = flow(more, node("screen.text", sx + 2 * COL, y0 + 5 * ROW, text="{}", size=0.8, anchor=3,
                                color=text_color, font=1), "true")
        data(slot, "count", count, "number")
        right = at(slot, "x", 0, sx + 2 * COL, y0 + 6 * ROW)
        data(slot, "size", right, "b")
        from_right = node("math.sub", sx + 2 * COL, y0 + 7 * ROW, b=0)
        data(size, "width", from_right, "a")
        data(right, "result", from_right, "b")
        data(at(from_right, "result", 4, sx + 2 * COL, y0 + 8 * ROW), "result", count, "x")
        bottom = at(slot, "y", 0, sx + COL, y0 + 6 * ROW)
        data(slot, "size", bottom, "b")
        from_bottom = node("math.sub", sx + COL, y0 + 7 * ROW, b=0)
        data(size, "height", from_bottom, "a")
        data(bottom, "result", from_bottom, "b")
        data(at(from_bottom, "result", 2, sx + COL, y0 + 8 * ROW), "result", count, "y")
        previous, pins = [count, more], ["out", "false"]
    frame("Bottom center: health and stamina over the quick bar (the hand, then the slots 1 to 6) - in a side view the "
          "health alone", 20, 20, 21 * COL, 18 * ROW, 2)
    write("standard", "Vitals", "# best3dgame rune (screen; edit it in the editor: asset browser, tab Runes)\n"
          "# Written by tools/menu_rules.py, a building block of the built-in package \"Standard\": the rune \"Hud\" "
          "runs it\n# with the node \"Run a rune\". Health, stamina and the quick bar of the own figure, drawn with "
          "\"Health and quick bar\"\n# and \"Slot of the quick bar\"\nrune 2 screen\n")


def pouch_rune():
    """Pouch: the resources of the match the player carries, at the bottom right - an icon and the amount in each row,
    pale when there is none - where and as the game drew them (part 3 draws them for older runes). A building block:
    the rune "Hud" runs it."""
    text_color, dim = "#F2EBDD", "#B5AA96"
    start = node("event.run", 40, 60)
    of = node("screen.pouch", 40, 300)
    there = node("compare.greater", 40 + COL, 300, b=0)
    data(of, "count", there, "a")
    has = flow(start, node("flow.branch", 40 + COL, 60))
    data(there, "result", has, "condition")
    box = flow(has, node("screen.box", 40 + 2 * COL, 60, anchor=7, color="#14100C", opacity=round(0xB8 / 255, 3),
                         border=1, border_color="#5A4632"), "true")
    for pin in ("x", "y", "width", "height"):
        data(of, pin, box, pin)
    rows = flow(box, node("flow.repeat", 40 + 3 * COL, 60))
    data(of, "count", rows, "count")
    row = node("screen.pouch_slot", 40 + 3 * COL, 300)
    data(rows, "index", row, "place")
    none = node("compare.equal", 40 + 4 * COL, 300, b=0)
    data(row, "amount", none, "a")
    icon = flow(rows, node("screen.item_icon", 40 + 4 * COL, 60, size=2, anchor=7), "loop")
    data(row, "item", icon, "item")
    data(row, "x", icon, "x")
    data(row, "y", icon, "y")
    data(none, "result", icon, "faded")
    which = flow(icon, node("flow.branch", 40 + 5 * COL, 60))
    data(none, "result", which, "condition")
    for i, (pin, color) in enumerate([("false", text_color), ("true", dim)]):
        amount = flow(which, node("screen.text", 40 + 6 * COL, 60 + i * 2 * ROW, text="{}", size=1, anchor=7,
                                  color=color, font=0), pin)
        data(row, "amount", amount, "number")
        data(row, "text_x", amount, "x")
        data(row, "text_y", amount, "y")
    frame("Bottom right: the pouch of resources - a row per resource, pale when there is none", 20, 20, 8 * COL,
          5 * ROW, 2)
    write("standard", "Pouch", "# best3dgame rune (screen; edit it in the editor: asset browser, tab Runes)\n"
          "# Written by tools/menu_rules.py, a building block of the built-in package \"Standard\": the rune \"Hud\" "
          "runs it\n# with the node \"Run a rune\". The pouch of resources, drawn with \"Pouch of resources\" and "
          "\"Resource of the pouch\"\nrune 2 screen\n")


def aim_rune():
    """Aim: the cross in the middle of the picture - red at an enemy, white at a tree, pale otherwise, four corners
    when the own blow hit -, below it what it aims at and what the player can do with it (a tree: how far it is
    felled), as the game drew it itself (part 11 draws it for older runes)."""
    text_color, dim, error = "#F2EBDD", "#B5AA96", "#E0705E"
    start = node("screen.frame", 40, 60)
    of = node("screen.aim", 40, 300)
    shown = flow(start, node("flow.branch", 40 + COL, 60))
    data(of, "shown", shown, "condition")
    # The cross: its color by the kind (2 enemy, 3 tree, else pale)
    enemy = node("compare.equal", 40 + COL, 300, b=2)
    data(of, "kind", enemy, "a")
    tree = node("compare.equal", 40 + COL, 460, b=3)
    data(of, "kind", tree, "a")
    at_enemy = flow(shown, node("flow.branch", 40 + 2 * COL, 60), "true")
    data(enemy, "result", at_enemy, "condition")
    at_tree = flow(at_enemy, node("flow.branch", 40 + 3 * COL, 2 * ROW), "false")
    data(of, "plant", at_tree, "condition")  # (bright while the axe reaches a tree, whatever is named below)
    crosses = []
    for i, (source, pin, color, opacity) in enumerate([(at_enemy, "true", "#FF6A58", 0.94),
                                                       (at_tree, "true", "#FFFFFF", 0.878),
                                                       (at_tree, "false", "#FFFFFF", 0.44)]):
        upright = flow(source, node("screen.box", 40 + 4 * COL, 60 + i * 2 * ROW, x=0, y=0, width=2, height=10,
                                    anchor=5, color=color, opacity=opacity), pin)
        crosses.append(flow(upright, node("screen.box", 40 + 5 * COL, 60 + i * 2 * ROW, x=0, y=0, width=10,
                                          height=2, anchor=5, color=color, opacity=opacity)))
    # Four corners around it while the own blow hit
    hit = node("flow.branch", 40 + 6 * COL, 60)
    for c in crosses:
        flow(c, hit)
    data(of, "hit", hit, "condition")
    last, pin = hit, "true"
    for i, (x, y, w, h) in enumerate([(-7, -9, 4, 2), (-9, -7, 2, 4), (7, -9, 4, 2), (9, -7, 2, 4),
                                      (-7, 9, 4, 2), (-9, 7, 2, 4), (7, 9, 4, 2), (9, 7, 2, 4)]):
        last = flow(last, node("screen.box", 40 + (7 + i % 4) * COL, 60 + (i // 4) * 2 * ROW, x=x, y=y, width=w,
                               height=h, anchor=5, color="#FFFFFF", opacity=0.94), pin)
        pin = "out"
    # Below it: a tree - its name, a bar how far it is felled, the blows left; else the name (bold; an enemy's
    # reddish) and the hint (red when something is missing)
    words = node("flow.sequence", 40 + 11 * COL, 60)
    flow(last, words)
    flow(hit, words, "false")
    is_tree = flow(words, node("flow.branch", 40 + 12 * COL, 60), "then1")
    data(tree, "result", is_tree, "condition")
    name = flow(is_tree, node("screen.text", 40 + 13 * COL, 60, text="{target}", x=0, y=30, anchor=5, font=1,
                              color=text_color), "true")
    ground = flow(name, node("screen.box", 40 + 14 * COL, 60, x=0, y=45, width=112, height=8, anchor=5,
                             color="#000000", opacity=0.627))
    felled = node("math.mul", 40 + 15 * COL, 300, a=110)
    data(of, "share", felled, "b")
    some = node("compare.greater", 40 + 15 * COL, 460, b=0)
    data(of, "share", some, "a")
    any_felled = flow(ground, node("flow.branch", 40 + 15 * COL, 60))
    data(some, "result", any_felled, "condition")
    # (the bar grows from the left edge of the ground: its middle moves right by half of what is missing)
    shift = node("math.mul", 40 + 16 * COL, 300, b=0.5)
    missing = node("math.sub", 40 + 16 * COL, 460, a=110)
    data(felled, "result", missing, "b")
    data(missing, "result", shift, "a")
    left_side = node("math.sub", 40 + 16 * COL, 620, a=0)
    data(shift, "result", left_side, "b")
    bar = flow(any_felled, node("screen.box", 40 + 16 * COL, 60, y=45, height=6, anchor=5, color="#D9B47E",
                                opacity=1), "true")
    data(felled, "result", bar, "width")
    data(left_side, "result", bar, "x")
    blows = node("screen.text", 40 + 17 * COL, 60, text="{target_hint}", x=0, y=60, anchor=5, font=1, color=dim)
    flow(bar, blows)
    flow(any_felled, blows, "false")
    for i, (pin, kind, color) in enumerate([("true", "enemy", "#FFB4A8"), ("false", "other", text_color)]):
        y0 = 60 + (i + 2) * 2 * ROW
        if i == 0:
            other = flow(is_tree, node("flow.branch", 40 + 13 * COL, y0), "false")
            data(enemy, "result", other, "condition")
        line = flow(other, node("screen.text", 40 + 14 * COL, y0, text="{target}", x=0, y=30, anchor=5, font=0,
                                color=color), pin)
        bad = flow(line, node("flow.branch", 40 + 15 * COL, y0))
        data(of, "problem", bad, "condition")
        for j, (bad_pin, hint_color) in enumerate([("false", dim), ("true", error)]):
            flow(bad, node("screen.text", 40 + 16 * COL, y0 + j * ROW, text="{target_hint}", x=0, y=48, anchor=5,
                           font=1, color=hint_color), bad_pin)
    frame("Every picture with a world in 3D: the cross in the middle, what it aims at below it", 20, 20, 19 * COL,
          8 * ROW, 2)
    write("standard", "Aim", "# best3dgame rune (screen; edit it in the editor: asset browser, tab Runes)\n"
          "# Written by tools/menu_rules.py, part of the built-in package \"Standard\": the rune \"Basics\" uses it.\n"
          "# The cross in the middle of the picture and what it aims at, drawn with \"Target ahead\"\nrune 2 screen\n")


def build_rune():
    """Build: while the player is in the build mode, a panel above the quick bar with the structure, its cost and the
    keys - or what speaks against the place - as the game drew it itself (part 9 draws it for older runes)."""
    start = node("screen.frame", 40, 60)
    of = node("screen.build", 40, 300)
    size = node("screen.size", 40, 540)
    open_ = flow(start, node("flow.branch", 40 + COL, 60))
    data(of, "open", open_, "condition")
    narrow = node("math.sub", 40 + COL, 540, b=32)
    data(size, "width", narrow, "a")
    wide = node("math.min", 40 + 2 * COL, 540, b=640)
    data(narrow, "result", wide, "a")
    top = node("math.sub", 40 + COL, 760, b=142)  # (110 above the bottom and two lines of 16)
    data(size, "height", top, "a")
    ground = flow(open_, node("screen.box", 40 + 2 * COL, 60, x=0, height=44, anchor=8, color="#000000",
                              opacity=0.56), "true")
    data(wide, "result", ground, "width")
    data(top, "result", ground, "y")
    first = node("math.add", 40 + 2 * COL, 760, b=4)
    data(top, "result", first, "a")
    second = node("math.add", 40 + 3 * COL, 760, b=22)
    data(top, "result", second, "a")
    costs = flow(ground, node("flow.branch", 40 + 3 * COL, 60))
    data(of, "cost", costs, "condition")
    then = node("flow.sequence", 40 + 5 * COL, 60)
    for i, (out, words) in enumerate([("true", "Build: {build_name} ({build_cost})"), ("false", "Build: {build_name}")]):
        line = flow(costs, node("screen.text", 40 + 4 * COL, -100 + i * 2 * ROW, text=words, x=0, anchor=8,
                                color="#E8BE6A"), out)
        data(first, "result", line, "y")
        flow(line, then)
    problem = flow(then, node("flow.branch", 40 + 6 * COL, 60), "then1")
    data(of, "problem", problem, "condition")
    for i, (out, color, words, words_back) in enumerate([
            ("true", "#E0705E", "Not possible: {build_problem}",
             "Not possible: {build_problem} · {key build-remove}: tear down ({build_back} back)"),
            ("false", "#B5AA96", "{key attack}: build · {key build-turn}: turn · {key build-next}: next · "
                                 "{key build-remove}: tear down · {key build}: done",
             "{key attack}: build · {key build-turn}: turn · {key build-remove}: tear down ({build_back} back) · "
             "{key build}: done")]):
        # (in front of a structure that gives something back when it is torn down: what)
        back = flow(problem, node("flow.branch", 40 + 7 * COL, -100 + i * 4 * ROW), out)
        data(of, "back", back, "condition")
        for k, (way, text) in enumerate([("true", words_back), ("false", words)]):
            line = flow(back, node("screen.text", 40 + 8 * COL, -100 + (i * 2 + k) * 2 * ROW, text=text, x=0, anchor=8,
                                   font=1, color=color), way)
            data(second, "result", line, "y")
    frame("In the build mode: above the quick bar the structure and its cost, below it the keys - or why it cannot "
          "stand there", 20, -160, 9 * COL, 6 * ROW + 600, 2)
    write("standard", "Build", "# best3dgame rune (screen; edit it in the editor: asset browser, tab Runes)\n"
          "# Written by tools/menu_rules.py, part of the built-in package \"Standard\": the rune \"Basics\" uses it.\n"
          "# The panel of the build mode, drawn with \"Build mode\"\n"
          "rune 2 screen\n")


def craft_rune():
    """Craft: in the character view of a match, left of the figure, a panel with the recipes - per recipe the icon of
    what it makes, its name, what it needs (what is missing in red) and a button - as the game drew it itself (it still
    does for runes without the event "Draw the character view")."""
    accent, ink, dim, red = "#E8BE6A", "#F2E6D0", "#B5AA96", "#E0705E"
    start = node("screen.character", 40, 60)
    rec = node("screen.recipes", 40, 300)
    size = node("screen.size", 40, 540)
    # Width: at most 320, up to 32 short of the figure; none below 170 (no room beside the figure)
    room = node("math.sub", 40 + COL, 300, b=32)
    data(rec, "room", room, "a")
    width = node("math.min", 40 + 2 * COL, 300, b=320)
    data(room, "result", width, "a")
    some = node("compare.greater", 40 + COL, 420, b=0)
    data(rec, "count", some, "a")
    wide = node("compare.greater_equal", 40 + 2 * COL, 420, b=170)
    data(width, "result", wide, "a")
    both = node("compare.and", 40 + 3 * COL, 420)
    data(some, "result", both, "a")
    data(wide, "result", both, "b")
    gate = flow(start, node("flow.branch", 40 + COL, 60))
    data(both, "result", gate, "condition")
    # Height: a title and 50 per recipe, at most the screen less 32; standing in the middle, at least 16 from the top
    rows = node("math.mul", 40 + COL, 660, b=50)
    data(rec, "count", rows, "a")
    tall = node("math.add", 40 + 2 * COL, 660, b=48)
    data(rows, "result", tall, "a")
    limit = node("math.sub", 40 + COL, 780, b=32)
    data(size, "height", limit, "a")
    height = node("math.min", 40 + 3 * COL, 660)
    data(tall, "result", height, "a")
    data(limit, "result", height, "b")
    rest = node("math.sub", 40 + 3 * COL, 780)
    data(size, "height", rest, "a")
    data(height, "result", rest, "b")
    half = node("math.mul", 40 + 4 * COL, 780, b=0.5)
    data(rest, "result", half, "a")
    top = node("math.max", 40 + 5 * COL, 780, b=16)
    data(half, "result", top, "a")
    ground = flow(gate, node("screen.box", 40 + 2 * COL, 60, x=16, anchor=7, color="#16130F", opacity=0.86), "true")
    data(width, "result", ground, "width")
    data(height, "result", ground, "height")
    data(top, "result", ground, "y")
    title_y = node("math.add", 40 + 6 * COL, 780, b=10)
    data(top, "result", title_y, "a")
    title = flow(ground, node("screen.text", 40 + 3 * COL, 60, text="Craft", x=26, anchor=7, color=accent))
    data(title_y, "result", title, "y")
    # As many rows as fit: (height - 48) / 50
    fit = node("math.sub", 40 + 4 * COL, 900, b=48)
    data(height, "result", fit, "a")
    per = node("math.div", 40 + 5 * COL, 900, b=50)
    data(fit, "result", per, "a")
    whole = node("math.floor", 40 + 6 * COL, 900)
    data(per, "result", whole, "number")
    # More than fit: they page on - RecipesFrom is the place before the first row shown ("»" in the title moves it on
    # by a page, after the last page back to the first; recipes gone meanwhile: from the first again)
    var("RecipesFrom")
    raw = get("RecipesFrom", 40 + 4 * COL, 1500)
    inside = node("compare.less", 40 + 5 * COL, 1500)
    data(raw, "value", inside, "a")
    data(rec, "count", inside, "b")
    first = node("math.select", 40 + 6 * COL, 1500, otherwise=0)
    data(inside, "result", first, "condition")
    data(raw, "value", first, "if_true")
    left_over = node("math.sub", 40 + 7 * COL, 1500)
    data(rec, "count", left_over, "a")
    data(first, "result", left_over, "b")
    shown = node("math.min", 40 + 7 * COL, 900)
    data(left_over, "result", shown, "a")
    data(whole, "result", shown, "b")
    # Pages: "»" at the right of the title while not all recipes fit
    paging = flow(title, node("flow.sequence", 40 + 3 * COL, 1620))
    more = node("compare.greater", 40 + 4 * COL, 1740)
    data(rec, "count", more, "a")
    data(whole, "result", more, "b")
    pages = flow(paging, node("flow.branch", 40 + 4 * COL, 1620), "then1")
    data(more, "result", pages, "condition")
    page_x = node("math.sub", 40 + 5 * COL, 1740, b=24)  # (16 + width - 10 - 30: 10 from the right edge)
    data(width, "result", page_x, "a")
    page_y = node("math.add", 40 + 6 * COL, 1740, b=6)
    data(top, "result", page_y, "a")
    page = flow(pages, node("screen.button", 40 + 5 * COL, 1620, text="»", width=30, height=24, anchor=7,
                            color="#3A2E20"), "true")
    data(page_x, "result", page, "x")
    data(page_y, "result", page, "y")
    turned = flow(page, node("flow.branch", 40 + 6 * COL, 1620))
    data(page, "pressed", turned, "condition")
    ahead = node("math.add", 40 + 7 * COL, 1740)
    data(first, "result", ahead, "a")
    data(whole, "result", ahead, "b")
    still = node("compare.less", 40 + 8 * COL, 1740)
    data(ahead, "result", still, "a")
    data(rec, "count", still, "b")
    wrap = node("math.select", 40 + 9 * COL, 1740, otherwise=0)
    data(still, "result", wrap, "condition")
    data(ahead, "result", wrap, "if_true")
    move_on = flow(turned, node("variable.set", 40 + 7 * COL, 1620, param="RecipesFrom"), "true")
    data(wrap, "result", move_on, "value")
    # ... and the mouse wheel over the list scrolls it a row per notch (up = towards the first recipe)
    wheel = node("screen.wheel", 40 + 6 * COL, 1860, x=16, anchor=7)
    data(width, "result", wheel, "width")
    data(height, "result", wheel, "height")
    data(top, "result", wheel, "y")
    notches = node("math.round", 40 + 7 * COL, 1860)
    data(wheel, "notches", notches, "number")
    turning = node("compare.not_equal", 40 + 8 * COL, 1860)
    data(notches, "result", turning, "a")
    scrolls = flow(turned, node("flow.branch", 40 + 7 * COL, 1980), "false")
    data(turning, "result", scrolls, "condition")
    back = node("math.sub", 40 + 8 * COL, 1980)
    data(first, "result", back, "a")
    data(notches, "result", back, "b")
    last = node("math.sub", 40 + 9 * COL, 1860)  # (the first place of the last full page)
    data(rec, "count", last, "a")
    data(whole, "result", last, "b")
    kept = node("math.clamp", 40 + 9 * COL, 1980)
    data(back, "result", kept, "number")
    data(last, "result", kept, "to")
    scroll = flow(scrolls, node("variable.set", 40 + 8 * COL, 2100, param="RecipesFrom"), "true")
    data(kept, "result", scroll, "value")
    each = flow(paging, node("flow.repeat", 40 + 4 * COL, 60), "then2")
    data(shown, "result", each, "count")
    # One row: from the top + 38 + 50 per recipe before it
    place = node("math.add", 40 + 3 * COL, 1260)  # (the place in the list of the project: after the pages before)
    data(each, "index", place, "a")
    data(first, "result", place, "b")
    recipe = node("screen.recipe", 40 + 4 * COL, 1140)
    data(place, "result", recipe, "place")
    before = node("math.sub", 40 + 5 * COL, 1140, b=1)
    data(each, "index", before, "a")
    step = node("math.mul", 40 + 6 * COL, 1140, b=50)
    data(before, "result", step, "a")
    row_top = node("math.add", 40 + 7 * COL, 1140)
    data(top, "result", row_top, "a")
    data(step, "result", row_top, "b")
    at = {}
    for name, offset in [("icon", 49), ("name", 40), ("needs", 61), ("button", 39)]:
        at[name] = node("math.add", 40 + 8 * COL, 1020 + len(at) * 120, b=offset)
        data(row_top, "result", at[name], "a")
    # The name ends before the button: from 58 to 16 + width - 10 - 80 - 8
    fit_text = node("math.sub", 40 + 9 * COL, 1380, b=140)
    data(width, "result", fit_text, "a")
    # The ingredients stand below both: up to 10 before the right edge
    fit_needs = node("math.sub", 40 + 9 * COL, 1260, b=52)
    data(width, "result", fit_needs, "a")
    cannot = node("compare.not", 40 + 5 * COL, 1260)
    data(recipe, "can", cannot, "a")
    icon = flow(each, node("screen.item_icon", 40 + 5 * COL, 60, x=26, size=2, anchor=7), "loop")
    data(recipe, "item", icon, "item")
    data(at["icon"], "result", icon, "y")
    data(cannot, "result", icon, "faded")
    can = flow(icon, node("flow.branch", 40 + 6 * COL, 60))
    data(recipe, "can", can, "condition")
    then = node("flow.sequence", 40 + 9 * COL, 60)
    for i, (out, color) in enumerate([("true", ink), ("false", dim)]):
        line = flow(can, node("screen.text", 40 + 7 * COL, -120 + i * 2 * ROW, text="{recipe}", x=58, anchor=7, font=1,
                              color=color), out)
        data(place, "result", line, "number")
        data(fit_text, "result", line, "width")
        data(at["name"], "result", line, "y")
        flow(line, then)
    # What it needs: what is missing in red where the player is at its station, else all of it pale
    short = node("compare.and", 40 + 9 * COL, 300)
    data(recipe, "here", short, "a")
    data(cannot, "result", short, "b")
    missing = flow(then, node("flow.branch", 40 + 10 * COL, 60), "then1")
    data(short, "result", missing, "condition")
    for i, (out, words, color) in enumerate([("true", "Missing: {recipe_missing}", red), ("false", "{recipe_needs}", dim)]):
        line = flow(missing, node("screen.text", 40 + 11 * COL, -120 + i * 2 * ROW, text=words, x=58, anchor=7, font=1,
                                  size=0.85, color=color), out)
        data(place, "result", line, "number")
        data(fit_needs, "result", line, "width")
        data(at["needs"], "result", line, "y")
        # (more than fits - a recipe has up to six ingredients: smaller, in two lines)
        long = node("screen.text_width", 40 + 9 * COL, 1500 + i * 3 * ROW, text=words, size=0.85, font=1)
        data(place, "result", long, "number")
        wraps = node("compare.greater", 40 + 10 * COL, 1500 + i * 3 * ROW)
        data(long, "width", wraps, "a")
        data(fit_needs, "result", wraps, "b")
        size = node("math.select", 40 + 11 * COL, 1500 + i * 3 * ROW, if_true=0.65, otherwise=0.85)
        data(wraps, "result", size, "condition")
        # (still too much for two lines, the list next to the figure at interface size 130 %: smaller again)
        twice = node("math.mul", 40 + 10 * COL, 1740 + i * 3 * ROW, b=1.8)
        data(fit_needs, "result", twice, "a")
        crowded = node("compare.greater", 40 + 11 * COL, 1740 + i * 3 * ROW)
        data(long, "width", crowded, "a")
        data(twice, "result", crowded, "b")
        small = node("math.select", 40 + 12 * COL, 1740 + i * 3 * ROW, if_true=0.5, otherwise=0.65)
        data(crowded, "result", small, "condition")
        data(small, "result", size, "if_true")
        data(size, "result", line, "size")
        data(wraps, "result", line, "wrap")
    # The button at the right edge: "Craft" where it can be made
    left = node("math.sub", 40 + 10 * COL, 1260, b=74)  # (16 + width - 10 - 80: 10 from the right edge)
    data(width, "result", left, "a")
    for i, (out, words, color) in enumerate([("true", "Craft", "#5A4426"), ("false", "-", "#2A2622")]):
        button = flow(then, node("flow.branch", 40 + 10 * COL, 420 + i * 2 * ROW), "then2") if i == 0 else button_gate
        if i == 0:
            data(recipe, "can", button, "condition")
            button_gate = button
        press = flow(button_gate, node("screen.button", 40 + 11 * COL, 420 + i * 2 * ROW, text=words, width=80,
                                       height=20, anchor=7, color=color), out)
        data(left, "result", press, "x")
        data(at["button"], "result", press, "y")
        if out == "true":
            clicked = flow(press, node("flow.branch", 40 + 12 * COL, 420))
            data(press, "pressed", clicked, "condition")
            make = flow(clicked, node("screen.craft", 40 + 13 * COL, 420), "true")
            data(place, "result", make, "place")
    frame("In the character view (C) of a match: left of the figure the recipes - icon, name, what is needed or "
          "missing - and a button to make it (the server checks)", 20, -180, 14 * COL, 12 * ROW + 300, 2)
    write("standard", "Craft", "# best3dgame rune (screen; edit it in the editor: asset browser, tab Runes)\n"
          "# Written by tools/menu_rules.py, part of the built-in package \"Standard\": the rune \"Basics\" uses it.\n"
          "# The recipes in the character view, drawn with \"Recipes\", \"Recipe\" and \"Craft\"\n"
          "rune 2 screen\n")


KEYS_HEIGHT = 330  # units the building block "Keys" needs: section, heads, KEY_ROWS rows, hint
KEY_ROWS = 8       # ... rows of keys in sight (a section with more scrolls)


def keys_rune():
    """Keys: the page of the key bindings - the section (with arrows), "Standard keys", per row of the section its
    command and three buttons (key, alternative, gamepad; a red line under one that triggers another command too), a
    hint below. A building block a menu runs on a page of its own (the row "keys" of add_menu)."""
    for name, kind, start in [("X", "number", 0), ("Y", "number", 0), ("Width", "number", 420),
                              ("Anchor", "number", 5), ("Color", "text", "#2A2118"), ("Text", "text", "#F2E6D0"),
                              ("Dim", "text", "#B5AA96"), ("Accent", "text", "#E8BE6A")]:
        pin(name, kind, start)
    run = node("event.run", 40, 60)
    keys = node("screen.keys", 40, 300)
    size = node("screen.size", 40, 540)
    x, w, anchor, y = get("X", 40, 780), get("Width", 40, 900), get("Anchor", 40, 1020), get("Y", 40, 1140)

    def calc(what, a, b, at_x, at_y):
        """A node of math: a and b a number or (node, output)."""
        values = {k: v for k, v in (("a", a), ("b", b)) if not isinstance(v, tuple)}
        n = node(what, at_x, at_y, **values)
        for k, v in (("a", a), ("b", b)):
            if isinstance(v, tuple):
                data(v[0], v[1], n, k)
        return n, "result"

    def paint(n, pin_name, which, at_x, at_y):
        data(get(which, at_x, at_y), "value", n, pin_name)

    # The left edge of the block, from the anchor of the menu (4 = from the left, 6 = from the right, else around the
    # middle): everything here is drawn with the anchor 4 (its left edge, at the middle of its height)
    X, W, Y = (x, "value"), (w, "value"), (y, "value")
    mid = calc("math.sub", calc("math.add", calc("math.mul", (size, "width"), 0.5, 40 + COL, 540), X, 40 + 2 * COL, 540),
               calc("math.mul", W, 0.5, 40 + COL, 660), 40 + 3 * COL, 540)
    from_right = calc("math.sub", calc("math.sub", (size, "width"), X, 40 + 2 * COL, 780), W, 40 + 3 * COL, 780)
    is_left = node("compare.equal", 40 + 2 * COL, 1020, b=4)
    data(anchor, "value", is_left, "a")
    is_right = node("compare.equal", 40 + 3 * COL, 1020, b=6)
    data(anchor, "value", is_right, "a")
    not_left = node("math.select", 40 + 4 * COL, 660)
    data(is_right, "result", not_left, "condition")
    data(*from_right, not_left, "if_true")
    data(*mid, not_left, "otherwise")
    left_node = node("math.select", 40 + 5 * COL, 780)
    data(is_left, "result", left_node, "condition")
    data(x, "value", left_node, "if_true")
    data(not_left, "result", left_node, "otherwise")
    LEFT = (left_node, "result")

    # Row of the section: "<", its name, ">", and at the right "Standard keys"
    reset_w = 140
    prev = flow(run, node("screen.button", 40 + COL, 60, text="<", width=30, height=28, anchor=4))
    data(*LEFT, prev, "x")
    data(*Y, prev, "y")
    paint(prev, "color", "Color", 40 + COL, 300)
    back = flow(prev, node("flow.branch", 40 + 2 * COL, 60))
    data(prev, "pressed", back, "condition")
    step_back = flow(back, node("screen.key_section", 40 + 2 * COL, 200, step=-1), "true")
    title = node("screen.text", 40 + 3 * COL, 60, text="{key_section}", anchor=4)
    flow(back, title, "false")
    flow(step_back, title)
    data(*calc("math.add", LEFT, 38, 40 + 3 * COL, 300), title, "x")
    data(*Y, title, "y")
    data(*calc("math.sub", W, reset_w + 2 * 38 + 8, 40 + 3 * COL, 420), title, "width")
    paint(title, "color", "Text", 40 + 3 * COL, 540)
    nxt = flow(title, node("screen.button", 40 + 4 * COL, 60, text=">", width=30, height=28, anchor=4))
    data(*calc("math.add", LEFT, calc("math.sub", W, reset_w + 8 + 30, 40 + 4 * COL, 300), 40 + 4 * COL, 420), nxt, "x")
    data(*Y, nxt, "y")
    paint(nxt, "color", "Color", 40 + 4 * COL, 540)
    on = flow(nxt, node("flow.branch", 40 + 5 * COL, 60))
    data(nxt, "pressed", on, "condition")
    step_on = flow(on, node("screen.key_section", 40 + 5 * COL, 200, step=1), "true")
    reset = node("screen.button", 40 + 6 * COL, 60, text="Standard keys", width=reset_w, height=28, anchor=4)
    flow(on, reset, "false")
    flow(step_on, reset)
    data(*calc("math.add", LEFT, calc("math.sub", W, reset_w, 40 + 6 * COL, 300), 40 + 6 * COL, 420), reset, "x")
    data(*Y, reset, "y")
    paint(reset, "color", "Color", 40 + 6 * COL, 540)
    do_reset = flow(reset, node("flow.branch", 40 + 7 * COL, 60))
    data(reset, "pressed", do_reset, "condition")
    to_standard = flow(do_reset, node("screen.keys_standard", 40 + 7 * COL, 200), "true")

    # The heads of the three columns: the name takes 37 % of the width, the three places share the rest
    label_w = node("math.floor", 40 + 8 * COL, 660)
    data(*calc("math.mul", W, 0.37, 40 + 8 * COL, 540), label_w, "number")
    key_w = node("math.floor", 40 + 9 * COL, 660)
    data(*calc("math.div", calc("math.sub", calc("math.sub", W, (label_w, "result"), 40 + 9 * COL, 300), 8,
                                40 + 9 * COL, 420), 3, 40 + 9 * COL, 540), key_w, "number")
    KEY_W = (key_w, "result")
    columns, in_row = [], []
    for slot in range(3):
        cx = 40 + (10 + slot) * COL
        spread = calc("math.mul", calc("math.add", KEY_W, 4, cx, 300), slot, cx, 420)
        in_row.append(calc("math.add", (label_w, "result"), spread, cx, 540))
        columns.append(calc("math.add", LEFT, in_row[slot], cx, 660))
    heads_y = calc("math.add", Y, 30, 40 + 8 * COL, 780)
    last, after = None, None
    for slot, words in enumerate(["Key", "Alternative", "Gamepad"]):
        head = node("screen.text", 40 + (8 + slot) * COL, 60, text=words, anchor=4, size=0.9)
        if slot == 0:
            flow(do_reset, head, "false")
            flow(to_standard, head)
        else:
            flow(last, head)
        data(*columns[slot], head, "x")
        data(*heads_y, head, "y")
        data(*KEY_W, head, "width")
        paint(head, "color", "Dim", 40 + (8 + slot) * COL, 900)
        last = head

    # The rows: a list, 30 apart from 56 below Y, as high as the section needs and at most KEY_ROWS high. The scroll bar
    # stands right of the width. In a row places count from its left edge
    shown = calc("math.min", (keys, "rows"), KEY_ROWS, 40 + 11 * COL, 1020)
    repeat = flow(last, node("screen.grid", 40 + 11 * COL, 60, anchor=4, cell_height=26, gap=4, scroll=1))
    data(keys, "rows", repeat, "count")
    data(*LEFT, repeat, "x")
    data(*calc("math.add", calc("math.mul", shown, 15, 40 + 12 * COL, 900), calc("math.add", Y, 41, 40 + 13 * COL, 900),
               40 + 14 * COL, 900), repeat, "y")
    data(*calc("math.add", W, 12, 40 + 11 * COL, 780), repeat, "width")
    data(*calc("math.sub", calc("math.mul", shown, 30, 40 + 12 * COL, 780), 4, 40 + 13 * COL, 780), repeat, "height")
    data(*W, repeat, "cell_width")
    # (another section begins at its top)
    turned = node("compare.or", 40 + 12 * COL, 540)
    data(prev, "pressed", turned, "a")
    data(nxt, "pressed", turned, "b")
    top = node("math.select", 40 + 13 * COL, 540, if_true=1, otherwise=0)
    data(turned, "result", top, "condition")
    data(top, "result", repeat, "show")
    INDEX = (repeat, "number")
    row = node("screen.key_row", 40 + 12 * COL, 1020)
    data(*INDEX, row, "place")
    label = flow(repeat, node("screen.text", 40 + 12 * COL, 60, text="{key_name}", x=0, y=0, anchor=4, font=1), "inside")
    data(*INDEX, label, "number")
    data(*calc("math.sub", (label_w, "result"), 8, 40 + 12 * COL, 300), label, "width")
    paint(label, "color", "Text", 40 + 12 * COL, 420)
    last, after = label, "out"
    for slot in range(3):
        bx = 40 + (13 + 3 * slot) * COL
        button = flow(last, node("screen.button", bx, 60, text=f"{{key_{slot + 1}}}", y=0, height=26, anchor=4,
                                                size=0.8), after)
        data(*INDEX, button, "number")
        data(*in_row[slot], button, "x")
        data(*KEY_W, button, "width")
        paint(button, "color", "Color", bx, 300)
        both = flow(button, node("flow.sequence", bx + COL, 60))
        click = flow(both, node("flow.branch", bx + COL, 200), "then1")
        data(button, "pressed", click, "condition")
        change = flow(click, node("screen.key_change", bx + COL, 340, slot=slot + 1), "true")
        data(*INDEX, change, "place")
        clash = flow(both, node("flow.branch", bx + 2 * COL, 200), "then2")
        data(row, f"clash{slot + 1}", clash, "condition")
        red = flow(clash, node("screen.box", bx + 2 * COL, 340, y=12, height=2, anchor=4, color="#E0705E", opacity=1), "true")
        data(*calc("math.add", in_row[slot], 4, bx + 2 * COL, 480), red, "x")
        data(*calc("math.sub", KEY_W, 8, bx + 2 * COL, 720), red, "width")
        last, after = both, "then3"
    frame("A row of keys: its command, then key, alternative and gamepad - a click waits for a key, a red line marks "
          "one that triggers another command too", 40 + 12 * COL - 20, 20, 10 * COL, 6 * ROW, 4)

    # Below the rows the hint: what to press while a place waits, the red line, or how it works
    hint_y = calc("math.add", calc("math.mul", shown, 30, 40 + 11 * COL, 1260), calc("math.add", Y, 60, 40 + 12 * COL, 1260),
                  40 + 13 * COL, 1260)
    waits = node("compare.greater", 40 + 12 * COL, 1380, b=0)
    data(keys, "waiting", waits, "a")
    pad = node("compare.equal", 40 + 13 * COL, 1380, b=3)
    data(keys, "waiting", pad, "a")
    waiting = flow(repeat, node("flow.branch", 40 + 12 * COL, 1500), "done")
    data(waits, "result", waiting, "condition")
    by_pad = flow(waiting, node("flow.branch", 40 + 13 * COL, 1500), "true")
    data(pad, "result", by_pad, "condition")
    red_line = flow(waiting, node("flow.branch", 40 + 13 * COL, 1740), "false")
    data(keys, "clash", red_line, "condition")
    for out_of, out, words, which, at_y in [
            (by_pad, "true", "Press a button of the gamepad · {button backspace}: none · {button esc}: leave it", "Accent", 1500),
            (by_pad, "false", "Press a key or a mouse button · {button backspace}: none · {button esc}: leave it", "Accent", 1620),
            (red_line, "true", "Red line: this key triggers another command too.", None, 1740),
            (red_line, "false", "Click a key to choose another. Fixed: {button esc} {button pad-start} menu, {button enter} chat.", "Dim", 1860)]:
        hint = flow(out_of, node("screen.text", 40 + 14 * COL, at_y, text=words, anchor=4, size=0.85, font=1, wrap=1,
                                 **({} if which else {"color": "#E0705E"})), out)
        data(*LEFT, hint, "x")
        data(*hint_y, hint, "y")
        data(*W, hint, "width")
        if which:
            paint(hint, "color", which, 40 + 15 * COL, at_y)
    frame("Below the rows: the hint", 40 + 12 * COL - 20, 1460, 5 * COL, 4 * ROW, 2)
    write("standard", "Keys", PART + "# The page of the key bindings: the section, the keys of its commands (a click on "
          "one waits for the next key), \"Standard keys\"\n# and a hint. X, Y: where its first row stands (anchor 4, 5 or "
          "6 as the menu), Width: how wide; it needs 330 units of height\nrune 2 screen\n")


def marks_rune():
    """Marks: what a match shows in a world in 3D - health bars above the enemies near the camera and above damaged
    structures, and below the middle whether the own figure can rest in a structure to rest in - as the game drew it
    itself (part 4, which older runes still show)."""
    accent = "#E8BE6A"
    start = node("screen.frame", 40, 60)
    of = node("screen.marks", 40, 300)
    both = flow(start, node("flow.sequence", 40 + COL, 60))
    # Resting: below the middle of the screen
    lying = node("compare.equal", 40 + COL, 300, b=2)
    data(of, "rest", lying, "a")
    lies = flow(both, node("flow.branch", 40 + 2 * COL, 60), "then1")
    data(lying, "result", lies, "condition")
    flow(lies, node("screen.text", 40 + 3 * COL, -80, text="Resting: you recover faster · move: get up", x=0, y=44,
                    anchor=5, font=1, color=accent), "true")
    can = node("compare.equal", 40 + 2 * COL, 300, b=1)
    data(of, "rest", can, "a")
    may = flow(lies, node("flow.branch", 40 + 3 * COL, 120), "false")
    data(can, "result", may, "condition")
    flow(may, node("screen.text", 40 + 4 * COL, 120, text="{key use}: lie down (recover)", x=0, y=44, anchor=5, font=1,
                   color=accent), "true")
    frame("Below the middle: the own figure lies in a structure to rest in, or can lie down in one", 20, -140,
          5 * COL, 3 * ROW + 140, 2)
    # The health bars: each where the game says it stands (the middle of the bar), by kind
    each = flow(both, node("flow.repeat", 40 + 2 * COL, 560), "then2")
    data(of, "count", each, "count")
    mark = node("screen.mark", 40 + 2 * COL, 800)
    data(each, "index", mark, "place")
    enemy = node("compare.equal", 40 + 3 * COL, 800, b=1)
    data(mark, "kind", enemy, "a")
    is_enemy = flow(each, node("flow.branch", 40 + 3 * COL, 560), "loop")
    data(enemy, "result", is_enemy, "condition")
    wall = node("compare.equal", 40 + 4 * COL, 800, b=3)
    data(mark, "kind", wall, "a")
    is_wall = flow(is_enemy, node("flow.branch", 40 + 4 * COL, 680), "false")
    data(wall, "result", is_wall, "condition")
    strong = node("compare.greater", 40 + 5 * COL, 800, b=0.35)
    data(mark, "share", strong, "a")
    is_strong = flow(is_wall, node("flow.branch", 40 + 5 * COL, 760), "false")
    data(strong, "result", is_strong, "condition")

    def bar(source, out, width, height, color, at_y):
        left = node("math.sub", 40 + 7 * COL, at_y + 120, b=width / 2)
        data(mark, "x", left, "a")
        drawn = node("screen.bar", 40 + 8 * COL, at_y, width=width, height=height, anchor=7, color=color)
        data(left, "result", drawn, "x")
        data(mark, "y", drawn, "y")
        data(mark, "share", drawn, "share")
        flow(source, drawn, out)
    bar(is_enemy, "true", 54, 4, "#C8402E", 440)
    bar(is_wall, "true", 60, 4, "#D9B47E", 640)
    bar(is_strong, "true", 80, 5, "#6FD3FF", 840)
    bar(is_strong, "false", 80, 5, "#FF7A4A", 1040)
    frame("Health bars: red above an enemy, sand above a wall, blue above a structure (orange when it is nearly "
          "destroyed)", 20, 400, 9 * COL, 900, 3)
    write("standard", "Marks", "# best3dgame rune (screen; edit it in the editor: asset browser, tab Runes)\n"
          "# Written by tools/menu_rules.py, part of the built-in package \"Standard\": the rune \"Hud\" uses it.\n"
          "# The marks of a match in a world in 3D, drawn with \"Marks of the match\" and \"Mark of the match\"\n"
          "rune 2 screen\n")


def defeat_rune():
    """Defeat: the death screen - the picture darkened, a title, who defeated the figure and where and when it comes
    back - as the game drew it itself (part 5, which older runes still show)."""
    variables.append('variable "Y" number 0')
    start = node("screen.frame", 40, 60)
    of = node("screen.defeat", 40, 300)
    size = node("screen.size", 40, 560)
    fallen = node("flow.branch", 40 + COL, 60)
    data(of, "defeated", fallen, "condition")
    flow(start, fallen)
    # A project may say these texts in its own words or not at all (project.txt "text ..."): without a title the picture
    # is not darkened and the lines begin where it would stand
    words = "You have fallen"
    wide = node("screen.text_width", 40 + COL, 820, text=words)
    said = node("compare.greater", 40 + COL, 1080, b=0)
    data(wide, "width", said, "a")
    titled = node("flow.branch", 40 + 2 * COL, -180)
    data(said, "result", titled, "condition")
    flow(fallen, titled, "true")
    ground = node("screen.box", 40 + 2 * COL, 60, x=0, y=0, anchor=7, color="#240604", opacity=0.56)
    data(size, "width", ground, "width")
    data(size, "height", ground, "height")
    flow(titled, ground, "true")
    # The title at 36 % of the height, the lines below it (a title of size 3 is 48 high, 10 between)
    third = node("math.mul", 40 + COL, 560, b=0.36)
    data(size, "height", third, "a")
    title = node("screen.text", 40 + 3 * COL, 60, text=words, x=0, anchor=8, size=3, font=2,
                 color="#F0D8D0")
    data(third, "result", title, "y")
    flow(ground, title)
    below = node("math.add", 40 + 2 * COL, 560, b=3 * LINE + 10)
    data(third, "result", below, "a")
    first = node("variable.set", 40 + 4 * COL, 60, param="Y")
    data(below, "result", first, "value")
    flow(title, first)
    by = node("flow.branch", 40 + 5 * COL, 60)
    data(of, "by", by, "condition")
    flow(first, by)
    untitled = node("variable.set", 40 + 4 * COL, -180, param="Y")
    data(third, "result", untitled, "value")
    flow(titled, untitled, "false")
    flow(untitled, by)
    killer = node("screen.text", 40 + 6 * COL, -100, text="Defeated by {killer}", x=0, anchor=8, font=1,
                  color="#F2EBDD")
    data(get("Y", 40 + 6 * COL, -340), "value", killer, "y")
    flow(by, killer, "true")
    lower = node("variable.change", 40 + 7 * COL, -100, param="Y", by=LINE + 6)
    flow(killer, lower)
    # When and where it comes back: whole seconds; "Revival ..." once the time is up (the server is about to)
    waiting = node("compare.greater", 40 + 6 * COL, 300, b=0.05)
    data(of, "seconds", waiting, "a")
    left = node("flow.branch", 40 + 8 * COL, 60)
    data(waiting, "result", left, "condition")
    flow(lower, left)
    flow(by, left, "false")
    whole = node("math.ceil", 40 + 7 * COL, 300)
    data(of, "seconds", whole, "number")
    dim = "#B5AA96"
    soon = node("screen.text", 40 + 9 * COL, 360, text="Revival ...", x=0, anchor=8, font=1, color=dim)
    data(get("Y", 40 + 9 * COL, 600), "value", soon, "y")
    flow(left, soon, "false")
    in_camp = node("compare.equal", 40 + 8 * COL, 300, b=2)
    data(of, "where", in_camp, "a")
    camp = node("flow.branch", 40 + 9 * COL, 60)
    data(in_camp, "result", camp, "condition")
    flow(left, camp, "true")
    at_own = node("compare.equal", 40 + 9 * COL, 300, b=1)
    data(of, "where", at_own, "a")
    own = node("flow.branch", 40 + 10 * COL, 180)
    data(at_own, "result", own, "condition")
    flow(camp, own, "false")
    for i, (source, out, words) in enumerate([(camp, "true", "Revival in the camp of {camp} in {} s"),
                                              (own, "true", "Revival at your own place in {} s"),
                                              (own, "false", "Revival at the start in {} s")]):
        line = node("screen.text", 40 + 11 * COL, -100 + i * 2 * ROW, text=words, x=0, anchor=8, font=1, color=dim)
        data(whole, "result", line, "number")
        data(get("Y", 40 + 12 * COL, -100 + i * 2 * ROW), "value", line, "y")
        flow(source, line, out)
    frame("While the own figure is defeated: the picture darkened, the title at 36 % of the height, who defeated it "
          "and where and in how many seconds it comes back", 20, -380, 13 * COL, 1700, 2)
    write("standard", "Defeat", "# best3dgame rune (screen; edit it in the editor: asset browser, tab Runes)\n"
          "# Written by tools/menu_rules.py, part of the built-in package \"Standard\": the rune \"Basics\" uses it.\n"
          "# The death screen, drawn with \"Own defeat\" - a project draws its own instead by not using \"Basics\"\n"
          "rune 2 screen\n")


def figure_choice():
    """FigureChoice: while the choice of a figure is open (a character with "figure choice", the templates "Figure"
    of the project), a title, a card per figure - its number, name and description - with the one shown framed, and
    the keys at the bottom. In a world in 3D the cards stand below the models of the row in front of the camera, on a
    map in 2D they stand in a row in the middle with the picture of the figure above them."""
    gold, light, soft = "#E8BE6A", "#F2EBDD", "#B5AA96"
    card_w, card_h, gap = 190, 72, 8  # (a card is at most card_w wide: narrower when many do not fit side by side)
    start = node("screen.frame", 40, 60)
    figures = node("screen.figures", 40, 260)
    size = node("screen.size", 40, 420)
    is_open = node("flow.branch", 40 + COL, 60)
    data(figures, "open", is_open, "condition")
    flow(start, is_open)
    vehicles = node("flow.branch", 40 + 2 * COL, 60)
    data(figures, "vehicles", vehicles, "condition")
    flow(is_open, vehicles, "true")
    title = dict(x=0, y=24, anchor=8, size=1.9, color=gold)
    of_figure = node("screen.text", 40 + 3 * COL, 140, text="Choose your figure", **title)
    of_vehicle = node("screen.text", 40 + 3 * COL, -20, text="Choose your vehicle", **title)
    flow(vehicles, of_vehicle, "true")
    flow(vehicles, of_figure, "false")
    # The keys at the bottom, on a strip over the whole width
    strip = node("screen.box", 40 + 4 * COL, 60, x=0, y=10, width=4000, height=30, anchor=2, color="#14100C", opacity=0.85)
    flow(of_vehicle, strip)
    flow(of_figure, strip)
    keys = node("screen.text", 40 + 5 * COL, 60, x=0, y=16, anchor=2, size=0.95, color=light,
                text="{key left} / {key right}: choose   ·   {key jump}: go   ·   {key character}: change later")
    flow(strip, keys)
    # A card per figure: below its model (x, y: where its feet stand), or in a row in the middle
    each = node("flow.repeat", 40 + 6 * COL, 60)
    data(figures, "count", each, "count")
    flow(keys, each)
    place = (each, "index")
    who = node("screen.figure", 40 + 6 * COL, 300)
    data(place[0], place[1], who, "place")
    middle = node("math.mul", 40 + 6 * COL, 460, b=0.5)
    data(size, "width", middle, "a")
    # The width of a card: the screen shared out among the figures, at most card_w
    slots = node("math.add", 40 + 3 * COL, 900, b=0.4)
    data(figures, "count", slots, "a")
    share = node("math.div", 40 + 4 * COL, 900)
    data(size, "width", share, "a")
    data(slots, "result", share, "b")
    widest = node("math.min", 40 + 5 * COL, 900, b=card_w + gap)
    data(share, "result", widest, "a")
    width = node("math.sub", 40 + 6 * COL, 900, b=gap)
    data(widest, "result", width, "a")
    framed_width = node("math.add", 40 + 7 * COL, 900, b=4)
    data(width, "result", framed_width, "a")
    # (in the row: the place minus the middle of the row, times the width of a card)
    half_count = node("math.mul", 40 + 7 * COL, 620, b=0.5)
    data(figures, "count", half_count, "a")
    from_middle = node("math.sub", 40 + 8 * COL, 620, b=0.5)
    data(place[0], place[1], from_middle, "a")
    centered = node("math.sub", 40 + 9 * COL, 620)
    data(from_middle, "result", centered, "a")
    data(half_count, "result", centered, "b")
    row_x = node("math.mul", 40 + 10 * COL, 620)
    data(centered, "result", row_x, "a")
    data(widest, "result", row_x, "b")
    model_x = node("math.sub", 40 + 7 * COL, 460)
    data(who, "x", model_x, "a")
    data(middle, "result", model_x, "b")
    x = node("math.select", 40 + 11 * COL, 460)
    data(who, "seen", x, "condition")
    data(model_x, "result", x, "if_true")
    data(row_x, "result", x, "otherwise")
    model_y = node("math.add", 40 + 7 * COL, 780, b=6)
    data(who, "y", model_y, "a")
    row_y = node("math.mul", 40 + 8 * COL, 780, b=0.62)
    data(size, "height", row_y, "a")
    y = node("math.select", 40 + 11 * COL, 780)
    data(who, "seen", y, "condition")
    data(model_y, "result", y, "if_true")
    data(row_y, "result", y, "otherwise")
    # The one shown has a gold frame (a larger box behind its card)
    shown = node("compare.equal", 40 + 7 * COL, 160)
    data(place[0], place[1], shown, "a")
    data(figures, "shown", shown, "b")
    framed = node("flow.branch", 40 + 7 * COL, 60)
    data(shown, "result", framed, "condition")
    flow(each, framed, "loop")
    border = node("screen.box", 40 + 8 * COL, -60, height=card_h + 4, anchor=8, color=gold, opacity=1)
    data(framed_width, "result", border, "width")
    data(x, "result", border, "x")
    up = node("math.sub", 40 + 8 * COL, -180, b=2)
    data(y, "result", up, "a")
    data(up, "result", border, "y")
    flow(framed, border, "true")
    # Under the card a button of its size: a click chooses the figure, the mouse over it shows it (the one jump chooses)
    card = node("screen.button", 40 + 9 * COL, 60, text="", height=card_h, anchor=8, color="#14100C")
    data(width, "result", card, "width")
    data(x, "result", card, "x")
    data(y, "result", card, "y")
    flow(framed, card, "false")
    flow(border, card)
    clicked = node("flow.branch", 40 + 9 * COL, -200)
    data(card, "pressed", clicked, "condition")
    flow(card, clicked)
    choose = node("screen.choose_figure", 40 + 10 * COL, -320)
    data(place[0], place[1], choose, "place")
    flow(clicked, choose, "true")
    over = node("flow.branch", 40 + 10 * COL, -200)
    data(card, "hovered", over, "condition")
    flow(clicked, over, "false")
    show = node("screen.show_figure", 40 + 11 * COL, -320)
    data(place[0], place[1], show, "place")
    flow(over, show, "true")
    name_y = node("math.add", 40 + 9 * COL, 300, b=8)
    data(y, "result", name_y, "a")
    name = node("screen.text", 40 + 10 * COL, 60, text="{}  {figure}", anchor=8, size=1.15, color=light)
    for pin_name in ("number", "number2"):
        data(place[0], place[1], name, pin_name)
    data(x, "result", name, "x")
    data(name_y, "result", name, "y")
    # (the card itself over the button: as before, the gold frame of the one shown says where the mouse is)
    face = node("screen.box", 40 + 11 * COL, -60, height=card_h, anchor=8, color="#14100C", opacity=0.92)
    data(width, "result", face, "width")
    data(x, "result", face, "x")
    data(y, "result", face, "y")
    flow(choose, face)
    flow(over, face, "false")
    flow(show, face)
    flow(face, name)
    text_y = node("math.add", 40 + 10 * COL, 300, b=8 + LINE * 1.15 + 8)
    data(y, "result", text_y, "a")
    about = node("screen.text", 40 + 11 * COL, 60, text="{figure_text}", anchor=8, size=0.85, color=soft)
    data(place[0], place[1], about, "number")
    data(x, "result", about, "x")
    data(text_y, "result", about, "y")
    flow(name, about)
    # On a map in 2D the picture of the figure stands on its card (its feet 4 units above it; anchor 2 = from below)
    flat = node("flow.branch", 40 + 12 * COL, 60)
    data(who, "seen", flat, "condition")
    flow(about, flat)
    above = node("math.sub", 40 + 12 * COL, 300, b=-4)
    data(size, "height", above, "a")
    feet = node("math.sub", 40 + 13 * COL, 300)
    data(above, "result", feet, "a")
    data(y, "result", feet, "b")
    picture = node("screen.draw_figure", 40 + 13 * COL, 60, size=4, anchor=2)
    data(place[0], place[1], picture, "place")
    data(x, "result", picture, "x")
    data(feet, "result", picture, "y")
    flow(flat, picture, "false")
    frame("While the choice of a figure is open: the title and the keys, then a card per figure (number, name, "
          "description) below its model - on a map in 2D in a row with its picture. The one shown has a gold frame",
          20, -220, 14 * COL, 1100, 2)
    write("standard", "FigureChoice", "# best3dgame rune (screen; edit it in the editor: asset browser, tab Runes)\n"
          "# Written by tools/menu_rules.py, part of the built-in package \"Standard\": a screen rune uses it (line \"use\").\n"
          "# Draws the choice of a figure (a character with \"figure choice\", the templates \"Figure\" of the project)\n"
          "# while it is open: the keys choose, jump starts; a project may draw its own instead\n"
          "rune 2 screen\n")


def standard_parts():
    """The building blocks of a menu: runes that are run with values instead of being copied."""
    # --- Entry: a button of the menu. What a click does is said by whoever runs it: the flow at its pin "Clicked"
    # (Number: what a placeholder of the text takes, e.g. the place of {save})
    for name, kind, start in [("Text", "text", ""), ("X", "number", 0), ("Y", "number", 0), ("Width", "number", 240),
                              ("Height", "number", 36), ("Anchor", "number", 5), ("Color", "text", "#2A2118"),
                              ("Number", "number", 0)]:
        pin(name, kind, start)
    run = node("event.run", 40, 60)
    button = node("screen.button", 40 + COL, 60, size=1)
    for index, (name, to) in enumerate([("Text", "text"), ("X", "x"), ("Y", "y"), ("Width", "width"),
                                        ("Height", "height"), ("Anchor", "anchor"), ("Color", "color"),
                                        ("Number", "number")]):
        data(get(name, 40 + (index % 4) * 200, 300 + (index // 4) * 80), "value", button, to)
    clicked = node("flow.branch", 40 + 2 * COL, 60)
    data(button, "pressed", clicked, "condition")
    flow(flow(run, button), clicked)
    flow(clicked, node("flow.run_exit", 40 + 3 * COL, 60, name="Clicked"), "true")
    frame("A button of the menu; a click runs what is connected at the flow pin \"Clicked\" of the node that runs "
          "this rune", 20, 20, 4 * COL + 20, 4 * ROW, 3)
    write("standard", "Entry", PART + "# A button of a menu. What a click does is not said here: the rune that runs "
          "this one connects it at the\n# flow pin \"Clicked\" (the node \"Run an exit\" below)\n"
          "rune 2 screen\n")

    # --- Hud / Basics: what the game itself draws into the picture are parts a screen rune shows. "Hud" shows them
    # all (what a project without a screen rune gets), "Basics" all but the HUD of a figure (parts 1 to 4)
    about = {1: "health, stamina, quick bar", 2: "map", 3: "resources, action bar", 4: "marks of a match",
             5: "death screen", 6: "list of the players", 7: "messages", 8: "chat", 9: "build mode, recipes",
             11: "crosshair, names, damage numbers", 12: "the line where the chat is typed",
             "Vitals": "health, stamina and quick bar", "Pouch": "resources"}
    for name, parts, runs, words, uses in [
            ("Basics", [9, 11, 12], [], "Shows what the game itself draws apart from the HUD of a figure: the build mode "
             "and the recipes,\n# crosshair and names, the line where the chat is typed (parts 9, 11 and 12) - and, by "
             "the rune \"Lines\", the messages,\n# the chat and the list of the players, by the rune \"FigureChoice\", "
             "the choice of a figure, by the rune \"Defeat\"\n# the death screen, by the rune \"Build\" the panel of "
             "the build mode, by the rune \"Aim\" the cross in the middle",
             "use \"Lines\"\nuse \"FigureChoice\"\nuse \"Defeat\"\nuse \"Build\"\nuse \"Craft\"\nuse \"Aim\"\n"),
            ("Hud", [2], ["Vitals", "Pouch"], "Shows everything the game itself draws: the HUD of a figure - the map "
             "(part 2), by the runes\n# \"Vitals\" and \"Pouch\" health, stamina, quick bar and the resources -, by the "
             "rune \"Actions\" the action bar, by\n# \"Marks\" the marks of a match and by the rune \"Basics\" the "
             "rest. What a project without a screen rune gets",
             "use \"Actions\"\nuse \"Marks\"\nuse \"Basics\"\n")]:
        last = node("screen.frame", 40, 60)
        for index, part in enumerate(parts):
            col, row = index % 4, index // 4
            shown = node("screen.show_part", 40 + (col + 1) * COL, 60 + row * 2 * ROW, part=part)
            last = flow(last, shown)
        for index, block in enumerate(runs):  # (building blocks of the package that draw a part themselves)
            last = flow(last, node("flow.run_rune", 40 + (len(parts) + index + 1) * COL, 60, param=block))
        frame("Every picture: " + ", ".join([about[part] for part in parts] + [about[block] for block in runs]), 20,
              20, 5 * COL + 20, ((len(parts) + len(runs) + 3) // 4) * 2 * ROW, 2)
        write("standard", name, "# best3dgame rune (screen; edit it in the editor: asset browser, tab Runes)\n"
              "# Written by tools/menu_rules.py, part of the built-in package \"Standard\": a screen rune uses it (line \"use\").\n"
              f"# {words}\nrune 2 screen\n" + uses)

    lines_rune()
    figure_choice()
    defeat_rune()
    marks_rune()
    actions_rune()
    vitals_rune()
    pouch_rune()
    aim_rune()
    build_rune()
    craft_rune()
    keys_rune()

    # --- DisplayOptions / GraphicsOptions: rows "Draw a setting" below each other from Y on
    def settings(name, keys, extras, about):
        for pin_name, start in [("X", 0), ("Y", 0), ("Width", 420), ("Anchor", 5)] + ([("Extras", 0)] if extras else []):
            pin(pin_name, "number", start)
        last = node("event.run", 40, 60)
        every = keys + extras
        for index, key in enumerate(every):
            col, at_y = 40 + (1 + index % 5) * COL, 60 + (index // 5) * 4 * ROW
            row = node("screen.setting", col, at_y, setting=key, height=30)
            for offset, (pin_name, to) in enumerate([("X", "x"), ("Width", "width"), ("Anchor", "anchor")]):
                data(get(pin_name, col, at_y + (2 + offset) * 70 + 40), "value", row, to)
            down = node("math.add", col, at_y + ROW + 20, b=index * STEP)
            data(get("Y", col - 135, at_y + ROW + 60), "value", down, "a")
            data(down, "result", row, "y")
            if index >= len(keys):  # only for a game that has it: "Extras" says how many of them
                wanted = node("compare.greater", col - 135, at_y - 60, b=index - len(keys))
                data(get("Extras", col - 135, at_y - 120), "value", wanted, "a")
                gate = node("flow.branch", col - 135, at_y)
                data(wanted, "result", gate, "condition")
                flow(last, gate)
                flow(gate, row, "true")
                last = row
            else:
                last = flow(last, row)
        frame(about, 20, 20, 6 * COL + 40, ((len(every) + 4) // 5) * 4 * ROW + 40, 4)
        write("standard", name, PART + f"# {about}\nrune 2 screen\n")
    settings("DisplayOptions", DISPLAY, FIGURE, "The settings of display and sound as rows from Y on (34 units each); "
             "Extras = how many of screen shake and minimap follow")

    # The settings of the graphics: which of them there are depends on the game on the screen, so every row that exists moves
    # the next one down
    def graphics_rows():
        about = "The settings of the graphics the game on the screen has, as rows from Y on (34 units each, at most ten times that)"
        for pin_name, start in [("X", 0), ("Y", 0), ("Width", 420), ("Anchor", 5)]:
            pin(pin_name, "number", start)
        var("Row")
        begin = node("variable.set", 40 + COL, 60, param="Row")
        data(get("Y", 40 + COL, 60 + ROW), "value", begin, "value")
        last = flow(node("event.run", 40, 60), begin)
        eleven = node("screen.setting_value", 40, 60 + 2 * ROW, setting="plants")
        step = node("math.select", 40, 60 + 3 * ROW + 40, if_true=31, otherwise=STEP)
        data(eleven, "there", step, "condition")
        across = 4
        top = 60 + 5 * ROW
        for index, key in enumerate(GRAPHICS):
            col, at_y = 40 + (index % across) * 2 * COL, top + (index // across) * 5 * ROW
            row = node("screen.setting", col, at_y, setting=key, height=30)
            for offset, (pin_name, to) in enumerate([("X", "x"), ("Row", "y"), ("Width", "width"), ("Anchor", "anchor")]):
                data(get(pin_name, col, at_y + 220 + offset * 70), "value", row, to)
            down = node("variable.set", col + COL, at_y, param="Row")
            taken = node("math.select", col + COL, at_y + ROW, otherwise=0)
            data(row, "there", taken, "condition")
            data(step, "result", taken, "if_true")
            below = node("math.add", col + COL, at_y + 2 * ROW + 20)
            data(get("Row", col + COL, at_y + 3 * ROW + 20), "value", below, "a")
            data(taken, "result", below, "b")
            data(below, "result", down, "value")
            last = flow(flow(last, row), down)
        end = top + (len(GRAPHICS) // across + 1) * 5 * ROW
        some = node("compare.greater", 40, end + ROW)
        data(get("Row", 40, end + 2 * ROW), "value", some, "a")
        data(get("Y", 40, end + 2 * ROW + 70), "value", some, "b")
        gate = node("flow.branch", 40, end)
        data(some, "result", gate, "condition")
        flow(last, gate)
        nothing = node("screen.text", 40 + COL, end, text=NO_GRAPHICS, size=1, wrap=1)
        for offset, (pin_name, to) in enumerate([("X", "x"), ("Y", "y"), ("Width", "width"), ("Anchor", "anchor")]):
            data(get(pin_name, 40 + COL, end + 200 + offset * 70), "value", nothing, to)
        flow(gate, nothing, "false")
        frame(about, 20, 20, across * 2 * COL + 40, end + 4 * ROW, 4)
        write("standard", "GraphicsOptions", PART + f"# {about}\nrune 2 screen\n")
    graphics_rows()

    # --- Connection: who hosts, the addresses for friends, the players, the host's switch
    for name, kind, start in [("X", "number", 0), ("Y", "number", 0), ("Width", "number", 420), ("Anchor", "number", 5),
                              ("Color", "text", "#F2EBDD"), ("Dim", "text", "#B5AA96")]:
        pin(name, kind, start)
    run = node("event.run", 40, 60)
    both = node("flow.sequence", 40 + COL, 60)
    flow(run, both)
    session = node("screen.session", 40, 60 + 2 * ROW)
    count = [0]

    def line(words, row, color, at_x, at_y, number=None):
        """A line of text `row` lines below Y."""
        count[0] += 1
        drawn = node("screen.text", at_x, at_y, text=words, size=1)
        for offset, (pin_name, to) in enumerate([("X", "x"), ("Anchor", "anchor"), (color, "color")]):
            data(get(pin_name, at_x, at_y + 300 + offset * 70), "value", drawn, to)
        down = node("math.add", at_x, at_y + 130, b=row * 22)
        data(get("Y", at_x - 135, at_y + 200), "value", down, "a")
        data(down, "result", drawn, "y")
        if number:
            data(session, number, drawn, "number")
        return drawn
    hosting = node("flow.branch", 40 + 2 * COL, 60)
    data(session, "hosting", hosting, "condition")
    flow(both, hosting, "then1")
    host = [line(ENGLISH["hosting"], 0, "Color", 40 + 3 * COL, 60), line(ENGLISH["internet"], 1, "Color", 40 + 4 * COL, 60),
            line(ENGLISH["network"], 2, "Color", 40 + 5 * COL, 60)]
    flow(hosting, host[0], "true")
    flow(flow(host[0], host[1]), host[2])
    online = node("flow.branch", 40 + 2 * COL, 60 + 5 * ROW)
    data(session, "online", online, "condition")
    flow(hosting, online, "false")
    flow(online, line(ENGLISH["client"], 0, "Color", 40 + 3 * COL, 60 + 5 * ROW, "ping"), "true")
    flow(online, line(ENGLISH["local"], 0, "Color", 40 + 4 * COL, 60 + 5 * ROW), "false")
    players = line(ENGLISH["players"], 3, "Dim", 40 + 2 * COL, 60 + 10 * ROW, "players")
    flow(both, players, "then2")
    switch = node("screen.setting", 40 + 3 * COL, 60 + 10 * ROW, setting="ai_chat", height=30)
    for offset, (pin_name, to) in enumerate([("X", "x"), ("Width", "width"), ("Anchor", "anchor")]):
        data(get(pin_name, 40 + 3 * COL, 60 + 10 * ROW + 300 + offset * 70), "value", switch, to)
    down = node("math.add", 40 + 3 * COL, 60 + 10 * ROW + 130, b=3 * 22 + 34)
    data(get("Y", 40 + 3 * COL - 135, 60 + 10 * ROW + 200), "value", down, "a")
    data(down, "result", switch, "y")
    flow(players, switch)
    frame("Who hosts, the addresses for friends, the players, the host's switch for the AI", 20, 20, 6 * COL + 20,
          15 * ROW, 5)
    write("standard", "Connection", PART + "# The connection: who hosts and the addresses friends enter, or the server one "
          f"is connected to; the players;\n# the host's switch for the AI in the chat. From Y on, {CONNECTION_HEIGHT} units "
          "high\nrune 2 screen\n")


def jump_marks(source, out, x, y, accent):
    """What a jump and run shows at the top: a badge while the figure has the double jump (power 1) and a large
    "Ziel erreicht!" once the match is won - once drawn by the engine in every side view. Hangs at the flow pin OUT of
    SOURCE; returns the node whose "then3" goes on."""
    both = flow(source, node("flow.sequence", x, y), out)
    has = node("screen.power", x, y + 240, power=1)
    double = flow(both, node("flow.branch", x + COL, y), "then1")
    data(has, "result", double, "condition")
    edge = flow(double, node("screen.box", x + 2 * COL, y, x=0, y=10, width=150, height=26, anchor=8, color="#6FD8E8",
                             opacity=1), "true")
    inner = flow(edge, node("screen.box", x + 3 * COL, y, x=0, y=11, width=148, height=24, anchor=8, color="#14100C",
                            opacity=0.92))
    flow(inner, node("screen.text", x + 4 * COL, y, text="Doppelsprung", x=0, y=15, anchor=8, color="#9FE8F4"))
    state = node("screen.match", x + COL, y + 420)
    won = flow(both, node("flow.branch", x + 2 * COL, y + 240), "then2")
    data(state, "won", won, "condition")
    flow(won, node("screen.text", x + 3 * COL, y + 240, text="Ziel erreicht!", x=0, y=90, anchor=8, size=2.2, font=2,
                   color=accent), "true")
    frame("Oben: das Abzeichen, solange die Figur den Doppelsprung hat (Kraft 1), und \"Ziel erreicht!\", wenn die "
          "Partie gewonnen ist", x - 20, y - 60, 5 * COL, 560, 4)
    return both


def menu(project, about, pages, title=None, **look):
    """The rune "Menu" of a project: a screen rune with nothing but the menu. The screen rune of the project uses it.
    title: the pages of its title screen (the first screen of the game started alone), in the same look."""
    below = add_menu(40, 40, pages, **look)
    if title:
        add_menu(40, below + 80, title, event="screen.title", **{**look, "frame_color": 5})
    write(project, "Menu", "# best3dgame rune (screen; edit it in the editor: asset browser, tab Runes)\n"
          f"# Written by tools/menu_rules.py. The menu of the project (Esc): {about}.\n"
          "# The screen rune of the project uses this rune (its line \"use\"): the event \"Draw the menu\" here runs with it.\n"
          "# Buttons, settings and the connection are building blocks of the package \"Standard\" (nodes \"Run a rune\")\n"
          "rune 2 screen\n")


def on_button(title):
    """The name of a page as the label of the button that leads to it: a menu may shout its titles, not its buttons"""
    return title.capitalize() if title.isupper() else title


def options_pages(title_look, boxes, back, extras=0, texts=("Options", "Graphics", "Controls", "Back"), first=1,
                  graphics_page=True):
    """The pages "options" (display and sound, plus `extras` of FIGURE) and "graphics" of a game with a world. A game
    whose picture is only its screen rune (a map in 2D) has no page "graphics": those settings change nothing there,
    so its "options" is one page."""
    options, graphics, controls, back_word = texts
    if not graphics_page:
        return [dict(title=options, boxes=boxes(0), rows=[
                    ("display", extras), ("gap", 8),
                    ("button", controls, CONTROLS), ("button", back_word, page(back))], **title_look)]
    return [dict(title=options, boxes=boxes(0), rows=[
                ("display", extras), ("gap", 8),
                ("button", on_button(graphics), page(first + 1)), ("button", controls, CONTROLS), ("button", back_word, page(back))],
                 **title_look),
            dict(title=graphics, boxes=boxes(1), rows=[
                ("graphics",), ("gap", 8), ("button", back_word, page(first))], **title_look)]


def title_pages(name, look, boxes, faint, extras=0, size=None,
                texts=("Join a game", "Options", "Graphics", "Controls", "Back"), settings=(), races=False,
                graphics_page=True, landscape=()):
    """The title screen of a game with a world (the first screen of the game started alone, its map or landscape behind it): play,
    play with friends, join, the options of the game. look: what every page shares (title_color ...), boxes(i): the
    ground of page i (0 the first, 1 joining, 2 and 3 the options, 4 a new game, 5 the saved games, 6 asks before one is deleted). settings: names of settings of the
    project - then "Play" leads to a page "New game" that shows them before the world starts. races: "New game" has a
    button "Race" too, to page 7 with the races of the project (the choice is the wish the game brings to the world).
    landscape: more settings of the project, on a page 8 of their own behind a button "Landscape"."""
    join_word, options, graphics, controls, back_word = texts
    play = ([("button", "Continue", page(5)), ("button", "New game", page(4))] if settings else
            [("button", "Play", PLAY), ("button", "Play with friends", PLAY_OPEN)])
    first = dict(look, title=name, boxes=boxes(0), rows=[
        ("gap", 14), *play,
        ("button", on_button(join_word), page(1)), ("button", on_button(options), page(2)), ("button", "Quit the game", QUIT)])
    if size:
        first["title_size"] = size
    pages = [first,
             dict(look, title=join_word, boxes=boxes(1), rows=[
                 ("text", "The address your friend sees under \"Connection\"", faint, 1), ("gap", 10),
                 ("field", "address", "Address"), ("gap", 4),
                 ("button", "Connect", join("address")), ("button", back_word, page(0))]),
             *options_pages(look, lambda i: boxes(2 + i), 0, extras, (options, graphics, controls, back_word), first=2,
                            graphics_page=graphics_page)]
    assert graphics_page or not settings and not races, "the pages after the options count on the page graphics"
    assert not landscape or settings and races, "the page landscape comes after those of the settings and the races"
    if settings:
        pages.append(dict(look, title="New game", boxes=boxes(4), rows=[
            *[("setting", "world:" + s) for s in settings], ("gap", 10),
            *([("button", "Race", page(7))] if races else []),
            *([("button", "Landscape", page(8))] if landscape else []),
            ("button", "Play", PLAY_NEW), ("button", "Play with friends", PLAY_NEW_OPEN), ("button", back_word, page(0))]))
        pages.append(dict(look, title="Saved games", boxes=boxes(5), rows=[  # page 5: the worlds to play on
            ("text", "Last played first", faint, 1), ("gap", 8),
            ("saves", 5, faint), ("open",), ("delete", 6), ("gap", 6), ("button", back_word, page(0))]))
        pages.append(dict(look, title="Delete a game", boxes=boxes(6), rows=[  # page 6: asks before a world is gone
            ("confirm", faint, 5)]))
        if races:  # page 7: the races of the project, before a world
            pages.append(dict(look, title="Race", boxes=boxes(7), rows=[
                ("choose", "race", 4, faint), ("gap", 8), ("button", back_word, page(4))]))
        if landscape:  # page 8: what the land of the new world is like
            pages.append(dict(look, title="Landscape", boxes=boxes(8), rows=[
                *[("setting", "world:" + s) for s in landscape], ("gap", 8), ("button", back_word, page(4))]))
    return pages


def connection_rows(color, dim, back=0, back_word="Back"):
    return [("connection", color, dim), ("gap", 8), ("button", back_word, page(back))]


def main():
    standard_parts()
    # --- TicTacToe: in the middle on the ground of the board, in its colors; a game on the screen has only the
    # settings of the display and the sound
    ink, faint, pale = "#DCE8EA", "#7FA0AC", "#F2D8A0"
    menu("tictactoe", "in the middle on the ground of the board; only the settings of display and sound", [
        dict(title="Pause", title_color=pale, rows=[
            ("text", "{world}", faint, 1), ("gap", 10),
            ("button", "Continue", CONTINUE), ("button", "Options", page(1)), ("button", "Connection", page(2)),
            ("button", "Leave", LEAVE), ("button", "Quit the game", QUIT)]),
        dict(title="Options", title_color=pale, rows=[("display", 0), ("gap", 8), ("button", "Back", page(0))]),
        dict(title="Connection", title_color=pale, rows=connection_rows(ink, faint)),
    ], title=[  # the game started alone (best3dgame --project TicTacToe): play, with friends, join, options
        dict(title="Tic Tac Toe", title_color=pale, title_size=3, rows=[
            ("gap", 14),
            ("button", "Play", PLAY), ("button", "Play with friends", PLAY_OPEN), ("button", "Join a game", page(1)),
            ("button", "Options", page(2)), ("button", "Quit the game", QUIT)]),
        dict(title="Join a game", title_color=pale, rows=[
            ("text", "The address your friend sees under \"Connection\"", faint, 1), ("gap", 10),
            ("field", "address", "Address"), ("gap", 4),
            ("button", "Connect", join("address")), ("button", "Back", page(0))]),
        dict(title="Options", title_color=pale, rows=[("display", 0), ("gap", 8), ("button", "Back", page(0))]),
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
            ("button", "Continue", CONTINUE), ("button", "Options", page(1)), ("button", "Connection", page(3)),
            ("button", "Leave", LEAVE), ("button", "Quit the game", QUIT)]),
        *options_pages(dict(title_size=2.2), lambda _: grid(492), 0, 1,
                       ("OPTIONS", "GRAPHICS", "Controls", "Back")),
        dict(title="CONNECTION", title_size=2.2, boxes=grid(492), rows=connection_rows(chalk, grey)),
    ], title=title_pages("RENNEN", dict(title_size=2.2), lambda i: grid(492 if i else 322), grey, 1, 2.8,
                         ("JOIN A GAME", "OPTIONS", "GRAPHICS", "Controls", "Back")),
       colors=dict(text=chalk, accent="#E0564A", field="#101216", border="#4A4E58"), button="#2A2E36", anchor=4,
         at=(36, 0), ground="#000000", dim=0.4, size=(250, 40), gap=10, frame_color=1)

    # --- Verteidigung: a dark wooden board in the middle, the title in gold
    parchment, dim, gold = "#E8E0D0", "#A8A090", "#F2D8A0"

    def board(width, height):
        return [dict(x=0, y=0, width=width + 4, height=height + 4, anchor=5, color="#5A4426", opacity=1),
                dict(x=0, y=0, width=width, height=height, anchor=5, color="#1C150E", opacity=1)]
    menu("verteidigung", "a dark wooden board in the middle, the title in gold", [
        dict(title="Verteidigung", title_color=gold, title_size=2.4, boxes=board(344, 508), rows=[
            ("text", "{world}", dim, 1), ("gap", 10),
            ("button", "Continue", CONTINUE), ("button", "Character", CHARACTER), ("button", "Race", page(5)),
            ("button", "Options", page(1)), ("button", "Connection", page(3)), ("button", "Debug", page(4)),
            ("button", "Leave", LEAVE), ("button", "Quit the game", QUIT)]),
        *options_pages(dict(title_color=gold), lambda i: board(480, 480 if i else 520), 0, 2),
        dict(title="Connection", title_color=gold, boxes=board(480, 300), rows=connection_rows(parchment, dim)),
        # What only this game needs for trying things out: its rules (GameMode.rune) hear the buttons "debug"
        dict(title="Debug", title_color=gold, boxes=board(344, 384), rows=[
            ("press", "Next phase", "debug", 1), ("press", "Defeat all enemies", "debug", 2),
            ("press", "Restart the match", "debug", 3), ("press", "Give resources (50 each)", "debug", 4),
            ("gap", 8), ("button", "Debug panel", DEBUG), ("button", "Back", page(0))]),
        # page 5: the races of the project (its templates "Race"); the server checks the choice
        dict(title="Race", title_color=gold, boxes=board(344, 340), rows=[
            ("choose", "race", 4, dim), ("gap", 8), ("button", "Back", page(0))]),
    ], title=title_pages("Verteidigung", dict(title_color=gold), lambda i: [board(344, 344), board(480, 300),
                         board(480, 520), board(480, 480), board(480, 468), board(480, 534), board(480, 260),
                         board(344, 340), board(480, 500)][i], dim, 2, 2.4,
                         settings=("Runden", "Schwierigkeit", "Vorbereitung", "Gebiet"), races=True,
                         landscape=("Berge", "Berge im Tal", "Seen", "Flüsse", "Wald", "Wetter", "Tag", "Nacht")),
       colors=dict(text=parchment, accent="#E8BE6A", field="#120D09", border="#5A4426"), button="#3A2C1C", anchor=5,
         ground="#000000", dim=0.5, size=(280, 36), gap=8, frame_color=6)

    # --- Runen: a strip at the right edge
    violet, pale = "#E6DCF6", "#A898C8"

    def strip(width):
        return [dict(x=0, y=0, width=width, height=10, anchor=9, color="#1C1630", opacity=0.95, full_height=True),
                dict(x=width, y=0, width=3, height=10, anchor=9, color="#8A6AD0", opacity=1, full_height=True)]
    menu("runen", "a strip at the right edge", [
        dict(title="Runen", title_color="#D8C8F2", boxes=strip(300), rows=[
            ("text", "{world}", pale, 1), ("gap", 10),
            ("button", "Continue", CONTINUE), ("button", "Character", CHARACTER), ("button", "Options", page(1)),
            ("button", "Connection", page(3)), ("button", "Debug panel", DEBUG), ("button", "Leave", LEAVE),
            ("button", "Quit the game", QUIT)]),
        *options_pages(dict(title_color="#D8C8F2"), lambda _: strip(500), 0, 2),
        dict(title="Connection", title_color="#D8C8F2", boxes=strip(500), rows=connection_rows(violet, pale)),
    ], title=title_pages("Runen", dict(title_color="#D8C8F2"), lambda i: strip(500 if i else 300), pale, 2),
       colors=dict(text=violet, accent="#B090F0", field="#140F22", border="#4A3A6C"), button="#33284C", anchor=6,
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
          "rune 2 screen\nuse \"Menu\"\nuse \"@Standard/Hud\"\n")

    # --- Sprunglauf: a band at the bottom with the entries side by side, its other pages a board in the middle
    white, sky = "#F4F8FF", "#A8C8E8"
    blue = [dict(x=0, y=0, width=484, height=444, anchor=5, color="#F2C84A", opacity=1),
            dict(x=0, y=0, width=480, height=440, anchor=5, color="#102A44", opacity=1)]
    menu("sprunglauf", "a band at the bottom with the entries side by side", [
        dict(title="Pause", title_color="#F2C84A", title_size=2.6, row=True, anchor=2, at=(0, 26), size=(150, 44),
             boxes=[dict(x=0, y=0, width=10, height=160, anchor=1, color="#102A44", opacity=0.95, full_width=True),
                    dict(x=0, y=160, width=10, height=3, anchor=1, color="#F2C84A", opacity=1, full_width=True)],
             rows=[("gap", 12), ("button", "Continue", CONTINUE), ("button", "Options", page(1)),
                   ("button", "Connection", page(3)), ("button", "Leave", LEAVE), ("button", "Quit", QUIT)]),
        *options_pages(dict(title_color="#F2C84A"), lambda _: blue, 0),
        dict(title="Connection", title_color="#F2C84A", boxes=blue, rows=connection_rows(white, sky)),
    ], title=title_pages("Sprunglauf", dict(title_color="#F2C84A"), lambda _: blue, sky, 0, 2.6),
       colors=dict(text=white, accent="#F2C84A", field="#0A1E32", border="#3C6E9C"), button="#2C5E8A", anchor=5,
         ground="#0C1C30", dim=0.5, size=(240, 36), gap=8, frame_color=4)
    jump_marks(node("screen.frame", 40, 100), "out", 40 + COL, 100, "#F2C84A")
    write("sprunglauf", "Hud", "# best3dgame rune (screen; edit it in the editor: asset browser, tab Runes)\n"
          "# Written by tools/menu_rules.py. The game draws its built-in HUD, this rune the double jump and the goal; the\n"
          "# menu (Esc) is the rune \"Menu\", which this one uses\n"
          "rune 2 screen\nuse \"Menu\"\nuse \"@Standard/Hud\"\n")

    # --- Pixelsprung: hard-edged boxes like an old console game - a night-blue board with a thick lime frame in the
    # middle, no transparency
    cream, lime = "#FFF4D6", "#B8E05A"
    board = [dict(x=0, y=0, width=492, height=452, anchor=5, color="#000000", opacity=1),
             dict(x=0, y=0, width=484, height=444, anchor=5, color=lime, opacity=1),
             dict(x=0, y=0, width=472, height=432, anchor=5, color="#1C1838", opacity=1)]
    menu("pixelsprung", "a night-blue board with a thick lime frame in the middle, like an old console game", [
        dict(title="Pause", title_color=lime, title_size=2.6, boxes=board,
             rows=[("gap", 12), ("button", "Continue", CONTINUE), ("button", "Options", page(1)),
                   ("button", "Connection", page(2)), ("button", "Leave", LEAVE), ("button", "Quit", QUIT)]),
        # (a map in 2D: no page "Graphics" - the picture is drawn without the world in 3D those settings are for)
        *options_pages(dict(title_color=lime), lambda _: board, 0, graphics_page=False),
        dict(title="Connection", title_color=lime, boxes=board, rows=connection_rows(cream, "#A8A0D8")),
    ], title=title_pages("Pixelsprung", dict(title_color=lime), lambda _: board, "#A8A0D8", 0, 3.0,
                         graphics_page=False),
       colors=dict(text=cream, accent=lime, field="#110E24", border="#5A4E9A"), button="#3A3270", anchor=5,
         ground="#0E0C1E", dim=0.55, size=(240, 36), gap=8, frame_color=4)
    # Its HUD: the built-in parts but the death screen (5), and a picture that goes dark after a defeat - the figure
    # falls apart first (0.5 s), then black until it is back at the start, where the picture fades in again. While it
    # is dark (or fades in) the HUD is gone
    frame("Jedes Bild: das eingebaute HUD ohne Todesbildschirm - nur wenn das Bild nicht dunkel ist -, und nach einer "
          "Niederlage wird es dunkel", 20, 0, 11 * COL + 40, 420, 2)
    start = node("screen.frame", 40, 40)
    clear = flow(start, node("flow.branch", 40 + COL, 40))
    last = clear
    for i, part in enumerate(["Vitals", 2, "Pouch", 6, 7, 8, 9, 11]):
        drawn = node("flow.run_rune", 40 + (i + 2) * COL, 40, param=PACKAGE + part) if isinstance(part, str) else \
            node("screen.show_part", 40 + (i + 2) * COL, 40, part=part)
        last = flow(last, drawn, "true" if i == 0 else "out")
    marks = jump_marks(last, "out", 40 + 10 * COL, 560, lime)
    dark = flow(marks, node("screen.box", 40 + 11 * COL, 40, x=0, y=0, width=4000, height=4000, anchor=5,
                            color="#05040A", opacity=0), "then3")
    flow(clear, dark, "false")
    defeat = node("screen.defeat", 40, 200)
    # (dark = clamp((defeated for - 0.5) / 0.6); fading in = clamp(1 - back for / 0.35); the larger of the two)
    late = node("math.sub", 40 + COL, 200, b=0.5)
    data(defeat, "since", late, "a")
    slow = node("math.div", 40 + 2 * COL, 200, b=0.6)
    data(late, "result", slow, "a")
    falls = node("math.clamp", 40 + 3 * COL, 200, **{"from": 0, "to": 1})
    data(slow, "result", falls, "number")
    since = node("math.div", 40 + COL, 300, b=0.35)
    data(defeat, "back", since, "a")
    left = node("math.sub", 40 + 2 * COL, 300, a=1)
    data(since, "result", left, "b")
    rises = node("math.clamp", 40 + 3 * COL, 300, **{"from": 0, "to": 1})
    data(left, "result", rises, "number")
    both = node("math.max", 40 + 4 * COL, 250)
    data(falls, "result", both, "a")
    data(rises, "result", both, "b")
    data(both, "result", dark, "opacity")
    bright = node("compare.less", 40 + 5 * COL, 250, b=0.01) # (not darkened at all: the HUD shows)
    data(both, "result", bright, "a")
    data(bright, "result", clear, "condition")
    write("pixelsprung", "Hud", "# best3dgame rune (screen; edit it in the editor: asset browser, tab Runes)\n"
          "# Written by tools/menu_rules.py. The built-in HUD without its death screen, and the picture darkens after a\n"
          "# defeat until the figure is back; the menu (Esc) is the rune \"Menu\", which this one uses\n"
          "rune 2 screen\nuse \"Menu\"\n")

    # --- Funkstille: a dark strip at the left with a rust-red line like a warning sign; the title over its picture
    paper, ash, rust = "#E8E4DA", "#9A968C", "#C0503A"

    def band(width):
        return [dict(x=0, y=0, width=width, height=10, anchor=7, color="#101214", opacity=0.92, full_height=True),
                dict(x=width, y=0, width=4, height=10, anchor=7, color=rust, opacity=1, full_height=True)]
    picture = dict(image="titel.jpg", x=0, y=0, height=0, anchor=5, full_width=True)
    menu("funkstille", "a dark strip at the left with a rust-red line, the title over the picture of the tower", [
        dict(title="FUNKSTILLE", title_color=paper, title_size=2.4, boxes=band(330), rows=[
            ("text", "{world}", ash, 1), ("gap", 10),
            ("button", "Continue", CONTINUE), ("button", "Character", CHARACTER), ("button", "Options", page(1)),
            ("button", "Connection", page(3)), ("button", "Leave", LEAVE), ("button", "Quit the game", QUIT)]),
        *options_pages(dict(title_color=paper), lambda _: band(500), 0, 2),
        dict(title="Connection", title_color=paper, boxes=band(500), rows=connection_rows(paper, ash)),
    ], title=title_pages("FUNKSTILLE", dict(title_color=paper), lambda i: [picture, *band(500 if i else 330)], ash, 2,
                         2.6),
       colors=dict(text=paper, accent="#E07A5A", field="#0C0E10", border="#4A4E52"), button="#262A2E", anchor=4,
         at=(40, 0), ground="#000000", dim=0.35, size=(250, 36), gap=8, frame_color=1)

    # --- The package "Standard": the look of the engine (dark panel, gold), English with a German language file.
    # "Menu" = what a project gets that draws no menu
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
                *options_pages(dict(title_size=2.2), lambda i: panel(480, 470 if i else 510), 0, 2, english),
                dict(title="Connection", title_size=2.2, boxes=panel(480, 300),
                     rows=connection_rows(light, soft, back_word="Back"))]
    for name, entries, height, about in [
            ("Menu", [("button", "Continue", CONTINUE), ("button", "Options", page(1)), ("button", "Connection", page(3)),
                      ("button", "Leave", LEAVE), ("button", "Quit the game", QUIT)], 330,
             "# The plain menu (Esc) of the engine as a rune: what a project gets whose screen rune draws none. Use it in\n"
             "# your own (project.txt: use \"Standard\"; the screen rune: use \"@Standard/Menu\") or copy it and change it\n")]:
        add_menu(40, 40, standard_pages(entries, height), package="", **standard)
        write("standard", name, "# best3dgame rune (screen; edit it in the editor: asset browser, tab Runes)\n"
              "# Written by tools/menu_rules.py, part of the built-in package \"Standard\". English; lang/de.txt beside the\n"
              "# runes says the texts in German.\n" + about + "rune 2 screen\n")
    german = {"Continue": "Weiterspielen", "Character": "Charakter", "Options": "Optionen", "Graphics": "Grafik",
              "Controls": "Steuerung", "Connection": "Verbindung", "Debug panel": "Debug-Leiste", "Leave": "Verlassen",
              "Quit the game": "Spiel beenden", "Quit": "Beenden", "Back": "Zurück",
              "Race": "Rasse", "Side": "Seite", "You play as {race}.": "Du spielst als {race}.",
              "You fight for {side}.": "Du kämpfst für {side}.",
              # (a title screen)
              "Play": "Spielen", "Play with friends": "Mit Freunden spielen", "Join a game": "Spiel beitreten",
              "New game": "Neues Spiel", "Saved games": "Gespeicherte Spiele",
              "More saved games": "Weitere gespeicherte Spiele", "No saved games yet.": "Noch keine gespeicherten Spiele.",
              "Others can join: yes": "Andere können beitreten: ja", "Others can join: no": "Andere können beitreten: nein",
              "Delete a game ...": "Ein Spiel löschen ...", "Cancel deleting": "Löschen abbrechen",
              NO_GRAPHICS: "Das Bild dieses Spiels ist einfach: Für seine Grafik gibt es nichts einzustellen.",
              "Delete a game": "Spiel löschen", "Delete {save} for good?": "{save} endgültig löschen?",
              "Delete": "Löschen", "Keep it": "Behalten",
              "Last played first": "Zuletzt gespielte zuerst",
              "Address": "Adresse", "Connect": "Verbinden",
              "The address your friend sees under \"Connection\"": "Die Adresse, die dein Freund unter \"Verbindung\" sieht",
              # (titles in capitals, as the race writes them)
              "OPTIONS": "OPTIONEN", "GRAPHICS": "GRAFIK", "CONNECTION": "VERBINDUNG", "JOIN A GAME": "SPIEL BEITRETEN",
              # (the choice of a figure)
              "Choose your figure": "Wähle deine Figur", "Choose your vehicle": "Wähle dein Fahrzeug",
              # (the list of the players)
              "{} player": "{} Spieler", "{} players": "{} Spieler",
              # (the marks of a match)
              "Resting: you recover faster · move: get up": "Du ruhst: du erholst dich schneller · Bewegen: aufstehen",
              "{key use}: lie down (recover)": "{key use}: hinlegen (erholen)",
              # (the action bar and the build mode)
              "Gather": "Sammeln", "Craft": "Herstellen", "Build": "Bauen", "Missing: {recipe_missing}": "Fehlt: {recipe_missing}",
              "Build: {build_name} ({build_cost})": "Bauen: {build_name} ({build_cost})",
              "Build: {build_name}": "Bauen: {build_name}",
              "Not possible: {build_problem}": "Geht nicht: {build_problem}",
              "Not possible: {build_problem} · {key build-remove}: tear down ({build_back} back)":
              "Geht nicht: {build_problem} · {key build-remove}: abreißen ({build_back} zurück)",
              "{key attack}: build · {key build-turn}: turn · {key build-remove}: tear down ({build_back} back) · "
              "{key build}: done": "{key attack}: bauen · {key build-turn}: drehen · "
              "{key build-remove}: abreißen ({build_back} zurück) · {key build}: fertig",
              "{key attack}: build · {key build-turn}: turn · {key build-next}: next · {key build-remove}: tear down · "
              "{key build}: done": "{key attack}: bauen · {key build-turn}: drehen · {key build-next}: nächstes · "
              "{key build-remove}: abreißen · {key build}: fertig",
              # (the key bindings; and names the built-in examples give the keys, project.txt "key")
              "Attack": "Angreifen", "Strike": "Zuschlagen", "Use, open": "Benutzen, öffnen",
              "Search, use": "Durchsuchen, benutzen",
              "Standard keys": "Standardtasten", "Key": "Taste", "Alternative": "Alternative", "Gamepad": "Gamepad",
              "Press a button of the gamepad · {button backspace}: none · {button esc}: leave it":
                  "Knopf des Gamepads drücken · {button backspace}: keiner · {button esc}: so lassen",
              "Press a key or a mouse button · {button backspace}: none · {button esc}: leave it":
                  "Taste oder Maustaste drücken · {button backspace}: keine · {button esc}: so lassen",
              "Red line: this key triggers another command too.":
                  "Rote Linie: Diese Taste löst auch einen anderen Befehl aus.",
              "Click a key to choose another. Fixed: {button esc} {button pad-start} menu, {button enter} chat.":
                  "Klick auf eine Taste wählt eine andere. Fest: {button esc} {button pad-start} Menü, {button enter} Chat.",
              # (the death screen)
              "You have fallen": "Du bist gefallen", "Defeated by {killer}": "Besiegt von {killer}",
              "Revival ...": "Wiederbelebung ...",
              "Revival in the camp of {camp} in {} s": "Wiederbelebung im Lager von {camp} in {} s",
              "Revival at your own place in {} s": "Wiederbelebung an deinem eigenen Platz in {} s",
              "Revival at the start in {} s": "Wiederbelebung am Start in {} s",
              "{key left} / {key right}: choose   ·   {key jump}: go   ·   {key character}: change later":
                  "{key left} / {key right}: wählen   ·   {key jump}: los   ·   {key character}: später wechseln",
              **{ENGLISH[key]: GERMAN[key] for key in ENGLISH}}
    write_language(os.path.join(PACKAGES, "standard", "lang", "de.txt"), german, "the package \"Standard\"")
    # Words only one project draws belong to its own language file, not to the package (the project's come first)
    write_language(os.path.join(ASSETS, "verteidigung", "lang", "de.txt"), {
        # (the debug page of its menu; its rules say what the buttons do)
        "Debug": "Debug", "Next phase": "Phase weiter", "Defeat all enemies": "Alle Gegner besiegen",
        "Restart the match": "Partie neu beginnen", "Give resources (50 each)": "Rohstoffe geben (je 50)",
        # (what its project.txt calls the keys)
        "Attack, fell a tree, build": "Schlagen, Baum fällen, bauen",
        "Pick up, use, lie down": "Aufheben, benutzen, hinlegen",
        # (its page for a new game)
        "Landscape": "Landschaft"},
        "the example \"Verteidigung\"")


def write_language(out, german, whose):
    """A language file: lines "English" = "German" (what is the same in both is left out)."""
    os.makedirs(os.path.dirname(out), exist_ok=True)
    with open(out, "w", encoding="utf-8", newline="\n") as f:
        f.write(f"# best3dgame language file of {whose}: the texts its screen runes draw, in German\n"
                "# (written by tools/menu_rules.py; lines \"English\" = \"Translation\", as assets/lang)\n")
        for english_text, german_text in german.items():
            if english_text != german_text:
                f.write(f"{text(english_text)} = {text(german_text)}\n")
    print(out)


if __name__ == "__main__":
    main()
