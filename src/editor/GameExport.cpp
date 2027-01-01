// Writes a project as a finished game (GameExport.h, docs/export.md): collects what belongs to it, clears a former export
// out of the way, copies, and gives the programs name, version and icon.
#include "editor/GameExport.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <format>
#include <fstream>
#include <optional>
#include <set>
#include <utility>

#include "core/Files.h"
#include "core/Log.h"
#include "core/System.h"
#include "core/Text.h"
#include "logic/FinishedGame.h"
#include "logic/Script.h"
#include "renderer/image/ImageFile.h"
#include "scene/Scene.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace {
#ifdef _WIN32
constexpr const char* kProgramEnding = ".exe";
constexpr const char* kLibraryEnding = ".dll";
#else
constexpr const char* kProgramEnding = "";
constexpr const char* kLibraryEnding = ".so";
#endif

std::string utf8Of(const fs::path& p) {
    const std::u8string s = p.generic_u8string();
    return std::string(s.begin(), s.end());
}
// (for messages: only the last name - the page of the export shows the whole path, which is too long for a sentence)
std::string shown(const fs::path& p) { return "\"" + utf8Of(p.filename()) + "\""; }
fs::path pathOf(std::string_view utf8) { return fs::path(std::u8string(utf8.begin(), utf8.end())); }

// (the name of a program or a folder: Windows refuses a dot or a space at its end)
std::string fileNameOf(const Project& project) {
    std::string name = projectFolderName(project.gameTitle());
    while (name.size() > 1 && (name.back() == '.' || name.back() == ' ')) name.pop_back();
    return name;
}

bool startsHidden(const fs::path& file) { return utf8Of(file.filename()).starts_with("."); }

// What of a folder of the project belongs to a match; everything else in it (a blend file, notes, drafts) stays out
bool belongsToGame(const fs::path& inProject) {
    const std::string top = utf8Of(*inProject.begin()), name = utf8Of(inProject.filename());
    std::string       ending = utf8Of(inProject.extension());
    for (char& c : ending) c = (char)std::tolower((unsigned char)c);
    if (startsHidden(inProject)) return false;
    if (top == "models") return isModelFileName(name);
    if (top == "images") return isImageFileName(name);
    if (top == "sounds") return isSoundFileName(name);
    if (top == "films") return isFilmFileName(name);
    if (top == "lang") return ending == ".txt";
    if (top == "runes") return ending == ".rune" || ending == ".luau" || ending == ".prefab";
    return top == "scenes";
}

// Everything below a folder, sorted; hidden folders (.git) are left out. Paths relative to `base`
std::vector<fs::path> filesBelow(const fs::path& dir, const fs::path& base) {
    std::vector<fs::path> files;
    std::error_code       ec, none;
    for (fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
        if (it->is_directory(none) && startsHidden(it->path())) it.disable_recursion_pending();
        else if (it->is_regular_file(none)) files.push_back(it->path().lexically_relative(base));
    }
    std::ranges::sort(files);
    return files;
}
} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// What belongs to the game
// ---------------------------------------------------------------------------------------------------------------------
bool matchesPath(std::string_view pattern, std::string_view path) {
    while (pattern.ends_with('/')) pattern.remove_suffix(1);
    if (pattern.empty()) return false;
    // (the last star seen and where its text goes on: a star takes one character more whenever the rest does not fit)
    size_t p = 0, t = 0, star = std::string_view::npos, from = 0;
    const auto lower = [](char c) { return (char)std::tolower((unsigned char)c); };
    while (t < path.size()) {
        if (p == pattern.size() && path[t] == '/') return true; // (a folder: all in it)
        if (p < pattern.size() && pattern[p] == '*') star = p++, from = t;
        else if (p < pattern.size() && lower(pattern[p] == '\\' ? '/' : pattern[p]) == lower(path[t])) ++p, ++t;
        else if (star != std::string_view::npos && path[from] != '/') p = star + 1, t = ++from;
        else return false;
    }
    while (p < pattern.size() && pattern[p] == '*') ++p;
    return p == pattern.size();
}

std::vector<ExportFile> projectFilesToExport(const Project& project, const fs::path& dir, std::string_view to) {
    std::vector<ExportFile> files;
    const auto add = [&](const fs::path& inProject) {
        const std::string path = utf8Of(inProject);
        if (std::ranges::any_of(project.game.without, [&](const std::string& pattern) { return matchesPath(pattern, path); })) return;
        files.push_back({dir / inProject, std::string(to) + path});
    };
    std::error_code ec;
    for (const char* file : {"project.txt", "templates.txt", "mode.txt"}) // (mode.txt: a project of an older version)
        if (fs::is_regular_file(dir / file, ec)) add(file);
    for (const char* folder : {"runes", "scenes", "models", "images", "sounds", "films", "lang"})
        for (const fs::path& file : filesBelow(dir / folder, dir))
            if (belongsToGame(file)) add(file);
    return files;
}

