#!/usr/bin/env python3
"""Writes the built-in package "Natur" (assets/packages/natur/templates.txt): plants and landscapes for any project, as
templates of the base types "plant" (src/world/Plants.h) and "landscape" (docs/testing/projects.md). The engine knows
none of them - a project has them by the line `use "Natur"` in its project.txt and names them "@Natur/Eiche".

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

ALL = tuple(PLANTS)

LANDSCAPES = {
    # A valley: mountains around, groves of broadleaf trees and of conifers, a lake and brooks
    "Tal": dict(mountains="range", inner_mountains="none", lakes="few", rivers="brooks", pond=1, grass=1,
                plant_density="normal", plants='"Birke 3, Eiche 7 | Kiefer 35, Fichte 65"', weather="changeable",
                day_minutes=15, night_minutes=5),
    # Open country: low hills to the horizon, single birches and oaks, more water, mostly sunny
    "Hügelland": dict(mountains="hills", inner_mountains="hills", lakes="some", rivers="brooks", pond=1, grass=1,
                      plant_density="sparse", plants='"Birke 2, Eiche"', weather="sunny", day_minutes=15, night_minutes=5),
}


def template_text(name, base, values, replaces=None):
    head = f'template "{name}" {base}\n' + (f'replaces "{replaces}"\n' if replaces else "")
    return head + "".join(f'property "{key}" {value}\n' for key, value in values.items())


def write_package():
    os.makedirs(PACKAGE, exist_ok=True)
    with open(os.path.join(PACKAGE, "templates.txt"), "w", encoding="utf-8", newline="\n") as f:
        f.write('# The built-in package "Natur": plants (how they grow and what they look like) and landscapes made of them.\n'
                "# Written by tools/plant_templates.py\n")
        f.write("".join(template_text(name, "landscape", values) for name, values in LANDSCAPES.items()))
        f.write("".join(template_text(name, "plant", COMMON | values) for name, values in PLANTS.items()))
    print("assets/packages/natur/templates.txt:", ", ".join([*LANDSCAPES, *PLANTS]))


INTRO = ("# The plants of the package \"Natur\" as they are here: they can be felled and give wood. Everything else is as there\n"
         "# (tools/plant_templates.py)\n")


def write_stand_ins(templates_file, item):
    """Puts them at the end of a templates.txt, in place of the plants it had. item: what felling gives."""
    with open(templates_file, encoding="utf-8") as f:
        text = f.read()
    text = text.replace(INTRO, "")
    text = re.sub(r'^template "[^"\n]*" plant\n(?:(?!template ).*\n?)*', "", text, flags=re.M)
    text = text.rstrip("\n") + "\n" + INTRO + "".join(
        template_text(name, "plant", {"fellable": 1, "item": f'"{item}"'}, f"@Natur/{name}") for name in ALL)
    with open(templates_file, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    print(f"{os.path.relpath(templates_file, os.path.join(HERE, '..'))}: {', '.join(ALL)}")


if __name__ == "__main__":
    write_package()
    write_stand_ins(os.path.join(PROJECTS, "verteidigung", "templates.txt"), "Holz")
    write_stand_ins(os.path.join(HERE, "testprojects", "landscape", "templates.txt"), "Holz")
