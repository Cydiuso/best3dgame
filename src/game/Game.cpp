#include "game/Game.h"
#include "models/SproutModel.h"
#include "game/SceneObjects.h"
#include "net/Content.h"

#include <algorithm>
#include <tuple>
#include <chrono>
#include <charconv>
#include <cmath>
#include <filesystem>
#include <format>
#include <fstream>
#include <random>
#include <string>
#include <thread>

#include "core/Log.h"
#include "core/System.h"
#include "game/CollisionDebug.h"
#include "game/SkyLight.h"
#include "platform/Keys.h"
#include "models/BuildingModels.h"
#include "models/ImportedModels.h"
#include "models/PropModels.h"
#include "rules/Crafting.h"
#include "models/TreeModels.h" // auch treeSpeciesName
#include "platform/Clock.h"
#include "renderer/ColorGrading.h"

namespace {
// Einstellungen neuer Welten von der Befehlszeile (--world/--host): wie "Neue Welt", mit --verteidigung im Spielmodus
// Verteidigung
WorldSettings cliWorldSettings(const GameOptions& options) {
    WorldSettings s;
    if (options.defense) {
        s.mode = 1;
        s.lakes = 1;
        s.rivers = 1;
    }
    return s;
}


// Schattenmodus in settings.txt bzw. --shadows: 0 = aus, 1 = Raytracing (so schon vor den Shadow Maps), 2 = Shadow Maps,
// 3 = Shadow Maps niedrig (kleinere Kaskaden, ferne seltener neu)
ShadowMode shadowModeFromSetting(int value) {
    return value == 0 ? ShadowMode::Off : value == 2 || value == 3 ? ShadowMode::Map : ShadowMode::Ray;
}
bool shadowLowFromSetting(int value) { return value == 3; }
int shadowModeSetting(ShadowMode mode, bool low) {
    return mode == ShadowMode::Off ? 0 : mode == ShadowMode::Map ? (low ? 3 : 2) : 1;
}
// Stufen der Optionszeile "Schatten", aufsteigend nach Kosten
enum ShadowLevel : int { kShadowsOff, kShadowMapsLow, kShadowMaps, kShadowsRay };
constexpr float    kMaxFrameTime = 0.1f; // größere Sprünge (Debugger, Fenster ziehen) abschneiden
constexpr uint32_t kLocalSeed = 1337;    // Welt im lokalen Spiel (und Standard des Servers)

std::filesystem::path settingsPath() {
    return userConfigDir() / "best3dgame" / "settings.txt";
}

// 128 Zufallsbits als 32 Hex-Ziffern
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
    return result.empty() ? "Spieler" : result;
}

// ---- Welten zum Hosten ----
constexpr const char* kDefaultHostWorld = "gehostet"; // für --host ohne --world (so hieß früher die einzige Welt)

std::filesystem::path hostedWorldsDir() { return userDataDir() / "best3dgame" / "worlds"; }

// Name -> Ordner unter hostedWorldsDir(); Pfade (mit \ / :) gelten so, wie sie dastehen (wie beim Server)
std::filesystem::path hostWorldPath(const std::string& world) {
    if (world.find_first_of("\\/:") != std::string::npos) return pathFromUtf8(world);
    return hostedWorldsDir() / pathFromUtf8(world);
}

std::string worldDisplayName(std::filesystem::path dir) {
    dir = dir.lexically_normal();
    if (dir.filename().empty()) dir = dir.parent_path(); // abschließendes "/"
    return pathToUtf8(dir.filename());
}

std::string_view trimmed(std::string_view text) {
    while (!text.empty() && text.front() == ' ') text.remove_prefix(1);
    while (!text.empty() && text.back() == ' ') text.remove_suffix(1);
    return text;
}

// Seed für eine neue Welt: leer = zufällig, sonst eine Zahl 0..2^32-1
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
// Nächster Wert einer Auswahlliste (aufsteigend) in Richtung step (+1/-1); an den Enden bleibt er stehen (die Punkte
// unter der Auswahl zeigen das Ende); unbekannter Wert -> erster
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

// Stufen der Optionen, aufsteigend (links = weniger, rechts = mehr)
const std::vector<Reflections>  kReflectionSteps = {Reflections::Off, Reflections::Simple, Reflections::High};
const std::vector<CloudQuality> kCloudSteps = {CloudQuality::Low, CloudQuality::Medium, CloudQuality::High};
const std::vector<LightShafts>  kShaftSteps = {LightShafts::Off, LightShafts::Simple, LightShafts::High};
// Renderauflösung in Prozent der Fenstergröße, vorn "automatisch" (Renderer::kAutoRenderScale = 0)
const std::vector<int>          kRenderScaleSteps = {Renderer::kAutoRenderScale, 40, 50, 60, 70, 80, 90, 100};
// Renderauflösung auf die nächste Stufe (Datei, Kommandozeile)
int snapRenderScale(int percent) {
    return percent == Renderer::kAutoRenderScale ? percent : std::clamp((percent + 5) / 10 * 10, 40, 100);
}
const std::vector<DisplayMode>  kDisplaySteps = {DisplayMode::Windowed, DisplayMode::Borderless, DisplayMode::Fullscreen};
const std::vector<int>          kBackgroundFpsSteps = {10, 30, 60, 0}; // 0 = wie Max. FPS
} // namespace

