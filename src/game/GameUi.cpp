// UI of the game: main menu, connecting, pause menu, character view and HUD.

#include "platform/Keys.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <string>
#include <vector>

#include "core/Log.h"
#include "core/Text.h"
#include "game/Game.h"
#include "game/CollisionDebug.h"
#include "models/SproutModel.h"

#include "rules/Crafting.h"
#include "ui/ItemIcons.h"
#include "models/PlayerModel.h"
#include "models/TreeModels.h"

namespace {
constexpr float kNameTagRange = 70.0f; // m, farther away the tag disappears in the fog

// The colors of panels and of the texts on them: those of the engine - or, for a page the menu of a project opens
// (the key bindings), those of that menu (Game::drawPauseMenu sets them for the time it draws the page)
struct PageLook {
    float radius = 0;
    uint32_t panel = UiColor::kPanel, border = UiColor::kPanelBorder;
    uint32_t text = UiColor::kText, textDim = UiColor::kTextDim, accent = UiColor::kAccent;
    FontStyle heading = FontStyle::Title; // the serifs belong to the engine's own menu
};
PageLook pageLook;

// Panel with frame, centered
void panel(Overlay& o, float x, float y, float w, float h, float s) {
    if (pageLook.radius > 0) {
        const float radius = pageLook.radius * 2 * s;
        o.roundedRect(x, y, w, h, radius, pageLook.panel);
        o.roundedRect(x, y, w, h, radius, pageLook.border, std::max(1.f, s));
        return;
    }
    o.rect(x, y, w, h, pageLook.panel);
    o.outline(x, y, w, h, std::max(1.0f, s), pageLook.border);
}

uint32_t withAlpha(uint32_t rgba, float alpha) {
    return (rgba & 0xFFFFFF00u) | (uint32_t)std::clamp(alpha * (float)(rgba & 0xFF), 0.0f, 255.0f);
}

uint32_t rgbToRgba(uint32_t rgb, uint32_t alpha = 0xFF) { return (rgb << 8) | alpha; }

// Shorten text to maxWidth pixels and then end it with "..."
std::string fitText(std::string text, float maxWidth, float scale) { return Overlay::fitted(text, maxWidth, scale); }

// Main menu
constexpr uint32_t kSidebar = 0x0E0B08E6; // bar on the left, the scene shimmers through slightly
constexpr float    kPagePadding = 28;     // inner padding of the pages (pixels at scale 1)
constexpr float    kRowHeight = 36;       // height of buttons, fields and setting rows
constexpr float    kMessageHeight = 44;   // message bar below the page

// Wrap text at spaces into lines at most maxWidth pixels wide; returns the height
float wrappedText(Overlay& o, float x, float y, float maxWidth, std::string_view text, uint32_t color, float scale) {
    const float lineStep = Overlay::lineHeight(scale) * 1.3f;
    float cy = y;
    std::string line;
    for (size_t pos = 0; pos <= text.size();) {
        size_t end = text.find(' ', pos);
        if (end == std::string_view::npos) end = text.size();
        const std::string_view word = text.substr(pos, end - pos);
        std::string candidate = line.empty() ? std::string(word) : line + " " + std::string(word);
        if (!line.empty() && Overlay::textWidth(candidate, scale) > maxWidth) {
            o.text(x, cy, line, color, scale);
            cy += lineStep;
            candidate = word;
        }
        line = std::move(candidate);
        pos = end + 1;
    }
    if (!line.empty()) {
        o.text(x, cy, line, color, scale);
        cy += lineStep;
    }
    return cy - y;
}

// Panel of a menu page with a heading and a divider; returns the y position for the content
float pagePanel(Overlay& o, float x, float y, float w, float h, std::string_view title, float s) {
    panel(o, x, y, w, h, s);
    const float m = kPagePadding * s;
    o.text(x + m, y + m - 4 * s, title, pageLook.text, 2 * s, true, pageLook.heading);
    const float lineY = y + m + Overlay::lineHeight(2 * s) + 6 * s;
    o.rect(x + m, lineY, w - 2 * m, std::max(1.0f, s), pageLook.border);
    return lineY + 20 * s;
}

// Heading of a section; returns the y position below it
float sectionTitle(Overlay& o, float x, float y, std::string_view text, float s) {
    o.text(x, y, text, UiColor::kAccent, s, true, FontStyle::Bold);
    return y + Overlay::lineHeight(s) + 8 * s;
}

// World point -> screen pixels; false if behind the camera
bool project(const Mat4& viewProj, const Vec3& p, float width, float height, float& sx, float& sy) {
    const float* m = viewProj.m;
    float x = m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12];
    float y = m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13];
    float w = m[3] * p.x + m[7] * p.y + m[11] * p.z + m[15];
    if (w < 0.1f) return false;
    sx = (x / w * 0.5f + 0.5f) * width;
    sy = (y / w * 0.5f + 0.5f) * height; // Vulkan: y points down
    return true;
}
} // namespace

// UI size: continuous with the window height (720 px = 1) times the setting "Interface size" (formerly in whole steps
// – when switching to fullscreen the UI then suddenly jumped by a third). The menus need an area of 960 x 540 units; so
// the UI never gets larger than the window allows (not even in narrow windows)
// HUD (permanently visible while playing: health, quick bar, info, names, messages): smaller than the menus so it does
// not clutter the scene. Follows the UI size
float Game::hudScale() const { return uiScale() * kHudScale; }

float Game::uiScale() const {
    const float W = (float)viewWidth(), H = (float)viewHeight();
    const float wanted = H / 720.0f * (screenFitsWindow() ? 1.0f : (float)uiScalePercent_ / 100.0f);
    return std::max(0.5f, std::min({wanted, H / 540.0f, W / 960.0f}));
}

// The screen of the game that is played (or whose title is shown) scales itself: the interface size does nothing in it
bool Game::screenFitsWindow() const {
    return screen_ == Screen::Playing ? screenGraph_.fitsWindow() : title_ && titleGraph_.fitsWindow();
}

// Whether the mouse turns the view in what is played, or in the game whose title is shown (without one: maybe)
bool Game::mouseTurnsView() const {
    if (screen_ != Screen::Playing && !title_) return true;
    const PlayStyles& styles = screen_ == Screen::Playing ? playStyles_ : titleStyles_;
    return !styles.screen.pointer && std::ranges::any_of(styles.cameras, [](const CameraStyle& c) {
        return c.view == CameraView::FirstPerson || c.view == CameraView::ThirdPerson;
    });
}

Camera Game::menuCamera() const { return menuSpot_; }

// View distance in m from eye in direction yaw (horizontal) until the terrain rises above the line of sight; at most
// maxDistance.
// Trees do not count – only hills and mountains should not block the view right in front of you.
static float terrainSightDistance(const Terrain& terrain, const Vec3& eye, float yaw, float maxDistance) {
    const Vec3 dir = forwardFromYawPitch(yaw, 0);
    for (float d = 4.0f; d < maxDistance; d *= 1.15f) // steps grow with the distance
        if (terrain.heightAt(eye.x + dir.x * d, eye.z + dir.z * d) > eye.y) return d;
    return maxDistance;
}

void Game::pickMenuSpot() {
    // Random place in the world: not in the pond, not on a steep slope, not inside a trunk; view in the direction with
    // the widest free view (of 8 randomly rotated). Whoever sees far is taken, otherwise the best attempt.
    constexpr float kRange = 600.0f;       // m around the center (what a landscape does not raise to mountains lies there)
    constexpr float kGoodSight = 250.0f;   // m, from here on the view is good enough
    const Terrain& terrain = world_->terrain();
    Camera best;
    if (scene_ && !world_->places().spawns.empty()) { // a map (behind a title): from its first start point, a little
        const MapPlaces::Spawn& at = world_->places().spawns.front(); // behind and above it, looking along it
        if (titleSide_) { // played from the side: as its camera, in front of the play plane (looking along -z)
            best.position = {at.x + 3.0f, std::max(terrain.heightAt(at.x, at.z), at.y) + 2.5f + titleSide_->height,
                             titleSide_->laneZ + titleSide_->distance};
            best.yaw = 0;
            best.pitch = radians(-2.0f);
            best.fovYDegrees = titleSide_->fov;
            menuSpot_ = best;
            return;
        }
        const Vec3 ahead = forwardFromYawPitch(at.yaw, 0);
        const float x = at.x - ahead.x * 6.0f, z = at.z - ahead.z * 6.0f;
        best.position = {x, std::max(terrain.heightAt(x, z), at.y) + kPlayerEyeHeight + 2.5f, z};
        best.yaw = at.yaw;
        best.pitch = -0.18f;
        menuSpot_ = best;
        return;
    }
    float bestSight = -1;
    for (int attempt = 0; attempt < 40 && bestSight < kGoodSight; ++attempt) {
        const Vec3 feet{menuRandom_.range(-kRange, kRange), 0, menuRandom_.range(-kRange, kRange)};
        if (terrain.isUnderWater(feet.x, feet.z) || terrain.normalAt(feet.x, feet.z, 2.0f).y < 0.85f) continue; // ~32°
        // Trees nearby: if the camera stands inside a crown, discard the place; otherwise remember where they block the
        // view (once over all trees per attempt – only when changing the place, not per frame)
        constexpr float kNear = 25.0f; // m
        std::vector<Vec3> nearTrees;   // x, z, crown radius
        bool insideCrown = false;
        for (const Tree& t : world_->trees()) {
            const float dx = t.x - feet.x, dz = t.z - feet.z;
            if (std::abs(dx) > kNear || std::abs(dz) > kNear) continue;
            const float d = std::hypot(dx, dz);
            if (d < t.crownRadius + 1.5f) insideCrown = true;
            if (d < kNear) nearTrees.push_back({t.x, t.z, t.crownRadius});
        }
        if (insideCrown) continue;
        const Vec3 eye{feet.x, terrain.heightAt(feet.x, feet.z) + kPlayerEyeHeight + 0.6f, feet.z};
        const float yaw0 = menuRandom_.range(0, 2 * kPi);
        for (int i = 0; i < 8; ++i) {
            const float yaw = yaw0 + (float)i * (2 * kPi / 8);
            float sight = terrainSightDistance(terrain, eye, yaw, 2000.0f);
            // A near tree in the middle of the picture (crown up to ~15° beside the view axis) shortens the view to its
            // distance
            const Vec3 dir = forwardFromYawPitch(yaw, 0);
            for (const Vec3& t : nearTrees) {
                const float dx = t.x - eye.x, dz = t.y - eye.z;
                const float along = dx * dir.x + dz * dir.z, across = std::abs(dx * dir.z - dz * dir.x);
                if (along > 0 && across < t.z + along * 0.27f) sight = std::min(sight, along);
            }
            if (sight <= bestSight) continue;
            bestSight = sight;
            best.position = eye;
            best.yaw = yaw;
            best.pitch = -0.04f; // slightly downwards so ground and horizon are in the picture
        }
    }
    if (bestSight < 0) best.position = {0, terrain.heightAt(0, 0) + kPlayerEyeHeight + 0.6f, 0}; // emergency: clearing
    menuSpot_ = best;
}

void Game::updateMenuSpot() {
    // Still view, a new place every kMenuSpotSeconds; fade briefly in between (also hides the streaming of grass and
    // shadows after the jump)
    constexpr float kMenuSpotSeconds = 20.0f, kFade = 0.8f; // s
    if (menuSpotWorld_ != world_.get()) { // new world (or start): a place right away, without fading in
        menuSpotWorld_ = world_.get();
        pickMenuSpot();
        menuSpotSince_ = time_ - kFade;
    } else if (time_ - menuSpotSince_ >= kMenuSpotSeconds && !scene_) { // (a map: always its start)
        pickMenuSpot();
        menuSpotSince_ = time_;
    }
    const float t = time_ - menuSpotSince_;
    const float out = scene_ ? 0.0f : 1.0f - (kMenuSpotSeconds - t) / kFade; // (a map stays: no fade to the next)
    const float dark = std::clamp(std::max(1.0f - t / kFade, out), 0.0f, 1.0f);
    if (dark > 0) {
        const float W = (float)viewWidth(), H = (float)viewHeight();
        overlay_.rect(0, 0, W, H, (uint32_t)std::lround(dark * 255.0f)); // black with opacity dark
    }
}

// ---------------------------------------------------------------------------
// Main menu: bar on the left with title and main items, the chosen page on the right (as in most games).
// The world selection for hosting is a subpage of "Multiplayer" in the same frame.
// ---------------------------------------------------------------------------
Game::MenuArea Game::drawMenuFrame(MenuCommand& command) {
    const float s = uiScale();
    const float W = (float)viewWidth(), H = (float)viewHeight();
    Overlay& o = overlay_;

    // Bar on the left, whole pixels wide (otherwise the edge to the scene blurs)
    const float sidebarW = std::round(std::min(std::clamp(W * 0.3f, 320 * s, 440 * s), W * 0.5f));
    o.rect(0, 0, sidebarW, H, kSidebar);

    const float pad = 40 * s, x = pad, w = sidebarW - 2 * pad;
    const float top = std::max(pad, H * 0.1f);
    float y = top;
    o.text(x, y, "best3dgame", UiColor::kText, 3 * s, true, FontStyle::Title);
    y += Overlay::lineHeight(3 * s) + 4 * s;
    o.rect(x, y, w, std::max(1.0f, s), withAlpha(UiColor::kAccent, 0.35f));
    y = std::max(y + 32 * s, H * 0.3f);

    // Main items; the text is flush with the title, the highlight reaches to the edge of the bar
    // World selection and "New world" belong to single player or (when hosting) to multiplayer
    const bool worldsPage = screen_ == Screen::Worlds || screen_ == Screen::NewWorld;
    const bool hostPage = worldsPage && worldsPurpose_ == WorldsPurpose::Host;
    const bool singlePage = worldsPage && worldsPurpose_ == WorldsPurpose::Singleplayer;
    struct Entry {
        std::string_view label;
        MenuCommand command;
        bool        selected;
        float       gapBefore; // distance to the previous entry ("Quit" stands a bit apart)
    };
    const Entry entries[] = {
        {tr("Singleplayer"), MenuCommand::Singleplayer, singlePage, 0},
        {tr("Multiplayer"), MenuCommand::Multiplayer, hostPage || (!worldsPage && menuPage_ == MenuPage::Multiplayer), 0},
        {tr("Character"), MenuCommand::Character, !worldsPage && menuPage_ == MenuPage::Character, 0},
        {tr("Options"), MenuCommand::Options, !worldsPage && menuPage_ == MenuPage::Options, 0},
        {tr("Models"), MenuCommand::Models, false, 0},
        {tr("Quit"), MenuCommand::Quit, false, 20 * s},
    };
    const float itemH = 46 * s, itemX = x - 12 * s;
    for (const Entry& e : entries) {
        y += e.gapBefore;
        if (ui_.menuItem(e.label, itemX, y, sidebarW - itemX, itemH, e.selected)) command = e.command;
        y += itemH + 2 * s;
    }

    // At the bottom: the name you play with (figure, race and side are the project's: chosen in a world)
    const float lh = Overlay::lineHeight(s);
    const float footY = H - pad - lh;
    if (footY > y + 16 * s) o.text(x, footY, fitText(nameInput_, w, s), UiColor::kText, s, true, FontStyle::Bold);

    // Page area on the right; room for a message stays at the bottom (e.g. "Disconnected.")
    const float areaX = sidebarW + 48 * s;
    // (a large interface in a small window needs the whole height: the pages then reach closer to the edges)
    const float margin = H < 640 * s ? 16 * s : top;
    MenuArea area{areaX, margin, std::max(200 * s, std::min(W - areaX - pad, 620 * s)), H - 2 * margin};
    if (!menuMessage_.empty()) area.h -= kMessageHeight * s + 12 * s;
    return area;
}

// The rune of the title or the loading screen did not get to its end: said once, on the title
void Game::tellTitleAbort() {
    const std::string problem = titleGraph_.takeAbort();
    if (problem.empty()) return;
    menuMessage_ = trf("Screen rune: {}", trText(problem));
    menuMessageIsError_ = true;
}

void Game::drawMenuMessage(const MenuArea& area) {
    if (menuMessage_.empty()) return;
    const float s = uiScale(), h = kMessageHeight * s, y = area.y + area.h + 12 * s;
    Overlay& o = overlay_;
    panel(o, area.x, y, area.w, h, s);
    const uint32_t color = menuMessageIsError_ ? UiColor::kError : UiColor::kText;
    o.rect(area.x, y, std::max(2.0f, 3 * s), h, color); // colored border on the left: errors red, otherwise light
    o.text(area.x + 16 * s, y + (h - Overlay::lineHeight(s)) * 0.5f, fitText(menuMessage_, area.w - 32 * s, s), color,
           s);
}

void Game::handleMenuCommand(MenuCommand command) {
    auto openPage = [&](MenuPage page) {
        screen_ = Screen::MainMenu; // also from within the world selection
        menuPage_ = page;
        menuMessage_.clear();
    };
    switch (command) {
    case MenuCommand::None: break;
    case MenuCommand::Singleplayer: openWorlds(WorldsPurpose::Singleplayer); break;
    case MenuCommand::Multiplayer: openPage(MenuPage::Multiplayer); break;
    case MenuCommand::Character: openPage(MenuPage::Character); break;
    case MenuCommand::Options: openPage(MenuPage::Options); break;
    case MenuCommand::Models: openViewer(); break;
    case MenuCommand::Quit: quitGame(); break;
    }
}

void Game::drawFinishedGameNotice(bool waiting) {
    const float s = uiScale(), W = (float)viewWidth(), H = (float)viewHeight();
    const float w = std::min(W - 32 * s, 460 * s), gap = 10 * s, bh = 30 * s, half = (w - gap) * 0.5f;
    const float x = (W - w) * 0.5f, y = H * 0.5f - 60 * s;
    overlay_.rect(0, 0, W, H, UiColor::kPanel | 0xFF);
    overlay_.textCentered(W * 0.5f, y - 60 * s, programName(), UiColor::kText, 2 * s, true, FontStyle::Title);
    ui_.begin(overlay_, window_.input(), window_, s, uiTime_);
    const float by = y + wrappedText(overlay_, x, y, w, menuMessage_, waiting ? UiColor::kText : UiColor::kError, s) + 24 * s;
    const bool again = ui_.button(waiting ? tr("Cancel") : tr("Try again"), x, by, half, bh);
    const bool quit = ui_.button(tr("Quit"), x + half + gap, by, half, bh);
    ui_.end();
    if (again) {
        if (waiting) online_.leave();
        startWithoutTitle();
    }
    else if (quit || window_.input().wasKeyPressed(VK_ESCAPE)) quitGame();
}

void Game::drawMainMenu() {
    if (title_) { // a game started with its project alone: the project draws its first screen
        drawTitleScreen();
        return;
    }
    if (finishedGame()) { // (it has no start page: leaving its match is leaving the game)
        if (online_.joining()) drawFinishedGameNotice(true);
        else if (options_.joinLobby != 0) { // started by an invitation, but the service is not there: a match of one's own
            options_.joinLobby = 0;
            startWithoutTitle();
        }
        else if (menuMessage_.empty() || !menuMessageIsError_) quitGame();
        else drawFinishedGameNotice(false);
        return;
    }
    drawBackdrop({});
    ui_.begin(overlay_, window_.input(), window_, uiScale(), uiTime_);
    MenuCommand command = MenuCommand::None;
    StartChoice start;
    const MenuArea area = drawMenuFrame(command);
    switch (menuPage_) {
    case MenuPage::None:
        if (launcherShown()) start = drawStartPage(area);
        break;
    case MenuPage::Multiplayer: drawMultiplayerPage(area); break;
    case MenuPage::Character: drawCharacterPage(area); break;
    case MenuPage::Options: drawOptionsPage(area); break;
    }
    ui_.end();
    drawMenuMessage(area);

    // Only act after ui_.end(): starting switches the screen
    if (command != MenuCommand::None) handleMenuCommand(command);
    else if (window_.input().wasKeyPressed(VK_ESCAPE)) menuPage_ = MenuPage::None;
    else takeStartChoice(start);
}

// ---------------------------------------------------------------------------
// Model viewer: scene as in the game, a control panel on the right (src/game/ModelViewer.h)
// ---------------------------------------------------------------------------
void Game::openViewer() {
    screen_ = Screen::Viewer;
    menuMessage_.clear();
    viewer_.open(*world_);
}

Game::MenuArea Game::viewerPanel() const {
    const float s = uiScale(), W = (float)viewWidth(), H = (float)viewHeight();
    const float pad = 20 * s, w = std::min(380 * s, W * 0.42f);
    return {W - w - pad, pad, w, H - 2 * pad};
}

Game::MenuArea Game::viewerViewPanel() const {
    const float s = uiScale(), W = (float)viewWidth(), H = (float)viewHeight();
    const float pad = 20 * s, w = std::min(340 * s, W * 0.4f);
    const float h = kPagePadding * s * 2 + kRowHeight * s * 5 + 4 * 4 * s + Overlay::lineHeight(s) + 4 * s;
    return {pad, H - pad - h, w, h};
}

void Game::drawViewer() {
    ui_.begin(overlay_, window_.input(), window_, uiScale(), uiTime_);
    const float s = uiScale(), m = kPagePadding * s, bh = kRowHeight * s, lh = Overlay::lineHeight(s);
    const float row = bh + 4 * s;
    Overlay& o = overlay_;
    ModelViewer& v = viewer_;
    if (!v.showUi) { // only the model: H brings back the panels, Esc goes further back into the menu
        ui_.end();
        if (window_.input().wasKeyPressed(VK_ESCAPE)) screen_ = Screen::MainMenu;
        return;
    }

    // Right: what is shown
    const MenuArea a = viewerPanel();
    const float x = a.x + m, w = a.w - 2 * m;
    float cy = pagePanel(o, a.x, a.y, a.w, a.h, tr("Models"), s);
    // Integer index n values further, wrapping around (for the choice rows with arrows)
    auto wrap = [](int index, int step, int count) { return ((index + step) % count + count) % count; };
    if (int d = ui_.choice(tr("Model"), tr(ModelViewer::subjectName(v.subject)), x, cy, w, bh)) v.nextSubject(d);
    cy += row + 8 * s;

    switch (v.subject) {
    case ModelViewer::Subject::Figure: {
        if (int d = ui_.choice(tr("Figure"), v.figure().name.empty() ? tr("Neutral figure") : v.figure().name, x, cy, w, bh))
            v.nextFigure(d);
        cy += row;
        if (int d = ui_.choice(tr("Animation"), tr(ModelViewer::animationName(v.animation)), x, cy, w, bh))
            v.animation = (ModelViewer::Animation)wrap((int)v.animation, d, ModelViewer::kAnimationCount);
        cy += row;
        if (int d = ui_.choice(tr("Color variant"), trf("{} of {}", v.look % kPlayerColorCount + 1, kPlayerColorCount),
                               x, cy, w, bh))
            v.look = (uint8_t)wrap(v.look % kPlayerColorCount, d, kPlayerColorCount);
        cy += row + 8 * s;
        cy = sectionTitle(o, x, cy, tr("Equipment"), s);
        // Rings cannot be seen on the figure
        static constexpr int kShownSlots[] = {kSlotHead, kSlotNecklace, kSlotChest, kSlotHands, kSlotLegs, kSlotFeet,
                                              kSlotTool};
        for (int slot : kShownSlots) {
            if (cy + bh > a.y + a.h - m) break; // very small window: better cut off than overflow
            const ItemDef* item = findItem(v.equipment[(size_t)slot]);
            if (ui_.choice(tr(slotName(slot)), item ? tr(item->name) : tr("nothing"), x, cy, w, bh)) v.nextItem(slot);
            cy += row;
        }
        break;
    }
    case ModelViewer::Subject::Sprout:
        cy += wrappedText(o, x, cy, w,
                          tr("Anime figure after a concept image: cel shading with two levels and outlines "
                             "(toon.frag). Best viewed in front of a white background."),
                          UiColor::kTextDim, s);
        break;
    case ModelViewer::Subject::Tree: {
        const auto& species = v.treeSpecies();
        if (ui_.choice(tr("Species"), species.empty() ? tr("none") : species[(size_t)v.speciesIndex()], x, cy, w, bh))
            v.nextSpecies();
        cy += row;
        if (ui_.button(tr("Next plant of this species"), x, cy, w, bh)) v.nextTree();
        cy += row;
        o.text(x, cy, fitText(v.treeDescription(), w, s), UiColor::kTextDim, s);
        cy += lh + 8 * s;
        cy += wrappedText(o, x, cy, w, tr("Shown are real plants of the world, free-standing ones first."), UiColor::kTextDim, s);
        break;
    }
    case ModelViewer::Subject::Banner: {
        const int colors = (int)std::size(ModelViewer::kBannerColors);
        if (int d = ui_.choice(tr("Color"), std::format("{} / {}", v.look % colors + 1, colors), x, cy, w, bh))
            v.look = (uint8_t)wrap(v.look % colors, d, colors);
        cy += row + 8 * s;
        break;
    }
    case ModelViewer::Subject::Monster:
        if (int d = ui_.choice(tr("Animation"), tr(ModelViewer::animationName(v.animation)), x, cy, w, bh))
            v.animation = (ModelViewer::Animation)wrap((int)v.animation, d, ModelViewer::kAnimationCount);
        cy += row;
        if (int d = ui_.choice(tr("Variant"), trf("{} of 3", v.look % 3 + 1), x, cy, w, bh))
            v.look = (uint8_t)wrap(v.look % 3, d, 3);
        cy += row + 8 * s;
        break;
    case ModelViewer::Subject::Crystal:
        if (int d = ui_.choice(tr("State"), std::format("{} %", 100 - (v.look % 4) * 25), x, cy, w, bh))
            v.look = (uint8_t)wrap(v.look % 4, d, 4);
        cy += row + 8 * s;
        break;
    }

    // Bottom left: view and back
    const MenuArea b = viewerViewPanel();
    const float vx = b.x + m, vw = b.w - 2 * m;
    panel(o, b.x, b.y, b.w, b.h, s);
    float vy = b.y + m;
    float hours = clock_.hours();
    const int minutes = (int)std::lround(hours * 60.0f) % (24 * 60);
    if (ui_.slider(tr("Time of day"), hours, 0.0f, 23.99f, std::format("{:02}:{:02}", minutes / 60, minutes % 60), vx, vy, vw,
                   bh * 2))
        clock_ = clockAtHours(hours, clock_.moonPhase, clock_);
    vy += bh * 2 + 4 * s;
    if (ui_.checkbox(tr("Camera turns"), v.autoTurn, vx, vy, vw, bh)) v.autoTurn = !v.autoTurn;
    vy += row;
    if (int d = ui_.choice(tr("Background"), tr(ModelViewer::backgroundName(v.background)), vx, vy, vw, bh))
        v.background = (ModelViewer::Background)wrap((int)v.background, d, ModelViewer::kBackgroundCount);
    vy += row;
    o.text(vx, vy, fitText(tr("Drag, A/D: turn · W/S: distance · H: panels"), vw, s), UiColor::kTextDim, s);
    vy += lh + 4 * s;
    const bool back = ui_.button(trf("Back {}", keyPicture(VK_ESCAPE)), vx, vy, vw, bh);
    ui_.end();

    if (back || window_.input().wasKeyPressed(VK_ESCAPE)) screen_ = Screen::MainMenu;
}

