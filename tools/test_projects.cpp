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
