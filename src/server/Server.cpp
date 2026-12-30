#include "scene/Prefabs.h"
#include "server/Server.h"

#include <random>
#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <format>
#include <fstream>
#include <iterator>
#include <map>
#include <sstream>

#include "core/Log.h"
#include "core/System.h"
#include "core/Text.h"
#include "logic/FinishedGame.h"
#include "models/GltfFile.h"
#include "net/Content.h"
#include "server/ServerLog.h"
#include "world/Wind.h"

namespace {

constexpr double kClientTimeout = 10.0; // s without a packet -> the connection counts as lost
constexpr double kLoadingTimeout = 90.0; // ... before its first input: a large map takes a slow computer a while
constexpr float  kMaxCredit = 12.0f;    // at most this many commands in stock (200 ms)
// A world without a landscape and without a map (a game on the screen) has no figure anyone sees: its snapshots carry
// the clock, the health and the acknowledgement of the commands, 4 times a second are enough (clients send as rarely:
// NetClient sendInput sparse). A map in 2D has no landscape either, but figures that run: it is sent as usual
constexpr int    kScreenSnapshotInterval = 15;
constexpr int    kPlayerListInterval = kTickRate; // every second
constexpr int    kAutosaveInterval = 60 * kTickRate; // every minute
constexpr double kBotWaySeconds = 1.0;   // s: a computer player on foot plans its way around structures anew
constexpr float  kBotWayMeters = 4.0f;   // m: ... or when its goal has moved this far
constexpr float  kBotWayNear = 25.0f;    // m: ... only with a structure this close to it and its goal this close
constexpr float  kBotWayGoal = 60.0f;    //    (farther it walks straight: a field that wide costs several ms)
constexpr float  kBotWayMargin = 10.0f;  // m of grid around goal and structures (the enemies' fields have 50)
constexpr double kBotWalkSeconds = 0.8;  // s: a computer player plans its way over the map (WalkGrid) anew
constexpr float  kBotWalkMeters = 2.0f;  // m: ... or when its goal has moved this far
constexpr float  kBotWalkReached = 0.6f; // m: this close to a corner of its way it heads for the next
constexpr float  kBotAimHeight = 1.2f;   // m above the feet: where a computer player that shoots aims
constexpr float  kBotPressSeconds = 0.6f; // s: it presses the action it fights with at most this often
constexpr float  kBotStrafeLook = 1.2f;  // m: it steps to a side only if it can stand this far there
constexpr float  kBotEdgeLook = 0.8f;    // m: it does not walk on where the map ends this far ahead (an abyss)
constexpr float  kBotForgetReach = 3.0f; // m: this close to where it remembers somebody, and nobody there: forgotten
// What a computer player perceives (Server::senseAsBot): how far it sees and hears, how often it looks, how long it
// remembers where someone was; when nobody is known it roams from spawn point to spawn point
// (how far and how long: its NpcTraits)
constexpr int    kBotSenseTicks = 12;     // ticks between two looks (0.2 s)
constexpr float  kBotRoamReached = 4.5f;  // m: a spawn point it roams to is reached (more than kHomeRadius of
                                          // thinkNpc: there it stops already, and would stand until kBotRoamStuck)
constexpr double kBotRoamSeconds = 25.0;  // s: then it picks another one even if it is not there yet
constexpr double kBotRoamStuck = 3.0;     // s: ... or when it has not come 0.5 m closer for so long (a corner, a pillar)
constexpr float  kChopTolerance = 0.75f; // m more reach than at the client (delay, interpolation)
constexpr float  kAttackTolerance = 1.5f; // m, likewise for attacks (the target moves too)

// Map of the world: the scene its project names (none: the landscape of the project, Project::worldSettings)
std::optional<Scene> loadMap(const WorldStore& store) {
    const std::string name(projectOfWorld(store.settings(), store.project()));
    std::string note;
    const Project project = Project::forName(name, note);
    if (project.map.empty()) return std::nullopt;
    std::string error;
    std::optional<Scene> scene = loadSceneNamed(project.map, error, name); // (its own scenes first)
    if (scene) project.takeStandIns(*scene);
    if (!scene) {
        serverLog("ERROR: the map \"{}\" of the project \"{}\" cannot be loaded ({}) - {} applies", project.map, project.name,
                  error, project.findLandscape(project.landscape) ? "the landscape of the project" : "a flat bare ground");
        return scene;
    }
    // Instances of prefabs that changed since the scene was saved get the objects of the prefab as it is now
    // (scene/Prefabs.h) – the clients load the map like this
    std::vector<PrefabSource> prefabs;
    for (const ProjectAsset& asset : project.assets)
        if (asset.key == kPrefabKey) prefabs.push_back({asset.path, asset.data});
    if (const int filled = syncPrefabs(*scene, prefabs); filled > 0)
        serverLog("Map: {} prefab instances filled anew from the prefabs of the project", filled);
    return scene;
}

// World from the map, or from its seed and the landscape of the project, with what was chosen for its settings
World makeWorld(const WorldStore& store, const std::optional<Scene>& scene) {
    std::string note;
    const Project project = Project::ofWorld(projectOfWorld(store.settings(), store.project()), store.settings().match, note);
    const WorldSettings settings = project.worldSettings(store.settings(), scene ? &*scene : nullptr);
    const std::shared_ptr<const PlantCatalog> plants = Project::plantCatalogOf(project.templates);
    if (settings.generated()) logInfo("Generating terrain ..."); // (a game on the screen has none)
    if (scene) return std::move(*scene->makeWorld(settings, plants));
    return World(store.seed(), settings, plants);
}

} // namespace

Server::Server(const ServerConfig& config, WorldStore& store)
    : config_(config),
      store_(store),
      scene_(loadMap(store)),
      world_(makeWorld(store, scene_)),
      // (slots beyond the humans allowed are for the computer players of a match, so a game alone has opponents too)
      clients_((size_t)std::min(std::clamp(config.maxPlayers, 1, kMaxPlayers) + kMaxBots, kMaxPlayers)),
      rng_(config.random.value_or((uint64_t)std::chrono::steady_clock::now().time_since_epoch().count())) {
    aiAuto_ = config.ai;
    config_.maxPlayers = std::clamp(config.maxPlayers, 1, kMaxPlayers); // humans; the slots beyond are for bots
    joinable_ = config.joinable;
    alone_ = !joinable_;
    announcement_ = {.id = std::random_device{}(),
                     .protocol = kProtocolVersion,
                     .maxPlayers = config_.maxPlayers,
                     .hosted = !config.hostName.empty(),
                     .name = config.hostName.empty() ? config.name : config.hostName,
                     .project = store.project()};
    felling_.reset(world_.trees().size());
}

void Server::queueConsoleLine(std::string line) {
    std::lock_guard lock(consoleMutex_);
    consoleLines_.push_back(std::move(line));
}

void Server::queueTemplates(std::span<const TemplateChange> changes) {
    std::lock_guard lock(consoleMutex_);
    queuedTemplates_.insert(queuedTemplates_.end(), changes.begin(), changes.end());
}

bool Server::open(std::string& error) {
    if (!socket_.isOpen() && !socket_.open(config_.port, error)) return false;
    socket_.useRelay(RelayRole::Server); // (friends who come over a service, if there is one: platform/Online.h)
    return true;
}

// Ticks, player timeouts and absolute deadlines in save data all use this clock.
double Server::simulationSeconds() const { return nowSeconds() - pausedSeconds_; }

int Server::run() {
    useItems(items_); // (the thread the server runs on computes with the items and races of its project)
    useRaces(races_);
    useFigures(figures_);
    useFactions(factions_);
    std::string error;
    if (!open(error)) {
        logInfo("ERROR: {}", plainText(error));
        return 1;
    }
    // Format is read by tools/server-ui/server.mjs ("Server bereit") – adjust there when changing it
    serverLog("\"{}\" running on UDP port {} | seed {} | max. {} players", config_.name, config_.port, world_.seed(),
              config_.maxPlayers);
    serverLog("World: {} ({} players saved)", pathToUtf8(store_.dir()), store_.playerCount());
    if (scene_) {
        const MapPlaces& places = world_.places();
        serverLog("Map: scene \"{}\" ({}), {} objects: {} trees, {} spawn points, {} enemy spawn points, {} structures",
                  scene_->name,
                  scene_->terrainMode == Scene::TerrainMode::Custom
                      ? std::format("custom map ±{:.0f} m, area {:.0f} m", scene_->grid->halfSize,
                                    areaRadius(world_.settings()))
                      : std::format("made from a landscape and the seed {}", scene_->seed),
                  scene_->entities.size(), world_.trees().size(), places.spawns.size(), places.enemySpawns.size(),
                  scene_->structures(world_.terrain()).size());
    }
    loadFelled(simulationSeconds());
    const bool newClock = !store_.hasClock();
    clock_ = store_.loadClock(world_.settings());
    if (scene_ && newClock) clock_ = clockAtHours(scene_->hours, clock_.moonPhase, clock_); // new world: time of day of the scene
    loadMatch(); // (every world is a world of a project: one without a project that of the flat ground)
    if (config_.consoleHelp)
        serverLog("Commands: status, save, kick <id|name>, quit, restart (the match from the start)   (Ctrl+C quits as well)");

    double nextTick = simulationSeconds();
    while (!stop_) {
        double now = simulationSeconds();
        int waitMs = (int)((nextTick - now) * 1000.0);
        if (waitMs > 0) socket_.waitReadable(waitMs); // wakes up immediately on incoming packets

        // Input packets can move players directly. Suspend before reading them, not just
        // before tick(). Subtract the wait so neither deadlines nor nextTick catch up.
        if (paused_) {
            const double start = nowSeconds();
            paused_.wait(true);
            pausedSeconds_ += nowSeconds() - start;
            continue;
        }
        now = simulationSeconds();
        receivePackets(now);
        executeConsoleCommands();

        if (now - nextTick > 0.25) nextTick = now; // behind (e.g. stopped): do not catch up
        while (now >= nextTick) {
            alone_ = !joinable_ && activeCount() <= 1;
            if (tick_ % kTickRate == 0) answersLeft_ = 40;
            {
                std::lock_guard lock(announcedMutex_);
                announced_ = {announcement_, joinable_};
                announced_.match.players = activeCount();
            }
            tick(now);
            nextTick += kTickDt;
        }
    }
    executeConsoleCommands(); // (what came while the match was paused, e.g. a report just before leaving)

    serverLog("Server shutting down.");
    if (!logics_.empty()) {
        LogicVm::Stats stats; // all runes of the match together
        for (const LogicVm& vm : logics_) {
            stats.events = std::max(stats.events, vm.stats().events); // every event reaches all of them
            stats.instructions += vm.stats().instructions;
            stats.seconds += vm.stats().seconds;
            stats.aborted += vm.stats().aborted;
        }
        serverLog("Logic: {} events, {} instructions, {:.3f} ms in total{}", stats.events, stats.instructions,
                  stats.seconds * 1000.0, stats.aborted ? std::format(", {} aborted", stats.aborted) : std::string());
    }
    if (vehicleBumps_) serverLog("Vehicles: {} shoves between vehicles", vehicleBumps_);
    saveFelled(simulationSeconds());
    saveClock();
    saveMatch();
    int saved = 0;
    for (Client& c : clients_) {
        if (!c.active) continue;
        saved += c.connected() ? 1 : 0;
        dropClient(c, config_.shutdownMessage, true); // saves
    }
    serverLog("{} save states saved in {}", saved, pathToUtf8(store_.dir()));
    return 0;
}

