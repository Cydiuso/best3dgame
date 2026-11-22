#include "server/Server.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <format>
#include <fstream>
#include <iterator>
#include <sstream>

#include "core/Log.h"
#include "core/System.h"
#include "net/Content.h"
#include "server/ServerLog.h"
#include "world/Wind.h"

namespace {

constexpr double kClientTimeout = 10.0; // s ohne Paket -> Verbindung gilt als verloren
constexpr float  kMaxCredit = 12.0f;    // höchstens so viele Befehle auf Vorrat (200 ms)
constexpr int    kPlayerListInterval = kTickRate; // jede Sekunde
constexpr int    kAutosaveInterval = 60 * kTickRate; // jede Minute
constexpr float  kChopTolerance = 0.75f; // m mehr Reichweite als beim Client (Verzögerung, Interpolation)
constexpr float  kAttackTolerance = 1.5f; // m, ebenso für Angriffe (das Ziel bewegt sich ja auch)

// Karte der Welt: die Szene, die ihr Projekt nennt (nur Verteidigung – nur dort gelten Projekte)
std::optional<Scene> loadMap(const WorldStore& store) {
    if (!store.settings().defense()) return std::nullopt;
    std::string note;
    const Project project = Project::forName(store.project(), note);
    if (project.map.empty()) return std::nullopt;
    std::string error;
    std::optional<Scene> scene = loadSceneNamed(project.map, error);
    if (!scene)
        serverLog("FEHLER: Die Karte \"{}\" des Projekts \"{}\" lässt sich nicht laden ({}) - es gilt das Tal aus dem Seed",
                  project.map, project.name, error);
    return scene;
}

// Welt aus der Karte bzw. aus Seed und Einstellungen der Welt
World makeWorld(const WorldStore& store, const std::optional<Scene>& scene) {
    if (scene) return std::move(*scene->makeWorld(store.settings()));
    return World(store.seed(), store.settings());
}

} // namespace

Server::Server(const ServerConfig& config, WorldStore& store)
    : config_(config),
      store_(store),
      scene_(loadMap(store)),
      world_(makeWorld(store, scene_)),
      clients_((size_t)std::clamp(config.maxPlayers, 1, kMaxPlayers)),
      rng_((uint64_t)std::chrono::steady_clock::now().time_since_epoch().count()) {
    kiAuto_ = config.ki;
    config_.maxPlayers = (int)clients_.size();
    forest_.reset(world_.trees().size());
}

void Server::queueConsoleLine(std::string line) {
    std::lock_guard lock(consoleMutex_);
    consoleLines_.push_back(std::move(line));
}

bool Server::open(std::string& error) { return socket_.isOpen() || socket_.open(config_.port, error); }

int Server::run() {
    std::string error;
    if (!open(error)) {
        logInfo("FEHLER: {}", error);
        return 1;
    }
    // Format wird von tools/server-ui/server.mjs gelesen ("Server bereit") – bei Änderungen dort anpassen
    serverLog("\"{}\" läuft auf UDP-Port {} | Seed {} | max. {} Spieler", config_.name, config_.port, world_.seed(),
              config_.maxPlayers);
    serverLog("Welt: {} ({} Spieler gespeichert)", pathToUtf8(store_.dir()), store_.playerCount());
    if (scene_) {
        const MapPlaces& places = world_.places();
        serverLog("Karte: Szene \"{}\" ({}), {} Objekte: {} Bäume, {} Spawnpunkte, {} Gegnerdörfer, Nexus {}",
                  scene_->name,
                  scene_->terrainMode == Scene::TerrainMode::Custom
                      ? std::format("eigene Karte ±{:.0f} m, Gebiet {:.0f} m", scene_->grid->halfSize,
                                    areaRadius(world_.settings()))
                      : std::string("Tal aus ihrem Seed"),
                  scene_->entities.size(), world_.trees().size(), places.spawns.size(), places.villages.size(),
                  places.nexus ? std::format("bei ({:.0f}, {:.0f})", places.nexus->x, places.nexus->z)
                               : std::string("nicht gesetzt"));
    }
    loadForest(nowSeconds());
    const bool newClock = !store_.hasClock();
    clock_ = store_.loadClock();
    if (scene_ && newClock) clock_ = clockAtHours(scene_->hours, clock_.moonPhase, clock_); // neue Welt: Uhrzeit der Szene
    if (defenseMode()) loadDefense();
    if (config_.consoleHelp)
        serverLog("Befehle: status, save, kick <id|name>, quit{}   (Strg+C beendet ebenfalls)",
                  defenseMode() ? ", neustart (Verteidigung von vorn)" : "");

    double nextTick = nowSeconds();
    while (!stop_) {
        double now = nowSeconds();
        int waitMs = (int)((nextTick - now) * 1000.0);
        if (waitMs > 0) socket_.waitReadable(waitMs); // wacht bei eingehenden Paketen sofort auf

        now = nowSeconds();
        receivePackets(now);
        executeConsoleCommands();

        if (now - nextTick > 0.25) nextTick = now; // hinterher (z. B. angehalten): nicht nachholen
        while (now >= nextTick) {
            tick(now);
            nextTick += kTickDt;
        }
    }

    serverLog("Server wird beendet.");
    if (defenseMode()) {
        const LogicVm::Stats& stats = logic_.stats();
        serverLog("Logik: {} Ereignisse, {} Anweisungen, {:.3f} ms insgesamt{}", stats.events, stats.instructions,
                  stats.seconds * 1000.0, stats.aborted ? std::format(", {} abgebrochen", stats.aborted) : std::string());
    }
    saveForest(nowSeconds());
    saveClock();
    if (defenseMode()) saveDefense();
    int saved = 0;
    for (Client& c : clients_) {
        if (!c.active) continue;
        saved += c.npc ? 0 : 1;
        dropClient(c, config_.shutdownMessage, true); // speichert
    }
    serverLog("{} Spielstände gespeichert in {}", saved, pathToUtf8(store_.dir()));
    return 0;
}

