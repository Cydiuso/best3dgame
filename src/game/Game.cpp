#include "game/Game.h"
#include "models/SproutModel.h"
#include "game/SceneObjects.h"
#include "net/Content.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <sstream>
#include <tuple>
#include <chrono>
#include <future>
#include <mutex>
#include <charconv>
#include <cmath>
#include <filesystem>
#include <format>
#include <fstream>
#include <random>
#include <string>
#include <thread>

#include "core/Files.h"
#include "core/Log.h"
#include "core/System.h"
#include "core/Text.h"
#include "game/CollisionDebug.h"
#include "game/SkyLight.h"
#include "platform/Keys.h"
#include "models/StructureModels.h"
#include "models/GltfFile.h"
#include "models/ImportedModels.h"
#include "models/PropModels.h"
#include "rules/Crafting.h"
#include "models/TreeModels.h"
#include "platform/Clock.h"
#include "renderer/ColorGrading.h"
#include "renderer/image/ImageFile.h"
#include "logic/FinishedGame.h"
#include "ui/ItemIcons.h"

namespace {
// Settings of new worlds from the command line (--world/--host): like "Neue Welt", with --match as matches of a project
// game mode
WorldSettings cliWorldSettings(const GameOptions& options) {
    WorldSettings s;
    if (options.match) {
        s.mode = 1;
        s.match = options.settings; // (what is not named: the standard of the project)
    }
    return s;
}


// Shadow mode in settings.txt or --shadows: 0 = off, 1 = ray tracing (like this already before the shadow maps), 2 =
// shadow maps, 3 = shadow maps low (smaller cascades, distant ones redrawn less often)
ShadowMode shadowModeFromSetting(int value) {
    return value == 0 ? ShadowMode::Off : value == 2 || value == 3 ? ShadowMode::Map : ShadowMode::Ray;
}
bool shadowLowFromSetting(int value) { return value == 3; }
int shadowModeSetting(ShadowMode mode, bool low) {
    return mode == ShadowMode::Off ? 0 : mode == ShadowMode::Map ? (low ? 3 : 2) : 1;
}
// Levels of the option row "Schatten", ascending by cost
enum ShadowLevel : int { kShadowsOff, kShadowMapsLow, kShadowMaps, kShadowsRay };
constexpr float    kMaxFrameTime = 0.1f; // cut off larger jumps (debugger, dragging the window)
constexpr uint32_t kLocalSeed = 1337;    // world in the local game (and default of the server)

// The engine tells in its title what is played; a finished game is simply called by its name
std::string windowTitle(const std::string& ofEngine) { return finishedGame() ? programName() : ofEngine; }

std::filesystem::path settingsPath() {
    return programConfigDir() / "settings.txt";
}

// 128 random bits as 32 hex digits
std::string newPlayerKey() {
    std::random_device rd;
    std::string key;
    for (int i = 0; i < 4; ++i) key += std::format("{:08x}", rd());
    return key;
}

bool isPlayerKey(const std::string& key) {
    return key.size() == 32 && key.find_first_not_of("0123456789abcdef") == std::string::npos;
}

std::string systemPlayerName() {
    std::string result = sanitizeName(systemUserName());
    return result.empty() ? tr("Player") : result;
}

// ---- Worlds for hosting ----
constexpr const char* kDefaultHostWorld = "hosted"; // for --host without --world (that is what the only world used to be called)

std::filesystem::path hostedWorldsDir() { return programDataDir() / "worlds"; }

// Name -> folder under hostedWorldsDir(); paths (with \ / :) apply as they stand (as with the server)
std::filesystem::path hostWorldPath(const std::string& world) {
    if (world.find_first_of("\\/:") != std::string::npos) return pathFromUtf8(world);
    return hostedWorldsDir() / pathFromUtf8(world);
}


std::string worldDisplayName(std::filesystem::path dir) {
    dir = dir.lexically_normal();
    if (dir.filename().empty()) dir = dir.parent_path(); // trailing "/"
    return pathToUtf8(dir.filename());
}

std::string_view trimmed(std::string_view text) {
    while (!text.empty() && text.front() == ' ') text.remove_prefix(1);
    while (!text.empty() && text.back() == ' ') text.remove_suffix(1);
    return text;
}

// Seed for a new world: empty = random, otherwise a number 0..2^32-1
bool parseSeed(std::string_view text, uint32_t& seed) {
    text = trimmed(text);
    if (text.empty()) {
        seed = std::random_device{}();
        return true;
    }
    auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), seed);
    return ec == std::errc{} && end == text.data() + text.size();
}
} // namespace

namespace {
// Next value of a choice list (ascending) in direction step (+1/-1); it stops at the ends (the dots below the choice
// show the end); unknown value -> first
template <typename T>
T stepIn(T value, const std::vector<T>& list, int step) {
    const int n = (int)list.size();
    for (int i = 0; i < n; ++i)
        if (list[(size_t)i] == value) return list[(size_t)std::clamp(i + step, 0, n - 1)];
    return list.front();
}
template <typename T>
Game::Steps positionIn(T value, const std::vector<T>& list) {
    const auto it = std::ranges::find(list, value);
    return {it == list.end() ? -1 : (int)(it - list.begin()), (int)list.size()};
}

// Levels of the options, ascending (left = less, right = more)
const std::vector<Reflections>  kReflectionSteps = {Reflections::Off, Reflections::Simple, Reflections::High};
const std::vector<CloudQuality> kCloudSteps = {CloudQuality::Low, CloudQuality::Medium, CloudQuality::High};
const std::vector<LightShafts>  kShaftSteps = {LightShafts::Off, LightShafts::Simple, LightShafts::High};
// Render resolution in percent of the window size, "automatic" first (Renderer::kAutoRenderScale = 0)
const std::vector<int>          kRenderScaleSteps = {Renderer::kAutoRenderScale, 40, 50, 60, 70, 80, 90, 100};
const std::vector<int>          kPictureScaleSteps = {50, 60, 70, 80, 90, 100}; // of a picture drawn by a screen rune
// Render resolution to the nearest level (file, command line)
int snapRenderScale(int percent) {
    return percent == Renderer::kAutoRenderScale ? percent : std::clamp((percent + 5) / 10 * 10, 40, 100);
}

// "Graphics quality" of a world in 3D (that of a picture drawn by a screen rune: PictureQuality::level): low = phones,
// medium = integrated GPUs, high = the defaults of the others. ray: ray-traced
// shadows are worth it (an integrated GPU can have them, but takes 80 ms for them)
struct WorldLevel {
    int          msaa;
    int          shadows; // ShadowLevel
    Reflections  reflections;
    CloudQuality clouds;
    LightShafts  shafts;
    bool         occlusion;
    int          renderScale;
    bool         simple;
    bool operator==(const WorldLevel&) const = default;
};
WorldLevel worldLevel(int level, bool ray, int mostSamples) {
    const int best = ray ? kShadowsRay : kShadowMaps, samples = std::min(4, mostSamples);
    switch (std::clamp(level, 0, 3)) {
    case 0: return {1, kShadowMapsLow, Reflections::Simple, CloudQuality::Low, LightShafts::Off, false, Renderer::kAutoRenderScale, true};
    case 1: return {1, kShadowMapsLow, Reflections::Simple, CloudQuality::Low, LightShafts::Simple, true, Renderer::kAutoRenderScale, true};
    case 2: return {samples, best, Reflections::High, CloudQuality::Medium, LightShafts::Simple, true, 100, false};
    default: return {samples, best, Reflections::High, CloudQuality::High, LightShafts::High, true, 100, false};
    }
}
const std::vector<DisplayMode>  kDisplaySteps = {DisplayMode::Windowed, DisplayMode::Borderless, DisplayMode::Fullscreen};
const std::vector<int>          kBackgroundFpsSteps = {10, 30, 60, 0}; // 0 = like Max. FPS
} // namespace

Game::Game() : ownWindow_(std::make_unique<Window>()), ownRenderer_(std::make_unique<Renderer>()),
               window_(*ownWindow_), renderer_(*ownRenderer_) {}

Game::Game(Window& window, Renderer& renderer) : window_(window), renderer_(renderer), embedded_(true) {}

Game::~Game() = default;

void Game::quitGame() {
    if (embedded_) quit_ = true;
    else window_.requestClose();
}

int Game::run(const GameOptions& options) {
    if (!begin(options)) return 1;
    while (window_.processMessages()) {
        const auto frameStart = std::chrono::steady_clock::now();
        FrameData frame;
        bool draw = false;
        const bool more = frameUpdate(frame, draw);
        if (draw) renderer_.drawFrame(frame);
        if (draw) window_.reveal(); // (only the first time: the window was waiting for its first picture)
        if (!more) break;
        limitFrameRate(frameStart);
    }
    return end();
}

// Inside the editor: the section of the editor's window is the game's screen; leaving the session ends the game -
// unless it started at the title of its project ("play title"): then it goes back there, and "Quit" ends it
bool Game::frame(const View& view, FrameData& out) {
    view_ = {view.x, view.y, std::max(view.w, 1), std::max(view.h, 1), view.shown};
    // Quickly in and out: a click into the game takes the mouse again (its menu, the bag, the chat keep it free); the
    // click itself is no blow - but with a pointer it was meant for what it points at (a button of the HUD)
    Input& input = window_.input();
    if (input.isMouseCaptured()) pauseMenu_ = false;
    else if (screen_ == Screen::Playing && !pauseMenu_ && !character_.isOpen() && !chatOpen_ && !debugPanel_ &&
             input.wasMouseClicked() && input.mouseX() >= 0 && input.mouseY() >= 0 && input.mouseX() < (float)view_.w &&
             input.mouseY() < (float)view_.h) {
        window_.setMouseCaptured(true);
        if (!input.isPointer()) input.swallowFrame();
    // A gamepad has no click to come back with, and nothing else to do in the editor: any of its buttons is for the game
    } else if (screen_ == Screen::Playing && !pauseMenu_ && !character_.isOpen() && !chatOpen_ && !debugPanel_ &&
               input.wasAnyPadPressed()) {
        window_.setMouseCaptured(true);
    }
    bool draw = false;
    showProjectTexts(true);
    const bool more = frameUpdate(out, draw);
    showProjectTexts(false); // (the editor around it speaks its own words)
    if (!draw) out = FrameData{.camera = out.camera, .overlay = &overlay_};
    // (connecting to its own server comes first; back in the main menu = the session was left or could not start)
    const bool menu = screen_ == Screen::MainMenu || screen_ == Screen::Worlds || screen_ == Screen::NewWorld;
    return more && !quit_ && (!menu || (title_ && options_.title && screen_ == Screen::MainMenu));
}

bool Game::begin(const GameOptions& options) {
    options_ = options;
    newWorldProject_ = options.project;
    menuProject_ = options.project;
    loadSettings();
    for (size_t pos = 0; pos <= options.uiScript.size() && !options.uiScript.empty();) {
        size_t end = options.uiScript.find(';', pos);
        if (end == std::string::npos) end = options.uiScript.size();
        std::string step = options.uiScript.substr(pos, end - pos);
        step.erase(0, step.find_first_not_of(' '));
        step.erase(step.find_last_not_of(' ') + 1);
        if (!step.empty()) uiSteps_.push_back(step);
        pos = end + 1;
    }
    if (!options.playerName.empty()) nameInput_ = sanitizeName(options.playerName);
    // Test runs save nothing; without --key every client would otherwise get the same key from the settings
    if (!options.playerKey.empty()) playerKey_ = options.playerKey;
    else if (options.maxFrames > 0) playerKey_ = newPlayerKey();
    if (!options.connectAddress.empty()) addressInput_ = options.connectAddress;
    if (!options.race.empty()) race_ = options.race;
    if (options.faction) faction_ = *options.faction;

    player_.setBot(options.bot);
    player_.setWalk(options.walk);
    npcsPending_ = options.npcs;
    showAmbience_ = options.ambience;
    showCollision_ = options.collision;
    waterView_ = std::clamp(options.waterView, 0, 4);
    renderer_.setWaterView(waterView_);
    // Inside the editor its window and renderer are there already, with the editor's graphics levels
    if (!embedded_) {
        // A world is going to be shown unless the project named has none (a server says later what it plays): what
        // its first picture needs from the processor is computed beside the start of window and GPU
        bool     worldExpected = options.connectAddress.empty();
        uint32_t ground = ~0u; // the standard pictures it shows, a bit per place
        if (worldExpected && !options.project.empty()) {
            std::string note;
            const Project project = Project::forName(options.project, note);
            worldExpected = project.showsLand();
            ground = project.standardGround(project.landscape);
        }
        if (worldExpected) {
            Renderer::precomputeWorld(ground);
            SoundBank::precompute();
        }
        // Open on the monitor and in the display mode of last time (test runs in a window, as the system wants).
        // Under Wayland/KDE the fullscreen is taken back shortly after the start – Window checks and requests it again
        window_.setHidden(options.hidden && options.maxFrames > 0);
        window_.setAppId(programName()); // (Linux: which entry of the start menu the window belongs to)
        window_.setShowLater(true); // it appears with its first picture (run)
        if (options.maxFrames == 0)
            window_.create(programName().c_str(), 1280, 720, monitor_, options.windowed ? DisplayMode::Windowed : displayMode_);
        // Test run in fullscreen (--fullscreen): measure performance at the resolution of the screen
        else if (options.fullscreen) window_.create(programName().c_str(), 1280, 720, monitor_, DisplayMode::Borderless);
        else window_.create(programName().c_str(), options.testWidth, options.testHeight);
        if (finishedGame()) { // (Linux: the export has put its icon beside the program)
            if (const auto bytes = readFileBytes(executableDir() / "icon.png"))
                if (const ImageFile icon = decodeImageFile(*bytes, 4); icon.valid()) window_.setIcon(icon.pixels, icon.width, icon.height);
        }
        if (options.quality >= 0) { // (first: the flags of single levels below change it)
            const WorldLevel level = worldLevel(options.quality, false, 4);
            msaa_ = level.msaa, shadows_ = ShadowMode::Map, shadowsLow_ = level.shadows == kShadowMapsLow;
            reflections_ = level.reflections, cloudQuality_ = level.clouds, shafts_ = level.shafts;
            ambientOcclusion_ = level.occlusion, renderScale_ = level.renderScale, simpleShading_ = level.simple;
            bloom_ = colorGrading_ = true;
            graphicsSaved_ = shadingSaved_ = mobilePresetSaved_ = true; // (no choice by GPU)
        }
        if (options.msaa > 0) msaa_ = options.msaa;
        if (options.shadows >= 0) {
            shadows_ = shadowModeFromSetting(options.shadows);
            shadowsLow_ = shadowLowFromSetting(options.shadows);
        }
        if (options.reflections >= 0) reflections_ = (Reflections)std::clamp(options.reflections, 0, 2);
        if (options.cloudQuality >= 0) cloudQuality_ = (CloudQuality)std::clamp(options.cloudQuality, 0, 2);
        if (options.shafts >= 0) shafts_ = (LightShafts)std::clamp(options.shafts, 0, 2);
        if (options.renderScale >= 0) renderScale_ = snapRenderScale(options.renderScale);
        if (options.shading >= 0) simpleShading_ = options.shading == 0;
        if (options.bloom >= 0) bloom_ = options.bloom != 0;
        if (options.ssao >= 0) ambientOcclusion_ = options.ssao != 0;
        if (options.grading >= 0) colorGrading_ = options.grading != 0;
        renderer_.init(window_, {.msaaSamples = msaa_, .shadows = shadows_, .lowShadowDetail = shadowsLow_,
                                 .reflections = reflections_,
                                 .clouds = cloudQuality_, .shafts = shafts_, .bloom = bloom_,
                                 .ambientOcclusion = ambientOcclusion_, .colorGrading = colorGrading_,
                                 .renderScale = renderScale_, .simpleShading = simpleShading_,
                                 .mobilePath = options.mobilePath, .compactHdr = options.compactHdr, .coarseShading = options.coarse, .depthPrepass = options.prepass,
                                 .vsync = options.vsync && vsync_});
        if (!options.drawSkip.empty()) renderer_.setDrawSkip(options.drawSkip);
        postView_ = std::clamp(options.postView, 0, 2);
        renderer_.setPostView(postView_);
        if (options.motionVectors > 0) {
            renderer_.setMotionVectors(true, options.motionVectors > 1);
            renderer_.setJitter({std::clamp(options.jitterX, -0.5f, 0.5f), std::clamp(options.jitterY, -0.5f, 0.5f)});
        }
        if (!options.gradingExport.empty()) { // per mood grading*.bmp into the folder (as textures/ expects them)
            const std::filesystem::path dir = pathFromUtf8(options.gradingExport);
            std::error_code ec;
            std::filesystem::create_directories(dir, ec);
            for (int i = 0; i < kGradingMoods; ++i) {
                const auto mood = (GradingMood)i;
                const std::filesystem::path path = dir / (std::string(gradingFileStem(mood)) + ".bmp");
                const bool saved = saveGradingLutBmp(buildGradingLut(mood), path);
                logInfo("Color table {}saved: {}", saved ? "" : "NOT ", pathToUtf8(path));
            }
        }
        msaa_ = renderer_.msaaSamples();
        // Before uploading the world: a change of the levels then only rebuilds pipelines and targets
        if (!graphicsSaved_ && renderer_.integratedGpu()) chooseIntegratedGpuPreset();
        // Settings from before the shader detail: "simple" right away on integrated GPUs (the largest gain there)
        else if (!shadingSaved_ && renderer_.integratedGpu() && options.shading < 0) {
            simpleShading_ = true;
            renderer_.setSimpleShading(true);
            saveSettings();
        }
        if (renderer_.mobilePath() && !mobilePresetSaved_) chooseMobileGpuPreset();
        // (--quality: ray tracing only where it is worth it, which only the renderer knows)
        if (options.quality >= 2 && options.shadows < 0 && renderer_.rayShadowsAvailable() && !renderer_.integratedGpu())
            shadows_ = renderer_.setShadowMode(ShadowMode::Ray);
    }
    if (!pictureSaved_) {
        // Who turned the graphics of worlds down before (settings older than "Graphics quality") wants no expensive picture either:
        // then the usual one, not the richer one of a strong GPU
        const bool turnedDown = (shadingSaved_ && simpleShading_) || (graphicsSaved_ && (shadows_ == ShadowMode::Off || shadowsLow_));
        const int  level = renderer_.pictureLevelByGpu();
        picture_ = PictureQuality::level(turnedDown ? std::min(level, 1) : level);
    }
    applyPictureOptions();
    // The world before any game: only the title of a project has one behind it (its map or its landscape). The
    // engine's own menu shows none (game/Launcher.cpp) - until a game starts there is only the bare ground, which
    // costs nothing
    // (inside the editor only when its project says "play title": otherwise it plays a match right away)
    // (a finished game always: a match started from the command line leads back to it)
    if (finishedGame() || ((!embedded_ || options.title) && !options.project.empty() && !options.host && !options.hostMenu &&
                           options.hostWorld.empty() && options.connectAddress.empty() && options.sceneName.empty() &&
                           !options.alone && !options.viewer && options.menuPage.empty())) {
        loadTitle(options.project);
        if (title_ && options.titlePage > 0) titleGraph_.showMenuPage(options.titlePage);
    }
    if (options.sceneName.empty() && !options.alone && (!embedded_ || title_)) {
        WorldSettings background;
        background.empty = !title_ || bareTitle();
        if (title_ && !background.empty) loadTitleWorld();
        else {
            if (options.viewer && !options.project.empty()) { // (--viewer NAME of a figure, or of a plant: its landscape)
                std::string note;
                const Project project = Project::ofWorld(options.project, options.settings, note);
                plants_ = Project::plantCatalogOf(project.templates);
                useLandscape(project.templates, project.groundLandscape(), project.name);
                races_ = Project::raceCatalogOf(project.templates);
                useRaces(races_);
                figures_ = Project::figureCatalogOf(project.templates);
                useFigures(figures_);
                background = project.worldSettings({});
            }
            loadWorld(kLocalSeed, background);
        }
    }
    // Test runs always show the same places in the menu (before/after comparable), otherwise different ones each time
    if (options.maxFrames == 0) menuRandom_ = Random(std::random_device{}());
    // Test runs are silent (they run alongside), except with --sound; --audio-out records instead
    audio_.device().choose(soundOutput_.id);
    audio_.init(options.maxFrames == 0 || options.sound, options.audioOut, (float)volume_ / 100.0f);


    if (options.menuPage == "multiplayer") menuPage_ = MenuPage::Multiplayer;
    else if (options.menuPage == "character") menuPage_ = MenuPage::Character;
    else if (options.menuPage.starts_with("options")) { // also options-display, options-sound, options-controls (tabs)
        menuPage_ = MenuPage::Options;
        optionsTab_ = options.menuPage == "options-display"    ? 1
                      : options.menuPage == "options-sound"    ? 2
                      : options.menuPage == "options-controls" ? 3
                                                               : 0;
    }
    else if (options.menuPage == "pause-options") openPauseOptions_ = true;
    else if (options.menuPage == "debug") openDebugPanel_ = true;
    else if (options.menuPage != "pause" && options.menuPage != "singleplayer" && options.menuPage != "new-world" &&
             !options.menuPage.empty())
        logInfo("Unknown page \"{}\" - allowed: singleplayer, new-world, multiplayer, character, "
                "options(-display/-sound/-controls), pause, pause-options, debug", options.menuPage);
    // Time of day: --time/--moon for test runs, otherwise morning at full moon
    applyClockOptions(clock_);
    localClock_ = clock_;
    clockPending_ = options.timeHours >= 0 || options.moonPhase >= 0 || options.clouds >= -1 || options.cirrus >= -1 ||
                    options.wind >= -1 || options.rain >= -1 || options.mist >= -1;
    // play locally, pause menu or debug panel open (with --menu)
    const bool pausePage = options.menuPage.starts_with("pause") || options.menuPage == "debug";

    // Start screen: test runs without --menu play locally right away (as before)
    if (options.hostMenu) openWorlds(WorldsPurpose::Host);
    else if (options.menuPage == "singleplayer") openWorlds(WorldsPurpose::Singleplayer);
    else if (options.menuPage == "new-world") {
        openWorlds(WorldsPurpose::Singleplayer);
        openNewWorld();
    } else if (!options.continueWorld.empty()) { // --continue NAME: a saved world of the project, as its title would
        if (title_) startTitleWorld({options.continueWorld});
        else {
            GameOptions asMatch = options;
            asMatch.match = true;
            const std::filesystem::path dir = hostWorldPath(options.continueWorld);
            startLocal(&dir, options.seed.value_or(kLocalSeed), cliWorldSettings(asMatch));
        }
    } else if (options.host)
        startHosting(hostWorldPath(options.hostWorld.empty() ? kDefaultHostWorld : options.hostWorld),
                     options.seed.value_or(kLocalSeed), cliWorldSettings(options));
    else if (!options.hostWorld.empty() && options.connectAddress.empty()) { // --world without --host: single player
        const std::filesystem::path dir = hostWorldPath(options.hostWorld);
        startLocal(&dir, options.seed.value_or(kLocalSeed), cliWorldSettings(options));
    }
    else if (options.alone || !options.sceneName.empty()) startLocal();
    else if (!options.connectAddress.empty()) startOnline(addressInput_);
    else if (options.viewer) {
        openViewer();
        if (!options.viewer->empty() && !viewer_.select(*options.viewer))
            logInfo("Unknown model \"{}\" - allowed: figure, sprout, banner, enemy, crystal or the name of a race, a "
                    "figure or a plant of the project (--project)", *options.viewer);
        if (options.zoom > 0) viewer_.distanceScale = options.zoom;
        // --view: view angle on the model (0 = from the front, degrees), otherwise the camera circles
        if (options.yawDegrees != 0 || options.pitchDegrees != 0)
            viewer_.setView(kPi + radians(options.yawDegrees), radians(options.pitchDegrees));
        if (options.studio) {
            viewer_.background = ModelViewer::Background::White;
            viewer_.showUi = false;
        }
        if (!options.animation.empty() && !viewer_.setAnimation(options.animation))
            logInfo("Unknown animation \"{}\" - allowed: idle, walk, run, jump, strike, hit, die",
                    options.animation);
    } else if (finishedGame() && !title_) {
        titleProject_ = options.project;
        if (options.joinLobby == 0) startWithoutTitle(); // (else updateOnline joins the friend first)
    } else if (!title_ && options.maxFrames > 0 && (!options.showMenu || pausePage)) startLocal();
    loopClock_ = Clock();
    return true;
}

bool Game::frameUpdate(FrameData& out, bool& draw) {
    draw = false;
    window_.input().wishPads({}); // (the screen of this frame says anew which gamepads count)
    const bool minimized = !embedded_ && window_.isMinimized(); // (the editor does not call while minimized)
    if (minimized && net_.status() == NetClient::Status::Idle) {
        window_.waitForMessages(); // nothing to do
        loopClock_.tick();
        return true;
    }
    if (minimized) sleepMilliseconds(5); // keep running online so the connection stays, but do not draw
    if (!embedded_ && window_.consumeResized()) renderer_.onWindowResized();

    float frameTime = loopClock_.tick();
    // Test image (--screenshot): fixed 1/60 s per frame, so wind, grass and clock always stand the same with the
    // same command and before/after can be compared pixel by pixel. The real time is still measured.
    // Locally the game time (felling, trunks, physics) then also runs in fixed steps; not online (the network needs
    // the real time)
    const bool fixedStep = options_.maxFrames > 0 && !options_.screenshotPath.empty() && !options_.realTime;
    frameSeconds_ = fixedStep ? 1.0f / 60.0f : std::min(frameTime, kMaxFrameTime);
    uiTime_ += frameSeconds_;
    screenMemory_.update(uiTime_);
    ++pictures_;
    const bool paused = singlePlayerPaused();
    const float dt = paused ? 0.0f : frameSeconds_;
    if (!paused) now_ += fixedStep && mode_ == Mode::Local ? dt : frameTime;
    time_ += dt;
    // The processor's copy of the pictures goes a few seconds after the renderer got them: what the screen rune makes
    // textures of in its first pictures (ScreenGraph::pictureFor) still reads it, not the files
    if (releaseSpritesAt_ > 0 && time_ >= releaseSpritesAt_ && !screenSpritesWait_) {
        screenSprites_.releaseAtlas();
        titleSprites_.releaseAtlas();
        releaseSpritesAt_ = 0;
    }
    // CPU time = frame time without the waiting for GPU and display in the last drawFrame
    fps_.addFrame(frameTime, std::max(frameTime - renderer_.lastWaitSeconds() - limiterWait_, 0.0f),
                  renderer_.gpuMilliseconds());
    if (screen_ == Screen::Connecting) loadingPictures_ = 2;
    if (loadingPictures_ > 0) --loadingPictures_, fps_.forgetHistory();
    // (which one it was: what happened in the picture before is what took so long, see SlowPart)
    if (options_.maxFrames > 0 && frames_ > 5 && frameTime > 0.022f) // (16.7 ms of 60 Hz and a third)
        logInfo("Slow frame {}: {:.1f} ms, {:.1f} of them waiting for GPU and display", frames_, frameTime * 1000.0f,
                (renderer_.lastWaitSeconds() + limiterWait_) * 1000.0f);
    if (options_.maxFrames > 0 && frames_ == options_.maxFrames / 2) renderer_.resetGpuSections();
    if (options_.maxFrames > 0 && frames_ >= options_.maxFrames / 2) {
        measuredTime_ += frameTime;
        ++measuredFrames_;
        longestFrame_ = std::max(longestFrame_, (double)frameTime);
        frameTimes_.push_back(frameTime);
        if (renderer_.gpuMilliseconds() >= 0) {
            measuredGpu_ += renderer_.gpuMilliseconds();
            ++gpuFrames_;
        }
    }

    ui_.newFrame();
    lastDrawnLabels_.swap(drawnLabels_);
    // (buttons first: a heading may say the same as the button below it)
    std::ranges::stable_partition(lastDrawnLabels_, [](const Ui::WidgetInfo& w) { return w.value == "button"; });
    drawnLabels_.clear();
    if (options_.maxFrames > 0) // (--ui finds what a screen rune draws by its text)
        for (ScreenGraph* graph : {&titleGraph_, &screenGraph_, &standardMenu_}) graph->setLabels(&drawnLabels_);
    if (!uiSteps_.empty()) runUiScript(frames_);
    overlay_.clear();
    dynamicObjects_.clear();
    toonObjects_.clear();
    modelInstances_.clear();
    liveSurfaces_.clear();
    if (uiScreen_ != screen_) {
        ui_.focus(0);
        uiScreen_ = screen_;
    }

    // (uiScreen_: the picture before this one was already the loading picture)
    if (connectPending_ && screen_ == Screen::Connecting && connectShown_) {
        if (!title_ || titleShowsLand_) renderer_.prepareScene(); // makes everything a world is drawn with
        connectNow(*std::exchange(connectPending_, std::nullopt));
    }
    connectShown_ = screen_ == Screen::Connecting;
    SlowPart part("network"); // (its last part goes on to the end of the frame, with those of "playing" in it)
    updateOnline();
    updateNetwork(now_);
    part.next("joining the own server");
    // Joining the server of this process (a game alone, hosting): its answers come within a millisecond, so they are
    // not waited for one picture each (16 ms with vsync) - the few steps of joining happen within this frame
    // (... not longer than a loading screen has time between two pictures; a test run for a picture counts in frames and
    // may draw a thousand of them a second: it waits longer, or its script would act before the server is ready)
    if (screen_ == Screen::Connecting && host_.isRunning() && !connectPending_) {
        const auto start = std::chrono::steady_clock::now();
        const double longest = fixedStep ? 0.05 : 0.006;
        for (double waited = 0; screen_ == Screen::Connecting && !joining_ && waited < longest;
             waited = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            updateNetwork(now_ + waited);
        }
    }
    part.next("the rest of the frame");
    clock_.advance(dt); // let it run on between two snapshots (online the server sets it)
    sendClockDebug();
    // Shared time (clouds, wind, ambience: everyone sees the same); locally before the first snapshot the own time
    const double serverTime = remotes_.serverSeconds().value_or(time_);
    advanceClouds(clock_, serverTime, worldSeed_, dt); // like the server, until the next snapshot sets it
    const Wind wind = wind_.at(clock_, serverTime);

    // A title with a landscape behind it: after a world without one (or a start that did not come about) load it again
    if (!embedded_ && title_ && titleWorld_ && worldSettings_.empty && screen_ != Screen::Playing &&
        screen_ != Screen::Connecting)
        loadTitleWorld();
    if (title_ && (screen_ == Screen::MainMenu || screen_ == Screen::Connecting))
        updateMenuSpot(); // before the menus: the fade lies below the UI
    Camera camera = menuCamera();
    torchFlames_.clear();
    lights_.clear();
    if (goesOnBehind() && window_.hasFocus()) window_.setMouseCaptured(true);
    window_.setMousePointer(pointerMode()); // a HUD with buttons: the mouse is a pointer while playing
    // Phone: stick and buttons become keys and mouse before the game reads the input
    const bool touchPlaying = screen_ == Screen::Playing && window_.input().isMouseCaptured() &&
                              !character_.isOpen() && !chatOpen_ && !debugPanel_;
    touch_.update(window_.input(), bindings_, (float)viewWidth(), (float)viewHeight(), hudScale(),
                  touchPlaying);
    for (const InputCode code : options_.hold) { // --hold (tests): as if the player kept them down while playing
        Input& input = window_.input();
        if (screen_ != Screen::Playing || !input.isMouseCaptured() || input.isCodeHeld(code)) continue;
        if (input::isPad(code)) input.onPadButton(code, true);
        else if (code == input::kMouseLeft) input.injectMouseButton(true);
        else if (code != input::kMouseRight) input.onKey(code, true);
    }
    bindings_.newFrame();
    padMenuKeys();
    updateBindCapture();
    // The pixel look is the camera's (CameraStyle::pixels): menus and the choice of a figure are smooth
    if (screen_ != Screen::Playing) renderer_.setPixelSize(1);
    switch (screen_) {
    case Screen::MainMenu:
        drawMainMenu();
        if (title_) overlay_.markPicture(); // (the title is the picture)
        break;
    case Screen::Worlds:
        drawWorldsMenu();
        break;
    case Screen::NewWorld:
        drawNewWorldMenu();
        break;
    case Screen::Connecting:
        drawConnecting();
        break;
    case Screen::Viewer: {
        drawViewer();
        // Dragging that begins in a control panel does not rotate the camera
        const Input& input = window_.input();
        auto over = [&](const MenuArea& r) {
            return input.mouseX() >= r.x && input.mouseX() < r.x + r.w && input.mouseY() >= r.y &&
                   input.mouseY() < r.y + r.h;
        };
        viewer_.update(dt, input, viewer_.showUi && (over(viewerPanel()) || over(viewerViewPanel())));
        // Model centered between the two control panels
        const float W = (float)std::max(1, viewWidth());
        const MenuArea left = viewerViewPanel();
        const float gapCenter = (left.x + left.w + viewerPanel().x) * 0.5f;
        camera = viewer_.camera(W / (float)std::max(1, viewHeight()), gapCenter / W);
        viewer_.appendMeshes(dynamicObjects_, toonObjects_);
        break;
    }
    case Screen::Playing: {
        SlowPart part("playing");
        updatePlaying(dt, now_);
        part.next("playing: waiting for the ground");
        if (screenSpritesWait_) awaitGround();
        part.next("playing: images");
        // (the images of the match go to the GPU meanwhile, a part with every picture)
        const bool spritesStaged = screenSpritesWait_ && (spritesInRenderer_ == screenSprites_.key()
            || renderer_.stageScreenSprites(screenSprites_.atlas(), screenSprites_.height()));
        if (screenSpritesWait_ && spritesStaged && !awaitsMatch()) {
            screenSpritesWait_ = false;
            uploadSprites(screenSprites_);
        }
        part.next("playing: the picture");
        Camera firstPerson = viewCamera();
        if (!character_.isOpen()) applyShake(firstPerson); // the axe in front of the camera shakes along too
        const float eyeHeight = raceDef(player_.race()).eyeHeight;
        camera = character_.camera(firstPerson, firstPerson.position - Vec3{0, eyeHeight, 0},
                                   firstPerson.yaw, eyeHeight / kPlayerEyeHeight, *world_,
                                   (float)viewWidth() / (float)std::max(1, viewHeight()));
        // The camera of the player (rune of the kind Camera; the logic may switch it during the match)
        renderer_.setPixelSize(choosing_ || character_.isOpen() || flatMap() ? 1 : (int)std::lround(ownCamera().pixels));
        if (const CameraStyle& view = ownCamera(); choosing_) {
            camera = choiceCamera();
        } else if (view.view == CameraView::Side) {
            camera = sideCamera(firstPerson, view, dt);
        } else {
            if (view.view == CameraView::ThirdPerson && !character_.isOpen()) camera = thirdPersonCamera(firstPerson, view);
            if (view.fov > 0 && !character_.isOpen()) camera.fovYDegrees = view.fov;
        }
        // The graph of the camera rune: gets this camera and the figure and may set its own (shake, rails, ...)
        if (const uint8_t own = player_.state().camera; !choosing_ && !character_.isOpen() && cameraGraphs_.hasGraph(own)) {
            const PlayerState& s = player_.state();
            const Vec3 ahead = forwardFromYawPitch(s.yaw, 0), right{std::cos(s.yaw), 0, std::sin(s.yaw)};
            const CameraGraphs::Frame frame{
                .view = camera,
                .feet = firstPerson.position - Vec3{0, eyeHeight, 0},
                .eyes = firstPerson.position,
                .yaw = firstPerson.yaw,
                .pitch = firstPerson.pitch,
                .velocity = ahead * s.velForward + right * s.velRight + Vec3{0, s.velY, 0},
                .speed = s.horizontalSpeed(),
                .onGround = s.onGround,
                .health = ownHealth_,
                .maxHealth = ownMaxHealth(),
                .seconds = dt,
                .time = time_,
                .actions = ownCharacter().actions,
                .actionsHeld = ownActionsHeld(),
                .powers = s.powers,
            };
            cameraGraphs_.run(own, frame, camera);
        }
        if (options_.freeCamera) { // test view from any spot, rotating on request
            options_.freeCamera->yaw += options_.cameraTurn * dt;
            camera = *options_.freeCamera;
        }
        cameraAway_ = length(camera.position - firstPerson.position) > 0.6f && !character_.isOpen();
        // A game in 2D (camera view "Only the screen") has no picture of the world: nothing of it is built
        if (!screenView()) appendPlayingScene(camera, firstPerson, eyeHeight, serverTime, wind);
        // A Screen camera composes the map itself, including where the ground sits among its other layers.
        if (flatMap() && ownCamera().view != CameraView::Screen) drawFlatMap(dt);
        // (awaited also while its images still go up: until then the renderer holds those of the title)
        if (screenSpritesWait_ || awaitsMatch()) {
            // The screen rune runs unseen: what the first picture needs (the body of the ground, images, models) is
            // made now, while the loading screen moves
            if (screenGraph_.hasValues() && groundReady()) {
                hudUnseen_ = true;
                drawHud(camera);
                hudUnseen_ = false;
                screenRan_ = true;
                overlay_.clear();
            }
            drawLoadingScreen();
            break;
        }
        drawHud(camera);
        if (character_.isOpen()) drawCharacterScreen();
        else if (debugPanel_) drawDebugPanel();
        else if (pauseMenuVisible()) drawPauseMenu(); // can end the session
        if (screen_ == Screen::Playing && (!finishedGame() || options_.performance)) drawPerformance();
        break;
    }
    }

    updateReport();
    updateProjectPicture();
    if (minimized) return true;
    if (!options_.screenshotPath.empty() && options_.screenshotFrom > 0 && frames_ + 1 >= options_.screenshotFrom &&
        frames_ + 1 <= options_.maxFrames && (frames_ + 1 - options_.screenshotFrom) % std::max(options_.screenshotEvery, 1) == 0) { // (a sequence: one file per frame, the number before the extension)
        const std::string& path = options_.screenshotPath;
        const size_t dot = path.rfind('.'), slash = path.find_last_of("/\\");
        const size_t at = dot == std::string::npos || (slash != std::string::npos && dot < slash) ? path.size() : dot;
        renderer_.requestScreenshot(path.substr(0, at) + std::format("_{:04}", frames_ + 1) + path.substr(at));
    } else if (!options_.screenshotPath.empty() && frames_ + 1 == options_.maxFrames) {
        renderer_.requestScreenshot(options_.screenshotPath);
    }
    const bool playing = screen_ == Screen::Playing;
    // Sound: UI clicks, then listener and ambience (listener = camera, also in the menu)
    for (int i = ui_.takeClicks(); i > 0; --i) audio_.uiClick();
    if (ui_.takeHovers() > 0) audio_.uiHover();
    updatePointer();
    if (!embedded_) window_.setCursor(pointsAtControl() ? CursorShape::Hand : CursorShape::Arrow); // (else the editor does)
    const bool titleMusic = title_ && (screen_ == Screen::MainMenu ||
                                       (screen_ == Screen::Connecting && titleGraph_.hasLoading()));
    const auto music = playing ? screenGraph_.music() : titleMusic ? titleGraph_.music() : ScreenGraph::AudioCue{};
    audio_.music(music.sound, music.loudness * (float)musicVolume_ / 100.0f, titleMusic, music.speed, frameSeconds_);
    audio_.beginLoops();
    if (playing || titleMusic)
        for (const auto& loop : (playing ? screenGraph_ : titleGraph_).loops()) audio_.loop(loop.sound, loop.loudness, titleMusic, loop.speed);
    audio_.endLoops(frameSeconds_);
    const auto speech = playing ? screenGraph_.speech() : titleMusic ? titleGraph_.speech() : ScreenGraph::AudioCue{};
    audio_.speech(speech.sound, speech.loudness, titleMusic, speech.speed, frameSeconds_);
    // (a world without a landscape has no ambience: no wind, no birds - and none of their sounds is made)
    audio_.update(frameSeconds_, camera, worldSettings_.empty ? nullptr : world_.get(), wind, clock_.sunHours(),
                  rainAmount(clock_, serverTime, worldSeed_));

    const bool grass = options_.grass && screen_ != Screen::Viewer; // (a studio has no ground)
    if (world_ && grass && grassField_.update(camera.position)) renderer_.uploadGrass(grassField_.data());
    Environment environment = environmentAt(clock_);
    const float rain = rainAmount(clock_, serverTime, worldSeed_);
    const float cover = scene_ && scene_->atmosphere ? scene_->atmosphere->cover
                                                   : cloudsUnderRain(cloudCover(clock_, serverTime, worldSeed_), rain);
    applyClouds(environment, cover, wind);
    applyRainAndMist(environment, rain, mistAmount(clock_));
    environment.cirrus = cirrusAmount(clock_, serverTime, worldSeed_) * (1.0f - std::min(rain * 2.0f, 1.0f));
    if (scene_ && scene_->atmosphere) applyAtmosphere(environment, *scene_->atmosphere, serverTime);
    draw = true;
    out = FrameData{
        .camera = camera,
        .environment = environment,
        .time = time_,
        .dynamicObjects = &dynamicObjects_,
        .dynamicShadowIndices = playing ? shadowIndices_ : SIZE_MAX,
        .toonObjects = toonObjects_.indices.empty() ? nullptr : &toonObjects_,
        .models = modelInstances_,
        .surfaces = liveSurfaces_.empty() ? nullptr : &liveSurfaces_,
        .studioBackground = screen_ == Screen::Viewer ? std::optional(viewer_.studioBackground()) : std::nullopt,
        .studioOnly = screen_ == Screen::Viewer ? viewer_.shownTrees() : std::span<const uint32_t>(),
        // A game in 2D: only the HUD. While connecting too: the world in the renderer is the one played or shown
        // before (the title's, the scene of the editor) and no picture of the world that comes. The engine's own menu
        // has no world at all
        // ... and always in a world without a landscape: the renderer holds no ground for it (finishWorldLoad)
        .screenOnly = screen_ == Screen::Connecting || (screen_ == Screen::Playing && worldSettings_.empty) ||
                      (screen_ == Screen::MainMenu && bareTitle()) || launcherShown() ||
                      (screenView() && !choosing_ && !character_.isOpen()),
        .treeMotions = playing ? std::span<const TreeMotion>(treeFx_.motions()) : std::span<const TreeMotion>(),
        .decals = playing ? bulletHoles_.marks() : std::span<const ParticleInstance>(),
        .particles = playing ? std::span<const ParticleInstance>(particles_) : std::span<const ParticleInstance>(),
        .fogVolumes = playing ? std::span<const FogVolumeInstance>(fogVolumes_) : std::span<const FogVolumeInstance>(),
        .lights = playing ? std::span<const PointLight>(lights_) : std::span<const PointLight>(),
        .grassBenders = playing ? grassTrail_.benders() : std::span<const GrassBender>(),
        .overlay = &overlay_,
    };

    if (options_.maxFrames > 0 && ++frames_ >= options_.maxFrames) {
        if (!options_.uiScript.empty()) logUiWidgets();
        logUntranslatedTexts();
        return false;
    }
    return true;
}