void Game::drawMultiplayerPage(const MenuArea& a) {
    const float s = uiScale(), m = kPagePadding * s, x = a.x + m, w = a.w - 2 * m;
    const float bh = kRowHeight * s, gap = 10 * s, lh = Overlay::lineHeight(s);
    Overlay& o = overlay_;
    float cy = pagePanel(o, a.x, a.y, a.w, a.h, tr("Multiplayer"), s);

    cy = sectionTitle(o, x, cy, tr("Join a game"), s);
    bool connect = ui_.textField(tr("Server"), addressInput_, 128, x, cy, w, bh);
    cy += bh + 6 * s;
    o.text(x, cy, fitText(trf("IPv4 or IPv6, e.g. 192.168.0.10 - without a port, {} applies", kDefaultPort), w, s),
           UiColor::kTextDim, s);
    cy += lh + gap;
    connect |= ui_.button(tr("Connect"), x, cy, w, bh);
    cy += bh + 32 * s;

    cy = sectionTitle(o, x, cy, tr("Host yourself"), s);
    cy += wrappedText(o, x, cy, w,
                      trf("The world runs on this computer, friends connect via port {} UDP. "
                          "For a server without the game there is best3dgame_server.",
                          kDefaultPort),
                      UiColor::kTextDim, s);
    cy += gap;
    const bool host = ui_.button(tr("Host a game ..."), x, cy, w, bh);

    if (connect) {
        menuProject_.clear(); // (the server says what it plays)
        startOnline(addressInput_);
    } else if (host) {
        openWorlds(WorldsPurpose::Host);
    }
}

void Game::drawCharacterPage(const MenuArea& a) {
    const float s = uiScale(), m = kPagePadding * s, x = a.x + m, w = a.w - 2 * m;
    const float bh = kRowHeight * s;
    Overlay& o = overlay_;
    float cy = pagePanel(o, a.x, a.y, a.w, a.h, tr("Character"), s);

    ui_.textField(tr("Name"), nameInput_, kMaxNameBytes, x, cy, w, bh);
    cy += bh + 24 * s;
    // Figure, race and side are things of a project (its templates): its menu or its screen runes offer them in a
    // world (nodes "Figure choice", "Races to choose", "Sides to choose") - the engine has no choice of its own here
    const std::string_view hint = tr("Your name is the same in every world. Which figure, race and side you play "
                                     "with, the project of a world says: where it offers a choice, its menu or its "
                                     "screen shows it, and the save state of the world keeps it.");
    wrappedText(o, x, cy, w, hint, UiColor::kTextDim, s);
}

// How full the battery of the gamepad is, at the end of the heading: right = its right edge, middle = its height. Nothing
// while no gamepad is in use or it does not tell
void Game::drawPadBattery(float right, float middle) {
    const Input& input = window_.input();
    const int percent = input.padBattery();
    if (percent < 0 || !input.padActive()) return;
    const float s = uiScale(), w = 26 * s, h = 13 * s, edge = std::max(1.0f, 1.5f * s), x = right - w - 3 * s, y = middle - h * 0.5f;
    const bool low = percent <= 15 && !input.padCharging();
    const uint32_t color = low ? UiColor::kError : pageLook.text;
    Overlay& o = overlay_;
    o.rect(x, y, w, edge, color), o.rect(x, y + h - edge, w, edge, color);
    o.rect(x, y, edge, h, color), o.rect(x + w - edge, y, edge, h, color);
    o.rect(x + w, middle - 3 * s, 3 * s, 6 * s, color);
    const float room = w - 4 * edge;
    o.rect(x + 2 * edge, y + 2 * edge, std::max(room * (float)percent / 100.0f, edge), h - 4 * edge, color);
    if (input.padCharging()) { // lightning over the battery, with a dark edge: it reads on the full and on the empty part
        const std::string bolt = keyPicture(input::kBoltSign);
        const float size = 0.95f * s, bx = x + w * 0.5f, by = middle - Overlay::lineHeight(size) * 0.5f, around = std::max(1.0f, 1.3f * s);
        for (const auto& [dx, dy] : {std::pair(-1, 0), std::pair(1, 0), std::pair(0, -1), std::pair(0, 1), std::pair(-1, -1), std::pair(1, 1), std::pair(1, -1), std::pair(-1, 1)})
            o.text(bx - Overlay::textWidth(bolt, size) * 0.5f + (float)dx * around, by + (float)dy * around, bolt, 0x14100CFF, size, false);
        o.text(bx - Overlay::textWidth(bolt, size) * 0.5f, by, bolt, pageLook.text, size, false);
    }
    const std::string text = std::format("{} %", percent);
    o.text(x - 8 * s - Overlay::textWidth(text, s), middle - Overlay::lineHeight(s) * 0.5f, text, color, s);
}

void Game::drawOptionsPage(const MenuArea& a) {
    const float s = uiScale(), m = kPagePadding * s, x = a.x + m, w = a.w - 2 * m;
    const float bh = kRowHeight * s;
    Overlay& o = overlay_;
    // A project that draws its options itself opens only the key bindings here (node "Open a page of the game")
    const bool onlyControls = optionsOnlyControls_ && screen_ == Screen::Playing;
    float cy = pagePanel(o, a.x, a.y, a.w, a.h, onlyControls ? tr("Controls") : tr("Options"), s);
    drawPadBattery(a.x + a.w - m, a.y + m - 4 * s + Overlay::lineHeight(2 * s) * 0.5f);
    if (onlyControls) {
        drawControlsOptions(x, cy, w, a.y + a.h - m);
        return;
    }

    // Tabs: everything on one page no longer fitted into the panel. A gamepad changes them with its shoulder buttons from
    // wherever the focus is - its directions then only go through the settings
    ui_.arrowsByPlace();
    Input& input = window_.input();
    static constexpr const char* kTabs[] = {trKey("Graphics"), trKey("Display"), trKey("Sound"), trKey("Controls")};
    constexpr int kTabCount = (int)std::size(kTabs);
    const bool pad = input.padActive();
    const int  firstRow = ui_.nextIndex();
    if (pad == optionsTabsByKeys_ && ui_.focused() >= firstRow) // (the rows have other numbers now: the focus stays on its row)
        ui_.moveFocus(std::max(ui_.focused() + (pad ? -kTabCount : kTabCount), firstRow));
    optionsTabsByKeys_ = !pad;
    if (pad && bindRow_ < 0)
        for (const auto& [button, step] : {std::pair(input::kPadLB, kTabCount - 1), std::pair(input::kPadRB, 1)})
            if (input.wasPadPressed(button)) {
                input.spendPadPress(button);
                optionsTab_ = (optionsTab_ + step) % kTabCount;
                bindRow_ = -1;
                ui_.focus(firstRow);
            }
    const float signW = pad ? 46 * s : 0, tabW = (w - 2 * signW) / (float)kTabCount;
    if (pad) {
        const float size = 1.35f * s, y = cy + (bh - Overlay::lineHeight(size)) * 0.5f;
        o.textCentered(x + signW * 0.5f, y, keyPicture(input::kPadLB, input.padBrand()), pageLook.text, size);
        o.textCentered(x + w - signW * 0.5f, y, keyPicture(input::kPadRB, input.padBrand()), pageLook.text, size);
    }
    for (int i = 0; i < kTabCount; ++i)
        if (ui_.tab(tr(kTabs[i]), x + signW + (float)i * tabW, cy, tabW, bh, optionsTab_ == i, !pad)) optionsTab_ = i;
    cy += bh + 14 * s;

    // The settings of a tab: rows below each other, then switches side by side - those that apply to the game on the screen
    // (setting). A large interface has room for fewer: they draw together instead of running over the panel
    auto settings = [&](std::initializer_list<const char*> rowKeys, std::initializer_list<const char*> switchKeys) {
        std::vector<std::pair<const char*, ScreenSettings::Shown>> rows, switches;
        ScreenSettings::Shown shown;
        for (const char* key : rowKeys)
            if (setting(key, &shown, 0)) rows.emplace_back(key, shown);
        for (const char* key : switchKeys)
            if (setting(key, &shown, 0)) switches.emplace_back(key, shown);
        const float count = (float)(rows.size() + (switches.empty() ? 0 : 1)), space = a.y + a.h - m - cy;
        const float each = std::min(bh + 4 * s, count > 0 ? space / count : 0), high = std::min(bh, each - 2 * s);
        for (const auto& [key, of] : rows) {
            if (std::string_view(key) == "max_fps" && !pad) {
                // Typed freely (digits only; empty = unlimited). A gamepad has no digits: it steps through the usual ones
                ui_.textField(tr("Max. FPS (empty = unlimited)"), maxFpsInput_, 4, x, cy, w, high);
                std::erase_if(maxFpsInput_, [](char c) { return c < '0' || c > '9'; });
                if (const int typed = maxFpsInput_.empty() ? 0 : std::atoi(maxFpsInput_.c_str()); typed != maxFps_) setMaxFps(typed);
            } else if (of.isSwitch) {
                if (ui_.checkbox(of.label, of.on, x, cy, w, high)) setting(key, nullptr, 1);
            } else if (const int d = ui_.choice(of.label, of.value, x, cy, w, high, of.position, of.count)) {
                setting(key, nullptr, d);
            }
            cy += each;
        }
        const float gapX = 6 * s, toggleW = (w - (float)(switches.size() - 1) * gapX) / (float)std::max(switches.size(), (size_t)1);
        for (size_t i = 0; i < switches.size(); ++i)
            if (ui_.checkbox(switches[i].second.label, switches[i].second.on, x + (float)i * (toggleW + gapX), cy, toggleW, high)) setting(switches[i].first, nullptr, 1);
        if (!switches.empty()) cy += each;
        return !rows.empty();
    };
    // Hint below the rows – left out if it would run over the panel (large interface: the rows matter more)
    auto note = [&](std::string_view text) {
        const float lines = std::ceil(Overlay::textWidth(text, s) / w) + 1; // one in reserve: words wrap early
        if (cy + 12 * s + lines * Overlay::lineHeight(s) * 1.3f > a.y + a.h - m) return;
        cy += 12 * s + wrappedText(o, x, cy + 12 * s, w, text, UiColor::kTextDim, s);
    };

    if (optionsTab_ == 0) { // (a world in 3D has other levels than a picture drawn by a screen rune)
        if (!settings({"graphics_quality", "render_scale", "shader_detail", "antialiasing", "shadows", "water_reflection", "clouds", "light_shafts", "plants"},
                      {"bloom", "occlusion", "color_grading"}))
            note(tr("The picture of this game is simple: there is nothing to choose for its graphics."));
    } else if (optionsTab_ == 1) {
        settings({"language", "display_mode", "vsync", "max_fps", "background_fps", "interface_size"}, {"screen_shake", "minimap_turns"});
        note(tr("VSync: no tearing, but at most as many frames as the monitor shows. Max. FPS and FPS in the "
                "background (window without focus) save power and heat."));
    } else if (optionsTab_ == 2) {
        settings({"volume", "music_volume", "sound_output"}, {});
        if (const std::string on = audio_.device().playingOn(); !on.empty()) note(trf("The sound comes from: {}", on)); // (in full length)
    } else {
        drawControlsOptions(x, cy, w, a.y + a.h - m);
    }
}

// Options "Controls": every command of the game with its three places – key, alternative key, button of the gamepad
// (game/Bindings.h). A click on a place makes it wait for the next key (Game::updateBindCapture). The commands are
// shown section by section, a long one in several parts, so the page needs no scrolling and works with the keyboard and
// the gamepad too
void Game::drawControlsOptions(float x, float& cy, float w, float bottom) {
    const float s = uiScale(), bh = kRowHeight * s, gap = 4 * s, lh = Overlay::lineHeight(s);
    float rh = 28 * s; // height of a row of keys
    Overlay& o = overlay_;
    bindShown_ = true;
    ui_.arrowsByPlace(); // (three columns of keys: down stays in one, left and right go to the next)
    // How fast the mouse turns the view (where it does): the sensitivity and the factor of the vertical axis, side by side -
    // each a slider and a field to type the number exactly (a value taken over from another game)
    if (mouseTurnsView()) {
        const float half = (w - gap * 2) * 0.5f, sh = 38 * s, fieldW = std::floor(64 * s);
        auto number = [&](std::string_view label, float& value, std::string& input, float lo, float hi, float sx) {
            if (ui_.slider(label, value, lo, hi, "", sx, cy, half - fieldW - gap, sh, kMouseStep)) {
                input = std::format("{:.2f}", value);
                saveSettings();
            }
            const std::string before = input;
            ui_.textField("", input, 6, sx + half - fieldW, cy + (sh - bh) * 0.5f, fieldW, bh);
            if (input != before) { // typed: a number within the range takes at once
                if (const std::optional<float> typed = parseMouseValue(input); typed && *typed >= lo && *typed <= hi) {
                    value = *typed;
                    saveSettings();
                }
            } else if (!ui_.typing() && input != std::format("{:.2f}", value)) {
                input = std::format("{:.2f}", value); // (not typing: the field shows what holds)
            }
        };
        number(tr("Mouse sensitivity"), mouseSensitivity_, mouseSensitivityInput_, kMinMouseSensitivity,
               kMaxMouseSensitivity, x);
        number(tr("Vertical multiplier"), mouseVertical_, mouseVerticalInput_, kMinMouseVertical, kMaxMouseVertical,
               x + half + gap * 2);
        cy += sh + gap;
    }
    // The gamepad: how strongly it vibrates, and what its buttons look like in the pictures of them
    const float padW = (w - gap * 2) * 0.5f;
    for (int i = 0; i < 2; ++i) {
        const char* key = i ? "button_pictures" : "vibration";
        if (ScreenSettings::Shown of; setting(key, &of, 0))
            if (const int d = ui_.choice(of.label, of.value, x + (float)i * (padW + gap * 2), cy, padW, bh, of.position, of.count)) setting(key, nullptr, d);
    }
    cy += bh + 10 * s;
    const std::vector<int> sections = keySections(); // (also says which commands are used)
    const std::span<const Bindings::Row> rows = bindings_.rows();
    // What is shown at once: a section, or as many rows of it as the page has room for
    struct Part { int section, first, count, number, of; };
    const float listTop = cy + bh + 10 * s + Overlay::lineHeight(s * 0.9f) + 4 * s;
    const int   room = std::max(1, (int)((bottom - listTop - lh - 8 * s) / (24 * s + gap)));
    std::vector<Part> parts;
    for (const int section : sections) {
        const int count = (int)std::ranges::count_if(rows, [&](const Bindings::Row& r) { return r.used && (int)r.section == section; });
        const int of = (count + room - 1) / room, each = (count + of - 1) / std::max(of, 1); // (parts of the same length)
        for (int i = 0; i < of; ++i) parts.push_back({section, i * each, std::min(each, count - i * each), i + 1, of});
    }
    if (parts.empty()) return; // (a game without keys)
    bindSection_ = std::clamp(bindSection_, 0, (int)parts.size() - 1);
    const Part part = parts[(size_t)bindSection_];
    std::string partName(tr(bindSectionName((BindSection)part.section)));
    if (part.of > 1) partName += std::format(" {}/{}", part.number, part.of);
    // One row: the section on the left, "back to the standard" on the right (sized by its label)
    const std::string resetLabel = tr("Standard keys");
    const float resetW = std::min(w * 0.36f, Overlay::textWidth(resetLabel, s, FontStyle::Bold) + 28 * s);
    if (const int d = ui_.choice(tr("Keys for"), partName, x, cy, w - resetW - gap, bh, bindSection_, (int)parts.size())) {
        bindSection_ = std::clamp(bindSection_ + d, 0, (int)parts.size() - 1);
        bindRow_ = -1;
    }
    if (ui_.button(resetLabel, x + w - resetW, cy, resetW, bh) && !bindings_.allStandard()) {
        bindings_.resetAll(); // (all sections, also actions of characters not played right now)
        bindRow_ = -1;
        saveSettings();
    }
    cy += bh + 10 * s;

    const float labelW = std::floor(w * 0.37f), keyW = std::floor((w - labelW - 2 * gap) / 3);
    static constexpr const char* kColumns[kBindSlots] = {trKey("Key"), trKey("Alternative"), trKey("Gamepad")};
    for (int slot = 0; slot < kBindSlots; ++slot)
        o.textCentered(x + labelW + (float)slot * (keyW + gap) + keyW * 0.5f, cy, fitText(tr(kColumns[slot]), keyW, s * 0.9f),
                       pageLook.textDim, s * 0.9f);
    cy += Overlay::lineHeight(s * 0.9f) + 4 * s;
    // The rows share the room down to the hint: lower ones where a section has many (a large interface)
    rh = std::clamp(std::floor((bottom - cy - lh - 8 * s) / (float)std::max(part.count, 1) - gap), 20 * s, rh);
    int at = 0;
    bool clash = false;
    for (size_t i = 0; i < rows.size(); ++i) {
        const Bindings::Row& row = rows[i];
        if (!row.used || (int)row.section != part.section) continue;
        if (const int place = at++; place < part.first || place >= part.first + part.count) continue;
        if (cy + rh > bottom) break; // small window: better cut off than overflow
        o.text(x, cy + (rh - lh) * 0.5f, fitText(bindings_.rowName(i), labelW - 8 * s, s), pageLook.text, s);
        for (int slot = 0; slot < kBindSlots; ++slot) {
            const float bx = x + labelW + (float)slot * (keyW + gap);
            const bool waiting = bindRow_ == (int)i && bindSlot_ == slot;
            const InputCode code = row.code[(size_t)slot];
            const std::string label = waiting ? std::string("...") : code ? keyPicture(code, window_.input().padBrand()) : std::string("-");
            if (ui_.button(label, bx, cy, keyW, rh, waiting)) {
                bindRow_ = (int)i;
                bindSlot_ = slot;
            }
            if (!waiting && bindings_.clashes(i, slot)) { // the key triggers something else too: a red line below it
                o.rect(bx + 4 * s, cy + rh - 4 * s, keyW - 8 * s, 2 * s, UiColor::kError);
                clash = true;
            }
        }
        cy += rh + gap;
    }
    cy += 4 * s;
    const std::string none = keyPicture(VK_BACK), leave = keyPicture(VK_ESCAPE);
    const std::string hint = bindRow_ >= 0 ? (bindSlot_ == kPadSlot ? trf("Press a button of the gamepad · {}: none · {}: leave it", none, leave)
                                                                    : trf("Press a key or a mouse button · {}: none · {}: leave it", none, leave))
                             : clash       ? tr("Red line: this key triggers another command too.")
                                           : trf("Click a key to choose another. Fixed: {} {} menu, {} chat.", leave,
                                                 keyPicture(input::kPadStart, window_.input().padBrand()), keyPicture(VK_RETURN));
    if (cy + lh <= bottom) o.text(x, cy, fitText(hint, w, s), bindRow_ >= 0 ? pageLook.accent : clash ? UiColor::kError : pageLook.textDim, s);
}

// What the world played has for the commands of the game: only those are listed, the movement named after its kind. On the
// title of a project what its character and its screen have; in the main menu everything, under neutral names: the keys
// are for whatever project comes
void Game::describeCommands() {
    CommandUse use;
    const bool playing = screen_ == Screen::Playing;
    if (!playing && !title_) {
        bindings_.setProject({});
        bindings_.setActions({});
        bindings_.setUse(use);
        return;
    }
    const PlayStyles& styles = playing ? playStyles_ : titleStyles_;
    const CharacterStyle& character = playing ? ownCharacter() : styles.character(0);
    const SideRules& side = character.side;
    // A character rune may read the keys itself (node "Input"), also where no figure is seen
    const bool reads = std::ranges::any_of(character.graph.nodes,
                                           [](const LogicNode& node) { return node.type == "character.input"; });
    const bool sideways = character.movement == Movement::Side, drives = character.movement == Movement::Drive;
    const bool trees = !playing || (world_ && !world_->trees().empty()); // (what will stand there the title does not know)
    const bool items = items_ && !items_->items.empty();
    use.movement = character.movement;
    // (a camera that shows only the screen: no figure is seen, and a click belongs to its buttons)
    const bool seen = (playing ? ownCamera() : styles.camera(0)).view != CameraView::Screen;
    use.walks = seen || reads;
    use.back = use.walks && (!sideways || side.crouchHeight > 0);
    use.sprints = reads || (use.walks && character.movement == Movement::Free);
    // (side view: only a character with a blow; a vehicle has none; on foot the bare hand, an item or a plant to fell)
    use.strikes = seen && !drives &&
                  (sideways ? side.attackDamage > 0 || side.attackDig > 0 : character.vitals.blowDamage > 0 || items || trees);
    use.uses = seen &&
               (trees || !resources_.empty() ||
                std::ranges::any_of(live_.objects(), [](const LiveObject& o) { return o.usable; }) ||
                std::ranges::any_of(structureDefs_, [](const StructureDef& def) { return def.rest > 0; }));
    use.bag = items;
    use.figures = playing && (sideways || choosingVehicle()) && !choiceFigures().empty();
    use.builds = playing ? !buildKinds().empty() : seen;
    use.players = (playing ? screenGraph_ : titleGraph_).mayShow(ScreenGraph::Players);
    bindings_.setActions(character.actions); // (also before the first step of a match that starts paused)
    bindings_.setProject(styles.commands);
    bindings_.setUse(use);
}

// The sections of the list that have a command to show, the character's own actions first
std::vector<int> Game::keySections() {
    describeCommands();
    static constexpr BindSection kOrder[] = {BindSection::Character, BindSection::Movement, BindSection::Actions,
                                             BindSection::QuickBar, BindSection::Build};
    static_assert(std::size(kOrder) == (size_t)BindSection::Count);
    std::vector<int> sections;
    for (const BindSection section : kOrder)
        if (std::ranges::any_of(bindings_.rows(),
                                [&](const Bindings::Row& r) { return r.used && r.section == section; }))
            sections.push_back((int)section);
    return sections; // (empty: a game without keys)
}

// What the project has on this computer beside its images: the numbers its screen remembers, its films
void Game::fillFilesFrame(ScreenGraph::Frame& frame, const std::string& project) {
    if (project.empty()) return; // (one the player does not have: no rune of a stranger reads or writes here)
    frame.remembered = [this, project](std::string_view name, int entry) { return screenMemory_.read(project, name, entry); };
    frame.remember = [this, project](std::string_view name, int entry, double value) { screenMemory_.write(project, name, entry, value); };
    frame.film = [this, project, first = std::string()](std::string_view film, double time, double rate) mutable -> ScreenGraph::Frame::FilmPicture {
        const std::string file = std::string(film) + ".mjpg";
        if (first.empty()) first = file;
        if (!isFilmFileName(file) || file != first) return {}; // (one film in a picture: there is one texture for it)
        const ScreenFilm::Picture picture = screenFilm_.at(projectFilePath(project, "films", file), time, rate);
        if (picture.width <= 0) return {};
        if (picture.fresh) {
            const HudRenderer::FilmShare share = renderer_.showFilmPicture(screenFilm_.pixels(), picture.width, picture.height);
            filmPicture_ = {picture.width, picture.height, share.u, share.v};
        }
        return filmPicture_;
    };
}

// The keys for a rune that draws their page (nodes "Key bindings" ...): the section shown and its rows
void Game::fillKeysFrame(ScreenGraph::Frame& frame) {
    fillFriendsFrame(frame); // (menus and title; the HUD: drawHud)
    screenKeySections_ = keySections();
    bindSection_ = std::clamp(bindSection_, 0, std::max((int)screenKeySections_.size() - 1, 0));
    screenKeyRows_.clear();
    const std::span<const Bindings::Row> rows = bindings_.rows();
    for (size_t i = 0; i < rows.size(); ++i)
        if (rows[i].used && !screenKeySections_.empty() && (int)rows[i].section == screenKeySections_[(size_t)bindSection_]) screenKeyRows_.push_back(i);
    frame.keySections = screenKeySections_;
    frame.keySection = bindSection_;
    frame.keyRows = screenKeyRows_;
    frame.keyWaitRow = bindRow_;
    frame.keyWaitSlot = bindSlot_;
}

// ... and what it asked for, after it ran (the next key goes to the place that waits: updateBindCapture)
void Game::applyKeyRequest(ScreenGraph& graph) {
    const ScreenGraph::KeyRequest request = graph.takeKeyRequest();
    if (request.shown) bindShown_ = true;
    if (request.step) {
        bindSection_ = std::clamp(bindSection_ + request.step, 0, (int)screenKeySections_.size() - 1);
        bindRow_ = -1;
    }
    if (request.standard && !bindings_.allStandard()) {
        bindings_.resetAll(); // (all sections, also actions of characters not played right now)
        bindRow_ = -1;
        saveSettings();
    }
    if (request.change) {
        bindRow_ = (int)request.change->first;
        bindSlot_ = request.change->second;
        bindShown_ = true;
    }
}

