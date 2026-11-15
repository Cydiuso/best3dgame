// Chat und KI-Befehle des Servers (siehe Server.h und tools/mcp/README.md).
//
// Chat: Spieler schicken Zeilen (ChatSendMsg), der Server verteilt die neuesten an alle (ChatMsg). "/ki TEXT" landet
// zusätzlich in einer Warteschlange für die KI des Hosts: Claude Code mit dem MCP-Server aus tools/mcp holt sie über
// Admin-Pakete ab, versteht den Wunsch und schickt Befehle zurück (Gegner spawnen, alle töten, Partie neu, ...).
//
// Admin-Pakete sind Text über denselben UDP-Port wie das Spiel: "B3DKI <Anfrage-Nr> <Befehl> <Argumente>", Antwort
// "B3DKI <Anfrage-Nr> <JSON>". Sie zählen nur von diesem Rechner (Loopback) – das Spiel ist ein Entwicklerspiel,
// angeboten wird die KI nur vom Host.

#include "server/Server.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstring>
#include <format>

#include "server/ServerLog.h"

namespace {

constexpr std::string_view kAdminMagic = "B3DKI ";
constexpr double kChatRepeatSeconds = 3.0;  // so lange nach der letzten Zeile wiederholt der Server den Chat
constexpr int    kChatRepeatTicks = 15;     // alle 0,25 s
constexpr size_t kChatHistory = 30;         // Zeilen, die der Server behält
constexpr double kKiOfflineSeconds = 30.0;  // fragt der MCP-Server so lange nicht nach, gilt die KI als nicht da
constexpr size_t kMaxKiQueue = 20;
constexpr double kKiThinkingSeconds = 90.0; // "KI überlegt" endet spätestens dann (falls keine Antwort kommt)

bool isLoopback(const NetAddress& a) {
    static constexpr std::array<uint8_t, 16> kV6Loopback{0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1};
    if (a.ip == kV6Loopback) return true;
    return a.isIPv4() && a.ip[12] == 127; // ::ffff:127.x.x.x
}

std::string jsonString(std::string_view s) {
    std::string out = "\"";
    for (char c : s) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\t': out += "\\t"; break;
        default:
            if ((unsigned char)c < 0x20) out += std::format("\\u{:04x}", (int)(unsigned char)c);
            else out += c;
        }
    }
    return out + "\"";
}

std::string ok(std::string_view fields = {}) {
    return fields.empty() ? std::string("{\"ok\":true}") : std::format("{{\"ok\":true,{}}}", fields);
}
std::string fail(std::string_view reason) { return std::format("{{\"ok\":false,\"fehler\":{}}}", jsonString(reason)); }

// Nächstes Wort aus args (durch Leerzeichen getrennt); args behält den Rest
std::string nextWord(std::string& args) {
    const size_t start = args.find_first_not_of(' ');
    if (start == std::string::npos) {
        args.clear();
        return {};
    }
    const size_t end = args.find(' ', start);
    std::string word = args.substr(start, end == std::string::npos ? std::string::npos : end - start);
    args = end == std::string::npos ? std::string() : args.substr(end + 1);
    return word;
}

template <class T>
bool parse(std::string_view text, T& value) {
    if constexpr (std::is_floating_point_v<T>) {
        // from_chars für float ist überall da, wo C++20 vollständig ist – strtof als sicherer Weg
        std::string s(text);
        char* end = nullptr;
        value = (T)std::strtod(s.c_str(), &end);
        return !s.empty() && end == s.c_str() + s.size() && std::isfinite((double)value);
    } else {
        return std::from_chars(text.data(), text.data() + text.size(), value).ec == std::errc{};
    }
}

