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
#include "world/Wind.h"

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
        fields += std::format(",\"verteidigung\":{{\"phase\":{},\"runde\":{},\"runden\":{},\"nexus_leben\":{},"
                              "\"nexus_x\":{:.1f},\"nexus_z\":{:.1f},\"gegner\":{},\"wachen\":{}}}",
                              jsonString(defensePhaseName(defense_.phase)), defense_.round, defense_.rounds,
                              defense_.nexusHealth, defense_.nexusX, defense_.nexusZ, waveMonsters(), guardCount());
    }
    return ok(fields);
}

// ---------------------------------------------------------------------------
// Server-API: jeder Befehl mit Argumenten und Beschreibung. Projektregel (CLAUDE.md): was der Server kann, bekommt hier
// einen Befehl – dann können ihn die KI (tools/mcp, Werkzeug server_befehl) und später Mods nutzen. "help" liefert die
// Liste, neue Befehle brauchen keine Änderung am MCP-Server. Spieler-IDs wie in "state"; -1 = alle (wo erlaubt).
// ---------------------------------------------------------------------------
struct Server::AdminCommand {
    const char* name;
    const char* args; // Argumente für die Hilfe, z. B. "SPIELER_ID X Z"
    const char* help;
    std::string (*run)(Server& s, std::string& args, double now);
};