// The place of the options waiting for a key takes the input of the frame before anything else sees it (first in the
// frame): the next key, mouse button or – in the gamepad's place – button becomes it
void Game::updateBindCapture() {
    if (bindRow_ < 0) return;
    if (!std::exchange(bindShown_, false)) { // the page was left
        bindRow_ = -1;
        return;
    }
    Input& input = window_.input();
    const InputCode pressed = input.pressedCode();
    if (input.wasKeyPressed(VK_ESCAPE) || input.wasCodePressed(input::kPadStart)) {
        bindRow_ = -1;
    } else if (input.wasKeyPressed(VK_BACK)) {
        bindings_.set((size_t)bindRow_, bindSlot_, input::kNone);
        bindRow_ = -1;
        saveSettings();
    } else if (pressed && bindings_.set((size_t)bindRow_, bindSlot_, pressed)) {
        bindRow_ = -1;
        saveSettings();
    } else if (input::isPad(pressed) && bindSlot_ != kPadSlot) {
        bindRow_ = -1; // a gamepad cannot press the key this place waits for: it goes on in the menu instead
    } else {
        return; // nothing pressed, or something that does not fit this place: keep waiting
    }
    input.swallowFrame();
}

// ---------------------------------------------------------------------------
// World selection (single player and hosting): choose a saved world or create a new one
// ---------------------------------------------------------------------------
// A saved world in one line: its project, the seed if that makes its landscape, and what was chosen for the settings of
// the project beside their standards, e.g. "Verteidigung · Seed 1337 · Lakes: Many"
std::string Game::worldSummary(const WorldInfo& world) {
    std::string note;
    const Project project = Project::forName(world.settings.isMatch() ? world.project : std::string(), note);
    std::string line = world.settings.isMatch() ? world.project : std::string(tr("No project"));
    if (project.landscapeFromSeed()) line += trf(" · Seed {}", world.seed);
    for (const ProjectSetting& setting : project.settings) {
        const auto chosen = std::ranges::find(world.settings.match, setting.name, &MatchSetting::name);
        if (chosen == world.settings.match.end() || chosen->value == setting.standardValue()) continue;
        const int option = setting.optionOf(chosen->value);
        line += std::format(" · {}: {}", setting.name,
                            option >= 0 ? setting.options[(size_t)option].label : std::format("{}", chosen->value));
    }
    return line;
}

void Game::drawWorldsMenu() {
    const float s = uiScale();
    Overlay& o = overlay_;
    drawBackdrop(menuProject_);
    ui_.begin(o, window_.input(), window_, s, uiTime_);
    MenuCommand command = MenuCommand::None;
    const MenuArea a = drawMenuFrame(command);
    const bool hosting = worldsPurpose_ == WorldsPurpose::Host;

    const float m = kPagePadding * s, x = a.x + m, w = a.w - 2 * m;
    const float bh = kRowHeight * s, gap = 10 * s, rowGap = 6 * s, lh = Overlay::lineHeight(s);
    const float rowH = bh + lh; // two lines: name and details, the settings below
    float cy = pagePanel(o, a.x, a.y, a.w, a.h, hosting ? tr("Host a game") : tr("Singleplayer"), s);

    // As many worlds per page as fit above the fixed part (hint, buttons)
    const float fixedBelow = 1.6f * gap + lh * 1.3f + gap + bh + m;
    const float listTop = cy + lh + 8 * s;
    const float listSpace = a.y + a.h - fixedBelow - listTop - (bh + gap); // one line for "Seite x von y"
    const int rowsPerPage = std::clamp((int)((listSpace + rowGap) / (rowH + rowGap)), 1, 6);

    const int worldCount = (int)worlds_.size();
    const int pages = std::max(1, (worldCount + rowsPerPage - 1) / rowsPerPage);
    worldsPage_ = std::clamp(worldsPage_, 0, pages - 1);
    const int first = worldsPage_ * rowsPerPage;
    const int rows = std::min(rowsPerPage, worldCount - first);

    // --- saved worlds (one row = one button) ---
    cy = sectionTitle(o, x, cy, tr("Worlds"), s);
    int chosen = -1;
    if (worldCount == 0) {
        o.text(x, cy, tr("None yet - create a new world."), UiColor::kTextDim, s);
        cy += lh + gap;
    }
    for (int i = first; i < first + rows; ++i) {
        const WorldInfo& world = worlds_[(size_t)i];
        const Input& in = window_.input();
        const bool under = in.mouseX() >= x && in.mouseX() < x + w && in.mouseY() >= cy && in.mouseY() < cy + rowH;
        if (under || ui_.chosenByKeys(ui_.nextIndex())) menuProject_ = projectOfWorld(world.settings, world.project);
        if (ui_.button("", x, cy, w, rowH)) chosen = i;
        const std::string last = world.lastPlayed.empty() ? std::string(tr("never played"))
                                                          : tr("last played ") + world.lastPlayed.substr(0, 10); // date only
        const std::string info = hosting ? trn("{} player · {}", "{} players · {}", world.players, last) : last;
        const float infoW = Overlay::textWidth(info, s);
        const float textY = cy + (rowH - 2 * lh - 4 * s) * 0.5f;
        const std::string name = fitText(pathToUtf8(world.dir.filename()), w - infoW - 40 * s, s);
        o.text(x + 12 * s, textY, name, UiColor::kText, s, true, FontStyle::Bold);
        o.text(x + w - 12 * s - infoW, textY, info, UiColor::kTextDim, s);
        o.text(x + 12 * s, textY + lh + 4 * s, fitText(worldLines_[(size_t)i], w - 24 * s, s),
               UiColor::kTextDim, s);
        cy += rowH + rowGap;
    }
    if (worldCount > 0) cy -= rowGap;
    if (pages > 1) {
        cy += gap;
        const float bw = w * 0.3f;
        if (ui_.button("<", x, cy, bw, bh)) --worldsPage_;
        o.textCentered(x + w * 0.5f, cy + (bh - lh) * 0.5f, trf("Page {} of {}", worldsPage_ + 1, pages),
                       UiColor::kTextDim, s);
        if (ui_.button(">", x + w - bw, cy, bw, bh)) ++worldsPage_;
    }

    // --- bottom: hint and buttons ---
    cy = a.y + a.h - m - bh - gap - lh * 1.3f;
    o.text(x, cy,
           fitText(hosting ? tr("Friends join the world; your save state in it is the same as alone.")
                           : tr("Every world can also be hosted under Multiplayer - with the same save state."),
                   w, s),
           UiColor::kTextDim, s);
    cy += lh * 1.3f + gap;
    const float half = (w - gap) * 0.5f;
    const bool create = ui_.button(tr("New world ..."), x, cy, half, bh);
    const bool back = ui_.button(tr("Back"), x + half + gap, cy, half, bh) || window_.input().wasKeyPressed(VK_ESCAPE);
    ui_.end();
    drawMenuMessage(a);

    // Only act after ui_.end(): playing and hosting switch the screen
    if (command != MenuCommand::None) {
        handleMenuCommand(command);
    } else if (back) {
        screen_ = Screen::MainMenu;
        menuPage_ = hosting ? MenuPage::Multiplayer : MenuPage::None;
        menuMessage_.clear();
    } else if (chosen >= 0) {
        playWorld(worlds_[(size_t)chosen]);
    } else if (create) {
        openNewWorld();
    }
}

// New world: its project, a name, the seed if that makes its landscape, and the settings the project offers (what the
// landscape is like, the weather, the difficulty ... - all of it the project's); then play or host right away
void Game::drawNewWorldMenu() {
    const float s = uiScale();
    Overlay& o = overlay_;
    menuProject_ = newWorldProject_;
    drawBackdrop(menuProject_);
    ui_.begin(o, window_.input(), window_, s, uiTime_);
    MenuCommand command = MenuCommand::None;
    const MenuArea a = drawMenuFrame(command);
    const bool hosting = worldsPurpose_ == WorldsPurpose::Host;

    const float m = kPagePadding * s, x = a.x + m, w = a.w - 2 * m;
    const float bh = kRowHeight * s, gap = 10 * s, lh = Overlay::lineHeight(s);
    float cy = pagePanel(o, a.x, a.y, a.w, a.h, tr("New world"), s);

    // Which project the world plays (editor: runes, templates, page Project) and the settings it defines for its worlds
    // (logic/Project.h ProjectSetting: they reach its templates and its rules)
    WorldSettings& n = newWorldSettings_;
    n.mode = 1; // (every new world plays a project: 0 is the bare ground of test runs)
    const auto it = std::ranges::find(projectChoices_, newWorldProject_);
    const size_t at = it == projectChoices_.end() ? 0 : (size_t)(it - projectChoices_.begin());
    const std::vector<ProjectSetting>& own = projectSettings_[at];
    const ProjectGround& ground = projectGrounds_[at];
    if (newWorldOptionsOf_ != projectChoices_[at]) { // another project: its standards
        newWorldOptionsOf_ = projectChoices_[at];
        newWorldOptions_.clear();
        for (const ProjectSetting& setting : own) newWorldOptions_.push_back(setting.standard);
    }

    // Two columns: project and name, below them the seed or what the world is made of
    const float colW = (w - gap) * 0.5f, arrows = 2 * ui_.choiceArrowWidth() + 4 * s;
    const float projectLabelW = Overlay::textWidth(tr("Project"), s);
    const float projectValueW = colW - 12 * s - projectLabelW - 16 * s - arrows;
    const int step = ui_.choice(tr("Project"), fitText(projectChoices_[at], projectValueW, s), x, cy, colW, bh, (int)at,
                                (int)projectChoices_.size(), projectValueW);
    if (step != 0)
        newWorldProject_ = projectChoices_[(size_t)std::clamp((int)at + step, 0, (int)projectChoices_.size() - 1)];
    bool create = ui_.textField(tr("Name"), newWorldName_, kMaxWorldNameBytes, x + colW + gap, cy, colW, bh,
                                Overlay::textWidth(tr("Name"), s) + 14 * s);
    cy += bh + 6 * s;
    if (ground.fromSeed) {
        create |= ui_.textField(tr("Seed"), newWorldSeed_, 10, x, cy, colW, bh, Overlay::textWidth(tr("Seed"), s) + 14 * s);
        o.text(x + colW + gap, cy + (bh - lh) * 0.5f, fitText(tr("Makes the landscape (empty = random)"), colW, s),
               UiColor::kTextDim, s);
    } else {
        const std::string from = !ground.map.empty() ? trf("Map \"{}\" from the project", ground.map)
                                 : ground.screenOnly ? std::string(tr("This project is a game on the screen: it has no landscape."))
                                                     : std::string(tr("This project has no landscape: a flat bare ground."));
        o.text(x, cy + (bh - lh) * 0.5f, fitText(from, w, s), ground.map.empty() ? UiColor::kTextDim : UiColor::kAccent, s);
    }
    cy += bh + gap;

    // The settings of the project, all on this page (arrows switch the option, dots show where it stands); many of them
    // move closer together
    if (!own.empty()) {
        cy = sectionTitle(o, x, cy, tr("Settings"), s);
        const float rows = (float)((own.size() + 1) / 2), space = a.y + a.h - m - bh - gap - cy;
        const float pitch = std::min(bh + 4 * s, space / rows), rowH = std::min(bh, pitch - 2 * s);
        float labelW = 0;
        for (const ProjectSetting& setting : own) labelW = std::max(labelW, Overlay::textWidth(setting.name, s));
        labelW = std::min(labelW, colW * 0.45f);
        const float valueW = colW - 12 * s - labelW - 16 * s - arrows;
        for (size_t i = 0; i < own.size() && i < newWorldOptions_.size(); ++i) {
            const int count = (int)own[i].options.size();
            int& option = newWorldOptions_[i];
            option = std::clamp(option, 0, count - 1);
            const float sx = x + (float)(i % 2) * (colW + gap), sy = cy + (float)(i / 2) * pitch;
            const int d = ui_.choice(fitText(own[i].name, labelW, s), fitText(own[i].options[(size_t)option].label, valueW, s),
                                     sx, sy, colW, rowH, option, count, valueW);
            option = std::clamp(option + d, 0, count - 1);
        }
    }

    // Bottom: create or back
    cy = a.y + a.h - m - bh;
    const float half = (w - gap) * 0.5f;
    create |= ui_.button(hosting ? tr("Create and host") : tr("Create and play"), x, cy, half, bh);
    const bool back = ui_.button(tr("Back"), x + half + gap, cy, half, bh) || window_.input().wasKeyPressed(VK_ESCAPE);
    ui_.end();
    drawMenuMessage(a);

    if (command != MenuCommand::None) {
        handleMenuCommand(command);
    } else if (back) {
        menuMessage_.clear();
        screen_ = Screen::Worlds;
    } else if (create) {
        createWorld();
    }
}

// ---------------------------------------------------------------------------
// Connecting
// ---------------------------------------------------------------------------
void Game::drawLoadingScreen() {
    loadingPictures_ = 2;
    const Input& input = window_.input();
    std::vector<std::string> actionKeys;
    ScreenGraph::Frame frame = screenFrame(actionKeys);
    frame.pointerX = input.mouseX();
    frame.pointerY = input.mouseY();
    frame.clicked = input.wasMouseClicked();
    frame.primaryDown = input.isMouseDown();
    frame.released = input.wasMouseReleased();
    frame.settings = this;
    fillKeysFrame(frame);
    ui_.begin(overlay_, input, window_, uiScale(), uiTime_);
    titleGraph_.drawLoading(frame, overlay_, ui_, net_.loadProgress(), !titleStart_ && !host_.isRunning());
    ui_.end();
    tellTitleAbort();
    bool leave = input.wasKeyPressed(VK_ESCAPE);
    for (const ScreenGraph::Command command : titleGraph_.takeCommands())
        leave = leave || command == ScreenGraph::Command::Leave;
    if (leave) {
        titleStart_.reset();
        leaveSession(tr("Connecting canceled."), false);
    } else if (titleStart_ && ++titleStartPictures_ > 2) { // (it has reached the screen)
        screen_ = Screen::MainMenu; // (stays there if it does not come about)
        startTitleWorld(*std::exchange(titleStart_, std::nullopt));
    }
}

// (the renderer keeps the images of the title meanwhile: screenSpritesWait_)
bool Game::awaitsMatch() const {
    if (!title_ || !titleGraph_.hasLoading() || !screenSpritesWait_ || !screenGraph_.active()) return false;
    const float waited = time_ - playingSince_; // s (limits: rather an unfinished picture than none)
    if (!screenGraph_.hasValues()) return waited < 2;
    // (... then the screen rune has run once, and what it showed of the ground in depth is built and grown over)
    const bool body = groundBodyShown_ && !ground_.empty() && (!groundRelief_.ready() || screenGraph_.sceneBusy());
    return (!groundReady() || !screenRan_ || body) && waited < 8;
}

void Game::drawConnecting() {
    // From the title of a project: its own loading screen, if it draws one
    if (title_ && titleGraph_.hasLoading()) {
        drawLoadingScreen();
        return;
    }
    const float s = uiScale();
    const float W = (float)viewWidth(), H = (float)viewHeight();
    Overlay& o = overlay_;
    drawBackdrop(menuProject_); // (the loading picture while the world is made)
    ui_.begin(o, window_.input(), window_, s, uiTime_);

    o.rect(0, 0, W, H, 0x00000050);
    const float pw = std::min(W - 32 * s, 460 * s), ph = 130 * s;
    const float px = (W - pw) * 0.5f, py = (H - ph) * 0.5f;
    panel(o, px, py, pw, ph, s);

    int dots = (int)(time_ * 3.0f) % 4;
    // If the world has a map from the editor, the client downloads it from the server after connecting
    const float loaded = net_.loadProgress();
    o.textCentered(W * 0.5f, py + 22 * s,
                   loaded >= 0 ? trf("Loading the map from the server ... {:.0f} %", loaded * 100.0f)
                   : hostSolo_ ? std::string(tr("Loading the world ...")) // (alone: nobody connects anywhere)
                               : trf("Connecting to {}{}", net_.addressText(), std::string(dots, '.')),
                   UiColor::kText, s);
    o.textCentered(W * 0.5f, py + 46 * s, trf("as \"{}\"", nameInput_), UiColor::kTextDim, s);

    bool cancel = ui_.button(tr("Cancel"), px + 20 * s, py + ph - 50 * s, pw - 40 * s, 30 * s);
    ui_.end();
    if (cancel || window_.input().wasKeyPressed(VK_ESCAPE)) leaveSession(tr("Connecting canceled."), false);
}

// ---------------------------------------------------------------------------
// Pause menu (only multiplayer keeps running in the background)
// ---------------------------------------------------------------------------
// The menu is a screen rune (event "Draw the menu", game/ScreenGraph.h): it draws the entries and its pages and says
// what an entry does. The engine brings no menu in C++ - only pages a rune may open: its options (here; a project
// usually draws its own and opens only the key bindings), the bag, the debug panel.
void Game::drawPauseMenu() {
    if (!pauseOptions_) {
        drawProjectMenu();
        return;
    }
    const float s = uiScale();
    const float W = (float)viewWidth(), H = (float)viewHeight();
    Overlay& o = overlay_;
    ui_.begin(o, window_.input(), window_, s, uiTime_);
    o.rect(0, 0, W, H, 0x00000068);
    // A page of the engine, in the colors of the menu it was opened from
    const ScreenGraph::Colors& colors = menuGraph().colors();
    auto opaque = [](uint32_t rgb, uint32_t alpha = 0xFF) { return rgb << 8 | alpha; };
    const UiTheme engine = ui_.theme();
    ui_.setTheme(menuGraph().pageTheme());
    pageLook = {.radius = colors.radius, .panel = opaque(colors.field, 0xF4),
                .border = opaque(colors.border), .text = opaque(colors.text),
                .textDim = ui_.theme().textDim, .accent = opaque(colors.accent),
                .heading = FontStyle::Bold};
    // the same page as in the main menu, "Back" below it
    const float bh = 30 * s, gap = 10 * s;
    const float pw = std::min(W - 32 * s, 640 * s), ph = std::min(H - 32 * s, 640 * s);
    const float px = (W - pw) * 0.5f, py = (H - ph) * 0.5f;
    drawOptionsPage({px, py, pw, ph - bh - gap});
    const bool back = ui_.button(tr("Back"), px, py + ph - bh, pw, bh);
    ui_.end();
    ui_.setTheme(engine);
    pageLook = {};
    if (back) pauseOptions_ = false;
}

// What the main menu says after leaving a match by its menu
std::string Game::leaveMessage() const {
    if (host_.isRunning() && hostSolo_) // (played alone: nobody hosted anything; a project's title shows its saves itself)
        return title_ ? std::string() : std::string(tr("Save state saved."));
    return host_.isRunning()        ? tr("Hosting stopped, the world is saved.")
           : mode_ == Mode::Online  ? tr("Disconnected.")
           : localStore_            ? tr("Save state saved.")
                                    : std::string();
}

// The screen rune that draws the menu: the one of the match (the project's), otherwise
// "Menu" of the built-in package "Standard" (a folder packages/Standard replaces it) - nobody is caught in a match
ScreenGraph& Game::menuGraph() {
    if (title_ && screen_ == Screen::MainMenu) return titleGraph_; // (a page of the engine opened from the title)
    if (screenGraph_.hasMenu()) return screenGraph_;
    if (!standardLoaded_) {
        standardLoaded_ = true;
        const Project standard = Project::package(kStandardPackage).value_or(Project::builtinStandard());
        if (const Rune* rune = standard.findRune("Menu")) standardMenu_.load(standard.screenStyle(*rune));
    }
    return standardMenu_;
}

// A project without a screen rune shows what the game itself draws: the rune "Hud" of the package "Standard" asks
// for all parts of the built-in HUD (its menu is the plain one of that package, menuGraph)
void Game::loadScreen(const ScreenStyle& style, const ScreenSprites* sprites) {
    if (!style.empty()) screenGraph_.load(style, sprites);
    if (style.empty() || !screenGraph_.active()) { // (one with errors: the log says so, the standard screen takes its place)
        const Project standard = Project::package(kStandardPackage).value_or(Project::builtinStandard());
        const Rune* rune = standard.findRune(kStandardHud.substr(kStandardHud.find('/') + 1));
        if (rune) screenGraph_.load(standard.screenStyle(*rune), sprites); // (the pictures of figures to choose)
        else screenGraph_.clear();
    }
    for (const ProjectText& text : playStyles_.texts) // (words of the project for a text nobody shows: a slip)
        if (!isEngineText(text.english) && !screenGraph_.hasText(text.english) && !menuGraph().hasText(text.english))
            logInfo("Texts of the project: neither the game nor the screen has a text \"{}\"", text.english);
}

Game::ScreenReload Game::reloadScreen(const Project& project) {
    const Rune* rune = project.findRune(project.screenRune);
    const bool  playing = screen_ == Screen::Playing, onTitle = title_ && screen_ == Screen::MainMenu;
    if (!rune || rune->kind != RuneKind::Screen || !(playing ? !playStyles_.screen.empty() : onTitle)) return ScreenReload::Nothing;
    ScreenStyle style = project.screenStyle(*rune);
    // (the templates of the match, not those of now: a new one or another order would give all others wrong numbers)
    if (const auto& running = playing ? matchTable_ : titleTable_) style.graph.templates = running;
    if (onTitle && !items_) { // (the match before took its items along: the rune may name some, as in the title at the start)
        items_ = Project::itemCatalogOf(project.templates);
        useItems(items_);
    }
    // In a match the names of the buttons stay those it began with: the server counts them in that rune
    if (playing && !screenGraph_.reload(style, screenButtonNames(playStyles_.screen))) return ScreenReload::Errors;
    if (title_ && !titleGraph_.reload(style, screenButtonNames(style)) && onTitle) return ScreenReload::Errors; // (the same rune)
    return ScreenReload::Applied;
}

// The menu of the project: its screen rune draws it on top of the picture. Its buttons and settings are widgets of the
// interface (mouse, keys, gamepad, sounds, test scripts as in every menu), in the colors the rune names
void Game::drawProjectMenu() {
    const Input& input = window_.input();
    std::vector<std::string> actionKeys;
    ScreenGraph::Frame frame = screenFrame(actionKeys);
    frame.pointerX = input.mouseX();
    frame.pointerY = input.mouseY();
    frame.clicked = input.wasMouseClicked();
    frame.primaryDown = input.isMouseDown();
    frame.released = input.wasMouseReleased();
    frame.wheel = input.wheel();
    frame.settings = this;
    frame.time = uiTime_;
    frame.seconds = frameSeconds_;
    fillKeysFrame(frame);
    fillFilesFrame(frame, playedProject_);
    ScreenGraph& menu = menuGraph();
    const int page = menu.menuPage();
    ui_.begin(overlay_, input, window_, uiScale(), uiTime_);
    menu.drawMenu(frame, overlay_, ui_);
    ui_.end();
    if (menu.menuPage() != page) ui_.focus(0); // another page: its first entry
    // Only now what the player changed (the size of the interface or the language must not change within a picture)
    for (const ScreenGraph::SettingStep& step : menu.takeSettingSteps())
        if (step.step != 0) changeSetting(step.key, step.step);
        else typeSetting(step.key, step.typed);
    // (a button with a name is one of the rules also in the menu: e.g. "new round" - only the project's own menu)
    if (&menu == &screenGraph_)
        for (const ScreenGraph::Press& press : menu.takePresses()) actions_.pressButton(press.button, press.number);
    applyRaceSideWishes(menu);
    applyKeyRequest(menu);
    runScreenCommands(menu);
}

// The title screen of the project (Game::loadTitle): its screen rune draws it as it draws its menu, and says what to
// play - the game starts that after the graph ran
void Game::drawTitleScreen() {
    const Input& input = window_.input();
    std::vector<std::string> actionKeys;
    ScreenGraph::Frame frame = screenFrame(actionKeys);
    if (pauseOptions_) { // a page of the engine opened from it (options, key bindings), "Back" below
        // Its scene goes on behind the page, without its menu (the rune hears of page -1) and without a pointer
        frame.settings = this;
        frame.behindPage = true;
        frame.pointerX = frame.pointerY = -1;
        if (titleFlat_) drawTitleFlatMap();
        ui_.begin(overlay_, input, window_, uiScale(), uiTime_);
        ui_.setInert(true);
        titleGraph_.drawTitle(frame, overlay_, ui_);
        ui_.setInert(false);
        ui_.end();
        titleGraph_.takeTitleCamera();
        drawPauseMenu();
        if (input.wasKeyPressed(VK_ESCAPE)) pauseOptions_ = false;
        return;
    }
    frame.pointerX = input.mouseX();
    frame.pointerY = input.mouseY();
    frame.clicked = input.wasMouseClicked();
    frame.primaryDown = input.isMouseDown();
    frame.released = input.wasMouseReleased();
    frame.wheel = input.wheel();
    frame.settings = this;
    if (!titleSavesRead_) readTitleSaves();
    frame.saves = titleSaves_;
    frame.saveValue = [this](int place, std::string_view name, int entry) { return titleSaveValue(place, name, entry); };
    fillFilesFrame(frame, titleProject_);
    titleGames_.clear();
    const auto show = [&](const GameAnnouncement& game, std::string address, bool hosted) {
        if (game.project == titleProject_)
            titleGames_.push_back({game.name, std::move(address), game.players, game.maxPlayers, hosted, game.info, trText(whyNotJoin(game))});
    };
    for (const GameFinder::Game& game : gameFinder_.games()) show(game, game.address.toString(), game.hosted);
    // ... and those of friends, over the service of the project (platform/Online.h)
    if (online_.running() && gameFinder_.running())
        for (const Online::Game& game : online_.games())
            if (std::ranges::find(gameFinder_.games(), game.match.id, &GameFinder::Game::id) == gameFinder_.games().end()) // (not twice)
                show(game.match, game.address, true);
    std::ranges::stable_partition(titleGames_, [](const auto& game) { return game.problem.empty(); }); // (of another version: last)
    frame.games = titleGames_;
    fillKeysFrame(frame);
    // The races of the project (nodes "Races to choose", "Choose a race"): before a world the choice is the wish the
    // game brings to the server (race_, kept in the settings) - the server gives it if its project offers it
    screenRaces_.clear();
    frame.ownRace = 0;
    if (titleRaces_)
        for (const RaceDef& def : titleRaces_->races) {
            if (def.name == race_) frame.ownRace = (int)screenRaces_.size() + 1;
            screenRaces_.push_back({.name = def.name, .text = def.advantage, .index = (int)screenRaces_.size()});
        }
    frame.races = screenRaces_;
    if (titleFlat_) drawTitleFlatMap(); // (its level lies under the title)
    const int page = titleGraph_.menuPage();
    ui_.begin(overlay_, input, window_, uiScale(), uiTime_);
    titleGraph_.drawTitle(frame, overlay_, ui_);
    ui_.end();
    // What went wrong (the server does not answer ...): at the bottom, in the middle
    const float s = uiScale(), mw = std::min((float)viewWidth() - 32 * s, 460 * s);
    drawMenuMessage({((float)viewWidth() - mw) * 0.5f, (float)viewHeight() - (kMessageHeight + 36) * s, mw, 0});
    if (titleGraph_.menuPage() != page) ui_.focus(0); // another page: its first entry
    for (const ScreenGraph::SettingStep& step : titleGraph_.takeSettingSteps())
        if (step.step != 0) changeSetting(step.key, step.step);
        else typeSetting(step.key, step.typed);
    tellTitleAbort();
    applyKeyRequest(titleGraph_);
    titleGraph_.takePresses(); // (no rules run yet that a named button could tell)
    if (const std::optional<int> race = titleGraph_.takeChosenRace(); race && *race >= 1 && *race <= (int)screenRaces_.size()) {
        race_ = screenRaces_[(size_t)*race - 1].name;
        saveSettings();
    }
    titleGraph_.takeChosenSide(); // (sides are chosen in a world: the server puts a new player on one)
    if (const std::optional<std::string> gone = titleGraph_.takeDeleteWorld()) deleteTitleSave(*gone);
    if (const std::optional<ScreenGraph::TitleCamera> at = titleGraph_.takeTitleCamera()) { // (it stays)
        if (titleFlat_) {
            titleFlatCamera_.x = at->x, titleFlatCamera_.y = at->y;
        } else {
            menuSpot_.position = {at->x, at->y, at->z};
            menuSpot_.yaw = radians(at->yaw);
            menuSpot_.pitch = radians(at->pitch);
        }
    }
    const std::optional<ScreenGraph::Start> start = titleGraph_.takeStart();
    std::optional<std::string> join = titleGraph_.takeJoin();
    if (join) // (the code of a game in the own network stands for its address)
        if (const std::optional<NetAddress> address = parseJoinCode(*join)) join = address->toString();
    if (titleGraph_.takeGamesAsked() && !start && !join) gameFinder_.update(uiTime_); // (not on into a match)
    else if (gameFinder_.running()) gameFinder_.stop();
    takeFriendRequests(titleGraph_);
    if (const std::optional<std::string> text = titleGraph_.takeCopy()) window_.setClipboardText(*text);
    for (const ScreenGraph::Command command : titleGraph_.takeCommands()) {
        using C = ScreenGraph::Command;
        if (command == C::Quit) {
            quitGame();
            return;
        }
        if (command == C::Options || command == C::Controls) {
            pauseOptions_ = true;
            optionsOnlyControls_ = command == C::Controls;
            ui_.focus(0);
        } // (the other commands belong to a match: there is none)
    }
    if (start && titleGraph_.hasLoading()) {
        titleStart_ = *start;
        titleStartPictures_ = 0;
        screen_ = Screen::Connecting;
    } else if (start) {
        startTitleWorld(*start);
    } else if (join) {
        if (join->empty()) {
            menuMessage_ = tr("Enter the address of the server first.");
            menuMessageIsError_ = true;
        } else {
            addressInput_ = *join;
            startOnline(addressInput_);
        }
    } else if (input.wasKeyPressed(VK_ESCAPE) && titleGraph_.menuBack()) {
        ui_.focus(0);
    }
}