// Steuerzeichen raus (die Zeile geht über das Netz in die Oberfläche), Länge begrenzen, ohne UTF-8 zu zerschneiden
std::string cleanChat(std::string_view text) {
    std::string out;
    for (char c : text)
        if ((unsigned char)c >= 0x20) out += c;
    if (out.size() > (size_t)kMaxChatBytes) {
        size_t n = kMaxChatBytes;
        while (n > 0 && ((unsigned char)out[n] & 0xC0) == 0x80) --n; // nicht mitten in einem Zeichen
        out.resize(n);
    }
    const size_t first = out.find_first_not_of(' '), last = out.find_last_not_of(' ');
    return first == std::string::npos ? std::string() : out.substr(first, last - first + 1);
}

} // namespace

Server::Client* Server::clientById(int id) {
    if (id < 0 || id >= (int)clients_.size() || !clients_[(size_t)id].active) return nullptr;
    return &clients_[(size_t)id];
}

void Server::addChatLine(ChatLine::Kind kind, std::string from, std::string text, double now) {
    chat_.push_back({.id = nextChatId_++, .kind = kind, .from = std::move(from), .text = cleanChat(text)});
    if (chat_.size() > kChatHistory) chat_.erase(chat_.begin());
    chatDirty_ = true;
    chatActiveUntil_ = now + kChatRepeatSeconds;
    const ChatLine& l = chat_.back();
    serverLog("Chat: {}: {}", l.from.empty() ? std::string("Server") : l.from, l.text);
}

void Server::handleChat(Client& client, const ChatSendMsg& msg, double now) {
    chatActiveUntil_ = now + kChatRepeatSeconds; // Bestätigung wiederholen, bis der Client sie hat
    if (msg.seq <= client.lastChatSeq) return;  // schon angekommen (Wiederholung)
    client.lastChatSeq = msg.seq;
    const std::string text = cleanChat(msg.text);
    if (text.empty()) return;
    addChatLine(ChatLine::Kind::Player, client.name, text, now);

    // "/ki TEXT": an die KI des Hosts weitergeben
    if (text == "/ki" || text.starts_with("/ki ")) {
        const std::string wish = cleanChat(text.substr(3));
        if (wish.empty()) return;
        if (kiQueue_.size() >= kMaxKiQueue) kiQueue_.pop_front();
        kiQueue_.push_back({.id = nextKiId_++, .player = (uint8_t)(&client - clients_.data()), .name = client.name,
                            .text = wish});
        if (!kiAuto_ && now - kiPolledAt_ > kKiOfflineSeconds)
            addChatLine(ChatLine::Kind::System, "",
                        "Die KI ist aus - der Host kann sie im Pausemenü einschalten (KI im Chat).", now);
        else if (kiAuto_) kiThinkingUntil_ = now + kKiThinkingSeconds; // gleich zeigen, Claude startet ein paar Sekunden
    }
}

void Server::sendChat(double now) {
    // "KI überlegt": Wechsel sofort, solange es gilt alle 2 s zur Sicherheit wiederholen
    const bool thinking = now < kiThinkingUntil_;
    if (thinking != kiThinkingSent_ || (thinking && tick_ % (2 * kTickRate) == 0)) chatDirty_ = true;
    if (!chatDirty_ && (now >= chatActiveUntil_ || tick_ % kChatRepeatTicks != 0)) return;
    chatDirty_ = false;
    kiThinkingSent_ = thinking;
    ChatMsg msg;
    msg.kiThinking = thinking;
    const size_t first = chat_.size() > (size_t)kChatLinesPerMsg ? chat_.size() - kChatLinesPerMsg : 0;
    msg.lines.assign(chat_.begin() + (ptrdiff_t)first, chat_.end());
    for (Client& c : clients_) {
        if (!c.active || c.npc) continue;
        msg.ackSeq = c.lastChatSeq;
        send(c, msg);
    }
}

bool Server::handleAdminPacket(const NetAddress& from, const NetAddress& local, std::span<const uint8_t> packet,
                               double now) {
    if (packet.size() < kAdminMagic.size() || memcmp(packet.data(), kAdminMagic.data(), kAdminMagic.size()) != 0)
        return false;
    if (!isLoopback(from)) return true; // von außen: stillschweigend verwerfen
    std::string args(reinterpret_cast<const char*>(packet.data()) + kAdminMagic.size(), packet.size() - kAdminMagic.size());
    const std::string request = nextWord(args), command = nextWord(args);
    const std::string reply = std::format("B3DKI {} {}", request, adminCommand(command, args, now));
    socket_.send(from, std::span(reinterpret_cast<const uint8_t*>(reply.data()), reply.size()), &local);
    return true;
}

