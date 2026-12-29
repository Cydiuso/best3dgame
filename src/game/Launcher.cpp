// The engine's own main menu shows no world: its backdrop, the pictures of the projects and the start page with the
// last played worlds and the projects as cards.

#include "game/Launcher.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <format>
#include <fstream>

#include "core/Text.h"
#include "game/Game.h"
#include "logic/Project.h"
#include "math/Noise.h"
#include "renderer/Renderer.h"
#include "renderer/image/ImageFile.h"
#include "renderer/overlay/Overlay.h"
#include "renderer/passes/HudRenderer.h"

void shrinkPicture(const uint32_t* rgba, int stride, int x, int y, int w, int h, uint32_t* to, int toStride, int cellW, int cellH) {
    if (w <= 0 || h <= 0) return;
    const float aspect = (float)cellW / (float)cellH;
    int cw = w, ch = h;
    if ((float)w / (float)h > aspect) cw = std::max(1, (int)((float)h * aspect));
    else ch = std::max(1, (int)((float)w / aspect));
    x += (w - cw) / 2;
    y += (h - ch) / 2;
    for (int ty = 0; ty < cellH; ++ty)
        for (int tx = 0; tx < cellW; ++tx) {
            const int sx0 = x + tx * cw / cellW, sx1 = std::max(sx0 + 1, x + (tx + 1) * cw / cellW);
            const int sy0 = y + ty * ch / cellH, sy1 = std::max(sy0 + 1, y + (ty + 1) * ch / cellH);
            uint32_t sum[3] = {}, count = 0;
            for (int sy = sy0; sy < sy1; ++sy)
                for (int sx = sx0; sx < sx1; ++sx) {
                    const uint32_t c = rgba[(size_t)sy * (size_t)stride + (size_t)sx];
                    sum[0] += c & 0xFF, sum[1] += (c >> 8) & 0xFF, sum[2] += (c >> 16) & 0xFF;
                    ++count;
                }
            to[(size_t)ty * (size_t)toStride + (size_t)tx] =
                (sum[0] / count) | ((sum[1] / count) << 8) | ((sum[2] / count) << 16) | 0xFF000000u;
        }
}

bool writeProjectPicture(const std::filesystem::path& file, const uint32_t* rgba, int stride, int x, int y, int w, int h) {
    constexpr uint32_t kW = 320, kH = 180, kRow = (kW * 3 + 3) & ~3u;
    if (w <= 0 || h <= 0) return false;
    std::vector<uint32_t> small((size_t)kW * kH);
    shrinkPicture(rgba, stride, x, y, w, h, small.data(), kW, kW, kH);
    std::string bmp(54 + (size_t)kRow * kH, '\0'); // 24 bits, rows from the bottom
    auto put32 = [&](size_t at, uint32_t v) { std::memcpy(&bmp[at], &v, 4); };
    bmp[0] = 'B', bmp[1] = 'M';
    put32(2, (uint32_t)bmp.size());
    put32(10, 54);
    put32(14, 40);
    put32(18, kW);
    put32(22, kH);
    bmp[26] = 1, bmp[28] = 24;
    for (uint32_t row = 0; row < kH; ++row)
        for (uint32_t col = 0; col < kW; ++col) {
            const uint32_t c = small[(size_t)(kH - 1 - row) * kW + col];
            char* d = &bmp[54 + (size_t)row * kRow + col * 3];
            d[0] = (char)(c >> 16), d[1] = (char)(c >> 8), d[2] = (char)c;
        }
    std::error_code ec;
    std::filesystem::create_directories(file.parent_path(), ec);
    std::ofstream out(file, std::ios::binary);
    out << bmp;
    return (bool)out;
}

