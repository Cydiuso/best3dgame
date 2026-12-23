// Where projects lie (logic/Project.h): those added from another folder are found by the name in their project.txt,
// are listed beside those of the projects folder, keep their folder when renamed and lose no file when taken out.
// Works in a data folder of its own below the temporary folder of the system
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>

#include "logic/Project.h"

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
    require(project->setType("weapon", weapon, error), "one more field");
    require(project->templates.back().value("radius") == 7 && project->templates.back().value("recoil") == 4,
            "a template keeps its values and gets the new field");
    require(!project->removeType("weapon"), "a type that is used stays");
    require(project->save(dir, error), "save");

    const std::optional<Project> again = Project::load(dir, error);
    require(again && again->types.size() == 1 && again->templates.size() == project->templates.size(), "types and templates are there again");
    const PropertyDef& field = again->types[0]->properties[1];
    require(field.key == "recoil" && field.max == 50 && field.unit == "m" && field.help == "a \"quoted\" help", "with all of a field");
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