int Game::run(const GameOptions& options) {
    options_ = options;
    newWorldProject_ = options.project;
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
    // Testläufe speichern nichts; ohne --key bekäme jeder Client sonst denselben Schlüssel aus den Einstellungen
    if (!options.playerKey.empty()) playerKey_ = options.playerKey;
    else if (options.maxFrames > 0) playerKey_ = newPlayerKey();
    if (!options.connectAddress.empty()) addressInput_ = options.connectAddress;
    if (options.race) race_ = *options.race;
    if (options.faction) faction_ = *options.faction;

    player_.setBot(options.bot);
    player_.setWalk(options.walk);
    npcsPending_ = options.npcs;
    showAmbience_ = options.ambience;
    showCollision_ = options.collision;
    waterView_ = std::clamp(options.waterView, 0, 4);
    renderer_.setWaterView(waterView_);
    // Auf dem Monitor und im Anzeigemodus vom letzten Mal öffnen (Testläufe im Fenster, wie es das System will).
    // Unter Wayland/KDE wird das Vollbild kurz nach dem Start zurückgenommen – Window prüft und fordert es erneut an
    if (options.maxFrames == 0) window_.create("best3dgame", 1280, 720, monitor_, displayMode_);
    // Testlauf im Vollbild (--fullscreen): Leistung in der Auflösung des Bildschirms messen
    else if (options.fullscreen) window_.create("best3dgame", 1280, 720, monitor_, DisplayMode::Borderless);
    else window_.create("best3dgame", 1280, 720);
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
    if (!options.gradingExport.empty()) { // je Stimmung grading*.bmp in den Ordner (wie textures/ sie erwartet)
        const std::filesystem::path dir = pathFromUtf8(options.gradingExport);
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        for (int i = 0; i < kGradingMoods; ++i) {
            const auto mood = (GradingMood)i;
            const std::filesystem::path path = dir / (std::string(gradingFileStem(mood)) + ".bmp");
            const bool saved = saveGradingLutBmp(buildGradingLut(mood), path);
            logInfo("Farbtabelle {}gespeichert: {}", saved ? "" : "NICHT ", pathToUtf8(path));
        }
    }
    msaa_ = renderer_.msaaSamples();
    // Vor dem Hochladen der Welt: ein Wechsel der Stufen baut dann nur Pipelines und Ziele neu
    if (!graphicsSaved_ && renderer_.integratedGpu()) chooseIntegratedGpuPreset();
    // Einstellungen von vor dem Shaderdetail: auf integrierten GPUs gleich "einfach" (dort der größte Gewinn)
    else if (!shadingSaved_ && renderer_.integratedGpu() && options.shading < 0) {
        simpleShading_ = true;
        renderer_.setSimpleShading(true);
        saveSettings();
    }
    if (renderer_.mobilePath() && !mobilePresetSaved_) chooseMobileGpuPreset();
    renderer_.uploadModels(loadImportedModels()); // Modelle aus Blender (models/ neben dem Programm)
    // Hintergrund fürs Menü und lokales Spiel (--szene lädt gleich die Szene: das Tal wäre umsonst)
    if (options.sceneName.empty()) loadWorld(kLocalSeed, {}, options.testWorld);
    // Testläufe zeigen im Menü immer dieselben Orte (Vorher/Nachher vergleichbar), sonst jedes Mal andere
    if (options.maxFrames == 0) menuRandom_ = Random(std::random_device{}());
    // Testläufe sind stumm (laufen nebenher), außer mit --sound; --audio-out nimmt stattdessen auf
    audio_.init(options.maxFrames == 0 || options.sound, options.audioOut, (float)volume_ / 100.0f);

    Clock clock;
    int frames = 0;
    double measuredTime = 0; // Testmodus: Zeit der zweiten Hälfte der Frames (nach dem Einschwingen)
    int measuredFrames = 0;
    double longestFrame = 0; // längster Frame darin (Ruckler, z. B. beim Nachladen)
    double measuredGpu = 0;  // GPU-Zeit darin (ms, Zeitstempel), falls messbar
    int gpuFrames = 0;

    if (options.menuPage == "mehrspieler") menuPage_ = MenuPage::Multiplayer;
    else if (options.menuPage == "charakter") menuPage_ = MenuPage::Character;
    else if (options.menuPage.starts_with("optionen")) { // auch optionen-anzeige, optionen-steuerung (Reiter)
        menuPage_ = MenuPage::Options;
        optionsTab_ = options.menuPage == "optionen-anzeige" ? 1
                      : options.menuPage == "optionen-ton"     ? 2
                      : options.menuPage == "optionen-steuerung" ? 3
                                                               : 0;
    }
    else if (options.menuPage == "pause-optionen") openPauseOptions_ = true;
    else if (options.menuPage == "debug") openDebugPanel_ = true;
    else if (options.menuPage != "pause" && options.menuPage != "einzelspieler" && options.menuPage != "neue-welt" &&
             !options.menuPage.empty())
        logInfo("Unbekannte Seite \"{}\" - erlaubt: einzelspieler, neue-welt, mehrspieler, charakter, "
                "optionen(-anzeige/-steuerung), pause, pause-optionen, debug", options.menuPage);
    // Tageszeit: --time/--moon für Testläufe, sonst Vormittag bei Vollmond
    applyClockOptions(clock_);
    localClock_ = clock_;
    clockPending_ = options.timeHours >= 0 || options.moonPhase >= 0 || options.clouds >= -1 || options.cirrus >= -1 ||
                    options.wind >= -1;
    // lokal spielen, Pausemenü bzw. Debug-Leiste offen (mit --menu)
    const bool pausePage = options.menuPage.starts_with("pause") || options.menuPage == "debug";

    // Startbildschirm: Testläufe ohne --menu spielen direkt lokal (wie früher)
    if (options.hostMenu) openWorlds(WorldsPurpose::Host);
    else if (options.menuPage == "einzelspieler") openWorlds(WorldsPurpose::Singleplayer);
    else if (options.menuPage == "neue-welt") {
        openWorlds(WorldsPurpose::Singleplayer);
        openNewWorld();
    } else if (options.host)
        startHosting(hostWorldPath(options.hostWorld.empty() ? kDefaultHostWorld : options.hostWorld),
                     options.seed.value_or(kLocalSeed), cliWorldSettings(options));
    else if (!options.hostWorld.empty() && options.connectAddress.empty()) { // --world ohne --host: Einzelspieler
        const std::filesystem::path dir = hostWorldPath(options.hostWorld);
        startLocal(&dir, options.seed.value_or(kLocalSeed), cliWorldSettings(options));
    }
    else if (!options.worldCode.empty() || !options.sceneName.empty()) startLocal();
    else if (!options.connectAddress.empty()) startOnline(addressInput_);
    else if (options.viewer) {
        openViewer();
        if (!options.viewer->empty() && !viewer_.select(*options.viewer))
            logInfo("Unbekanntes Modell \"{}\" - erlaubt: mensch, elf, orc, moosling, sproessling, eiche, birke, fichte, kiefer, "
                    "banner", *options.viewer);
        if (options.zoom > 0) viewer_.distanceScale = options.zoom;
        // --view: Blickwinkel auf das Modell (0 = von vorn, Grad), sonst kreist die Kamera
        if (options.yawDegrees != 0 || options.pitchDegrees != 0)
            viewer_.setView(kPi + radians(options.yawDegrees), radians(options.pitchDegrees));
        if (options.studio) {
            viewer_.background = ModelViewer::Background::White;
            viewer_.showUi = false;
        }
        if (!options.animation.empty() && !viewer_.setAnimation(options.animation))
            logInfo("Unbekannte Animation \"{}\" - erlaubt: stehen, gehen, rennen, springen, hieb, treffer",
                    options.animation);
    } else if (options.maxFrames > 0 && (!options.showMenu || pausePage)) startLocal();

    while (window_.processMessages()) {
        const bool minimized = window_.isMinimized();
        if (minimized && net_.status() == NetClient::Status::Idle) {
            window_.waitForMessages(); // nichts zu tun
            clock.tick();
            continue;
        }
        if (minimized) sleepMilliseconds(5); // online weiterlaufen, damit die Verbindung bestehen bleibt, aber nicht zeichnen
        if (window_.consumeResized()) renderer_.onWindowResized();

        float frameTime = clock.tick();
        const auto frameStart = std::chrono::steady_clock::now();
        // Testbild (--screenshot): feste 1/60 s je Frame, damit Wind, Gras und Uhr bei gleichem Befehl immer gleich
        // stehen und sich Vorher/Nachher Pixel für Pixel vergleichen lassen. Gemessen wird weiter die echte Zeit.
        // Lokal läuft dann auch die Spielzeit (Fällen, Stämme, Physik) in festen Schritten; online nicht (das Netz
        // braucht die echte Zeit)
        const bool fixedStep = options.maxFrames > 0 && !options.screenshotPath.empty() && !options.realTime;
        const float dt = fixedStep ? 1.0f / 60.0f : std::min(frameTime, kMaxFrameTime);
        now_ += fixedStep && mode_ == Mode::Local ? dt : frameTime;
        time_ += dt;
        // CPU-Zeit = Frame-Zeit ohne das Warten auf GPU und Anzeige im letzten drawFrame
        fps_.addFrame(frameTime, std::max(frameTime - renderer_.lastWaitSeconds() - limiterWait_, 0.0f),
                      renderer_.gpuMilliseconds());
        if (options.maxFrames > 0 && frames == options.maxFrames / 2) renderer_.resetGpuSections();
        if (options.maxFrames > 0 && frames >= options.maxFrames / 2) {
            measuredTime += frameTime;
            ++measuredFrames;
            longestFrame = std::max(longestFrame, (double)frameTime);
            if (renderer_.gpuMilliseconds() >= 0) {
                measuredGpu += renderer_.gpuMilliseconds();
                ++gpuFrames;
            }
        }

        ui_.newFrame();
        if (!uiSteps_.empty()) runUiScript(frames);
        overlay_.clear();
        dynamicObjects_.clear();
        toonObjects_.clear();
        modelInstances_.clear();
        // Betten als Modell aus der Datei, solange es geladen ist (sonst das eingebaute Ersatzmodell)
        std::vector<ModelInstance>* bedModels = renderer_.hasModel(ModelId::Bed) ? &modelInstances_ : nullptr;
        if (uiScreen_ != screen_) {
            ui_.focus(0);
            uiScreen_ = screen_;
        }

        updateNetwork(now_);
        clock_.advance(dt); // zwischen zwei Snapshots weiterlaufen lassen (online stellt sie der Server)
        sendClockDebug();
        // Gemeinsame Zeit (Wolken, Wind, Atmosphäre: alle sehen dasselbe); lokal vor dem ersten Snapshot die eigene Zeit
        const double serverTime = remotes_.serverSeconds().value_or(time_);
        advanceClouds(clock_, serverTime, worldSeed_, dt); // wie der Server, bis der nächste Snapshot sie stellt
        const Wind wind = wind_.at(clock_, serverTime);

        if (screen_ == Screen::MainMenu || screen_ == Screen::Worlds || screen_ == Screen::NewWorld ||
            screen_ == Screen::Connecting)
            updateMenuSpot(); // vor den Menüs: die Abblende liegt unter der Oberfläche
        Camera camera = menuCamera();
        torchFlames_.clear();
        lights_.clear();
        // Handy: Stick und Knöpfe werden zu Tasten und Maus, bevor das Spiel die Eingaben liest
        const bool touchPlaying = screen_ == Screen::Playing && window_.input().isMouseCaptured() &&
                                  !character_.isOpen() && !chatOpen_ && !debugPanel_;
        touch_.update(window_.input(), (float)window_.clientWidth(), (float)window_.clientHeight(), hudScale(),
                      touchPlaying);
        switch (screen_) {
        case Screen::MainMenu:
            drawMainMenu();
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
            // Ziehen, das in einer Bedienleiste beginnt, dreht nicht die Kamera
            const Input& input = window_.input();
            auto over = [&](const MenuArea& r) {
                return input.mouseX() >= r.x && input.mouseX() < r.x + r.w && input.mouseY() >= r.y &&
                       input.mouseY() < r.y + r.h;
            };
            viewer_.update(dt, input, viewer_.showUi && (over(viewerPanel()) || over(viewerViewPanel())));
            // Modell mittig zwischen den beiden Bedienleisten
            const float W = (float)std::max(1, window_.clientWidth());
            const MenuArea left = viewerViewPanel();
            const float gapCenter = (left.x + left.w + viewerPanel().x) * 0.5f;
            camera = viewer_.camera(W / (float)std::max(1, window_.clientHeight()), gapCenter / W);
            viewer_.appendMeshes(dynamicObjects_, toonObjects_, bedModels);
            break;
        }
        case Screen::Playing: {
            updatePlaying(dt, now_);
            Camera firstPerson = viewCamera();
            if (!character_.isOpen()) applyShake(firstPerson); // auch die Axt vor der Kamera wackelt mit
            const float eyeHeight = raceDef(player_.race()).eyeHeight;
            camera = character_.camera(firstPerson, firstPerson.position - Vec3{0, eyeHeight, 0},
                                       firstPerson.yaw, eyeHeight / kPlayerEyeHeight, *world_,
                                       (float)window_.clientWidth() / (float)std::max(1, window_.clientHeight()));
            if (sideView()) camera = choosing_ ? choiceCamera() : sideCamera(firstPerson, dt);
            if (options_.freeCamera) { // Testansicht von beliebiger Stelle, auf Wunsch sich drehend
                options_.freeCamera->yaw += options_.cameraTurn * dt;
                camera = *options_.freeCamera;
            }
            // Gras weicht allen Figuren aus: der eigenen und allen anderen (Spieler, NPCs) – bei allen gleich
            walkers_.clear();
            walkers_.push_back({0xFFFFFFFFu, firstPerson.position - Vec3{0, eyeHeight, 0}});
            for (const RemotePlayers::Shown& p : remotes_.shown()) walkers_.push_back({p.id, p.feet});
            for (const DefenseView::Shown& m : defense_.shown()) walkers_.push_back({0x10000u + m.id, m.feet});
            grassTrail_.update(walkers_, time_, camera.position, world_->terrain());
            if (!worldSettings_.defense()) appendMesh(dynamicObjects_, camps_); // Verteidigung: Nexus statt Lager
            defense_.appendMeshes(dynamicObjects_, bedModels, *world_, worldSeed_, time_, remotes_.roster(), monsterDefs_,
                                  modelInstances_, camera.position);
            if (buildMode_) { // Vorschau des Bauteils (grün: geht, rot: geht nicht)
                const Piece piece = buildCandidate();
                appendPieceGhost(dynamicObjects_, piece, world_->terrain(), buildProblem(piece).empty());
            }
            // Sammelstellen in der Nähe (kleine bis 60 m, Felsen bis 140 m); genommene fehlen
            for (size_t i = 0; i < resources_.size(); ++i) {
                const ResourceNode& n = resources_[i];
                const float range = needsPickaxe(n.kind) ? 140.0f : 60.0f;
                const Vec3 d = n.pos - camera.position;
                if (d.x * d.x + d.z * d.z > range * range || !resourceField_.available((int)i, now_)) continue;
                appendResourceNode(dynamicObjects_, n, (int)i, resourceField_.hits((int)i));
            }
            remotes_.appendMeshes(dynamicObjects_, &torchFlames_, sideView() ? &toonObjects_ : nullptr);
            treeFx_.appendChips(dynamicObjects_);
            treeFx_.appendBillets(dynamicObjects_, forest_, now_, camera.position,
                                  [&](int tree, int index) { return inventory_.pendingBillet(tree, index); });
            combatFx_.appendBlood(dynamicObjects_);
            if (showCollision_) {
                std::vector<CollisionFigure> figures; // die eigene nicht: die Kamera steckt darin
                for (const RemotePlayers::Shown& p : remotes_.shown()) figures.push_back({p.feet, kPlayerRadius});
                for (const DefenseView::Shown& m : defense_.shown())
                    if (m.alive()) figures.push_back({m.feet, monsterDefOf(m.kind).radius});
                appendCollisionDebug(dynamicObjects_, *world_, camera.position, player_.obstacles(), figures);
            }
            // Atmosphäre aus der Serverzeit (alle sehen dasselbe)
            if (showAmbience_)
                ambience_.build(camera.position, clock_, serverTime, wind_, treeFx_.motions(), particles_);
            else particles_.clear();
            combatFx_.appendParticles(particles_); // Aufprall: Blitz und Funken
            if (choosing_) appendChoiceModels(); // Figurenwahl: alle vier statt der eigenen
            else appendOwnModel(firstPerson, dt); // zuletzt: die Axt vor der Kamera wirft keinen Schatten
            // Fackeln: Flammen (Teilchen) und Licht, aus der Serverzeit – bei allen gleich
            addTestTorches();
            for (const TorchFlame& torch : torchFlames_)
                addTorchFire(torch, serverTime, wind.direction * wind.strength, particles_, lights_);
            if (scene_) // Szene: Nexus, Modelle, Fackeln (das Unbewegte liegt fest im GPU-Speicher)
            {
                appendSceneDynamic(*scene_, world_->terrain(), renderer_, serverTime, wind.direction * wind.strength,
                                   dynamicObjects_, modelInstances_, lights_, particles_, sceneMatch_);
                // Gesetzte Gegner: in der Partie kommen sie als Wachen vom Server, sonst stehen sie nur da
                if (!sceneMatch_)
                    appendSceneEnemies(*scene_, world_->terrain(), {}, time_, camera.position, dynamicObjects_,
                                       modelInstances_);
                else // Aufsammelbares: was gerade daliegt (der Server führt Buch)
                    for (size_t i = 0; i < scenePickups_.size(); ++i)
                        if (!(defense_.state().pickupsTaken >> i & 1u))
                            appendPickup(dynamicObjects_, scenePickups_[i].position, scenePickups_[i].kind, time_);
            }
            drawHud(camera);
            if (character_.isOpen()) drawCharacterScreen();
            // Testläufe ohne --menu zeigen das Spiel (headless lässt sich die Maus nicht fangen)
            else if (debugPanel_) drawDebugPanel();
            else if (!window_.input().isMouseCaptured() && (options_.maxFrames == 0 || options_.showMenu))
                drawPauseMenu(); // kann die Sitzung beenden
            break;
        }
        }

        if (minimized) continue;
        if (!options.screenshotPath.empty() && frames + 1 == options.maxFrames)
            renderer_.requestScreenshot(options.screenshotPath);
        const bool playing = screen_ == Screen::Playing;
        // Ton: Klicks der Oberfläche, dann Hörer und Atmosphäre (Hörer = Kamera, auch im Menü)
        for (int i = ui_.takeClicks(); i > 0; --i) audio_.uiClick();
        if (ui_.takeHovers() > 0) audio_.uiHover();
        audio_.update(dt, camera, world_.get(), wind, clock_.hours());

        const bool grass = options_.grass && (screen_ != Screen::Viewer || viewerGrass_);
        if (world_ && grass && grassField_.update(camera.position)) renderer_.uploadGrass(grassField_.data());
        Environment environment = environmentAt(clock_);
        applyClouds(environment, cloudCover(clock_, serverTime, worldSeed_), wind);
        environment.cirrus = cirrusAmount(clock_, serverTime, worldSeed_);
        renderer_.drawFrame({
            .camera = camera,
            .environment = environment,
            .time = time_,
            .dynamicObjects = &dynamicObjects_,
            .dynamicShadowIndices = playing ? shadowIndices_ : SIZE_MAX,
            .toonObjects = toonObjects_.indices.empty() ? nullptr : &toonObjects_,
            .models = modelInstances_,
            .studioBackground = screen_ == Screen::Viewer ? viewer_.studioBackground() : std::nullopt,
            .treeMotions = playing ? std::span<const TreeMotion>(treeFx_.motions()) : std::span<const TreeMotion>(),
            .particles = playing ? std::span<const ParticleInstance>(particles_) : std::span<const ParticleInstance>(),
            .lights = playing ? std::span<const PointLight>(lights_) : std::span<const PointLight>(),
            .grassBenders = playing ? grassTrail_.benders() : std::span<const GrassBender>(),
            .overlay = &overlay_,
        });

        if (options.maxFrames > 0 && ++frames >= options.maxFrames) {
            if (!options.uiScript.empty()) logUiWidgets();
            break;
        }
        limitFrameRate(frameStart);
    }

    if (isHeadless() && screen_ == Screen::Playing) {
        auto describe = [](const EquipmentIds& equipment) {
            std::string worn;
            for (ItemId id : equipment)
                if (const ItemDef* def = findItem(id)) worn += std::format("{}{}", worn.empty() ? "" : ", ", def->name);
            return worn.empty() ? std::string("nichts") : worn;
        };
        logInfo("Ausruestung: {}", describe(inventory_.view().equipment()));
        // Atmosphäre im letzten Frame, je Art (in der Reihenfolge von ParticleKind) – zum Prüfen ohne Bild
        int kinds[9] = {};
        for (const ParticleInstance& p : particles_) ++kinds[std::clamp((int)p.kind, 0, 8)];
        logInfo("Ambiente: Nebel {}, Laub {} (+{} am Boden), Voegel {}, Leuchtkaefer {}, Muecken {}, Schmetterlinge {}, "
                "Kaefer {}, Flammen {}", kinds[0], kinds[1], kinds[2], kinds[3], kinds[4], kinds[5], kinds[6], kinds[7],
                kinds[8]);
        logInfo("Punktlichter: {}", lights_.size());
        logInfo("Leben {} von {}, Ausdauer {:.1f}, Wiederbelebungen {}, Fraktion {}", ownHealth_, ownMaxHealth(),
                player_.state().stamina / 10.0f, ownLives_, factionDef(ownFaction()).name);
        std::vector<LogCollider> logs;
        forest_.logs(*world_, now_, logs);
        appendRockColliders(resources_, resourceField_, now_, logs);
        float nearest = 1e9f;
        for (const RemotePlayers::Shown& p : remotes_.shown())
            if (p.health > 0) nearest = std::min(nearest, length(Vec3{p.feet.x - player_.state().feet.x, 0,
                                                                       p.feet.z - player_.state().feet.z}));
        logInfo("Liegende Stämme: {}, Position ({:.2f}, {:.2f}, {:.2f}), nächste Figur {}", logs.size(),
                player_.state().feet.x, player_.state().feet.y, player_.state().feet.z,
                nearest < 1e8f ? std::format("{:.2f} m", nearest) : std::string("-"));
        for (const PlayerInfo& p : remotes_.roster())
            if (p.npc)
                for (const RemotePlayers::Shown& shown : remotes_.shown())
                    if (shown.id == p.id)
                        logInfo("NPC {}: Leben {} von {}, {:.0f} m entfernt{}", p.name, shown.health, shown.maxHealth,
                                length(shown.feet - player_.state().feet), npcsPaused_ ? " (angehalten)" : "");
        if (sideView())
            logInfo("Seitenansicht: Figur bei x {:.1f}, Höhe {:.1f}, {}, Fähigkeiten {}, aufgesammelt (Bits) {}",
                    player_.state().feet.x, player_.state().feet.y, player_.state().onGround ? "steht" : "in der Luft",
                    player_.state().powers, defense_.state().pickupsTaken);
        if (defense_.active()) { // Verteidigung: Stand der Partie und wo die Gegner sind
            const DefenseState& d = defense_.state();
            logInfo("Verteidigung: {}, Runde {} von {}, Nexus {} Leben, {} Gegner uebrig, Gold {}, Holz {}, Stein {}, "
                    "Erz {}",
                    defensePhaseName(d.phase), d.round, d.rounds, d.nexusHealth, d.enemiesLeft,
                    countItem(inventory_.view(), kItemGold), countItem(inventory_.view(), kItemWood),
                    countItem(inventory_.view(), kItemStone), countItem(inventory_.view(), kItemIronOre));
            if (const BedView* bed = defense_.bedOf(ownId()))
                logInfo("Bett bei ({:.1f}, {:.1f}), {:.1f} m entfernt, {}", bed->x, bed->z,
                        std::hypot(bed->x - player_.state().feet.x, bed->z - player_.state().feet.z),
                        player_.state().lying ? "liegt darin" : "steht nicht darin");
            for (const DefenseView::Shown& m : defense_.shown())
                logInfo("  {} {}: Leben {} von {} bei ({:.1f}, {:.1f}), {:.1f} m entfernt", monsterDefOf(m.kind).name, m.id,
                        m.health, m.maxHealth, m.feet.x, m.feet.z, length(m.feet - player_.state().feet));
        }
        logInfo("Baeume gefaellt: {}, Holz in der Tasche: {}, gerade fallend: {}", treesFelled_,
                countItem(inventory_.view(), kItemWood), treeFx_.fallingCount());
        // Liegende Stämme (Physik): unteres Ende, wie weit vom Stumpf, Neigung der Längsachse
        std::vector<uint16_t> lying;
        forest_.lyingLogs(now_, lying);
        for (uint16_t tree : lying) {
            LogPose pose;
            const Tree& t = world_->trees()[tree];
            if (!forest_.logPose(tree, pose)) {
                logInfo("  Stamm {}: liegt (noch ohne Lage aus der Physik)", tree);
                continue;
            }
            const Vec3 axis = rotate(pose.turn, {0, 1, 0});
            logInfo("  Stamm {}: unteres Ende bei ({:.2f}, {:.2f}, {:.2f}), {:.1f} m vom Stumpf, Achse {:.0f} Grad "
                    "ueber waagrecht", tree, pose.base.x, pose.base.y, pose.base.z,
                    std::hypot(pose.base.x - t.x, pose.base.z - t.z), std::asin(std::clamp(axis.y, -1.0f, 1.0f)) * 180.0f / kPi);
        }
        // Holzscheite (Physik): wo sie liegen, 8/9 = aus der Krone
        std::vector<Forest::BilletPile> piles;
        forest_.piles(piles);
        for (const Forest::BilletPile& p : piles)
            for (int i = 0; i < kMaxBillets; ++i) {
                if (!(p.mask & (1u << i))) continue;
                LogPose pose;
                const bool known = forest_.billetPose(p.tree, i, pose);
                const float ground = known ? world_->terrain().heightAt(pose.base.x, pose.base.z) : 0.0f;
                logInfo("  Scheit {}/{}: {}", p.tree, i,
                        known ? std::format("bei ({:.2f}, {:.2f}, {:.2f}), {:.2f} m ueber dem Boden", pose.base.x,
                                            pose.base.y, pose.base.z, pose.base.y - ground)
                              : std::string("noch ohne Lage"));
            }
        for (const PlayerInfo& p : remotes_.roster())
            if (p.id != net_.playerId())
                logInfo("  {} ({}) traegt: {}", p.name, raceDef(p.race).name, describe(p.equipment));
    }
    if (mode_ == Mode::Online) {
        if (isHeadless())
            logInfo("Groesste Korrektur der Vorhersage: {:.4f} m, Inventar-Fehlvorhersagen {}, offen {}, Ping {} ms",
                    player_.maxCorrection(), inventory_.mispredictions(), inventory_.pendingActions().size(),
                    net_.pingMs());
        net_.disconnect();
    }
    saveLocal();
    localStore_.reset();
    host_.stop();
    if (const std::string m = window_.monitorName(); !m.empty()) monitor_ = m; // dort beim nächsten Mal öffnen
    saveSettings();
    audio_.shutdown();

    int validationErrors = renderer_.validationErrorCount();
    if (isHeadless()) {
        logInfo("Echte Baeume im letzten Bild: {}", renderer_.treeReport());
        logInfo("GPU je Abschnitt (ms, zweite Hälfte): {}", renderer_.gpuSectionReport());
    }
    renderer_.destroy();
    window_.destroy();

    if (isHeadless())
        logInfo("{} Frames, {} Validation-Fehler, {:.2f} ms pro Frame (zweite Hälfte, längster {:.1f} ms), GPU {:.2f} ms",
                frames, validationErrors, measuredFrames ? measuredTime * 1000.0 / measuredFrames : 0.0,
                longestFrame * 1000.0, gpuFrames ? measuredGpu / gpuFrames : -1.0);
    return validationErrors > 0 ? 2 : 0;
}

