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

// Verdeckung, Rauheit und Metall eines Materials als ein Bild (ORM). Blender backt sie meist schon in eins; getrennte
// Bilder werden zusammengelegt. Die Faktoren des Materials sind eingerechnet (glTF: Rauheit = Faktor * Grünkanal,
// Metall = Faktor * Blaukanal). Ohne Bild ein Pixel aus den Faktoren – so wirkt auch eine Rauheit ohne Textur
ModelTexture makeOrm(const GltfScene& scene, const GltfMaterial& mat, const char* file) {
    const int ormImage = mat.metallicRoughnessImage, occlusionImage = mat.occlusionImage;
    ModelTexture orm = decodeTexture(scene, ormImage >= 0 ? ormImage : occlusionImage, file, false);
    if (orm.empty()) {
        orm = {.width = 1, .height = 1, .pixels = {255, 255, 255, 255}};
    } else if (ormImage < 0) { // nur Verdeckung: Rauheit/Metall allein aus den Faktoren
        for (size_t i = 0; i < orm.pixels.size(); i += 4) orm.pixels[i + 1] = orm.pixels[i + 2] = 255;
    } else if (occlusionImage < 0) {
        for (size_t i = 0; i < orm.pixels.size(); i += 4) orm.pixels[i] = 255; // keine Verdeckung
    } else if (occlusionImage != ormImage) {
        const ModelTexture occlusion = decodeTexture(scene, occlusionImage, file, false);
        if (occlusion.width == orm.width && occlusion.height == orm.height)
            for (size_t i = 0; i < orm.pixels.size(); i += 4) orm.pixels[i] = occlusion.pixels[i];
        else logInfo("Modell {}: {} - Verdeckung und Rauheit verschieden groß, ohne Verdeckung", file, mat.name);
    }
    auto scaled = [](uint8_t v, float factor) {
        return (uint8_t)std::clamp((int)std::lround((float)v * factor), 0, 255);
    };
    for (size_t i = 0; i < orm.pixels.size(); i += 4) {
        orm.pixels[i + 1] = scaled(orm.pixels[i + 1], mat.roughness);
        orm.pixels[i + 2] = scaled(orm.pixels[i + 2], mat.metallic);
    }
    return orm;
}

std::string textureSize(const ModelTexture& t) {
    return t.empty() ? std::string("-") : std::format("{}x{}", t.width, t.height);
}

// Ein Teil je Material (eigene Texturen, ein Draw); Primitive ohne Material bilden einen Teil mit Standardwerten
ModelData convert(const GltfScene& scene, std::string_view tintMaterial, const char* file) {
    ModelData model;
    auto materialOf = [&](const GltfPrimitive& p) {
        return p.material >= 0 && p.material < (int)scene.materials.size() ? p.material : -1;
    };
    Vec3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
    for (int material = -1; material < (int)scene.materials.size(); ++material) {
        if (std::none_of(scene.primitives.begin(), scene.primitives.end(),
                         [&](const GltfPrimitive& p) { return materialOf(p) == material; }))
            continue;
        const GltfMaterial fallback;
        const GltfMaterial& mat = material >= 0 ? scene.materials[(size_t)material] : fallback;
        ModelPart part;
        part.firstIndex = (uint32_t)model.indices.size();
        part.baseColor = decodeTexture(scene, mat.baseColorImage, file, true);
        part.normal = decodeTexture(scene, mat.normalImage, file, false);
        part.orm = makeOrm(scene, mat, file);
        // Grundfarbe unter 1 halten: der Rotkanal trägt auch das Material (character.frag). Hier immer Stoff/Holz –
        // ob es Metall ist, steht je Pixel im ORM (model.frag)
        const Vec3 color{std::clamp(mat.baseColor.x, 0.0f, 0.999f), std::clamp(mat.baseColor.y, 0.0f, 1.0f),
                         std::clamp(mat.baseColor.z, 0.0f, 1.0f)};
        const bool tinted = !tintMaterial.empty() && std::string_view(mat.name).ends_with(tintMaterial);

        for (const GltfPrimitive& p : scene.primitives) {
            if (materialOf(p) != material) continue;
            const bool uvs = !p.uvs.empty();
            uint32_t maps = 0;
            if (uvs && !part.baseColor.empty()) maps |= kMapBaseColor;
            if (uvs && !part.normal.empty()) {
                if (!p.tangents.empty()) maps |= kMapNormal;
                else logInfo("Modell {}: {} ohne Tangenten - Normal Map aus (in Blender beim Export \"Tangenten\" an)",
                             file, p.nodeName);
            }
            if (uvs || part.orm.width == 1) maps |= kMapOrm; // ein Pixel braucht keine UVs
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
        part.indexCount = (uint32_t)model.indices.size() - part.firstIndex;
        logInfo("Modell {}: Teil {}{} - {} Dreiecke, Texturen Farbe {} Normalen {} ORM {}", file,
                mat.name.empty() ? "ohne Material" : mat.name, tinted ? " (Spielerfarbe)" : "", part.indexCount / 3,
                textureSize(part.baseColor), textureSize(part.normal), textureSize(part.orm));
        model.parts.push_back(std::move(part));
    }
    model.center = (lo + hi) * 0.5f;
    for (const ModelVertex& v : model.vertices) model.radius = std::max(model.radius, length(v.position - model.center));
    return model;
}

// Eine Datei laden und umwandeln; leer bei Fehler (mit Meldung)
ModelData loadModel(const std::filesystem::path& path, std::string_view tintMaterial, const char* label) {
    const auto start = std::chrono::steady_clock::now();
    std::string error;
    const std::optional<GltfScene> scene = loadGltf(path, error);
    if (!scene) {
        logInfo("Modell {} nicht geladen ({}) - Ersatzmodell", label, error);
        return {};
    }
    for (const std::string& w : scene->warnings) logInfo("Modell {}: {}", label, w);
    ModelData model = convert(*scene, tintMaterial, label);
    const auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    // Grafikspeicher der Texturen: 4 Byte je Pixel, Mipmaps ein Drittel dazu
    size_t textureBytes = 0;
    for (const ModelPart& part : model.parts)
        for (const ModelTexture* t : {&part.baseColor, &part.normal, &part.orm}) textureBytes += t->pixels.size() * 4 / 3;
    logInfo("Modell {}: {} Teile, {} Dreiecke, {} Vertices, Texturen {:.0f} MB, Radius {:.2f} m ({:.0f} ms)", label,
            model.parts.size(), model.indices.size() / 3, model.vertices.size(),
            (double)textureBytes / (1024.0 * 1024.0), model.radius, ms);
    return model;
}

} // namespace

std::vector<ModelData> loadImportedModels() {
    std::vector<ModelData> models((size_t)ModelId::Count);
    const std::filesystem::path dir = executableDir() / "models";
    for (const ModelSource& source : kSources)
        models[(size_t)source.id] = loadModel(dir / source.file, source.tintMaterial, source.file);
    return models;
}

std::vector<ModelData> loadProjectModels(const std::filesystem::path& dir, std::span<const std::string> files) {
    std::vector<ModelData> models;
    for (const std::string& file : files)
        models.push_back(loadModel(dir / std::filesystem::path(std::u8string(file.begin(), file.end())), {}, file.c_str()));
    return models;
}
