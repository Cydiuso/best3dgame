#include "game/Game.h"

#include <windows.h>

#include <algorithm>
#include <filesystem>
#include <format>
#include <fstream>
#include <string>

#include "core/Log.h"
#include "platform/Clock.h"

namespace {
constexpr float    kMaxFrameTime = 0.1f; // größere Sprünge (Debugger, Fenster ziehen) abschneiden
constexpr uint32_t kLocalSeed = 1337;    // Welt im lokalen Spiel (und Standard des Servers)

// Sommertag
Environment summerDay() {
    return {
        .horizonColor = linearColorFromHex(0xBCD7EE),
        .zenithColor = linearColorFromHex(0x3F7FD6),
        .sunDirection = normalize(Vec3{0.35f, 0.45f, -0.82f}),
    };
}

std::filesystem::path settingsPath() {
    wchar_t buffer[MAX_PATH] = {};
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", buffer, MAX_PATH);
    std::filesystem::path dir = (n > 0 && n < MAX_PATH) ? std::filesystem::path(buffer) : std::filesystem::path(".");
    return dir / "best3dgame" / "settings.txt";
}

std::string windowsUserName() {
    wchar_t name[256] = {};
    DWORD size = 256;
    if (!GetUserNameW(name, &size)) return "Spieler";
    char utf8[512] = {};
    WideCharToMultiByte(CP_UTF8, 0, name, -1, utf8, sizeof utf8, nullptr, nullptr);
    std::string result = sanitizeName(utf8);
    return result.empty() ? "Spieler" : result;
}
} // namespace

int Game::run(const GameOptions& options) {
    options_ = options;
    loadSettings();
    if (!options.playerName.empty()) nameInput_ = sanitizeName(options.playerName);
    if (!options.connectAddress.empty()) addressInput_ = options.connectAddress;

    player_.setBot(options.bot);
    window_.create(L"best3dgame", 1280, 720);
    renderer_.init(window_);
    loadWorld(kLocalSeed); // Hintergrund fürs Menü und lokales Spiel

    const Environment environment = summerDay();
    Clock clock;
    int frames = 0;

    // Startbildschirm: Testläufe ohne --menu spielen direkt lokal (wie früher)
    if (!options.connectAddress.empty()) startOnline();
    else if (options.maxFrames > 0 && !options.showMenu) startLocal();

    while (window_.processMessages()) {
        const bool minimized = window_.isMinimized();
        if (minimized && net_.status() == NetClient::Status::Idle) {
            window_.waitForMessages(); // nichts zu tun
            clock.tick();
            continue;
        }
        if (minimized) Sleep(5); // online weiterlaufen, damit die Verbindung bestehen bleibt, aber nicht zeichnen
        if (window_.consumeResized()) renderer_.onWindowResized();

        float frameTime = clock.tick();
        now_ += frameTime;
        const float dt = std::min(frameTime, kMaxFrameTime);
        time_ += dt;
        fps_.addFrame(frameTime);

        overlay_.clear();
        dynamicObjects_.clear();
        if (uiScreen_ != screen_) {
            ui_.focus(0);
            uiScreen_ = screen_;
        }

        updateNetwork(now_);

        Camera camera = menuCamera();
        switch (screen_) {
        case Screen::MainMenu:
            drawMainMenu();
            break;
        case Screen::Connecting:
            drawConnecting();
            break;
        case Screen::Playing:
            updatePlaying(dt, now_);
            camera = player_.camera();
            remotes_.appendMeshes(dynamicObjects_);
            drawHud(camera);
            if (!window_.input().isMouseCaptured()) drawPauseMenu(); // kann die Sitzung beenden
            break;
        }

        if (minimized) continue;
        if (!options.screenshotPath.empty() && frames + 1 == options.maxFrames)
            renderer_.requestScreenshot(options.screenshotPath);
        renderer_.drawFrame({
            .camera = camera,
            .environment = environment,
            .time = time_,
            .dynamicObjects = &dynamicObjects_,
            .overlay = &overlay_,
        });

        if (options.maxFrames > 0 && ++frames >= options.maxFrames) break;
    }

    if (mode_ == Mode::Online) {
        if (isHeadless()) logInfo("Groesste Korrektur der Vorhersage: {:.4f} m, Ping {} ms", player_.maxCorrection(), net_.pingMs());
        net_.disconnect();
    }
    saveSettings();

    int validationErrors = renderer_.validationErrorCount();
    renderer_.destroy();
    window_.destroy();

    if (isHeadless()) logInfo("{} Frames, {} Validation-Fehler", frames, validationErrors);
    return validationErrors > 0 ? 2 : 0;
}