void Server::receivePackets(double now) {
    uint8_t buffer[2048];
    NetAddress from, local;
    for (int n; (n = socket_.receive(from, buffer, &local)) >= 0;) {
        if (handleAdminPacket(from, local, std::span(buffer, (size_t)n), now)) continue; // host's AI (ServerChat.cpp)
        if (const auto nonce = decodeGameQuery(std::span(buffer, (size_t)n))) { // somebody looks for games
            answerGameQuery(from, local, *nonce);
            continue;
        }
        auto message = decodeClientMessage(std::span(buffer, (size_t)n));
        if (!message) continue;

        if (auto* connect = std::get_if<ConnectMsg>(&*message)) {
            handleConnect(from, local, *connect, now);
            continue;
        }

        Client* client = findClient(from);
        if (!client) {
            // e.g. after a server restart: inform the client right away instead of letting it wait
            if (std::holds_alternative<InputMsg>(*message))
                send(from, local, ServerDisconnectMsg{trKey("Not connected to the server (any more).")});
            continue;
        }
        client->lastHeard = now;
        client->localAddress = local;

        if (auto* input = std::get_if<InputMsg>(&*message)) {
            client->playing = true;
            handleInput(*client, *input, now);
        } else if (auto* chat = std::get_if<ChatSendMsg>(&*message)) {
            handleChat(*client, *chat, now);
        } else if (auto* request = std::get_if<ContentRequestMsg>(&*message)) {
            sendContent(*client, *request);
        } else if (auto* ground = std::get_if<GroundRequestMsg>(&*message)) {
            std::vector<int> chunks(ground->chunks.begin(), ground->chunks.end());
            std::ranges::sort(chunks);
            chunks.erase(std::ranges::unique(chunks).begin(), chunks.end());
            if (ground_.empty()) continue;
            if (!ground->parts.empty()) {
                if (client->pieceAnswersAt != tick_) client->pieceAnswersAt = tick_, client->pieceAnswers = 0;
                for (const GroundPiecesMsg& m : pieceSender_.answer(ground_, groundState_, tick_, ground->parts,
                                                                    GroundPieceSender::kMostAnswers - client->pieceAnswers)) {
                    send(*client, m);
                    ++client->pieceAnswers;
                }
            }
            if (!chunks.empty()) sendGroundChunks(chunks, client);
            if (chunks.empty() && ground->parts.empty()) sendGroundRevisions(client);
        } else if (auto* known = std::get_if<TemplatesKnownMsg>(&*message)) {
            client->templatesKnown = std::max(client->templatesKnown, std::min(known->revision, templateRevision_));
            client->templatesSentAt = -100; // (there may be more than fits into one packet)
        } else if (std::holds_alternative<ClientDisconnectMsg>(*message)) {
            dropClient(*client, "left the game", false);
        }
    }
}

// Only for the own network, and not more than anybody needs: 40 answers per second
void Server::answerGameQuery(const NetAddress& from, const NetAddress& local, uint32_t nonce) {
    if (!joinable_ || !from.isLocalNetwork() || answersLeft_ <= 0) return;
    --answersLeft_;
    announcement_.players = activeCount();
    socket_.send(from, encodeGameAnnouncement(nonce, announcement_), &local);
}

void Server::handleConnect(const NetAddress& from, const NetAddress& local, const ConnectMsg& msg, double now) {
    if (msg.version != kProtocolVersion) {
        send(from, local, RejectMsg{packText("Wrong version: the server has protocol {}, the client {}.", kProtocolVersion,
                                         msg.version)});
        return;
    }

    if (!sameContent(announcement_.content, msg.content)) {
        serverLog("Connection from {} rejected: version {}, here {} (or other files)", from.toString(), msg.gameVersion, announcement_.version);
        send(from, local, RejectMsg{otherVersion(announcement_.version, msg.gameVersion)});
        return;
    }

    if (!isValidPlayerKey(msg.playerKey)) {
        send(from, local, RejectMsg{trKey("Invalid player key.")});
        return;
    }

    if (Client* existing = findClient(from)) {
        if (existing->nonce == msg.nonce) { // welcome got lost -> send again
            existing->lastHeard = now;
            existing->localAddress = local;
            send(*existing, welcomeFor(*existing, (uint8_t)(existing - clients_.data())));
            return;
        }
        dropClient(*existing, "reconnected", false); // new attempt from the same address
    }
    // The same player is already here (another machine or an old connection after a crash): replace the old one
    for (Client& other : clients_)
        if (other.active && other.key == msg.playerKey)
            dropClient(other, trKey("Someone signed in with this player elsewhere."), true);

    if (!joinable_ && activeCount() > 0) { // (the first one always gets in: it is the player's own world)
        send(from, local, RejectMsg{trKey("Nobody can join this game right now.")});
        serverLog("Connection from {} rejected: the match is closed", from.toString());
        return;
    }

    auto slot = clients_.end();
    if (activeCount() < config_.maxPlayers) {
        slot = std::ranges::find_if(clients_, [](const Client& c) { return !c.active; });
        if (slot == clients_.end()) { // a human goes first: a computer player makes room
            slot = std::ranges::find_if(clients_, [](const Client& c) { return c.bot; });
            if (slot != clients_.end()) dropClient(*slot, "room for a player", false);
        }
    }
    if (slot == clients_.end()) {
        send(from, local, RejectMsg{packText("The server is full ({}/{} players).", config_.maxPlayers, config_.maxPlayers)});
        serverLog("Connection from {} rejected: server full", from.toString());
        return;
    }

    const uint8_t id = (uint8_t)(slot - clients_.begin());
    std::string name = sanitizeName(msg.name);
    if (name.empty()) name = std::format("Player {}", id + 1);

    // Load the save state (if the player has been here before)
    const std::optional<PlayerRecord> record = store_.loadPlayer(msg.playerKey);

    // Whether the players choose their faction the project says; otherwise all belong to one (co-op)
    // A project with factions: the saved one, otherwise the one wished for (--faction) if it has it, otherwise the
    // smallest side; without factions all belong to one
    Faction faction = Faction::First;
    if (project_.hasFactions()) {
        if (record && record->faction && (int)*record->faction < factionCount()) faction = *record->faction;
        else if ((int)msg.faction < factionCount()) faction = msg.faction;
        else faction = smallestFaction();
    }
    // Start point: saved position (only with the same faction), otherwise the camp of the faction or the start of the match
    PlayerState spawn;
    const bool sameFaction = record && record->faction == faction;
    if (msg.wantsSpawn || (record && record->hasPosition && sameFaction)) {
        const float x = msg.wantsSpawn ? msg.spawnX : record->feet.x;
        const float z = msg.wantsSpawn ? msg.spawnZ : record->feet.z;
        Vec3 p{x, 0, z};
        world_.resolveCollision(p, 0.5f);
        clampToArea(world_.settings(), p.x, p.z); // (no area: nothing happens)
        spawn = spawnPlayerState(world_, p.x, p.z, msg.wantsSpawn ? msg.spawnYaw : record->yaw);
        if (msg.wantsSpawn && std::isfinite(msg.spawnY)) spawn.feet.y = std::max(spawn.feet.y, std::min(msg.spawnY, 1000.0f));
    } else {
        spawn = project_.hasFactions() ? campSpawn(faction) : startSpawn();
    }

    Client& c = *slot;
    c = Client{}; // still inactive before freeColor/uniqueName, so it does not count
    c.color = freeColor();
    c.name = uniqueName(name);
    c.active = true;
    c.address = from;
    c.localAddress = local;
    c.nonce = msg.nonce;
    c.state = spawn;
    c.credit = 4;
    // What a new player wears and carries the items of the project say (their property "start": the defense starts
    // with nothing – gather first, then craft; without a project there are no items)
    c.inventory = record ? record->inventory : starterInventory();
    c.inventoryDirty = true;
    c.key = msg.playerKey;
    // The race belongs to the save state: whoever has been here before stays what they were
    c.race = record ? record->race : offeredRace(msg.race); // (a race the project does not have: its first one)
    c.faction = faction;
    c.life.health = startHealth(c.inventory.equipment(), vitalsOf(c));
    c.returning = record.has_value();
    c.earlierPlaySeconds = record ? record->playSeconds : 0.0;
    c.firstSeen = record && !record->firstSeen.empty() ? record->firstSeen : localTimestamp();
    c.lastHeard = c.joinedAt = now;
    // A vehicle starts at the start place of its own (startSpawn) – unless it comes back to where it was
    if (!msg.wantsSpawn && !(record && record->hasPosition && sameFaction) && styles_.character(c.character).driveRules())
        c.state = startSpawn(&c);
    structuresDirty_ = true; // (the newcomer gets the structures at once)
    if (!record) savePlayer(c, now); // new player: create right away
    playerListDirty_ = true;
    fellingDirty_ = true; // so the newcomer sees the felled plants correctly right away

    send(c, welcomeFor(c, id));
    fireLogic(LogicEvent::PlayerJoined, {(double)id});
    for (const std::string& problem : projectProblems_) addChatLine(ChatLine::Kind::System, "", problem, now);
    // Format is read by tools/server-ui/server.mjs (player list, race) – adjust there when changing it
    serverLog("{} ({}) joined [ID {}] - {}/{} players - {}, {}", c.name, from.toString(), id, activeCount(),
              config_.maxPlayers, racesOffered() ? raceDef(c.race).name : "player",
              record ? std::format("save state loaded, position ({:.0f}, {:.0f})", c.state.feet.x, c.state.feet.z)
                     : std::string("new in this world"));
    if (project_.hasFactions()) serverLog("{} fights for {}", c.name, factionDef(c.faction).name);
}

bool Server::setFaction(Client& c, int index) {
    if (!project_.hasFactions() || index < 0 || index >= factionCount()) return false;
    c.faction = (Faction)index;
    if (c.life.alive()) {
        c.state = campSpawn(c.faction);
        ++c.life.lives; // jump (do not interpolate)
    }
    playerListDirty_ = true; // (the clients learn it with the list of the players)
    serverLog("{} fights for {} now", c.name, factionDef(c.faction).name);
    return true;
}

bool Server::setRace(Client& c, Race race) {
    if ((int)race >= raceCount()) return false;
    c.race = race;
    playerListDirty_ = true; // (everyone sees the look, the player predicts with its values; the save state keeps it)
    serverLog("{} plays as {} now", c.name, raceDef(race).name);
    return true;
}

bool Server::setFigure(Client& c, uint8_t pick) {
    const std::span<const uint8_t> offered = figureChoices(styles_.character(c.character));
    if (std::ranges::find(offered, pick) == offered.end()) return false;
    if (c.state.pick != pick) serverLog("{} now plays as {}", c.name, figureDef(pick).name);
    c.state.pick = pick;
    c.state.figure = figureDef(pick).look;
    // (set by the player, the rules or the server API: it counts as chosen - the player's own choice closes)
    if (!c.chosen) playerListDirty_ = true;
    c.chosen = true;
    return true;
}

int Server::figurePlace(const Client& c) const {
    const std::span<const uint8_t> offered = figureChoices(styles_.character(c.character));
    const auto at = std::ranges::find(offered, c.state.pick);
    return at == offered.end() ? 0 : (int)(at - offered.begin()) + 1;
}

Faction Server::smallestFaction() const {
    int counts[kMaxFactions] = {};
    for (const Client& c : clients_)
        if (c.active && !c.bot && (int)c.faction < kMaxFactions) ++counts[(size_t)c.faction];
    int best = 0;
    for (int i = 1; i < factionCount(); ++i)
        if (counts[i] < counts[best]) best = i;
    return (Faction)best;
}

PlayerState Server::campSpawn(Faction faction) {
    const Vec3 camp = factionCamp(world_, faction);
    const float angle = rng_.range(0.0f, 2.0f * kPi), radius = rng_.range(2.0f, 6.0f);
    Vec3 p{camp.x + std::cos(angle) * radius, 0, camp.z + std::sin(angle) * radius};
    world_.resolveCollision(p, 0.5f);
    // View from the camp towards the world center (that is where most happens)
    const float yaw = std::atan2(-camp.x, camp.z);
    return spawnPlayerState(world_, p.x, p.z, yaw);
}

WelcomeMsg Server::welcomeFor(const Client& client, uint8_t id) const {
    return WelcomeMsg{
        .playerId = id,
        .worldSeed = world_.seed(),     // with a map: its seed and landscape
        .world = world_.settings(),
        .serverTick = tick_,
        .maxPlayers = (uint8_t)config_.maxPlayers,
        .serverName = config_.name,
        .spawn = client.state,
        .returning = client.returning,
        .race = client.race,
        .faction = client.faction,
        .project = store_.project(),
        .contentSize = (uint32_t)content_.size(),
        .contentHash = contentHash_,
    };
}