// ---------------------------------------------------------------------------
// Sitzungen
// ---------------------------------------------------------------------------
void Game::loadWorld(uint32_t seed, const WorldSettings& settings, bool testLayout) {
    if (world_ && !scene_ && worldSeed_ == seed && worldSettings_ == settings && worldIsTest_ == testLayout) return;
    Clock loadClock;
    if (scene_) renderer_.uploadBuildings({}); // Objekte der zuletzt gespielten Szene
    scene_.reset();
    sceneMatch_ = false;
    sceneStatic_ = {};
    sceneBlocks_.clear();
    scenePickups_.clear();
    pieceBoxes_.clear();
    world_ = std::make_unique<World>(seed, settings, testLayout);
    worldSeed_ = seed;
    worldSettings_ = settings;
    worldIsTest_ = testLayout;
    finishWorldLoad(loadClock, testLayout ? "Testwelt" : "Welt");
}

void Game::loadScene(Scene scene, const WorldSettings& match) {
    Clock loadClock;
    world_ = scene.makeWorld(match); // dieselbe Welt wie auf dem Server (Bäume, Orte)
    worldSeed_ = scene.seed;
    worldSettings_ = world_->settings();
    worldIsTest_ = false;
    sceneMatch_ = match.defense();
    scene_ = std::move(scene);
    sceneBlocks_ = scene_->blocks(world_->terrain());
    scenePickups_ = scene_->pickups(world_->terrain());
    pieceBoxes_ = sceneBlocks_;
    finishWorldLoad(loadClock, sceneMatch_ ? "Karte" : "Szene");
    // Unbewegte Objekte der Szene einmal als festes Mesh (wie die Bauteile der Verteidigung)
    sceneStatic_ = {};
    appendSceneStatic(*scene_, world_->terrain(), renderer_, sceneStatic_, sceneMatch_);
    uploadBuildingMesh();
}

void Game::loadProjectModels(const ContentPack& pack) {
    // Welche Dateien die Vorlagen nennen; ihr Inhalt kommt vom Server und wird zum Laden in einen eigenen Ordner
    // gelegt (der glTF-Leser liest Dateien). Namen sind geprüft (isModelFileName): nur Dateinamen, kein Pfad
    std::vector<std::string> files;
    for (const MonsterDef& def : monsterDefs_)
        if (!def.style.model.empty() && std::find(files.begin(), files.end(), def.style.model) == files.end())
            files.push_back(def.style.model);
    if (files.empty() && projectModelCount_ == 0) return; // nichts zu tun (das Hochladen wartet auf die GPU)
    const std::filesystem::path dir = userDataDir() / "best3dgame" / "cache" / "modelle";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    for (const std::string& name : files)
        for (const ContentPack::File& file : pack.files)
            if (file.name == name) {
                std::ofstream out(dir / std::filesystem::path(std::u8string(name.begin(), name.end())),
                                  std::ios::binary | std::ios::trunc);
                out.write(reinterpret_cast<const char*>(file.bytes.data()), (std::streamsize)file.bytes.size());
            }
    const std::vector<ModelData> models = ::loadProjectModels(dir, files);
    renderer_.uploadModels(models, (size_t)ModelId::Count);
    projectModelCount_ = models.size();
    for (MonsterDef& def : monsterDefs_)
        for (size_t i = 0; i < files.size(); ++i)
            if (def.style.model == files[i] && !models[i].empty() && renderer_.hasModel((ModelId)((size_t)ModelId::Count + i)))
                def.style.modelIndex = (int)((size_t)ModelId::Count + i);
}

// --- Figurenwahl der Seitenansicht ---
Vec3 Game::choiceSpot(int index) const {
    constexpr float kGap = 2.1f; // m zwischen zwei Figuren
    const PlayerState& s = player_.state();
    return {s.feet.x + ((float)index - (float)(kSideFigures - 1) * 0.5f) * kGap, s.feet.y, playRules_.side.laneZ};
}

Camera Game::choiceCamera() const {
    const Vec3 middle = (choiceSpot(0) + choiceSpot(kSideFigures - 1)) * 0.5f;
    Camera c;
    c.position = middle + Vec3{0, 1.9f, 9.5f};
    c.yaw = 0;
    c.pitch = radians(-6.0f);
    c.fovYDegrees = 40.0f;
    return c;
}

void Game::updateCharacterChoice() {
    // --race (Tests) bzw. Testläufe ohne Menü: gleich bestätigen, sonst stünde der Testläufer still. Mit --ui bleibt
    // die Wahl offen (dann wählt das Skript mit key right/enter)
    if (choosing_ && options_.maxFrames > 0 && options_.uiScript.empty()) {
        if (options_.figure >= 0) choice_ = options_.figure;
        else if (options_.race) choice_ = (int)*options_.race;
        choosing_ = false;
        choicePending_ = true;
    }
    if (choosing_) {
        const Input& input = window_.input();
        int step = 0;
        if (input.wasKeyPressed('A') || input.wasKeyPressed(VK_LEFT)) step = -1;
        if (input.wasKeyPressed('D') || input.wasKeyPressed(VK_RIGHT)) step = 1;
        for (int i = 0; i < kSideFigures; ++i)
            if (input.wasKeyPressed('1' + i)) step = i - choice_;
        if (step != 0) {
            choice_ = (choice_ + step + kSideFigures) % kSideFigures;
            choiceSince_ = time_;
        }
        // Enter öffnet den Chat: los geht es mit Springen (Leertaste, W, Pfeil hoch)
        if (input.wasKeyPressed(VK_SPACE) || input.wasKeyPressed('W') || input.wasKeyPressed(VK_UP)) {
            choosing_ = false;
            choicePending_ = true;
        }
    }
    if (choicePending_ && (mode_ != Mode::Online || inventory_.chooseFigure((uint8_t)choice_))) {
        choicePending_ = false;
        player_.setFigure((uint8_t)choice_); // die Vorhersage rechnet gleich mit der neuen Figur (der Server ebenso)
        sideCamValid_ = false;
        logInfo("Figur gewählt: {} ({})", sideCharacter((uint8_t)choice_).name, sideCharacter((uint8_t)choice_).strength);
    }
}

