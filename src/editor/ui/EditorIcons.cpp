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
const char kScene[] = {
#include "icon-scene.svg.inc"
};
const char kTemplate[] = {
#include "icon-template.svg.inc"
};
const char kCharacter[] = {
#include "icon-character.svg.inc"
};
const char kCamera[] = {
#include "icon-camera.svg.inc"
};
const char kHud[] = {
#include "icon-hud.svg.inc"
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
    {"scene", kScene},
    {"template", kTemplate},
    {"character", kCharacter},
    {"camera", kCamera},
    {"hud", kHud},
    {"chevron-right", kChevronRight},
    {"eye", kEye},
    {"eye-off", kEyeOff},
    {"lock", kLock},
    {"search", kSearch},
    {"prefab", kPrefab},
    {"model", kModel},
    {"crosshair", kCrosshair},
    {"check", kCheck},
}};

// Place in the image atlas: the strip below the thumbnails (from kIconStripTop), one cell per icon – first all small,
// then all large. An icon is at most kIconCell - 2 pixels large, so a transparent border stays around it
constexpr int kIconCell = 64;
constexpr int kIconsPerRow = (int)HudRenderer::kImageAtlasSize / kIconCell;
static_assert(2 * (int)Icon::Count <= kIconsPerRow * (((int)HudRenderer::kImageAtlasSize - kIconStripTop) / kIconCell),
              "the strip of the atlas holds every icon twice (small and large)");

void cellOf(Icon which, bool large, int& x, int& y) {
    const int index = (int)which + (large ? (int)Icon::Count : 0);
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

// The icons in the pixel size the interface has right now, into their strip of the atlas: white, the coverage as
// alpha (the overlay multiplies the tint onto it). Only does something when the size has changed – the window was
// resized or the option "Interface size" set; true = the atlas must be uploaded
bool Editor::rasterizeIcons() {
    const int smallPx = std::clamp((int)std::lround(kIconSize * s()), 8, kIconCell - 2);
    if (smallPx == iconPx_ || thumbAtlas_.empty()) return false;
    iconPx_ = smallPx;
    iconLargePx_ = std::clamp((int)std::lround(kIconLargeSize * s()), 8, kIconCell - 2);
    const size_t stride = HudRenderer::kImageAtlasSize;
    for (int k = 0; k < 2 * (int)Icon::Count; ++k) {
        const int i = k % (int)Icon::Count;
        const bool large = k >= (int)Icon::Count;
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
