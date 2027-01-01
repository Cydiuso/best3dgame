// Where projects lie (logic/Project.h): those added from another folder are found by the name in their project.txt,
// are listed beside those of the projects folder, keep their folder when renamed and lose no file when taken out.
// Also what templates.txt holds: types, landscapes, plants and the templates of packages,
// and that saving changes only the lines of what was changed.
// Works in a data folder of its own below the temporary folder of the system
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "logic/Project.h"
#include "models/TreeModels.h"
#include "net/Content.h"
#include "net/Protocol.h"
#include "rules/Resources.h"
#include "scene/Scene.h"
#include "world/Details.h"
#include "world/World.h"

namespace fs = std::filesystem;

namespace {
void require(bool ok, const char* what) {
    if (ok) return;
    std::fprintf(stderr, "FAILED: %s\n", what);
    std::exit(1);
}

void writeProject(const fs::path& dir, const char* name) {
    fs::create_directories(dir);
    std::ofstream(dir / "project.txt") << "name \"" << name << "\"\n";
}

bool listed(const char* name) {
    const std::vector<std::string> names = listProjects();
    return std::count(names.begin(), names.end(), name) == 1;
}
} // namespace

// Types of templates a project makes itself: saved with the templates, and the templates follow their type
void templateTypes(const fs::path& dir) {
    writeProject(dir, "Typed");
    std::string error;
    std::optional<Project> project = Project::load(dir, error);
    require(project.has_value(), "load the project with types");
    const auto number = [](const char* key, double value) {
        return PropertyDef{.key = key, .name = key, .value = value, .min = 0, .max = 50, .unit = "m", .help = "a \"quoted\" help"};
    };
    BaseTypeDef weapon{.key = "weapon", .name = "Waffe", .properties = {number("radius", 2)}};
    require(project->setType({}, weapon, error), "a new type");
    require(!project->setType({}, weapon, error), "its key only once");
    require(!project->setType({}, {.key = "enemy", .name = "Enemy", .properties = {}}, error), "no key of the engine");
    project->templates.push_back({.name = "Ball", .base = "weapon", .type = project->findType("weapon")});
    project->templates.back().fillDefaults();
    require(project->templates.back().value("radius") == 2, "starts with the standard");
    for (TemplateProperty& p : project->templates.back().properties) p.value = 7;

    weapon.properties.push_back(number("recoil", 4));
    weapon.properties.back().share = "Crates"; // (a weight among all of this list)
    weapon.properties[0].listed = true;        // (shown beside it)
    require(project->setType("weapon", weapon, error), "one more field");
    require(project->templates.back().value("radius") == 7 && project->templates.back().value("recoil") == 4,
            "a template keeps its values and gets the new field");
    require(!project->removeType("weapon"), "a type that is used stays");
    require(project->save(dir, error), "save");

    const std::optional<Project> again = Project::load(dir, error);
    require(again && again->types.size() == 1 && again->templates.size() == project->templates.size(), "types and templates are there again");
    const PropertyDef& field = again->types[0]->properties[1];
    require(field.key == "recoil" && field.max == 50 && field.unit == "m" && field.help == "a \"quoted\" help" && field.share == "Crates" && !field.listed &&
                again->types[0]->properties[0].listed,
            "with all of a field");
    require(again->templates.back().type == again->types[0] && again->templates.back().value("radius") == 7, "the template knows its type");

    // A screen rune that shows a name of a template gets its translation along
    Rune screen{.path = "Shop", .kind = RuneKind::Screen};
    require(screen.graph.parseLine({"node", "1", "template.text", "0", "0"}, error), "a node that shows a template");
    project->languages.push_back({.code = "de", .texts = {{"Ball", "Kugel"}, {"Wheel", "Rad"}}, .own = 2});
    const ScreenStyle style = project->screenStyle(screen);
    require(style.translations.size() == 1 && style.translations[0].text == "Kugel", "the translation of its name");

    // The options of a choice are moved: every template keeps its own
    PropertyDef fuse{.key = "fuse", .name = "Fuse", .value = 0, .min = 0, .max = 0, .unit = {}, .help = {}, .kind = PropertyKind::Choice};
    fuse.options = {{"none", "None"}, {"short", "Short"}, {"long", "Long"}};
    weapon.properties.push_back(fuse);
    require(project->setType("weapon", weapon, error), "a choice");
    project->templates.back().set("fuse", 2);
    weapon.properties.back().options = {{"long", "Long"}, {"none", "None"}};
    require(project->setType("weapon", weapon, error) && project->templates.back().value("fuse") == 0, "still \"Long\"");
    weapon.properties[0].max = 1; // (a limit that is being dragged)
    require(project->setType("weapon", weapon, error) && project->templates.back().value("radius") == 7, "the value stays");
    weapon.properties[1].name = "radius"; // (shown like the key of another)
    require(project->setType("weapon", weapon, error) && project->templates.back().value("radius") == 7, "a key goes before a name");

    project->templates.clear();
    require(project->removeType("weapon") && project->types.empty(), "an unused type goes");
}

// The landscape of a project (base type "landscape"), settings that set a value of a template, and what a world is made
// of from both (WorldSettings)
// Which differences between two states of the templates a running match takes over
// A type whose templates stand on maps, one that names a scene, and what the rules find in that scene
void placedTypes(const fs::path& dir) {
    writeProject(dir, "Placed");
    std::string            error;
    std::optional<Project> project = Project::load(dir, error);
    require(project.has_value(), error.c_str());
    BaseTypeDef piece{.key = "piece", .name = "Piece", .properties = {{.key = "width", .name = "Width", .value = 2, .min = 0.5, .max = 9, .unit = "m"}}, .placed = true};
    BaseTypeDef level{.key = "level", .name = "Level", .properties = {{.key = "map", .name = "Map", .kind = PropertyKind::Scene}}};
    require(project->setType({}, piece, error) && project->setType({}, level, error), error.c_str());
    project->templates.push_back({.name = "Barrel", .base = "piece", .type = project->findType("piece")});
    project->templates.push_back({.name = "First", .base = "level", .type = project->findType("level")});
    project->templates.back().setText("map", "Bay \"one\"");
    require(project->save(dir, error), error.c_str());
    project = Project::load(dir, error);
    require(project.has_value(), error.c_str());
    require(project->findType("piece")->placed && !project->findType("level")->placed, "whether its things stand on maps");
    require(project->templates.back().text("map") == "Bay \"one\"" && project->namesScene("Bay \"one\"") && !project->namesScene("Bay") && !project->namesScene(""),
            "the scene a template names");

    Scene scene = Scene::flatMap("Bay");
    const uint32_t group = scene.add("group", 0, {10, 0, 0}, 90);
    for (const float x : {3.0f, 7.0f}) {
        SceneEntity* e = scene.find(scene.add("marker", 0, {x, 0, 0}, x > 5 ? 270.0f : 90.0f));
        e->grounded = false, e->position.y = x + 1, e->templateName = "Barrel", e->name = "B", e->size = {2, 3, 2};
    }
    SceneEntity* inner = scene.find(scene.add("marker", group, {1, 0, 0}, 0));
    inner->grounded = false, inner->position.y = 5, inner->templateName = "Barrel", inner->name = "Last";
    std::optional<Scene> again = Scene::parse(scene.text(), scene.heightBytes(), error);
    require(again.has_value(), error.c_str());
    const auto world = again->makeWorld();
    require(countSceneThings(*again, "Barrel") == 3 && countSceneThings(*again, "Last") == 1 && countSceneThings(*again, "") == 0, "counted by template and name");
    int left = 0, right = 0;
    for (int place = 1; place <= 3; ++place) {
        const SceneThing thing = sceneThing(*again, world->terrain(), "Barrel", place);
        require(thing.found && thing.width > 0 && thing.height > 0, "each of them");
        if (thing.position.x == 3) ++right, require(!thing.left && thing.position.y == 4 && thing.width == 2 && thing.height == 3, "its place and size");
        if (thing.position.x == 7) ++left, require(thing.left && thing.position.y == 8, "it faces left");
    }
    require(left == 1 && right == 1 && !sceneThing(*again, world->terrain(), "Barrel", 4).found && !sceneThing(*again, world->terrain(), "Barrel", 0).found, "and no more");
}