namespace {
// Scenes the project names that do not lie in it: in the shared folder (projects of older versions), or a map of an
// example. They become scenes of its own
void addSharedScenes(const Project& project, const fs::path& dir, std::string_view to, std::vector<ExportFile>& files) {
    std::vector<std::string> names = Project::scenesOf(project.templates);
    if (!project.map.empty()) names.push_back(project.map);
    std::ranges::sort(names);
    names.erase(std::unique(names.begin(), names.end()), names.end());
    std::error_code ec;
    for (const std::string& name : names) {
        const fs::path there = findSceneDir(name, project.name);
        if (there.empty() || fs::exists(dir / "scenes" / there.filename() / "scene.txt", ec)) continue;
        for (const fs::path& file : filesBelow(there, there))
            files.push_back({there / file, std::format("{}scenes/{}/{}", to, utf8Of(there.filename()), utf8Of(file))});
    }
}

// The packages of the user the project uses; those built into the program need no files
void addPackages(const Project& project, std::vector<ExportFile>& files) {
    std::set<std::string> known;
    std::vector<std::string> open = project.packages;
    while (!open.empty()) {
        const std::string name = open.back();
        open.pop_back();
        if (!isRuneName(name) || !known.insert(name).second || !Project::packageHasFolder(name)) continue;
        const fs::path dir = packagesDir() / pathOf(name);
        if (const std::optional<Project> package = Project::package(name))
            open.insert(open.end(), package->packages.begin(), package->packages.end());
        for (const ExportFile& file : projectFilesToExport(Project{}, dir, std::format("{}/{}/", kFinishedPackagesFolder, name)))
            files.push_back(file);
    }
}

void addFolder(const fs::path& dir, std::string_view to, std::vector<ExportFile>& files) {
    for (const fs::path& file : filesBelow(dir, dir))
        if (!startsHidden(file)) files.push_back({dir / file, std::format("{}/{}", to, utf8Of(file))});
}

// The standard pictures of the ground (textures/terrain: PLACE_color.jpg ...) for the places a landscape of the game has no
// picture of its own for. A game in 2D, or one of screens only, shows no ground: none of them
void addGround(const Project& project, std::vector<ExportFile>& files) {
    uint32_t places = 0;
    if (project.map.empty() && !project.landscape.empty()) places = project.standardGround(project.landscape);
    const std::vector<ExportFile> own = files;
    for (const ExportFile& file : own) {
        if (file.from.filename() != "scene.txt") continue;
        std::string error;
        std::optional<Scene> scene = Scene::load(file.from.parent_path(), error);
        if (!scene || scene->flat) continue;
        project.takeStandIns(*scene); // (as the game does: a template of the project in place of one of a package)
        places |= project.standardGround(project.groundLandscape(&*scene));
    }
    std::vector<ExportFile> pictures;
    addFolder(executableDir() / "textures" / "terrain", "textures/terrain", pictures);
    for (ExportFile& file : pictures) {
        const std::string name = utf8Of(file.from.filename());
        bool              shown = places != 0 && !isImageFileName(name); // (who made them)
        for (size_t i = 0; i < kGroundZones; ++i)
            shown |= (places >> i & 1) != 0 && name.starts_with(std::string(kGroundPictureNames[i]) + "_");
        if (shown) files.push_back(std::move(file));
    }
}

// Libraries the programs need beside the system's own. Windows: the runtime of the compiler, which a computer without
// developer tools may not have (its makers allow passing on exactly these files) - from the folder "redist" the build
// fills, otherwise those this editor itself runs with. Linux: SDL, which few systems have in this version
void addSystemLibraries(std::vector<ExportFile>& files, [[maybe_unused]] std::vector<std::string>& notes) {
#ifdef _WIN32
#ifdef _DEBUG
    notes.push_back(trKey("This editor is a debug build: its game only runs on computers with the tools of a developer. Export with a release build."));
#endif
    for (const char* name : {"msvcp140.dll", "msvcp140_1.dll", "msvcp140_2.dll", "msvcp140_atomic_wait.dll", "vcruntime140.dll",
                             "vcruntime140_1.dll", "concrt140.dll"}) {
        const HMODULE module = GetModuleHandleA(name);
        if (!module) continue; // (this editor is linked like the game: what it does without, the game does too)
        fs::path        from = executableDir() / "redist" / name;
        std::error_code ec;
        if (!fs::exists(from, ec)) {
            wchar_t buffer[1024] = {};
            const DWORD length = GetModuleFileNameW(module, buffer, (DWORD)std::size(buffer));
            if (length == 0 || length >= std::size(buffer)) continue;
            from = buffer;
        }
        files.push_back({from, name});
    }
#else
    std::ifstream         maps("/proc/self/maps");
    std::set<std::string> known;
    for (std::string line; std::getline(maps, line);) {
        const size_t at = line.find('/');
        if (at == std::string::npos || line.find("/libSDL3.so") == std::string::npos || !known.insert(line.substr(at)).second) continue;
        files.push_back({line.substr(at), "libs/libSDL3.so.0"}); // (the name the program asks for; its rpath: CMakeLists.txt)
    }
#endif
}

// ---------------------------------------------------------------------------------------------------------------------
// The folder
// ---------------------------------------------------------------------------------------------------------------------
// files.txt: the first line names the project, then one file per line. It is written before the first of them, so an
// export that broke off can be replaced too
constexpr std::string_view kListMark = "exported ";

std::string listText(const Project& project, std::span<const std::string> files) {
    std::string text = std::format("{}{}\n# Written by the editor of best3dgame. The next export of this game into this folder replaces exactly these "
                                   "files, everything else stays\n", kListMark, project.name);
    for (const std::string& file : files) text += file + "\n";
    return text;
}

// A path of the list, only if it stays inside the folder (the file may have been changed by hand)
std::optional<fs::path> insideFolder(const std::string& line) {
    const fs::path path = pathOf(line);
    if (line.empty() || path.is_absolute() || path.has_root_path()) return std::nullopt;
    for (const fs::path& part : path)
        if (part == ".." || part == ".") return std::nullopt;
    return path;
}

struct FormerExport {
    bool                  there = false;
    std::string           project;
    std::vector<fs::path> files;
};
FormerExport formerExport(const fs::path& folder) {
    FormerExport former;
    std::ifstream in(folder / kExportList, std::ios::binary);
    std::string   line;
    if (!std::getline(in, line)) return former;
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (!line.starts_with(kListMark)) return former;
    former.there = true;
    former.project = line.substr(kListMark.size());
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.starts_with('#')) continue;
        if (const auto path = insideFolder(line)) former.files.push_back(*path);
    }
    return former;
}

} // namespace

