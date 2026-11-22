#include "server/WorldStore.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdio>
#include <cmath>
#include <format>
#include <fstream>
#include <map>
#include <sstream>
#include <system_error>

#include "core/Log.h"
#include "core/System.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace {

constexpr int kWorldFileVersion = 1;
// 2: Werkzeugplatz (Axt) als 9. Ausrüstungsplatz, Mengen als "id*menge"
constexpr int kPlayerFileVersion = 2;

using KeyValues = std::map<std::string, std::string>;

// "schlüssel=wert" je Zeile, # leitet Kommentare ein
bool readKeyValues(const fs::path& path, KeyValues& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    for (std::string line; std::getline(in, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        out[line.substr(0, eq)] = line.substr(eq + 1);
    }
    return true;
}

// Erst vollständig in eine temporäre Datei schreiben, dann die alte in einem Schritt ersetzen
bool writeFileAtomic(const fs::path& path, const std::string& content, std::string& error) {
    fs::path tmp = path;
    tmp += ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        out << content;
        out.flush();
        if (!out) {
            error = std::format("Kann {} nicht schreiben", pathToUtf8(tmp));
            return false;
        }
    }
#ifdef _WIN32
    if (!MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        error = std::format("Kann {} nicht ersetzen (Fehler {})", pathToUtf8(path), GetLastError());
        return false;
    }
#else
    // Erst auf die Platte bringen, dann per rename() in einem Schritt ersetzen
    if (int fd = ::open(tmp.c_str(), O_RDONLY | O_CLOEXEC); fd >= 0) {
        fsync(fd);
        ::close(fd);
    }
    std::error_code ec;
    fs::rename(tmp, path, ec);
    if (ec) {
        error = std::format("Kann {} nicht ersetzen ({})", pathToUtf8(path), ec.message());
        return false;
    }
#endif
    return true;
}

template <class T>
bool parseNumber(std::string_view text, T& value) {
    while (!text.empty() && text.front() == ' ') text.remove_prefix(1);
    auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
    return ec == std::errc{} && end == text.data() + text.size();
}

// Welteinstellungen aus world.txt; fehlende Einträge (ältere Welten) bleiben beim Standard
WorldSettings readSettings(KeyValues& v) {
    WorldSettings s;
    const std::pair<const char*, uint8_t*> keys[] = {
        {"mountains", &s.mountains}, {"valleyMountains", &s.valleyMountains}, {"lakes", &s.lakes},
        {"rivers", &s.rivers},       {"trees", &s.trees},                     {"weather", &s.weather},
        {"mode", &s.mode},           {"rounds", &s.rounds},                   {"difficulty", &s.difficulty},
        {"area", &s.area},           {"prepare", &s.prepare}};
    for (auto [key, value] : keys) {
        unsigned level = 0;
        if (parseNumber(v[key], level)) *value = (uint8_t)std::min(level, 255u);
    }
    // Kurz gab es Tag/Nacht als Stufen 0..3 ("day", "night"): umrechnen
    unsigned minutes = 0;
    constexpr uint16_t kOldDay[] = {10, 15, 30, 60}, kOldNight[] = {2, 5, 10, 15};
    if (parseNumber(v["day"], minutes) && minutes < 4) s.dayMinutes = kOldDay[minutes];
    if (parseNumber(v["night"], minutes) && minutes < 4) s.nightMinutes = kOldNight[minutes];
    if (parseNumber(v["dayMinutes"], minutes)) s.dayMinutes = (uint16_t)std::min(minutes, 65535u);
    if (parseNumber(v["nightMinutes"], minutes)) s.nightMinutes = (uint16_t)std::min(minutes, 65535u);
    s.clamp();
    return s;
}