namespace {

// Places in the image atlas (texels): the backdrop on top, below it a sharp and a soft copy of each picture
constexpr int kAtlas = (int)HudRenderer::kImageAtlasSize;
constexpr int kBackdropW = 512, kBackdropH = 288;
constexpr int kSharpW = 384, kSharpH = 216, kSharpTop = 296, kSharpPerRow = kAtlas / kSharpW;
constexpr int kSoftW = 96, kSoftH = 54, kSoftTop = 1808, kSoftPerRow = kAtlas / kSoftW;
constexpr int kPictures = kSharpPerRow * ((kSoftTop - kSharpTop) / kSharpH); // more projects: painted cards

uint32_t texel(float r, float g, float b) { // 0..255 per channel
    auto byte = [](float v) { return (uint32_t)std::clamp(v + 0.5f, 0.0f, 255.0f); };
    return byte(r) | byte(g) << 8 | byte(b) << 16 | 0xFF000000u;
}

// The backdrop: deep blue-green at the top into a warm dusk brown, a few large soft glows, the whole brushed with
// noise like a painted ground. No horizon, no thing: it belongs to no genre
void paintBackdrop(std::vector<uint32_t>& atlas) {
    struct Color {
        float r, g, b;
    };
    struct Glow {
        float x, y, radius; // in units of the picture's height
        Color color;
    };
    constexpr Color kTop{20, 28, 40}, kBottom{30, 22, 20};
    constexpr Glow kGlows[] = {{1.45f, 0.22f, 0.60f, {50, 78, 92}},   // blue-green
                               {0.95f, 0.78f, 0.55f, {86, 56, 78}},   // violet
                               {1.62f, 0.92f, 0.45f, {142, 94, 48}},  // gold
                               {0.20f, 0.30f, 0.70f, {34, 52, 60}}};
    for (int y = 0; y < kBackdropH; ++y)
        for (int x = 0; x < kBackdropW; ++x) {
            const float u = (float)x / (float)kBackdropH, v = (float)y / (float)kBackdropH;
            // Brush strokes: the glows are read at places bent by noise, slanted and stretched
            const float along = u * 0.94f + v * 0.34f, across = v * 0.94f - u * 0.34f;
            const float bend = fbm(along * 2.2f, across * 5.0f, 4, 7) - 0.5f;
            const float bend2 = fbm(along * 3.0f + 31.0f, across * 7.0f, 4, 19) - 0.5f;
            Color c{std::lerp(kTop.r, kBottom.r, v), std::lerp(kTop.g, kBottom.g, v), std::lerp(kTop.b, kBottom.b, v)};
            for (const Glow& glow : kGlows) {
                const float dx = u + bend * 0.55f - glow.x, dy = v + bend2 * 0.45f - glow.y;
                const float weight = std::exp(-(dx * dx + dy * dy) / (glow.radius * glow.radius * 0.35f));
                c.r = std::lerp(c.r, glow.color.r, weight * 0.85f);
                c.g = std::lerp(c.g, glow.color.g, weight * 0.85f);
                c.b = std::lerp(c.b, glow.color.b, weight * 0.85f);
            }
            const float grain = 1.0f + (fbm(along * 14.0f, across * 46.0f, 3, 3) - 0.5f) * 0.16f;
            const float edge = std::hypot((float)x / (float)kBackdropW - 0.5f, v - 0.5f); // 0 middle, 0.7 corner
            const float shade = grain * (1.0f - std::max(0.0f, edge - 0.25f) * 0.75f);
            atlas[(size_t)y * kAtlas + (size_t)x] = texel(c.r * shade, c.g * shade, c.b * shade);
        }
}

void fillCell(std::vector<uint32_t>& atlas, int atX, int atY, int cellW, int cellH, const ImageFile& image) {
    shrinkPicture((const uint32_t*)image.pixels.data(), image.width, 0, 0, image.width, image.height,
                  atlas.data() + (size_t)atY * kAtlas + (size_t)atX, kAtlas, cellW, cellH);
}

// Box blur of a cell, a few times over: close to a Gaussian, so the picture stays soft when drawn over the screen
void blurCell(std::vector<uint32_t>& atlas, int atX, int atY, int w, int h) {
    constexpr int kReach = 3, kPasses = 2; // texels to each side
    std::vector<uint32_t> source((size_t)w * (size_t)h);
    for (int pass = 0; pass < kPasses * 2; ++pass) {
        const bool across = pass % 2 == 0;
        for (int y = 0; y < h; ++y)
            std::memcpy(&source[(size_t)(y * w)], &atlas[(size_t)(atY + y) * kAtlas + (size_t)atX], (size_t)w * 4);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                float sum[3] = {};
                for (int d = -kReach; d <= kReach; ++d) {
                    const int sx = across ? std::clamp(x + d, 0, w - 1) : x, sy = across ? y : std::clamp(y + d, 0, h - 1);
                    const uint32_t c = source[(size_t)(sy * w + sx)];
                    sum[0] += (float)(c & 0xFF), sum[1] += (float)(c >> 8 & 0xFF), sum[2] += (float)(c >> 16 & 0xFF);
                }
                constexpr float kCount = 2 * kReach + 1;
                atlas[(size_t)(atY + y) * kAtlas + (size_t)(atX + x)] = texel(sum[0] / kCount, sum[1] / kCount, sum[2] / kCount);
            }
    }
}