fs::path gameFolder(const fs::path& in, const Project& project) {
    const fs::path name = pathOf(fileNameOf(project));
    // (somebody chose the exported folder itself: that one is meant, not another inside it)
    if (in.filename() == name && formerExport(in).project == project.name) return in;
    return in / name;
}

namespace {
bool isInside(const fs::path& path, const fs::path& folder) {
    std::error_code ec;
    const fs::path relative = fs::weakly_canonical(path, ec).lexically_relative(fs::weakly_canonical(folder, ec));
    return !relative.empty() && *relative.begin() != "..";
}

bool writeBytes(const fs::path& file, std::string_view bytes) {
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    out.write(bytes.data(), (std::streamsize)bytes.size());
    out.close();
    return (bool)out;
}

// A folder of its own beside the game's, for what is on its way in ("exporting") or out ("former"): a new one, or what an
// export of this game left there when it was broken off (the computer went off)
fs::path asideFolder(const fs::path& folder, std::string_view ending, const std::string& project) {
    std::error_code ec;
    for (int i = 1;; ++i) {
        fs::path path = folder;
        path += std::format(".{}{}", ending, i > 1 ? std::to_string(i) : "");
        if (!fs::exists(path, ec)) return path;
        if (ending == "exporting" && formerExport(path).project == project) {
            fs::remove_all(path, ec);
            if (!ec) return path;
        }
    }
}

// A program that still runs cannot be written (moving it aside would work, but then two games would be there)
bool inUse(const fs::path& file) {
    std::error_code ec;
    if (!fs::is_regular_file(file, ec)) return false;
    return !std::fstream(file, std::ios::in | std::ios::out | std::ios::binary);
}

// Puts the finished export `fresh` in the place of what is in `folder`: the files of the former one go aside first and
// come back if a single step fails, so there is always one whole game. What others put into the folder stays
bool exchange(const fs::path& fresh, const fs::path& folder, const Project& project, const std::vector<fs::path>& former,
              const std::vector<std::string>& written, std::string& problem) {
    std::error_code ec;
    if (!fs::exists(folder, ec) || (fs::is_empty(folder, ec) && !ec)) {
        fs::remove(folder, ec);
        fs::rename(fresh, folder, ec);
        if (ec) problem = packText("{} cannot be created: {}", shown(folder), ec.message());
        return !ec;
    }
    const fs::path aside = asideFolder(folder, "former", project.name);
    std::string    oldList;
    if (const auto bytes = readFileBytes(folder / kExportList)) oldList.assign((const char*)bytes->data(), bytes->size());
    // (both exports in the list while they are being exchanged: broken off here, the next one still knows its files)
    std::vector<std::string> both = written;
    for (const fs::path& file : former)
        if (const std::string name = utf8Of(file); std::ranges::find(both, name) == both.end()) both.push_back(name);

    std::vector<fs::path> out, in; // moved so far, below the folder
    const auto move = [&](const fs::path& from, const fs::path& to) {
        fs::create_directories(to.parent_path(), ec);
        fs::rename(from, to, ec);
        if (ec) problem = packText("{} cannot be replaced. Is the game still running?", shown(from));
        return !ec;
    };
    const auto back = [&] {
        bool whole = true;
        for (const fs::path& file : in) fs::rename(folder / file, fresh / file, ec);
        for (const fs::path& file : out) {
            fs::rename(aside / file, folder / file, ec);
            whole &= !ec;
        }
        if (oldList.empty()) fs::remove(folder / kExportList, ec);
        else writeBytes(folder / kExportList, oldList);
        if (whole) fs::remove_all(aside, ec);
        else problem = packText("{} could not be put back. Its former files are in {}.", shown(folder), shown(aside)); // (held by another program)
        return false;
    };
    const auto takeOut = [&](const fs::path& file) {
        if (!fs::exists(folder / file, ec) || fs::is_directory(folder / file, ec)) return true;
        if (!move(folder / file, aside / file)) return false;
        out.push_back(file);
        return true;
    };
    const auto putIn = [&](const fs::path& file) {
        if (!takeOut(file) || !move(fresh / file, folder / file)) return false;
        in.push_back(file);
        return true;
    };
    if (!writeBytes(folder / kExportList, listText(project, both))) {
        problem = packText("Nothing can be written into {}. Choose another folder.", shown(folder));
        return back();
    }
    for (const fs::path& file : former)
        if (!takeOut(file)) return back();
    for (const std::string& name : written)
        if (name != kFinishedGameFile && fs::exists(fresh / pathOf(name), ec) && !putIn(pathOf(name))) return back();
    if (!putIn(kFinishedGameFile)) return back(); // (last: only with it is the folder a game)
    fs::rename(fresh / kExportList, folder / kExportList, ec);

    std::set<fs::path> emptied; // folders only the former export had something in
    for (const fs::path& file : former)
        for (fs::path dir = file.parent_path(); !dir.empty(); dir = dir.parent_path()) emptied.insert(dir);
    for (auto dir = emptied.rbegin(); dir != emptied.rend(); ++dir)
        if (fs::is_empty(folder / *dir, ec) && !ec) fs::remove(folder / *dir, ec);
    fs::remove_all(aside, ec);
    fs::remove_all(fresh, ec);
    return true;
}
} // namespace

