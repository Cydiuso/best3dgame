#include "models/Materials.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <future>
#include <optional>
#include <tuple>

#include "core/Log.h"
#include "models/ImportedModels.h"
#include "renderer/image/ImageFile.h"
#include "renderer/passes/TerrainTextures.h" // kSize

namespace {

// Larger images are halved until they fit (as the models from files: 2048² of picture and normals are 22 MB of video
// memory each with their mipmaps; occlusion, roughness and metal are read coarser)
constexpr int kPictureSize = 2048, kOrmSize = 1024;
// The normals a height image alone gives when the material has no relief depth: as if it reached this share of a
// tile into the surface (5 mm on a tile of 1 m)
constexpr float kBumpOfTile = 0.005f;
constexpr int kStone = 7; // material of characterlight.glsl: rough, wet close to the water – as the looks of the shapes

// An image file of the project as the materials name it: its bytes and what tells it from another state of the file
struct Source {
    std::vector<uint8_t> bytes;
    std::string          key = "-"; // "-" = none
    bool                 read = false; // bytes are those of the file (not: only its key is known, from the set before)
    bool                 there() const { return key != "-"; }
};

// One channel of an image at the place (x, y) of another one of the size w x h (the maps of a material usually have
// the same size; if not, the nearest pixel)
uint8_t sampled(const ImageFile& image, int channel, int x, int y, int w, int h) {
    const int sx = std::min(x * image.width / w, image.width - 1), sy = std::min(y * image.height / h, image.height - 1);
    return image.pixels[((size_t)sy * (size_t)image.width + (size_t)sx) * (size_t)image.channels + (size_t)channel];
}

ModelTexture makePicture(const Source& color, int limit = kPictureSize) {
    ImageFile decoded = decodeImageFile(color.bytes, 4);
    ModelTexture t{.width = decoded.width, .height = decoded.height, .pixels = std::move(decoded.pixels)};
    shrinkTexture(t, true, limit);
    return t;
}

// The normal map with the height in its alpha (white = the surface): the normal image with the height image laid
// into it, or - without a normal image - the slopes of the height itself. slope: depth of the height per tile.
// hasHeight: whether its alpha says anything (the relief needs it)
ModelTexture makeNormals(const Source& normal, const Source& height, float slope, bool& hasHeight, int limit = kPictureSize) {
    const ImageFile n = normal.bytes.empty() ? ImageFile{} : decodeImageFile(normal.bytes, 4);
    const ImageFile h = height.bytes.empty() ? ImageFile{} : decodeImageFile(height.bytes, 1);
    ModelTexture t;
    hasHeight = h.valid();
    if (n.valid()) {
        t = {.width = n.width, .height = n.height, .pixels = n.pixels};
        if (h.valid()) {
            for (int y = 0; y < t.height; ++y)
                for (int x = 0; x < t.width; ++x)
                    t.pixels[((size_t)y * (size_t)t.width + (size_t)x) * 4 + 3] = sampled(h, 0, x, y, t.width, t.height);
        } else { // (a normal map that brings its height in the alpha itself)
            for (size_t i = 3; i < t.pixels.size() && !hasHeight; i += 4) hasHeight = t.pixels[i] < 250;
        }
    } else if (h.valid()) {
        // Slopes of the height between the neighbors of a pixel (the image repeats: the edges wrap). In the tangent
        // space of the surface x is the direction of the columns, y points up the image (as glTF and OpenGL have it)
        t = {.width = h.width, .height = h.height, .pixels = std::vector<uint8_t>((size_t)h.width * (size_t)h.height * 4)};
        auto at = [&](int x, int y) {
            return (float)h.pixels[(size_t)((y + h.height) % h.height) * (size_t)h.width + (size_t)((x + h.width) % h.width)] / 255.0f;
        };
        const float kx = slope * 0.5f * (float)h.width, ky = slope * 0.5f * (float)h.height;
        for (int y = 0; y < h.height; ++y)
            for (int x = 0; x < h.width; ++x) {
                const Vec3 normalHere = normalize(Vec3{(at(x - 1, y) - at(x + 1, y)) * kx, (at(x, y + 1) - at(x, y - 1)) * ky, 1.0f});
                uint8_t* out = &t.pixels[((size_t)y * (size_t)h.width + (size_t)x) * 4];
                out[0] = (uint8_t)std::lround((normalHere.x * 0.5f + 0.5f) * 255.0f);
                out[1] = (uint8_t)std::lround((normalHere.y * 0.5f + 0.5f) * 255.0f);
                out[2] = (uint8_t)std::lround((normalHere.z * 0.5f + 0.5f) * 255.0f);
                out[3] = h.pixels[(size_t)y * (size_t)h.width + (size_t)x];
            }
    }
    shrinkTexture(t, false, limit);
    return t;
}

// Occlusion (red), roughness (green) and metal (blue) in one image, each from the channel a packed image of glTF has
// it in – a grey image has the same value in all three. Without an image the value of the material; none at all: one
// pixel
ModelTexture makeOrm(const Source& roughness, const Source& occlusion, const Source& metal, float roughnessValue,
                     float metalValue) {
    // (one packed file named three times is decoded once)
    const ImageFile r = roughness.bytes.empty() ? ImageFile{} : decodeImageFile(roughness.bytes, 3);
    const ImageFile ownO = occlusion.bytes.empty() || occlusion.key == roughness.key ? ImageFile{} : decodeImageFile(occlusion.bytes, 3);
    const ImageFile ownM = metal.bytes.empty() || metal.key == roughness.key || metal.key == occlusion.key
                               ? ImageFile{} : decodeImageFile(metal.bytes, 3);
    const ImageFile& o = occlusion.key == roughness.key ? r : ownO;
    const ImageFile& m = metal.key == roughness.key ? r : metal.key == occlusion.key ? o : ownM;
    const uint8_t roughByte = (uint8_t)std::lround(std::clamp(roughnessValue, 0.0f, 1.0f) * 255.0f);
    const uint8_t metalByte = (uint8_t)std::lround(std::clamp(metalValue, 0.0f, 1.0f) * 255.0f);
    const ImageFile* first = r.valid() ? &r : o.valid() ? &o : m.valid() ? &m : nullptr;
    if (!first) return {.width = 1, .height = 1, .pixels = {255, roughByte, metalByte, 255}};
    ModelTexture t{.width = first->width, .height = first->height,
                   .pixels = std::vector<uint8_t>((size_t)first->width * (size_t)first->height * 4)};
    for (int y = 0; y < t.height; ++y)
        for (int x = 0; x < t.width; ++x) {
            uint8_t* out = &t.pixels[((size_t)y * (size_t)t.width + (size_t)x) * 4];
            out[0] = o.valid() ? sampled(o, 0, x, y, t.width, t.height) : 255;
            out[1] = r.valid() ? sampled(r, 1, x, y, t.width, t.height) : roughByte;
            out[2] = m.valid() ? sampled(m, 2, x, y, t.width, t.height) : metalByte;
            out[3] = 255;
        }
    shrinkTexture(t, false, kOrmSize);
    return t;
}

// A corner of a face: position, and the texture coordinates from where it lies along the face
ModelVertex surfaceVertex(const Vec3& p, const Vec3& n, const Vec3& tangent, const Vec3& up, const MaterialLook& look,
                          const Vec3& anchor, const Vec3& color) {
    const Vec3 from = p - anchor;
    ModelVertex v{.position = p, .normal = n, .color = color};
    v.u = dot(from, tangent) / look.tile;
    v.v = -dot(from, up) / look.tile; // (rows of an image run down)
    v.maps = (float)look.maps;
    v.tangent[0] = tangent.x;
    v.tangent[1] = tangent.y;
    v.tangent[2] = tangent.z;
    v.tangent[3] = 1.0f; // (the image's up is cross(normal, tangent))
    // Depth of the relief in texture coordinates (model.frag reliefUv; capped like that of the models from files)
    v.parallaxScale = look.relief > 0 ? std::min(look.relief / look.tile, 0.05f) : 0.0f;
    return v;
}

// A flat face of three or four corners (in order around it), wound so that it faces away from `inside`. The picture
// lies along the face: on a wall its columns run level and its rows up, on a floor or a slope its columns run along
// axisX (the local x of the shape), so a ramp shows its picture unstretched. Faces without an area are left out
// (the front of a wedge; normalize(0) would give NaN in the picture)
void addFace(SurfaceMesh& mesh, std::span<const Vec3> corners, const Vec3& inside, const Vec3& axisX,
             const MaterialLook& look, const Vec3& anchor, const Vec3& color) {
    Vec3 n = cross(corners[1] - corners[0], corners[2] - corners[0]);
    if (corners.size() == 4)
        if (const Vec3 other = cross(corners[2] - corners[0], corners[3] - corners[0]); length(other) > length(n)) n = other;
    if (length(n) < 1e-6f) return;
    n = normalize(n);
    Vec3 center;
    for (const Vec3& c : corners) center = center + c * (1.0f / (float)corners.size());
    const bool flipped = dot(n, center - inside) < 0;
    if (flipped) n = -n;
    Vec3 tangent = std::abs(n.y) > 0.7f ? axisX - n * dot(axisX, n) : cross(Vec3{0, 1, 0}, n);
    tangent = normalize(tangent);
    const Vec3 up = cross(n, tangent);
    const uint32_t base = (uint32_t)mesh.vertices.size();
    for (const Vec3& c : corners) mesh.vertices.push_back(surfaceVertex(c, n, tangent, up, look, anchor, color));
    const uint32_t count = (uint32_t)corners.size();
    for (uint32_t i = 1; i + 1 < count; ++i) {
        if (flipped) mesh.indices.insert(mesh.indices.end(), {base, base + i + 1, base + i});
        else mesh.indices.insert(mesh.indices.end(), {base, base + i, base + i + 1});
    }
}

// A sphere: the picture wraps around it a whole number of times (no seam) and from pole to pole
void addSphere(SurfaceMesh& mesh, const Vec3& center, float radius, const MaterialLook& look, const Vec3& color) {
    const int around = std::clamp((int)(radius * 10.0f), 16, 40), down = around / 2; // finer when large: a round silhouette
    const float repeatsAround = std::max(1.0f, std::round(2.0f * kPi * radius / look.tile));
    const float repeatsDown = std::max(1.0f, std::round(kPi * radius / look.tile));
    const uint32_t base = (uint32_t)mesh.vertices.size();
    for (int j = 0; j <= down; ++j) {
        const float theta = kPi * (float)j / (float)down; // from the top pole
        for (int i = 0; i <= around; ++i) {
            const float phi = 2.0f * kPi * (float)i / (float)around;
            const Vec3 n{std::cos(phi) * std::sin(theta), std::cos(theta), -std::sin(phi) * std::sin(theta)};
            ModelVertex v{.position = center + n * radius, .normal = n, .color = color};
            v.u = repeatsAround * (float)i / (float)around;
            v.v = repeatsDown * (float)j / (float)down;
            v.maps = (float)look.maps;
            v.tangent[0] = -std::sin(phi); // (the direction the columns of the picture run in)
            v.tangent[1] = 0;
            v.tangent[2] = -std::cos(phi);
            v.tangent[3] = 1.0f;
            v.parallaxScale = look.relief > 0 ? std::min(look.relief / look.tile, 0.05f) : 0.0f;
            mesh.vertices.push_back(v);
        }
    }
    const uint32_t row = (uint32_t)around + 1;
    for (uint32_t j = 0; j < (uint32_t)down; ++j)
        for (uint32_t i = 0; i < (uint32_t)around; ++i) {
            const uint32_t a = base + j * row + i, b = a + 1, c = a + row, d = c + 1;
            if (j > 0) mesh.indices.insert(mesh.indices.end(), {a, b, c});          // (at a pole the quad is a triangle)
            if (j + 1 < (uint32_t)down) mesh.indices.insert(mesh.indices.end(), {b, d, c});
        }
}

// --- Ground of a landscape ---

// The picture in the size of the ground textures (bilinear; it repeats, so its edges wrap). It has been halved below
// that size before, so nothing is skipped
std::vector<uint8_t> groundSized(const ModelTexture& t) {
    constexpr int kSize = TerrainTextures::kSize;
    std::vector<uint8_t> out((size_t)kSize * kSize * 4);
    for (int y = 0; y < kSize; ++y) {
        const float sy = ((float)y + 0.5f) * (float)t.height / kSize - 0.5f + (float)t.height;
        const int y0 = (int)sy, ya = y0 % t.height, yb = (y0 + 1) % t.height;
        const float fy = sy - (float)y0;
        for (int x = 0; x < kSize; ++x) {
            const float sx = ((float)x + 0.5f) * (float)t.width / kSize - 0.5f + (float)t.width;
            const int x0 = (int)sx, xa = x0 % t.width, xb = (x0 + 1) % t.width;
            const float fx = sx - (float)x0;
            auto at = [&](int px, int py, int c) { return (float)t.pixels[((size_t)py * (size_t)t.width + (size_t)px) * 4 + (size_t)c]; };
            for (int c = 0; c < 4; ++c) {
                const float top = at(xa, ya, c) + (at(xb, ya, c) - at(xa, ya, c)) * fx;
                const float bottom = at(xa, yb, c) + (at(xb, yb, c) - at(xa, yb, c)) * fx;
                out[((size_t)y * kSize + (size_t)x) * 4 + (size_t)c] = (uint8_t)std::lround(top + (bottom - top) * fy);
            }
        }
    }
    return out;
}

// The picture of a place from the images of its material, and its mean color (linear, white without a color image)
std::shared_ptr<GroundPicture> makeGroundPicture(const Source& color, const Source& normal, const Source& height, float slope,
                                                 Vec3& mean) {
    constexpr int kSize = TerrainTextures::kSize;
    const size_t count = (size_t)kSize * kSize;
    auto picture = std::make_shared<GroundPicture>();
    const ModelTexture colors = color.there() ? makePicture(color, kSize) : ModelTexture{};
    bool hasHeight = false;
    const ModelTexture slopes = normal.there() || height.there() ? makeNormals(normal, height, slope, hasHeight, kSize) : ModelTexture{};
    picture->albedo = colors.empty() ? std::vector<uint8_t>(count * 4, 255) : groundSized(colors);
    const std::vector<uint8_t> tilt = slopes.empty() ? std::vector<uint8_t>() : groundSized(slopes);
    picture->normal.resize(count * 2);
    float linear[256];
    for (int i = 0; i < 256; ++i) linear[i] = linearColorFromHex((unsigned)i).z;
    double sum[3] = {};
    for (size_t p = 0; p < count; ++p) {
        uint8_t* c = &picture->albedo[p * 4];
        for (int k = 0; k < 3; ++k) sum[k] += linear[c[k]];
        // (without a height the bright spots stick out: better than places that meet along a straight line)
        c[3] = hasHeight ? tilt[p * 4 + 3] : colors.empty() ? 128 : (uint8_t)((c[0] * 77 + c[1] * 151 + c[2] * 28) >> 8);
        picture->normal[p * 2 + 0] = tilt.empty() ? 128 : tilt[p * 4 + 0];
        picture->normal[p * 2 + 1] = tilt.empty() ? 128 : (uint8_t)(255 - tilt[p * 4 + 1]); // (y down like the rows)
    }
    mean = {(float)(sum[0] / (double)count), (float)(sum[1] / (double)count), (float)(sum[2] / (double)count)};
    return picture;
}

// A shade of a color: factor on its brightness, warm > 0 more to the red, < 0 more to the blue. The shades of a place
// are all made this way: whatever its color is, none of them turns into another hue
GroundColor shadeOf(const Vec3& c, float factor, float warm = 0, float w = 0) {
    return {std::min(c.x * factor * (1.0f + warm), 1.0f), std::min(c.y * factor, 1.0f), std::min(c.z * factor * (1.0f - warm), 1.0f), w};
}

GroundPalette paletteOf(const GroundSet& set) {
    const GroundDef& def = set.def;
    GroundPalette p;
    std::array<std::optional<Vec3>, kGroundZones> own; // color of the places that have a material
    for (size_t i = 0; i < kGroundZones; ++i) {
        const MaterialDef& material = def.places[i];
        if (material.name.empty()) continue;
        const Vec3 tint = linearColorFromHex(material.tint);
        const bool picture = !set.made[i].key.empty();
        const Vec3 mean = picture ? set.made[i].mean : Vec3{1, 1, 1};
        own[i] = Vec3{tint.x * mean.x, tint.y * mean.y, tint.z * mean.z};
        if (picture) p.place[i].r = material.tile;
        p.place[i].g = (1.0f - material.roughnessValue) * 0.2f; // (the usual 0.8: 0.04, like rock)
    }
    auto of = [&](GroundZone place) -> const std::optional<Vec3>& { return own[(size_t)place]; };
    const std::optional<Vec3>&flat = of(GroundZone::Flat), &bare = of(GroundZone::Bare);
    // Grass of another color, and the standard ground below it with it
    if (def.grassColor != GroundDef::kGrassColor) {
        const Vec3 g = linearColorFromHex(def.grassColor);
        p.grassLush = shadeOf(g, 1.0f), p.grassDry = shadeOf(g, 1.45f, 0.12f), p.grassDark = shadeOf(g, 0.55f, -0.06f);
        p.grassShort = shadeOf(g, 1.15f, 0.12f), p.grassTall = shadeOf(g, 0.8f, -0.08f), p.grassStraw = shadeOf(g, 1.3f, 0.14f);
        p.grassDeep = shadeOf(g, 0.5f, -0.04f), p.grassTip = shadeOf(g, 1.6f, 0.12f);
        p.flatMoist = shadeOf(g, 0.55f, -0.04f, p.flatMoist.w), p.flatMiddle = shadeOf(g, 0.75f, 0.04f, p.flatMiddle.w);
        p.flatLight = shadeOf(g, 0.95f, 0.08f, p.flatLight.w), p.flatPale = shadeOf(g, 0.65f, 0.0f, p.flatPale.w);
        p.flatHigh = {1, 1, 1, 1}, p.flatHighDry = shadeOf(g, 1.2f, 0.12f, 1.0f);
    }
    if (flat) {
        // (w: its picture shows in full; no patches of the ground under plants in it, of bare soil only if that is the
        // landscape's own as well)
        p.flatMoist = shadeOf(*flat, 0.76f, -0.03f, 1.0f), p.flatMiddle = shadeOf(*flat, 1.0f, 0.0f, 1.0f);
        p.flatLight = shadeOf(*flat, 1.16f, 0.03f, 0.0f), p.flatPale = shadeOf(*flat, 0.92f, 0.0f, bare ? 0.55f : 0.0f);
        p.flatSparse = shadeOf(*flat, 1.04f, 0.02f), p.flatHighDry = shadeOf(*flat, 1.1f, 0.03f, 0.2f);
        p.flatHigh = {1, 1, 1, 0.25f}; // (yellow patches show on snow, a green hue on sand)
        if (!def.grass) // (where grass would be there is the ground itself, at every distance)
            p.grassLush = shadeOf(*flat, 1.0f), p.grassDry = shadeOf(*flat, 1.12f, 0.02f), p.grassDark = shadeOf(*flat, 0.8f, -0.02f);
        if (!bare) p.bareDry.w = 0;
    }
    p.grassLush.w = def.grassLength;
    p.flatSparse.w = def.flowers && def.grass ? 1.0f : 0.0f;
    if (bare) {
        p.bareSpot = shadeOf(*bare, 1.0f), p.bareDry = shadeOf(*bare, 1.08f, 0.02f, p.bareDry.w);
        p.bareMoist = shadeOf(*bare, 0.65f, -0.02f), p.bareSlope = shadeOf(*bare, 1.05f, 0.02f);
    }
    if (const auto& plants = of(GroundZone::Plants)) {
        p.plantsDeep = shadeOf(*plants, 0.6f), p.plantsLitter = shadeOf(*plants, 1.1f, 0.02f), p.plantsDry = shadeOf(*plants, 1.25f, 0.04f);
        p.plantsTrunk = shadeOf(*plants, 0.5f), p.plantsEdge = shadeOf(*plants, 1.1f);
    }
    if (def.farPlantsColor != GroundDef::kFarPlantsColor) p.farPlants = shadeOf(linearColorFromHex(def.farPlantsColor), 1.0f);
    p.farPlants.w = def.farPlants ? 1.0f : 0.0f;
    if (const auto& steep = of(GroundZone::Steep)) {
        p.steepCool = shadeOf(*steep, 0.9f, -0.04f), p.steepWarm = shadeOf(*steep, 1.15f, 0.05f), p.steepDark = shadeOf(*steep, 0.58f);
        p.steepGrowth = {0.9f, 0.9f, 0.9f};
    }
    if (const auto& loose = of(GroundZone::Loose)) p.loose = shadeOf(*loose, 1.0f);
    if (const auto& high = of(GroundZone::High)) p.high = shadeOf(*high, 1.0f);
    p.high.w = def.highFrom;
    if (const auto& shore = of(GroundZone::Shore)) p.shore = shadeOf(*shore, 1.0f);
    if (def.waterColor != GroundDef::kWaterColor) {
        // The color of a deep layer; the light scattered in it is as bright as that of the standard, and what the color
        // has least of the water swallows first
        const Vec3 w = linearColorFromHex(def.waterColor);
        const float most = std::max({w.x, w.y, w.z, 0.001f});
        auto swallowed = [&](float c) { return std::clamp(0.7f * std::pow(most / std::max(c, 0.001f), 1.3f), 0.7f, 5.0f); };
        p.waterBody = shadeOf(w, 1.0f), p.waterScatter = shadeOf(w, 0.9f / most);
        p.waterAbsorb = {swallowed(w.x), swallowed(w.y), swallowed(w.z)};
    }
    return p;
}

} // namespace