// What the world of a match shows in this frame (figures, enemies, structures, gathering spots, effects, ambience,
// torches, the objects of the map): built anew every frame into dynamicObjects_, modelInstances_, particles_, lights_
void Game::appendPlayingScene(const Camera& camera, const Camera& firstPerson, float eyeHeight,
                              double serverTime, const Wind& wind) {
    // Grass gives way to all figures: the own one and all others (players, NPCs) – the same for everyone
    walkers_.clear();
    walkers_.push_back({0xFFFFFFFFu, firstPerson.position - Vec3{0, eyeHeight, 0}});
    for (const RemotePlayers::Shown& p : remotes_.shown()) walkers_.push_back({p.id, p.feet});
    for (const MatchView::Shown& m : match_.shown()) walkers_.push_back({0x10000u + m.id, m.feet});
    grassTrail_.update(walkers_, time_, camera.position, world_->terrain());
    if (worldSettings_.factions) appendMesh(dynamicObjects_, camps_); // (the camps of the factions, where a project has them)
    match_.appendMeshes(dynamicObjects_, *world_, worldSeed_, time_, remotes_.roster(), monsterDefs_,
                          modelInstances_, camera.position, structureDefs_);
    if (buildMode_ && !buildKinds().empty()) { // preview of the structure (green: works, red: does not)
        const StructureView spot = buildCandidate();
        appendStructure(dynamicObjects_, modelInstances_, structureDef(structureDefs_, spot.kind), spot,
                        &world_->terrain(), {.time = time_, .ghost = true, .ok = buildProblem(spot).empty()});
    }
    // Gathering spots nearby (GatherDef::seenFrom: small ones up to 60 m, rocks up to 140 m); taken ones are missing
    for (size_t i = 0; i < resources_.size(); ++i) {
        const ResourceNode& n = resources_[i];
        const float range = (n.kind < gatherDefs_.size() ? gatherDefs_[n.kind] : GatherDef{.look = n.look}).seenFrom();
        const Vec3 d = n.pos - camera.position;
        if (d.x * d.x + d.z * d.z > range * range || !resourceField_.available((int)i, now_)) continue;
        if (n.kind < gatherDefs_.size() && gatherDefs_[n.kind].modelIndex >= 0) {
            // Its own model file, in the size of the spot – smaller the more has been mined, like the built-in rock
            const float left = 1.0f - 0.45f * (float)resourceField_.hits((int)i) / (float)std::max<int>(n.hits, 1);
            modelInstances_.push_back({.model = (ModelId)gatherDefs_[n.kind].modelIndex, .position = n.pos, .yaw = n.yaw,
                                       .scale = n.size * left});
            continue;
        }
        appendResourceNode(dynamicObjects_, n, (int)i, resourceField_.hits((int)i));
    }
    // The choice of a vehicle stands on the grid among the others: they leave the stage while it is open
    const Vec3 stage = choosing_ && choosingVehicle() ? choiceStage() : Vec3{};
    muzzles_.clear();
    remotes_.appendMeshes(dynamicObjects_, &torchFlames_, &toonObjects_, [&](const RemotePlayers::Shown& p) {
        return choosing_ && choosingVehicle() && std::hypot(p.feet.x - stage.x, p.feet.z - stage.z) < kChoiceStage;
    }, &modelInstances_, &muzzles_, &playerRigs_);
    treeFx_.appendChips(dynamicObjects_);
    treeFx_.appendBillets(dynamicObjects_, felling_, now_, camera.position,
                          [&](int tree, int index) { return actions_.pendingBillet(tree, index); });
    combatFx_.appendBlood(dynamicObjects_);
    if (showCollision_) {
        std::vector<CollisionFigure> figures; // not the own one: the camera sits inside it
        for (const RemotePlayers::Shown& p : remotes_.shown()) // (vehicles: their outline, from the obstacles)
            if (!playStyles_.character(p.character).driveRules()) figures.push_back({p.feet, kPlayerRadius});
        for (const MatchView::Shown& m : match_.shown())
            if (m.alive()) figures.push_back({m.feet, monsterDefOf(m.kind).radius});
        appendCollisionDebug(dynamicObjects_, *world_, camera.position, player_.obstacles(), figures);
    }
    // Ambience from the server time (everyone sees the same)
    if (showAmbience_) { // rain stops at the roofs the own figure collides with
        const MoveObstacles shelter = player_.obstacles();
        ambience_.build(camera.position, clock_, serverTime, wind_, treeFx_.motions(),
                        rainAmount(clock_, serverTime, worldSeed_), &shelter, particles_);
    } else particles_.clear();
    combatFx_.appendParticles(particles_); // impact: flash and sparks
    vehicleFx_.appendParticles(particles_); // vehicles: tire smoke, dust, sparks of a boost
    if (choosing_) appendChoiceModels(); // figure choice: all five instead of the own one
    else appendOwnModel(firstPerson); // last: the axe in front of the camera casts no shadow
    // Torches: flames (particles) and light, from the server time – the same for everyone
    addTestTorches();
    for (const TorchFlame& torch : torchFlames_) {
        if (torch.beam.x == 0 && torch.beam.y == 0 && torch.beam.z == 0)
            addTorchFire(torch, serverTime, wind.direction * wind.strength, particles_, lights_);
        else addLampLight(torch, lampReach(torch.position, torch.beam), lights_);
    }
    // Projectiles of the logic: a ball of fire that lights its surroundings (flame leaning against the flight), or a
    // bullet (a small model, no light)
    combatFx_.appendLights(lights_); // muzzle flashes
    for (const Tracer& t : tracers_) {
        if (t.traveled >= t.length) continue; // at maximum range, still waiting for its end note
        // From the muzzle onto the real way: the two meet where it ends
        const Vec3 at = t.origin + t.direction * t.traveled + (t.from - t.origin) * std::max(0.0f, 1.0f - t.traveled / t.length);
        appendBullet(dynamicObjects_, at, t.direction * t.speed, std::min(3.0f, t.traveled));
    }
    for (const ProjectilesMsg::Projectile& p : projectiles_)
        if (p.look != ProjectileLook::Bullet) addTorchFire({p.position, (float)(p.id % 16) / 16.0f}, serverTime, p.velocity * -0.06f, particles_, lights_);
    fogVolumes_.clear();
    if (scene_) // scene: models, torches (the static things lie fixed in GPU memory)
    {
        appendSceneDynamic(*scene_, world_->terrain(), renderer_, serverTime, wind.direction * wind.strength,
                           dynamicObjects_, modelInstances_, lights_, particles_, sceneMatch_, nullptr,
                           projectModelFiles_);
        appendSceneFogs(*scene_, world_->terrain(), fogVolumes_);
        // Loose objects where the physics has them (built anew per frame: a few dozen small meshes)
        for (size_t i = 0; i < props_.size(); ++i) {
            const PropPose pose = props_.pose(i);
            appendLooseProp(dynamicObjects_, props_.kind(i), pose.position + propShift_[i],
                            normalize(propTurn_[i] * pose.rotation));
        }
        // Live objects: their parts where they are right now (a few boxes per object, built anew per frame)
        // (those covered with a material of the project: the surfaces of this frame)
        SurfaceBatch covered{.materials = materials_.looks};
        for (const LiveObject& object : live_.objects())
            appendSceneLive(*scene_, world_->terrain(), renderer_, object.members, dynamicObjects_, &covered);
        if (!covered.shapes.empty()) buildSurfaces(*scene_, world_->terrain(), covered, liveSurfaces_);
        // Placed enemies and structures: in the match they come from the server, otherwise they just stand there
        if (!sceneMatch_) {
            appendSceneEnemies(*scene_, world_->terrain(), {}, time_, camera.position, dynamicObjects_,
                               modelInstances_);
            appendSceneStructures(*scene_, world_->terrain(), {}, time_, dynamicObjects_, modelInstances_);
        } else // pickups: what currently lies there (the server keeps track)
            for (size_t i = 0; i < scenePickups_.size(); ++i)
                if (!(match_.state().pickupsTaken >> i & 1u))
                    appendPickup(dynamicObjects_, scenePickups_[i].position, scenePickups_[i].kind, time_);
    }
}

int Game::end() {
    if (isHeadless() && screen_ == Screen::Playing) {
        auto describe = [](const EquipmentIds& equipment) {
            std::string worn;
            for (ItemId id : equipment)
                if (const ItemDef* def = findItem(id)) worn += std::format("{}{}", worn.empty() ? "" : ", ", def->name);
            return worn.empty() ? std::string("nothing") : worn;
        };
        logInfo("Equipment: {}", describe(inventory_.view().equipment()));
        // Ambience in the last frame, per kind (in the order of ParticleKind) – for checking without a picture
        int kinds[9] = {};
        for (const ParticleInstance& p : particles_) ++kinds[std::clamp((int)p.kind, 0, 8)];
        logInfo("Ambience: fog {}, leaves {} (+{} on the ground), birds {}, fireflies {}, midges {}, butterflies {}, "
                "beetles {}, flames {}", kinds[0], kinds[1], kinds[2], kinds[3], kinds[4], kinds[5], kinds[6], kinds[7],
                kinds[8]);
        logInfo("Bullet holes: {}", bulletHoles_.marks().size());
        logInfo("Point lights: {}", lights_.size());
        logInfo("Health {} of {}, stamina {:.1f}, revivals {}, faction {}", ownHealth_, ownMaxHealth(),
                player_.state().stamina / 10.0f, ownLives_, factionDef(ownFaction()).name);
        std::vector<LogCollider> logs;
        felling_.logs(*world_, now_, logs);
        appendRockColliders(resources_, resourceField_, now_, logs);
        float nearest = 1e9f;
        for (const RemotePlayers::Shown& p : remotes_.shown())
            if (p.health > 0) nearest = std::min(nearest, length(Vec3{p.feet.x - player_.state().feet.x, 0,
                                                                       p.feet.z - player_.state().feet.z}));
        logInfo("Lying trunks: {}, position ({:.2f}, {:.2f}, {:.2f}), nearest figure {}", logs.size(),
                player_.state().feet.x, player_.state().feet.y, player_.state().feet.z,
                nearest < 1e8f ? std::format("{:.2f} m", nearest) : std::string("-"));
        for (const PlayerInfo& p : remotes_.roster())
            if (p.npc)
                for (const RemotePlayers::Shown& shown : remotes_.shown())
                    if (shown.id == p.id)
                        logInfo("NPC {}: health {} of {}, {:.0f} m away{}", p.name, shown.health, shown.maxHealth,
                                length(shown.feet - player_.state().feet), npcsPaused_ ? " (stopped)" : "");
        if (sideView())
            logInfo("Side view: figure at x {:.1f}, height {:.1f}, {}, powers {}, picked up (bits) {}",
                    player_.state().feet.x, player_.state().feet.y, player_.state().onGround ? "standing" : "in the air",
                    player_.state().powers, match_.state().pickupsTaken);
        if (match_.active()) { // A match: state of the match and where the enemies are
            const MatchState& d = match_.state();
            std::string pouch; // the resources of the project the player has
            for (ItemId id : items().pouch)
                if (const ItemDef* item = findItem(id))
                    pouch += std::format("{}{} {}", pouch.empty() ? "" : ", ", item->name, countItem(inventory_.view(), id));
            logInfo("Match: phase kind {}, {} enemies left; resources: {}; {} items, {} recipes, {} gathering spots",
                    matchPhaseName(d.phase), d.enemiesLeft, pouch.empty() ? "none" : pouch, items().items.size(),
                    recipes_.size(), resources_.size());
            // Every structure (of those in the grid – walls, floors – only the first ones and how many there are)
            int inGrid = 0;
            for (const StructureView& s : match_.structures()) {
                if (s.grid && ++inGrid > 12) continue;
                logInfo("Structure {} ({}): {} of {} health at ({:.1f}, {:.1f}, {:.1f}){}", s.id,
                        structureDef(structureDefs_, s.kind).name, s.health, s.maxHealth, s.position.x, s.position.y,
                        s.position.z, s.owner == ownId() ? ", own" : "");
            }
            if (inGrid > 0) logInfo("Structures in the grid: {}", inGrid);
            if (const StructureView* own = match_.spawnOf(ownId(), structureDefs_))
                logInfo("Own start: {} at ({:.1f}, {:.1f}), {:.1f} m away, {}", structureDef(structureDefs_, own->kind).name,
                        own->position.x, own->position.z,
                        std::hypot(own->position.x - player_.state().feet.x, own->position.z - player_.state().feet.z),
                        player_.state().lying ? "lying in it" : "not lying in it");
            for (const MatchView::Shown& m : match_.shown())
                logInfo("  {} {}: health {} of {} at ({:.1f}, {:.1f}), {:.1f} m away", monsterDefOf(m.kind).name, m.id,
                        m.health, m.maxHealth, m.feet.x, m.feet.z, length(m.feet - player_.state().feet));
        }
        // Plants: what was felled, and what the bag holds of the items they give
        std::string given;
        for (size_t i = 0; i < world_->plants().plants.size(); ++i) {
            const PlantDef& plant = world_->plants().plants[i];
            const auto first = std::ranges::find(world_->plants().plants, plant.itemId, &PlantDef::itemId);
            if (plant.itemId && first - world_->plants().plants.begin() == (ptrdiff_t)i)
                given += std::format(", {} in the bag: {}", plant.item, countItem(inventory_.view(), (ItemId)plant.itemId));
        }
        logInfo("Plants felled: {}{}, currently falling: {}", treesFelled_, given, treeFx_.fallingCount());
        // Lying trunks (physics): lower end, how far from the stump, tilt of the long axis
        std::vector<uint16_t> lying;
        felling_.lyingLogs(now_, lying);
        for (uint16_t tree : lying) {
            LogPose pose;
            const Tree& t = world_->trees()[tree];
            if (!felling_.logPose(tree, pose)) {
                logInfo("  Trunk {}: lying (no pose from the physics yet)", tree);
                continue;
            }
            const Vec3 axis = rotate(pose.turn, {0, 1, 0});
            logInfo("  Trunk {}: lower end at ({:.2f}, {:.2f}, {:.2f}), {:.1f} m from the stump, axis {:.0f} degrees "
                    "above horizontal", tree, pose.base.x, pose.base.y, pose.base.z,
                    std::hypot(pose.base.x - t.x, pose.base.z - t.z), std::asin(std::clamp(axis.y, -1.0f, 1.0f)) * 180.0f / kPi);
        }
        // Pieces of trunks (physics): where they lie, 8/9 = from the crown
        std::vector<Felling::BilletPile> piles;
        felling_.piles(piles);
        for (const Felling::BilletPile& p : piles)
            for (int i = 0; i < kMaxBillets; ++i) {
                if (!(p.mask & (1u << i))) continue;
                LogPose pose;
                const bool known = felling_.billetPose(p.tree, i, pose);
                const float ground = known ? world_->terrain().heightAt(pose.base.x, pose.base.z) : 0.0f;
                logInfo("  Piece {}/{}: {}", p.tree, i,
                        known ? std::format("at ({:.2f}, {:.2f}, {:.2f}), {:.2f} m above the ground", pose.base.x,
                                            pose.base.y, pose.base.z, pose.base.y - ground)
                              : std::string("no pose yet"));
            }
        for (const PlayerInfo& p : remotes_.roster())
            if (p.id != net_.playerId())
                logInfo("  {} ({}) wears: {}", p.name, raceDef(p.race).name, describe(p.equipment));
    }
    if (const LogicVm::Stats graph = cameraGraphs_.stats(); isHeadless() && graph.events > 0)
        logInfo("Camera graph: {} runs, {:.1f} instructions and {:.2f} microseconds per run{}", graph.events,
                (double)graph.instructions / (double)graph.events, graph.seconds * 1e6 / (double)graph.events,
                graph.aborted ? " - ABORTED runs (endless loop?)" : "");
    auto runeCost = [&](const char* what, const LogicVm::Stats& graph) {
        if (isHeadless() && graph.events > 0)
            logInfo("{}: {} runs, {:.1f} instructions and {:.2f} microseconds per run{}", what, graph.events,
                    (double)graph.instructions / (double)graph.events, graph.seconds * 1e6 / (double)graph.events,
                    graph.aborted ? " - ABORTED runs (endless loop?)" : "");
    };
    runeCost("Character graph", characterGraphs_.stats());
    runeCost("Screen graph", screenGraph_.stats());
    if (isHeadless() && screenGraph_.active()) logInfo("Screen graph: {} texts, bars and boxes in the last frame", screenGraph_.drawn());
    if (isHeadless() && !live_.empty())
        for (const LiveObject& object : live_.objects())
            logInfo("Object \"{}\": offset ({:.2f}, {:.2f}, {:.2f}), turn {:.0f}{}{}", object.name, object.offset.x, object.offset.y,
                    object.offset.z, object.turn, object.hidden ? ", hidden" : "", object.model ? ", model " + scene_->entities[object.at].model : "");
    if (mode_ == Mode::Online) {
        if (isHeadless())
            logInfo("Largest prediction correction: {:.4f} m, inventory mispredictions {}, open {}, ping {} ms",
                    player_.maxCorrection(), inventory_.mispredictions(), actions_.pending().size(),
                    net_.pingMs());
        net_.disconnect();
    }
    saveLocal();
    localStore_.reset();
    host_.stop();
    if (const std::string m = window_.monitorName(); !m.empty() && !embedded_) monitor_ = m; // open there next time
    saveSettings();
    if (!embedded_) window_.hide(); // (what follows takes a moment)
    audio_.shutdown();

    int validationErrors = renderer_.validationErrorCount();
    if (isHeadless()) {
        logInfo("Real trees in the last image: {}", renderer_.treeReport());
        logInfo("GPU per section (ms, second half): {}", renderer_.gpuSectionReport());
    }
    if (!embedded_) { // (the editor keeps its window and renderer)
        renderer_.destroy();
        window_.destroy();
    }

    if (isHeadless() && !frameTimes_.empty()) {
        // How evenly the pictures come: a mean of 60 a second can hide that every third one takes twice as long
        std::sort(frameTimes_.begin(), frameTimes_.end());
        const auto share = [&](double part) { return frameTimes_[size_t(part * double(frameTimes_.size() - 1))]; };
        const auto late = frameTimes_.end() - std::upper_bound(frameTimes_.begin(), frameTimes_.end(), share(0.5) * 1.25f);
        logInfo("Evenness: half of the frames within {:.2f} ms, 99 % within {:.2f} ms, {} of {} a quarter longer than that half",
                share(0.5) * 1000.0f, share(0.99) * 1000.0f, late, frameTimes_.size());
    }
    if (isHeadless())
        logInfo("{} frames, {} validation errors, {:.2f} ms per frame (second half, longest {:.1f} ms), GPU {:.2f} ms",
                frames_, validationErrors, measuredFrames_ ? measuredTime_ * 1000.0 / measuredFrames_ : 0.0,
                longestFrame_ * 1000.0, gpuFrames_ ? measuredGpu_ / gpuFrames_ : -1.0);
    return validationErrors > 0 ? 2 : 0;
}

// ---------------------------------------------------------------------------
// Sessions
// ---------------------------------------------------------------------------
namespace {
// The pictures the processor composes the painted ground of
std::vector<std::string> groundImageNames(const PixelGround& ground) {
    std::vector<std::string> names{ground.brush().image};
    for (const auto& material : ground.materials) names.insert(names.end(), {material.fill, material.top});
    return names;
}
} // namespace

// The images of a screen rune, unless the renderer has exactly these (the match often draws those of the title)
void Game::uploadSprites(const ScreenSprites& sprites) {
    // (the editor uploads its own in between)
    if (embedded_ || sprites.key() == 0 || sprites.key() != spritesInRenderer_) {
        renderer_.uploadScreenSprites(sprites.atlas(), sprites.height());
        spritesInRenderer_ = embedded_ ? 0 : sprites.key();
    }
    releaseSpritesAt_ = time_ + kKeepSpritesSeconds; // (hundreds of megabytes: frameUpdate lets go of them)
}

// The title screen of a project: its screen rune as a match would get it, read here because no server is asked yet.
void Game::loadTitle(const std::string& name) {
    std::string note;
    const Project project = Project::ofWorld(name, options_.settings, note); // (its landscape as a new world has it)
    const Rune* rune = project.findRune(project.screenRune);
    if (!rune) return;
    const ScreenStyle style = project.screenStyle(*rune);
    // Its images: a match gets them with the content of the server, the title those of the project (its folder
    // "images", or the ones a built-in example brings)
    ContentPack images;
    images.templates = project.matchTemplatesText(); // (the looks they name are images too: the same ones as in the match)
    std::string mapError;
    std::optional<Scene> flat = project.map.empty() ? std::nullopt : loadSceneNamed(project.map, mapError, project.name);
    if (flat && !flat->flat) flat.reset();
    std::vector<std::string> names = screenImageNames(style);
    if (flat) // (a map in 2D behind the title: all pictures of the project, its level is drawn of them)
        for (std::string& name : projectImageNames(project))
            if (std::ranges::find(names, name) == names.end()) names.push_back(std::move(name));
    for (const std::string& file : names) {
        std::vector<uint8_t> bytes = projectImage(project, file);
        if (!bytes.empty()) images.files.push_back({file, std::move(bytes)});
    }
    titleSprites_.build(images, flat.has_value(), {}, renderer_.imageLimit()); // (with the built-in looks of a map in 2D)
    titleSprites_.reloadFrom([project](const std::string& file) { return projectImage(project, file); });
    if (flat) titleSprites_.keep(groundImageNames(flat->ground));
    // Its items too: the screen rune may name them (an icon, what is in the hand) - a match replaces them with those
    // the server sends
    items_ = Project::itemCatalogOf(project.templates);
    useItems(items_);
    titleGraph_.load(style, &titleSprites_);
    title_ = titleGraph_.hasTitle();
    if (!title_) titleSprites_.releaseAtlas();
    if (title_) {
        uploadSprites(titleSprites_);
        // A title runs before any server sends its content. Only read WAVs named by nodes of music and loops.
        for (const std::string& file : projectSoundNames(project)) {
            const std::string stem = file.substr(0, file.size() - 4);
            if (std::ranges::any_of(style.graph.nodes, [&](const LogicNode& node) {
                    return (node.type == "screen.music" || node.type == "screen.loop" || node.type == "screen.speech") && !node.values.empty() && node.values[0].text == stem;
                }) || std::ranges::find(style.scriptTexts, stem) != style.scriptTexts.end())
                audio_.addTitleSound(file, projectFile(project, file));
        }
    }
    titleProject_ = project.name;
    titleStyles_ = project.playStyles(flat ? flat->character : std::string(), flat ? flat->camera : std::string());
    if (!options_.onlinePlugin.empty()) online_.start(options_.onlinePlugin, options_.onlineApp);
    else if (!embedded_ && options_.maxFrames == 0) online_.start(project.onlinePlugin, project.onlineApp);
    titleRaces_ = Project::raceCatalogOf(project.templates);
    titleWorld_ = project.hasWorld();
    plants_ = Project::plantCatalogOf(project.templates);
    titleMap_.reset();
    titleFlat_.reset();
    titleFlatWorld_.reset();
    if (title_ && flat) { // (no world behind it: its level is drawn of pictures, the heights of its own small world)
        titleWorld_ = false;
        titleFlatWorld_ = flat->makeWorld();
        titlePickups_ = flat->pickups(titleFlatWorld_->terrain());
        titleEnemies_.clear();
        const std::vector<MonsterDef> defs = project.monsterDefs(); // (by the index of the template, as the server does)
        for (const PlacedEnemy& e : flat->enemies(titleFlatWorld_->terrain())) {
            const size_t kind = (size_t)std::max(0, project.templateIndex(e.templateName));
            const MonsterDef& def = defs.empty() ? MonsterDef{} : defs[std::min(kind, defs.size() - 1)];
            titleEnemies_.push_back({.feet = e.position, .def = def, .facing = std::sin(e.yaw) >= 0 ? 1.0f : -1.0f});
            titleEnemies_.back().motion.phase = (float)(titleEnemies_.size() % 16) * 0.37f; // (not all in step)
        }
        const PlayStyles styles = project.playStyles(flat->character, flat->camera);
        titleFlatPixels_ = styles.camera(0).pixels;
        titleFlatCamera_ = {};
        if (!titleFlatWorld_->places().spawns.empty()) { // (the first start point, a little above it)
            const MapPlaces::Spawn& at = titleFlatWorld_->places().spawns.front();
            titleFlatCamera_.x = at.x + 3.0f;
            titleFlatCamera_.y = at.y + 2.5f + styles.camera(0).height;
        }
        titleFlat_ = std::move(flat);
    } else if (title_ && !project.map.empty()) { // (read here: the map's text is small, the world is made with the
        std::string error;                       // background)
        if (std::optional<Scene> map = loadSceneNamed(project.map, error, project.name); map && !map->flat) {
            project.takeStandIns(*map);
            titleMap_ = std::move(map);
        }
    }
    titleSide_.reset();
    if (titleMap_) {
        const PlayStyles& styles = titleStyles_ = project.playStyles(titleMap_->character, titleMap_->camera);
        if (const SideRules* side = styles.character(0).sideRules()) {
            const CameraStyle& view = styles.camera(0);
            titleSide_ = TitleSide{side->laneZ};
            if (view.view == CameraView::Side)
                titleSide_ = TitleSide{side->laneZ, view.distance, view.height, view.fov > 0 ? view.fov : 30.0f};
        }
    }
    // Without a map its landscape stands behind the title
    titleWorldSettings_ = project.worldSettings({.match = options_.settings}, titleMap_ ? &*titleMap_ : nullptr);
    useLandscape(project.templates, project.groundLandscape(titleMap_ ? &*titleMap_ : nullptr), project.name);
    titleWorldSettings_.areaMeters = 0;
    titleWorldSettings_.factions = false; // (nobody plays: no border, no camps)
    titleSettings_ = project.settings;
    titleOptions_.clear();
    for (const ProjectSetting& setting : titleSettings_) titleOptions_.push_back(setting.standard);
    if (title_) logInfo("Title screen of the project \"{}\"{}", project.name, titleWorld_ ? "" : " (no world behind it)");
    // What a world is drawn with is made now, not in the first picture of a match behind a moving loading screen.
    // A game in 2D never shows one: its passes, clouds, leaves and grass would only cost time and memory
    titleShowsLand_ = project.showsLand();
    if (title_ && titleShowsLand_) renderer_.prepareScene();
    if (!title_) titleGraph_.clear();
}

// "Start a world" of the title screen: a match of the project in the world of that name, as --world NAME --match
// --project X on the command line does it (alone, or hosted so others can join)
void Game::startTitleWorld(const ScreenGraph::Start& start) {
    GameOptions asMatch = options_;
    asMatch.match = true;
    for (size_t i = 0; i < titleSettings_.size() && i < titleOptions_.size(); ++i) // what the title chose (a world
        if (std::ranges::none_of(asMatch.settings, [&](const MatchSetting& m) { return m.name == titleSettings_[i].name; }))
            asMatch.settings.push_back({titleSettings_[i].name, titleSettings_[i].options[(size_t)titleOptions_[i]].value});
    newWorldProject_ = titleProject_; // (that exists keeps its own; --setting on the command line comes first)
    std::string name = start.world.empty() ? titleProject_ : start.world;
    if (start.fresh) name = WorldStore::freeName(hostedWorldsDir(), name);
    std::filesystem::path dir = hostWorldPath(name);
    if (WorldStore::isCopy(dir)) { // kept by hand: it stays as it is, a new world made from it is played
        const std::filesystem::path own = hostWorldPath(WorldStore::freeName(hostedWorldsDir(), titleProject_));
        std::string error;
        if (!WorldStore::copyWorld(dir, own, false, error)) {
            menuMessage_ = trText(error);
            menuMessageIsError_ = true;
            return;
        }
        dir = own;
    }
    titleSavesRead_ = false; // (back on the title the list has this one too)
    const uint32_t seed = options_.seed.value_or(kLocalSeed);
    if (start.open) startHosting(dir, seed, cliWorldSettings(asMatch));
    else startLocal(&dir, seed, cliWorldSettings(asMatch));
}

// A finished game whose project draws no title begins with its match: always in the same world, so it goes on where it
// was left. Leaving that match ends the game (drawMainMenu)
void Game::startWithoutTitle() {
    titleProject_ = options_.project;
    startTitleWorld({});
}

