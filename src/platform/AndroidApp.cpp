// Android: prepare folders and game files (AndroidApp.h). Android build only (CMakeLists.txt)
#include "platform/AndroidApp.h"

#include <SDL3/SDL.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#include "core/Log.h"
#include "core/System.h"

namespace fs = std::filesystem;

namespace {

// File from the APK (path relative to assets/) – on Android SDL reads relative paths from the assets
std::string readAsset(const std::string& path) {
    size_t size = 0;
    void* data = SDL_LoadFile(path.c_str(), &size);
    if (!data) return {};
    std::string bytes(static_cast<const char*>(data), size);
    SDL_free(data);
    return bytes;
}

std::string readFile(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

bool writeFile(const fs::path& path, const std::string& bytes) {
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(bytes.data(), (std::streamsize)bytes.size());
    return (bool)out;
}

// Unpack the game files when the list in the APK differs from the one unpacked last (new version installed)
void unpackAssets(const fs::path& gameDir) {
    const std::string listing = readAsset("files.txt");
    if (listing.empty()) {
        logInfo("Android: no game files in the APK (files.txt missing)");
        return;
    }
    const fs::path listPath = gameDir / "files.txt";
    if (readFile(listPath) == listing) return; // already unpacked
    logInfo("Android: unpacking game files to {}", gameDir.string());
    std::istringstream lines(listing);
    int number = 0, count = 0, failed = 0; // (number: the line, the name of the file in the APK - android/BuildApk.cmake)
    for (std::string line; std::getline(lines, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back(); // built on Windows: CRLF
        const size_t space = line.find(' '); // "SIZE PATH"
        if (space == std::string::npos) continue;
        ++number;
        const std::string path = line.substr(space + 1);
        const std::string bytes = readAsset("files/" + std::to_string(number));
        if (bytes.empty() || !writeFile(gameDir / path, bytes)) {
            logInfo("Android: could not unpack {}", path);
            ++failed;
            continue;
        }
        ++count;
    }
    // Write the list last and only if everything worked: otherwise (error, app closed midway) unpack again on the next
    // start
    if (failed == 0) writeFile(listPath, listing);
    logInfo("Android: {} files unpacked, {} errors", count, failed);
}

} // namespace

void prepareAndroidApp() {
    // Landscape only (both directions): otherwise SDL sets the orientation from the window itself and would override
    // the manifest
    SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
    // Back gesture/button goes to the game (like Esc: pause, menu back) instead of closing the app
    SDL_SetHint(SDL_HINT_ANDROID_TRAP_BACK_BUTTON, "1");
    const char* internal = SDL_GetAndroidInternalStoragePath(); // /data/user/0/<Paket>/files
    if (!internal) fatal("Android: no app storage ({})", SDL_GetError());
    const fs::path base(internal);
    // core/System reads these variables (as on Linux): settings, worlds, scenes end up in the app storage
    setenv("HOME", base.c_str(), 1);
    setenv("XDG_CONFIG_HOME", (base / "einstellungen").c_str(), 1);
    setenv("XDG_DATA_HOME", (base / "daten").c_str(), 1);
    const fs::path gameDir = base / "game";
    unpackAssets(gameDir);
    setExecutableDir(gameDir);
}