GroundSet loadGround(const GroundDef& def, const ImageSource& image, const GroundSet* before, bool sameFiles) {
    GroundSet set{.def = def};
    struct Job {
        Source color, normal, height;
        float  slope = 0;
        std::shared_ptr<GroundPicture> picture;
        Vec3   mean;
        std::future<void> made;
    };
    std::map<std::string, std::shared_ptr<Job>> jobs; // (places with the same picture share it)
    for (size_t i = 0; i < kGroundZones; ++i) {
        const MaterialDef& m = def.places[i];
        if (m.color.empty() && m.normal.empty() && m.height.empty()) continue; // (only a color, or the standard)
        auto files = [](const MaterialDef& d) { return std::tie(d.color, d.normal, d.height, d.relief, d.tile); };
        if (before && sameFiles && files(before->def.places[i]) == files(m)) {
            set.made[i] = before->made[i];
            set.look.pictures[i] = before->look.pictures[i];
            continue;
        }
        auto job = std::make_shared<Job>();
        auto read = [&](const std::string& name, Source& source) {
            if (name.empty()) return;
            source.bytes = image(name);
            if (source.bytes.empty())
                logInfo("Material {}: the image \"{}\" is missing in the folder \"images\" of the project - the ground shows without it", m.name, name);
            else source.key = std::format("{}/{}/{:016x}", name, source.bytes.size(), imageBytesHash(source.bytes));
        };
        read(m.color, job->color);
        read(m.normal, job->normal);
        read(m.height, job->height);
        if (!job->color.there() && !job->normal.there() && !job->height.there()) continue;
        job->slope = m.relief > 0 ? m.relief / m.tile : kBumpOfTile;
        const std::string key = std::format("{} {} {} {}", job->color.key, job->normal.key, job->height.key, job->slope);
        set.made[i].key = key;
        if (before && before->made[i].key == key) { // (its pixels are in this layer already)
            set.made[i] = before->made[i];
            set.look.pictures[i] = before->look.pictures[i];
            continue;
        }
        jobs.try_emplace(key, job);
    }
    for (auto& [key, job] : jobs)
        job->made = std::async(std::launch::async, [j = job.get()] { j->picture = makeGroundPicture(j->color, j->normal, j->height, j->slope, j->mean); });
    for (auto& [key, job] : jobs) job->made.get();
    for (size_t i = 0; i < kGroundZones; ++i)
        if (const auto job = jobs.find(set.made[i].key); !set.look.pictures[i] && job != jobs.end()) {
            set.look.pictures[i] = job->second->picture;
            set.made[i].mean = job->second->mean;
        }
    set.look.palette = paletteOf(set);
    const GroundPalette& p = set.look.palette;
    if (!def.places[(size_t)GroundZone::Steep].name.empty()) set.props.stone = Vec3{p.steepWarm.r, p.steepWarm.g, p.steepWarm.b};
    if (!def.places[(size_t)GroundZone::Flat].name.empty()) set.props.onTop = Vec3{p.flatMiddle.r, p.flatMiddle.g, p.flatMiddle.b};
    set.props.plants = def.grass;
    if (!jobs.empty()) logInfo("Ground of the landscape: {} pictures made of its materials", jobs.size());
    return set;
}