void Server::buildContent() {
    ContentPack pack;
    pack.templates = project_.matchTemplatesText(); // (with those of its packages and the numbers of the settings in them: Project::applySettings)
    for (size_t i = 0; i < project_.settings.size(); ++i)
        if (settingValues_[i] != project_.settings[i].standardValue())
            pack.settings += std::format("{}={}\n", project_.settings[i].name, settingValues_[i]);
    for (const MatchSetting& m : store_.settings().match) // (a field of a template set directly)
        if (m.name.find('.') != std::string::npos && !project_.findSetting(m.name)) pack.settings += std::format("{}={}\n", m.name, m.value);
    pack.rules = playStylesText(styles_); // characters and cameras of the match
    // A project every player has ("content installed"): the map and the files stay where they are - the block names
    // what the server has of them, the clients compare with their own copy. Otherwise everything goes in the block
    const bool installed = !project_.sendContent && !store_.project().empty();
    announcement_.version = project_.game.version;
    announcement_.content = installed && finishedGame() ? finishedGame()->content : 0; // (otherwise the players get or compare the files)
    auto check = [&](std::string name, std::span<const uint8_t> bytes) {
        pack.checks.push_back({std::move(name), (uint32_t)bytes.size(), contentHash(bytes)});
    };
    if (installed) {
        pack.project = store_.project();
        if (scene_) {
            pack.map = scene_->name;
            const std::string text = scene_->text();
            check(std::string(kMapCheck), {(const uint8_t*)text.data(), text.size()});
            check(std::string(kHeightsCheck), scene_->heightBytes());
        }
    } else if (scene_) {
        pack.scene = scene_->text();
        const std::span<const uint8_t> heights = scene_->heightBytes();
        pack.heights.assign(heights.begin(), heights.end());
    }
    size_t room = kMaxContentBytes - std::min<size_t>(kMaxContentBytes, pack.heights.size() + pack.scene.size() + (1u << 20));
    const std::string dir = pathToUtf8(projectDirFor(store_.project()));
    // One file for the clients: in the block if it fits (at most `limit` and what is left of the block), or only named
    // for a project the players have (no limit: nothing is sent). False = left out (the log says why and what follows)
    auto offer = [&](const std::string& name, std::vector<uint8_t> bytes, size_t limit, std::string_view instead) {
        if (bytes.empty()) {
            serverLog("ERROR: \"{}\" missing in {} - {}", name, dir, instead);
            return false;
        }
        if (installed) {
            check(name, bytes);
            return true;
        }
        if (bytes.size() > limit) {
            serverLog("ERROR: \"{}\" is too large at {:.1f} MB to be sent (at most {} MB; \"content installed\" in "
                      "project.txt sends nothing) - {}", name, (double)bytes.size() / (1024.0 * 1024.0), limit >> 20, instead);
            return false;
        }
        if (bytes.size() > room) { // (small enough by itself: the files before it filled the block)
            serverLog("ERROR: \"{}\" ({:.1f} MB) no longer fits into the {} MB a server sends of a project (\"content "
                      "installed\" in project.txt sends nothing) - {}", name, (double)bytes.size() / (1024.0 * 1024.0),
                      kMaxContentBytes >> 20, instead);
            return false;
        }
        room -= bytes.size();
        pack.files.push_back({name, std::move(bytes)});
        return true;
    };
    // Custom models of the templates (folder "models" of the project) and the model files the objects of the map name
    // (the clients load them in this order: templates, then map). Ones that are too large or missing are left out –
    // the clients then draw the built-in model
    SlowPart part("server: content: which models the match shows");
    std::vector<std::string> modelFiles = Project::modelFilesOf(project_.templates);
    if (scene_)
        for (const std::string& file : scene_->modelFiles())
            if (isModelFileName(file) && std::find(modelFiles.begin(), modelFiles.end(), file) == modelFiles.end())
                modelFiles.push_back(file);
    for (const std::string& file : screenModelNames(styles_.screen)) // (and those the screen rune places)
        if (isModelFileName(file) && std::ranges::find(modelFiles, file) == modelFiles.end()) modelFiles.push_back(file);
    part.next("server: content: reading the models");
    size_t models = 0;
    // (what the materials of the files are called: one named like a material of the project shows that one, so its
    // images travel too - below, with those of the shapes)
    modelMaterials_.clear();
    std::vector<std::vector<uint8_t>> filesRead = projectFiles(project_, modelFiles);
    for (size_t i = 0; i < modelFiles.size(); ++i) {
        const std::string&   name = modelFiles[i];
        std::vector<uint8_t> bytes = std::move(filesRead[i]);
        for (const std::string& material : gltfMaterialNames({(const char*)bytes.data(), bytes.size()})) {
            const auto known = std::ranges::find(modelMaterials_, material, &std::pair<std::string, int>::first);
            if (known == modelMaterials_.end()) modelMaterials_.emplace_back(material, 1);
            else ++known->second;
        }
        models += offer(name, std::move(bytes), kMaxModelFileBytes, "the built-in model applies");
    }
    // The image files the screen rune draws (folder "images" of the project), the same way - and, a map in 2D, the
    // pictures it is drawn of (game/FlatView.h): its objects and backdrop, its enemies, the figures of the characters
    size_t images = 0;
    part.next("server: content: which pictures the screen draws");
    std::vector<std::string> imageNames = screenImageNames(styles_.screen);
    part.next("server: content: reading the pictures");
    const size_t drawnByScreen = imageNames.size();
    auto add = [&](const std::string& name) {
        if (!name.empty() && std::ranges::find(imageNames, name) == imageNames.end()) imageNames.push_back(name);
    };
    if (scene_ && scene_->flat) {
        add(scene_->ground.brush().image);
        for (const std::string& backdrop : scene_->backdrops) add(backdrop);
        for (const SceneEntity& e : scene_->entities) add(e.picture);
        for (const PixelGround::Material& m : scene_->ground.materials) { // (a ground of pixels: its materials)
            add(m.fill);
            add(m.top);
        }
        for (const AssetTemplate& t : project_.templates)
            if (t.base == "enemy" || t.base == "figure") add(t.text("picture")); // (in 2D)
        for (const CharacterStyle& c : styles_.characters) add(c.picture);
        // (the normal maps of those that have one: the client lights the pictures with them)
        for (size_t i = drawnByScreen, n = imageNames.size(); i < n; ++i)
            if (const std::string normals = normalMapOf(imageNames[i]); !projectImage(project_, normals).empty())
                add(normals);
    }
    // The images of the materials the shapes of the map are covered with (no map in 2D shows a shape) and of those
    // the model files name (a material of a file with another name is its own: no error)
    const size_t beforeMaterials = imageNames.size();
    const std::vector<MaterialDef> materials = Project::materialDefsOf(project_.templates);
    if (scene_ && !scene_->flat) {
        for (const std::string& name : scene_->materialNames()) {
            const auto def = std::ranges::find(materials, name, &MaterialDef::name);
            if (def == materials.end()) {
                serverLog("ERROR: the map names the material \"{}\", which the project does not have - the shapes "
                          "with it show their look", name);
                continue;
            }
            for (const std::string& file : def->images()) add(file);
        }
    }
    // ... and the landscape whose look they show, with the images of its ground
    pack.landscape = project_.groundLandscape(scene_ ? &*scene_ : nullptr);
    if (world_.settings().generated() || (scene_ && !scene_->flat))
        for (const std::string& file : Project::groundDefOf(project_.templates, pack.landscape).images()) add(file);
    for (const auto& [name, count] : modelMaterials_)
        if (const auto def = std::ranges::find(materials, name, &MaterialDef::name); def != materials.end())
            for (const std::string& file : def->images()) add(file);
    const size_t materialImages = imageNames.size() - beforeMaterials;
    // (the image a pixel picture takes its pixels from - also one of the screen rune - and its normal map)
    for (size_t i = 0, n = imageNames.size(); i < n; ++i)
        if (!imageNames[i].ends_with(".pix")) continue; // (not read twice: they are tens of megabytes)
        else if (const std::string pixels = pixelsImageOf(imageNames[i], projectImage(project_, imageNames[i])); !pixels.empty()) {
            add(pixels);
            if (scene_ && scene_->flat && !projectImage(project_, normalMapOf(pixels)).empty()) add(normalMapOf(pixels));
        }
    filesRead = projectFiles(project_, imageNames);
    for (size_t i = 0; i < imageNames.size(); ++i) {
        const std::string& name = imageNames[i];
        if (!isImageFileName(name)) {
            if (i < drawnByScreen)
                serverLog("ERROR: the screen rune draws \"{}\", which is not the name of an image file (.png, .jpg, .bmp)", name);
            else
                serverLog("ERROR: the map in 2D names the picture \"{}\", which is not the name of an image file", name);
            continue;
        }
        // (a built-in example brings its own)
        const bool ofMaterial = i >= beforeMaterials && i < beforeMaterials + materialImages;
        images += offer(name, std::move(filesRead[i]), kMaxImageFileBytes,
                        ofMaterial ? "the material shows without it" : "nothing is drawn for it");
    }
    // The sounds of the project (folder "sounds", WAV): every one, the node "Play sound" names them by text (so
    // the server cannot tell which a rule will play) - limited, every client downloads them when it joins
    part.next("server: content: reading the sounds");
    size_t sounds = 0, soundBytes = 0;
    const std::vector<std::string> soundNames = projectSoundNames(project_);
    filesRead = projectFiles(project_, soundNames);
    for (size_t i = 0; i < soundNames.size(); ++i) {
        const std::string&   name = soundNames[i];
        std::vector<uint8_t> bytes = std::move(filesRead[i]);
        const size_t size = bytes.size();
        if (bytes.empty()) continue;
        // (all of them together are limited too when sent: whatever is left of kMaxSoundBytes)
        const size_t limit = std::min(kMaxSoundFileBytes, kMaxSoundBytes - std::min(kMaxSoundBytes, soundBytes));
        if (offer(name, std::move(bytes), limit, "it is not played")) {
            soundBytes += size;
            ++sounds;
        }
    }
    // The 2D scenes the templates name, when the screen rune shows such ones (a map of the levels)
    if (screenShowsScenes(styles_.screen))
        for (const std::string& name : Project::scenesOf(project_.templates))
            if (const Scene* scene = planScene(name); scene && scene->flat) {
                const std::string text = scene->textWithoutHeights();
                offer(std::string(kSceneFile) + name, {text.begin(), text.end()}, kMaxContentBytes, "the screen rune cannot show it");
            }
    part.next("server: content: putting it together");
    contentFiles_.clear();
    for (const ContentPack::File& file : pack.files) contentFiles_.push_back(file.name);
    for (const ContentPack::Check& known : pack.checks) contentFiles_.push_back(known.name);
    content_ = packContent(pack);
    contentHash_ = contentHash(content_);
    serverLog("Content for the clients: {} templates{}{}{}{}, {:.1f} KB{}", project_.templates.size(),
              models == 0 ? std::string() : std::format(", {} models", models),
              images == 0 ? std::string() : std::format(", {} images", images),
              sounds == 0 ? std::string() : std::format(", {} sounds ({:.0f} KB)", sounds, (double)soundBytes / 1024.0),
              scene_ ? std::format(" and the map \"{}\"", scene_->name) : std::string(), (double)content_.size() / 1024.0,
              installed ? std::format(" - the players have the project: map and files are only checked ({} of them)",
                                      pack.checks.size())
                        : std::string());
}

void Server::sendContent(const Client& client, const ContentRequestMsg& request) const {
    // Only what is requested (at most kContentChunksPerRequest per packet, the protocol already checks that)
    for (uint32_t index = request.first; index < request.first + request.count; ++index) {
        const size_t offset = (size_t)index * kContentChunk;
        if (offset >= content_.size()) break;
        const size_t size = std::min<size_t>(kContentChunk, content_.size() - offset);
        send(client, ContentMsg{index, {content_.begin() + (ptrdiff_t)offset, content_.begin() + (ptrdiff_t)(offset + size)}});
    }
}

void Server::handleInput(Client& client, const InputMsg& msg, double now) {
    // A match can modify the map before anyone joins. Advertise the current
    // chunks on first input as well as during periodic packet-loss recovery.
    if (client.lastClientTimeAt == 0 && !ground_.empty()) sendGroundRevisions(&client);
    if (msg.clientTimeMs - client.lastClientTimeMs < 0x80000000u || client.lastClientTimeAt == 0) {
        client.lastClientTimeMs = msg.clientTimeMs;
        client.lastClientTimeAt = now;
    }

    // Every command is exactly one tick. Skip already known ones, simulate new ones in order.
    // What exceeds the budget waits: the client sends unacknowledged commands again anyway.
    applyStyle(client); // (a spawn may have replaced the state since the tick)
    const MoveObstacles obstacles = obstaclesFor(client); // the others stand still during these commands
    for (const PlayerCommand& cmd : msg.commands) {
        if (cmd.sequence == 0 || cmd.sequence - client.lastSequence - 1 >= 0x80000000u) continue; // old
        if (client.credit < 1.0f) break;
        stepClient(client, cmd, obstacles);
        client.lastSequence = cmd.sequence;
        client.credit -= 1.0f;
    }

    handlePlayerActions(client, msg.actions, now);
}

