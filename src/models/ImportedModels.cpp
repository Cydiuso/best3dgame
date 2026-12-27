#include "models/ImportedModels.h"

#include <future>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <format>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>

#include "core/Log.h"
#include "core/System.h"
#include "models/GltfFile.h"
#include "models/Materials.h"
#include "renderer/image/ImageFile.h"
#include "scene/Scene.h"
#include "logic/Project.h"

namespace {

// Larger textures are halved when loading until they fit: a model like the bed is only ~2 m large, even 1024² over the
// whole atlas is ~2 mm per pixel – 2048² with three textures would cost ~64 MB instead of ~16 MB of video memory
constexpr int kMaxTextureSize = 1024;
// Keep finer colour and surface detail for shared grid atlases, relief textures and close-up skin.
constexpr int kSurfaceDetailSize = 2048;
// Unlit backgrounds may fill the entire view. Keep the extra resolution for their colour map only.
constexpr int kUnlitDetailSize = 2048;

struct ModelSource {
    ModelId          id;
    const char*      file;         // relative to models/ next to the program
    // Materials whose name ends like this get the color of the instance (empty = none). At the end, because Blender
    // likes to prepend the object name when baking ("BasicBed_Blanket")
    std::string_view tintMaterial;
};
// Bed: blanket (own material) in the owner's color
constexpr ModelSource kSources[] = {
    {ModelId::Bed, "bed/BasicBed.gltf", "Blanket"},
};
static_assert(std::size(kSources) == (size_t)ModelId::Count, "one source per ModelId");

// Normals per vertex from the triangles (weighted by area), in case the file has none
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

} // namespace

uint64_t imageBytesHash(std::span<const uint8_t> bytes) {
    uint64_t h = 0x9E3779B97F4A7C15ull ^ bytes.size();
    size_t i = 0;
    for (; i + 8 <= bytes.size(); i += 8) {
        uint64_t word;
        std::memcpy(&word, bytes.data() + i, 8);
        h = (h ^ word) * 0xFF51AFD7ED558CCDull;
        h ^= h >> 32;
    }
    for (; i < bytes.size(); ++i) h = (h ^ bytes[i]) * 0x100000001B3ull;
    return h;
}

