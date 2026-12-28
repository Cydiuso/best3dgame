// Thumbnails of the assets in the asset browser – see Editor.h for the approach.
#include <algorithm>
#include <cstring>
#include <fstream>

#include "core/Log.h"
#include "core/System.h"
#include "editor/Editor.h"
#include "models/TreeModels.h"
#include "renderer/passes/HudRenderer.h"

void Editor::stageThumbnail(int asset) {
    const AssetDef& def = assetCatalog()[(size_t)asset];
    scene_->entities.clear();
    select(0);
    const uint32_t id = scene_->add(def.key, 0, {0, 0, 0}, 35.0f);
    SceneEntity& e = *scene_->find(id);
    e.variant = 0.6f;
    // Torch at night (otherwise you hardly see its light), everything else in the afternoon
    scene_->hours = def.kind == AssetKind::Light ? 21.5f : 15.0f;
    uploadTrees();

    // Camera so far away that the object fills the image well; obliquely from the front and a bit from above
    const WorldPlacement p = scene_->placement(e, world_->terrain());
    Vec3 center;
    float radius;
    entityBounds(e, p, center, radius);
    if (def.kind == AssetKind::Banner) { // tall mast
        center = p.position + Vec3{0, 1.7f, 0};
        radius = 2.3f;
    } else if (def.kind == AssetKind::EnemySpawn) { // its marker
        center = p.position + Vec3{0, 1.2f, 0};
        radius = 1.7f;
    } else if (def.kind == AssetKind::Block) {
        center = p.position + Vec3{0, 1.0f, 0};
        radius = 2.6f;
    } else if (def.kind == AssetKind::Pickup) {
        center = p.position + Vec3{0, 1.0f, 0};
        radius = 0.9f;
    } else {
        radius *= 1.2f;
    }
    camera_.fovYDegrees = 35.0f;
    camera_.yaw = radians(-25.0f);
    camera_.pitch = radians(-18.0f);
    const float distance = radius / std::sin(radians(camera_.fovYDegrees) * 0.5f);
    camera_.position = center - forwardFromYawPitch(camera_.yaw, camera_.pitch) * distance;
}

void Editor::storeThumbnail(int asset, const std::vector<uint32_t>& rgba, uint32_t w, uint32_t h) {
    // Square from the center of the image, box filter to kThumbSize² (per target pixel the mean of its block)
    const uint32_t side = std::min(w, h), x0 = (w - side) / 2, y0 = (h - side) / 2;
    const int perRow = (int)HudRenderer::kImageAtlasSize / kThumbSize;
    const int slotX = (asset % perRow) * kThumbSize, slotY = (asset / perRow) * kThumbSize;
    if (asset / perRow >= kThumbRows) return; // (the atlas is full)
    for (int ty = 0; ty < kThumbSize; ++ty)
        for (int tx = 0; tx < kThumbSize; ++tx) {
            const uint32_t sx0 = x0 + (uint32_t)tx * side / kThumbSize, sx1 = x0 + (uint32_t)(tx + 1) * side / kThumbSize;
            const uint32_t sy0 = y0 + (uint32_t)ty * side / kThumbSize, sy1 = y0 + (uint32_t)(ty + 1) * side / kThumbSize;
            uint32_t sum[3] = {}, count = 0;
            for (uint32_t sy = sy0; sy < std::max(sy1, sy0 + 1); ++sy)
                for (uint32_t sx = sx0; sx < std::max(sx1, sx0 + 1); ++sx) {
                    const uint32_t c = rgba[(size_t)sy * w + sx];
                    sum[0] += c & 0xFF;
                    sum[1] += (c >> 8) & 0xFF;
                    sum[2] += (c >> 16) & 0xFF;
                    ++count;
                }
            thumbAtlas_[(size_t)(slotY + ty) * HudRenderer::kImageAtlasSize + (size_t)(slotX + tx)] =
                (sum[0] / count) | ((sum[1] / count) << 8) | ((sum[2] / count) << 16) | 0xFF000000u;
        }
    hasThumb_[(size_t)asset] = true;
}

// FNV-1a over everything that determines the thumbnail of this asset (except the models themselves: kThumbVersion)
uint64_t Editor::thumbKey(const AssetDef& def) {
    uint64_t h = 1469598103934665603ull;
    auto mix = [&](const void* data, size_t size) {
        for (size_t i = 0; i < size; ++i) h = (h ^ ((const uint8_t*)data)[i]) * 1099511628211ull;
    };
    const uint32_t fixed[] = {kThumbVersion, (uint32_t)kThumbSize, (uint32_t)kThumbFrames};
    mix(fixed, sizeof fixed);
    mix(def.key, std::strlen(def.key));
    const float values[] = {(float)def.kind, (float)def.model, (float)def.sub};
    mix(values, sizeof values);
    return h;
}