// The settings of the program by key: what the row of one shows (shown) and what a step of the player does (step
// -1/+1; a switch flips on any) or what they typed (typed: only a setting that shows Shown::typed takes it). false = no such setting here. The options page of the engine (drawOptionsPage) shows
// the same ones; a project puts those its game needs onto a page of its own menu
bool Game::setting(std::string_view key, ScreenSettings::Shown* shown, int step, const std::string* typed) {
    // A setting with levels: its name, the level as text, where it stands, and how to step
    auto levels = [&](const std::string& name, const std::string& value, Steps steps, auto&& cycle) {
        if (shown) *shown = {.label = name, .value = value, .position = steps.index, .count = steps.count};
        if (step != 0) cycle(step);
        return true;
    };
    auto toggle = [&](const std::string& name, bool on, auto&& flip) {
        if (shown) *shown = {.label = name, .isSwitch = true, .on = on};
        if (step != 0) flip();
        return true;
    };
    // --- a setting of the project for a new world (the title screen: "Start a world" plays what is chosen here)
    if (key.starts_with("world:")) {
        const std::string_view name = key.substr(6);
        for (size_t i = 0; i < titleSettings_.size() && i < titleOptions_.size(); ++i) {
            const ProjectSetting& setting = titleSettings_[i];
            if (setting.name != name) continue;
            int& option = titleOptions_[i];
            const int count = (int)setting.options.size();
            option = std::clamp(option, 0, count - 1);
            return levels(titleGraph_.projectText(setting.name), titleGraph_.projectText(setting.options[(size_t)option].label),
                          {option, count},
                          [&](int d) { option = std::clamp(option + d, 0, count - 1); }); // (stops at the ends)
        }
        return false;
    }
    // --- display, sound
    if (key == "language") {
        const std::vector<Language>& all = languages();
        int at = 0;
        for (int i = 0; i < (int)all.size(); ++i)
            if (all[(size_t)i].code == currentLanguage()) at = i;
        return levels(tr("Language"), all[(size_t)at].name, {at, (int)all.size()}, [&](int d) { cycleLanguage(d); });
    }
    if (key == "display_mode")
        return levels(tr("Display mode"), displayModeValue(), optionSteps(Option::Display), [&](int d) { cycleDisplayMode(d); });
    if (key == "vsync") return toggle(tr("VSync"), vsync_, [&] { toggleVsync(); });
    if (key == "max_fps") { // (the options of the engine take any number: here the usual ones)
        static constexpr int kLimits[] = {30, 60, 75, 90, 120, 144, 165, 240, 0}; // 0 = unlimited
        constexpr int kCount = (int)std::size(kLimits);
        int at = kCount - 1;
        for (int i = kCount - 2; i >= 0; --i)
            if (maxFps_ > 0 && maxFps_ <= kLimits[i]) at = i;
        return levels(tr("Max. FPS"), maxFps_ > 0 ? std::format("{}", maxFps_) : std::string(tr("unlimited")), {at, kCount},
                      [&](int d) {
                          setMaxFps(kLimits[std::clamp(at + d, 0, kCount - 1)]);
                          maxFpsInput_ = maxFps_ > 0 ? std::format("{}", maxFps_) : std::string();
                      });
    }
    if (key == "background_fps")
        return levels(tr("FPS in the background"),
                      backgroundFps_ > 0 ? std::format("{}", backgroundFps_) : std::string(tr("like Max. FPS")),
                      optionSteps(Option::BackgroundFps), [&](int d) { cycleBackgroundFps(d); });
    if (key == "interface_size" && screenFitsWindow()) return false;
    if (key == "interface_size")
        return levels(tr("Interface size"), std::format("{} %", uiScalePercent_), optionSteps(Option::UiScale),
                      [&](int d) { cycleUiScale(d); });
    if (key == "volume")
        return levels(tr("Volume"), volume_ > 0 ? std::format("{} %", volume_) : std::string(tr("off")),
                      optionSteps(Option::Volume), [&](int d) { cycleVolume(d); });
    if (key == "music_volume")
        return levels(tr("Music volume"), musicVolume_ > 0 ? std::format("{} %", musicVolume_) : std::string(tr("off")),
                      optionSteps(Option::MusicVolume), [&](int d) { cycleMusicVolume(d); });
    if (key == "sound_output") { // the default one of the system, then every output there is
        std::vector<AudioDevice::Output> all = audio_.device().outputs();
        if (all.empty()) return false; // (no sound at all: nothing to choose)
        const auto chosen = std::ranges::find(all, soundOutput_.id, &AudioDevice::Output::id);
        int at = soundOutput_.id.empty() ? 0 : (int)(chosen - all.begin()) + 1;
        const bool missing = at > (int)all.size(); // unplugged: stays chosen and plays again when it is back
        if (missing) all.push_back({.id = soundOutput_.id, .name = trf("not connected: {}", soundOutput_.name)});
        return levels(tr("Sound output"), at == 0 ? std::string(tr("as in the system##output")) : all[(size_t)at - 1].name,
                      {at, (int)all.size() + 1}, [&](int d) {
                          const int to = std::clamp(at + d, 0, (int)all.size());
                          if (to == at) return;
                          soundOutput_ = to == 0 ? AudioDevice::Output{} : all[(size_t)to - 1];
                          audio_.device().choose(soundOutput_.id);
                          saveSettings();
                      });
    }
    if ((key == "mouse_sensitivity" || key == "mouse_vertical") && !mouseTurnsView()) return false;
    if (key == "mouse_sensitivity" || key == "mouse_vertical") { // (the arrows of a menu row: steps of 0.05)
        const bool vertical = key == "mouse_vertical";
        float& value = vertical ? mouseVertical_ : mouseSensitivity_;
        const float lo = vertical ? kMinMouseVertical : kMinMouseSensitivity;
        const float hi = vertical ? kMaxMouseVertical : kMaxMouseSensitivity;
        const int at = (int)std::lround((value - lo) / kMouseStep), count = (int)std::lround((hi - lo) / kMouseStep) + 1;
        if (typed) { // a number typed into the field of the row: taken if it lies within the range
            if (const std::optional<float> number = parseMouseValue(*typed); number && *number >= lo && *number <= hi) {
                value = *number;
                saveSettings();
            }
            return true;
        }
        levels(vertical ? tr("Vertical multiplier") : tr("Mouse sensitivity"), std::format("{:.2f}", value), {at, count},
               [&](int d) {
                   value = std::clamp(lo + (float)std::clamp(at + d, 0, count - 1) * kMouseStep, lo, hi);
                   saveSettings();
               });
        if (shown) shown->typed = true;
        return true;
    }
    if (key == "screen_shake") return toggle(tr("Screen shake on hits"), screenShake_, [&] { toggleScreenShake(); });
    if (key == "vibration")
        return levels(tr("Gamepad vibration"), vibration_ > 0 ? std::format("{} %", vibration_) : std::string(tr("off")),
                      optionSteps(Option::Vibration), [&](int d) { cycleVibration(d); });
    if (key == "button_pictures") { // (a gamepad does not always say what is printed on it)
        static constexpr const char* kNames[] = {trKey("automatic##buttons"), "Xbox", "PlayStation", "Nintendo", trKey("by place##buttons")};
        Input& input = window_.input();
        return levels(tr("Button pictures"), tr(kNames[input.padPictures()]), optionSteps(Option::PadPictures), [&](int d) {
            input.choosePadPictures(input.padPictures() + d);
            saveSettings();
        });
    }
    if (key == "minimap_turns" && ((screen_ == Screen::Playing && !screenGraph_.mayShow(ScreenGraph::Map)) ||
                                   (screen_ != Screen::Playing && title_ && !titleGraph_.mayShow(ScreenGraph::Map)))) return false;
    if (key == "minimap_turns")
        return toggle(tr("Minimap turns with you"), minimapTurns_, [&] {
            minimapTurns_ = !minimapTurns_;
            saveSettings();
        });
    // --- graphics: one choice for all of them, then those of the picture a screen rune draws or of the world in 3D
    if (key == "graphics_quality") {
        if (pictureShown() && !pictureParts()) return false; // (a game of plain pictures has nothing to choose)
        static constexpr const char* kNames[] = {trKey("low"), trKey("medium"), trKey("high"), trKey("very high")};
        const int level = graphicsLevel(), count = (int)std::size(kNames);
        // (an own mixture stands beside the levels: any step leads back to one of them)
        return levels(tr("Graphics quality"), level < 0 ? tr("custom##graphics") : tr(kNames[level]), {level, level < 0 ? 0 : count},
                      [&](int d) {
                          const int to = level < 0 ? (d < 0 ? 1 : 2) : std::clamp(level + d, 0, count - 1);
                          if (to != level) setGraphicsLevel(to);
                      });
    }
    if (pictureShown()) {
        static constexpr std::string_view kWorldKeys[] = {"render_scale", "shader_detail", "antialiasing", "shadows", "water_reflection", "clouds",
                                                          "light_shafts", "bloom", "occlusion", "color_grading", "plants"};
        if (std::ranges::find(kWorldKeys, key) != std::end(kWorldKeys)) return pictureSetting(key, shown, step);
    }
    if (key == "render_scale")
        return levels(tr("Render resolution"),
                      renderScale_ == Renderer::kAutoRenderScale ? trf("automatic ({} %)", renderer_.effectiveRenderScale())
                                                                 : std::format("{} %", renderScale_),
                      optionSteps(Option::RenderScale), [&](int d) { cycleRenderScale(d); });
    if (key == "shader_detail")
        return levels(tr("Shader detail"), simpleShading_ ? tr("simple") : tr("full"), optionSteps(Option::Shading),
                      [&](int d) { cycleShading(d); });
    if (key == "antialiasing")
        return levels(tr("Antialiasing"), msaaValue(), optionSteps(Option::Msaa), [&](int d) { cycleMsaa(d); });
    if (key == "shadows")
        return levels(tr("Shadows"), shadowsValue(), optionSteps(Option::Shadows), [&](int d) { cycleShadows(d); });
    if (key == "water_reflection")
        return levels(tr("Water reflection"), reflectionsValue(), optionSteps(Option::Reflections),
                      [&](int d) { cycleReflections(d); });
    if (key == "clouds")
        return levels(tr("Clouds"), cloudQualityValue(), optionSteps(Option::Clouds), [&](int d) { cycleCloudQuality(d); });
    if (key == "light_shafts")
        return levels(tr("Light shafts"), lightShaftsValue(), optionSteps(Option::Shafts), [&](int d) { cycleLightShafts(d); });
    if (key == "bloom") return toggle(tr("Bloom"), bloom_, [&] { togglePostEffect(bloom_); });
    if (key == "occlusion") return toggle(tr("Occlusion"), ambientOcclusion_, [&] { togglePostEffect(ambientOcclusion_); });
    if (key == "color_grading") return toggle(tr("Color grading"), colorGrading_, [&] { togglePostEffect(colorGrading_); });
    // --- the host's switch: "/ki" in the chat starts Claude Code on this machine
    if (key == "ai_chat" && mode_ == Mode::Online && host_.isRunning())
        return toggle(tr("AI in the chat (Claude Code)"), aiChat_, [&] {
            aiChat_ = !aiChat_;
            host_.consoleLine(aiChat_ ? "ai on" : "ai off");
            saveSettings();
        });
    return false;
}

// What the screen rune can ask for in this frame (the pointer and the keys of the menu are set by who draws)
ScreenGraph::Frame Game::screenFrame(std::vector<std::string>& actionKeys) {
    const MatchState& match = match_.state();
    const bool online = mode_ == Mode::Online;
    const bool hosting = online && host_.isRunning();
    screenWorld_ = hosting ? host_.worldName() : online ? serverName_ : localStore_ ? pathToUtf8(localStore_->dir().filename()) : "";
    // The addresses friends of a host enter ("-" = none), and where a client is connected to
    screenPort_ = hosting ? std::format("{}", host_.port()) : "-";
    screenInternet_ = hosting && !hostAddresses_.ipv6.empty() ? std::format("[{}]:{}", hostAddresses_.ipv6, host_.port()) : "-";
    screenNetwork_ = hosting && !hostAddresses_.ipv4.empty() ? std::format("{}:{}", hostAddresses_.ipv4, host_.port()) : "-";
    screenCode_ = "-";
    if (NetAddress address; hosting && !hostAddresses_.ipv4.empty())
        if (std::string error; resolveAddress(screenNetwork_, kDefaultPort, address, error)) screenCode_ = joinCode(address);
    screenAddress_ = online && !hosting ? net_.addressText() : "-";
    const double skyTime = remotes_.serverSeconds().value_or(time_);
    // The player list, the messages and the chat lines (newest first) for a rune that draws them itself
    screenPlayers_.clear();
    for (const PlayerInfo& p : remotes_.roster())
        screenPlayers_.push_back({.text = p.name, .color = p.color, .me = p.id == ownId(), .computer = p.npc, .id = p.id,
                                  .detail = sideAndRace(p.faction, p.race),
                                  .ink = rgbToRgba(kPlayerColors[p.color % kPlayerColorCount])});
    screenMessages_.clear();
    for (auto n = notices_.rbegin(); n != notices_.rend(); ++n)
        if (n->until >= time_)
            screenMessages_.push_back({.text = n->text, .ink = n->color, .alpha = std::clamp(n->until - time_, 0.0f, 1.0f)});
    fillScreenChat();
    // The build mode: what would be placed, its cost and what speaks against it ({build_name} ... of a text)
    screenBuildName_.clear(), screenBuildCost_.clear(), screenBuildProblem_.clear(), screenBuildBack_.clear();
    if (buildMode_ && inGameView()) {
        const StructureView spot = buildCandidate();
        const StructureDef& def = structureDef(structureDefs_, spot.kind);
        screenBuildName_ = shownName(def.name); // (content of the project: not translated)
        for (const Ingredient& in : def.cost)
            if (in.item != 0)
                screenBuildCost_ += std::format("{}{} {}", screenBuildCost_.empty() ? "" : ", ", in.count,
                                                itemName(*findItem(in.item)));
        screenBuildProblem_ = buildProblem(spot);
        screenBuildBack_ = tearDownBack();
    }
    // The title of a project has the actions of its character too: its pages use the same buttons as those of a match
    const bool onTitle = screen_ != Screen::Playing && title_;
    if (onTitle) describeCommands();
    const std::vector<CharacterAction>& actions = (onTitle ? titleStyles_.character(0) : ownCharacter()).actions;
    actionKeys.clear(); // what the player presses for each action ("{key NAME}" in a text)
    ActionBits actionsHeld = 0;
    for (size_t a = 0; a < actions.size(); ++a) {
        actionKeys.push_back(bindings_.actionLabel(a));
        if (a < kMaxCharacterActions && (onTitle ? bindings_.actionHeldInMenu(a) : bindings_.actionHeld(a))) actionsHeld |= 1u << a;
    }
    ScreenGraph::Frame frame{.picture = pictures_,
            .health = ownHealth_,
            .maxHealth = ownMaxHealth(),
            .stamina = ownStaminaShare(),
            .secondsLeft = match_.active() ? match.secondsLeft : -1.0f,
            .enemies = match.enemiesLeft,
            .won = match_.active() && match_.state().phase == PhaseKind::Won,
            .lost = match_.active() && match_.state().phase == PhaseKind::Lost,
            .inventory = &inventory_.view(),
            .width = (float)viewWidth(),
            .height = (float)viewHeight(),
            .scale = uiScale(),
            .seconds = singlePlayerPaused() ? 0.0f : frameSeconds_,
            .time = time_,
            .actions = actions,
            .actionsHeld = actionsHeld,
            .actionKeys = actionKeys,
            .bindings = &bindings_,
            .speed = player_.state().horizontalSpeed(),
            .forward = player_.state().velForward,
            .onGround = player_.state().onGround,
            .powers = player_.state().powers,
            .online = online,
            .hosting = hosting,
            .players = online ? humanCount() : 1,
            .pingMs = online ? (int)net_.pingMs() : 0,
            .paused = pauseMenuVisible() && (!online || hostSolo_),
            .world = screenWorld_,
            .port = screenPort_,
            .address = screenAddress_,
            .internet = screenInternet_,
            .network = screenNetwork_,
            .code = screenCode_,
            .defeated = ownDead(),
            .reviveSeconds = ownReviveSeconds(), // (the server says it: the rules may bring a player back sooner)
            .defeatedFor = ownDead() ? time_ - deadSince_ : 0.0f,
            .backFor = time_ - backSince_,
            .killer = killedBy_,
            .reviveWhere = worldSettings_.factions ? 2 : match_.spawnOf(ownId(), structureDefs_) ? 1 : 0,
            .camp = worldSettings_.factions ? std::string_view(factionDef(ownFaction()).name) : std::string_view(),
            .hour = clock_.hours(),
            .clouds = cloudCover(clock_, skyTime, worldSeed_),
            .wind = windStrength(clock_, skyTime, worldSeed_),
            .roster = screenPlayers_,
            .messages = screenMessages_,
            .chat = screenChat_,
            .playerList = bindings_.held(Command::Players) && !buildMode_, // (the built-in list: only online)
            .typing = chatOpen_,
            .messagesBottom = screenMessagesBottom_,
            .server = serverName_,
            .gatherLook = actionLook(0),
            .craftLook = actionLook(1),
            .buildLook = actionLook(2),
            .pouchLeft = pouchLeft_,
            .building = buildMode_ && inGameView(),
            .buildName = screenBuildName_,
            .buildCost = screenBuildCost_,
            .buildProblem = screenBuildProblem_,
            .buildBack = screenBuildBack_};
    frame.padUsed = window_.input().padActive(); // (while playing drawHud says it: not under a menu)
    frame.padBrand = window_.input().padBrand();
    frame.padBattery = window_.input().padBattery(), frame.padCharging = window_.input().padCharging();
    frame.padNumber = window_.input().padNumber();
    for (int i = 0; i < Input::kPadSlots; ++i) {
        frame.pads[(size_t)i] = window_.input().padSlot(i + 1);
        if (window_.input().wasPadTouched(i + 1)) frame.padsTouched |= 1u << i;
    }
    frame.mouseUsed = !window_.input().mouseResting();
    followGround();
    frame.groundLoading = groundLoading_, frame.groundShare = groundShare_;
    const GameAudio::Speech& speech = audio_.speaking();
    frame.speech = speech.name, frame.speaking = speech.playing, frame.speechLevel = speech.level, frame.speechSeconds = speech.seconds;
    fillRaceSideFrame(frame);
    return frame;
}

// A part of the built-in HUD drawn into another overlay (a screen rune places it: ScreenGraph, node "Draw a part of the
// built-in HUD"). The functions that draw the parts write into overlay_: for the time of the call that is `into`
void Game::drawHudPart(int part, Overlay& into, float scale) {
    if (character_.blend() >= 0.5f) return; // (the character view covers the HUD)
    std::swap(overlay_, into);
    using Part = ScreenGraph::Part;
    if (part == Part::Vitals && !choosing_) partNoticesBottom_ = drawVitalsAndHotbar(scale);
    else if (part == Part::Map && !ownDead() && !sideView()) drawMinimap(scale);
    else if (part == Part::Resources && !sideView()) {
        const float left = drawMaterials(scale);
        pouchLeft_ = left / scale; // (where a screen rune's own action bar ends: "Actions of the match")
        if (match_.active() && !ownDead() && !screenGraph_.drawsActions()) drawActionBar(scale, left);
    }
    std::swap(overlay_, into);
}

// What nodes of the screen rune asked for while it ran (an entry of its menu, a button on its screen)
void Game::runScreenCommands(ScreenGraph& graph) {
    takeFriendRequests(graph);
    if (const std::optional<std::string> text = graph.takeCopy()) window_.setClipboardText(*text);
    auto openMenu = [&] {
        window_.setMouseCaptured(false);
        if (embedded_) pauseMenu_ = true; // (inside the editor a free mouse alone does not open the menu)
    };
    for (const ScreenGraph::Command command : graph.takeCommands()) {
        using C = ScreenGraph::Command;
        switch (command) {
        case C::OpenMenu: openMenu(); break;
        case C::CloseMenu: window_.setMouseCaptured(true); break;
        case C::Options:
        case C::Controls: // (the options page with only the key bindings: the project draws the rest itself)
            openMenu();
            pauseOptions_ = true;
            optionsOnlyControls_ = command == C::Controls;
            ui_.focus(0);
            break;
        case C::Character: openCharacter(); break;
        case C::DebugPanel:
            window_.setMouseCaptured(false);
            debugPanel_ = true; // the panel on the right instead of the menu
            break;
        case C::Leave: leaveSession(leaveMessage(), false); return; // (the match is over: nothing else applies)
        case C::Quit: quitGame(); return;
        }
    }
}

