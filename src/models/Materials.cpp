#include "models/Materials.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <future>

#include "core/Log.h"
#include "models/ImportedModels.h"
#include "renderer/image/ImageFile.h"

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

ModelTexture makePicture(const Source& color) {
    ImageFile decoded = decodeImageFile(color.bytes, 4);
    ModelTexture t{.width = decoded.width, .height = decoded.height, .pixels = std::move(decoded.pixels)};
    shrinkTexture(t, true, kPictureSize);
    return t;
}

// The normal map with the height in its alpha (white = the surface): the normal image with the height image laid
// into it, or - without a normal image - the slopes of the height itself. slope: depth of the height per tile.
// hasHeight: whether its alpha says anything (the relief needs it)
ModelTexture makeNormals(const Source& normal, const Source& height, float slope, bool& hasHeight) {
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
    shrinkTexture(t, false, kPictureSize);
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

} // namespace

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
