#include "net/Content.h"

#include <cstring>

namespace {
constexpr char kMagic[] = "B3DCONTENT7"; // identifier and version of the block (7: the landscape)

void putU32(std::vector<uint8_t>& out, uint32_t v) {
    for (int shift = 0; shift < 32; shift += 8) out.push_back((uint8_t)(v >> shift)); // little endian
}

template <typename Bytes>
void putPart(std::vector<uint8_t>& out, const Bytes& part) {
    putU32(out, (uint32_t)part.size());
    out.insert(out.end(), part.begin(), part.end());
}

bool takeU32(std::span<const uint8_t> bytes, size_t& pos, uint32_t& v) {
    if (pos + 4 > bytes.size()) return false;
    v = 0;
    for (int i = 0; i < 4; ++i) v |= (uint32_t)bytes[pos + (size_t)i] << (8 * i);
    pos += 4;
    return true;
}

// Reads one part (length + bytes) at pos; false if the block is too short
bool takePart(std::span<const uint8_t> bytes, size_t& pos, std::span<const uint8_t>& part) {
    if (pos + 4 > bytes.size()) return false;
    uint32_t size = 0;
    for (int i = 0; i < 4; ++i) size |= (uint32_t)bytes[pos + (size_t)i] << (8 * i);
    pos += 4;
    if (size > bytes.size() - pos) return false;
    part = bytes.subspan(pos, size);
    pos += size;
    return true;
}
} // namespace

std::vector<uint8_t> packContent(const ContentPack& pack) {
    std::vector<uint8_t> out(kMagic, kMagic + sizeof(kMagic) - 1);
    putPart(out, pack.templates);
    putPart(out, pack.scene);
    putPart(out, pack.heights);
    putU32(out, (uint32_t)pack.files.size());
    for (const ContentPack::File& file : pack.files) {
        putPart(out, file.name);
        putPart(out, file.bytes);
    }
    putPart(out, pack.rules);
    putPart(out, pack.project);
    putPart(out, pack.map);
    putU32(out, (uint32_t)pack.checks.size());
    for (const ContentPack::Check& check : pack.checks) {
        putPart(out, check.name);
        putU32(out, check.size);
        putU32(out, check.hash);
    }
    putPart(out, pack.settings);
    putPart(out, pack.landscape);
    return out;
}

std::span<const uint8_t> contentFile(std::span<const uint8_t> bytes, std::string_view name) {
    size_t pos = sizeof(kMagic) - 1;
    if (bytes.size() < pos || std::memcmp(bytes.data(), kMagic, pos) != 0) return {};
    std::span<const uint8_t> skipped;
    for (int i = 0; i < 3; ++i) // (templates, map, heights)
        if (!takePart(bytes, pos, skipped)) return {};
    uint32_t count = 0;
    if (!takeU32(bytes, pos, count)) return {};
    for (uint32_t i = 0; i < count; ++i) {
        std::span<const uint8_t> file, content;
        if (!takePart(bytes, pos, file) || !takePart(bytes, pos, content)) return {};
        if (name == std::string_view((const char*)file.data(), file.size())) return content;
    }
    return {};
}

bool unpackContent(std::span<const uint8_t> bytes, ContentPack& pack) {
    size_t pos = sizeof(kMagic) - 1;
    if (bytes.size() < pos || std::memcmp(bytes.data(), kMagic, pos) != 0) return false;
    std::span<const uint8_t> templates, scene, heights;
    if (!takePart(bytes, pos, templates) || !takePart(bytes, pos, scene) || !takePart(bytes, pos, heights)) return false;
    pack.templates.assign(templates.begin(), templates.end());
    pack.scene.assign(scene.begin(), scene.end());
    pack.heights.assign(heights.begin(), heights.end());
    // Files: count, then name and content per file
    pack.files.clear();
    if (pos + 4 > bytes.size()) return false;
    uint32_t count = 0;
    for (int i = 0; i < 4; ++i) count |= (uint32_t)bytes[pos + (size_t)i] << (8 * i);
    pos += 4;
    for (uint32_t i = 0; i < count; ++i) {
        std::span<const uint8_t> name, content;
        if (!takePart(bytes, pos, name) || !takePart(bytes, pos, content)) return false;
        pack.files.push_back({std::string(name.begin(), name.end()), {content.begin(), content.end()}});
    }
    std::span<const uint8_t> rules, project, map;
    if (!takePart(bytes, pos, rules) || !takePart(bytes, pos, project) || !takePart(bytes, pos, map)) return false;
    pack.rules.assign(rules.begin(), rules.end());
    pack.project.assign(project.begin(), project.end());
    pack.map.assign(map.begin(), map.end());
    pack.checks.clear();
    uint32_t checks = 0;
    if (!takeU32(bytes, pos, checks)) return false;
    for (uint32_t i = 0; i < checks; ++i) {
        std::span<const uint8_t> name;
        ContentPack::Check check;
        if (!takePart(bytes, pos, name) || !takeU32(bytes, pos, check.size) || !takeU32(bytes, pos, check.hash)) return false;
        check.name.assign(name.begin(), name.end());
        pack.checks.push_back(std::move(check));
    }
    std::span<const uint8_t> settings, landscape;
    if (!takePart(bytes, pos, settings) || !takePart(bytes, pos, landscape)) return false;
    pack.settings.assign(settings.begin(), settings.end());
    pack.landscape.assign(landscape.begin(), landscape.end());
    return true;
}

uint32_t contentHash(std::span<const uint8_t> bytes) {
    uint32_t hash = 2166136261u;
    for (uint8_t b : bytes) hash = (hash ^ b) * 16777619u;
    return hash;
}