// A rectangle of the atlas (texels) that fills x, y, w, h: its middle cut to that shape
void atlasImage(Overlay& o, float x, float y, float w, float h, int atX, int atY, int cellW, int cellH, uint32_t tint) {
    float u0 = (float)atX + 0.5f, v0 = (float)atY + 0.5f, du = (float)cellW - 1.0f, dv = (float)cellH - 1.0f;
    const float wanted = w / std::max(h, 1.0f), has = du / dv;
    if (wanted > has) {
        const float cut = dv * (1.0f - has / wanted);
        v0 += cut * 0.5f, dv -= cut;
    } else {
        const float cut = du * (1.0f - wanted / has);
        u0 += cut * 0.5f, du -= cut;
    }
    const float n = (float)kAtlas;
    o.image(x, y, w, h, u0 / n, v0 / n, (u0 + du) / n, (v0 + dv) / n, tint);
}

// The colors of a project without a picture: dark below, lighter above, chosen by its name (0xRRGGBB)
struct Pair {
    uint32_t top, bottom;
};
Pair colorsOf(std::string_view name) {
    static constexpr Pair kPairs[] = {{0x4A6478, 0x1C2632}, {0x4E6F5C, 0x17261F}, {0x93603F, 0x2E1B14},
                                      {0x6F5478, 0x241A2C}, {0x8C7440, 0x2C2314}, {0x536A8C, 0x1A2036},
                                      {0x844A52, 0x2A161C}, {0x6C7442, 0x202312}};
    uint32_t hash = 2166136261u;
    for (const char c : name) hash = (hash ^ (uint8_t)c) * 16777619u;
    return kPairs[hash % std::size(kPairs)];
}

// The first letter of each of up to two words (UTF-8)
std::string initialsOf(std::string_view name) {
    std::string initials;
    bool wordStart = true;
    int count = 0;
    for (size_t i = 0; i < name.size() && count < 2; ++i) {
        if (name[i] == ' ' || name[i] == '_' || name[i] == '-') {
            wordStart = true;
        } else if (wordStart) {
            size_t end = i + 1;
            while (end < name.size() && ((unsigned char)name[end] & 0xC0) == 0x80) ++end;
            initials += name.substr(i, end - i);
            wordStart = false;
            ++count;
        }
    }
    return initials;
}

} // namespace

void LauncherArt::refresh(Renderer& renderer, std::vector<WorldInfo> worlds) {
    std::ranges::stable_sort(worlds, std::ranges::greater{}, &WorldInfo::lastPlayed);

    // Own projects first, then the built-in examples - and before both those played last
    std::vector<std::string> all;
    for (const std::string& name : listProjects())
        if (!findExample(name)) all.push_back(name);
    for (const ExampleProject& example : exampleProjects()) all.push_back(example.name);
    projects_.clear();
    recent_.clear();
    for (const WorldInfo& world : worlds) {
        if (world.lastPlayed.empty()) continue;
        const std::string_view project = projectOfWorld(world.settings, world.project);
        if (!project.empty() && std::ranges::find(all, project) == all.end()) continue; // (its project is gone)
        recent_.push_back(world);
        if (!project.empty() && std::ranges::find(projects_, project) == projects_.end()) projects_.emplace_back(project);
    }
    for (const std::string& name : all)
        if (std::ranges::find(projects_, name) == projects_.end()) projects_.push_back(name);

    std::vector<uint32_t> atlas((size_t)kAtlas * kAtlas, 0xFF000000u);
    paintBackdrop(atlas);
    pictures_.clear();
    for (const std::string& name : projects_) {
        if ((int)pictures_.size() >= kPictures) break;
        const ImageFile image = decodeImageFile(projectPicture(name), 4);
        if (!image.valid()) continue;
        const int cell = (int)pictures_.size();
        const int softX = (cell % kSoftPerRow) * kSoftW, softY = kSoftTop + (cell / kSoftPerRow) * kSoftH;
        fillCell(atlas, (cell % kSharpPerRow) * kSharpW, kSharpTop + (cell / kSharpPerRow) * kSharpH, kSharpW, kSharpH, image);
        fillCell(atlas, softX, softY, kSoftW, kSoftH, image);
        blurCell(atlas, softX, softY, kSoftW, kSoftH);
        pictures_.push_back(name);
    }
    renderer.uploadUiImages(atlas);
    fresh_ = true;
}

