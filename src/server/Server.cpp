#include "server/Server.h"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <format>
#include <sstream>

#include "core/Log.h"

namespace {

constexpr double kClientTimeout = 10.0; // s ohne Paket -> Verbindung gilt als verloren
constexpr float  kMaxCredit = 12.0f;    // höchstens so viele Befehle auf Vorrat (200 ms)
constexpr int    kPlayerListInterval = kTickRate; // jede Sekunde

double nowSeconds() {
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}

// Ausgabe mit Uhrzeit
template <class... Args>
void serverLog(std::format_string<Args...> fmt, Args&&... args) {
    SYSTEMTIME t;
    GetLocalTime(&t);
    logInfo("[{:02}:{:02}:{:02}] {}", t.wHour, t.wMinute, t.wSecond, std::format(fmt, std::forward<Args>(args)...));
}

} // namespace

Server::Server(const ServerConfig& config)
    : config_(config),
      world_(config.seed),
      clients_((size_t)std::clamp(config.maxPlayers, 1, kMaxPlayers)),
      rng_((uint64_t)std::chrono::steady_clock::now().time_since_epoch().count()) {
    config_.maxPlayers = (int)clients_.size();
}

void Server::queueConsoleLine(std::string line) {
    std::lock_guard lock(consoleMutex_);
    consoleLines_.push_back(std::move(line));
}

int Server::run() {
    std::string error;
    if (!socket_.open(config_.port, error)) {
        logInfo("FEHLER: {}", error);
        return 1;
    }
    serverLog("\"{}\" läuft auf UDP-Port {} | Seed {} | max. {} Spieler", config_.name, config_.port, config_.seed,
              config_.maxPlayers);
    serverLog("Befehle: status, kick <id|name>, quit   (Strg+C beendet ebenfalls)");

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
    for (Client& c : clients_)
        if (c.active) dropClient(c, "Der Server wurde beendet.", true);
    return 0;
}

void Server::receivePackets(double now) {
    uint8_t buffer[2048];
    NetAddress from;
    for (int n; (n = socket_.receive(from, buffer)) >= 0;) {
        auto message = decodeClientMessage(std::span(buffer, (size_t)n));
        if (!message) continue;

        if (auto* connect = std::get_if<ConnectMsg>(&*message)) {
            handleConnect(from, *connect, now);
            continue;
        }

        Client* client = findClient(from);
        if (!client) {
            // z. B. nach einem Neustart des Servers: Client sofort informieren statt ihn warten zu lassen
            if (std::holds_alternative<InputMsg>(*message))
                send(from, ServerDisconnectMsg{"Nicht (mehr) mit dem Server verbunden."});
            continue;
        }
        client->lastHeard = now;

        if (auto* input = std::get_if<InputMsg>(&*message)) {
            handleInput(*client, *input, now);
        } else if (std::holds_alternative<ClientDisconnectMsg>(*message)) {
            dropClient(*client, "hat das Spiel verlassen", false);
        }
    }
}