// ---------------------------------------------------------------------------
// Debug panel on the right (F2): small, so the game stays visible and you see the effect right away.
// Online everything applies to all players (the server runs clock, moon and NPC switch).
// ---------------------------------------------------------------------------
void Game::drawDebugPanel() {
    const float s = uiScale() * 0.9f;
    const float W = (float)viewWidth();
    Overlay& o = overlay_;
    ui_.begin(o, window_.input(), window_, s, uiTime_);

    // Only what this world has: sky, weather, water and the picture belong to a world in 3D, the figure and the
    // collision to any world; a game on the screen has none of it. What a project needs for trying out its own game
    // (a phase over, enemies gone) is a page of its own menu (e.g. the debug page of the example "Verteidigung").
    const bool outdoors = !worldSettings_.empty && !flatMap(), world = outdoors || flatMap(); // (a map in 2D has no sky)
    const float pw = 270 * s, m = 10 * s, rowH = 24 * s, sliderH = 40 * s, gap = 5 * s;
    const float px = W - pw - 12 * s, py = 56 * s, x = px + m, w = pw - 2 * m;
    // (a map in 2D has its time of day too: sun, moon and night light it - game/FlatView lighting)
    const int sliders = outdoors ? 5 : world ? 1 : 0;            // time of day, moon, clouds, cirrus, wind
    const int rows = (outdoors ? 6 : world ? 1 : 0) + (world ? 3 : 0); // switches and choices
    const float ph = m + Overlay::lineHeight(s) + 8 * s + (float)sliders * (sliderH + gap) + (float)rows * (rowH + gap) +
                     Overlay::lineHeight(s) + m;
    panel(o, px, py, pw, ph, s);
    float cy = py + m;
    o.text(x, cy, tr("Debug"), UiColor::kAccent, s, true, FontStyle::Bold);
    const std::string hint = trf("{} {}: back to the game", keyPicture(VK_F1 + 1), keyPicture(VK_ESCAPE));
    o.text(x + w - Overlay::textWidth(hint, s * 0.85f), cy + 2 * s, hint, UiColor::kTextDim, s * 0.85f);
    cy += Overlay::lineHeight(s) + 8 * s;

    bool timeChanged = false, stop = false, moonChanged = false, cloudsChanged = false, cirrusChanged = false;
    bool windChanged = false, weather = false, npcs = false, camera = false, fly = false, ambience = false;
    bool collision = false, rainChanged = false, mistChanged = false;
    int water = 0, picture = 0;
    float time = clock_.time, moon = clock_.moonPhase;
    const double serverTime = remotes_.serverSeconds().value_or(time_);
    float clouds = cloudCover(clock_, serverTime, worldSeed_);
    float cirrus = cirrusAmount(clock_, serverTime, worldSeed_);
    float wind = windStrength(clock_, serverTime, worldSeed_);
    float rain = rainAmount(clock_, serverTime, worldSeed_), mist = mistAmount(clock_);
    const bool weatherRuns = clock_.clouds < 0 && clock_.cirrus < 0 && clock_.wind < 0;
    if (world) {
        timeChanged = ui_.slider(tr("Time of day"), time, 0.0f, clock_.cycleSeconds(),
                                 clockText(clock_) + (clock_.isNight() ? tr(" night") : ""), x, cy, w, sliderH);
        cy += sliderH + gap;
        stop = ui_.checkbox(tr("Time runs"), !clock_.stopped, x, cy, w, rowH);
        cy += rowH + gap;
    }
    if (outdoors) {
        moonChanged = ui_.slider(tr("Moon"), moon, 0.0f, 0.999f,
                                 std::format("{} {:.0f} %", tr(moonPhaseName(moon)), moon * 100.0f), x, cy, w, sliderH);
        cy += sliderH + gap;
        // Clouds: set fixed (slider) or let the weather change
        cloudsChanged = ui_.slider(tr("Clouds"), clouds, 0.0f, 1.0f,
                                   std::format("{:.0f} %{}", clouds * 100.0f, clock_.clouds < 0 ? tr(" (weather)") : ""),
                                   x, cy, w, sliderH);
        cy += sliderH + gap;
        cirrusChanged = ui_.slider(tr("Cirrus"), cirrus, 0.0f, 1.0f,
                                   std::format("{:.0f} %{}", cirrus * 100.0f, clock_.cirrus < 0 ? tr(" (weather)") : ""),
                                   x, cy, w, sliderH);
        cy += sliderH + gap;
        windChanged = ui_.slider(tr("Wind"), wind, 0.0f, 1.0f,
                                 std::format("{:.0f} % · {:.0f} m/s{}", wind * 100.0f, windSpeed(wind),
                                             clock_.wind < 0 ? tr(" (weather)") : ""),
                                 x, cy, w, sliderH);
        cy += sliderH + gap;
        rainChanged = ui_.slider(tr("Rain"), rain, 0.0f, 1.0f,
                                 std::format("{:.0f} %{}", rain * 100.0f, clock_.rain < 0 ? tr(" (weather)") : ""), x, cy,
                                 w, sliderH);
        cy += sliderH + gap;
        mistChanged = ui_.slider(tr("Mist"), mist, 0.0f, 1.0f, std::format("{:.0f} %", mist * 100.0f), x, cy, w, sliderH);
        cy += sliderH + gap;
        // Weather: clouds and wind change by themselves or stay fixed as they are right now
        weather = ui_.checkbox(tr("Weather changes"), weatherRuns, x, cy, w, rowH);
        cy += rowH + gap;
    }
    if (world) {
        npcs = ui_.checkbox(tr("NPCs stopped (F9)"), npcsPaused_, x, cy, w, rowH);
        cy += rowH + gap;
        camera = ui_.checkbox(tr("Coordinates (F3)"), showCamera_, x, cy, w, rowH);
        cy += rowH + gap;
    }
    if (outdoors) {
        fly = ui_.checkbox(tr("Fly (F4)"), flying(), x, cy, w, rowH);
        cy += rowH + gap;
        // Ambience (only for this player; number = particles in the picture, to estimate the cost)
        ambience = ui_.checkbox(tr("Ambience"), showAmbience_, x, cy, w, rowH,
                                showAmbience_ ? trf("{} particles", particles_.size()) : "");
        cy += rowH + gap;
    }
    if (world) {
        collision = ui_.checkbox(tr("Show collision"), showCollision_, x, cy, w, rowH);
        cy += rowH + gap;
    }
    if (outdoors) {
        static constexpr const char* kWaterViews[] = {trKey("normal"), trKey("Fresnel"), trKey("Normals"),
                                                      trKey("reflection only"), trKey("SSR/probe")};
        water = ui_.choice(tr("Water"), tr(kWaterViews[waterView_]), x, cy, w, rowH);
        cy += rowH + gap;
        // View the post-processing individually (like --post-view)
        static constexpr const char* kPostViews[] = {trKey("normal"), trKey("occlusion only"), trKey("bloom only")};
        picture = ui_.choice(tr("Image"), tr(kPostViews[postView_]), x, cy, w, rowH);
        cy += rowH + gap;
        o.text(x, cy, trf("Day {:.0f} min, night {:.0f} min, moon +{:.0f} %/night", clock_.daySeconds() / 60.0f,
                          clock_.nightSeconds() / 60.0f, kMoonStepPerNight * 100.0f),
               UiColor::kTextDim, s * 0.85f);
    } else {
        o.text(x, cy, world ? tr("A map in 2D: no weather or water") : tr("A game on the screen: no world to set"),
               UiColor::kTextDim, s * 0.85f);
    }
    ui_.end();

    if (stop) toggleClockStopped();
    if (timeChanged) setClockTime(time);
    if (moonChanged) setMoonPhase(moon);
    if (cloudsChanged) setClouds(clouds);
    if (cirrusChanged) setCirrus(cirrus);
    if (windChanged) setWind(wind);
    if (rainChanged) setRain(rain);
    if (mistChanged) setMist(mist);
    if (weather) {
        setClouds(weatherRuns ? cloudCover(clock_, serverTime, worldSeed_) : -1.0f);
        setCirrus(weatherRuns ? cirrusAmount(clock_, serverTime, worldSeed_) : -1.0f);
        setWind(weatherRuns ? windStrength(clock_, serverTime, worldSeed_) : -1.0f);
    }
    if (npcs) toggleNpcs();
    if (camera) toggleCameraInfo();
    if (fly) toggleFlying();
    if (ambience) showAmbience_ = !showAmbience_;
    if (collision) showCollision_ = !showCollision_;
    if (water) {
        waterView_ = ((waterView_ + water) % 5 + 5) % 5;
        renderer_.setWaterView(waterView_);
    }
    if (picture) {
        postView_ = ((postView_ + picture) % 3 + 3) % 3;
        renderer_.setPostView(postView_);
    }
}

// The side and the race of a player beside their name, as far as the project has them
std::string Game::sideAndRace(Faction side, Race race) const {
    const std::string& people = raceDef(race).name;
    if (!worldSettings_.factions) return people;
    return factionDef(side).name + (people.empty() ? "" : " · ") + people;
}

// ---------------------------------------------------------------------------
// Character view
// ---------------------------------------------------------------------------
void Game::drawCharacterScreen() {
    const float s = uiScale();
    // Race, the faction where the project has sides (Project::factions), and where one plays
    std::string who = raceDef(player_.race()).name;
    if (worldSettings_.factions) who += (who.empty() ? "" : " · ") + factionDef(ownFaction()).name;
    const std::string where = mode_ != Mode::Online ? localStore_ ? pathToUtf8(localStore_->dir().filename()) : tr("Local game") : serverName_;
    CharacterScreen::Info info{
        .name = nameInput_,
        .color = kPlayerColors[ownColorIndex()],
        .subtitle = who.empty() ? where : mode_ == Mode::Online ? trf("{} · on {}", who, where) : std::format("{} · {}", who, where),
        .closeKey = bindings_.label(Command::Character),
    };
    if (mode_ == Mode::Online)
        for (const PlayerInfo& p : remotes_.roster())
            if (p.id == net_.playerId()) info.name = p.name; // as the server assigned it
    // (the recipes stand left of the slots: Game::drawCrafting or the rune "Craft" - at least 170 units, margins and a little slack for rounding)
    const float recipeRoom = recipes_.empty() ? 0.0f : 206 * s;
    if (character_.draw(overlay_, window_.input(), inventory_, info, s, (float)viewWidth(),
                        (float)viewHeight(), time_, recipeRoom))
        closeCharacter();
    if (character_.blend() <= 0.9f) return;
    if (screenGraph_.hasCharacter()) { // the project draws the recipes itself (event "Draw the character view")
        std::vector<std::string> keys;
        ScreenGraph::Frame frame = screenFrame(keys);
        fillCraftFrame(frame);
        frame.pointerX = window_.input().mouseX(); // (for lists that scroll)
        frame.pointerY = window_.input().mouseY();
        frame.wheel = window_.input().wheel();
        frame.clicked = window_.input().wasMouseClicked();
        frame.primaryDown = window_.input().isMouseDown();
        frame.released = window_.input().wasMouseReleased();
        frame.seconds = frameSeconds_;
        ui_.begin(overlay_, window_.input(), window_, s, uiTime_);
        screenGraph_.drawCharacter(frame, overlay_, ui_);
        ui_.end();
        if (const std::optional<int> recipe = screenGraph_.takeCraft()) actions_.craftRecipe((uint8_t)(*recipe - 1));
        return;
    }
    if (!recipes_.empty() && screenGraph_.part(ScreenGraph::Part::Build)) drawCrafting(s);
}

// The recipes of a match for a screen rune (node "Recipe"): as drawCrafting shows them
void Game::fillCraftFrame(ScreenGraph::Frame& frame) {
    screenRecipes_.clear();
    const Inventory& inv = inventory_.view();
    for (const Recipe& r : recipes_) {
        ScreenGraph::Frame::Recipe shown;
        if (const ItemDef* result = findItem(r.result)) {
            shown.item = r.result;
            // (the name of a station is content of the project: named by a structure template that serves as it)
            std::string station;
            for (const StructureDef& def : structureDefs_)
                if (!r.station.empty() && def.station == r.station && station.empty()) station = shownName(def.name);
            shown.name = r.station.empty() ? itemName(*result)
                                           : std::format("{} · {}", itemName(*result), station.empty() ? r.station : station);
            for (const Ingredient& in : r.needs) {
                if (in.item == 0) continue;
                const std::string part = std::format("{} {}", in.count, itemName(*findItem(in.item)));
                shown.needs += (shown.needs.empty() ? "" : ", ") + part;
                if (craftSupply(inv, in.item) < in.count) shown.missing += (shown.missing.empty() ? "" : ", ") + part;
            }
            shown.here = r.station.empty() || nearStation(match_.structures(), structureDefs_, player_.state().feet, r.station);
            shown.can = shown.here && canCraft(inv, r);
        }
        screenRecipes_.push_back(std::move(shown)); // (a recipe of an unknown item stays, empty: places keep counting)
    }
    frame.recipes = screenRecipes_;
    frame.craftRoom = character_.leftEdge() / uiScale();
}

// A match: recipes left of the equipment slots. Per recipe icon, name, ingredients (missing ones red) and a button;
// workbench recipes only near a structure that serves as a workbench (rules/Structure.h StructureDef::station)
void Game::drawCrafting(float s) {
    Overlay& o = overlay_;
    const float H = (float)viewHeight();
    const float m = 10 * s, lh = Overlay::lineHeight(s), rowH = 2 * lh + 10 * s, gap = 4 * s;
    const float x = 16 * s, w = std::min(320 * s, character_.leftEdge() - 32 * s);
    if (w < 170 * s) return; // window too narrow: no room next to the figure
    const std::vector<Recipe>& list = recipes_;
    const float h = std::min(H - 32 * s, m + lh + 8 * s + (float)list.size() * (rowH + gap) + m);
    const float y = std::max(16 * s, (H - h) * 0.5f);
    panel(o, x, y, w, h, s);
    ui_.begin(o, window_.input(), window_, s, uiTime_);
    float cy = y + m;
    o.text(x + m, cy, tr("Craft"), UiColor::kAccent, s, true, FontStyle::Bold);
    cy += lh + 8 * s;
    const Inventory& inv = inventory_.view();
    const float px = std::max(1.0f, std::round(2 * s)), icon = kItemIconPixels * px;
    const float buttonW = Overlay::textWidth(tr("Craft"), s) + 16 * s;
    for (size_t i = 0; i < list.size(); ++i) {
        if (cy + rowH > y + h - m) break; // very small window: cut off instead of overflowing
        const Recipe& r = list[i];
        const ItemDef* result = findItem(r.result);
        if (!result) continue;
        // Near its station (as the server checks)? A recipe without one is made by hand
        const bool atBench = r.station.empty() ||
                             nearStation(match_.structures(), structureDefs_, player_.state().feet, r.station);
        const bool ok = atBench && canCraft(inv, r);
        drawItemIcon(o, *result, x + m, cy + (rowH - icon) * 0.5f, px, ok ? 1.0f : 0.5f);
        const float tx = x + m + icon + 8 * s, tw = w - (tx - x) - buttonW - 2 * m;
        // (the name of a station is content of the project: named by a structure template that serves as it)
        std::string station;
        for (const StructureDef& def : structureDefs_)
            if (!r.station.empty() && def.station == r.station && station.empty()) station = shownName(def.name);
        const std::string name = r.station.empty() ? itemName(*result)
                                                   : std::format("{} · {}", itemName(*result), station.empty() ? r.station : station);
        o.text(tx, cy + 2 * s, fitText(name, tw, s), ok ? UiColor::kText : UiColor::kTextDim, s);
        // Ingredients: "3 Holz · 2 Stein", what is missing in red; many of them smaller and in two lines
        auto partOf = [&](const Ingredient& in, bool first) {
            return std::format("{}{} {}", first ? "" : "· ", in.count, itemName(*findItem(in.item)));
        };
        const float needsW = w - (tx - x) - m; // (below the button too)
        float whole = 0;
        for (const Ingredient& in : r.needs)
            if (in.item != 0) whole += Overlay::textWidth(partOf(in, whole == 0), s * 0.85f) + 4 * s;
        const bool  small = whole - 4 * s > needsW;
        const float size = small ? s * 0.65f : s * 0.85f;
        float ix = tx, iy = cy + lh + 4 * s;
        for (const Ingredient& in : r.needs) {
            if (in.item == 0) continue;
            const bool enough = craftSupply(inv, in.item) >= in.count;
            std::string part = partOf(in, ix == tx);
            if (ix > tx && ix + Overlay::textWidth(part, size) > tx + needsW) {
                if (!small || iy > cy + lh + 4 * s) break; // (the second line is full too)
                ix = tx, iy += Overlay::lineHeight(size);
                part = partOf(in, true);
            }
            part = fitText(part, needsW, size);
            o.text(ix, iy, part, enough ? UiColor::kTextDim : UiColor::kError, size);
            ix += Overlay::textWidth(part, size) + 4 * s;
        }
        if (ui_.button(ok ? tr("Craft") : "–", x + w - m - buttonW, cy, buttonW, 20 * s) && ok)
            actions_.craftRecipe((uint8_t)i);
        cy += rowH + gap;
    }
    ui_.end();
}

// Draw the local body or the first-person hands from the same animation sample.
void Game::appendOwnModel(const Camera& firstPerson) {
    // The blow comes from the game logic (updateChopping), converted to the base pace of the animation (kChopInterval)
    // – so the axe hits in the picture exactly when onChopImpact fires
    ownAnimation_.chop = swing_ >= 0                     ? swing_ * kChopInterval / swingDuration_
                         : sideSwing_ < kSideSwingShown ? sideSwing_ * kChopInterval / kSideSwingShown // (a blow ahead)
                                                        : -1.0f;
    ownAnimation_.chopConnected = swingConnected_;
    shadowIndices_ = SIZE_MAX;

    const uint8_t color = ownColorIndex();
    // In bed: lying on the mattress (feet and direction from the state – the camera then lies at the head end)
    const bool lying = player_.state().lying;
    const int rig = playerRigs_.forPlayer(player_.state());
    const PlayerPose pose{
        .feet = lying ? player_.state().feet : firstPerson.position - Vec3{0, raceDef(player_.race()).eyeHeight, 0},
        .yaw = lying ? player_.state().yaw : firstPerson.yaw,
        .pitch = rig >= 0 && !lying && !character_.isOpen() ? player_.state().pitch : 0,
        .animation = ownAnimation_,
        .shirtColor = kPlayerColors[color],
        .look = color,
        .equipment = inventory_.view().equipment(),
        .shape = &figureShape(player_.state().figure, player_.state().pick, player_.race()), // (of the character, else the race)
        .lying = lying,
        .rig = rig,
    };
    // Torch in the hand: its flame glows (others see it the same way via RemotePlayers)
    const bool torch = !ownDead() && givesLight(pose.equipment[kSlotTool]);
    Vec3 flame, muzzle{1e30f, 0, 0}; // (no gun: stays so)
    if (character_.blend() < 0.3f && !ownBodyShown()) {
        // First person: only the axe in the hand, without shadow (you do not see the own figure either); lying nothing
        // (the hands lie next to the body)
        shadowIndices_ = dynamicObjects_.indices.size();
        if (!ownDead() && !lying)
            appendFirstPersonTool(dynamicObjects_, firstPerson, pose, torch ? &flame : nullptr, &modelInstances_, &muzzle);
    } else if (const uint8_t figure = figureOf(player_.state().figure); figure == kFigureSprout) {
        appendSproutFigure(toonObjects_, pose.feet, pose.yaw, ownAnimation_); // sprout: runs and jumps along
    } else if (isVehicleFigure(figure)) { // a vehicle (movement Drive): the car, or a kart with the own figure in it
        PlayerPose driver = pose;
        driver.animation = ownAnimation_;
        appendVehicleModel(dynamicObjects_, &toonObjects_, figure, pose.feet, pose.yaw, kPlayerColors[color], ownCar_, driver);
        // Debug view of the collision: the own outline too (its camera looks at it from outside), where it is drawn
        if (const DriveRules* style = playStyles_.character(player_.state().character).driveRules(); style && showCollision_) {
            const DriveRules drive = vehicleRules(*style, figure);
            appendOutlineDebug(dynamicObjects_, vehicleOutline(pose.feet, pose.yaw, drive.bodyRadius, drive.bodyLength), pose.feet.y);
        }
    } else {
        appendPlayerModel(dynamicObjects_, pose, torch ? &flame : nullptr, &modelInstances_, &muzzle);
    }
    if (muzzle.x != 1e30f) muzzles_[ownId()] = muzzle; // (shots of the own gun come out of it)
    if (torch) // a lamp shines where the figure looks
        torchFlames_.push_back({flame, torchSeed(ownId()),
                                shinesAhead(pose.equipment[kSlotTool]) ? forwardFromYawPitch(pose.yaw, pose.pitch) : Vec3{}});
}

// Test torches (--lights N): on poles in a grid with 7 m spacing around the start point, flame at 1.8 m height.
// Only for measuring and looking; the poles themselves are not there (the flame floats)
void Game::addTestTorches() {
    const int n = options_.testLights;
    if (n <= 0 || !world_) return;
    const int side = (int)std::ceil(std::sqrt((float)n));
    const float spacing = 7.0f; // m
    const float x0 = options_.spawnX - spacing * (float)(side - 1) * 0.5f;
    const float z0 = options_.spawnZ - spacing * (float)(side - 1) * 0.5f;
    for (int i = 0; i < n; ++i) {
        const float x = x0 + spacing * (float)(i % side), z = z0 + spacing * (float)(i / side);
        torchFlames_.push_back({{x, world_->terrain().heightAt(x, z) + 1.8f, z}, (float)((i * 37) % 101) / 101.0f});
    }
}

// ---------------------------------------------------------------------------
// HUD in the game
// ---------------------------------------------------------------------------
// The figure choice for the screen rune, which draws it (nodes "Figure choice", "Figure to choose"): the figures the
// character offers, and in a world in 3D where the feet of each model of the row stand in the picture
void Game::fillChoiceFrame(ScreenGraph::Frame& frame, const Camera& camera) {
    const std::span<const uint8_t> figures = choiceFigures();
    const float W = (float)viewWidth(), H = (float)viewHeight();
    const Mat4 viewProj = camera.projection(W / std::max(H, 1.0f)) * camera.view();
    const bool flat = flatMap();
    screenFigures_.clear();
    screenFigurePictures_.clear();
    for (uint8_t pick : figures) { // (first all pictures: the figures look at their strings)
        const FigureDef& def = figureDef(pick);
        screenFigurePictures_.push_back(!flat ? std::string() : def.picture.empty() ? flatFigureLook(def.look, def.shape) : def.picture);
    }
    for (size_t i = 0; i < figures.size(); ++i) {
        const FigureDef& def = figureDef(figures[i]);
        ScreenGraph::Frame::Figure who{.name = def.name, .description = def.description, .picture = screenFigurePictures_[i]};
        float sx, sy;
        if (choosing_ && !flat && project(viewProj, choiceSpot((int)i) - Vec3{0, 0.25f, 0}, W, H, sx, sy))
            who.x = sx / frame.scale, who.y = sy / frame.scale;
        screenFigures_.push_back(who);
    }
    frame.figures = screenFigures_;
    frame.choosing = choosing_;
    frame.choosingVehicles = choosingVehicle();
    frame.figureShown = figures.empty() ? 0 : choice_ + 1;
    const auto own = std::ranges::find(figures, player_.state().pick);
    frame.figureOwn = own == figures.end() ? 0 : (int)(own - figures.begin()) + 1;
}

// The marks of a match for the screen rune (node "Marks of the match"): health bars above the enemies nearby the camera
// and above damaged structures nearby, where they stand in the picture, and whether the own figure can rest
void Game::fillMarksFrame(ScreenGraph::Frame& frame, const Camera& camera) {
    screenMarks_.clear();
    frame.rest = 0;
    if (!match_.active() || sideView() || choosing_ || !inGameView()) return;
    if (!ownDead()) frame.rest = player_.state().lying ? 2 : restStructure() >= 0 ? 1 : 0;
    // At most the 40 nearest: a rune draws at most 200 things a frame (ScreenGraph kMaxDraws), and a wave of 60
    // enemies beside walls must not take that from the chat and the death screen drawn after them
    constexpr size_t kMaxMarks = 40;
    const float W = (float)viewWidth(), H = (float)viewHeight();
    const Mat4 viewProj = camera.projection(W / std::max(H, 1.0f)) * camera.view();
    std::vector<std::pair<float, ScreenGraph::Frame::Mark>> nearby;
    auto add = [&](const Vec3& top, float range, float share, int kind) {
        const float dist = length(top - camera.position);
        float sx, sy;
        if (dist <= range && project(viewProj, top, W, H, sx, sy))
            nearby.push_back({dist, {.x = sx / frame.scale, .y = sy / frame.scale, .share = share, .kind = kind}});
    };
    for (const MatchView::Shown& m : match_.shown())
        if (m.alive())
            add(m.feet + Vec3{0, monsterDefOf(m.kind).height + 0.25f, 0}, 30.0f,
                std::clamp((float)m.health / (float)std::max(1, m.maxHealth), 0.0f, 1.0f), 1);
    for (const StructureView& st : match_.structures())
        if (st.maxHealth > 0 && st.health < st.maxHealth)
            add(st.position + Vec3{0, structureDef(structureDefs_, st.kind).height + (st.grid ? 0.0f : 0.3f), 0},
                st.grid ? 25.0f : 40.0f, (float)st.health / (float)st.maxHealth, st.grid ? 3 : 2);
    std::ranges::sort(nearby, {}, &std::pair<float, ScreenGraph::Frame::Mark>::first);
    for (size_t i = 0; i < nearby.size() && i < kMaxMarks; ++i) screenMarks_.push_back(nearby[i].second);
    frame.marks = screenMarks_;
}

// What the screen rune asked of the choice: show a figure (the mouse over its card), choose one (a click)
// The races and sides a screen rune may offer (nodes "Races to choose", "Sides to choose"): those of the project,
// where the own character lets the player choose them (line "choose race side")
void Game::fillRaceSideFrame(ScreenGraph::Frame& frame) {
    screenRaces_.clear();
    frame.ownRace = 0;
    if (racesOffered() && ownCharacter().chooseRace)
        for (int i = 0; i < raceCount(); ++i) {
            const RaceDef& def = raceDef((Race)i);
            if ((Race)i == player_.race()) frame.ownRace = i + 1;
            screenRaces_.push_back({.name = def.name, .text = def.advantage, .index = i});
        }
    screenSides_.clear();
    frame.ownSide = 0;
    if (worldSettings_.factions && ownCharacter().chooseSide)
        for (int i = 0; i < factionCount(); ++i) {
            const FactionDef& def = factionDef((Faction)i);
            if ((Faction)i == ownFaction()) frame.ownSide = i + 1;
            screenSides_.push_back({.name = def.name, .text = def.description, .index = i});
        }
    frame.races = screenRaces_;
    frame.sides = screenSides_;
}

// A race or side the screen rune chose goes to the server (it checks and tells everyone in the player list); alone
// (no server) the race changes at once and there are no sides
void Game::applyRaceSideWishes(ScreenGraph& graph) {
    if (const std::optional<int> race = graph.takeChosenRace(); race && *race <= (int)screenRaces_.size()) {
        const int index = screenRaces_[(size_t)*race - 1].index;
        if (mode_ == Mode::Online) actions_.chooseRace((uint8_t)index);
        else player_.setRace(raceFromIndex(index));
    }
    if (const std::optional<int> side = graph.takeChosenSide(); side && *side <= (int)screenSides_.size())
        if (mode_ == Mode::Online) actions_.chooseSide((uint8_t)screenSides_[(size_t)*side - 1].index);
}

void Game::applyChoiceWishes(ScreenGraph& graph) {
    const int count = (int)choiceFigures().size();
    if (const std::optional<int> shown = graph.takeShownFigure(); shown && choosing_ && *shown <= count && *shown - 1 != choice_) {
        choice_ = *shown - 1;
        choiceSince_ = time_;
    }
    if (const std::optional<int> chosen = graph.takeChosenFigure(); chosen && *chosen <= count) {
        choice_ = *chosen - 1;
        choosing_ = false;
        choicePending_ = true;
    }
}

