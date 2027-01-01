#include "server/WorldStore.h"

#include <algorithm>
#include <array>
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
#include "core/Text.h"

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
// 2: tool slot (axe) as the 9th equipment slot, amounts as "id*amount"
constexpr int kPlayerFileVersion = 3; // 3: items by their names (bag, pouch) instead of numbers

using KeyValues = std::map<std::string, std::string>;

// "key=value" per line, # starts comments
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

// First write completely into a temporary file, then replace the old one in one step
bool writeFileAtomic(const fs::path& path, const std::string& content, std::string& error) {
    fs::path tmp = path;
    tmp += ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        out << content;
        out.flush();
        if (!out) {
            error = std::format("Cannot write {}", pathToUtf8(tmp));
            return false;
        }
    }
#ifdef _WIN32
    if (!MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        error = std::format("Cannot replace {} (error {})", pathToUtf8(path), GetLastError());
        return false;
    }
#else
    // First get it onto the disk, then replace in one step via rename()
    if (int fd = ::open(tmp.c_str(), O_RDONLY | O_CLOEXEC); fd >= 0) {
        fsync(fd);
        ::close(fd);
    }
    std::error_code ec;
    fs::rename(tmp, path, ec);
    if (ec) {
        error = std::format("Cannot replace {} ({})", pathToUtf8(path), ec.message());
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

// What world.txt has of the settings: whether it plays its project, and what was chosen for that
WorldSettings readSettings(KeyValues& v) {
    WorldSettings s;
    unsigned mode = 0;
    if (parseNumber(v["mode"], mode)) s.mode = (uint8_t)std::min(mode, 1u);
    // What was chosen for the settings of the project: "setting:NAME=NUMBER"
    for (const auto& [key, text] : v) {
        double number = 0;
        if (key.starts_with("setting:") && key.size() > 8 && parseNumber(text, number) && std::isfinite(number))
            s.match.push_back({key.substr(8), number});
    }
    // A world from when the engine itself had rounds, difficulty and preparation time (levels 0..3): the server makes
    // them the settings of the project that have the values of then (WorldSettings.h MatchSetting)
    const bool noneChosen = s.match.empty();
    for (const char* key : {"rounds", "difficulty", "prepare", "area"}) {
        unsigned level = 0;
        if (noneChosen && s.mode == 1 && parseNumber(v[key], level))
            s.match.push_back({std::string("old:") + key, (double)std::min(level, 3u)});
    }
    s.clamp();
    return s;
}

// Remove unknown items, move equipment in wrong slots into the bag, check amounts
int repairInventory(Inventory& inv) {
    int repaired = 0;
    for (int slot = 0; slot < kInventorySlotCount; ++slot) {
        if (inv.slots[(size_t)slot] != 0 && !findItem(inv.slots[(size_t)slot])) {
            inv.set(slot, 0);
            ++repaired;
        }
    }
    repaired += moveMaterialsToPouch(inv); // older save states: wood etc. still lay in the bag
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

} // namespace

// ---------------------------------------------------------------------------
// Helpers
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
        error = trKey("Please enter a name for the world.");
        return false;
    }
    if (name.size() > kMaxWorldNameBytes) {
        error = packText("The name of the world is too long (at most {} characters).", kMaxWorldNameBytes);
        return false;
    }
    // Forbidden in Windows file names (on Linux only / – but worlds should be copyable between both)
    constexpr std::string_view kForbidden = "\\/:*?\"<>|";
    for (char c : name) {
        if ((unsigned char)c < 0x20 || c == 0x7F || kForbidden.find(c) != std::string_view::npos) {
            error = trKey("The name of the world must not contain \\ / : * ? \" < > |.");
            return false;
        }
    }
    // Windows cuts off a dot and spaces at the end; ".name" is a hidden folder on Linux
    if (name.front() == ' ' || name.front() == '.' || name.back() == ' ' || name.back() == '.') {
        error = trKey("The name of the world must not begin or end with a dot or a space.");
        return false;
    }
    // Device names Windows does not allow as folders (also with an extension, e.g. "con.welt")
    std::string base(name.substr(0, name.find('.')));
    for (char& c : base) c = (char)std::toupper((unsigned char)c);
    static constexpr std::string_view kReserved[] = {"CON",  "PRN",  "AUX",  "NUL",  "COM1", "COM2", "COM3", "COM4",
                                                     "COM5", "COM6", "COM7", "COM8", "COM9", "LPT1", "LPT2", "LPT3",
                                                     "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9"};
    if (std::ranges::find(kReserved, base) != std::end(kReserved)) {
        error = packText("\"{}\" is a reserved name under Windows.", name);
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
// World
// ---------------------------------------------------------------------------
void WorldStore::close() {
#ifdef _WIN32
    if (lock_ != -1) CloseHandle((HANDLE)lock_); // deletes server.lock (FILE_FLAG_DELETE_ON_CLOSE)
#else
    if (lock_ != -1) {
        std::error_code ec;
        fs::remove(info_.dir / "server.lock", ec); // before releasing, while the lock still applies
        ::close((int)lock_);
    }
#endif
    lock_ = -1;
}

bool WorldStore::inUse(const fs::path& dir) {
    const fs::path lockPath = dir / "server.lock";
#ifdef _WIN32
    // (the server holds it open without sharing, and it disappears with the server)
    HANDLE lock = CreateFileW(lockPath.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (lock == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_SHARING_VIOLATION;
    CloseHandle(lock);
    return false;
#else
    const int lock = ::open(lockPath.c_str(), O_RDWR | O_CLOEXEC);
    if (lock < 0) return false;
    const bool used = flock(lock, LOCK_EX | LOCK_NB) != 0;
    ::close(lock);
    return used;
#endif
}

// Content of world.txt
static std::string worldFileText(const WorldInfo& info) {
    const WorldSettings& s = info.settings;
    std::string content = std::format(
        "# best3dgame world: its seed, whether it plays its project (mode 1; 0: a flat bare ground) and what was chosen for the "
        "settings of the project (setting:NAME=NUMBER)\n"
        "version={}\nseed={}\nmode={}\n",
        kWorldFileVersion, info.seed, s.mode);
    for (const MatchSetting& m : s.match)
        if (!m.name.starts_with("old:")) content += std::format("setting:{}={}\n", m.name, m.value);
    content += std::format("project={}\ncreated={}\n", info.project, info.created);
    if (info.copy) content += "copy=1\n";
    return content;
}

// Shortened so the number fits into kMaxWorldNameBytes, at a whole UTF-8 character
std::string WorldStore::freeName(const fs::path& worldsDir, const std::string& name) {
    const auto fit = [](std::string text, size_t bytes) {
        if (text.size() <= bytes) return text;
        size_t end = bytes;
        while (end > 0 && ((unsigned char)text[end] & 0xC0) == 0x80) --end; // not inside a character
        text.resize(end);
        while (!text.empty() && text.back() == ' ') text.pop_back();
        return text;
    };
    std::error_code ec;
    const auto free = [&](const std::string& candidate) { return !fs::exists(worldsDir / pathFromUtf8(candidate), ec); };
    const std::string base = fit(name, kMaxWorldNameBytes);
    if (free(base)) return base;
    for (int n = 2; n < 10000; ++n) {
        const std::string suffix = std::format(" {}", n);
        const std::string candidate = fit(base, kMaxWorldNameBytes - suffix.size()) + suffix;
        if (free(candidate)) return candidate;
    }
    return base;
}

bool WorldStore::isCopy(const fs::path& dir) {
    KeyValues values;
    return readKeyValues(dir / "world.txt", values) && values["copy"] == "1";
}

// world.txt comes last: without it the folder is no world yet
bool WorldStore::copyWorld(const fs::path& from, const fs::path& to, bool kept, std::string& error) {
    std::error_code ec;
    if (fs::exists(to, ec)) {
        error = packText("There is already a world in {}.", pathToUtf8(to));
        return false;
    }
    std::ifstream in(from / "world.txt", std::ios::binary);
    std::string   text, line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (!line.starts_with("copy=")) text += line + "\n";
    }
    if (kept) text += "copy=1\n";
    fs::create_directories(to, ec);
    for (fs::recursive_directory_iterator at(from, ec), end; !ec && at != end; at.increment(ec)) {
        const fs::path name = at->path().filename();
        const fs::path target = to / at->path().lexically_relative(from);
        if (at->is_directory(ec)) fs::create_directories(target, ec);
        else if (name != "server.lock" && name != "world.txt" && name.extension() != ".tmp") fs::copy_file(at->path(), target, ec);
        if (ec) break;
    }
    if (ec) error = packText("The world {} could not be copied: {}", pathToUtf8(from), ec.message());
    else if (writeFileAtomic(to / "world.txt", text, error)) return true;
    std::error_code ignored;
    fs::remove_all(to, ignored); // (made here, a moment ago)
    return false;
}

bool WorldStore::saveMatchSettings(std::vector<MatchSetting> match, std::string& error) {
    info_.settings.match = std::move(match);
    return writeFileAtomic(info_.dir / "world.txt", worldFileText(info_), error);
}

bool WorldStore::open(const fs::path& dir, uint32_t newSeed, const WorldSettings& newSettings, std::string& error,
                      const std::string& newProject) {
    std::error_code ec;
    info_ = {};
    info_.dir = fs::absolute(dir, ec).lexically_normal();
    if (info_.dir.filename().empty()) info_.dir = info_.dir.parent_path(); // "welten/meine/" -> "welten/meine"
    fs::create_directories(info_.dir / "players", ec);
    if (ec) {
        error = packText("Cannot create the world folder {}: {}", pathToUtf8(info_.dir), ec.message());
        return false;
    }

    // Only one server per world, otherwise they overwrite each other's save states
    const fs::path lockPath = info_.dir / "server.lock";
#ifdef _WIN32
    HANDLE lock = CreateFileW(lockPath.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (lock == INVALID_HANDLE_VALUE) {
        error = GetLastError() == ERROR_SHARING_VIOLATION
                    ? packText("The world {} is already used by another server.", pathToUtf8(info_.dir))
                    : packText("Cannot create {} (error {}).", pathToUtf8(lockPath), GetLastError());
        return false;
    }
    lock_ = (intptr_t)lock;
#else
    // flock: the lock disappears with the process, even after a crash
    int lock = ::open(lockPath.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (lock < 0) {
        error = packText("Cannot create {} ({}).", pathToUtf8(lockPath), std::generic_category().message(errno));
        return false;
    }
    if (flock(lock, LOCK_EX | LOCK_NB) != 0) {
        ::close(lock);
        error = packText("The world {} is already used by another server.", pathToUtf8(info_.dir));
        return false;
    }
    lock_ = lock;
#endif

    const fs::path worldFile = info_.dir / "world.txt";
    KeyValues values;
    if (readKeyValues(worldFile, values)) {
        if (!parseNumber(values["seed"], info_.seed)) {
            error = packText("{} is damaged: no valid seed.", pathToUtf8(worldFile));
            return false;
        }
        info_.created = values["created"];
        info_.copy = values["copy"] == "1";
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
        if (!writeFileAtomic(worldFile, worldFileText(info_), error)) return false;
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
    const bool hasInventory = v.contains("inventory") || v.contains("items");
    int version = 1;
    if (v.contains("version")) ok &= parseNumber(v["version"], version);
    r.name = v["name"];
    if (v.contains("race")) r.race = offeredRace(v["race"]); // (by its name: a race the project lost becomes its first)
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

    // Version 3: per slot "name" or "name*amount", separated by '|' (empty = a free slot), the pouch likewise. An
    // item the match no longer has is dropped
    std::vector<std::pair<ItemId, int>> overflow;
    int slot = 0;
    auto entries = [](const std::string& line) {
        std::vector<std::pair<std::string, int>> out;
        for (size_t at = 0; at <= line.size();) {
            const size_t bar = std::min(line.find('|', at), line.size());
            std::string name = line.substr(at, bar - at);
            int count = 1;
            if (const size_t star = name.rfind('*'); star != std::string::npos && parseNumber(std::string_view(name).substr(star + 1), count))
                name.resize(star);
            out.push_back({std::move(name), std::max(count, 1)});
            at = bar + 1;
        }
        return out;
    };
    const bool named = v.contains("items");
    if (named) {
        for (const auto& [name, count] : entries(v["items"])) {
            if (slot >= kInventorySlotCount) break;
            if (const ItemId id = ::items().named(name)) r.inventory.set(slot, id, count);
            ++slot;
        }
        if (v.contains("pouch") && !v["pouch"].empty()) {
            for (const auto& [name, count] : entries(v["pouch"])) {
                if (const ItemDef* def = findItem(::items().named(name)); def && def->pouch >= 0)
                    r.inventory.materials[(size_t)def->pouch] = (uint32_t)count;
                else if (def) addItem(r.inventory, def->id, count); // (no longer a resource: into the bag)
            }
        }
    }
    // Older: per slot "id" or "id*amount" – numbers of the standard items; version 1 had no tool slot yet (8
    // equipment slots)
    std::istringstream items(named ? std::string() : v["inventory"]);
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
        else if (id != 0) overflow.push_back({id, count}); // the bag used to be larger
    }
    // (older: "materials" - the pouch as amounts of wood, stone, iron ore, gold; gone like those items, see below)
    if (!named) {
        // The numbers name the items of the free play that was once built into the engine: there are none of them
        // any more, the player starts with an empty bag
        if (std::ranges::any_of(r.inventory.slots, [](ItemId id) { return id != 0; }) || !overflow.empty())
            logInfo("{}: the items of an older save state are gone (they were those of the former free play).", r.name);
        r.inventory = Inventory{};
        overflow.clear();
    }
    for (auto [id, count] : overflow) {
        auto free = std::find(r.inventory.slots.begin() + kFirstBagSlot, r.inventory.slots.end(), (ItemId)0);
        if (free != r.inventory.slots.end()) r.inventory.set((int)(free - r.inventory.slots.begin()), id, count);
    }

    if (!ok || !hasInventory) {
        // Do not overwrite but put aside: maybe something can still be rescued by hand
        fs::path broken = path;
        broken += ".defekt";
        std::error_code ec;
        fs::rename(path, broken, ec);
        logInfo("WARNING: save state {} is broken and was moved to {}. The player starts over.",
                pathToUtf8(path), pathToUtf8(broken.filename()));
        return std::nullopt;
    }
    if (int moved = moveMaterialsToPouch(r.inventory); moved > 0)
        logInfo("{}: resources from {} bag slots moved into the resource pouch.", r.name, moved);
    if (int repaired = repairInventory(r.inventory); repaired > 0)
        logInfo("WARNING: {} unknown or misplaced items corrected in the save state of {}.", repaired,
                r.name);
    return r;
}

bool WorldStore::savePlayer(const std::string& key, const PlayerRecord& r, std::string& error) {
    if (!isValidPlayerKey(key)) {
        error = "Invalid player key";
        return false;
    }
    // Items by their names: the numbers are places among the item templates of the project and change with them
    auto plain = [](std::string name) {
        std::replace(name.begin(), name.end(), '|', '/');
        std::replace(name.begin(), name.end(), '*', 'x');
        return name;
    };
    std::string items;
    for (int slot = 0; slot < kInventorySlotCount; ++slot) {
        if (slot) items += '|';
        const ItemDef* def = findItem(r.inventory.slots[(size_t)slot]);
        if (!def) continue;
        items += plain(def->name);
        if (r.inventory.count(slot) > 1) items += std::format("*{}", r.inventory.count(slot));
    }

    // Numbers in the shortest exact format ({}), so exactly the same value comes out when loading
    std::string content = std::format("# best3dgame save state\nversion={}\nname={}\nrace={}\n", kPlayerFileVersion,
                                      r.name, raceDef(r.race).name);
    if (r.faction && !factionDef(*r.faction).name.empty()) content += std::format("faction={}\n", factionDef(*r.faction).name);
    if (r.hasPosition)
        content += std::format("position={} {} {}\nyaw={}\n", r.feet.x, r.feet.y, r.feet.z, r.yaw);
    std::string materials;
    for (int m = 0; m < kPouchSlots; ++m)
        if (const ItemDef* def = findItem(::items().pouch[(size_t)m]); def && r.inventory.materials[(size_t)m] > 0)
            materials += std::format("{}{}*{}", materials.empty() ? "" : "|", plain(def->name), r.inventory.materials[(size_t)m]);
    content += std::format("pouch={}\n", materials);
    content += std::format("items={}\nplaySeconds={:.0f}\nfirstSeen={}\nlastSeen={}\n", items, r.playSeconds,
                           r.firstSeen, r.lastSeen);
    return writeFileAtomic(playerPath(key), content, error);
}

std::vector<Felling::FelledTree> WorldStore::loadFelled(size_t treeCount) const {
    std::vector<Felling::FelledTree> felled;
    KeyValues v;
    const fs::path path = info_.dir / "plants.txt";
    if (!readKeyValues(path, v)) return felled;
    size_t count = 0;
    if (!parseNumber(v["trees"], count) || count != treeCount) {
        logInfo("WARNING: {} does not fit this world ({} instead of {} trees) and is ignored.", pathToUtf8(path),
                count, treeCount);
        return felled;
    }
    std::istringstream in(v["felled"]); // "tree:seconds" until regrowth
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
    if (!parseNumber(v["nodes"], count) || count != nodeCount) return taken; // another world or other rules: everything is there
    std::istringstream in(v["taken"]); // "spot:seconds" until regrowth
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
                           std::format("# best3dgame gathering spots: taken ones (spot:seconds until regrowth)\n"
                                       "nodes={}\ntaken={}\n",
                                       nodeCount, list),
                           error);
}

// ground.txt: "size WIDTH HEIGHT DENSITY" (pixels of the map, the check), "rows HEIGHT" if the rules have given the ground
// another height (PixelGround::setHeight; all that follows counts in that one), per picture "print X Y WIDTH HEIGHT FRAME" and "ink RUN ..."
// after it (PixelGround::inkRuns), then per chunk with a hole or a crack "chunk INDEX REVISION ROW ..." - its 64 rows of
// carved pixels as hexadecimal numbers (bit c: column c of the chunk; ROW*N: N rows that are the same) - and, if it has
// cracked pixels, "cracks INDEX ROW ..." after it.
// Its loose pieces (world/GroundPieces.h): "piece NUMBER RIGHT DOWN" (how far it has moved), after it its layers "rock DX DY MASK"
// (GroundMask::pack as hexadecimal numbers), "crack MASK", its pictures "pieceprint X Y WIDTH HEIGHT FRAME ORDER" and "pieceink RUN ...";
// "look DX DY MASK": a layer of a piece that is ground again. "skins INDEX REVISION BYTES": the skins of a chunk and the wall behind it
// (PixelGround::packSkins as hexadecimal numbers)
namespace {
void addBytes(std::string& out, const std::vector<uint8_t>& bytes) {
    out += ' ';
    for (const uint8_t b : bytes) out += "0123456789abcdef"[b >> 4], out += "0123456789abcdef"[b & 15];
    out += '\n';
}

void addMask(std::string& out, const GroundMask& mask) {
    std::vector<uint8_t> bytes;
    mask.pack(bytes);
    addBytes(out, bytes);
}

bool readBytes(std::istream& in, std::vector<uint8_t>& bytes) {
    std::string word;
    if (!(in >> word) || word.size() % 2) return false;
    bytes.resize(word.size() / 2);
    for (size_t i = 0; i < bytes.size(); ++i) {
        const auto [end, wrong] = std::from_chars(word.data() + 2 * i, word.data() + 2 * i + 2, bytes[i], 16);
        if (wrong != std::errc{} || end != word.data() + 2 * i + 2) return false;
    }
    return true;
}

std::shared_ptr<const GroundMask> readMask(std::istream& in) { // null: that is none
    std::vector<uint8_t> bytes;
    GroundMask mask;
    return readBytes(in, bytes) && GroundMask::unpack(bytes, mask) ? std::make_shared<const GroundMask>(std::move(mask)) : nullptr;
}

bool readRows(std::istream& in, std::vector<uint64_t>& rows) {
    size_t at = 0;
    for (std::string word; at < rows.size() && in >> word;) {
        const size_t star = std::min(word.find('*'), word.size());
        uint64_t row = 0;
        size_t   count = 1;
        const auto [end, wrong] = std::from_chars(word.data(), word.data() + star, row, 16);
        if (wrong != std::errc{} || end != word.data() + star) return false;
        if (star < word.size() && !parseNumber(std::string_view(word).substr(star + 1), count)) return false;
        if (count == 0 || count > rows.size() - at) return false;
        std::fill_n(rows.begin() + (std::ptrdiff_t)at, count, row);
        at += count;
    }
    return at == rows.size();
}

void addRows(std::string& out, std::span<const uint64_t> rows) {
    for (size_t at = 0; at < rows.size();) {
        size_t count = 1;
        while (at + count < rows.size() && rows[at + count] == rows[at]) ++count;
        out += count > 1 ? std::format(" {:x}*{}", rows[at], count) : std::format(" {:x}", rows[at]);
        at += count;
    }
}

int readGround(std::istream& in, PixelGround& ground) {
    int set = 0;
    PixelGround old;
    PixelGround* target = nullptr;
    bool refine = false;
    std::vector<GroundStamp> prints;
    std::vector<std::vector<uint32_t>> inks; // (of each print)
    std::vector<GroundPiece> pieces;
    std::vector<GroundLayer> layers;
    for (std::string line; std::getline(in, line);) {
        std::istringstream ls(line);
        std::string key;
        ls >> key;
        if (key == "size") {
            int w = 0, h = 0;
            ls >> w >> h;
            int density = PixelGround::kPixelsPerMeter;
            ls >> density; // legacy saves used 8 pixels per metre
            if (w == ground.width() && h == ground.mapHeight() && density == ground.pixelsPerMeter()) {
                target = &ground;
            } else if (w > 0 && h > 0 && w <= ground.width() && h <= ground.height() && density == ground.pixelsPerMeter()) {
                old.resize(w, h);
                target = &old;
            } else if (w > 0 && h > 0 && 2LL * w <= ground.width() && 2LL * h <= ground.height() && density == 8 && ground.pixelsPerMeter() == 16) {
                old.resize(w, h);
                target = &old;
                refine = true;
            } else return 0;
        } else if (key == "rows" && target == &ground) {
            int rows = 0;
            if (ls >> rows && rows > 0 && rows <= PixelGround::kMaxHeight) ground.setHeight(rows);
        } else if (key == "print" && target && prints.size() < kGroundStamps) {
            GroundStamp p;
            unsigned frame;
            if (ls >> p.x >> p.y >> p.width >> p.height >> frame && frame <= 255) {
                p.frame = (uint8_t)frame;
                if (p.x >= target->width() || p.y >= target->height()) continue;
                const int scale = refine ? 2 : 1;
                p.x *= scale;
                p.y = (int16_t)(ground.height() - (target->height() - p.y) * scale);
                p.width *= scale;
                p.height *= scale;
                if (ground.validPrint(p)) prints.push_back(p), inks.emplace_back();
            }
        } else if (key == "piece" && target == &ground) {
            GroundPiece p{.number = PixelGround::newPieceNumber()};
            if (ls >> p.slot >> p.right >> p.down && std::abs(p.right) < 1 << 24 && std::abs(p.down) < 1 << 24) pieces.push_back(std::move(p));
        } else if ((key == "rock" && !pieces.empty()) || (key == "look" && target == &ground)) {
            GroundLayer l{.number = PixelGround::newPieceNumber()};
            if (ls >> l.dx >> l.dy && std::abs(l.dx) <= 1 << 16 && std::abs(l.dy) <= 1 << 16 && (l.mask = readMask(ls)))
                (key == "rock" ? pieces.back().layers : layers).push_back(std::move(l));
        } else if (key == "crack" && !pieces.empty()) {
            pieces.back().cracks = readMask(ls);
        } else if (key == "pieceprint" && !pieces.empty() && pieces.back().prints.size() < kGroundStamps) {
            GroundPiece::Print print;
            unsigned           frame = 0;
            GroundStamp&       s = print.stamp;
            if (ls >> s.x >> s.y >> s.width >> s.height >> frame >> print.order && frame <= 255 && print.order >= 0) {
                s.frame = (uint8_t)frame;
                if (ground.validPrint(s)) pieces.back().prints.push_back(std::move(print));
            }
        } else if (key == "pieceink" && !pieces.empty() && !pieces.back().prints.empty()) {
            std::vector<uint32_t> runs;
            for (uint32_t run; ls >> run;) runs.push_back(run);
            pieces.back().prints.back().ink = ground.inkFrom(pieces.back().prints.back().stamp, runs);
        } else if (key == "ink" && target == &ground && !inks.empty()) {
            for (uint32_t run; ls >> run;) inks.back().push_back(run);
        } else if (key == "chunk" && target) {
            int index = -1;
            uint32_t revision = 0;
            ls >> index >> revision;
            std::vector<uint64_t> rows(PixelGround::kChunk, 0);
            if (!ls.fail() && readRows(ls, rows) && index >= 0 && index < target->chunkCount()) {
                target->setChunk(index, rows, {}, revision);
                ++set;
            }
        } else if (key == "skins" && target == &ground) {
            int index = -1;
            uint32_t revision = 0;
            std::vector<uint8_t> bytes;
            if (ls >> index >> revision && readBytes(ls, bytes)) ground.setSkins(index, bytes, revision);
        } else if (key == "cracks" && target) { // (after the line "chunk" of the same chunk)
            int index = -1;
            ls >> index;
            std::vector<uint64_t> rows(PixelGround::kChunk, 0);
            if (!ls.fail() && readRows(ls, rows) && index >= 0 && index < target->chunkCount()) {
                const std::span<const uint64_t> bits = target->chunkBits(index);
                target->setChunk(index, std::vector<uint64_t>(bits.begin(), bits.end()), rows, target->revision(index));
            }
        }
    }
    // Keep the bottom left corner fixed. New rows above the old scene need
    // not be a multiple of the chunk height, so remap each scanline.
    if (target == &old) {
        set = 0;
        constexpr int side = PixelGround::kChunk;
        const int scale = refine ? 2 : 1;
        const int offset = ground.height() - old.height() * scale;
        for (int i = 0; i < ground.chunkCount(); ++i) {
            const int cx = i % ground.chunkCols(), cy = i / ground.chunkCols();
            if (cx * side >= old.width() * scale) continue;
            uint32_t revision = 0;
            std::array<uint64_t, side> mask{}, cracks{};
            for (int y = 0; y < side; ++y) {
                const int row = cy * side + y;
                if (row < offset || row >= ground.height()) continue;
                const int oy = (row - offset) / scale;
                const int source = oy / side * old.chunkCols() + cx / scale;
                if (!old.revision(source)) continue;
                revision = std::max(revision, old.revision(source));
                auto line = [&](std::span<const uint64_t> rows) {
                    const uint64_t bits = rows[(size_t)(oy % side)];
                    if (!refine) return bits;
                    const int start = (cx % 2) * (side / 2);
                    uint64_t expanded = 0;
                    for (int x = 0; x < side / 2; ++x)
                        if ((bits >> (start + x)) & 1) expanded |= uint64_t{3} << (2 * x);
                    return expanded;
                };
                mask[y] = line(old.chunkBits(source));
                cracks[y] = line(old.chunkCracks(source));
                // Old subtractive holes outside a refined outline must not add ground.
                if (refine && ground.fillMaterial && mask[y])
                    for (int x = 0; x < side; ++x)
                        if (!ground.material(cx * side + x, row)) mask[y] &= ~(uint64_t{1} << x);
            }
            if (!revision) continue;
            ground.setChunk(i, mask, cracks, revision);
            ++set;
        }
    }
    if (target) {
        ground.setPrints(prints);
        for (size_t i = 0; i < inks.size(); ++i) ground.setInkRuns(i, inks[i]);
        if (!pieces.empty() || !layers.empty()) ground.setPieces(std::move(pieces), std::move(layers), ground.pieceState() + 1);
    }
    return set;
}

std::string groundText(const PixelGround& ground) {
    std::string out = std::format("size {} {} {}\n", ground.width(), ground.mapHeight(), ground.pixelsPerMeter());
    if (ground.height() != ground.mapHeight()) out += std::format("rows {}\n", ground.height());
    for (size_t i = 0; i < ground.prints().size(); ++i) {
        const GroundStamp& p = ground.prints()[i];
        out += std::format("print {} {} {} {} {}\n", p.x, p.y, p.width, p.height, p.frame);
        if (const std::vector<uint32_t> runs = ground.inkRuns(i); !runs.empty()) {
            out += "ink";
            for (uint32_t run : runs) out += std::format(" {}", run);
            out += "\n";
        }
    }
    for (int c = 0; c < ground.chunkCount(); ++c) {
        const std::span<const uint64_t> rows = ground.chunkBits(c), cracks = ground.chunkCracks(c);
        auto none = [](std::span<const uint64_t> w) { return std::all_of(w.begin(), w.end(), [](uint64_t r) { return r == 0; }); };
        if (none(rows) && none(cracks)) continue;
        out += std::format("chunk {} {}", c, ground.revision(c));
        addRows(out, rows);
        out += "\n";
        if (none(cracks)) continue;
        out += std::format("cracks {}", c);
        addRows(out, cracks);
        out += "\n";
    }
    for (int c = 0; c < ground.chunkCount(); ++c)
        if (ground.skinChunk(c)) out += std::format("skins {} {}", c, ground.revision(ground.chunkCount() + c)), addBytes(out, ground.packSkins(c));
    for (const GroundPiece& p : ground.pieces()) {
        out += std::format("piece {} {} {}\n", p.slot, p.right, p.down);
        for (const GroundLayer& l : p.layers) out += std::format("rock {} {}", l.dx, l.dy), addMask(out, *l.mask);
        if (p.cracks) out += "crack", addMask(out, *p.cracks);
        for (const GroundPiece::Print& print : p.prints) {
            const GroundStamp& s = print.stamp;
            out += std::format("pieceprint {} {} {} {} {} {}\n", s.x, s.y, s.width, s.height, s.frame, print.order);
            if (const std::vector<uint32_t> runs = ground.inkRuns(s, print.ink); !runs.empty()) {
                out += "pieceink";
                for (uint32_t run : runs) out += std::format(" {}", run);
                out += "\n";
            }
        }
    }
    for (const GroundLayer& l : ground.layers()) out += std::format("look {} {}", l.dx, l.dy), addMask(out, *l.mask);
    return out;
}

uint64_t textSum(std::string_view text) { // FNV-1a
    uint64_t h = 0xCBF29CE484222325u;
    for (char c : text) h = (h ^ (uint8_t)c) * 0x100000001B3u;
    return h;
}
} // namespace

int WorldStore::loadGround(PixelGround& ground, const char* file) const {
    std::ifstream in(info_.dir / file);
    return in ? readGround(in, ground) : 0;
}

bool WorldStore::saveGround(const PixelGround& ground, std::string& error, const char* file) const {
    return writeFileAtomic(info_.dir / file, "# best3dgame ground of pixels: what was dug away (chunk index revision, 64 rows "
                                             "of bits in hex)\n" + groundText(ground), error);
}

bool WorldStore::saveFelled(const std::vector<Felling::FelledTree>& felled, size_t treeCount, std::string& error) const {
    std::string list;
    for (const Felling::FelledTree& f : felled) list += std::format("{}{}:{:.0f}", list.empty() ? "" : " ", f.tree, f.regrowIn);
    return writeFileAtomic(info_.dir / "plants.txt",
                           std::format("# best3dgame felled plants (plant:seconds until regrowth)\n"
                                       "trees={}\nfelled={}\n",
                                       treeCount, list),
                           error);
}

namespace {
// Files named after a project: only characters that work as a file name everywhere
std::string keptName(const std::string& project) {
    std::string name;
    for (char c : project) name += (unsigned char)c < 0x20 || std::string_view("<>:\"/\\|?*.").find(c) != std::string_view::npos ? '_' : c;
    return name;
}
fs::path keptPath(const std::string& project) { return userDataDir() / "kept" / pathFromUtf8(keptName(project) + ".txt"); }
fs::path rememberedPath(const std::string& project) { return userDataDir() / "kept" / pathFromUtf8(keptName(project)) / "screen.txt"; }
fs::path keptGroundPath(const std::string& project, int place) { // (no other project has a folder of this name: no dots in it)
    return userDataDir() / "kept" / pathFromUtf8(keptName(project)) / std::format("ground{}.txt", place);
}
WorldStore::KeptValues variablesOf(const KeyValues& file) {
    WorldStore::KeptValues out;
    double number = 0;
    for (const auto& [key, value] : file) // variables of the logic: var.NAME=value
        if (key.starts_with("var.") && parseNumber(value, number)) out.emplace_back(key.substr(4), number);
    return out;
}
} // namespace

static WorldStore::KeptValues loadValues(const std::string& project, const fs::path& path) {
    KeyValues v;
    if (project.empty() || !readKeyValues(path, v)) return {};
    return variablesOf(v);
}

static bool saveValues(const fs::path& path, const char* about, const WorldStore::KeptValues& values, std::string& error) {
    std::string text = std::format("# {} (var.NAME or var.NAME[ENTRY]=number)\n", about);
    for (const auto& [name, value] : values) text += std::format("var.{}={}\n", name, value);
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    return writeFileAtomic(path, text, error);
}

WorldStore::KeptValues WorldStore::loadKept(const std::string& project) { return loadValues(project, keptPath(project)); }
bool WorldStore::saveKept(const std::string& project, const KeptValues& values, std::string& error) {
    return saveValues(keptPath(project), "What the rules of the project keep for new worlds", values, error);
}

WorldStore::KeptValues WorldStore::loadRemembered(const std::string& project, bool* unreadable) {
    KeptValues      values = loadValues(project, rememberedPath(project));
    std::error_code ec;
    if (unreadable) *unreadable = values.empty() && fs::file_size(rememberedPath(project), ec) > 0 && !ec && !std::ifstream(rememberedPath(project));
    return values;
}
bool WorldStore::saveRemembered(const std::string& project, const KeptValues& values, std::string& error) {
    return saveValues(rememberedPath(project), "What the screen of the project remembers on this computer", values, error);
}

// groundN.txt: "map NUMBER" (PixelGround::mapNumber), the lines of ground.txt, "end SUM" - the checksum of all before it
bool WorldStore::saveKeptGround(const std::string& project, int place, const PixelGround& ground, std::string& error) {
    const fs::path path = keptGroundPath(project, place);
    std::string text = std::format("# best3dgame: a ground of pixels the rules of a project keep\nmap {:x}\n", ground.mapNumber()) + groundText(ground);
    text += std::format("end {:x}\n", textSum(text));
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    return writeFileAtomic(path, text, error);
}

std::string WorldStore::loadKeptGround(const std::string& project, int place, PixelGround& ground) {
    constexpr uintmax_t kMaxBytes = 16u << 20; // (the largest ground there is, every row another one: about 6 MB)
    const fs::path path = keptGroundPath(project, place);
    std::error_code ec;
    const uintmax_t bytes = fs::file_size(path, ec);
    if (ec) return "nothing is kept there";
    if (bytes > kMaxBytes) return "the file is no kept ground";
    std::ifstream in(path, std::ios::binary);
    std::string text((size_t)bytes, '\0');
    if (!in.read(text.data(), (std::streamsize)bytes)) return "the file cannot be read";
    const size_t end = text.rfind("\nend ");
    uint64_t sum = 0, map = 0;
    std::istringstream last(end == std::string::npos ? std::string() : text.substr(end + 5));
    if (!(last >> std::hex >> sum) || sum != textSum(std::string_view(text).substr(0, end + 1))) return "the file is damaged";
    std::istringstream lines(text.substr(0, end + 1));
    std::string        line, key;
    std::getline(lines, line); // (what the file is, for whoever opens it)
    std::getline(lines, line);
    std::istringstream head(line);
    if (!(head >> key >> std::hex >> map) || key != "map") return "the file is damaged";
    if (map != ground.mapNumber()) return "it was kept on another map";
    readGround(lines, ground);
    return {};
}

void WorldStore::removeKeptGround(const std::string& project, int place) {
    std::error_code ec;
    fs::remove(keptGroundPath(project, place), ec);
}

WorldStore::KeptValues WorldStore::savedVariables(const fs::path& worldDir) {
    KeyValues v;
    return readKeyValues(worldDir / "match.txt", v) ? variablesOf(v) : KeptValues{};
}

fs::file_time_type WorldStore::savedAt(const fs::path& worldDir) {
    std::error_code ec;
    const fs::file_time_type at = fs::last_write_time(worldDir / "match.txt", ec);
    return ec ? fs::file_time_type{} : at;
}

bool WorldStore::loadMoment(int place, SavedMoment& moment) const {
    KeyValues v;
    if (!readKeyValues(info_.dir / std::format("moment{}.txt", place), v)) return false;
    parseNumber(v["random"], moment.random);
    moment.variables = variablesOf(v);
    loadGround(moment.ground, std::format("moment{}-ground.txt", place).c_str());
    return true;
}

bool WorldStore::saveMoment(int place, const SavedMoment& moment, std::string& error) const {
    std::string text = std::format("# best3dgame: a moment of the match its rules have kept\nrandom={}\n", moment.random);
    for (const auto& [name, value] : moment.variables) text += std::format("var.{}={}\n", name, value);
    // (the ground first: a moment without its file has none)
    return (moment.ground.empty() || saveGround(moment.ground, error, std::format("moment{}-ground.txt", place).c_str())) &&
           writeFileAtomic(info_.dir / std::format("moment{}.txt", place), text, error);
}

void WorldStore::removeMoment(int place) const {
    std::error_code ec;
    fs::remove(info_.dir / std::format("moment{}.txt", place), ec);
    fs::remove(info_.dir / std::format("moment{}-ground.txt", place), ec);
}

MatchRecord WorldStore::loadMatch() const {
    MatchRecord d;
    KeyValues v;
    if (!readKeyValues(info_.dir / "match.txt", v)) return d;
    d.exists = true;
    d.phaseName = v["phaseName"];
    float seconds = 0;
    if (parseNumber(v["phaseSeconds"], seconds) && seconds < 100000.0f) d.phaseSeconds = seconds;
    d.variables = variablesOf(v);
    unsigned phase = 0;
    if (parseNumber(v["phase"], phase) && phase <= (unsigned)PhaseKind::Lost) d.phase = (PhaseKind)phase;
    if (d.phase == PhaseKind::Attack) d.phase = PhaseKind::Prepare; // the attack starts anew (see MatchRecord)
    float x = 0, z = 0;
    if (parseNumber(v["startX"], x) && parseNumber(v["startZ"], z) && std::abs(x) < 2000 && std::abs(z) < 2000) {
        d.hasStart = true;
        d.startX = x;
        d.startZ = z;
    }
    // Structures: structure0, structure1, ... = x,y,z,direction,health,object|template|name|owner|built (the last
    // two are missing in older files)
    for (int i = 0; i < kMaxStructures; ++i) {
        const std::string line = v[std::format("structure{}", i)];
        if (line.empty()) break;
        MatchRecord::Structure s;
        std::vector<std::string> parts;
        for (size_t at = 0; at <= line.size();) {
            const size_t bar = std::min(line.find('|', at), line.size());
            parts.push_back(line.substr(at, bar - at));
            at = bar + 1;
        }
        if (parts.size() < 3 ||
            std::sscanf(parts[0].c_str(), "%f,%f,%f,%f,%d,%u", &s.x, &s.y, &s.z, &s.yaw, &s.health, &s.entity) != 6)
            continue;
        s.templateName = parts[1];
        s.name = parts[2];
        if (parts.size() > 3 && isValidPlayerKey(parts[3])) s.owner = parts[3];
        s.built = parts.size() > 4 && parts[4] == "1";
        if (std::abs(s.x) < 2000 && std::abs(s.z) < 2000 && std::isfinite(s.y)) d.structures.push_back(std::move(s));
    }
    // Defeated guards: guardsDefeated=3,17,21 (object numbers of the scene)
    std::istringstream guards(v["guardsDefeated"]);
    for (std::string word; std::getline(guards, word, ',');) {
        unsigned id = 0;
        if (parseNumber(word, id) && id != 0) d.guardsDefeated.push_back(id);
    }
    return d;
}

bool WorldStore::saveMatch(const MatchRecord& d, std::string& error) const {
    std::string variables;
    for (const auto& [name, value] : d.variables) variables += std::format("var.{}={}\n", name, value);
    std::string guards; // defeated guards of the map (line missing while all stand)
    for (uint32_t id : d.guardsDefeated) guards += std::format("{}{}", guards.empty() ? "guardsDefeated=" : ",", id);
    if (!guards.empty()) guards += "\n";
    // Structures as lines "structureN=x,y,z,direction,health,object|template|name|owner|built" ('|' cannot be part of
    // a name here)
    auto plain = [](std::string text) {
        std::replace(text.begin(), text.end(), '|', '/');
        std::erase_if(text, [](char c) { return c == '\n' || c == '\r'; });
        return text;
    };
    std::string structures;
    for (size_t i = 0; i < d.structures.size() && i < (size_t)kMaxStructures; ++i) {
        const MatchRecord::Structure& s = d.structures[i];
        structures += std::format("structure{}={:.2f},{:.2f},{:.2f},{:.3f},{},{}|{}|{}|{}|{}\n", i, s.x, s.y, s.z, s.yaw,
                                  s.health, s.entity, plain(s.templateName), plain(s.name), s.owner, s.built ? 1 : 0);
    }
    return writeFileAtomic(info_.dir / "match.txt",
                           std::format("# best3dgame match: kind of the phase (0 setup, 1 prepare, 3 won, 4 lost) "
                                       "and its name in the project with duration (-1 without time limit), the "
                                       "start place, variables of the logic (var.NAME), the structures "
                                       "(x,y,z,direction,health,object of the map|template|name|player key of the "
                                       "owner|1 = built by a player)\n"
                                       "phase={}\nphaseName={}\nphaseSeconds={:.0f}\nstartX={:.2f}\nstartZ={:.2f}\n"
                                       "{}{}{}",
                                       (int)d.phase, d.phaseName, d.phaseSeconds, d.startX, d.startZ, variables,
                                       structures, guards),
                           error);
}

bool WorldStore::hasClock() const {
    std::error_code ec;
    return fs::exists(info_.dir / "sky.txt", ec);
}

WorldClock WorldStore::loadClock(const WorldSettings& world) const {
    WorldClock clock;
    clock.setWorld(world);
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
    float rain = -1, mist = -1;
    if (parseNumber(v["rain"], rain) && rain >= 0 && rain <= 1) clock.rain = rain;
    if (parseNumber(v["mist"], mist) && mist >= 0 && mist <= 1) clock.mist = mist;
    return clock;
}

bool WorldStore::saveClock(const WorldClock& clock, std::string& error) const {
    return writeFileAtomic(info_.dir / "sky.txt",
                           std::format("# best3dgame sky: seconds since sunrise (one cycle {:.0f} s), moon phase "
                                       "(0 new moon, 0.5 full moon), stopped (debug), fixed cloud cover 0..1 "
                                       "(debug, -1 = weather changes), fixed amount of cirrus 0..1, wind strength, rain and mist 0..1 (likewise)\n"
                                       "time={:.1f}\nmoon={:.3f}\nstopped={}\nclouds={:.2f}\ncirrus={:.2f}\nwind={:.2f}\n"
                                       "rain={:.2f}\nmist={:.2f}\n",
                                       clock.cycleSeconds(), clock.time, clock.moonPhase, clock.stopped ? 1 : 0,
                                       clock.clouds < 0 ? -1.0f : clock.clouds, clock.cirrus < 0 ? -1.0f : clock.cirrus,
                                       clock.wind < 0 ? -1.0f : clock.wind, clock.rain < 0 ? -1.0f : clock.rain,
                                       clock.mist < 0 ? -1.0f : clock.mist),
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
        info.copy = v["copy"] == "1";
        if (!v["project"].empty()) info.project = v["project"];
        info.projectNamed = !v["project"].empty();
        for (const auto& p : fs::directory_iterator(entry.path() / "players", ec)) {
            if (p.path().extension() != ".txt") continue;
            ++info.players;
            // "YYYY-MM-DD hh:mm:ss" can be compared as text
            KeyValues player;
            if (readKeyValues(p.path(), player) && player["lastSeen"] > info.lastPlayed)
                info.lastPlayed = player["lastSeen"];
        }
        worlds.push_back(std::move(info));
    }
    std::ranges::sort(worlds, {}, [](const WorldInfo& w) { return w.dir.filename(); });
    return worlds;
}
