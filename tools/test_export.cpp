// A project as a finished game (editor/GameExport.h, logic/FinishedGame.h): what is copied and what stays out, that only a
// former export of the same game is replaced and nothing else in its folder is touched, icon and version of the program
// written and read again, the file that names the project, and the pack: what is in it, that it is read like a folder, that
// a damaged one is noticed.
// Works in a data folder of its own below the temporary folder of the system. The export itself needs the game beside this
// program (the build puts it there)
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <string>

#include "core/Files.h"
#include "core/System.h"
#include "core/Text.h"
#include "editor/GameExport.h"
#include "logic/FinishedGame.h"
#include "renderer/image/ImageFile.h"

#ifdef _WIN32
#include <windows.h>
#endif

namespace fs = std::filesystem;

namespace {
void require(bool ok, const std::string& what) {
    if (ok) return;
    std::fprintf(stderr, "FAILED: %s\n", what.c_str());
    std::exit(1);
}

void write(const fs::path& file, const std::string& text) {
    fs::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary) << text;
}
std::string read(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

void patterns() {
    require(matchesPath("sounds/Draft*.wav", "sounds/draft 2.wav"), "a star, capital letters do not count");
    require(!matchesPath("sounds/Draft*.wav", "sounds/Final.wav"), "another name");
    require(matchesPath("images/old", "images/old/a/b.png") && matchesPath("images/old/", "images/old/a.png"), "a folder: all in it");
    require(!matchesPath("images/old", "images/older.png"), "only whole names");
    require(!matchesPath("images/*.png", "images/old/a.png"), "a star does not leave its folder");
    require(matchesPath("*a*b", "xaab") && !matchesPath("*a*b", "xaac"), "two stars");
    require(!matchesPath("", "project.txt"), "nothing means nothing");
}

// A red square with a clear left half, 8 x 8, as the icon the project names
std::vector<uint8_t> redPicture() {
    std::vector<uint8_t> rgba;
    for (int i = 0; i < 64; ++i) rgba.insert(rgba.end(), {255, 0, 0, (uint8_t)(i % 8 < 4 ? 0 : 255)});
    return rgba;
}

fs::path makeProject(const fs::path& dir) {
    write(dir / "project.txt", "name \"Kugel\"\narea 0\nfeatures\ngame title \"Rote Kugel: Zwei\"\ngame icon \"icon.png\"\ngame version \"1.2.3\"\n"
                               "game author \"Jemand\"\ngame without \"sounds/Draft*\"\ngame without \"images/old\"\n");
    write(dir / "templates.txt", "template \"Stein\" item\n"); // (an empty file is a project of an old version)
    write(dir / "runes/Regeln.luau", "-- a secret\r\nlocal a = 1 -- one\r\nreturn a\r\n");
    write(dir / "scenes/Karte/scene.txt", "");
    const std::vector<uint8_t> png = encodePng(redPicture(), 8, 8);
    write(dir / "images/icon.png", std::string(png.begin(), png.end()));
    write(dir / "images/old/first.png", "x");
    write(dir / "images/icon.psd", "x");
    write(dir / "sounds/Hit.wav", "x");
    write(dir / "sounds/Draft 1.wav", "x");
    write(dir / "lang/de.txt", "");
    write(dir / "LICENCE.txt", "whose work is in it");
    for (const char* other : {".git/config", "tools/make.py", "docs/notes.md", "artworks/big.blend", "README.md", "images/.cache/a.png"})
        write(dir / other, "x");
    return dir;
}

void whatBelongs(const fs::path& dir) {
    std::string error;
    const std::optional<Project> project = Project::load(dir, error);
    require(project.has_value(), "load: " + error);
    require(project->gameTitle() == "Rote Kugel: Zwei" && project->game.version == "1.2.3" && project->game.without.size() == 2, "its lines \"game\"");
    std::vector<std::string> names;
    for (const ExportFile& file : projectFilesToExport(*project, dir, "game/")) names.push_back(file.to);
    std::ranges::sort(names);
    const std::vector<std::string> expected = {"game/images/icon.png", "game/lang/de.txt", "game/project.txt", "game/runes/Regeln.luau",
                                               "game/scenes/Karte/scene.txt", "game/sounds/Hit.wav", "game/templates.txt"};
    for (const std::string& name : names) require(std::ranges::find(expected, name) != expected.end(), "stays out: " + name);
    require(names == expected, "all a match reads is there");

    // Saved and read again the lines stay as they are
    require(project->save(dir, error), "save: " + error);
    const std::optional<Project> again = Project::load(dir, error);
    require(again && again->game == project->game, "the lines \"game\" are saved");
}

void iconPictures(const fs::path& dir) {
    std::string error;
    const IconSource icon = iconOf(*Project::load(dir, error));
    require(icon.valid() && icon.width == 8 && !icon.round, "the icon the project names");
    const std::vector<uint8_t> pixels = iconPixels(icon, 32);
    require(pixels[(16 * 32 + 4) * 4 + 3] == 0 && pixels[(16 * 32 + 28) * 4 + 3] == 255 && pixels[(16 * 32 + 28) * 4] == 255, "enlarged, clear stays clear");
    const ImageFile png = decodeImageFile(encodePng(pixels, 32, 32), 4);
    require(png.valid() && png.width == 32 && png.pixels == pixels, "a PNG that is read again");
    // A wide picture without an own icon: its middle, with round corners
    IconSource wide{.width = 40, .height = 20, .rgba = std::vector<uint8_t>(40 * 20 * 4, 255), .cut = true, .round = true};
    const std::vector<uint8_t> cut = iconPixels(wide, 48);
    require(cut[3] == 0 && cut[(24 * 48 + 24) * 4 + 3] == 255 && cut[(24 * 48) * 4 + 3] == 255, "round corners, full sides");
}

#ifdef _WIN32
void programLooks(const fs::path& program) {
    const HMODULE module = LoadLibraryExW(program.c_str(), nullptr, LOAD_LIBRARY_AS_DATAFILE);
    require(module, "the changed program can be read");
    const HRSRC group = FindResourceW(module, MAKEINTRESOURCEW(1), MAKEINTRESOURCEW(14)); // (14: RT_GROUP_ICON)
    require(group, "an icon");
    const auto* head = (const uint16_t*)LockResource(LoadResource(module, group));
    require(head[1] == 1 && head[2] == 9, "in nine sizes");
    const HICON picture = (HICON)LoadImageW(module, MAKEINTRESOURCEW(1), IMAGE_ICON, 48, 48, 0);
    require(picture, "that Windows reads");
    ICONINFO info{};
    BITMAP   bitmap{};
    GetIconInfo(picture, &info);
    GetObjectW(info.hbmColor, sizeof bitmap, &bitmap);
    require(bitmap.bmWidth == 48, "in the size that was asked for");
    DeleteObject(info.hbmColor), DeleteObject(info.hbmMask), DestroyIcon(picture);
    FreeLibrary(module);

    DWORD             none = 0;
    std::vector<char> data(GetFileVersionInfoSizeW(program.c_str(), &none));
    require(!data.empty() && GetFileVersionInfoW(program.c_str(), 0, (DWORD)data.size(), data.data()), "a version");
    const auto text = [&](const wchar_t* key) {
        wchar_t* value = nullptr;
        UINT     length = 0;
        return VerQueryValueW(data.data(), (std::wstring(L"\\StringFileInfo\\040904B0\\") + key).c_str(), (void**)&value, &length) ? std::wstring(value)
                                                                                                                                 : std::wstring();
    };
    require(text(L"FileDescription") == L"Rote Kugel: Zwei" && text(L"ProductVersion") == L"1.2.3" && text(L"CompanyName") == L"Jemand",
            "its name, version and maker");
    VS_FIXEDFILEINFO* fixed = nullptr;
    UINT              length = 0;
    require(VerQueryValueW(data.data(), L"\\", (void**)&fixed, &length) && fixed->dwFileVersionMS == (1 << 16 | 2) && fixed->dwFileVersionLS == 3 << 16,
            "its numbers");
}
#endif

// Looks into the pack of an exported game
struct Packed {
    fs::path folder;
    explicit Packed(const fs::path& game) : folder(game) { require(mountPack(game / kFinishedPackFile, game), "the pack can be read"); }
    ~Packed() { unmountPack(); }
    bool        has(const char* file) const { return fileExists(folder / file); }
    std::string text(const char* file) const { return readFileText(folder / file).value_or("?"); }
};
bool packHas(const fs::path& game, const char* file) { return Packed(game).has(file); }

void thePack(const fs::path& root) {
    const fs::path file = root / "some.pak", at = root / "played";
    write(at / "game/open.txt", "on the disk");
    write(at / "worlds/w.txt", "of the disk");
    const auto bytes = [](std::string_view text) { return std::span((const uint8_t*)text.data(), text.size()); };
    const auto make = [&] {
        PackWriter pack(file);
        pack.add("game/images/Icon.png", bytes("picture"));
        pack.add("game/project.txt", bytes("name"));
        pack.add("game/runes/A/One.luau", bytes("1"));
        pack.add("game/runes/A/Two.luau", bytes(""));
        pack.add("game/runes/B.rune", bytes("b"));
        pack.add("game/scenes/M\xC3\xBChle/scene.txt", bytes("0123456789"));
        require(pack.finish(), "a pack is written");
    };
    make();
    require(!mountPack(root / "nowhere.pak", at) && mountedContent() == 0, "no pack");
    require(mountPack(file, at) && mountedContent() != 0, "mounted");
    const uint32_t content = mountedContent();
    require(readFileText(at / "game/project.txt") == "name" && readFileText(at / "game/runes/A/Two.luau") == "", "read out of it, also an empty one");
    require(readFileText(at / "game" / "runes" / ".." / "images" / "icon.PNG") == "picture", "whatever way the path is written");
    require(readFileText(at / fs::path((const char8_t*)"game/scenes/M\xC3\xBChle/scene.txt"), 4) == "0123", "only the beginning");
    require(!fileExists(at / "game/open.txt") && !readFileBytes(at / "game/open.txt"), "what lies there on the disk does not count");
    require(readFileText(at / "worlds/w.txt") == "of the disk" && fileExists(at / "worlds/w.txt"), "beside it the disk");
    require(folderExists(at / "game") && folderExists(at / "game/runes/A") && !folderExists(at / "game/run") && !fileExists(at / "game/runes"), "folders");
    std::string names;
    for (const FolderEntry& entry : listFolder(at / "game/runes", true))
        names += entry.path.lexically_relative(at / "game/runes").generic_string() + (entry.folder ? "/ " : " ");
    require(names == "A/ A/One.luau A/Two.luau B.rune ", "all below a folder: " + names);
    require(listFolder(at / "game").size() == 4 && listFolder(at / "game/nothing").empty(), "what is in a folder");
    make();
    require(mountPack(file, at) && mountedContent() == content, "the same files, the same identity");
    unmountPack();
    require(readFileText(at / "game/open.txt") == "on the disk", "without it the disk again");

    // Damaged: a byte of a file, a table cut off, something else
    std::string whole = read(file);
    std::string wrong = whole;
    wrong[wrong.find("picture")] = 'P';
    write(file, wrong);
    require(mountPack(file, at) && !readFileBytes(at / "game/images/Icon.png") && readFileText(at / "game/project.txt") == "name", "a changed file is noticed");
    unmountPack();
    for (const size_t length : {size_t(0), size_t(10), size_t(32), whole.size() / 2, whole.size() - 1}) {
        write(file, whole.substr(0, length));
        require(!mountPack(file, at), "a pack that was cut off");
    }
    for (const char* name : {"", "/game/a", "game/../a", "game//a", "game/\xFF.txt", "game/\xC3", "C:/a", "game\\a", "game/\xED\xA0\x80"}) {
        PackWriter pack(file);
        pack.add(name, bytes("x"));
        require(pack.finish() && !mountPack(file, at), std::string("no such name: ") + name);
    }
    write(file, "B3DPACK1" + std::string(100, '\xFF'));
    require(!mountPack(file, at), "nonsense");
}

void theGame(const fs::path& dir, const fs::path& root) {
#ifdef _WIN32
    const std::string ending = ".exe";
#else
    const std::string ending;
#endif
    std::string    error;
    const Project  project = *Project::load(dir, error);
    const fs::path folder = gameFolder(root / "out", project);
    require(folder.filename().string().find(':') == std::string::npos, "a name the system can write");
    ExportProgress progress;
    const auto     run = [&](const fs::path& to) { return exportGame({.project = "Kugel", .folder = to, .server = false}, progress); };

    std::error_code ec;
    if (!fs::exists(executableDir() / ("best3dgame" + ending), ec)) {
        require(!run(folder).problem.empty() && !fs::exists(folder), "without the program nothing is written");
        std::puts("(the game is not beside this test: the export itself was not checked)");
        return;
    }
    const ExportResult first = run(folder);
    require(first.problem.empty(), "export: " + plainText(first.problem));
    require(progress.share == 1 && first.files >= 5 && first.program.parent_path() == folder && fs::exists(first.program), "the program is there");
    for (const char* file : {"game.pak", "game.txt", "licences/THIRD-PARTY.txt", "licences/LICENCE.txt"})
        require(fs::exists(folder / file), std::string(file) + " is there");
    for (const char* file : {"game", "packages", "textures", "best3dgame.exe", "models", "examples", "lang"})
        require(!fs::exists(folder / file), std::string(file) + " stays out");
    uint32_t content = 0;
    {
        const Packed pack(folder);
        content = mountedContent();
        for (const char* file : {"game/project.txt", "game/images/icon.png", "game/scenes/Karte/scene.txt"})
            require(pack.has(file), std::string(file) + " is in the pack");
        for (const char* file : {"game/tools/make.py", "game/.git/config", "game/artworks/big.blend", "game/sounds/Draft 1.wav"})
            require(!pack.has(file), std::string(file) + " stays out of it");
        require(pack.text("game/runes/Regeln.luau") == "\nlocal a = 1\nreturn a\n", "a script without its comments, line for line");
        const std::optional<Project> packed = Project::load(folder / kFinishedGameFolder, error);
        require(packed && packed->game == project.game && packed->findRune("Regeln") && packed->languages.size() == project.languages.size(),
                "the project is loaded out of the pack: " + error);
    }
#ifdef _WIN32
    programLooks(first.program);
    require(fs::exists(folder / "vcruntime140.dll") && fs::exists(folder / "msvcp140.dll"), "the runtime of the compiler");
#endif
    FinishedGame game;
    require(readFinishedGame(folder, game) && game.name == "Rote Kugel: Zwei" && game.project == "Kugel" && game.version == "1.2.3", "game.txt");
    require(gameFolder(folder, project) == folder, "the exported folder itself chosen: no folder in it");

    // Again into the same folder: what the project has no longer goes, what others put there stays
    write(folder / "worlds/Meine/world.txt", "a save");
    write(folder / "own.txt", "somebody's");
    require(run(folder).problem.empty() && Packed(folder).text("game/sounds/Hit.wav") == "x", "replaces its former export");
    const auto contentNow = [&] { const Packed pack(folder); return mountedContent(); };
    require(contentNow() == content, "nothing changed: the same identity");
    fs::remove(dir / "sounds/Hit.wav");
    write(dir / "sounds/New.wav", "x");
    // (as an export of an older version has left it: the files of the project open)
    write(folder / "game/images/a.png", "old");
    write(folder / kExportList, read(folder / kExportList) + "game/images/a.png\n");
    require(run(folder).problem.empty() && contentNow() != content, "another content");
    require(!packHas(folder, "game/sounds/Hit.wav") && packHas(folder, "game/sounds/New.wav"), "with the files of now");
    require(!fs::exists(folder / "game"), "the open files of an older export go");
    require(read(folder / "worlds/Meine/world.txt") == "a save" && fs::exists(folder / "own.txt"), "what it did not write stays");

    // Folders that are not its own are not touched
    const fs::path pictures = root / "pictures";
    write(pictures / "holiday.jpg", "me");
    require(!run(pictures).problem.empty() && read(pictures / "holiday.jpg") == "me" && std::distance(fs::directory_iterator(pictures), {}) == 1,
            "a folder of somebody else");
    const fs::path other = root / "other";
    write(other / kExportList, "exported Another\ngame.txt\n");
    write(other / "game.txt", "of another game");
    require(!run(other).problem.empty() && read(other / "game.txt") == "of another game", "the export of another game");
    require(!run(dir / "out").problem.empty() && !fs::exists(dir / "out"), "not into the project itself");
    require(!run(dir / "project.txt").problem.empty(), "not over a file");

    // A list somebody changed by hand never leads out of the folder
    write(root / "precious.txt", "p");
    write(root / "tampered" / kExportList, "exported Kugel\n../precious.txt\n" + (root / "precious.txt").string() + "\n");
    require(run(root / "tampered").problem.empty() && read(root / "precious.txt") == "p", "only files inside the folder are replaced");

    // Cancelled or failed: nothing stays behind, and a former export is as it was
    const auto leftBeside = [&] { return std::distance(fs::directory_iterator(folder.parent_path()), {}) - 1; };
    const auto former = [&] {
        return fs::exists(folder / "game.txt") && packHas(folder, "game/sounds/New.wav") && !packHas(folder, "game/sounds/Later.wav")
               && fs::exists(folder / "own.txt") && leftBeside() == 0;
    };
    progress.cancel = true;
    require(!run(root / "cancelled").problem.empty() && !fs::exists(root / "cancelled") && !fs::exists(root / "cancelled.exporting"),
            "cancelled: nothing stays");
    write(dir / "sounds/Later.wav", "x");
    require(!run(folder).problem.empty() && former(), "... and the former export stays as it was");
    progress.cancel = false;
#ifdef _WIN32
    { // (a file of the former export is open: it cannot be moved away)
        const std::ifstream held(folder / "licences/LICENCE.txt");
        require(!run(folder).problem.empty() && former(), "failed half way: the former export stays as it was");
    }
#endif
    // What a broken off export left beside the folder goes with the next one
    fs::path left = folder;
    left += ".exporting";
    write(left / kExportList, "exported Kugel\n");
    write(left / "half", "x");
    require(run(folder).problem.empty() && packHas(folder, "game/sounds/Later.wav") && leftBeside() == 0, "and it can be exported there again");
    write(root / "blocked", "a file");
    require(!run(root / "blocked" / "Game").problem.empty(), "a folder that cannot be made");
}

// An example nobody has saved as a project of their own: its files, and over them what the user has changed of it
void anExample(const fs::path& root) {
    const fs::path own = root / "best3dgame/projects/Pixelsprung";
    write(own / "scenes/Pixelsprung/scene.txt", "b3dscene 1\nmine\n");
    write(own / "images/mine.png", "x");
    ExportProgress progress;
    const fs::path folder = root / "example";
    require(exportGame({.project = "Pixelsprung", .folder = folder}, progress).problem.empty(), "an example can be exported");
    require(Packed(folder).text("game/scenes/Pixelsprung/scene.txt").find("mine") != std::string::npos && packHas(folder, "game/images/mine.png"),
            "what the user changed of an example comes along");
    require(packHas(folder, "game/images/berge.png") && packHas(folder, "game/runes/GameMode.rune"), "and the rest of it");
    {
        const Packed pack(folder);
        require(!folderExists(folder / "textures"), "a game in 2D has no pictures of the ground");
    }
    require(exportGame({.project = "Rennen", .folder = root / "race"}, progress).problem.empty()
                && packHas(root / "race", "textures/terrain/meadow_color.jpg"), "a map with ground has them");
}

void gameFile(const fs::path& root) {
    FinishedGame game;
    require(!readFinishedGame(root / "nowhere", game), "no game.txt");
    write(root / "file/game.txt", "name \"Only a name\"\n");
    require(!readFinishedGame(root / "file", game), "without a project");
    write(root / "file/game.txt", "\xEF\xBB\xBF# text\r\nname \"A \\\"B\\\"\"\r\nproject P\r\nlater 5\r\n");
    require(readFinishedGame(root / "file", game) && game.project == "P" && game.version.empty(), "with a BOM, lines of Windows, unknown words");
    const FinishedGame written{.name = "Zwei Worte", .project = "P", .version = "2"};
    write(root / "file/game.txt", written.text());
    require(readFinishedGame(root / "file", game) && game.name == written.name && game.version == "2", "as it is written");
}
} // namespace

int main() {
    const fs::path root = fs::temp_directory_path() / std::format("b3d-export-{}", (unsigned long long)std::chrono::steady_clock::now().time_since_epoch().count());
    fs::create_directories(root);
#ifdef _WIN32
    _wputenv_s(L"LOCALAPPDATA", root.c_str());
#else
    setenv("XDG_DATA_HOME", root.string().c_str(), 1);
    setenv("XDG_CONFIG_HOME", root.string().c_str(), 1);
#endif
    patterns();
    const fs::path dir = makeProject(root / "projects" / "Kugel");
    setOpenProject("Kugel", dir);
    whatBelongs(dir);
    iconPictures(dir);
    thePack(root);
    theGame(dir, root);
    anExample(root);
    gameFile(root);
    setOpenProject({}, {});
    fs::remove_all(root);
    std::puts("Export: ok");
}