void Server::receivePackets(double now) {
    uint8_t buffer[2048];
    NetAddress from, local;
    for (int n; (n = socket_.receive(from, buffer, &local)) >= 0;) {
        if (handleAdminPacket(from, local, std::span(buffer, (size_t)n), now)) continue; // KI des Hosts (ServerChat.cpp)
        auto message = decodeClientMessage(std::span(buffer, (size_t)n));
        if (!message) continue;

        if (auto* connect = std::get_if<ConnectMsg>(&*message)) {
            handleConnect(from, local, *connect, now);
            continue;
        }

        Client* client = findClient(from);
        if (!client) {
            // z. B. nach einem Neustart des Servers: Client sofort informieren statt ihn warten zu lassen
            if (std::holds_alternative<InputMsg>(*message))
                send(from, local, ServerDisconnectMsg{"Nicht (mehr) mit dem Server verbunden."});
            continue;
        }
        client->lastHeard = now;
        client->localAddress = local;

        if (auto* input = std::get_if<InputMsg>(&*message)) {
            handleInput(*client, *input, now);
        } else if (auto* chat = std::get_if<ChatSendMsg>(&*message)) {
            handleChat(*client, *chat, now);
        } else if (auto* request = std::get_if<ContentRequestMsg>(&*message)) {
            sendContent(*client, *request);
        } else if (std::holds_alternative<ClientDisconnectMsg>(*message)) {
            dropClient(*client, "hat das Spiel verlassen", false);
        }
    }
}

void Server::handleConnect(const NetAddress& from, const NetAddress& local, const ConnectMsg& msg, double now) {
    if (msg.version != kProtocolVersion) {
        send(from, local, RejectMsg{std::format("Falsche Version: Server hat Protokoll {}, Client {}.", kProtocolVersion,
                                         msg.version)});
        return;
    }

    if (!isValidPlayerKey(msg.playerKey)) {
        send(from, local, RejectMsg{"Ungültiger Spielerschlüssel."});
        return;
    }

    if (Client* existing = findClient(from)) {
        if (existing->nonce == msg.nonce) { // Welcome ging verloren -> erneut schicken
            existing->lastHeard = now;
            existing->localAddress = local;
            send(*existing, welcomeFor(*existing, (uint8_t)(existing - clients_.data())));
            return;
        }
        dropClient(*existing, "hat sich neu verbunden", false); // neuer Versuch von derselben Adresse
    }
    // Derselbe Spieler ist schon da (anderer Rechner oder alte Verbindung nach Absturz): die alte ersetzen
    for (Client& other : clients_)
        if (other.active && other.key == msg.playerKey)
            dropClient(other, "Mit diesem Spieler hat sich jemand an anderer Stelle angemeldet.", true);

    auto slot = std::ranges::find_if(clients_, [](const Client& c) { return !c.active; });
    if (slot == clients_.end()) { // ein Mensch geht vor: der NPC macht Platz
        slot = std::ranges::find_if(clients_, [](const Client& c) { return c.npc; });
        if (slot != clients_.end()) dropClient(*slot, "Platz für einen Spieler", false);
    }
    if (slot == clients_.end()) {
        send(from, local, RejectMsg{std::format("Der Server ist voll ({}/{} Spieler).", config_.maxPlayers, config_.maxPlayers)});
        serverLog("Verbindung von {} abgelehnt: Server voll", from.toString());
        return;
    }

    const uint8_t id = (uint8_t)(slot - clients_.begin());
    std::string name = sanitizeName(msg.name);
    if (name.empty()) name = std::format("Spieler {}", id + 1);

    // Spielstand laden (falls der Spieler schon einmal hier war)
    const std::optional<PlayerRecord> record = store_.loadPlayer(msg.playerKey);

    // Verteidigung: alle Spieler gehören zu einer Fraktion (Koop)
    const Faction faction = defenseMode() ? Faction::Grove : msg.faction;
    // Startpunkt: gespeicherte Position (nur bei gleicher Fraktion), sonst das Lager der Fraktion bzw. der Nexus
    PlayerState spawn;
    const bool sameFaction = record && record->faction == faction;
    if (msg.wantsSpawn || (record && record->hasPosition && sameFaction)) {
        const float x = msg.wantsSpawn ? msg.spawnX : record->feet.x;
        const float z = msg.wantsSpawn ? msg.spawnZ : record->feet.z;
        Vec3 p{x, 0, z};
        world_.resolveCollision(p, 0.5f);
        if (defenseMode()) clampToArea(world_.settings(), p.x, p.z);
        spawn = spawnPlayerState(world_, p.x, p.z, msg.wantsSpawn ? msg.spawnYaw : record->yaw);
    } else {
        spawn = defenseMode() ? nexusSpawn() : campSpawn(faction);
    }

    Client& c = *slot;
    c = Client{}; // vor freeColor/uniqueName noch inaktiv, zählt also nicht mit
    c.color = freeColor();
    c.name = uniqueName(name);
    c.active = true;
    c.address = from;
    c.localAddress = local;
    c.nonce = msg.nonce;
    c.state = spawn;
    c.credit = 4;
    // Verteidigung: man beginnt ohne Ausrüstung (docs/KONZEPT.md) – erst sammeln, dann herstellen
    c.inventory = record ? record->inventory : defenseMode() ? Inventory{} : starterInventory();
    c.inventoryDirty = true;
    c.key = msg.playerKey;
    // Die Rasse gehört zum Spielstand: wer schon einmal hier war, bleibt, was er war
    c.race = record ? record->race : msg.race;
    c.faction = faction;
    c.life.health = maxHealth(c.inventory.equipment());
    c.returning = record.has_value();
    c.earlierPlaySeconds = record ? record->playSeconds : 0.0;
    c.firstSeen = record && !record->firstSeen.empty() ? record->firstSeen : localTimestamp();
    c.lastHeard = c.joinedAt = now;
    if (!record) savePlayer(c, now); // neuer Spieler: gleich anlegen
    playerListDirty_ = true;
    forestDirty_ = true; // damit der Neue den Wald gleich richtig sieht

    send(c, welcomeFor(c, id));
    if (defenseMode()) fireLogic(LogicEvent::PlayerJoined, {(double)id});
    // Format wird von tools/server-ui/server.mjs gelesen (Spielerliste, Rasse) – bei Änderungen dort anpassen
    serverLog("{} ({}) ist beigetreten [ID {}] - {}/{} Spieler - {}, {}", c.name, from.toString(), id, activeCount(),
              config_.maxPlayers, raceDef(c.race).name,
              record ? std::format("Spielstand geladen, Position ({:.0f}, {:.0f})", c.state.feet.x, c.state.feet.z)
                     : std::string("neu in dieser Welt"));
    serverLog("{} kämpft für {}", c.name, factionDef(c.faction).name);
}

