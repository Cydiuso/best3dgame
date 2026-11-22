"""Erzeugt das Level des Beispielprojekts "Sprunglauf" (Jump-and-Run in Seitenansicht) als Szene:
assets/szenen/sprunglauf/szene.txt. Aufruf: python tools/sprunglauf_level.py [ZIEL]

Das Level besteht aus Blöcken im 2-m-Raster (scene/Scene.h, kBlockSize): Spalte i liegt bei x = 2i .. 2i + 2, die
Bodenhöhe einer Spalte in Blöcken steht in GROUND (0 = Grube bis zum Gelände hinunter – wer hineinfällt, ist
abgestürzt). Gespielt wird in der Ebene z = 0. Maße passend zur Spielart des Projekts (rules/SideScroller.h):
Sprung 3,1 m hoch (eine Stufe von 2 m geht, zwei nicht), gut 5 m weit (Lücke von zwei Blöcken geht, vier nicht);
mit Doppelsprung (Sprungfeder) 4 m hoch und über vier Blöcke.
"""
import sys

BLOCK = 2.0

# Abschnitte von links nach rechts: (Anzahl Spalten, Bodenhöhe in Blöcken)
SECTIONS = [
    (10, 3),          # Start
    (4, 4),           # eine Stufe hinauf ...
    (4, 3),           # ... und wieder hinunter
    (2, 0),           # erste Grube
    (10, 3),          # Ebene mit dem ersten Wurzelwicht
    (1, 4), (5, 5),   # Treppe
    (9, 0),           # breite Grube mit zwei schwebenden Plattformen
    (10, 4),          # Ebene: zweiter Wurzelwicht, am Ende die Sprungfeder
    (6, 6),           # Wand, 4 m hoch: nur mit Doppelsprung
    (4, 0),           # weite Grube: nur mit Doppelsprung
    (10, 5),          # Ebene mit dem dritten Wurzelwicht und einem Hindernis
    (1, 4), (5, 3),   # Treppe hinunter
    (2, 0),           # letzte Grube
    (7, 3),           # Ziel
]
FIRST = -45  # Spalte ganz links

ground = []
for count, height in SECTIONS:
    ground += [height] * count
column = lambda n: FIRST + n          # n-te Spalte von links
x_of = lambda i: i * BLOCK + BLOCK / 2  # Mitte der Spalte i

entities = []  # (asset, x, y, z, yaw, scale, variant, name, floating)


def add(asset, x, y, z=0.0, yaw=0.0, scale=1.0, variant=0.5, name=None, floating=False):
    entities.append((asset, x, y, z, yaw, scale, variant, name or asset, floating))


def top(i):
    return ground[i - FIRST] * BLOCK


# Boden: je Spalte Blöcke vom Gelände bis zur Bodenhöhe; die oberste Lage Gras, darunter Stein in der Tiefe
for n, height in enumerate(ground):
    for level in range(height):
        look = "block.gras" if level >= height - 2 else "block.stein"
        add(look, x_of(column(n)), level * BLOCK, name="Boden")
# Begrenzung links und rechts (hohe Steinwände)
for i in (FIRST - 1, FIRST + len(ground)):
    for level in range(8):
        add("block.stein", x_of(i), level * BLOCK, name="Wand")
# Schwebende Plattformen über der breiten Grube (Oberkante wie die Treppe davor: 10 m)
for i in (-7, -6, -3, -2):
    add("block.stein", x_of(i), 4 * BLOCK, name="Plattform")
# Hindernis auf der Ebene hinter der weiten Grube
add("block.stein", x_of(27), top(27), name="Hindernis")

# Start, Ziel, Gegner, Sprungfeder
add("spawn", x_of(-43), top(-43), yaw=90, name="Start")
add("modell.nexus", x_of(42), top(42), name="Ziel")
for i in (-20, 5, 24):
    add("gegner", x_of(i), top(i), yaw=-90, name="Wurzelwicht")
add("aufsammeln.feder", x_of(9), top(9), name="Sprungfeder")  # direkt vor der Wand: unverfehlbar

# Bäume: einige stehen hinten auf den Blöcken (die Figur läuft davor vorbei), viele dahinter auf der Wiese
for i, asset, variant in ((-40, "baum.birke", 0.3), (-22, "baum.eiche", 0.7), (-12, "baum.birke", 0.6),
                          (2, "baum.kiefer", 0.4), (12, "baum.eiche", 0.5), (22, "baum.birke", 0.8),
                          (33, "baum.kiefer", 0.7), (40, "baum.eiche", 0.3)):
    add(asset, x_of(i) + 0.3, top(i), z=-1.4, yaw=(i * 37) % 360, scale=0.8, variant=variant, name="Baum",
        floating=True)
for n in range(22):  # weit genug hinten, damit die Figur davor gut zu sehen bleibt
    x = -100 + n * 9.4 + (n * 7919 % 5) - 2
    z = -30 - (n * 104729 % 40)
    asset = ("baum.fichte", "baum.eiche", "baum.kiefer", "baum.birke")[n * 31 % 4]
    add(asset, x, 0, z=z, yaw=(n * 53) % 360, scale=1.5 + (n * 17 % 6) * 0.1, variant=(n * 29 % 10) / 10.0, name="Wald")

# Reihenfolge im Szenenbaum: erst, was man sucht (Start, Ziel, Gegner, Sprungfeder), dann die Blöcke und die Bäume
# je in einer Gruppe (Lage der Gruppe 0/0: die Koordinaten der Kinder bleiben, wie sie sind)
is_block = lambda e: e[0].startswith("block.")
is_tree = lambda e: e[0].startswith("baum.")
ordered = [(e, 0) for e in entities if not is_block(e) and not is_tree(e)]
for title, pick in (("Blöcke", is_block), ("Bäume", is_tree)):
    group = len(ordered) + 1
    ordered.append((("gruppe", 0, 0, 0, 0, 1, 0.5, title, False), 0))
    ordered += [(e, group) for e in entities if pick(e)]

lines = ["szene 1", "name Sprunglauf", "gelaende eigen 127.5 eben 0", "seed 4711", "zeit 15.5"]
vorlagen, schwebt = [], []
for number, ((asset, x, y, z, yaw, scale, variant, name, floating), parent) in enumerate(ordered, 1):
    lines.append(f"objekt {number} {parent} {asset} {x:g} {y:g} {z:g} {yaw:g} {scale:g} {variant:g} {name}")
    if floating:
        schwebt.append(f"schwebt {number}")
    if asset == "gegner":
        vorlagen.append(f"vorlage {number} Wurzelwicht")
target = sys.argv[1] if len(sys.argv) > 1 else "assets/szenen/sprunglauf/szene.txt"
with open(target, "w", encoding="utf-8", newline="\n") as out:
    out.write("\n".join(lines + schwebt + vorlagen) + "\n")
print(f"geschrieben: {target}, {len(entities)} Objekte, {len(ground)} Spalten "
      f"(x {FIRST * BLOCK:g} bis {(FIRST + len(ground)) * BLOCK:g} m)")
