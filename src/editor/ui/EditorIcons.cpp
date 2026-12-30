// Icons of the editor – see EditorIcons.h.
#include "editor/ui/EditorIcons.h"

#include <algorithm>
#include <array>
#include <cmath>

#include "core/Log.h"
#include "editor/Editor.h"
#include "renderer/passes/HudRenderer.h"

namespace {

// The files of assets/icons, embedded by CMake as lists of numbers (cmake/EmbedText.cmake)
const char kChevronDown[] = {
#include "icon-chevron-down.svg.inc"
};
const char kMinimize[] = {
#include "icon-window-minimize.svg.inc"
};
const char kMaximize[] = {
#include "icon-window-maximize.svg.inc"
};
const char kRestore[] = {
#include "icon-window-restore.svg.inc"
};
const char kClose[] = {
#include "icon-close.svg.inc"
};
const char kSave[] = {
#include "icon-save.svg.inc"
};
const char kPlay[] = {
#include "icon-play.svg.inc"
};
const char kProjects[] = {
#include "icon-projects.svg.inc"
};
const char kProject[] = {
#include "icon-project.svg.inc"
};
const char kFolder[] = {
#include "icon-folder.svg.inc"
};
const char kOptions[] = {
#include "icon-options.svg.inc"
};
const char kQuit[] = {
#include "icon-quit.svg.inc"
};
const char kRune[] = {
#include "icon-rune.svg.inc"
};
const char kScript[] = {
#include "icon-script.svg.inc"
};
const char kScene[] = {
#include "icon-scene.svg.inc"
};
const char kTemplate[] = {
#include "icon-template.svg.inc"
};
const char kTranslation[] = {
#include "icon-translation.svg.inc"
};
const char kCharacter[] = {
#include "icon-character.svg.inc"
};
const char kCamera[] = {
#include "icon-camera.svg.inc"
};
const char kScreen[] = {
#include "icon-screen.svg.inc"
};
const char kChevronRight[] = {
#include "icon-chevron-right.svg.inc"
};
const char kEye[] = {
#include "icon-eye.svg.inc"
};
const char kEyeOff[] = {
#include "icon-eye-off.svg.inc"
};
const char kLock[] = {
#include "icon-lock.svg.inc"
};
const char kSearch[] = {
#include "icon-search.svg.inc"
};
const char kPrefab[] = {
#include "icon-prefab.svg.inc"
};
const char kModel[] = {
#include "icon-model.svg.inc"
};
const char kCrosshair[] = {
#include "icon-crosshair.svg.inc"
};
const char kCheck[] = {
#include "icon-check.svg.inc"
};
const char kGroup[] = {
#include "icon-group.svg.inc"
};
const char kVolume[] = {
#include "icon-volume.svg.inc"
};
const char kTree[] = {
#include "icon-tree.svg.inc"
};
const char kLight[] = {
#include "icon-light.svg.inc"
};
const char kSpawn[] = {
#include "icon-spawn.svg.inc"
};
const char kRock[] = {
#include "icon-rock.svg.inc"
};
const char kWall[] = {
#include "icon-wall.svg.inc"
};
const char kRoad[] = {
#include "icon-road.svg.inc"
};
const char kStar[] = {
#include "icon-star.svg.inc"
};
const char kCrystal[] = {
#include "icon-crystal.svg.inc"
};
const char kHouse[] = {
#include "icon-house.svg.inc"
};
const char kCone[] = {
#include "icon-cone.svg.inc"
};
const char kStop[] = {
#include "icon-stop.svg.inc"
};
const char kSound[] = {
#include "icon-sound.svg.inc"
};
const char kImage[] = {
#include "icon-image.svg.inc"
};

const char kGroundBrush[] = {
#include "icon-ground-brush.svg.inc"
};
const char kGroundLine[] = {
#include "icon-ground-line.svg.inc"
};
const char kGroundShape[] = {
#include "icon-ground-shape.svg.inc"
};
const char kGroundFill[] = {
#include "icon-ground-fill.svg.inc"
};
const char kGroundSmooth[] = {
#include "icon-ground-smooth.svg.inc"
};
const char kGroundRough[] = {
#include "icon-ground-rough.svg.inc"
};
const char kGroundSelect[] = {
#include "icon-ground-select.svg.inc"
};
const char kGroundClean[] = {
#include "icon-ground-clean.svg.inc"
};

struct Source {
    const char* name; // for the log
    const char* svg;
};
// In the order of the enum Icon
constexpr std::array<Source, (size_t)Icon::Count> kSources = {{
    {"chevron-down", kChevronDown},
    {"window-minimize", kMinimize},
    {"window-maximize", kMaximize},
    {"window-restore", kRestore},
    {"close", kClose},
    {"save", kSave},
    {"play", kPlay},
    {"projects", kProjects},
    {"project", kProject},
    {"folder", kFolder},
    {"options", kOptions},
    {"quit", kQuit},
    {"rune", kRune},
    {"script", kScript},
    {"scene", kScene},
    {"template", kTemplate},
    {"translation", kTranslation},
    {"character", kCharacter},
    {"camera", kCamera},
    {"screen", kScreen},
    {"chevron-right", kChevronRight},
    {"eye", kEye},
    {"eye-off", kEyeOff},
    {"lock", kLock},
    {"search", kSearch},
    {"prefab", kPrefab},
    {"model", kModel},
    {"crosshair", kCrosshair},
    {"check", kCheck},
    {"group", kGroup},
    {"volume", kVolume},
    {"tree", kTree},
    {"light", kLight},
    {"spawn", kSpawn},
    {"rock", kRock},
    {"wall", kWall},
    {"road", kRoad},
    {"star", kStar},
    {"crystal", kCrystal},
    {"house", kHouse},
    {"cone", kCone},
    {"stop", kStop},
    {"sound", kSound},
    {"image", kImage},
    {"ground-brush", kGroundBrush},
    {"ground-line", kGroundLine},
    {"ground-shape", kGroundShape},
    {"ground-fill", kGroundFill},
    {"ground-smooth", kGroundSmooth},
    {"ground-rough", kGroundRough},
    {"ground-select", kGroundSelect},
    {"ground-clean", kGroundClean},
}};

// Place in the image atlas: the strip below the thumbnails (from kIconStripTop), one cell per icon – first all small,
// then the large ones. An icon is at most kIconCell - 2 pixels large, so a transparent border stays around it.
// Large only those that are shown large (cards of the asset browser): the strip has no room for all of them twice
constexpr int  kIconCell = 64;
constexpr int  kIconsPerRow = (int)HudRenderer::kImageAtlasSize / kIconCell;
constexpr Icon kLargeIcons[] = {Icon::Folder,  Icon::Project, Icon::Rune,   Icon::Script, Icon::Scene, Icon::Template, Icon::Character,
                                Icon::Camera,  Icon::Screen,     Icon::Prefab, Icon::Model, Icon::Group,    Icon::Volume,
                                Icon::Crystal, Icon::Rock,   Icon::Sound,  Icon::Image};
static_assert((int)Icon::Count + (int)std::size(kLargeIcons) <=
                  kIconsPerRow * ((kPreviewStripTop - kIconStripTop) / kIconCell),
              "the strip of the atlas holds every icon small and the large ones");

// Number of the large picture of an icon, -1 = it has none
int largeIndex(Icon which) {
    for (size_t i = 0; i < std::size(kLargeIcons); ++i)
        if (kLargeIcons[i] == which) return (int)i;
    return -1;
}

void cellOf(Icon which, bool large, int& x, int& y) {
    const int index = large ? (int)Icon::Count + largeIndex(which) : (int)which;
    x = (index % kIconsPerRow) * kIconCell;
    y = kIconStripTop + (index / kIconsPerRow) * kIconCell;
}

} // namespace