PlayerState Server::campSpawn(Faction faction) {
    const Vec3 camp = factionCamp(world_, faction);
    const float angle = rng_.range(0.0f, 2.0f * kPi), radius = rng_.range(2.0f, 6.0f);
    Vec3 p{camp.x + std::cos(angle) * radius, 0, camp.z + std::sin(angle) * radius};
    world_.resolveCollision(p, 0.5f);
    // Blick vom Lager zur Weltmitte (dort ist am meisten los)
    const float yaw = std::atan2(-camp.x, camp.z);
    return spawnPlayerState(world_, p.x, p.z, yaw);
}

WelcomeMsg Server::welcomeFor(const Client& client, uint8_t id) const {
    return WelcomeMsg{
        .playerId = id,
        .worldSeed = world_.seed(),     // mit Karte: deren Seed und Landschaft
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
    pack.templates = project_.templatesText();
    pack.rules = playRulesText(project_.play);
    if (scene_) {
        pack.scene = scene_->text();
        const std::span<const uint8_t> heights = scene_->heightBytes();
        pack.heights.assign(heights.begin(), heights.end());
    }
    // Eigene Modelle der Vorlagen (Ordner "modelle" des Projekts). Zu große oder fehlende bleiben weg – die Clients
    // zeichnen dann das eingebaute Modell
    const std::filesystem::path modelDir = projectDirFor(store_.project()) / "modelle";
    size_t room = kMaxContentBytes - std::min<size_t>(kMaxContentBytes, pack.heights.size() + pack.scene.size() + (1u << 20));
    for (const std::string& name : Project::modelFilesOf(project_.templates)) {
        std::ifstream in(modelDir / std::filesystem::path(std::u8string(name.begin(), name.end())), std::ios::binary);
        std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        if (!in || bytes.empty()) {
            serverLog("FEHLER: Modell \"{}\" fehlt in {} - es gilt das eingebaute Modell", name, pathToUtf8(modelDir));
        } else if (bytes.size() > kMaxModelFileBytes || bytes.size() > room) {
            serverLog("FEHLER: Modell \"{}\" ist mit {:.1f} MB zu groß (höchstens {} MB) - es gilt das eingebaute Modell",
                      name, (double)bytes.size() / (1024.0 * 1024.0), kMaxModelFileBytes >> 20);
        } else {
            room -= bytes.size();
            pack.files.push_back({name, std::move(bytes)});
        }
    }
    content_ = packContent(pack);
    contentHash_ = contentHash(content_);
    serverLog("Inhalte für die Clients: {} Vorlagen{}{}, {:.1f} KB", project_.templates.size(),
              pack.files.empty() ? std::string() : std::format(", {} Modelle", pack.files.size()),
              scene_ ? std::format(" und die Karte \"{}\"", scene_->name) : std::string(), (double)content_.size() / 1024.0);
}

void Server::sendContent(const Client& client, const ContentRequestMsg& request) const {
    // Nur was angefordert ist (höchstens kContentChunksPerRequest je Paket, das prüft schon das Protokoll)
    for (uint32_t index = request.first; index < request.first + request.count; ++index) {
        const size_t offset = (size_t)index * kContentChunk;
        if (offset >= content_.size()) break;
        const size_t size = std::min<size_t>(kContentChunk, content_.size() - offset);
        send(client, ContentMsg{index, {content_.begin() + (ptrdiff_t)offset, content_.begin() + (ptrdiff_t)(offset + size)}});
    }
}

void Server::handleInput(Client& client, const InputMsg& msg, double now) {
    if (msg.clientTimeMs - client.lastClientTimeMs < 0x80000000u || client.lastClientTimeAt == 0) {
        client.lastClientTimeMs = msg.clientTimeMs;
        client.lastClientTimeAt = now;
    }

    // Jeder Befehl ist genau ein Tick. Bereits bekannte überspringen, neue der Reihe nach simulieren.
    // Was über das Guthaben hinausgeht, wartet: der Client schickt unbestätigte Befehle ohnehin erneut.
    const MoveObstacles obstacles = obstaclesFor(client); // die anderen stehen während dieser Befehle still
    for (PlayerCommand cmd : msg.commands) {
        if (cmd.sequence == 0 || cmd.sequence - client.lastSequence - 1 >= 0x80000000u) continue; // alt
        if (client.credit < 1.0f) break;
        if (client.life.health <= 0) cmd.buttons = 0; // Tote bewegen sich nicht (der Client sagt das genauso voraus)
        simulatePlayer(client.state, cmd, world_, client.race, obstacles);
        client.lastSequence = cmd.sequence;
        client.credit -= 1.0f;
    }

    handleInventoryActions(client, msg.actions, now);
}

void Server::handleInventoryActions(Client& client, const std::vector<InventoryAction>& actions, double now) {
    // Streng der Reihe nach; Wiederholungen bereits verarbeiteter Aktionen überspringen
    for (const InventoryAction& a : actions) {
        if (a.sequence != client.lastAction + 1) continue;
        client.lastAction = a.sequence;
        client.inventoryDirty = true; // bestätigen, auch wenn die Aktion ungültig war

        if (a.kind == InventoryAction::Kind::Chop) {
            handleChop(client, a.tree, now);
            continue;
        }
        if (a.kind == InventoryAction::Kind::Attack) {
            handleAttack(client, a.target, now);
            continue;
        }
        if (a.kind == InventoryAction::Kind::Vote) {
            if (defenseMode()) handleVote(client, a.to != 0);
            continue;
        }
        if (a.kind == InventoryAction::Kind::HitMonster) {
            if (defenseMode()) handleHitMonster(client, a.tree, now);
            continue;
        }
        if (a.kind == InventoryAction::Kind::DebugDefense) {
            if (defenseMode()) handleDebugDefense(client, a.to, now);
            continue;
        }
        if (a.kind == InventoryAction::Kind::PlaceBed) {
            if (defenseMode()) handlePlaceBed(client, a.posX * 0.1f, a.posZ * 0.1f, (float)(int8_t)a.to / 256.0f * 2.0f * kPi);
            continue;
        }
        if (a.kind == InventoryAction::Kind::PickBillet) {
            handlePickBillet(client, a.tree, a.target);
            continue;
        }
        if (a.kind == InventoryAction::Kind::LieDown) {
            if (defenseMode()) handleLieDown(client);
            continue;
        }
        if (a.kind == InventoryAction::Kind::ChooseFigure) {
            // Nur in der Seitenansicht; die Figur geht mit dem Zustand an alle (Snapshot), die Rasse bleibt
            if (sideRules() && a.to < kSideFigures && client.state.figure != a.to) {
                client.state.figure = a.to;
                serverLog("{} spielt jetzt als {}", client.name, sideCharacter(a.to).name);
            }
            continue;
        }
        if (a.kind == InventoryAction::Kind::Gather || a.kind == InventoryAction::Kind::Mine) {
            if (defenseMode()) handleGather(client, a.tree, a.kind == InventoryAction::Kind::Mine, now);
            continue;
        }
        if (a.kind == InventoryAction::Kind::Build) {
            if (defenseMode() && (a.to & 15) < kPieceKinds)
                handleBuild(client, (PieceKind)(a.to & 15), a.posX, a.posZ, a.to >> 4 & 3);
            continue;
        }
        if (a.kind == InventoryAction::Kind::RemovePiece) {
            if (defenseMode()) handleRemovePiece(client, a.tree);
            continue;
        }
        if (a.kind == InventoryAction::Kind::Craft) {
            if (defenseMode()) handleCraft(client, a.to);
            continue;
        }
        if (a.kind == InventoryAction::Kind::MoveNexus) {
            if (defenseMode()) handleMoveNexus(client, a.posX * 0.1f, a.posZ * 0.1f);
            continue;
        }
        if (a.kind == InventoryAction::Kind::DebugTime) { // Debug-Menü: Uhrzeit, gilt für alle
            clock_.time = (float)a.tree / 65535.0f * clock_.cycleSeconds();
            if (clock_.time >= clock_.cycleSeconds()) clock_.time = 0;
            serverLog("{} stellt die Uhr auf {}", client.name, clockText(clock_));
            continue;
        }
        if (a.kind == InventoryAction::Kind::DebugClockStop) {
            if (clock_.stopped != (a.to != 0)) {
                clock_.stopped = a.to != 0;
                serverLog("{} hat die Zeit {}", client.name, clock_.stopped ? "angehalten" : "weiterlaufen lassen");
            }
            continue;
        }
        if (a.kind == InventoryAction::Kind::DebugClouds) {
            clock_.clouds = a.to == 255 ? -1.0f : (float)a.to / 254.0f;
            if (clock_.clouds < 0) serverLog("{} lässt das Wetter wieder wechseln", client.name);
            else serverLog("{} stellt die Bewölkung auf {:.0f} %", client.name, clock_.clouds * 100.0f);
            continue;
        }
        if (a.kind == InventoryAction::Kind::DebugCirrus) {
            clock_.cirrus = a.to == 255 ? -1.0f : (float)a.to / 254.0f;
            if (clock_.cirrus < 0) serverLog("{} lässt die Schleierwolken wieder wechseln", client.name);
            else serverLog("{} stellt die Schleierwolken auf {:.0f} %", client.name, clock_.cirrus * 100.0f);
            continue;
        }
        if (a.kind == InventoryAction::Kind::DebugWind) {
            clock_.wind = a.to == 255 ? -1.0f : (float)a.to / 254.0f;
            if (clock_.wind < 0) serverLog("{} lässt den Wind wieder mit dem Wetter wechseln", client.name);
            else serverLog("{} stellt den Wind auf {:.0f} %", client.name, clock_.wind * 100.0f);
            continue;
        }
        if (a.kind == InventoryAction::Kind::DebugMoon) {
            clock_.moonPhase = std::min((float)a.to / 255.0f, 0.999f);
            serverLog("{} stellt den Mond auf {}", client.name, moonPhaseName(clock_.moonPhase));
            continue;
        }
        if (a.kind == InventoryAction::Kind::DebugNpcs) {
            if (npcsPaused_ != (a.to != 0)) {
                npcsPaused_ = a.to != 0;
                playerListDirty_ = true; // alle Clients zeigen den Schalter an
                serverLog("{} hat die NPCs {}", client.name, npcsPaused_ ? "angehalten" : "weiterlaufen lassen");
            }
            continue;
        }
        const EquipmentIds before = client.inventory.equipment();
        if (!moveItem(client.inventory, a.from, a.to)) continue;
        ++client.inventoryRevision;
        if (client.inventory.equipment() != before) {
            playerListDirty_ = true; // Aussehen hat sich geändert
            client.life.health = std::min(client.life.health, maxHealth(client.inventory.equipment())); // Ausdauer abgelegt
        }
    }
}

void Server::handleChop(Client& client, int tree, double now) {
    // Nur mit Axt in der Hand, nah genug an einem stehenden Baum und nicht schneller als die Animation
    if (client.life.health <= 0 || !canChop(client.inventory.slots[kSlotTool])) return;
    if (!forest_.standing(tree)) { // liegender Stamm: zerhacken
        if (tree < 0 || tree >= (int)forest_.size() ||
            forest_.logDistance(world_, tree, client.state.feet, now) > kChopReach + kChopTolerance)
            return;
        if (client.swingCredit < 1.0f) return;
        client.swingCredit -= 1.0f;
        ++client.chops;
        forestDirty_ = true;
        if (forest_.chopLog(world_, tree, now))
            serverLog("{} hat einen Stamm zerhackt (#{}) - {} Holzscheite liegen", client.name, tree,
                      billetCount(world_.trees()[(size_t)tree]));
        return;
    }
    const Tree& t = world_.trees()[(size_t)tree];
    if (chopDistance(t, client.state.feet) > kChopReach + kChopTolerance) return;
    if (client.swingCredit < 1.0f) return;
    client.swingCredit -= 1.0f;
    ++client.chops;
    forestDirty_ = true;

    // Fallrichtung: vom Spieler weg
    const float fallYaw = std::atan2(t.x - client.state.feet.x, -(t.z - client.state.feet.z));
    if (!forest_.chop(world_, tree, now, fallYaw, client.race)) return;

    const int wood = woodFromTree(t, client.race);
    const int added = addItem(client.inventory, kItemWood, wood);
    if (added > 0) {
        ++client.inventoryRevision;
        ++client.inventoryGrants;
    }
    serverLog("{} hat einen Baum gefällt (#{}) und {} Holz bekommen{}", client.name, tree, added,
              added < wood ? " - Tasche voll" : "");
}

// Holzscheit aufheben: liegt es noch und ist der Spieler nah genug (etwas mehr Spielraum wegen der Verzögerung)?
void Server::handlePickBillet(Client& client, int tree, int index) {
    if (client.life.health <= 0 || tree < 0 || tree >= (int)forest_.size() || index < 0 || index >= kMaxBillets) return;
    if (!(forest_.billets(tree) & (1u << index))) return;
    const BilletSpot spot = forest_.billetSpotOf(world_, tree, index);
    if (std::hypot(spot.pos.x - client.state.feet.x, spot.pos.z - client.state.feet.z) > kBilletReach + kChopTolerance)
        return;
    forest_.takeBillet(tree, index);
    forestDirty_ = true;
    if (addItem(client.inventory, kItemWood, kWoodPerBillet) > 0) {
        ++client.inventoryRevision;
        ++client.inventoryGrants;
    }
}

void Server::handleAttack(Client& attacker, int targetId, double now) {
    // Lebendig, nicht schneller als die Animation, gegen einen lebenden Gegner einer anderen Fraktion in Reichweite
    if (attacker.life.health <= 0 || targetId < 0 || targetId >= (int)clients_.size()) return;
    Client& target = clients_[(size_t)targetId];
    if (!target.active || &target == &attacker || target.life.health <= 0) return;
    if (!canDamage(attacker.faction, target.faction)) return;
    // Der Angreifer sieht das Ziel etwas in der Vergangenheit (Interpolation, Ping): daher etwas Spielraum
    if (!inAttackRange(attacker.state.feet, target.state.feet, kAttackTolerance)) return;
    if (attacker.swingCredit < 1.0f) return;
    attacker.swingCredit -= 1.0f;
    ++attacker.chops; // Animation bei den anderen

    const int armor = equipmentStats(target.inventory.equipment()).armor;
    const int damage = damageAfterArmor(attackDamage(attacker.inventory.equipment()), armor);
    if (target.npc) target.knock = knockbackFrom(attacker.state.feet, target.state.feet);
    if (target.life.vulnerable(now)) wakeUp(target); // ein Treffer weckt
    if (!applyHit(target.life, damage, (uint8_t)(&attacker - clients_.data()), now)) return;
    serverLog("{} ({}) hat {} ({}) besiegt", attacker.name, factionDef(attacker.faction).name, target.name,
              factionDef(target.faction).name);
}

void Server::updateLife(Client& c, double now) {
    const int maximum = maxHealth(c.inventory.equipment());
    if (!updateVitality(c.life, maximum, now, kTickDt, c.state.lying)) return; // im Bett heilt es schneller
    // Wiederbelebung im Lager (Verteidigung: am Nexus) mit vollem Leben und voller Ausdauer
    c.state = defenseMode() ? bedSpawn(c) : campSpawn(c.faction);
    respawn(c.life, maximum, now);
}

void Server::updateNpc(double now) {
    Client* npc = nullptr;
    const Client* firstHuman = nullptr;
    for (Client& c : clients_) {
        if (!c.active) continue;
        if (c.npc) npc = &c;
        else if (!firstHuman) firstHuman = &c;
    }
    if (!firstHuman) { // niemand da, gegen den er kämpfen könnte
        if (npc) dropClient(*npc, "keine Spieler mehr da", false);
        return;
    }
    // Er gehört zur Fraktion nach der des ersten Spielers – also zu einer gegnerischen
    if (!npc) npc = spawnNpc(npcFactionAgainst(firstHuman->faction), now);
    if (!npc) return; // Server voll

    std::vector<NpcTarget> enemies;
    for (size_t i = 0; i < clients_.size(); ++i) {
        const Client& c = clients_[i];
        if (c.active && !c.npc && c.life.vulnerable(now) && canDamage(npc->faction, c.faction))
            enemies.push_back({(uint8_t)i, c.state.feet});
    }
    const bool dead = npc->life.health <= 0;
    NpcAction action =
        thinkNpc(npc->brain, npc->state, factionCamp(world_, npc->faction), enemies,
                 swingSeconds(npc->inventory.equipment()), npcsPaused_ || dead);
    if (dead) action.command.buttons = 0;
    applyKnockback(npc->state.feet, npc->knock, kTickDt);
    simulatePlayer(npc->state, action.command, world_, npc->race, obstaclesFor(*npc));
    if (action.attackTarget >= 0) handleAttack(*npc, action.attackTarget, now); // dieselben Regeln wie für Spieler
}

MoveObstacles Server::obstaclesFor(const Client& self) {
    otherPlayers_.clear();
    for (const Client& c : clients_)
        if (c.active && &c != &self && c.life.alive()) otherPlayers_.push_back(c.state.feet); // Tote liegen nicht im Weg
    for (const Monster& m : monsters_)
        if (m.life.alive()) otherPlayers_.push_back(m.state.feet);
    return {.players = otherPlayers_, .logs = logs_, .boxes = boxes_, .felled = forest_.felledFlags(),
            .furniture = bedBoxes_, .side = sideRules()};
}

Server::Client* Server::spawnNpc(Faction faction, double now) {
    auto slot = std::ranges::find_if(clients_, [](const Client& c) { return !c.active; });
    if (slot == clients_.end()) return nullptr;
    Client& c = *slot; // vor freeColor/uniqueName noch inaktiv
    c = Client{};
    c.color = freeColor();
    c.name = uniqueName(npcName(faction));
    c.active = true;
    c.npc = true;
    // Rasse passend zur Fraktion, damit man die Gegner auch am Aussehen auseinanderhält
    c.race = npcRace(faction);
    c.faction = faction;
    c.inventory = starterInventory();
    c.state = campSpawn(faction);
    c.life.health = maxHealth(c.inventory.equipment());
    c.brain.lastFeet = c.state.feet;
    c.lastHeard = c.joinedAt = now;
    playerListDirty_ = true;
    serverLog("NPC {} ({}) erscheint im Lager seiner Fraktion", c.name, factionDef(faction).name);
    return &c;
}

void Server::loadForest(double now) {
    const auto felled = store_.loadForest(world_.trees().size());
    for (const Forest::FelledTree& f : felled) forest_.restoreFelled(f.tree, f.regrowIn, now);
    if (!felled.empty()) serverLog("Wald: {} gefällte Bäume geladen", felled.size());
}

bool Server::saveForest(double now) {
    std::string error;
    if (store_.saveForest(forest_.felledTrees(now), world_.trees().size(), error)) return true;
    serverLog("FEHLER beim Speichern des Waldes: {}", error);
    return false;
}

bool Server::saveClock() {
    std::string error;
    if (store_.saveClock(clock_, error)) return true;
    serverLog("FEHLER beim Speichern der Tageszeit: {}", error);
    return false;
}

void Server::sendForest(double now) {
    forestDirty_ = false;
    std::vector<uint16_t> felled;
    std::vector<Forest::Damage> damaged;
    std::vector<Forest::Fall> falls;
    std::vector<Forest::BilletPile> billets;
    forest_.exportState(now, felled, damaged, falls, billets);

    // In Bereiche aufteilen, die je in ein Paket passen (meist genügt einer für alle Bäume): einen Bereich so weit
    // ausdehnen, bis eine der Listen voll wäre, dann beim nächsten Baum den neuen beginnen
    const uint16_t count = (uint16_t)forest_.size();
    size_t f = 0, d = 0, l = 0, b = 0;
    uint16_t first = 0;
    while (true) {
        ForestMsg msg{.revision = forest_.revision(), .treeCount = count, .first = first, .end = count};
        auto take = [&](auto& from, size_t& at, auto& to, size_t limit, auto treeOf) {
            while (at < from.size() && to.size() < limit && treeOf(from[at]) < msg.end) to.push_back(from[at++]);
            if (at < from.size() && to.size() == limit) msg.end = std::min<uint16_t>(msg.end, treeOf(from[at]));
        };
        take(felled, f, msg.felled, kForestFelledPerMsg, [](uint16_t t) { return t; });
        take(damaged, d, msg.damaged, kForestDamagedPerMsg, [](const Forest::Damage& x) { return x.tree; });
        take(falls, l, msg.falls, kForestFallsPerMsg, [](const Forest::Fall& x) { return x.tree; });
        take(billets, b, msg.billets, kForestBilletsPerMsg, [](const Forest::BilletPile& x) { return x.tree; });
        // Was hinter dem (evtl. verkürzten) Ende liegt, gehört in die nächste Nachricht
        auto trim = [&](auto& list, size_t& at, auto treeOf) {
            while (!list.empty() && treeOf(list.back()) >= msg.end) {
                list.pop_back();
                --at;
            }
        };
        trim(msg.felled, f, [](uint16_t t) { return t; });
        trim(msg.damaged, d, [](const Forest::Damage& x) { return x.tree; });
        trim(msg.falls, l, [](const Forest::Fall& x) { return x.tree; });
        trim(msg.billets, b, [](const Forest::BilletPile& x) { return x.tree; });
        sendToAll(msg);
        if (msg.end >= count) break;
        first = msg.end;
    }
}

void Server::tick(double now) {
    ++tick_;
    clock_.advance(kTickDt);
    advanceClouds(clock_, (double)tick_ / kTickRate, world_.seed(), kTickDt); // Wolken ziehen mit dem Wind
    // Gefällte Stämme: ab dem Aufschlag rechnet Jolt (prallen auf, rollen, stoßen an Bäume, Felsen und Bauteile)
    rocks_.clear();
    appendRockColliders(resources_, resourceField_, now, rocks_); // Felsen und Erzadern (Verteidigung)
    const uint32_t forestBefore = forest_.revision();
    logPhysics_.step(world_, forest_, now, kTickDt, boxes_, rocks_);
    if (forest_.revision() != forestBefore) forestDirty_ = true; // Krone zerfallen, Bäume umgestoßen
    forest_.takeKnocked(knocked_); // gehen mit der ForestMsg raus (Fall)
    forest_.logs(world_, now, logs_);
    logs_.insert(logs_.end(), rocks_.begin(), rocks_.end());

    if (defenseMode()) updateDefense(now); // Verteidigung: Waldwesen statt des NPC
    else updateNpc(now);
    for (Client& c : clients_) {
        if (!c.active) continue;
        if (c.npc) { // keine Verbindung: nur Hiebe und Leben
            c.swingCredit = std::min(c.swingCredit + kTickDt / (swingSeconds(c.inventory.equipment()) * 0.85f), 2.0f);
            updateLife(c, now);
            continue;
        }
        c.credit = std::min(c.credit + 1.0f, kMaxCredit);
        // Guthaben für Hiebe wächst mit dem Tempo der Ausrüstung (etwas Spielraum für schwankende Pakete)
        c.swingCredit = std::min(c.swingCredit + kTickDt / (swingSeconds(c.inventory.equipment()) * 0.85f), 2.0f);
        updateLife(c, now);
        if (now - c.lastHeard > kClientTimeout) dropClient(c, "Zeitüberschreitung", true);
    }
    if (tick_ % kTickRate == 0 && forest_.update(now)) forestDirty_ = true; // Nachwachsen

    // Inventar: sofort nach Änderungen, sonst jede Sekunde zur Sicherheit (Pakete können verloren gehen)
    for (Client& c : clients_)
        if (c.active && !c.npc && (c.inventoryDirty || tick_ % kPlayerListInterval == kPlayerListInterval / 2))
            sendInventory(c);

    if (tick_ % kSnapshotInterval == 0) sendSnapshots(now);
    sendChat(now);
    updateKi(now);
    if (tick_ % kAutosaveInterval == 0) {
        saveAll(now);
        saveForest(now);
        saveClock();
        if (defenseMode()) saveDefense();
    }
    if (playerListDirty_ || tick_ % kPlayerListInterval == 0) sendPlayerList();
    if (forestDirty_ || tick_ % kPlayerListInterval == kPlayerListInterval / 4) sendForest(now);
    // Stämme: bewegte 20/s, alle liegenden 2/s (Pakete können verloren gehen; ein schlafender ändert sich nicht)
    if (!logPhysics_.empty()) {
        if (tick_ % 30 == 7) sendLogs(true, now);
        else if (tick_ % 3 == 0) sendLogs(false, now);
    }
}

void Server::sendLogs(bool all, double now) {
    // Was: bewegte (20/s) bzw. alle (2/s, Pakete können verloren gehen; ein schlafender ändert sich nicht)
    std::vector<uint16_t> movingLogs;
    std::vector<std::pair<uint16_t, int>> movingBillets;
    logPhysics_.movingLogs(movingLogs);
    logPhysics_.movingBillets(movingBillets);
    std::vector<std::pair<uint16_t, int>> billets;
    if (all) {
        forest_.lyingLogs(now, logScratch_);
        std::vector<Forest::BilletPile> piles;
        forest_.piles(piles);
        for (const Forest::BilletPile& p : piles)
            for (int i = 0; i < kMaxBillets; ++i)
                if (p.mask & (1u << i)) billets.push_back({p.tree, i});
    } else {
        logScratch_ = movingLogs;
        billets = movingBillets;
    }
    if (logScratch_.empty() && billets.empty()) return;

    // Lage gegenüber dem Fußpunkt des Baums in cm, Drehung mal 32767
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
        if (!forest_.logPose(tree, pose)) continue;
        LogState s{.tree = tree};
        pack(tree, pose, s.base, s.turn);
        s.moving = std::binary_search(movingLogs.begin(), movingLogs.end(), tree);
        msg.logs.push_back(s);
        if ((int)msg.logs.size() == kLogsPerMsg) flush();
    }
    for (const auto& [tree, index] : billets) {
        LogPose pose;
        if (!forest_.billetPose(tree, index, pose)) continue;
        BilletState s{.tree = tree, .index = (uint8_t)index};
        pack(tree, pose, s.base, s.turn);
        s.moving = std::binary_search(movingBillets.begin(), movingBillets.end(), std::pair<uint16_t, int>{tree, index});
        msg.billets.push_back(s);
        if ((int)msg.billets.size() == kBilletsPerMsg) flush();
    }
    flush();
}