void Server::stepClient(Client& client, PlayerCommand cmd, const MoveObstacles& obstacles) {
    if (client.life.health <= 0) cmd.actions = cmd.buttons = 0; // the dead do not move (the client predicts that the same way)
    if (!styles_.character(client.character).fly) cmd.buttons &= ~kButtonFly; // (the project turned the debug key off)
    // Actions of the character whose key went down in this step: the rules of the match hear of them (the graph
    // of the character itself runs inside simulatePlayer)
    if (const ActionBits pressed = cmd.actions & ~client.state.actionsHeld) {
        const CharacterStyle& character = styles_.character(client.character);
        for (size_t a = 0; a < character.actions.size(); ++a)
            if (pressed & (1u << a)) {
                fireLogic(LogicEvent::PlayerAction, {(double)(&client - clients_.data()), logicTextOf(character.actions[a].name)});
                // More commands can arrive before runLogic handles this key press.
                logicQueue_.back().actions = cmd.actions;
            }
    }
    simulatePlayer(client.state, cmd, world_, client.race, obstacles);
    applyVehicleHits(otherVehicles_); // a shoved vehicle: its motion changes (and in the list for the next command)
}

void Server::handlePlayerActions(Client& client, const std::vector<PlayerAction>& actions, double now) {
    // Strictly in order; skip repetitions of already processed actions
    for (const PlayerAction& a : actions) {
        if (a.sequence != client.lastAction + 1) continue;
        client.lastAction = a.sequence;
        client.inventoryDirty = true; // acknowledge even if the action was invalid

        if (a.kind == PlayerAction::Kind::Chop) {
            handleChop(client, a.index, now);
            continue;
        }
        if (a.kind == PlayerAction::Kind::Attack) {
            handleAttack(client, a.target, now);
            continue;
        }
        if (a.kind == PlayerAction::Kind::HitMonster) {
            handleHitMonster(client, a.index, now);
            continue;
        }
        if (a.kind == PlayerAction::Kind::Swing) {
            handleSideSwing(client, now);
            continue;
        }
        if (a.kind == PlayerAction::Kind::DebugMatch) {
            handleDebugMatch(client, a.to, now);
            continue;
        }
        if (a.kind == PlayerAction::Kind::PickBillet) {
            handlePickBillet(client, a.index, a.target);
            continue;
        }
        if (a.kind == PlayerAction::Kind::UseObject) {
            handleUseObject(client, a.index);
            continue;
        }
        if (a.kind == PlayerAction::Kind::Button || a.kind == PlayerAction::Kind::SubmitText) {
            handleButton(client, a);
            continue;
        }
        if (a.kind == PlayerAction::Kind::LieDown) {
            handleLieDown(client, a.index);
            continue;
        }
        if (a.kind == PlayerAction::Kind::ChooseFigure) {
            // Only one the character offers (rules/PlayStyle.h figureChoices: a figure of the project, a vehicle when
            // it drives); place and look go to everyone with the state (snapshot), the race stays
            if (setFigure(client, a.to)) {
                client.chosen = true; // (the same figure again counts too: it is confirmed)
                fireLogic(LogicEvent::FigureChosen, {(double)(&client - clients_.data())});
            }
            continue;
        }
        // A race or side the player chooses: only where the character lets them (line "choose race side")
        if (a.kind == PlayerAction::Kind::ChooseRace) {
            if (styles_.character(client.character).chooseRace && client.race != raceFromIndex(a.to))
                setRace(client, raceFromIndex(a.to));
            continue;
        }
        if (a.kind == PlayerAction::Kind::ChooseSide) {
            if (styles_.character(client.character).chooseSide && client.faction != (Faction)a.to) setFaction(client, a.to);
            continue;
        }
        if (a.kind == PlayerAction::Kind::Gather || a.kind == PlayerAction::Kind::Mine) {
            handleGather(client, a.index, a.kind == PlayerAction::Kind::Mine, now);
            continue;
        }
        if (a.kind == PlayerAction::Kind::PlaceStructure) {
            handlePlaceStructure(client, a.to, a.posX, a.posZ, a.target);
            continue;
        }
        if (a.kind == PlayerAction::Kind::RemoveStructure) {
            handleRemoveStructure(client, a.index);
            continue;
        }
        if (a.kind == PlayerAction::Kind::Craft) {
            handleCraft(client, a.to);
            continue;
        }
        if (a.kind == PlayerAction::Kind::DebugTime) { // debug menu: time of day, applies to everyone
            clock_.time = (float)a.index / 65535.0f * clock_.cycleSeconds();
            if (clock_.time >= clock_.cycleSeconds()) clock_.time = 0;
            serverLog("{} sets the clock to {}", client.name, clockText(clock_));
            continue;
        }
        if (a.kind == PlayerAction::Kind::DebugClockStop) {
            if (clock_.stopped != (a.to != 0)) {
                clock_.stopped = a.to != 0;
                serverLog("{} {} the time", client.name, clock_.stopped ? "stopped" : "resumed");
            }
            continue;
        }
        if (a.kind == PlayerAction::Kind::DebugClouds) {
            clock_.clouds = a.to == 255 ? -1.0f : (float)a.to / 254.0f;
            if (clock_.clouds < 0) serverLog("{} lets the weather change again", client.name);
            else serverLog("{} sets the cloud cover to {:.0f} %", client.name, clock_.clouds * 100.0f);
            continue;
        }
        if (a.kind == PlayerAction::Kind::DebugCirrus) {
            clock_.cirrus = a.to == 255 ? -1.0f : (float)a.to / 254.0f;
            if (clock_.cirrus < 0) serverLog("{} lets the cirrus clouds change again", client.name);
            else serverLog("{} sets the cirrus clouds to {:.0f} %", client.name, clock_.cirrus * 100.0f);
            continue;
        }
        if (a.kind == PlayerAction::Kind::DebugWind) {
            clock_.wind = a.to == 255 ? -1.0f : (float)a.to / 254.0f;
            if (clock_.wind < 0) serverLog("{} lets the wind change with the weather again", client.name);
            else serverLog("{} sets the wind to {:.0f} %", client.name, clock_.wind * 100.0f);
            continue;
        }
        if (a.kind == PlayerAction::Kind::DebugRain || a.kind == PlayerAction::Kind::DebugMist) {
            const bool rain = a.kind == PlayerAction::Kind::DebugRain;
            float& value = rain ? clock_.rain : clock_.mist;
            value = a.to == 255 ? -1.0f : (float)a.to / 254.0f;
            if (value < 0) serverLog("{} lets the {} come with the weather again", client.name, rain ? "rain" : "mist");
            else serverLog("{} sets the {} to {:.0f} %", client.name, rain ? "rain" : "mist", value * 100.0f);
            continue;
        }
        if (a.kind == PlayerAction::Kind::DebugMoon) {
            clock_.moonPhase = std::min((float)a.to / 255.0f, 0.999f);
            serverLog("{} sets the moon to {}", client.name, moonPhaseName(clock_.moonPhase));
            continue;
        }
        if (a.kind == PlayerAction::Kind::DebugNpcs) {
            if (npcsPaused_ != (a.to != 0)) {
                npcsPaused_ = a.to != 0;
                playerListDirty_ = true; // all clients show the switch
                serverLog("{} {} the NPCs", client.name, npcsPaused_ ? "stopped" : "resumed");
            }
            continue;
        }
        const EquipmentIds before = client.inventory.equipment();
        if (!moveItem(client.inventory, a.from, a.to)) continue;
        ++client.inventoryRevision;
        if (client.inventory.equipment() != before) {
            playerListDirty_ = true; // look has changed
            client.life.health = std::min(client.life.health, maxHealth(client.inventory.equipment(), vitalsOf(client))); // stamina removed
        }
    }
}

void Server::handleChop(Client& client, int tree, double now) {
    // Only with a tool in the hand that fells, close enough to a standing tree and not faster than the animation
    const int points = blowPoints(client.inventory.slots[kSlotTool], client.race);
    if (client.life.health <= 0 || points <= 0) return;
    if (!felling_.standing(tree)) { // lying trunk: chop up
        if (tree < 0 || tree >= (int)felling_.size() ||
            felling_.logDistance(world_, tree, client.state.feet, now) > kChopReach + kChopTolerance)
            return;
        if (client.swingCredit < 1.0f) return;
        client.swingCredit -= 1.0f;
        ++client.chops;
        fellingDirty_ = true;
        if (felling_.chopLog(world_, tree, now))
            serverLog("{} chopped up a trunk ({} #{}) - {} pieces lie there", client.name,
                      world_.plant(world_.trees()[(size_t)tree]).name, tree, std::popcount(felling_.billets(tree)));
        return;
    }
    const Tree& t = world_.trees()[(size_t)tree];
    const PlantDef& plant = world_.plant(t);
    if (!plant.fellable) return;
    if (chopDistance(t, client.state.feet) > kChopReach + kChopTolerance) return;
    if (client.swingCredit < 1.0f) return;
    client.swingCredit -= 1.0f;
    ++client.chops;
    fellingDirty_ = true;

    // Fall direction: away from the player
    const float fallYaw = std::atan2(t.x - client.state.feet.x, -(t.z - client.state.feet.z));
    if (!felling_.chop(world_, tree, now, fallYaw, points)) return;

    // What it gives says its template (nothing: it only falls)
    const int yield = yieldOf(plant, client.race);
    const int added = addItem(client.inventory, (ItemId)plant.itemId, yield);
    if (added > 0) {
        ++client.inventoryRevision;
        ++client.inventoryGrants;
    }
    serverLog("{} felled a plant ({} #{}) and got {} {}{}", client.name, plant.name, tree, added, plant.item,
              plant.itemId && added < yield ? " - bag full" : "");
}

// Pick up a piece of a trunk: is it still there and is the player close enough (a bit more slack because of the delay)?
void Server::handlePickBillet(Client& client, int tree, int index) {
    if (client.life.health <= 0 || tree < 0 || tree >= (int)felling_.size() || index < 0 || index >= kMaxBillets) return;
    if (!(felling_.billets(tree) & (1u << index))) return;
    const BilletSpot spot = felling_.billetSpotOf(world_, tree, index);
    if (std::hypot(spot.pos.x - client.state.feet.x, spot.pos.z - client.state.feet.z) > kBilletReach + kChopTolerance)
        return;
    felling_.takeBillet(tree, index);
    fellingDirty_ = true;
    const PlantDef& plant = world_.plant(world_.trees()[(size_t)tree]);
    if (addItem(client.inventory, (ItemId)plant.itemId, plant.pieceYield) > 0) {
        ++client.inventoryRevision;
        ++client.inventoryGrants;
    }
}

void Server::handleAttack(Client& attacker, int targetId, double now) {
    // Alive, not faster than the animation, against a living opponent of another faction within reach
    if (attacker.life.health <= 0 || targetId < 0 || targetId >= (int)clients_.size()) return;
    Client& target = clients_[(size_t)targetId];
    if (!target.active || &target == &attacker || target.life.health <= 0) return;
    if (!mayHurt(attacker, target)) return;
    // The attacker sees the target somewhat in the past (interpolation, ping): hence some slack
    if (!inAttackRange(attacker.state.feet, target.state.feet, kAttackTolerance, vitalsOf(attacker).blowReach)) return;
    const int blow = attackDamage(attacker.inventory.equipment(), vitalsOf(attacker));
    if (blow <= 0) return; // nothing in the hand, and this character has no blow without a weapon
    if (attacker.swingCredit < 1.0f) return;
    attacker.swingCredit -= 1.0f;
    ++attacker.chops; // animation for the others
    attacker.lastNoiseAt = now; // (computer players near it hear the blow)

    const int armor = equipmentStats(target.inventory.equipment()).armor;
    const int damage = damageAfterArmor(blow, armor, vitalsOf(target));
    if (target.bot)
        target.knock = knockbackFrom(attacker.state.feet, target.state.feet, vitalsOf(attacker).knockback);
    if (target.life.vulnerable(now)) wakeUp(target); // a hit wakes up
    if (!applyHit(target.life, damage, (uint8_t)(&attacker - clients_.data()), now, vitalsOf(target).meleeRespawnSeconds))
        return;
    serverLog("{} ({}) defeated {} ({})", attacker.name, factionDef(attacker.faction).name, target.name,
              factionDef(target.faction).name);
}