void Game::readTitleSaves() {
    titleSavesRead_ = true;
    titleSaves_.clear();
    std::vector<WorldInfo> worlds = WorldStore::list(hostedWorldsDir());
    std::ranges::stable_sort(worlds, std::ranges::greater{}, &WorldInfo::lastPlayed);
    for (const WorldInfo& info : worlds)
        if (info.projectNamed && info.project == titleProject_) // (an older world without one is no save of it)
            titleSaves_.push_back({worldDisplayName(info.dir), info.lastPlayed, info.players, info.copy});
    // (what has been read stays as long as its file is the same: dozens of saved matches take a while)
    std::erase_if(titleSaveValues_, [](const auto& world) { return WorldStore::savedAt(hostWorldPath(world.first)) != world.second.savedAt; });
    keptValues_.reset();
}

// What the rules saved in the world at this place of the list (read when it is first asked for)
namespace {
double entryOf(const std::unordered_map<std::string, double>& values, std::string_view name, int entry) {
    auto found = values.find(std::format("{}[{}]", name, entry));
    if (found == values.end() && entry == 1) found = values.find(std::string(name));
    return found == values.end() ? 0.0 : found->second;
}
} // namespace

// What the rules of the project keep on this computer for new worlds
double Game::keptValue(const std::string& project, std::string_view name, int entry) {
    if (!keptValues_) {
        keptValues_.emplace();
        for (auto& [key, value] : WorldStore::loadKept(project)) keptValues_->emplace(std::move(key), value);
    }
    return entryOf(*keptValues_, name, entry);
}

double Game::titleSaveValue(int place, std::string_view name, int entry) {
    if (place == 0) return keptValue(titleProject_, name, entry);
    if (place < 1 || place > (int)titleSaves_.size()) return 0;
    const std::string& saved = titleSaves_[(size_t)place - 1].name;
    auto [world, fresh] = titleSaveValues_.try_emplace(saved);
    if (fresh) {
        const std::filesystem::path dir = hostWorldPath(saved);
        world->second.savedAt = WorldStore::savedAt(dir);
        for (auto& [key, value] : WorldStore::savedVariables(dir)) world->second.values.emplace(std::move(key), value);
    }
    return entryOf(world->second.values, name, entry);
}

// Only a world of the list - one of this project in the folder of the worlds - is deleted (the name comes from a rune),
// and none another game is playing right now
void Game::deleteTitleSave(const std::string& name) {
    for (const WorldInfo& info : WorldStore::list(hostedWorldsDir())) {
        if (!info.projectNamed || info.project != titleProject_ || worldDisplayName(info.dir) != name) continue;
        if (WorldStore::inUse(info.dir)) return;
        std::error_code ec;
        std::filesystem::remove_all(info.dir, ec);
        if (ec) {
            menuMessage_ = trf("The world \"{}\" could not be deleted: {}", name, ec.message());
            menuMessageIsError_ = true;
        } else {
            logInfo("Deleted the saved world {}", pathToUtf8(info.dir));
        }
        break;
    }
    readTitleSaves();
}

void Game::loadBareWorld() {
    WorldSettings bare;
    bare.empty = true;
    loadWorld(kLocalSeed, bare);
}

void Game::drawBackdrop(std::string_view project) {
    if (!launcherShown()) return; // (a title draws its own picture)
    if (!art_.fresh()) art_.refresh(renderer_, WorldStore::list(hostedWorldsDir()));
    art_.drawBackdrop(overlay_, (float)viewWidth(), (float)viewHeight(), project);
}

void Game::loadTitleWorld() {
    if (title_) {
        std::string note;
        const Project project = Project::ofWorld(titleProject_, options_.settings, note);
        loadGround(project.templates, project.groundLandscape(titleMap_ ? &*titleMap_ : nullptr),
                   [&](const std::string& name) { return projectImage(project, name); });
    } else {
        loadGround();
    }
    if (!titleMap_) {
        loadWorld(kLocalSeed, title_ ? titleWorldSettings_ : WorldSettings{});
        return;
    }
    // As --scene plays a map alone: no player area, its time of day (a still picture at its start)
    const float hours = titleMap_->hours;
    loadScene(*titleMap_, titleWorldSettings_);
    loadSceneMaterials();
    loadSceneModels();
    WorldClock day;
    day.setWorld(titleWorldSettings_);
    localClock_ = clockAtHours(hours, 0.5f, day);
    applyClockOptions(localClock_);
}

void Game::loadWorld(uint32_t seed, const WorldSettings& settings) {
    preparedWorld_ |= !settings.empty;
    projectiles_.clear();
    tracers_.clear();
    seenShots_.clear();
    bulletHoles_ = {};
    const PlantCatalog& plants = plants_ ? *plants_ : noPlants();
    if (world_ && !scene_ && worldSeed_ == seed && worldSettings_ == settings && world_->plants() == plants && shownLand_ == land_) return;
    Clock loadClock;
    if (scene_) { // objects of the scene played last
        renderer_.uploadBuildings({});
        renderer_.uploadSurfaces({});
    }
    scene_.reset();
    sceneMatch_ = false;
    sceneStatic_ = {};
    sceneBlocks_.clear();
    ground_ = {};
    groundRelief_.clear();
    renderer_.releaseGroundInDepth();
    groundBodyShown_ = screenRan_ = false;
    groundGoal_.clear();
    groundTold_.clear(), groundMissing_ = 0, groundPieces_.clear(), pieceMotion_.clear();
    player_.setGround(nullptr);
    sceneShapes_.clear();
    sceneRoads_.clear();
    props_.clear();
    scenePickups_.clear();
    gridBoxes_.clear();
    furniture_.clear();
    staticLooks_.clear();
    live_.clear();
    liveTargets_.clear();
    allShapes_.clear();
    hurtFromKnown_ = false;
    world_ = std::make_unique<World>(seed, settings, plants_);
    worldSeed_ = seed;
    worldSettings_ = settings;
    finishWorldLoad(loadClock, "World");
}

void Game::loadScene(Scene scene, const WorldSettings& match, const ContentPack* pack) {
    Clock loadClock;
    preparedWorld_ = true;
    world_ = scene.makeWorld(match, plants_); // the same world as on the server (trees, places)
    worldSeed_ = scene.seed;
    worldSettings_ = world_->settings();
    sceneMatch_ = match.isMatch();
    scene_ = std::move(scene);
    // Live objects of a match (what the logic moves): found first, the fixed parts below then leave them out
    live_.clear();
    projectiles_.clear();
    tracers_.clear();
    seenShots_.clear();
    bulletHoles_ = {};
    hurtFromKnown_ = false;
    live_.models = templateModelFiles_;
    if (sceneMatch_) live_.load(*scene_, world_->terrain());
    // Resolve fixed model placements after the terrain and moving groups are known.
    if (pack) loadProjectModels(*pack, &*scene_);
    liveTargets_.assign(live_.objects().size(), ObjectsMsg::Object{});
    sceneBlocks_ = scene_->solidBoxes(world_->terrain()); // (with the fixed loose objects)
    groundRelief_.clear();
    renderer_.releaseGroundInDepth();
    groundBodyShown_ = screenRan_ = false;
    ground_ = scene_->ground;
    groundState_.reset();
    groundGoal_.clear(); // (that of another match)
    groundTold_.clear(), groundMissing_ = 0, groundPieces_.clear(), pieceMotion_.clear();
    player_.setGround(ground_.empty() ? nullptr : &ground_);
    sceneShapes_ = scene_->shapes(world_->terrain());
    sceneRoads_ = scene_->roadSegments(world_->terrain());
    allShapes_ = sceneShapes_;
    allShapes_.insert(allShapes_.end(), live_.shapes.begin(), live_.shapes.end());
    if (!live_.empty()) logInfo("Map: {} live objects", live_.objects().size());
    scenePickups_ = scene_->pickups(world_->terrain());
    gridBoxes_ = sceneBlocks_;
    props_.clear(); // loose objects: in a match the physics moves them, otherwise they stand in the fixed mesh
    propPictures_.clear();
    if (sceneMatch_) {
        const std::vector<LooseSpot> loose = scene_->looseProps(world_->terrain());
        props_.build(world_->terrain(), loose, sceneRoads_, sceneShapes_, sceneBlocks_, scene_->flat);
        for (size_t i = 0; i < props_.size(); ++i) // (in the order of the spots, as the physics keeps them)
            propPictures_.push_back(scene_->find(loose[i].entity) ? scene_->find(loose[i].entity)->picture : "");
    }
    propShift_.assign(props_.size(), Vec3{});
    propTurn_.assign(props_.size(), Quat{});
    propTime_ = 0;
    finishWorldLoad(loadClock, sceneMatch_ ? "Map" : "Scene");
    buildSceneStatic();
}

void Game::buildSceneStatic() {
    // Static objects of the scene once as a fixed mesh (with the structures of a match that are building pieces);
    // the shapes covered with a material of the project as surfaces, one draw per material
    sceneStatic_ = {};
    SurfaceBatch batch{.materials = materials_.looks};
    appendSceneStatic(*scene_, world_->terrain(), renderer_, sceneStatic_, sceneMatch_, nullptr, {}, &batch);
    SurfaceMesh surfaces;
    const size_t covered = batch.shapes.size();
    buildSurfaces(*scene_, world_->terrain(), batch, surfaces);
    if (covered > 0)
        logInfo("Map: {} shapes covered with {} materials ({} triangles, one draw per material)", covered,
                surfaces.parts.size(), surfaces.indices.size() / 3);
    if (sceneMatch_ && !scene_->flat) bulletHoles_.addWorld(sceneStatic_, surfaces);
    renderer_.uploadSurfaces(surfaces);
    uploadBuildingMesh();
}

void Game::loadMaterials(std::span<const AssetTemplate> templates, std::span<const std::string> named,
                         const ImageSource& image) {
    // (only those something shows: the shapes of the map and the model files name them - a server sends no others)
    std::vector<MaterialDef> defs = Project::materialDefsOf(templates);
    std::erase_if(defs, [&](const MaterialDef& def) { return std::ranges::find(named, def.name) == named.end(); });
    if (defs.empty() && materials_.empty()) return; // (uploading waits for the GPU)
    materials_ = ::loadMaterials(defs, image, &materials_);
    renderer_.uploadMaterials(materials_.textures);
    materials_.dropPixels();
}

void Game::loadGround(std::span<const AssetTemplate> templates, std::string_view landscape, const ImageSource& image) {
    landLook_ = ::loadGround(Project::groundDefOf(templates, landscape), image, &landLook_);
    renderer_.setGround(landLook_.look);
}

std::string Game::takeInstalledContent(ContentPack& pack, std::optional<Scene>& map,
                                      std::shared_ptr<const Project>& own) {
    std::string note;
    own = std::make_shared<const Project>(Project::forName(pack.project, note));
    const Project& project = *own;
    if (!project.problem.empty()) {
        if (fileExists(projectDirFor(pack.project) / "project.txt")) { // (e.g. a package of it is missing)
            logInfo("Content of the server: the own copy of the project \"{}\" is not complete: {}", pack.project, project.problem);
            return packText("Your copy of the project {} is not complete: {}", pack.project, TrArg{project.problem});
        }
        logInfo("Content of the server: the project \"{}\" is not here ({})", pack.project, note);
        return packText("This server plays the project {}. Every player needs it in their projects folder.", pack.project);
    }
    auto differs = [&](std::string_view what) {
        logInfo("Content of the server: \"{}\" of the project \"{}\" differs from the own copy", what, pack.project);
        return packText("Your copy of the project {} differs from that of the server ({}).", pack.project, what);
    };
    auto same = [](const ContentPack::Check& check, std::span<const uint8_t> bytes) {
        return check.size == bytes.size() && check.hash == contentHash(bytes);
    };
    std::vector<std::string> names;
    for (const ContentPack::Check& check : pack.checks) names.push_back(check.name);
    std::vector<std::vector<uint8_t>> files = projectFiles(project, names); // (what is no file - map, scenes - comes empty)
    for (size_t i = 0; i < pack.checks.size(); ++i) {
        const ContentPack::Check& check = pack.checks[i];
        if (check.name == kMapCheck || check.name == kHeightsCheck) continue;
        std::vector<uint8_t> bytes = std::move(files[i]);
        if (check.name.starts_with(kSceneFile)) { // (as the server made its text)
            std::string error;
            if (std::optional<Scene> scene = loadSceneNamed(check.name.substr(kSceneFile.size()), error, project.name)) {
                project.takeStandIns(*scene);
                const std::string text = scene->textWithoutHeights();
                bytes.assign(text.begin(), text.end());
            }
        }
        if (!same(check, bytes)) return differs(check.name);
        pack.files.push_back({check.name, std::move(bytes)});
    }
    if (pack.map.empty()) return {};
    std::string error;
    map = loadSceneNamed(pack.map, error, project.name);
    if (map) project.takeStandIns(*map); // (as the server did)
    if (!map) {
        logInfo("Content of the server: the map \"{}\" cannot be loaded: {}", pack.map, error);
        return differs(pack.map);
    }
    const std::string text = map->text();
    for (const ContentPack::Check& check : pack.checks)
        if ((check.name == kMapCheck && !same(check, {(const uint8_t*)text.data(), text.size()})) ||
            (check.name == kHeightsCheck && !same(check, map->heightBytes())))
            return differs(pack.map);
    logInfo("Content of the server: map and {} files of the project \"{}\" from the own copy, all the same",
            pack.checks.size() - 2, pack.project);
    return {};
}

namespace {
// Where the model files from the content of a server are put for loading
std::mutex            contentFilesMutex;
std::atomic<uint32_t> lastJoin = 0; // counts the contents unpacked

std::filesystem::path contentModelsDir() { return programDataDir() / "cache" / "models"; }

// Names are checked (isModelFileName): only file names, no path
void writeContentModels(const ContentPack& pack, uint32_t number) {
    const std::lock_guard lock(contentFilesMutex);
    if (number != lastJoin) return; // (abandoned: a later match may have written its own files already)
    const std::filesystem::path dir = contentModelsDir();
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    for (const ContentPack::File& file : pack.files)
        if (const std::string& name = file.name; isModelFileName(name)) {
            const std::filesystem::path place = dir / std::filesystem::path(std::u8string(name.begin(), name.end()));
            std::filesystem::create_directories(place.parent_path(), ec); // (of a package: "@PACKAGE/FILE")
            std::ofstream out(place, std::ios::binary | std::ios::trunc);
            out.write(reinterpret_cast<const char*>(file.bytes.data()), (std::streamsize)file.bytes.size());
        }
}
} // namespace

void Game::useLandscape(std::span<const AssetTemplate> templates, std::string_view landscape, std::string project) {
    land_ = {.details = Project::detailsOf(templates, landscape), .life = Project::lifeOf(templates, landscape)};
    landProject_ = std::move(project);
}

DetailSet Game::landDetails() const {
    const bool files = std::ranges::any_of(land_.details, [](const DetailDef& d) { return !d.model.empty(); });
    if (!files || landProject_.empty()) return loadDetails(land_.details, contentModelsDir(), &materials_);
    std::string note;
    const Project project = Project::forName(landProject_, note); // (an example has its files beside the program)
    return loadDetails(land_.details, projectDirFor(landProject_) / "models", &materials_, &project);
}

void Game::loadProjectModels(const ContentPack& pack, const Scene* map) {
    // Which files the templates name, then those of the objects of the map (the same order as the server packs them);
    // their content comes from the server and is put into a separate folder for loading (the glTF reader reads files).
    // Names are checked (isModelFileName): only file names, no path
    // (in the order of the templates, whatever their base type – as Project::modelFilesOf on the server)
    std::vector<std::string> files = templateModelFiles_;
    if (map)
        for (const std::string& file : map->modelFiles())
            if (isModelFileName(file) && std::find(files.begin(), files.end(), file) == files.end()) files.push_back(file);
    projectModelFiles_.clear();
    modelNumbers_.clear();
    contentModelNames_.clear();
    modelsAhead_.reset(); // (those of the match before)
    if (pack.files.empty() && files.empty() && projectModelCount_ == 0) return; // nothing to do (uploading waits for the GPU)
    const std::filesystem::path dir = contentModelsDir(); // (unpackMatch wrote the files there)
    for (const ContentPack::File& file : pack.files) // (also those only the screen rune places: groundModel reads them later)
        if (isModelFileName(file.name)) contentModelNames_.push_back(file.name);
    if (map && map->flat) readModelsAhead();
    // A map in 2D has no picture of the world: only what the engine itself may show in depth (figures, enemies,
    // things) goes to the renderer. What a screen rune places it reads itself (groundModel)
    std::vector<std::string> read = files;
    if (map && map->flat)
        for (std::string& file : read)
            if (!shownByEngine(file)) file.clear();
    auto models = ::loadProjectModels(dir, read, nullptr, &materials_);
    projectModelFiles_ = modelSpecs(files, map, models);
    appendGridModels(models, projectModelFiles_);
    std::map<int, int> rigs;
    for (int& source : playerRigs_.byPick) {
        if (source < 0) continue;
        if (!rigs.contains(source)) rigs[source] = appendPlayerRig(models, (size_t)source);
        source = rigs.at(source);
    }
    if (playerRigs_.fallback >= 0) playerRigs_.fallback = rigs.at(playerRigs_.fallback);
    renderer_.uploadModels(models);
    if (map && !map->flat) {
        std::vector<size_t> meshes(projectModelFiles_.size(), SIZE_MAX);
        for (const SceneEntity& e : map->entities) {
            if (e.model.empty() || e.moves || e.hidden || e.sky) continue;
            const AssetDef* def = findAsset(e.asset);
            if (!def || def->kind != AssetKind::ModelFile) continue;
            const size_t i = sceneModelIndex(e, projectModelFiles_);
            if (i == meshes.size() || !renderer_.hasModel((ModelId)i)) continue;
            if (meshes[i] == SIZE_MAX) meshes[i] = bulletHoles_.addModel(models[i]);
            const WorldPlacement p = map->placement(e, world_->terrain());
            bulletHoles_.place(meshes[i], p.position, p.yaw, p.scale);
        }
    }
    auto checkRig = [&](int& base) {
        for (int i = 0; base >= 0 && i < kPlayerJoints; ++i)
            if (!renderer_.hasModel((ModelId)(base + i))) base = -1;
    };
    checkRig(playerRigs_.fallback);
    for (int& base : playerRigs_.byPick) checkRig(base);
    projectModelCount_ = models.size();
    for (size_t i = 0; i < files.size(); ++i)
        if (!files[i].empty() && !models[i].empty() && renderer_.hasModel((ModelId)i))
            modelNumbers_.emplace(files[i], (int)i);
    giveModelNumbers();
}

// Which loaded model the file is that a template of the match names
void Game::giveModelNumbers() {
    const auto loaded = [&](const std::string& file) {
        const auto it = modelNumbers_.find(file);
        return it == modelNumbers_.end() ? -1 : it->second;
    };
    for (MonsterDef& def : monsterDefs_)
        if (const int model = loaded(def.style.model); model >= 0) def.style.modelIndex = model;
    for (StructureDef& def : structureDefs_)
        if (const int model = def.structure ? loaded(def.model) : -1; model >= 0) def.modelIndex = model;
    // Gathering spots and items with a model file of their own (an item: in the hand of a figure)
    for (GatherDef& def : gatherDefs_) def.modelIndex = loaded(def.model);
    if (items_ && std::ranges::any_of(items_->items, [](const ItemDef& item) { return !item.model.empty(); })) {
        auto own = std::make_shared<ItemCatalog>(*items_); // (the catalog is shared and fixed: a copy with the numbers)
        for (ItemDef& item : own->items) item.modelIndex = loaded(item.model);
        items_ = std::move(own);
        useItems(items_);
    }
}

bool Game::shownByEngine(const std::string& file) const {
    for (const int source : playerRigs_.byPick) // (still the numbers of templateModelFiles_)
        if (source >= 0 && templateModelFiles_[(size_t)source] == file) return true;
    return std::ranges::any_of(monsterDefs_, [&](const MonsterDef& d) { return d.style.model == file; }) ||
           std::ranges::any_of(structureDefs_, [&](const StructureDef& d) { return d.model == file; }) ||
           std::ranges::any_of(gatherDefs_, [&](const GatherDef& d) { return d.model == file; }) ||
           (items_ && std::ranges::any_of(items_->items, [&](const ItemDef& item) { return item.model == file; }));
}

void Game::readModelsAhead() {
    modelsAhead_.reset();
    if (contentModelNames_.empty()) return;
    modelsAhead_ = std::make_unique<ModelsAhead>();
    struct Work {
        std::vector<std::string>             names;
        std::vector<std::promise<ModelData>> done;
        std::atomic<size_t>                  next = 0;
        MaterialSet                          materials; // (a copy: those of the game may change meanwhile)
        std::filesystem::path                dir;
    };
    auto work = std::make_shared<Work>();
    work->names = contentModelNames_, work->materials = materials_, work->dir = contentModelsDir();
    work->done.resize(work->names.size());
    for (size_t i = 0; i < work->names.size(); ++i) modelsAhead_->files.emplace(work->names[i], work->done[i].get_future());
    modelsAhead_->stop = std::make_shared<std::atomic<bool>>(false);
    const int readers = std::clamp((int)std::thread::hardware_concurrency() / 3, 1, 6);
    for (int k = 0; k < readers; ++k)
        modelsAhead_->readers.push_back(std::async(std::launch::async, [work, stop = modelsAhead_->stop] {
            for (size_t i; (i = work->next++) < work->names.size();) {
                std::vector<ModelData> read;
                if (!*stop) read = ::loadProjectModels(work->dir, std::span(&work->names[i], 1), nullptr, &work->materials);
                work->done[i].set_value(read.empty() ? ModelData{} : std::move(read.front()));
            }
        }));
}

ModelData Game::groundModel(const std::string& file) const {
    if (modelsAhead_)
        if (const auto ahead = modelsAhead_->files.find(file); ahead != modelsAhead_->files.end()) {
            ModelData model = ahead->second.get();
            modelsAhead_->files.erase(ahead); // (asked for once more it is read again)
            return model;
        }
    // Only files that came with the content of the match (loadProjectModels: those a template or the screen rune names)
    // - or, without a server, lie in the project itself
    const bool alone = !sceneMatch_ && !options_.project.empty();
    if (!isModelFileName(file) || (!alone && std::ranges::find(contentModelNames_, file) == contentModelNames_.end())) return {};
    std::filesystem::path dir = contentModelsDir();
    if (alone) {
        dir = projectDirFor(options_.project) / "models";
        const ExampleProject* example = findExample(options_.project);
        if (example && !fileExists(projectFilePath(options_.project, "models", file))) dir = example->dir / "models";
    }
    auto models = ::loadProjectModels(dir, std::span(&file, 1), nullptr, &materials_);
    return models.empty() ? ModelData{} : std::move(models.front());
}

void Game::loadSceneModels() {
    // A scene played alone has no server that sends its models: they lie in the folder of the project it belongs to
    projectModelFiles_.clear();
    if (!scene_ || options_.project.empty()) return;
    std::vector<std::string> files;
    for (const std::string& file : scene_->modelFiles())
        if (isModelFileName(file)) files.push_back(file);
    if (files.empty() && projectModelCount_ == 0) return;
    std::string note;
    const Project project = Project::forName(options_.project, note);
    auto models = ::loadProjectModels(projectDirFor(options_.project) / "models", files, &project, &materials_);
    projectModelFiles_ = modelSpecs(files, &*scene_, models);
    appendGridModels(models, projectModelFiles_);
    renderer_.uploadModels(models);
    projectModelCount_ = models.size();
}

void Game::loadSceneMaterials() {
    // The materials its shapes are covered with and its model files name: templates and images of the project it
    // belongs to - before its models are loaded (loadSceneModels), they take their images from here. Without any,
    // those of what was played before go (a shape of this scene may name one of the same name)
    const bool before = !materials_.empty();
    std::vector<std::string> named;
    if (scene_ && !options_.project.empty()) {
        std::string note;
        const Project project = Project::forName(options_.project, note);
        named = scene_->materialNames();
        if (!Project::materialDefsOf(project.templates).empty())
            for (const std::string& file : scene_->modelFiles()) {
                const std::vector<uint8_t> bytes = projectFile(project, file);
                for (std::string& name : gltfMaterialNames({(const char*)bytes.data(), bytes.size()}))
                    if (std::ranges::find(named, name) == named.end()) named.push_back(std::move(name));
            }
        loadMaterials(project.templates, named, [&](const std::string& name) { return projectImage(project, name); });
    } else {
        loadMaterials({}, {}, [](const std::string&) { return std::vector<uint8_t>(); });
    }
    if (scene_ && (before || !materials_.empty())) buildSceneStatic(); // (loadScene built the shapes with what was there)
}

// --- Figure choice: side view in a row along the play plane, vehicles in a row across the own heading ---
Vec3 Game::choiceSpot(int index) const {
    const PlayerState& s = player_.state();
    const float last = (float)std::max((int)choiceFigures().size() - 1, 0);
    if (choosingVehicle()) {
        constexpr float kGap = 2.7f; // m between two vehicles
        // (from the left to the right as the camera in front of them sees it: along the own left)
        const Vec3  left{-std::cos(choiceYaw_), 0, -std::sin(choiceYaw_)};
        Vec3        at = choiceStage() + left * (((float)index - last * 0.5f) * kGap);
        at.y = standingAt(at + Vec3{0, 1.0f, 0});
        return at;
    }
    constexpr float kGap = 2.1f; // m between two figures
    return {s.feet.x + ((float)index - last * 0.5f) * kGap, s.feet.y, ownCharacter().side.laneZ};
}

Camera Game::choiceCamera() const {
    const Vec3 middle = (choiceSpot(0) + choiceSpot(std::max((int)choiceFigures().size() - 1, 0))) * 0.5f;
    Camera c;
    if (choosingVehicle()) { // in front of the row, looking back at the fronts of the vehicles and the drivers' faces
        const float yaw = choiceYaw_;
        c.position = middle + Vec3{std::sin(yaw), 0, -std::cos(yaw)} * 11.5f + Vec3{0, 3.6f, 0};
        c.yaw = yaw + kPi;
        c.pitch = radians(-15.0f);
        c.fovYDegrees = 45.0f;
        return c;
    }
    c.position = middle + Vec3{0, 1.9f, 9.5f};
    c.yaw = 0;
    c.pitch = radians(-6.0f);
    c.fovYDegrees = 40.0f;
    return c;
}

// What vehicles add to the picture and the sound beyond their model – from the states every client has, so everyone
// hears and sees the same: the engine by the speed, tires that howl and smoke when the car slides, dust off the road,
// sparks out of the back while a boost lasts
void Game::updateVehicles(float dt) {
    vehicleSounds_.clear();
    auto add = [&](uint32_t id, const PlayerState& state, const CharacterStyle& style, bool own) {
        const DriveRules rules = vehicleRules(style.drive, state.figure);
        const float rev = std::abs(state.velForward) / std::max(rules.topSpeed, 1.0f);
        const float slide = state.onGround ? std::clamp((std::abs(state.velRight) - 2.5f) / 7.0f, 0.0f, 1.0f) : 0.0f;
        vehicleSounds_.push_back({.id = id, .position = state.feet + Vec3{0, 0.6f, 0}, .rev = rev, .slide = slide, .own = own});
        RoadSpot spot;
        const bool onRoad = sceneRoads_.empty() || roadSpots(sceneRoads_, state.feet, 0.0f, &spot, 1) > 0;
        vehicleFx_.track(id, state, slide, onRoad, dt);
    };
    if (isVehicleFigure(player_.state().figure) && !ownDead() && world_ && !choosing_)
        add(0xFFFFu, player_.state(), ownCharacter(), true);
    for (const RemotePlayers::Shown& s : remotes_.shown()) {
        if (!s.vehicle || s.health <= 0) continue;
        if (const PlayerState* state = remotes_.stateOf(s.id)) add(s.id, *state, playStyles_.character(s.character), false);
    }
    audio_.trackVehicles(vehicleSounds_, dt);
    vehicleFx_.update(dt);
}

float Game::standingAt(const Vec3& at) const {
    if (!world_) return at.y;
    MoveObstacles obstacles;
    obstacles.shapes = allShapes_;
    obstacles.roads = sceneRoads_;
    return standingHeight(*world_, at, obstacles);
}

std::span<const uint8_t> Game::choiceFigures() const { return figureChoices(ownCharacter()); }

int Game::choiceIndexOf(uint8_t figure) const {
    const std::span<const uint8_t> figures = choiceFigures();
    const auto at = std::ranges::find(figures, figure);
    return at == figures.end() ? 0 : (int)(at - figures.begin());
}

bool Game::choosingVehicle() const { return ownCharacter().movement == Movement::Drive; }

Vec3 Game::choiceStage() const {
    // Behind the own place, where it came from: the camera then stands about on that place, and what lies ahead of it
    // (a start line, a gantry over the road) is behind the camera
    return choiceAt_ - Vec3{std::sin(choiceYaw_), 0, -std::cos(choiceYaw_)} * 10.0f;
}

void Game::updateCharacterChoice() {
    const int count = (int)choiceFigures().size();
    if (choosing_ && count == 0) choosing_ = false; // (the character changed meanwhile)
    // The stage of a vehicle choice stays where it opened (the own place and heading then): the server may still move
    // the vehicle meanwhile (put on its grid place, shoved)
    if (choosing_ && !choiceOpen_) {
        choiceAt_ = player_.state().feet;
        choiceYaw_ = player_.state().yaw;
    }
    choiceOpen_ = choosing_;
    // --figure / --race (tests) or test runs without a menu: confirm right away, otherwise the test runner would stand
    // still. With --ui the choice stays open (then the script chooses with key right/enter)
    if (choosing_ && options_.maxFrames > 0 && options_.uiScript.empty()) {
        // (the figure of the project with this name, or the first with this look)
        const std::span<const uint8_t> offered = choiceFigures();
        auto same = [](std::string_view a, std::string_view b) {
            return std::ranges::equal(a, b, [](char x, char y) { return std::tolower((unsigned char)x) == std::tolower((unsigned char)y); });
        };
        const std::string wanted = !options_.figure.empty() ? options_.figure : options_.race;
        int byLook = -1, byName = -1;
        for (int i = 0; i < (int)offered.size(); ++i) {
            const FigureDef& def = figureDef(offered[(size_t)i]);
            if (byName < 0 && same(def.name, wanted)) byName = i;
            if (byLook < 0 && same(figureKey(def.look), wanted)) byLook = i;
        }
        if (byName >= 0 || byLook >= 0) choice_ = byName >= 0 ? byName : byLook;
        else if (!wanted.empty()) logInfo("--figure {}: the project offers no such figure", wanted);
        choosing_ = false;
        choicePending_ = true;
    }
    if (choosing_) {
        const Input& input = window_.input();
        int step = 0;
        if (bindings_.pressed(Command::Left)) step = -1;
        if (bindings_.pressed(Command::Right)) step = 1;
        for (int i = 0; i < std::min(count, 9); ++i)
            if (input.wasKeyPressed('1' + i)) step = i - choice_;
        if (step != 0) {
            choice_ = (choice_ + step + count) % count;
            choiceSince_ = time_;
        }
        // Enter opens the chat: jumping starts it (Space, W, arrow up)
        if (bindings_.pressed(Command::Jump) || bindings_.pressed(Command::Forward)) {
            choosing_ = false;
            choicePending_ = true;
        }
    }
    const std::span<const uint8_t> figures = choiceFigures();
    if (choicePending_ && choice_ < (int)figures.size() && (mode_ != Mode::Online || actions_.chooseFigure(figures[(size_t)choice_]))) {
        choicePending_ = false;
        const uint8_t   pick = figures[(size_t)choice_];
        const FigureDef& def = figureDef(pick);
        player_.setFigure(def.look, pick); // the prediction computes with the new figure right away (the server likewise)
        sideCamValid_ = false;
        logInfo("Figure chosen: {}{}", def.name, def.description.empty() ? std::string() : " (" + def.description + ")");
    }
}

void Game::appendChoiceModels() {
    const std::span<const uint8_t> figures = choiceFigures();
    // Facing the camera (side view: +z; vehicles: along the own heading – the camera stands in front of them)
    const float facing = choosingVehicle() ? choiceYaw_ : kPi;
    for (int i = 0; i < (int)figures.size(); ++i) {
        const uint8_t figure = figureDef(figures[(size_t)i]).look; // (the places are those of the templates)
        const FigureShape& shape = figureDef(figures[(size_t)i]).shape;
        const bool chosen = i == choice_;
        PlayerAnimation animation;
        animation.time = time_ + (float)i * 0.7f;
        Vec3 feet = choiceSpot(i);
        if (chosen) { // the chosen one hops once when you switch to it and turns halfway to the side
            const float t = time_ - choiceSince_;
            if (t < 0.45f) {
                feet.y += 4.0f * t * (0.45f - t) * 2.2f;
                animation.air = 1;
            }
        }
        const float yaw = facing - (chosen ? kPi * 0.18f : 0.0f);
        if (isVehicleFigure(figure)) {
            CarLook look; // standing level; the wheels turn to show it off
            look.time = time_;
            look.steer = chosen ? 0.35f * std::sin(time_ * 1.5f) : 0.0f;
            PlayerPose driver;
            driver.shirtColor = kPlayerColors[ownColorIndex()];
            driver.look = ownColorIndex();
            driver.animation = animation;
            driver.shape = &shape;
            appendVehicleModel(dynamicObjects_, &toonObjects_, figure, feet, yaw, kPlayerColors[ownColorIndex()], look, driver);
        } else if (figure == kFigureSprout) {
            appendSproutFigure(toonObjects_, feet, yaw, animation);
        } else {
            const PlayerPose pose{
                .feet = feet,
                .yaw = yaw,
                .animation = animation,
                .shirtColor = kPlayerColors[ownColorIndex()],
                .look = ownColorIndex(),
                .shape = &shape,
                .rig = playerRigs_.find(figures[(size_t)i]),
            };
            appendPlayerModel(dynamicObjects_, pose, nullptr, &modelInstances_);
        }
        // Glowing disc under the chosen figure (material "glow" of character.frag; under a vehicle wider)
        if (chosen) {
            Vec3 glow = linearColorFromHex(0xE6B414) * 0.7f;
            glow.x += 16.0f;
            const Vec3 base = choiceSpot(i);
            const float size = isVehicleFigure(figure) ? (figure == kFigureCar ? 2.3f : 1.6f) : 1.0f;
            for (int k = 0; k < 3; ++k) { // three flat boxes rotated against each other: almost round
                const float a = (float)k * kPi / 3.0f, c = std::cos(a), s = std::sin(a);
                const float half = 0.62f * size, depth = 0.3f * size;
                const uint32_t first = (uint32_t)dynamicObjects_.vertices.size();
                const Vec3 corners[4] = {{-half, 0, -depth}, {half, 0, -depth}, {half, 0, depth}, {-half, 0, depth}};
                for (const Vec3& p : corners)
                    dynamicObjects_.vertices.push_back(
                        {base + Vec3{c * p.x - s * p.z, 0.03f, s * p.x + c * p.z}, {0, 1, 0}, glow});
                dynamicObjects_.indices.insert(dynamicObjects_.indices.end(),
                                               {first, first + 2, first + 1, first, first + 3, first + 2});
            }
        }
    }
}