void ExportProgress::set(std::string packed) {
    const std::lock_guard lock(mutex_);
    text_ = std::move(packed);
}
std::string ExportProgress::text() {
    const std::lock_guard lock(mutex_);
    return text_;
}

namespace {
struct Program {
    fs::path    from;
    std::string to;
};

// What goes into the pack (core/Files.h), the rest lies beside the program
bool goesIntoPack(const ExportFile& file) {
    return std::ranges::any_of(std::array{kFinishedGameFolder, kFinishedPackagesFolder, "textures"},
                               [&](std::string_view folder) { return file.to.starts_with(std::string(folder) + "/"); });
}

// A file as it stands in the pack. Texts have the line ends of Linux, whatever the project was checked out with: the
// same project gives the same content on every system, so its games can play with each other. Scripts lose their comments
std::vector<uint8_t> packedBytes(const ExportFile& file, std::vector<uint8_t> bytes) {
    std::string ending = utf8Of(file.from.extension());
    if (ending != ".txt" && ending != ".rune" && ending != ".luau" && ending != ".prefab" && ending != ".pix") return bytes;
    std::erase(bytes, (uint8_t)'\r');
    if (ending != ".luau") return bytes;
    const std::string script = withoutComments({(const char*)bytes.data(), bytes.size()});
    return {script.begin(), script.end()};
}

// Everything of an export that can fail before a file is touched, and the list of what goes where
struct Plan {
    Project                 project;
    std::vector<Program>    programs; // the game first
    std::vector<ExportFile> files;
    FormerExport            former;
};

bool makePlan(const GameExport& wish, Plan& plan, std::vector<std::string>& notes, std::string& problem) {
    std::error_code ec;
    const fs::path  beside = executableDir();
    fs::path        dir = projectDirFor(wish.project), changed;
    std::string     error;
    if (const ExampleProject* example = findExample(wish.project); example && !fs::exists(dir / "project.txt", ec))
        changed = std::exchange(dir, example->dir); // (one nobody has saved - but a map or an image of it may be the user's)
    std::optional<Project> loaded = Project::load(dir, error);
    if (!loaded) return problem = packText("The project cannot be read: {}", error), false;
    plan.project = std::move(*loaded);
    plan.project.name = wish.project; // (the name it is found by, as in the list of the projects)
    std::string name = fileNameOf(plan.project);
#ifndef _WIN32
    // (without an ending a program cannot stand beside a folder of the same name)
    for (const char* folder : {"lang", "sounds", "licences", "plugins", "libs", "worlds"})
        if (name == folder) name += "_";
#endif
    plan.programs.push_back({beside / (std::string("best3dgame") + kProgramEnding), name + kProgramEnding});
    if (wish.server) plan.programs.push_back({beside / (std::string("best3dgame_server") + kProgramEnding), name + " Server" + kProgramEnding});
    for (const Program& program : plan.programs)
        if (!fs::is_regular_file(program.from, ec))
            return problem = packText("The program {} is missing beside the editor.", utf8Of(program.from.filename())), false;

    // The folder: empty, new, or a former export of this project
    if (wish.folder.empty() || !wish.folder.has_filename()) return problem = trKey("Choose a folder first."), false;
    if (isInside(wish.folder, dir)) return problem = trKey("The game cannot go into the folder of its own project. Choose another one."), false;
    if (fs::exists(wish.folder, ec)) {
        if (!fs::is_directory(wish.folder, ec)) return problem = packText("{} is a file, not a folder.", shown(wish.folder)), false;
        plan.former = formerExport(wish.folder);
        const bool same = plan.former.there && plan.former.project == wish.project;
        if (!same && !fs::is_empty(wish.folder, ec))
            return problem = packText("{} is not empty and holds no earlier export of this game. Nothing was changed - choose another folder.",
                                      shown(wish.folder)), false;
    }

    // What the program reads beside itself
    const std::string inGame = std::string(kFinishedGameFolder) + "/";
    plan.files = projectFilesToExport(plan.project, dir, inGame);
    if (!changed.empty())
        for (ExportFile& file : projectFilesToExport(plan.project, changed, inGame)) {
            const auto same = std::ranges::find(plan.files, file.to, &ExportFile::to);
            if (same != plan.files.end()) same->from = std::move(file.from);
            else plan.files.push_back(std::move(file));
        }
    addSharedScenes(plan.project, dir, inGame, plan.files);
    addPackages(plan.project, plan.files);
    addGround(plan.project, plan.files);
    for (const char* folder : {"lang", "sounds", "licences"}) addFolder(beside / folder, folder, plan.files);
    // (what the project says about those whose work is in it: LICENCE.txt, CREDITS.md ...)
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        std::string stem = utf8Of(it->path().stem());
        for (char& c : stem) c = (char)std::tolower((unsigned char)c);
        if ((stem.starts_with("licen") || stem.starts_with("credits")) && it->is_regular_file())
            plan.files.push_back({it->path(), "licences/" + utf8Of(it->path().filename())});
    }
    addSystemLibraries(plan.files, notes);
    if (const std::string& plugin = plan.project.onlinePlugin; !plugin.empty()) {
        // (the plugin and the libraries of its service: their names begin with its own, "steam.dll" and "steam_api64.dll")
        if (!fs::is_regular_file(beside / "plugins" / (plugin + kLibraryEnding), ec))
            notes.push_back(packText("The plugin \"{}\" is not beside the editor: friends only find each other in the own network or by code.", plugin));
        for (const fs::path& file : filesBelow(beside / "plugins", beside / "plugins")) {
            const std::string name2 = utf8Of(file);
            if (name2.starts_with(plugin) || name2.starts_with("lib" + plugin)) plan.files.push_back({beside / "plugins" / file, "plugins/" + name2});
        }
    }
    if (!plan.project.game.icon.empty() && projectImage(plan.project, plan.project.game.icon).empty())
        notes.push_back(packText("The image {} for the icon is missing: the picture of the project is used.", plan.project.game.icon));
    return true;
}
} // namespace