void Server::sendSnapshots(double now) {
    SnapshotMsg snapshot{.serverTick = tick_, .clock = clock_};
    for (size_t i = 0; i < clients_.size(); ++i)
        if (const Client& c = clients_[i]; c.active)
            snapshot.players.push_back({.id = (uint8_t)i,
                                        .state = c.state,
                                        .chops = c.chops,
                                        .health = (uint16_t)c.life.health,
                                        .lives = c.life.lives,
                                        .attacker = c.life.lastAttacker});
    if (snapshot.players.empty()) return;

    for (const Client& c : clients_) {
        if (!c.active || c.npc) continue;
        snapshot.ackSequence = c.lastSequence;
        // Haltezeit auf dem Server herausrechnen, damit der Client die reine Laufzeit misst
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
                                    .npc = c.npc, .name = c.name, .equipment = c.inventory.equipment()});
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
    if (client.npc) { // nichts zu speichern, niemand zu benachrichtigen
        client.active = false;
        playerListDirty_ = true;
        serverLog("NPC {} verschwindet ({})", client.name, reason);
        return;
    }
    savePlayer(client, nowSeconds());
    if (notify) {
        // Nachricht ist unzuverlässig, daher mehrfach
        for (int i = 0; i < 3; ++i) send(client, ServerDisconnectMsg{reason});
    }
    client.active = false;
    playerListDirty_ = true;
    // Format wird von tools/server-ui/server.mjs gelesen (Spielerliste) – bei Änderungen dort anpassen
    serverLog("{} hat den Server verlassen ({}) - {}/{} Spieler", client.name, reason, activeCount(),
              config_.maxPlayers);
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
    serverLog("FEHLER beim Speichern von {}: {}", client.name, error);
    return false;
}

