// Reading files from the disk or out of the pack of a finished game (Files.h)
#include "core/Files.h"

#include <algorithm>
#include <cstring>
#include <unordered_map>
#include <unordered_set>

#include "core/Log.h"

namespace fs = std::filesystem;

namespace {
constexpr std::string_view kMagic = "B3DPACK1";
constexpr size_t kHeadBytes = 8 + 3 * 8; // magic, place, length and checksum of the table

std::string utf8Of(const fs::path& path) {
    const std::u8string s = path.lexically_normal().generic_u8string();
    return std::string(s.begin(), s.end());
}
fs::path pathOf(std::string_view utf8) { return fs::path(std::u8string(utf8.begin(), utf8.end())); }

// (a project made under Windows may write a name with other capitals than its file has)
std::string folded(std::string_view name) {
    std::string s(name);
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    return s;
}

void put(std::vector<uint8_t>& out, uint64_t value) {
    for (int i = 0; i < 8; ++i) out.push_back((uint8_t)(value >> (8 * i)));
}
uint64_t get(const uint8_t* in) {
    uint64_t value = 0;
    for (int i = 0; i < 8; ++i) value |= (uint64_t)in[i] << (8 * i);
    return value;
}

// Eight bytes at a time: every file is checked whenever it is read, which must not cost anything
uint64_t packHash(std::span<const uint8_t> bytes) {
    uint64_t hash = 0x9E3779B97F4A7C15ull ^ bytes.size();
    auto     mix = [&](uint64_t word) {
        hash = (hash ^ word) * 0xFF51AFD7ED558CCDull;
        hash ^= hash >> 32;
    };
    size_t i = 0;
    for (; i + 8 <= bytes.size(); i += 8) {
        uint64_t word;
        std::memcpy(&word, bytes.data() + i, 8); // (every system the game runs on is little-endian)
        mix(word);
    }
    uint64_t rest = 0;
    for (int shift = 0; i < bytes.size(); ++i, shift += 8) rest |= (uint64_t)bytes[i] << shift;
    mix(rest);
    return hash;
}

// Only names PackWriter gets from the export: UTF-8 (anything else has no path under Windows), below the pack, no "..".
// A pack may come from anywhere
bool validName(std::string_view name) {
    if (name.empty() || name.front() == '/' || name.back() == '/') return false;
    for (size_t i = 0; i < name.size();) {
        const auto c = (unsigned char)name[i];
        if (c < 0x20 || c == '\\' || c == ':') return false;
        const size_t more = c < 0x80 ? 0 : c >= 0xC2 && c < 0xE0 ? 1 : c >= 0xE0 && c < 0xF0 ? 2 : c >= 0xF0 && c < 0xF5 ? 3 : 4;
        if (more == 4 || i + more >= name.size()) return false;
        uint32_t code = more == 0 ? c : c & (0x3F >> more);
        for (size_t k = 1; k <= more; ++k) {
            if (((unsigned char)name[i + k] & 0xC0) != 0x80) return false;
            code = code << 6 | ((unsigned char)name[i + k] & 0x3F);
        }
        if ((more == 2 && code < 0x800) || (more == 3 && (code < 0x10000 || code > 0x10FFFF)) || (code >= 0xD800 && code < 0xE000)) return false;
        i += more + 1;
    }
    for (size_t from = 0; from <= name.size();) {
        const size_t to = std::min(name.find('/', from), name.size());
        if (const std::string_view part = name.substr(from, to - from); part.empty() || part == "." || part == "..") return false;
        from = to + 1;
    }
    return true;
}

struct PackedFile {
    std::string name;
    uint64_t    place = 0, size = 0, hash = 0;
};
struct Pack {
    fs::path                                file;
    std::string                             root; // `at` with a "/" at its end
    std::vector<PackedFile>                 files; // sorted by name
    std::unordered_map<std::string, size_t> byName, byFolded;
    std::unordered_set<std::string>         tops; // the folders at its top (folded)
    uint32_t                                content = 0;
};
std::optional<Pack> mounted; // (written before other threads start, only read afterwards)

// The path below the folder the pack stands for ("" = that folder itself); nothing: it lies elsewhere
std::optional<std::string> inPack(const fs::path& path) {
    if (!mounted) return std::nullopt;
    std::string name = utf8Of(path);
    while (name.ends_with('/')) name.pop_back();
    if (name.size() + 1 == mounted->root.size() && mounted->root.starts_with(name)) return "";
    if (!name.starts_with(mounted->root)) return std::nullopt;
    name.erase(0, mounted->root.size());
    return name;
}

// Is the top folder of this name one the pack holds? Beside them lie files of the disk (game.txt, plugins/, the worlds
// of a server)
bool packHolds(std::string_view name) { return mounted->tops.contains(folded(name.substr(0, name.find('/')))); }

const PackedFile* findPacked(const std::string& name) {
    if (const auto it = mounted->byName.find(name); it != mounted->byName.end()) return &mounted->files[it->second];
    if (const auto it = mounted->byFolded.find(folded(name)); it != mounted->byFolded.end()) return &mounted->files[it->second];
    return nullptr;
}

template <class Bytes> std::optional<Bytes> readPart(const fs::path& file, uint64_t place, uint64_t size) {
    std::ifstream in(file, std::ios::binary);
    Bytes         bytes((size_t)size, typename Bytes::value_type{});
    in.seekg((std::streamoff)place);
    if (!in.read((char*)bytes.data(), (std::streamsize)size)) return std::nullopt;
    return bytes;
}

template <class Bytes> std::optional<Bytes> read(const fs::path& path, size_t most) {
    if (const auto name = inPack(path); name && packHolds(*name)) {
        const PackedFile* file = findPacked(*name);
        if (!file) return std::nullopt;
        auto bytes = readPart<Bytes>(mounted->file, file->place, std::min<uint64_t>(file->size, most));
        if (!bytes || (bytes->size() == file->size && packHash({(const uint8_t*)bytes->data(), bytes->size()}) != file->hash)) {
            logInfo("ERROR: {} is damaged: \"{}\" cannot be read", utf8Of(mounted->file.filename()), file->name);
            return std::nullopt;
        }
        return bytes;
    }
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) return std::nullopt;
    const std::streamoff size = in.tellg();
    if (size < 0) return std::nullopt; // (a folder on Linux opens, but has no size)
    Bytes bytes((size_t)std::min<uint64_t>((uint64_t)size, most), typename Bytes::value_type{});
    in.seekg(0);
    in.read((char*)bytes.data(), (std::streamsize)bytes.size());
    bytes.resize((size_t)std::max<std::streamsize>(in.gcount(), 0)); // (it became shorter meanwhile)
    return bytes;
}
} // namespace