const std::vector<Server::AdminCommand>& Server::adminCommands() {
    // Hilfen für die Befehle: Zahl lesen bzw. Spieler finden
    static const auto number = [](std::string& args, auto& value) { return parse(nextWord(args), value); };
    static const std::vector<AdminCommand> commands = {
        {"help", "", "Alle Befehle mit Argumenten und Beschreibung", [](Server&, std::string&, double) {
             std::string list;
             for (const AdminCommand& c : adminCommands())
                 list += std::format("{}{{\"befehl\":{},\"argumente\":{},\"beschreibung\":{}}}", list.empty() ? "" : ",",
                                     jsonString(c.name), jsonString(c.args), jsonString(c.help));
             return ok(std::format("\"befehle\":[{}]", list));
         }},
        {"ping", "", "Lebenszeichen: Name und Port des Servers", [](Server& s, std::string&, double) {
             return ok(std::format("\"name\":{},\"port\":{}", jsonString(s.config_.name), s.config_.port));
         }},
        {"state", "", "Spielmodus, Uhrzeit, Spieler (id, Position, Leben); Verteidigung: Phase, Runde, Nexus, Gegner",
         [](Server& s, std::string&, double) { return s.adminStateJson(); }},
        {"poll", "", "Neue \"/ki\"-Wünsche aus dem Chat abholen (danach zeigt der Chat \"KI überlegt\")",
         [](Server& s, std::string&, double now) {
             s.kiPolledAt_ = now;
             std::string list;
             for (const KiRequest& k : s.kiQueue_) {
                 const Client* c = s.clientById(k.player);
                 list += std::format("{}{{\"id\":{},\"spieler_id\":{},\"spieler\":{},\"text\":{}{}}}",
                                     list.empty() ? "" : ",", k.id, k.player, jsonString(k.name), jsonString(k.text),
                                     c ? std::format(",\"x\":{:.1f},\"z\":{:.1f},\"blick_grad\":{:.0f}", c->state.feet.x,
                                                     c->state.feet.z, c->state.yaw * 180.0f / kPi)
                                       : std::string());
             }
             if (!s.kiQueue_.empty()) s.kiThinkingUntil_ = now + kKiThinkingSeconds; // bis zur Antwort ("say")
             s.kiQueue_.clear();
             return ok(std::format("\"nachrichten\":[{}]", list));
         }},
        {"say", "TEXT", "Antwort der KI in den Chat (alle sehen sie); beendet \"KI überlegt\"",
         [](Server& s, std::string& args, double now) { return s.kiSay(args, false, now); }},
        {"sayon", "TEXT", "Wie say, aber \"KI überlegt\" bleibt (Zwischenstand)",
         [](Server& s, std::string& args, double now) { return s.kiSay(args, true, now); }},
        {"thinking", "0|1", "\"KI überlegt\" zeigen bzw. beenden", [](Server& s, std::string& args, double now) {
             s.kiThinkingUntil_ = nextWord(args) == "0" ? 0 : now + kKiThinkingSeconds;
             return ok();
         }},
        {"chat", "TEXT", "Hinweis des Servers in den Chat (ohne Absender)", [](Server& s, std::string& args, double now) {
             if (cleanChat(args).empty()) return fail("Leerer Text.");
             s.addChatLine(ChatLine::Kind::System, "", args, now);
             return ok();
         }},
        {"spawn", "ANZAHL SPIELER_ID ABSTAND",
         "Verteidigung: Waldwesen vor einem Spieler (Blickrichtung, nebeneinander; Anzahl 1..30, Abstand 2..60 m)",
         [](Server& s, std::string& args, double now) {
             if (!s.defenseMode()) return fail("Gegner (Waldwesen) gibt es nur im Spielmodus Verteidigung.");
             if (s.defense_.phase == DefensePhase::Won || s.defense_.phase == DefensePhase::Lost)
                 return fail("Die Partie ist vorbei – erst neu starten.");
             int count = 1, player = -1;
             float distance = 6.0f;
             const std::string a = nextWord(args), b = nextWord(args), c = nextWord(args);
             if (!a.empty() && !parse(a, count)) return fail("ANZAHL ist keine Zahl.");
             if (!b.empty() && !parse(b, player)) return fail("SPIELER_ID ist keine Zahl.");
             if (!c.empty() && !parse(c, distance)) return fail("ABSTAND ist keine Zahl.");
             count = std::clamp(count, 1, 30);
             distance = std::clamp(distance, 2.0f, 60.0f);
             const Client* target = s.clientById(player);
             if (!target) return fail("Diesen Spieler gibt es nicht (spieler_id aus poll bzw. state).");
             const float yaw = target->state.yaw;
             const Vec3 forward{std::sin(yaw), 0, -std::cos(yaw)}, side{-forward.z, 0, forward.x};
             int spawned = 0;
             for (int i = 0; i < count && (int)s.monsters_.size() < kMaxMonsters; ++i, ++spawned) {
                 const float across = ((float)i - (float)(count - 1) * 0.5f) * 1.6f;
                 const Vec3 p = target->state.feet + forward * (distance + (float)(i / 8) * 2.0f) + side * across;
                 s.spawnMonsterAt(p.x, p.z, now);
             }
             s.defenseDirty_ = true;
             serverLog("API: {} Waldwesen vor {}", spawned, target->name);
             return ok(std::format("\"gespawnt\":{}", spawned));
         }},
        {"killall", "", "Alle Gegner besiegen: Waldwesen bzw. den NPC im freien Spiel",
         [](Server& s, std::string&, double now) {
             int killed = 0;
             for (Monster& m : s.monsters_) // auch die Wachen der Karte (zurück mit "guards reset")
                 if (m.life.alive()) {
                     s.defeatMonster(m, now);
                     ++killed;
                 }
             if (s.defenseMode() && s.defense_.phase == DefensePhase::Attack) s.monstersToSpawn_ = 0;
             if (s.defenseMode()) s.saveDefense(); // besiegte Wachen gleich festhalten
             for (Client& c : s.clients_)
                 if (c.active && c.npc && c.life.alive()) {
                     applyHit(c.life, 100000, kNoAttacker, now);
                     ++killed;
                 }
             serverLog("API: {} Gegner besiegt", killed);
             return ok(std::format("\"besiegt\":{}", killed));
         }},
        {"restart", "", "Verteidigung: Partie von vorn; freies Spiel: alle Spieler mit vollem Leben zurück ins Lager",
         [](Server& s, std::string&, double now) {
             if (s.defenseMode()) {
                 s.resetDefense(now);
                 serverLog("API: Partie neu begonnen");
                 return ok("\"was\":\"Verteidigung von vorn: Runde 1, Nexus und Bauten zurückgesetzt\"");
             }
             for (Client& c : s.clients_) {
                 if (!c.active) continue;
                 c.state = s.campSpawn(c.faction);
                 ++c.life.lives; // Sprung (nicht interpolieren)
                 respawn(c.life, maxHealth(c.inventory.equipment()), now);
                 if (c.npc) c.brain.lastFeet = c.state.feet;
             }
             serverLog("API: alle Spieler zurück ins Lager");
             return ok("\"was\":\"alle Spieler mit vollem Leben zurück in ihr Lager\"");
         }},
        {"phase", "", "Verteidigung: in der Vorbereitung den Angriff starten, im Angriff die Runde beenden",
         [](Server& s, std::string&, double now) {
             if (!s.defenseMode()) return fail("Nur im Spielmodus Verteidigung.");
             const std::string phase = s.skipPhase(now);
             if (phase.empty()) return fail("Die Partie ist vorbei – erst neu starten.");
             return ok(std::format("\"was\":\"Phase jetzt: {}\"", phase));
         }},
        {"nexusheal", "", "Verteidigung: Nexus wieder auf volles Leben", [](Server& s, std::string&, double) {
             if (!s.defenseMode()) return fail("Nur im Spielmodus Verteidigung.");
             s.defense_.nexusHealth = kNexusHealth;
             s.defenseDirty_ = true;
             return ok();
         }},
        {"heal", "SPIELER_ID|-1", "Volles Leben (lebende Spieler)", [](Server& s, std::string& args, double) {
             int player = -1, n = 0;
             if (!args.empty() && !number(args, player)) return fail("SPIELER_ID ist keine Zahl.");
             for (size_t i = 0; i < s.clients_.size(); ++i) {
                 Client& c = s.clients_[i];
                 if (!c.active || (player >= 0 && (int)i != player) || !c.life.alive()) continue;
                 c.life.health = maxHealth(c.inventory.equipment());
                 ++n;
             }
             return n > 0 ? ok(std::format("\"spieler\":{}", n)) : fail("Keinen passenden Spieler gefunden.");
         }},
        {"give", "SPIELER_ID|-1 GEGENSTAND_ID ANZAHL",
         "Gegenstände geben (IDs siehe items; Rohstoffe ohne Obergrenze, sonst so viel in die Tasche passt)",
         [](Server& s, std::string& args, double) {
             int player = -1, item = 0, count = 1;
             if (!number(args, player) || !number(args, item)) return fail("SPIELER_ID und GEGENSTAND_ID angeben.");
             if (!args.empty() && !number(args, count)) return fail("ANZAHL ist keine Zahl.");
             if (!findItem((ItemId)item)) return fail("Diesen Gegenstand gibt es nicht (siehe items).");
             int given = 0;
             for (size_t i = 0; i < s.clients_.size(); ++i) {
                 Client& c = s.clients_[i];
                 if (!c.active || c.npc || (player >= 0 && (int)i != player)) continue;
                 given += addItem(c.inventory, (ItemId)item, std::clamp(count, 1, 100000));
                 ++c.inventoryRevision;
                 ++c.inventoryGrants;
                 c.inventoryDirty = true;
             }
             return ok(std::format("\"gegeben\":{}", given));
         }},
        {"resources", "SPIELER_ID|-1", "Je 50 Holz, Stein, Eisenerz und Gold", [](Server& s, std::string& args, double) {
             int player = -1, n = 0;
             if (!args.empty() && !number(args, player)) return fail("SPIELER_ID ist keine Zahl.");
             for (size_t i = 0; i < s.clients_.size(); ++i) {
                 Client& c = s.clients_[i];
                 if (!c.active || c.npc || (player >= 0 && (int)i != player)) continue;
                 for (ItemId item : kMaterials) addItem(c.inventory, item, 50);
                 ++c.inventoryRevision;
                 ++c.inventoryGrants;
                 c.inventoryDirty = true;
                 ++n;
             }
             return n > 0 ? ok(std::format("\"spieler\":{}", n)) : fail("Keinen passenden Spieler gefunden.");
         }},
        {"items", "", "Alle Gegenstände mit ID und Name", [](Server&, std::string&, double) {
             std::string list;
             for (ItemId id = 1; const ItemDef* def = findItem(id); ++id)
                 list += std::format("{}{{\"id\":{},\"name\":{}}}", list.empty() ? "" : ",", id, jsonString(def->name));
             return ok(std::format("\"gegenstaende\":[{}]", list));
         }},
        {"teleport", "SPIELER_ID X Z", "Spieler an eine Stelle versetzen (m, auf den Boden)",
         [](Server& s, std::string& args, double) {
             int player = -1;
             float x = 0, z = 0;
             if (!number(args, player) || !number(args, x) || !number(args, z)) return fail("SPIELER_ID X Z angeben.");
             Client* c = s.clientById(player);
             if (!c) return fail("Diesen Spieler gibt es nicht.");
             x = std::clamp(x, -World::kPlayerLimit, World::kPlayerLimit);
             z = std::clamp(z, -World::kPlayerLimit, World::kPlayerLimit);
             c->state = spawnPlayerState(s.world_, x, z, c->state.yaw);
             ++c->life.lives; // der Client springt, statt zu gleiten
             if (c->npc) c->brain.lastFeet = c->state.feet;
             return ok();
         }},
        {"tostart", "SPIELER_ID", "Verteidigung: Spieler mit vollem Leben an den Startpunkt der Karte (wie der Knoten)",
         [](Server& s, std::string& args, double now) {
             int player = -1;
             if (!s.defenseMode()) return fail("Nur im Spielmodus Verteidigung.");
             if (!number(args, player) || !s.clientById(player)) return fail("Diesen Spieler gibt es nicht.");
             const double in[1] = {(double)player};
             s.logicNow_ = now;
             s.logicCall(LogicFn::SendPlayerToStart, in, nullptr, {});
             return ok();
         }},
        {"power", "SPIELER_ID FAEHIGKEIT SEKUNDEN",
         "Seitenansicht: Fähigkeit geben (1 = Doppelsprung; Sekunden 0 = dauerhaft) bzw. mit FAEHIGKEIT 0 alle nehmen",
         [](Server& s, std::string& args, double now) {
             int player = -1, power = 1;
             float seconds = 0;
             if (!number(args, player) || !s.clientById(player)) return fail("Diesen Spieler gibt es nicht.");
             number(args, power);
             number(args, seconds);
             const double in[3] = {(double)player, (double)power, (double)seconds};
             s.logicNow_ = now;
             s.logicCall(power <= 0 ? LogicFn::TakePowers : LogicFn::GivePower, in, nullptr, {});
             return ok(std::format("\"faehigkeiten\":{}", s.clientById(player)->state.powers));
         }},
        // --- Abfragen: was der Server weiß (nur lesen) ---
        {"player", "SPIELER_ID",
         "Alles über einen Spieler: Leben, Ausdauer, Position, Ausrüstung, Tasche, Rohstoffe, Tode, Bett, bereit",
         [](Server& s, std::string& args, double now) {
             int player = -1;
             if (!number(args, player)) return fail("SPIELER_ID angeben (siehe players).");
             const Client* c = s.clientById(player);
             if (!c) return fail("Diesen Spieler gibt es nicht.");
             return ok(s.playerJson(*c, now));
         }},
        {"players", "", "Alle Spieler (auch der NPC) mit allen Angaben wie bei player", [](Server& s, std::string&, double now) {
             std::string list;
             for (const Client& c : s.clients_)
                 if (c.active) list += (list.empty() ? "{" : ",{") + s.playerJson(c, now) + "}";
             return ok(std::format("\"spieler\":[{}]", list));
         }},
        {"monsters", "",
         "Verteidigung: alle Gegner mit Vorlage, Leben, Position, ob sie laufen und ob sie Wache der Karte sind",
         [](Server& s, std::string&, double) {
             std::string list;
             for (const Monster& m : s.monsters_)
                 list += std::format("{}{{\"id\":{},\"vorlage\":{},\"leben\":{},\"max_leben\":{},\"lebt\":{},"
                                     "\"x\":{:.1f},\"z\":{:.1f},\"laeuft\":{},\"schaden\":{},\"wache\":{}}}",
                                     list.empty() ? "" : ",", m.id, jsonString(s.defOf(m).name), m.life.health,
                                     m.maxHealth, m.life.alive() ? "true" : "false", m.state.feet.x, m.state.feet.z,
                                     m.moving ? "true" : "false", m.damage, m.guard ? "true" : "false");
             return ok(std::format("\"gegner\":[{}]", list));
         }},
        {"guards", "[reset]",
         "Verteidigung: Wachen der Karte (Gegner, die die Szene an feste Plätze stellt) mit Objektnummer, Vorlage, "
         "Platz, Leben; \"reset\" stellt vorher alle neu auf, auch die besiegten",
         [](Server& s, std::string& args, double) {
             if (!s.defenseMode()) return fail("Nur im Spielmodus Verteidigung.");
             if (nextWord(args) == "reset") {
                 s.guardsDefeated_.clear();
                 s.placeGuards();
                 s.defenseDirty_ = true;
                 s.saveDefense();
                 serverLog("API: Wachen neu aufgestellt");
             }
             std::string list;
             for (const PlacedEnemy& e : s.mapGuards_) {
                 const auto m = std::ranges::find_if(s.monsters_, [&](const Monster& o) {
                     return o.guard && o.entity == e.entity && o.life.alive();
                 });
                 const bool alive = m != s.monsters_.end();
                 list += std::format("{}{{\"objekt\":{},\"vorlage\":{},\"x\":{:.1f},\"z\":{:.1f},\"lebt\":{},"
                                     "\"leben\":{},\"gegner_id\":{}}}",
                                     list.empty() ? "" : ",", e.entity,
                                     jsonString(alive ? s.defOf(*m).name : e.templateName), e.position.x, e.position.z,
                                     alive ? "true" : "false", alive ? m->life.health : 0, alive ? m->id : 0);
             }
             return ok(std::format("\"wachen\":[{}],\"lebend\":{}", list, s.guardCount()));
         }},
        {"logic", "",
         "Logik des Spielmodus (Projekt aus dem Editor): Projekt, Karte (Szene, leer = Tal aus Seed), Spielart, Phasen, "
         "Variablen mit Werten, bisheriger Aufwand",
         [](Server& s, std::string&, double) {
             if (!s.defenseMode()) return fail("Nur im Spielmodus Verteidigung.");
             std::string variables, phases;
             for (const LogicProgram::Variable& v : s.logic_.program().variables)
                 variables += std::format("{}{}:{}", variables.empty() ? "" : ",", jsonString(v.name), s.logic_.value(v));
             for (const ModePhase& p : s.project_.mode.phases)
                 phases += std::format("{}{}", phases.empty() ? "" : ",", jsonString(p.name));
             const LogicVm::Stats& stats = s.logic_.stats();
             return ok(std::format("\"projekt\":{},\"karte\":{},\"spielart\":{},\"spielmodus\":{},\"phase\":{},\"phasen\":[{}],"
                                   "\"variablen\":{{{}}},\"ereignisse\":{},\"anweisungen\":{},\"millisekunden\":{:.3f}",
                                   jsonString(s.project_.name), jsonString(s.scene_ ? s.scene_->name : std::string()),
                                   jsonString(s.sideRules() ? "Seitenansicht" : "Standard"),
                                   jsonString(s.project_.mode.name),
                                   jsonString(s.project_.mode.phases[(size_t)s.phaseIndex_].name), phases, variables,
                                   stats.events, stats.instructions, stats.seconds * 1000.0));
         }},
        {"variable", "NAME WERT", "Variable der Logik setzen, z. B. Runde 5 (Namen: Befehl logic)",
         [](Server& s, std::string& args, double) {
             if (!s.defenseMode()) return fail("Nur im Spielmodus Verteidigung.");
             // Der Name darf Leerzeichen haben: das letzte Wort ist der Wert
             const size_t split = args.find_last_of(' ');
             double value = 0;
             if (split == std::string::npos || !parse(std::string_view(args).substr(split + 1), value))
                 return fail("Erwartet: NAME WERT (WERT ist eine Zahl; Wahrheit: 0 oder 1).");
             std::string name = args.substr(0, split);
             while (!name.empty() && name.back() == ' ') name.pop_back();
             const LogicProgram::Variable* variable = s.logic_.program().variable(name);
             if (!variable) return fail("Diese Variable gibt es nicht (Namen: Befehl logic).");
             s.logic_.setValue(*variable, value);
             s.syncShownVariables();
             s.saveDefense();
             serverLog("API: Variable {} = {}", name, value);
             return ok();
         }},
        {"defense", "",
         "Verteidigung: Phase, Runde, Restzeit, Nexus, Gegner (lebend, noch zu kommen), Bereit-Stimmen, Betten, Bauteile",
         [](Server& s, std::string&, double) {
             if (!s.defenseMode()) return fail("Nur im Spielmodus Verteidigung.");
             const DefenseState& d = s.defense_;
             const int alive = s.waveMonsters(); // ohne die Wachen der Karte (eigener Wert)
             std::string beds;
             for (const auto& [key, bed] : s.beds_) {
                 std::string owner = "?";
                 for (const Client& c : s.clients_)
                     if (c.active && c.key == key) owner = c.name;
                 beds += std::format("{}{{\"spieler\":{},\"x\":{:.1f},\"z\":{:.1f}}}", beds.empty() ? "" : ",",
                                     jsonString(owner), bed.x, bed.z);
             }
             return ok(std::format(
                 "\"phase\":{},\"runde\":{},\"runden\":{},\"restzeit_s\":{:.0f},\"nexus_leben\":{},\"nexus_max\":{},"
                 "\"nexus_x\":{:.1f},\"nexus_z\":{:.1f},\"nexus_versetzbar\":{},\"gegner_lebend\":{},"
                 "\"gegner_kommen_noch\":{},\"gegner_uebrig\":{},\"bereit\":{},\"abstimmende\":{},\"dorf_x\":{:.1f},"
                 "\"dorf_z\":{:.1f},\"gebiet_radius_m\":{:.0f},\"bauteile\":{},\"wachen_lebend\":{},\"wachen\":{},"
                 "\"betten\":[{}]",
                 jsonString(defensePhaseName(d.phase)), d.round, d.rounds, d.secondsLeft, d.nexusHealth, kNexusHealth,
                 d.nexusX, d.nexusZ, d.nexusMovable ? "true" : "false", alive, s.monstersToSpawn_, d.enemiesLeft,
                 s.readyCount(), s.activeCount(), d.villageX, d.villageZ, areaRadius(s.world_.settings()),
                 s.pieces_.size(), s.guardCount(), s.mapGuards_.size(), beds));
         }},
        {"world", "", "Welt: Seed, Spielmodus, Welteinstellungen, Bäume (gefällt), Spieler online/maximal",
         [](Server& s, std::string&, double now) {
             const WorldSettings& w = s.world_.settings();
             return ok(std::format(
                 "\"seed\":{},\"modus\":{},\"berge\":{},\"berge_im_tal\":{},\"seen\":{},\"fluesse\":{},\"wald\":{},"
                 "\"wetterart\":{},\"tag_minuten\":{},\"nacht_minuten\":{},\"baeume\":{},\"baeume_gefaellt\":{},"
                 "\"spieler_online\":{},\"spieler_max\":{},\"welt\":{}",
                 s.world_.seed(), jsonString(gameModeName(w.mode)), w.mountains, w.valleyMountains, w.lakes, w.rivers,
                 w.trees, w.weather, w.dayMinutes, w.nightMinutes, s.forest_.size(), s.forest_.felledTrees(now).size(),
                 s.activeCount(), s.config_.maxPlayers, jsonString(pathToUtf8(s.store_.dir().filename()))));
         }},
        {"billets", "", "Holzscheite zerhackter Stämme, die noch liegen: Baum, Nummer und Lage (x, z in m)",
         [](Server& s, std::string&, double) {
             std::vector<Forest::BilletPile> piles;
             s.forest_.piles(piles);
             std::string list;
             for (const Forest::BilletPile& p : piles)
                 for (int i = 0; i < kMaxBillets; ++i) {
                     if (!(p.mask & (1u << i))) continue;
                     const BilletSpot spot = s.forest_.billetSpotOf(s.world_, p.tree, i);
                     list += std::format("{}{{\"baum\":{},\"nr\":{},\"x\":{:.1f},\"z\":{:.1f}}}",
                                         list.empty() ? "" : ",", p.tree, i, spot.pos.x, spot.pos.z);
                 }
             return ok("\"holzscheite\":[" + list + "]");
         }},
        {"time", "[STUNDEN]",
         "Ohne Zahl: Uhrzeit, Tag/Nacht, Mond, Bewölkung, Wind. Mit Zahl: Uhr für alle stellen (0..24)",
         [](Server& s, std::string& args, double) {
             if (args.find_first_not_of(' ') == std::string::npos) {
                 const double serverSeconds = (double)s.tick_ / kTickRate;
                 const uint32_t seed = s.world_.seed();
                 return ok(std::format(
                     "\"uhrzeit\":{},\"stunden\":{:.2f},\"nacht\":{},\"mond\":{},\"bewoelkung\":{:.2f},"
                     "\"schleierwolken\":{:.2f},\"wind\":{:.2f},\"zeit_steht\":{},\"wetter_fest\":{}",
                     jsonString(clockText(s.clock_)), s.clock_.hours(), s.clock_.isNight() ? "true" : "false",
                     jsonString(moonPhaseName(s.clock_.moonPhase)), cloudCover(s.clock_, serverSeconds, seed),
                     cirrusAmount(s.clock_, serverSeconds, seed), windStrength(s.clock_, serverSeconds, seed),
                     s.clock_.stopped ? "true" : "false", s.clock_.clouds >= 0 ? "true" : "false"));
             }
             float hours = 0;
             if (!number(args, hours)) return fail("STUNDEN ist keine Zahl.");
             s.clock_ = clockAtHours(hours, s.clock_.moonPhase, s.clock_);
             return ok(std::format("\"uhrzeit\":{}", jsonString(clockText(s.clock_))));
         }},
        {"clockstop", "0|1", "Zeit anhalten (1) bzw. weiterlaufen lassen (0)", [](Server& s, std::string& args, double) {
             s.clock_.stopped = nextWord(args) == "1";
             return ok();
         }},
        {"clouds", "0..1|-1", "Bewölkung fest (0 klar .. 1 bedeckt) bzw. -1 = Wetter wechselt",
         [](Server& s, std::string& args, double) {
             float v = 0;
             if (!number(args, v)) return fail("Zahl angeben.");
             s.clock_.clouds = v < 0 ? -1.0f : std::min(v, 1.0f);
             return ok();
         }},
        {"wind", "0..1|-1", "Windstärke fest (1 = Sturm) bzw. -1 = mit dem Wetter", [](Server& s, std::string& args, double) {
             float v = 0;
             if (!number(args, v)) return fail("Zahl angeben.");
             s.clock_.wind = v < 0 ? -1.0f : std::min(v, 1.0f);
             return ok();
         }},
        {"moon", "0..1", "Mondphase (0 Neumond, 0,5 Vollmond)", [](Server& s, std::string& args, double) {
             float v = 0;
             if (!number(args, v)) return fail("Zahl angeben.");
             s.clock_.moonPhase = std::clamp(v, 0.0f, 0.999f);
             return ok();
         }},
        {"npcs", "0|1", "Freies Spiel: NPC anhalten (1) bzw. laufen lassen (0)", [](Server& s, std::string& args, double) {
             s.npcsPaused_ = nextWord(args) == "1";
             s.playerListDirty_ = true;
             return ok();
         }},
        {"save", "", "Welt und Spielstände jetzt speichern", [](Server& s, std::string&, double now) {
             s.saveForest(now);
             const int saved = s.saveAll(now);
             s.saveClock();
             if (s.defenseMode()) s.saveDefense();
             return ok(std::format("\"spielstaende\":{}", saved));
         }},
        {"kick", "SPIELER_ID", "Spieler vom Server entfernen", [](Server& s, std::string& args, double) {
             int player = -1;
             if (!number(args, player)) return fail("SPIELER_ID angeben.");
             Client* c = s.clientById(player);
             if (!c || c->npc) return fail("Diesen Spieler gibt es nicht.");
             s.dropClient(*c, "Vom Server entfernt", true);
             return ok();
         }},
    };
    return commands;
}