void Server::updateLife(Client& c, double now) {
    const VitalRules& vitals = vitalsOf(c);
    const int maximum = maxHealth(c.inventory.equipment(), vitals);
    // (lying in a structure one can rest in – a bed – heals faster)
    if (!updateVitality(c.life, vitals, maximum, now, kTickDt, c.state.lying ? c.restRegen : 0.0f)) return;
    // Revival with the health of the start and full stamina: in the camp of the faction where the project has factions, otherwise at
    // the own structure one starts at, or the start
    c.state = project_.hasFactions() ? campSpawn(c.faction) : ownSpawn(c);
    respawn(c.life, vitals, startHealth(c.inventory.equipment(), vitals), now);
    if (c.bot) newBotLife(c);
}

MoveObstacles Server::obstaclesFor(const Client& self) {
    otherPlayers_.clear();
    otherVehicles_.clear();
    vehicleHits_.clear();
    for (const Client& c : clients_) {
        if (!c.active || &c == &self || !c.life.alive()) continue; // the dead are not in the way
        if (const DriveRules* style = styles_.character(c.character).driveRules()) {
            const DriveRules drive = vehicleRules(*style, c.state.figure); // (a kart is smaller)
            const Vec3 w = worldVelocity(c.state);
            otherVehicles_.push_back({.feet = c.state.feet, .yaw = c.state.yaw, .radius = drive.bodyRadius,
                                      .length = drive.bodyLength, .mass = drive.mass,
                                      .vx = w.x, .vz = w.z, .id = (uint8_t)(&c - clients_.data())});
        } else {
            otherPlayers_.push_back(c.state.feet);
        }
    }
    for (const Monster& m : monsters_)
        if (m.life.alive()) otherPlayers_.push_back(m.state.feet);
    const CharacterStyle& character = styles_.character(self.character); // the player's own movement
    return {.players = otherPlayers_, .vehicles = otherVehicles_, .hits = &vehicleHits_, .logs = logs_, .boxes = boxes_, .felled = felling_.felledFlags(),
            .furniture = furniture_, .shapes = shapes_, .platforms = crateTops_, .ground = &ground_, .speedFactor = character.speed, .jumpFactor = character.jump, .staminaFactor = character.stamina,
            .vitals = &character.vitals, .walk = character.walkRules(),
            .side = sideOf(self), .drive = character.driveRules(), .roads = roads_, .script = &characterGraphs_};
}

// The shoves of the last simulation step go to the shoved vehicles (rules/PlayerMovement.h VehicleHit): their client
// gets the new motion with the next snapshot and glides there (Player::reconcile)
void Server::applyVehicleHits(std::vector<VehicleBody>& bodies) {
    for (const VehicleHit& hit : vehicleHits_) {
        if (hit.id >= clients_.size() || !clients_[hit.id].active) continue;
        addWorldVelocity(clients_[hit.id].state, hit.dvx, hit.dvz);
        for (VehicleBody& body : bodies)
            if (body.id == hit.id) {
                body.vx += hit.dvx;
                body.vz += hit.dvz;
            }
        ++vehicleBumps_;
    }
    vehicleHits_.clear();
}

// ---------------------------------------------------------------------------------------------------------------------
// Computer players of a match: they take player slots like the NPC, but count as players for the rules (values,
// volumes, pickups, actions). The rules of the project ask for them (node "Set computer players") – e.g. opponents in
// a race. So far they can drive (rules/DriveAi.h: along the roads of the map); with any other character they stand
// ---------------------------------------------------------------------------------------------------------------------
int Server::botCount() const {
    return (int)std::ranges::count_if(clients_, [](const Client& c) { return c.active && c.bot; });
}

void Server::setBots(int count, std::string_view character, double now, float strength) {
    // Names and what tells the drivers apart: where between the edges of the road each likes to drive, and how much
    // of the speed a bend allows it dares
    static constexpr const char* kNames[] = {"Rusty", "Piper", "Axel", "Nova", "Dash", "Juno", "Flint", "Moss",
                                             "Vesper", "Bram", "Tilda", "Onyx"};
    static constexpr float kLines[] = {-0.55f, 0.5f, 0.0f, -0.25f, 0.7f, 0.25f, -0.75f, 0.4f, -0.1f, 0.6f, -0.4f, 0.15f};
    static constexpr float kSkills[] = {0.97f, 0.9f, 1.0f, 0.86f, 0.94f, 0.88f, 0.99f, 0.84f, 0.92f, 0.96f, 0.87f, 0.91f};
    count = activeCount() > 0 ? std::clamp(count, 0, kMaxBots) : 0; // (nobody they could play with: none)
    int index = character.empty() ? 0 : styles_.characterIndex(character);
    if (index < 0) {
        serverLog("Logic: there is no character \"{}\" for the computer players (rune of the kind Character)", character);
        index = 0;
    }
    int have = botCount();
    for (size_t i = clients_.size(); i-- > 0 && have > count;) // too many: the last ones leave
        if (clients_[i].active && clients_[i].bot) {
            dropClient(clients_[i], "fewer computer players", false);
            --have;
        }
    while (have < count) {
        const auto slot = std::ranges::find_if(clients_, [](const Client& c) { return !c.active; });
        if (slot == clients_.end()) break; // server full: humans keep their places
        const int number = have;
        Client& c = *slot; // still inactive before freeColor/uniqueName
        c = Client{};
        c.color = freeColor();
        c.name = uniqueName(kNames[number % (int)std::size(kNames)]);
        c.active = true;
        c.bot = true;
        c.chosen = true;
        c.character = (uint8_t)index;
        // On the side against the first player where there are sides (or opponents): then it goes for the players
        // it may hurt (updateBots), with what a new player gets, from the camp of its side
        if (project_.hasFactions() || project_.opponents > 0) {
            const auto human = std::ranges::find_if(clients_, [](const Client& o) { return o.connected(); });
            c.faction = npcFactionAgainst(human == clients_.end() ? Faction{} : human->faction);
            c.inventory = starterInventory();
        }
        c.life.health = startHealth(c.inventory.equipment(), vitalsOf(c));
        c.state = project_.hasFactions() ? campSpawn(c.faction) : startSpawn(&c);
        c.brain.lastFeet = c.state.feet;
        // A character with a figure choice: they choose too (one of the figures of the project at random)
        if (const std::span<const uint8_t> offered = figureChoices(styles_.character(c.character)); !offered.empty()) {
            c.state.pick = offered[std::min((size_t)(rng_.uniform() * (float)offered.size()), offered.size() - 1)];
            c.state.figure = figureDef(c.state.pick).look;
        }
        applyStyle(c);
        newBotLife(c);
        c.driver.line = kLines[number % (int)std::size(kLines)];
        c.driver.skill = kSkills[number % (int)std::size(kSkills)];
        c.lastHeard = c.joinedAt = now;
        playerListDirty_ = true;
        ++have;
        fireLogic(LogicEvent::PlayerJoined, {(double)(slot - clients_.begin())});
        serverLog("Computer player {} joins [ID {}] as {}", c.name, slot - clients_.begin(), styles_.character(c.character).name);
    }
    // Their pace on a free road: the better drivers use nearly all the vehicle has, the others a little less – a
    // human who drives cleanly (and drifts, and uses the items) can beat them
    for (Client& c : clients_)
        if (c.active && c.bot) c.driver.pace = std::clamp(strength, 0.3f, 1.5f) * (0.80f + 0.18f * c.driver.skill);
}

void Server::updateBots(double now) {
    for (Client& c : clients_) {
        if (!c.active || !c.bot) continue;
        applyStyle(c);
        const CharacterStyle& style = styles_.character(c.character);
        const MoveObstacles   obstacles = obstaclesFor(c);
        PlayerCommand cmd{.sequence = ++c.lastSequence, .yaw = c.state.yaw, .pitch = c.state.pitch};
        if (const DriveRules* drive = style.driveRules(); drive && c.life.alive()) {
            const DriveAiAction action = driveAlongRoad(c.driver, c.state, vehicleRules(*drive, c.state.figure), roads_, otherVehicles_);
            cmd.buttons = action.command.buttons;
            cmd.steer = action.command.steer; // (a computer player steers by the amount it wants, not by keys)
            if (action.lost) { // it does not find back by itself: onto the road, standing (a jump for the clients)
                c.state.feet = action.backAt;
                c.state.yaw = action.backYaw;
                c.state.velForward = c.state.velRight = c.state.velY = 0;
                c.state.steer = 0;
                c.state.onGround = true;
                ++c.life.lives;
                serverLog("Computer player {} is put back on the road at ({:.0f}, {:.0f})", c.name, action.backAt.x, action.backAt.z);
            }
            // (a vehicle right in front of it: what it does now and then, it does sooner)
            cmd.actions = pressBotActions(c, style, obstacles, now, action.wantsAction, cmd);
        } else if (NpcAction fight = fightAsBot(c, obstacles, now);
                   fight.attackTarget >= 0 || fight.attackStructure || fight.command.buttons || fight.chasing >= 0) {
            // A character that fights from afar (its line "bot"): aim at the one it goes for and press the action
            // while it sees them - the same action a human presses, so the same rules decide what it does
            if (const int shot = style.botAction.empty() ? -1 : style.actionIndex(style.botAction);
                shot >= 0 && fight.chasing >= 0 && c.life.alive()) {
                const Client& target = clients_[(size_t)fight.chasing];
                const Vec3 eyes = c.state.feet + Vec3{0, raceDef(c.race).eyeHeight - 0.15f, 0};
                const Vec3 chest = target.state.feet + Vec3{0, kBotAimHeight, 0};
                const bool sees = firstObstacleAlong(obstacles, eyes, chest) >= 0.999f;
                // A step to the side only where it can stand (not over the edge of a gallery or into an abyss)
                const Vec3 right{std::cos(c.state.yaw) * kBotStrafeLook, 0, std::sin(c.state.yaw) * kBotStrafeLook};
                const bool rightFree = walkGrid_.canStand(c.state.feet + right);
                const bool leftFree = walkGrid_.canStand(c.state.feet - right);
                const Vec3 behind{std::sin(c.state.yaw) * kBotStrafeLook, 0, -std::cos(c.state.yaw) * kBotStrafeLook};
                const bool backFree = walkGrid_.canStand(c.state.feet - behind);
                if (aimNpc(c.brain, c.state, eyes, chest, sees, style.botRange, kBotPressSeconds, rng_.uniform(),
                           rng_.uniform(), leftFree, rightFree, backFree, fight))
                    cmd.actions = 1u << shot;
            }
            cmd.buttons = fight.command.buttons;
            cmd.yaw = fight.command.yaw;
            cmd.pitch = fight.command.pitch;
            cmd.actions |= pressBotActions(c, style, obstacles, now, false, cmd);
            keepOffEdges(c, cmd);
            applyKnockback(c.state.feet, c.knock, kTickDt);
            stepClient(c, cmd, obstacles);
            if (fight.attackTarget >= 0) handleAttack(c, fight.attackTarget, now); // the same rules as for players
            Structure* blocker = fight.attackStructure ? structureById(fight.attackStructure) : nullptr;
            if (blocker && c.swingCredit >= 1.0f) {
                // A blow of its weapon at what blocks the way (the damage of a blow at a player: attackDamage)
                c.swingCredit -= 1.0f;
                ++c.chops; // (the others see the swing)
                hitStructure(*blocker, attackDamage(c.inventory.equipment(), vitalsOf(c)), 0);
            }
            continue;
        } else if (c.life.alive()) { // nobody to go for: it still does what needs nobody (heal, a horn)
            cmd.actions = pressBotActions(c, style, obstacles, now, false, cmd);
        }
        stepClient(c, cmd, obstacles);
    }
}

