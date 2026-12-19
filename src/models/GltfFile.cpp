#include "models/GltfFile.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <format>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace {

// Error while reading: only thrown inside this file and turned into the error message in loadGltf (no crash on broken
// files – the game then takes the built-in fallback model)
struct GltfError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// ---------------------------------------------------------------------------
// JSON (only as much as glTF needs: objects, lists, numbers, text, true/false/null)
// ---------------------------------------------------------------------------
struct Json {
    enum class Type { Null, Bool, Number, String, Array, Object };
    Type                                     type = Type::Null;
    bool                                     boolean = false;
    double                                   number = 0;
    std::string                              text;
    std::vector<Json>                        items;   // Array
    std::vector<std::pair<std::string, Json>> members; // object (order as in the file)

    // Missing keys and indices return null – so optional fields can be read without checks
    const Json& operator[](std::string_view key) const {
        for (const auto& [k, v] : members)
            if (k == key) return v;
        return null();
    }
    const Json& operator[](size_t i) const { return i < items.size() ? items[i] : null(); }
    bool        has(std::string_view key) const { return (*this)[key].type != Type::Null; }
    size_t      size() const { return items.size(); }
    double      num(double fallback) const { return type == Type::Number ? number : fallback; }
    int         integer(int fallback) const { return type == Type::Number ? (int)number : fallback; }
    std::string str() const { return type == Type::String ? text : std::string(); }

    static const Json& null() {
        static const Json empty;
        return empty;
    }
};

class JsonParser {
public:
    explicit JsonParser(std::string_view text) : s_(text) {}

    Json parseDocument() {
        Json value = parseValue();
        skipSpace();
        if (pos_ != s_.size()) fail("characters after the end");
        return value;
    }

private:
    [[noreturn]] void fail(const char* what) const {
        throw GltfError(std::format("JSON error at position {}: {}", pos_, what));
    }
    void skipSpace() {
        while (pos_ < s_.size() && (s_[pos_] == ' ' || s_[pos_] == '\t' || s_[pos_] == '\n' || s_[pos_] == '\r'))
            ++pos_;
    }
    char peek() {
        skipSpace();
        return pos_ < s_.size() ? s_[pos_] : '\0';
    }
    void expect(char c) {
        if (peek() != c) fail("unexpected character");
        ++pos_;
    }
    bool consumeWord(std::string_view word) {
        if (s_.substr(pos_, word.size()) != word) return false;
        pos_ += word.size();
        return true;
    }

    Json parseValue() {
        Json v;
        const char c = peek();
        if (c == '{') {
            v.type = Json::Type::Object;
            ++pos_;
            if (peek() == '}') {
                ++pos_;
                return v;
            }
            while (true) {
                if (peek() != '"') fail("key expected");
                std::string key = parseString();
                expect(':');
                v.members.emplace_back(std::move(key), parseValue());
                if (peek() != ',') break;
                ++pos_;
            }
            expect('}');
        } else if (c == '[') {
            v.type = Json::Type::Array;
            ++pos_;
            if (peek() == ']') {
                ++pos_;
                return v;
            }
            while (true) {
                v.items.push_back(parseValue());
                if (peek() != ',') break;
                ++pos_;
            }
            expect(']');
        } else if (c == '"') {
            v.type = Json::Type::String;
            v.text = parseString();
        } else if (consumeWord("true")) {
            v.type = Json::Type::Bool;
            v.boolean = true;
        } else if (consumeWord("false")) {
            v.type = Json::Type::Bool;
        } else if (consumeWord("null")) {
        } else {
            v.type = Json::Type::Number;
            v.number = parseNumber();
        }
        return v;
    }

    double parseNumber() {
        const size_t start = pos_;
        while (pos_ < s_.size() && std::strchr("+-0123456789.eE", s_[pos_])) ++pos_;
        if (pos_ == start) fail("value expected");
        // strtod needs a null-terminated string; numbers are short
        const std::string digits(s_.substr(start, pos_ - start));
        char* end = nullptr;
        const double value = std::strtod(digits.c_str(), &end);
        if (end != digits.c_str() + digits.size()) fail("invalid number");
        return value;
    }

