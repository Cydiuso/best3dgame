// Android: Ordner und Spieldateien vorbereiten (AndroidApp.h). Nur im Android-Build (CMakeLists.txt)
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

// Datei aus der APK (Pfad relativ zu assets/) – SDL liest relative Pfade auf Android aus den Assets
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

// Spieldateien auspacken, wenn die Liste in der APK anders ist als die zuletzt ausgepackte (neue Version installiert)
void unpackAssets(const fs::path& gameDir) {
    const std::string listing = readAsset("dateien.txt");
    if (listing.empty()) {
        logInfo("Android: keine Spieldateien in der APK (dateien.txt fehlt)");
        return;
    }
    const fs::path listPath = gameDir / "dateien.txt";
    if (readFile(listPath) == listing) return; // schon ausgepackt
    logInfo("Android: packe Spieldateien aus nach {}", gameDir.string());
    std::istringstream lines(listing);
    int count = 0, failed = 0;
    for (std::string line; std::getline(lines, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back(); // unter Windows gebaut: CRLF
        const size_t space = line.find(' '); // "GRÖSSE PFAD"
        if (space == std::string::npos) continue;
        const std::string path = line.substr(space + 1);
        const std::string bytes = readAsset(path);
        if (bytes.empty() || !writeFile(gameDir / path, bytes)) {
            logInfo("Android: {} konnte nicht ausgepackt werden", path);
            ++failed;
            continue;
        }
        ++count;
    }
    // Liste zuletzt und nur, wenn alles geklappt hat: sonst (Fehler, App mittendrin beendet) beim nächsten Start
    // erneut auspacken
    if (failed == 0) writeFile(listPath, listing);
    logInfo("Android: {} Dateien ausgepackt, {} Fehler", count, failed);
}

} // namespace

void prepareAndroidApp() {
    // Nur quer (beide Richtungen): SDL setzt die Ausrichtung sonst nach dem Fenster selbst und überginge das Manifest
    SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
    // Zurück-Geste/-Taste ans Spiel (wie Esc: Pause, Menü zurück) statt die App zu schließen
    SDL_SetHint(SDL_HINT_ANDROID_TRAP_BACK_BUTTON, "1");
    const char* internal = SDL_GetAndroidInternalStoragePath(); // /data/user/0/<Paket>/files
    if (!internal) fatal("Android: kein App-Speicher ({})", SDL_GetError());
    const fs::path base(internal);
    // core/System liest diese Variablen (wie unter Linux): Einstellungen, Welten, Szenen landen im App-Speicher
    setenv("HOME", base.c_str(), 1);
    setenv("XDG_CONFIG_HOME", (base / "einstellungen").c_str(), 1);
    setenv("XDG_DATA_HOME", (base / "daten").c_str(), 1);
    const fs::path gameDir = base / "spiel";
    unpackAssets(gameDir);
    setExecutableDir(gameDir);
}