void changesOfTemplates() {
    std::vector<AssetTemplate> was;
    std::string error;
    require(Project::parseTemplates(R"(type weapon "Weapon"
field damage number 2 0 90 "" "Damage" ""
field hint text 0 0 0 "" "Hint" ""
template "Orc" enemy
template "Wall" structure
template "Drill" weapon
template "Rope" weapon
template "Hill" landscape
)", was, error), "templates to change");
    std::vector<AssetTemplate> now = was;
    int left = 0;
    require(templateChanges(was, now, left).empty() && left == 0, "the same templates differ in nothing");
    now[0].set("health", 77);
    now[1].set("box_height", 3); // (those that stand have their box)
    now[2].set("damage", 5);
    now[3].setText("hint", "swing");
    now[4].set("own", 1); // (a new property)
    const std::vector<TemplateChange> changes = templateChanges(was, now, left);
    require(changes == std::vector<TemplateChange>{{"Orc", "health", 77, ""}, {"Drill", "damage", 5, ""}, {"Rope", "hint", 0, "swing"}},
            "the values a running match takes over");
    require(left == 2, "a box and a new property wait for the next start");
    require(applyTemplateChanges(was, changes) && !applyTemplateChanges(was, changes), "values are taken over once");
    require(templateChanges(was, now, left).empty() && left == 2, "nothing more to take over");
    now = was;
    std::swap(now[2], now[3]);
    require(templateChanges(was, now, left).empty() && left == 1, "another order waits");
    now = was;
    now.erase(now.begin() + 2);
    now.push_back(now[0]);
    now.back().name = "Troll";
    require(templateChanges(was, now, left).empty() && left == 2, "a template removed and a new one wait");
    now = was;
    now[3].setText("hint", std::string(kMaxChangedText + 1, 'x'));
    require(templateChanges(was, now, left).empty() && left == 1, "a very long text waits");

    // The messages: changes, and that a client has them
    TemplatesMsg msg{.revision = 70000, .values = {{2, "damage", -1.25, ""}, {3, "hint", 0, std::string(kMaxChangedText, 'y')}}};
    const std::vector<uint8_t> bytes = encode(ServerMessage(msg));
    require((int)bytes.size() <= kMaxPacketSize, "changes fit into a packet");
    const auto read = decodeServerMessage(bytes);
    const auto* got = read ? std::get_if<TemplatesMsg>(&*read) : nullptr;
    require(got && got->revision == 70000 && got->values.size() == 2 && got->values[0].index == 2 && got->values[0].value == -1.25 &&
                got->values[1].property == "hint" && got->values[1].text == msg.values[1].text, "changes of templates over the network");
    require(!decodeServerMessage(std::span(bytes).first(bytes.size() - 1)), "a message cut short is none");
    const auto known = decodeClientMessage(encode(ClientMessage(TemplatesKnownMsg{70000})));
    require(known && std::get_if<TemplatesKnownMsg>(&*known) && std::get<TemplatesKnownMsg>(*known).revision == 70000, "the answer of a client");
}

void landscapes(const fs::path& dir) {
    fs::create_directories(dir);
    std::ofstream(dir / "project.txt") << "name \"Land\"\nlandscape \"Tal\"\narea 250\nfeatures\n"
                                          "setting \"Lakes\" 1 \"None = 0, Few = 1, Many = 3\" sets \"Tal.lakes\"\n"
                                          "setting \"Health\" 50 \"Weak = 20, Strong = 50\" sets \"Goblin.health\"\n"
                                          "setting \"Rounds\" 5 \"5, 10\"\n";
    std::ofstream(dir / "templates.txt") << "template \"Tal\" landscape\nproperty \"mountains\" high\nproperty \"rivers\" stream\n"
                                            "property \"weather\" stormy\nproperty \"night_minutes\" 30\nproperty \"pond\" 0\n"
                                            "template \"Moor\" landscape\nproperty \"plant_density\" very_dense\n"
                                            "template \"Goblin\" enemy\nproperty \"Gold\" 2\n";
    std::string error;
    std::optional<Project> loaded = Project::load(dir, error);
    require(loaded && loaded->landscape == "Tal" && loaded->findLandscape("Moor") && !loaded->findLandscape("Goblin"), "a landscape");
    require(loaded->hasWorld() && loaded->landscapeFromSeed(), "its worlds are made from their seed");
    require(loaded->settings.size() == 3 && loaded->settings[0].sets == "Tal.lakes" && loaded->settings[2].sets.empty(), "what settings set");

    // The standards of the settings, then what was chosen
    Project project = *loaded;
    require(project.applySettings({}).empty(), "every setting finds its field");
    WorldSettings world = project.worldSettings({.mode = 1});
    require(world.mountains == 3 && world.lakes == 1 && world.rivers == 3 && world.weather == 3 && world.nightMinutes == 30 &&
                world.dayMinutes == 15 && !world.pond && world.grass && world.generated() && world.mode == 1,
            "a world of the template");
    project = *loaded;
    require(project.applySettings({{"Lakes", 3}, {"Health", 20}, {"Rounds", 10}, {"Goblin.Gold", 9}, {"Tal.mountains", 99}}).empty(),
            "settings, and fields named directly");
    require(project.worldSettings({}).lakes == 3 && project.worldSettings({}).mountains == 3, "chosen, within the limits of the field");
    require(world.form == LandForm{}, "gentle hills in a valley, unless the landscape says otherwise");
    Project shaped = *loaded;
    require(shaped.applySettings({{"Tal.hills", 1}, {"Tal.hill_height", 500}, {"Tal.mountain_height", 0}, {"Tal.step_height", 12}}).empty(),
            "the shape of the land");
    const LandForm form = shaped.worldSettings({}).form;
    require(form.hills == LandForm::Hills::Dunes && form.hillHeight == LandForm::kMaxHillHeight && form.mountainHeight == 0 &&
                form.stepHeight == 12 && form.mountainsFrom == 900, "its values, within their limits");
    // Mountains that begin near the level middle rise from its edge, without a wall around it
    WorldSettings early;
    early.mountains = 3;
    early.form.mountainsFrom = 300;
    early.clamp();
    const Heightmap high(7, early);
    float step = 0;
    for (int i = 0; i < 360; ++i) {
        const float a = (float)i * kPi / 180;
        for (float r = 230; r < 300; r += 8)
            step = std::max(step, std::abs(high.heightAt(std::cos(a) * (r + 8), std::sin(a) * (r + 8)) - high.heightAt(std::cos(a) * r, std::sin(a) * r)));
    }
    require(step < 12, "no wall around the middle");
    const AssetTemplate& goblin = project.templates[(size_t)project.templateIndex("Goblin")];
    require(goblin.value("health") == 20 && goblin.value("Gold") == 9, "also of an enemy, also a value of the project");
    require(project.applySettings({{"Tal.unknown", 1}, {"Nobody.health", 1}, {"Tal.plants", 1}}).size() == 3, "what is no number field is reported");

    // Saved and loaded again; a template gets another name
    project = *loaded;
    project.templates[(size_t)project.templateIndex("Tal")].name = "Valley";
    project.renameTemplateReferences("Tal", "Valley");
    require(project.landscape == "Valley" && project.settings[0].sets == "Valley.lakes" && project.settings[1].sets == "Goblin.health", "references follow");
    require(project.save(dir, error), "save");
    const std::optional<Project> again = Project::load(dir, error);
    require(again && again->landscape == "Valley" && again->settings[0].sets == "Valley.lakes" && again->settings[0].standard == 1 &&
                again->worldSettings({}) == project.worldSettings({}), "all of it is there again");

    // A map of its own: from a landscape it names itself, or built by hand - the weather is that of the project
    const Scene fromSeed = Scene::seedMap("Map", 7, "Moor");
    const std::optional<Scene> read = Scene::parse(fromSeed.text(), {}, error);
    require(read && read->landscape == "Moor" && read->seed == 7, "a scene keeps its landscape");
    world = loaded->worldSettings({}, &*read);
    require(world.trees == 3 && world.mountains == 2 && world.pond && world.weather == 3 && world.nightMinutes == 30, "a map from a landscape");
    const Scene custom = Scene::customMap("Map", 64, 0);
    world = loaded->worldSettings({}, &custom);
    require(world.generated() && world.weather == 3 && world.mountains == WorldSettings{}.mountains, "a map built by hand");

    // Without a landscape: no world at all, one that is missing or no project a flat bare ground
    project = *loaded;
    project.landscape.clear();
    require(!project.hasWorld() && project.worldSettings({}).empty && !project.worldSettings({}).generated(), "a game on the screen");
    project.landscape = "Nowhere";
    require(project.hasWorld() && project.worldSettings({}).bare && !project.landscapeFromSeed(), "a missing landscape: bare ground");
    require(Project::none().worldSettings({}).bare && Project::none().worldSettings({}).areaMeters == 0, "no project: bare ground");

    // A project named by its folder (--project PATH)
    require(projectFromArgument("Some name") == "Some name", "a name stays a name");
    require(projectFromArgument(dir.string()) == "Land" && projectDirFor("Land") == dir, "a path: found there");
    std::string note;
    require(Project::ofWorld("Land", {{"Lakes", 0}}, note).worldSettings({}).lakes == 0, "as a world has it");
    setOpenProject({}, {});
}

// Plants: species are templates (world/Plants.h); without any nothing grows, and the shares say what does
void plants(const fs::path& dir) {
    writeProject(dir, "Plants");
    std::ofstream(dir / "project.txt", std::ios::app) << "landscape \"Marsh\"\n";
    std::ofstream(dir / "templates.txt") << "template \"Fern\" plant\nproperty \"shapes\" 2\nproperty \"trunk_min\" 1\n"
                                            "property \"trunk_max\" 1.5\n"
                                            "template \"Bamboo\" plant\nproperty \"growth\" tiers\nproperty \"shapes\" 4\n"
                                            "property \"item\" \"Cane\"\nproperty \"work\" 5\n"
                                            "template \"Cane\" item\n"
                                            "template \"Marsh\" landscape\nproperty \"plants\" \"Fern 3, Bamboo | Fern\"\n";
    std::string error;
    auto project = Project::load(dir, error);
    require(project.has_value(), "loads");
    require(project->worldSettings({}).plants == "Fern 3, Bamboo | Fern", "the landscape says what grows");
    Project renamed = *project;
    renamed.renameTemplateReferences("Fern", "Giant fern");
    require(renamed.worldSettings({}).plants == "Giant fern 3, Bamboo | Giant fern", "a new name follows into the landscape");
    const auto catalog = Project::plantCatalogOf(project->templates);
    require(catalog && catalog->plants.size() == 2 && catalog->models == 6, "two species with their shapes");
    require(catalog->plants[1].growth == PlantGrowth::Tiers && catalog->plants[1].itemId == 1 && catalog->plants[1].work == 5,
            "their values");
    require(catalog->named("bamboo") == 1 && catalog->named("Oak") == -1 && catalog->meant("Oak") == 0, "found by name");
    require(catalog->modelOf(0, 0.99f) == 1 && catalog->modelOf(1, 0.0f) == 2 && catalog->modelOf(1, 0.99f) == 5, "models");

    const PlantMix mix = PlantMix::parse("Fern 3, Bamboo | Oak 5 | Bamboo", *catalog);
    require(mix.groups.size() == 2 && mix.groups[0].size() == 2, "a group of names nobody knows is left out");
    float low = 0.1f, high = 0.9f;
    require(mix.pick(0.0f, low) == 0 && mix.pick(0.0f, high) == 1 && high > 0.59f && high < 0.61f, "picked by the shares");

    WorldSettings settings;
    settings.plants = "Fern 3, Bamboo";
    const World a(7, settings, catalog), b(7, settings, catalog), bare(7, settings), none(7, {}, catalog);
    require(!a.trees().empty() && a.trees().size() == b.trees().size(), "they grow");
    for (size_t i = 0; i < a.trees().size(); i += 97)
        require(a.trees()[i].species == b.trees()[i].species && a.trees()[i].model == b.trees()[i].model &&
                    a.trees()[i].trunkRadius == b.trees()[i].trunkRadius, "the same everywhere");
    require(bare.trees().empty() && none.trees().empty(), "nothing grows without plants or without a mix");

    // A map: its plants name templates; those of an older version ("tree.fern") are the template of that name
    fs::create_directories(dir / "map");
    std::ofstream(dir / "map" / "scene.txt") << "scene 1\nname Map\nterrain custom 32 flat 0\nseed 7\n"
                                                "object 1 0 plant 5 0 5 0 1 0.5 One\nobject 2 0 tree.fern -5 0 5 0 2 0.5 Two\n"
                                                "template 1 Bamboo\n";
    const auto scene = Scene::load(dir / "map", error);
    require(scene.has_value(), "the map loads");
    const auto world = scene->makeWorld({}, catalog);
    require(world->trees().size() == 2 && world->plant(world->trees()[0]).name == "Bamboo" &&
                world->plant(world->trees()[1]).name == "Fern", "plants of a map");
    require(scene->makeWorld()->trees().empty(), "a project without plants shows none");

    // A list of plants that is too long loses whole entries, never a part of one
    std::string many;
    for (int i = 0; i < 60; ++i) many += "Fern 12, ";
    std::ranges::find(project->templates, "Marsh", &AssetTemplate::name)->setText("plants", many);
    const std::string kept = project->worldSettings({}).plants;
    require(kept.size() <= WorldSettings::kMaxPlantsText && kept.size() > 235 && kept.ends_with("Fern 12,"), "whole entries");
}

// Plants that are no trees: bare ones, bushes of several stems, fleshy stems, fronds
void otherPlants(const fs::path& dir) {
    writeProject(dir, "Other plants");
    std::ofstream(dir / "templates.txt")
        << "template \"Oak\" plant\nproperty \"shapes\" 1\n"
           "template \"Same oak\" plant\nproperty \"shapes\" 1\nproperty \"stems\" 1\nproperty \"stem_spread\" 70\n"
           "property \"branch_tip\" 0.25\nproperty \"roots\" 1\nproperty \"turn_up\" 0\n"
           "template \"Cactus\" plant\nproperty \"shapes\" 1\nproperty \"leaf\" none\nproperty \"bark\" ribs\nproperty \"spines\" 1\n"
           "property \"round_tips\" 1\nproperty \"roots\" 0\nproperty \"turn_up\" 1\nproperty \"branch_angle\" 85\nproperty \"gnarl\" 0\n"
           "property \"side_branches\" 0\nproperty \"droop\" 0\nproperty \"rise\" 0\n"
           "template \"Bush\" plant\nproperty \"shapes\" 1\nproperty \"stems\" 6\nproperty \"stem_spread\" 50\nproperty \"blocks\" 0\n"
           "property \"trunk_min\" 0.5\nproperty \"trunk_max\" 0.8\nproperty \"trunk_radius\" 0.06\n"
           "template \"Palm\" plant\nproperty \"shapes\" 1\nproperty \"branches\" 0\nproperty \"leaf\" fronds\nproperty \"leaf_size\" 3\n"
           "template \"Tall fern\" plant\nproperty \"shapes\" 1\nproperty \"growth\" tiers\nproperty \"branches\" 0\nproperty \"leaf\" fronds\n"
           "property \"trunk_min\" 0.1\nproperty \"trunk_max\" 0.1\nproperty \"stems\" 3\n";
    std::string error;
    const auto project = Project::load(dir, error);
    require(project.has_value(), "loads");
    const auto catalog = Project::plantCatalogOf(project->templates);
    const std::vector<PlantDef>& defs = catalog->plants;
    require(defs[2].leaf == LeafShape::None && defs[2].bark == BarkPattern::Ribs && defs[2].spines && !defs[2].dropsLeaves &&
                defs[4].leaf == LeafShape::Fronds && !defs[3].blocks && defs[0].blocks, "their values");

    const TreeData grown = buildTreeData({}, *catalog, 7);
    const std::vector<PlantShape> shapes = growPlantShapes(*catalog, 7);
    const auto& models = grown.models;
    require(models[0].leaves[0].indexCount == models[1].leaves[0].indexCount && models[0].height == models[1].height &&
                shapes[0].radius == shapes[1].radius, "the standards of the new values change nothing");
    require(models[2].leaves[0].indexCount == 0 && models[2].leaves[1].indexCount == 0 && models[2].bark[1].indexCount > 0,
            "a bare plant has no leaves, also in the distance");
    require(models[4].leaves[0].indexCount > 0 && models[5].leaves[1].indexCount > 0, "fronds without branches");
    for (size_t i = 0; i < models.size(); ++i) {
        require(models[i].height > 0 && std::isfinite(models[i].height) && std::isfinite(models[i].boundRadius) && shapes[i].height > 0 &&
                    models[i].farTrunk >= 0 && models[i].farTrunk < 1, "a size");
        for (int lod = 0; lod < kTreeLodCount; ++lod)
            require(models[i].stump[lod].indexCount + models[i].trunk[lod].indexCount + models[i].branches[lod].indexCount ==
                        models[i].bark[lod].indexCount, "the parts of the bark");
    }
    for (const Vertex& v : grown.mesh.vertices)
        require(std::isfinite(v.position.x + v.position.y + v.position.z + v.normal.x + v.normal.y + v.normal.z), "no broken points");
    // Of several stems the one in the middle counts: thin, near the foot of the plant
    require(shapes[3].radius < 0.25f && std::hypot(shapes[3].x, shapes[3].z) < 0.2f && !shapes[3].path.empty(), "one trunk");
    require(models[3].crownRadius > shapes[3].radius * 4, "the others lean out");

    // Without "blocks" one walks through it; server and prediction ask the same place
    fs::create_directories(dir / "map");
    std::ofstream(dir / "map" / "scene.txt") << "scene 1\nname Map\nterrain custom 32 flat 0\nseed 7\n"
                                                "object 1 0 plant 5 0 5 0 1 0.5 One\nobject 2 0 plant -5 0 5 0 1 0.5 Two\n"
                                                "template 1 Oak\ntemplate 2 Bush\n";
    const auto scene = Scene::load(dir / "map", error);
    require(scene.has_value(), "the map loads");
    const auto world = scene->makeWorld({}, catalog);
    const auto pushed = [&](const Tree& t) {
        Vec3 at{t.trunkX + 0.05f, t.y, t.trunkZ};
        const Vec3 before = at;
        world->resolveCollision(at, 0.35f);
        return length(at - before) > 0.01f;
    };
    require(world->trees().size() == 2 && pushed(world->trees()[0]) && !pushed(world->trees()[1]), "a bush is not in the way");
}

// What older files call by another name
void olderNames() {
    std::string error;
    const auto scene = Scene::parse("scene 1\nname Old\nterrain seed 1337 2 0 0 0 1 0\nobject 1 0 village 5 0 5 0 1 0.5 V\n", {}, error);
    require(scene.has_value() && scene->seed == 1337 && scene->landscape.empty(), "the levels of an older landscape");
    const AssetDef* spawn = findAsset(scene->entities.front().asset);
    require(spawn && spawn->kind == AssetKind::EnemySpawn, "a spawn point of enemies");
    const auto named = Scene::parse("scene 1\nname New\nterrain seed 7 High 2\n", {}, error);
    require(named.has_value() && named->landscape == "High 2", "a landscape by its name");

}

// Details: what lies on the ground of a landscape and what lives in its air (world/Details.h) is said by templates only
void details(const fs::path& dir) {
    writeProject(dir, "Details");
    std::ofstream(dir / "project.txt", std::ios::app) << "landscape \"Ice\"\nsetting \"Birds\" 2 \"None = 0, Many = 2\" sets \"Ice.birds\"\n";
    std::ofstream(dir / "templates.txt") << "template \"Shard\" detail\nproperty \"model\" \"shard.glb\"\nproperty \"color\" \"#102030\"\n"
                                            "property \"scattered\" 4\nproperty \"shore\" 2\nproperty \"size_min\" 0.8\nproperty \"size_max\" 0.4\n"
                                            "template \"Bone 2\" detail\nproperty \"look\" branch\n"
                                            "template \"Oak\" plant\n"
                                            "template \"Shell\" gather\nproperty \"spread\" shore\n"
                                            "template \"Nut\" gather\nproperty \"spread\" under_trees\nproperty \"density\" 0\n"
                                            "template \"Ice\" landscape\nproperty \"details\" \"Bone 2, Shard 0.5, Oak, Nothing 3, Shard 0\"\n"
                                            "property \"fireflies\" 9\nproperty \"firefly_color\" \"#FF0000\"\n"
                                            "template \"Plain\" landscape\n";
    std::string error;
    auto project = Project::load(dir, error);
    require(project.has_value(), "loads");

    // The list: in its order, a number is a factor (unless a template is called like that), unknown names are left out
    std::vector<DetailDef> found = Project::detailsOf(project->templates, "Ice");
    require(found.size() == 2 && found[0].name == "Bone 2" && found[0].look == DetailLook::Branch && found[0].scattered == 1, "the first");
    require(found[1].name == "Shard" && found[1].model == "shard.glb" && found[1].color == 0x102030 && found[1].scattered == 2 &&
                found[1].shore == 1 && found[1].underPlants == 0, "the second with its factor");
    require(found[1].sizeMin == 0.8f && found[1].sizeMax == 0.8f, "never smaller than the smallest");
    require(Project::detailsOf(project->templates, "Plain").empty() && Project::detailsOf(project->templates, "Nowhere").empty(), "none by itself");
    Project renamed = *project;
    renamed.renameTemplateReferences("Shard", "Splinter");
    require(renamed.templates[(size_t)renamed.templateIndex("Ice")].text("details") == "Bone 2, Splinter 0.5, Oak, Nothing 3, Splinter 0",
            "a new name follows into the landscape");

    // What lives there: nothing by itself, within the limits, also from a setting of the world
    require(Project::lifeOf(project->templates, "Plain") == LandscapeLife{} && Project::lifeOf(project->templates, "Nowhere") == LandscapeLife{},
            "a new landscape is still and empty");
    require(project->applySettings({}).empty(), "the setting finds its field");
    const LandscapeLife life = Project::lifeOf(project->templates, "Ice");
    require(life.birds == 2 && life.fireflies == 3 && life.fireflyColor == 0xFF0000 && life.fogBanks == 0 && life.insects() == 0, "its life");

    // Which landscape is shown: that of the map, otherwise that of the project; the players get its name
    const Scene plain = Scene::seedMap("Map", 7, "Plain"), custom = Scene::customMap("Map", 64, 0);
    require(project->groundLandscape(nullptr) == "Ice" && project->groundLandscape(&plain) == "Plain" &&
                project->groundLandscape(&custom) == "Ice", "the landscape shown");
    ContentPack pack{.templates = "x", .landscape = "Ice"}, read;
    require(unpackContent(packContent(pack), read) && read.landscape == "Ice" && read.templates == "x", "sent with the content");

    // Gathering spots at the shore of the pond
    const std::vector<GatherDef> defs = Project::gatherDefsOf(project->templates);
    const World world(7, WorldSettings{});
    const std::vector<ResourceNode> nodes = generateResources(world, defs);
    const int shell = project->templateIndex("Shell");
    require(!nodes.empty() && defs[(size_t)shell].spread == GatherSpread::Shore &&
                defs[(size_t)project->templateIndex("Nut")].spread == GatherSpread::UnderPlants, "spots at the shore");
    for (const ResourceNode& node : nodes)
        require(node.kind == shell && !world.terrain().isUnderWater(node.pos.x, node.pos.z) &&
                    world.terrain().shoreDistance(node.pos.x, node.pos.z) < 7.5f,
                "dry and near the water");
}

// What the ground of a landscape looks like: materials of the project per place, colors, the grass (GroundDef)
void grounds(const fs::path& dir) {
    fs::create_directories(dir);
    std::ofstream(dir / "project.txt") << "name \"Ground\"\nlandscape \"Desert\"\n";
    std::ofstream(dir / "templates.txt") << "template \"Sand\" material\nproperty \"color_map\" \"sand.jpg\"\nproperty \"height_map\" \"sand_h.jpg\"\n"
                                            "template \"Desert\" landscape\nproperty \"grass\" 0\nproperty \"ground_flat\" \"Sand\"\n"
                                            "property \"ground_shore\" \"Sand\"\nproperty \"ground_steep\" \"Missing\"\nproperty \"high_ground\" 10000\n"
                                            "property \"far_plants\" 0\nproperty \"water_color\" 1193046\n"
                                            "template \"Plain\" landscape\n";
    std::string error;
    std::optional<Project> project = Project::load(dir, error);
    require(project.has_value(), "a project with a ground of its own");
    require(Project::groundDefOf(project->templates, "Plain") == GroundDef{}, "nothing said: the standard ground");
    require(Project::groundDefOf(project->templates, "Nowhere") == GroundDef{}, "no such landscape: the standard ground");
    const GroundDef desert = Project::groundDefOf(project->templates, project->groundLandscape());
    require(desert.places[(size_t)GroundZone::Flat].name == "Sand" && desert.places[(size_t)GroundZone::Shore].name == "Sand", "a material per place");
    require(desert.places[(size_t)GroundZone::Steep].name.empty() && desert.places[(size_t)GroundZone::High].name.empty(),
            "a missing material and an empty place: the standard one");
    require(!desert.grass && !desert.farPlants && desert.highFrom == 10000 && desert.waterColor == 0x123456 &&
                desert.grassColor == GroundDef::kGrassColor, "colors and heights");
    require(desert.images().size() == 2, "each image once, also when two places share a material");

    // A map names a landscape of its own; a material gets another name; all of it saved and loaded again
    const Scene plain = Scene::seedMap("Map", 7, "Plain"), custom = Scene::customMap("Map", 64, 0);
    require(project->groundLandscape(&plain) == "Plain" && project->groundLandscape(&custom) == "Desert", "the landscape of a map");
    require(project->worldSettings({}, &plain).grass && !project->worldSettings({}, &custom).grass, "no grass on a hand-built map of the desert");
    project->templates[(size_t)project->templateIndex("Sand")].name = "Dunes";
    project->renameTemplateReferences("Sand", "Dunes");
    require(project->save(dir, error), "save the ground");
    const std::optional<Project> again = Project::load(dir, error);
    const GroundDef renamed = again ? Project::groundDefOf(again->templates, "Desert") : GroundDef{};
    require(renamed.places[(size_t)GroundZone::Flat].name == "Dunes" && renamed.places[(size_t)GroundZone::Shore].name == "Dunes" &&
                renamed.waterColor == 0x123456, "the ground follows the new name");
}

// Templates of packages (Project::packages): the project names them "@PACKAGE/NAME", inside the package they name each
// other without the mark, one of the project may stand in for one, and a missing one stops nothing
void packages(const fs::path& dir) {
    const fs::path garden = packagesDir() / "Garden";
    fs::create_directories(garden / "runes");
    fs::create_directories(garden / "images");
    fs::create_directories(garden / "models");
    std::ofstream(garden / "images" / "bark.png", std::ios::binary) << "picture";
    std::ofstream(garden / "models" / "gnome.glb", std::ios::binary) << "model";
    std::ofstream(garden / "templates.txt") << "type \"tool\" \"Tool\"\nfield \"power\" number 3 0 10 \"\" \"Power\" \"\"\n"
                                               "template \"Fern\" plant\nproperty \"shade\" 1\nproperty \"fellable\" 1\n"
                                               "property \"item\" \"Cane\"\n"
                                               "template \"Oak 2\" plant\n"
                                               "template \"Cane\" item\nproperty \"stack\" 40\n"
                                               "template \"Chair\" recipe\nproperty \"result\" \"Cane\"\nproperty \"needs\" \"Cane 4, Rope 2\"\n"
                                               "template \"Rope\" item\n"
                                               "template \"Gnome\" structure\nproperty \"model\" \"gnome.glb\"\nproperty \"cost\" \"Rope 3\"\n"
                                               "template \"Spade\" tool\nproperty \"power\" 8\n"
                                               "template \"Meadow\" landscape\nproperty \"plants\" \"Fern 3, Oak 2 5 | Fern\"\nproperty \"lakes\" few\n";
    std::string error;
    std::vector<std::string> there = Project::installedPackages();
    require(std::ranges::count(there, "Garden") == 1 && std::ranges::count(there, "Natur") == 1, "packages with templates are offered");
    writeProject(dir, "Uses");
    std::ofstream(dir / "project.txt", std::ios::app) << "features\nlandscape \"@Garden/Meadow\"\nuse \"Garden\"\n"
                                                         "setting \"Seen\" 1 \"Keine = 0, Viele = 3\" sets \"@Garden/Meadow.lakes\"\n";
    auto text = [](const Project& p, const char* name, const char* property) {
        const int at = p.templateIndex(name);
        return at < 0 ? std::string("(missing)") : p.templates[(size_t)at].text(property);
    };
    auto project = Project::load(dir, error);
    require(project && project->problem.empty() && project->missingTemplates().empty(), "a project with a package loads");
    require(text(*project, "@Garden/Fern", "item") == "@Garden/Cane", "a package names its own");
    require(text(*project, "@Garden/Chair", "needs") == "@Garden/Cane 4, @Garden/Rope 2", "lists with counts too");
    require(text(*project, "@Garden/Meadow", "plants") == "@Garden/Fern 3, @Garden/Oak 2 5 | @Garden/Fern", "and shares, also of a name with a number");
    require(text(*project, "@Garden/Gnome", "model") == "@Garden/gnome.glb", "a model of the package");
    require(isModelFileName("@Garden/gnome.glb") && isImageFileName("@Garden/bark.png") && !isModelFileName("@Garden/../gnome.glb") &&
                !isImageFileName("@/bark.png"), "names of its files");
    require(fs::equivalent(projectFilePath("Uses", "models", "@Garden/gnome.glb"), garden / "models" / "gnome.glb"), "and where they lie");
    const TemplateType tool = project->findType("tool");
    require(tool && tool->package == "Garden" && project->templates[(size_t)project->templateIndex("@Garden/Spade")].value("power") == 8, "its types");
    Project chosen = *project;
    require(chosen.applySettings({{"Seen", 3}, {"Meadow.mountains", 2}}).empty() && chosen.worldSettings({}).lakes == 3 &&
                chosen.worldSettings({}).mountains == 2 && project->worldSettings({}).lakes == 1, "a setting sets a value of it");
    require(project->meantTemplate("Fern") == project->templateIndex("@Garden/Fern") && project->templateIndex("Fern") < 0, "as a person writes it");
    require(project->templatesText().find("Fern") == std::string::npos, "they are not saved with the project");
    std::vector<AssetTemplate> sent; // (what the server sends)
    require(Project::parseTemplates(project->matchTemplatesText(), sent, error) && sent.size() == project->templates.size(), "but sent to the clients");
    const auto catalog = Project::plantCatalogOf(sent);
    require(catalog && catalog->named("@Garden/Fern") == 0 && catalog->plants[0].itemId > 0, "with what they name");

    // One of the project stands in: it says only what differs, and everybody who names the one of the package means it
    std::ofstream(dir / "templates.txt") << "template \"Giant fern\" plant\nreplaces \"@Garden/Fern\"\nproperty \"shade\" 6\n"
                                            "template \"Hut\" structure\nproperty \"cost\" \"@Garden/Cane 5\"\n"
                                            "template \"Hemp rope\" item\nreplaces \"@Garden/Rope\"\n";
    project = Project::load(dir, error);
    require(project && project->problem.empty(), "loads with a stand-in");
    const auto items = Project::itemCatalogOf(project->templates);
    require(items->named("@Garden/Rope") > 0 && items->named("@Garden/Rope") == items->named("Hemp rope") && items->named("Rope") == 0,
            "a bag saved with the one of the package keeps it");
    const int giant = project->templateIndex("@Garden/Fern");
    require(giant >= 0 && project->templates[(size_t)giant].name == "Giant fern", "found by the name of the package's");
    require(project->templates[(size_t)giant].value("shade") == 6 && project->templates[(size_t)giant].value("fellable") == 1 &&
                project->templates[(size_t)giant].text("item") == "@Garden/Cane", "the rest is as there");
    require(text(*project, "@Garden/Meadow", "plants") == "Giant fern 3, @Garden/Oak 2 5 | Giant fern", "the landscape of the package grows it");
    require(std::ranges::count(project->templates, "@Garden/Fern", &AssetTemplate::name) == 0, "the other one is gone");
    require(project->save(dir, error), "saves");
    std::ifstream file(dir / "templates.txt");
    const std::string saved((std::istreambuf_iterator<char>(file)), {}); file.close();
    require(saved.find("replaces \"@Garden/Fern\"") != std::string::npos && saved.find("\"shade\" 6") != std::string::npos &&
                saved.find("fellable") == std::string::npos && saved.find("Meadow") == std::string::npos, "only what differs is in the file");
    const size_t count = project->templates.size();
    project->loadPackages(); // (as the editor after a change)
    require(project->templates.size() == count && project->templates[(size_t)project->templateIndex("Giant fern")].value("shade") == 6, "loaded again: the same");

    // A map names one of the package, and a rune does
    fs::create_directories(dir / "map");
    std::ofstream(dir / "map" / "scene.txt") << "scene 1\nname Map\nterrain custom 32 flat 0\nseed 7\n"
                                                "object 1 0 plant 5 0 5 0 1 0.5 One\ntemplate 1 @Garden/Fern\n"
                                                "object 2 0 plant -5 0 5 0 1 0.5 Two\ntemplate 2 @Garden/Oak 2\n";
    auto scene = Scene::load(dir / "map", error);
    require(scene.has_value(), "the map loads");
    project->takeStandIns(*scene);
    const auto world = scene->makeWorld({}, Project::plantCatalogOf(project->templates));
    require(world->trees().size() == 2 && world->plant(world->trees()[0]).name == "Giant fern" &&
                world->plant(world->trees()[1]).name == "@Garden/Oak 2", "its plants");

    // Missing: a name the package does not have (any more), and the whole package
    project->landscape = "@Garden/Swamp";
    require(project->missingTemplates() == std::vector<std::string>{"@Garden/Swamp"}, "a missing name is told");
    fs::rename(garden, packagesDir() / "Away");
    project = Project::load(dir, error);
    require(project && !project->problem.empty() && project->templates.size() == 3, "a missing package: what is there works");
    require(std::ranges::count(project->missingTemplates(), "@Garden/Fern") == 1, "and is told");
    project->templates[0].set("shade", 5);
    require(project->save(dir, error), "saves without it");
    fs::rename(packagesDir() / "Away", garden);
    project = Project::load(dir, error);
    require(project && project->problem.empty() && project->templates[0].value("shade") == 5 && project->templates[0].value("fellable") == 1,
            "there again: nothing was lost");

    // The built-in one: who does not use it has nothing of it
    require(!Project::builtinNature().templates.empty(), "plants and landscapes");
    writeProject(dir / "empty", "Empty");
    std::ofstream(dir / "empty" / "project.txt", std::ios::app) << "features\n"; // (not an older one, which gets what the engine had)
    const auto empty = Project::load(dir / "empty", error);
    require(empty && empty->templates.empty(), "nothing in a project that does not use it");
    std::string note;
    { // an option of an older or newer engine: the project still opens, with the standard
        std::vector<AssetTemplate> read;
        std::string                why;
        require(Project::parseTemplates("template \"Bett\" structure\nproperty \"look\" \"bed\"\nproperty \"rest\" 10\n", read, why)
                    && read.size() == 1 && read[0].value("look") == 0 && read[0].value("rest") == 10, "unknown option");
    }
    for (const char* name : {"Verteidigung", "Funkstille", "Rennen", "Sprunglauf"}) {
        const Project example = Project::forName(name, note);
        require(example.problem.empty() && example.missingTemplates().empty() && !Project::plantCatalogOf(example.templates)->plants.empty(), name);
    }
    const Project defense = Project::forName("Verteidigung", note);
    const PlantMix mix = PlantMix::parse(defense.worldSettings({}).plants, *Project::plantCatalogOf(defense.templates));
    require(mix.groups.size() == 2 && mix.groups[0].size() == 2 && mix.groups[1].size() == 2, "the forests of the defense");
    require(Project::plantCatalogOf(defense.templates)->plants[0].fellable, "whose trees can be felled");
    fs::remove_all(garden);
}

// Numbers that were fixed in the engine once: what a structure gives back, how many ingredients a recipe has, how far
// a gathering spot is drawn, when the sun rises; and the service for playing with friends. A template that does not say them has the values of then
void formerlyFixed(const fs::path& dir) {
    writeProject(dir, "Fixed");
    std::ofstream(dir / "templates.txt")
        << "template \"A\" item\ntemplate \"B\" item\ntemplate \"C\" item\ntemplate \"D\" item\ntemplate \"E\" item\n"
           "template \"F\" item\ntemplate \"G\" item\n"
           "template \"All\" recipe\nproperty \"result\" \"G\"\nproperty \"needs\" \"A 1, B 2, C 3, D 4, E 5, F 6, G 7\"\n"
           "template \"Wall\" structure\nproperty \"placeable\" 1\nproperty \"cost\" \"A 5, B 1\"\n"
           "template \"Tent\" structure\nproperty \"placeable\" 1\nproperty \"cost\" \"A 5\"\nproperty \"refund\" 1\n"
           "template \"Fire\" structure\nproperty \"placeable\" 1\nproperty \"cost\" \"A 5\"\nproperty \"refund\" 0\n"
           "template \"Twig\" gather\ntemplate \"Cliff\" gather\nproperty \"look\" rock\n"
           "template \"Tower\" gather\nproperty \"draw_distance\" 300\n"
           "template \"North\" landscape\nproperty \"sunrise\" 3.5\nproperty \"sunset\" 23\ntemplate \"Plain\" landscape\n";
    std::string error;
    std::optional<Project> project = Project::load(dir, error);
    require(project.has_value(), "load the project of former constants");
    const std::vector<Recipe> recipes = Project::recipesOf(project->templates);
    require(recipes.size() == 1 && recipes[0].needs.size() == 6 && recipes[0].needs[5].count == 6, "a recipe of six ingredients");
    const std::vector<StructureDef> structures = Project::structureDefsOf(project->templates);
    const auto back = [&](const char* name) {
        const StructureDef& def = structures[(size_t)project->templateIndex(name)];
        return def.givesBack(def.cost[0]) * 10 + def.givesBack(def.cost[1]);
    };
    require(back("Wall") == 20 && back("Tent") == 50 && back("Fire") == 0, "half, all or nothing comes back");
    const std::vector<GatherDef> gather = Project::gatherDefsOf(project->templates);
    const auto seen = [&](const char* name) { return gather[(size_t)project->templateIndex(name)].seenFrom(); };
    require(seen("Twig") == 60 && seen("Cliff") == 140 && seen("Tower") == 300, "how far a gathering spot is drawn");
    project->landscape = "North";
    WorldSettings world = project->worldSettings({});
    require(world.sunrise == 210 && world.sunset == 1380, "sunrise and sunset of a landscape");
    project->landscape = "Plain";
    world = project->worldSettings({});
    require(world.sunrise == 360 && world.sunset == 1200, "... six and twenty without them");
    require(project->onlinePlugin.empty(), "no service for friends unless a project names one");
    project->onlinePlugin = "steam", project->onlineApp = "480";
    require(project->save(dir, error), "save a project with a service");
    project = Project::load(dir, error);
    require(project && project->onlinePlugin == "steam" && project->onlineApp == "480", "the service of a project is kept");
}

// Texts of the engine in the words of a project: kept in project.txt, sent with the play styles with what they are
// called in other languages, and shown wherever the engine shows the text
void ownWords(const fs::path& dir) {
    writeProject(dir, "Words");
    std::string error;
    std::optional<Project> project = Project::load(dir, error);
    require(project.has_value(), "load the project with words");
    project->texts = {{.english = "You have fallen", .text = "Out of the \"race\""},
                      {.english = "Defeated by {}", .text = ""},
                      {.english = "Revival {} in {} s", .text = "Back in {1} s"},
                      {.english = "{} defeated {}.", .text = "{5} broken"},
                      {.english = "Defeated {}", .text = "{:>2000000000}"}};
    project->languages.push_back({.code = "de", .texts = {{"Out of the \"race\"", "Aus dem Rennen"}}, .own = 1});
    require(project->save(dir, error), "save the words");
    const std::optional<Project> again = Project::load(dir, error);
    require(again && again->texts == project->texts, "the words are there again");
    const PlayStyles sent = parsePlayStyles(playStylesText(again->playStyles({}, {})));
    require(sent.texts.size() == 5 && sent.texts[0].names.size() == 1 && sent.texts[1].text.empty(), "the words are sent");

    setLanguage("en");
    setProjectTexts(sent.texts);
    require(tr("You have fallen") == "Out of the \"race\"" && tr("Defeated by {}").empty(), "shown in its own words");
    require(trf("Defeated by {}", "X").empty() && trf("Revival {} in {} s", "there", 3) == "Back in 3 s", "with the values it wants");
    require(trf("{} defeated {}.", "A", "B") == "A defeated B.", "a wrong placeholder: the words of the engine");
    require(trf("Defeated {}", "X") == "Defeated X", "a width that would fill the memory: the words of the engine");
    require(trText(packText("Revival {} in {} s", "there", 4)) == "Back in 4 s", "also what the server sends");
    setLanguage("de");
    require(tr("You have fallen") == "Aus dem Rennen" && tr("Defeated by {}").empty(), "translated by the project");
    showProjectTexts(false);
    require(tr("You have fallen") == "Du bist gefallen", "the editor around the game keeps its words");
    showProjectTexts(true);
    setProjectTexts({});
    require(tr("You have fallen") == "Du bist gefallen", "and after the match they are the engine's again");
    setLanguage("en");
    require(isEngineText("You have fallen") && !isEngineText("You have fallen over"), "which texts there are");
}

// Saving changes only the lines of what was changed (logic/SavedText.h): files as a person or a generator of the project
// writes them, with comments, blank lines, an order and a spelling of their own
struct Written {
    fs::path                           dir;
    std::map<std::string, std::string> before; // path, text

    void write(const std::string& path, std::string text, bool returns) {
        if (returns)
            for (size_t at = 0; (at = text.find('\n', at)) != std::string::npos; at += 2) text.insert(at, "\r");
        fs::create_directories((dir / path).parent_path());
        std::ofstream(dir / path, std::ios::binary) << text;
        before[path] = text;
    }
    std::string now(const std::string& path) const {
        std::ifstream file(dir / path, std::ios::binary);
        return {std::istreambuf_iterator<char>(file), {}};
    }
    static std::vector<std::string> lines(const std::string& text) {
        std::vector<std::string> all;
        std::istringstream in(text);
        for (std::string line; std::getline(in, line);) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            all.push_back(line);
        }
        return all;
    }
    // Lines that are gone ("-...") and new ones ("+...") of all files, in their order (the longest common part stays)
    std::string diff() const {
        std::string result;
        for (const auto& [path, text] : before) {
            const std::vector<std::string> a = lines(text), b = lines(now(path));
            std::vector<std::vector<int>> same(a.size() + 1, std::vector<int>(b.size() + 1, 0));
            for (size_t i = a.size(); i-- > 0;)
                for (size_t j = b.size(); j-- > 0;) same[i][j] = a[i] == b[j] ? same[i + 1][j + 1] + 1 : std::max(same[i + 1][j], same[i][j + 1]);
            for (size_t i = 0, j = 0; i < a.size() || j < b.size();) {
                if (i < a.size() && j < b.size() && a[i] == b[j]) ++i, ++j;
                else if (i < a.size() && (j == b.size() || same[i + 1][j] >= same[i][j + 1])) result += "-" + a[i++] + "\n";
                else result += "+" + b[j++] + "\n";
            }
        }
        return result;
    }
};