// Camera of the side view: looks across onto the play plane. Horizontally it follows the figure with lookahead in the
// running direction (smooth, so turning does not tear the picture); vertically it follows the platform you stand on –
// during a jump it stays calm and only catches up when the figure leaves the window at the top or bottom
// Values from the camera rune (rules/PlayStyle.h): distance, height, lead, view angle (default 26 m, 1 m, 3 m, 30°:
// visible just under 14 m high, just under 25 m wide at 16:9)
Camera Game::sideCamera(const Camera& firstPerson, const CameraStyle& style, float dt) {
    const float kDistance = style.distance, kFov = style.fov > 0 ? style.fov : 30.0f;
    const float kLead = style.lead;
    constexpr float kAbove = 4.5f, kBelow = 1.0f;    // m: the figure may be this far above/below the reference height during a jump
    const PlayerState& s = player_.state();
    const Vec3 feet = firstPerson.position - Vec3{0, raceDef(player_.race()).eyeHeight, 0};
    const float facing = s.yaw >= 0 ? 1.0f : -1.0f;
    if (!sideCamValid_) {
        sideCamValid_ = true;
        sideLead_ = facing * kLead;
        sideCamY_ = feet.y;
    }
    sideLead_ += (facing * kLead - sideLead_) * (1.0f - std::exp(-2.0f * dt));
    const float target = std::clamp(s.onGround ? feet.y : sideCamY_, feet.y - kAbove, feet.y + kBelow);
    sideCamY_ += (target - sideCamY_) * (1.0f - std::exp(-(s.onGround ? 5.0f : 14.0f) * dt));
    // At the ends of the level the camera stops (there is nothing to see beyond): image center at most up to half an
    // image width before the outermost block
    float x = feet.x + sideLead_;
    if (!sceneBlocks_.empty()) {
        float left = sceneBlocks_.front().minX, right = sceneBlocks_.front().maxX;
        for (const BoxCollider& box : sceneBlocks_) {
            left = std::min(left, box.minX);
            right = std::max(right, box.maxX);
        }
        const float aspect = (float)viewWidth() / (float)std::max(1, viewHeight());
        const float half = kDistance * std::tan(radians(kFov) * 0.5f) * aspect;
        x = right - left > 2.0f * half ? std::clamp(x, left + half, right - half) : (left + right) * 0.5f;
    }
    Camera c;
    const float plane = sideView() ? ownCharacter().side.laneZ : feet.z; // a free figure: its own plane
    c.position = {x, sideCamY_ + 2.5f + style.height, plane + kDistance};
    c.yaw = 0;                // looking along -z: +x lies to the right in the picture
    c.pitch = radians(-2.0f);
    c.fovYDegrees = kFov;
    return c;
}

// Signals of the rules of the match (node "Signal to the camera"): the server repeats each in several messages, every
// number counts once (ascending per connection)
void Game::onSignals(const SignalMsg& msg) {
    for (const SignalMsg::Signal& s : msg.signals) {
        if (anySignal_ && (int16_t)(s.id - lastSignal_) <= 0) continue; // already seen
        anySignal_ = true;
        lastSignal_ = s.id;
        if (s.kind == SignalMsg::Kind::Runes) { // to the graphs of the own camera and of the HUD
            cameraGraphs_.signal(player_.state().camera, s.name, s.number);
            screenGraph_.signal(s.name, s.number);
        } else if (!audio_.named(s.name, s.number, s.kind == SignalMsg::Kind::SoundAt ? &s.at : nullptr)) {
            logInfo("The rules play the sound \"{}\", which does not exist", s.name);
        } else if (isHeadless()) {
            logInfo("Sound of the rules: {}", s.name);
        }
    }
}

void Game::onObjects(const ObjectsMsg& msg) {
    if (msg.objects.size() != live_.objects().size()) return; // (another map than ours: cannot be)
    liveTargets_ = msg.objects;
}

// Every frame: the live objects glide to where the server has them (moved on with their velocity since the message),
// and their colliders follow – only when something changed
void Game::updateLiveObjects(float dt) {
    if (live_.empty() || !scene_) return;
    bool changed = false;
    const float follow = 1.0f - std::exp(-20.0f * dt);
    for (size_t i = 0; i < live_.objects().size() && i < liveTargets_.size(); ++i) {
        ObjectsMsg::Object& target = liveTargets_[i];
        LiveObject& object = live_.objects()[i];
        target.offset = target.offset + target.velocity * dt;
        Vec3 offset = object.offset + (target.offset - object.offset) * follow;
        float turn = object.turn + (target.turn - object.turn) * follow;
        if (length(target.offset - offset) < 0.002f) offset = target.offset; // arrived: stand exactly
        if (std::abs(target.turn - turn) < 0.05f) turn = target.turn;
        const bool velocityChanged = length(object.velocity - target.velocity) > 1e-5f;
        object.velocity = target.velocity;
        changed |= live_.set(*scene_, (int)i, offset, turn, target.hidden, target.model) || velocityChanged;
    }
    if (!changed) return;
    live_.rebuild(*scene_, world_->terrain());
    allShapes_ = sceneShapes_;
    allShapes_.insert(allShapes_.end(), live_.shapes.begin(), live_.shapes.end());
}

// Poses of the loose objects from the server. They describe the server half a ping ago: moved on by that. What the own
// figure touched a moment ago is left alone – the prediction is ahead of the server there (the server's pose would
// still show the object before the shove); afterwards the server's pose applies again
// The ground of pixels as the server has it: the chunks it sends take their place (the look composes them anew,
// FlatGroundLook); of its revisions, the chunks that differ are asked for - a lost packet, a client that joined later
void Game::onGround(const GroundMsg& msg) {
    if (ground_.empty() || (groundState_ && (int16_t)(msg.state - *groundState_) < 0)) return; // (a packet that comes late)
    if (groundState_ != msg.state) {
        // It has begun anew, with another height perhaps
        if (groundState_ || msg.height != ground_.height()) ground_.setHeight(msg.height);
        groundState_ = msg.state;
        groundTold_.clear(), groundMissing_ = 0, groundPieces_.clear(), pieceMotion_.clear();
        if (!groundGoal_.empty()) groundGoal_.assign((size_t)ground_.chunkCount(), std::nullopt);
    }
    if (msg.count != ground_.chunkCount() || msg.height != ground_.height()) return; // (another map)
    if (groundPieces_.ready(msg, ground_, time_)) useGround(msg);
}

void Game::onGroundPieces(const GroundPiecesMsg& msg) {
    if (ground_.empty() || groundState_ != msg.ground) return; // (of another ground: asked for once that one is known)
    groundPieces_.take(msg, ground_, time_);
    syncGroundPieces();
}

void Game::syncGroundPieces() {
    if (ground_.empty()) return;
    for (const GroundMsg& m : groundPieces_.released(time_)) useGround(m);
    if (const GroundRequestMsg want = groundPieces_.missing(time_); !want.parts.empty()) net_.requestGround(want);
}

// Does a character of the match strike the ground (rules/PlayStyle.h attackDig)? Only then is what was just dug kept
bool Game::anyoneDigs() const {
    return std::ranges::any_of(playStyles_.characters, [](const CharacterStyle& c) { return c.side.attackDig > 0; });
}

void Game::useGround(const GroundMsg& msg) {
    if (!msg.first && !msg.revisions.empty()) ground_.setPrints(msg.prints);
    // (the chunks behind those of the pixels are their skins and the wall behind)
    const size_t all = (size_t)ground_.chunkCount() * (msg.skinned || groundTold_.size() > (size_t)ground_.chunkCount() ? 2 : 1);
    for (const GroundMsg::Chunk& c : msg.chunks) {
        if ((int32_t)(c.revision - ground_.revision(c.index)) < 0) continue; // (overtaken by a newer one)
        if (c.index >= ground_.chunkCount()) {
            ground_.setSkins(c.index - ground_.chunkCount(), c.skins, c.revision);
            continue;
        }
        // (what changed in it: pixels dug or cracked now - the colour the look still has from before)
        const std::span<const uint64_t> bits = ground_.chunkBits(c.index), cracks = ground_.chunkCracks(c.index);
        if (bits.size() == (size_t)PixelGround::kChunk && recentDug_.size() < 512 && anyoneDigs())
            for (int r = 0; r < PixelGround::kChunk; ++r) {
                const uint64_t fresh = (c.rows[(size_t)r] & ~bits[(size_t)r]) | (c.cracks[(size_t)r] & ~cracks[(size_t)r]);
                for (int k = 0; fresh != 0 && k < PixelGround::kChunk && recentDug_.size() < 512; ++k) {
                    if (!(fresh >> k & 1u)) continue;
                    RecentDig d;
                    d.col = c.index % ground_.chunkCols() * PixelGround::kChunk + k;
                    d.row = c.index / ground_.chunkCols() * PixelGround::kChunk + r;
                    d.color = groundLook_.colorAt(ground_, screenSprites_, d.col, d.row);
                    const int m = ground_.material(d.col, d.row);
                    d.stone = m >= 1 && m <= (int)ground_.materials.size() &&
                              (ground_.materials[(size_t)m - 1].hard || ground_.materials[(size_t)m - 1].hits >= 2);
                    recentDug_.push_back(d);
                }
            }
        ground_.setChunk(c.index, c.rows, c.cracks, c.revision);
        groundPieces_.placed(ground_, c.index, msg.pieces);
    }
    groundTold_.resize(all);
    if (!groundGoal_.empty() && groundGoal_.size() < all) groundGoal_.resize(all);
    for (size_t i = 0; i < msg.revisions.size() && msg.first + i < groundTold_.size(); ++i) groundTold_[msg.first + i] = msg.revisions[i];
    if (!groundGoal_.empty()) // (what the loading screen waits for)
        for (size_t i = 0; i < msg.revisions.size() && msg.first + i < groundGoal_.size(); ++i)
            groundGoal_[msg.first + i] = msg.revisions[i];
    GroundRequestMsg want;
    for (size_t i = 0; i < msg.revisions.size(); ++i) {
        const int index = msg.first + (int)i;
        if (index < (int)all && ground_.revision(index) != msg.revisions[i])
            want.chunks.push_back((uint16_t)index);
        if (want.chunks.size() == (size_t)kGroundRequestChunks) {
            net_.requestGround(want);
            want.chunks.clear();
        }
    }
    if (!want.chunks.empty()) net_.requestGround(want);
}

// The rules may have dug and built another ground than the map's before this player came. Their values say that they are
// done: from then on the revisions are asked for, and what differs, until every chunk is that of the server. Asked again
// every half a second, any of these packets can get lost.
void Game::awaitGround() {
    if (ground_.empty() || !screenGraph_.hasValues() || groundReady()) return;
    if (groundGoal_.empty()) {
        groundGoal_.assign((size_t)ground_.chunkCount(), std::nullopt);
        groundAskAt_ = time_;
    }
    if (time_ < groundAskAt_) return;
    groundAskAt_ = time_ + 0.5f;
    GroundRequestMsg want;
    if (std::ranges::any_of(groundGoal_, [](const auto& goal) { return !goal; })) net_.requestGround(want); // (empty: the revisions)
    for (size_t i = 0; i < groundGoal_.size(); ++i) {
        if (groundGoal_[i] && ground_.revision((int)i) != *groundGoal_[i]) want.chunks.push_back((uint16_t)i);
        if (want.chunks.size() == (size_t)kGroundRequestChunks || (i + 1 == groundGoal_.size() && !want.chunks.empty())) {
            net_.requestGround(want);
            want.chunks.clear();
        }
    }
}

bool Game::groundReady() const {
    if (ground_.empty()) return true;
    if (groundGoal_.empty()) return false;
    for (size_t i = 0; i < groundGoal_.size(); ++i) // (a newer one than told: dug since then)
        if (!groundGoal_[i] || (int32_t)(ground_.revision((int)i) - *groundGoal_[i]) < 0) return false;
    return groundPieces_.complete();
}

void Game::followGround() {
    size_t missing = 0;
    for (size_t i = 0; i < groundTold_.size(); ++i)
        missing += groundTold_[i] != 0 && (int32_t)(ground_.revision((int)i) - groundTold_[i]) < 0;
    // (a crater whose packet was lost is no other ground: that begins with an eighth of it)
    if (groundMissing_ > 0 || missing > groundTold_.size() / 8) groundMissing_ = missing > 0 ? std::max(groundMissing_, missing) : 0;
    const bool behind = awaitsMatch(); // the loading screen of the project
    const bool body = groundBodyShown_ && !ground_.empty() && (groundRelief_.replacing() || !groundRelief_.ready());
    const bool grows = groundBodyShown_ && !body && (screenGraph_.groundChanging() || (behind && screenGraph_.sceneBusy()));
    const bool loading = groundMissing_ > 0 || body || grows || behind;
    // The packets are the shortest part of it, the rock the longest
    float share = groundMissing_ > 0 ? 0.2f * (1 - (float)missing / (float)groundMissing_)
                  : body             ? 0.2f + 0.7f * groundRelief_.progress()
                  : grows            ? 0.9f
                  : behind           ? 0.0f
                                     : 1.0f;
    if (loading && groundLoading_) share = std::max(share, groundShare_);
    groundLoading_ = loading;
    groundShare_ = share;
}

void Game::onProps(const PropsMsg& msg) {
    const float half = (mode_ == Mode::Online ? (float)net_.pingMs() / 1000.0f : 0.0f) * 0.5f;
    const float lead = 0.25f + 2.0f * half; // s the own shove leads
    for (const PropsMsg::Prop& p : msg.props) {
        if (p.index >= props_.size() || props_.touchedAgo(p.index, ownId()) < lead) continue;
        const PropPose now = props_.pose(p.index);
        const PropPose target{p.position + p.velocity * half, p.rotation, p.velocity, p.spin};
        const float turned = std::abs(now.rotation.x * target.rotation.x + now.rotation.y * target.rotation.y +
                                      now.rotation.z * target.rotation.z + now.rotation.w * target.rotation.w);
        if (length(now.position - target.position) < 0.03f && turned > 0.9995f && length(now.velocity - target.velocity) < 0.2f)
            continue; // (the same: leave it running)
        // Draw it where it was a moment ago and let that glide away (the shift and the turn fade in drawProps)
        propShift_[p.index] = propShift_[p.index] + now.position - target.position;
        propTurn_[p.index] = normalize(propTurn_[p.index] * now.rotation * Quat{-target.rotation.x, -target.rotation.y,
                                                                               -target.rotation.z, target.rotation.w});
        if (length(propShift_[p.index]) > 4.0f) { // far off: jump
            propShift_[p.index] = {};
            propTurn_[p.index] = {};
        }
        props_.setPose(p.index, target);
    }
}

float Game::remoteLead() const {
    return std::min(0.1f + (mode_ == Mode::Online ? (float)net_.pingMs() / 1000.0f : 0.0f), 0.35f);
}

// Every frame: the own figure and the others (where they are on the server now, as for the vehicles) shove the loose
// objects; steps of 1/60 s like the server
void Game::updateProps(float dt) {
    if (props_.size() == 0) return;
    propMovers_.clear();
    // (a vehicle shoves with the box of its body, a figure as a cylinder)
    auto mover = [&](uint32_t id, const Vec3& feet, float yaw, uint8_t character, uint8_t figure) {
        const DriveRules* style = playStyles_.character(character).driveRules();
        const DriveRules  drive = style ? vehicleRules(*style, figure) : DriveRules{};
        return PropMover{.id = id, .feet = feet, .radius = style ? drive.bodyRadius : kPlayerRadius,
                         .height = style ? 1.4f : 1.8f, .yaw = yaw, .halfLength = style ? drive.bodyLength * 0.5f : 0.0f};
    };
    const PlayerState& own = player_.state();
    propMovers_.push_back(mover(ownId(), own.feet, own.yaw, own.character, own.figure));
    const float behind = remoteLead();
    for (const RemotePlayers::Shown& p : remotes_.shown()) {
        if (p.health <= 0) continue;
        const bool moved = playStyles_.character(p.character).driveRules() != nullptr; // (a vehicle already is)
        propMovers_.push_back(mover(p.id, moved ? p.feet : p.feet + Vec3{p.velocity.x, 0, p.velocity.z} * behind, p.yaw,
                                    p.character, p.figure));
    }
    for (const MatchView::Shown& m : match_.shown()) // (with its own body, like on the server)
        if (m.alive())
            propMovers_.push_back({.id = 0x10000u + m.id, .feet = m.feet, .radius = monsterDefOf(m.kind).radius,
                                   .height = monsterDefOf(m.kind).height});
    propTime_ = std::min(propTime_ + dt, 4.0f * kTickDt);
    while (propTime_ >= kTickDt) {
        propTime_ -= kTickDt;
        props_.step(propMovers_, kTickDt, false);
    }
    const float fade = std::exp(-8.0f * dt);
    for (size_t i = 0; i < props_.size(); ++i) {
        propShift_[i] = propShift_[i] * fade;
        propTurn_[i] = nlerp(Quat{}, propTurn_[i], fade);
    }
}

int Game::usableObject() const {
    constexpr float kReach = 2.5f; // m from the edge of the object (the server allows a bit more)
    const Vec3 body = player_.state().feet + Vec3{0, 0.9f, 0};
    int best = -1;
    float bestDistance = 1e9f;
    for (size_t i = 0; i < live_.objects().size(); ++i) {
        const LiveObject& object = live_.objects()[i];
        if (!object.usable || live_.hiddenNow((int)i)) continue;
        const float distance = length(body - object.center) - object.radius;
        if (distance < kReach && distance < bestDistance) best = (int)i, bestDistance = distance;
    }
    return best;
}

// Third person: behind the figure along the view direction, a bit above the head and over the shoulder if the camera
// says so; the cross in the middle aims along the view like in first person. Never below the terrain, and in a room it
// stops in front of the walls (boxes, shapes and structures of the map; trees not)
Camera Game::thirdPersonCamera(const Camera& firstPerson, const CameraStyle& style) const {
    constexpr float kWallGap = 0.3f; // m the camera keeps from a wall it would be behind
    const Vec3 forward = forwardFromYawPitch(firstPerson.yaw, firstPerson.pitch);
    const Vec3 right{std::cos(firstPerson.yaw), 0, std::sin(firstPerson.yaw)};
    const MoveObstacles obstacles = player_.obstacles();
    // From the head out to the shoulder, then backwards: each part only as far as nothing stands in its way
    auto reach = [&](const Vec3& from, const Vec3& to) {
        const float length = std::max(::length(to - from), 1e-3f);
        const float t = firstObstacleAlong(obstacles, from, to);
        return t >= 1.0f ? to : from + (to - from) * std::max(0.0f, t - kWallGap / length);
    };
    const Vec3 pivot = firstPerson.position + Vec3{0, style.height, 0};
    const Vec3 shoulder = style.shoulder != 0 ? reach(pivot, pivot + right * style.shoulder) : pivot;
    Camera c = firstPerson;
    c.position = reach(shoulder, shoulder - forward * style.distance);
    c.position.y = std::max(c.position.y, world_->terrain().heightAt(c.position.x, c.position.z) + 0.4f);
    if (style.shoulder != 0) {
        // Turned in a little: the middle of the picture (the cross) meets the gaze of the figure 25 m ahead, so what
        // is aimed at there is what a shot from the eyes hits
        constexpr float kAimMeets = 25.0f; // m
        const Vec3 to = firstPerson.position + forward * kAimMeets - c.position;
        c.yaw = std::atan2(to.x, -to.z);
        c.pitch = std::atan2(to.y, std::hypot(to.x, to.z));
    }
    return c;
}

float Game::lampReach(const Vec3& from, const Vec3& beam) const {
    // the walls and roofs near the own figure, then the ground in steps of 0.5 m (a beam lands on a slope)
    float reach = firstObstacleAlong(player_.obstacles(), from, from + beam * kLampRange) * kLampRange;
    const Terrain& terrain = world_->terrain();
    for (float s = 0.5f; s < reach; s += 0.5f) {
        const Vec3 p = from + beam * s;
        if (p.y < terrain.heightAt(p.x, p.z)) return s;
    }
    return reach;
}

void Game::uploadBuildingMesh() {
    MeshData mesh = scene_ ? sceneStatic_ : MeshData{};
    std::vector<ModelInstance> none; // (those with a model of their own are drawn per frame: MatchView)
    for (const StructureView& s : match_.structures())
        if (const StructureDef& def = structureDef(structureDefs_, s.kind); structureIsStatic(def))
            appendStructure(mesh, none, def, s, &world_->terrain(), {});
    renderer_.uploadBuildings(mesh);
}

void Game::finishWorldLoad(Clock& loadClock, const char* label) {
    const uint32_t seed = worldSeed_;
    wind_.reset(seed);
    // A world without a landscape is never drawn (FrameData::screenOnly): no ground is built for the renderer and
    // nothing is uploaded - what it holds (the world behind a title, the scene of the editor) stays unseen until the
    // next world with a landscape replaces it. The game keeps the flat World for the rules (heights, positions)
    const bool drawn = !worldSettings_.empty;
    TerrainData terrain = drawn ? world_->buildTerrainData() : TerrainData{};
    MeshData terrainShadow = drawn ? world_->buildTerrainShadowMesh() : MeshData{};
    // (no world: not even the models of the trees are grown - nothing would ever stand there)
    TreeData trees = worldSettings_.empty ? TreeData{} : buildTreeData(world_->trees(), world_->plants(), seed);
    std::vector<float> heights;
    for (const TreePlacement& t : trees.trees) heights.push_back(trees.models[t.model].height * t.scale);
    shownLand_ = land_;
    ambience_.reset(*world_, heights, land_.life);
    audio_.useLife(land_.life);
    treeFx_.reset(*world_, std::move(heights));
    combatFx_.reset(*world_);
    // Gathering spots: what the templates of the project say (none without such templates) – on a map in addition,
    // or only those placed there, as at the server (Server::loadMatch)
    resources_ = generateResources(*world_, gatherDefs_, scene_ ? scene_->resources(world_->terrain()) : std::vector<PlacedGather>{});
    resourceField_.reset(resources_.size());
    if (!resources_.empty()) {
        std::string kinds; // per template how many
        for (size_t k = 0; k < gatherDefs_.size(); ++k)
            if (const auto count = std::ranges::count_if(resources_, [&](const ResourceNode& n) { return n.kind == k; }))
                kinds += std::format("{}{} {}", kinds.empty() ? "" : ", ", gatherDefs_[k].name, count);
        logInfo("Gathering spots: {} ({})", resources_.size(), kinds);
    }
    std::vector<WaterSurface> waterSurfaces;
    MeshData water = drawn ? world_->buildWaterMesh(waterSurfaces) : MeshData{};
    // Bodies of water with position (for tests: aim --cam at them)
    for (const Lake& l : world_->terrain().water().lakes())
        if (!l.source) // spring pools and mountain lakes are named by the line of their river
            logInfo("Lake at ({:.0f}, {:.0f}), radius {:.0f} m, water level {:.1f} m, depth {:.0f} m", l.x, l.z, l.radius,
                    l.level, l.depth);
    for (const River& r : world_->terrain().water().rivers()) {
        static const char* kSourceNames[] = {"spring pot", "rock spring", "mountain lake", "waterfall"};
        logInfo("River {:.0f} m wide from ({:.0f}, {:.0f}) to ({:.0f}, {:.0f}), {} nodes, source: {} at ({:.0f}, {:.0f}), "
                "radius {:.0f} m",
                r.nodes.back().width, r.nodes.front().x, r.nodes.front().z, r.nodes.back().x, r.nodes.back().z,
                r.nodes.size(), kSourceNames[(int)r.source], r.sourceX, r.sourceZ, r.sourceRadius);
    }
    if (waterSurfaces.size() > 1) logInfo("Water: {} triangles", water.triangleCount());
    if (drawn) {
        renderer_.uploadWorld(terrain, terrainShadow, water, waterSurfaces);
        renderer_.showGround(!(scene_ && scene_->noGround));
        renderer_.uploadWaterfalls(world_->buildWaterfallMesh());
        renderer_.uploadTrees(trees);
    }
    // The details of the landscape from seed and terrain (custom maps get none: only what is placed stands there)
    const bool customMap = scene_ && scene_->terrainMode == Scene::TerrainMode::Custom;
    const MeshData props = customMap || !worldSettings_.generated() ? MeshData{} : buildProps(*world_, seed, landDetails(), gatherDefs_);
    if (drawn) renderer_.uploadProps(props);
    grassField_.reset(*world_, seed);
    grassField_.setGrowth({landLook_.def.grassDensity, landLook_.def.flowers});
    // (no landscape, a bare one, one without grass or a map without a ground: no blade anywhere)
    if (!worldSettings_.generated() || !worldSettings_.grass || (scene_ && scene_->noGround))
        grassField_.setBare({GrassBare{.halfWidth = Terrain::kHalfSize, .halfLength = Terrain::kHalfSize}});
    else
        grassField_.setBare(scene_ ? scene_->grassBare(world_->terrain()) : std::vector<GrassBare>{}); // (roads, floors)
    buildCamps();
    logInfo("{} (seed {}): {} trees ({} models, {} triangles), props {} triangles, terrain up to {:.0f} km, "
            "loaded in {:.0f} ms",
            label, seed, world_->trees().size(), trees.models.size(), trees.mesh.triangleCount(),
            props.triangleCount(), Terrain::kHalfSize / 1000.0f, loadClock.tick() * 1000.0f);
}

void Game::startLocal(const std::filesystem::path* worldDir, uint32_t seedIfNew, const WorldSettings& settings) {
    menuMessage_.clear();
    items_.reset(); // a world without a project: no items, no races, no recipes, no gathering spots
    useItems(nullptr);
    races_.reset();
    useRaces(nullptr);
    figures_.reset();
    useFigures(nullptr);
    factions_.reset();
    useFactions(nullptr);
    recipes_.clear();
    gatherDefs_.clear();
    playStyles_ = {}; // characters and cameras only come with the content of a server
    setProjectTexts({});
    cameraGraphs_.clear();
    characterGraphs_.clear();
    if (nameInput_.empty()) nameInput_ = systemPlayerName();
    // Open a saved world (locks it: meanwhile nobody else plays it, not even a server)
    localStore_.reset();
    uint32_t seed = options_.seed.value_or(kLocalSeed);
    WorldSettings worldSettings;
    std::optional<PlayerRecord> record;
    // --project: its landscape or map alone, without its rules (a test picture of a place) - as a world has it that is
    // created with these settings; without a project a flat bare ground
    std::string note;
    const std::string shown = worldDir ? std::string() : options_.project;
    const Project project = Project::ofWorld(shown, worldDir ? std::vector<MatchSetting>{} : options_.settings, note);
    if (!shown.empty()) logInfo("{}", note);
    shownProject_ = shown;
    shownSettings_ = worldDir ? std::vector<MatchSetting>{} : options_.settings;
    if (worldDir) {
        auto store = std::make_unique<WorldStore>();
        std::string error;
        if (!store->open(*worldDir, seedIfNew, settings, error, newWorldProject_)) {
            menuMessage_ = trf("The world cannot be opened: {}", trText(error));
            menuMessageIsError_ = true;
            return;
        }
        seed = store->seed();
        worldSettings = store->settings();
        if (worldSettings.isMatch()) { // a match only exists on the server: start one inside the game
            store.reset();             // releases the world for it
            startHosting(*worldDir, seed, worldSettings, true);
            return;
        }
        record = store->loadPlayer(playerKey_);
        localStore_ = std::move(store);
    }
    loadScreen({}, nullptr); // (from here on it is a landscape alone: the screen of the package "Standard"; a
                             // match gets its own from its server)
    plants_ = Project::plantCatalogOf(project.templates); // (what grows there and stands on its map)
    std::optional<Scene> scene;
    const std::string sceneName = worldDir || !options_.sceneName.empty() ? (worldDir ? std::string() : options_.sceneName) : project.map;
    auto showGround = [&](const Scene* map) {
        loadGround(project.templates, project.groundLandscape(map), [&](const std::string& name) { return projectImage(project, name); });
    };
    if (!sceneName.empty()) { // --scene: from the editor, or the map of the project
        std::string error;
        scene = loadSceneNamed(sceneName, error, options_.project); // (--project: its scenes first)
        if (!scene) {
            menuMessage_ = trf("The scene \"{}\" cannot be opened: {}", sceneName, trText(error));
            menuMessageIsError_ = true;
            logInfo("{}", menuMessage_);
            if (!world_) loadBareWorld(); // (the code of the menu counts on there being one)
            return;
        }
        project.takeStandIns(*scene); // (as a server does)
        worldSettings = project.worldSettings(worldSettings, &*scene); // (its landscape and weather)
        useLandscape(project.templates, project.groundLandscape(&*scene), project.name);
        worldSettings.areaMeters = 0; // (alone: no player area - a map ends where it ends - and no sides)
        worldSettings.factions = false;
        const float hours = scene->hours;
        showGround(&*scene);
        loadScene(std::move(*scene), worldSettings);
        loadSceneMaterials();
        loadSceneModels();
        WorldClock day;
        day.setWorld(worldSettings);
        localClock_ = clockAtHours(hours, 0.5f, day); // time of day of the scene; --time etc. apply on top
        applyClockOptions(localClock_);
    } else {
        // The landscape of the project from the seed: no player area, no sides (those belong to a match)
        worldSettings = project.worldSettings(worldSettings);
        useLandscape(project.templates, project.groundLandscape(), project.name);
        worldSettings.areaMeters = 0;
        worldSettings.factions = false;
        showGround(nullptr);
        loadWorld(seed, worldSettings);
    }

    // Start point: --pos, otherwise the saved position (with the same faction, as online), otherwise the start place
    // of the landscape as on a server (scene: its spawn point, otherwise the middle)
    const Vec3 start = defaultStart(*world_);
    PlayerState spawn = scene_ ? spawnPlayerState(*world_, 0, 0, 0) : spawnPlayerState(*world_, start.x, start.z - 4, 0);
    Vec3 sceneFeet;
    float sceneYaw = 0;
    if (scene_ && sceneSpawn(*scene_, world_->terrain(), sceneFeet, sceneYaw)) {
        spawn = spawnPlayerState(*world_, sceneFeet.x, sceneFeet.z, sceneYaw);
        spawn.feet.y = std::max(spawn.feet.y, sceneFeet.y); // (a spawn point on a floor of the map: on it)
    }
    if (options_.hasSpawn) {
        spawn = spawnPlayerState(*world_, options_.spawnX, options_.spawnZ, radians(options_.yawDegrees),
                                 radians(options_.pitchDegrees));
        spawn.feet.y = std::max(spawn.feet.y, options_.spawnY);
    }
    else if (record && record->hasPosition) {
        Vec3 p = record->feet;
        world_->resolveCollision(p, 0.5f);
        spawn = spawnPlayerState(*world_, p.x, p.z, record->yaw);
        spawn.feet.y = std::max(spawn.feet.y, p.y); // (it stood on a floor of the map)
    }
    player_.reset(spawn, false);
    // The race belongs to the save state (as online): whoever has been in this world before stays what they were
    player_.setRace(record ? record->race : offeredRace(race_));
    actions_.reset(false);
    inventory_.reset(record ? record->inventory : starterInventory());
    localEarlierPlay_ = record ? record->playSeconds : 0.0;
    localFirstSeen_ = record && !record->firstSeen.empty() ? record->firstSeen : localTimestamp();
    applyEquipOption();
    character_.reset();
    remotes_.clear();
    notices_.clear();
    felling_.reset(world_->trees().size());
    if (localStore_) // felled trees keep growing back where they stood last time
        for (const Felling::FelledTree& f : localStore_->loadFelled(world_->trees().size()))
            felling_.restoreFelled(f.tree, f.regrowIn, now_);
    treeFx_.clear();
    fellingShown_ = felling_.revision();
    // Clock: saved time of day and weather of the world; test options (--time ...) apply on top
    if (localStore_) {
        localClock_ = localStore_->loadClock(worldSettings);
        applyClockOptions(localClock_);
    }
    localClock_.setWorld(worldSettings);
    clock_ = localClock_;
    swing_ = -1;
    mode_ = Mode::Local;
    combatFx_.clear();
    vehicleFx_.clear();
    audio_.resetTracking();
    player_.setFlying(options_.fly);
    shake_ = 0;
    ownHealth_ = ownMaxHealth(); // the exact state comes with the first (local) snapshot
    hasCombatState_ = false;
    hurtAt_ = hitAt_ = -100;
    lastHealth_.clear();
    startLocalTicks();
    screen_ = Screen::Playing;
    playingSince_ = localSavedAt_ = time_;
    if (localStore_ && !record) saveLocal(); // new world or new in this world: create right away
    if (!options_.showMenu) window_.setMouseCaptured(true); // --menu: test runs show the pause menu
    if (options_.character) openCharacter();
    const std::string title = localStore_ ? std::format("best3dgame  —  {}", worldDisplayName(localStore_->dir()))
                              : scene_    ? trf("best3dgame  —  scene {}", scene_->name)
                                          : std::string(tr("best3dgame  —  local game"));
    window_.setTitle(windowTitle(title).c_str());
    if (localStore_)
        logInfo("Single-player world \"{}\" (seed {}): {}", worldDisplayName(localStore_->dir()), seed,
                record ? std::format("save state loaded, position ({:.0f}, {:.0f})", spawn.feet.x, spawn.feet.z)
                       : std::string("new in this world"));
}

void Game::applyClockOptions(WorldClock& clock) const {
    const GameOptions& o = options_;
    if (o.timeHours >= 0 || o.moonPhase >= 0)
        clock = clockAtHours(o.timeHours >= 0 ? o.timeHours : clock.hours(), o.moonPhase >= 0 ? o.moonPhase : clock.moonPhase,
                             clock);
    if (o.clouds >= -1) clock.clouds = o.clouds < 0 ? -1.0f : std::min(o.clouds, 1.0f);
    if (o.cirrus >= -1) clock.cirrus = o.cirrus < 0 ? -1.0f : std::min(o.cirrus, 1.0f);
    if (o.wind >= -1) clock.wind = o.wind < 0 ? -1.0f : std::min(o.wind, 1.0f);
    if (o.rain >= -1) clock.rain = o.rain < 0 ? -1.0f : std::min(o.rain, 1.0f);
    if (o.mist >= -1) clock.mist = o.mist < 0 ? -1.0f : std::min(o.mist, 1.0f);
}

void Game::saveLocal() {
    if (!localStore_ || mode_ != Mode::Local) return;
    const PlayerState& s = player_.state();
    const PlayerRecord record{
        .name = nameInput_,
        .race = player_.race(),
        .hasPosition = true,
        .feet = s.feet,
        .yaw = s.yaw,
        .inventory = inventory_.view(),
        .playSeconds = localEarlierPlay_ + (time_ - playingSince_),
        .firstSeen = localFirstSeen_,
        .lastSeen = localTimestamp(),
    };
    std::string error;
    bool ok = localStore_->savePlayer(playerKey_, record, error);
    ok = ok && localStore_->saveFelled(felling_.felledTrees(now_), world_->trees().size(), error);
    ok = ok && localStore_->saveClock(localClock_, error);
    if (!ok) logInfo("ERROR saving the world: {}", error);
    localSavedAt_ = time_;
}

void Game::startOnline(const std::string& address) {
    if (const uint64_t lobby = Online::parseLobby(address)) return joinLobby(lobby);
    menuMessage_.clear();
    if (nameInput_.empty()) nameInput_ = systemPlayerName();
    maxFpsInput_ = maxFps_ > 0 ? std::format("{}", maxFps_) : std::string();
    saveSettings();

    // (the screen comes with the content of the server: that of its project. Until
    // then there is none, and nothing of another project is loaded for a world that does not play it)
    screenGraph_.clear();
    screen_ = Screen::Connecting;
    bool worldComing = !title_ && !embedded_ && !preparedWorld_;
    if (std::string note; worldComing && !menuProject_.empty()) { // (unknown: a server joined says it later)
        const Project project = Project::forName(menuProject_, note);
        worldComing = project.showsLand();
    }
    if (worldComing) connectPending_ = address;
    else connectNow(address);
}

void Game::connectNow(const std::string& address) {
    if (options_.hasSpawn) net_.requestSpawn(options_.spawnX, options_.spawnZ, radians(options_.yawDegrees), options_.spawnY);
    net_.setOwnServer(host_.isRunning());
    if (!net_.connect(address, nameInput_, playerKey_, race_, faction_, now_)) {
        host_.stop();
        online_.leave();
        hostSolo_ = false;
        menuMessage_ = trText(net_.error()); // packed text from the network code (core/Text.h)
        menuMessageIsError_ = true;
        screen_ = Screen::MainMenu;
        if (title_ && titleWorld_ && worldSettings_.empty) loadTitleWorld(); // (the picture behind the title)
    }
}