const SvgIcon& editorIcon(Icon which) {
    static const std::array<SvgIcon, (size_t)Icon::Count> icons = [] {
        std::array<SvgIcon, (size_t)Icon::Count> all;
        for (size_t i = 0; i < all.size(); ++i) {
            all[i] = parseSvgIcon(kSources[i].svg);
            if (!all[i].problem.empty()) logInfo("Editor: icon {}: {}", kSources[i].name, all[i].problem);
        }
        return all;
    }();
    return icons[(size_t)which];
}

Icon Editor::kindIcon(AssetKind kind) {
    switch (kind) {
    case AssetKind::Group: return Icon::Group;
    case AssetKind::Tree: return Icon::Tree;
    case AssetKind::Banner:
    case AssetKind::ModelFile: return Icon::Model;
    case AssetKind::Light: return Icon::Light;
    case AssetKind::Spawn: return Icon::Spawn;
    case AssetKind::Resource: return Icon::Rock;
    case AssetKind::Crystal:
    case AssetKind::Structure: return Icon::Crystal;
    case AssetKind::EnemySpawn: return Icon::House;
    case AssetKind::Marker:
    case AssetKind::Enemy: return Icon::Template;
    case AssetKind::Block:
    case AssetKind::Shape: return Icon::Project; // (a plain body: the cube)
    case AssetKind::Pickup: return Icon::Star;
    case AssetKind::Volume:
    case AssetKind::Fog: return Icon::Volume; // (a box, like a volume)
    case AssetKind::Road:
    case AssetKind::RoadPoint: return Icon::Road;
    case AssetKind::Loose: return Icon::Cone;
    }
    return Icon::Project;
}