int LauncherArt::cellOf(std::string_view project) const {
    const auto at = std::ranges::find(pictures_, project);
    return at == pictures_.end() ? -1 : (int)(at - pictures_.begin());
}

void LauncherArt::drawBackdrop(Overlay& o, float w, float h, std::string_view project) const {
    atlasImage(o, 0, 0, w, h, 0, 0, kBackdropW, kBackdropH, 0xFFFFFFFF);
    if (project.empty()) return;
    if (const int cell = cellOf(project); cell >= 0) { // dimmed: the pages on top stay readable
        atlasImage(o, 0, 0, w, h, (cell % kSoftPerRow) * kSoftW, kSoftTop + (cell / kSoftPerRow) * kSoftH, kSoftW, kSoftH,
                   0xB0B0B0A0);
    } else {
        o.gradientV(0, 0, w, h, colorsOf(project).top << 8 | 0x38, colorsOf(project).bottom << 8 | 0x70);
    }
}

void LauncherArt::drawPicture(Overlay& o, float x, float y, float w, float h, std::string_view project) const {
    if (const int cell = cellOf(project); cell >= 0) {
        atlasImage(o, x, y, w, h, (cell % kSharpPerRow) * kSharpW, kSharpTop + (cell / kSharpPerRow) * kSharpH, kSharpW,
                   kSharpH, 0xFFFFFFFF);
        return;
    }
    const Pair colors = colorsOf(project);
    o.gradientV(x, y, w, h, colors.top << 8 | 0xFF, colors.bottom << 8 | 0xFF);
    const std::string initials = initialsOf(project);
    const float size = h / Overlay::lineHeight(1) * 0.55f;
    o.textCentered(x + w * 0.5f, y + (h - Overlay::lineHeight(size)) * 0.5f, initials, 0xF2EBDDB0, size, true,
                   FontStyle::Title);
}

// ---------------------------------------------------------------------------
// The pages of the engine's menu
// ---------------------------------------------------------------------------
bool Game::launcherShown() const {
    return !title_ && !embedded_ &&
           (screen_ == Screen::MainMenu || screen_ == Screen::Worlds || screen_ == Screen::NewWorld ||
            screen_ == Screen::Connecting);
}

// A card of the start page: a button (frame, focus and click) with the picture of the project and lines of text on it
bool Game::launcherCard(const std::string& label, const std::string& detail, std::string_view project, float x, float y,
                        float w, float h) {
    const float s = uiScale(), inset = 3 * s, lh = Overlay::lineHeight(s);
    Overlay& o = overlay_;
    const bool clicked = ui_.button(label, x, y, w, h);
    const float strip = (detail.empty() ? lh : 2 * lh) + 8 * s, picH = h - 2 * inset - strip;
    art_.drawPicture(o, x + inset, y + inset, w - 2 * inset, picH, project.empty() ? std::string_view(label) : project);
    o.rect(x + inset, y + inset + picH, w - 2 * inset, strip, 0x14100CFF);
    const float tx = x + inset + 6 * s, tw = w - 2 * inset - 12 * s, ty = y + inset + picH + 3 * s;
    o.text(tx, ty, Overlay::fitted(label, tw, s), UiColor::kText, s, true, FontStyle::Bold);
    if (!detail.empty()) o.text(tx, ty + lh, Overlay::fitted(detail, tw, s), UiColor::kTextDim, s);
    return clicked;
}