void Game::appendChoiceModels() {
    for (int i = 0; i < kSideFigures; ++i) {
        const bool chosen = i == choice_;
        PlayerAnimation animation;
        animation.time = time_ + (float)i * 0.7f;
        Vec3 feet = choiceSpot(i);
        if (chosen) { // die gewählte hüpft einmal, wenn man zu ihr wechselt, und dreht sich halb zur Seite
            const float t = time_ - choiceSince_;
            if (t < 0.45f) {
                feet.y += 4.0f * t * (0.45f - t) * 2.2f;
                animation.air = 1;
            }
        }
        const float yaw = chosen ? kPi * 0.82f : kPi; // Blick zur Kamera (+z)
        if (i == kFigureSprout) {
            appendSproutFigure(toonObjects_, feet, yaw, animation);
        } else {
            const PlayerPose pose{
                .feet = feet,
                .yaw = yaw,
                .animation = animation,
                .shirtColor = kPlayerColors[ownColorIndex()],
                .look = ownColorIndex(),
                .race = (Race)i,
            };
            appendPlayerModel(dynamicObjects_, pose);
        }
        // Leuchtende Scheibe unter der gewählten Figur (Material "Glühen" von character.frag)
        if (chosen) {
            Vec3 glow = linearColorFromHex(0xE6B414) * 0.7f;
            glow.x += 16.0f;
            const Vec3 base = choiceSpot(i);
            for (int k = 0; k < 3; ++k) { // drei flache, gegeneinander gedrehte Quader: fast rund
                const float a = (float)k * kPi / 3.0f, c = std::cos(a), s = std::sin(a);
                const float half = 0.62f, depth = 0.3f;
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

// Kamera der Seitenansicht: schaut quer auf die Spielebene. Waagrecht folgt sie der Figur mit Vorausblick in
// Laufrichtung (weich, damit Wenden das Bild nicht reißt); senkrecht folgt sie der Plattform, auf der man steht – im
// Sprung bleibt sie ruhig und zieht erst nach, wenn die Figur das Fenster nach oben oder unten verlässt
Camera Game::sideCamera(const Camera& firstPerson, float dt) {
    constexpr float kDistance = 26.0f, kFov = 30.0f; // sichtbar: knapp 14 m hoch, bei 16:9 knapp 25 m breit
    constexpr float kLead = 3.0f;                    // m Vorausblick
    constexpr float kAbove = 4.5f, kBelow = 1.0f;    // m: so weit darf die Figur im Sprung über/unter der Bezugshöhe sein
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
    // An den Enden des Levels bleibt die Kamera stehen (dahinter ist nichts zu sehen): Bildmitte höchstens bis eine
    // halbe Bildbreite vor den äußersten Block
    float x = feet.x + sideLead_;
    if (!sceneBlocks_.empty()) {
        float left = sceneBlocks_.front().minX, right = sceneBlocks_.front().maxX;
        for (const BoxCollider& box : sceneBlocks_) {
            left = std::min(left, box.minX);
            right = std::max(right, box.maxX);
        }
        const float aspect = (float)window_.clientWidth() / (float)std::max(1, window_.clientHeight());
        const float half = kDistance * std::tan(radians(kFov) * 0.5f) * aspect;
        x = right - left > 2.0f * half ? std::clamp(x, left + half, right - half) : (left + right) * 0.5f;
    }
    Camera c;
    c.position = {x, sideCamY_ + 3.5f, playRules_.side.laneZ + kDistance};
    c.yaw = 0;                // Blick nach -z: +x liegt rechts im Bild
    c.pitch = radians(-2.0f);
    c.fovYDegrees = kFov;
    return c;
}

void Game::uploadBuildingMesh() {
    MeshData mesh = scene_ ? sceneStatic_ : MeshData{};
    for (const Piece& p : pieces_) appendPiece(mesh, p, world_->terrain());
    renderer_.uploadBuildings(mesh);
}

void Game::finishWorldLoad(Clock& loadClock, const char* label) {
    const uint32_t seed = worldSeed_;
    wind_.reset(seed);
    TerrainData terrain = world_->buildTerrainData();
    MeshData terrainShadow = world_->buildTerrainShadowMesh();
    TreeData trees = buildTreeData(world_->trees(), seed);
    std::vector<float> heights;
    for (const TreePlacement& t : trees.trees) heights.push_back(trees.models[t.model].height * t.scale);
    ambience_.reset(*world_, heights);
    treeFx_.reset(*world_, std::move(heights));
    combatFx_.reset(*world_);
    // Verteidigung: Sammelstellen (sonst leer) – auf einer Karte dazu bzw. nur die dort gesetzten, wie beim Server
    resources_ = generateResources(*world_, scene_ ? scene_->resources(world_->terrain()) : std::vector<ResourceNode>{});
    resourceField_.reset(resources_.size());
    if (!resources_.empty()) {
        int kinds[4] = {};
        for (const ResourceNode& n : resources_) ++kinds[(int)n.kind];
        logInfo("Sammelstellen: {} (Äste {}, Steine {}, Felsen {}, Erzadern {})", resources_.size(), kinds[0], kinds[1],
                kinds[2], kinds[3]);
    }
    std::vector<WaterSurface> waterSurfaces;
    MeshData water = world_->buildWaterMesh(waterSurfaces);
    // Gewässer mit Lage (für Tests: --cam gezielt dorthin)
    for (const Lake& l : world_->terrain().water().lakes())
        if (!l.source) // Quelltöpfe und Bergseen nennt die Zeile ihres Flusses
            logInfo("See bei ({:.0f}, {:.0f}), Radius {:.0f} m, Spiegel {:.1f} m, Tiefe {:.0f} m", l.x, l.z, l.radius,
                    l.level, l.depth);
    for (const River& r : world_->terrain().water().rivers()) {
        static const char* kSourceNames[] = {"Quelltopf", "Felsquelle", "Bergsee", "Wasserfall"};
        logInfo("Fluss {:.0f} m breit von ({:.0f}, {:.0f}) nach ({:.0f}, {:.0f}), {} Knoten, Quelle: {} bei ({:.0f}, {:.0f}), "
                "Radius {:.0f} m",
                r.nodes.back().width, r.nodes.front().x, r.nodes.front().z, r.nodes.back().x, r.nodes.back().z,
                r.nodes.size(), kSourceNames[(int)r.source], r.sourceX, r.sourceZ, r.sourceRadius);
    }
    if (waterSurfaces.size() > 1) logInfo("Wasser: {} Dreiecke", water.triangleCount());
    renderer_.uploadWorld(terrain, terrainShadow, water, waterSurfaces);
    renderer_.uploadWaterfalls(world_->buildWaterfallMesh());
    renderer_.uploadTrees(trees);
    // Kleinkram aus Seed und Gelände (eigene Karten bekommen keinen: dort steht nur, was gesetzt ist)
    const bool customMap = scene_ && scene_->terrainMode == Scene::TerrainMode::Custom;
    const MeshData props = customMap ? MeshData{} : buildProps(*world_, seed);
    renderer_.uploadProps(props);
    grassField_.reset(*world_, seed);
    buildCamps();
    logInfo("{} (Seed {}): {} Baeume ({} Modelle, {} Dreiecke), Kleinkram {} Dreiecke, Gelaende bis {:.0f} km, "
            "geladen in {:.0f} ms",
            label, seed, world_->trees().size(), trees.models.size(), trees.mesh.triangleCount(),
            props.triangleCount(), Terrain::kHalfSize / 1000.0f, loadClock.tick() * 1000.0f);
}

void Game::startLocal(const std::filesystem::path* worldDir, uint32_t seedIfNew, const WorldSettings& settings) {
    menuMessage_.clear();
    playRules_ = {}; // Spielart kommt erst mit den Inhalten eines Servers
    if (nameInput_.empty()) nameInput_ = systemPlayerName();
    // Gespeicherte Welt öffnen (sperrt sie: solange spielt sie niemand sonst, auch kein Server)
    localStore_.reset();
    uint32_t seed = kLocalSeed;
    WorldSettings worldSettings;
    std::optional<PlayerRecord> record;
    if (worldDir) {
        auto store = std::make_unique<WorldStore>();
        std::string error;
        if (!store->open(*worldDir, seedIfNew, settings, error, newWorldProject_)) {
            menuMessage_ = std::format("Die Welt lässt sich nicht öffnen: {}", error);
            menuMessageIsError_ = true;
            return;
        }
        seed = store->seed();
        worldSettings = store->settings();
        if (worldSettings.defense()) { // Verteidigung gibt es nur auf dem Server: einen im Spiel starten
            store.reset();             // gibt die Welt für ihn frei
            startHosting(*worldDir, seed, worldSettings, true);
            return;
        }
        record = store->loadPlayer(playerKey_);
        localStore_ = std::move(store);
    } else if (auto code = parseWorldCode(options_.worldCode)) { // --welt
        seed = code->seed;
        worldSettings = code->settings;
    }
    std::optional<Scene> scene;
    if (!worldDir && !options_.sceneName.empty()) { // --szene: aus dem Editor
        std::string error;
        scene = loadSceneNamed(options_.sceneName, error);
        if (!scene) {
            menuMessage_ = std::format("Die Szene \"{}\" lässt sich nicht öffnen: {}", options_.sceneName, error);
            menuMessageIsError_ = true;
            logInfo("{}", menuMessage_);
            if (!world_) loadWorld(kLocalSeed, {}, options_.testWorld); // Menü braucht einen Hintergrund
            return;
        }
        worldSettings = scene->terrainMode == Scene::TerrainMode::Seed ? scene->settings : WorldSettings{};
        const float hours = scene->hours;
        loadScene(std::move(*scene), WorldSettings{.weather = worldSettings.weather}); // allein: das Wetter der Szene
        localClock_ = clockAtHours(hours, 0.5f); // Uhrzeit der Szene; --time usw. gelten darüber
        applyClockOptions(localClock_);
    } else {
        loadWorld(seed, worldSettings, options_.testWorld);
    }

    // Startpunkt: --pos, sonst die gespeicherte Position (bei gleicher Fraktion, wie online), sonst das Lager
    // (Szene: ihr Spawnpunkt, sonst die Mitte)
    PlayerState spawn = scene_ ? spawnPlayerState(*world_, 0, 0, 0) : campStart(faction_);
    Vec3 sceneFeet;
    float sceneYaw = 0;
    if (scene_ && sceneSpawn(*scene_, world_->terrain(), sceneFeet, sceneYaw))
        spawn = spawnPlayerState(*world_, sceneFeet.x, sceneFeet.z, sceneYaw);
    if (options_.hasSpawn)
        spawn = spawnPlayerState(*world_, options_.spawnX, options_.spawnZ, radians(options_.yawDegrees),
                                 radians(options_.pitchDegrees));
    else if (record && record->hasPosition && record->faction == faction_) {
        Vec3 p = record->feet;
        world_->resolveCollision(p, 0.5f);
        spawn = spawnPlayerState(*world_, p.x, p.z, record->yaw);
    }
    player_.reset(spawn, false);
    // Die Rasse gehört zum Spielstand (wie online): wer schon in dieser Welt war, bleibt, was er war
    player_.setRace(record ? record->race : race_);
    inventory_.reset(record ? record->inventory : starterInventory(), false);
    localEarlierPlay_ = record ? record->playSeconds : 0.0;
    localFirstSeen_ = record && !record->firstSeen.empty() ? record->firstSeen : localTimestamp();
    applyEquipOption();
    character_.reset();
    remotes_.clear();
    notices_.clear();
    forest_.reset(world_->trees().size());
    if (localStore_) // gefällte Bäume wachsen dort weiter nach, wo sie beim letzten Mal standen
        for (const Forest::FelledTree& f : localStore_->loadForest(world_->trees().size()))
            forest_.restoreFelled(f.tree, f.regrowIn, now_);
    treeFx_.clear();
    forestShown_ = forest_.revision();
    // Uhr: gespeicherte Tageszeit und Wetter der Welt; Testoptionen (--time ...) gelten darüber
    if (localStore_) {
        localClock_ = localStore_->loadClock();
        applyClockOptions(localClock_);
    }
    localClock_.setWorld(worldSettings);
    clock_ = localClock_;
    swing_ = -1;
    mode_ = Mode::Local;
    combatFx_.clear();
    audio_.resetTracking();
    player_.setFlying(options_.fly);
    shake_ = 0;
    ownHealth_ = ownMaxHealth(); // genauer Stand kommt mit dem ersten (lokalen) Snapshot
    hasCombatState_ = false;
    hurtAt_ = hitAt_ = -100;
    lastHealth_.clear();
    startLocalNpc();
    screen_ = Screen::Playing;
    playingSince_ = localSavedAt_ = time_;
    if (localStore_ && !record) saveLocal(); // neue Welt bzw. neu in dieser Welt: gleich anlegen
    if (!options_.showMenu) window_.setMouseCaptured(true); // --menu: Testläufe zeigen das Pausemenü
    if (options_.character) openCharacter();
    const std::string title = localStore_ ? std::format("best3dgame  —  {}", worldDisplayName(localStore_->dir()))
                              : scene_    ? std::format("best3dgame  —  Szene {}", scene_->name)
                                          : std::string("best3dgame  —  Lokales Spiel");
    window_.setTitle(title.c_str());
    if (localStore_)
        logInfo("Einzelspieler-Welt \"{}\" (Seed {}): {}", worldDisplayName(localStore_->dir()), seed,
                record ? std::format("Spielstand geladen, Position ({:.0f}, {:.0f})", spawn.feet.x, spawn.feet.z)
                       : std::string("neu in dieser Welt"));
}

void Game::applyClockOptions(WorldClock& clock) const {
    const GameOptions& o = options_;
    if (o.timeHours >= 0 || o.moonPhase >= 0)
        clock = clockAtHours(o.timeHours >= 0 ? o.timeHours : clock.hours(), o.moonPhase >= 0 ? o.moonPhase : clock.moonPhase,
                             clock);
    if (o.clouds >= -1) clock.clouds = o.clouds < 0 ? -1.0f : std::min(o.clouds, 1.0f);
    if (o.cirrus >= -1) clock.cirrus = o.cirrus < 0 ? -1.0f : std::min(o.cirrus, 1.0f);
    if (o.wind >= -1) clock.wind = o.wind < 0 ? -1.0f : std::min(o.wind, 1.0f);
}

void Game::saveLocal() {
    if (!localStore_ || mode_ != Mode::Local) return;
    const PlayerState& s = player_.state();
    const PlayerRecord record{
        .name = nameInput_,
        .race = player_.race(),
        .faction = faction_,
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
    ok = ok && localStore_->saveForest(forest_.felledTrees(now_), world_->trees().size(), error);
    ok = ok && localStore_->saveClock(localClock_, error);
    if (!ok) logInfo("FEHLER beim Speichern der Welt: {}", error);
    localSavedAt_ = time_;
}

void Game::startOnline(const std::string& address) {
    menuMessage_.clear();
    if (nameInput_.empty()) nameInput_ = systemPlayerName();
    maxFpsInput_ = maxFps_ > 0 ? std::format("{}", maxFps_) : std::string();
    saveSettings();

    if (options_.hasSpawn) net_.requestSpawn(options_.spawnX, options_.spawnZ, radians(options_.yawDegrees));
    if (!net_.connect(address, nameInput_, playerKey_, race_, faction_, now_)) {
        host_.stop();
        menuMessage_ = net_.error();
        menuMessageIsError_ = true;
        return;
    }
    screen_ = Screen::Connecting;
}

void Game::openWorlds(WorldsPurpose purpose) {
    menuMessage_.clear();
    worldsPurpose_ = purpose;
    worlds_ = WorldStore::list(hostedWorldsDir());
    // Zuletzt gespielte zuerst (Zeitstempel sind als Text sortierbar), nie gespielte danach nach Namen
    std::ranges::stable_sort(worlds_, std::ranges::greater{}, &WorldInfo::lastPlayed);
    worldsPage_ = 0;
    screen_ = Screen::Worlds; // Fokus springt auf die erste Zeile: die zuletzt gespielte Welt
}

void Game::openNewWorld() {
    menuMessage_.clear();
    newWorldName_.clear();
    newWorldSeed_.clear();
    newWorldSettings_ = {};
    newWorldSettings_.lakes = 1;  // neue Welten: ein paar Seen und Bäche (der Standard von WorldSettings ist die alte
    newWorldSettings_.rivers = 1; // Welt ohne, für Welten, die vor diesen Einstellungen angelegt wurden)
    // Projekte zur Wahl (Verteidigung): das eingebaute Beispiel und die aus dem Editor
    projectChoices_ = {std::string(kDefaultProject), std::string(kSideProject)}; // die eingebauten Beispiele
    for (const std::string& name : listProjects())
        if (name != kDefaultProject && name != kSideProject) projectChoices_.push_back(name);
    projectMaps_.clear(); // bringt ein Projekt seine Karte mit, zeigt die Seite keine Landschaft zur Wahl
    for (const std::string& name : projectChoices_) {
        std::string note;
        projectMaps_.push_back(Project::forName(name, note).map);
    }
    screen_ = Screen::NewWorld;
}

void Game::playWorld(const WorldInfo& world) {
    if (worldsPurpose_ == WorldsPurpose::Host) startHosting(world.dir, world.seed);
    else startLocal(&world.dir);
}

void Game::createWorld() {
    const std::string name(trimmed(newWorldName_));
    std::string error;
    uint32_t seed = 0;
    const std::filesystem::path dir = hostedWorldsDir() / pathFromUtf8(name);
    if (!checkWorldName(name, error)) {
        menuMessage_ = error;
    } else if (std::error_code ec; std::filesystem::exists(dir, ec)) {
        menuMessage_ = std::format("Die Welt \"{}\" gibt es schon - anderen Namen nehmen oder in der Liste wählen.", name);
    } else if (!parseSeed(newWorldSeed_, seed)) {
        menuMessage_ = "Der Seed muss eine Zahl von 0 bis 4294967295 sein (leer = zufällig).";
    } else {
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

    // Name (≤ 20 B) und Welt (≤ 24 B) passen zusammen in die 64 B für den Servernamen
    ServerConfig config{
        .port = kDefaultPort,
        .maxPlayers = solo ? 1 : 8,
        .name = solo ? std::format("Einzelspiel · {}", worldDisplayName(worldDir))
                     : std::format("Spiel von {} · {}", nameInput_, worldDisplayName(worldDir)),
        .shutdownMessage = "Der Host hat das Spiel beendet.",
        .consoleHelp = false,
        .ki = kiChat_,
    };
    // Gefällte Bäume und die Spielstände der Freunde bleiben in der Welt gespeichert. Ist der Port belegt (z. B. läuft
    // schon ein Server), die nächsten der freigegebenen Ports versuchen
    std::string error;
    bool started = false;
    for (int i = 0; i < 20 && !started; ++i) {
        config.port = (uint16_t)(kDefaultPort + i);
        started = host_.start(worldDir, seedIfNew, settings, config, error, newWorldProject_);
    }
    if (!started) {
        menuMessage_ = std::format("{} nicht möglich: {}", solo ? "Starten" : "Hosten", error);
        menuMessageIsError_ = true;
        return;
    }
    hostSolo_ = solo;
    hostAddresses_ = solo ? LocalAddresses{} : localAddresses();
    logInfo("Welt \"{}\" {} auf Port {} | Heimnetz {} | IPv6 {}", host_.worldName(), solo ? "als Einzelspiel" : "gehostet",
            host_.port(),
            hostAddresses_.ipv4.empty() ? "-" : hostAddresses_.ipv4,
            hostAddresses_.ipv6.empty() ? "-" : hostAddresses_.ipv6);
    startOnline(std::format("127.0.0.1:{}", host_.port()));
}

void Game::leaveSession(std::string message, bool isError) {
    saveLocal(); // Einzelspieler: Spielstand sichern und die Welt freigeben
    localStore_.reset();
    if (mode_ == Mode::Online || screen_ == Screen::Connecting) net_.disconnect();
    host_.stop(); // nach dem Abmelden: speichert und schickt die übrigen Spieler mit einer Meldung weg
    hostSolo_ = false;
    defense_.clear();
    resetChat();
    remotes_.clear();
    notices_.clear();
    character_.reset();
    mode_ = Mode::Local;
    screen_ = Screen::MainMenu;
    window_.setMouseCaptured(false);
    window_.setTitle("best3dgame");
    menuMessage_ = std::move(message);
    menuMessageIsError_ = isError;
}

void Game::notify(std::string text, uint32_t color) {
    notices_.push_back({std::move(text), time_ + 6.0f, color});
    if (notices_.size() > 6) notices_.erase(notices_.begin());
}

void Game::updateNetwork(double now) {
    const auto status = net_.status();
    if (status != NetClient::Status::Connecting && status != NetClient::Status::Connected) return;

    std::vector<ServerMessage> messages;
    net_.update(now, messages);

    for (ServerMessage& message : messages) {
        if (auto* welcome = std::get_if<WelcomeMsg>(&message)) {
            // Inhalte vom Server (net/Content.h): Vorlagen des Projekts und, falls es eine hat, die Karte
            ContentPack pack;
            std::optional<Scene> map;
            std::string problem;
            if (!net_.content().empty() && !unpackContent(net_.content(), pack)) problem = "unbekanntes Format";
            if (problem.empty() && !pack.scene.empty()) {
                map = Scene::parse(pack.scene, pack.heights, problem);
                if (!map && problem.empty()) problem = "die Karte ist unlesbar";
            }
            if (!problem.empty()) {
                logInfo("Inhalte des Servers nicht lesbar: {}", problem);
                leaveSession(std::format("Die Inhalte des Servers lassen sich nicht lesen ({}).", problem), true);
                return;
            }
            monsterDefs_.assign(1, MonsterDef{});
            std::vector<AssetTemplate> templates;
            if (Project::parseTemplates(pack.templates, templates, problem) && !templates.empty())
                monsterDefs_ = Project::monsterDefsOf(templates);
            loadProjectModels(pack);
            playRules_ = parsePlayRules(pack.rules); // Spielart des Projekts (Seitenansicht: Jump-and-Run)
            sideCamValid_ = false;
            // Seitenansicht: erst die Figur wählen (vorgewählt die bisherige)
            choosing_ = playRules_.sideView;
            choice_ = figureOf(welcome->spawn.figure, welcome->race);
            choiceSince_ = time_;
            choicePending_ = false;
            if (map) {
                logInfo("Karte \"{}\" vom Server geladen ({:.1f} KB in {:.1f} s)", map->name,
                        (double)net_.content().size() / 1024.0, net_.contentSeconds());
                loadScene(std::move(*map), welcome->world);
            } else {
                loadWorld(welcome->worldSeed, welcome->world);
            }
            PlayerState spawn = welcome->spawn;
            if (options_.hasSpawn) spawn.pitch = radians(options_.pitchDegrees);
            player_.reset(spawn, true);
            audio_.resetTracking();
            player_.setFlying(options_.fly);
            player_.setRace(welcome->race); // bei bekannten Spielern die aus dem Spielstand
            onlineFaction_ = welcome->faction;
            ownHealth_ = kBaseHealth; // genauer Wert kommt mit dem ersten Snapshot
            combatFx_.clear();
            shake_ = 0;
            hasCombatState_ = false;
            hurtAt_ = hitAt_ = -100;
            lastHealth_.clear();
            inventory_.reset({}, true); // Inhalt kommt gleich vom Server
            equipApplied_ = false;
            forest_.reset(world_->trees().size()); // Zustand kommt gleich vom Server
            treeFx_.clear();
            forestShown_ = forest_.revision();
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
            defense_.clear();
            ready_ = false;
            defenseOptionsSent_ = false;
            pieces_.clear();
            pieceBoxes_ = sceneBlocks_;
            piecesRevision_ = incomingRevision_ = incomingParts_ = 0;
            buildMode_ = false;
            uploadBuildingMesh();
            if (hostSolo_) {
                window_.setTitle(std::format("best3dgame  —  {}", host_.worldName()).c_str());
            } else if (host_.isRunning()) {
                window_.setTitle("best3dgame  —  Host");
                notify("Du hostest dieses Spiel.", UiColor::kOk);
                if (!hostAddresses_.ipv6.empty())
                    notify(std::format("Freunde verbinden sich mit [{}]:{}", hostAddresses_.ipv6, host_.port()));
                else if (!hostAddresses_.ipv4.empty())
                    notify(std::format("Freunde verbinden sich mit {}:{}", hostAddresses_.ipv4, host_.port()));
                notify("Esc zeigt die Adressen.");
            } else {
                window_.setTitle("best3dgame  —  Online");
                notify(std::format("Verbunden mit {}", serverName_), UiColor::kOk);
            }
            const RaceDef& race = raceDef(welcome->race);
            if (welcome->world.defense()) { // Verteidigung: die Meldungen zur Partie kommen mit der ersten DefenseMsg
            } else if (!welcome->returning)
                notify(std::format("Neu in dieser Welt als {} ({}) – der Server speichert deinen Spielstand.", race.name,
                                   race.advantage));
            else if (welcome->race != race_)
                notify(std::format("Willkommen zurück! In dieser Welt bist du ein {} – die Rasse gehört zum Spielstand.",
                                   race.name),
                       UiColor::kAccent);
            else
                notify("Willkommen zurück! Dein Spielstand wurde geladen.");
            if (!welcome->world.defense()) notify(std::format("Du kämpfst für {}.", factionDef(welcome->faction).name));
            logInfo("Verbunden mit \"{}\" ({}), Spieler-ID {}, {} bei ({:.2f}, {:.2f})", serverName_,
                    net_.addressText(), welcome->playerId, welcome->returning ? "Spielstand geladen" : "neu",
                    welcome->spawn.feet.x, welcome->spawn.feet.z);
        } else if (auto* snapshot = std::get_if<SnapshotMsg>(&message)) {
            if (screen_ != Screen::Playing) continue;
            if (now_ >= clockHoldUntil_) clock_ = snapshot->clock; // die Uhr führt der Server
            remotes_.onSnapshot(*snapshot);
            for (const SnapshotPlayer& p : snapshot->players)
                if (p.id == net_.playerId())
                    player_.reconcile(p.state, snapshot->ackSequence, *world_, hasCombatState_ && p.lives != ownLives_);
            onCombatSnapshot(*snapshot); // erst danach: vergleicht mit ownLives_
        } else if (auto* list = std::get_if<PlayerListMsg>(&message)) {
            std::vector<std::string> events;
            npcsPaused_ = list->npcsPaused;
            remotes_.onPlayerList(*list, events);
            for (std::string& e : events) notify(std::move(e));
        } else if (auto* inventory = std::get_if<InventoryMsg>(&message)) {
            if (screen_ != Screen::Playing) continue;
            const bool known = inventory_.hasServerState();
            // Rohstoffe, die der Server gegeben hat (Holz, Stein, Erz, Gold), als Meldung
            static constexpr ItemId kTracked[] = {kItemWood, kItemStone, kItemIronOre, kItemGold};
            int before[std::size(kTracked)];
            for (size_t i = 0; i < std::size(kTracked); ++i) before[i] = countItem(inventory_.view(), kTracked[i]);
            inventory_.onServerInventory(*inventory);
            if (!equipApplied_) applyEquipOption(); // online erst, wenn der Server die Tasche geschickt hat
            for (size_t i = 0; i < std::size(kTracked); ++i) {
                const int after = countItem(inventory_.view(), kTracked[i]);
                if (known && after > before[i])
                    notify(std::format("+{} {} (jetzt {} in der Tasche)", after - before[i], findItem(kTracked[i])->name,
                                       after),
                           UiColor::kOk);
            }
        } else if (auto* forest = std::get_if<ForestMsg>(&message)) {
            if (screen_ == Screen::Playing) onForest(*forest);
        } else if (auto* logs = std::get_if<LogsMsg>(&message)) {
            if (screen_ == Screen::Playing) onLogs(*logs);
        } else if (auto* defense = std::get_if<DefenseMsg>(&message)) {
            if (screen_ != Screen::Playing) continue;
            const uint8_t changes = defense_.state().changes;
            std::vector<std::string> events;
            defense_.onDefense(*defense, events);
            if (sideView()) events.clear(); // die Hinweise gelten der Verteidigung (Bett, Abstimmung, Nexus)
            if (defense->state.changes != changes) ready_ = false; // neue Phase: der Server hat die Stimmen gelöscht
            for (std::string& e : events) notify(std::move(e), UiColor::kAccent);
        } else if (auto* monsters = std::get_if<MonstersMsg>(&message)) {
            if (screen_ == Screen::Playing) defense_.onMonsters(*monsters);
        } else if (auto* chat = std::get_if<ChatMsg>(&message)) {
            if (screen_ == Screen::Playing) onChat(*chat);
        } else if (auto* buildings = std::get_if<BuildingsMsg>(&message)) {
            if (screen_ == Screen::Playing) onBuildings(*buildings);
        } else if (auto* res = std::get_if<ResourcesMsg>(&message)) {
            if (screen_ == Screen::Playing && res->nodeCount == resources_.size())
                resourceField_.apply(res->first, res->end, res->taken, res->damaged, res->revision);
        }
    }

    if (net_.status() == NetClient::Status::Failed) {
        logInfo("Netzwerk: {}", net_.error());
        leaveSession(net_.error(), true);
    }
}

void Game::updatePlaying(float dt, double now) {
    const Input& input = window_.input();
    const bool captured = input.isMouseCaptured();
    const bool chatTookEsc = updateChat(); // Enter: Chat (im Textmodus sieht das Spiel keine anderen Tasten)

    // C öffnet/schließt die Charakteransicht. Esc schließt sie (bzw. legt einen gehaltenen Gegenstand
    // zurück), sonst wechselt Esc zwischen Spiel und Pausemenü. Fokusverlust gibt die Maus ebenfalls frei.
    if (character_.isOpen()) {
        if (input.wasKeyPressed(VK_ESCAPE)) {
            if (character_.isHolding()) character_.cancelHold();
            else closeCharacter();
        } else if (input.wasKeyPressed('C')) {
            closeCharacter();
        }
    } else if (input.wasKeyPressed('C') && sideView()) { // Seitenansicht: C wechselt die Figur (es gibt keine Tasche)
        choosing_ = !choosing_ && !ownDead();
        choice_ = figureOf(player_.state().figure, player_.race());
        choiceSince_ = time_;
    } else if (input.wasKeyPressed('C')) {
        openCharacter();
    } else if (!chatTookEsc && input.wasKeyPressed(VK_ESCAPE)) {
        if (!captured && debugPanel_) toggleDebugPanel(); // Debug-Leiste zu, weiterspielen
        else if (!captured && pauseOptions_) pauseOptions_ = false; // zurück ins Pausemenü
        else window_.setMouseCaptured(!captured);
    }
    // Schnellleiste: Tasten 1..6 (auch bei offener Charakteransicht, nicht im Pausemenü)
    if (captured || character_.isOpen())
        for (int i = 0; i < kHotbarSlots; ++i)
            if (input.wasKeyPressed('1' + i)) useHotbar(i);
    if (input.wasKeyPressed(VK_F1 + 8)) toggleNpcs(); // F9: Debug, wie der Knopf im Pausemenü
    if (input.wasKeyPressed(VK_F1 + 1) && !character_.isOpen()) toggleDebugPanel(); // F2
    if (input.wasKeyPressed(VK_F1 + 2)) toggleCameraInfo(); // F3
    if (input.wasKeyPressed(VK_F1 + 3)) toggleFlying(); // F4
    // --time/--moon online: wie die Schieberegler im Debug-Menü beim Server einstellen (einmal, sobald verbunden)
    if (clockPending_ && mode_ == Mode::Online && inventory_.hasServerState()) {
        clockPending_ = false;
        const WorldClock wanted = clockAtHours(options_.timeHours >= 0 ? options_.timeHours : clock_.hours(),
                                               options_.moonPhase >= 0 ? options_.moonPhase : clock_.moonPhase, clock_);
        if (options_.timeHours >= 0) setClockTime(wanted.time);
        if (options_.moonPhase >= 0) setMoonPhase(wanted.moonPhase);
        if (options_.clouds >= -1) setClouds(options_.clouds);
        if (options_.cirrus >= -1) setCirrus(options_.cirrus);
        if (options_.wind >= -1) setWind(options_.wind);
    }
    if (npcsPending_ >= 0 && inventory_.hasServerState() && hasCombatState_) { // --stop-npcs, --run-npcs
        if (npcsPaused_ != (npcsPending_ == 1)) toggleNpcs();
        npcsPending_ = -1;
    }
    player_.setFrozen(ownDead() || (sideView() && choosing_)); // Figurenwahl: still stehen
    character_.update(dt);
    if (options_.bot) updateBotInventory();
    updateChopping(dt);
    updateBillets();
    if (mode_ == Mode::Local) forest_.update(now); // Nachwachsen
    if (forest_.revision() != forestShown_) {
        treeFx_.sync(forest_);
        forestShown_ = forest_.revision();
    }
    // Gefällte Stämme: lokal rechnet das Spiel die Physik (feste 60-Hz-Schritte wie der Server), online gleiten sie
    // zur Lage, die der Server schickt (LogsMsg)
    if (mode_ == Mode::Local) {
        logPhysicsTime_ = std::min(logPhysicsTime_ + dt, 0.25f);
        if (logPhysicsTime_ >= kTickDt) {
            std::vector<LogCollider> rocks;
            appendRockColliders(resources_, resourceField_, now_, rocks);
            while (logPhysicsTime_ >= kTickDt) {
                logPhysicsTime_ -= kTickDt;
                logPhysics_.step(*world_, forest_, now_, kTickDt, pieceBoxes_, rocks);
            }
            // Von Stämmen umgestoßene Bäume fallen
            std::vector<uint16_t> knocked;
            forest_.takeKnocked(knocked);
            for (uint16_t tree : knocked) {
                float fallYaw = 0, landing = 0;
                double since = 0;
                if (forest_.fallOf(tree, now_, fallYaw, landing, since)) treeFx_.fell(tree, fallYaw, landing, (float)since);
            }
        }
    } else {
        forest_.approachLogPoses(dt);
    }
    treeFx_.update(dt);
    treeFx_.attachTrunks(forest_);
    for (const TreeEffects::SoundEvent& e : treeFx_.takeSoundEvents()) {
        if (e.kind == TreeEffects::SoundEvent::Kind::Creak) audio_.treeCreak(e.position);
        else audio_.treeCrash(e.position, e.height);
    }
    combatFx_.update(dt);
    shake_ = std::max(0.0f, shake_ - dt * 1.8f); // nach gut einer halben Sekunde ist es vorbei
    viewKick_ = std::max(0.0f, viewKick_ - dt * 7.0f); // nach einer Siebtelsekunde

    // --attack: zum nächsten Gegner drehen, damit Kampftests ohne Maus treffen
    if (options_.autoAttack) {
        float best = 1e9f;
        for (const RemotePlayers::Shown& p : remotes_.shown()) {
            const Vec3 d = p.feet - player_.state().feet;
            if (p.health <= 0 || !canDamage(ownFaction(), p.faction) || length(d) >= best) continue;
            best = length(d);
            player_.setYaw(std::atan2(d.x, -d.z));
        }
        for (const DefenseView::Shown& m : defense_.shown()) {
            const Vec3 d = m.feet - player_.state().feet;
            if (!m.alive() || length(d) >= best) continue;
            best = length(d);
            player_.setYaw(std::atan2(d.x, -d.z));
        }
    }

    // Hindernisse: lebende andere Figuren (so, wie man sie sieht) und liegende Stämme
    {
        std::vector<Vec3> others;
        for (const RemotePlayers::Shown& p : remotes_.shown())
            if (p.health > 0) others.push_back(p.feet);
        for (const DefenseView::Shown& m : defense_.shown()) // Waldwesen (wie auf dem Server, siehe obstaclesFor)
            if (m.alive()) others.push_back(m.feet);
        std::vector<LogCollider> logs;
        forest_.logs(*world_, now_, logs);
        appendRockColliders(resources_, resourceField_, now_, logs);
        // Betten wie auf dem Server (bedsChanged): Richtung kommt schon gerundet über das Netz
        std::vector<TurnedBox> beds;
        for (const BedView& bed : defense_.beds()) appendBedColliders(*world_, bed, beds);
        player_.setObstacles(std::move(others), std::move(logs), pieceBoxes_, std::move(beds), forest_.felledFlags());
        player_.setSide(sideView() ? &playRules_.side : nullptr);
        if (sideView()) updateCharacterChoice();
        // Seitenansicht: der Nexus (das Ziel) steht auf den Blöcken an seinem Platz
        if (sideView() && defense_.active())
            defense_.setNexusHeight(standHeight(pieceBoxes_, world_->terrain(), defense_.state().nexusX,
                                                playRules_.side.laneZ,
                                                world_->places().nexus ? world_->places().nexus->y + 1.0f : 1e9f));
        else defense_.setNexusHeight(std::nullopt);
    }

    // Auch pausiert weitersimulieren (ohne Eingaben): online läuft die Welt ja weiter
    int steps = player_.update(input, *world_, dt);
    if (mode_ == Mode::Online && steps > 0) net_.sendInput(player_.pendingCommands(), inventory_.pendingActions(), now);
    if (mode_ == Mode::Local) updateLocalWorld(dt); // NPC und Kampf (online macht das der Server)
    remotes_.update(dt);
    if (defense_.active()) updateDefense(dt);

    // Ton: Schritte (eigene und andere), Hiebe der anderen
    // Schwimmend keine Schritte (onGround bleibt im Wasser wahr: Animation wie beim Gehen)
    PlayerState heard = player_.state();
    if (world_ && isSwimming(heard, *world_, player_.race())) heard.onGround = false;
    audio_.trackOwn(heard, !ownDead(), dt);
    audio_.trackOthers(remotes_.shown(), *world_, dt);
    for (const RemotePlayers::Swing& swing : remotes_.takeSwings())
        if (const RemotePlayers::Shown* p = remotes_.find(swing.id))
            audio_.swing(p->feet + Vec3{0, 1.3f, 0}, false, swing.seconds);

    // Pausemenü beginnt jedes Mal mit "Weiterspielen"
    if (openDebugPanel_ && !window_.input().isMouseCaptured()) { // --page debug
        openDebugPanel_ = false;
        debugPanel_ = true;
    }
    const bool paused = !window_.input().isMouseCaptured() && !character_.isOpen() && !debugPanel_;
    if (paused && !pauseShown_) {
        ui_.focus(0);
        pauseOptions_ = std::exchange(openPauseOptions_, false); // --page pause-optionen
    }
    pauseShown_ = paused;
}

// ---------------------------------------------------------------------------
// Bäumefällen
// ---------------------------------------------------------------------------
void Game::updateChopping(float dt) {
    const Input& input = window_.input();
    // schwebend: nur zuschauen; Seitenansicht: man springt auf Gegner, es gibt keinen Hieb
    const bool inGame = input.isMouseCaptured() && !character_.isOpen() && !flying() && !sideView();
    if (input.wasMouseClicked() && inGame && !buildMode_) chopHeld_ = true; // Klick, der die Maus erst einfängt, zählt nicht
    if (!input.isMouseDown() || !inGame) chopHeld_ = false;

    if (hitStop_ > 0) {
        hitStop_ -= dt; // Hitstop: der Hieb steht kurz still (Ende verschiebt sich mit)
    } else if (swing_ >= 0) {
        // Der Hieb läuft im Tempo der Ausrüstung: Treffer und Ende verschieben sich mit
        const float before = swing_, impact = kChopImpact * swingDuration_ / kChopInterval;
        swing_ += dt;
        if (before < impact && swing_ >= impact) onChopImpact();
        if (swing_ >= swingDuration_) swing_ = -1;
    }
    if (ownDead()) {
        swing_ = -1;
        return;
    }
    const bool hasAxe = canChop(inventory_.view().slots[kSlotTool]);
    const bool wantsSwing = chopHeld_ || (options_.autoChop && hasAxe) ||
                            (options_.autoAttack && (findEnemy() >= 0 || findMonster() >= 0));
    if (swing_ < 0 && wantsSwing) startSwing();
}

int Game::findEnemy() const {
    std::vector<Vec3> positions;
    std::vector<uint8_t> ids;
    for (const RemotePlayers::Shown& p : remotes_.shown()) {
        if (p.health <= 0 || !canDamage(ownFaction(), p.faction)) continue;
        positions.push_back(p.feet);
        ids.push_back(p.id);
    }
    const int i = findAttackTarget(player_.state().feet, player_.camera().yaw, positions);
    return i < 0 ? -1 : ids[(size_t)i];
}

void Game::onBuildings(const BuildingsMsg& msg) {
    if (msg.revision == piecesRevision_) return; // schon übernommen (der Server wiederholt alle 2 s)
    if (msg.revision != incomingRevision_) {     // neuer Stand: Teile sammeln
        incomingRevision_ = msg.revision;
        incomingParts_ = 0;
        piecesIncoming_.clear();
    }
    if (incomingParts_ & (1u << msg.part)) return;
    incomingParts_ |= 1u << msg.part;
    piecesIncoming_.insert(piecesIncoming_.end(), msg.pieces.begin(), msg.pieces.end());
    if (incomingParts_ != (msg.parts >= 32 ? 0xFFFFFFFFu : (1u << msg.parts) - 1u)) return;
    // Nur neu hochladen (wartet auf die GPU), wenn sich Teile oder ihre sichtbare Abnutzung (vier Stufen) geändert
    // haben – im Kampf ändert jeder Hieb die Haltbarkeit
    auto look = [](const Piece& p) {
        const int max = pieceDef(p.kind).maxHealth;
        return std::tuple(p.id, p.kind, p.i, p.j, p.dir, max > 0 ? p.health * 4 / (max + 1) : 0);
    };
    bool changed = pieces_.size() != piecesIncoming_.size();
    for (size_t k = 0; !changed && k < pieces_.size(); ++k) changed = look(pieces_[k]) != look(piecesIncoming_[k]);
    pieces_ = std::move(piecesIncoming_);
    piecesIncoming_.clear();
    piecesRevision_ = msg.revision;
    if (!changed) return;
    pieceBoxes_.clear();
    for (const Piece& p : pieces_) {
        BoxCollider box{};
        if (pieceBox(p, world_->terrain(), box)) pieceBoxes_.push_back(box);
    }
    pieceBoxes_.insert(pieceBoxes_.end(), sceneBlocks_.begin(), sceneBlocks_.end()); // wie auf dem Server
    uploadBuildingMesh();
}

Piece Game::buildCandidate() const {
    return pieceAt((PieceKind)buildKind_, player_.state().feet, player_.camera().yaw, buildRotation_);
}

std::string Game::buildProblem(const Piece& piece) const {
    std::vector<Vec3> people{player_.state().feet};
    for (const RemotePlayers::Shown& p : remotes_.shown())
        if (p.health > 0) people.push_back(p.feet);
    for (const DefenseView::Shown& m : defense_.shown())
        if (m.alive()) people.push_back(m.feet);
    const DefenseState& d = defense_.state();
    std::string problem = placementProblem(*world_, pieces_, piece, d.nexusX, d.nexusZ, people);
    if (problem.empty())
        for (const Ingredient& in : pieceDef(piece.kind).cost)
            if (in.item != 0 && countItem(inventory_.view(), in.item) < in.count)
                return std::format("zu wenig {}", findItem(in.item)->name);
    return problem;
}

// G: Baumodus an/aus; darin Tab: nächstes Teil, R: drehen, Linksklick: bauen, Rechtsklick: abreißen
void Game::updateBuilding() {
    const Input& input = window_.input();
    const bool inGame = input.isMouseCaptured() && !character_.isOpen() && !ownDead() && !sideView();
    const DefensePhase phase = defense_.state().phase;
    if (phase == DefensePhase::Won || phase == DefensePhase::Lost) buildMode_ = false;
    if (inGame && input.wasKeyPressed('G')) {
        buildMode_ = !buildMode_;
        if (buildMode_) notify("Baumodus: Tab wählt das Teil, R dreht, Linksklick baut, Rechtsklick reißt ab, G beendet.");
    }
    if (!buildMode_ || !inGame) return;
    if (input.wasKeyPressed(VK_TAB)) {
        buildKind_ = (buildKind_ + 1) % kPieceKinds;
        buildRotation_ = 0;
    }
    if (input.wasKeyPressed('R')) buildRotation_ = (buildRotation_ + 1) % 4;
    if (input.wasMouseClicked()) {
        const Piece piece = buildCandidate();
        const std::string problem = buildProblem(piece);
        if (!problem.empty()) notify(std::format("Hier geht das nicht: {}.", problem), UiColor::kError);
        else inventory_.build((uint8_t)piece.kind, piece.i, piece.j, piece.dir);
    }
    if (input.wasRightClicked()) {
        const int index = findPiece(pieces_, world_->terrain(), player_.state().feet, player_.camera().yaw);
        if (index < 0) return;
        if (phase == DefensePhase::Attack) notify("Im Angriff wird nicht abgerissen.", UiColor::kError);
        else inventory_.removePiece(pieces_[(size_t)index].id);
    }
}

int Game::findMonster() const {
    std::vector<Vec3> positions;
    std::vector<uint16_t> ids;
    for (const DefenseView::Shown& m : defense_.shown()) {
        if (!m.alive() || attackBlocked(pieceBoxes_, player_.state().feet, m.feet)) continue; // nicht durch Wände
        positions.push_back(m.feet);
        ids.push_back(m.id);
    }
    const int i = findAttackTarget(player_.state().feet, player_.camera().yaw, positions);
    return i < 0 ? -1 : ids[(size_t)i];
}

// Verteidigung: V stimmt "bereit" (bzw. nimmt es zurück), Gegner-Ereignisse werden zu Ton und Effekten
void Game::updateDefense(float dt) {
    defense_.update(dt, remotes_.serverSeconds());
    const DefensePhase phase = defense_.state().phase;
    const bool voting = phase == DefensePhase::Setup || phase == DefensePhase::Prepare;
    if (!defenseOptionsSent_ && inventory_.hasServerState()) { // --ready, --debug-defense (Tests)
        defenseOptionsSent_ = true;
        if (options_.ready && voting) { // Bett gleich hier (ein Stück weiter, falls der Platz nicht passt), dann bereit
            const PlayerState& s = player_.state();
            for (float a = 0; a < 6.3f && !defense_.bedOf(ownId()); a += 0.7f) {
                const float x = s.feet.x + std::sin(a) * kBedDistance, z = s.feet.z - std::cos(a) * kBedDistance;
                if (bedSpotProblem(*world_, x, z, defense_.state().nexusX, defense_.state().nexusZ, defense_.beds(),
                                   ownId()).empty()) {
                    inventory_.placeBed(x, z, a);
                    break;
                }
            }
            if (inventory_.vote(true)) ready_ = true;
        }
        for (int command : options_.debugDefense) inventory_.debugDefense((uint8_t)command);
    }
    const Input& input = window_.input();
    const bool inGame = input.isMouseCaptured() && !character_.isOpen() && !ownDead() && !sideView();
    const bool hasBed = defense_.bedOf(ownId()) != nullptr;
    const bool over = phase == DefensePhase::Won || phase == DefensePhase::Lost;
    updateBuilding();
    if (options_.build >= 0 && options_.build < kPieceKinds && inventory_.hasServerState() && piecesRevision_ > 0 &&
        countItem(inventory_.view(), kItemWood) >= 6) { // --build (Tests): sobald Rohstoffe da sind
        const Piece piece = pieceAt((PieceKind)options_.build, player_.state().feet, player_.camera().yaw, 0);
        const std::string problem = buildProblem(piece);
        if (!problem.empty()) logInfo("Bauen nicht möglich: {}", problem);
        else inventory_.build((uint8_t)piece.kind, piece.i, piece.j, piece.dir);
        options_.build = -1;
    }
    // --gather / --craft (Tests): alles in Reichweite aufheben bzw. ein Rezept herstellen, sobald es geht
    if (options_.gather && time_ - lastAutoGather_ > 0.3f) {
        const Vec3 feet = player_.state().feet;
        for (size_t i = 0; i < resources_.size(); ++i) {
            const ResourceNode& n = resources_[i];
            if (needsPickaxe(n.kind) || !resourceField_.available((int)i, now_)) continue;
            if (std::hypot(n.pos.x - feet.x, n.pos.z - feet.z) > kGatherReach) continue;
            if (inventory_.gather((uint16_t)i, false)) lastAutoGather_ = time_;
            break;
        }
    }
    if (options_.craft >= 0 && (size_t)options_.craft < recipes().size() &&
        canCraft(inventory_.view(), recipes()[(size_t)options_.craft]) && inventory_.craftRecipe((uint8_t)options_.craft))
        options_.craft = -1;
    // E: Holzscheit (updateBillets), sonst Ast oder Stein vor einem aufheben – sonst, am eigenen Bett, sich
    // hineinlegen (der Server prüft genauso)
    if (inGame && !over && !billetTaken_ && input.wasKeyPressed('E')) {
        const int node = findResource(resources_, resourceField_, player_.state().feet, player_.camera().yaw, true, now_);
        if (node >= 0) inventory_.gather((uint16_t)node, false);
        else if (nearOwnBed()) inventory_.lieDown();
    }
    if (options_.rest && nearOwnBed() && inventory_.lieDown()) options_.rest = false; // --rest (Tests)
    if (voting && inGame && input.wasKeyPressed('V')) {
        if (!ready_ && !hasBed) notify("Stell zuerst dein Bett auf (B) – dort beginnst du jede Runde.", UiColor::kError);
        else if (inventory_.vote(!ready_)) {
            ready_ = !ready_;
            notify(ready_ ? "Du bist bereit für die nächste Runde." : "Du bist nicht mehr bereit.", UiColor::kTextDim);
        }
    }
    // B: Bett 2 m vor der Figur aufstellen bzw. dorthin versetzen (der Server prüft den Platz genauso)
    const PlayerState& self = player_.state();
    const float yaw = player_.camera().yaw;
    if (inGame && !over && input.wasKeyPressed('B')) {
        const float x = self.feet.x + std::sin(yaw) * kBedDistance, z = self.feet.z - std::cos(yaw) * kBedDistance;
        const DefenseState& d = defense_.state();
        const std::string problem = bedSpotProblem(*world_, x, z, d.nexusX, d.nexusZ, defense_.beds(), ownId());
        if (!problem.empty()) notify(std::format("Hier kann kein Bett stehen: {}.", problem), UiColor::kError);
        else if (inventory_.placeBed(x, z, yaw)) notify(hasBed ? "Bett versetzt." : "Bett aufgestellt.", UiColor::kOk);
    }
    // N (zweimal): Nexus 3 m vor die Figur versetzen – nur vor der ersten Runde und nur einmal
    if (inGame && defense_.state().nexusMovable && input.wasKeyPressed('N')) {
        const float x = self.feet.x + std::sin(yaw) * 3.0f, z = self.feet.z - std::cos(yaw) * 3.0f;
        const std::string problem = nexusSpotProblem(*world_, x, z, defense_.beds());
        if (!problem.empty()) {
            notify(std::format("Hier kann der Nexus nicht stehen: {}.", problem), UiColor::kError);
        } else if (time_ - nexusConfirmAt_ > 3.0f) {
            nexusConfirmAt_ = time_;
            notify("Nexus hierher versetzen? Das geht nur einmal – zum Bestätigen N noch einmal drücken.",
                   UiColor::kAccent);
        } else if (inventory_.moveNexus(x, z)) {
            nexusConfirmAt_ = -100;
        }
    }
    for (const DefenseView::Event& e : defense_.takeEvents()) {
        const Vec3 at = e.at + Vec3{0, 1.2f, 0};
        switch (e.kind) {
        case DefenseView::Event::Kind::Hurt:
        case DefenseView::Event::Kind::Died: {
            // Eigener Treffer, wenn der Hieb gerade auf dieses Wesen ging (sonst ein Mitspieler)
            const bool mine = swingVictim_ == 1000 + (int)e.id;
            const bool died = e.kind == DefenseView::Event::Kind::Died;
            if (predictedVictim_ == 1000 + (int)e.id && time_ - predictedAt_ < 1.0f) {
                combatFx_.number(e.at, e.damage, died); // Blut, Ton und Aufleuchten kamen schon beim Auftreffen
                predictedVictim_ = -1;
            } else {
                const Vec3 from = player_.state().feet;
                combatFx_.hit(e.at, Vec3{e.at.x - from.x, 0, e.at.z - from.z}, e.damage, died, mine,
                              CombatEffects::Material::Wood);
                audio_.hit(at, false);
            }
            if (e.kind == DefenseView::Event::Kind::Died) audio_.death(e.at, false);
            break;
        }
        case DefenseView::Event::Kind::Swing:
            audio_.swing(at, false, 0.6f, kMonsterStrikeAt - 0.22f); // pfeift beim Zuschlagen, nicht beim Ausholen
            break;
        }
    }
    (void)dt;
}

// Entwickleroption --equip: wie Rechtsklick, also anlegen bzw. ablegen; online als gewöhnliche Aktion an den Server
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
    const int target = quickMoveTarget(inv, slot); // passender Ausrüstungsplatz, liegt dort etwas: tauschen
    if (target < 0) {
        notify(std::format("{} lässt sich nicht anlegen.", item->name), UiColor::kTextDim);
        return;
    }
    if (!inventory_.move(slot, target)) return;
    if (item->kind == ItemKind::Tool) notify(std::format("{} in der Hand", item->name));
}

int Game::humanCount() const {
    return (int)std::ranges::count_if(remotes_.roster(), [](const PlayerInfo& p) { return !p.npc; });
}

int Game::ownMaxHealth() const { return maxHealth(inventory_.view().equipment()); }

bool Game::nearOwnBed() const {
    const BedView* bed = defense_.bedOf(ownId());
    if (!bed || player_.state().lying || ownDead()) return false;
    const Vec3& feet = player_.state().feet;
    return std::hypot(bed->x - feet.x, bed->z - feet.z) <= kBedReach;
}

std::string Game::playerName(uint8_t id) const {
    if (id == kMonsterAttacker) return "einem Gegner"; // welche Art, steht nicht im Netz
    for (const PlayerInfo& p : remotes_.roster())
        if (p.id == id) return p.name;
    return std::format("Spieler {}", id + 1);
}

void Game::onCombatSnapshot(const SnapshotMsg& snapshot) {
    for (const SnapshotPlayer& p : snapshot.players) {
        const auto previous = lastHealth_.find(p.id);
        const bool died = previous != lastHealth_.end() && previous->second > 0 && p.health == 0;
        const int damage = previous != lastHealth_.end() ? previous->second - p.health : 0;
        lastHealth_[p.id] = p.health;
        const bool me = p.id == ownId();

        // Treffer-Feedback (reine Optik, bei allen Clients gleich, weil alle dasselbe Leben sehen)
        if (damage > 0 && !me && predictedVictim_ == (int)p.id && time_ - predictedAt_ < 1.0f) {
            // eigener, schon beim Auftreffen gezeigter Treffer: nur noch die Zahl (und ggf. der Tod)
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
                if (screenShake_) // je mehr Schaden im Verhältnis zum Leben, desto stärker
                    shake_ = std::min(1.0f, shake_ + 0.35f + 1.2f * (float)damage / (float)std::max(1, ownMaxHealth()));
            } else {
                const RemotePlayers::Shown* victim = remotes_.find(p.id);
                const Vec3 at = victim ? victim->feet : p.state.feet; // dort, wo man ihn gerade sieht
                const RemotePlayers::Shown* attacker = remotes_.find(p.attacker);
                const Vec3 from = mine ? player_.state().feet : attacker ? attacker->feet : at;
                combatFx_.hit(at, Vec3{at.x - from.x, 0, at.z - from.z}, damage, p.health == 0, mine);
                remotes_.startHurt(p.id);
                if (mine && screenShake_) shake_ = std::min(1.0f, shake_ + (p.health == 0 ? 0.3f : 0.12f));
            }
        }

        if (died) {
            const std::string killer = p.attacker == kNoAttacker ? std::string("?") : playerName(p.attacker);
            if (p.attacker == kMonsterAttacker) logInfo("Kampf: {} wurde von einem Gegner besiegt", playerName(p.id));
            else logInfo("Kampf: {} hat {} besiegt", killer, playerName(p.id));
            if (me)
                notify(std::format("Du wurdest von {} besiegt.", killer), UiColor::kError);
            else if (p.attacker == ownId())
                notify(std::format("Du hast {} besiegt!", playerName(p.id)), UiColor::kAccent);
            else
                notify(std::format("{} hat {} besiegt.", killer, playerName(p.id)), UiColor::kTextDim);
        }
        if (!me) continue;

        if (hasCombatState_ && p.health < ownHealth_ && p.health > 0) hurtAt_ = time_;
        if (hasCombatState_ && p.health == 0 && ownHealth_ > 0) {
            deadSince_ = time_;
            killedBy_ = p.attacker == kNoAttacker ? std::string() : playerName(p.attacker);
            hurtAt_ = time_;
            swing_ = -1;
        }
        // Wiederbelebt (vorher tot; die Verteidigung setzt Lebende zu Rundenbeginn auch ans Bett – ohne Meldung)
        if (hasCombatState_ && p.lives != ownLives_ && ownHealth_ <= 0)
            notify(worldSettings_.defense()
                       ? std::string(defense_.bedOf(ownId()) ? "Du bist an deinem Bett wieder zu dir gekommen."
                                                             : "Du bist am Nexus wieder zu dir gekommen.")
                       : std::format("Du bist im Lager von {} wieder zu dir gekommen.", factionDef(ownFaction()).name));
        ownHealth_ = p.health;
        ownLives_ = p.lives;
        hasCombatState_ = true;
    }
}

// ---------------------------------------------------------------------------
// Lokales Spiel: NPC und Kampf (dieselben Regeln wie auf dem Server, siehe Server::updateNpc/handleAttack)
// ---------------------------------------------------------------------------
PlayerState Game::campStart(Faction faction) const {
    const Vec3 camp = factionCamp(*world_, faction);
    const float yaw = std::atan2(-camp.x, camp.z); // zur Weltmitte
    const Vec3 p = camp + Vec3{std::sin(yaw), 0, -std::cos(yaw)} * 3.0f; // 3 m vor dem Banner
    return spawnPlayerState(*world_, p.x, p.z, yaw);
}

void Game::toggleDebugPanel() {
    debugPanel_ = !debugPanel_;
    window_.setMouseCaptured(!debugPanel_); // offen: Maus für die Schieberegler frei, das Spiel läuft weiter
    ui_.focus(-1);
}

void Game::toggleCameraInfo() {
    showCamera_ = !showCamera_;
    // mit der Welt, damit sich die Stelle in jeder Welt nachstellen lässt
    const std::string command = (worldIsTest_ ? std::string("--testwelt ")
                                              : "--welt " + worldCode(worldSeed_, worldSettings_) + " ") +
                                cameraCommand();
    if (showCamera_) {
        window_.setClipboardText(command);
        notify("Kamera kopiert: " + command, UiColor::kAccent);
    }
    logInfo("Kamera: {}", command);
}

void Game::setClockTime(float time) {
    clock_.time = std::clamp(time, 0.0f, clock_.cycleSeconds() - 0.01f);
    if (mode_ == Mode::Local) {
        localClock_.time = clock_.time;
        return;
    }
    pendingTime_ = clock_.time;
    clockHoldUntil_ = now_ + 1.0; // bis der Server den neuen Wert schickt, nicht zurückspringen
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

void Game::toggleClockStopped() {
    clock_.stopped = !clock_.stopped;
    if (mode_ == Mode::Local) {
        localClock_.stopped = clock_.stopped;
    } else {
        pendingStop_ = clock_.stopped ? 1 : 0;
        clockHoldUntil_ = now_ + 1.0;
    }
    notify(clock_.stopped ? "Debug: Zeit angehalten" : "Debug: Zeit läuft weiter", UiColor::kAccent);
}

void Game::sendClockDebug() {
    if (mode_ != Mode::Online || now_ - lastClockSend_ < 0.1) return; // beim Ziehen nicht jedes Frame
    if (pendingTime_ >= 0 && inventory_.debugTime((uint16_t)std::lround(pendingTime_ / clock_.cycleSeconds() * 65535.0f))) {
        pendingTime_ = -1;
        lastClockSend_ = now_;
    }
    if (pendingStop_ >= 0 && inventory_.debugClockStop(pendingStop_ == 1)) pendingStop_ = -1;
    if (pendingMoon_ >= 0 && inventory_.debugMoon((uint8_t)std::lround(pendingMoon_ * 255.0f))) {
        pendingMoon_ = -1;
        lastClockSend_ = now_;
    }
    if (pendingClouds_ >= -1 &&
        inventory_.debugClouds(pendingClouds_ < 0 ? 255 : (uint8_t)std::lround(pendingClouds_ * 254.0f))) {
        pendingClouds_ = -2;
        lastClockSend_ = now_;
    }
    if (pendingCirrus_ >= -1 &&
        inventory_.debugCirrus(pendingCirrus_ < 0 ? 255 : (uint8_t)std::lround(pendingCirrus_ * 254.0f))) {
        pendingCirrus_ = -2;
        lastClockSend_ = now_;
    }
    if (pendingWind_ >= -1 && inventory_.debugWind(pendingWind_ < 0 ? 255 : (uint8_t)std::lround(pendingWind_ * 254.0f))) {
        pendingWind_ = -2;
        lastClockSend_ = now_;
    }
}

void Game::startLocalNpc() {
    localSelf_ = LocalFighter{.faction = faction_, .race = race_, .equipment = inventory_.view().equipment()};
    localSelf_.life.health = maxHealth(localSelf_.equipment);
    const Faction enemy = npcFactionAgainst(faction_);
    localNpc_ = LocalFighter{.state = campStart(enemy), .faction = enemy, .race = npcRace(enemy),
                             .equipment = starterInventory().equipment()};
    localNpc_.life.health = maxHealth(localNpc_.equipment);
    localNpc_.brain.lastFeet = localNpc_.state.feet;
    localAccumulator_ = 0;
    localTick_ = 0;
    remotes_.setLocalId(kLocalSelfId);
    sendLocalPlayerList();
}

void Game::sendLocalPlayerList() {
    PlayerListMsg list{.npcsPaused = npcsPaused_};
    list.players.push_back({.id = kLocalSelfId, .color = 0, .race = race_, .faction = faction_, .name = nameInput_,
                            .equipment = inventory_.view().equipment()});
    list.players.push_back({.id = kLocalNpcId, .color = 1, .race = localNpc_.race, .faction = localNpc_.faction,
                            .npc = true, .name = npcName(localNpc_.faction), .equipment = localNpc_.equipment});
    std::vector<std::string> events;
    remotes_.onPlayerList(list, events);
}

void Game::updateLocalWorld(float dt) {
    constexpr float kAutosaveSeconds = 60.0f; // wie der Server
    if (localStore_ && time_ - localSavedAt_ >= kAutosaveSeconds) saveLocal();
    localAccumulator_ = std::min(localAccumulator_ + dt, 8 * kTickDt); // nach Hängern nicht ewig nachholen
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
    LocalFighter& me = localSelf_;
    LocalFighter& npc = localNpc_;
    me.equipment = inventory_.view().equipment();
    for (LocalFighter* f : {&me, &npc})
        f->swingCredit = std::min(f->swingCredit + kTickDt / (swingSeconds(f->equipment) * 0.85f), 2.0f);
    updateLocalLife(me, true);
    updateLocalLife(npc, false);

    // NPC: denken, laufen, zuschlagen
    std::vector<NpcTarget> enemies;
    if (me.life.vulnerable(now_) && canDamage(npc.faction, me.faction))
        enemies.push_back({kLocalSelfId, player_.state().feet});
    NpcAction action =
        thinkNpc(npc.brain, npc.state, factionCamp(*world_, npc.faction), enemies, swingSeconds(npc.equipment),
                 npcsPaused_ || !npc.life.alive());
    if (!npc.life.alive()) action.command.buttons = 0;
    applyKnockback(npc.state.feet, npc.knock, kTickDt);
    std::vector<LogCollider> logs;
    forest_.logs(*world_, now_, logs);
    appendRockColliders(resources_, resourceField_, now_, logs);
    const Vec3 meFeet = player_.state().feet;
    const MoveObstacles obstacles{.players = me.life.alive() ? std::span<const Vec3>(&meFeet, 1) : std::span<const Vec3>(),
                                  .logs = logs,
                                  .felled = forest_.felledFlags()};
    simulatePlayer(npc.state, action.command, *world_, npc.race, obstacles);
    if (action.attackTarget == kLocalSelfId) localHit(npc, kLocalNpcId, me, kLocalSelfId);

    // Wie online mit 30 Hz: Snapshot an Anzeige und Kampfmeldungen
    if (localTick_ % kSnapshotInterval != 0) return;
    SnapshotMsg snapshot{.serverTick = localTick_, .clock = localClock_};
    snapshot.players.push_back({.id = kLocalSelfId, .state = player_.state(), .chops = me.chops,
                                .health = (uint16_t)me.life.health, .lives = me.life.lives,
                                .attacker = me.life.lastAttacker});
    snapshot.players.push_back({.id = kLocalNpcId, .state = npc.state, .chops = npc.chops,
                                .health = (uint16_t)npc.life.health, .lives = npc.life.lives,
                                .attacker = npc.life.lastAttacker});
    remotes_.onSnapshot(snapshot);
    onCombatSnapshot(snapshot);
}

void Game::localHit(LocalFighter& attacker, uint8_t attackerId, LocalFighter& target, uint8_t targetId) {
    if (!attacker.life.alive() || !target.life.alive() || !canDamage(attacker.faction, target.faction)) return;
    const Vec3 from = attackerId == kLocalSelfId ? player_.state().feet : attacker.state.feet;
    const Vec3 to = targetId == kLocalSelfId ? player_.state().feet : target.state.feet;
    // Der Spieler zielt auf die etwas verzögert gezeigte Figur (Interpolation): etwas Spielraum wie online
    if (!inAttackRange(from, to, attackerId == kLocalSelfId ? 0.75f : 0.0f) || attacker.swingCredit < 1.0f) return;
    attacker.swingCredit -= 1.0f;
    ++attacker.chops;
    const int damage = damageAfterArmor(attackDamage(attacker.equipment), equipmentStats(target.equipment).armor);
    if (targetId != kLocalSelfId) target.knock = knockbackFrom(from, to); // nur der NPC (siehe Combat.h)
    applyHit(target.life, damage, attackerId, now_);
}

void Game::updateLocalLife(LocalFighter& f, bool self) {
    const int maximum = maxHealth(f.equipment);
    if (!updateVitality(f.life, maximum, now_, kTickDt)) return;
    if (self) player_.reset(campStart(f.faction), false);
    else {
        f.state = campStart(f.faction);
        f.brain.lastFeet = f.state.feet;
    }
    respawn(f.life, maximum, now_);
}

void Game::toggleNpcs() {
    const bool pause = !npcsPaused_;
    if (mode_ == Mode::Local) {
        npcsPaused_ = pause;
        sendLocalPlayerList();
    } else if (!inventory_.debugNpcs(pause)) { // online gilt der Schalter, sobald der Server ihn bestätigt
        return;
    }
    notify(pause ? "Debug: NPC angehalten" : "Debug: NPC läuft weiter", UiColor::kAccent);
}

void Game::buildCamps() {
    camps_.clear();
    if (scene_) return; // Szenen haben nur, was im Editor gesetzt ist
    for (int i = 0; i < kFactionCount; ++i) {
        const Faction faction = factionFromIndex(i);
        const Vec3 camp = factionCamp(*world_, faction);
        appendCampBanner(camps_, camp, std::atan2(-camp.x, camp.z), factionDef(faction).color);
    }
}

void Game::startSwing() {
    swing_ = 0;
    swingConnected_ = false;
    swingDuration_ = swingSeconds(inventory_.view().equipment());
    swingTarget_ = swingVictim_ = swingLog_ = -1;
    swingResource_ = -1;
    audio_.swing(player_.state().feet, true, swingDuration_);
}

// Im Moment, in dem die Axt im Bild auftrifft: was jetzt in Reichweite vor einem steht, wird getroffen (wer während des
// Ausholens noch einen Schritt herangeht, trifft also). Gegner gehen vor Bäumen; die Aktion geht jetzt an den Server
void Game::chooseSwingTarget() {
    if (const int enemy = findEnemy(); enemy >= 0) {
        if (mode_ == Mode::Local) localHit(localSelf_, kLocalSelfId, localNpc_, (uint8_t)enemy);
        if (mode_ == Mode::Local || inventory_.attack((uint8_t)enemy)) swingVictim_ = enemy;
        return;
    }
    if (const int monster = findMonster(); monster >= 0) { // Verteidigung: Waldwesen
        if (inventory_.hitMonster((uint16_t)monster)) swingVictim_ = 1000 + monster;
        return;
    }
    if (minePower(inventory_.view().slots[kSlotTool]) > 0) { // Spitzhacke: Felsen und Erz
        const int node = findResource(resources_, resourceField_, player_.state().feet, player_.camera().yaw, false, now_);
        if (node >= 0 && inventory_.gather((uint16_t)node, true)) swingResource_ = node;
        return;
    }
    if (!canChop(inventory_.view().slots[kSlotTool])) return; // Streitaxt oder Faust: nur in die Luft
    const PlayerState& s = player_.state();
    swingTarget_ = forest_.findTarget(*world_, s.feet, player_.camera().yaw);
    if (swingTarget_ < 0) { // kein stehender Baum: vielleicht ein liegender Stamm zum Zerhacken
        const int log = forest_.findLog(*world_, s.feet, player_.camera().yaw, now_);
        if (log >= 0 && (mode_ != Mode::Online || inventory_.chop(log))) swingLog_ = log;
        return;
    }
    if (mode_ != Mode::Online) return;
    if (!inventory_.chop(swingTarget_)) {
        swingTarget_ = -1;
        return;
    }
    lastChopTree_ = swingTarget_;
    lastChopAt_ = now_;
}

// Wo man die Axt im Bild auftreffen sieht, in der Entfernung des Ziels (m, waagrecht bis zu seiner Oberfläche): die
// Klinge liegt in der Trefferpose (kViewStruck in PlayerModel.cpp) am Fadenkreuz, im Kamerasystem etwa in Richtung
// (0,02; -0,02; 1 vorwärts). Blitz und Funken dort – sonst sitzen sie neben der Axt
Vec3 Game::axeImpactPoint(float depth) const {
    const Camera c = viewCamera();
    const Vec3 forward = forwardFromYawPitch(c.yaw, c.pitch);
    const Vec3 right{std::cos(c.yaw), 0, std::sin(c.yaw)};
    const Vec3 up = cross(right, forward);
    return c.position + (forward + right * 0.02f - up * 0.02f) * std::clamp(depth, 0.7f, 2.5f);
}

// Die Axt trifft etwas: kurz anhalten und die Kamera rucken lassen – gegen Figuren stärker als gegen Holz und Stein
void Game::connectSwing(float stopSeconds, float kick) {
    swingConnected_ = true;
    hitStop_ = stopSeconds;
    if (screenShake_) viewKick_ = std::max(viewKick_, kick);
}

void Game::onChopImpact() {
    chooseSwingTarget();
    if (swingVictim_ >= 0) {
        // Treffer: Optik jetzt, im Moment des Auftreffens – die Antwort des Servers kommt erst nach Ping und
        // Interpolation und bringt nur noch die Schadenszahl
        hitAt_ = time_; // Trefferzeichen am Fadenkreuz
        connectSwing(0.07f, 1.0f);
        Vec3 at;
        bool known = false;
        if (swingVictim_ >= 1000) {
            if (const DefenseView::Shown* m = defense_.find((uint16_t)(swingVictim_ - 1000))) {
                at = m->feet;
                known = true;
                defense_.predictHit(m->id);
            }
        } else if (const RemotePlayers::Shown* p = remotes_.find((uint8_t)swingVictim_)) {
            at = p->feet;
            known = true;
            remotes_.startHurt(p->id);
        }
        if (known) {
            const Vec3 from = player_.state().feet;
            const Vec3 dir{at.x - from.x, 0, at.z - from.z};
            // Waldwesen sind aus Holz und Moos: Splitter statt Blut. Zahl später (vom Server)
            const auto material = swingVictim_ >= 1000 ? CombatEffects::Material::Wood : CombatEffects::Material::Blood;
            combatFx_.hit(at, dir, 6, false, false, material);
            combatFx_.impact(axeImpactPoint(length(dir) - 0.4f), dir, material, 0); // Blitz und Funken
            audio_.hit(at + Vec3{0, 1.2f, 0}, false);
            predictedVictim_ = swingVictim_;
            predictedAt_ = time_;
        }
    }
    if (swingResource_ >= 0 && (size_t)swingResource_ < resources_.size()) { // Spitzhacke trifft Stein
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
    if (swingLog_ >= 0) { // liegender Stamm: Späne an der getroffenen Stelle, nach kLogChops Hieben zerhackt
        const int tree = std::exchange(swingLog_, -1);
        LogCollider log;
        if (!forest_.logCapsule(*world_, tree, now_, log)) return;
        const Vec3 feet = player_.state().feet;
        const float dx = log.b.x - log.a.x, dz = log.b.z - log.a.z;
        const float k = std::clamp(((feet.x - log.a.x) * dx + (feet.z - log.a.z) * dz) / std::max(dx * dx + dz * dz, 1e-6f),
                                   0.0f, 1.0f);
        const Vec3 at = log.a + (log.b - log.a) * k + Vec3{0, log.radius * 0.8f, 0};
        const float yaw = std::atan2(at.x - feet.x, -(at.z - feet.z));
        connectSwing(0.05f, 0.6f);
        treeFx_.hitLog(at, yaw);
        combatFx_.impact(at, Vec3{std::sin(yaw), 0, -std::cos(yaw)}, CombatEffects::Material::Wood, 5);
        audio_.chopWood(at);
        if (mode_ == Mode::Online || !forest_.chopLog(*world_, tree, now_)) return; // online: der Server
        notify("Stamm zerhackt – E: Holzscheite aufheben", UiColor::kOk);
        return;
    }
    if (swingTarget_ < 0) return; // ins Leere
    const int tree = swingTarget_;
    const Tree& t = world_->trees()[(size_t)tree];
    connectSwing(0.05f, 0.6f);
    const Vec3 feet = player_.state().feet;
    const float yaw = std::atan2(t.x - feet.x, -(t.z - feet.z)); // vom Spieler zum Baum
    treeFx_.hit(tree, yaw);
    {
        const Vec3 dir{std::sin(yaw), 0, -std::cos(yaw)};
        const float depth = std::hypot(t.trunkX - feet.x, t.trunkZ - feet.z) - t.trunkRadius;
        combatFx_.impact(axeImpactPoint(depth), dir, CombatEffects::Material::Wood, 5);
    }
    audio_.chopWood(Vec3{t.x, t.y + 1.2f, t.z});
    if (mode_ == Mode::Online || !forest_.chop(*world_, tree, now_, yaw, player_.race())) return; // online: der Server

    float fallYaw = 0, landing = 0;
    double since = 0;
    if (forest_.fallOf(tree, now_, fallYaw, landing, since)) treeFx_.fell(tree, fallYaw, landing, (float)since);
    ++treesFelled_;
    const int wood = woodFromTree(t, player_.race());
    woodNotice(t, inventory_.grant(kItemWood, wood), wood);
}

// E: Holzscheit vor einem aufheben (beide Spielarten); --gather hebt alle in Reichweite auf
void Game::updateBillets() {
    billetTaken_ = false;
    const Input& input = window_.input();
    const bool key = input.isMouseCaptured() && !character_.isOpen() && !chatOpen_ && input.wasKeyPressed('E');
    const bool test = options_.gather && time_ - lastAutoGather_ > 0.3f;
    if (!key && !test) return;
    int index = 0;
    const int tree = forest_.findBillet(*world_, player_.state().feet, player_.camera().yaw, index);
    if (tree < 0 || now_ - forest_.billetsSince(tree) < kBilletFlight || inventory_.pendingBillet(tree, index)) return;
    if (mode_ == Mode::Online) {
        if (!inventory_.pickBillet(tree, index)) return;
    } else {
        inventory_.grant(kItemWood, kWoodPerBillet);
    }
    forest_.takeBillet(tree, index); // sofort weg (online bestätigt der Server)
    billetTaken_ = true;
    lastAutoGather_ = time_;
    audio_.chopWood(forest_.billetSpotOf(*world_, tree, index).pos, 0.0f);
}

void Game::woodNotice(const Tree& tree, int added, int wood) {
    if (added < wood)
        notify(added > 0 ? std::format("{} gefällt – die Tasche ist voll, {} Holz bleiben liegen.", treeSpeciesName(tree), wood - added)
                         : std::format("{} gefällt – die Tasche ist voll, das Holz bleibt liegen.", treeSpeciesName(tree)),
               UiColor::kError);
    else
        notify(std::format("{} gefällt: +{} Holz (jetzt {} in der Tasche)", treeSpeciesName(tree), added,
                           countItem(inventory_.view(), kItemWood)),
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
        forest_.setLogPoseTarget(*world_, s.tree, pose, now_);
    }
    for (const BilletState& s : msg.billets) {
        if (s.tree >= trees.size()) continue;
        const Tree& t = trees[s.tree];
        const LogPose pose{Vec3{t.x, t.y, t.z} + Vec3{s.base[0] * 0.01f, s.base[1] * 0.01f, s.base[2] * 0.01f},
                           normalize(Quat{s.turn[0] / 32767.0f, s.turn[1] / 32767.0f, s.turn[2] / 32767.0f,
                                          s.turn[3] / 32767.0f})};
        forest_.setBilletPoseTarget(s.tree, s.index, pose);
    }
}

void Game::onForest(const ForestMsg& msg) {
    if (msg.treeCount != forest_.size()) return; // andere Welt (sollte nicht vorkommen)
    // Neu gefällte Bäume (die hier noch stehen) merken, dann den Serverstand übernehmen – erst danach sind
    // Fallrichtung, Landewinkel und Alter bekannt (auch für Stämme, die schon vor dem Beitritt fielen)
    std::vector<uint16_t> newFalls;
    for (const Forest::Fall& f : msg.falls)
        if (forest_.standing(f.tree)) newFalls.push_back(f.tree);
    // Ton: Hiebe der anderen (mehr Hiebpunkte oder neu gefällt). Die Nachricht kommt etwa beim Ausholen –
    // der Klang folgt, wenn die Axt in ihrer Animation trifft. Eigene Hiebe klingen schon in onChopImpact.
    auto ownChop = [&](int tree) { return tree == lastChopTree_ && now_ - lastChopAt_ < 1.5; };
    auto chopSound = [&](int tree) {
        const Tree& t = world_->trees()[(size_t)tree];
        audio_.chopWood(Vec3{t.x, t.y + 1.2f, t.z}, kChopImpact);
    };
    for (const Forest::Damage& d : msg.damaged)
        if (d.damage > forest_.damage(d.tree) && !ownChop(d.tree)) chopSound(d.tree);
    for (uint16_t tree : newFalls)
        if (!ownChop(tree)) chopSound(tree);
    forest_.applyRemote(*world_, now_, msg.first, msg.end, msg.felled, msg.damaged, msg.falls, msg.billets);

    for (uint16_t tree : newFalls) {
        float fallYaw = 0, landing = 0;
        double since = 0;
        if (!forest_.fallOf(tree, now_, fallYaw, landing, since)) continue;
        // Den eigenen Baum erst fallen lassen, wenn die Axt trifft
        float elapsed = (float)since;
        const float impact = kChopImpact * swingDuration_ / kChopInterval;
        if (tree == swingTarget_ && swing_ >= 0 && swing_ < impact) elapsed = std::min(elapsed, swing_ - impact);
        treeFx_.fell(tree, fallYaw, landing, elapsed);
        if (tree == lastChopTree_ && now_ - lastChopAt_ < 3.0) { // den haben wir gefällt
            ++treesFelled_;
            const Tree& t = world_->trees()[tree];
            Inventory test = inventory_.view();
            const int wood = woodFromTree(t, player_.race()), fits = addItem(test, kItemWood, wood);
            if (fits < wood) woodNotice(t, fits, wood); // sonst meldet das Inventar "+N Holz"
        }
    }
}

void Game::openCharacter() {
    character_.open();
    window_.setMouseCaptured(false);
}

void Game::closeCharacter() {
    character_.close();
    window_.setMouseCaptured(true);
}

// --bot: regelmäßig etwas an- oder ablegen (testet Vorhersage und Aussehen bei den anderen)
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
// Einstellungen (letzter Server, Name, Spielerschlüssel, Kantenglättung)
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
        else if (line.starts_with("shading=")) {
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
        else if (line.starts_with("race=")) race_ = raceFromKey(line.substr(5)).value_or(Race::Human);
        else if (line.starts_with("faction=")) faction_ = factionFromKey(line.substr(8)).value_or(Faction::Grove);
        else if (line.starts_with("shake=")) screenShake_ = line.substr(6) != "0";
        else if (line.starts_with("minimapturn=")) minimapTurns_ = line.substr(12) != "0";
        else if (line.starts_with("kichat=")) kiChat_ = line.substr(7) != "0";
        else if (line.starts_with("volume=")) volume_ = std::clamp(atoi(line.c_str() + 7), 0, 100);
        else if (line.starts_with("monitor=")) monitor_ = line.substr(8);
        else if (line.starts_with("display=")) displayMode_ = (DisplayMode)std::clamp(atoi(line.c_str() + 8), 0, 2);
        else if (line.starts_with("vsync=")) vsync_ = line.substr(6) != "0";
        else if (line.starts_with("maxfps=")) maxFps_ = std::clamp(atoi(line.c_str() + 7), 0, 1000);
        else if (line.starts_with("bgfps=")) backgroundFps_ = std::clamp(atoi(line.c_str() + 6), 0, 1000);
        else if (line.starts_with("uiscale="))
            uiScalePercent_ = std::clamp(atoi(line.c_str() + 8), kMinUiScale, kMaxUiScale);
    }
    if (nameInput_.empty()) nameInput_ = systemPlayerName();
    // Einmal erzeugt, bleibt der Schlüssel: Server erkennen den Spieler daran wieder, auch nach Namensänderung
    if (!isPlayerKey(playerKey_)) {
        playerKey_ = newPlayerKey();
        saveSettings();
    }
}

void Game::saveSettings() const {
    if (options_.maxFrames > 0) return; // Testläufe sollen nichts verstellen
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
        << "\nrace=" << raceDef(race_).key
        << "\nfaction=" << factionDef(faction_).key << "\nshake=" << (screenShake_ ? 1 : 0) << "\nminimapturn=" << (minimapTurns_ ? 1 : 0) << "\nkichat=" << (kiChat_ ? 1 : 0)
        << "\nvolume=" << volume_ << "\ndisplay=" << (int)displayMode_ << "\nvsync=" << (vsync_ ? 1 : 0)
        << "\nmaxfps=" << maxFps_ << "\nbgfps=" << backgroundFps_ << "\nuiscale=" << uiScalePercent_
        << "\nmonitor=" << monitor_ << "\n";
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
    }
    return {};
}

void Game::chooseRace(Race race) {
    race_ = race;
    saveSettings();
}

void Game::toggleScreenShake() {
    screenShake_ = !screenShake_;
    if (!screenShake_) shake_ = 0;
    saveSettings();
}

std::string Game::cameraCommand() const {
    const Camera c = viewCamera();
    return std::format("--cam {:.2f} {:.2f} {:.2f} {:.1f} {:.1f}", c.position.x, c.position.y, c.position.z,
                       c.yaw * 180.0f / kPi, c.pitch * 180.0f / kPi);
}

void Game::toggleFlying() {
    player_.setFlying(!player_.flying());
    notify(flying() ? "Schweben an: WASD, Leertaste hoch, Q runter, Shift schneller (F4 aus)" : "Schweben aus",
           UiColor::kAccent);
}

void Game::cycleVolume(int step) {
    volume_ = std::clamp((volume_ / 10 + step) * 10, 0, 100); // Zehnerschritte, an den Enden stehen bleiben
    audio_.setVolume((float)volume_ / 100.0f);
    saveSettings();
}

void Game::applyShake(Camera& camera) const {
    // Kameraruck nach einem eigenen Treffer: kurz nach links unten, mit dem Schwung der Axt (Bogenmaß)
    const float kick = viewKick_ * viewKick_;
    camera.pitch -= kick * 0.035f;
    camera.yaw -= kick * 0.018f;
    if (shake_ <= 0) return;
    // Stärke wächst mit dem Quadrat: kleine Werte kaum spürbar, große deutlich. Mehrere unrunde Frequenzen
    // statt Zufall, damit es ruhig zittert statt zu springen.
    const float a = shake_ * shake_, t = time_;
    camera.yaw += a * 0.022f * (std::sin(t * 31.0f) + 0.5f * std::sin(t * 53.7f + 1.3f)); // Bogenmaß
    camera.pitch += a * 0.018f * (std::sin(t * 37.3f + 2.1f) + 0.5f * std::sin(t * 61.1f));
    camera.position = camera.position + Vec3{std::sin(t * 43.0f + 0.7f), std::sin(t * 47.0f), 0} * (a * 0.03f); // m
}

void Game::chooseFaction(Faction faction) {
    faction_ = faction;
    saveSettings();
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
    simpleShading_ = step < 0; // zwei Stufen: links einfach, rechts voll (an den Enden stehen bleiben)
    renderer_.setSimpleShading(simpleShading_);
    saveSettings();
}

void Game::chooseIntegratedGpuPreset() {
    // Gemessen auf einer Radeon 890M (1280 x 720, Tal mittags): Raytracing-Schatten kosten dort ~80 ms je Frame,
    // Shadow Maps ~11 ms (auf "niedrig" ~5 ms), Spiegelung "hoch" ~8 ms, 4x MSAA ~6 ms. Was auf der Kommandozeile
    // steht, bleibt.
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
    if (options_.renderScale < 0) { // automatisch: auch im Vollbild auf großen Laptop-Displays gleich schnell
        renderScale_ = Renderer::kAutoRenderScale;
        renderer_.setRenderScale(renderScale_);
    }
    logInfo("Integrierte GPU, erster Start: sparsame Grafikstufen gewählt (Optionen > Grafik)");
    saveSettings();
}

void Game::chooseMobileGpuPreset() {
    // Gemessen auf einer Adreno 750 (3120 x 1440): Umgebungsverdeckung ~5 ms, Lichtstrahlen ~2,5 ms je Frame – auf
    // Handy-GPUs kostet jeder bildfüllende Durchgang das Laden und Speichern des ganzen Bildes. Was auf der
    // Kommandozeile steht, bleibt.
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
    logInfo("Handy-GPU: schlanke Grafikstufen gewählt (ohne Umgebungsverdeckung und Lichtstrahlen; Optionen > Grafik)");
    saveSettings();
}

void Game::cycleDisplayMode(int step) {
    displayMode_ = stepIn(displayMode_, kDisplaySteps, step);
    window_.setDisplayMode(displayMode_);
    saveSettings();
}

std::string Game::displayModeValue() const {
    switch (displayMode_) {
    case DisplayMode::Borderless: return "randloses Vollbild";
    case DisplayMode::Fullscreen: return "Vollbild";
    default: return "Fenster";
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
    uiNextStepFrame_ = frame + 6; // das Menü braucht ein, zwei Frames, bis es den Klick zeigt
    const size_t space = step.find(' ');
    const std::string verb = step.substr(0, space), arg = space == std::string::npos ? "" : step.substr(space + 1);
    logInfo("UI-Skript: {}", step);

    // Widget nach Beschriftung im zuletzt gezeichneten Frame: genau, sonst der erste, der so beginnt
    auto find = [&]() -> const Ui::WidgetInfo* {
        const auto& all = ui_.lastWidgets();
        for (const auto& w : all) if (w.label == arg) return &w;
        for (const auto& w : all) if (w.label.starts_with(arg)) return &w;
        std::string labels;
        for (const auto& w : all) labels += (labels.empty() ? "" : ", ") + w.label;
        logInfo("UI-Skript: \"{}\" nicht gefunden – da sind: {}", arg, labels);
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
    if (verb == "click" || verb == "next" || verb == "prev") {
        if (const Ui::WidgetInfo* w = find()) {
            const float y = w->y + w->h * 0.5f;
            if (verb == "click") click(w->x + w->w * 0.5f, y);
            else if (verb == "next") click(w->x + w->w - w->h * 0.45f, y); // Mitte des ">"-Knopfs
            else if (w->backX >= 0) click(w->backX, y);
            else logInfo("UI-Skript: \"{}\" hat keinen Pfeil zurück", arg);
        }
    } else if (verb == "type") {
        for (size_t pos = 0; pos < arg.size();) input.onChar(nextCodepoint(arg, pos));
    } else if (verb == "clear") { // Strg+Rücktaste leert das Textfeld mit dem Fokus
        input.onKey(VK_CONTROL, true);
        tap(VK_BACK);
        uiReleaseCtrl_ = true;
    } else if (verb == "key") {
        static constexpr std::pair<const char*, int> kKeys[] = {{"left", VK_LEFT},   {"right", VK_RIGHT}, {"up", VK_UP},
                                                                {"down", VK_DOWN},   {"enter", VK_RETURN},
                                                                {"esc", VK_ESCAPE},  {"tab", VK_TAB}};
        bool known = false;
        for (const auto& [name, key] : kKeys)
            if (arg == name) tap(key), known = true;
        if (!known) logInfo("UI-Skript: unbekannte Taste \"{}\"", arg);
    } else if (verb == "wait") {
        uiNextStepFrame_ = frame + std::max(1, std::atoi(arg.c_str()));
    } else {
        logInfo("UI-Skript: unbekannter Schritt \"{}\"", step);
    }
}

void Game::logUiWidgets() const {
    for (const Ui::WidgetInfo& w : ui_.lastWidgets())
        if (!w.label.empty()) logInfo("UI: {}{}{}", w.label, w.value.empty() ? "" : " = ", w.value);
}

void Game::limitFrameRate(std::chrono::steady_clock::time_point frameStart) {
    using Clock = std::chrono::steady_clock;
    limiterWait_ = 0;
    if (options_.maxFrames > 0) return; // Testläufe messen ungebremst
    // Im Hintergrund (ohne Fokus) eigene Grenze: spart Strom und Wärme, solange niemand hinschaut
    const int fps = !window_.hasFocus() && backgroundFps_ > 0 ? backgroundFps_ : maxFps_;
    if (fps <= 0) return;
    const Clock::time_point deadline = frameStart + std::chrono::nanoseconds(1'000'000'000LL / fps);
    const Clock::time_point start = Clock::now();
    // Grob schlafen (Schlafen ist auf manchen Systemen nur auf ~1 ms genau), den Rest kurz aktiv warten
    while (deadline - Clock::now() > std::chrono::milliseconds(2)) sleepMilliseconds(1);
    while (Clock::now() < deadline) std::this_thread::yield();
    limiterWait_ = std::chrono::duration<float>(Clock::now() - start).count();
}

std::string Game::lightShaftsValue() const {
    switch (shafts_) {
    case LightShafts::Off: return "aus";
    case LightShafts::High: return "hoch";
    default: return "einfach";
    }
}

std::string Game::cloudQualityValue() const {
    switch (cloudQuality_) {
    case CloudQuality::Low: return "niedrig";
    case CloudQuality::High: return "hoch";
    default: return "mittel";
    }
}

std::string Game::reflectionsValue() const {
    switch (reflections_) {
    case Reflections::Off: return "aus";
    case Reflections::Simple: return "einfach";
    default: return "hoch";
    }
}

std::vector<int> Game::shadowSteps() const {
    std::vector<int> levels{kShadowsOff, kShadowMapsLow, kShadowMaps};
    if (renderer_.rayShadowsAvailable()) levels.push_back(kShadowsRay);
    return levels;
}

int Game::shadowLevel() const {
    switch (renderer_.shadowMode()) { // was tatsächlich gilt (ohne Raytracing-GPU werden es Shadow Maps)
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
    case kShadowsRay: return "Raytracing";
    case kShadowMaps: return "Shadow Maps";
    case kShadowMapsLow: return "Shadow Maps niedrig";
    default: return "aus";
    }
}

std::string Game::msaaValue() const {
    const int n = renderer_.msaaSamples();
    return n > 1 ? std::format("{}x MSAA", n) : std::string("aus");
}