ActionBits Server::pressBotActions(Client& c, const CharacterStyle& style, const MoveObstacles& obstacles, double now,
                                 bool sooner, PlayerCommand& cmd) {
    constexpr double kSoonerSeconds = 3.0;
    if (!c.life.alive()) return 0;
    ActionBits pressed = 0;
    const Vec3 eyes = c.state.feet + Vec3{0, raceDef(c.race).eyeHeight - 0.15f, 0};
    // The nearest opponent within reach metres it sees (nullptr: none) - looked for only when an action asks
    auto opponent = [&](float reach) {
        const Client* nearest = nullptr;
        float best = reach;
        for (const Client& o : clients_) {
            if (!o.active || !mayHurt(c, o) || !o.life.vulnerable(now)) continue;
            const Vec3 chest = o.state.feet + Vec3{0, kBotAimHeight, 0};
            if (const float d = length(chest - eyes); d <= best && firstObstacleAlong(obstacles, eyes, chest) >= 0.999f)
                nearest = &o, best = d;
        }
        return nearest;
    };
    for (size_t i = 0; i < style.actions.size() && i < c.botPressAt.size(); ++i) {
        const CharacterAction& action = style.actions[i];
        if (action.bot == BotPress::Never) continue;
        double& at = c.botPressAt[i];
        const bool sometimes = action.bot == BotPress::Sometimes;
        // Pauses differ from press to press, so computer players do not act in step; a rule with a cooldown simply
        // ignores a press that comes too early
        const auto pause = [&] { return sometimes ? action.botValue * rng_.range(0.6f, 1.4f) : rng_.range(1.0f, 2.5f); };
        if (at <= 0) at = now + (sometimes ? pause() : rng_.range(0.3f, 0.9f)); // (the first time: a moment to react)
        // (at most half the pause sooner: the key has to be let go of between two presses)
        if (now < at - (sometimes && sooner ? std::min(kSoonerSeconds, 0.5 * (double)action.botValue) : 0.0)) continue;
        if (action.bot == BotPress::Hurt &&
            (float)c.life.health >= action.botValue * (float)maxHealth(c.inventory.equipment(), vitalsOf(c)))
            continue;
        if (action.bot == BotPress::Near) {
            const Client* target = opponent(action.botValue);
            if (!target) continue;
            const Vec3 to = target->state.feet + Vec3{0, kBotAimHeight, 0} - eyes;
            cmd.yaw = std::atan2(to.x, -to.z); // (forward is sin, -cos)
            cmd.pitch = std::atan2(to.y, std::hypot(to.x, to.z));
        }
        pressed |= (uint16_t)(1u << i);
        at = now + pause();
    }
    return pressed;
}

// A computer player on foot goes for the nearest player it may hurt (rules/NpcAi.h: run, sprint when far, strike in
// reach); with nobody known it roams the spawn points (Server::fightAsBot). Home: the camp of its side, without sides
// the start place
// Who a player fights with and against: the team the rules gave it, else its faction; alone (-1) a team of its own
int Server::teamOf(const Client& c) const {
    if (c.team < 0) return 2000 + (int)(&c - clients_.data());
    return c.team > 0 ? 1000 + c.team : (int)c.faction;
}

// Whether a may hurt b with a blow (and counts as b's opponent): another team
bool Server::mayHurt(const Client& a, const Client& b) const { return &a != &b && teamOf(a) != teamOf(b); }

// What a computer player perceives, a few times per second (staggered over the computer players): the opponents it
// sees (nothing in the way between its eyes and their chest, up to traits.sight), those it hears (a shot or a blow up
// to traits.hearShot, steps up to traits.hearSteps) and the one who just hurt it
void Server::senseAsBot(Client& c, const MoveObstacles& obstacles, double now) {
    if (c.senses.size() != clients_.size()) c.senses.assign(clients_.size(), {});
    const size_t self = (size_t)(&c - clients_.data());
    if ((tick_ + self) % kBotSenseTicks != 0) return;
    const Vec3 eyes = c.state.feet + Vec3{0, raceDef(c.race).eyeHeight - 0.15f, 0};
    for (size_t i = 0; i < clients_.size(); ++i) {
        const Client& o = clients_[i];
        if (!o.active || !mayHurt(c, o) || !o.life.alive()) continue;
        const Vec3 chest = o.state.feet + Vec3{0, kBotAimHeight, 0};
        const float d = length(chest - eyes);
        const bool hurtBy = c.life.lastAttacker == i && now - c.life.lastHurtAt < 0.5;
        const NpcTraits& t = c.traits;
        const bool hears = d < t.hearSteps || (d < t.hearShot && now - o.lastNoiseAt < 0.5);
        const bool sees = d < t.sight && firstObstacleAlong(obstacles, eyes, chest) >= 0.999f;
        if (hurtBy || hears || sees) c.senses[i] = {now, o.state.feet};
    }
}

// A computer player on a map of shapes never walks over an edge into an abyss (its way avoids them; walking straight
// on - no way found, a target in the air - or keys that point a little past its way, it stops in front of one: first
// only the keys of one axis - forward/back or the side - that keep it on the map, else none)
void Server::keepOffEdges(const Client& c, PlayerCommand& cmd) const {
    constexpr uint8_t kAlong = kButtonForward | kButtonBack, kSide = kButtonLeft | kButtonRight;
    if (walkGrid_.empty() || !c.state.onGround || !(cmd.buttons & (kAlong | kSide))) return;
    const float s = std::sin(cmd.yaw), co = std::cos(cmd.yaw);
    const auto safe = [&](uint8_t keys) { // (forward: sin, -cos; right: cos, sin)
        const float forward = (keys & kButtonForward ? 1.0f : 0.0f) - (keys & kButtonBack ? 1.0f : 0.0f);
        const float right = (keys & kButtonRight ? 1.0f : 0.0f) - (keys & kButtonLeft ? 1.0f : 0.0f);
        const Vec3  step{forward * s + right * co, 0, -forward * co + right * s};
        const float n = std::hypot(step.x, step.z);
        return n < 1e-3f || walkGrid_.canWalkOnto(c.state.feet + step * (kBotEdgeLook / n));
    };
    const uint8_t moving = cmd.buttons & (kAlong | kSide);
    if (safe(moving)) return;
    cmd.buttons &= (uint8_t)~(kAlong | kSide | kButtonSprint | kButtonJump);
    for (const uint8_t keys : {(uint8_t)(moving & kAlong), (uint8_t)(moving & kSide)})
        if (keys && keys != moving && safe(keys)) {
            cmd.buttons |= keys;
            return;
        }
}

void Server::newBotLife(Client& c) {
    const NpcTraits& t = c.traits;
    c.brain.keepShare = std::min(t.keepFrom, t.keepTo) + rng_.uniform() * std::abs(t.keepTo - t.keepFrom);
    c.brain.aimSpread = t.aimSpread;
    c.senses.clear();     // (a new life: it knows nobody yet)
    c.roamUntil = -1;
}

NpcAction Server::fightAsBot(Client& c, const MoveObstacles& obstacles, double now) {
    // Its opponents: anyone of another team (humans, and other computer players if the rules put them apart) - but
    // only those it perceives (where they are now) or still remembers (where it saw or heard them last)
    senseAsBot(c, obstacles, now);
    std::vector<NpcTarget> enemies;
    for (size_t i = 0; i < clients_.size(); ++i) {
        const Client& o = clients_[i];
        if (!o.active || !mayHurt(c, o) || !o.life.vulnerable(now)) continue;
        const double since = now - c.senses[i].at;
        if (since < kBotSenseTicks * kTickDt + 0.05) enemies.push_back({(uint8_t)i, o.state.feet}); // (following it)
        else if (since < c.traits.memory) enemies.push_back({(uint8_t)i, c.senses[i].feet});      // where it was
    }
    // Nobody known: it roams - from spawn point to spawn point of the map (its camp, without any). Also when there is
    // nobody to hurt at all (everyone dead, waiting to come back, or not there): it cannot know that and searches
    Vec3 home = project_.hasFactions() ? factionCamp(world_, c.faction) : start_;
    if (const std::vector<MapPlaces::Spawn>& spawns = world_.places().spawns; enemies.empty() && !spawns.empty()) {
        const float left = std::hypot(c.roamGoal.x - c.state.feet.x, c.roamGoal.z - c.state.feet.z);
        if (left < c.roamNearest - 0.5f) c.roamNearest = left, c.roamCloserAt = now;
        if (c.roamUntil < now || left < kBotRoamReached || now - c.roamCloserAt > kBotRoamStuck) {
            const MapPlaces::Spawn& s = spawns[std::min((size_t)(rng_.uniform() * (float)spawns.size()), spawns.size() - 1)];
            c.roamGoal = {s.x, s.y, s.z};
            c.roamUntil = now + kBotRoamSeconds;
            c.roamNearest = std::hypot(s.x - c.state.feet.x, s.z - c.state.feet.z);
            c.roamCloserAt = now;
        }
        home = c.roamGoal;
    }
    // A remembered place reached and nobody there: forgotten
    for (const NpcTarget& e : enemies)
        if (Client::Sense& sense = c.senses[e.id]; now - sense.at >= kBotSenseTicks * kTickDt + 0.05 &&
                                                   std::hypot(sense.feet.x - c.state.feet.x, sense.feet.z - c.state.feet.z) < kBotForgetReach)
            sense.at = -100;
    // Near structures (walls, buildings) the way around them: a flow field to its goal (one Dijkstra over the grid
    // around them, about 0.5 ms), built anew when the goal has moved a few meters or a second has passed - for one
    // computer player per tick at most, and only while structures and the goal are near (farther: straight on)
    const FlowField* way = nullptr;
    const NpcTarget* target = nearestNpcTarget(c.state, enemies);
    const Vec3 goal = target ? target->feet : home;
    const auto near = [&](const Vec3& a, float meters) {
        return std::abs(a.x - c.state.feet.x) < meters && std::abs(a.z - c.state.feet.z) < meters;
    };
    if (near(goal, kBotWayGoal) && std::ranges::any_of(structures_, [&](const Structure& s) {
            return near(s.position, kBotWayNear);
        })) {
        const Vec3 moved{goal.x - c.wayGoal.x, 0, goal.z - c.wayGoal.z};
        const bool stale = c.wayAt < 0 || now - c.wayAt > kBotWaySeconds || length(moved) > kBotWayMeters;
        if (stale && botWayTick_ != tick_) {
            c.way.build(world_, structureViews(), structureDefs_, goal, 1.0f, 0, kBotWayMargin);
            c.wayGoal = goal;
            c.wayAt = now;
            botWayTick_ = tick_;
        }
        if (c.wayAt >= 0) way = &c.way;
    }
    // On a map of shapes (halls, stairs, galleries): its way over the places to stand, planned anew now and then -
    // for one computer player per tick at most (like the flow field above)
    const Vec3* waypoint = nullptr;
    if (!walkGrid_.empty() && !way) {
        const Vec3 moved{goal.x - c.walkGoal.x, goal.y - c.walkGoal.y, goal.z - c.walkGoal.z};
        const bool stale = c.walkPlannedAt < 0 || now - c.walkPlannedAt > kBotWalkSeconds || length(moved) > kBotWalkMeters;
        if (stale && botWayTick_ != tick_) {
            // No way there (a spot nobody reaches, the goal in the air): roaming, it picks another spawn point;
            // going for somebody, it walks straight on - the edge guard in updateBots keeps it out of an abyss
            if (!walkGrid_.findWay(c.state.feet, goal, c.walk)) {
                c.walk.clear();
                if (!target) c.roamUntil = -1;
            }
            c.walkAt = 0;
            c.walkGoal = goal;
            c.walkPlannedAt = now;
            botWayTick_ = tick_;
        }
        while (c.walkAt < c.walk.size() && std::hypot(c.walk[c.walkAt].x - c.state.feet.x, c.walk[c.walkAt].z - c.state.feet.z) <
                                               kBotWalkReached)
            ++c.walkAt;
        if (c.walkAt < c.walk.size()) waypoint = &c.walk[c.walkAt];
    }
    NpcAction action = thinkNpc(c.brain, c.state, home, enemies, swingSeconds(c.inventory.equipment(), vitalsOf(c)),
                                npcsPaused_ || !c.life.alive(), way, waypoint, vitalsOf(c).blowReach);
    if (!c.life.alive()) action.command.buttons = 0, action.attackTarget = -1;
    return action;
}

void Server::loadFelled(double now) {
    const auto felled = store_.loadFelled(world_.trees().size());
    for (const Felling::FelledTree& f : felled) felling_.restoreFelled(f.tree, f.regrowIn, now);
    if (!felled.empty()) serverLog("Plants: {} felled ones loaded", felled.size());
}