ExportResult exportGame(const GameExport& wish, ExportProgress& progress) {
    ExportResult result{.folder = wish.folder};
    Plan         plan;
    progress.set(trKey("Collecting the files ..."));
    if (!makePlan(wish, plan, result.notes, result.problem)) return result;
    const Project&  project = plan.project;
    const auto      fail = [&](std::string problem) { return result.problem = std::move(problem), result; };
    std::error_code ec;
    for (const Program& program : plan.programs)
        if (plan.former.there && inUse(wish.folder / pathOf(program.to)))
            return fail(packText("{} cannot be replaced. Is the game still running?", shown(pathOf(program.to))));

    std::vector<std::string> written; // (what stands in the list)
    for (const Program& program : plan.programs) written.push_back(program.to);
    std::vector<ExportFile> packed;
    for (const ExportFile& file : plan.files)
        if (goesIntoPack(file)) packed.push_back(file);
        else written.push_back(file.to);
    std::erase_if(plan.files, goesIntoPack);
    std::ranges::sort(packed, {}, &ExportFile::to); // (the same order gives the same bytes)
    written.push_back(kFinishedPackFile);
    written.push_back(kFinishedGameFile);
    const IconSource icon = iconOf(project);
#ifndef _WIN32
    const std::string desktop = plan.programs.front().to + ".desktop";
    if (icon.valid()) written.push_back("icon.png");
    written.push_back(desktop);
#endif
    // Everything is written beside the folder and put in place at the end: cancelled or failed, a former export stays
    const fs::path fresh = asideFolder(wish.folder, "exporting", wish.project);
    const auto undo = [&](std::string problem) {
        fs::remove_all(fresh, ec);
        return fail(std::move(problem));
    };
    fs::create_directories(fresh, ec);
    if (ec || !writeBytes(fresh / kExportList, listText(project, written)))
        return undo(packText("Nothing can be written into {}. Choose another folder.", shown(wish.folder)));
    std::vector<ExportFile> all;
    for (const Program& program : plan.programs) all.push_back({program.from, program.to});
    all.insert(all.end(), plan.files.begin(), plan.files.end());
    uintmax_t total = 0, done = 0;
    for (const std::vector<ExportFile>* files : {&all, &packed})
        for (const ExportFile& file : *files)
            if (const uintmax_t size = fs::file_size(file.from, ec); !ec) total += size;
    const auto goOn = [&](uintmax_t bytes) {
        done += bytes;
        progress.share = 0.95f * (float)((double)done / (double)std::max<uintmax_t>(total, 1));
    };
    progress.set(trKey("Copying the files ..."));
    for (const ExportFile& file : all) {
        if (progress.cancel) return undo(trKey("The export was cancelled."));
        const fs::path to = fresh / pathOf(file.to);
        fs::create_directories(to.parent_path(), ec);
        if (!fs::copy_file(file.from, to, fs::copy_options::overwrite_existing, ec) || ec)
            return undo(packText("{} cannot be copied: {}", file.to, ec.message()));
        fs::permissions(to, fs::perms::owner_write, fs::perm_options::add, ec); // (a file of a version control may be read-only)
        goOn(fs::file_size(to, ec));
        ++result.files;
    }
    PackWriter pack(fresh / kFinishedPackFile);
    for (const ExportFile& file : packed) {
        if (progress.cancel) return undo(trKey("The export was cancelled."));
        const auto bytes = readFileBytes(file.from);
        if (!bytes) return undo(packText("{} cannot be copied: {}", file.to, "?"));
        pack.add(file.to, packedBytes(file, *bytes));
        goOn(bytes->size());
    }
    if (!pack.finish()) return undo(packText("Nothing can be written into {}. Choose another folder.", shown(wish.folder)));
    ++result.files;
    result.bytes = done;

    progress.set(trKey("Name, version and icon ..."));
    for (const Program& program : plan.programs) {
        const fs::path file = fresh / pathOf(program.to);
#ifdef _WIN32
        if (std::string problem; !dressProgram(file, icon, project, problem)) return undo(std::move(problem));
#else
        fs::permissions(file, fs::perms::owner_exec | fs::perms::group_exec | fs::perms::others_exec, fs::perm_options::add, ec);
#endif
    }
#ifndef _WIN32
    // The icon as a picture beside the program (its window shows it), and an entry for the file manager. It finds the
    // program beside itself: %k is the place of this file
    if (icon.valid()) {
        const std::vector<uint8_t> png = encodePng(iconPixels(icon, 256), 256, 256);
        writeBytes(fresh / "icon.png", {(const char*)png.data(), png.size()});
    }
    // (a title may hold any sign: escaped for the double quotes of the shell, for the single ones around them, and a
    // backslash and % once more for the entry itself)
    std::string quoted;
    for (const char c : plan.programs.front().to) {
        if (c == '\\' || c == '"' || c == '$' || c == '`') quoted += "\\\\";
        if (c == '\\') quoted += "\\\\";
        else if (c == '\'') quoted += "'\\\\''";
        else if (c == '%') quoted += "%%";
        else quoted += c;
    }
    const std::string entry = std::format("[Desktop Entry]\nType=Application\nName={0}\nExec=sh -c 'exec \"$(dirname \"$1\")/{1}\"' sh %k\n"
                                          "Icon={0}\nTerminal=false\nCategories=Game;\nStartupWMClass={0}\n",
                                          project.gameTitle(), quoted);
    writeBytes(fresh / pathOf(desktop), entry);
    fs::permissions(fresh / pathOf(desktop), fs::perms::owner_exec, fs::perm_options::add, ec);
#endif
    // With this file the folder is a game (without it the program only says that something is missing)
    const FinishedGame game{.name = project.gameTitle(), .project = project.name, .version = project.game.version};
    if (!writeBytes(fresh / kFinishedGameFile, game.text()))
        return undo(packText("{} cannot be copied: {}", kFinishedGameFile, "game.txt"));
    if (progress.cancel) return undo(trKey("The export was cancelled."));
    if (std::string problem; !exchange(fresh, wish.folder, project, plan.former.files, written, problem)) return undo(std::move(problem));
    progress.share = 1;
    result.program = wish.folder / pathOf(plan.programs.front().to);
    logInfo("Export: {} files ({} of the project in {}), {:.1f} MB in {}", result.files, packed.size(), kFinishedPackFile, (double)result.bytes / 1e6, utf8Of(wish.folder));
    return result;
}