// ---------------------------------------------------------------------------
// Sitzungen
// ---------------------------------------------------------------------------
void Game::loadWorld(uint32_t seed) {
    if (world_ && worldSeed_ == seed) return;
    Clock loadClock;
    world_ = std::make_unique<World>(seed);
    worldSeed_ = seed;
    MeshData terrain = world_->buildTerrainMesh();
    MeshData trees = world_->buildTreeMesh();
    MeshData water = world_->buildWaterMesh();
    GrassData grass = world_->buildGrass();
    renderer_.uploadWorld(terrain, trees, water);
    renderer_.uploadGrass(grass);
    logInfo("Welt (Seed {}): {} Baeume, {} Grasbueschel, {} Dreiecke Gelaende, {} Dreiecke Baeume, geladen in {:.0f} ms",
            seed, world_->trees().size(), grass.instances.size(), terrain.triangleCount(), trees.triangleCount(),
            loadClock.tick() * 1000.0f);
}

void Game::startLocal() {
    loadWorld(kLocalSeed);
    player_.reset(spawnPlayerState(*world_, options_.spawnX, options_.spawnZ, radians(options_.yawDegrees),
                                   radians(options_.pitchDegrees)),
                  false);
    remotes_.clear();
    notices_.clear();
    mode_ = Mode::Local;
    screen_ = Screen::Playing;
    playingSince_ = time_;
    if (!options_.showMenu) window_.setMouseCaptured(true); // --menu: Testläufe zeigen das Pausemenü
    window_.setTitle(L"best3dgame  —  Lokales Spiel");
}

void Game::startOnline() {
    menuMessage_.clear();
    if (nameInput_.empty()) nameInput_ = windowsUserName();
    saveSettings();

    if (options_.hasSpawn) net_.requestSpawn(options_.spawnX, options_.spawnZ, radians(options_.yawDegrees));
    if (!net_.connect(addressInput_, nameInput_, now_)) {
        menuMessage_ = net_.error();
        menuMessageIsError_ = true;
        return;
    }
    screen_ = Screen::Connecting;
}

void Game::leaveSession(std::string message, bool isError) {
    if (mode_ == Mode::Online || screen_ == Screen::Connecting) net_.disconnect();
    remotes_.clear();
    notices_.clear();
    mode_ = Mode::Local;
    screen_ = Screen::MainMenu;
    window_.setMouseCaptured(false);
    window_.setTitle(L"best3dgame");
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
            loadWorld(welcome->worldSeed);
            PlayerState spawn = welcome->spawn;
            if (options_.hasSpawn) spawn.pitch = radians(options_.pitchDegrees);
            player_.reset(spawn, true);
            remotes_.clear();
            remotes_.setLocalId(welcome->playerId);
            notices_.clear();
            serverName_ = welcome->serverName;
            mode_ = Mode::Online;
            screen_ = Screen::Playing;
            playingSince_ = time_;
            if (!options_.showMenu) window_.setMouseCaptured(true);
            window_.setTitle(L"best3dgame  —  Online");
            notify(std::format("Verbunden mit {}", serverName_), UiColor::kOk);
            logInfo("Verbunden mit \"{}\" ({}), Spieler-ID {}", serverName_, net_.addressText(), welcome->playerId);
        } else if (auto* snapshot = std::get_if<SnapshotMsg>(&message)) {
            if (screen_ != Screen::Playing) continue;
            remotes_.onSnapshot(*snapshot);
            for (const SnapshotPlayer& p : snapshot->players)
                if (p.id == net_.playerId()) player_.reconcile(p.state, snapshot->ackSequence, *world_);
        } else if (auto* list = std::get_if<PlayerListMsg>(&message)) {
            std::vector<std::string> events;
            remotes_.onPlayerList(*list, events);
            for (std::string& e : events) notify(std::move(e));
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

    // Esc wechselt zwischen Spiel und Pausemenü; Fokusverlust gibt die Maus ebenfalls frei
    if (input.wasKeyPressed(VK_ESCAPE)) window_.setMouseCaptured(!captured);

    // Auch pausiert weitersimulieren (ohne Eingaben): online läuft die Welt ja weiter
    int steps = player_.update(input, *world_, dt);
    if (mode_ == Mode::Online && steps > 0) net_.sendInput(player_.pendingCommands(), now);
    remotes_.update(dt);

    // Pausemenü beginnt jedes Mal mit "Weiterspielen"
    const bool paused = !window_.input().isMouseCaptured();
    if (paused && !pauseShown_) ui_.focus(0);
    pauseShown_ = paused;
}

// ---------------------------------------------------------------------------
// Einstellungen (letzter Server und Name)
// ---------------------------------------------------------------------------
void Game::loadSettings() {
    std::ifstream in(settingsPath());
    for (std::string line; std::getline(in, line);) {
        if (line.starts_with("server=")) addressInput_ = line.substr(7);
        else if (line.starts_with("name=")) nameInput_ = sanitizeName(line.substr(5));
    }
    if (nameInput_.empty()) nameInput_ = windowsUserName();
}

void Game::saveSettings() const {
    if (options_.maxFrames > 0) return; // Testläufe sollen nichts verstellen
    std::error_code ec;
    const auto path = settingsPath();
    std::filesystem::create_directories(path.parent_path(), ec);
    std::ofstream out(path);
    out << "server=" << addressInput_ << "\nname=" << nameInput_ << "\n";
}