void Server::handleConnect(const NetAddress& from, const ConnectMsg& msg, double now) {
    if (msg.version != kProtocolVersion) {
        send(from, RejectMsg{std::format("Falsche Version: Server hat Protokoll {}, Client {}.", kProtocolVersion,
                                         msg.version)});
        return;
    }

    if (Client* existing = findClient(from)) {
        if (existing->nonce == msg.nonce) { // Welcome ging verloren -> erneut schicken
            existing->lastHeard = now;
            send(from, welcomeFor(*existing, (uint8_t)(existing - clients_.data())));
            return;
        }
        dropClient(*existing, "hat sich neu verbunden", false); // neuer Versuch von derselben Adresse
    }

    auto slot = std::ranges::find_if(clients_, [](const Client& c) { return !c.active; });
    if (slot == clients_.end()) {
        send(from, RejectMsg{std::format("Der Server ist voll ({}/{} Spieler).", config_.maxPlayers, config_.maxPlayers)});
        serverLog("Verbindung von {} abgelehnt: Server voll", from.toString());
        return;
    }

    const uint8_t id = (uint8_t)(slot - clients_.begin());
    std::string name = sanitizeName(msg.name);
    if (name.empty()) name = std::format("Spieler {}", id + 1);

    // Startpunkt: Lichtung um den Ursprung, nicht in einem Baum
    float x, z, yaw;
    if (msg.wantsSpawn) {
        x = msg.spawnX;
        z = msg.spawnZ;
        yaw = msg.spawnYaw;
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
    c.nonce = msg.nonce;
    c.state = spawnPlayerState(world_, p.x, p.z, yaw);
    c.credit = 4;
    c.lastHeard = c.joinedAt = now;
    playerListDirty_ = true;

    send(from, welcomeFor(c, id));
    serverLog("{} ({}) ist beigetreten [ID {}] - {}/{} Spieler", c.name, from.toString(), id, activeCount(),
              config_.maxPlayers);
}

WelcomeMsg Server::welcomeFor(const Client& client, uint8_t id) const {
    return WelcomeMsg{
        .playerId = id,
        .worldSeed = config_.seed,
        .serverTick = tick_,
        .maxPlayers = (uint8_t)config_.maxPlayers,
        .serverName = config_.name,
        .spawn = client.state,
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
        simulatePlayer(client.state, cmd, world_);
        client.lastSequence = cmd.sequence;
        client.credit -= 1.0f;
    }
}

void Server::tick(double now) {
    ++tick_;

    for (Client& c : clients_) {
        if (!c.active) continue;
        c.credit = std::min(c.credit + 1.0f, kMaxCredit);
        if (now - c.lastHeard > kClientTimeout) dropClient(c, "Zeitüberschreitung", true);
    }

    if (tick_ % kSnapshotInterval == 0) sendSnapshots(now);
    if (playerListDirty_ || tick_ % kPlayerListInterval == 0) sendPlayerList();
}

void Server::sendSnapshots(double now) {
    SnapshotMsg snapshot{.serverTick = tick_};
    for (size_t i = 0; i < clients_.size(); ++i)
        if (clients_[i].active) snapshot.players.push_back({(uint8_t)i, clients_[i].state});
    if (snapshot.players.empty()) return;

    for (const Client& c : clients_) {
        if (!c.active) continue;
        snapshot.ackSequence = c.lastSequence;
        // Haltezeit auf dem Server herausrechnen, damit der Client die reine Laufzeit misst
        snapshot.echoClientTimeMs =
            c.lastClientTimeAt > 0 ? c.lastClientTimeMs + (uint32_t)((now - c.lastClientTimeAt) * 1000.0) : 0;
        send(c.address, snapshot);
    }
}

void Server::sendPlayerList() {
    playerListDirty_ = false;
    PlayerListMsg list;
    for (size_t i = 0; i < clients_.size(); ++i)
        if (clients_[i].active) list.players.push_back({(uint8_t)i, clients_[i].color, clients_[i].name});
    sendToAll(list);
}

void Server::dropClient(Client& client, const std::string& reason, bool notify) {
    if (!client.active) return;
    if (notify) {
        // Nachricht ist unzuverlässig, daher mehrfach
        for (int i = 0; i < 3; ++i) send(client.address, ServerDisconnectMsg{reason});
    }
    client.active = false;
    playerListDirty_ = true;
    serverLog("{} hat den Server verlassen ({}) - {}/{} Spieler", client.name, reason, activeCount(),
              config_.maxPlayers);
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
        } else if (command == "status" || command == "list") {
            serverLog("{} | Port {} | Seed {} | {}/{} Spieler", config_.name, config_.port, config_.seed,
                      activeCount(), config_.maxPlayers);
            double now = nowSeconds();
            for (size_t i = 0; i < clients_.size(); ++i) {
                const Client& c = clients_[i];
                if (!c.active) continue;
                logInfo("  [{}] {:<20} {:<21} Position ({:.0f}, {:.0f})  seit {:.0f} s", i, c.name,
                        c.address.toString(), c.state.feet.x, c.state.feet.z, now - c.joinedAt);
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
            serverLog("Befehle: status, kick <id|name>, quit");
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

void Server::send(const NetAddress& to, const ServerMessage& message) const { socket_.send(to, encode(message)); }

void Server::sendToAll(const ServerMessage& message) const {
    const std::vector<uint8_t> packet = encode(message);
    for (const Client& c : clients_)
        if (c.active) socket_.send(c.address, packet);
}