std::string Server::adminStateJson() const {
    std::string players;
    for (size_t i = 0; i < clients_.size(); ++i) {
        const Client& c = clients_[i];
        if (!c.active) continue;
        players += std::format(
            "{}{{\"id\":{},\"name\":{},\"npc\":{},\"fraktion\":{},\"leben\":{},\"x\":{:.1f},\"z\":{:.1f},"
            "\"blick_grad\":{:.0f}}}",
            players.empty() ? "" : ",", i, jsonString(c.name), c.npc ? "true" : "false",
            jsonString(factionDef(c.faction).name), c.life.health, c.state.feet.x, c.state.feet.z,
            c.state.yaw * 180.0f / kPi);
    }
    std::string fields = std::format("\"modus\":{},\"uhrzeit\":{},\"spieler\":[{}]",
                                     jsonString(defenseMode() ? "Verteidigung" : "Freies Spiel"),
                                     jsonString(clockText(clock_)), players);
    if (defenseMode()) {
        const int alive = (int)std::ranges::count_if(monsters_, [](const Monster& m) { return m.life.alive(); });
        fields += std::format(",\"verteidigung\":{{\"phase\":{},\"runde\":{},\"runden\":{},\"nexus_leben\":{},"
                              "\"nexus_x\":{:.1f},\"nexus_z\":{:.1f},\"gegner\":{}}}",
                              jsonString(defensePhaseName(defense_.phase)), defense_.round, defense_.rounds,
                              defense_.nexusHealth, defense_.nexusX, defense_.nexusZ, alive);
    }
    return ok(fields);
}