    // Text in quotes; \uXXXX is stored as UTF-8 (surrogate pairs for characters above 0xFFFF)
    std::string parseString() {
        expect('"');
        std::string out;
        while (true) {
            if (pos_ >= s_.size()) fail("unterminated text");
            const char c = s_[pos_++];
            if (c == '"') break;
            if (c != '\\') {
                out += c;
                continue;
            }
            if (pos_ >= s_.size()) fail("unterminated text");
            const char e = s_[pos_++];
            switch (e) {
            case 'n': out += '\n'; break;
            case 't': out += '\t'; break;
            case 'r': out += '\r'; break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'u': {
                uint32_t code = parseHex4();
                if (code >= 0xD800 && code < 0xDC00 && consumeWord("\\u")) // surrogate pair
                    code = 0x10000 + ((code - 0xD800) << 10) + (parseHex4() - 0xDC00);
                appendUtf8(out, code);
                break;
            }
            default: out += e; // \" \\ \/
            }
        }
        return out;
    }
    uint32_t parseHex4() {
        if (pos_ + 4 > s_.size()) fail("incomplete \\u");
        uint32_t v = 0;
        for (int i = 0; i < 4; ++i) {
            const char h = s_[pos_++];
            v = v * 16 + (uint32_t)(h >= '0' && h <= '9' ? h - '0' : h >= 'a' && h <= 'f' ? h - 'a' + 10
                                                                    : h >= 'A' && h <= 'F' ? h - 'A' + 10
                                                                                           : 0);
        }
        return v;
    }
    static void appendUtf8(std::string& out, uint32_t c) {
        if (c < 0x80) {
            out += (char)c;
        } else if (c < 0x800) {
            out += (char)(0xC0 | (c >> 6));
            out += (char)(0x80 | (c & 0x3F));
        } else if (c < 0x10000) {
            out += (char)(0xE0 | (c >> 12));
            out += (char)(0x80 | ((c >> 6) & 0x3F));
            out += (char)(0x80 | (c & 0x3F));
        } else {
            out += (char)(0xF0 | (c >> 18));
            out += (char)(0x80 | ((c >> 12) & 0x3F));
            out += (char)(0x80 | ((c >> 6) & 0x3F));
            out += (char)(0x80 | (c & 0x3F));
        }
    }

    std::string_view s_;
    size_t           pos_ = 0;
};

// ---------------------------------------------------------------------------
// Files and embedded data
// ---------------------------------------------------------------------------
std::vector<uint8_t> readFile(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) throw GltfError(std::format("file missing: {}", path.string()));
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
}

std::vector<uint8_t> decodeBase64(std::string_view text) {
    auto value = [](char c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '+') return 62;
        if (c == '/') return 63;
        return -1; // '=' and line breaks
    };
    std::vector<uint8_t> out;
    out.reserve(text.size() * 3 / 4);
    uint32_t bits = 0;
    int count = 0;
    for (char c : text) {
        const int v = value(c);
        if (v < 0) continue;
        bits = (bits << 6) | (uint32_t)v;
        count += 6;
        if (count >= 8) {
            count -= 8;
            out.push_back((uint8_t)(bits >> count));
        }
    }
    return out;
}

// Relative reference from the file (URI): "data:...;base64,..." embedded, otherwise a file name next to the .gltf
// (spaces and the like are encoded as %20 there)
std::vector<uint8_t> loadUri(const std::string& uri, const std::filesystem::path& dir) {
    if (uri.starts_with("data:")) {
        const size_t comma = uri.find(',');
        if (comma == std::string::npos || uri.substr(0, comma).find(";base64") == std::string::npos)
            throw GltfError("eingebettete Daten ohne base64");
        return decodeBase64(std::string_view(uri).substr(comma + 1));
    }
    std::string name;
    for (size_t i = 0; i < uri.size(); ++i) {
        if (uri[i] == '%' && i + 2 < uri.size()) {
            name += (char)std::stoi(uri.substr(i + 1, 2), nullptr, 16);
            i += 2;
        } else {
            name += uri[i];
        }
    }
    return readFile(dir / std::filesystem::path(std::u8string(name.begin(), name.end())));
}

