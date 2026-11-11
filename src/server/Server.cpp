#include "server/Server.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <format>
#include <sstream>

#include "core/Log.h"
#include "core/System.h"

namespace {

constexpr double kClientTimeout = 10.0; // s ohne Paket -> Verbindung gilt als verloren
constexpr float  kMaxCredit = 12.0f;    // höchstens so viele Befehle auf Vorrat (200 ms)
constexpr int    kPlayerListInterval = kTickRate; // jede Sekunde
constexpr int    kAutosaveInterval = 60 * kTickRate; // jede Minute
constexpr float  kChopTolerance = 0.75f; // m mehr Reichweite als beim Client (Verzögerung, Interpolation)

double nowSeconds() {
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}

// Ausgabe mit Uhrzeit
template <class... Args>
void serverLog(std::format_string<Args...> fmt, Args&&... args) {
    const LocalTime t = localTime();
    logInfo("[{:02}:{:02}:{:02}] {}", t.hour, t.minute, t.second, std::format(fmt, std::forward<Args>(args)...));
}

} // namespace

Server::Server(const ServerConfig& config, WorldStore& store)
    : config_(config),
      store_(store),
      world_(store.seed()),
      clients_((size_t)std::clamp(config.maxPlayers, 1, kMaxPlayers)),
      rng_((uint64_t)std::chrono::steady_clock::now().time_since_epoch().count()) {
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
    serverLog("\"{}\" läuft auf UDP-Port {} | Seed {} | max. {} Spieler", config_.name, config_.port, store_.seed(),
              config_.maxPlayers);
    serverLog("Welt: {} ({} Spieler gespeichert)", pathToUtf8(store_.dir()), store_.playerCount());
    loadForest(nowSeconds());
    if (config_.consoleHelp) serverLog("Befehle: status, save, kick <id|name>, quit   (Strg+C beendet ebenfalls)");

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
    saveForest(nowSeconds());
    int saved = 0;
    for (Client& c : clients_) {
        if (!c.active) continue;
        dropClient(c, config_.shutdownMessage, true); // speichert
        ++saved;
    }
    serverLog("{} Spielstände gespeichert in {}", saved, pathToUtf8(store_.dir()));
    return 0;
}