// Cache userDataDir()/editor/thumbnails.bin: magic, edge length, count, then per image the key of the asset, the key of
// its look (thumbKey) and the pixels. An image is taken over if both keys still fit – a new or changed asset costs
// only its own image.
namespace {
std::filesystem::path thumbnailFile() { return userDataDir() / "editor" / "thumbnails.bin"; }
constexpr char kThumbMagic[4] = {'B', '3', 'D', 'W'};
} // namespace

void Editor::loadThumbnails() {
    std::ifstream in(thumbnailFile(), std::ios::binary);
    char magic[4] = {};
    uint32_t size = 0, count = 0;
    in.read(magic, 4);
    in.read(reinterpret_cast<char*>(&size), sizeof size);
    in.read(reinterpret_cast<char*>(&count), sizeof count);
    if (!in || std::memcmp(magic, kThumbMagic, 4) != 0 || size != (uint32_t)kThumbSize || count > 4096) return;
    const std::span<const AssetDef> catalog = assetCatalog();
    const int perRow = (int)HudRenderer::kImageAtlasSize / kThumbSize;
    std::vector<uint32_t> pixels((size_t)kThumbSize * kThumbSize);
    for (uint32_t n = 0; n < count; ++n) {
        uint16_t length = 0;
        uint64_t key = 0;
        in.read(reinterpret_cast<char*>(&length), sizeof length);
        std::string name(length, '\0');
        in.read(name.data(), length);
        in.read(reinterpret_cast<char*>(&key), sizeof key);
        in.read(reinterpret_cast<char*>(pixels.data()), (std::streamsize)(pixels.size() * 4));
        if (!in) return;
        for (size_t i = 0; i < catalog.size(); ++i) {
            if (name != catalog[i].key || key != thumbKey(catalog[i])) continue;
            const int slotX = ((int)i % perRow) * kThumbSize, slotY = ((int)i / perRow) * kThumbSize;
            if ((int)i / perRow >= kThumbRows) break;
            for (int y = 0; y < kThumbSize; ++y)
                std::memcpy(&thumbAtlas_[(size_t)(slotY + y) * HudRenderer::kImageAtlasSize + (size_t)slotX],
                            &pixels[(size_t)y * kThumbSize], (size_t)kThumbSize * 4);
            hasThumb_[i] = true;
        }
    }
}

void Editor::saveThumbnails() const {
    std::error_code ec;
    std::filesystem::create_directories(thumbnailFile().parent_path(), ec);
    std::ofstream out(thumbnailFile(), std::ios::binary | std::ios::trunc);
    const std::span<const AssetDef> catalog = assetCatalog();
    const int perRow = (int)HudRenderer::kImageAtlasSize / kThumbSize;
    const uint32_t size = (uint32_t)kThumbSize, count = (uint32_t)std::count(hasThumb_.begin(), hasThumb_.end(), true);
    out.write(kThumbMagic, 4);
    out.write(reinterpret_cast<const char*>(&size), sizeof size);
    out.write(reinterpret_cast<const char*>(&count), sizeof count);
    for (size_t i = 0; i < catalog.size(); ++i) {
        if (!hasThumb_[i]) continue;
        const uint16_t length = (uint16_t)std::strlen(catalog[i].key);
        const uint64_t key = thumbKey(catalog[i]);
        out.write(reinterpret_cast<const char*>(&length), sizeof length);
        out.write(catalog[i].key, length);
        out.write(reinterpret_cast<const char*>(&key), sizeof key);
        const int slotX = ((int)i % perRow) * kThumbSize, slotY = ((int)i / perRow) * kThumbSize;
        for (int y = 0; y < kThumbSize; ++y)
            out.write(reinterpret_cast<const char*>(
                          &thumbAtlas_[(size_t)(slotY + y) * HudRenderer::kImageAtlasSize + (size_t)slotX]),
                      (std::streamsize)kThumbSize * 4);
    }
    if (!out) logInfo("Editor: could not save the thumbnails");
}

void Editor::initThumbnails(bool renderAll) {
    thumbAtlas_.assign((size_t)HudRenderer::kImageAtlasSize * HudRenderer::kImageAtlasSize, 0u);
    hasThumb_.assign(assetCatalog().size(), false);
    plantPictures_.clear();
    Clock clock;
    if (!renderAll) loadThumbnails();
    const size_t cached = (size_t)std::count(hasThumb_.begin(), hasThumb_.end(), true);
    queueAllThumbnails();
    iconPx_ = 0; // the atlas is new: the icons belong into it again
    rasterizeIcons();
    renderer_.uploadUiImages(thumbAtlas_);
    logInfo("Editor: {} thumbnails from the cache ({:.0f} ms), {} to render", cached, clock.tick() * 1000.0f, thumbQueue_.size());
}