// Top left: performance (FPS, 1 % low = slowest frames, frame, CPU and GPU time, GPU load by our frames) - on top of
// everything else, also of a game on the screen and of the menus
void Game::drawPerformance() {
    const float s = hudScale();
    Overlay& o = overlay_;
    // Below it without a project: game time including weather (so screenshots show under which conditions something
    // happened) and connection
    const double skyTime = remotes_.serverSeconds().value_or(time_);
    std::string perf = std::format("{} FPS · 1 % Low {} · {:.1f} ms · CPU {:.1f} ms", fps_.fps(), fps_.lowFps(),
                                   fps_.frameMs(), fps_.cpuMs());
    if (fps_.gpuMs() >= 0) perf += std::format(" · GPU {:.1f} ms ({} %)", fps_.gpuMs(), fps_.gpuLoad());
    std::ranges::replace(perf, '.', ','); // decimal comma (the line contains no dots otherwise)
    std::string line1 = trf("{} · clouds {:.0f} % · cirrus {:.0f} % · wind {:.0f} %",
                                    clockText(clock_), cloudCover(clock_, skyTime, worldSeed_) * 100.0f,
                                    cirrusAmount(clock_, skyTime, worldSeed_) * 100.0f,
                                    windStrength(clock_, skyTime, worldSeed_) * 100.0f);
    std::string line2 = (mode_ == Mode::Online
                             ? trn("Online · {} player · {} ms", "Online · {} players · {} ms", humanCount(), net_.pingMs())
                             : std::string(tr("Local")));
    // The performance is the engine's to show in every game. Weather and connection are facts of the
    // game: a world without a project (a landscape alone, test runs) shows them here, a project shows what
    // it wants itself (screen rune: "Time and weather", "Session") – there only the camera line remains, which the
    // developer asks for (F3)
    struct Line {
        std::string text;
        uint32_t    color;
    };
    std::vector<Line> lines{{perf, UiColor::kText}};
    if (!worldSettings_.isMatch()) {
        lines.push_back({line1, UiColor::kText});
        lines.push_back({line2, mode_ == Mode::Online ? UiColor::kOk : UiColor::kTextDim});
    }
    if (showCamera_) lines.push_back({cameraCommand(), UiColor::kAccent});
    const float lh = Overlay::lineHeight(s);
    float bw = 0;
    for (const Line& line : lines) bw = std::max(bw, Overlay::textWidth(line.text, s));
    o.rect(4 * s, 4 * s, bw + 12 * s, (float)lines.size() * lh + 8 * s, 0x00000070);
    for (size_t i = 0; i < lines.size(); ++i) o.text(10 * s, 8 * s + (float)i * lh, lines[i].text, lines[i].color, s);
}

// A map in 2D (Scene::flat, game/FlatView.h): its picture before the HUD - the sky, the level, what lies there, the
// crates of the physics, the enemies and players where the server has them. The camera follows the own figure as the
// side camera does: lead in the running direction and height from the camera of the character, eased
// A map in 2D behind its title: its level of pictures without a figure, in the light of its hour, still
void Game::drawTitleFlatMap() {
    FlatCamera camera = titleFlatCamera_;
    camera.pixels = flatPixels(titleFlatPixels_, (float)viewHeight());
    const Terrain& terrain = titleFlatWorld_->terrain();
    if (float minX, maxX; FlatView::levelBounds(*titleFlat_, terrain, minX, maxX)) { // (nothing past its edges)
        const float half = (float)viewWidth() / (camera.pixels * FlatView::kPixelsPerMeter) * 0.5f; // m
        camera.x = maxX - minX > 2.0f * half ? std::clamp(camera.x, minX + half, maxX - half) : (minX + maxX) * 0.5f;
    }
    FlatView view(overlay_, titleSprites_, camera, 0, 0, (float)viewWidth(), (float)viewHeight());
    view.setAir(titleFlat_->air);
    WorldClock day;
    day.setWorld(titleWorldSettings_);
    const float hours = clockAtHours(titleFlat_->hours, 0.5f, day).sunHours(), time = (float)std::fmod(time_, 86400.0);
    view.begin(hours);
    view.sky(hours, titleFlat_->backdrops);
    view.level(*titleFlat_, terrain, time);
    if (!titleFlat_->ground.empty()) view.ground(titleFlat_->ground, titleGroundLook_.update(titleFlat_->ground, titleSprites_));
    for (const ScenePickup& p : titlePickups_) {
        const SceneEntity* e = titleFlat_->find(p.entity);
        view.pickup(p.position, p.kind, time, e ? e->picture : std::string());
    }
    for (TitleEnemy& e : titleEnemies_) { // (standing at their places: their idle picture breathes)
        e.motion.update(e.feet, true, 0, 0, time);
        view.enemy(e.feet, e.def, e.facing, false, e.motion, time);
    }
    view.depthHaze(time);
    view.finish();
}

void Game::drawFlatMap(float dt) {
    const CameraStyle& style = ownCamera();
    const PlayerState& own = player_.state();
    const float facing = own.yaw >= 0 ? 1.0f : -1.0f; // (the side view turns the figure to +x or -x)
    const Vec3 ownFeet = player_.shownFeet(); // (smooth: between the steps, a correction glides away)
    flatFollow_.update(ownFeet, own.onGround, facing, style.lead, style.height, dt);
    flatCamera_.x = flatFollow_.x;
    flatCamera_.y = flatFollow_.y;
    flatCamera_.pixels = flatPixels(style.pixels, (float)viewHeight());
    // The view stays inside the width of the level: past its outermost blocks there is nothing to see
    if (float minX, maxX; FlatView::levelBounds(*scene_, world_->terrain(), minX, maxX)) {
        const float half = (float)viewWidth() / (flatCamera_.pixels * FlatView::kPixelsPerMeter) * 0.5f; // m
        if (maxX - minX > 2.0f * half) flatCamera_.x = std::clamp(flatCamera_.x, minX + half, maxX - half);
        else flatCamera_.x = (minX + maxX) * 0.5f;
    }
    FlatView view(overlay_, screenSprites_, flatCamera_, 0, 0, (float)viewWidth(), (float)viewHeight());
    view.setAir(scene_->air);
    // The clock of the pictures: the server's (estimated), so a flame or a slime shows the same cell for every player
    // (s, within a day: a float keeps milliseconds); alone the own
    const float time = (float)std::fmod(remotes_.serverSeconds().value_or(time_), 86400.0);
    // The picture of the map lies under the HUD (renderer/passes/FlatRenderer draws it): everything of the level is
    // lit by the light of the hour and the torches of the figures; the names and the collision frames over it are
    // interface and not lit
    view.begin(clock_.sunHours());
    view.sky(clock_.sunHours(), scene_->backdrops); // (not lit: the sky and backdrops take the colour of the hour)
    view.level(*scene_, world_->terrain(), time);
    if (!ground_.empty()) { // (with what was carved, and what came loose)
        pieceMotion_.follow(ground_, groundPieces_.tick(), frameSeconds_);
        view.ground(ground_, groundLook_.update(ground_, screenSprites_, 0, false, false, {}, &pieceMotion_));
    }
    for (size_t i = 0; i < scenePickups_.size(); ++i) // (what currently lies there: the server keeps track)
        if (!sceneMatch_ || !(match_.state().pickupsTaken >> i & 1u)) {
            const SceneEntity* e = scene_->find(scenePickups_[i].entity);
            view.pickup(scenePickups_[i].position, scenePickups_[i].kind, time, e ? e->picture : std::string());
        }
    for (size_t i = 0; i < props_.size(); ++i) {
        const std::string& own = i < propPictures_.size() ? propPictures_[i] : std::string();
        if (props_.kind(i) != LooseKind::Crate && !view.has(own)) continue; // (a cone has no look in 2D)
        const PropPose pose = props_.pose(i);
        // (it only turns about z; it moves: no shadow thrown sideways, one on the ground below it)
        view.crate(pose.position, 2.0f * std::atan2(pose.rotation.z, pose.rotation.w), own, 0xFFFFFFFF, false);
    }
    // (each with the motion its picture shows: kept per enemy and per player, fed only with what every client knows)
    std::erase_if(flatEnemyMotions_, [&](const auto& entry) {
        return std::ranges::none_of(match_.shown(), [&](const MatchView::Shown& m) { return m.id == entry.first; });
    });
    for (const MatchView::Shown& m : match_.shown()) {
        FlatMotion& motion = flatEnemyMotions_[m.id];
        motion.phase = (float)(m.id % 16) * 0.37f; // (not all in step)
        motion.update(m.feet, true, 0, 0, time);
        const MonsterDef& def = monsterDefOf(m.kind);
        view.enemy(m.feet, def, std::sin(m.yaw) >= 0 ? 1.0f : -1.0f, m.alive() && m.moving, motion,
                   time, m.hurt, m.alive() ? -1.0f : m.death < 0 ? FlatView::kDeathSeconds : m.death, // (-1: came defeated)
                   m.attack);
        // A spark where the hit landed: on the side of the nearest figure (who struck - every client finds the same
        // one closely enough), on its top when that one came from above (a jump on it)
        if (const float age = m.alive() ? m.hurt : m.death; age >= 0 && age < 0.3f) {
            Vec3  from = ownFeet;
            float nearest = ownDead() ? 1e9f : std::abs(ownFeet.x - m.feet.x);
            for (const RemotePlayers::Shown& p : remotes_.shown())
                if (p.health > 0 && std::abs(p.feet.x - m.feet.x) < nearest)
                    nearest = std::abs(p.feet.x - m.feet.x), from = p.feet;
            const Vec3 at = from.y > m.feet.y + def.height * 0.8f
                                ? m.feet + Vec3{0, def.height, 0}
                                : m.feet + Vec3{(from.x >= m.feet.x ? 1.0f : -1.0f) * def.radius * 0.8f, def.height * 0.5f, 0};
            view.hitSpark(at, age);
        }
    }
    for (const GroundStrike& g : groundStrikes_) view.debris(g.at, g.towards, g.color, g.stone, g.age); // (blows into the ground)
    // The other players with their names, then the own figure in front of all
    // (a figure whose character carries a light holds a torch: every client sees it, the character is the project's;
    // another player shows its states and hits as the own figure does)
    std::erase_if(flatPlayerMotions_, [&](const auto& entry) {
        return std::ranges::none_of(remotes_.shown(), [&](const RemotePlayers::Shown& p) { return p.id == entry.first; });
    });
    for (const RemotePlayers::Shown& p : remotes_.shown()) {
        if (p.vehicle) continue;
        const float side = std::sin(p.yaw) >= 0 ? 1.0f : -1.0f;
        const CharacterStyle& character = playStyles_.character(p.character);
        const FigureDef& chosen = figureDef(p.pick); // (a picture of the figure chosen comes first)
        FlatMotion& motion = flatPlayerMotions_[p.id];
        if (p.health > 0) motion.defeatedFor = 0;
        else if (motion.defeated) motion.defeatedFor += dt;
        motion.defeated = p.health <= 0;
        motion.burst = p.burst;
        motion.hurt = p.hurt;
        motion.crouched = p.crouched;
        motion.swing = p.swing;
        motion.update(p.feet, p.onGround, p.velocity.x, p.velocity.y, time);
        const std::optional<Vec3> hand =
            view.figure(FlatView::settled(ground_, p.feet), flatFigureLook(figureOf(p.figure), figureShape(p.figure, p.pick, p.race)), side, motion, time,
                        FlatView::hurtTint(p.hurt),
                        chosen.picture.empty() ? character.picture : chosen.picture);
        if (hand && !motion.defeated && character.light > 0)
            view.torch(*hand, side, character.light, time, motion.handTurn, motion.handHold);
    }
    {
        const FigureDef& chosen = figureDef(own.pick);
        if (!ownDead()) flatOwnMotion_.defeatedFor = 0;
        else if (flatOwnMotion_.defeated) flatOwnMotion_.defeatedFor += dt;
        flatOwnMotion_.defeated = ownDead();
        flatOwnMotion_.burst = ownBurst_;
        flatOwnMotion_.hurt = time_ - hurtAt_ < 60 ? (float)(time_ - hurtAt_) : -1.0f;
        flatOwnMotion_.swing = sideSwing_ < 60 ? sideSwing_ : -1.0f;
        flatOwnMotion_.crouched = (own.sideFlags & kSideCrouched) != 0;
        flatOwnMotion_.update(ownFeet, own.onGround, own.velForward * facing, own.velY, time);
        const std::optional<Vec3> hand =
            view.figure(FlatView::settled(ground_, ownFeet), flatFigureLook(figureOf(own.figure), figureShape(own.figure, own.pick, player_.race())), facing, flatOwnMotion_,
                        time,
                        FlatView::hurtTint((float)(time_ - hurtAt_)),
                        chosen.picture.empty() ? ownCharacter().picture : chosen.picture);
        if (hand && !ownDead() && ownCharacter().light > 0)
            view.torch(*hand, facing, ownCharacter().light, time, flatOwnMotion_.handTurn, flatOwnMotion_.handHold);
    }
    view.depthHaze(time); // (over all of the map: a figure in a pit sinks into it; the collision frames stay clear)
    view.finish(); // (the lanterns of the map after the torches of the figures)
    overlay_.markPicture();
    for (const RemotePlayers::Shown& p : remotes_.shown()) // (names over all, not lit)
        if (!p.vehicle && p.health > 0) view.name(p.feet, p.name, p.color << 8 | 0xFFu);
    if (showCollision_) drawFlatCollision(view);
}

// Debug "Show collision" on a map in 2D: frames of what the side view collides with, over the level. The boxes are
// chosen so that two frames overlap exactly when the rules count a touch: a figure is kPlayerRadius wide to each side
// and 1.8 m high (the body of PlayerMovement and of the touch tests), an enemy its template's radius and height (ServerMatch updateSideGame), a pickup its reach
// less the figure's half (updatePickups). Some hundred frames in the overlay - only meant for investigating
void Game::drawFlatCollision(const FlatView& view) const {
    constexpr uint32_t kWall = 0xF0A040FFu, kTop = 0xF0D040FFu, kLoose = 0xF0D04080u, kFigure = 0xF060E0FFu,
                       kEnemy = 0xF04040FFu, kPickup = 0x70F070FFu, kVolume = 0x40E0F0FFu;
    const MoveObstacles obstacles = player_.obstacles();
    for (const BoxCollider& b : obstacles.boxes) view.outline(b.minX, b.bottom, b.maxX, b.top, kWall); // blocks, fixed crates
    for (const BoxCollider& b : obstacles.platforms) view.outline(b.minX, b.bottom, b.maxX, b.top, kTop, 3); // crate tops
    constexpr float kCrateHalf = 0.4f; // m (PropPhysics: a crate is 0.8 m)
    for (size_t i = 0; i < props_.size(); ++i) { // loose crates: the box around them as they lie (turned about z)
        const PropPose pose = props_.pose(i);
        const float angle = 2.0f * std::atan2(pose.rotation.z, pose.rotation.w);
        const float reach = kCrateHalf * (std::abs(std::cos(angle)) + std::abs(std::sin(angle)));
        const Vec3 middle = pose.position + rotate(pose.rotation, {0, kCrateHalf, 0});
        view.outline(middle.x - reach, middle.y - reach, middle.x + reach, middle.y + reach, kLoose, 1);
    }
    for (const SceneVolume& v : scene_->volumes(world_->terrain())) // (the logic counts the middle of the body in it)
        view.outline(v.center.x - v.half.x, v.center.y - v.half.y, v.center.x + v.half.x, v.center.y + v.half.y, kVolume);
    const float pickupHalf = std::max(0.05f, kPickupReach - kPlayerRadius);
    for (size_t i = 0; i < scenePickups_.size(); ++i)
        if (!sceneMatch_ || !(match_.state().pickupsTaken >> i & 1u)) {
            const Vec3& at = scenePickups_[i].position;
            view.outline(at.x - pickupHalf, at.y, at.x + pickupHalf, at.y + 2.0f, kPickup);
        }
    for (const MatchView::Shown& m : match_.shown())
        if (m.alive()) {
            const MonsterDef& def = monsterDefOf(m.kind);
            view.outline(m.feet.x - def.radius, m.feet.y, m.feet.x + def.radius, m.feet.y + def.height, kEnemy);
        }
    auto figure = [&](const Vec3& feet) {
        view.outline(feet.x - kPlayerRadius, feet.y, feet.x + kPlayerRadius, feet.y + 1.8f, kFigure);
    };
    for (const RemotePlayers::Shown& p : remotes_.shown())
        if (!p.vehicle && p.health > 0) figure(p.feet);
    if (!ownDead()) figure(player_.shownFeet());
}

void Game::drawHud(const Camera& camera) {
    const float s = hudScale();
    const float H = (float)viewHeight();
    Overlay& o = overlay_;
    // What the game itself draws are parts the screen rune shows (ScreenGraph::Part; those of its last picture)
    using Part = ScreenGraph::Part;
    const bool aim = screenGraph_.part(Part::Aim);
    if (aim && inGameView() && !screenView()) { // (2D: there is no world to put names into)
        if (!(choosing_ && choosingVehicle())) drawNameTags(camera); // not over the panel in the pause menu (nor the choice)
        drawDamageNumbers(camera);
    }

    // The cross in the middle and what it aims at (a screen rune that reads "Target ahead" draws them itself)
    const bool aiming = inGameView() && !ownDead() && !sideView() && !screenView();
    const AimTarget target = aiming ? aimTarget() : AimTarget{};
    if (aim && aiming && !screenGraph_.drawsAim()) drawChopTarget(s, target);
    if (aim) drawHurtFlash(camera);

    // The screen of the project (a screen rune): its graph draws texts, bars and boxes and says which parts of the
    // built-in HUD it shows. Also while the mouse is free (the menu lies on top of it; a game in 2D is nothing but
    // this picture): only the pointer and its clicks belong to the game alone
    if (screenGraph_.active()) {
        // (behind the bag it is not seen - it runs all the same, into nothing: the parts it shows must be known in
        // every picture. The choice of a figure is the rune's to draw: nodes "Figure choice", "Figure to choose")
        const bool seen = !character_.isOpen() && character_.blend() < 0.5f && !hudUnseen_;
        // The mouse pointer for the buttons of the HUD (only while it is one: pointer mode, the game active)
        const Input& input = window_.input();
        const bool pointer = seen && input.isPointer() && (input.isMouseCaptured() || goesOnBehind());
        std::vector<std::string> actionKeys;
        std::string pasted; // into a text field of the screen rune, or typed
        ScreenGraph::Frame frame = screenFrame(actionKeys);
        fillFriendsFrame(frame);
        frame.scale = s; // (the screen is drawn at the scale of the HUD, its menu at that of the menus)
        frame.parts = seen ? this : nullptr;
        if ((seen || hudUnseen_) && flatMap() && ownCamera().view == CameraView::Screen && !ground_.empty()) {
            // Pictures of test runs always show all of it (the same command gives the same picture; not with --realtime).
            // A project with a loading screen is waited for behind it; in one without, the first picture waits. Later pictures
            // never wait: what is strewn over a new crater grows on other threads, the old pieces are shown meanwhile
            const bool testPicture = options_.maxFrames > 0 && !options_.screenshotPath.empty() && !options_.realTime;
            const bool loading = title_ && titleGraph_.hasLoading();
            frame.waitForScene = testPicture || (!loading && !screenRan_);
            if (!loading) screenRan_ = true;
            frame.terrain = &ground_;
            frame.ground = [this](int material, bool mapped, bool coverBases, std::span<const GroundScorch> scorched) -> const FlatGroundImage& {
                return groundLook_.update(ground_, screenSprites_, material, mapped, coverBases, scorched, &pieceMotion_);
            };
            frame.groundBefore = [this]() -> const FlatGroundImage& { return groundLook_.last(); };
            frame.releaseGround = [this] { groundLook_.release(); };
            frame.model = [this](const std::string& file) { return groundModel(file); };
            frame.land = &world_->terrain();
            frame.scene = [this](const std::string& name) {
                const auto known = contentScenes_.find(name);
                return known == contentScenes_.end() ? nullptr : known->second;
            };
            frame.groundBody = [this, testPicture, loading](const GroundRelief::Look& look)
                -> const std::vector<std::shared_ptr<const ReliefMesh>>& {
                groundBodyShown_ = true;
                return groundRelief_.update(ground_, look, [this](const std::string& file) { return groundModel(file); },
                                            testPicture, loading, &pieceMotion_);
            };
            pieceMotion_.follow(ground_, groundPieces_.tick(), frame.seconds);
            frame.pieces = &pieceMotion_;
            frame.groundLoose = [this]() -> const std::vector<ReliefLoose>& { return groundRelief_.loose(); };
            frame.groundComing = [this]() -> const std::vector<std::shared_ptr<const ReliefMesh>>& { return groundRelief_.coming(); };
            frame.groundReplacing = [this] { return groundRelief_.replacing(); };
        }
        // (only a project whose files are the same as those here - no rune of a stranger reads what this computer keeps)
        if (!playedProject_.empty())
            frame.saveValue = [this](int place, std::string_view name, int entry) {
                return place == 0 ? keptValue(playedProject_, name, entry) : 0.0;
            };
        fillFilesFrame(frame, playedProject_);
        frame.pointerX = pointer ? input.mouseX() : -1.0f;
        frame.pointerY = pointer ? input.mouseY() : -1.0f;
        const bool editing = screenGraph_.editing();
        frame.clicked = pointer && !chatOpen_ && input.textFieldClicked();
        if (editing && pointer && !chatOpen_) {
            pasted = input.wasShortcutPressed('V') ? window_.clipboardText() : input.holdsCtrl() ? std::string() : input.typedText();
            frame.typed = pasted;
            frame.editAll = input.wasShortcutPressed('A');
            frame.editCopy = input.wasShortcutPressed('C');
            frame.editCut = input.wasShortcutPressed('X');
            frame.editBack = input.wasKeyPressed(VK_BACK);
            frame.editClear = input.holdsCtrl() && frame.editBack;
            frame.editEnter = input.wasKeyPressed(VK_RETURN);
            frame.editCancel = input.wasKeyPressed(VK_ESCAPE);
        }
        frame.secondaryDown = pointer && input.isRightMouseDown();
        frame.secondaryPressed = pointer && !chatOpen_ && input.wasRightClicked();
        frame.primaryDown = pointer && input.isMouseDown();
        frame.released = pointer && input.wasMouseReleased();
        frame.padUsed = pointer && !chatOpen_ && input.padActive(); // (not under a menu)
        frame.padBrand = input.padBrand();
        for (int axis = 0; axis < input::kAxisCount; ++axis)
            frame.padAxes[(size_t)axis] = pointer && !chatOpen_ && !editing ? input.padAxis(axis) : 0.0f;
        frame.wheel = pointer ? input.wheel() : 0.0f;
        if (pointer && !chatOpen_ && !editing) { // (buttons chosen by keys)
            const auto pressed = [&](int key) { return input.wasKeyPressed(key) ? 1 : 0; };
            frame.arrowX = pressed(VK_RIGHT) - pressed(VK_LEFT);
            frame.arrowY = pressed(VK_DOWN) - pressed(VK_UP);
            frame.tab = pressed(VK_TAB) * (input.isKeyHeld(VK_SHIFT) ? -1 : 1);
            for (const int key : {VK_RIGHT, VK_LEFT, VK_DOWN, VK_UP, VK_TAB}) frame.arrowHeld = frame.arrowHeld || input.wasKeyRepeated(key);
        }
        fillChoiceFrame(frame, camera);
        fillMarksFrame(frame, camera);
        fillVitalsFrame(frame, s);
        screenAimName_ = target.name;
        screenAimHint_ = target.hint;
        frame.aim = {.shown = aiming, .kind = target.kind, .share = target.share, .problem = target.problem,
                     .hit = time_ - hitAt_ < 0.25f, .tree = target.treeInReach, .doing = target.doing,
                     .count = target.count, .of = target.of, .name = screenAimName_,
                     .hint = screenAimHint_};
        if (seen) {
            screenGraph_.draw(frame, o);
            if (screenView()) o.markPicture(); // (a game that is all screen: this is its picture)
            for (const auto& cue : screenGraph_.effects())
                if (!cue.sound.empty() && cue.loudness > 0) audio_.named(cue.sound, cue.loudness, nullptr, cue.speed, cue.side);
            if (const float share = (float)vibration_ / 100; share > 0)
                for (const auto& v : screenGraph_.vibrations()) window_.input().vibrate(v.strong * share, v.weak * share, v.seconds);
            if (pointer) window_.input().wishPads(screenGraph_.padWishes()); // (not under a menu: that is everybody's)
        } else {
            unseenScreen_.clear();
            screenGraph_.draw(frame, unseenScreen_);
        }
        if (screenGraph_.editing()) window_.requestTextInput();
        if (!chatOpen_ && (editing || screenGraph_.editing())) window_.input().setTextMode(screenGraph_.editing());
        if (auto line = screenGraph_.takeSubmission()) actions_.submitText(line->field, line->number, line->letters);
        // A click on a button goes to the server (the rules decide what it does: event "Player pressed a button")
        for (const ScreenGraph::Press& press : screenGraph_.takePresses()) actions_.pressButton(press.button, press.number);
        runScreenCommands(screenGraph_); // (e.g. a button on the screen that opens the menu)
        if (const std::string problem = screenGraph_.takeAbort(); !problem.empty())
            notify(trf("Screen rune: {}", trText(problem)), UiColor::kError);
        applyChoiceWishes(screenGraph_);
        applyRaceSideWishes(screenGraph_);
    }
    // bottom right: resource pouch, left of it (a match) the action bar
    float noticesBottom = H - 70 * s;
    // (a screen rune that reads "Pouch of resources" draws the pouch itself: the action bar still stands left of it)
    const bool ownPouch = screenGraph_.drawsPouch();
    if (ownPouch) pouchLeft_ = sideView() ? 0 : pouchLayout(s).x / s;
    else if (!screenGraph_.placedAsUsual(Part::Resources)) pouchLeft_ = 0; // (none: "Actions of the match" says the width)
    if (screenGraph_.part(Part::Resources) && character_.blend() < 0.5f && !sideView()) { // side view: neither resources nor building
        const float left = ownPouch ? pouchLayout(s).x : drawMaterials(s);
        pouchLeft_ = left / s;
        // (a screen rune that reads "Actions of the match" draws the bar itself)
        if (match_.active() && !ownDead() && !screenGraph_.drawsActions()) drawActionBar(s, left);
    }
    // (... and one that reads "Health and quick bar" health, stamina and the quick bar: the messages stay above them)
    if (screenGraph_.drawsVitals()) {
        if (!choosing_) noticesBottom = vitalsLayout(s).top;
    } else if (screenGraph_.part(Part::Vitals) && character_.blend() < 0.5f && !choosing_) noticesBottom = drawVitalsAndHotbar(s);
    else if (screenGraph_.placedAsUsual(Part::Vitals) && partNoticesBottom_ > 0) noticesBottom = partNoticesBottom_;
    // (the panel of the build mode stands above the quick bar and is wide: the messages on the left stay above it)
    if (buildMode_ && inGameView() && screenGraph_.part(Part::Build))
        noticesBottom = std::min(noticesBottom, H - 110 * s - 2 * Overlay::lineHeight(s) - 6 * s);
    // (a side view has no marks of its own: its double jump and goal are what its screen rune draws)
    if (!choosing_ && screenGraph_.part(Part::Marks) && !sideView() && match_.active() && character_.blend() < 0.5f)
        drawMatchHud(s, camera);
    if (screenGraph_.part(Part::Map) && character_.blend() < 0.5f && !ownDead() && !sideView()) drawMinimap(s);
    if (ownDead() && screenGraph_.part(Part::Death)) drawDeathScreen(uiScale()); // large hint, like a menu

    screenMessagesBottom_ = ((float)viewHeight() - noticesBottom) / s; // (for a rune that draws the messages itself)
    if (screenGraph_.part(Part::Notices)) drawNotices(noticesBottom);
    touch_.draw(o); // phone: stick and buttons (only in the game, once a finger has touched the screen)
    if ((screenGraph_.part(Part::Chat) || screenGraph_.part(Part::ChatInput)) && character_.blend() < 0.5f) // above the messages
        drawChat(s, noticesBottom - (Overlay::lineHeight(s) + 6 * s) * (float)notices_.size() - 8 * s,
                 !screenGraph_.part(Part::Chat));
    if (buildMode_ && inGameView() && screenGraph_.part(Part::Build) && !screenGraph_.drawsBuild()) drawBuildHud(s);
    if (screenGraph_.part(Part::Players) && mode_ == Mode::Online && bindings_.held(Command::Players) && !buildMode_) drawPlayerList();
}