// Unbekannte Gegenstände entfernen, Ausrüstung auf falschen Plätzen in die Tasche räumen, Mengen prüfen
int repairInventory(Inventory& inv) {
    int repaired = 0;
    for (int slot = 0; slot < kInventorySlotCount; ++slot) {
        if (inv.slots[(size_t)slot] != 0 && !findItem(inv.slots[(size_t)slot])) {
            inv.set(slot, 0);
            ++repaired;
        }
    }
    repaired += moveMaterialsToPouch(inv); // ältere Spielstände: Holz usw. lag noch in der Tasche
    repaired += fixCounts(inv);
    for (int slot = 0; slot < kEquipSlotCount; ++slot) {
        const ItemId item = inv.slots[(size_t)slot];
        const int count = inv.count(slot);
        if (item == 0 || slotAccepts(slot, item)) continue;
        inv.set(slot, 0);
        auto free = std::find(inv.slots.begin() + kFirstBagSlot, inv.slots.end(), (ItemId)0);
        if (free != inv.slots.end()) inv.set((int)(free - inv.slots.begin()), item, count);
        ++repaired;
    }
    return repaired;
}

// Jeder Spieler hat eine Axt: wer vor den Äxten hier war, bekommt eine (in die Hand, sonst in die Tasche)
bool grantAxe(Inventory& inv) {
    if (countItem(inv, kItemAxe) > 0) return false;
    if (inv.slots[kSlotTool] == 0) inv.set(kSlotTool, kItemAxe);
    else addItem(inv, kItemAxe, 1);
    return true;
}

// Ebenso eine Fackel für alle, die vor den Fackeln hier waren (in die Tasche)
bool grantTorch(Inventory& inv) {
    if (countItem(inv, kItemTorch) > 0) return false;
    return addItem(inv, kItemTorch, 1) > 0;
}

} // namespace

