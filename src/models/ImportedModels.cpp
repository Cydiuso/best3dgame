#include "models/ImportedModels.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <format>
#include <string>
#include <string_view>

#include "core/Log.h"
#include "core/System.h"
#include "models/GltfFile.h"
#include "renderer/image/ImageFile.h"

namespace {

// Materialien wie in character.frag (Rotkanal = Grundfarbe + 2 * Material)
constexpr int kCloth = 0, kMetal = 2;

// Größere Texturen werden beim Laden halbiert, bis sie passen: ein Modell wie das Bett ist nur ~2 m groß, schon 1024²
// über den ganzen Atlas sind ~2 mm je Pixel – 2048² kosteten mit drei Texturen ~64 MB statt ~16 MB Grafikspeicher
constexpr int kMaxTextureSize = 1024;

struct ModelSource {
    ModelId          id;
    const char*      file;         // relativ zu models/ neben dem Programm
    // Materialien, deren Name so endet, bekommen die Farbe der Instanz (leer = keins). Am Ende, weil Blender beim
    // Backen gern den Objektnamen voranstellt ("BasicBed_Bettdecke")
    std::string_view tintMaterial;
};
// Bett: Decke (eigenes Material) in der Farbe des Besitzers
constexpr ModelSource kSources[] = {
    {ModelId::Bed, "bett/BasicBed.gltf", "Bettdecke"},
};
static_assert(std::size(kSources) == (size_t)ModelId::Count, "je ModelId eine Quelle");

// Normalen je Vertex aus den Dreiecken (nach Fläche gewichtet), falls die Datei keine hat
std::vector<Vec3> computeNormals(const GltfPrimitive& p) {
    std::vector<Vec3> normals(p.positions.size());
    for (size_t t = 0; t + 2 < p.indices.size(); t += 3) {
        const uint32_t a = p.indices[t], b = p.indices[t + 1], c = p.indices[t + 2];
        const Vec3 n = cross(p.positions[b] - p.positions[a], p.positions[c] - p.positions[a]);
        for (uint32_t i : {a, b, c}) normals[i] = normals[i] + n;
    }
    for (Vec3& n : normals) n = normalize(n);
    return normals;
}

// Halbiert das Bild (je 2x2 Pixel gemittelt), bis es höchstens kMaxTextureSize groß ist. srgb: Farben sind sRGB
// gespeichert – dann linear mitteln (sonst würden feine helle/dunkle Muster beim Verkleinern zu dunkel)
void shrinkToFit(ModelTexture& t, bool srgb) {
    static const std::array<float, 256> toLinear = [] {
        std::array<float, 256> table{};
        for (int i = 0; i < 256; ++i) {
            const float c = (float)i / 255.0f;
            table[(size_t)i] = c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
        }
        return table;
    }();
    auto toByte = [&](float v, int channel) {
        if (srgb && channel < 3) v = v <= 0.0031308f ? v * 12.92f : 1.055f * std::pow(v, 1.0f / 2.4f) - 0.055f;
        return (uint8_t)std::clamp((int)std::lround(v * 255.0f), 0, 255);
    };
    while (std::max(t.width, t.height) > kMaxTextureSize && t.width >= 2 && t.height >= 2) {
        const int w = t.width / 2, h = t.height / 2;
        std::vector<uint8_t> out((size_t)w * h * 4);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                for (int c = 0; c < 4; ++c) {
                    float sum = 0;
                    for (int dy = 0; dy < 2; ++dy)
                        for (int dx = 0; dx < 2; ++dx) {
                            const uint8_t v = t.pixels[((size_t)(y * 2 + dy) * t.width + (x * 2 + dx)) * 4 + c];
                            sum += srgb && c < 3 ? toLinear[v] : (float)v / 255.0f;
                        }
                    out[((size_t)y * w + x) * 4 + c] = toByte(sum * 0.25f, c);
                }
        t.width = w;
        t.height = h;
        t.pixels = std::move(out);
    }
}

ModelTexture decodeTexture(const GltfScene& scene, int image, const char* file, bool srgb) {
    ModelTexture t;
    if (image < 0 || image >= (int)scene.images.size()) return t;
    ImageFile decoded = decodeImageFile(scene.images[(size_t)image].encoded, 4);
    if (!decoded.valid()) {
        logInfo("Modell {}: Textur {} ließ sich nicht lesen (nur PNG und JPG)", file, scene.images[(size_t)image].name);
        return t;
    }
    t.width = decoded.width;
    t.height = decoded.height;
    t.pixels = std::move(decoded.pixels);
    shrinkToFit(t, srgb);
    return t;
}

// Je Art eine Textur je Modell (ein Descriptor-Set, ein Draw): die erste, die ein Material nutzt. Materialien mit einer
// anderen werden ohne diese Textur gezeichnet (Meldung)
int chooseImage(const GltfScene& scene, int GltfMaterial::*slot, const char* what, const char* file) {
    int chosen = -1;
    for (const GltfMaterial& m : scene.materials) {
        const int image = m.*slot;
        if (image < 0) continue;
        if (chosen < 0) chosen = image;
        else if (image != chosen) logInfo("Modell {}: nur eine {} je Modell - Material {} ohne", file, what, m.name);
    }
    return chosen;
}

ModelData convert(const GltfScene& scene, std::string_view tintMaterial, const char* file) {
    ModelData model;
    const int baseImage = chooseImage(scene, &GltfMaterial::baseColorImage, "Grundfarben-Textur", file);
    const int normalImage = chooseImage(scene, &GltfMaterial::normalImage, "Normal Map", file);
    // Blender legt Verdeckung, Rauheit und Metall in ein Bild (ORM); getrennte Bilder werden zusammengelegt
    const int ormImage = chooseImage(scene, &GltfMaterial::metallicRoughnessImage, "Rauheit/Metall-Textur", file);
    const int occlusionImage = chooseImage(scene, &GltfMaterial::occlusionImage, "Verdeckungs-Textur", file);
    model.baseColor = decodeTexture(scene, baseImage, file, true);
    model.normal = decodeTexture(scene, normalImage, file, false);
    model.orm = decodeTexture(scene, ormImage >= 0 ? ormImage : occlusionImage, file, false);
    if (ormImage >= 0 && occlusionImage >= 0 && occlusionImage != ormImage) {
        const ModelTexture occlusion = decodeTexture(scene, occlusionImage, file, false);
        if (occlusion.width == model.orm.width && occlusion.height == model.orm.height)
            for (size_t i = 0; i < model.orm.pixels.size(); i += 4) model.orm.pixels[i] = occlusion.pixels[i];
        else logInfo("Modell {}: Verdeckung und Rauheit verschieden groß - ohne Verdeckung", file);
    } else if (ormImage >= 0 && occlusionImage < 0) {
        for (size_t i = 0; i < model.orm.pixels.size(); i += 4) model.orm.pixels[i] = 255; // keine Verdeckung
    } else if (ormImage < 0 && occlusionImage >= 0) {
        for (size_t i = 0; i < model.orm.pixels.size(); i += 4) { // nur Verdeckung: Rauheit/Metall aus dem Material
            model.orm.pixels[i + 1] = 255;
            model.orm.pixels[i + 2] = 0;
        }
    }

    Vec3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
    for (const GltfPrimitive& p : scene.primitives) {
        const GltfMaterial fallback;
        const GltfMaterial& mat = p.material >= 0 && p.material < (int)scene.materials.size()
                                      ? scene.materials[(size_t)p.material]
                                      : fallback;
        const int material = mat.metallic > 0.5f ? kMetal : kCloth;
        // Grundfarbe unter 1 halten: der Rotkanal trägt auch das Material
        Vec3 color{std::clamp(mat.baseColor.x, 0.0f, 0.999f), std::clamp(mat.baseColor.y, 0.0f, 1.0f),
                   std::clamp(mat.baseColor.z, 0.0f, 1.0f)};
        color.x += 2.0f * (float)material;
        const bool uvs = !p.uvs.empty();
        uint32_t maps = 0;
        if (uvs && !model.baseColor.empty() && mat.baseColorImage == baseImage) maps |= kMapBaseColor;
        if (uvs && !model.normal.empty() && mat.normalImage == normalImage) {
            if (!p.tangents.empty()) maps |= kMapNormal;
            else logInfo("Modell {}: {} ohne Tangenten - Normal Map aus (in Blender beim Export \"Tangenten\" an)",
                         file, p.nodeName);
        }
        if (uvs && !model.orm.empty() && (mat.metallicRoughnessImage >= 0 || mat.occlusionImage >= 0)) maps |= kMapOrm;
        const bool tinted = !tintMaterial.empty() && std::string_view(mat.name).ends_with(tintMaterial);
        const std::vector<Vec3> normals = p.normals.empty() ? computeNormals(p) : p.normals;

        const uint32_t base = (uint32_t)model.vertices.size();
        for (size_t i = 0; i < p.positions.size(); ++i) {
            const Vec3& pos = p.positions[i];
            ModelVertex v{
                .position = pos,
                .normal = normals[i],
                .color = color,
                .u = uvs ? p.uvs[i * 2] : 0.0f,
                .v = uvs ? p.uvs[i * 2 + 1] : 0.0f,
                .maps = (float)maps,
                .tinted = tinted ? 1.0f : 0.0f,
            };
            if (!p.tangents.empty())
                for (int k = 0; k < 4; ++k) v.tangent[k] = p.tangents[i * 4 + (size_t)k];
            model.vertices.push_back(v);
            lo = {std::min(lo.x, pos.x), std::min(lo.y, pos.y), std::min(lo.z, pos.z)};
            hi = {std::max(hi.x, pos.x), std::max(hi.y, pos.y), std::max(hi.z, pos.z)};
        }
        for (uint32_t i : p.indices) model.indices.push_back(base + i);
    }
    model.center = (lo + hi) * 0.5f;
    for (const ModelVertex& v : model.vertices) model.radius = std::max(model.radius, length(v.position - model.center));
    return model;
}

} // namespace

std::vector<ModelData> loadImportedModels() {
    std::vector<ModelData> models((size_t)ModelId::Count);
    const std::filesystem::path dir = executableDir() / "models";
    for (const ModelSource& source : kSources) {
        const auto start = std::chrono::steady_clock::now();
        std::string error;
        const std::optional<GltfScene> scene = loadGltf(dir / source.file, error);
        if (!scene) {
            logInfo("Modell {} nicht geladen ({}) - Ersatzmodell", source.file, error);
            continue;
        }
        for (const std::string& w : scene->warnings) logInfo("Modell {}: {}", source.file, w);
        ModelData& model = models[(size_t)source.id];
        model = convert(*scene, source.tintMaterial, source.file);
        const auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        auto size = [](const ModelTexture& t) { return t.empty() ? std::string("-") : std::format("{}x{}", t.width, t.height); };
        logInfo("Modell {}: {} Dreiecke, {} Vertices, Texturen Farbe {} Normalen {} ORM {}, Radius {:.2f} m ({:.0f} ms)",
                source.file, model.indices.size() / 3, model.vertices.size(), size(model.baseColor),
                size(model.normal), size(model.orm), model.radius, ms);
    }
    return models;
}