void Editor::queueAllThumbnails() {
    thumbQueue_.clear();
    const std::span<const AssetDef> catalog = assetCatalog();
    for (size_t i = 0; i < catalog.size(); ++i) {
        // Groups are invisible; the asset browser shows enemies per template as an icon (drawTemplateIcon)
        // (volumes are invisible too: the editor draws their box as lines)
        // (a model file of the project has no picture of its own: the card shows an icon)
        if (catalog[i].kind == AssetKind::Group || catalog[i].kind == AssetKind::Enemy || catalog[i].kind == AssetKind::Volume ||
            catalog[i].kind == AssetKind::Fog || catalog[i].kind == AssetKind::Marker ||
            catalog[i].kind == AssetKind::ModelFile || catalog[i].kind == AssetKind::Structure ||
            catalog[i].kind == AssetKind::Resource || catalog[i].kind == AssetKind::Tree) // (drawPlantPictures)
            continue;
        if (!hasThumb_[i]) thumbQueue_.push_back((int)i);
    }
    thumbTotal_ = (int)thumbQueue_.size();
}

bool Editor::drawPlantPictures() {
    const size_t count = plants_ ? plants_->plants.size() : 0;
    plantPictures_.resize(std::min(plantPictures_.size(), count));
    const int perRow = (int)HudRenderer::kImageAtlasSize / kThumbSize;
    for (size_t i = 0; i < count; ++i) {
        const PlantDef& plant = plants_->plants[i];
        if (i < plantPictures_.size() && plantPictures_[i] == plant) continue;
        const int cell = (int)(assetCatalog().size() + i);
        if (cell / perRow >= kThumbRows || thumbAtlas_.empty()) return false; // (the atlas is full: the card shows an icon)
        const std::vector<uint32_t> pixels = plantPicture(plant, kThumbSize);
        for (int y = 0; y < kThumbSize; ++y)
            std::memcpy(&thumbAtlas_[(size_t)(cell / perRow * kThumbSize + y) * HudRenderer::kImageAtlasSize +
                                     (size_t)(cell % perRow * kThumbSize)],
                        &pixels[(size_t)y * kThumbSize], (size_t)kThumbSize * 4);
        if (i < plantPictures_.size()) plantPictures_[i] = plant;
        else plantPictures_.push_back(plant);
        return true;
    }
    return false;
}

int Editor::plantPictureCell(const std::string& plant) const {
    for (size_t i = 0; i < plantPictures_.size(); ++i)
        if (plantPictures_[i].name == plant) return (int)(assetCatalog().size() + i);
    return -1;
}

void Editor::whenReady(std::function<void()> step) {
    if (thumbnailsPending()) waiting_.push_back(std::move(step));
    else step();
}

// One asset after the other: set it up on a small map of its own, draw a few frames, fetch the last image. Only while
// no scene of the user is loaded – the project selection lies above the picture meanwhile.
void Editor::updateThumbnails() {
    auto runWaiting = [&] {
        const std::vector<std::function<void()>> steps = std::move(waiting_);
        waiting_.clear();
        for (const std::function<void()>& step : steps) step();
    };
    if (!thumbnails()) {
        if (thumbQueue_.empty()) {
            if (!waiting_.empty()) runWaiting();
            return;
        }
        if (scene_) return;
        scene_ = Scene::customMap("Preview", 32.0f, 0.0f);
        loadSceneWorld();
        thumbClock_.tick();
        thumbAsset_ = thumbQueue_.front();
        thumbFrame_ = 0;
    }
    std::vector<uint32_t> rgba;
    uint32_t cw = 0, ch = 0;
    if (renderer_.takeCapture(rgba, cw, ch)) {
        storeThumbnail(thumbAsset_, rgba, cw, ch);
        thumbQueue_.erase(thumbQueue_.begin());
        thumbFrame_ = 0;
        if (thumbQueue_.empty()) {
            thumbAsset_ = -1;
            scene_.reset();
            world_.reset();
            camera_ = {};
            select(0);
            renderer_.uploadUiImages(thumbAtlas_);
            saveThumbnails();
            logInfo("Editor: {} thumbnails rendered in {:.0f} ms", thumbTotal_, thumbClock_.tick() * 1000.0f);
            runWaiting();
            return;
        }
        thumbAsset_ = thumbQueue_.front();
    }
    if (thumbFrame_ == 0) stageThumbnail(thumbAsset_);
    if (++thumbFrame_ == kThumbFrames) renderer_.requestCapture();
}

void Editor::writeThumbnailSheet(const std::string& path) const {
    const uint32_t n = HudRenderer::kImageAtlasSize, rowSize = n * 3;
    std::string file(54 + (size_t)rowSize * n, '\0');
    auto put32 = [&](size_t at, uint32_t v) { std::memcpy(&file[at], &v, 4); };
    file[0] = 'B';
    file[1] = 'M';
    put32(2, (uint32_t)file.size());
    put32(10, 54);
    put32(14, 40);
    put32(18, n);
    put32(22, n);
    file[26] = 1;
    file[28] = 24;
    for (uint32_t y = 0; y < n; ++y)
        for (uint32_t x = 0; x < n; ++x) {
            const uint32_t c = thumbAtlas_[(size_t)(n - 1 - y) * n + x];
            char* d = &file[54 + (size_t)y * rowSize + x * 3];
            d[0] = (char)(c >> 16);
            d[1] = (char)(c >> 8);
            d[2] = (char)c;
        }
    std::ofstream(path, std::ios::binary) << file;
}
