#include "net/Content.h"

#include <cstring>

namespace {
constexpr char kMagic[] = "B3DCONTENT4"; // identifier and version of the block

void putU32(std::vector<uint8_t>& out, uint32_t v) {
    for (int shift = 0; shift < 32; shift += 8) out.push_back((uint8_t)(v >> shift)); // little endian
}

template <typename Bytes>
void putPart(std::vector<uint8_t>& out, const Bytes& part) {
    putU32(out, (uint32_t)part.size());
    out.insert(out.end(), part.begin(), part.end());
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
    return out;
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
    std::span<const uint8_t> rules;
    if (!takePart(bytes, pos, rules)) return false;
    pack.rules.assign(rules.begin(), rules.end());
    return true;
}

uint32_t contentHash(std::span<const uint8_t> bytes) {
    uint32_t hash = 2166136261u;
    for (uint8_t b : bytes) hash = (hash ^ b) * 16777619u;
    return hash;
}