int MaterialSet::find(std::string_view name) const {
    for (size_t i = 0; i < looks.size(); ++i)
        if (looks[i].name == name) return (int)i;
    return -1;
}

void MaterialSet::dropPixels() {
    std::map<uint64_t, TextureRef> bare; // by ModelTexture::id: the same image stays the same one
    auto drop = [&](TextureRef& texture) {
        if (!texture || texture->pixels.empty()) return;
        TextureRef& known = bare[texture->id];
        if (!known) {
            ModelTexture copy{.width = texture->width, .height = texture->height};
            copy.id = texture->id;
            known = std::make_shared<const ModelTexture>(std::move(copy));
        }
        texture = known;
    };
    for (auto& [key, made] : made) drop(made.texture);
    for (SurfaceTextures& t : textures) {
        drop(t.baseColor);
        drop(t.normal);
        drop(t.orm);
    }
}

MaterialSet loadMaterials(std::span<const MaterialDef> defs, const ImageSource& image, const MaterialSet* before,
                          bool sameFiles) {
    MaterialSet set;
    // Every file is read once, whatever names it (a wall and a floor may share a normal map) - and with sameFiles
    // only when a texture has to be made of it: what tells its state apart is known from the set before
    std::map<std::string, Source> files;
    auto read = [&](const std::string& name, Source& source) {
        source.bytes = image(name);
        source.read = true;
        source.key = source.bytes.empty() ? "-" : std::format("{}/{}/{:016x}", name, source.bytes.size(), imageBytesHash(source.bytes));
    };
    auto file = [&](const MaterialDef& def, const std::string& name) -> Source& {
        static Source none{.read = true};
        if (name.empty()) return none;
        const auto [known, fresh] = files.try_emplace(name);
        if (fresh) {
            const std::string* last = nullptr;
            if (sameFiles && before)
                if (const auto found = before->files.find(name); found != before->files.end()) last = &found->second;
            if (last) known->second.key = *last;
            else read(name, known->second);
            if (!known->second.there())
                logInfo("Material {}: the image \"{}\" is missing in the folder \"images\" of the project - shown without it", def.name, name);
            set.files[name] = known->second.key;
        }
        return known->second;
    };
    // First what every material needs, by key; then everything that is not there yet is made side by side (decoding
    // a 2K image takes some 50 ms); what the set before already had is taken over
    struct Wanted {
        std::string key;
        std::function<MaterialSet::Made()> make;
        std::vector<std::pair<const std::string*, Source*>> sources; // the files it is made of
    };
    std::vector<Wanted> wanted;
    auto want = [&](std::string key, std::vector<std::pair<const std::string*, Source*>> sources,
                    std::function<MaterialSet::Made()> make) {
        if (before)
            if (const auto known = before->made.find(key); known != before->made.end()) set.made.insert(*known);
        if (!set.made.contains(key) && std::ranges::find(wanted, key, &Wanted::key) == wanted.end())
            wanted.push_back({key, std::move(make), std::move(sources)});
        return key;
    };
    struct Keys {
        std::string picture, normals, orm; // empty = none
    };
    std::vector<Keys> keys;
    for (const MaterialDef& def : defs) {
        Keys k;
        Source& color = file(def, def.color);
        if (color.there())
            k.picture = want("picture " + color.key, {{&def.color, &color}},
                             [&color] { return MaterialSet::Made{shareTexture(makePicture(color))}; });
        Source& normal = file(def, def.normal);
        Source& height = file(def, def.height);
        if (normal.there() || height.there()) {
            // (the slopes of a height alone depend on how deep it reaches; with a normal map nothing does)
            const float slope = normal.there() ? 0.0f : def.relief > 0 ? def.relief / def.tile : kBumpOfTile;
            k.normals = want(std::format("normals {} {} {}", normal.key, height.key, slope),
                             {{&def.normal, &normal}, {&def.height, &height}}, [&normal, &height, slope] {
                                 MaterialSet::Made made;
                                 made.texture = shareTexture(makeNormals(normal, height, slope, made.height));
                                 return made;
                             });
        }
        Source& roughness = file(def, def.roughness);
        Source& occlusion = file(def, def.occlusion);
        Source& metal = file(def, def.metal);
        k.orm = want(std::format("orm {} {} {} {} {}", roughness.key, occlusion.key, metal.key,
                                 roughness.there() ? -1.0f : def.roughnessValue, metal.there() ? -1.0f : def.metalValue),
                     {{&def.roughness, &roughness}, {&def.occlusion, &occlusion}, {&def.metal, &metal}},
                     [&roughness, &occlusion, &metal, &def] {
                         return MaterialSet::Made{shareTexture(makeOrm(roughness, occlusion, metal, def.roughnessValue, def.metalValue))};
                     });
        keys.push_back(std::move(k));
    }
    // (the files of what is made, read here: the source of the images need not be safe to ask from several threads)
    for (Wanted& w : wanted)
        for (auto& [name, source] : w.sources)
            if (!source->read) read(*name, *source);
    std::vector<std::future<MaterialSet::Made>> making;
    for (const Wanted& w : wanted) making.push_back(std::async(std::launch::async, w.make));
    for (size_t i = 0; i < wanted.size(); ++i) set.made[wanted[i].key] = making[i].get();

    for (size_t i = 0; i < defs.size(); ++i) {
        const MaterialDef& def = defs[i];
        auto made = [&](const std::string& key) { return key.empty() ? MaterialSet::Made{} : set.made[key]; };
        const MaterialSet::Made picture = made(keys[i].picture), normals = made(keys[i].normals), orm = made(keys[i].orm);
        for (const auto& [name, texture] : {std::pair{&def.color, &picture.texture}, std::pair{&def.normal, &normals.texture}})
            if (!name->empty() && files[*name].there() && !*texture)
                logInfo("Material {}: the image \"{}\" cannot be read (PNG, JPG or BMP) - shown without it", def.name, *name);
        MaterialLook look{.name = def.name, .tile = def.tile, .tint = linearColorFromHex(def.tint)};
        look.maps = kMapOrm | (picture.texture ? kMapBaseColor : 0) | (normals.texture ? kMapNormal : 0) |
                    (def.glow ? kMapUnlit : 0);
        look.relief = normals.height ? def.relief : 0.0f;
        set.looks.push_back(std::move(look));
        set.textures.push_back({picture.texture, normals.texture, orm.texture});
    }
    if (!wanted.empty())
        logInfo("Materials: {} of the project, {} images put together for them ({} taken over)", defs.size(),
                wanted.size(), set.made.size() - wanted.size());
    return set;
}