// ---------------------------------------------------------------------------------------------------------------------
// Icon
// ---------------------------------------------------------------------------------------------------------------------
IconSource iconOf(const Project& project) {
    const auto read = [](std::span<const uint8_t> bytes) {
        IconSource icon;
        if (bytes.empty()) return icon;
        ImageFile image = decodeImageFile(bytes, 4);
        if (!image.valid()) return icon;
        // (a strip of cells: the first one)
        icon.width = image.width / std::max(image.frames, 1), icon.height = image.height;
        for (int y = 0; y < image.height; ++y) {
            const uint8_t* row = image.pixels.data() + (size_t)y * (size_t)image.width * 4;
            icon.rgba.insert(icon.rgba.end(), row, row + (size_t)icon.width * 4);
        }
        return icon;
    };
    if (!project.game.icon.empty())
        if (IconSource icon = read(projectImage(project, project.game.icon)); icon.valid()) return icon;
    IconSource picture = read(projectPicture(project.name));
    picture.cut = picture.round = true;
    return picture;
}

std::vector<uint8_t> iconPixels(const IconSource& source, int size) {
    std::vector<uint8_t> out((size_t)size * (size_t)size * 4, 0);
    if (!source.valid() || size <= 0) return out;
    // The square of the source that becomes the icon: its middle, or all of it with clear bars
    const float side = (float)(source.cut ? std::min(source.width, source.height) : std::max(source.width, source.height));
    const float left = ((float)source.width - side) * 0.5f, top = ((float)source.height - side) * 0.5f, step = side / (float)size;
    const float corner = source.round ? (float)size * 0.18f : 0;
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x) {
            // Mean of all source pixels below this one, weighted by how much of them it covers; colors by their opacity
            const float x0 = left + (float)x * step, x1 = x0 + step, y0 = top + (float)y * step, y1 = y0 + step;
            float       sum[4] = {}, area = 0;
            for (int sy = (int)std::floor(y0); (float)sy < y1; ++sy)
                for (int sx = (int)std::floor(x0); (float)sx < x1; ++sx) {
                    const float cover = (std::min(x1, (float)sx + 1) - std::max(x0, (float)sx)) * (std::min(y1, (float)sy + 1) - std::max(y0, (float)sy));
                    if (cover <= 0) continue;
                    area += cover;
                    if (sx < 0 || sy < 0 || sx >= source.width || sy >= source.height) continue;
                    const uint8_t* p = &source.rgba[((size_t)sy * (size_t)source.width + (size_t)sx) * 4];
                    const float    alpha = cover * (float)p[3] / 255.0f;
                    for (int c = 0; c < 3; ++c) sum[c] += (float)p[c] * alpha;
                    sum[3] += alpha;
                }
            if (sum[3] <= 0 || area <= 0) continue;
            float alpha = sum[3] / area;
            if (corner > 0) { // (distance to the rounded edge, one pixel soft)
                const float half = (float)size * 0.5f;
                const float dx = std::max(std::abs((float)x + 0.5f - half) - (half - corner), 0.0f);
                const float dy = std::max(std::abs((float)y + 0.5f - half) - (half - corner), 0.0f);
                alpha *= std::clamp(corner - std::sqrt(dx * dx + dy * dy) + 0.5f, 0.0f, 1.0f);
            }
            uint8_t* p = &out[((size_t)y * (size_t)size + (size_t)x) * 4];
            for (int c = 0; c < 3; ++c) p[c] = (uint8_t)std::clamp(sum[c] / sum[3] + 0.5f, 0.0f, 255.0f);
            p[3] = (uint8_t)std::clamp(alpha * 255.0f + 0.5f, 0.0f, 255.0f);
        }
    return out;
}