// Beside the menu column while no page is chosen: the worlds played last (one click continues) and the projects (a
// click starts a new world of one)
Game::StartChoice Game::drawStartPage(const MenuArea& a) {
    const float s = uiScale(), lh = Overlay::lineHeight(s), gap = 12 * s, inset = 3 * s;
    const float W = (float)viewWidth();
    const float w = std::max(a.w, std::min(W - a.x - 40 * s, 920 * s)); // wider than the pages: cards side by side
    Overlay& o = overlay_;
    StartChoice choice;
    ui_.arrowsByPlace();
    float y = a.y;
    auto columns = [&](float cardWidth, int least) { return std::max(least, (int)((w + gap) / (cardWidth * s + gap))); };
    auto cardWidth = [&](int count) { return std::floor((w - gap * (float)(count - 1)) / (float)count); };
    auto cardHeight = [&](float cw, int lines) { return std::round((cw - 2 * inset) * 9 / 16) + (float)lines * lh + 8 * s + 2 * inset; };

    if (const std::vector<WorldInfo>& recent = art_.recent(); !recent.empty()) {
        const int cols = std::min(columns(170, 2), 4);
        const float cw = cardWidth(cols), ch = cardHeight(cw, 2);
        o.text(a.x, y, tr("Continue playing"), UiColor::kAccent, s, true, FontStyle::Bold);
        y += lh + 8 * s;
        for (int i = 0; i < std::min(cols, (int)recent.size()); ++i) {
            const WorldInfo& world = recent[(size_t)i];
            const std::string_view project = projectOfWorld(world.settings, world.project);
            const std::string date = world.lastPlayed.substr(0, 10);
            const std::string detail = project.empty() ? date : std::format("{} · {}", project, date);
            if (launcherCard(pathToUtf8(world.dir.filename()), detail, project, a.x + (float)i * (cw + gap), y, cw, ch))
                choice.world = i;
        }
        y += ch + 20 * s;
    }

    const std::vector<std::string>& projects = art_.projects();
    const int cols = columns(132, 2);
    const float cw = cardWidth(cols), ch = cardHeight(cw, 1), pagerH = 30 * s;
    o.text(a.x, y, tr("Projects"), UiColor::kAccent, s, true, FontStyle::Bold);
    y += lh + 8 * s;
    const float room = a.y + a.h - y;
    int rows = std::max(1, (int)((room + gap) / (ch + gap)));
    if ((int)projects.size() > rows * cols) rows = std::max(1, (int)((room - pagerH) / (ch + gap))); // room for "<" ">"
    const int perPage = rows * cols, pages = std::max(1, ((int)projects.size() + perPage - 1) / perPage);
    projectsPage_ = std::clamp(projectsPage_, 0, pages - 1);
    for (int i = 0; i < perPage && projectsPage_ * perPage + i < (int)projects.size(); ++i) {
        const std::string& name = projects[(size_t)(projectsPage_ * perPage + i)];
        if (launcherCard(name, {}, name, a.x + (float)(i % cols) * (cw + gap), y + (float)(i / cols) * (ch + gap), cw, ch))
            choice.project = name;
    }
    if (pages > 1) {
        const float py = y + (float)rows * (ch + gap), bw = 48 * s;
        if (ui_.button("<", a.x, py, bw, pagerH)) --projectsPage_;
        o.textCentered(a.x + bw + 70 * s, py + (pagerH - lh) * 0.5f, trf("Page {} of {}", projectsPage_ + 1, pages),
                       UiColor::kTextDim, s);
        if (ui_.button(">", a.x + bw + 140 * s, py, bw, pagerH)) ++projectsPage_;
    }
    return choice;
}

void Game::takeStartChoice(const StartChoice& choice) {
    if (choice.world >= 0 && choice.world < (int)art_.recent().size()) {
        const WorldInfo world = art_.recent()[(size_t)choice.world]; // (a copy: playing changes the lists)
        menuProject_ = projectOfWorld(world.settings, world.project);
        worldsPurpose_ = WorldsPurpose::Singleplayer;
        playWorld(world);
    } else if (!choice.project.empty()) {
        openWorlds(WorldsPurpose::Singleplayer);
        openNewWorld();
        newWorldProject_ = menuProject_ = choice.project;
    }
}
