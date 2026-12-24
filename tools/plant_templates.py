#!/usr/bin/env python3
"""Writes the built-in package "Natur" (assets/packages/natur/templates.txt): plants, what lies on the ground between them
and landscapes for any project, as templates of the base types "plant" (src/world/Plants.h), "detail" (src/world/Details.h)
and "landscape" (docs/testing/projects.md), with the animals of the air as fields of the landscapes. The engine knows none
of them - a project has them by the line `use "Natur"` in its project.txt and names them "@Natur/Eiche".

What felling gives is a matter of the rules of a project: the plants of the package cannot be felled. A project where
they can has templates of its own that stand in for them (`replaces "@Natur/Eiche"`) and say only what differs -
write_stand_ins() writes these for Verteidigung and the test project "landscape":

    python tools/plant_templates.py
"""
import os
import re

HERE = os.path.dirname(os.path.abspath(__file__))
PROJECTS = os.path.join(HERE, "..", "assets", "projects")
PACKAGE = os.path.join(HERE, "..", "assets", "packages", "natur")

# What all four have in common
COMMON = dict(shapes=3, wood_color="#CEAD81", furrow_color="#3C332B", size_min=0.8, size_max=1.35, fellable=0, regrow=900)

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
TREES = tuple(PLANTS)

# No tree: several short stems that lean outwards under a dense, rounded crown; one walks through it. No landscape of
# the package names it: it is there for the maps and landscapes of a project
PLANTS["Busch"] = dict(growth="forking", shapes=3, shape_seed=12, trunk_min=0.5, trunk_max=0.75, trunk_radius=0.05,
                       trunk_tip=0.6, lean=5, crooked=0.08, roots=0.6, stems=5, stem_spread=44, blocks=0, crown_start=0.45,
                       branches=3, branch_angle=42, branch_angle_top=30, branch_length=0.72, taper=0.25,
                       branch_thickness=0.7, gnarl=0.14, rise=0.05, droop=0.1, side_branches=2, side_angle=42,
                       side_length=0.6, side_start=0.3, twigs=0, leaf="small", leaf_color="#4B7031",
                       through_color="#7C9A3C", leaf_size=0.62, leaf_cards=6, leaf_top=1, drops_leaves=0, bark="furrows",
                       bark_color="#66543F", moss=0, size_min=0.7, size_max=1.4, shade=1.3, work=3, pieces=0)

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
# What lives in the landscape (1 = as usual), after the other fields of its template
LIFE = dict(fog_banks=1, birds=1, butterflies=1, beetles=1, midges=1, fireflies=1, frogs=1)
# Both, for a landscape of the package
NATURE = dict(details=f'"{", ".join(DETAILS)}"') | LIFE

LANDSCAPES = {
    # A valley: mountains around, groves of broadleaf trees and of conifers, a lake and brooks
    "Tal": dict(mountains="range", inner_mountains="none", lakes="few", rivers="brooks", pond=1, grass=1,
                plant_density="normal", plants='"Birke 3, Eiche 7 | Kiefer 35, Fichte 65"', weather="changeable",
                day_minutes=15, night_minutes=5) | NATURE,
    # Open country: low hills to the horizon, single birches and oaks, more water, mostly sunny
    "Hügelland": dict(mountains="hills", inner_mountains="hills", lakes="some", rivers="brooks", pond=1, grass=1,
                      plant_density="sparse", plants='"Birke 2, Eiche"', weather="sunny", day_minutes=15, night_minutes=5) | NATURE,
    # A meadow without mountains, to the horizon; also the air over a map built by hand (weather, birds, insects)
    "Wiese": dict(mountains="hills", mountain_height=0, hill_height=8, hill_length=160, lakes="none", rivers="none",
                  pond=1, grass=1, plant_density="sparse", plants='"Birke 2, Eiche"', weather="changeable",
                  day_minutes=15, night_minutes=5) | NATURE,
}


def template_text(name, base, values, replaces=None):
    head = f'template "{name}" {base}\n' + (f'replaces "{replaces}"\n' if replaces else "")
    return head + "".join(f'property "{key}" {value}\n' for key, value in values.items())


def write_package():
    os.makedirs(PACKAGE, exist_ok=True)
    with open(os.path.join(PACKAGE, "templates.txt"), "w", encoding="utf-8", newline="\n") as f:
        f.write('# The built-in package "Natur": plants (how they grow and what they look like), what lies on the ground between\n'
                '# them (base type detail, only to look at) and landscapes made of them.\n'
                "# Written by tools/plant_templates.py\n")
        f.write("".join(template_text(name, "landscape", values) for name, values in LANDSCAPES.items()))
        f.write("".join(template_text(name, "plant", COMMON | values) for name, values in PLANTS.items()))
        f.write("".join(template_text(name, "detail", values) for name, values in DETAILS.items()))
    print("assets/packages/natur/templates.txt:", ", ".join([*LANDSCAPES, *PLANTS, *DETAILS]))


INTRO = ("# The plants of the package \"Natur\" as they are here: they can be felled and give wood. Everything else is as there\n"
         "# (tools/plant_templates.py)\n")


def write_stand_ins(templates_file, item):
    """Puts them at the end of a templates.txt, in place of the plants it had. item: what felling gives."""
    with open(templates_file, encoding="utf-8") as f:
        text = f.read()
    text = text.replace(INTRO, "")
    text = re.sub(r'^template "[^"\n]*" plant\n(?:(?!template ).*\n?)*', "", text, flags=re.M)
    text = text.rstrip("\n") + "\n" + INTRO + "".join(
        template_text(name, "plant", {"fellable": 1, "item": f'"{item}"'}, f"@Natur/{name}") for name in TREES)
    with open(templates_file, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    print(f"{os.path.relpath(templates_file, os.path.join(HERE, '..'))}: {', '.join(TREES)}")


if __name__ == "__main__":
    write_package()
    write_stand_ins(os.path.join(PROJECTS, "verteidigung", "templates.txt"), "Holz")
    write_stand_ins(os.path.join(HERE, "testprojects", "landscape", "templates.txt"), "Holz")
