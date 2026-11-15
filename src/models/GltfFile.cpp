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

// Fehler beim Lesen: wird nur innerhalb dieser Datei geworfen und in loadGltf zur Fehlermeldung (kein Absturz bei
// kaputten Dateien – das Spiel nimmt dann das eingebaute Ersatzmodell)
struct GltfError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// ---------------------------------------------------------------------------
// JSON (nur so viel, wie glTF braucht: Objekte, Listen, Zahlen, Text, true/false/null)
// ---------------------------------------------------------------------------
struct Json {
    enum class Type { Null, Bool, Number, String, Array, Object };
    Type                                     type = Type::Null;
    bool                                     boolean = false;
    double                                   number = 0;
    std::string                              text;
    std::vector<Json>                        items;   // Array
    std::vector<std::pair<std::string, Json>> members; // Object (Reihenfolge wie in der Datei)

    // Fehlende Schlüssel und Indizes liefern null – so lassen sich optionale Felder ohne Prüfung lesen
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
        if (pos_ != s_.size()) fail("Zeichen nach dem Ende");
        return value;
    }

private:
    [[noreturn]] void fail(const char* what) const {
        throw GltfError(std::format("JSON-Fehler an Stelle {}: {}", pos_, what));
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
        if (peek() != c) fail("unerwartetes Zeichen");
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
                if (peek() != '"') fail("Schlüssel erwartet");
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
        if (pos_ == start) fail("Wert erwartet");
        // strtod braucht eine nullterminierte Zeichenkette; Zahlen sind kurz
        const std::string digits(s_.substr(start, pos_ - start));
        char* end = nullptr;
        const double value = std::strtod(digits.c_str(), &end);
        if (end != digits.c_str() + digits.size()) fail("ungültige Zahl");
        return value;
    }

    // Text in Anführungszeichen; \uXXXX wird als UTF-8 abgelegt (Ersatzpaare für Zeichen über 0xFFFF)
    std::string parseString() {
        expect('"');
        std::string out;
        while (true) {
            if (pos_ >= s_.size()) fail("Text nicht beendet");
            const char c = s_[pos_++];
            if (c == '"') break;
            if (c != '\\') {
                out += c;
                continue;
            }
            if (pos_ >= s_.size()) fail("Text nicht beendet");
            const char e = s_[pos_++];
            switch (e) {
            case 'n': out += '\n'; break;
            case 't': out += '\t'; break;
            case 'r': out += '\r'; break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'u': {
                uint32_t code = parseHex4();
                if (code >= 0xD800 && code < 0xDC00 && consumeWord("\\u")) // Ersatzpaar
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
        if (pos_ + 4 > s_.size()) fail("\\u unvollständig");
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
// Dateien und eingebettete Daten
// ---------------------------------------------------------------------------
std::vector<uint8_t> readFile(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) throw GltfError(std::format("Datei fehlt: {}", path.string()));
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
}

std::vector<uint8_t> decodeBase64(std::string_view text) {
    auto value = [](char c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '+') return 62;
        if (c == '/') return 63;
        return -1; // '=' und Zeilenumbrüche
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

// Relativer Verweis aus der Datei (URI): "data:...;base64,..." eingebettet, sonst Dateiname neben der .gltf
// (Leerzeichen u. Ä. sind dort als %20 kodiert)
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
// Matrizen der Knoten (spaltenweise wie Math.h und glTF)
// ---------------------------------------------------------------------------
Mat4 identity() {
    Mat4 m;
    m.m[0] = m.m[5] = m.m[10] = m.m[15] = 1;
    return m;
}

// Lokale Transformation eines Knotens: entweder "matrix" oder T * R * S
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
    // Drehung aus dem Quaternion (x, y, z, w), jede Spalte mit ihrer Streckung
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
// Leser für ein ganzes Modell
// ---------------------------------------------------------------------------
class GltfReader {
public:
    GltfReader(const std::filesystem::path& path) : path_(path) {}

    GltfScene read() {
        loadDocument();
        for (const Json& e : doc_["extensionsUsed"].items) scene_.warnings.push_back("Erweiterung " + e.str() + " wird ignoriert");
        if (doc_["animations"].size() > 0) scene_.warnings.push_back("Animationen werden ignoriert");
        if (doc_["skins"].size() > 0) scene_.warnings.push_back("Skinning wird ignoriert");
        readMaterials();
        readImages();

        // Knoten der gewählten Szene samt Kindern; ohne Szenen alle Knoten ohne Eltern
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
        if (scene_.primitives.empty()) throw GltfError("keine Dreiecke im Modell");
        return std::move(scene_);
    }

private:
    void loadDocument() {
        std::vector<uint8_t> file = readFile(path_);
        std::string json;
        // .glb: Kopf (12 Byte), dann Blöcke aus Länge, Art und Inhalt – erst JSON, dann optional die Binärdaten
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
        if (!version.starts_with("2.")) throw GltfError(std::format("glTF-Version {} wird nicht unterstützt (nur 2.x)", version));
        // Puffer: Datei, eingebettet oder (nur .glb, ohne uri) der Binärblock
        for (const Json& b : doc_["buffers"].items) {
            if (b.has("uri")) buffers_.push_back(loadUri(b["uri"].str(), path_.parent_path()));
            else buffers_.push_back(glbBinary_);
            if (buffers_.back().size() < (size_t)b["byteLength"].num(0)) throw GltfError("Puffer kürzer als angegeben");
        }
    }

    // Bytes einer bufferView
    std::pair<const uint8_t*, size_t> bufferView(size_t index) const {
        const Json& view = doc_["bufferViews"][index];
        const size_t buffer = (size_t)view["buffer"].integer(-1);
        if (buffer >= buffers_.size()) throw GltfError("bufferView ohne Puffer");
        const size_t offset = (size_t)view["byteOffset"].num(0), length = (size_t)view["byteLength"].num(0);
        if (offset + length > buffers_[buffer].size()) throw GltfError("bufferView außerhalb des Puffers");
        return {buffers_[buffer].data() + offset, length};
    }

    // Werte eines Accessors als float, components je Element (VEC2 = 2, VEC3 = 3). Gleitkomma oder normierte
    // Ganzzahlen (manche Exporter speichern Texturkoordinaten so)
    std::vector<float> readFloats(size_t accessor, int components) const {
        const Json& a = doc_["accessors"][accessor];
        const int type = a["componentType"].integer(0);
        const size_t count = (size_t)a["count"].num(0);
        static constexpr std::pair<const char*, int> kTypes[] = {{"SCALAR", 1}, {"VEC2", 2}, {"VEC3", 3}, {"VEC4", 4}};
        int have = 0;
        for (auto [name, n] : kTypes)
            if (a["type"].str() == name) have = n;
        if (have != components) throw GltfError(std::format("Accessor {}: {} statt {} Werte je Element", accessor, have, components));
        if (a.has("sparse")) throw GltfError("Sparse Accessors werden nicht unterstützt");
        std::vector<float> out(count * (size_t)components, 0.0f);
        if (!a.has("bufferView")) return out; // laut glTF: nur Nullen
        const size_t componentSize = type == 5126 ? 4 : type == 5123 || type == 5122 ? 2 : type == 5121 || type == 5120 ? 1 : 0;
        if (componentSize == 0) throw GltfError(std::format("Accessor {}: Datentyp {} nicht unterstützt", accessor, type));
        auto [data, length] = bufferView((size_t)a["bufferView"].integer(0));
        const size_t offset = (size_t)a["byteOffset"].num(0);
        const size_t elementSize = componentSize * (size_t)components;
        const size_t stride = (size_t)doc_["bufferViews"][(size_t)a["bufferView"].integer(0)]["byteStride"].num((double)elementSize);
        if (count > 0 && offset + (count - 1) * stride + elementSize > length) throw GltfError("Accessor außerhalb der bufferView");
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
        if (size == 0) throw GltfError("Indizes mit unbekanntem Datentyp");
        auto [data, length] = bufferView((size_t)a["bufferView"].integer(0));
        const size_t offset = (size_t)a["byteOffset"].num(0);
        if (offset + count * size > length) throw GltfError("Indizes außerhalb der bufferView");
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
            const Json& pbr = m["pbrMetallicRoughness"];
            const Json& c = pbr["baseColorFactor"];
            mat.baseColor = {(float)c[0].num(1), (float)c[1].num(1), (float)c[2].num(1)};
            mat.roughness = (float)pbr["roughnessFactor"].num(1);
            mat.metallic = (float)pbr["metallicFactor"].num(1);
            // Bild hinter einer Texturangabe ({"index": n, "texCoord": ...}), -1 = keine
            auto image = [&](const Json& t) {
                if (t.type == Json::Type::Null) return -1;
                if (t["texCoord"].integer(0) != 0)
                    scene_.warnings.push_back(mat.name + ": Textur nutzt nicht TEXCOORD_0 (wird trotzdem damit gelesen)");
                return doc_["textures"][(size_t)t["index"].integer(-1)]["source"].integer(-1);
            };
            mat.baseColorImage = image(pbr["baseColorTexture"]);
            mat.metallicRoughnessImage = image(pbr["metallicRoughnessTexture"]);
            mat.normalImage = image(m["normalTexture"]);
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
        if (depth > 64) throw GltfError("Knoten verweisen im Kreis");
        const Json& node = doc_["nodes"][index];
        const Mat4 world = parent * nodeMatrix(node);
        if (node.has("mesh")) addMesh(node, world);
        for (const Json& c : node["children"].items) visitNode((size_t)c.integer(0), world, depth + 1);
    }

    void addMesh(const Json& node, const Mat4& m) {
        const Json& mesh = doc_["meshes"][(size_t)node["mesh"].integer(0)];
        // Normalen: mit der Inversen-Transponierten der 3x3-Matrix (Spalten a, b, c -> b x c, c x a, a x b, durch die
        // Determinante); bei negativer Determinante (gespiegelt) dreht sich zudem die Wicklung der Dreiecke um
        const Vec3 a{m.m[0], m.m[1], m.m[2]}, b{m.m[4], m.m[5], m.m[6]}, c{m.m[8], m.m[9], m.m[10]};
        const float det = dot(a, cross(b, c));
        const Vec3 na = cross(b, c), nb = cross(c, a), nc = cross(a, b);
        const float sign = det < 0 ? -1.0f : 1.0f;

        for (const Json& prim : mesh["primitives"].items) {
            if (prim["mode"].integer(4) != 4) {
                scene_.warnings.push_back(node["name"].str() + ": nur Dreiecke werden gelesen");
                continue;
            }
            const Json& attributes = prim["attributes"];
            if (!attributes.has("POSITION")) continue;
            GltfPrimitive out;
            out.nodeName = node["name"].str();
            out.material = prim["material"].integer(-1);
            const std::vector<float> p = readFloats((size_t)attributes["POSITION"].integer(0), 3);
            const size_t vertexCount = p.size() / 3;
            out.positions.resize(vertexCount);
            for (size_t i = 0; i < vertexCount; ++i)
                out.positions[i] = transformPoint(m, {p[i * 3], p[i * 3 + 1], p[i * 3 + 2]});
            if (attributes.has("NORMAL")) {
                const std::vector<float> n = readFloats((size_t)attributes["NORMAL"].integer(0), 3);
                if (n.size() != p.size()) throw GltfError("Normalen passen nicht zu den Positionen");
                out.normals.resize(vertexCount);
                for (size_t i = 0; i < vertexCount; ++i)
                    out.normals[i] = normalize((na * n[i * 3] + nb * n[i * 3 + 1] + nc * n[i * 3 + 2]) * sign);
            }
            if (attributes.has("TANGENT")) {
                // Tangenten liegen in der Fläche: sie drehen und strecken sich mit der Matrix selbst (nicht mit der
                // Inversen wie die Normalen); gespiegelt kehrt sich die Bitangente um (w)
                const std::vector<float> t = readFloats((size_t)attributes["TANGENT"].integer(0), 4);
                if (t.size() != vertexCount * 4) throw GltfError("Tangenten passen nicht zu den Positionen");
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
                if (out.uvs.size() != vertexCount * 2) throw GltfError("Texturkoordinaten passen nicht zu den Positionen");
            }
            if (prim.has("indices")) {
                out.indices = readIndices((size_t)prim["indices"].integer(0));
            } else {
                out.indices.resize(vertexCount);
                for (size_t i = 0; i < vertexCount; ++i) out.indices[i] = (uint32_t)i;
            }
            for (uint32_t i : out.indices)
                if (i >= vertexCount) throw GltfError("Index außerhalb der Vertices");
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

std::optional<GltfScene> loadGltf(const std::filesystem::path& path, std::string& error) {
    try {
        return GltfReader(path).read();
    } catch (const std::exception& e) { // GltfError, aber auch z. B. std::bad_alloc bei unsinnigen Größen
        error = e.what();
        return std::nullopt;
    }
}