// Crosshair; if it aims at an opponent within reach: red with the name, at a plant (with a tool that fells it): its
// name and how many blows are still missing. After an own hit a hit marker flashes briefly.
// What the cross in the middle of the picture aims at, and what a hint below it says (Game::drawChopTarget, node
// "Target ahead" of a screen rune): the game finds it and words it, the one or the other draws it
Game::AimTarget Game::aimTarget() const {
    AimTarget a;
    const int enemy = findEnemy();
    const int points = blowPoints(inventory_.view().slots[kSlotTool], player_.race()); // work points of a blow
    const int target = enemy < 0 && points > 0 ? felling_.findTarget(*world_, player_.state().feet, player_.camera().yaw) : -1;
    a.kind = enemy >= 0 ? AimTarget::Enemy : target >= 0 ? AimTarget::Tree : AimTarget::Nothing;
    a.treeInReach = target >= 0;

    // Piece of a trunk in front of you (pick up) or lying trunk (chop up)
    if (enemy < 0) {
        int index = 0;
        const int billet = felling_.findBillet(*world_, player_.state().feet, player_.camera().yaw, index);
        if (billet >= 0 && now_ - felling_.billetsSince(billet) >= kBilletFlight) {
            a.kind = AimTarget::Thing;
            // (it is called like the item it gives - if it gives none, like the plant)
            const PlantDef& plant = world_->plant(world_->trees()[(size_t)billet]);
            const ItemDef* item = plant.pieceYield > 0 ? findItem((ItemId)plant.itemId) : nullptr;
            a.name = item ? itemName(*item) : std::string(shownName(plant.name));
            a.hint = item ? trf("{}: pick up (+{} {})", bindings_.label(Command::Use), plant.pieceYield, itemName(*item))
                          : trf("{}: pick up", bindings_.label(Command::Use));
            a.doing = AimTarget::PickUp;
            a.count = item ? plant.pieceYield : 0;
            return a;
        }
        const int log = target < 0 ? felling_.findLog(*world_, player_.state().feet, player_.camera().yaw, now_) : -1;
        if (log >= 0) {
            a.kind = AimTarget::Thing;
            a.name = trf("{} (felled)", shownName(world_->plant(world_->trees()[(size_t)log]).name));
            a.hint = points > 0 ? trf("{}: chop up ({} blows)", bindings_.label(Command::Attack), kLogChops)
                                : std::string(tr("A tool for felling needed"));
            a.problem = points <= 0;
            a.doing = points > 0 ? AimTarget::ChopTrunk : AimTarget::None;
            a.count = kLogChops;
            return a;
        }
    }
    // A match: gathering spot in front of you (hand or pickaxe)
    if (enemy < 0 && !resources_.empty()) {
        const Vec3 feet = player_.state().feet;
        const float yaw = player_.camera().yaw;
        const bool pick = minePower(inventory_.view().slots[kSlotTool]) > 0;
        const int hand = findResource(resources_, resourceField_, feet, yaw, true, now_);
        const int rock = findResource(resources_, resourceField_, feet, yaw, false, now_);
        if (hand >= 0 || rock >= 0) {
            const bool mining = rock >= 0 && (pick || hand < 0);
            const ResourceNode& n = resources_[(size_t)(mining ? rock : hand)];
            const std::string hint =
                !mining ? trf("{}: pick up", bindings_.label(Command::Use))
                : pick  ? trf("{}: mine ({} of {})", bindings_.label(Command::Attack), resourceField_.hits(rock), n.hits)
                        : std::string(tr("A tool for mining needed"));
            // (its name is the name of its template: content of the project)
            a.kind = AimTarget::Thing;
            a.name = shownName(gatherDef(gatherDefs_, n.kind).name);
            a.hint = hint;
            a.problem = mining && !pick;
            a.doing = !mining ? AimTarget::PickUp : pick ? AimTarget::Mine : AimTarget::None;
            if (mining) a.count = resourceField_.hits(rock), a.of = n.hits;
            return a;
        }
    }
    // An object of the map that can be used (a door, a lever, a breaker box): its name and what the key does there - the
    // hint the scene gives it ("Inspect breaker box"), as the key "use" does it when nothing is to be picked up
    if (enemy < 0) {
        if (const int object = usableObject(); object >= 0) {
            const LiveObject& o = live_.objects()[(size_t)object];
            a.kind = AimTarget::Thing;
            a.name = o.name; // (content of the scene: not translated)
            a.hint = o.hint.empty() ? trf("{}: use", bindings_.label(Command::Use))
                                    : std::format("{}: {}", bindings_.label(Command::Use), o.hint);
            a.doing = AimTarget::Use;
            return a;
        }
    }
    if (enemy >= 0) {
        for (const RemotePlayers::Shown& p : remotes_.shown()) {
            if (p.id != enemy) continue;
            a.name = p.name;
            a.hint = trf("{} · {}: attack", factionDef(p.faction).name, bindings_.label(Command::Attack));
        }
        a.doing = AimTarget::Attack;
        return a;
    }
    if (target < 0) return a;

    // Compute in work points (tools and races do different amounts), but show the player their own blows
    const Tree& t = world_->trees()[(size_t)target];
    const PlantDef& plant = world_->plant(t);
    const int toughness = treeToughness(plant, t);
    const int pending = mode_ == Mode::Online ? actions_.pendingChops(target) * points : 0;
    const int damage = std::min(toughness, felling_.damage(target) + pending);
    const int left = hitsLeft(plant, t, damage, points);
    a.name = shownName(plant.name); // (that of its template: content of the project)
    a.share = (float)damage / (float)toughness;
    a.doing = AimTarget::Fell;
    a.count = left;
    a.hint = damage == 0 ? trf("{}: fell ({} blows)", bindings_.label(Command::Attack), left)
             : left == 1 ? std::string(tr("1 more blow"))
                         : trf("{} more blows", left);
    return a;
}

void Game::drawChopTarget(float s, const AimTarget& a) {
    Overlay& o = overlay_;
    const float cx = (float)viewWidth() * 0.5f, cy = (float)viewHeight() * 0.5f;
    const float lh = Overlay::lineHeight(s);
    const uint32_t color = a.kind == AimTarget::Enemy ? 0xFF6A58F0 : a.treeInReach ? 0xFFFFFFE0 : 0xFFFFFF70;
    o.rect(cx - 1 * s, cy - 5 * s, 2 * s, 10 * s, color);
    o.rect(cx - 5 * s, cy - 1 * s, 10 * s, 2 * s, color);
    if (time_ - hitAt_ < 0.25f) { // four small corners around the cross
        const float d = 9 * s, k = 4 * s, t = 2 * s;
        for (float sx : {-1.0f, 1.0f})
            for (float sy : {-1.0f, 1.0f}) {
                o.rect(cx + sx * d - (sx < 0 ? 0 : k), cy + sy * d - t * 0.5f, k, t, 0xFFFFFFF0);
                o.rect(cx + sx * d - t * 0.5f, cy + sy * d - (sy < 0 ? 0 : k), t, k, 0xFFFFFFF0);
            }
    }
    if (a.name.empty() && a.hint.empty()) return;
    if (a.kind == AimTarget::Tree && !a.name.empty()) { // its name, how far it is felled, the blows left
        const float y = cy + 22 * s, w = 110 * s, h = 6 * s;
        o.textCentered(cx, y, a.name, UiColor::kText, s);
        o.rect(cx - w * 0.5f - 1 * s, y + lh + 4 * s - 1 * s, w + 2 * s, h + 2 * s, 0x000000A0);
        o.rect(cx - w * 0.5f, y + lh + 4 * s, w * a.share, h, 0xD9B47EFF);
        o.textCentered(cx, y + lh + h + 8 * s, a.hint, UiColor::kTextDim, s);
        return;
    }
    o.textCentered(cx, cy + 22 * s, a.name, a.kind == AimTarget::Enemy ? 0xFFB4A8FF : UiColor::kText, s, true,
                   FontStyle::Bold);
    o.textCentered(cx, cy + 22 * s + lh + 2 * s, a.hint, a.problem ? UiColor::kError : UiColor::kTextDim, s);
}

Game::VitalsLayout Game::vitalsLayout(float s) const {
    const float W = (float)viewWidth(), H = (float)viewHeight();
    VitalsLayout l;
    l.pixel = std::max(1.0f, std::round(3 * s));    // pixels of the item icons, whole: sharp
    l.slot = kItemIconPixels * l.pixel + 10 * s;    // edge length of a slot
    l.gap = 4 * s;
    l.handGap = 14 * s;
    l.totalW = l.slot + l.handGap + kHotbarSlots * l.slot + (kHotbarSlots - 1) * l.gap;
    l.x0 = std::round((W - l.totalW) * 0.5f);
    l.slotY = std::round(H - l.slot - 14 * s);
    l.healthH = 16 * s;
    if (sideView()) { // side view: only the health, at the bottom center (no items, no stamina)
        l.healthY = H - 14 * s - l.healthH;
        l.staminaY = l.healthY + l.healthH;
    } else { // above the slots health (red, with numbers) and stamina (golden) over the whole width
        l.staminaH = 6 * s;
        l.staminaY = l.slotY - 8 * s - l.staminaH;
        l.healthY = l.staminaY - 3 * s - l.healthH;
    }
    l.top = l.healthY - 10 * s;
    return l;
}

float Game::drawVitalsAndHotbar(float s) {
    Overlay& o = overlay_;
    const Inventory& inv = inventory_.view();
    const VitalsLayout l = vitalsLayout(s);
    const float px = l.pixel, slot = l.slot, gap = l.gap, handGap = l.handGap, totalW = l.totalW, x0 = l.x0, y = l.slotY;
    const float t = std::max(1.0f, s);
    if (sideView()) { // side view: only the health, at the bottom center (no items, no stamina)
        const float healthH = l.healthH, healthY = l.healthY;
        const int maximum = std::max(1, ownMaxHealth());
        const float health = std::clamp((float)ownHealth_ / (float)maximum, 0.0f, 1.0f);
        o.rect(x0 - t, healthY - t, totalW + 2 * t, healthH + 2 * t, 0x000000A8);
        o.rect(x0, healthY, totalW * health, healthH, health < 0.3f ? 0xD0382EFF : 0xA8302AFF);
        o.rect(x0, healthY, totalW * health, std::max(1.0f, 2 * s), 0xE0605080);
        o.textCentered(x0 + totalW * 0.5f, healthY + (healthH - Overlay::lineHeight(0.85f * s)) * 0.5f,
                       std::format("{} / {}", std::max(0, ownHealth_), maximum), UiColor::kText, 0.85f * s, true,
                       FontStyle::Bold);
        return l.top;
    }

    auto drawSlot = [&](float x, int invSlot, uint32_t border) {
        o.rect(x, y, slot, slot, 0x14100CD0);
        o.outline(x, y, slot, slot, t, border);
        const ItemDef* item = findItem(inv.slots[(size_t)invSlot]);
        if (!item) return;
        drawItemIcon(o, *item, std::round(x + 5 * s), std::round(y + 5 * s), px); // (whole pixels: sharp)
        if (const int count = inv.count(invSlot); count > 1) {
            const std::string text = std::format("{}", count);
            o.text(x + slot - 4 * s - Overlay::textWidth(text, 0.8f * s), y + slot - Overlay::lineHeight(0.8f * s) - 2 * s,
                   text, UiColor::kText, 0.8f * s);
        }
    };
    // On the left the tool in the hand (framed in gold), next to it slots 1..6 of the top bag row
    drawSlot(x0, kSlotTool, UiColor::kAccent);
    for (int i = 0; i < kHotbarSlots; ++i) {
        const float x = x0 + slot + handGap + (float)i * (slot + gap);
        drawSlot(x, kFirstBagSlot + i, UiColor::kPanelBorder);
        o.text(x + 4 * s, y + 2 * s, fitText(bindings_.label((Command)((int)Command::Hotbar1 + i)), slot - 8 * s, 0.8f * s),
               UiColor::kTextDim, 0.8f * s);
    }

    // Above it health (red, with numbers) and stamina (golden) over the whole width
    const float healthH = l.healthH, staminaH = l.staminaH, staminaY = l.staminaY, healthY = l.healthY;
    const int maximum = std::max(1, ownMaxHealth());
    const float health = std::clamp((float)ownHealth_ / (float)maximum, 0.0f, 1.0f);
    const float stamina = ownStaminaShare();
    o.rect(x0 - t, healthY - t, totalW + 2 * t, healthH + staminaH + 3 * s + 2 * t, 0x000000A8);
    o.rect(x0, healthY, totalW * health, healthH, health < 0.3f ? 0xD0382EFF : 0xA8302AFF);
    o.rect(x0, healthY, totalW * health, std::max(1.0f, 2 * s), 0xE0605080); // gloss edge at the top
    o.rect(x0, staminaY, totalW * stamina, staminaH, stamina < 0.15f ? 0x9A7A3AFF : 0xD9A441FF);
    o.textCentered(x0 + totalW * 0.5f, healthY + (healthH - Overlay::lineHeight(0.85f * s)) * 0.5f,
                   std::format("{} / {}", std::max(0, ownHealth_), maximum), UiColor::kText, 0.85f * s, true,
                   FontStyle::Bold);
    return l.top;
}

// What a screen rune needs to draw health, stamina, the quick bar and the pouch itself where the game would
void Game::fillVitalsFrame(ScreenGraph::Frame& frame, float s) {
    const VitalsLayout l = vitalsLayout(s);
    const Inventory& inv = inventory_.view();
    frame.vitals = !choosing_;
    frame.quickBar = !sideView();
    frame.healthX = l.x0 / s;
    frame.healthY = l.healthY / s;
    frame.healthWidth = l.totalW / s;
    frame.staminaY = l.staminaY / s;
    frame.slotSize = l.slot / s;
    screenSlots_.clear();
    if (frame.quickBar)
        for (int i = 0; i <= kHotbarSlots; ++i) { // the hand, then the slots 1..6 (the top row of the bag)
            const int invSlot = i == 0 ? kSlotTool : kFirstBagSlot + i - 1;
            const ItemDef* item = findItem(inv.slots[(size_t)invSlot]);
            const float x = i == 0 ? l.x0 : l.x0 + l.slot + l.handGap + (float)(i - 1) * (l.slot + l.gap);
            screenSlots_.push_back({.item = item ? (int)item->id : 0, .count = item ? (int)inv.count(invSlot) : 0,
                                    .x = x / s, .y = l.slotY / s});
        }
    frame.slots = screenSlots_;

    PouchLayout p = pouchLayout(s);
    if (sideView()) p.shown.clear(); // (a side view has no pouch)
    const std::array<ItemId, kPouchSlots>& pouch = items().pouch;
    screenPouch_.clear();
    screenPouchTextY_.clear();
    float cy = p.y + 5 * s;
    for (int m : p.shown) {
        screenPouch_.push_back({.item = (int)pouch[(size_t)m], .count = (int)inv.materials[(size_t)m],
                                .x = std::round(p.x + 6 * s) / s, .y = std::round(cy + 2 * s) / s});
        screenPouchTextY_.push_back((cy + (p.rowH - Overlay::lineHeight(s)) * 0.5f) / s);
        cy += p.rowH;
    }
    frame.pouch = screenPouch_;
    frame.pouchTextY = screenPouchTextY_;
    frame.pouchX = p.x / s;
    frame.pouchY = p.y / s;
    frame.pouchWidth = p.w / s;
    frame.pouchHeight = p.h / s;
    frame.pouchTextX = (p.x + p.icon + 14 * s) / s;
}

void Game::drawDeathScreen(float s) {
    Overlay& o = overlay_;
    const float W = (float)viewWidth(), H = (float)viewHeight();
    const bool inMatch = !worldSettings_.factions; // (no factions: back at the own place or the start)
    const float left = ownReviveSeconds();
    // A project may word these lines itself or leave them out (core/Text.h ProjectText): without any the picture stays
    // as it is
    const std::string& title = tr("You have fallen");
    const std::string by = killedBy_.empty() ? std::string() : trf("Defeated by {}", killedBy_);
    const std::string revival =
        left <= 0.05f ? tr("Revival ...")
        : inMatch     ? trf("Revival {} in {} s",
                            match_.spawnOf(ownId(), structureDefs_) ? tr("at your own place") : tr("at the start"),
                            (int)std::ceil(left))
                      : trf("Revival in the camp of {} in {} s", factionDef(ownFaction()).name, (int)std::ceil(left));
    if (title.empty() && by.empty() && revival.empty()) return;
    o.rect(0, 0, W, H, 0x24060490);
    float y = H * 0.36f;
    if (!title.empty()) {
        o.textCentered(W * 0.5f, y, title, 0xF0D8D0FF, 3 * s, true, FontStyle::Title);
        y += Overlay::lineHeight(3 * s) + 10 * s;
    }
    if (!by.empty()) {
        o.textCentered(W * 0.5f, y, by, UiColor::kText, s);
        y += Overlay::lineHeight(s) + 6 * s;
    }
    o.textCentered(W * 0.5f, y, revival, UiColor::kTextDim, s);
}

// Red border after a hit, pale permanent border at low health. A hit whose attacker is known reddens the edge of the
// screen on its side (ahead: the top, behind: the bottom) and stays a little longer - you see where it came from
void Game::drawHurtFlash(const Camera& camera) {
    const float W = (float)viewWidth(), H = (float)viewHeight();
    const float since = time_ - hurtAt_;
    if (hurtFromKnown_ && !ownDead() && since < 1.2f) {
        const Vec3 to = hurtFrom_ - player_.state().feet;
        const float distance = std::hypot(to.x, to.z);
        if (distance > 0.1f) {
            // In the view: ahead = (sin yaw, -cos yaw), right = (cos yaw, sin yaw) on the ground
            const float ahead = (to.x * std::sin(camera.yaw) - to.z * std::cos(camera.yaw)) / distance;
            const float right = (to.x * std::cos(camera.yaw) + to.z * std::sin(camera.yaw)) / distance;
            const float fade = std::clamp(1.0f - since / 1.2f, 0.0f, 1.0f);
            auto edge = [&](float weight) { return 0xA0140000u | (uint32_t)(std::clamp(weight, 0.0f, 1.0f) * fade * 190.0f); };
            const float side = W * 0.14f, band = H * 0.16f;
            const uint32_t left = edge(-right), rightEdge = edge(right), top = edge(ahead), bottom = edge(-ahead);
            if ((left & 0xFF) > 2) overlay_.gradientH(0, 0, side, H, left, left & 0xFFFFFF00u, 16);
            if ((rightEdge & 0xFF) > 2) overlay_.gradientH(W - side, 0, side, H, rightEdge & 0xFFFFFF00u, rightEdge, 16);
            if ((top & 0xFF) > 2) overlay_.gradientV(0, 0, W, band, top, top & 0xFFFFFF00u, 16);
            if ((bottom & 0xFF) > 2) overlay_.gradientV(0, H - band, W, band, bottom & 0xFFFFFF00u, bottom, 16);
        }
    }
    const float flash = hurtFromKnown_ ? 0.0f : std::clamp(1.0f - since / 0.5f, 0.0f, 1.0f);
    const float low = ownDead() ? 0.0f
                                : std::clamp(1.0f - (float)ownHealth_ / (0.3f * (float)std::max(1, ownMaxHealth())),
                                             0.0f, 1.0f) * (0.35f + 0.15f * std::sin(time_ * 4.0f));
    const float a = std::max(flash, low);
    if (a <= 0.01f) return;
    const uint32_t edge = 0x9A100000u | (uint32_t)(a * 150.0f);
    const float w = W * 0.16f;
    overlay_.gradientH(0, 0, w, H, edge, edge & 0xFFFFFF00u, 16);
    overlay_.gradientH(W - w, 0, w, H, edge & 0xFFFFFF00u, edge, 16);
}

// Damage numbers above the ones hit: pop up large briefly, rise and fade (only own hits)
void Game::drawDamageNumbers(const Camera& camera) {
    const float s = hudScale();
    const float W = (float)viewWidth(), H = (float)viewHeight();
    const Mat4 viewProj = camera.projection(W / std::max(H, 1.0f)) * camera.view();
    for (const CombatEffects::Number& n : combatFx_.numbers()) {
        const float t = n.age / CombatEffects::kNumberSeconds;
        float sx, sy;
        if (!project(viewProj, n.pos + Vec3{0, 0.8f * t, 0}, W, H, sx, sy)) continue;
        // Larger for the first 0.12 s – in two fixed steps, not continuously: every new font size is rasterized and
        // uploaded once (see Font.h), continuous scaling would fill the font atlas
        const float pop = n.age < 0.12f ? 1.5f : 1.0f;
        const float scale = (n.killing ? 2.0f : 1.5f) * s * pop;
        const float alpha = 1.0f - smoothstep(0.6f, 1.0f, t);
        const uint32_t color = n.killing ? UiColor::kAccent : 0xFFF2E6FFu;
        overlay_.textCentered(sx, sy - Overlay::lineHeight(scale) * 0.5f, std::format("{}", n.amount),
                              withAlpha(color, alpha), scale, true, FontStyle::Bold);
    }
}

// What the engine draws of a match by itself: what a structure to rest in offers, health bars above the enemies nearby
// and above damaged structures. Round, phase, clock and what else a match counts are drawn by the screen rune of the
// project (the example "Verteidigung": its rune "Hud")
void Game::drawMatchHud(float s, const Camera& camera) {
    Overlay& o = overlay_;
    const float W = (float)viewWidth(), H = (float)viewHeight();

    // A structure to rest in (a bed): below the crosshair what is possible (lie down) or what is happening right now
    if (inGameView() && !ownDead()) {
        if (player_.state().lying)
            o.textCentered(W * 0.5f, H * 0.5f + 36 * s, tr("Resting: you recover faster · move: get up"),
                           UiColor::kAccent, s, true);
        else if (restStructure() >= 0)
            o.textCentered(W * 0.5f, H * 0.5f + 36 * s, trf("{}: lie down (recover)", bindings_.label(Command::Use)), UiColor::kAccent, s, true);
    }

    // Health bars above the enemies (only in the game picture, not over menus)
    if (inGameView()) {
        const Mat4 viewProj = camera.projection(W / std::max(H, 1.0f)) * camera.view();
        for (const MatchView::Shown& m : match_.shown()) {
            if (!m.alive()) continue;
            const Vec3 top = m.feet + Vec3{0, monsterDefOf(m.kind).height + 0.25f, 0};
            const float dist = length(top - camera.position);
            if (dist > 30.0f) continue;
            float sx, sy;
            if (!project(viewProj, top, W, H, sx, sy)) continue;
            const float alpha = std::clamp((30.0f - dist) / 8.0f, 0.0f, 1.0f);
            const float bw = 54 * s, bh = std::max(2.0f, 4 * s);
            const float frac = std::clamp((float)m.health / (float)std::max(1, m.maxHealth), 0.0f, 1.0f);
            o.rect(sx - bw * 0.5f - 1, sy - 1, bw + 2, bh + 2, withAlpha(0x000000B0, alpha));
            o.rect(sx - bw * 0.5f, sy, bw * frac, bh, withAlpha(0xC8402EFF, alpha));
        }
    }

    // Damaged structures nearby (rules/Structure.h): their health as a bar – those in the grid (walls) smaller and
    // only from close by
    if (inGameView()) {
        const Mat4 viewProj = camera.projection(W / std::max(H, 1.0f)) * camera.view();
        for (const StructureView& st : match_.structures()) {
            if (st.maxHealth == 0 || st.health >= st.maxHealth) continue;
            const Vec3 top = st.position + Vec3{0, structureDef(structureDefs_, st.kind).height + (st.grid ? 0.0f : 0.3f), 0};
            const float dist = length(top - camera.position);
            float sx, sy;
            if (dist > (st.grid ? 25.0f : 40.0f) || !project(viewProj, top, W, H, sx, sy)) continue;
            const float frac = (float)st.health / (float)st.maxHealth;
            const float bw = (st.grid ? 60 : 80) * s, bh = std::max(2.0f, (st.grid ? 4 : 5) * s);
            o.rect(sx - bw * 0.5f - 1, sy - 1, bw + 2, bh + 2, 0x000000B0);
            o.rect(sx - bw * 0.5f, sy, bw * frac, bh, st.grid ? 0xD9B47EFFu : frac > 0.35f ? 0x6FD3FFFFu : 0xFF7A4AFFu);
        }
    }

}