// A PNG without compression (deflate blocks of plain bytes): an icon of 256 pixels has 256 KB so, and needs no library
std::vector<uint8_t> encodePng(std::span<const uint8_t> rgba, int width, int height) {
    std::vector<uint8_t> out{0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    const auto big = [](std::vector<uint8_t>& to, uint32_t v) {
        for (int shift = 24; shift >= 0; shift -= 8) to.push_back((uint8_t)(v >> shift));
    };
    const auto chunk = [&](const char* type, const std::vector<uint8_t>& data) {
        big(out, (uint32_t)data.size());
        const size_t from = out.size();
        out.insert(out.end(), type, type + 4);
        out.insert(out.end(), data.begin(), data.end());
        uint32_t crc = 0xFFFFFFFFu;
        for (size_t i = from; i < out.size(); ++i) {
            crc ^= out[i];
            for (int bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1)));
        }
        big(out, ~crc);
    };
    std::vector<uint8_t> head, rows, data{0x78, 0x01};
    big(head, (uint32_t)width), big(head, (uint32_t)height);
    head.insert(head.end(), {8, 6, 0, 0, 0}); // 8 bits per channel, RGBA
    for (int y = 0; y < height; ++y) {
        rows.push_back(0); // (no filter)
        const auto row = rgba.subspan((size_t)y * (size_t)width * 4, (size_t)width * 4);
        rows.insert(rows.end(), row.begin(), row.end());
    }
    uint32_t a = 1, b = 0; // Adler-32
    for (uint8_t byte : rows) a = (a + byte) % 65521, b = (b + a) % 65521;
    for (size_t pos = 0; pos < rows.size();) {
        const size_t length = std::min<size_t>(rows.size() - pos, 65535);
        data.push_back(pos + length == rows.size() ? 1 : 0);
        for (uint32_t v : {(uint32_t)length, ~(uint32_t)length}) data.push_back((uint8_t)v), data.push_back((uint8_t)(v >> 8));
        data.insert(data.end(), rows.begin() + (ptrdiff_t)pos, rows.begin() + (ptrdiff_t)(pos + length));
        pos += length;
    }
    big(data, b << 16 | a);
    chunk("IHDR", head);
    chunk("IDAT", data);
    chunk("IEND", {});
    return out;
}