uint32_t read32(const std::vector<uint8_t>& b, size_t at) {
    uint32_t v = 0;
    memcpy(&v, b.data() + at, 4);
    return v;
}

// ---------------------------------------------------------------------------
// Matrices of the nodes (column-major like Math.h and glTF)
// ---------------------------------------------------------------------------
Mat4 identity() {
    Mat4 m;
    m.m[0] = m.m[5] = m.m[10] = m.m[15] = 1;
    return m;
}

// Local transform of a node: either "matrix" or T * R * S
Mat4 nodeMatrix(const Json& node) {
    Mat4 m = identity();
    if (node.has("matrix")) {
        for (int i = 0; i < 16; ++i) m.m[i] = (float)node["matrix"][(size_t)i].num(m.m[i]);
        return m;
    }
    const Json& t = node["translation"];
    const Json& r = node["rotation"];
    const Json& s = node["scale"];
    const float x = (float)r[0].num(0), y = (float)r[1].num(0), z = (float)r[2].num(0), w = (float)r[3].num(1);
    const float sx = (float)s[0].num(1), sy = (float)s[1].num(1), sz = (float)s[2].num(1);
    // Rotation from the quaternion (x, y, z, w), every column with its scale
    m.m[0] = (1 - 2 * (y * y + z * z)) * sx;
    m.m[1] = (2 * (x * y + w * z)) * sx;
    m.m[2] = (2 * (x * z - w * y)) * sx;
    m.m[4] = (2 * (x * y - w * z)) * sy;
    m.m[5] = (1 - 2 * (x * x + z * z)) * sy;
    m.m[6] = (2 * (y * z + w * x)) * sy;
    m.m[8] = (2 * (x * z + w * y)) * sz;
    m.m[9] = (2 * (y * z - w * x)) * sz;
    m.m[10] = (1 - 2 * (x * x + y * y)) * sz;
    m.m[12] = (float)t[0].num(0);
    m.m[13] = (float)t[1].num(0);
    m.m[14] = (float)t[2].num(0);
    return m;
}

// ---------------------------------------------------------------------------
// Reader for a whole model
// ---------------------------------------------------------------------------
class GltfReader {
public:
    GltfReader(const std::filesystem::path& path) : path_(path) {}