int Server::saveAll(double now) {
    int saved = 0;
    for (const Client& c : clients_)
        if (c.active && !c.npc && savePlayer(c, now)) ++saved;
    return saved;
}

void Server::executeConsoleCommands() {
    std::vector<std::string> lines;
    {
        std::lock_guard lock(consoleMutex_);
        lines.swap(consoleLines_);
    }
    for (const std::string& line : lines) {
        std::istringstream in(line);
        std::string command;
        in >> command;
        std::ranges::transform(command, command.begin(), [](char ch) { return (char)tolower((unsigned char)ch); });
        if (command.empty()) continue;

        if (command == "quit" || command == "exit" || command == "stop") {
            stop_ = true;
        } else if (command == "ki") { // KI im Chat (Claude Code) an- bzw. ausschalten
            std::string value;
            in >> value;
            if (value == "an" || value == "on" || value == "1") kiAuto_ = true;
            else if (value == "aus" || value == "off" || value == "0") {
                kiAuto_ = false;
                kiRunner_.stop();
            }
            serverLog("KI im Chat (Claude Code): {}", kiAuto_ ? "an" : "aus");
        } else if (command == "save") {
            saveForest(nowSeconds());
            int saved = saveAll(nowSeconds());
            serverLog("{} Spielstände gespeichert in {}", saved, pathToUtf8(store_.dir()));
        } else if (command == "status" || command == "list") {
            serverLog("{} | Port {} | Seed {} | {}/{} Spieler", config_.name, config_.port, world_.seed(),
                      activeCount(), config_.maxPlayers);
            serverLog("Welt: {} | angelegt {} | {} Spieler gespeichert | {} von {} Bäumen gefällt",
                      pathToUtf8(store_.dir()), store_.info().created, store_.playerCount(),
                      forest_.felledTrees(nowSeconds()).size(), forest_.size());
            double now = nowSeconds();
            for (size_t i = 0; i < clients_.size(); ++i) {
                const Client& c = clients_[i];
                if (!c.active) continue;
                logInfo("  [{}] {:<20} {:<7} {:<10} {:<21} Position ({:.0f}, {:.0f})  Leben {}  seit {:.0f} s", i,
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
            if (target) dropClient(*target, "Vom Server entfernt", true);
            else serverLog("Kein Spieler \"{}\" gefunden.", who);
        } else if (command == "neustart" && defenseMode()) {
            resetDefense(nowSeconds()); // Verteidigung: neue Partie (Runde 1, Nexus heil)
        } else if (command == "help" || command == "?") {
            serverLog("Befehle: status, save, kick <id|name>, quit{}", defenseMode() ? ", neustart" : "");
        } else {
            serverLog("Unbekannter Befehl \"{}\" - help zeigt alle Befehle.", command);
        }
    }
}

Server::Client* Server::findClient(const NetAddress& address) {
    for (Client& c : clients_)
        if (c.active && !c.npc && c.address == address) return &c;
    return nullptr;
}

int Server::activeCount() const {
    return (int)std::ranges::count_if(clients_, [](const Client& c) { return c.active && !c.npc; }); // nur Menschen
}

std::string Server::uniqueName(std::string wanted) const {
    auto taken = [&](const std::string& n) {
        return std::ranges::any_of(clients_, [&](const Client& c) { return c.active && c.name == n; });
    };
    if (!taken(wanted)) return wanted;
    wanted = sanitizeName(wanted, kMaxNameBytes - 5); // Platz für " (NN)"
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
    send(client.address, client.localAddress, message);
}

void Server::sendToAll(const ServerMessage& message) const {
    const std::vector<uint8_t> packet = encode(message);
    for (const Client& c : clients_)
        if (c.active && !c.npc) socket_.send(c.address, packet, &c.localAddress);
}
