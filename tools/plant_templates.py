#!/usr/bin/env python3
"""The nature of the built-in examples: plants (templates of the base type "plant", src/world/Plants.h, with the values of
four species), what lies on the ground of their landscapes (base type "detail", src/world/Details.h) and what lives in the
air of them (fields of the landscape). The engine knows none of it - a project has what it carries in its templates.txt.

The generators of the examples write them with write_plants(), write_details() and LIFE; on its own the script renews them
in the projects whose templates are not generated:

    python tools/plant_templates.py            # Verteidigung, Rennen, Sprunglauf and the test project "landscape"
"""
import os
import re

HERE = os.path.dirname(os.path.abspath(__file__))
PROJECTS = os.path.join(HERE, "..", "assets", "projects")

# What all four have in common
COMMON = dict(shapes=3, wood_color="#CEAD81", furrow_color="#3C332B", size_min=0.8, size_max=1.35, regrow=900)

PLANTS = {
    # A short, strong trunk that soon forks into a wide, gnarled crown
    "Eiche": dict(growth="forking", shapes=3, shape_seed=0, trunk_min=3.96, trunk_max=5.06, trunk_radius=0.32,
                  trunk_tip=0.35, lean=2.29, crooked=0.06, crown_start=0.5, branches=5, branch_angle=48.7,
                  branch_angle_top=48.7, branch_length=0.75, taper=0.4, branch_thickness=0.65, gnarl=0.2, rise=0.06,
                  droop=0.25, side_branches=4, side_angle=42.97, side_length=0.6, side_start=0.3, twigs=3,
                  twig_angle=40.11, twig_length=0.55, twig_start=0.35, leaf="broad", leaf_color="#426C2D",
                  through_color="#739538", leaf_size=1.15, leaf_cards=7, leaf_top=0, drops_leaves=1, bark="furrows",
                  bark_color="#695B4D", moss=1, shade=3.8, work=12, pieces=6),
    # A slender white trunk with dark bands, thin hanging twigs
    "Birke": dict(growth="forking", shapes=2, shape_seed=3, trunk_min=9.9, trunk_max=12.1, trunk_radius=0.18,
                  trunk_tip=0.2, lean=4.0, crooked=0.03, crown_start=0.35, branches=10, branch_angle=42.97,
                  branch_angle_top=42.97, branch_length=0.32, taper=0.75, branch_thickness=0.55, gnarl=0.2, rise=0.05,
                  droop=0.6, side_branches=3, side_angle=34.38, side_length=0.55, side_start=0.25, twigs=2,
                  twig_angle=28.65, twig_length=0.6, twig_start=0.3, leaf="small", leaf_color="#577C35",
                  through_color="#739538", leaf_size=0.85, leaf_cards=7, leaf_top=1, drops_leaves=1, bark="bands",
                  bark_color="#CECBC4", furrow_color="#35302F", moss=0, shade=3.8, work=12, pieces=6),
    # A pointed cone of drooping branches down to the ground
    "Fichte": dict(growth="tiers", shapes=3, shape_seed=5, trunk_min=11.7, trunk_max=14.3, trunk_radius=0.26,
                   trunk_tip=0, lean=1.72, crooked=0.05, crown_start=0.0923, crown_spread=0.0231, tier_spacing=0.32,
                   even_tiers=1, branches=5, branch_angle=101.3, branch_angle_top=75.96, branch_length=0.25,
                   taper=0.8923, crown_curve=0.9, branch_thickness=0.16154, gnarl=0.06, rise=-0.0175, droop=0.14,
                   tips_up=0.25, stubs=0, side_branches=0, leaf="twigs", leaf_color="#34543D", through_color="#4B6530",
                   leaf_size=1, leaf_top=1, drops_leaves=0, bark="scales", bark_color="#594D44", moss=0, shade=2.8,
                   work=10, pieces=5),
    # A tall bare trunk, reddish farther up, with a loose crown and dead stubs below it
    "Kiefer": dict(growth="tiers", shapes=2, shape_seed=8, trunk_min=13.5, trunk_max=16.5, trunk_radius=0.28,
                   trunk_tip=0, lean=1.72, crooked=0.3, crown_start=0.5, crown_spread=0.1, tier_spacing=0.8,
                   even_tiers=0, branches=3, branch_angle=71.62, branch_angle_top=34.38, branch_length=0.22667,
                   taper=0.765, crown_curve=0.7, branch_thickness=0.32, gnarl=0.25, rise=0.08, droop=0, tips_up=0,
                   stubs=6, side_branches=2, side_angle=40.11, side_length=0.45, side_start=0.4, leaf="tufts",
                   leaf_color="#425F35", through_color="#4B6530", leaf_size=1.2, leaf_cards=7, leaf_top=1,
                   drops_leaves=0, bark="plates", bark_color="#615245", bark_top_color="#A2693F", bark_top_from=6,
                   moss=0, shade=2.8, work=10, pieces=5),
}

INTRO = ("# The plants of this project (base type plant): how they grow, what they look like, what felling them takes and "
         "gives.\n# The values come from tools/plant_templates.py\n")