    GltfScene read(std::string_view bytes) {
        loadDocument(bytes);
        for (const Json& e : doc_["extensionsUsed"].items)
            if (e.str() != "KHR_materials_unlit") scene_.warnings.push_back("extension " + e.str() + " is ignored");
        if (doc_["animations"].size() > 0) scene_.warnings.push_back("animations are ignored");
        if (doc_["skins"].size() > 0) scene_.warnings.push_back("skinning is ignored");
        readMaterials();
        readImages();

        // Nodes of the chosen scene including children; without scenes all nodes without parents
        std::vector<size_t> roots;
        const Json& scenes = doc_["scenes"];
        if (scenes.size() > 0) {
            for (const Json& n : scenes[(size_t)doc_["scene"].integer(0)]["nodes"].items) roots.push_back((size_t)n.integer(0));
        } else {
            std::vector<bool> child(doc_["nodes"].size(), false);
            for (const Json& node : doc_["nodes"].items)
                for (const Json& c : node["children"].items)
                    if ((size_t)c.integer(0) < child.size()) child[(size_t)c.integer(0)] = true;
            for (size_t i = 0; i < child.size(); ++i)
                if (!child[i]) roots.push_back(i);
        }
        for (size_t root : roots) visitNode(root, identity(), 0);
        if (scene_.primitives.empty()) throw GltfError("no triangles in the model");
        readGrid(doc_["extras"]["b3dGrid"]);
        if (!scene_.grid.ranges.empty() && !scene_.spins.empty())
            throw GltfError("b3dSpin requires a rigid mesh without b3dGrid");
        const auto& lamp = doc_["extras"]["b3dLight"];
        if (lamp.type == Json::Type::Object) {
            ModelLight light;
            light.reach = (float)lamp["reach"].num(0);
            const double color = lamp["color"].num(-1);
            if (!(light.reach > 0 && light.reach <= 16 && color >= 0 && color <= 0xFFFFFF))
                throw GltfError("invalid b3dLight reach or color");
            light.color = (uint32_t)color;
            light.lensIntensity = (float)lamp["lensIntensity"].num(1);
            if (!(light.lensIntensity >= 0 && light.lensIntensity <= 64))
                throw GltfError("invalid b3dLight lensIntensity");
            for (size_t i = 0; i < 3; ++i) {
                light.offset[i] = (float)lamp["offset"][i].num(0);
                if (!(std::abs(light.offset[i]) <= 100)) throw GltfError("invalid b3dLight offset");
            }
            scene_.light = light;
        }
        return std::move(scene_);
    }

private:
    // The grid describes contiguous pieces of one indexed primitive, after node transforms.
    void readGrid(const Json& json) {
        if (!json.has("ranges")) return;
        auto& grid = scene_.grid;
        auto require = [](bool valid) {
            if (!valid) throw GltfError("invalid b3dGrid");
        };
        require(scene_.primitives.size() == 1);
        const auto& mesh = scene_.primitives.front();
        auto counts = [&](const Json& list, size_t offset = 0) {
            CellCounts result{};
            for (size_t a = 0; a < 3; ++a) {
                double n = list[a + offset].num(-99);
                require(n >= -4 && n <= 32 && n == std::floor(n));
                result[a] = (int)n;
            }
            return result;
        };
        grid.original.pitch = (float)json["pitch"].num(0);
        require(grid.original.pitch > 0 && grid.original.pitch <= 100);
        grid.original.cells = counts(json["cells"]);
        grid.begin = counts(json["begin"]);
        grid.end = counts(json["end"]);
        grid.minimum = counts(json["min"]);
        grid.maximum = counts(json["max"]);
        for (size_t a = 0; a < 3; ++a) {
            const int n = grid.original.cells[a];
            require(grid.begin[a] >= 0 && grid.begin[a] < grid.end[a] && grid.end[a] <= n &&
                    grid.minimum[a] >= std::max(1, n - grid.end[a] + grid.begin[a]) &&
                    grid.minimum[a] <= n && n <= grid.maximum[a]);
        }
        size_t v = 0, i = 0;
        for (const Json& row : json["ranges"].items) {
            const double lastV = row[0].num(-1), lastI = row[1].num(-1);
            require(lastV > v && lastV <= mesh.positions.size() && lastI > i && lastI <= mesh.indices.size() &&
                    lastV == std::floor(lastV) && std::fmod(lastI, 3) == 0);
            const auto slot = counts(row, 2);
            for (size_t a = 0; a < 3; ++a) require(slot[a] < grid.original.cells[a]);
            for (; i < (size_t)lastI; ++i) require(mesh.indices[i] >= v && mesh.indices[i] < lastV);
            v = (size_t)lastV;
            grid.ranges.push_back({v, i, slot});
        }
        require(v == mesh.positions.size() && i == mesh.indices.size());
    }