// An older project without the line "features" gets templates on loading that no file names. Deleted in the editor they stay
// deleted, and the comments of the other files stay too
void savedOldProject(const fs::path& root) {
    Written files{.dir = root / "old", .before = {}};
    files.write("project.txt", "# from long ago\nname \"Old\"\nlandscape none\nmode \"Old\"\nphase \"Battle\" attack\n", false);
    files.write("templates.txt", "# Ours\ntype \"weapon\" \"Weapon\"\nfield \"price\" number 0 0 500 \"\" \"Price\" \"\"\n\ntemplate \"Ball\" weapon\n"
                                 "# cheap on purpose\nproperty price 3\n", false);
    std::string error;
    auto project = Project::load(files.dir, error);
    require(project && project->templates.size() > 1, "loading adds templates to an older project");
    std::erase_if(project->templates, [](const AssetTemplate& t) { return t.name != "Ball"; });
    require(project->save(files.dir, error), "an older project is saved");
    auto again = Project::load(files.dir, error);
    require(again && again->templates.size() == 1 && again->templates[0].value("price") == 3, "what was deleted stays deleted");
    const std::string text = files.now("templates.txt");
    require(text.find("# Ours") != std::string::npos && text.find("# cheap on purpose") != std::string::npos, "the comments stay");
}