# What lies on the ground: per 100 m2 (shore: per 10 m of it). The order counts where several could lie at a spot
DETAILS = {
    # Ferns in patches in the shade
    "Farn": dict(look="fern", color="#345A1C", second_color="#6A9632", size_min=0.45, size_max=0.95, wind=1, scattered=0,
                 under_plants=6.1111, groups=1),
    # A belt of reed with cattails, in the shallow water
    "Schilf": dict(look="reed", color="#4A6A2C", second_color="#9A9455", top_color="#4A2E1C", top_share=1, size_min=0.9,
                   size_max=1.7, wind=1, scattered=0, shore=11.4286, groups=1),
    "Uferstein": dict(look="stone", color="#77736A", second_color="#5E5A52", top_color="#4C5A26", top_share=0.55,
                      size_min=0.12, size_max=0.45, scattered=0, shore=1.7143),
    # Broken branches under the trees and driftwood
    "Zweig": dict(look="branch", color="#5B4B3B", second_color="#6E665A", size_min=0.8, size_max=2.2, scattered=0,
                  under_plants=0.7778, shore=0.4286),
    # Mossy stones, most of them where it is steep; also those around a spring
    "Feldstein": dict(look="stone", color="#77736A", second_color="#5E5A52", top_color="#4C5A26", top_share=0.55,
                      size_min=0.12, size_max=0.52, scattered=0.0889, under_plants=0.2222, slopes=1.3333, sources=1),
    # The large blocks of a cave or a waterfall a river comes from
    "Quellfels": dict(look="boulder", color="#7A756B", second_color="#5A564E", top_color="#4C5A26", top_share=0.6,
                      size_min=0.6, size_max=1.4, scattered=0, sources=1),
}
DETAIL_INTRO = ("# What lies on the ground of the landscape (base type detail, named in its field \"details\"): only to look at.\n"
                "# The values come from tools/plant_templates.py\n")
# What lives in the landscape (1 = as usual), after the other fields of its template
LIFE = dict(fog_banks=1, birds=1, butterflies=1, beetles=1, midges=1, fireflies=1, frogs=1)


def life_text():
    return "".join(f'property "{key}" {value}\n' for key, value in LIFE.items())


def plant_text(name, item=None):
    """item: what felling it gives (name of an item of the project)."""
    values = COMMON | PLANTS[name]
    if item:
        values |= {"item": f'"{item}"', "yield": 1, "piece_yield": 1}
    else:
        values |= {"fellable": 0}  # (nobody has a tool there, and it would give nothing)
        for key in ("work", "pieces", "regrow"):
            values.pop(key)
    return f'template "{name}" plant\n' + "".join(f'property "{key}" {value}\n' for key, value in values.items())


def write_plants(templates_file, names, item=None):
    """Puts these species at the end of a templates.txt, in place of the plants it had."""
    with open(templates_file, encoding="utf-8") as f:
        text = f.read()
    text = text.replace(INTRO, "")
    text = re.sub(r'^template "[^"\n]*" plant\n(?:property .*\n?)*', "", text, flags=re.M)
    text = text.rstrip("\n") + "\n" + INTRO + "".join(plant_text(name, item) for name in names)
    with open(templates_file, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    print(f"{os.path.relpath(templates_file, os.path.join(HERE, '..'))}: {', '.join(names)}")


def write_details(templates_file, landscape):
    """Puts the details at the end of a templates.txt, in place of those it had, and names them in this landscape, with
    what lives there."""
    with open(templates_file, encoding="utf-8") as f:
        text = f.read()
    text = text.replace(DETAIL_INTRO, "")
    text = re.sub(r'^template "[^"\n]*" detail\n(?:property .*\n?)*', "", text, flags=re.M)
    start = text.index(f'template "{landscape}" landscape\n')
    body = re.compile(r'(?:property .*\n)*').match(text, text.index("\n", start) + 1)
    fields = re.sub(r'property "(?:details|' + "|".join(LIFE) + r')" .*\n', "", body.group())
    fields += f'property "details" "{", ".join(DETAILS)}"\n' + life_text()
    text = text[:body.start()] + fields + text[body.end():]
    text = text.rstrip("\n") + "\n" + DETAIL_INTRO
    for name, values in DETAILS.items():
        text += f'template "{name}" detail\n' + "".join(f'property "{key}" {value}\n' for key, value in values.items())
    with open(templates_file, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    print(f"{os.path.relpath(templates_file, os.path.join(HERE, '..'))}: {', '.join(DETAILS)}")


def write_air(templates_file, landscape):
    """The landscape of a project with a map of its own: only what lives above it (the map makes the ground). Its template
    is written anew at the end."""
    with open(templates_file, encoding="utf-8") as f:
        text = f.read()
    intro = "# The air above the map (project.txt \"landscape\"): weather, length of the day and what lives there\n"
    text = text.replace(intro, "")
    text = re.sub(r'^template "[^"\n]*" landscape\n(?:property .*\n?)*', "", text, flags=re.M)
    text = text.rstrip("\n") + "\n" + intro + f'template "{landscape}" landscape\nproperty "weather" changeable\n' + life_text()
    with open(templates_file, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)


ALL = ("Eiche", "Birke", "Kiefer", "Fichte")

if __name__ == "__main__":
    write_plants(os.path.join(PROJECTS, "verteidigung", "templates.txt"), ALL, item="Holz")
    write_plants(os.path.join(PROJECTS, "rennen", "templates.txt"), ALL)
    write_plants(os.path.join(PROJECTS, "sprunglauf", "templates.txt"), ALL)
    write_plants(os.path.join(HERE, "testprojects", "landscape", "templates.txt"), ALL, item="Holz")
    write_details(os.path.join(PROJECTS, "verteidigung", "templates.txt"), "Tal")
    write_details(os.path.join(HERE, "testprojects", "landscape", "templates.txt"), "Land")
    write_air(os.path.join(PROJECTS, "rennen", "templates.txt"), "Landschaft")
    write_air(os.path.join(PROJECTS, "sprunglauf", "templates.txt"), "Landschaft")