    void loadDocument(std::string_view bytes) {
        const auto file = bytes.empty() ? readFile(path_) : std::vector<uint8_t>(bytes.begin(), bytes.end());
        std::string json;
        // .glb: header (12 bytes), then chunks of length, type and content – first JSON, then optionally the binary
        // data
        if (file.size() >= 12 && read32(file, 0) == 0x46546C67u) { // "glTF"
            size_t at = 12;
            while (at + 8 <= file.size()) {
                const uint32_t length = read32(file, at), kind = read32(file, at + 4);
                if (at + 8 + length > file.size()) throw GltfError(".glb abgeschnitten");
                const uint8_t* data = file.data() + at + 8;
                if (kind == 0x4E4F534Au) json.assign((const char*)data, length);              // "JSON"
                else if (kind == 0x004E4942u) glbBinary_.assign(data, data + length);          // "BIN"
                at += 8 + ((length + 3) & ~3u);
            }
        } else {
            json.assign((const char*)file.data(), file.size());
        }
        doc_ = JsonParser(json).parseDocument();
        const std::string version = doc_["asset"]["version"].str();
        if (!version.starts_with("2.")) throw GltfError(std::format("glTF version {} is not supported (only 2.x)", version));
        // Buffers: file, embedded or (only .glb, without uri) the binary chunk
        for (const Json& b : doc_["buffers"].items) {
            if (b.has("uri")) buffers_.push_back(loadUri(b["uri"].str(), path_.parent_path()));
            else buffers_.push_back(glbBinary_);
            if (buffers_.back().size() < (size_t)b["byteLength"].num(0)) throw GltfError("buffer shorter than stated");
        }
    }

    // Bytes of a bufferView
    std::pair<const uint8_t*, size_t> bufferView(size_t index) const {
        const Json& view = doc_["bufferViews"][index];
        const size_t buffer = (size_t)view["buffer"].integer(-1);
        if (buffer >= buffers_.size()) throw GltfError("bufferView ohne Puffer");
        const size_t offset = (size_t)view["byteOffset"].num(0), length = (size_t)view["byteLength"].num(0);
        if (offset + length > buffers_[buffer].size()) throw GltfError("bufferView outside the buffer");
        return {buffers_[buffer].data() + offset, length};
    }

    // Values of an accessor as float, components per element (VEC2 = 2, VEC3 = 3). Floating point or normalized
    // integers (some exporters store texture coordinates that way)
    std::vector<float> readFloats(size_t accessor, int components) const {
        const Json& a = doc_["accessors"][accessor];
        const int type = a["componentType"].integer(0);
        const size_t count = (size_t)a["count"].num(0);
        static constexpr std::pair<const char*, int> kTypes[] = {{"SCALAR", 1}, {"VEC2", 2}, {"VEC3", 3}, {"VEC4", 4}};
        int have = 0;
        for (auto [name, n] : kTypes)
            if (a["type"].str() == name) have = n;
        if (have != components) throw GltfError(std::format("Accessor {}: {} statt {} Werte je Element", accessor, have, components));
        if (a.has("sparse")) throw GltfError("sparse accessors are not supported");
        std::vector<float> out(count * (size_t)components, 0.0f);
        if (!a.has("bufferView")) return out; // per glTF: only zeros
        const size_t componentSize = type == 5126 ? 4 : type == 5123 || type == 5122 ? 2 : type == 5121 || type == 5120 ? 1 : 0;
        if (componentSize == 0) throw GltfError(std::format("accessor {}: data type {} not supported", accessor, type));
        auto [data, length] = bufferView((size_t)a["bufferView"].integer(0));
        const size_t offset = (size_t)a["byteOffset"].num(0);
        const size_t elementSize = componentSize * (size_t)components;
        const size_t stride = (size_t)doc_["bufferViews"][(size_t)a["bufferView"].integer(0)]["byteStride"].num((double)elementSize);
        if (count > 0 && offset + (count - 1) * stride + elementSize > length) throw GltfError("accessor outside the bufferView");
        for (size_t i = 0; i < count; ++i)
            for (int c = 0; c < components; ++c) {
                const uint8_t* p = data + offset + i * stride + (size_t)c * componentSize;
                float v = 0;
                switch (type) {
                case 5126: memcpy(&v, p, 4); break;
                case 5123: { uint16_t u; memcpy(&u, p, 2); v = (float)u / 65535.0f; break; }
                case 5122: { int16_t u; memcpy(&u, p, 2); v = std::max((float)u / 32767.0f, -1.0f); break; }
                case 5121: v = (float)*p / 255.0f; break;
                case 5120: v = std::max((float)(int8_t)*p / 127.0f, -1.0f); break;
                }
                out[i * (size_t)components + (size_t)c] = v;
            }
        return out;
    }