void savedLines(const fs::path& root, bool returns) {
    Written files{.dir = root / (returns ? "CRLF" : "LF"), .before = {}};
    files.write("project.txt", "name \"Kept\"\nlandscape none\n# What the keys are called\nkey \"action Fire\" \"Shoot\"\nscreen Bay\n"
                               "mode \"Kept\"\nfeatures\n# One phase is enough\nphase \"Battle\" attack\narea 100\nrune \"Rules\"\n\n"
                               "# Folders of the asset browser\ntemplate-folder \"Net\" \"Gear\"\ntemplate-folder \"Ball\" \"Weapons\"\n", returns);
    files.write("templates.txt", "# Weapons: the order counts\ntype \"weapon\" \"Weapon\"\n# How rare it is\n"
                                 "field \"rarity\" choice 0 0 0 \"\" \"Rarity\" \"\"\noption \"common\" \"Common\"\noption \"rare\" \"Rare\" #6DB2FF\noption \"epic\" \"Epic\"\n"
                                 "field \"radius\" number 7 4 24 \"m\" \"Radius\" \"\"\nfield \"hint\" text 0 0 0 \"\" \"Hint\" \"\"\n"
                                 "field \"glow\" color 0 0 16777215 \"\" \"Glow\" \"\"\nfield \"price\" number 0 0 500 \"\" \"Price\" \"\"\nshare \"Shop\"\n\n"
                                 "template \"Ball\" weapon\n# cheap on purpose\nproperty \"price\" 0\nproperty radius 7.20\nproperty \"rarity\" 1\n"
                                 "property \"hint\" \"Rolls\"\nproperty \"glow\" \"#ff8800\"\n\n"
                                 "# Catches what flies\ntemplate \"Net\" weapon\nproperty \"price\" 3\n\n"
                                 "template \"Bomb\" weapon\nproperty \"price\" 9\nproperty \"radius\" 12", returns); // (no end of line)
    files.write("runes/Rules.rune", "# The rules\nrune 1\nvariable \"score\" number 0\nnode 1 event.match_start 0 0\n\n# how long\nnode 2 enemy.flee 100.4 0\nvalue 2 distance 5.0\nvalue 2 place 0\n"
                                    "flow 1 out 2\n", returns);
    files.write("runes/Hero.rune", "rune 1 character\nmovement free\nfigure race\nno fly\n# stands still\nspeed 0\naction Fire - - pad-rt\n", returns);
    files.write("runes/Bay.luau", "--!screen\nlocal a = 1\n", returns);
    files.write("lang/de.txt", "# What the ships say\n\"Aye\" = \"Jawohl\"\n\n# Weapons\nBall = Kugel\n\"Net\" = \"Netz\"\n", returns);

    std::string error;
    auto load = [&] {
        auto project = Project::load(files.dir, error);
        if (!project) std::fprintf(stderr, "%s\n", error.c_str());
        require(project.has_value(), "a project written by hand loads");
        return std::move(*project);
    };
    // Changes something, saves it and compares what became of the files; then they are as before again
    auto check = [&](const char* what, auto change, const std::string& diff) {
        Project project = load();
        change(project);
        project.sortRunes();
        require(project.save(files.dir, error), what);
        const std::string got = files.diff();
        if (got != diff) std::fprintf(stderr, "%s, expected:\n%sgot:\n%s", what, diff.c_str(), got.c_str());
        require(got == diff, what);
        if (diff.empty())
            for (const auto& [path, text] : files.before) require(files.now(path) == text, "byte by byte the same");
        for (const auto& [path, text] : files.before)
            if (const std::string now = files.now(path); fs::exists(files.dir / path))
                require((size_t)std::ranges::count(now, '\r') == (returns ? (size_t)std::ranges::count(now, '\n') : 0), "the ends of the lines stay");
        Project again = load();
        require(files.lines(again.text()) == files.lines(project.text()), "read again it says the same");
        require(again.languages.size() == project.languages.size() && again.languages[0].texts == project.languages[0].texts, "also its languages");
        for (const auto& [path, text] : files.before) {
            fs::create_directories((files.dir / path).parent_path());
            std::ofstream(files.dir / path, std::ios::binary) << text;
        }
    };
    auto in = [](Project& p, const char* name) -> AssetTemplate& { return p.templates[(size_t)p.templateIndex(name)]; };

    check("nothing changed", [](Project&) {}, "");
    const fs::path untouched = files.dir / "runes" / "Rules.rune";
    const auto written = fs::last_write_time(untouched);
    check("a number", [&](Project& p) { in(p, "Ball").set("price", 2); }, "-property \"price\" 0\n+property \"price\" 2\n");
    require(fs::last_write_time(untouched) >= written, "a file without a change is there");
    check("a number without quotes", [&](Project& p) { in(p, "Ball").set("radius", 8.5); }, "-property radius 7.20\n+property radius 8.5\n");
    check("a choice", [&](Project& p) { in(p, "Ball").set("rarity", 2); }, "-property \"rarity\" 1\n+property \"rarity\" epic\n");
    check("a text", [&](Project& p) { in(p, "Ball").setText("hint", "Rolls \"far\""); }, "-property \"hint\" \"Rolls\"\n+property \"hint\" \"Rolls \\\"far\\\"\"\n");
    check("a color", [&](Project& p) { in(p, "Ball").set("glow", 0x102030); }, "-property \"glow\" \"#ff8800\"\n+property \"glow\" \"#102030\"\n");
    check("a value the file left to the standard", [&](Project& p) { in(p, "Net").set("rarity", 1); }, "+property \"rarity\" \"rare\"\n");
    check("a value behind the last line", [&](Project& p) { in(p, "Bomb").set("glow", 1); }, "+property \"glow\" #000001\n");
    check("a new template", [&](Project& p) {
        AssetTemplate harpoon{.name = "Harpoon", .base = "weapon", .type = p.findType("weapon")};
        harpoon.fillDefaults();
        harpoon.folder = "Weapons";
        harpoon.set("price", 4);
        p.templates.insert(p.templates.begin() + 1, harpoon);
    }, "+template-folder \"Harpoon\" \"Weapons\"\n+template \"Harpoon\" weapon\n+property \"price\" 4\n+\n");
    check("a template is gone", [&](Project& p) { p.templates.erase(p.templates.begin()); },
          "-template-folder \"Ball\" \"Weapons\"\n-template \"Ball\" weapon\n-# cheap on purpose\n-property \"price\" 0\n-property radius 7.20\n"
          "-property \"rarity\" 1\n-property \"hint\" \"Rolls\"\n-property \"glow\" \"#ff8800\"\n-\n");
    check("a template gets another name", [&](Project& p) {
        in(p, "Ball").name = "Cannonball";
        p.renameTemplateReferences("Ball", "Cannonball");
    }, "-template-folder \"Ball\" \"Weapons\"\n+template-folder \"Cannonball\" \"Weapons\"\n-template \"Ball\" weapon\n+template \"Cannonball\" weapon\n");
    check("another order", [&](Project& p) { std::swap(p.templates[1], p.templates[2]); },
          "-# Catches what flies\n-template \"Net\" weapon\n-property \"price\" 3\n-\n+\n+# Catches what flies\n+template \"Net\" weapon\n+property \"price\" 3\n");
    check("a type: another standard, a field more", [&](Project& p) {
        BaseTypeDef type = *p.findType("weapon");
        type.properties[1].value = 6;
        type.properties.push_back({.key = "stock", .name = "Stock", .value = 1, .min = 0, .max = 9, .unit = {}, .help = {}});
        require(p.setType("weapon", type, error), "change the type");
    }, "-field \"radius\" number 7 4 24 \"m\" \"Radius\" \"\"\n+field \"radius\" number 6 4 24 \"m\" \"Radius\" \"\"\n"
       "+field \"stock\" number 1 0 9 \"\" \"Stock\" \"\"\n+property \"radius\" 7\n");
    check("the project: a folder, a phase more, another area", [](Project& p) {
        p.templates[1].folder = "Traps";
        p.mode.phases.push_back({"End", PhaseKind::Won});
        p.areaMeters = 150;
    }, "-area 100\n+phase \"End\" won\n+area 150\n-template-folder \"Net\" \"Gear\"\n+template-folder \"Net\" \"Traps\"\n");
    check("a rune: a value, a node more", [&](Project& p) {
        LogicGraph& graph = p.findRune("Rules")->graph;
        graph.find(2)->values[2].number = 8;
        require(graph.parseLine({"node", "3", "enemy.flee", "200", "0"}, error) && graph.parseLine({"flow", "2", "out", "3"}, error), error.c_str());
    }, "-value 2 distance 5.0\n+value 2 distance 8\n+node 3 enemy.flee 200 0\n+flow 2 out 3\n");
    check("a node is gone, and what belongs to it", [&](Project& p) { p.findRune("Rules")->graph.remove(2); },
          "-node 2 enemy.flee 100.4 0\n-value 2 distance 5.0\n-value 2 place 0\n-flow 1 out 2\n");
    check("a character", [](Project& p) { p.findRune("Hero")->character.fly = true; }, "-no fly\n");
    // Somebody wrote nonsense into a file while the project was open: that one is written anew, the others stay
    Project open = load();
    in(open, "Ball").set("price", 2);
    std::ofstream(files.dir / "runes" / "Hero.rune", std::ios::binary) << "rune 1 character\nnonsense\n";
    require(open.save(files.dir, error), "save over a broken file");
    require(files.lines(files.now("runes/Hero.rune")).size() == 10, "it is as the program writes it");
    std::ofstream(files.dir / "runes" / "Hero.rune", std::ios::binary) << files.before["runes/Hero.rune"];
    check("the others beside a broken one", [](Project&) {}, "-property \"price\" 0\n+property \"price\" 2\n");
    check("a script", [](Project& p) { p.findRune("Bay")->script = "--!screen\nlocal a = 2\n"; }, "-local a = 1\n+local a = 2\n");
    check("a rune is gone", [](Project& p) { std::erase_if(p.runes, [](const Rune& rune) { return rune.path == "Hero"; }); },
          "-rune 1 character\n-movement free\n-figure race\n-no fly\n-# stands still\n-speed 0\n-action Fire - - pad-rt\n");
    check("translations: another, a new one, one less", [](Project& p) {
        Project::Language& german = p.languages[0];
        german.texts = {{"Aye", "Aye, aye"}, {"Ball", "Kugel"}, {"Bomb", "Bombe"}};
        german.own = 3;
    }, "-\"Aye\" = \"Jawohl\"\n+\"Aye\" = \"Aye, aye\"\n-\"Net\" = \"Netz\"\n+\"Bomb\" = \"Bombe\"\n");
    // Only the case of a name changes: the same file for Windows, another one for Linux
    Project named = load();
    named.findRune("Hero")->path = "hero";
    require(named.save(files.dir, error), "save a rune under its new name");
    named = load();
    require(named.runes.size() == 3 && named.findRune("hero") && !named.findRune("Hero"), "it is there under that name only");
}