void Server::receivePackets(double now) {
    uint8_t buffer[2048];
    NetAddress from, local;
    for (int n; (n = socket_.receive(from, buffer, &local)) >= 0;) {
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

    // Startpunkt: gespeicherte Position, sonst Lichtung um den Ursprung, nicht in einem Baum
    float x, z, yaw;
    if (msg.wantsSpawn) {
        x = msg.spawnX;
        z = msg.spawnZ;
        yaw = msg.spawnYaw;
    } else if (record && record->hasPosition) {
        x = record->feet.x;
        z = record->feet.z;
        yaw = record->yaw;
    } else {
        float angle = rng_.range(0.0f, 2.0f * kPi);
        float radius = rng_.range(1.5f, 6.0f);
        x = std::cos(angle) * radius;
        z = std::sin(angle) * radius;
        yaw = rng_.range(-kPi, kPi);
    }
    Vec3 p{x, 0, z};
    world_.resolveCollision(p, 0.5f);

    Client& c = *slot;
    c = Client{}; // vor freeColor/uniqueName noch inaktiv, zählt also nicht mit
    c.color = freeColor();
    c.name = uniqueName(name);
    c.active = true;
    c.address = from;
    c.localAddress = local;
    c.nonce = msg.nonce;
    c.state = spawnPlayerState(world_, p.x, p.z, yaw);
    c.credit = 4;
    c.inventory = record ? record->inventory : starterInventory();
    c.inventoryDirty = true;
    c.key = msg.playerKey;
    // Die Rasse gehört zum Spielstand: wer schon einmal hier war, bleibt, was er war
    c.race = record ? record->race : msg.race;
    c.returning = record.has_value();
    c.earlierPlaySeconds = record ? record->playSeconds : 0.0;
    c.firstSeen = record && !record->firstSeen.empty() ? record->firstSeen : localTimestamp();
    c.lastHeard = c.joinedAt = now;
    if (!record) savePlayer(c, now); // neuer Spieler: gleich anlegen
    playerListDirty_ = true;
    forestDirty_ = true; // damit der Neue den Wald gleich richtig sieht

    send(c, welcomeFor(c, id));
    // Format wird von tools/server-ui/server.mjs gelesen (Spielerliste, Rasse) – bei Änderungen dort anpassen
    serverLog("{} ({}) ist beigetreten [ID {}] - {}/{} Spieler - {}, {}", c.name, from.toString(), id, activeCount(),
              config_.maxPlayers, raceDef(c.race).name,
              record ? std::format("Spielstand geladen, Position ({:.0f}, {:.0f})", c.state.feet.x, c.state.feet.z)
                     : std::string("neu in dieser Welt"));
}

WelcomeMsg Server::welcomeFor(const Client& client, uint8_t id) const {
    return WelcomeMsg{
        .playerId = id,
        .worldSeed = store_.seed(),
        .serverTick = tick_,
        .maxPlayers = (uint8_t)config_.maxPlayers,
        .serverName = config_.name,
        .spawn = client.state,
        .returning = client.returning,
        .race = client.race,
    };
}

void Server::handleInput(Client& client, const InputMsg& msg, double now) {
    if (msg.clientTimeMs - client.lastClientTimeMs < 0x80000000u || client.lastClientTimeAt == 0) {
        client.lastClientTimeMs = msg.clientTimeMs;
        client.lastClientTimeAt = now;
    }

    // Jeder Befehl ist genau ein Tick. Bereits bekannte überspringen, neue der Reihe nach simulieren.
    // Was über das Guthaben hinausgeht, wartet: der Client schickt unbestätigte Befehle ohnehin erneut.
    for (const PlayerCommand& cmd : msg.commands) {
        if (cmd.sequence == 0 || cmd.sequence - client.lastSequence - 1 >= 0x80000000u) continue; // alt
        if (client.credit < 1.0f) break;
        simulatePlayer(client.state, cmd, world_, client.race);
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
        const EquipmentIds before = client.inventory.equipment();
        if (!moveItem(client.inventory, a.from, a.to)) continue;
        ++client.inventoryRevision;
        if (client.inventory.equipment() != before) playerListDirty_ = true; // Aussehen hat sich geändert
    }
}

void Server::handleChop(Client& client, int tree, double now) {
    // Nur mit Axt in der Hand, nah genug an einem stehenden Baum und nicht schneller als die Animation
    if (client.inventory.slots[kSlotTool] != kItemAxe || !forest_.standing(tree)) return;
    const Tree& t = world_.trees()[(size_t)tree];
    if (chopDistance(t, client.state.feet) > kChopReach + kChopTolerance) return;
    if (client.chopCredit < 1.0f) return;
    client.chopCredit -= 1.0f;
    ++client.chops;
    forestDirty_ = true;

    // Fallrichtung: vom Spieler weg
    const float fallYaw = std::atan2(t.x - client.state.feet.x, -(t.z - client.state.feet.z));
    if (!forest_.chop(tree, t, now, fallYaw, client.race)) return;

    const int wood = woodFromTree(t, client.race);
    const int added = addItem(client.inventory, kItemWood, wood);
    if (added > 0) {
        ++client.inventoryRevision;
        ++client.inventoryGrants;
    }
    serverLog("{} hat einen Baum gefällt (#{}) und {} Holz bekommen{}", client.name, tree, added,
              added < wood ? " - Tasche voll" : "");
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

void Server::sendForest(double now) {
    forestDirty_ = false;
    ForestMsg msg{.revision = forest_.revision(), .treeCount = (uint16_t)forest_.size()};
    forest_.exportState(now, msg.felled, msg.damaged, msg.falls);
    sendToAll(msg);
}

void Server::tick(double now) {
    ++tick_;

    for (Client& c : clients_) {
        if (!c.active) continue;
        c.credit = std::min(c.credit + 1.0f, kMaxCredit);
        c.chopCredit = std::min(c.chopCredit + kTickDt / (kChopInterval * 0.85f), 2.0f);
        if (now - c.lastHeard > kClientTimeout) dropClient(c, "Zeitüberschreitung", true);
    }
    if (tick_ % kTickRate == 0 && forest_.update(now)) forestDirty_ = true; // Nachwachsen

    // Inventar: sofort nach Änderungen, sonst jede Sekunde zur Sicherheit (Pakete können verloren gehen)
    for (Client& c : clients_)
        if (c.active && (c.inventoryDirty || tick_ % kPlayerListInterval == kPlayerListInterval / 2)) sendInventory(c);

    if (tick_ % kSnapshotInterval == 0) sendSnapshots(now);
    if (tick_ % kAutosaveInterval == 0) {
        saveAll(now);
        saveForest(now);
    }
    if (playerListDirty_ || tick_ % kPlayerListInterval == 0) sendPlayerList();
    if (forestDirty_ || tick_ % kPlayerListInterval == kPlayerListInterval / 4) sendForest(now);
}

void Server::sendSnapshots(double now) {
    SnapshotMsg snapshot{.serverTick = tick_};
    for (size_t i = 0; i < clients_.size(); ++i)
        if (clients_[i].active) snapshot.players.push_back({(uint8_t)i, clients_[i].state, clients_[i].chops});
    if (snapshot.players.empty()) return;

    for (const Client& c : clients_) {
        if (!c.active) continue;
        snapshot.ackSequence = c.lastSequence;
        // Haltezeit auf dem Server herausrechnen, damit der Client die reine Laufzeit misst
        snapshot.echoClientTimeMs =
            c.lastClientTimeAt > 0 ? c.lastClientTimeMs + (uint32_t)((now - c.lastClientTimeAt) * 1000.0) : 0;
        send(c, snapshot);
    }
}

void Server::sendPlayerList() {
    playerListDirty_ = false;
    PlayerListMsg list;
    for (size_t i = 0; i < clients_.size(); ++i) {
        const Client& c = clients_[i];
        if (c.active)
            list.players.push_back({.id = (uint8_t)i, .color = c.color, .race = c.race, .name = c.name,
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
        if (c.active && savePlayer(c, now)) ++saved;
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
        } else if (command == "save") {
            saveForest(nowSeconds());
            int saved = saveAll(nowSeconds());
            serverLog("{} Spielstände gespeichert in {}", saved, pathToUtf8(store_.dir()));
        } else if (command == "status" || command == "list") {
            serverLog("{} | Port {} | Seed {} | {}/{} Spieler", config_.name, config_.port, store_.seed(),
                      activeCount(), config_.maxPlayers);
            serverLog("Welt: {} | angelegt {} | {} Spieler gespeichert | {} von {} Bäumen gefällt",
                      pathToUtf8(store_.dir()), store_.info().created, store_.playerCount(),
                      forest_.felledTrees(nowSeconds()).size(), forest_.size());
            double now = nowSeconds();
            for (size_t i = 0; i < clients_.size(); ++i) {
                const Client& c = clients_[i];
                if (!c.active) continue;
                logInfo("  [{}] {:<20} {:<7} {:<21} Position ({:.0f}, {:.0f})  seit {:.0f} s", i, c.name,
                        raceDef(c.race).name, c.address.toString(), c.state.feet.x, c.state.feet.z, now - c.joinedAt);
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
        } else if (command == "help" || command == "?") {
            serverLog("Befehle: status, save, kick <id|name>, quit");
        } else {
            serverLog("Unbekannter Befehl \"{}\" - help zeigt alle Befehle.", command);
        }
    }
}

Server::Client* Server::findClient(const NetAddress& address) {
    for (Client& c : clients_)
        if (c.active && c.address == address) return &c;
    return nullptr;
}

int Server::activeCount() const {
    return (int)std::ranges::count_if(clients_, [](const Client& c) { return c.active; });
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
        if (c.active) socket_.send(c.address, packet, &c.localAddress);
}