// The icons in the pixel size the interface has right now, into their strip of the atlas: white, the coverage as
// alpha (the overlay multiplies the tint onto it). Only does something when the size has changed – the window was
// resized or the option "Interface size" set; true = the atlas must be uploaded
bool Editor::rasterizeIcons() {
    const int smallPx = std::clamp((int)std::lround(kIconSize * s()), 8, kIconCell - 2);
    if (smallPx == iconPx_ || thumbAtlas_.empty()) return false;
    iconPx_ = smallPx;
    iconLargePx_ = std::clamp((int)std::lround(kIconLargeSize * s()), 8, kIconCell - 2);
    const size_t stride = HudRenderer::kImageAtlasSize;
    for (int k = 0; k < (int)Icon::Count + (int)std::size(kLargeIcons); ++k) {
        const bool large = k >= (int)Icon::Count;
        const int i = large ? (int)kLargeIcons[k - (int)Icon::Count] : k;
        const int size = large ? iconLargePx_ : iconPx_;
        int cellX, cellY;
        cellOf((Icon)i, large, cellX, cellY);
        // White also where nothing is covered: the texture filter would otherwise mix black into the edges
        for (int y = 0; y < kIconCell; ++y)
            std::fill_n(&thumbAtlas_[(size_t)(cellY + y) * stride + (size_t)cellX], kIconCell, 0x00FFFFFFu);
        const std::vector<uint8_t> cover = rasterizeSvgIcon(editorIcon((Icon)i), size);
        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x)
                thumbAtlas_[(size_t)(cellY + 1 + y) * stride + (size_t)(cellX + 1 + x)] =
                    0x00FFFFFFu | ((uint32_t)cover[(size_t)y * (size_t)size + (size_t)x] << 24);
    }
    return true;
}

// Drawn pixel for pixel as rasterized (at whole pixels), therefore sharp
void Editor::icon(Icon which, float x, float y, uint32_t color, bool large) {
    if (iconPx_ <= 0) return;
    if (large && largeIndex(which) < 0) { // no large picture of it: the small one, in the middle of that place
        const float inset = (float)(iconLargePx_ - iconPx_) * 0.5f;
        x += inset, y += inset;
        large = false;
    }
    int cellX, cellY;
    cellOf(which, large, cellX, cellY);
    const float atlas = (float)HudRenderer::kImageAtlasSize, size = (float)(large ? iconLargePx_ : iconPx_);
    const float u = (float)(cellX + 1) / atlas, v = (float)(cellY + 1) / atlas;
    overlay_->image(std::round(x), std::round(y), size, size, u, v, u + size / atlas, v + size / atlas, color);
}

void Editor::iconCentered(Icon which, float centerX, float centerY, uint32_t color, bool large) {
    const float size = (float)(large ? iconLargePx_ : iconPx_);
    icon(which, centerX - size * 0.5f, centerY - size * 0.5f, color, large);
}
