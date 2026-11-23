// Icons of the editor – see EditorIcons.h.
#include "editor/EditorIcons.h"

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
}};

// Place in the image atlas: the strip below the thumbnails (from kIconStripTop), one cell per icon. An icon is at
// most kIconCell - 2 pixels large, so a transparent border stays around it
constexpr int kIconCell = 64;
constexpr int kIconsPerRow = (int)HudRenderer::kImageAtlasSize / kIconCell;

void cellOf(Icon which, int& x, int& y) {
    x = ((int)which % kIconsPerRow) * kIconCell;
    y = kIconStripTop + ((int)which / kIconsPerRow) * kIconCell;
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
    const int size = std::clamp((int)std::lround(kIconSize * s()), 8, kIconCell - 2);
    if (size == iconPx_ || thumbAtlas_.empty()) return false;
    iconPx_ = size;
    const size_t stride = HudRenderer::kImageAtlasSize;
    for (int i = 0; i < (int)Icon::Count; ++i) {
        int cellX, cellY;
        cellOf((Icon)i, cellX, cellY);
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
void Editor::icon(Icon which, float x, float y, uint32_t color) {
    if (iconPx_ <= 0) return;
    int cellX, cellY;
    cellOf(which, cellX, cellY);
    const float atlas = (float)HudRenderer::kImageAtlasSize, size = (float)iconPx_;
    const float u = (float)(cellX + 1) / atlas, v = (float)(cellY + 1) / atlas;
    overlay_.image(std::round(x), std::round(y), size, size, u, v, u + size / atlas, v + size / atlas, color);
}

void Editor::iconCentered(Icon which, float centerX, float centerY, uint32_t color) {
    icon(which, centerX - iconSize() * 0.5f, centerY - iconSize() * 0.5f, color);
}