    std::vector<uint32_t> readIndices(size_t accessor) const {
        const Json& a = doc_["accessors"][accessor];
        const int type = a["componentType"].integer(0);
        const size_t count = (size_t)a["count"].num(0);
        const size_t size = type == 5125 ? 4 : type == 5123 ? 2 : type == 5121 ? 1 : 0;
        if (size == 0) throw GltfError("indices with unknown data type");
        auto [data, length] = bufferView((size_t)a["bufferView"].integer(0));
        const size_t offset = (size_t)a["byteOffset"].num(0);
        if (offset + count * size > length) throw GltfError("indices outside the bufferView");
        std::vector<uint32_t> out(count);
        for (size_t i = 0; i < count; ++i) {
            const uint8_t* p = data + offset + i * size;
            if (size == 4) memcpy(&out[i], p, 4);
            else if (size == 2) { uint16_t v; memcpy(&v, p, 2); out[i] = v; }
            else out[i] = *p;
        }
        return out;
    }

    void readMaterials() {
        for (const Json& m : doc_["materials"].items) {
            GltfMaterial mat;
            mat.name = m["name"].str();
            const auto surface = m["extras"]["b3dSurface"].str();
            if (surface == "skin") mat.surface = GltfMaterial::Surface::Skin;
            if (surface == "hair") mat.surface = GltfMaterial::Surface::Hair;
            mat.unlit = m["extensions"]["KHR_materials_unlit"].type == Json::Type::Object;
            const Json& pbr = m["pbrMetallicRoughness"];
            const Json& c = pbr["baseColorFactor"];
            mat.baseColor = {(float)c[0].num(1), (float)c[1].num(1), (float)c[2].num(1)};
            if (m["alphaMode"].str() == "BLEND")
                mat.blendOpacity = (float)std::clamp(c[3].num(1), 0.0, 1.0);
            mat.roughness = (float)pbr["roughnessFactor"].num(1);
            mat.metallic = (float)pbr["metallicFactor"].num(1);
            // Image behind a texture entry ({"index": n, "texCoord": ...}), -1 = none
            auto image = [&](const Json& t) {
                if (t.type == Json::Type::Null) return -1;
                if (t["texCoord"].integer(0) != 0)
                    scene_.warnings.push_back(mat.name + ": texture does not use TEXCOORD_0 (read with it anyway)");
                return doc_["textures"][(size_t)t["index"].integer(-1)]["source"].integer(-1);
            };
            mat.baseColorImage = image(pbr["baseColorTexture"]);
            mat.metallicRoughnessImage = image(pbr["metallicRoughnessTexture"]);
            mat.normalImage = image(m["normalTexture"]);
            mat.parallaxScale = (float)std::clamp(m["extras"]["parallaxScale"].num(0), 0.0, 0.05);
            mat.normalScale = (float)m["normalTexture"]["scale"].num(1);
            mat.occlusionImage = image(m["occlusionTexture"]);
            mat.occlusionStrength = (float)m["occlusionTexture"]["strength"].num(1);
            scene_.materials.push_back(std::move(mat));
        }
    }

    void readImages() {
        for (const Json& img : doc_["images"].items) {
            GltfImage image;
            image.name = img["name"].str();
            if (img.has("uri")) {
                image.encoded = loadUri(img["uri"].str(), path_.parent_path());
            } else if (img.has("bufferView")) {
                auto [data, length] = bufferView((size_t)img["bufferView"].integer(0));
                image.encoded.assign(data, data + length);
            }
            scene_.images.push_back(std::move(image));
        }
    }