std::optional<std::vector<uint8_t>> readFileBytes(const fs::path& path, size_t most) { return read<std::vector<uint8_t>>(path, most); }
std::optional<std::string>          readFileText(const fs::path& path, size_t most) { return read<std::string>(path, most); }

bool fileExists(const fs::path& path) {
    if (const auto name = inPack(path); name && packHolds(*name)) return findPacked(*name) != nullptr;
    std::error_code ec;
    return fs::is_regular_file(path, ec);
}

bool folderExists(const fs::path& path) {
    if (const auto name = inPack(path); name && packHolds(*name)) return !listFolder(path).empty();
    std::error_code ec;
    return fs::is_directory(path, ec);
}

std::vector<FolderEntry> listFolder(const fs::path& dir, bool deep) {
    std::vector<FolderEntry> entries;
    if (const auto name = inPack(dir); name && packHolds(*name)) {
        const std::string prefix = folded(*name) + "/";
        std::string       last; // the folders of the file before (sorted by name: a folder is new only once)
        for (const PackedFile& file : mounted->files) {
            if (!folded(file.name.substr(0, prefix.size())).starts_with(prefix)) continue;
            const std::string rest = file.name.substr(prefix.size());
            for (size_t slash = rest.find('/'); slash != std::string::npos; slash = rest.find('/', slash + 1)) {
                const std::string folder = rest.substr(0, slash + 1);
                if (!last.starts_with(folder)) entries.push_back({dir / pathOf(rest.substr(0, slash)), true});
                if (!deep) break;
            }
            last = rest;
            if (deep || rest.find('/') == std::string::npos) entries.push_back({dir / pathOf(rest), false});
        }
    } else {
        std::error_code ec, none;
        if (deep) {
            for (fs::recursive_directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
                entries.push_back({it->path(), it->is_directory(none)});
        } else {
            for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
                entries.push_back({it->path(), it->is_directory(none)});
        }
    }
    std::ranges::sort(entries, {}, &FolderEntry::path);
    return entries;
}

bool mountPack(const fs::path& file, const fs::path& at) {
    mounted.reset();
    std::error_code ec;
    const uint64_t  length = fs::file_size(file, ec);
    const auto      head = readPart<std::vector<uint8_t>>(file, 0, kHeadBytes);
    if (ec || !head || std::memcmp(head->data(), kMagic.data(), kMagic.size()) != 0) return false;
    const uint64_t place = get(head->data() + 8), size = get(head->data() + 16), hash = get(head->data() + 24);
    if (place > length || size > length - place || size < 8) return false; // (cut off: the table stands at the end)
    const auto table = readPart<std::vector<uint8_t>>(file, place, size);
    if (!table || packHash(*table) != hash) return false;
    Pack   pack{.file = file, .root = utf8Of(at)};
    size_t pos = 8;
    for (uint64_t left = get(table->data()); left > 0; --left) {
        const auto room = [&](uint64_t bytes) { return bytes <= table->size() - pos; };
        if (!room(8)) return false;
        const uint64_t name = get(table->data() + pos);
        pos += 8;
        if (!room(name) || !room(name + 24)) return false;
        PackedFile entry{.name = std::string((const char*)table->data() + pos, (size_t)name)};
        pos += (size_t)name;
        entry.place = get(table->data() + pos), entry.size = get(table->data() + pos + 8), entry.hash = get(table->data() + pos + 16);
        pos += 24;
        if (entry.place > place || entry.size > place - entry.place || !validName(entry.name)) return false;
        pack.files.push_back(std::move(entry));
    }
    if (!pack.root.ends_with('/')) pack.root += '/';
    std::ranges::sort(pack.files, {}, &PackedFile::name);
    for (size_t i = 0; i < pack.files.size(); ++i) {
        pack.byName.emplace(pack.files[i].name, i);
        pack.byFolded.emplace(folded(pack.files[i].name), i);
        pack.tops.insert(folded(pack.files[i].name.substr(0, pack.files[i].name.find('/'))));
    }
    pack.content = std::max((uint32_t)(hash ^ hash >> 32), 1u);
    mounted = std::move(pack);
    return true;
}

void     unmountPack() { mounted.reset(); }
uint32_t mountedContent() { return mounted ? mounted->content : 0; }

PackWriter::PackWriter(const fs::path& file) : out_(file, std::ios::binary | std::ios::trunc) {
    const char empty[kHeadBytes] = {}; // (written at the end: a pack that was not finished is none)
    out_.write(empty, kHeadBytes);
    place_ = kHeadBytes;
}

void PackWriter::add(std::string name, std::span<const uint8_t> bytes) {
    out_.write((const char*)bytes.data(), (std::streamsize)bytes.size());
    entries_.push_back({std::move(name), place_, bytes.size(), packHash(bytes)});
    place_ += bytes.size();
}

bool PackWriter::finish() {
    std::vector<uint8_t> table, head(kMagic.begin(), kMagic.end());
    put(table, entries_.size());
    for (const Entry& entry : entries_) {
        put(table, entry.name.size());
        table.insert(table.end(), entry.name.begin(), entry.name.end());
        put(table, entry.place), put(table, entry.size), put(table, entry.hash);
    }
    put(head, place_), put(head, table.size()), put(head, packHash(table));
    out_.write((const char*)table.data(), (std::streamsize)table.size());
    out_.seekp(0);
    out_.write((const char*)head.data(), (std::streamsize)head.size());
    out_.close();
    return (bool)out_;
}