// Alle Angaben zu einem Spieler (JSON-Felder ohne Klammern), für "player" und "players"
std::string Server::playerJson(const Client& c, double now) const {
    std::string equipment, bag, materials;
    for (int slot = 0; slot < kInventorySlotCount; ++slot) {
        const ItemDef* item = findItem(c.inventory.slots[(size_t)slot]);
        if (!item) continue;
        if (slot < kEquipSlotCount)
            equipment += std::format("{}{}:{}", equipment.empty() ? "" : ",", jsonString(slotName(slot)),
                                     jsonString(item->name));
        else
            bag += std::format("{}{{\"id\":{},\"name\":{},\"anzahl\":{}}}", bag.empty() ? "" : ",", item->id,
                               jsonString(item->name), c.inventory.count(slot));
    }
    for (int m = 0; m < kMaterialCount; ++m)
        materials += std::format("{}{}:{}", materials.empty() ? "" : ",", jsonString(findItem(kMaterials[m])->name),
                                 c.inventory.materials[(size_t)m]);
    std::string bed = "null";
    if (auto it = beds_.find(c.key); it != beds_.end())
        bed = std::format("{{\"x\":{:.1f},\"z\":{:.1f}}}", it->second.x, it->second.z);
    return std::format(
        "\"id\":{},\"name\":{},\"npc\":{},\"fraktion\":{},\"rasse\":{},\"leben\":{},\"max_leben\":{},\"lebt\":{},"
        "\"wiederbelebung_in_s\":{:.0f},\"geschuetzt\":{},\"tode\":{},\"ausdauer\":{:.0f},\"x\":{:.1f},\"y\":{:.1f},"
        "\"z\":{:.1f},\"blick_grad\":{:.0f},\"am_boden\":{},\"bereit\":{},\"bett\":{},\"ausruestung\":{{{}}},"
        "\"tasche\":[{}],\"rohstoffe\":{{{}}}",
        &c - clients_.data(), jsonString(c.name), c.npc ? "true" : "false", jsonString(factionDef(c.faction).name),
        jsonString(raceDef(c.race).name), c.life.health, maxHealth(c.inventory.equipment()),
        c.life.alive() ? "true" : "false", c.life.alive() ? 0.0 : std::max(0.0, c.life.respawnAt - now),
        now < c.life.protectedUntil ? "true" : "false", c.life.lives, c.state.stamina / 10.0f, c.state.feet.x,
        c.state.feet.y, c.state.feet.z, c.state.yaw * 180.0f / kPi, c.state.onGround ? "true" : "false",
        c.ready ? "true" : "false", bed, equipment, bag, materials);
}

std::string Server::kiSay(std::string text, bool goesOn, double now) {
    std::string rest = cleanChat(text);
    if (rest.empty()) return fail("Leerer Text.");
    // Längere Antworten auf mehrere Zeilen verteilen (an Leerzeichen, höchstens 4)
    for (int lines = 0; !rest.empty() && lines < 4; ++lines) {
        std::string part = rest;
        if (part.size() > (size_t)kMaxChatBytes) {
            size_t cut = part.rfind(' ', kMaxChatBytes);
            if (cut == std::string::npos || cut < 40) cut = kMaxChatBytes;
            while (cut > 0 && ((unsigned char)part[cut] & 0xC0) == 0x80) --cut;
            part = rest.substr(0, cut);
        }
        rest = cleanChat(rest.substr(part.size()));
        addChatLine(ChatLine::Kind::Ki, "KI", part, now);
    }
    kiThinkingUntil_ = goesOn ? now + kKiThinkingSeconds : 0;
    return ok();
}

std::string Server::adminCommand(const std::string& command, std::string args, double now) {
    for (const AdminCommand& c : adminCommands())
        if (command == c.name) return c.run(*this, args, now);
    return fail(std::format("Unbekannter Befehl \"{}\" (help zeigt alle).", command));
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