    void visitNode(size_t index, const Mat4& parent, int depth) {
        if (depth > 64) throw GltfError("nodes refer to each other in a cycle");
        const Json& node = doc_["nodes"][index];
        const Mat4 world = parent * nodeMatrix(node);
        if (node.has("mesh")) addMesh(node, world);
        for (const Json& c : node["children"].items) visitNode((size_t)c.integer(0), world, depth + 1);
    }

    void addMesh(const Json& node, const Mat4& m) {
        const Json& mesh = doc_["meshes"][(size_t)node["mesh"].integer(0)];
        // Normals: with the inverse transpose of the 3x3 matrix (columns a, b, c -> b x c, c x a, a x b, divided by the
        // determinant); with a negative determinant (mirrored) the winding of the triangles flips as well
        const Vec3 a{m.m[0], m.m[1], m.m[2]}, b{m.m[4], m.m[5], m.m[6]}, c{m.m[8], m.m[9], m.m[10]};
        const float det = dot(a, cross(b, c));
        const Vec3 na = cross(b, c), nb = cross(c, a), nc = cross(a, b);
        const float sign = det < 0 ? -1.0f : 1.0f;
        size_t spinIndex = 0;
        if (node["extras"].has("b3dSpin")) {
            ModelSpin spin;
            const auto& spec = node["extras"]["b3dSpin"];
            const auto& axis = spec["axis"];
            if (axis.size() != 3 || axis[0].type != Json::Type::Number || axis[1].type != Json::Type::Number ||
                axis[2].type != Json::Type::Number || spec["rpm"].type != Json::Type::Number)
                throw GltfError("invalid b3dSpin axis or rpm");
            const Vec3 direction = a * (float)axis[0].number + b * (float)axis[1].number + c * (float)axis[2].number;
            spin.rpm = (float)spec["rpm"].number;
            const float size = length(direction);
            if (!(size > 0) || !std::isfinite(size) || !std::isfinite(spin.rpm))
                throw GltfError("invalid b3dSpin axis or rpm");
            // Reflection reverses handedness, including the direction of positive local rotations.
            spin.axis = direction * (sign / size);
            spin.pivot = transformPoint(m, {});
            if (spin.rpm != 0) {
                scene_.spins.push_back(spin);
                spinIndex = scene_.spins.size();
            }
        }

        for (const Json& prim : mesh["primitives"].items) {
            if (prim["mode"].integer(4) != 4) {
                scene_.warnings.push_back(node["name"].str() + ": only triangles are read");
                continue;
            }
            const Json& attributes = prim["attributes"];
            if (!attributes.has("POSITION")) continue;
            GltfPrimitive out;
            out.nodeName = node["name"].str();
            out.pivot = transformPoint(m, {});
            out.spin = spinIndex;
            out.material = prim["material"].integer(-1);
            const std::vector<float> p = readFloats((size_t)attributes["POSITION"].integer(0), 3);
            const size_t vertexCount = p.size() / 3;
            out.positions.resize(vertexCount);
            for (size_t i = 0; i < vertexCount; ++i)
                out.positions[i] = transformPoint(m, {p[i * 3], p[i * 3 + 1], p[i * 3 + 2]});
            if (attributes.has("NORMAL")) {
                const std::vector<float> n = readFloats((size_t)attributes["NORMAL"].integer(0), 3);
                if (n.size() != p.size()) throw GltfError("normals do not match the positions");
                out.normals.resize(vertexCount);
                for (size_t i = 0; i < vertexCount; ++i)
                    out.normals[i] = normalize((na * n[i * 3] + nb * n[i * 3 + 1] + nc * n[i * 3 + 2]) * sign);
            }
            if (attributes.has("TANGENT")) {
                // Tangents lie in the surface: they rotate and scale with the matrix itself (not with the inverse like
                // the normals); mirrored, the bitangent flips (w)
                const std::vector<float> t = readFloats((size_t)attributes["TANGENT"].integer(0), 4);
                if (t.size() != vertexCount * 4) throw GltfError("tangents do not match the positions");
                out.tangents.resize(vertexCount * 4);
                for (size_t i = 0; i < vertexCount; ++i) {
                    const Vec3 d = normalize(a * t[i * 4] + b * t[i * 4 + 1] + c * t[i * 4 + 2]);
                    out.tangents[i * 4 + 0] = d.x;
                    out.tangents[i * 4 + 1] = d.y;
                    out.tangents[i * 4 + 2] = d.z;
                    out.tangents[i * 4 + 3] = (t[i * 4 + 3] < 0 ? -1.0f : 1.0f) * sign;
                }
            }
            if (attributes.has("TEXCOORD_0")) {
                out.uvs = readFloats((size_t)attributes["TEXCOORD_0"].integer(0), 2);
                if (out.uvs.size() != vertexCount * 2) throw GltfError("texture coordinates do not match the positions");
            }
            if (attributes.has("COLOR_0")) {
                const size_t index = (size_t)attributes["COLOR_0"].integer(0);
                const int components = doc_["accessors"][index]["type"].str() == "VEC4" ? 4 : 3;
                const auto rgb = readFloats(index, components);
                if (rgb.size() != vertexCount * (size_t)components) throw GltfError("colors do not match the positions");
                out.colors.reserve(vertexCount);
                for (size_t i = 0; i < rgb.size(); i += (size_t)components) {
                    if (!(rgb[i] >= 0 && rgb[i] <= 1 && rgb[i + 1] >= 0 && rgb[i + 1] <= 1 &&
                          rgb[i + 2] >= 0 && rgb[i + 2] <= 1))
                        throw GltfError("invalid COLOR_0");
                    out.colors.push_back({rgb[i], rgb[i + 1], rgb[i + 2]});
                }
            }
            if (prim.has("indices")) {
                out.indices = readIndices((size_t)prim["indices"].integer(0));
            } else {
                out.indices.resize(vertexCount);
                for (size_t i = 0; i < vertexCount; ++i) out.indices[i] = (uint32_t)i;
            }
            for (uint32_t i : out.indices)
                if (i >= vertexCount) throw GltfError("index outside the vertices");
            out.indices.resize(out.indices.size() / 3 * 3);
            if (det < 0)
                for (size_t t = 0; t < out.indices.size(); t += 3) std::swap(out.indices[t + 1], out.indices[t + 2]);
            scene_.primitives.push_back(std::move(out));
        }
    }