std::string Server::adminCommand(const std::string& command, std::string args, double now) {
    if (command == "ping")
        return ok(std::format("\"name\":{},\"port\":{}", jsonString(config_.name), config_.port));

    if (command == "poll") { // neue "/ki"-Wünsche (werden dabei entfernt)
        kiPolledAt_ = now;
        std::string list;
        for (const KiRequest& k : kiQueue_) {
            const Client* c = k.player < clients_.size() && clients_[k.player].active ? &clients_[k.player] : nullptr;
            list += std::format("{}{{\"id\":{},\"spieler_id\":{},\"spieler\":{},\"text\":{}{}}}", list.empty() ? "" : ",",
                                k.id, k.player, jsonString(k.name), jsonString(k.text),
                                c ? std::format(",\"x\":{:.1f},\"z\":{:.1f},\"blick_grad\":{:.0f}", c->state.feet.x,
                                                c->state.feet.z, c->state.yaw * 180.0f / kPi)
                                  : std::string());
        }
        if (!kiQueue_.empty()) kiThinkingUntil_ = now + kKiThinkingSeconds; // bis zur Antwort ("say")
        kiQueue_.clear();
        return ok(std::format("\"nachrichten\":[{}]", list));
    }

    if (command == "state") return adminStateJson();

    if (command == "say" || command == "sayon") { // Antwort der KI im Chat; "sayon": sie arbeitet danach noch weiter
        if (cleanChat(args).empty()) return fail("Leerer Text.");
        // Längere Antworten auf mehrere Zeilen verteilen (an Leerzeichen)
        std::string rest = cleanChat(args);
        int lines = 0;
        while (!rest.empty() && lines < 4) {
            std::string part = rest;
            if (part.size() > (size_t)kMaxChatBytes) {
                size_t cut = part.rfind(' ', kMaxChatBytes);
                if (cut == std::string::npos || cut < 40) cut = kMaxChatBytes;
                while (cut > 0 && ((unsigned char)part[cut] & 0xC0) == 0x80) --cut;
                part = rest.substr(0, cut);
            }
            rest = cleanChat(rest.substr(part.size()));
            addChatLine(ChatLine::Kind::Ki, "KI", part, now);
            ++lines;
        }
        kiThinkingUntil_ = command == "sayon" ? now + kKiThinkingSeconds : 0;
        return ok();
    }
    if (command == "thinking") { // "KI überlegt" zeigen (1) bzw. beenden (0), ohne etwas zu schreiben
        kiThinkingUntil_ = nextWord(args) == "0" ? 0 : now + kKiThinkingSeconds;
        return ok();
    }

    if (command == "spawn") { // spawn ANZAHL SPIELER_ID ABSTAND: Waldwesen vor einem Spieler
        if (!defenseMode()) return fail("Gegner (Waldwesen) gibt es nur im Spielmodus Verteidigung.");
        if (defense_.phase == DefensePhase::Won || defense_.phase == DefensePhase::Lost)
            return fail("Die Partie ist vorbei – erst neu starten.");
        int count = 1, player = -1;
        float distance = 6.0f;
        const std::string a = nextWord(args), b = nextWord(args), c = nextWord(args);
        if (!a.empty() && !parse(a, count)) return fail("ANZAHL ist keine Zahl.");
        if (!b.empty() && !parse(b, player)) return fail("SPIELER_ID ist keine Zahl.");
        if (!c.empty() && !parse(c, distance)) return fail("ABSTAND ist keine Zahl.");
        count = std::clamp(count, 1, 30);
        distance = std::clamp(distance, 2.0f, 60.0f);
        const Client* target = clientById(player);
        if (!target) return fail("Diesen Spieler gibt es nicht (spieler_id aus der Nachricht bzw. dem Spielzustand).");
        if (defense_.phase != DefensePhase::Attack) // Werte der laufenden Runde (sonst stehen die vom letzten Angriff)
            wave_ = waveFor(world_.settings(), defense_.round, std::max(1, activeCount()));
        const float yaw = target->state.yaw;
        const Vec3 forward{std::sin(yaw), 0, -std::cos(yaw)}, side{-forward.z, 0, forward.x};
        int spawned = 0;
        for (int i = 0; i < count && (int)monsters_.size() < kMaxMonsters; ++i, ++spawned) {
            const float across = ((float)i - (float)(count - 1) * 0.5f) * 1.6f; // nebeneinander, Front zum Spieler
            const float back = (float)(i / 8) * 2.0f;
            const Vec3 p = target->state.feet + forward * (distance + back) + side * across;
            spawnMonsterAt(p.x, p.z, now);
        }
        defenseDirty_ = true;
        serverLog("KI: {} Waldwesen vor {}", spawned, target->name);
        return ok(std::format("\"gespawnt\":{}", spawned));
    }

    if (command == "killall") { // alle Gegner (Waldwesen bzw. der NPC im freien Spiel) besiegen
        int killed = 0;
        for (Monster& m : monsters_)
            if (m.life.alive()) {
                m.life.health = 0;
                m.removeAt = now + kCorpseSeconds;
                ++killed;
            }
        if (defenseMode() && defense_.phase == DefensePhase::Attack) monstersToSpawn_ = 0;
        for (Client& c : clients_)
            if (c.active && c.npc && c.life.alive()) {
                applyHit(c.life, 100000, kNoAttacker, now);
                ++killed;
            }
        serverLog("KI: {} Gegner besiegt", killed);
        return ok(std::format("\"besiegt\":{}", killed));
    }

    if (command == "restart") { // Partie neu (Verteidigung) bzw. alle Spieler frisch ins Lager (freies Spiel)
        if (defenseMode()) {
            resetDefense(now);
            serverLog("KI: Partie neu begonnen");
            return ok("\"was\":\"Verteidigung von vorn: Runde 1, Nexus und Bauten zurückgesetzt\"");
        }
        for (Client& c : clients_) {
            if (!c.active) continue;
            c.state = campSpawn(c.faction);
            respawn(c.life, maxHealth(c.inventory.equipment()), now);
            if (c.npc) c.brain.lastFeet = c.state.feet;
        }
        serverLog("KI: alle Spieler zurück ins Lager");
        return ok("\"was\":\"alle Spieler mit vollem Leben zurück in ihr Lager\"");
    }

    if (command == "phase") { // Verteidigung: nächste Phase (Angriff starten bzw. beenden)
        if (!defenseMode()) return fail("Nur im Spielmodus Verteidigung.");
        if (defense_.phase == DefensePhase::Setup || defense_.phase == DefensePhase::Prepare) {
            beginAttack(now);
            nextSpawnAt_ = now;
            return ok("\"was\":\"Angriff beginnt\"");
        }
        if (defense_.phase == DefensePhase::Attack) {
            endAttack(now);
            return ok("\"was\":\"Angriff beendet\"");
        }
        return fail("Die Partie ist vorbei – erst neu starten.");
    }

    if (command == "heal" || command == "resources") { // heal|resources SPIELER_ID (oder -1 = alle)
        const std::string a = nextWord(args);
        int player = -1;
        if (!a.empty() && !parse(a, player)) return fail("SPIELER_ID ist keine Zahl.");
        int n = 0;
        for (size_t i = 0; i < clients_.size(); ++i) {
            Client& c = clients_[i];
            if (!c.active || c.npc || (player >= 0 && (int)i != player)) continue;
            if (command == "heal") {
                if (c.life.alive()) c.life.health = maxHealth(c.inventory.equipment());
            } else {
                for (ItemId item : {kItemWood, kItemStone, kItemIronOre, kItemGold}) addItem(c.inventory, item, 50);
                ++c.inventoryRevision;
                ++c.inventoryGrants;
                c.inventoryDirty = true;
            }
            ++n;
        }
        return n > 0 ? ok(std::format("\"spieler\":{}", n)) : fail("Keinen passenden Spieler gefunden.");
    }

    if (command == "time") { // time STUNDEN (0..24)
        float hours = 0;
        if (!parse(nextWord(args), hours)) return fail("STUNDEN ist keine Zahl.");
        clock_ = clockAtHours(hours, clock_.moonPhase, clock_);
        serverLog("KI: Uhr auf {}", clockText(clock_));
        return ok(std::format("\"uhrzeit\":{}", jsonString(clockText(clock_))));
    }

    return fail(std::format("Unbekannter Befehl \"{}\".", command));
}