bool Server::saveFelled(double now) {
    std::string error;
    if (store_.saveFelled(felling_.felledTrees(now), world_.trees().size(), error)) return true;
    serverLog("ERROR saving the felled plants: {}", error);
    return false;
}

bool Server::saveClock() {
    std::string error;
    if (store_.saveClock(clock_, error)) return true;
    serverLog("ERROR saving the time of day: {}", error);
    return false;
}

void Server::sendFelling(double now) {
    fellingDirty_ = false;
    std::vector<uint16_t> felled;
    std::vector<Felling::Damage> damaged;
    std::vector<Felling::Fall> falls;
    std::vector<Felling::BilletPile> billets;
    felling_.exportState(now, felled, damaged, falls, billets);

    // Split into ranges that each fit into one packet (usually one is enough for all trees): extend a range until one
    // of the lists would be full, then start the new one at the next tree
    const uint16_t count = (uint16_t)felling_.size();
    size_t f = 0, d = 0, l = 0, b = 0;
    uint16_t first = 0;
    while (true) {
        FellingMsg msg{.revision = felling_.revision(), .treeCount = count, .first = first, .end = count};
        auto take = [&](auto& from, size_t& at, auto& to, size_t limit, auto treeOf) {
            while (at < from.size() && to.size() < limit && treeOf(from[at]) < msg.end) to.push_back(from[at++]);
            if (at < from.size() && to.size() == limit) msg.end = std::min<uint16_t>(msg.end, treeOf(from[at]));
        };
        take(felled, f, msg.felled, kFelledPerMsg, [](uint16_t t) { return t; });
        take(damaged, d, msg.damaged, kDamagedPerMsg, [](const Felling::Damage& x) { return x.tree; });
        take(falls, l, msg.falls, kFallsPerMsg, [](const Felling::Fall& x) { return x.tree; });
        take(billets, b, msg.billets, kPilesPerMsg, [](const Felling::BilletPile& x) { return x.tree; });
        // What lies behind the (possibly shortened) end belongs in the next message
        auto trim = [&](auto& list, size_t& at, auto treeOf) {
            while (!list.empty() && treeOf(list.back()) >= msg.end) {
                list.pop_back();
                --at;
            }
        };
        trim(msg.felled, f, [](uint16_t t) { return t; });
        trim(msg.damaged, d, [](const Felling::Damage& x) { return x.tree; });
        trim(msg.falls, l, [](const Felling::Fall& x) { return x.tree; });
        trim(msg.billets, b, [](const Felling::BilletPile& x) { return x.tree; });
        sendToAll(msg);
        if (msg.end >= count) break;
        first = msg.end;
    }
}

void Server::tick(double now) {
    SlowPart part("server: a tick"); // (a rule that works too long holds up all players)
    ++tick_;
    for (Client& c : clients_)
        if (c.active) applyStyle(c);
    clock_.advance(kTickDt);
    advanceClouds(clock_, (double)tick_ / kTickRate, world_.seed(), kTickDt); // clouds move with the wind
    // Felled trunks: from the impact on Jolt computes (bounce, roll, bump into trees, rocks and structures)
    rocks_.clear();
    appendRockColliders(resources_, resourceField_, now, rocks_); // rocks and ore veins (a match)
    const uint32_t fellingBefore = felling_.revision();
    logPhysics_.step(world_, felling_, now, kTickDt, boxes_, rocks_);
    if (felling_.revision() != fellingBefore) fellingDirty_ = true; // crown broken apart, trees knocked over
    felling_.takeKnocked(knocked_); // go out with the FellingMsg (fall)
    felling_.logs(world_, now, logs_);
    logs_.insert(logs_.end(), rocks_.begin(), rocks_.end());

    if (activeCount() == 0 && botCount() > 0) setBots(0, {}, now); // nobody they could play with: they leave
    updateMatch(now); // what the rules of the project run: phases, timers, enemies, objects
    if (restartRequested_) { // a rule asked for a new match (node "Start a new match")
        restartRequested_ = false;
        resetMatch(now);
    }
    // A project with computer opponents ("opponents N"): so many computer players join with the first human - after
    // that the rules decide how many there are ("Set computer players"); when the last human leaves they leave too
    if (activeCount() == 0) opponentsJoined_ = false;
    else if (project_.opponents > 0 && !opponentsJoined_) {
        opponentsJoined_ = true;
        if (botCount() < project_.opponents) setBots(project_.opponents, {}, now);
    }
    if (props_.size() > 0) updateProps(); // loose objects of the map: after the figures moved
    for (Client& c : clients_) {
        if (!c.active) continue;
        if (c.bot) { // no connection: only blows and health
            c.swingCredit = std::min(c.swingCredit + kTickDt / (swingSeconds(c.inventory.equipment(), vitalsOf(c)) * 0.85f), 2.0f);
            updateLife(c, now);
            continue;
        }
        c.credit = std::min(c.credit + 1.0f, kMaxCredit);
        // The budget for blows grows with the speed of the equipment (some slack for fluctuating packets)
        c.swingCredit = std::min(c.swingCredit + kTickDt / (swingSeconds(c.inventory.equipment(), vitalsOf(c)) * 0.85f), 2.0f);
        updateLife(c, now);
        if (now - c.lastHeard > (c.playing ? kClientTimeout : kLoadingTimeout)) dropClient(c, trKey("Timeout"), true);
    }
    if (tick_ % kTickRate == 0 && felling_.update(now)) fellingDirty_ = true; // regrowth

    // Inventory: immediately after changes, otherwise every second to be safe (packets can get lost)
    for (Client& c : clients_)
        if (c.connected() && (c.inventoryDirty || tick_ % kPlayerListInterval == kPlayerListInterval / 2))
            sendInventory(c);

    const bool screenGame = world_.settings().empty && !scene_;
    if (tick_ % (screenGame ? kScreenSnapshotInterval : kSnapshotInterval) == 0) sendSnapshots(now);
    sendChat(now);
    updateAi(now);
    if (tick_ % kAutosaveInterval == 0) {
        saveAll(now);
        saveFelled(now);
        saveClock();
        saveMatch();
    }
    if (playerListDirty_ || tick_ % kPlayerListInterval == 0) sendPlayerList();
    // (a world without trees - a game of screens, a map without any - has none to tell of)
    if (felling_.size() > 0 && (fellingDirty_ || tick_ % kPlayerListInterval == kPlayerListInterval / 4)) sendFelling(now);
    sendGround();
    // Trunks: moving ones 20/s, all lying ones 2/s (packets can get lost; a sleeping one does not change)
    if (!logPhysics_.empty()) {
        if (tick_ % 30 == 7) sendLogs(true, now);
        else if (tick_ % 3 == 0) sendLogs(false, now);
    }
}

// Loose objects (world/PropPhysics.h): one step with every living figure as a mover (vehicles as a box of their body),
// then the poses – moving ones 20/s (and once more when they come to rest), all of them every second
void Server::updateProps() {
    propMovers_.clear();
    for (const Client& c : clients_) {
        if (!c.active || !c.life.alive()) continue;
        const DriveRules* style = styles_.character(c.character).driveRules();
        const DriveRules  drive = style ? vehicleRules(*style, c.state.figure) : DriveRules{};
        propMovers_.push_back({.id = (uint32_t)(&c - clients_.data()), .feet = c.state.feet,
                               .radius = style ? drive.bodyRadius : kPlayerRadius, .height = style ? 1.4f : 1.8f,
                               .yaw = c.state.yaw, .halfLength = style ? drive.bodyLength * 0.5f : 0.0f});
    }
    for (const Monster& m : monsters_) // (with its own body: in 2D a crate stops where its picture does)
        if (m.life.alive())
            propMovers_.push_back({.id = 0x10000u + m.id, .feet = m.state.feet, .radius = defOf(m).radius,
                                   .height = defOf(m).height});
    props_.step(propMovers_, kTickDt, true);
    crateTops_.clear();
    props_.standTops(crateTops_); // (the figures stand on them in the next tick, as the client's prediction does)

    const bool all = tick_ % kTickRate == 23;
    if (!all && tick_ % 3 != 0) return;
    propsMoving_.resize(props_.size(), 0);
    PropsMsg msg;
    for (size_t i = 0; i < props_.size(); ++i) {
        const bool moving = props_.moving(i);
        if (!all && !moving && !propsMoving_[i]) continue;
        propsMoving_[i] = moving ? 1 : 0;
        const PropPose pose = props_.pose(i);
        msg.props.push_back({(uint16_t)i, pose.position, pose.rotation, pose.velocity, pose.spin});
        if (msg.props.size() == kPropsPerMsg) {
            sendToAll(msg);
            msg.props.clear();
        }
    }
    if (!msg.props.empty()) sendToAll(msg);
}

void Server::sendLogs(bool all, double now) {
    // What: moving ones (20/s) or all (2/s, packets can get lost; a sleeping one does not change)
    std::vector<uint16_t> movingLogs;
    std::vector<std::pair<uint16_t, int>> movingBillets;
    logPhysics_.movingLogs(movingLogs);
    logPhysics_.movingBillets(movingBillets);
    std::vector<std::pair<uint16_t, int>> billets;
    if (all) {
        felling_.lyingLogs(now, logScratch_);
        std::vector<Felling::BilletPile> piles;
        felling_.piles(piles);
        for (const Felling::BilletPile& p : piles)
            for (int i = 0; i < kMaxBillets; ++i)
                if (p.mask & (1u << i)) billets.push_back({p.tree, i});
    } else {
        logScratch_ = movingLogs;
        billets = movingBillets;
    }
    if (logScratch_.empty() && billets.empty()) return;

    // Position relative to the foot point of the tree in cm, rotation times 32767
    auto pack = [&](uint16_t tree, const LogPose& pose, int16_t base[3], int16_t turn[4]) {
        const Tree& t = world_.trees()[tree];
        const Vec3 d = pose.base - Vec3{t.x, t.y, t.z};
        const float rel[3] = {d.x, d.y, d.z};
        for (int k = 0; k < 3; ++k) base[k] = (int16_t)std::clamp(std::lround(rel[k] * 100.0f), -32767l, 32767l);
        const float q[4] = {pose.turn.x, pose.turn.y, pose.turn.z, pose.turn.w};
        for (int k = 0; k < 4; ++k) turn[k] = (int16_t)std::clamp(std::lround(q[k] * 32767.0f), -32767l, 32767l);
    };
    LogsMsg msg;
    auto flush = [&] {
        if (!msg.logs.empty() || !msg.billets.empty()) sendToAll(msg);
        msg.logs.clear();
        msg.billets.clear();
    };
    for (uint16_t tree : logScratch_) {
        LogPose pose;
        if (!felling_.logPose(tree, pose)) continue;
        LogState s{.tree = tree};
        pack(tree, pose, s.base, s.turn);
        s.moving = std::binary_search(movingLogs.begin(), movingLogs.end(), tree);
        msg.logs.push_back(s);
        if ((int)msg.logs.size() == kLogsPerMsg) flush();
    }
    for (const auto& [tree, index] : billets) {
        LogPose pose;
        if (!felling_.billetPose(tree, index, pose)) continue;
        BilletState s{.tree = tree, .index = (uint8_t)index};
        pack(tree, pose, s.base, s.turn);
        s.moving = std::binary_search(movingBillets.begin(), movingBillets.end(), std::pair<uint16_t, int>{tree, index});
        msg.billets.push_back(s);
        if ((int)msg.billets.size() == kBilletsPerMsg) flush();
    }
    flush();
}

void Server::sendTemplates(double now) {
    if (templateChanges_.empty()) return;
    for (Client& c : clients_) {
        if (!c.connected() || !c.playing || c.templatesKnown >= templateRevision_ || now - c.templatesSentAt < 0.2) continue;
        TemplatesMsg msg;
        int bytes = 0;
        for (const ChangedValue& changed : templateChanges_) {
            if (changed.revision <= c.templatesKnown) continue;
            const AssetTemplate& t = project_.templates[changed.index];
            const TemplateProperty* p = t.find(changed.property);
            TemplatesMsg::Value value{changed.index, changed.property, p ? p->value : 0, p ? p->text : std::string()};
            if (bytes + value.bytes() > kMaxTemplatesBytes) break; // (the rest when it has these)
            bytes += value.bytes();
            msg.revision = changed.revision;
            msg.values.push_back(std::move(value));
        }
        c.templatesSentAt = now;
        send(c, msg);
    }
}