void shrinkTexture(ModelTexture& t, bool srgb, int limit) {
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
    while (std::max(t.width, t.height) > limit && t.width >= 2 && t.height >= 2) {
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

namespace {

// The images decoded in one go of loading, by what they were made of: the files of a project often hold the same
// image (three halls of one arena, each with the same steel and concrete) - it is decoded once and every part that
// names it gets the same one, so the renderer keeps it once too. The first to ask makes it, the others wait for it
class TextureCache {
public:
    template <class Make>
    TextureRef get(const std::string& key, const Make& make) {
        std::promise<TextureRef> promise;
        std::shared_future<TextureRef> shared;
        {
            const std::lock_guard lock(mutex_);
            if (const auto known = made_.find(key); known != made_.end()) shared = known->second;
            else made_.emplace(key, promise.get_future().share());
        }
        if (shared.valid()) return shared.get();
        TextureRef texture = shareTexture(make());
        promise.set_value(texture);
        return texture;
    }

private:
    std::mutex                                                     mutex_;
    std::unordered_map<std::string, std::shared_future<TextureRef>> made_;
};

// Name of an image of the file for the cache: its bytes (not its number - another file may hold the same image)
std::string imageKey(const GltfScene& scene, int image) {
    if (image < 0 || image >= (int)scene.images.size()) return "-";
    const auto& encoded = scene.images[(size_t)image].encoded;
    return std::format("{:016x}/{}", imageBytesHash(encoded), encoded.size());
}

ModelTexture decodeImage(const GltfScene& scene, int image, const char* file, bool srgb, int limit = kMaxTextureSize) {
    ModelTexture t;
    if (image < 0 || image >= (int)scene.images.size()) return t;
    ImageFile decoded = decodeImageFile(scene.images[(size_t)image].encoded, 4);
    if (!decoded.valid()) {
        logInfo("Model {}: texture {} could not be read (only PNG and JPG)", file, scene.images[(size_t)image].name);
        return t;
    }
    t.width = decoded.width;
    t.height = decoded.height;
    t.pixels = std::move(decoded.pixels);
    shrinkTexture(t, srgb, limit);
    return t;
}
TextureRef decodeTexture(TextureCache& cache, const GltfScene& scene, int image, const char* file, bool srgb,
                         int limit = kMaxTextureSize) {
    if (image < 0 || image >= (int)scene.images.size()) return nullptr;
    return cache.get(std::format("{} {} {}", imageKey(scene, image), srgb ? "srgb" : "linear", limit),
                     [&] { return decodeImage(scene, image, file, srgb, limit); });
}

// Occlusion, roughness and metal of a material as one image (ORM). Blender mostly bakes them into one already; separate
// images are merged. The material's factors are included (glTF: roughness = factor * green channel, metal = factor *
// blue channel). Without an image one pixel from the factors – so a roughness without a texture also works
ModelTexture makeOrmImage(const GltfScene& scene, const GltfMaterial& mat, const char* file) {
    const int ormImage = mat.metallicRoughnessImage, occlusionImage = mat.occlusionImage;
    ModelTexture orm = decodeImage(scene, ormImage >= 0 ? ormImage : occlusionImage, file, false);
    if (orm.empty()) {
        orm = {.width = 1, .height = 1, .pixels = {255, 255, 255, 255}};
    } else if (ormImage < 0) { // only occlusion: roughness/metal from the factors alone
        for (size_t i = 0; i < orm.pixels.size(); i += 4) orm.pixels[i + 1] = orm.pixels[i + 2] = 255;
    } else if (occlusionImage < 0) {
        for (size_t i = 0; i < orm.pixels.size(); i += 4) orm.pixels[i] = 255; // no occlusion
    } else if (occlusionImage != ormImage) {
        const ModelTexture occlusion = decodeImage(scene, occlusionImage, file, false);
        if (occlusion.width == orm.width && occlusion.height == orm.height)
            for (size_t i = 0; i < orm.pixels.size(); i += 4) orm.pixels[i] = occlusion.pixels[i];
        else logInfo("Model {}: {} - occlusion and roughness differ in size, without occlusion", file, mat.name);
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
TextureRef makeOrm(TextureCache& cache, const GltfScene& scene, const GltfMaterial& mat, const char* file) {
    return cache.get(std::format("orm {} {} {} {}", imageKey(scene, mat.metallicRoughnessImage),
                                 imageKey(scene, mat.occlusionImage), mat.roughness, mat.metallic),
                     [&] { return makeOrmImage(scene, mat, file); });
}

std::string textureSize(const TextureRef& t) { return t ? std::format("{}x{}", t->width, t->height) : std::string("-"); }

// One part per material (own textures, one draw); primitives without a material form a part with default values
ModelData convert(const GltfScene& scene, std::string_view tintMaterial, const char* file, TextureCache& cache,
                  const MaterialSet* materials) {
    ModelData model;
    model.grid = scene.grid;
    model.light = scene.light;
    model.spins = scene.spins;
    for (const GltfMaterial& material : scene.materials)
        if (!material.name.empty()) model.materialNames.push_back(material.name);
    auto materialOf = [&](const GltfPrimitive& p) {
        return p.material >= 0 && p.material < (int)scene.materials.size() ? p.material : -1;
    };
    Vec3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
    const GltfMaterial fallback;
    // The material of the project a material of the file is, by its name (-1 = its own)
    auto ofProject = [&](int material) {
        return materials && material >= 0 ? materials->find(scene.materials[(size_t)material].name) : -1;
    };
    auto used = [&](int material) {
        return std::any_of(scene.primitives.begin(), scene.primitives.end(),
                           [&](const GltfPrimitive& p) { return materialOf(p) == material; });
    };
    // The textures of all materials are decoded side by side, each on a thread of its own (a file with three
    // materials of 2K textures takes 0.7 s in a row)
    struct Decoding {
        std::future<TextureRef> baseColor, normal, orm;
    };
    std::vector<Decoding> decoding(scene.materials.size() + 1); // [material + 1]
    std::vector<int> order;
    for (int material = -1; material < (int)scene.materials.size(); ++material) {
        if (!used(material)) continue;
        order.push_back(material);
        if (ofProject(material) >= 0) continue; // (the images of the project are there already)
        const GltfMaterial* mat = material >= 0 ? &scene.materials[(size_t)material] : &fallback;
        const bool fine = !scene.grid.ranges.empty() || mat->parallaxScale > 0 || mat->surface == GltfMaterial::Surface::Skin;
        const int detail = fine ? kSurfaceDetailSize : kMaxTextureSize;
        Decoding& d = decoding[(size_t)(material + 1)];
        d.baseColor = std::async(std::launch::async, [&scene, &cache, mat, file, detail] {
            return decodeTexture(cache, scene, mat->baseColorImage, file, true, mat->unlit ? kUnlitDetailSize : detail);
        });
        d.normal = std::async(std::launch::async, [&scene, &cache, mat, file, detail] {
            return decodeTexture(cache, scene, mat->normalImage, file, false, detail);
        });
        d.orm = std::async(std::launch::async, [&scene, &cache, mat, file] { return makeOrm(cache, scene, *mat, file); });
    }
    // Keep all shadow casters in a single range, for both shadow maps and ray tracing.
    std::stable_partition(order.begin(), order.end(), [&](int i) {
        return i < 0 || !scene.materials[(size_t)i].blendOpacity;
    });
    for (int material : order) {
        const GltfMaterial& mat = material >= 0 ? scene.materials[(size_t)material] : fallback;
        ModelPart part;
        part.firstIndex = (uint32_t)model.indices.size();
        part.blendOpacity = mat.blendOpacity;
        part.material = mat.name;
        Decoding& d = decoding[(size_t)(material + 1)];
        const int project = ofProject(material);
        const MaterialLook* look = project >= 0 ? &materials->looks[(size_t)project] : nullptr;
        Vec3 base = mat.baseColor;
        bool unlit = mat.unlit;
        float relief = mat.parallaxScale;
        if (look) {
            const SurfaceTextures& images = materials->textures[(size_t)project];
            part.baseColor = images.baseColor;
            part.normal = images.normal;
            part.orm = images.orm;
            base = {base.x * look->tint.x, base.y * look->tint.y, base.z * look->tint.z};
            unlit |= (look->maps & kMapUnlit) != 0;
            if (relief <= 0 && look->relief > 0) relief = std::min(look->relief / look->tile, 0.05f);
        } else {
            part.baseColor = d.baseColor.get();
            part.normal = d.normal.get();
            part.orm = d.orm.get();
        }
        // model.frag recovers the lighting class from red, as in characterlight.glsl.
        // Unlit lenses use the whole red channel for intensity. Metal coverage stays in the ORM.
        const int lighting = unlit ? 0 : mat.surface == GltfMaterial::Surface::Skin ? 1 :
                             mat.surface == GltfMaterial::Surface::Hair ? 5 : 0;
        const Vec3 color{std::clamp(base.x, 0.0f, 0.999f),
                         std::clamp(base.y, 0.0f, 1.0f), std::clamp(base.z, 0.0f, 1.0f)};
        const bool tinted = (unlit && scene.light.reach > 0) ||
                            (!tintMaterial.empty() && std::string_view(mat.name).ends_with(tintMaterial));

        for (const GltfPrimitive& p : scene.primitives) {
            if (materialOf(p) != material) continue;
            const bool uvs = !p.uvs.empty();
            uint32_t maps = unlit ? kMapUnlit : 0;
            if (!unlit && mat.surface == GltfMaterial::Surface::Hair && !p.tangents.empty()) maps |= kMapFiber;
            if (uvs && part.baseColor) maps |= kMapBaseColor;
            if (uvs && part.normal) {
                if (!p.tangents.empty()) maps |= kMapNormal;
                else logInfo("Model {}: {} without tangents - normal map off (enable \"Tangents\" in Blender when exporting)",
                             file, p.nodeName);
            }
            if (uvs || (part.orm && part.orm->width == 1)) maps |= kMapOrm; // one pixel needs no UVs
            const std::vector<Vec3> normals = p.normals.empty() ? computeNormals(p) : p.normals;

            model.nodes.push_back({p.nodeName, p.pivot, model.parts.size(), model.vertices.size(), p.positions.size(),
                                   model.indices.size(), p.indices.size(), p.spin});
            const uint32_t base = (uint32_t)model.vertices.size();
            for (size_t i = 0; i < p.positions.size(); ++i) {
                const Vec3& pos = p.positions[i];
                ModelVertex v{
                    .position = pos,
                    .normal = normals[i],
                    .color = p.colors.empty() ? color : color * p.colors[i],
                    .u = uvs ? p.uvs[i * 2] : 0.0f,
                    .v = uvs ? p.uvs[i * 2 + 1] : 0.0f,
                    .maps = (float)maps,
                    .tinted = tinted ? 1.0f : 0.0f,
                };
                v.color.x += 2.0f * lighting;
                if ((maps & kMapNormal) && !unlit) v.parallaxScale = relief;
                if (!p.tangents.empty())
                    for (int k = 0; k < 4; ++k) v.tangent[k] = p.tangents[i * 4 + (size_t)k];
                model.vertices.push_back(v);
                lo = {std::min(lo.x, pos.x), std::min(lo.y, pos.y), std::min(lo.z, pos.z)};
                hi = {std::max(hi.x, pos.x), std::max(hi.y, pos.y), std::max(hi.z, pos.z)};
            }
            for (uint32_t i : p.indices) model.indices.push_back(base + i);
        }
        part.indexCount = (uint32_t)model.indices.size() - part.firstIndex;
        logInfo("Model {}: part {}{}{} - {} triangles, textures color {} normals {} ORM {}", file,
                mat.name.empty() ? "without material" : mat.name, look ? " (material of the project)" : "",
                tinted ? " (player color)" : "", part.indexCount / 3, textureSize(part.baseColor),
                textureSize(part.normal), textureSize(part.orm));
        model.parts.push_back(std::move(part));
    }
    model.center = (lo + hi) * 0.5f;
    for (const ModelVertex& v : model.vertices) model.radius = std::max(model.radius, length(v.position - model.center));
    return model;
}

// Fixed cells outside [begin,end) follow their respective edges. Tile the interval in between,
// truncating the last repetition. This also handles alternating patterns such as staircase flights.
struct GridAxis {
    int copies = 1;
    float offset = 0, step = 0, scale = 1;
};

GridAxis gridAxis(const GridLayout& grid, CellCounts cells, size_t axis, int slot) {
    const int n = grid.original.cells[axis], delta = cells[axis] - n;
    const int begin = grid.begin[axis], end = grid.end[axis], period = end - begin;
    const float pitch = grid.original.pitch;
    GridAxis result;
    if (slot == -4) result.scale = (float)cells[axis] / (float)n;
    if (slot == -3 || slot == -4) return result;
    if (axis != 1) result.offset = -0.5f * pitch * (float)delta;
    if (slot == -2 || slot >= end) result.offset += pitch * (float)delta;
    if (slot >= begin && slot < end) {
        result.copies = (end + delta - slot + period - 1) / period;
        result.step = pitch * (float)period;
    }
    return result;
}

ModelData resizeGrid(const ModelData& source, CellCounts cells, size_t material, size_t& budget) {
    const auto& grid = source.grid;
    ModelData model;
    model.light = source.light;
    for (size_t a = 0; a < 3; ++a)
        if (cells[a] < grid.minimum[a] || cells[a] > grid.maximum[a]) return {};
    Vec3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
    size_t v = 0, i = 0;
    const size_t available = budget;
    for (const auto& range : grid.ranges) {
        const auto x = gridAxis(grid, cells, 0, range.slot[0]);
        const auto y = gridAxis(grid, cells, 1, range.slot[1]);
        const auto z = gridAxis(grid, cells, 2, range.slot[2]);
        const Vec3 scale{x.scale, y.scale, z.scale};
        const size_t copies = (size_t)x.copies * y.copies * z.copies;
        const size_t cost = copies * ((range.vertexEnd - v) * sizeof(ModelVertex) + (range.indexEnd - i) * sizeof(uint32_t));
        if (cost > budget) {
            budget = available;
            logInfo("Model grid exceeds the mesh budget");
            return {};
        }
        budget -= cost;
        for (int a = 0; a < x.copies; ++a)
            for (int b = 0; b < y.copies; ++b)
                for (int c = 0; c < z.copies; ++c) {
                    const Vec3 shift{x.offset + x.step * (float)a, y.offset + y.step * (float)b, z.offset + z.step * (float)c};
                    const auto base = (uint32_t)model.vertices.size();
                    for (size_t j = v; j < range.vertexEnd; ++j) {
                        auto vert = source.vertices[j];
                        const Vec3 p = vert.position * scale + shift;
                        vert.position = p;
                        vert.normal = normalize(vert.normal * Vec3{1 / x.scale, 1 / y.scale, 1 / z.scale});
                        auto& t = vert.tangent;
                        const Vec3 tangent = normalize(Vec3{t[0], t[1], t[2]} * scale);
                        t[0] = tangent.x;
                        t[1] = tangent.y;
                        t[2] = tangent.z;
                        lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
                        hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
                        model.vertices.push_back(vert);
                    }
                    for (size_t j = i; j < range.indexEnd; ++j)
                        model.indices.push_back(base + (source.indices[j] - (uint32_t)v));
                }
        v = range.vertexEnd;
        i = range.indexEnd;
    }
    model.center = (lo + hi) * 0.5f;
    model.radius = length(hi - lo) * 0.5f;
    model.parts.push_back({.indexCount = (uint32_t)model.indices.size(), .blendOpacity = source.parts.front().blendOpacity});
    model.gridOf = (int)material;
    return model;
}

// Load and convert one file; empty on error (with message)
ModelData loadModel(const std::filesystem::path& path, std::string_view tintMaterial, const char* label,
                    TextureCache& cache, std::string_view bytes = {}, const MaterialSet* materials = nullptr) {
    const auto start = std::chrono::steady_clock::now();
    std::string error;
    const std::optional<GltfScene> scene = loadGltf(path, error, bytes);
    if (!scene) {
        logInfo("Model {} not loaded ({}) - fallback model", label, error);
        return {};
    }
    for (const std::string& w : scene->warnings) logInfo("Model {}: {}", label, w);
    ModelData model = convert(*scene, tintMaterial, label, cache, materials);
    const auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    // Video memory of the textures: 4 bytes per pixel, mipmaps one third on top (an image several parts or models
    // share counts with each of them here - the renderer keeps it once and says what all of them take together;
    // the images of a material of the project do not count: they are in video memory already)
    size_t textureBytes = 0;
    for (const ModelPart& part : model.parts)
        for (const TextureRef* t : {&part.baseColor, &part.normal, &part.orm})
            if (*t) textureBytes += (*t)->pixels.size() * 4 / 3;
    logInfo("Model {}: {} parts, {} triangles, {} vertices, textures {:.0f} MB, radius {:.2f} m ({:.0f} ms)", label,
            model.parts.size(), model.indices.size() / 3, model.vertices.size(),
            (double)textureBytes / (1024.0 * 1024.0), model.radius, ms);
    return model;
}

std::future<std::vector<ModelData>> earlyModels; // started by preloadImportedModels(), taken by loadImportedModels()

std::vector<ModelData> readImportedModels() {
    std::vector<ModelData> models((size_t)ModelId::Count);
    const std::filesystem::path dir = executableDir() / "models";
    TextureCache cache;
    for (const ModelSource& source : kSources)
        models[(size_t)source.id] = loadModel(dir / source.file, source.tintMaterial, source.file, cache);
    return models;
}

} // namespace

void preloadImportedModels() {
    if (!earlyModels.valid()) earlyModels = std::async(std::launch::async, readImportedModels);
}

std::vector<ModelData> loadImportedModels() { return earlyModels.valid() ? earlyModels.get() : readImportedModels(); }

std::vector<ModelData> loadProjectModels(const std::filesystem::path& dir, std::span<const std::string> files,
                                         const Project* project, const MaterialSet* materials) {
    std::vector<ModelData> models;
    TextureCache cache; // (the files of a project often hold the same images)
    for (const std::string& file : files)
        if (file.empty()) models.emplace_back(); // (its place stays, but nobody needs it: Game::loadProjectModels)
        else models.push_back(loadModel(project && file.starts_with(kPackageMark) ? projectFilePath(project->name, "models", file)
                                       : dir / std::filesystem::path(std::u8string(file.begin(), file.end())), {}, file.c_str(),
                                   cache, project ? project->embeddedModel(file) : std::string_view{}, materials));
    return models;
}

std::vector<ModelSpec> modelSpecs(std::span<const std::string> files, const Scene* scene,
                                  std::span<const ModelData> sources) {
    std::vector<ModelSpec> specs;
    for (size_t i = 0; i < files.size(); ++i) specs.push_back({files[i], sources[i].grid.original.cells, sources[i].light});
    if (scene)
        for (const auto& e : scene->entities) {
            if (!e.gridModel()) continue;
            const auto file = std::ranges::find(files, e.model);
            if (file == files.end()) continue;
            ModelSpec spec{e.model, e.grid.cells, sources[(size_t)(file - files.begin())].light};
            if (std::ranges::find(specs, spec) == specs.end()) specs.push_back(std::move(spec));
        }
    return specs;
}

void appendGridModels(std::vector<ModelData>& models, std::span<const ModelSpec> specs) {
    // Limit expansion of models from network content, including repeated scene variants.
    size_t budget = 128u << 20;
    const size_t first = models.size();
    for (const auto& mesh : models)
        if (mesh.gridOf >= 0)
            budget -= mesh.vertices.size() * sizeof(ModelVertex) + mesh.indices.size() * sizeof(uint32_t);
    models.reserve(specs.size());
    for (size_t i = first; i < specs.size(); ++i) {
        const auto& spec = specs[i];
        const size_t source = (size_t)(std::ranges::find(specs, spec.file, &ModelSpec::file) - specs.begin());
        if (source < first && !models[source].grid.ranges.empty())
            models.push_back(resizeGrid(models[source], spec.cells, source, budget));
        else models.emplace_back();
    }
}