// Warten Wünsche und läuft keine KI, Claude Code starten (alle 0,25 s geprüft). Hat sie nach dem Ende nie nachgefragt,
// ging der Start schief (nicht angemeldet, Netz, ...): Hinweis im Chat, die Ausgabe steht in ki.log im Weltordner
void Server::updateKi(double now) {
    if (tick_ % kChatRepeatTicks != 0) return;
    const bool running = kiRunner_.running();
    if (!running && kiWasRunning_) {
        kiWasRunning_ = false;
        if (kiPolledAt_ < kiStartedAt_) {
            addChatLine(ChatLine::Kind::System, "", "Die KI konnte nicht antworten (Ausgabe: ki.log im Weltordner).", now);
            kiQueue_.clear();
            kiRetryAt_ = now + 20.0;
        }
        if (kiQueue_.empty()) kiThinkingUntil_ = 0;
        serverLog("KI: Claude Code beendet");
    }
    if (!kiAuto_ || kiQueue_.empty() || running || now < kiRetryAt_) return;
    std::string error;
    if (kiRunner_.start(config_.port, store_.dir() / "ki.log", error)) {
        kiWasRunning_ = true;
        kiStartedAt_ = now;
        kiThinkingUntil_ = now + kKiThinkingSeconds;
        serverLog("KI: Claude Code gestartet");
    } else {
        addChatLine(ChatLine::Kind::System, "", "KI: " + error, now);
        kiQueue_.clear();
        kiThinkingUntil_ = 0;
        kiRetryAt_ = now + 20.0;
    }
}