int main() {
    const fs::path root = fs::temp_directory_path() / "b3d-test-projects";
    fs::remove_all(root);
    fs::create_directories(root);
#ifdef _WIN32
    _wputenv_s(L"LOCALAPPDATA", root.c_str());
#else
    setenv("XDG_DATA_HOME", root.c_str(), 1);
#endif
    const fs::path elsewhere = root / "elsewhere" / "folder", other = root / "elsewhere" / "other";
    require(standardProjectsDir().string().starts_with(root.string()), "the test stays in its own data folder");
    templateTypes(root / "typed");
    placedTypes(root / "placed");
    landscapes(root / "land");
    plants(root / "plants");
    otherPlants(root / "otherPlants");
    olderNames();
    changesOfTemplates();
    details(root / "details");
    grounds(root / "ground");
    packages(root / "packages");
    formerlyFixed(root / "fixed");
    ownWords(root / "words");
    savedLines(root / "saved", false);
    savedLines(root / "saved", true);
    savedOldProject(root / "saved");
    writeProject(standardProjectsDir() / "Inside", "Inside");
    writeProject(elsewhere, "Far Away");
    writeProject(other, "Other");

    require(!listed("Far Away") && !isAddedProject("Far Away"), "not known before it is added");
    require(projectNameIn(elsewhere) == "Far Away", "the name comes from project.txt, not from the folder");
    require(projectNameIn(root).empty(), "a folder without a project has no name");
    require(addProjectFolder(elsewhere) && addProjectFolder(other), "add");
    require(listed("Far Away") && listed("Inside") && listed("Other"), "both kinds are listed");
    require(projectDirFor("Far Away") == elsewhere, "found where it lies");
    require(projectDirFor("Inside") == standardProjectsDir() / "Inside", "the others as ever");
    std::string note;
    require(Project::forName("Far Away", note).problem.empty(), "loads");

    // Open in the editor under a name that is not saved yet: its folder stays, also after the list was read anew and
    // while the name is that of another project
    setOpenProject("Near", elsewhere);
    require(listed("Far Away") && projectDirFor("Near") == elsewhere, "renamed, it keeps its folder");
    setOpenProject("Other", elsewhere);
    require(projectDirFor("Other") == elsewhere && projectDirFor("Far Away") == elsewhere, "the open one goes first");
    setOpenProject({}, {});
    require(projectDirFor("Other") == other && projectDirFor("Far Away") == elsewhere, "closed: all as saved");

    // The projects folder moved to where an added one lies: still one project, not two cards for one folder
    setProjectsDir(root / "elsewhere");
    require(listed("Far Away") && !listed("folder") && listed("Other") && !listed("other"), "listed once");
    setProjectsDir({});

    // Not there (a drive that is not connected): not listed, back as soon as it is there again
    fs::rename(elsewhere, root / "away");
    require(!listed("Far Away") && listed("Other"), "missing");
    fs::rename(root / "away", elsewhere);
    require(listed("Far Away"), "there again");

    require(removeAddedProject("Far Away") && !listed("Far Away") && listed("Other"), "taken out of the list");
    require(fs::exists(elsewhere / "project.txt"), "its files stay");
    require(!removeAddedProject("Inside"), "one of the projects folder is not in that list");
    fs::remove_all(root);
    std::puts("Projects: ok");
}