void appendSurfaceShape(SurfaceMesh& mesh, const ShapeCollider& s, const MaterialLook& look, const Vec3& anchor) {
    // The base color: the tint, with the material in the red channel as the shader of the models reads it
    Vec3 color{std::clamp(look.tint.x, 0.0f, 0.999f), std::clamp(look.tint.y, 0.0f, 1.0f), std::clamp(look.tint.z, 0.0f, 1.0f)};
    color.x += 2.0f * (float)kStone;
    if (s.radius > 0) {
        addSphere(mesh, {s.x, s.bottom + s.radius, s.z}, s.radius, look, color);
        return;
    }
    const float c = std::cos(s.yaw), sn = std::sin(s.yaw);
    const float lx[4] = {-s.halfWidth, s.halfWidth, s.halfWidth, -s.halfWidth};
    const float lz[4] = {-s.halfLength, -s.halfLength, s.halfLength, s.halfLength};
    Vec3 low[4], high[4];
    float sumTop = 0;
    for (int i = 0; i < 4; ++i) { // rotated like rotateYaw in Scene.cpp
        const float x = s.x + c * lx[i] - sn * lz[i], z = s.z + sn * lx[i] + c * lz[i];
        low[i] = {x, s.bottom, z};
        high[i] = {x, std::max(s.top[i], s.bottom), z};
        sumTop += high[i].y;
    }
    const Vec3 inside{s.x, (s.bottom + sumTop * 0.25f) * 0.5f, s.z};
    const Vec3 axisX{c, 0, sn};
    auto face = [&](std::initializer_list<Vec3> corners) {
        addFace(mesh, std::span<const Vec3>(corners.begin(), corners.size()), inside, axisX, look, anchor, color);
    };
    face({low[0], low[1], low[2], low[3]}); // bottom
    // Top: one face if its corners lie in a plane, otherwise the two triangles of the collision (diagonal 0-2)
    const Vec3 topNormal = cross(high[1] - high[0], high[2] - high[0]);
    if (std::abs(dot(topNormal, high[3] - high[0])) < 1e-4f * std::max(length(topNormal), 1e-6f)) {
        face({high[0], high[1], high[2], high[3]});
    } else {
        face({high[0], high[1], high[2]});
        face({high[0], high[2], high[3]});
    }
    for (int i = 0; i < 4; ++i) { // sides
        const int j = (i + 1) % 4;
        face({low[i], low[j], high[j], high[i]});
    }
}