// A friend's match (platform/Online.h): first the service lets us in, then it is joined like any other server
void Game::joinLobby(uint64_t lobby) {
    if (!online_.running()) {
        menuMessage_ = tr("The service for playing with friends is not running.");
        menuMessageIsError_ = true;
        return;
    }
    online_.join(lobby);
    menuMessage_ = tr("Joining your friend ...");
    menuMessageIsError_ = false;
}

void Game::updateOnline() {
    if (!online_.running()) return;
    online_.update(uiTime_);
    if (host_.isRunning() && !hostSolo_) {
        const Server::Announced match = host_.announced();
        online_.offer(match.match, match.open);
    } else {
        online_.offer(std::nullopt, false);
    }
    // An invitation taken in the service itself: also out of a running match (it is saved)
    uint64_t wanted = online_.takeRequested();
    if (options_.joinLobby != 0 && screen_ == Screen::MainMenu) wanted = std::exchange(options_.joinLobby, 0);
    if (wanted != 0) {
        if (screen_ != Screen::MainMenu) leaveSession({}, false);
        joinLobby(wanted);
    }
    if (online_.joining() && screen_ != Screen::MainMenu) online_.leave(); // (the player started something else meanwhile)
    if (const std::optional<Online::Joined> joined = online_.takeJoined(titleProject_)) {
        if (joined->problem.empty()) return startOnline(joined->address);
        menuMessage_ = trText(joined->problem);
        menuMessageIsError_ = true;
    }
}

void Game::fillFriendsFrame(ScreenGraph::Frame& frame) {
    screenFriends_.clear();
    screenFriendIds_.clear();
    if (uiTime_ - friendsAskedAt_ < 0.5f)
        for (const Online::Friend& f : online_.friends()) {
            screenFriends_.push_back({f.name, f.playing, f.invited});
            screenFriendIds_.push_back(f.id);
        }
    frame.friends = screenFriends_;
    frame.friendsKnown = online_.running();
    frame.canInvite = online_.canInvite();
}

void Game::takeFriendRequests(ScreenGraph& graph) {
    if (graph.takeFriendsAsked()) friendsAskedAt_ = uiTime_;
    if (const std::optional<int> place = graph.takeInvite(); place && *place >= 1 && *place <= (int)screenFriendIds_.size())
        online_.invite(screenFriendIds_[(size_t)*place - 1]);
}

void Game::openWorlds(WorldsPurpose purpose) {
    menuMessage_.clear();
    worldsPurpose_ = purpose;
    worlds_ = WorldStore::list(hostedWorldsDir());
    // Last played first (timestamps are sortable as text), never played ones afterwards by name
    std::ranges::stable_sort(worlds_, std::ranges::greater{}, &WorldInfo::lastPlayed);
    worldLines_.clear();
    for (const WorldInfo& world : worlds_) worldLines_.push_back(worldSummary(world));
    worldsPage_ = 0;
    menuProject_ = worlds_.empty() ? std::string() : std::string(projectOfWorld(worlds_[0].settings, worlds_[0].project));
    screen_ = Screen::Worlds; // focus jumps to the first row: the last played world
}

void Game::openNewWorld() {
    menuMessage_.clear();
    newWorldName_.clear();
    newWorldSeed_.clear();
    newWorldSettings_ = {};
    newWorldSettings_.mode = 1; // a new world plays a project
    // Projects to choose from (a match): the built-in example and those from the editor
    projectChoices_.clear();
    for (const ExampleProject& example : exampleProjects()) projectChoices_.push_back(example.name);
    for (const std::string& name : listProjects())
        if (!findExample(name)) projectChoices_.push_back(name);
    if (projectChoices_.empty()) projectChoices_.emplace_back(); // (no project at all: a bare ground)
    projectGrounds_.clear();
    projectSettings_.clear();
    newWorldOptionsOf_ = "\n"; // (no project: the page takes the standards of the one chosen)
    // Nothing chosen yet: the first project of the main menu - the one played last, own ones before the examples
    if (std::ranges::find(projectChoices_, newWorldProject_) == projectChoices_.end()) {
        if (!art_.fresh()) art_.refresh(renderer_, WorldStore::list(hostedWorldsDir()));
        const auto first = std::ranges::find_first_of(art_.projects(), projectChoices_);
        newWorldProject_ = first != art_.projects().end() ? *first : projectChoices_.front();
    }
    for (const std::string& name : projectChoices_) {
        std::string note;
        Project project = Project::forName(name, note);
        // Does the seed make its world? Without a map its landscape comes from it (a map has a seed of its own)
        projectGrounds_.push_back({project.map, project.landscapeFromSeed(), !project.hasWorld()});
        projectSettings_.push_back(std::move(project.settings));
    }
    screen_ = Screen::NewWorld;
}

void Game::playWorld(const WorldInfo& world) {
    menuProject_ = projectOfWorld(world.settings, world.project);
    if (worldsPurpose_ == WorldsPurpose::Host) startHosting(world.dir, world.seed);
    else startLocal(&world.dir);
}

void Game::createWorld() {
    const std::string name(trimmed(newWorldName_));
    std::string error;
    uint32_t seed = 0;
    const std::filesystem::path dir = hostedWorldsDir() / pathFromUtf8(name);
    if (!checkWorldName(name, error)) {
        menuMessage_ = trText(error);
    } else if (std::error_code ec; std::filesystem::exists(dir, ec)) {
        menuMessage_ = trf("The world \"{}\" already exists - take another name or choose it in the list.", name);
    } else if (!parseSeed(newWorldSeed_, seed)) {
        menuMessage_ = tr("The seed must be a number from 0 to 4294967295 (empty = random).");
    } else {
        // What was chosen for the settings of the project (the page keeps newWorldOptions_ for the chosen one)
        newWorldSettings_.match.clear();
        const auto project = std::ranges::find(projectChoices_, newWorldProject_);
        if (newWorldSettings_.isMatch() && project != projectChoices_.end() && newWorldOptionsOf_ == *project) {
            const std::vector<ProjectSetting>& settings = projectSettings_[(size_t)(project - projectChoices_.begin())];
            for (size_t i = 0; i < settings.size() && i < newWorldOptions_.size(); ++i)
                newWorldSettings_.match.push_back({settings[i].name, settings[i].options[(size_t)newWorldOptions_[i]].value});
        }
        if (worldsPurpose_ == WorldsPurpose::Host) startHosting(dir, seed, newWorldSettings_);
        else startLocal(&dir, seed, newWorldSettings_);
        return;
    }
    menuMessageIsError_ = true;
}

void Game::startHosting(const std::filesystem::path& worldDir, uint32_t seedIfNew, const WorldSettings& settings,
                        bool solo) {
    menuMessage_.clear();
    if (nameInput_.empty()) nameInput_ = systemPlayerName();

    // Name (≤ 20 B) and world (≤ 24 B) fit together into the 64 B for the server name
    ServerConfig config{
        .port = kDefaultPort,
        .maxPlayers = 8,
        .name = solo ? trf("Single game · {}", worldDisplayName(worldDir))
                     : trf("Game of {} · {}", nameInput_, worldDisplayName(worldDir)),
        .hostName = nameInput_,
        .joinable = !solo, // (a world started alone: others can join once its rules say so - node "Let others join")
        .shutdownMessage = trKey("The host ended the game."), // the clients translate it
        .consoleHelp = false,
        .ai = aiChat_,
        .random = options_.random,
        .tryScene = options_.tryScene,
    };
    // Felled trees and the save states of the friends stay saved in the world. If the port is taken (e.g. a server is
    // already running), try the next of the released ports
    std::string error;
    bool started = false;
    for (int i = 0; i < 20 && !started; ++i) {
        config.port = (uint16_t)(kDefaultPort + i);
        started = host_.start(worldDir, seedIfNew, settings, config, error, newWorldProject_);
    }
    if (!started) {
        menuMessage_ = trf("{} not possible: {}", solo ? tr("Starting") : tr("Hosting"), trText(error));
        menuMessageIsError_ = true;
        return;
    }
    options_.tryScene.clear(); // (only the first world: whoever then opens one of their own plays that)
    hostSolo_ = solo;
    hostAddresses_ = solo ? LocalAddresses{} : localAddresses();
    logInfo("World \"{}\" {} on port {} | home network {} | IPv6 {}", host_.worldName(), solo ? "as a single-player game" : "hosted",
            host_.port(),
            hostAddresses_.ipv4.empty() ? "-" : hostAddresses_.ipv4,
            hostAddresses_.ipv6.empty() ? "-" : hostAddresses_.ipv6);
    startOnline(std::format("127.0.0.1:{}", host_.port()));
}

void Game::leaveSession(std::string message, bool isError) {
    SlowPart part("leaving: the local world");
    saveLocal(); // single player: secure the save state and release the world
    localStore_.reset();
    items_.reset(); // (menus: no items, no races)
    useItems(nullptr);
    races_.reset();
    useRaces(nullptr);
    figures_.reset();
    useFigures(nullptr);
    factions_.reset();
    useFactions(nullptr);
    part.next("leaving: sounds");
    audio_.useProjectSounds({});
    part.next("leaving: the title");
    // A title with a landscape shows one behind it again: a world without one is no picture for it
    if (title_ && titleWorld_ && worldSettings_.empty) loadTitleWorld();
    titleGraph_.menuOpened(); // (a title screen begins on its first page again)
    // ... with its images: the match put those of its content into the renderer
    // (those of a match left while it loaded are half on the GPU: uploading anew lets go of them)
    if (screenSpritesWait_ && screenSprites_.key() != spritesInRenderer_) spritesInRenderer_ = 0;
    screenSpritesWait_ = false;
    if (title_) uploadSprites(titleSprites_);
    renderer_.dropStagedScreenSprites();
    screenSprites_ = {}; // (its images go with the match, and the block of the server they are read from)
    recipes_.clear();
    gatherDefs_.clear();
    if (!title_ && !embedded_) loadBareWorld(); // the engine's menu shows none: let go of the world of the match
    art_.outdate();                             // (the world played last may be another one now)
    connectPending_.reset();
    part.next("leaving: the ground");
    abandonJoining();
    ground_ = {}; // (the body of its ground goes with the match)
    groundLook_ = {};
    groundGoal_.clear();
    groundTold_.clear(), groundMissing_ = 0, groundPieces_.clear(), pieceMotion_.clear();
    player_.setGround(nullptr);
    groundRelief_.clear();
    renderer_.releaseGroundInDepth();
    groundBodyShown_ = screenRan_ = false;
    modelsAhead_.reset();
    part.next("leaving: the network");
    if (mode_ == Mode::Online || screen_ == Screen::Connecting) net_.disconnect();
    part.next("leaving: the own server");
    host_.stop(); // after signing off: saves and sends the remaining players away with a message
    online_.leave();
    online_.offer(std::nullopt, false);
    part.next("leaving: the rest");
    hostSolo_ = false;
    pauseShown_ = false;
    match_.clear();
    resetChat();
    remotes_.clear();
    notices_.clear();
    setProjectTexts({});
    character_.reset();
    mode_ = Mode::Local;
    screen_ = Screen::MainMenu;
    window_.setMouseCaptured(false);
    window_.setTitle(programName().c_str());
    menuMessage_ = std::move(message);
    menuMessageIsError_ = isError;
}

void Game::notify(std::string text, uint32_t color) {
    if (text.empty()) return; // (the project says nothing about it: core/Text.h ProjectText)
    notices_.push_back({std::move(text), time_ + 6.0f, color});
    if (notices_.size() > 6) notices_.erase(notices_.begin());
}

struct Game::MatchContent {
    ContentPack                  pack;
    std::optional<Scene>         map;
    std::string                  wrong, problem; // why the match cannot be joined (packed English text, core/Text.h)
    std::vector<AssetTemplate>   templates;
    PlayStyles                   styles;
    GameAudio::Sounds            sounds;
    std::optional<ScreenSprites> sprites;
    std::unordered_map<std::string, std::shared_ptr<const Scene>> scenes; // (Game::contentScenes_)
};

struct Game::Joining {
    std::vector<ServerMessage>                messages; // the welcome first
    std::future<std::unique_ptr<MatchContent>> content;
};

void Game::abandonJoining() {
    // The end of a std::async future waits for its thread: kept until it is done, the window does not stand still
    std::erase_if(abandoned_, [](const std::shared_ptr<Joining>& j) {
        return j->content.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
    });
    if (joining_) abandoned_.push_back(std::move(joining_));
    joining_.reset();
}

// Everything of a match that is only computing and reading files: it touches nothing of the game
std::unique_ptr<Game::MatchContent> Game::unpackMatch(std::shared_ptr<const std::vector<uint8_t>> block, int imageLimit,
                                                      uint32_t number, ScreenSprites known) {
    const std::vector<uint8_t>& content = *block;
    auto made = std::make_unique<MatchContent>();
    ContentPack& pack = made->pack;
    std::optional<Scene>& map = made->map;
    std::string& problem = made->problem;
    if (!content.empty() && !unpackContent(content, pack)) problem = trKey("unknown format");
    std::shared_ptr<const Project> own; // ... the copy of the project here, of an installed one
    if (problem.empty() && pack.installed()) { // (a project every player has: map and files are ours)
        made->wrong = takeInstalledContent(pack, map, own);
        if (!made->wrong.empty()) return made;
    } else if (problem.empty() && !pack.scene.empty()) {
        map = Scene::parse(pack.scene, pack.heights, problem);
        if (!map && problem.empty()) problem = trKey("the map is unreadable");
    }
    if (!problem.empty()) return made;
    writeContentModels(pack, number);
    for (const ContentPack::File& file : pack.files)
        if (std::string error; file.name.starts_with(kSceneFile)) {
            std::optional<Scene> scene = Scene::parse({(const char*)file.bytes.data(), file.bytes.size()}, {}, error);
            if (scene) made->scenes[file.name.substr(kSceneFile.size())] = std::make_shared<const Scene>(std::move(*scene));
            else logInfo("Content of the server: the scene \"{}\" is not readable: {}", file.name.substr(kSceneFile.size()), error);
        }
    Project::parseTemplates(pack.templates, made->templates, problem);
    made->styles = parsePlayStyles(pack.rules, Project::templateTableOf(made->templates)); // (rules/PlayStyle.h)
    std::vector<std::pair<std::string, std::span<const uint8_t>>> sounds; // (folder "sounds" of the project)
    for (const ContentPack::File& file : pack.files)
        if (isSoundFileName(file.name)) sounds.emplace_back(file.name, file.bytes);
    made->sounds = GameAudio::decodeSounds(sounds);
    // The images of the screen rune (they came with the content) and its disc (a map in 2D draws its level of pictures
    // in the same atlas: the built-in looks go in with them)
    const bool flat = map && map->flat;
    if (!made->styles.screen.empty() || flat) {
        // (not the images only a material names: they are textures of the surfaces, not pictures of the screen)
        std::vector<std::string> ofMaterials;
        if (!flat) {
            const std::vector<std::string> drawn = screenImageNames(made->styles.screen);
            for (const MaterialDef& material : Project::materialDefsOf(made->templates))
                for (const std::string& file : material.images())
                    if (std::ranges::find(drawn, file) == drawn.end()) ofMaterials.push_back(file);
        }
        made->sprites.emplace().build(pack, flat, ofMaterials, imageLimit, &known);
        // (pictures are read again from where they came: the own copy of the project, or the block of the server)
        if (pack.installed()) {
            made->sprites->reloadFrom([own](const std::string& file) { return projectImage(*own, file); });
        } else {
            made->sprites->reloadFrom([block](const std::string& file) {
                const std::span<const uint8_t> bytes = contentFile(*block, file);
                return std::vector<uint8_t>(bytes.begin(), bytes.end());
            });
        }
        if (map && map->flat) made->sprites->keep(groundImageNames(map->ground));
        for (const auto& [name, scene] : made->scenes)
            if (scene->flat) made->sprites->keep(groundImageNames(scene->ground));
    }
    return made;
}

// Enemies, structures, items, recipes and gathering spots of the match: what its templates say (a project without
// items and a server without content have none: an empty project gets nothing of another one)
void Game::takeCatalogs(const Scene* map) {
    const std::vector<AssetTemplate>& templates = matchTemplates_;
    monsterDefs_.assign(1, MonsterDef{});
    structureDefs_.clear();
    if (!templates.empty()) {
        monsterDefs_ = Project::monsterDefsOf(templates);
        structureDefs_ = Project::structureDefsOf(templates);
    }
    items_ = net_.content().empty() ? nullptr : Project::itemCatalogOf(templates);
    useItems(items_);
    races_ = Project::raceCatalogOf(templates);
    useRaces(races_);
    figures_ = Project::figureCatalogOf(templates);
    useFigures(figures_);
    factions_ = Project::factionCatalogOf(templates, map);
    useFactions(factions_);
    recipes_ = Project::recipesOf(templates);
    gatherDefs_ = Project::gatherDefsOf(templates);
}

// Values of templates changed in the running match (Server::changeTemplates): the own copy of them, what is made of
// it, and the runes and scripts of the characters, cameras and the screen
void Game::onTemplates(const TemplatesMsg& msg) {
    if (msg.revision > templatesKnown_) {
        Clock clock;
        std::vector<TemplateChange> changes;
        for (const TemplatesMsg::Value& v : msg.values)
            if (v.index < matchTemplates_.size()) changes.push_back({matchTemplates_[v.index].name, v.property, v.value, v.text});
        templatesKnown_ = msg.revision;
        if (applyTemplateChanges(matchTemplates_, changes)) {
            takeCatalogs(scene_ ? &*scene_ : nullptr);
            giveModelNumbers();
            if (world_) buildCamps();
            matchTable_ = Project::templateTableOf(matchTemplates_);
            playStyles_.screen.graph.templates = matchTable_;
            characterGraphs_.setTemplates(matchTable_);
            cameraGraphs_.setTemplates(matchTable_);
            screenGraph_.setTemplates(matchTable_);
            logInfo("Templates: {} values changed in the running match, in {:.1f} ms", changes.size(), clock.tick() * 1000.0f);
        }
    }
    net_.sendTemplatesKnown(templatesKnown_);
}

void Game::changeTemplates(std::span<const TemplateChange> changes, const std::shared_ptr<const TemplateTable>& now) {
    host_.changeTemplates(changes);
    titleTable_ = now;
    if (title_) titleGraph_.setTemplates(now);
}

bool Game::hasFile(const std::string& name) const {
    return (screen_ == Screen::Playing ? screenSprites_ : titleSprites_).find(name) ||
           std::ranges::find(contentModelNames_, name) != contentModelNames_.end();
}

void Game::serverLine(std::string line) {
    if (host_.isRunning()) host_.consoleLine(std::move(line));
    else logInfo("Server line \"{}\": no server of its own is running", line);
}