// Minimap at the top right: round, north up (setting "Minimap turns with you": view direction up), the own figure as an
// arrow in the middle. Other players in their color (enemies red as a diamond), in a match also enemies,
// structures, the own structure one starts at, enemy spawn point and the border of the player area. Structures, spawn point and enemies out of range stay at
// the edge (direction). Everything from rectangles of the overlay, a good 300 per frame – no separate texture needed.
void Game::drawMinimap(float s) {
    constexpr float kRange = 140.0f; // m from the center to the edge
    Overlay& o = overlay_;
    const float W = (float)viewWidth();
    const float R = std::round(110 * s);                 // radius in pixels
    const float cx = std::round(W - R - 14 * s), cy = std::round(R + 20 * s); // center (room for the "N" at the top)
    const float k = R / kRange;                          // pixels per m
    const PlayerState& self = player_.state();
    const float yaw = minimapTurns_ ? self.yaw : 0.0f; // yaw 0 = looking along -z = north
    // Up and right of the map on the ground (as in forwardFromYawPitch / fpsView)
    const float fx = std::sin(yaw), fz = -std::cos(yaw), rx = std::cos(yaw), rz = std::sin(yaw);
    // World -> screen; returns the distance to the center in pixels
    auto toMap = [&](float x, float z, float& sx, float& sy) {
        const float dx = x - self.feet.x, dz = z - self.feet.z;
        const float right = dx * rx + dz * rz, ahead = dx * fx + dz * fz;
        sx = cx + right * k;
        sy = cy - ahead * k;
        return std::hypot(right, ahead) * k;
    };
    // Pull onto the edge if outside (inset pixels inside)
    auto clampToRim = [&](float& sx, float& sy, float inset) {
        const float dx = sx - cx, dy = sy - cy, d = std::hypot(dx, dy), max = R - inset;
        if (d <= max) return false;
        sx = cx + dx * max / d;
        sy = cy + dy * max / d;
        return true;
    };
    // Square with a dark edge, center (x, y), edge length size
    auto dot = [&](float x, float y, float size, uint32_t rgba, uint32_t edge = 0x000000D0) {
        const float e = std::max(1.0f, std::round(s)), h = size * 0.5f;
        o.rect(std::round(x - h) - e, std::round(y - h) - e, std::round(size) + 2 * e, std::round(size) + 2 * e, edge);
        o.rect(std::round(x - h), std::round(y - h), std::round(size), std::round(size), rgba);
    };
    // Diamond made of horizontal strips (enemies, structures)
    auto diamond = [&](float x, float y, float size, uint32_t rgba) {
        const float h = std::round(size * 0.5f) + 1;
        for (float row = -h; row <= h; row += 1) {
            const float half = h - std::abs(row);
            o.rect(std::round(x - half) - 1, std::round(y + row), 2 * half + 2, 1, 0x000000D0);
        }
        for (float row = -h + 1; row <= h - 1; row += 1) {
            const float half = h - 1 - std::abs(row);
            o.rect(std::round(x - half), std::round(y + row), 2 * half, 1, rgba);
        }
    };

    // Ground: circle made of pixel rows with a smoothed edge – the edge pixel of every row gets the opacity by the
    // share of it the circle covers (top and bottom likewise per row). A good 3 rectangles per row
    constexpr float kGroundAlpha = 200.0f;
    auto ground = [](float coverage) { return 0x14100C00u | (uint32_t)std::clamp(coverage * kGroundAlpha, 0.0f, 255.0f); };
    for (float py = std::floor(cy - R); py < cy + R; py += 1.0f) {
        const float dy = py + 0.5f - cy;
        const float rowCover = std::clamp(R - std::abs(dy) + 0.5f, 0.0f, 1.0f); // top/bottom row: partial
        const float half = std::sqrt(std::max(0.0f, R * R - dy * dy));
        const float left = cx - half, right = cx + half;
        const float inL = std::ceil(left), inR = std::floor(right);
        if (inR > inL) o.rect(inL, py, inR - inL, 1, ground(rowCover));
        o.rect(inL - 1, py, 1, 1, ground(rowCover * (inL - left)));
        o.rect(inR, py, 1, 1, ground(rowCover * (right - inR)));
    }
    const float line = std::max(1.0f, std::round(1.5f * s));
    // North at the edge (rotates with the view direction)
    {
        float sx, sy;
        toMap(self.feet.x, self.feet.z - 1000.0f, sx, sy);
        clampToRim(sx, sy, 0);
        const float lh = Overlay::lineHeight(s);
        dot(sx, sy, 13 * s, 0x14100CF0, UiColor::kPanelBorder);
        o.textCentered(sx, sy - lh * 0.5f, "N", UiColor::kAccent, s, false, FontStyle::Bold);
    }

    const bool inMatch = match_.active();
    if (inMatch) {
        const MatchState& d = match_.state();
        // Border of the player area (circle around the world center): dots as far as on the map
        const float area = areaRadius(worldSettings_);
        const int steps = std::clamp((int)(area * 2.0f * kPi / 4.0f), 64, 1024); // every ~4 m
        for (int i = 0; i < steps; ++i) {
            const float a = (float)i / (float)steps * 2.0f * kPi;
            float sx, sy;
            if (toMap(std::cos(a) * area, std::sin(a) * area, sx, sy) < R - 2 * s)
                o.rect(std::round(sx - line * 0.5f), std::round(sy - line * 0.5f), line, line, 0xE0705E90);
        }
        // Enemy spawn point (during the attack), the own structure one starts at, the other structures that stand free
        float sx, sy;
        if (d.phase == PhaseKind::Attack && (d.spawnX != 0 || d.spawnZ != 0)) { // (0, 0: none placed)
            toMap(d.spawnX, d.spawnZ, sx, sy);
            clampToRim(sx, sy, 6 * s);
            dot(sx, sy, 9 * s, 0x7A5A3AFF, 0xE0705EFF);
        }
        if (const StructureView* own = match_.spawnOf(ownId(), structureDefs_)) {
            toMap(own->position.x, own->position.z, sx, sy);
            if (!clampToRim(sx, sy, 4 * s)) dot(sx, sy, 6 * s, UiColor::kAccent);
        }
        for (const StructureView& st : match_.structures()) { // (red: badly damaged)
            // (not the walls and floors of the grid, and not what belongs to a player: only what the rules know)
            if (st.grid || structureDef(structureDefs_, st.kind).perPlayer > 0) continue;
            toMap(st.position.x, st.position.z, sx, sy);
            clampToRim(sx, sy, 7 * s);
            diamond(sx, sy, 12 * s, st.maxHealth == 0 || st.health * 100 > st.maxHealth * 35 ? 0x6FD3FFFFu : 0xFF7A4AFFu);
        }
        // Enemies (at the edge: smaller)
        for (const MatchView::Shown& m : match_.shown()) {
            if (!m.alive()) continue;
            toMap(m.feet.x, m.feet.z, sx, sy);
            const bool atRim = clampToRim(sx, sy, 3 * s);
            dot(sx, sy, (atRim ? 3.5f : 5.0f) * s, atRim ? 0xC8402EB0 : 0xD84A34FF);
        }
    }

    // Other players (and NPC) in range: allies in their color, enemies as a red diamond
    for (const RemotePlayers::Shown& p : remotes_.shown()) {
        if (p.health <= 0) continue;
        float sx, sy;
        if (toMap(p.feet.x, p.feet.z, sx, sy) > R - 3 * s) continue;
        if (canDamage(ownFaction(), p.faction)) diamond(sx, sy, 8 * s, 0xE0503CFF);
        else dot(sx, sy, 6 * s, rgbToRgba(p.color, 255), 0xF2EBDDFF);
    }

    // Own figure: arrow in the view direction. The triangle is sampled in pixel blocks (rotated it cannot be built from
    // horizontal strips): first the dark edge (somewhat larger), then the fill
    const float view = self.yaw - yaw;                        // angle on the map, 0 = up
    const float ux = std::sin(view), uy = -std::cos(view);    // tip
    const float vx = -uy, vy = ux;                            // across
    const float tip = 8 * s, px = std::max(1.0f, std::round(s));
    auto arrow = [&](float grow, uint32_t rgba) {
        const float len = tip + grow, extent = std::ceil(len + px);
        auto inside = [&](float x, float y) {
            const float a = x * ux + y * uy, b = std::abs(x * vx + y * vy); // along (tip +), across
            // Tip at a = len, back edge at a = -0.7 len, half width 0.75 len there; notched at the back
            return a <= len && a >= -0.7f * len && b <= (len - a) * 0.44f && a >= -0.7f * len + b * 0.6f;
        };
        // 4 x 4 samples per image pixel: edge pixels get the opacity by share (smoothed)
        const float alpha = (float)(rgba & 0xFF);
        for (float y = -extent; y < extent; y += 1.0f)
            for (float x = -extent; x < extent; x += 1.0f) {
                int hits = 0;
                for (int sy = 0; sy < 4; ++sy)
                    for (int sx = 0; sx < 4; ++sx) hits += inside(x + 0.125f + 0.25f * sx, y + 0.125f + 0.25f * sy);
                if (hits == 0) continue;
                const uint32_t a = (uint32_t)std::lround(alpha * (float)hits / 16.0f);
                o.rect(cx + x, cy + y, 1, 1, (rgba & 0xFFFFFF00u) | a);
            }
    };
    arrow(1.5f * px, 0x000000D0);
    arrow(0.0f, UiColor::kText);
}

// Resource pouch at the bottom right: icon and amount per resource (without a limit, not in the bag). Only what you
// have; in a match whose project has gathering spots, recipes or something to build always all of them. Returns the
// left edge of the box (W without a box)
Game::PouchLayout Game::pouchLayout(float s) const {
    const float W = (float)viewWidth(), H = (float)viewHeight();
    const Inventory& inv = inventory_.view();
    PouchLayout l;
    const bool always = match_.active() && (!resources_.empty() || !recipes_.empty() || !buildKinds().empty());
    const std::array<ItemId, kPouchSlots>& pouch = items().pouch; // the resources of the match, in their order
    for (int m = 0; m < kPouchSlots; ++m)
        if (pouch[(size_t)m] != 0 && (always || inv.materials[(size_t)m] > 0)) l.shown.push_back(m);
    l.x = W;
    if (l.shown.empty()) return l;
    l.pixel = std::max(1.0f, std::round(2 * s)); // whole pixels: sharp
    l.icon = kItemIconPixels * l.pixel;
    l.rowH = l.icon + 4 * s;
    float textW = Overlay::textWidth("0000", s, FontStyle::Bold);
    for (int m : l.shown)
        textW = std::max(textW, Overlay::textWidth(std::format("{}", inv.materials[(size_t)m]), s, FontStyle::Bold));
    l.w = std::round(l.icon + 10 * s + textW + 14 * s);
    l.h = std::round((float)l.shown.size() * l.rowH + 10 * s);
    l.x = std::round(W - l.w - 10 * s);
    l.y = std::round(H - l.h - 14 * s);
    return l;
}

float Game::drawMaterials(float s) {
    Overlay& o = overlay_;
    const Inventory& inv = inventory_.view();
    const PouchLayout l = pouchLayout(s);
    if (l.shown.empty()) return l.x;
    const std::vector<int>& shown = l.shown;
    const std::array<ItemId, kPouchSlots>& pouch = items().pouch;
    const float px = l.pixel, icon = l.icon, lh = Overlay::lineHeight(s), rowH = l.rowH;
    const float w = l.w, h = l.h, x = l.x, y = l.y;
    o.rect(x, y, w, h, 0x14100CB8);
    o.outline(x, y, w, h, std::max(1.0f, std::round(s)), UiColor::kPanelBorder);
    float cy = y + 5 * s;
    for (int m : shown) {
        const uint32_t amount = inv.materials[(size_t)m];
        drawItemIcon(o, *findItem(pouch[(size_t)m]), std::round(x + 6 * s), std::round(cy + 2 * s), px, amount ? 1.0f : 0.5f);
        o.text(x + icon + 14 * s, cy + (rowH - lh) * 0.5f, std::format("{}", amount),
               amount ? UiColor::kText : UiColor::kTextDim, s, true, FontStyle::Bold);
        cy += rowH;
    }
    return x;
}

// How a button of the action bar looks (0 gather, 1 craft, 2 build): 0 the match has none, 1 it can be done, 2 it asks
// for it (a recipe can be made by hand), 3 it is on (build mode), 4 not now (the match is over, the figure defeated)
int Game::actionLook(int which) const {
    if (!match_.active()) return 0;
    const bool there = which == 0 ? !resources_.empty() : which == 1 ? !recipes_.empty() : !buildKinds().empty();
    if (!there) return 0;
    const PhaseKind phase = match_.state().phase;
    if (phase == PhaseKind::Won || phase == PhaseKind::Lost || ownDead()) return 4;
    if (which == 2) return buildMode_ ? 3 : 1;
    if (which == 1)
        for (const Recipe& r : recipes_)
            if (r.station.empty() && canCraft(inventory_.view(), r)) return 2;
    return 1;
}

// Action bar, bottom right left of the resource pouch (rightEdge): icon, key, name – one button per thing the match
// has, by the templates of its project: gathering (gathering spots), crafting (recipes) and building (structures
// players place); none: no bar. What is asked for right now glows (crafting possible, build mode on); what does not
// work is pale
void Game::drawActionBar(float s, float rightEdge) {
    Overlay& o = overlay_;
    const float H = (float)viewHeight();
    const MatchState& d = match_.state();
    const bool over = d.phase == PhaseKind::Won || d.phase == PhaseKind::Lost;
    bool craftable = false;
    for (const Recipe& r : recipes_) craftable |= r.station.empty() && canCraft(inventory_.view(), r);

    enum class Look { Normal, Hint, On, Off };
    struct Button {
        ActionIcon  icon;
        std::string key; // what to press for it (as the player chose: bindings_)
        std::string_view label;
        Look        look;
        uint32_t    color, accent;
    };
    auto key = [&](Command command) { return bindings_.label(command); };
    std::vector<Button> buttons;
    if (!resources_.empty())
        buttons.push_back({ActionIcon::Gather, key(Command::Use), tr("Gather"), over ? Look::Off : Look::Normal, 0xC9A27A, 0x8A6440});
    if (!recipes_.empty())
        buttons.push_back({ActionIcon::Craft, key(Command::Character), tr("Craft"),
                           over ? Look::Off : craftable ? Look::Hint : Look::Normal, 0x6E7680, 0x9A6A3A});
    if (!buildKinds().empty())
        buttons.push_back({ActionIcon::Build, key(Command::Build), tr("Build"),
                           over ? Look::Off : buildMode_ ? Look::On : Look::Normal, 0x8C877E, 0x8A6440});
    if (buttons.empty()) return;

    const float px = std::max(1.0f, std::round(2 * s)), icon = kItemIconPixels * px;
    const float box = std::round(icon + 14 * s), gap = std::round(6 * s), small = 0.8f * s;
    const float labelH = Overlay::lineHeight(small);
    // Width per button: box or label, whichever is wider
    std::vector<float> widths;
    float total = 0;
    for (const Button& b : buttons) {
        widths.push_back(std::round(std::max(box, Overlay::textWidth(b.label, small) + 4 * s)));
        total += widths.back() + gap;
    }
    float x = std::round(rightEdge - 10 * s - total + gap);
    const float y = std::round(H - 14 * s - labelH - 2 * s - box);
    const float pulse = 0.5f + 0.5f * std::sin(time_ * 4.0f);
    for (size_t i = 0; i < buttons.size(); ++i) {
        const Button& b = buttons[i];
        const float bx = std::round(x + (widths[i] - box) * 0.5f), t = std::max(1.0f, std::round(s));
        uint32_t fill = 0x14100CC8, border = UiColor::kPanelBorder;
        if (b.look == Look::Hint) border = withAlpha(UiColor::kAccent, 0.55f + 0.45f * pulse);
        if (b.look == Look::On) fill = 0x6E4424E0, border = UiColor::kAccent;
        o.rect(bx, y, box, box, fill);
        o.outline(bx, y, box, box, b.look == Look::Hint || b.look == Look::On ? 2 * t : t, border);
        const float alpha = b.look == Look::Off ? 0.35f : 1.0f;
        drawActionIcon(o, b.icon, bx + std::round((box - icon) * 0.5f), y + std::round((box - icon) * 0.5f), px, b.color,
                       b.accent, alpha);
        // Key at the top left in the box (a long name is shortened to the box), name below it
        const std::string shown = fitText(b.key, box - 2 * t - 6 * s, small);
        o.rect(bx + t, y + t, Overlay::textWidth(shown, small, FontStyle::Bold) + 6 * s, labelH, 0x000000A0);
        o.text(bx + t + 3 * s, y + t, shown, b.look == Look::Off ? UiColor::kTextDim : UiColor::kAccent, small, false,
               FontStyle::Bold);
        o.textCentered(x + widths[i] * 0.5f, y + box + 2 * s, b.label,
                       b.look == Look::Off ? UiColor::kTextDim : UiColor::kText, small);
        x += widths[i] + gap;
    }
}

// In front of a structure the player may tear down: what comes back for it ("2 Wood, 1 Stone"; empty = nothing)
std::string Game::tearDownBack() const {
    const int at = findStructure(match_.structures(), structureDefs_, player_.state().feet, player_.camera().yaw);
    if (at < 0) return {};
    const StructureDef& standing = structureDef(structureDefs_, match_.structures()[(size_t)at].kind);
    std::string back;
    for (const Ingredient& in : standing.cost)
        if (const int count = in.item != 0 ? standing.givesBack(in) : 0; count > 0)
            back += std::format("{}{} {}", back.empty() ? "" : ", ", count, itemName(*findItem(in.item)));
    return back;
}

// Build mode: at the bottom above the quick bar the chosen template, its cost and what speaks against it
void Game::drawBuildHud(float s) {
    Overlay& o = overlay_;
    const float W = (float)viewWidth(), H = (float)viewHeight();
    const StructureView spot = buildCandidate();
    const StructureDef& def = structureDef(structureDefs_, spot.kind);
    std::string cost;
    for (const Ingredient& in : def.cost)
        if (in.item != 0) cost += std::format("{}{} {}", cost.empty() ? "" : ", ", in.count, itemName(*findItem(in.item)));
    const std::string problem = buildProblem(spot);
    // (the name of a template is content of the project: not translated)
    const std::string line1 = cost.empty() ? trf("Build: {}", shownName(def.name)) : trf("Build: {} ({})", shownName(def.name), cost);
    auto key = [&](Command command) { return bindings_.label(command); };
    const std::string back = tearDownBack();
    const std::string remove = back.empty() ? std::string(tr("tear down")) : trf("tear down ({} back)", back);
    const std::string line2 =
        problem.empty()
            ? trf("{}: build · {}: turn · {}: next · {}: {} · {}: done", key(Command::Attack), key(Command::BuildTurn),
                  key(Command::BuildNext), key(Command::BuildRemove), remove, key(Command::Build))
            : tr("Not possible: ") + problem + (back.empty() ? "" : std::format(" · {}: {}", key(Command::BuildRemove), remove));
    const float lh = Overlay::lineHeight(s);
    const float w = std::max(Overlay::textWidth(line1, s, FontStyle::Bold), Overlay::textWidth(line2, s)) + 20 * s;
    const float y = H - 110 * s - 2 * lh;
    o.rect((W - w) * 0.5f, y, w, 2 * lh + 12 * s, 0x00000090);
    o.textCentered(W * 0.5f, y + 4 * s, line1, UiColor::kAccent, s, true, FontStyle::Bold);
    o.textCentered(W * 0.5f, y + 6 * s + lh, line2, problem.empty() ? UiColor::kTextDim : UiColor::kError, s);
}

// Whether the view ray (from, along dir) points at the body of a figure standing at feet: its axis from the knees to
// the head, closer than kAimRadius to the ray, nothing of the walls in between
static bool aimsAt(const Vec3& from, const Vec3& dir, const Vec3& feet, float top, const MoveObstacles& walls) {
    constexpr float kAimRadius = 0.45f; // m: about the width of a figure
    const Vec3 w = from - (feet + Vec3{0, 0.4f, 0});
    const float length = std::max(top - 0.4f, 0.1f);
    // Closest points of the ray (t >= 0) and the vertical axis (s in 0..length): |w + t dir - s up| smallest
    const float b = dir.y, dw = dot(dir, w), denom = 1.0f - b * b;
    float t = denom > 1e-5f ? (b * w.y - dw) / denom : 0.0f;
    const float sAxis = std::clamp(w.y + t * b, 0.0f, length);
    t = std::max(0.0f, sAxis * b - dw);
    const Vec3 onRay = from + dir * t, onAxis = feet + Vec3{0, 0.4f + sAxis, 0};
    if (dot(onRay - onAxis, onRay - onAxis) > kAimRadius * kAimRadius) return false;
    return firstObstacleAlong(walls, from, onAxis) >= 0.999f;
}

void Game::drawNameTags(const Camera& camera) {
    const float s = hudScale();
    const float W = (float)viewWidth(), H = (float)viewHeight();
    const Mat4 viewProj = camera.projection(W / std::max(H, 1.0f)) * camera.view();
    // What the camera of the project shows over the others (CameraStyle::names): with "aimed" a name fades in while
    // the cross points at the player and out after (tagFade_ per player)
    const CameraStyle& look = ownCamera();
    const float dt = std::clamp(time_ - nameTagsAt_, 0.0f, 0.1f);
    nameTagsAt_ = time_;
    if (look.names == NameTags::Never) return;
    const Vec3 forward = forwardFromYawPitch(camera.yaw, camera.pitch);
    const MoveObstacles& walls = player_.obstacles();

    for (const RemotePlayers::Shown& p : remotes_.shown()) {
        float& fade = tagFade_[p.id];
        if (p.health <= 0) { // the dead have disappeared until revival
            fade = 0;
            continue;
        }
        const FigureShape& shape = figureShape(p.figure, p.pick, p.race);
        if (look.names == NameTags::Aimed) {
            constexpr float kFadeIn = 0.15f, kFadeOut = 0.35f; // s
            const bool aimed = aimsAt(camera.position, forward, p.feet, nameTagHeight(shape), walls);
            fade = std::clamp(fade + (aimed ? dt / kFadeIn : -dt / kFadeOut), 0.0f, 1.0f);
            if (fade <= 0) continue;
        } else fade = 1;
        Vec3 tag = p.feet + Vec3{0, nameTagHeight(shape), 0};
        if (p.lying) // in bed: above the chest of the one lying there instead of above the feet
            tag = p.feet + Vec3{std::sin(p.yaw), 0, -std::cos(p.yaw)} * (shape.eyeHeight * 0.6f) + Vec3{0, 0.8f, 0};
        float dist = length(tag - camera.position);
        if (dist > kNameTagRange) continue;
        float sx, sy;
        if (!project(viewProj, tag, W, H, sx, sy)) continue;

        float alpha = std::clamp((kNameTagRange - dist) / 15.0f, 0.0f, 1.0f) * fade;
        float tw = Overlay::textWidth(p.name, s);
        float lh = Overlay::lineHeight(s);
        // Edge in the faction color, enemies with a reddish name; the health below it
        const bool enemy = canDamage(ownFaction(), p.faction);
        const float bw = std::max(tw, 50 * s) + 10 * s;
        float bx = sx - bw * 0.5f, by = sy - lh - 3 * s;
        overlay_.rect(bx, by, bw, lh + 4 * s, withAlpha(0x00000080, alpha));
        if (worldSettings_.factions) // (the colour of the side - only where there are sides)
            overlay_.rect(bx, by + lh + 4 * s, bw, std::max(1.0f, 2 * s),
                          rgbToRgba(factionDef(p.faction).color, (uint32_t)(alpha * 255)));
        overlay_.text(sx - tw * 0.5f, by + 2 * s, p.name, withAlpha(enemy ? 0xFFC4B8FF : UiColor::kText, alpha), s);
        if (!look.healthBars) continue;
        const float hy = by + lh + 4 * s + std::max(1.0f, 2 * s) + 2 * s, hh = std::max(2.0f, 3 * s);
        const float frac = std::clamp((float)p.health / (float)std::max(1, p.maxHealth), 0.0f, 1.0f);
        overlay_.rect(bx, hy, bw, hh, withAlpha(0x000000A0, alpha));
        overlay_.rect(bx, hy, bw * frac, hh, withAlpha(enemy ? 0xC8402EFF : 0x5FA85AFF, alpha));
    }
}

void Game::drawPlayerList() {
    const float s = hudScale();
    const float W = (float)viewWidth(), H = (float)viewHeight();
    const auto& roster = remotes_.roster();
    const float lh = Overlay::lineHeight(s), rowH = lh + 8 * s;
    const float pw = std::min(W - 32 * s, 420 * s);
    const float ph = 54 * s + rowH * (float)roster.size();
    const float px = (W - pw) * 0.5f, py = std::max(16 * s, (H - ph) * 0.35f);
    panel(overlay_, px, py, pw, ph, s);

    overlay_.text(px + 14 * s, py + 12 * s, serverName_, UiColor::kAccent, s);
    std::string count = trn("{} player", "{} players", humanCount());
    overlay_.text(px + pw - 14 * s - Overlay::textWidth(count, s), py + 12 * s, count, UiColor::kTextDim, s);

    float y = py + 40 * s;
    for (const PlayerInfo& p : roster) {
        bool me = p.id == net_.playerId();
        if (me) overlay_.rect(px + 6 * s, y - 2 * s, pw - 12 * s, rowH - 2 * s, 0xFFFFFF14);
        overlay_.rect(px + 14 * s, y + 2 * s, lh - 4 * s, lh - 4 * s, rgbToRgba(kPlayerColors[p.color % kPlayerColorCount]));
        overlay_.text(px + 14 * s + lh + 4 * s, y, me ? p.name + tr("  (you)") : p.npc ? p.name + tr("  (NPC)") : p.name,
                      p.npc ? UiColor::kTextDim : UiColor::kText, s);
        const std::string race = sideAndRace(p.faction, p.race);
        overlay_.text(px + pw - 14 * s - Overlay::textWidth(race, s), y, race, UiColor::kTextDim, s);
        y += rowH;
    }
}

void Game::drawNotices(float bottom) {
    std::erase_if(notices_, [&](const Notice& n) { return n.until < time_; });
    const float s = hudScale();
    const float lh = Overlay::lineHeight(s);
    float y = bottom - (lh + 6 * s) * (float)notices_.size();
    for (const Notice& n : notices_) {
        float a = std::clamp(n.until - time_, 0.0f, 1.0f);
        float tw = Overlay::textWidth(n.text, s);
        overlay_.rect(8 * s, y - 2 * s, tw + 12 * s, lh + 4 * s, withAlpha(0x00000070, a));
        overlay_.text(14 * s, y, n.text, withAlpha(n.color, a), s);
        y += lh + 6 * s;
    }
}