// ---------------------------------------------------------------------------
// Hilfen
// ---------------------------------------------------------------------------
bool isValidPlayerKey(const std::string& key) {
    return key.size() == 32 && std::ranges::all_of(key, [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
}

std::string localTimestamp() {
    const LocalTime t = localTime();
    return std::format("{:04}-{:02}-{:02} {:02}:{:02}:{:02}", t.year, t.month, t.day, t.hour, t.minute, t.second);
}

bool checkWorldName(std::string_view name, std::string& error) {
    if (name.empty()) {
        error = "Bitte einen Namen für die Welt eingeben.";
        return false;
    }
    if (name.size() > kMaxWorldNameBytes) {
        error = std::format("Der Weltname ist zu lang (höchstens {} Zeichen).", kMaxWorldNameBytes);
        return false;
    }
    // In Windows-Dateinamen verboten (unter Linux nur / – aber Welten sollen sich zwischen beiden kopieren lassen)
    constexpr std::string_view kForbidden = "\\/:*?\"<>|";
    for (char c : name) {
        if ((unsigned char)c < 0x20 || c == 0x7F || kForbidden.find(c) != std::string_view::npos) {
            error = "Im Weltnamen sind \\ / : * ? \" < > | nicht erlaubt.";
            return false;
        }
    }
    // Windows schneidet Punkt und Leerzeichen am Ende ab; ".name" ist unter Linux ein versteckter Ordner
    if (name.front() == ' ' || name.front() == '.' || name.back() == ' ' || name.back() == '.') {
        error = "Der Weltname darf nicht mit Punkt oder Leerzeichen beginnen oder enden.";
        return false;
    }
    // Gerätenamen, die Windows nicht als Ordner zulässt (auch mit Endung, z. B. "con.welt")
    std::string base(name.substr(0, name.find('.')));
    for (char& c : base) c = (char)std::toupper((unsigned char)c);
    static constexpr std::string_view kReserved[] = {"CON",  "PRN",  "AUX",  "NUL",  "COM1", "COM2", "COM3", "COM4",
                                                     "COM5", "COM6", "COM7", "COM8", "COM9", "LPT1", "LPT2", "LPT3",
                                                     "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9"};
    if (std::ranges::find(kReserved, base) != std::end(kReserved)) {
        error = std::format("\"{}\" ist unter Windows ein reservierter Name.", name);
        return false;
    }
    return true;
}

fs::path pathFromUtf8(const std::string& utf8) {
    return fs::path(std::u8string(reinterpret_cast<const char8_t*>(utf8.data()), utf8.size()));
}

std::string pathToUtf8(const fs::path& path) {
    std::u8string s = path.u8string();
    return std::string(reinterpret_cast<const char*>(s.data()), s.size());
}

// ---------------------------------------------------------------------------
// Welt
// ---------------------------------------------------------------------------
void WorldStore::close() {
#ifdef _WIN32
    if (lock_ != -1) CloseHandle((HANDLE)lock_); // löscht server.lock (FILE_FLAG_DELETE_ON_CLOSE)
#else
    if (lock_ != -1) {
        std::error_code ec;
        fs::remove(info_.dir / "server.lock", ec); // vor dem Freigeben, solange die Sperre noch gilt
        ::close((int)lock_);
    }
#endif
    lock_ = -1;
}

bool WorldStore::open(const fs::path& dir, uint32_t newSeed, const WorldSettings& newSettings, std::string& error,
                      const std::string& newProject) {
    std::error_code ec;
    info_ = {};
    info_.dir = fs::absolute(dir, ec).lexically_normal();
    if (info_.dir.filename().empty()) info_.dir = info_.dir.parent_path(); // "welten/meine/" -> "welten/meine"
    fs::create_directories(info_.dir / "players", ec);
    if (ec) {
        error = std::format("Kann den Weltordner {} nicht anlegen: {}", pathToUtf8(info_.dir), ec.message());
        return false;
    }

    // Nur ein Server pro Welt, sonst überschreiben sie sich gegenseitig die Spielstände
    const fs::path lockPath = info_.dir / "server.lock";
#ifdef _WIN32
    HANDLE lock = CreateFileW(lockPath.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (lock == INVALID_HANDLE_VALUE) {
        error = GetLastError() == ERROR_SHARING_VIOLATION
                    ? std::format("Die Welt {} wird bereits von einem anderen Server benutzt.", pathToUtf8(info_.dir))
                    : std::format("Kann {} nicht anlegen (Fehler {}).", pathToUtf8(lockPath), GetLastError());
        return false;
    }
    lock_ = (intptr_t)lock;
#else
    // flock: die Sperre verschwindet mit dem Prozess, auch nach einem Absturz
    int lock = ::open(lockPath.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (lock < 0) {
        error = std::format("Kann {} nicht anlegen ({}).", pathToUtf8(lockPath), std::generic_category().message(errno));
        return false;
    }
    if (flock(lock, LOCK_EX | LOCK_NB) != 0) {
        ::close(lock);
        error = std::format("Die Welt {} wird bereits von einem anderen Server benutzt.", pathToUtf8(info_.dir));
        return false;
    }
    lock_ = lock;
#endif

    const fs::path worldFile = info_.dir / "world.txt";
    KeyValues values;
    if (readKeyValues(worldFile, values)) {
        if (!parseNumber(values["seed"], info_.seed)) {
            error = std::format("{} ist beschädigt: kein gültiger Seed.", pathToUtf8(worldFile));
            return false;
        }
        info_.created = values["created"];
        info_.settings = readSettings(values);
        if (!values["project"].empty()) info_.project = values["project"];
        isNew_ = false;
    } else {
        info_.seed = newSeed;
        info_.settings = newSettings;
        info_.settings.clamp();
        info_.created = localTimestamp();
        if (!newProject.empty()) info_.project = newProject;
        isNew_ = true;
        const WorldSettings& s = info_.settings;
        std::string content = std::format(
            "# best3dgame Welt. Einstellungen je Stufe 0..3: Berge (Hügelland .. Hochgebirge), Berge im Tal (keine, "
            "Hügel, einzelne, viele), Seen (keine .. viele), Flüsse (keine, Bäche, Bäche und Flüsse, mit Strom), Wald "
            "(licht .. Urwald), Wetter (wechselhaft, meist sonnig, meist trüb, stürmisch); Tag und Nacht in Minuten "
            "(5..720); Spielmodus (0 frei, 1 Verteidigung) mit Runden, Schwierigkeit, Gebiet, Vorbereitung je 0..3\n"
            "version={}\nseed={}\nmountains={}\nvalleyMountains={}\nlakes={}\nrivers={}\ntrees={}\n"
            "weather={}\ndayMinutes={}\nnightMinutes={}\nmode={}\nrounds={}\ndifficulty={}\narea={}\nprepare={}\n"
            "project={}\ncreated={}\n",
            kWorldFileVersion, info_.seed, s.mountains, s.valleyMountains, s.lakes, s.rivers, s.trees, s.weather,
            s.dayMinutes, s.nightMinutes, s.mode, s.rounds, s.difficulty, s.area, s.prepare, info_.project,
            info_.created);
        if (!writeFileAtomic(worldFile, content, error)) return false;
    }
    info_.players = playerCount();
    return true;
}

fs::path WorldStore::playerPath(const std::string& key) const { return info_.dir / "players" / (key + ".txt"); }

int WorldStore::playerCount() const {
    std::error_code ec;
    int n = 0;
    for (const auto& entry : fs::directory_iterator(info_.dir / "players", ec))
        if (entry.path().extension() == ".txt") ++n;
    return n;
}

std::optional<PlayerRecord> WorldStore::loadPlayer(const std::string& key) {
    if (!isValidPlayerKey(key)) return std::nullopt;
    const fs::path path = playerPath(key);
    KeyValues v;
    if (!readKeyValues(path, v)) return std::nullopt;

    PlayerRecord r;
    bool ok = true;
    const bool hasInventory = v.contains("inventory");
    int version = 1;
    if (v.contains("version")) ok &= parseNumber(v["version"], version);
    r.name = v["name"];
    // Spielstände von vor den Rassen haben keinen Eintrag: das waren Menschen
    if (v.contains("race")) {
        const std::optional<Race> race = raceFromKey(v["race"]);
        ok &= race.has_value();
        r.race = race.value_or(Race::Human);
    }
    if (v.contains("faction")) {
        r.faction = factionFromKey(v["faction"]);
        ok &= r.faction.has_value();
    }
    r.firstSeen = v["firstSeen"];
    r.lastSeen = v["lastSeen"];
    if (v.contains("playSeconds")) ok &= parseNumber(v["playSeconds"], r.playSeconds);

    if (v.contains("position")) {
        std::istringstream in(v["position"]);
        std::string x, y, z;
        in >> x >> y >> z;
        ok &= parseNumber(x, r.feet.x) && parseNumber(y, r.feet.y) && parseNumber(z, r.feet.z) &&
              parseNumber(v["yaw"], r.yaw);
        r.hasPosition = ok && std::isfinite(r.feet.x) && std::isfinite(r.feet.z) && std::isfinite(r.yaw);
    }

    // Je Platz "id" oder "id*menge"; Version 1 hatte noch keinen Werkzeugplatz (8 Ausrüstungsplätze)
    std::istringstream items(v["inventory"]);
    std::vector<std::pair<ItemId, int>> overflow;
    int slot = 0;
    for (std::string token; items >> token; ++slot) {
        if (version < 2 && slot == kSlotTool) ++slot;
        ItemId id = 0;
        int count = 1;
        const size_t star = token.find('*');
        if (!parseNumber(std::string_view(token).substr(0, star), id) ||
            (star != std::string::npos && !parseNumber(std::string_view(token).substr(star + 1), count))) {
            ok = false;
            break;
        }
        if (slot < kInventorySlotCount) r.inventory.set(slot, id, count);
        else if (id != 0) overflow.push_back({id, count}); // Tasche war früher größer
    }
    if (v.contains("materials")) { // Rohstoffbeutel: Mengen in der Reihenfolge von kMaterials
        std::istringstream in(v["materials"]);
        for (uint32_t& amount : r.inventory.materials) {
            std::string token;
            if (!(in >> token)) break;
            ok &= parseNumber(token, amount);
        }
    }
    for (auto [id, count] : overflow) {
        auto free = std::find(r.inventory.slots.begin() + kFirstBagSlot, r.inventory.slots.end(), (ItemId)0);
        if (free != r.inventory.slots.end()) r.inventory.set((int)(free - r.inventory.slots.begin()), id, count);
    }

    if (!ok || !hasInventory) {
        // Nicht überschreiben, sondern beiseitelegen: vielleicht lässt sich von Hand noch etwas retten
        fs::path broken = path;
        broken += ".defekt";
        std::error_code ec;
        fs::rename(path, broken, ec);
        logInfo("WARNUNG: Spielstand {} ist beschädigt und wurde nach {} verschoben. Der Spieler beginnt neu.",
                pathToUtf8(path), pathToUtf8(broken.filename()));
        return std::nullopt;
    }
    if (int moved = moveMaterialsToPouch(r.inventory); moved > 0)
        logInfo("{}: Rohstoffe von {} Taschenplätzen in den Rohstoffbeutel gelegt.", r.name, moved);
    if (int repaired = repairInventory(r.inventory); repaired > 0)
        logInfo("WARNUNG: {} unbekannte oder falsch abgelegte Gegenstände im Spielstand von {} korrigiert.", repaired,
                r.name);
    if (grantAxe(r.inventory)) logInfo("{} bekommt eine Holzfälleraxt.", r.name);
    if (grantTorch(r.inventory)) logInfo("{} bekommt eine Fackel.", r.name);
    return r;
}

bool WorldStore::savePlayer(const std::string& key, const PlayerRecord& r, std::string& error) {
    if (!isValidPlayerKey(key)) {
        error = "Ungültiger Spielerschlüssel";
        return false;
    }
    std::string items;
    for (int slot = 0; slot < kInventorySlotCount; ++slot) {
        const ItemId id = r.inventory.slots[(size_t)slot];
        items += std::format("{}{}", slot ? " " : "", id);
        if (r.inventory.count(slot) > 1) items += std::format("*{}", r.inventory.count(slot));
    }

    // Zahlen im kürzesten exakten Format ({}), damit beim Laden genau derselbe Wert herauskommt
    std::string content = std::format("# best3dgame Spielstand\nversion={}\nname={}\nrace={}\n", kPlayerFileVersion,
                                      r.name, raceDef(r.race).key);
    if (r.faction) content += std::format("faction={}\n", factionDef(*r.faction).key);
    if (r.hasPosition)
        content += std::format("position={} {} {}\nyaw={}\n", r.feet.x, r.feet.y, r.feet.z, r.yaw);
    std::string materials;
    for (uint32_t amount : r.inventory.materials) materials += std::format("{}{}", materials.empty() ? "" : " ", amount);
    content += std::format("materials={}\n", materials);
    content += std::format("inventory={}\nplaySeconds={:.0f}\nfirstSeen={}\nlastSeen={}\n", items, r.playSeconds,
                           r.firstSeen, r.lastSeen);
    return writeFileAtomic(playerPath(key), content, error);
}

std::vector<Forest::FelledTree> WorldStore::loadForest(size_t treeCount) const {
    std::vector<Forest::FelledTree> felled;
    KeyValues v;
    const fs::path path = info_.dir / "forest.txt";
    if (!readKeyValues(path, v)) return felled;
    size_t count = 0;
    if (!parseNumber(v["trees"], count) || count != treeCount) {
        logInfo("WARNUNG: {} passt nicht zu dieser Welt ({} statt {} Bäume) und wird ignoriert.", pathToUtf8(path),
                count, treeCount);
        return felled;
    }
    std::istringstream in(v["felled"]); // "baum:sekunden" bis zum Nachwachsen
    for (std::string token; in >> token;) {
        const size_t colon = token.find(':');
        int tree = 0;
        double seconds = 0;
        if (colon == std::string::npos || !parseNumber(std::string_view(token).substr(0, colon), tree) ||
            !parseNumber(std::string_view(token).substr(colon + 1), seconds) || tree < 0 || (size_t)tree >= treeCount)
            continue;
        felled.push_back({tree, seconds});
    }
    return felled;
}

std::vector<ResourceField::Taken> WorldStore::loadResources(size_t nodeCount) const {
    std::vector<ResourceField::Taken> taken;
    KeyValues v;
    const fs::path path = info_.dir / "resources.txt";
    if (!readKeyValues(path, v)) return taken;
    size_t count = 0;
    if (!parseNumber(v["nodes"], count) || count != nodeCount) return taken; // andere Welt bzw. Regeln: alles da
    std::istringstream in(v["taken"]); // "stelle:sekunden" bis zum Nachwachsen
    for (std::string token; in >> token;) {
        const size_t colon = token.find(':');
        int node = 0;
        float seconds = 0;
        if (colon == std::string::npos || !parseNumber(std::string_view(token).substr(0, colon), node) ||
            !parseNumber(std::string_view(token).substr(colon + 1), seconds) || node < 0 || (size_t)node >= nodeCount)
            continue;
        taken.push_back({(uint16_t)node, seconds});
    }
    return taken;
}

bool WorldStore::saveResources(const std::vector<ResourceField::Taken>& taken, size_t nodeCount,
                               std::string& error) const {
    std::string list;
    for (const ResourceField::Taken& t : taken)
        list += std::format("{}{}:{:.0f}", list.empty() ? "" : " ", t.node, t.regrowIn);
    return writeFileAtomic(info_.dir / "resources.txt",
                           std::format("# best3dgame Sammelstellen: genommene (Stelle:Sekunden bis zum Nachwachsen)\n"
                                       "nodes={}\ntaken={}\n",
                                       nodeCount, list),
                           error);
}

std::vector<Piece> WorldStore::loadBuildings() const {
    std::vector<Piece> pieces;
    KeyValues v;
    if (!readKeyValues(info_.dir / "buildings.txt", v)) return pieces;
    std::istringstream in(v["pieces"]); // "art,i,j,richtung,haltbarkeit" je Teil
    for (std::string token; in >> token && pieces.size() < (size_t)kMaxPieces;) {
        int kind = 0, i = 0, j = 0, dir = 0, health = 0;
        if (std::sscanf(token.c_str(), "%d,%d,%d,%d,%d", &kind, &i, &j, &dir, &health) != 5) continue;
        if (kind < 0 || kind >= kPieceKinds || std::abs(i) > 1000 || std::abs(j) > 1000) continue;
        Piece p;
        p.id = (uint16_t)(pieces.size() + 1);
        p.kind = (PieceKind)kind;
        p.i = (int16_t)i;
        p.j = (int16_t)j;
        p.dir = (uint8_t)(dir & 3);
        p.health = (uint16_t)std::clamp(health, pieceDef(p.kind).maxHealth > 0 ? 1 : 0, pieceDef(p.kind).maxHealth);
        pieces.push_back(p);
    }
    return pieces;
}

bool WorldStore::saveBuildings(std::span<const Piece> pieces, std::string& error) const {
    std::string list;
    for (const Piece& p : pieces)
        list += std::format("{}{},{},{},{},{}", list.empty() ? "" : " ", (int)p.kind, p.i, p.j, (int)p.dir, p.health);
    return writeFileAtomic(info_.dir / "buildings.txt",
                           std::format("# best3dgame Bauteile: Art (0 Boden, 1 Holzwand, 2 Steinwand, 3 Tuer, 4 Palisade, "
                                       "5 Werkbank), Feld i/j (2 m), Richtung, Haltbarkeit\npieces={}\n",
                                       list),
                           error);
}

bool WorldStore::saveForest(const std::vector<Forest::FelledTree>& felled, size_t treeCount, std::string& error) const {
    std::string list;
    for (const Forest::FelledTree& f : felled) list += std::format("{}{}:{:.0f}", list.empty() ? "" : " ", f.tree, f.regrowIn);
    return writeFileAtomic(info_.dir / "forest.txt",
                           std::format("# best3dgame Wald: gefällte Bäume (Baum:Sekunden bis zum Nachwachsen)\n"
                                       "trees={}\nfelled={}\n",
                                       treeCount, list),
                           error);
}

namespace {
// Betten als Zeilen "bedN=Schlüssel,x,z,Blickrichtung"
std::string bedLines(const std::vector<DefenseRecord::Bed>& beds) {
    std::string out;
    for (size_t i = 0; i < beds.size() && i < (size_t)kMaxBeds; ++i)
        out += std::format("bed{}={},{:.2f},{:.2f},{:.3f}\n", i, beds[i].key, beds[i].x, beds[i].z, beds[i].yaw);
    return out;
}
} // namespace

DefenseRecord WorldStore::loadDefense() const {
    DefenseRecord d;
    KeyValues v;
    if (!readKeyValues(info_.dir / "defense.txt", v)) return d;
    d.exists = true;
    d.phaseName = v["phaseName"];
    float seconds = 0;
    if (parseNumber(v["phaseSeconds"], seconds) && seconds < 100000.0f) d.phaseSeconds = seconds;
    unsigned rounds = 0, allowed = 0;
    if (parseNumber(v["rounds"], rounds)) d.rounds = (int)std::min(rounds, 255u);
    if (parseNumber(v["nexusAllowed"], allowed)) d.nexusAllowed = allowed != 0;
    for (const auto& [key, value] : v) { // Variablen der Logik: var.NAME=Wert
        double number = 0;
        if (key.starts_with("var.") && parseNumber(value, number)) d.variables.emplace_back(key.substr(4), number);
    }
    unsigned phase = 0, round = 1, health = kNexusHealth;
    if (parseNumber(v["phase"], phase) && phase <= (unsigned)DefensePhase::Lost) d.phase = (DefensePhase)phase;
    if (d.phase == DefensePhase::Attack) d.phase = DefensePhase::Prepare; // Angriff beginnt neu (siehe DefenseRecord)
    if (parseNumber(v["round"], round)) d.round = (int)std::clamp(round, 1u, 255u);
    if (parseNumber(v["nexusHealth"], health)) d.nexusHealth = (int)std::min<unsigned>(health, kNexusHealth);
    float x = 0, z = 0;
    if (parseNumber(v["nexusX"], x) && parseNumber(v["nexusZ"], z) && std::abs(x) < 2000 && std::abs(z) < 2000) {
        d.hasNexus = true;
        d.nexusX = x;
        d.nexusZ = z;
    }
    d.nexusMoved = v["nexusMoved"] == "1";
    // Betten: bed0, bed1, ... = Schlüssel,x,z,Blickrichtung
    for (int i = 0; i < kMaxBeds; ++i) {
        const std::string line = v[std::format("bed{}", i)];
        if (line.empty()) break;
        DefenseRecord::Bed bed;
        char key[40] = {};
        if (std::sscanf(line.c_str(), "%32[0-9a-f],%f,%f,%f", key, &bed.x, &bed.z, &bed.yaw) != 4) continue;
        bed.key = key;
        if (isValidPlayerKey(bed.key) && std::abs(bed.x) < 2000 && std::abs(bed.z) < 2000) d.beds.push_back(bed);
    }
    // Besiegte Wachen: guardsDefeated=3,17,21 (Objektnummern der Szene)
    std::istringstream guards(v["guardsDefeated"]);
    for (std::string word; std::getline(guards, word, ',');) {
        unsigned id = 0;
        if (parseNumber(word, id) && id != 0) d.guardsDefeated.push_back(id);
    }
    return d;
}

bool WorldStore::saveDefense(const DefenseRecord& d, std::string& error) const {
    std::string variables;
    for (const auto& [name, value] : d.variables) variables += std::format("var.{}={}\n", name, value);
    std::string guards; // besiegte Wachen der Karte (Zeile fehlt, solange alle stehen)
    for (uint32_t id : d.guardsDefeated) guards += std::format("{}{}", guards.empty() ? "guardsDefeated=" : ",", id);
    if (!guards.empty()) guards += "\n";
    return writeFileAtomic(info_.dir / "defense.txt",
                           std::format("# best3dgame Partie: Art der Phase (0 Aufbau, 1 Vorbereitung, 3 gewonnen, 4 verloren) "
                                       "und ihr Name im Projekt mit Dauer (-1 ohne Zeitlimit), Anzeige Runde/Runden, Leben "
                                       "und Lage des Nexus, Variablen der Logik (var.NAME)\n"
                                       "phase={}\nphaseName={}\nphaseSeconds={:.0f}\nround={}\nrounds={}\nnexusHealth={}\n"
                                       "nexusX={:.2f}\nnexusZ={:.2f}\nnexusMoved={}\nnexusAllowed={}\n{}{}{}",
                                       (int)d.phase, d.phaseName, d.phaseSeconds, d.round, d.rounds, d.nexusHealth,
                                       d.nexusX, d.nexusZ, d.nexusMoved ? 1 : 0, d.nexusAllowed > 0 ? 1 : 0, variables,
                                       guards, bedLines(d.beds)),
                           error);
}

bool WorldStore::hasClock() const {
    std::error_code ec;
    return fs::exists(info_.dir / "sky.txt", ec);
}

WorldClock WorldStore::loadClock() const {
    WorldClock clock;
    clock.setWorld(info_.settings); // Tages-/Nachtlänge und Wetterart der Welt
    KeyValues v;
    if (!readKeyValues(info_.dir / "sky.txt", v)) return clock;
    float time = clock.time, moon = clock.moonPhase;
    if (parseNumber(v["time"], time) && time >= 0 && time < clock.cycleSeconds()) clock.time = time;
    if (parseNumber(v["moon"], moon) && moon >= 0 && moon < 1) clock.moonPhase = moon;
    clock.stopped = v["stopped"] == "1";
    float clouds = -1;
    if (parseNumber(v["clouds"], clouds) && clouds >= 0 && clouds <= 1) clock.clouds = clouds;
    float cirrus = -1;
    if (parseNumber(v["cirrus"], cirrus) && cirrus >= 0 && cirrus <= 1) clock.cirrus = cirrus;
    float wind = -1;
    if (parseNumber(v["wind"], wind) && wind >= 0 && wind <= 1) clock.wind = wind;
    return clock;
}

bool WorldStore::saveClock(const WorldClock& clock, std::string& error) const {
    return writeFileAtomic(info_.dir / "sky.txt",
                           std::format("# best3dgame Himmel: Sekunden seit Sonnenaufgang (Durchlauf {:.0f} s), "
                                       "Mondphase (0 Neumond, 0.5 Vollmond), angehalten (Debug), feste Bewoelkung 0..1 "
                                       "(Debug, -1 = Wetter wechselt), feste Menge Schleierwolken 0..1 und Windstaerke 0..1 (ebenso)\n"
                                       "time={:.1f}\nmoon={:.3f}\nstopped={}\nclouds={:.2f}\ncirrus={:.2f}\nwind={:.2f}\n",
                                       clock.cycleSeconds(), clock.time, clock.moonPhase, clock.stopped ? 1 : 0,
                                       clock.clouds < 0 ? -1.0f : clock.clouds, clock.cirrus < 0 ? -1.0f : clock.cirrus,
                                       clock.wind < 0 ? -1.0f : clock.wind),
                           error);
}

std::vector<WorldInfo> WorldStore::list(const fs::path& worldsDir) {
    std::vector<WorldInfo> worlds;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(worldsDir, ec)) {
        KeyValues v;
        if (!entry.is_directory() || !readKeyValues(entry.path() / "world.txt", v)) continue;
        WorldInfo info;
        info.dir = entry.path();
        parseNumber(v["seed"], info.seed);
        info.settings = readSettings(v);
        info.created = v["created"];
        for (const auto& p : fs::directory_iterator(entry.path() / "players", ec)) {
            if (p.path().extension() != ".txt") continue;
            ++info.players;
            // "JJJJ-MM-TT hh:mm:ss" lässt sich als Text vergleichen
            KeyValues player;
            if (readKeyValues(p.path(), player) && player["lastSeen"] > info.lastPlayed)
                info.lastPlayed = player["lastSeen"];
        }
        worlds.push_back(std::move(info));
    }
    std::ranges::sort(worlds, {}, [](const WorldInfo& w) { return w.dir.filename(); });
    return worlds;
}