void Game::updateNetwork(double now) {
    const auto status = net_.status();
    if (status != NetClient::Status::Connecting && status != NetClient::Status::Connected) return;

    std::vector<ServerMessage> messages;
    net_.update(now, messages);
    // Pictures of test runs wait for the content: the same command gives the same picture
    const bool waitForContent = options_.maxFrames > 0 && !options_.screenshotPath.empty();
    std::unique_ptr<MatchContent> unpacked;
    if (joining_) {
        std::ranges::move(messages, std::back_inserter(joining_->messages));
        messages.clear();
        // (a server that is gone meanwhile: the status is no longer asked once it has failed)
        if (net_.status() == NetClient::Status::Failed) {
            logInfo("Network: {}", plainText(net_.error()));
            leaveSession(trText(net_.error()), true);
            return;
        }
        if (joining_->content.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        unpacked = joining_->content.get();
        messages = std::move(joining_->messages);
        joining_.reset();
    }

    for (ServerMessage& message : messages) {
        if (auto* welcome = std::get_if<WelcomeMsg>(&message)) {
            // Content from the server (net/Content.h): templates of the project and, if it has one, the map
            if (!unpacked) {
                auto work = std::async(std::launch::async, unpackMatch, net_.sharedContent(), renderer_.imageLimit(), ++lastJoin,
                                       titleSprites_);
                if (waitForContent) unpacked = work.get();
                else {
                    joining_ = std::make_shared<Joining>();
                    joining_->content = std::move(work);
                    for (size_t i = (size_t)(&message - messages.data()); i < messages.size(); ++i)
                        joining_->messages.push_back(std::move(messages[i]));
                    return;
                }
            }
            screenRan_ = groundBodyShown_ = false; // (of the match before, also on an unchanged world)
            if (!unpacked->wrong.empty()) {
                leaveSession(trText(unpacked->wrong), true);
                return;
            }
            if (!unpacked->problem.empty()) {
                logInfo("Content of the server not readable: {}", unpacked->problem);
                leaveSession(trText(packText("The content of the server cannot be read ({}).", TrArg{unpacked->problem})), true);
                return;
            }
            ContentPack& pack = unpacked->pack;
            std::optional<Scene>& map = unpacked->map;
            playedProject_ = pack.project;
            keptValues_.reset(); // (the title may have read them before a match changed them)
            shownProject_ = welcome->world.isMatch() ? welcome->project : std::string();
            shownSettings_.clear();
            for (size_t at = 0; at < pack.settings.size();) { // lines NAME=NUMBER
                const size_t end = std::min(pack.settings.find('\n', at), pack.settings.size());
                const std::string line = pack.settings.substr(at, end - at);
                if (const size_t equals = line.rfind('='); equals != std::string::npos)
                    shownSettings_.push_back({line.substr(0, equals), std::atof(line.c_str() + equals + 1)});
                at = end + 1;
            }
            matchTemplates_ = std::move(unpacked->templates);
            matchTable_ = Project::templateTableOf(matchTemplates_);
            templatesKnown_ = 0;
            const std::vector<AssetTemplate>& templates = matchTemplates_;
            takeCatalogs(map ? &*map : nullptr);
            plants_ = Project::plantCatalogOf(templates); // (before the world: it grows from them)
            useLandscape(templates, pack.landscape, {}); // (the model files come with the content)
            if (world_) buildCamps(); // (the banners have the colors of the factions of the project)
            templateModelFiles_ = Project::modelFilesOf(templates);
            playerRigs_ = {};
            for (const auto& t : templates) {
                if (t.base != "figure" || playerRigs_.byPick.size() >= kMaxFigures) continue;
                auto it = std::ranges::find(templateModelFiles_, t.text("model"));
                int source = it == templateModelFiles_.end() ? -1 : (int)(it - templateModelFiles_.begin());
                playerRigs_.byPick.push_back(source);
                if (t.value("default") && source >= 0) playerRigs_.fallback = source;
            }
            SlowPart part("joining: sounds");
            audio_.useProjectSounds(std::move(unpacked->sounds));
            // The materials the shapes of the map are covered with and the model files name - their images came
            // with the content -, then the models: they take the images of those materials from here
            std::vector<std::string> named;
            if (map && !map->flat) named = map->materialNames();
            for (const ContentPack::File& file : pack.files)
                if (isModelFileName(file.name))
                    for (std::string& name : gltfMaterialNames({(const char*)file.bytes.data(), file.bytes.size()}))
                        if (std::ranges::find(named, name) == named.end()) named.push_back(std::move(name));
            const ImageSource sent = [&](const std::string& name) {
                for (const ContentPack::File& file : pack.files)
                    if (file.name == name) return file.bytes;
                return std::vector<uint8_t>();
            };
            part.next("joining: materials");
            loadMaterials(templates, named, sent);
            part.next("joining: ground");
            if (map ? !map->flat : !welcome->world.empty) loadGround(templates, pack.landscape, sent);
            part.next("joining: models");
            if (!map) loadProjectModels(pack, nullptr);
            part.next("joining: rules of figures and cameras");
            contentScenes_ = std::move(unpacked->scenes);
            playStyles_ = std::move(unpacked->styles); // characters and cameras of the match (rules/PlayStyle.h)
            setProjectTexts(playStyles_.texts);
            remotes_.setStyles(&playStyles_); // (the health bars of the others: their characters)
            cameraGraphs_.load(playStyles_);
            std::vector<std::string> report;
            characterGraphs_.load(playStyles_, &report);
            for (const std::string& line : report) logInfo("{}", line);
            part.next("joining: images");
            if (unpacked->sprites) { // into the renderer once
                renderer_.dropStagedScreenSprites();
                screenSprites_ = std::move(*unpacked->sprites);
                // (the loading screen of a title still needs its own until the first picture of the match)
                screenSpritesWait_ = title_ && titleGraph_.hasLoading();
                if (!screenSpritesWait_) uploadSprites(screenSprites_);
                if (screenSprites_.count() > 0) logInfo("Screen rune: {} images{}", screenSprites_.count(),
                                                        screenSprites_.key() == titleSprites_.key() ? ", those of the title" : "");
            }
            part.next("joining: screen rune");
            loadScreen(playStyles_.screen, &screenSprites_);
            part.next("joining: the world");
            player_.setScript(&characterGraphs_);
            player_.setTestAction(options_.act);
            anySignal_ = false;
            sideCamValid_ = false;
            // A character that lets the player choose (side view: the figure, driving: car or kart with its driver):
            // choose first (the previous one preselected)
            const CharacterStyle& start = playStyles_.character(welcome->spawn.character);
            choosing_ = (start.movement == Movement::Side || start.movement == Movement::Drive) && !figureChoices(start).empty();
            ownChosen_ = false;
            choice_ = 0;
            for (size_t i = 0; i < figureChoices(start).size(); ++i)
                if (figureChoices(start)[i] == welcome->spawn.pick) choice_ = (int)i;
            choiceSince_ = time_;
            choicePending_ = false;
            if (map) {
                logInfo("Map \"{}\" loaded {} ({:.1f} KB from the server in {:.1f} s)", map->name,
                        pack.installed() ? "from the own copy of the project" : "from the server",
                        (double)net_.content().size() / 1024.0, net_.contentSeconds());
                loadScene(std::move(*map), welcome->world, &pack);
            } else {
                loadWorld(welcome->worldSeed, welcome->world);
            }
            part.next("joining: the rest");
            PlayerState spawn = welcome->spawn;
            if (options_.hasSpawn) spawn.pitch = radians(options_.pitchDegrees);
            player_.reset(spawn, true);
            audio_.resetTracking();
            player_.setFlying(options_.fly);
            player_.setRace(welcome->race); // for known players the one from the save state
            onlineFaction_ = welcome->faction;
            ownHealth_ = ownMaxHealth(); // the exact value comes with the first snapshot
            combatFx_.clear();
            vehicleFx_.clear();
            shake_ = 0;
            hasCombatState_ = false;
            hurtAt_ = hitAt_ = -100;
            lastHealth_.clear();
            actions_.reset(true);
            inventory_.reset({}); // content comes from the server shortly
            equipApplied_ = false;
            felling_.reset(world_->trees().size()); // state comes from the server shortly
            treeFx_.clear();
            fellingShown_ = felling_.revision();
            swing_ = -1;
            character_.reset();
            remotes_.clear();
            remotes_.setLocalId(welcome->playerId);
            notices_.clear();
            serverName_ = welcome->serverName;
            mode_ = Mode::Online;
            screen_ = Screen::Playing;
            playingSince_ = time_;
            if (!options_.showMenu) window_.setMouseCaptured(true);
            if (options_.character) openCharacter();
            match_.clear();
            matchOptionsSent_ = false;
            gridBoxes_ = sceneBlocks_;
            furniture_.clear();
            staticLooks_.clear();
            buildMode_ = false;
            uploadBuildingMesh();
            if (hostSolo_) {
                window_.setTitle(windowTitle(std::format("best3dgame  —  {}", host_.worldName())).c_str());
            } else if (host_.isRunning()) {
                window_.setTitle(windowTitle(tr("best3dgame  —  host")).c_str());
                notify(tr("You are hosting this game."), UiColor::kOk);
                if (!hostAddresses_.ipv6.empty())
                    notify(trf("Friends connect to [{}]:{}", hostAddresses_.ipv6, host_.port()));
                else if (!hostAddresses_.ipv4.empty())
                    notify(trf("Friends connect to {}:{}", hostAddresses_.ipv4, host_.port()));
                notify(trf("{} shows the addresses.", keyPicture(VK_ESCAPE)));
            } else {
                window_.setTitle(windowTitle(tr("best3dgame  —  online")).c_str());
                notify(trf("Connected to {}", serverName_), UiColor::kOk);
            }
            if (!welcome->world.factions || !racesOffered()) { // (what the match is about: with the first MatchMsg)
            } else if (!welcome->returning)
                notify(trf("New in this world as {} ({}) – the server saves your state.", raceDef(welcome->race).name,
                           raceDef(welcome->race).advantage));
            else
                notify(tr("Welcome back! Your save state was loaded."));
            if (welcome->world.factions) notify(trf("You fight for {}.", factionDef(welcome->faction).name));
            logInfo("Connected to \"{}\" ({}), player ID {}, {} at ({:.2f}, {:.2f})", serverName_,
                    net_.addressText(), welcome->playerId, welcome->returning ? "save state loaded" : "new",
                    welcome->spawn.feet.x, welcome->spawn.feet.z);
        } else if (auto* snapshot = std::get_if<SnapshotMsg>(&message)) {
            if (screen_ != Screen::Playing) continue;
            if (now_ >= clockHoldUntil_) { // the server runs the clock
                clock_ = snapshot->clock;
                clock_.sunrise = worldSettings_.sunrise;
                clock_.sunset = worldSettings_.sunset;
            }
            remotes_.onSnapshot(*snapshot);
            for (const SnapshotPlayer& p : snapshot->players)
                if (p.id == net_.playerId())
                    player_.reconcile(p.state, snapshot->ackSequence, *world_, hasCombatState_ && p.lives != ownLives_);
            onCombatSnapshot(*snapshot); // only afterwards: compares with ownLives_
        } else if (auto* list = std::get_if<PlayerListMsg>(&message)) {
            std::vector<std::string> events;
            npcsPaused_ = list->npcsPaused;
            for (const PlayerInfo& p : list->players) { // (the rules may put the own player on another side)
                if (p.id != net_.playerId()) continue;
                if (p.faction != onlineFaction_ && worldSettings_.factions) {
                    onlineFaction_ = p.faction;
                    events.push_back(trf("You fight for {}.", factionDef(p.faction).name));
                }
                if (p.race != player_.race()) player_.setRace(p.race); // (chosen anew: it moves with its values)
                // The server says the figure is chosen (the rules or the server API set it): the own choice closes
                if (p.chosen && !ownChosen_ && choosing_ && !choicePending_) choosing_ = false;
                ownChosen_ = p.chosen;
            }
            remotes_.onPlayerList(*list, events);
            for (std::string& e : events) notify(std::move(e));
        } else if (auto* inventory = std::get_if<InventoryMsg>(&message)) {
            if (screen_ != Screen::Playing) continue;
            const bool known = actions_.hasServerState();
            // Resources the server has given (what lies in the pouch: wood, stone ...) as a message
            const std::array<ItemId, kPouchSlots> kTracked = items().pouch;
            int before[kPouchSlots];
            for (size_t i = 0; i < std::size(kTracked); ++i) before[i] = countItem(inventory_.view(), kTracked[i]);
            inventory_.onServerInventory(*inventory);
            if (!equipApplied_) applyEquipOption(); // online only once the server has sent the bag
            for (size_t i = 0; i < std::size(kTracked); ++i) {
                const int after = countItem(inventory_.view(), kTracked[i]);
                if (known && kTracked[i] != 0 && after > before[i])
                    notify(trf("+{} {} (now {} in the bag)", after - before[i], itemName(*findItem(kTracked[i])),
                                       after),
                           UiColor::kOk);
            }
        } else if (auto* felling = std::get_if<FellingMsg>(&message)) {
            if (screen_ == Screen::Playing) onFelling(*felling);
        } else if (auto* logs = std::get_if<LogsMsg>(&message)) {
            if (screen_ == Screen::Playing) onLogs(*logs);
        } else if (auto* state = std::get_if<MatchMsg>(&message)) {
            if (screen_ == Screen::Playing) match_.onMatch(*state);
        } else if (auto* structures = std::get_if<StructuresMsg>(&message)) {
            if (screen_ == Screen::Playing) onStructures(*structures);
        } else if (auto* monsters = std::get_if<MonstersMsg>(&message)) {
            if (screen_ == Screen::Playing) match_.onMonsters(*monsters);
        } else if (auto* chat = std::get_if<ChatMsg>(&message)) {
            if (screen_ == Screen::Playing) onChat(*chat);
        } else if (auto* signals = std::get_if<SignalMsg>(&message)) {
            if (screen_ == Screen::Playing) onSignals(*signals);
        } else if (auto* changed = std::get_if<TemplatesMsg>(&message)) {
            if (screen_ == Screen::Playing) onTemplates(*changed);
        } else if (auto* objects = std::get_if<ObjectsMsg>(&message)) {
            if (screen_ == Screen::Playing) onObjects(*objects);
        } else if (auto* props = std::get_if<PropsMsg>(&message)) {
            if (screen_ == Screen::Playing) onProps(*props);
        } else if (auto* pieces = std::get_if<GroundPiecesMsg>(&message)) {
            onGroundPieces(*pieces);
        } else if (auto* ground = std::get_if<GroundMsg>(&message)) {
            if (screen_ == Screen::Playing) onGround(*ground);
        } else if (auto* shots = std::get_if<ProjectilesMsg>(&message)) {
            if (screen_ == Screen::Playing) onProjectiles(*shots);
        } else if (auto* hud = std::get_if<ScreenMsg>(&message)) {
            if (screen_ == Screen::Playing) screenGraph_.setValues(*hud);
        } else if (auto* res = std::get_if<ResourcesMsg>(&message)) {
            if (screen_ == Screen::Playing && res->nodeCount == resources_.size())
                resourceField_.apply(res->first, res->end, res->taken, res->damaged, res->revision);
        }
    }

    syncGroundPieces();
    if (net_.status() == NetClient::Status::Failed) {
        logInfo("Network: {}", plainText(net_.error()));
        leaveSession(trText(net_.error()), true);
    }
}

bool Game::pauseMenuVisible() const {
    // In the editor Esc first releases the mouse. Headless runs opt into the menu with --menu.
    return screen_ == Screen::Playing && !window_.input().isMouseCaptured() && !character_.isOpen() && !goesOnBehind() &&
           !debugPanel_ && (embedded_ ? pauseMenu_ : options_.maxFrames == 0 || options_.showMenu);
}

void Game::updatePointer() {
    const Input& input = window_.input();
    // A page of the game or its menu lies over the screen rune: the cursor belongs to that
    const bool covered = pauseMenuVisible() || character_.isOpen() || debugPanel_ || chatOpen_ || screenSpritesWait_ || awaitsMatch();
    const bool own = screen_ == Screen::Playing && screenGraph_.hidesPointer() && !covered;
    // (inside the editor the mouse is the game's only while it has caught it)
    window_.setPointerHidden((own || input.mouseResting()) && (!embedded_ || input.isMouseCaptured()));
}

bool Game::singlePlayerPaused() const {
    // A hosted multiplayer world keeps running even before a second player connects. A button of the menu that the rules
    // must hear of lets a match alone run on until they have answered. Behind the loading screen nothing pauses, also with
    // the mouse free (another window in front): it waits for what the server still has to say
    return !screenSpritesWait_ && !awaitsMatch() && (mode_ == Mode::Local || (hostSolo_ && uiTime_ >= runsUntil_)) && pauseMenuVisible();
}

void Game::updatePlaying(float dt, double now) {
    const Input& input = window_.input();
    const bool captured = input.isMouseCaptured();
    // A held key can produce repeated key-down events after a modal has closed.
    const bool escape = input.wasKeyPressed(VK_ESCAPE) && !escapeHeld_;
    escapeHeld_ = input.isKeyHeld(VK_ESCAPE);
    const bool chatTookEsc = updateChat(); // Enter: chat (in text mode the game sees no other keys)

    // C opens/closes the character view. Esc closes it (or puts a held item back), otherwise Esc switches between game
    // and pause menu. Losing focus also releases the mouse.
    if (character_.isOpen()) {
        if (escape) {
            if (character_.isHolding()) character_.cancelHold();
            else closeCharacter();
        } else if (bindings_.pressed(Command::Character)) {
            closeCharacter();
        }
    } else if (bindings_.pressed(Command::Character) && (sideView() || choosingVehicle()) && !choiceFigures().empty()) {
        // side view or a vehicle with a choice: C changes the figure (there is no bag)
        choosing_ = !choosing_ && !ownDead();
        choice_ = choiceIndexOf(player_.state().pick);
        choiceSince_ = time_;
    } else if (bindings_.pressed(Command::Character) && !chatOpen_) {
        openCharacter();
    // (Start is the menu everywhere, Esc and B first leave the page of the HUD that is open)
    } else if (escape && !chatTookEsc &&
               !(captured && !input.wasCodePressed(input::kPadStart) && screenGraph_.requestCancel())) {
        if (!captured && debugPanel_) toggleDebugPanel(); // debug panel closed, keep playing
        else if (!captured && pauseOptions_) pauseOptions_ = false; // back to the pause menu
        // The menu on another page than its first: back to that one
        else if (!captured && (!embedded_ || pauseMenu_) && menuGraph().menuBack()) ui_.focus(0);
        // Inside the editor Esc only frees the mouse (the game runs on, the editor around it can be used); a second
        // Esc opens the pause menu, a click into the game takes the mouse again (Game::frame)
        // - except with a gamepad: it has nothing to do in the editor, and no click to come back with
        else if (embedded_ && input.padActive()) {
            pauseMenu_ = captured || !pauseMenu_;
            window_.setMouseCaptured(!pauseMenu_);
        } else if (embedded_ && captured) window_.setMouseCaptured(false);
        else if (embedded_) pauseMenu_ = !pauseMenu_;
        else window_.setMouseCaptured(!captured);
    }
    if (input.wasKeyPressed(VK_F1 + 1) && !character_.isOpen()) toggleDebugPanel(); // F2
    // Keep menu navigation active even when the simulation below is suspended.
    if (openDebugPanel_ && !window_.input().isMouseCaptured()) { // --page debug
        openDebugPanel_ = false;
        debugPanel_ = true;
    }
    const bool paused = pauseMenuVisible();
    // (once it is seen, the menu stays until the player closes it. Behind the loading screen nobody has seen one)
    if (paused && window_.captureWaits() && !screenSpritesWait_ && !awaitsMatch()) window_.setMouseCaptured(false);
    if (paused && !pauseShown_) {
        ui_.focus(0);
        pauseOptions_ = std::exchange(openPauseOptions_, false); // --page pause-options
        optionsOnlyControls_ = false;
        menuGraph().menuOpened(); // the menu begins on its first page
    }
    if (host_.isRunning() && hostSolo_ != host_.alone()) { // the rules opened the match to others, or closed it again
        hostSolo_ = !hostSolo_;
        hostAddresses_ = hostSolo_ ? LocalAddresses{} : localAddresses();
        logInfo("The match is {}", hostSolo_ ? "closed: nobody else can join" : "open: others can join");
    }
    if (!actions_.pending().empty()) runsUntil_ = uiTime_ + 0.3f; // s: also the answer for the screen comes in that time
    if (host_.isRunning()) host_.setPaused(singlePlayerPaused());
    pauseShown_ = paused;
    if (singlePlayerPaused()) return;

    // Quick bar: keys 1..6 (also with the character view open, not in the pause menu)
    if (captured || character_.isOpen())
        for (int i = 0; i < kHotbarSlots; ++i)
            if (bindings_.pressed((Command)((int)Command::Hotbar1 + i))) useHotbar(i);
    if (input.wasKeyPressed(VK_F1 + 8)) toggleNpcs(); // F9: debug, like the button in the pause menu
    if (input.wasKeyPressed(VK_F1 + 2)) toggleCameraInfo(); // F3
    if (input.wasKeyPressed(VK_F1 + 3)) toggleFlying(); // F4
    if (player_.flying() && !ownCharacter().fly) player_.setFlying(false); // (a character without it was given)
    // --time/--moon online: set them at the server like the sliders in the debug menu (once, as soon as connected)
    if (clockPending_ && mode_ == Mode::Online && actions_.hasServerState()) {
        clockPending_ = false;
        const WorldClock wanted = clockAtHours(options_.timeHours >= 0 ? options_.timeHours : clock_.hours(),
                                               options_.moonPhase >= 0 ? options_.moonPhase : clock_.moonPhase, clock_);
        if (options_.timeHours >= 0) setClockTime(wanted.time);
        if (options_.moonPhase >= 0) setMoonPhase(wanted.moonPhase);
        if (options_.clouds >= -1) setClouds(options_.clouds);
        if (options_.cirrus >= -1) setCirrus(options_.cirrus);
        if (options_.wind >= -1) setWind(options_.wind);
        if (options_.rain >= -1) setRain(options_.rain);
        if (options_.mist >= -1) setMist(options_.mist);
    }
    if (npcsPending_ >= 0 && actions_.hasServerState() && hasCombatState_) { // --stop-npcs, --run-npcs
        if (npcsPaused_ != (npcsPending_ == 1)) toggleNpcs();
        npcsPending_ = -1;
    }
    player_.setFrozen(ownDead() || choosing_); // figure choice: stand still
    character_.update(dt);
    if (options_.bot) updateBotInventory();
    updateChopping(dt);
    updateSideAttack(dt);
    updateBillets();
    if (mode_ == Mode::Local) felling_.update(now); // regrowth
    if (felling_.revision() != fellingShown_) {
        treeFx_.sync(felling_);
        fellingShown_ = felling_.revision();
    }
    // Felled trunks: locally the game computes the physics (fixed 60 Hz steps like the server), online they glide to
    // the pose the server sends (LogsMsg)
    if (mode_ == Mode::Local) {
        logPhysicsTime_ = std::min(logPhysicsTime_ + dt, 0.25f);
        if (logPhysicsTime_ >= kTickDt) {
            std::vector<LogCollider> rocks;
            appendRockColliders(resources_, resourceField_, now_, rocks);
            while (logPhysicsTime_ >= kTickDt) {
                logPhysicsTime_ -= kTickDt;
                logPhysics_.step(*world_, felling_, now_, kTickDt, gridBoxes_, rocks);
            }
            // Trees knocked over by trunks fall
            std::vector<uint16_t> knocked;
            felling_.takeKnocked(knocked);
            for (uint16_t tree : knocked) {
                float fallYaw = 0, landing = 0;
                double since = 0;
                if (felling_.fallOf(tree, now_, fallYaw, landing, since)) treeFx_.fell(tree, fallYaw, landing, (float)since);
            }
        }
    } else {
        felling_.approachLogPoses(dt);
    }
    treeFx_.update(dt);
    treeFx_.attachTrunks(felling_);
    for (const TreeEffects::SoundEvent& e : treeFx_.takeSoundEvents()) {
        if (e.kind == TreeEffects::SoundEvent::Kind::Creak) audio_.treeCreak(e.position);
        else audio_.treeCrash(e.position, e.height);
    }
    combatFx_.update(dt);
    shake_ = std::max(0.0f, shake_ - dt * 1.8f); // over after a good half second
    viewKick_ = std::max(0.0f, viewKick_ - dt * 7.0f); // after a seventh of a second

    // --attack: turn to the nearest opponent so combat tests hit without a mouse
    if (options_.autoAttack) {
        float best = 1e9f;
        for (const RemotePlayers::Shown& p : remotes_.shown()) {
            const Vec3 d = p.feet - player_.state().feet;
            if (p.health <= 0 || !canDamage(ownFaction(), p.faction) || length(d) >= best) continue;
            best = length(d);
            player_.setYaw(std::atan2(d.x, -d.z));
        }
        for (const MatchView::Shown& m : match_.shown()) {
            const Vec3 d = m.feet - player_.state().feet;
            if (!m.alive() || length(d) >= best) continue;
            best = length(d);
            player_.setYaw(std::atan2(d.x, -d.z));
        }
    }

    // Obstacles: living other figures (as you see them) and lying trunks
    {
        std::vector<Vec3> others;
        std::vector<VehicleBody> vehicles;
        // (a vehicle is shown where it is on the server by now – RemotePlayers::update –, so it collides where it
        // is seen)
        for (const RemotePlayers::Shown& p : remotes_.shown()) {
            if (p.health <= 0) continue;
            if (const DriveRules* style = playStyles_.character(p.character).driveRules()) {
                const DriveRules drive = vehicleRules(*style, p.figure); // (a kart is smaller)
                vehicles.push_back({.feet = p.feet, .yaw = p.yaw,
                                    .radius = drive.bodyRadius, .length = drive.bodyLength, .mass = drive.mass,
                                    .vx = p.velocity.x, .vz = p.velocity.z, .id = p.id});
            } else {
                others.push_back(p.feet);
            }
        }
        player_.setVehicles(std::move(vehicles));
        for (const MatchView::Shown& m : match_.shown()) // enemies (as on the server, see obstaclesFor)
            if (m.alive()) others.push_back(m.feet);
        std::vector<LogCollider> logs;
        felling_.logs(*world_, now_, logs);
        appendRockColliders(resources_, resourceField_, now_, logs);
        // Structures that stand free as on the server (the direction already comes rounded over the network)
        std::vector<TurnedBox> beds = furniture_;
        // What the logic moves (lifts, doors, platforms): where it is now, with its colliders
        updateLiveObjects(dt);
        updateProps(dt);
        for (ProjectilesMsg::Projectile& p : projectiles_) p.position = p.position + p.velocity * dt;
        updateTracers(dt);
        std::vector<BoxCollider> boxes = gridBoxes_;
        boxes.insert(boxes.end(), live_.boxes.begin(), live_.boxes.end());
        player_.setObstacles(std::move(others), std::move(logs), std::move(boxes), std::move(beds), felling_.felledFlags(),
                             allShapes_, sceneRoads_);
        std::vector<BoxCollider> crateTops; // (a map in 2D: the crates as the own physics has them now)
        props_.standTops(crateTops);
        player_.setPlatforms(std::move(crateTops));
        player_.setStyle(ownCharacter());
        bindings_.setActions(ownCharacter().actions); // its keys: rows of the options "Controls"
        bindings_.setProject(playStyles_.commands);   // ... and what the project calls those of the game
        if (const bool side = sideView(); side != wasSideView_) { // the logic switched: the side camera starts anew
            wasSideView_ = side;
            sideCamValid_ = false;
        }
        if (sideView() || choosingVehicle()) updateCharacterChoice();
    }

    player_.setMouseSpeed(mouseSensitivity_, mouseSensitivity_ * mouseVertical_); // (the options may change them)
    int steps = player_.update(input, bindings_, *world_, dt);
    // (a world without a landscape has no figure to move: inputs only when something changes - NetClient::sendInput)
    if (mode_ == Mode::Online && steps > 0)
        // (sparse: a game on the screen has no figure to move - a map in 2D has, it sends every command)
        net_.sendInput(player_.pendingCommands(), actions_.pending(), now, worldSettings_.empty && !scene_);
    if (mode_ == Mode::Local) updateLocalWorld(dt); // clock and snapshots of the own figure (online the server)
    const auto floor = [this](const Vec3& at) { return standingAt(at); };
    remotes_.update(dt, floor, [this](const PlayerState& state) {
        return playStyles_.character(state.character).driveRules() ? remoteLead() : 0.0f;
    }, &playerRigs_);
    PlayerState shown = player_.state();
    const bool rigged = playerRigs_.forPlayer(shown) >= 0;
    if (rigged) {
        shown.feet = player_.shownFeet();
        shown.yaw = player_.camera().yaw;
    }
    ownAnimation_.update(shown, dt, rigged, floor);
    if (isVehicleFigure(player_.state().figure)) { // the own vehicle: lean, steering, wheels
        float ground[4];
        for (int wheel = 0; wheel < 4; ++wheel) ground[wheel] = standingAt(carWheelSpot(player_.state(), wheel));
        ownCar_.update(player_.state(), ground, dt);
    }
    updateVehicles(dt);
    if (match_.active()) updateMatch(dt);

    // Sound: footsteps (own and others), blows of the others
    // No footsteps while swimming (onGround stays true in the water: animation as when walking)
    PlayerState heard = player_.state();
    if (world_ && isSwimming(heard, *world_, player_.race())) heard.onGround = false;
    if (isVehicleFigure(heard.figure)) heard.onGround = false; // a vehicle does not step
    audio_.trackOwn(heard, !ownDead(), dt, rigged ? std::optional(ownAnimation_.motion.footfall) : std::nullopt);
    audio_.trackOthers(remotes_.shown(), *world_, dt);
    for (const RemotePlayers::Swing& swing : remotes_.takeSwings())
        if (const RemotePlayers::Shown* p = remotes_.find(swing.id)) {
            audio_.swing(p->feet + Vec3{0, 1.3f, 0}, false, swing.seconds);
            if (sideView()) // (its blow into the ground shows as the own one does)
                strikeGround(p->feet, std::sin(p->yaw) >= 0 ? 1.0f : -1.0f, p->crouched, playStyles_.character(p->character), false);
        }
}

// ---------------------------------------------------------------------------
// Felling trees
// ---------------------------------------------------------------------------
void Game::updateChopping(float dt) {
    const Input& input = window_.input();
    // flying: only watch; side view: you jump on enemies, there is no blow
    // (pointer mode or 2D: the click belongs to the buttons of the HUD)
    const bool inGame = input.isMouseCaptured() && !character_.isOpen() && !flying() && !sideView() &&
                        !input.isPointer() && !screenView();
    // (the click that captures the mouse first does not count)
    if (bindings_.pressed(Command::Attack) && inGame && !buildMode_) chopHeld_ = true;
    if (!bindings_.held(Command::Attack) || !inGame) chopHeld_ = false;

    if (hitStop_ > 0) {
        hitStop_ -= dt; // hitstop: the blow stands still briefly (the end shifts along)
    } else if (swing_ >= 0) {
        // The blow runs at the speed of the equipment: hit and end shift along
        const float before = swing_, impact = kChopImpact * swingDuration_ / kChopInterval;
        swing_ += dt;
        if (before < impact && swing_ >= impact) onChopImpact();
        if (swing_ >= swingDuration_) swing_ = -1;
    }
    if (ownDead()) {
        swing_ = -1;
        return;
    }
    const bool fells = workPower(inventory_.view().slots[kSlotTool]) > 0;
    const bool wantsSwing = chopHeld_ || (options_.autoChop && fells) ||
                            (options_.autoAttack && (findEnemy() >= 0 || findMonster() >= 0));
    if (swing_ < 0 && wantsSwing) startSwing();
}

// Side view: the key "attack" strikes ahead when the character may (SideRules::attackDamage) - the server finds what
// the blow hits and tells the others (the counter of blows); the own picture shows it at once. Not while crouching,
// not faster than the character's pause between blows
void Game::updateSideAttack(float dt) {
    for (GroundStrike& g : groundStrikes_) g.age += dt;
    std::erase_if(groundStrikes_, [](const GroundStrike& g) { return g.age >= FlatView::kDebrisSeconds; });
    for (RecentDig& r : recentDug_) r.age += dt;
    std::erase_if(recentDug_, [](const RecentDig& r) { return r.age >= 0.5f; });
    if (sideHitStop_ > 0) sideHitStop_ -= dt; // (the hit stop: its picture holds a moment)
    else sideSwing_ = std::min(sideSwing_ + dt, 1000.0f);
    const SideRules* side = sideView() ? &ownCharacter().side : nullptr;
    if (!side || !side->canStrike(player_.state().sideFlags & kSideCrouched, !ground_.empty()) || ownDead() ||
        screen_ != Screen::Playing || character_.isOpen() || chatOpen_)
        return;
    if (!bindings_.pressed(Command::Attack) && !options_.autoAttack) return; // (--attack: strikes again and again)
    if (sideSwing_ < side->attackSeconds) return; // (the server would not count it)
    if (!actions_.swing()) return;
    sideSwing_ = 0;
    audio_.swing(player_.state().feet, true, kSideSwingShown);
    const PlayerState& s = player_.state();
    strikeGround(s.feet, s.yaw >= 0 ? 1.0f : -1.0f, (s.sideFlags & kSideCrouched) != 0, ownCharacter(), true);
}

void Game::strikeGround(const Vec3& feet, float facing, bool crouched, const CharacterStyle& character, bool own) {
    const SideRules& side = character.side;
    if (ground_.empty() || side.attackDig <= 0) return;
    PlayerState body;
    body.sideFlags = crouched ? kSideCrouched : 0;
    const SideRules::DigStroke d = side.digStroke(feet, facing, sideBodyHeight(body, side), crouched);
    auto place = [&](int col, int row) {
        return Vec3{ground_.left + ((float)col + 0.5f) * ground_.pixelSize(), ground_.top() - ((float)row + 0.5f) * ground_.pixelSize(), 0};
    };
    GroundStrike strike;
    int col = 0, row = 0;
    if (ground_.firstSolid(d.x0, d.y0, d.x1, d.y1, d.radius, col, row)) {
        const int m = ground_.material(col, row);
        const PixelGround::Material* def =
            m >= 1 && m <= (int)ground_.materials.size() ? &ground_.materials[(size_t)m - 1] : nullptr;
        strike.at = place(col, row);
        strike.color = groundLook_.colorAt(ground_, screenSprites_, col, row);
        strike.stone = def && (def->hard || def->hits >= 2);
    } else {
        // (only air now: the server's chunk of this blow came first - what it dug just now, nearest to where it began)
        const RecentDig* best = nullptr;
        float nearest = 1e9f;
        for (const RecentDig& r : recentDug_) {
            const Vec3 p = place(r.col, r.row);
            const float dx = d.x1 - d.x0, dy = d.y1 - d.y0, length2 = dx * dx + dy * dy;
            const float t = length2 > 0 ? std::clamp(((p.x - d.x0) * dx + (p.y - d.y0) * dy) / length2, 0.0f, 1.0f) : 0.0f;
            const float ex = p.x - (d.x0 + dx * t), ey = p.y - (d.y0 + dy * t);
            if (ex * ex + ey * ey > d.radius * d.radius) continue;
            const float closeness = (p.x - d.x0) * (p.x - d.x0) + (p.y - d.y0) * (p.y - d.y0);
            if (closeness < nearest) nearest = closeness, best = &r;
        }
        if (!best) return;
        strike.at = place(best->col, best->row);
        strike.color = best->color;
        strike.stone = best->stone;
    }
    strike.towards = crouched ? 0.0f : -facing; // (back out of the face it struck)
    if (strike.color == 0) strike.color = 0x7A6A58FF;
    if (groundStrikes_.size() >= 16) groundStrikes_.erase(groundStrikes_.begin());
    groundStrikes_.push_back(strike);
    audio_.strikeGround(strike.at, own, strike.stone);
}

int Game::findEnemy() const {
    std::vector<Vec3> positions;
    std::vector<uint8_t> ids;
    for (const RemotePlayers::Shown& p : remotes_.shown()) {
        if (p.health <= 0 || !canDamage(ownFaction(), p.faction)) continue;
        positions.push_back(p.feet);
        ids.push_back(p.id);
    }
    const int i = findAttackTarget(player_.state().feet, player_.camera().yaw, positions,
                                   ownCharacter().vitals.blowReach);
    return i < 0 ? -1 : ids[(size_t)i];
}

void Game::onStructures(const StructuresMsg& msg) {
    if (!match_.onStructures(msg, structureDefs_, world_->terrain())) return; // (not complete yet, or known)
    // Their collision, as on the server (Server::mergeBoxes)
    gridBoxes_.clear();
    furniture_.clear();
    appendStructureColliders(match_.structures(), structureDefs_, *world_, gridBoxes_, furniture_);
    gridBoxes_.insert(gridBoxes_.end(), sceneBlocks_.begin(), sceneBlocks_.end());
    // The fixed mesh: only upload anew (waits for the GPU) if those in it or their visible wear (four levels) changed –
    // during a fight every blow changes the health
    std::vector<uint64_t> looks;
    for (const StructureView& s : match_.structures()) {
        if (!structureIsStatic(structureDef(structureDefs_, s.kind))) continue;
        const uint64_t wear = s.maxHealth > 0 ? (uint64_t)s.health * 4 / ((uint64_t)s.maxHealth + 1) : 0;
        looks.push_back((uint64_t)s.id << 48 | (uint64_t)s.kind << 40 | (uint64_t)(uint16_t)s.i << 24 |
                        (uint64_t)(uint16_t)s.j << 8 | (uint64_t)s.dir << 4 | wear);
    }
    if (looks == staticLooks_) return;
    staticLooks_ = std::move(looks);
    uploadBuildingMesh();
}

std::vector<int> Game::buildKinds() const {
    std::vector<int> kinds;
    for (size_t k = 0; k < structureDefs_.size(); ++k)
        if (structureDefs_[k].structure && structureDefs_[k].placeable) kinds.push_back((int)k);
    return kinds;
}

StructureView Game::buildCandidate() const {
    const std::vector<int> kinds = buildKinds();
    const int kind = kinds.empty() ? 0 : kinds[(size_t)buildKind_ % kinds.size()];
    const StructureDef& def = structureDef(structureDefs_, kind);
    StructureView spot = structureInFront(def, kind, player_.state().feet, player_.camera().yaw, buildRotation_,
                                          world_->terrain());
    spot.grid = def.inGrid();
    return spot;
}

std::string Game::buildProblem(const StructureView& spot) const {
    const StructureDef& def = structureDef(structureDefs_, spot.kind);
    std::vector<Vec3> people;
    if (!player_.state().lying) people.push_back(player_.state().feet);
    for (const RemotePlayers::Shown& p : remotes_.shown())
        if (p.health > 0) people.push_back(p.feet);
    for (const MatchView::Shown& m : match_.shown())
        if (m.alive()) people.push_back(m.feet);
    // One more than a player may have replaces their oldest (it does not count then)
    const int replaced = replacedStructure(match_.structures(), def, spot.kind, ownId());
    // The rules name the problem in English (shared with the server): translate it here
    std::string problem =
        trText(structureSpotProblem(*world_, match_.structures(), structureDefs_, spot, people,
                                    replaced >= 0 ? match_.structures()[(size_t)replaced].id : (uint16_t)0));
    if (problem.empty())
        for (const Ingredient& in : def.cost)
            if (in.item != 0 && countItem(inventory_.view(), in.item) < in.count)
                return trf("not enough {}", itemName(*findItem(in.item)));
    return problem;
}

// G: build mode on/off (only in a match whose project has templates players place); in it Tab: next template, R:
// rotate, left click: place, right click: tear down
void Game::updateBuilding() {
    const Input& input = window_.input();
    const bool inGame = input.isMouseCaptured() && !character_.isOpen() && !ownDead() && !sideView() &&
                        !input.isPointer() && !screenView(); // (the click belongs to the HUD)
    const PhaseKind phase = match_.state().phase;
    const std::vector<int> kinds = buildKinds();
    if (phase == PhaseKind::Won || phase == PhaseKind::Lost || kinds.empty()) buildMode_ = false;
    if (kinds.empty()) return; // the project has nothing to build: the key does nothing
    if (inGame && bindings_.pressed(Command::Build)) {
        buildMode_ = !buildMode_;
        if (buildMode_)
            notify(trf("Build mode: {} chooses what to build, {} turns, {} builds, {} tears down, {} ends it.",
                       bindings_.label(Command::BuildNext), bindings_.label(Command::BuildTurn),
                       bindings_.label(Command::Attack), bindings_.label(Command::BuildRemove), bindings_.label(Command::Build)));
    }
    if (!buildMode_ || !inGame) return;
    if (bindings_.pressed(Command::BuildNext)) {
        buildKind_ = (buildKind_ + 1) % (int)kinds.size();
        buildRotation_ = 0;
    }
    if (bindings_.pressed(Command::BuildTurn)) buildRotation_ = (buildRotation_ + 1) % 4;
    if (bindings_.pressed(Command::Attack)) {
        const StructureView spot = buildCandidate();
        const std::string problem = buildProblem(spot);
        if (!problem.empty()) notify(trf("Not possible here: {}.", problem), UiColor::kError);
        else actions_.placeStructure(spot);
    }
    if (bindings_.pressed(Command::BuildRemove)) {
        const int index = findStructure(match_.structures(), structureDefs_, player_.state().feet, player_.camera().yaw);
        if (index < 0) return;
        const StructureView& s = match_.structures()[(size_t)index];
        if (phase == PhaseKind::Attack) notify(tr("Nothing is torn down during the attack."), UiColor::kError);
        else if (structureDef(structureDefs_, s.kind).perPlayer > 0 && s.owner != ownId())
            notify(tr("That belongs to someone else."), UiColor::kError);
        else actions_.removeStructure(s.id);
    }
}

CombatEffects::Material Game::hitMaterialOf(uint16_t enemy) const {
    const MatchView::Shown* m = match_.find(enemy);
    if (!m) return CombatEffects::Material::Blood;
    const MonsterStyle& style = monsterDefOf(m->kind).style;
    return style.look == EnemyLook::Figure && style.model.empty() ? CombatEffects::Material::Blood
                                                                  : CombatEffects::Material::Wood;
}

int Game::findMonster() const {
    std::vector<Vec3> positions;
    std::vector<uint16_t> ids;
    for (const MatchView::Shown& m : match_.shown()) {
        if (!m.alive() || attackBlocked(gridBoxes_, player_.state().feet, m.feet)) continue; // not through walls
        positions.push_back(m.feet);
        ids.push_back(m.id);
    }
    const int i = findAttackTarget(player_.state().feet, player_.camera().yaw, positions,
                                   ownCharacter().vitals.blowReach);
    return i < 0 ? -1 : ids[(size_t)i];
}

// A match on the client: building, lying down and gathering by their keys; enemy events become sound and effects
void Game::updateMatch(float dt) {
    // (a map in 2D: the enemies where the server has them as the own figure sees it - jumping on them must fit)
    const float ahead = flatMap() ? MatchView::delaySeconds() + (mode_ == Mode::Online ? (float)net_.pingMs() / 2000.0f : 0.0f)
                                  : 0.0f;
    match_.update(dt, remotes_.serverSeconds(), ahead);
    const PhaseKind phase = match_.state().phase;
    const bool voting = phase == PhaseKind::Setup || phase == PhaseKind::Prepare;
    if (!matchOptionsSent_ && actions_.hasServerState()) { // --ready, --debug-match (tests)
        matchOptionsSent_ = true;
        // --ready: a tap on the first action of the character – in the example "Verteidigung" that is "Bereit", the
        // vote for the next round
        if (options_.ready && voting) player_.tapTestAction(0);
        for (int command : options_.debugMatch) actions_.debugMatch((uint8_t)command);
        // --server "A; B": lines for the console of the own server - every command of the server API (only when this
        // game hosts; one connected elsewhere is reached by the API over UDP)
        for (const std::string& line : options_.serverLines) host_.consoleLine(line);
    }
    const Input& input = window_.input();
    const bool inGame = input.isMouseCaptured() && !character_.isOpen() && !ownDead() && !sideView() &&
                        !input.isPointer() && !screenView(); // (the click belongs to the HUD)
    const bool over = phase == PhaseKind::Won || phase == PhaseKind::Lost;
    updateBuilding();
    if (!options_.place.empty() && actions_.hasServerState() && match_.hasStructures()) {
        // --place NAME (tests): a structure of this template in front of the figure, as soon as the bag pays for it
        const auto def = std::ranges::find_if(structureDefs_, [&](const StructureDef& d) {
            return d.structure && d.placeable && d.name == options_.place;
        });
        if (def == structureDefs_.end()) {
            logInfo("Placing not possible: the project has no template \"{}\" players place", options_.place);
            options_.place.clear();
        } else if (std::ranges::all_of(def->cost, [&](const Ingredient& in) {
                       return in.item == 0 || countItem(inventory_.view(), in.item) >= in.count;
                   })) {
            const int kind = (int)(def - structureDefs_.begin());
            StructureView spot = structureInFront(*def, kind, player_.state().feet, player_.camera().yaw, 0, world_->terrain());
            spot.grid = def->inGrid();
            const std::string problem = buildProblem(spot);
            if (!problem.empty()) logInfo("Placing not possible: {}", problem);
            else if (actions_.placeStructure(spot))
                logInfo("Placing {} at ({:.1f}, {:.1f})", def->name, spot.position.x, spot.position.z);
            options_.place.clear();
        }
    }
    // --gather / --craft (tests): pick up everything within reach or craft a recipe as soon as possible
    if (options_.gather && time_ - lastAutoGather_ > 0.3f) {
        const Vec3 feet = player_.state().feet;
        for (size_t i = 0; i < resources_.size(); ++i) {
            const ResourceNode& n = resources_[i];
            if (n.mined || !resourceField_.available((int)i, now_)) continue;
            if (std::hypot(n.pos.x - feet.x, n.pos.z - feet.z) > kGatherReach) continue;
            if (actions_.gather((uint16_t)i, false)) lastAutoGather_ = time_;
            break;
        }
    }
    if (options_.craft >= 0 && (size_t)options_.craft < recipes_.size() &&
        canCraft(inventory_.view(), recipes_[(size_t)options_.craft]) && actions_.craftRecipe((uint8_t)options_.craft)) {
        logInfo("Crafting {}", recipes_[(size_t)options_.craft].name);
        options_.craft = -1;
    }
    if (options_.tearDown && actions_.hasServerState() && match_.hasStructures() && time_ > 2.0f) {
        // --tear-down (tests): the structure the figure looks at, as the key of the build mode
        const int index = findStructure(match_.structures(), structureDefs_, player_.state().feet, player_.camera().yaw);
        if (index < 0) logInfo("Tearing down: nothing in front of the figure");
        else if (actions_.removeStructure(match_.structures()[(size_t)index].id))
            logInfo("Tearing down structure {} ({})", match_.structures()[(size_t)index].id,
                    structureDef(structureDefs_, match_.structures()[(size_t)index].kind).name);
        options_.tearDown = false;
    }
    // E: billet (updateBillets), otherwise pick up a branch or stone in front of you – otherwise, next to a structure
    // one can rest in (a bed), lie down in it (the server checks the same way)
    if (inGame && !over && !billetTaken_ && bindings_.pressed(Command::Use)) {
        const int node = findResource(resources_, resourceField_, player_.state().feet, player_.camera().yaw, true, now_);
        if (node >= 0) actions_.gather((uint16_t)node, false);
        else if (const int object = usableObject(); object >= 0) actions_.useObject((uint16_t)object); // a lever, a door
        else if (const int rest = restStructure(); rest >= 0) actions_.lieDown((uint16_t)rest);
    }
    if (options_.rest) // --rest (tests)
        if (const int rest = restStructure(); rest >= 0 && actions_.lieDown((uint16_t)rest)) options_.rest = false;
    for (const MatchView::Event& e : match_.takeEvents()) {
        const Vec3 at = e.at + Vec3{0, 1.2f, 0};
        switch (e.kind) {
        case MatchView::Event::Kind::Hurt:
        case MatchView::Event::Kind::Died: {
            // Side view: the own blow that just hit holds a moment (an enemy in front within its reach)
            if (const float ahead = (e.at.x - player_.state().feet.x) * (player_.state().yaw >= 0 ? 1.0f : -1.0f);
                sideView() && sideSwing_ < kSideSwingShown && ahead > -0.5f &&
                ahead < ownCharacter().side.attackReach + 1.5f && std::abs(e.at.y - player_.state().feet.y) < 2.0f)
                sideHitStop_ = FlatView::kHitStop;
            // Own hit if the blow was just going at this enemy (otherwise a teammate)
            const bool mine = swingVictim_ == 1000 + (int)e.id;
            const bool died = e.kind == MatchView::Event::Kind::Died;
            if (predictedVictim_ == 1000 + (int)e.id && time_ - predictedAt_ < 1.0f) {
                combatFx_.number(e.at, e.damage, died); // blood, sound and flash already came at the impact
                predictedVictim_ = -1;
            } else {
                const Vec3 from = player_.state().feet;
                combatFx_.hit(e.at, Vec3{e.at.x - from.x, 0, e.at.z - from.z}, e.damage, died, mine,
                              hitMaterialOf(e.id));
                audio_.hit(at, false);
            }
            if (e.kind == MatchView::Event::Kind::Died) audio_.death(e.at, false);
            break;
        }
        case MatchView::Event::Kind::Swing:
            audio_.swing(at, false, 0.6f, kMonsterStrikeAt - 0.22f); // whistles when striking, not when winding up
            break;
        }
    }
    (void)dt;
}

// Developer option --equip: like right-click, i.e. equip or unequip; online as a normal action to the server
void Game::applyEquipOption() {
    equipApplied_ = true;
    for (int id : options_.equip) {
        const auto& slots = inventory_.view().slots;
        auto it = std::find(slots.begin(), slots.end(), (ItemId)id);
        int slot = (int)(it - slots.begin());
        if (it != slots.end()) inventory_.move(slot, quickMoveTarget(inventory_.view(), slot));
    }
}

void Game::useHotbar(int index) {
    if (ownDead()) return;
    const Inventory& inv = inventory_.view();
    const int slot = kFirstBagSlot + index;
    const ItemDef* item = findItem(inv.slots[(size_t)slot]);
    if (!item) return;
    const int target = quickMoveTarget(inv, slot); // fitting equipment slot, if something lies there: swap
    if (target < 0) {
        notify(trf("{} cannot be equipped.", itemName(*item)), UiColor::kTextDim);
        return;
    }
    if (!inventory_.move(slot, target)) return;
    if (item->kind == ItemKind::Tool) notify(trf("{} in hand", itemName(*item)));
}

int Game::humanCount() const {
    return (int)std::ranges::count_if(remotes_.roster(), [](const PlayerInfo& p) { return !p.npc; });
}

int Game::ownMaxHealth() const { return maxHealth(inventory_.view().equipment(), ownCharacter().vitals); }

float Game::ownStaminaShare() const {
    const VitalRules& vitals = ownCharacter().vitals;
    const int most = staminaCapacity(vitals);
    return most > 0 ? (float)staminaTenths(player_.state().stamina, vitals) / (float)most : 0.0f;
}

int Game::restStructure() const {
    if (player_.state().lying || ownDead()) return -1;
    const Vec3& feet = player_.state().feet;
    int   best = -1;
    float nearest = kRestReach;
    for (const StructureView& s : match_.structures()) {
        const StructureDef& def = structureDef(structureDefs_, s.kind);
        if (def.rest <= 0 || (def.perPlayer > 0 && s.owner != ownId())) continue; // (the bed of someone else)
        const float distance = std::hypot(s.position.x - feet.x, s.position.z - feet.z);
        if (distance <= nearest) {
            nearest = distance;
            best = s.id;
        }
    }
    return best;
}

std::string Game::playerName(uint8_t id) const {
    if (id == kMonsterAttacker) return tr("an enemy"); // which kind, not in the network
    for (const PlayerInfo& p : remotes_.roster())
        if (p.id == id) return p.name;
    return trf("Player {}", id + 1);
}

void Game::onProjectiles(const ProjectilesMsg& msg) {
    projectiles_ = msg.projectiles;
    for (const ProjectilesMsg::Shot& shot : msg.shots) {
        if (std::find(seenShots_.begin(), seenShots_.end(), shot.id) != seenShots_.end()) continue;
        seenShots_.push_back(shot.id);
        if (seenShots_.size() > 64) seenShots_.pop_front();
        const float speed = length(shot.velocity);
        if (speed < 1e-3f) continue;
        const Vec3 direction = shot.velocity * (1.0f / speed);
        // Out of the gun of the shooter where it is seen, else where it really starts (an enemy, a vehicle)
        const auto gun = shot.shooter != kNoShooter ? muzzles_.find(shot.shooter) : muzzles_.end();
        const bool fromGun = gun != muzzles_.end() && length(gun->second - shot.origin) < 2.0f;
        const Vec3 from = fromGun ? gun->second : shot.origin;
        if (fromGun) {
            combatFx_.muzzle(from, direction);
            if (shot.shooter == ownId()) ownAnimation_.fire();
            else remotes_.recoil(shot.shooter);
        }
        if (shot.look == ProjectileLook::Bullet) tracers_.push_back({.id = shot.id, .origin = shot.origin, .direction = direction,
                                                                     .from = from, .speed = speed});
    }
    for (const ProjectilesMsg::End& end : msg.ends)
        for (Tracer& t : tracers_)
            if (t.id == end.id && !t.ended) {
                t.ended = true;
                t.hit = end.impact != ProjectileImpact::None;
                t.length = std::max(0.05f, dot(end.position - t.origin, t.direction));
                if (end.impact == ProjectileImpact::Static)
                    bulletHoles_.trace(t.origin, t.direction, t.length, t.surface);
                else if (end.impact == ProjectileImpact::Terrain && (!scene_ || !scene_->noGround))
                    BulletHoles::traceGround(world_->terrain(), t.origin, t.direction, t.length, t.surface);
            }
}

// Bullets fly on as seen; at their end one that hit something sparks there
void Game::updateTracers(float dt) {
    for (Tracer& t : tracers_) {
        t.traveled = std::min(t.traveled + t.speed * dt, t.length);
        if (t.traveled < t.length) continue;
        // A fast shot near maximum range can outrun its last snapshot. Keep its id and ray
        // briefly for a delayed or repeated end note, without drawing a stationary tracer.
        if (!t.ended && (t.wait += dt) < 0.3f) continue;
        if (t.hit) {
            const Vec3 at = t.origin + t.direction * t.length;
            if (dot(t.surface, t.surface) > 0) bulletHoles_.stamp(at, t.surface, t.direction, t.id);
            combatFx_.impact(at + t.surface * 0.015f, t.direction, CombatEffects::Material::Stone, 2);
        }
        t.speed = 0; // done
    }
    std::erase_if(tracers_, [](const Tracer& t) { return t.speed == 0; });
}

void Game::onCombatSnapshot(const SnapshotMsg& snapshot) {
    for (const SnapshotPlayer& p : snapshot.players) {
        const auto previous = lastHealth_.find(p.id);
        const bool died = previous != lastHealth_.end() && previous->second > 0 && p.health == 0;
        const int damage = previous != lastHealth_.end() ? previous->second - p.health : 0;
        lastHealth_[p.id] = p.health;
        const bool me = p.id == ownId();

        // Hit feedback (visuals only, the same on all clients because everyone sees the same health)
        if (damage > 0 && !me && predictedVictim_ == (int)p.id && time_ - predictedAt_ < 1.0f) {
            // own hit already shown at impact: only the number (and possibly the death)
            predictedVictim_ = -1;
            const RemotePlayers::Shown* victim = remotes_.find(p.id);
            combatFx_.number(victim ? victim->feet : p.state.feet, damage, p.health == 0);
            if (died) audio_.death(victim ? victim->feet : p.state.feet, false);
        } else if (damage > 0) {
            const bool mine = p.attacker == ownId();
            const RemotePlayers::Shown* shownVictim = me ? nullptr : remotes_.find(p.id);
            const Vec3 victimAt = me ? player_.state().feet : shownVictim ? shownVictim->feet : p.state.feet;
            audio_.hit(victimAt + Vec3{0, 1.2f, 0}, me);
            if (died) audio_.death(victimAt, me);
            if (me) {
                ownAnimation_.startHurt();
                // Where it came from: the player who hurt them, or the nearest enemy (not in the network which one)
                hurtFromKnown_ = false;
                if (const RemotePlayers::Shown* by = p.attacker < kMonsterAttacker ? remotes_.find(p.attacker) : nullptr) {
                    hurtFrom_ = by->feet;
                    hurtFromKnown_ = true;
                } else if (p.attacker == kMonsterAttacker) {
                    float nearest = 1e9f;
                    for (const MatchView::Shown& m : match_.shown())
                        if (const float d = length(m.feet - victimAt); m.alive() && d < nearest) {
                            nearest = d;
                            hurtFrom_ = m.feet;
                            hurtFromKnown_ = true;
                        }
                }
                if (screenShake_) // the more damage relative to the health, the stronger
                    shake_ = std::min(1.0f, shake_ + 0.35f + 1.2f * (float)damage / (float)std::max(1, ownMaxHealth()));
            } else {
                const RemotePlayers::Shown* victim = remotes_.find(p.id);
                const Vec3 at = victim ? victim->feet : p.state.feet; // where you see them right now
                const RemotePlayers::Shown* attacker = remotes_.find(p.attacker);
                const Vec3 from = mine ? player_.state().feet : attacker ? attacker->feet : at;
                combatFx_.hit(at, Vec3{at.x - from.x, 0, at.z - from.z}, damage, p.health == 0, mine);
                remotes_.startHurt(p.id);
                if (mine && screenShake_) shake_ = std::min(1.0f, shake_ + (p.health == 0 ? 0.3f : 0.12f));
            }
        }

        if (died) {
            const std::string killer = p.attacker == kNoAttacker ? std::string("?") : playerName(p.attacker);
            if (p.attacker == kMonsterAttacker) logInfo("Combat: {} was defeated by an enemy", playerName(p.id));
            else logInfo("Combat: {} defeated {}", killer, playerName(p.id));
            if (me)
                notify(p.attacker == kNoAttacker ? tr("You were defeated.") : trf("You were defeated by {}.", killer),
                       UiColor::kError);
            else if (p.attacker == ownId())
                notify(trf("You defeated {}!", playerName(p.id)), UiColor::kAccent);
            else
                notify(trf("{} defeated {}.", killer, playerName(p.id)), UiColor::kTextDim);
        }
        if (!me) continue;

        backIn_ = (float)p.back * 0.1f;
        backInAt_ = time_;
        ownBurst_ = p.health == 0 && (p.state.sideFlags & kSideBurst) != 0;
        if (hasCombatState_ && p.health > 0 && ownHealth_ <= 0) backSince_ = time_;
        if (hasCombatState_ && p.health < ownHealth_ && p.health > 0) hurtAt_ = time_;
        if (hasCombatState_ && p.health == 0 && ownHealth_ > 0) {
            deadSince_ = time_;
            killedBy_ = p.attacker == kNoAttacker ? std::string() : playerName(p.attacker);
            hurtAt_ = time_;
            swing_ = -1;
        }
        // Revived (dead before; the rules of a match also put living players where they start – without a message)
        if (hasCombatState_ && p.lives != ownLives_ && ownHealth_ <= 0)
            notify(worldSettings_.factions
                       ? trf("You came to in the camp of {}.", factionDef(ownFaction()).name)
                       : std::string(match_.spawnOf(ownId(), structureDefs_) ? tr("You came to at your own place.")
                                                                               : tr("You came to at the start.")));
        ownHealth_ = p.health;
        ownLives_ = p.lives;
        hasCombatState_ = true;
    }
}

// ---------------------------------------------------------------------------
// Local game: a landscape alone without a server - only clock and own figure (a project always plays on a server)
// ---------------------------------------------------------------------------
void Game::toggleDebugPanel() {
    debugPanel_ = !debugPanel_;
    window_.setMouseCaptured(!debugPanel_); // open: mouse free for the sliders, the game keeps running
    ui_.focus(-1);
}

void Game::toggleCameraInfo() {
    showCamera_ = !showCamera_;
    const std::string command = worldCommand() + cameraCommand(); // (with the world: the spot in every world)
    if (showCamera_) {
        if (options_.maxFrames == 0) window_.setClipboardText(command); // (a test run only logs it)
        notify(tr("Camera copied: ") + command, UiColor::kAccent);
    }
    logInfo("Camera: {}", command);
}

void Game::setClockTime(float time) {
    clock_.time = std::clamp(time, 0.0f, clock_.cycleSeconds() - 0.01f);
    if (mode_ == Mode::Local) {
        localClock_.time = clock_.time;
        return;
    }
    pendingTime_ = clock_.time;
    clockHoldUntil_ = now_ + 1.0; // do not jump back until the server sends the new value
}

void Game::setMoonPhase(float phase) {
    clock_.moonPhase = std::clamp(phase, 0.0f, 0.999f);
    if (mode_ == Mode::Local) {
        localClock_.moonPhase = clock_.moonPhase;
        return;
    }
    pendingMoon_ = clock_.moonPhase;
    clockHoldUntil_ = now_ + 1.0;
}

void Game::setClouds(float clouds) {
    clock_.clouds = clouds < 0 ? -1.0f : std::clamp(clouds, 0.0f, 1.0f);
    if (mode_ == Mode::Local) {
        localClock_.clouds = clock_.clouds;
        return;
    }
    pendingClouds_ = clock_.clouds;
    clockHoldUntil_ = now_ + 1.0;
}

void Game::setCirrus(float cirrus) {
    clock_.cirrus = cirrus < 0 ? -1.0f : std::clamp(cirrus, 0.0f, 1.0f);
    if (mode_ == Mode::Local) {
        localClock_.cirrus = clock_.cirrus;
        return;
    }
    pendingCirrus_ = clock_.cirrus;
    clockHoldUntil_ = now_ + 1.0;
}

void Game::setWind(float wind) {
    clock_.wind = wind < 0 ? -1.0f : std::clamp(wind, 0.0f, 1.0f);
    if (mode_ == Mode::Local) {
        localClock_.wind = clock_.wind;
        return;
    }
    pendingWind_ = clock_.wind;
    clockHoldUntil_ = now_ + 1.0;
}

void Game::setRain(float rain) {
    clock_.rain = rain < 0 ? -1.0f : std::clamp(rain, 0.0f, 1.0f);
    if (mode_ == Mode::Local) {
        localClock_.rain = clock_.rain;
        return;
    }
    pendingRain_ = clock_.rain;
    clockHoldUntil_ = now_ + 1.0;
}

void Game::setMist(float mist) {
    clock_.mist = mist < 0 ? -1.0f : std::clamp(mist, 0.0f, 1.0f);
    if (mode_ == Mode::Local) {
        localClock_.mist = clock_.mist;
        return;
    }
    pendingMist_ = clock_.mist;
    clockHoldUntil_ = now_ + 1.0;
}

void Game::toggleClockStopped() {
    clock_.stopped = !clock_.stopped;
    if (mode_ == Mode::Local) {
        localClock_.stopped = clock_.stopped;
    } else {
        pendingStop_ = clock_.stopped ? 1 : 0;
        clockHoldUntil_ = now_ + 1.0;
    }
    notify(clock_.stopped ? tr("Debug: time stopped") : tr("Debug: time runs again"), UiColor::kAccent);
}

void Game::sendClockDebug() {
    if (mode_ != Mode::Online || now_ - lastClockSend_ < 0.1) return; // not every frame while dragging
    if (pendingTime_ >= 0 && actions_.debugTime((uint16_t)std::lround(pendingTime_ / clock_.cycleSeconds() * 65535.0f))) {
        pendingTime_ = -1;
        lastClockSend_ = now_;
    }
    if (pendingStop_ >= 0 && actions_.debugClockStop(pendingStop_ == 1)) pendingStop_ = -1;
    if (pendingMoon_ >= 0 && actions_.debugMoon((uint8_t)std::lround(pendingMoon_ * 255.0f))) {
        pendingMoon_ = -1;
        lastClockSend_ = now_;
    }
    if (pendingClouds_ >= -1 &&
        actions_.debugClouds(pendingClouds_ < 0 ? 255 : (uint8_t)std::lround(pendingClouds_ * 254.0f))) {
        pendingClouds_ = -2;
        lastClockSend_ = now_;
    }
    if (pendingCirrus_ >= -1 &&
        actions_.debugCirrus(pendingCirrus_ < 0 ? 255 : (uint8_t)std::lround(pendingCirrus_ * 254.0f))) {
        pendingCirrus_ = -2;
        lastClockSend_ = now_;
    }
    if (pendingWind_ >= -1 && actions_.debugWind(pendingWind_ < 0 ? 255 : (uint8_t)std::lround(pendingWind_ * 254.0f))) {
        pendingWind_ = -2;
        lastClockSend_ = now_;
    }
    if (pendingRain_ >= -1 && actions_.debugRain(pendingRain_ < 0 ? 255 : (uint8_t)std::lround(pendingRain_ * 254.0f))) {
        pendingRain_ = -2;
        lastClockSend_ = now_;
    }
    if (pendingMist_ >= -1 && actions_.debugMist(pendingMist_ < 0 ? 255 : (uint8_t)std::lround(pendingMist_ * 254.0f))) {
        pendingMist_ = -2;
        lastClockSend_ = now_;
    }
}

void Game::startLocalTicks() {
    localLife_ = Vitality{.health = ownMaxHealth()};
    localAccumulator_ = 0;
    localTick_ = 0;
    remotes_.setLocalId(kLocalSelfId);
    sendLocalPlayerList();
}

void Game::sendLocalPlayerList() {
    PlayerListMsg list{.npcsPaused = npcsPaused_};
    list.players.push_back({.id = kLocalSelfId, .color = 0, .race = player_.race(), .faction = Faction::First, .name = nameInput_,
                            .equipment = inventory_.view().equipment()});
    std::vector<std::string> events;
    remotes_.onPlayerList(list, events);
}

void Game::updateLocalWorld(float dt) {
    constexpr float kAutosaveSeconds = 60.0f; // like the server
    if (localStore_ && time_ - localSavedAt_ >= kAutosaveSeconds) saveLocal();
    localAccumulator_ = std::min(localAccumulator_ + dt, 8 * kTickDt); // do not catch up forever after hitches
    while (localAccumulator_ >= kTickDt) {
        localAccumulator_ -= kTickDt;
        tickLocalWorld();
    }
}

void Game::tickLocalWorld() {
    ++localTick_;
    localClock_.advance(kTickDt);
    advanceClouds(localClock_, (double)localTick_ / kTickRate, worldSeed_, kTickDt);
    clock_ = localClock_;
    // As online at 30 Hz: a snapshot of the own figure (nobody hurts it here: no rules, no opponents)
    if (localTick_ % kSnapshotInterval != 0) return;
    localLife_.health = ownMaxHealth();
    SnapshotMsg snapshot{.serverTick = localTick_, .clock = localClock_};
    snapshot.players.push_back({.id = kLocalSelfId, .state = player_.state(), .health = (uint16_t)localLife_.health,
                                .lives = localLife_.lives, .attacker = localLife_.lastAttacker});
    remotes_.onSnapshot(snapshot);
    onCombatSnapshot(snapshot);
}

void Game::toggleNpcs() {
    const bool pause = !npcsPaused_;
    if (mode_ == Mode::Local) {
        npcsPaused_ = pause;
        sendLocalPlayerList();
    } else if (!actions_.debugNpcs(pause)) { // online the switch applies as soon as the server confirms it
        return;
    }
    notify(pause ? tr("Debug: NPCs stopped") : tr("Debug: NPCs run again"), UiColor::kAccent);
}

void Game::buildCamps() {
    camps_.clear();
    if (scene_) return; // scenes only have what is placed in the editor
    for (int i = 0; i < factionCount(); ++i) { // (the factions of the project: none in the menu and without one)
        const Faction faction = factionFromIndex(i);
        const Vec3 camp = factionCamp(*world_, faction);
        appendCampBanner(camps_, camp, std::atan2(-camp.x, camp.z), factionDef(faction).color);
    }
}

void Game::startSwing() {
    swing_ = 0;
    swingConnected_ = false;
    swingDuration_ = swingSeconds(inventory_.view().equipment(), ownCharacter().vitals);
    swingTarget_ = swingVictim_ = swingLog_ = -1;
    swingResource_ = -1;
    audio_.swing(player_.state().feet, true, swingDuration_);
}

// At the moment the axe hits in the picture: whatever stands within reach in front of you now is hit (whoever steps
// closer while winding up thus hits). Opponents come before trees; the action now goes to the server
void Game::chooseSwingTarget() {
    if (const int enemy = findEnemy(); enemy >= 0) {
        if (mode_ != Mode::Local && actions_.attack((uint8_t)enemy)) swingVictim_ = enemy;
        return;
    }
    if (const int monster = findMonster(); monster >= 0) { // a match: enemies
        if (actions_.hitMonster((uint16_t)monster)) swingVictim_ = 1000 + monster;
        return;
    }
    if (minePower(inventory_.view().slots[kSlotTool]) > 0) { // pickaxe: rocks and ore
        const int node = findResource(resources_, resourceField_, player_.state().feet, player_.camera().yaw, false, now_);
        if (node >= 0 && actions_.gather((uint16_t)node, true)) swingResource_ = node;
        return;
    }
    if (workPower(inventory_.view().slots[kSlotTool]) <= 0) return; // (a weapon or the fist: only into the air)
    const PlayerState& s = player_.state();
    swingTarget_ = felling_.findTarget(*world_, s.feet, player_.camera().yaw);
    if (swingTarget_ < 0) { // no standing tree: maybe a lying trunk to chop up
        const int log = felling_.findLog(*world_, s.feet, player_.camera().yaw, now_);
        if (log >= 0 && (mode_ != Mode::Online || actions_.chop(log))) swingLog_ = log;
        return;
    }
    if (mode_ != Mode::Online) return;
    if (!actions_.chop(swingTarget_)) {
        swingTarget_ = -1;
        return;
    }
    lastChopTree_ = swingTarget_;
    lastChopAt_ = now_;
}

// Where you see the axe hit in the picture, at the distance of the target (m, horizontally up to its surface): in the
// hit pose (kViewStruck in PlayerModel.cpp) the blade lies at the crosshair, in the camera system roughly in the
// direction (0.02; -0.02; 1 forwards). Flash and sparks there – otherwise they sit beside the axe
Vec3 Game::axeImpactPoint(float depth) const {
    const Camera c = viewCamera();
    const Vec3 forward = forwardFromYawPitch(c.yaw, c.pitch);
    const Vec3 right{std::cos(c.yaw), 0, std::sin(c.yaw)};
    const Vec3 up = cross(right, forward);
    return c.position + (forward + right * 0.02f - up * 0.02f) * std::clamp(depth, 0.7f, 2.5f);
}

// The axe hits something: stop briefly and jolt the camera – stronger against figures than against wood and stone
void Game::connectSwing(float stopSeconds, float kick) {
    swingConnected_ = true;
    hitStop_ = stopSeconds;
    if (screenShake_) viewKick_ = std::max(viewKick_, kick);
}

void Game::onChopImpact() {
    chooseSwingTarget();
    if (swingVictim_ >= 0) {
        // Hit: visuals now, at the moment of impact – the server's answer only comes after ping and interpolation and
        // only brings the damage number
        hitAt_ = time_; // hit marker at the crosshair
        connectSwing(0.07f, 1.0f);
        Vec3 at;
        bool known = false;
        if (swingVictim_ >= 1000) {
            if (const MatchView::Shown* m = match_.find((uint16_t)(swingVictim_ - 1000))) {
                at = m->feet;
                known = true;
                match_.predictHit(m->id);
            }
        } else if (const RemotePlayers::Shown* p = remotes_.find((uint8_t)swingVictim_)) {
            at = p->feet;
            known = true;
            remotes_.startHurt(p->id);
        }
        if (known) {
            const Vec3 from = player_.state().feet;
            const Vec3 dir{at.x - from.x, 0, at.z - from.z};
            // Number later (from the server)
            const auto material = swingVictim_ >= 1000 ? hitMaterialOf((uint16_t)(swingVictim_ - 1000))
                                                       : CombatEffects::Material::Blood;
            combatFx_.hit(at, dir, 6, false, false, material);
            combatFx_.impact(axeImpactPoint(length(dir) - 0.4f), dir, material, 0); // flash and sparks
            audio_.hit(at + Vec3{0, 1.2f, 0}, false);
            predictedVictim_ = swingVictim_;
            predictedAt_ = time_;
        }
    }
    if (swingResource_ >= 0 && (size_t)swingResource_ < resources_.size()) { // pickaxe hits stone
        hitAt_ = time_;
        connectSwing(0.05f, 0.6f);
        {
            const Vec3 rock = resources_[(size_t)swingResource_].pos, from = player_.state().feet;
            const Vec3 dir{rock.x - from.x, 0, rock.z - from.z};
            combatFx_.impact(axeImpactPoint(length(dir) - 0.6f), dir, CombatEffects::Material::Stone, 10);
        }
        audio_.chopWood(resources_[(size_t)swingResource_].pos + Vec3{0, 0.6f, 0});
        swingResource_ = -1;
    }
    if (swingLog_ >= 0) { // lying trunk: chips at the hit spot, chopped up after kLogChops blows
        const int tree = std::exchange(swingLog_, -1);
        LogCollider log;
        if (!felling_.logCapsule(*world_, tree, now_, log)) return;
        const Vec3 feet = player_.state().feet;
        const float dx = log.b.x - log.a.x, dz = log.b.z - log.a.z;
        const float k = std::clamp(((feet.x - log.a.x) * dx + (feet.z - log.a.z) * dz) / std::max(dx * dx + dz * dz, 1e-6f),
                                   0.0f, 1.0f);
        const Vec3 at = log.a + (log.b - log.a) * k + Vec3{0, log.radius * 0.8f, 0};
        const float yaw = std::atan2(at.x - feet.x, -(at.z - feet.z));
        connectSwing(0.05f, 0.6f);
        treeFx_.hitLog(tree, at, yaw);
        combatFx_.impact(at, Vec3{std::sin(yaw), 0, -std::cos(yaw)}, CombatEffects::Material::Wood, 5);
        audio_.chopWood(at);
        if (mode_ == Mode::Online || !felling_.chopLog(*world_, tree, now_)) return; // online: the server
        notify(trf("Chopped up – {}: pick up the pieces", bindings_.label(Command::Use)), UiColor::kOk);
        return;
    }
    if (swingTarget_ < 0) return; // into empty air
    const int tree = swingTarget_;
    const Tree& t = world_->trees()[(size_t)tree];
    connectSwing(0.05f, 0.6f);
    const Vec3 feet = player_.state().feet;
    const float yaw = std::atan2(t.x - feet.x, -(t.z - feet.z)); // from the player to the tree
    treeFx_.hit(tree, yaw);
    {
        const Vec3 dir{std::sin(yaw), 0, -std::cos(yaw)};
        const float depth = std::hypot(t.trunkX - feet.x, t.trunkZ - feet.z) - t.trunkRadius;
        combatFx_.impact(axeImpactPoint(depth), dir, CombatEffects::Material::Wood, 5);
    }
    audio_.chopWood(Vec3{t.x, t.y + 1.2f, t.z});
    if (mode_ == Mode::Online || !felling_.chop(*world_, tree, now_, yaw, blowPoints(inventory_.view().slots[kSlotTool], player_.race()))) return; // online: the server

    float fallYaw = 0, landing = 0;
    double since = 0;
    if (felling_.fallOf(tree, now_, fallYaw, landing, since)) treeFx_.fell(tree, fallYaw, landing, (float)since);
    ++treesFelled_;
    const PlantDef& plant = world_->plant(t);
    const int yield = yieldOf(plant, player_.race());
    yieldNotice(plant, inventory_.grant((ItemId)plant.itemId, yield), yield);
}

// E: pick up a piece of a trunk in front of you (both play styles); --gather picks up all within reach
void Game::updateBillets() {
    billetTaken_ = false;
    const Input& input = window_.input();
    const bool key = input.isMouseCaptured() && !character_.isOpen() && !chatOpen_ && bindings_.pressed(Command::Use);
    const bool test = options_.gather && time_ - lastAutoGather_ > 0.3f;
    if (!key && !test) return;
    int index = 0;
    const int tree = felling_.findBillet(*world_, player_.state().feet, player_.camera().yaw, index);
    if (tree < 0 || now_ - felling_.billetsSince(tree) < kBilletFlight || actions_.pendingBillet(tree, index)) return;
    if (mode_ == Mode::Online) {
        if (!actions_.pickBillet(tree, index)) return;
    } else {
        const PlantDef& plant = world_->plant(world_->trees()[(size_t)tree]);
        inventory_.grant((ItemId)plant.itemId, plant.pieceYield);
    }
    felling_.takeBillet(tree, index); // gone right away (online the server confirms)
    billetTaken_ = true;
    lastAutoGather_ = time_;
    audio_.chopWood(felling_.billetSpotOf(*world_, tree, index).pos, 0.0f);
}

void Game::yieldNotice(const PlantDef& plant, int added, int yield) {
    const ItemDef* item = findItem((ItemId)plant.itemId);
    if (!item || yield <= 0) return; // (it gives nothing: it just falls)
    if (added < yield)
        notify(trf("{} felled – the bag is full, {} {} left behind.", shownName(plant.name), yield - added, itemName(*item)), UiColor::kError);
    else
        notify(trf("{} felled: +{} {} (now {} in the bag)", shownName(plant.name), added, itemName(*item),
                   countItem(inventory_.view(), (ItemId)plant.itemId)),
               UiColor::kOk);
}

void Game::onLogs(const LogsMsg& msg) {
    if (!world_) return;
    const std::span<const Tree> trees = world_->trees();
    for (const LogState& s : msg.logs) {
        if (s.tree >= trees.size()) continue;
        const Tree& t = trees[s.tree];
        const LogPose pose{Vec3{t.x, t.y, t.z} + Vec3{s.base[0] * 0.01f, s.base[1] * 0.01f, s.base[2] * 0.01f},
                           normalize(Quat{s.turn[0] / 32767.0f, s.turn[1] / 32767.0f, s.turn[2] / 32767.0f,
                                          s.turn[3] / 32767.0f})};
        felling_.setLogPoseTarget(*world_, s.tree, pose, now_);
    }
    for (const BilletState& s : msg.billets) {
        if (s.tree >= trees.size()) continue;
        const Tree& t = trees[s.tree];
        const LogPose pose{Vec3{t.x, t.y, t.z} + Vec3{s.base[0] * 0.01f, s.base[1] * 0.01f, s.base[2] * 0.01f},
                           normalize(Quat{s.turn[0] / 32767.0f, s.turn[1] / 32767.0f, s.turn[2] / 32767.0f,
                                          s.turn[3] / 32767.0f})};
        felling_.setBilletPoseTarget(s.tree, s.index, pose);
    }
}

void Game::onFelling(const FellingMsg& msg) {
    if (msg.treeCount != felling_.size()) return; // another world (should not happen)
    // Remember newly felled trees (that still stand here), then take over the server state – only afterwards are fall
    // direction, landing angle and age known (also for trunks that fell before joining)
    std::vector<uint16_t> newFalls;
    for (const Felling::Fall& f : msg.falls)
        if (felling_.standing(f.tree)) newFalls.push_back(f.tree);
    // Sound: blows of the others (more work points or newly felled). The message arrives at about the wind-up – the
    // sound follows when the axe hits in its animation. Own blows already sound in onChopImpact.
    auto ownChop = [&](int tree) { return tree == lastChopTree_ && now_ - lastChopAt_ < 1.5; };
    auto chopSound = [&](int tree) {
        const Tree& t = world_->trees()[(size_t)tree];
        audio_.chopWood(Vec3{t.x, t.y + 1.2f, t.z}, kChopImpact);
    };
    for (const Felling::Damage& d : msg.damaged)
        if (d.damage > felling_.damage(d.tree) && !ownChop(d.tree)) chopSound(d.tree);
    for (uint16_t tree : newFalls)
        if (!ownChop(tree)) chopSound(tree);
    felling_.applyRemote(*world_, now_, msg.first, msg.end, msg.felled, msg.damaged, msg.falls, msg.billets);

    for (uint16_t tree : newFalls) {
        float fallYaw = 0, landing = 0;
        double since = 0;
        if (!felling_.fallOf(tree, now_, fallYaw, landing, since)) continue;
        // Only let the own tree fall when the axe hits
        float elapsed = (float)since;
        const float impact = kChopImpact * swingDuration_ / kChopInterval;
        if (tree == swingTarget_ && swing_ >= 0 && swing_ < impact) elapsed = std::min(elapsed, swing_ - impact);
        treeFx_.fell(tree, fallYaw, landing, elapsed);
        if (tree == lastChopTree_ && now_ - lastChopAt_ < 3.0) { // we felled that one
            ++treesFelled_;
            const PlantDef& plant = world_->plant(world_->trees()[tree]);
            Inventory test = inventory_.view();
            const int yield = yieldOf(plant, player_.race()), fits = addItem(test, (ItemId)plant.itemId, yield);
            if (fits < yield) yieldNotice(plant, fits, yield); // otherwise the inventory reports what came
        }
    }
}

void Game::openCharacter() {
    if (items().items.empty()) return; // (a project without items has no bag and nothing to wear: TicTacToe)
    character_.open();
    window_.setMouseCaptured(false);
}

void Game::closeCharacter() {
    character_.close();
    window_.setMouseCaptured(true);
}

// --bot: regularly equip or unequip something (tests prediction and the look for the others)
void Game::updateBotInventory() {
    if (time_ < nextBotMove_) return;
    nextBotMove_ = time_ + 0.7f;
    const Inventory& inv = inventory_.view();
    std::vector<int> candidates;
    for (int slot = 0; slot < kInventorySlotCount; ++slot)
        if (quickMoveTarget(inv, slot) >= 0) candidates.push_back(slot);
    if (candidates.empty()) return;
    int slot = candidates[(size_t)(time_ * 7.3f) % candidates.size()];
    inventory_.move(slot, quickMoveTarget(inv, slot));
}

uint8_t Game::ownColorIndex() const {
    if (mode_ == Mode::Online)
        for (const PlayerInfo& p : remotes_.roster())
            if (p.id == net_.playerId()) return (uint8_t)(p.color % kPlayerColorCount);
    return 0;
}

// ---------------------------------------------------------------------------
// Settings (last server, name, player key, antialiasing)
// ---------------------------------------------------------------------------
void Game::loadSettings() {
    std::ifstream in(settingsPath());
    for (std::string line; std::getline(in, line);) {
        if (line.starts_with("server=")) addressInput_ = line.substr(7);
        else if (line.starts_with("name=")) nameInput_ = sanitizeName(line.substr(5));
        else if (line.starts_with("id=")) playerKey_ = line.substr(3);
        else if (line.starts_with("aa=")) msaa_ = std::clamp(atoi(line.c_str() + 3), 1, 4);
        else if (line.starts_with("shadows=")) {
            shadows_ = shadowModeFromSetting(atoi(line.c_str() + 8));
            shadowsLow_ = shadowLowFromSetting(atoi(line.c_str() + 8));
            graphicsSaved_ = true;
        } else if (line.starts_with("renderscale=")) renderScale_ = snapRenderScale(atoi(line.c_str() + 12));
        else if (line.starts_with("picture=")) {
            int v[10] = {};
            size_t n = 0;
            for (std::istringstream in2(line.substr(8)); n < std::size(v) && in2 >> v[n];) ++n;
            if (n < std::size(v)) continue;
            picture_ = {.scale = std::clamp(v[0], 50, 100), .samples = std::clamp(v[1], 1, 4), .shadows = std::clamp(v[2], 0, 4),
                        .detail = std::clamp(v[3], 0, 2), .water = std::clamp(v[4], 0, 3), .clouds = std::clamp(v[5], 0, 2),
                        .shafts = std::clamp(v[6], 0, 2), .bloom = v[7] != 0, .occlusion = v[8] != 0, .plants = std::clamp(v[9], 0, 3)};
            pictureSaved_ = true;
        } else if (line.starts_with("shading=")) {
            simpleShading_ = line.substr(8) == "0";
            shadingSaved_ = true;
        } else if (line.starts_with("mobilepreset=")) mobilePresetSaved_ = true;
        else if (line.starts_with("reflections="))
            reflections_ = (Reflections)std::clamp(atoi(line.c_str() + 12), 0, 2);
        else if (line.starts_with("shafts="))
            shafts_ = (LightShafts)std::clamp(atoi(line.c_str() + 7), 0, 2);
        else if (line.starts_with("bloom=")) bloom_ = line.substr(6) != "0";
        else if (line.starts_with("ssao=")) ambientOcclusion_ = line.substr(5) != "0";
        else if (line.starts_with("grading=")) colorGrading_ = line.substr(8) != "0";
        else if (line.starts_with("cloudquality="))
            cloudQuality_ = (CloudQuality)std::clamp(atoi(line.c_str() + 13), 0, 2);
        else if (line.starts_with("race=")) race_ = line.substr(5);
        else if (line.starts_with("shake=")) screenShake_ = line.substr(6) != "0";
        else if (line.starts_with("vibration=")) vibration_ = line.substr(10) != "0" ? 100 : 0; // (on or off, before there were levels)
        else if (line.starts_with("padpictures=")) window_.input().choosePadPictures(std::atoi(line.c_str() + 12));
        else if (line.starts_with("vibrationlevel=")) vibration_ = std::clamp(std::atoi(line.c_str() + 15) / 10 * 10, 0, 100);
        else if (line.starts_with("mousesens="))
            mouseSensitivity_ = std::clamp(parseMouseValue(line.substr(10)).value_or(1.0f), kMinMouseSensitivity, kMaxMouseSensitivity);
        else if (line.starts_with("mousevert="))
            mouseVertical_ = std::clamp(parseMouseValue(line.substr(10)).value_or(1.0f), kMinMouseVertical, kMaxMouseVertical);
        else if (line.starts_with("minimapturn=")) minimapTurns_ = line.substr(12) != "0";
        else if (line.starts_with("aichat=")) aiChat_ = line.substr(7) != "0";
        else if (line.starts_with("volume=")) volume_ = std::clamp(atoi(line.c_str() + 7), 0, 100);
        else if (line.starts_with("musicvolume=")) musicVolume_ = std::clamp(atoi(line.c_str() + 12), 0, 100);
        else if (line.starts_with("soundoutput=")) soundOutput_.id = line.substr(12);
        else if (line.starts_with("soundoutputname=")) soundOutput_.name = line.substr(16);
        else if (line.starts_with("monitor=")) monitor_ = line.substr(8);
        else if (line.starts_with("display=")) displayMode_ = (DisplayMode)std::clamp(atoi(line.c_str() + 8), 0, 2);
        else if (line.starts_with("vsync=")) vsync_ = line.substr(6) != "0";
        else if (line.starts_with("maxfps=")) maxFps_ = std::clamp(atoi(line.c_str() + 7), 0, 1000);
        else if (line.starts_with("bgfps=")) backgroundFps_ = std::clamp(atoi(line.c_str() + 6), 0, 1000);
        else if (line.starts_with("uiscale="))
            uiScalePercent_ = std::clamp(atoi(line.c_str() + 8), kMinUiScale, kMaxUiScale);
        else if (line.starts_with("language=")) language_ = line.substr(9);
        else if (line.starts_with("bind=")) bindings_.loadLine(std::string_view(line).substr(5));
    }
    if (!embedded_) chooseStartLanguage(options_.language, language_, options_.maxFrames > 0); // (the editor's stays)
    if (nameInput_.empty()) nameInput_ = systemPlayerName();
    // Once generated, the key stays: servers recognize the player by it, even after a name change
    if (!isPlayerKey(playerKey_)) {
        playerKey_ = newPlayerKey();
        saveSettings();
    }
}

void Game::saveSettings() const {
    if (options_.maxFrames > 0) return; // test runs should not change anything
    std::error_code ec;
    const auto path = settingsPath();
    std::filesystem::create_directories(path.parent_path(), ec);
    std::ofstream out(path);
    out << "server=" << addressInput_ << "\nname=" << nameInput_ << "\nid=" << playerKey_ << "\naa=" << msaa_
        << "\nshadows=" << shadowModeSetting(shadows_, shadowsLow_) << "\nreflections=" << (int)reflections_
        << "\ncloudquality=" << (int)cloudQuality_ << "\nshafts=" << (int)shafts_ << "\nrenderscale=" << renderScale_
        << "\nshading=" << (simpleShading_ ? 0 : 1) << (mobilePresetSaved_ ? "\nmobilepreset=1" : "")
        << "\nbloom=" << (bloom_ ? 1 : 0) << "\nssao=" << (ambientOcclusion_ ? 1 : 0)
        << "\ngrading=" << (colorGrading_ ? 1 : 0)
        << "\nrace=" << race_
        << "\nshake=" << (screenShake_ ? 1 : 0) << "\nvibrationlevel=" << vibration_ << "\npadpictures=" << window_.input().padPictures() << "\nmousesens=" << std::format("{:.2f}", mouseSensitivity_)
        << "\nmousevert=" << std::format("{:.2f}", mouseVertical_)
        << "\nminimapturn=" << (minimapTurns_ ? 1 : 0) << "\naichat=" << (aiChat_ ? 1 : 0)
        << "\nvolume=" << volume_ << "\nmusicvolume=" << musicVolume_
        << "\ndisplay=" << (int)displayMode_ << "\nvsync=" << (vsync_ ? 1 : 0)
        << "\nmaxfps=" << maxFps_ << "\nbgfps=" << backgroundFps_ << "\nuiscale=" << uiScalePercent_
        << "\nmonitor=" << monitor_ << "\n";
    if (pictureSaved_) // (scale, samples, shadows, detail, water, clouds, shafts, bloom, occlusion, plants)
        out << std::format("picture={} {} {} {} {} {} {} {} {} {}\n", picture_.scale, picture_.samples, picture_.shadows, picture_.detail,
                           picture_.water, picture_.clouds, picture_.shafts, (int)picture_.bloom, (int)picture_.occlusion, picture_.plants);
    if (!soundOutput_.id.empty()) out << "soundoutput=" << soundOutput_.id << "\nsoundoutputname=" << soundOutput_.name << "\n";
    if (!language_.empty()) out << "language=" << language_ << "\n";
    out << bindings_.settingsText(); // keys the player changed (game/Bindings.h)
}

// The actions of the own character held right now (bit = index), for the graphs of camera and HUD
ActionBits Game::ownActionsHeld() const {
    ActionBits held = 0;
    for (size_t a = 0; a < ownCharacter().actions.size() && a < kMaxCharacterActions; ++a)
        if (bindings_.actionHeld(a)) held |= 1u << a;
    return held;
}

// Seconds until a direction held in a menu makes its second step and between the next ones; after some it gets faster
constexpr float kPadFirstStep = 0.36f, kPadNextStep = 0.1f, kPadFastStep = 0.055f;
constexpr int   kPadSlowSteps = 8;

// A gamepad in the menus: the widgets are operated with the keyboard already (arrows, Enter, Esc – ui/Ui), so its
// buttons become those keys while no game is being played. Start is the menu everywhere, like Esc
void Game::padMenuKeys() {
    Input& input = window_.input();
    PadStep step = std::exchange(padStep_, {}); // (where no menu is, nothing goes on)
    if (bindRow_ >= 0) return; // the options wait for a button to bind
    if (input.wasCodePressed(input::kPadStart)) input.injectPress(VK_ESCAPE);
    if (input.isMouseCaptured()) { // playing: only what the HUD has a use for
        if (chatOpen_) return;
        if (screenGraph_.editing()) { // (a line is written: the game sees none of its buttons)
            for (const auto& [button, key] : {std::pair(input::kPadA, VK_RETURN), std::pair(input::kPadB, VK_ESCAPE)})
                if (input.wasPadPressed(button)) input.injectPress(key), input.spendPadPress(button);
            return;
        }
        if (input.wasCodePressed(input::kPadA) && screenGraph_.takesEnter(true)) input.injectPress(VK_RETURN);
        if (input.wasCodePressed(input::kPadB) && screenGraph_.takesEscape()) input.injectPress(VK_ESCAPE);
        if (!screenGraph_.buttonsByKeys()) return; // (its buttons are not chosen by keys now)
    }
    static constexpr std::pair<InputCode, int> kKeys[] = {
        {input::kPadUp, VK_UP},       {input::kPadLeftStickUp, VK_UP},       {input::kPadDown, VK_DOWN},
        {input::kPadLeftStickDown, VK_DOWN}, {input::kPadLeft, VK_LEFT},     {input::kPadLeftStickLeft, VK_LEFT},
        {input::kPadRight, VK_RIGHT}, {input::kPadLeftStickRight, VK_RIGHT}, {input::kPadA, VK_RETURN},
        {input::kPadB, VK_ESCAPE},
    };
    for (const auto& [button, key] : kKeys) {
        const bool decides = key == VK_RETURN || key == VK_ESCAPE;
        if (!input.wasCodePressed(button) || (input.isMouseCaptured() && decides)) continue;
        input.injectPress(key);
        if (decides) input.spendPadPress(button);
        else step = {.button = button, .key = key, .wait = kPadFirstStep};
    }
    if (step.button == 0 || !input.isCodeHeld(step.button)) return;
    if (!input.wasCodePressed(step.button) && (step.wait -= frameSeconds_) <= 0) {
        input.injectPress(step.key, true);
        step.wait = ++step.steps < kPadSlowSteps ? kPadNextStep : kPadFastStep;
    }
    padStep_ = step;
}

std::vector<int> Game::msaaSteps() const {
    std::vector<int> counts;
    for (int n : {1, 2, 4})
        if (n <= renderer_.maxMsaaSamples()) counts.push_back(n);
    return counts;
}

void Game::cycleMsaa(int step) {
    msaa_ = renderer_.setMsaaSamples(stepIn(msaa_, msaaSteps(), step));
    saveSettings();
}

Game::Steps Game::optionSteps(Option option) const {
    switch (option) {
    case Option::Msaa: return positionIn(msaa_, msaaSteps());
    case Option::Shadows: return positionIn(shadowLevel(), shadowSteps());
    case Option::Reflections: return positionIn(reflections_, kReflectionSteps);
    case Option::Clouds: return positionIn(cloudQuality_, kCloudSteps);
    case Option::Shafts: return positionIn(shafts_, kShaftSteps);
    case Option::RenderScale: return positionIn(renderScale_, kRenderScaleSteps);
    case Option::Shading: return {simpleShading_ ? 0 : 1, 2};
    case Option::Display: return positionIn(displayMode_, kDisplaySteps);
    case Option::BackgroundFps: return positionIn(backgroundFps_, kBackgroundFpsSteps);
    case Option::UiScale: return {(uiScalePercent_ - kMinUiScale) / 10, (kMaxUiScale - kMinUiScale) / 10 + 1};
    case Option::Volume: return {volume_ / 10, 11};
    case Option::MusicVolume: return {musicVolume_ / 10, 11};
    case Option::Vibration: return {vibration_ / 10, 11};
    case Option::PadPictures: return {window_.input().padPictures(), input::kPadBrands + 1};
    }
    return {};
}

std::optional<float> Game::parseMouseValue(std::string_view text) {
    std::string clean;
    for (const char c : text)
        if (c != ' ') clean += c == ',' ? '.' : c; // (a German decimal comma too)
    float value = 0;
    const auto [end, error] = std::from_chars(clean.data(), clean.data() + clean.size(), value);
    if (error != std::errc{} || end != clean.data() + clean.size() || clean.empty() || !std::isfinite(value)) return std::nullopt;
    return value;
}

void Game::cycleVibration(int step) {
    vibration_ = std::clamp((vibration_ / 10 + step) * 10, 0, 100);
    const float share = (float)vibration_ / 100;
    if (vibration_) window_.input().vibrate(0.8f * share, 0.8f * share, 0.25f); // (felt at once)
    saveSettings();
}

void Game::toggleScreenShake() {
    screenShake_ = !screenShake_;
    if (!screenShake_) shake_ = 0;
    saveSettings();
}

// The options of the command line that show the landscape or map of this world again, without its rules
std::string Game::worldCommand() const {
    auto quoted = [](const std::string& text) {
        return text.find_first_of(" ;&|<>()") == std::string::npos ? text : "\"" + text + "\"";
    };
    if (shownProject_.empty()) return scene_ ? std::format("--scene {} ", quoted(scene_->name)) : std::string();
    std::string command = std::format("--project {} --alone ", quoted(shownProject_));
    if (scene_ && !options_.sceneName.empty()) command += std::format("--scene {} ", quoted(scene_->name));
    if (!scene_) command += std::format("--seed {} ", worldSeed_);
    for (const MatchSetting& m : shownSettings_) command += std::format("--setting {} ", quoted(std::format("{}={}", m.name, m.value)));
    return command;
}

std::string Game::cameraCommand() const {
    const Camera c = viewCamera();
    return std::format("--cam {:.2f} {:.2f} {:.2f} {:.1f} {:.1f}", c.position.x, c.position.y, c.position.z,
                       c.yaw * 180.0f / kPi, c.pitch * 180.0f / kPi);
}

void Game::toggleFlying() {
    if (!player_.flying() && !ownCharacter().fly) { // (the character says "no fly": the server would not take it)
        notify(tr("Flying is off for this character."), UiColor::kTextDim);
        return;
    }
    player_.setFlying(!player_.flying());
    notify(flying() ? tr("Flying on: WASD, Space up, Q down, Shift faster (F4 off)") : tr("Flying off"),
           UiColor::kAccent);
}

void Game::cycleVolume(int step) {
    volume_ = std::clamp((volume_ / 10 + step) * 10, 0, 100); // steps of ten, stop at the ends
    audio_.setVolume((float)volume_ / 100.0f);
    saveSettings();
}

void Game::cycleMusicVolume(int step) {
    musicVolume_ = std::clamp((musicVolume_ / 10 + step) * 10, 0, 100);
    saveSettings();
}

void Game::applyShake(Camera& camera) const {
    // Camera jolt after an own hit: briefly to the bottom left, with the momentum of the axe (radians)
    const float kick = viewKick_ * viewKick_;
    camera.pitch -= kick * 0.035f;
    camera.yaw -= kick * 0.018f;
    if (shake_ <= 0) return;
    // The strength grows with the square: small values barely noticeable, large ones clearly. Several odd frequencies
    // instead of randomness, so it trembles calmly instead of jumping.
    const float a = shake_ * shake_, t = time_;
    camera.yaw += a * 0.022f * (std::sin(t * 31.0f) + 0.5f * std::sin(t * 53.7f + 1.3f)); // radians
    camera.pitch += a * 0.018f * (std::sin(t * 37.3f + 2.1f) + 0.5f * std::sin(t * 61.1f));
    camera.position = camera.position + Vec3{std::sin(t * 43.0f + 0.7f), std::sin(t * 47.0f), 0} * (a * 0.03f); // m
}

void Game::cycleReflections(int step) {
    reflections_ = stepIn(reflections_, kReflectionSteps, step);
    renderer_.setReflections(reflections_);
    saveSettings();
}

void Game::cycleCloudQuality(int step) {
    cloudQuality_ = stepIn(cloudQuality_, kCloudSteps, step);
    renderer_.setCloudQuality(cloudQuality_);
    saveSettings();
}

void Game::cycleLightShafts(int step) {
    shafts_ = stepIn(shafts_, kShaftSteps, step);
    renderer_.setLightShafts(shafts_);
    saveSettings();
}

void Game::cycleRenderScale(int step) {
    renderScale_ = stepIn(renderScale_, kRenderScaleSteps, step);
    renderer_.setRenderScale(renderScale_);
    saveSettings();
}

void Game::cycleShading(int step) {
    simpleShading_ = step < 0; // two levels: simple on the left, full on the right (stop at the ends)
    renderer_.setSimpleShading(simpleShading_);
    saveSettings();
}

// --- Graphics quality ---

int Game::graphicsLevel() const {
    if (pictureShown()) {
        for (int level = 0; level < 4; ++level)
            if (picture_ == PictureQuality::level(level)) return level;
        return -1;
    }
    const bool ray = renderer_.rayShadowsAvailable() && !renderer_.integratedGpu();
    const WorldLevel now{msaa_, shadowLevel(), reflections_, cloudQuality_, shafts_, ambientOcclusion_, renderScale_, simpleShading_};
    for (int level = 0; level < 4; ++level)
        if (bloom_ && colorGrading_ && now == worldLevel(level, ray, renderer_.maxMsaaSamples())) return level;
    return -1;
}

void Game::setGraphicsLevel(int level) {
    if (pictureShown()) return setPicture(PictureQuality::level(level));
    const WorldLevel to = worldLevel(level, renderer_.rayShadowsAvailable() && !renderer_.integratedGpu(), renderer_.maxMsaaSamples());
    shadowsLow_ = to.shadows == kShadowMapsLow;
    renderer_.setLowShadowDetail(shadowsLow_);
    shadows_ = renderer_.setShadowMode(to.shadows == kShadowsRay ? ShadowMode::Ray : ShadowMode::Map);
    msaa_ = renderer_.setMsaaSamples(to.msaa);
    renderer_.setReflections(reflections_ = to.reflections);
    renderer_.setCloudQuality(cloudQuality_ = to.clouds);
    renderer_.setLightShafts(shafts_ = to.shafts);
    renderer_.setSimpleShading(simpleShading_ = to.simple);
    renderer_.setRenderScale(renderScale_ = to.renderScale);
    renderer_.setBloom(bloom_ = true);
    renderer_.setAmbientOcclusion(ambientOcclusion_ = to.occlusion);
    renderer_.setColorGrading(colorGrading_ = true);
    saveSettings();
}

bool Game::pictureShown() const {
    if (screen_ == Screen::MainMenu) return bareTitle();
    return screen_ == Screen::Playing && (worldSettings_.empty || flatMap() || screenView());
}

int Game::pictureParts() const { return (screen_ == Screen::MainMenu ? titleGraph_ : screenGraph_).pictureParts(); }

void Game::setPicture(const PictureQuality& picture) {
    picture_ = picture;
    pictureSaved_ = true;
    // (pictures of test runs: the same command gives the same picture)
    renderer_.setPicture(picture_, options_.maxFrames > 0 && !options_.screenshotPath.empty());
    screenGraph_.setPlants(picture_.growth());
    titleGraph_.setPlants(picture_.growth());
    saveSettings();
}

void Game::applyPictureOptions() {
    const GameOptions& o = options_;
    PictureQuality& p = picture_;
    if (o.quality >= 0) p = PictureQuality::level(o.quality);
    if (o.renderScale > 0) p.scale = std::clamp(o.renderScale, 50, 100);
    if (o.msaa > 0) p.samples = o.msaa;
    if (o.shadows >= 0) p.shadows = std::array{0, 4, 2, 1, 3}[(size_t)std::clamp(o.shadows, 0, 4)];
    if (o.shading >= 0) p.detail = std::clamp(o.shading, 0, 2);
    if (o.reflections >= 0) p.water = std::clamp(o.reflections, 0, 3);
    if (o.cloudQuality >= 0) p.clouds = std::clamp(o.cloudQuality, 0, 2);
    if (o.shafts >= 0) p.shafts = std::clamp(o.shafts, 0, 2);
    if (o.bloom >= 0) p.bloom = o.bloom != 0;
    if (o.ssao >= 0) p.occlusion = o.ssao != 0;
    if (o.plants >= 0) p.plants = std::clamp(o.plants, 0, 3);
    renderer_.setPicture(p, true); // (before the first picture)
    screenGraph_.setPlants(p.growth());
    titleGraph_.setPlants(p.growth());
}

// The settings of the graphics while a picture drawn by a screen rune is shown: under the same keys as those of a world in 3D, but
// only what the picture has
bool Game::pictureSetting(std::string_view key, ScreenSettings::Shown* shown, int step) {
    PictureQuality next = picture_;
    const auto levels = [&](const char* name, std::initializer_list<const char*> values, int& value) {
        const int count = (int)values.size();
        if (shown) *shown = {.label = std::string(tr(name)), .value = std::string(tr(values.begin()[std::clamp(value, 0, count - 1)])), .position = value, .count = count};
        value = std::clamp(value + step, 0, count - 1);
        return true;
    };
    const auto toggle = [&](const char* name, bool& value) {
        if (shown) *shown = {.label = std::string(tr(name)), .isSwitch = true, .on = value};
        if (step != 0) value = !value;
        return true;
    };
    const auto known = [&] {
        if (key == "plants" && (pictureParts() & ScreenGraph::PictureGround))
            return levels(trKey("Plants"), {trKey("few##plants"), trKey("normal##plants"), trKey("dense##plants"), trKey("lush##plants")}, next.plants);
        if (pictureParts() & (ScreenGraph::PictureSea | ScreenGraph::PictureGround | ScreenGraph::PictureSky)) {
            if (key == "render_scale") {
                const Steps at = positionIn(next.scale, kPictureScaleSteps);
                if (shown) *shown = {.label = std::string(tr("Render resolution")), .value = std::format("{} %", next.scale), .position = at.index, .count = at.count};
                next.scale = stepIn(next.scale, kPictureScaleSteps, step);
                return true;
            }
        }
        if (pictureParts() & ScreenGraph::PictureSea)
            if (key == "water_reflection")
                return levels(trKey("Water reflection"), {trKey("off"), trKey("simple"), trKey("high"), trKey("very high")}, next.water);
        if (pictureParts() & ScreenGraph::PictureSky)
            if (key == "clouds") return levels(trKey("Clouds"), {trKey("low"), trKey("medium"), trKey("high")}, next.clouds);
        if (!(pictureParts() & ScreenGraph::PictureGround)) return false;
        if (key == "shader_detail") return levels(trKey("Shader detail"), {trKey("simple"), trKey("full"), trKey("rich")}, next.detail);
        if (key == "antialiasing") {
            const std::vector<int> steps = msaaSteps();
            const Steps at = positionIn(next.samples, steps);
            if (shown) *shown = {.label = std::string(tr("Antialiasing")), .value = next.samples > 1 ? std::format("{}x MSAA", next.samples) : std::string(tr("off")), .position = at.index, .count = at.count};
            next.samples = stepIn(next.samples, steps, step);
            return true;
        }
        if (key == "shadows") return levels(trKey("Shadows"), {trKey("off"), trKey("low"), trKey("medium"), trKey("high"), trKey("very high")}, next.shadows);
        if (key == "light_shafts" && (pictureParts() & ScreenGraph::PictureSky)) return levels(trKey("Light shafts"), {trKey("off"), trKey("simple"), trKey("high")}, next.shafts);
        if (key == "bloom") return toggle(trKey("Bloom"), next.bloom);
        if (key == "occlusion") return toggle(trKey("Occlusion"), next.occlusion);
        return false;
    };
    if (!known()) return false;
    if (step != 0 && next != picture_) setPicture(next);
    return true;
}

void Game::chooseIntegratedGpuPreset() {
    // Measured on a Radeon 890M (1280 x 720, valley at noon): ray-traced shadows cost ~80 ms per frame there, shadow
    // maps ~11 ms (~5 ms on "low"), reflection "high" ~8 ms, 4x MSAA ~6 ms. What is on the command line stays.
    if (options_.shadows < 0) {
        shadowsLow_ = true;
        renderer_.setLowShadowDetail(true);
        shadows_ = renderer_.setShadowMode(ShadowMode::Map);
    }
    if (options_.reflections < 0) {
        reflections_ = Reflections::Simple;
        renderer_.setReflections(reflections_);
    }
    if (options_.cloudQuality < 0) {
        cloudQuality_ = CloudQuality::Low;
        renderer_.setCloudQuality(cloudQuality_);
    }
    if (options_.msaa <= 0) msaa_ = renderer_.setMsaaSamples(1);
    if (options_.shading < 0) {
        simpleShading_ = true;
        renderer_.setSimpleShading(true);
    }
    if (options_.renderScale < 0) { // automatic: equally fast even in fullscreen on large laptop displays
        renderScale_ = Renderer::kAutoRenderScale;
        renderer_.setRenderScale(renderScale_);
    }
    logInfo("Integrated GPU, first start: economical graphics levels chosen (Optionen > Grafik)");
    saveSettings();
}

void Game::chooseMobileGpuPreset() {
    // Measured on an Adreno 750 (3120 x 1440): ambient occlusion ~5 ms, light shafts ~2.5 ms per frame – on phone GPUs
    // every screen-filling pass costs loading and storing the whole image. What is on the command line stays.
    if (options_.shadows < 0) {
        shadowsLow_ = true;
        renderer_.setLowShadowDetail(true);
        shadows_ = renderer_.setShadowMode(ShadowMode::Map);
    }
    if (options_.reflections < 0) {
        reflections_ = Reflections::Simple;
        renderer_.setReflections(reflections_);
    }
    if (options_.cloudQuality < 0) {
        cloudQuality_ = CloudQuality::Low;
        renderer_.setCloudQuality(cloudQuality_);
    }
    if (options_.msaa <= 0) msaa_ = renderer_.setMsaaSamples(1);
    if (options_.shading < 0) {
        simpleShading_ = true;
        renderer_.setSimpleShading(true);
    }
    if (options_.ssao < 0) {
        ambientOcclusion_ = false;
        renderer_.setAmbientOcclusion(false);
    }
    if (options_.shafts < 0) {
        shafts_ = LightShafts::Off;
        renderer_.setLightShafts(shafts_);
    }
    mobilePresetSaved_ = true;
    logInfo("Phone GPU: lean graphics levels chosen (without ambient occlusion and light shafts; Optionen > Grafik)");
    saveSettings();
}

void Game::cycleDisplayMode(int step) {
    displayMode_ = stepIn(displayMode_, kDisplaySteps, step);
    window_.setDisplayMode(displayMode_);
    saveSettings();
}

std::string Game::displayModeValue() const {
    switch (displayMode_) {
    case DisplayMode::Borderless: return tr("borderless fullscreen");
    case DisplayMode::Fullscreen: return tr("fullscreen");
    default: return tr("window");
    }
}

void Game::togglePostEffect(bool& setting) {
    setting = !setting;
    renderer_.setBloom(bloom_);
    renderer_.setAmbientOcclusion(ambientOcclusion_);
    renderer_.setColorGrading(colorGrading_);
    saveSettings();
}

void Game::toggleVsync() {
    vsync_ = !vsync_;
    renderer_.setVsync(vsync_);
    saveSettings();
}

void Game::setMaxFps(int fps) {
    maxFps_ = std::clamp(fps, 0, 1000);
    saveSettings();
}

void Game::cycleBackgroundFps(int step) {
    backgroundFps_ = stepIn(backgroundFps_, kBackgroundFpsSteps, step);
    saveSettings();
}

// Next or previous language of the list (core/Text.h); takes effect at once – the menus ask for their texts every frame
void Game::cycleLanguage(int step) {
    const std::vector<Language>& all = languages();
    int at = 0;
    for (int i = 0; i < (int)all.size(); ++i)
        if (all[(size_t)i].code == currentLanguage()) at = i;
    language_ = all[(size_t)std::clamp(at + step, 0, (int)all.size() - 1)].code;
    setLanguage(language_);
    saveSettings();
}

void Game::cycleUiScale(int step) {
    uiScalePercent_ = std::clamp(uiScalePercent_ + step * 10, kMinUiScale, kMaxUiScale);
    saveSettings();
}

void Game::runUiScript(int frame) {
    Input& input = window_.input();
    if (uiReleaseCtrl_) {
        input.onKey(VK_CONTROL, false);
        uiReleaseCtrl_ = false;
    }
    if (frame < uiNextStepFrame_) return;
    const std::string step = uiSteps_.front();
    uiSteps_.erase(uiSteps_.begin());
    uiNextStepFrame_ = frame + 6; // the menu needs one or two frames until it shows the click
    const size_t space = step.find(' ');
    const std::string verb = step.substr(0, space), arg = space == std::string::npos ? "" : step.substr(space + 1);
    logInfo("UI script: {}", step);

    // Widget by label in the frame drawn last: exact, otherwise the first that begins like that
    auto find = [&]() -> const Ui::WidgetInfo* {
        for (const auto* all : {&ui_.lastWidgets(), &std::as_const(lastDrawnLabels_)}) // (the interface, then the screen runes)
            for (const auto& w : *all) if (!arg.empty() && w.label == arg) return &w;
        for (const auto* all : {&ui_.lastWidgets(), &std::as_const(lastDrawnLabels_)})
            for (const auto& w : *all) if (!arg.empty() && w.label.starts_with(arg)) return &w;
        std::string labels;
        for (const auto* all : {&ui_.lastWidgets(), &std::as_const(lastDrawnLabels_)})
            for (const auto& w : *all) if (!w.label.empty()) labels += (labels.empty() ? "" : ", ") + w.label;
        logInfo("UI script: \"{}\" not found – present are: {}", arg, labels);
        return nullptr;
    };
    auto click = [&](float x, float y) {
        input.onClick(x, y);
        input.onRelease(x, y);
    };
    auto tap = [&](int key) {
        input.onKey(key, true);
        input.onKey(key, false);
    };
    if (verb == "click-at" || verb == "press-at" || verb == "move-at" || verb == "release-at") {
        float x = 0, y = 0;
        std::istringstream(arg) >> x >> y;
        if (verb == "click-at") click(x, y);
        else {
            // Scripts run after beginFrame. Inject both the edge and held state in this frame.
            input.onCursor(x, y);
            if (verb != "move-at") input.injectMouseButton(verb == "press-at");
        }
    } else if (verb == "wheel-at") { // wheel-at X Y N: the pointer to that pixel, the wheel N notches (+ = up)
        float x = 0, y = 0, notches = 1;
        std::istringstream(arg) >> x >> y >> notches;
        input.onCursor(x, y);
        input.onWheel(notches);
    } else if (verb == "click" || verb == "next" || verb == "prev") {
        if (const Ui::WidgetInfo* w = find()) {
            const float y = w->y + w->h * 0.5f;
            if (verb == "click") click(w->x + w->w * 0.5f, y);
            else if (const float arrowX = verb == "next" ? w->nextX : w->backX; arrowX >= 0) click(arrowX, y);
            else logInfo("UI script: \"{}\" has no arrows", arg);
        }
    } else if (verb == "type") {
        // (the click that chose the field set its caret where it hit the text: typing in a script appends at the end)
        if (!uiTypeAtCaret_) tap(VK_END);
        uiTypeAtCaret_ = false;
        for (size_t pos = 0; pos < arg.size();) input.onChar(nextCodepoint(arg, pos));
    } else if (verb == "clear") { // Ctrl+Backspace empties the text field with focus
        input.onKey(VK_CONTROL, true);
        tap(VK_BACK);
        uiReleaseCtrl_ = true;
    } else if (verb == "key") {
        static constexpr std::pair<const char*, int> kKeys[] = {{"left", VK_LEFT},   {"right", VK_RIGHT}, {"up", VK_UP},
                                                                {"down", VK_DOWN},   {"enter", VK_RETURN},
                                                                {"esc", VK_ESCAPE},  {"tab", VK_TAB},
                                                                {"home", VK_HOME},   {"end", VK_END},
                                                                {"delete", VK_DELETE}, {"backspace", VK_BACK},
                                                                {"f2", VK_F1 + 1},   {"f3", VK_F1 + 2},
                                                                {"f8", VK_F1 + 7}};
        bool known = false;
        for (const auto& [name, key] : kKeys)
            if (arg == name) tap(key), known = true;
        // A test run shows the menu of a match only when asked to (pauseMenuVisible): Esc in a match asks
        if ((arg == "esc" || arg == "pad-start") && screen_ == Screen::Playing) options_.showMenu = true;
        // A key that moves the caret of a text field: the next "type" goes in there instead of at the end
        if (arg == "left" || arg == "right" || arg == "home" || arg == "delete" || arg == "backspace") uiTypeAtCaret_ = true;
        // ... or anything that can be bound (core/InputCode.h): "key x", "key mouse-right", "key pad-a"
        // (Start is the menu, no binding: only here it has a name)
        if (const InputCode code = known ? input::kNone : arg == "pad-start" ? input::kPadStart : inputCodeFromKey(arg); code) {
            known = true;
            if (input::isPad(code)) input.onPadButton(code, true), input.onPadButton(code, false);
            else if (code == input::kMouseRight) input.onRightClick(input.mouseX(), input.mouseY()), input.onRightRelease();
            else tap(code);
        }
        if (!known) logInfo("UI script: unknown key \"{}\"", arg);
    } else if (verb == "focus") { // focus away|back: another window comes to the front, and goes again
        options_.showMenu = true; // (the menu that opens by itself then is what such a test looks for)
        window_.pretendFocus(arg == "back");
    } else if (verb == "pointer") { // whether the cursor of the system is seen now
        logInfo("UI script: the pointer is {}, the menu {}", window_.pointerShown() ? "shown" : "hidden", pauseMenuVisible() ? "open" : "closed");
    } else if (verb == "key-down" || verb == "key-up") { // held until "key-up": walking, flying ("key-down d; wait 60; key-up d")
        const InputCode code = inputCodeFromKey(arg);
        const bool down = verb == "key-down";
        if (!code) logInfo("UI script: unknown key \"{}\"", arg);
        else if (code == input::kMouseRight) down ? input.onRightClick(input.mouseX(), input.mouseY()) : input.onRightRelease();
        else if (input::isPad(code)) input.onPadButton(code, down);
        else input.injectKey(code, down);
    } else if (verb == "pad" && arg.starts_with("battery")) { // pad battery PERCENT [charging]
        int percent = -1;
        std::string charging;
        std::istringstream(std::string(arg.substr(7))) >> percent >> charging;
        input.setPadBattery(percent, charging == "charging");
    } else if (verb == "pad" && (arg.starts_with("plug ") || arg.starts_with("unplug "))) {
        // pad plug N [PERCENT [charging]] | unplug N: one of several gamepads is there, or gone
        const bool  there = arg.starts_with("plug ");
        int         number = 0, percent = -1;
        std::string charging;
        std::istringstream(std::string(arg.substr(there ? 5 : 7))) >> number >> percent >> charging;
        if (number < 1 || number > Input::kPadSlots) logInfo("UI script: there is no gamepad {}", number);
        else {
            input.setPadSlot(number, {.connected = there, .battery = percent, .charging = charging == "charging"});
            input.onPadTouched(number);
            // (the one in use: the first that is there, as platform/Gamepads does it)
            if (there && input.padNumber() == 0) input.setPadNumber(number);
            if (!there && input.padNumber() == number) input.setPadNumber(0), input.onPadGone();
        }
    } else if (verb == "pad") { // pad xbox|playstation|nintendo|generic: whose names and pictures the buttons have
        static constexpr std::string_view kMakes[] = {"xbox", "playstation", "nintendo", "generic"}; // as input::PadBrand
        const auto make = std::ranges::find(kMakes, arg);
        if (make == std::end(kMakes)) logInfo("UI script: unknown make of gamepad \"{}\"", arg);
        else input.setPadBrand((input::PadBrand)(make - kMakes));
    } else if (verb == "stick") { // stick left|right X Y (-1..1, right and down positive): pushed until the next one
        std::string side;
        float x = 0, y = 0;
        std::istringstream(arg) >> side >> x >> y;
        const bool right = side == "right";
        input.onPadAxis(right ? input::kAxisRightX : input::kAxisLeftX, x);
        input.onPadAxis(right ? input::kAxisRightY : input::kAxisLeftY, y);
    } else if (verb == "server") { // a line for the own server, as with --server: "server variable Wind 0"
        if (host_.isRunning()) host_.consoleLine(arg);
        else logInfo("UI script: \"{}\" - no server of its own is running", step);
    } else if (verb == "setting") { // setting KEY N: an option of the program N steps up (or down), as a click on its arrows
        std::string key;
        int steps = 1;
        std::istringstream(arg) >> key >> steps;
        ScreenSettings::Shown shown;
        if (!setting(key, nullptr, steps)) logInfo("UI script: no setting \"{}\" here", key);
        else if (setting(key, &shown, 0)) logInfo("UI script: {} = {}", key, shown.isSwitch ? (shown.on ? "on" : "off") : shown.value);
    } else if (verb == "wait") {
        uiNextStepFrame_ = frame + std::max(1, std::atoi(arg.c_str()));
    } else {
        logInfo("UI script: unknown step \"{}\"", step);
    }
}

void Game::logUiWidgets() const {
    for (const Ui::WidgetInfo& w : ui_.lastWidgets())
        if (!w.label.empty()) logInfo("UI: {}{}{}", w.label, w.value.empty() ? "" : " = ", w.value);
}

void Game::limitFrameRate(std::chrono::steady_clock::time_point frameStart) {
    using Clock = std::chrono::steady_clock;
    limiterWait_ = 0;
    if (options_.maxFrames > 0 && options_.maxFps <= 0) return; // test runs measure unthrottled
    // In the background (without focus) a separate limit: saves power and heat while nobody is watching
    const int fps = options_.maxFps > 0 ? options_.maxFps : !window_.hasFocus() && backgroundFps_ > 0 ? backgroundFps_ : maxFps_;
    if (fps <= 0) return;
    const Clock::time_point deadline = frameStart + std::chrono::nanoseconds(1'000'000'000LL / fps);
    const Clock::time_point start = Clock::now();
    // Asleep nearly all the time, actively waiting only for the last bit - nobody sees that while the game is behind
    // other windows
    constexpr auto kRest = std::chrono::microseconds(700);
    if (deadline - start > kRest) sleepPrecisely(deadline - start - kRest);
    if (window_.hasFocus() || options_.maxFps > 0)
        while (Clock::now() < deadline) std::this_thread::yield();
    limiterWait_ = std::chrono::duration<float>(Clock::now() - start).count();
}

std::string Game::lightShaftsValue() const {
    switch (shafts_) {
    case LightShafts::Off: return tr("off");
    case LightShafts::High: return tr("high");
    default: return tr("simple");
    }
}

std::string Game::cloudQualityValue() const {
    switch (cloudQuality_) {
    case CloudQuality::Low: return tr("low");
    case CloudQuality::High: return tr("high");
    default: return tr("medium");
    }
}

std::string Game::reflectionsValue() const {
    switch (reflections_) {
    case Reflections::Off: return tr("off");
    case Reflections::Simple: return tr("simple");
    default: return tr("high");
    }
}

std::vector<int> Game::shadowSteps() const {
    std::vector<int> levels{kShadowsOff, kShadowMapsLow, kShadowMaps};
    if (renderer_.rayShadowsAvailable()) levels.push_back(kShadowsRay);
    return levels;
}

int Game::shadowLevel() const {
    switch (renderer_.shadowMode()) { // what actually applies (without a ray-tracing GPU it becomes shadow maps)
    case ShadowMode::Ray: return kShadowsRay;
    case ShadowMode::Map: return renderer_.lowShadowDetail() ? kShadowMapsLow : kShadowMaps;
    default: return kShadowsOff;
    }
}

void Game::cycleShadows(int step) {
    const int level = stepIn(shadowLevel(), shadowSteps(), step);
    shadowsLow_ = level == kShadowMapsLow;
    renderer_.setLowShadowDetail(shadowsLow_);
    shadows_ = renderer_.setShadowMode(level == kShadowsOff   ? ShadowMode::Off
                                       : level == kShadowsRay ? ShadowMode::Ray
                                                              : ShadowMode::Map);
    saveSettings();
}

std::string Game::shadowsValue() const {
    switch (shadowLevel()) {
    case kShadowsRay: return tr("Ray tracing");
    case kShadowMaps: return tr("Shadow maps");
    case kShadowMapsLow: return tr("Shadow maps low");
    default: return tr("off");
    }
}

std::string Game::msaaValue() const {
    const int n = renderer_.msaaSamples();
    return n > 1 ? std::format("{}x MSAA", n) : std::string(tr("off"));
}