void Server::sendSnapshots(double now) {
    sendTemplates(now);
    for (Client& c : clients_) // a spawn in this tick replaced the state: character and camera go along anyway
        if (c.active) applyStyle(c);
    // Signals of the rules (camera graph of a client): the open ones with every snapshot, each five times
    for (Client& c : clients_) {
        if (!c.active || c.signals.empty()) continue;
        SignalMsg msg;
        for (Client::Signal& s : c.signals) {
            if ((int)msg.signals.size() == kSignalsPerMsg) break; // the rest with the next snapshot
            msg.signals.push_back(s.signal);
            --s.sendsLeft;
        }
        send(c, msg);
        std::erase_if(c.signals, [](const Client::Signal& s) { return s.sendsLeft <= 0; });
    }
    SnapshotMsg snapshot{.serverTick = tick_, .clock = clock_};
    for (size_t i = 0; i < clients_.size(); ++i)
        if (const Client& c = clients_[i]; c.active)
            snapshot.players.push_back({.id = (uint8_t)i,
                                        .state = c.state,
                                        .chops = c.chops,
                                        .health = (uint16_t)c.life.health,
                                        .lives = c.life.lives,
                                        .attacker = c.life.lastAttacker,
                                        .back = c.life.alive() ? (uint8_t)0
                                                : (uint8_t)std::clamp(std::lround((c.life.respawnAt - now) * 10.0), 1L, 255L)});
    if (snapshot.players.empty()) return;

    for (const Client& c : clients_) {
        if (!c.connected()) continue;
        snapshot.ackSequence = c.lastSequence;
        // Subtract the hold time on the server, so the client measures the pure round trip
        snapshot.echoClientTimeMs =
            c.lastClientTimeAt > 0 ? c.lastClientTimeMs + (uint32_t)((now - c.lastClientTimeAt) * 1000.0) : 0;
        send(c, snapshot);
    }
}

void Server::sendPlayerList() {
    playerListDirty_ = false;
    PlayerListMsg list{.npcsPaused = npcsPaused_};
    for (size_t i = 0; i < clients_.size(); ++i) {
        const Client& c = clients_[i];
        if (c.active)
            list.players.push_back({.id = (uint8_t)i, .color = c.color, .race = c.race, .faction = c.faction,
                                    .npc = c.bot, .chosen = c.chosen, .name = c.name,
                                    .equipment = c.inventory.equipment()});
    }
    sendToAll(list);
}

void Server::sendInventory(Client& client) {
    client.inventoryDirty = false;
    send(client, InventoryMsg{
                             .ackAction = client.lastAction,
                             .revision = client.inventoryRevision,
                             .grants = client.inventoryGrants,
                             .inventory = client.inventory,
                         });
}

void Server::dropClient(Client& client, const std::string& reason, bool notify) {
    if (!client.active) return;
    if (client.bot) { // nothing to save, nobody to notify
        client.active = false;
        playerListDirty_ = true;
        serverLog("{} {} disappears ({})", client.bot ? "Computer player" : "NPC", client.name, plainText(reason));
        return;
    }
    savePlayer(client, simulationSeconds());
    if (notify) {
        // The message is unreliable, hence several times
        for (int i = 0; i < 3; ++i) send(client, ServerDisconnectMsg{reason});
    }
    client.active = false;
    playerListDirty_ = true;
    // Format is read by tools/server-ui/server.mjs (player list) – adjust there when changing it
    serverLog("{} left the server ({}) - {}/{} players", client.name, plainText(reason), activeCount(),
              config_.maxPlayers);
    if (config_.exitWhenEmpty && activeCount() == 0) {
        serverLog("The last player has left - the server ends (--exit-when-empty)");
        stop_ = true;
    }
}

bool Server::savePlayer(const Client& client, double now) {
    PlayerRecord record{
        .name = client.name,
        .race = client.race,
        .faction = client.faction,
        .hasPosition = true,
        .feet = client.state.feet,
        .yaw = client.state.yaw,
        .inventory = client.inventory,
        .playSeconds = client.earlierPlaySeconds + (now - client.joinedAt),
        .firstSeen = client.firstSeen,
        .lastSeen = localTimestamp(),
    };
    std::string error;
    if (store_.savePlayer(client.key, record, error)) return true;
    serverLog("ERROR saving {}: {}", client.name, error);
    return false;
}

int Server::saveAll(double now) {
    int saved = 0;
    for (const Client& c : clients_)
        if (c.connected() && savePlayer(c, now)) ++saved;
    return saved;
}

// The world as it is now (a copy that can be played on) and what the server API tells of it. The report is passed on,
// and whoever knows a player's key can play as that player: in the copy the keys are numbers (000...1, 000...2, ...)
void Server::writeReport(const std::filesystem::path& folder, double now) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path inside = fs::weakly_canonical(folder, ec).lexically_relative(fs::weakly_canonical(store_.dir(), ec));
    if (fs::exists(folder / "world", ec) || (!inside.empty() && *inside.begin() != "..")) {
        serverLog("Report: {} has a world already or lies in the world itself, choose another folder", pathToUtf8(folder));
        return;
    }
    adminCommand("save", {}, now);
    fs::create_directories(folder / "world", ec);
    std::map<std::string, std::string> numbers; // key of a player -> what stands for it in the copy
    auto withoutKeys = [&](const std::string& text) {
        std::string out;
        for (size_t i = 0; i < text.size();) {
            size_t end = i;
            while (end < text.size() && isxdigit((unsigned char)text[end])) ++end;
            if (const std::string word = text.substr(i, end - i); isValidPlayerKey(word))
                out += numbers.try_emplace(word, std::format("{:032}", numbers.size() + 1)).first->second;
            else out += word;
            if (end < text.size()) out += text[end++];
            i = end;
        }
        return out;
    };
    for (fs::recursive_directory_iterator it(store_.dir(), ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code one; // (the lock of the running server cannot be read: left out)
        fs::path to = folder / "world" / fs::relative(it->path(), store_.dir(), one);
        const std::string name = pathToUtf8(it->path().filename());
        const bool ofPlayer = it->path().parent_path().filename() == "players";
        if (it->is_directory(one)) fs::create_directories(to, one);
        else if (ofPlayer || name.starts_with("match.txt")) { // (the only files with keys in them)
            std::ifstream in(it->path(), std::ios::binary);
            const std::string text{std::istreambuf_iterator<char>(in), {}};
            if (ofPlayer) to.replace_filename(withoutKeys(name));
            std::ofstream(to, std::ios::binary) << withoutKeys(text);
        }
        else if (it->path().filename() != "server.lock") fs::copy_file(it->path(), to, fs::copy_options::overwrite_existing, one);
    }
    for (const char* command : {"state", "logic"})
        std::ofstream(folder / (std::string(command) + ".json"), std::ios::binary) << adminCommand(command, {}, now) << "\n";
    serverLog("Report: the world is in {}", pathToUtf8(folder / "world"));
}

void Server::executeConsoleCommands() {
    std::vector<std::string> lines;
    std::vector<TemplateChange> templates;
    {
        std::lock_guard lock(consoleMutex_);
        lines.swap(consoleLines_);
        templates.swap(queuedTemplates_);
    }
    if (std::string problem; !templates.empty() && !changeTemplates(templates, problem)) serverLog("Templates: {}", problem);
    for (const std::string& line : lines) {
        std::istringstream in(line);
        std::string command;
        in >> command;
        std::ranges::transform(command, command.begin(), [](char ch) { return (char)tolower((unsigned char)ch); });
        if (command.empty()) continue;

        if (command == "quit" || command == "exit" || command == "stop") {
            stop_ = true;
        } else if (command == "ai") { // switch the AI in the chat (Claude Code) on or off
            std::string value;
            in >> value;
            if (value == "on" || value == "1") aiAuto_ = true;
            else if (value == "off" || value == "0") {
                aiAuto_ = false;
                aiRunner_.stop();
            }
            serverLog("AI in the chat (Claude Code): {}", aiAuto_ ? "on" : "off");
        } else if (command == "report") { // report FOLDER: what a report of the player needs of the server (F8 in the game)
            std::string folder;
            std::getline(in >> std::ws, folder);
            if (!folder.empty()) writeReport(pathFromUtf8(folder), simulationSeconds());
        } else if (command == "save") {
            saveFelled(simulationSeconds());
            int saved = saveAll(simulationSeconds());
            serverLog("{} save states saved in {}", saved, pathToUtf8(store_.dir()));
        } else if (command == "status" || command == "list") {
            serverLog("{} | port {} | seed {} | {}/{} players", config_.name, config_.port, world_.seed(),
                      activeCount(), config_.maxPlayers);
            serverLog("World: {} | created {} | {} players saved | {} of {} plants felled",
                      pathToUtf8(store_.dir()), store_.info().created, store_.playerCount(),
                      felling_.felledTrees(simulationSeconds()).size(), felling_.size());
            double now = simulationSeconds();
            for (size_t i = 0; i < clients_.size(); ++i) {
                const Client& c = clients_[i];
                if (!c.active) continue;
                logInfo("  [{}] {:<20} {:<7} {:<10} {:<21} position ({:.0f}, {:.0f})  health {}  for {:.0f} s", i,
                        c.name, raceDef(c.race).name, factionDef(c.faction).name, c.address.toString(),
                        c.state.feet.x, c.state.feet.z, c.life.health, now - c.joinedAt);
            }
        } else if (command == "kick") {
            std::string who;
            std::getline(in >> std::ws, who);
            Client* target = nullptr;
            for (size_t i = 0; i < clients_.size(); ++i) {
                Client& c = clients_[i];
                if (c.active && (c.name == who || std::to_string(i) == who)) target = &c;
            }
            if (target) dropClient(*target, trKey("Removed from the server"), true);
            else serverLog("No player \"{}\" found.", who);
        } else if (command == "restart") {
            resetMatch(simulationSeconds()); // the match from the start
        } else if (command == "help" || command == "?") {
            serverLog("Commands: status, save, kick <id|name>, quit, restart - and every command of the server API "
                      "(\"api help\" lists them, e.g. \"spawn 10 0 40\")");
        } else {
            // Everything else is a command of the server API (ServerChat.cpp adminCommands): the console of a
            // dedicated server and test runs of the game (--server) reach all of it the same way
            if (command == "api") in >> command;
            std::string args;
            std::getline(in, args);
            if (const size_t first = args.find_first_not_of(' '); first != std::string::npos) args.erase(0, first);
            else args.clear();
            serverLog("API {}: {}", command, adminCommand(command, args, simulationSeconds()));
        }
    }
}

Server::Client* Server::findClient(const NetAddress& address) {
    for (Client& c : clients_)
        if (c.connected() && c.address == address) return &c;
    return nullptr;
}

int Server::activeCount() const {
    return (int)std::ranges::count_if(clients_, [](const Client& c) { return c.connected(); }); // humans only
}

std::string Server::uniqueName(std::string wanted) const {
    auto taken = [&](const std::string& n) {
        return std::ranges::any_of(clients_, [&](const Client& c) { return c.active && c.name == n; });
    };
    if (!taken(wanted)) return wanted;
    wanted = sanitizeName(wanted, kMaxNameBytes - 5); // room for " (NN)"
    for (int i = 2;; ++i) {
        std::string candidate = sanitizeName(std::format("{} ({})", wanted, i));
        if (!taken(candidate)) return candidate;
    }
}

uint8_t Server::freeColor() const {
    for (int color = 0; color < kPlayerColorCount; ++color)
        if (std::ranges::none_of(clients_, [&](const Client& c) { return c.active && c.color == color; }))
            return (uint8_t)color;
    return (uint8_t)(activeCount() % kPlayerColorCount);
}

void Server::send(const NetAddress& to, const NetAddress& local, const ServerMessage& message) const {
    socket_.send(to, encode(message), &local);
}

void Server::send(const Client& client, const ServerMessage& message) const {
    if (client.bot) return; // (no connection)
    send(client.address, client.localAddress, message);
}

void Server::sendToAll(const ServerMessage& message) const {
    const std::vector<uint8_t> packet = encode(message);
    for (const Client& c : clients_)
        if (c.connected()) socket_.send(c.address, packet, &c.localAddress);
}