    std::filesystem::path             path_;
    Json                              doc_;
    std::vector<uint8_t>              glbBinary_;
    std::vector<std::vector<uint8_t>> buffers_;
    GltfScene                         scene_;
};

} // namespace

std::vector<std::string> gltfMaterialNames(std::string_view bytes) {
    std::vector<std::string> names;
    try {
        std::string_view json = bytes;
        auto read = [&](size_t at) {
            uint32_t value = 0;
            std::memcpy(&value, bytes.data() + at, 4); // (little endian, as the file)
            return value;
        };
        if (bytes.size() >= 20 && read(0) == 0x46546C67u) { // "glTF": the first chunk of a .glb is its JSON
            const uint32_t length = read(12);
            if (read(16) != 0x4E4F534Au || 20 + (size_t)length > bytes.size()) return names;
            json = bytes.substr(20, length);
        }
        const Json doc = JsonParser(json).parseDocument();
        for (const Json& material : doc["materials"].items)
            if (std::string name = material["name"].str(); !name.empty() && std::ranges::find(names, name) == names.end())
                names.push_back(std::move(name));
    } catch (const std::exception&) {
        names.clear();
    }
    return names;
}

std::optional<GltfScene> loadGltf(const std::filesystem::path& path, std::string& error, std::string_view bytes) {
    try {
        return GltfReader(path).read(bytes);
    } catch (const std::exception& e) { // GltfError, but also e.g. std::bad_alloc for nonsensical sizes
        error = e.what();
        return std::nullopt;
    }
}