#ifdef _WIN32
namespace {
constexpr int kIconSizes[] = {16, 20, 24, 32, 40, 48, 64, 128, 256}; // (the start menu, the task bar and the desktop at 100-250 %)

// Bytes of a resource, everything little-endian as in memory
struct Blob {
    std::vector<uint8_t> bytes;
    template <class T> void add(T value) {
        const auto* p = (const uint8_t*)&value;
        bytes.insert(bytes.end(), p, p + sizeof value);
    }
    void align() { while (bytes.size() % 4) bytes.push_back(0); }
    void text(const std::wstring& s) { // with its ending zero
        for (wchar_t c : s) add((uint16_t)c);
        add((uint16_t)0);
    }
};

// One picture of an icon as Windows wants it: a bitmap from the bottom up, blue first, below it a mask nobody reads any more
Blob iconBitmap(const std::vector<uint8_t>& rgba, int size) {
    Blob blob;
    blob.add(BITMAPINFOHEADER{.biSize = sizeof(BITMAPINFOHEADER), .biWidth = size, .biHeight = size * 2, .biPlanes = 1, .biBitCount = 32});
    for (int y = size - 1; y >= 0; --y)
        for (int x = 0; x < size; ++x) {
            const uint8_t* p = &rgba[((size_t)y * (size_t)size + (size_t)x) * 4];
            for (int c : {2, 1, 0, 3}) blob.bytes.push_back(p[c]);
        }
    blob.bytes.resize(blob.bytes.size() + (size_t)((size + 31) / 32 * 4) * (size_t)size, 0);
    return blob;
}

// "1.2.3" as four numbers of 16 bits
std::array<uint16_t, 4> versionNumbers(const std::string& version) {
    std::array<uint16_t, 4> numbers{};
    size_t                  at = 0;
    bool                    digits = false;
    for (char c : version) {
        if (c >= '0' && c <= '9') numbers[at] = (uint16_t)std::min(numbers[at] * 10 + (c - '0'), 65535), digits = true;
        else if (c == '.' && digits && ++at == numbers.size()) break;
        else if (c != '.' && digits) break;
    }
    return numbers;
}

// VS_VERSIONINFO: nested blocks of length, length of the value, kind, name, value and further blocks, each on 4 bytes
template <class Fill> void versionBlock(Blob& blob, const wchar_t* key, uint16_t valueLength, bool text, Fill&& fill) {
    blob.align();
    const size_t start = blob.bytes.size();
    blob.add((uint16_t)0), blob.add(valueLength), blob.add((uint16_t)text);
    blob.text(key);
    blob.align();
    fill();
    const uint16_t length = (uint16_t)(blob.bytes.size() - start);
    std::memcpy(blob.bytes.data() + start, &length, sizeof length);
}
Blob versionResource(const Project& project, const fs::path& program) {
    const std::array<uint16_t, 4> n = versionNumbers(project.game.version);
    const std::wstring name = pathOf(project.gameTitle()).wstring(), author = pathOf(project.game.author).wstring();
    const std::wstring version = pathOf(project.game.version.empty() ? std::string("1.0") : project.game.version).wstring();
    VS_FIXEDFILEINFO fixed{.dwSignature = VS_FFI_SIGNATURE, .dwStrucVersion = VS_FFI_STRUCVERSION,
                           .dwFileVersionMS = (DWORD)n[0] << 16 | n[1], .dwFileVersionLS = (DWORD)n[2] << 16 | n[3]};
    fixed.dwProductVersionMS = fixed.dwFileVersionMS, fixed.dwProductVersionLS = fixed.dwFileVersionLS;
    fixed.dwFileFlagsMask = VS_FFI_FILEFLAGSMASK, fixed.dwFileOS = VOS_NT_WINDOWS32, fixed.dwFileType = VFT_APP;
    Blob blob;
    const auto string = [&](const wchar_t* key, const std::wstring& value) {
        if (!value.empty()) versionBlock(blob, key, (uint16_t)(value.size() + 1), true, [&] { blob.text(value); });
    };
    versionBlock(blob, L"VS_VERSION_INFO", sizeof fixed, false, [&] {
        blob.add(fixed);
        versionBlock(blob, L"StringFileInfo", 0, true, [&] {
            versionBlock(blob, L"040904B0", 0, true, [&] { // (English, UTF-16)
                string(L"CompanyName", author);
                string(L"FileDescription", name); // (what the task manager and the question of the firewall call the program)
                string(L"FileVersion", version);
                string(L"InternalName", name);
                string(L"OriginalFilename", program.filename().wstring());
                string(L"ProductName", name);
                string(L"ProductVersion", version);
            });
        });
        versionBlock(blob, L"VarFileInfo", 0, true, [&] {
            versionBlock(blob, L"Translation", 4, false, [&] { blob.add((uint16_t)0x0409), blob.add((uint16_t)1200); });
        });
    });
    return blob;
}
} // namespace

bool dressProgram(const fs::path& program, const IconSource& icon, const Project& project, std::string& problem) {
    std::vector<Blob> pictures;
    Blob              group;
    if (icon.valid()) {
        group.add((uint16_t)0), group.add((uint16_t)1), group.add((uint16_t)std::size(kIconSizes));
        for (int size : kIconSizes) {
            pictures.push_back(iconBitmap(iconPixels(icon, size), size));
            const uint8_t edge = (uint8_t)(size & 0xFF); // (256 is written as 0)
            group.add(edge), group.add(edge), group.add((uint8_t)0), group.add((uint8_t)0);
            group.add((uint16_t)1), group.add((uint16_t)32);
            group.add((uint32_t)pictures.back().bytes.size()), group.add((uint16_t)pictures.size());
        }
    }
    const Blob version = versionResource(project, program);
    // A virus scanner looks at the program that was just written and keeps it open for a moment: try again
    DWORD error = 0;
    for (int attempt = 0; attempt < 20; ++attempt) {
        if (attempt > 0) sleepMilliseconds(250);
        const HANDLE update = BeginUpdateResourceW(program.c_str(), FALSE);
        if (!update) {
            error = GetLastError();
            continue;
        }
        constexpr int kIcon = 3, kIconGroup = 14, kVersion = 16; // (RT_ICON, RT_GROUP_ICON, RT_VERSION)
        constexpr WORD language = MAKELANGID(LANG_ENGLISH, SUBLANG_ENGLISH_US);
        const auto put = [&](int type, int id, const Blob& blob) {
            return UpdateResourceW(update, MAKEINTRESOURCEW(type), MAKEINTRESOURCEW(id), language, (void*)blob.bytes.data(), (DWORD)blob.bytes.size()) != FALSE;
        };
        bool ok = put(kVersion, 1, version);
        for (size_t i = 0; i < pictures.size(); ++i) ok = ok && put(kIcon, (int)i + 1, pictures[i]);
        if (!pictures.empty()) ok = ok && put(kIconGroup, 1, group); // (1: Window::create loads it by this number)
        if (EndUpdateResourceW(update, !ok) && ok) return true;
        error = GetLastError();
    }
    problem = packText("Icon and name cannot be written into {} (error {}).", utf8Of(program.filename()), error);
    return false;
}
#endif
