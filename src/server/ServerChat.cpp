// Chat and AI commands of the server (see Server.h and tools/mcp/README.md).
//
// Chat: players send lines (ChatSendMsg), the server distributes the newest to everyone (ChatMsg). "/ki TEXT"
// additionally lands in a queue for the host's AI: Claude Code with the MCP server from tools/mcp fetches them via
// admin packets, understands the request and sends commands back (spawn enemies, kill all, restart the match, ...).
//
// Admin packets are text over the same UDP port as the game: "B3DAI <request no> <command> <arguments>", answer "B3DAI
// <request no> <JSON>". They only count from this machine (loopback) – the game is a developer game, the AI is only
// offered by the host.

#include "server/Server.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstring>
#include <format>

#include "core/Text.h"
#include "server/ServerLog.h"
#include "world/Wind.h"

namespace {

constexpr std::string_view kAdminMagic = "B3DAI ";
constexpr double kChatRepeatSeconds = 3.0;  // the server repeats the chat this long after the last line
constexpr int    kChatRepeatTicks = 15;     // every 0.25 s
constexpr size_t kChatHistory = 30;         // lines the server keeps
constexpr double kAiOfflineSeconds = 30.0;  // if the MCP server does not ask for this long, the AI counts as absent
constexpr size_t kMaxAiQueue = 20;
constexpr double kAiThinkingSeconds = 90.0; // "AI is thinking" ends at the latest then (in case no answer comes)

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
std::string fail(std::string_view reason) { return std::format("{{\"ok\":false,\"error\":{}}}", jsonString(reason)); }

// Next word from args (separated by spaces); args keeps the rest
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

// Next name from args: a word, or a text in quotes (a name with spaces: "Old tower"); args keeps the rest
std::string nextQuoted(std::string& args) {
    const size_t start = args.find_first_not_of(' ');
    if (start == std::string::npos || args[start] != '"') return nextWord(args);
    const size_t end = args.find('"', start + 1);
    std::string name = args.substr(start + 1, end == std::string::npos ? std::string::npos : end - start - 1);
    args = end == std::string::npos ? std::string() : args.substr(end + 1);
    return name;
}

template <class T>
bool parse(std::string_view text, T& value) {
    if constexpr (std::is_floating_point_v<T>) {
        // from_chars for float exists wherever C++20 is complete – strtof as the safe way
        std::string s(text);
        char* end = nullptr;
        value = (T)std::strtod(s.c_str(), &end);
        return !s.empty() && end == s.c_str() + s.size() && std::isfinite((double)value);
    } else {
        return std::from_chars(text.data(), text.data() + text.size(), value).ec == std::errc{};
    }
}

// Remove control characters (the line goes over the network into the UI), limit the length without cutting UTF-8
std::string cleanChat(std::string_view text) {
    std::string out;
    for (char c : text)
        if ((unsigned char)c >= 0x20) out += c;
    if (out.size() > (size_t)kMaxChatBytes) {
        size_t n = kMaxChatBytes;
        while (n > 0 && ((unsigned char)out[n] & 0xC0) == 0x80) --n; // not in the middle of a character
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
    chatActiveUntil_ = now + kChatRepeatSeconds; // repeat the acknowledgment until the client has it
    if (msg.seq <= client.lastChatSeq) return;  // already arrived (repetition)
    client.lastChatSeq = msg.seq;
    const std::string text = cleanChat(msg.text);
    if (text.empty()) return;
    addChatLine(ChatLine::Kind::Player, client.name, text, now);

    // "/ki TEXT": pass it on to the host's AI
    if (text == "/ki" || text.starts_with("/ki ")) {
        const std::string wish = cleanChat(text.substr(3));
        if (wish.empty()) return;
        if (aiQueue_.size() >= kMaxAiQueue) aiQueue_.pop_front();
        aiQueue_.push_back({.id = nextAiId_++, .player = (uint8_t)(&client - clients_.data()), .name = client.name,
                            .text = wish});
        if (!aiAuto_ && now - aiPolledAt_ > kAiOfflineSeconds)
            addChatLine(ChatLine::Kind::System, "",
                        trKey("The AI is off - the host can turn it on in the pause menu (AI in the chat)."), now);
        else if (aiAuto_) aiThinkingUntil_ = now + kAiThinkingSeconds; // show right away, Claude takes a few seconds to start
    }
}

void Server::sendChat(double now) {
    // "KI überlegt": change immediately, repeat every 2 s to be safe while it applies
    const bool thinking = now < aiThinkingUntil_;
    if (thinking != aiThinkingSent_ || (thinking && tick_ % (2 * kTickRate) == 0)) chatDirty_ = true;
    if (!chatDirty_ && (now >= chatActiveUntil_ || tick_ % kChatRepeatTicks != 0)) return;
    chatDirty_ = false;
    aiThinkingSent_ = thinking;
    ChatMsg msg;
    msg.aiThinking = thinking;
    const size_t first = chat_.size() > (size_t)kChatLinesPerMsg ? chat_.size() - kChatLinesPerMsg : 0;
    msg.lines.assign(chat_.begin() + (ptrdiff_t)first, chat_.end());
    for (Client& c : clients_) {
        if (!c.active) continue;
        msg.ackSeq = c.lastChatSeq;
        send(c, msg);
    }
}

bool Server::handleAdminPacket(const NetAddress& from, const NetAddress& local, std::span<const uint8_t> packet,
                               double now) {
    if (packet.size() < kAdminMagic.size() || memcmp(packet.data(), kAdminMagic.data(), kAdminMagic.size()) != 0)
        return false;
    if (!from.isLoopback()) return true; // from outside: discard silently
    std::string args(reinterpret_cast<const char*>(packet.data()) + kAdminMagic.size(), packet.size() - kAdminMagic.size());
    const std::string request = nextWord(args), command = nextWord(args);
    const std::string reply = std::format("B3DAI {} {}", request, adminCommand(command, args, now));
    socket_.send(from, std::span(reinterpret_cast<const uint8_t*>(reply.data()), reply.size()), &local);
    return true;
}

std::string Server::adminStateJson() const {
    std::string players;
    for (size_t i = 0; i < clients_.size(); ++i) {
        const Client& c = clients_[i];
        if (!c.active) continue;
        players += std::format(
            "{}{{\"id\":{},\"name\":{},\"npc\":{},\"bot\":{},\"faction\":{},\"health\":{},\"x\":{:.1f},\"y\":{:.1f},\"z\":{:.1f},"
            "\"yaw_deg\":{:.0f},\"speed\":{:.1f},\"powers\":{},\"figure\":{},\"chosen\":{}}}",
            players.empty() ? "" : ",", i, jsonString(c.name), c.bot ? "true" : "false", c.bot ? "true" : "false",
            jsonString(factionDef(c.faction).name), c.life.health, c.state.feet.x, c.state.feet.y, c.state.feet.z,
            c.state.yaw * 180.0f / kPi, c.state.velForward, c.state.powers, jsonString(figureKey(c.state.figure)),
            jsonString(c.state.pick == kNoPick ? std::string() : figureDef(c.state.pick).name));
    }
    std::string fields = std::format("\"mode\":{},\"clock\":{},\"players\":[{}]",
                                     jsonString(world_.settings().isMatch() ? "match" : "none"),
                                     jsonString(clockText(clock_)), players);
    {
        std::string structures;
        for (const Structure& s : structures_)
            structures += std::format("{}{{\"name\":{},\"health\":{},\"x\":{:.1f},\"z\":{:.1f}}}", structures.empty() ? "" : ",",
                                      jsonString(s.name), s.health, s.position.x, s.position.z);
        fields += std::format(",\"match\":{{\"phase\":{},\"start_x\":{:.1f},\"start_z\":{:.1f},\"enemies\":{},"
                              "\"guards\":{},\"structures\":[{}]}}",
                              jsonString(phaseKindKey(match_.phase)), start_.x, start_.z, waveMonsters(), guardCount(),
                              structures);
    }
    return ok(fields);
}

// ---------------------------------------------------------------------------
// Server API: every command with arguments and description. Project rule (CLAUDE.md): what the server can do gets a
// command here – then the AI (tools/mcp, tool server_befehl) and later mods can use it. "help" returns the list, new
// commands need no change to the MCP server. Player IDs as in "state"; -1 = all (where allowed).
// ---------------------------------------------------------------------------
struct Server::AdminCommand {
    const char* name;
    const char* args; // arguments for the help, e.g. "PLAYER_ID X Z"
    const char* help;
    std::string (*run)(Server& s, std::string& args, double now);
};

const std::vector<Server::AdminCommand>& Server::adminCommands() {
    // Helpers for the commands: read a number or find a player
    static const auto number = [](std::string& args, auto& value) { return parse(nextWord(args), value); };
    static const std::vector<AdminCommand> commands = {
        {"help", "", "All commands with arguments and description", [](Server&, std::string&, double) {
             std::string list;
             for (const AdminCommand& c : adminCommands())
                 list += std::format("{}{{\"command\":{},\"args\":{},\"description\":{}}}", list.empty() ? "" : ",",
                                     jsonString(c.name), jsonString(c.args), jsonString(c.help));
             return ok(std::format("\"commands\":[{}]", list));
         }},
        {"ping", "", "Sign of life: name and port of the server", [](Server& s, std::string&, double) {
             return ok(std::format("\"name\":{},\"port\":{}", jsonString(s.config_.name), s.config_.port));
         }},
        {"state", "", "Game mode, time of day, players (id, position, health); a match: phase, start place, structures, enemies",
         [](Server& s, std::string&, double) { return s.adminStateJson(); }},
        {"poll", "", "Fetch new \"/ki\" requests from the chat (afterwards the chat shows \"AI is thinking\")",
         [](Server& s, std::string&, double now) {
             s.aiPolledAt_ = now;
             std::string list;
             for (const AiRequest& k : s.aiQueue_) {
                 const Client* c = s.clientById(k.player);
                 list += std::format("{}{{\"id\":{},\"player_id\":{},\"players\":{},\"text\":{}{}}}",
                                     list.empty() ? "" : ",", k.id, k.player, jsonString(k.name), jsonString(k.text),
                                     c ? std::format(",\"x\":{:.1f},\"z\":{:.1f},\"yaw_deg\":{:.0f}", c->state.feet.x,
                                                     c->state.feet.z, c->state.yaw * 180.0f / kPi)
                                       : std::string());
             }
             if (!s.aiQueue_.empty()) s.aiThinkingUntil_ = now + kAiThinkingSeconds; // until the answer ("say")
             s.aiQueue_.clear();
             return ok(std::format("\"messages\":[{}]", list));
         }},
        {"say", "TEXT", "Answer of the AI into the chat (everyone sees it); ends \"AI is thinking\"",
         [](Server& s, std::string& args, double now) { return s.aiSay(args, false, now); }},
        {"sayon", "TEXT", "Like say, but \"AI is thinking\" stays (intermediate state)",
         [](Server& s, std::string& args, double now) { return s.aiSay(args, true, now); }},
        {"thinking", "0|1", "Show or end \"AI is thinking\"", [](Server& s, std::string& args, double now) {
             s.aiThinkingUntil_ = nextWord(args) == "0" ? 0 : now + kAiThinkingSeconds;
             return ok();
         }},
        {"chat", "TEXT", "Notice of the server into the chat (without sender)", [](Server& s, std::string& args, double now) {
             if (cleanChat(args).empty()) return fail("Empty text.");
             s.addChatLine(ChatLine::Kind::System, "", args, now);
             return ok();
         }},
        {"spawn", "COUNT PLAYER_ID DISTANCE",
         "A match: enemies in front of a player (view direction, side by side; count 1..30, distance 2..60 m)",
         [](Server& s, std::string& args, double now) {
             if (s.match_.phase == PhaseKind::Won || s.match_.phase == PhaseKind::Lost)
                 return fail("The match is over – restart it first.");
             int count = 1, player = -1;
             float distance = 6.0f;
             const std::string a = nextWord(args), b = nextWord(args), c = nextWord(args);
             if (!a.empty() && !parse(a, count)) return fail("COUNT is not a number.");
             if (!b.empty() && !parse(b, player)) return fail("PLAYER_ID is not a number.");
             if (!c.empty() && !parse(c, distance)) return fail("DISTANCE is not a number.");
             count = std::clamp(count, 1, 30);
             distance = std::clamp(distance, 2.0f, 60.0f);
             const Client* target = s.clientById(player);
             if (!target) return fail("This player does not exist (player_id from poll or state).");
             const float yaw = target->state.yaw;
             const Vec3 forward{std::sin(yaw), 0, -std::cos(yaw)}, side{-forward.z, 0, forward.x};
             int spawned = 0;
             for (int i = 0; i < count && (int)s.monsters_.size() < kMaxMonsters; ++i, ++spawned) {
                 const float across = ((float)i - (float)(count - 1) * 0.5f) * 1.6f;
                 const Vec3 p = target->state.feet + forward * (distance + (float)(i / 8) * 2.0f) + side * across;
                 s.spawnMonsterAt(p.x, p.z, s.wave_, now);
             }
             s.matchDirty_ = true;
             serverLog("API: {} enemies in front of {}", spawned, target->name);
             return ok(std::format("\"spawned\":{}", spawned));
         }},
        {"killall", "", "Defeat all enemies and computer opponents",
         [](Server& s, std::string&, double now) {
             int killed = 0;
             for (Monster& m : s.monsters_) // also the guards of the map (back with "guards reset")
                 if (m.life.alive()) {
                     s.defeatMonster(m, now);
                     ++killed;
                 }
             if (s.match_.phase == PhaseKind::Attack) s.waves_.clear();
             s.saveMatch(); // record defeated guards right away
             for (Client& c : s.clients_)
                 if (c.active && c.bot && !s.styles_.character(c.character).driveRules() && c.life.alive()) {
                     applyHit(c.life, 100000, kNoAttacker, now, s.vitalsOf(c).respawnSeconds);
                     ++killed;
                 }
             serverLog("API: {} enemies defeated", killed);
             return ok(std::format("\"defeated\":{}", killed));
         }},
        {"restart", "", "The match from the start; where the project has factions all players go back to their camp with full health",
         [](Server& s, std::string&, double now) {
             s.resetMatch(now);
             serverLog("API: match restarted");
             if (!s.project_.hasFactions())
                 return ok("\"what\":\"match from the start: the rule 'New match begins' ran, structures as at the start\"");
             for (Client& c : s.clients_) {
                 if (!c.active) continue;
                 c.state = s.campSpawn(c.faction);
                 ++c.life.lives; // jump (do not interpolate)
                 respawn(c.life, s.vitalsOf(c), startHealth(c.inventory.equipment(), s.vitalsOf(c)), now);
                 if (c.bot) c.brain.lastFeet = c.state.feet;
             }
             serverLog("API: all players back to the camp");
             return ok("\"what\":\"all players back to their camp with full health\"");
         }},
        {"phase", "",
         "As if the time of the current phase were up: the rules of the project decide what follows (the example "
         "Verteidigung: the attack begins, during the attack the round ends)",
         [](Server& s, std::string&, double now) {
             const std::string phase = s.skipPhase(now);
             if (phase.empty()) return fail("The match is over – restart it first.");
             return ok(std::format("\"what\":\"phase now: {}\"", phase));
         }},
        {"templates", "[TYPE]",
         "The templates of the project with all their values - of one base type or type of the project (enemy, weapon), "
         "at most the first 40 -, "
         "without it the names per type only",
         [](Server& s, std::string& args, double) {
             const std::string only = nextQuoted(args);
             std::string list;
             std::map<std::string, std::string> names;
             int shown = 0;
             for (const AssetTemplate& t : s.project_.templates) {
                 names[t.base] += (names[t.base].empty() ? "" : ",") + jsonString(t.name);
                 if (t.base != only || ++shown > 40) continue;
                 std::string values;
                 for (const TemplateProperty& p : t.properties)
                     values += std::format("{}{}:{}", values.empty() ? "" : ",", jsonString(p.name), p.text.empty() ? std::format("{}", p.value) : jsonString(p.text));
                 list += std::format("{}{{\"name\":{},\"values\":{{{}}}}}", list.empty() ? "" : ",", jsonString(t.name), values);
             }
             if (!only.empty()) return ok(std::format("\"templates\":[{}]", list));
             std::string types;
             for (const auto& [type, of] : names) types += std::format("{}{}:[{}]", types.empty() ? "" : ",", jsonString(type), of);
             return ok(std::format("\"types\":{{{}}}", types));
         }},
        {"template", "TEMPLATE FIELD [VALUE]",
         "A value of a template (names with spaces in quotes, FIELD by its key; which: command templates) - with VALUE it is "
         "that one from now on in the running match, for its rules and for all players: a number, 0 or 1, a color #RRGGBB, "
         "an option by its key, a text (the rest of the line; \"\" = empty). Not saved in the project. Who has read it already keeps "
         "what it was: enemies that are there their health, a script its own copy (event \"templates_changed\"). What is built once "
         "(the landscape, the box of a structure, camps) counts from the next start of the world",
         [](Server& s, std::string& args, double) {
             const std::string name = nextQuoted(args), field = nextQuoted(args);
             const int index = s.project_.meantTemplate(name);
             if (index < 0) return fail("No such template (names: command templates).");
             const AssetTemplate& t = s.project_.templates[(size_t)index];
             const TemplateProperty* p = t.find(field);
             if (!p) return fail("The template has no such field (command templates TYPE shows them).");
             const PropertyDef* def = nullptr;
             if (const BaseTypeDef* type = t.def())
                 for (const PropertyDef& d : type->properties)
                     if (d.key == p->name) def = &d;
             if (const size_t first = args.find_first_not_of(' '); first != std::string::npos) {
                 std::string value = args.substr(first);
                 if (value.size() > 1 && value.front() == '"' && value.back() == '"') value = value.substr(1, value.size() - 2);
                 TemplateChange change{t.name, p->name, p->value, p->text};
                 if (def && propertyHasText(def->kind)) {
                     change.text = value;
                 } else {
                     const auto option = def ? std::ranges::find(def->options, value, &PropertyOption::key) : std::vector<PropertyOption>::const_iterator{};
                     if (def && option != def->options.end()) change.value = (double)(option - def->options.begin());
                     else if (!parseNumberText(value, change.value)) return fail("VALUE is no number (nor one of the options).");
                     if (def) change.value = std::clamp(change.value, def->min, def->max);
                 }
                 std::string problem;
                 if (!s.changeTemplates({&change, 1}, problem)) return fail(problem);
             }
             const TemplateProperty* now = s.project_.templates[(size_t)index].find(field);
             return ok(std::format("\"template\":{},\"field\":{},\"value\":{}", jsonString(t.name), jsonString(now->name),
                                   now->text.empty() && !(def && propertyHasText(def->kind)) ? std::format("{}", now->value) : jsonString(now->text)));
         }},
        {"structures", "[TEMPLATE]",
         "The structures of the match (what the rules, the map and the players placed): id, name, template, place, "
         "health, owner (a player), built (by a player), how many enemies have the order to attack it - and how many "
         "there are per template. Without a template only those that stand free or have a name (not every wall); "
         "with one the first 40 of that template",
         [](Server& s, std::string& args, double) {
             std::string only = nextQuoted(args);
             if (const int meant = s.project_.meantTemplate(only); meant >= 0) only = s.project_.templates[(size_t)meant].name;
             std::string list;
             std::map<std::string, int> counts;
             int shown = 0;
             for (const Structure& st : s.structures_) {
                 const StructureDef& def = s.defOf(st);
                 ++counts[def.name];
                 if (only.empty() ? (def.inGrid() && (st.name.empty() || st.name == def.name)) : def.name != only) continue;
                 if (++shown > 40) continue;
                 const auto attackers = std::ranges::count_if(s.monsters_, [&](const Monster& m) {
                     return m.life.alive() && m.order == Monster::Order::Attack && m.orderStructure == st.id;
                 });
                 std::string owner = "null";
                 for (const Client& c : s.clients_)
                     if (c.active && !st.ownerKey.empty() && c.key == st.ownerKey) owner = jsonString(c.name);
                 list += std::format("{}{{\"id\":{},\"name\":{},\"template\":{},\"x\":{:.1f},\"y\":{:.1f},\"z\":{:.1f},"
                                     "\"health\":{},\"max_health\":{},\"from_map\":{},\"built\":{},\"owner\":{},"
                                     "\"attackers\":{}}}",
                                     list.empty() ? "" : ",", st.id, jsonString(st.name), jsonString(def.name),
                                     st.position.x, st.position.y, st.position.z, st.health, st.maxHealth,
                                     st.entity != 0 ? "true" : "false", st.built ? "true" : "false", owner, attackers);
             }
             std::string perTemplate;
             for (const auto& [name, count] : counts)
                 perTemplate += std::format("{}{}:{}", perTemplate.empty() ? "" : ",", jsonString(name), count);
             return ok(std::format("\"structures\":[{}],\"count\":{},\"per_template\":{{{}}},\"start_x\":{:.1f},"
                                   "\"start_z\":{:.1f}",
                                   list, s.structures_.size(), perTemplate, s.start_.x, s.start_.z));
         }},
        {"structure", "place TEMPLATE X Z [NAME] | build PLAYER_ID TEMPLATE | health NAME NUMBER | remove NAME|#ID | start X Z",
         "As the nodes of the rules: place a structure of a template (base type Structure; one that has the name moves "
         "there; one of a template in the grid snaps into it), let a player place one in front of them as in the build "
         "mode (paid from their bag, with the limits of the template), set its health (at most that of its template), "
         "remove it (by its name, or #ID for one without a name), or set the start place of the match. Names with "
         "spaces in quotes",
         [](Server& s, std::string& args, double now) {
             const std::string what = nextWord(args);
             float x = 0, z = 0;
             if (what == "start") {
                 if (!number(args, x) || !number(args, z)) return fail("Specify X and Z.");
                 s.start_ = {std::clamp(x, -2000.0f, 2000.0f), 0, std::clamp(z, -2000.0f, 2000.0f)};
                 s.saveMatch();
                 return ok();
             }
             if (what == "place") {
                 const std::string templateName = nextQuoted(args);
                 if (!number(args, x) || !number(args, z)) return fail("Specify TEMPLATE X Z [NAME].");
                 std::string problem;
                 const Structure* placed = s.placeStructure(s.project_.meantTemplate(templateName), x, z, nextQuoted(args), problem);
                 if (!placed) return fail(std::format("It cannot stand there: {}.", problem));
                 s.runLogic(now); // (saves)
                 return ok(std::format("\"id\":{},\"name\":{}", placed->id, jsonString(placed->name)));
             }
             if (what == "build") {
                 int id = -1;
                 if (!number(args, id) || id < 0 || (size_t)id >= s.clients_.size() || !s.clients_[(size_t)id].active)
                     return fail("Specify PLAYER_ID TEMPLATE (a player who is here).");
                 const int kind = s.project_.meantTemplate(nextQuoted(args));
                 if (kind < 0 || !s.structureDefs_[(size_t)kind].structure) return fail("No such structure template.");
                 Client& c = s.clients_[(size_t)id];
                 std::string problem;
                 const Structure* placed = s.buildStructure(
                     c, structureInFront(s.structureDefs_[(size_t)kind], kind, c.state.feet, c.state.yaw, 0, s.world_.terrain()),
                     problem);
                 if (!placed) return fail(std::format("It cannot be placed: {}.", problem));
                 const uint16_t placedId = placed->id; // (the rules may move things)
                 s.runLogic(now);
                 return ok(std::format("\"id\":{}", placedId));
             }
             const std::string name = nextQuoted(args);
             Structure* st = name.starts_with('#') ? s.structureById((uint16_t)std::atoi(name.c_str() + 1)) : s.structureNamed(name);
             if (!st) return fail("There is no structure of that name (command structures).");
             if (what == "remove") {
                 s.removeStructure(st->id);
             } else if (int health = 0; what == "health" && number(args, health)) {
                 s.setStructureHealth(*st, health);
             } else {
                 return fail("Specify place, build, health, remove or start.");
             }
             s.runLogic(now);
             return ok();
         }},
        {"heal", "PLAYER_ID|-1", "Full health (living players)", [](Server& s, std::string& args, double) {
             int player = -1, n = 0;
             if (!args.empty() && !number(args, player)) return fail("PLAYER_ID is not a number.");
             for (size_t i = 0; i < s.clients_.size(); ++i) {
                 Client& c = s.clients_[i];
                 if (!c.active || (player >= 0 && (int)i != player) || !c.life.alive()) continue;
                 c.life.health = maxHealth(c.inventory.equipment(), s.vitalsOf(c));
                 ++n;
             }
             return n > 0 ? ok(std::format("\"players\":{}", n)) : fail("No matching player found.");
         }},
        {"faction", "PLAYER_ID NUMBER", "Put a player on a side: the faction of the project with this number (1 = its "
                                         "first faction template), at its camp",
         [](Server& s, std::string& args, double) {
             int player = -1, faction = 0;
             if (!number(args, player) || !number(args, faction)) return fail("Specify PLAYER_ID and NUMBER.");
             if (player < 0 || (size_t)player >= s.clients_.size() || !s.clients_[(size_t)player].active)
                 return fail("No such player.");
             if (!s.setFaction(s.clients_[(size_t)player], faction - 1))
                 return fail(std::format("The project has {} factions.", factionCount()));
             return ok(std::format("\"faction\":{}", jsonString(factionDef(s.clients_[(size_t)player].faction).name)));
         }},
        {"race", "PLAYER_ID NAME", "The race a player plays with: a race template of the project, by its name or number (from 1)",
         [](Server& s, std::string& args, double) {
             int player = -1;
             if (!number(args, player)) return fail("Specify PLAYER_ID and NAME.");
             if (player < 0 || (size_t)player >= s.clients_.size() || !s.clients_[(size_t)player].active)
                 return fail("No such player.");
             while (!args.empty() && args.front() == ' ') args.erase(0, 1);
             const std::optional<Race> race = raceFromName(args);
             if (!race || !s.setRace(s.clients_[(size_t)player], *race)) {
                 std::string names;
                 for (int i = 0; i < raceCount(); ++i) names += (i > 0 ? ", " : "") + raceDef((Race)i).name;
                 return fail(names.empty() ? "The project has no races." : std::format("The races of the project: {}.", names));
             }
             return ok(std::format("\"race\":{}", jsonString(raceDef(*race).name)));
         }},
        {"figure", "PLAYER_ID [NUMBER]", "The figure a player plays with: one of those its character offers (1 = the "
                                          "first figure template it offers); without NUMBER: which one and how many",
         [](Server& s, std::string& args, double) {
             int player = -1, place = 0;
             if (!number(args, player)) return fail("Specify PLAYER_ID.");
             if (player < 0 || (size_t)player >= s.clients_.size() || !s.clients_[(size_t)player].active)
                 return fail("No such player.");
             Server::Client& c = s.clients_[(size_t)player];
             const std::span<const uint8_t> offered = figureChoices(s.styles_.character(c.character));
             if (number(args, place)) {
                 if (place < 1 || place > (int)offered.size() || !s.setFigure(c, offered[(size_t)place - 1]))
                     return fail(std::format("The character of this player offers {} figures.", offered.size()));
             }
             const int now = s.figurePlace(c);
             return ok(std::format("\"figure\":{},\"name\":{},\"offered\":{}", now,
                                   jsonString(now > 0 ? figureDef(c.state.pick).name : std::string()), offered.size()));
         }},
        {"give", "PLAYER_ID|-1 ITEM_ID COUNT",
         "Give items (IDs see items; resources without a limit, otherwise as much as fits into the bag)",
         [](Server& s, std::string& args, double) {
             int player = -1, item = 0, count = 1;
             if (!number(args, player) || !number(args, item)) return fail("Specify PLAYER_ID and ITEM_ID.");
             if (!args.empty() && !number(args, count)) return fail("COUNT is not a number.");
             if (!findItem((ItemId)item)) return fail("This item does not exist (see items).");
             int given = 0;
             for (size_t i = 0; i < s.clients_.size(); ++i) {
                 Client& c = s.clients_[i];
                 if (!c.active || (player >= 0 && (int)i != player)) continue;
                 given += addItem(c.inventory, (ItemId)item, std::clamp(count, 1, 100000));
                 ++c.inventoryRevision;
                 ++c.inventoryGrants;
                 c.inventoryDirty = true;
             }
             return ok(std::format("\"given\":{}", given));
         }},
        {"resources", "PLAYER_ID|-1", "50 of every resource of the project (its items that lie in the pouch)", [](Server& s, std::string& args, double) {
             int player = -1, n = 0;
             if (!args.empty() && !number(args, player)) return fail("PLAYER_ID is not a number.");
             for (size_t i = 0; i < s.clients_.size(); ++i) {
                 Client& c = s.clients_[i];
                 if (!c.active || (player >= 0 && (int)i != player)) continue;
                 for (ItemId item : items().pouch) addItem(c.inventory, item, 50);
                 ++c.inventoryRevision;
                 ++c.inventoryGrants;
                 c.inventoryDirty = true;
                 ++n;
             }
             return n > 0 ? ok(std::format("\"players\":{}", n)) : fail("No matching player found.");
         }},
        {"items", "", "All items with ID and name", [](Server&, std::string&, double) {
             std::string list;
             for (ItemId id = 1; const ItemDef* def = findItem(id); ++id)
                 list += std::format("{}{{\"id\":{},\"name\":{}}}", list.empty() ? "" : ",", id, jsonString(def->name));
             return ok(std::format("\"items\":[{}]", list));
         }},
        {"carve", "X Y [RADIUS]",
         "A map with a ground of pixels: dig a round hole into it (m; radius 1 if not given) - as a blow that digs or "
         "the rules do (\"Dig into the ground\"); a new match brings it back",
         [](Server& s, std::string& args, double) {
             float x = 0, y = 0, radius = 1;
             if (!number(args, x) || !number(args, y)) return fail("Specify X Y.");
             number(args, radius);
             if (s.ground_.empty()) return fail("The map has no ground of pixels.");
             const int gone = s.carveGround(x, y, radius);
             return ok(std::format("\"pixels\":{}", gone));
         }},
        {"carve_back", "X Y [RADIUS]",
         "A map with a ground of pixels: break a ragged hole into the wall behind it (m; radius 1 if not given) - what \"Break the "
         "wall behind\" does",
         [](Server& s, std::string& args, double) {
             float x = 0, y = 0, radius = 1;
             if (!number(args, x) || !number(args, y)) return fail("Specify X Y.");
             number(args, radius);
             if (s.ground_.empty()) return fail("The map has no ground of pixels.");
             const int gone = s.ground_.carveBack(x, y, radius, 0.3f, s.tick_, &s.groundChanged_);
             if (gone > 0) s.groundSave_ = true;
             return ok(std::format("\"pixels\":{}", gone));
         }},
        {"ground_at", "X Y",
         "A map with a ground of pixels: what is at this point (m) - solid, the skin it looks like (0: rock), whether a wall stands behind "
         "it and the skin of that",
         [](Server& s, std::string& args, double) {
             float x = 0, y = 0;
             if (!number(args, x) || !number(args, y) || !(std::abs(x) < 1e6f && std::abs(y) < 1e6f)) return fail("Specify X Y.");
             if (s.ground_.empty()) return fail("The map has no ground of pixels.");
             const int col = s.ground_.colOf(x), row = s.ground_.rowOf(y), back = s.ground_.back(col, row);
             return ok(std::format("\"solid\":{},\"skin\":{},\"back\":{},\"back_skin\":{}", s.ground_.solid(col, row), s.ground_.skin(col, row), back >= 0, std::max(back, 0)));
         }},
        {"reset_ground", "[HEIGHT]",
         "A map with a ground of pixels: as the map has it, nothing dug or filled any more; with HEIGHT it reaches so many metres "
         "up from its lower edge from now on (0 or left out: as high as the map) - what \"Restore pixel ground\" does",
         [](Server& s, std::string& args, double) {
             float height = 0;
             number(args, height);
             if (s.ground_.empty()) return fail("The map has no ground of pixels.");
             if (!std::isfinite(height) || height < 0) return fail("Specify a height in m.");
             s.resetGround(height);
             return ok(std::format("\"height\":{}", (float)s.ground_.height() * s.ground_.pixelSize()));
         }},
        {"save_copy", "", "Save the world and keep a copy of it beside it that stays as it is - what the rules do with \"Save a copy of the world\"",
         [](Server& s, std::string&, double) {
             std::string error;
             const std::string name = s.saveCopy(error);
             return name.empty() ? fail(plainText(error)) : ok("\"world\":" + jsonString(name));
         }},
        {"moment", "keep|show|forget PLACE, moment leave",
         "Remember the match under a place from 1 to 4 (its ground of pixels, the saved variables of the rules, the random "
         "numbers), show it again and go back to the present - what the rules do with \"Keep this moment\", \"Show a kept "
         "moment\" and \"Back to the present\"",
         [](Server& s, std::string& args, double) {
             const std::string what = nextWord(args);
             int place = 0;
             if (what == "leave") return s.leaveMoment() ? ok() : fail("No moment is shown.");
             if (!number(args, place) || place < 1 || place > kMoments) return fail("Specify keep, show or forget and a place from 1 to 4.");
             if (what == "keep") return s.keepMoment(place), ok();
             if (what == "forget") return s.moments_[(size_t)place - 1].reset(), ok();
             if (what == "show") return s.showMoment(place) ? ok() : fail("Nothing is kept in this place.");
             return fail("Specify keep, show, forget or leave.");
         }},
        {"kept_ground", "keep|show|forget|has PLACE",
         "Keep the ground of pixels as it is now (dug, filled, pictures) for later matches of the project under a place from 1 to "
         "64 (0 to -15: only in memory), show it again, forget it or ask whether there is one - what the rules do with \"Keep the "
         "ground\", \"Show a kept ground\", \"Forget a kept ground\" and \"Is a ground kept\"",
         [](Server& s, std::string& args, double) {
             const std::string what = nextWord(args);
             int place = 0;
             if (!number(args, place) || place <= -kGroundsInMemory || place > kKeptGrounds)
                 return fail("Specify keep, show, forget or has and a place from -15 to 64.");
             if (what == "keep") return s.keepGround(place) ? ok() : fail("There is no ground of pixels, or it cannot be written.");
             if (what == "show") return s.showGround(place) ? ok() : fail("Nothing that fits this map is kept in this place.");
             if (what == "forget") return s.forgetGround(place), ok();
             if (what == "has") return ok(std::format("\"kept\":{}", s.hasGround(place)));
             return fail("Specify keep, show, forget or has.");
         }},
        {"remove_picture", "X Y",
         "A map with a ground of pixels: take the topmost picture the rules have stamped into it at this point (m) out again - "
         "what \"Take a terrain picture out\" does; frame 0: there is none",
         [](Server& s, std::string& args, double) {
             float x = 0, y = 0;
             if (!number(args, x) || !number(args, y)) return fail("Specify X Y.");
             if (s.ground_.empty()) return fail("The map has no ground of pixels.");
             return ok(std::format("\"frame\":{}", s.removePicture(x, y)));
         }},
        {"loosen_ground", "DEPTH AREA [X Y RADIUS ...]",
         "A map with a ground of pixels: what hangs together neither with solid ground in the lowest DEPTH metres nor with the "
         "circles X Y RADIUS comes loose; smaller than AREA (m2) it is gone, larger it is a loose piece (\"Loosen the ground\")",
         [](Server& s, std::string& args, double) {
             float depth = 0, area = 0;
             if (!number(args, depth) || !number(args, area)) return fail("Specify DEPTH AREA.");
             if (s.ground_.empty()) return fail("The map has no ground of pixels.");
             s.groundAnchors_.clear();
             for (PixelGround::Anchor a; s.groundAnchors_.size() < PixelGround::kAnchors && number(args, a.x) && number(args, a.y) && number(args, a.radius);)
                 s.groundAnchors_.push_back(a);
             const auto loose = s.loosenGround(depth, area);
             return ok(std::format("\"pieces\":{},\"pixels\":{}", loose.pieces, loose.pixels));
         }},
        {"ground_pieces", "", "A map with a ground of pixels: its loose pieces - number, centre of mass, box (m) and area (m2)",
         [](Server& s, std::string&, double) {
             std::string list;
             for (const GroundPiece& p : s.ground_.pieces()) {
                 const PixelGround::PieceBox b = s.ground_.pieceBox(p);
                 list += std::format("{}{{\"piece\":{},\"x\":{:.3f},\"y\":{:.3f},\"left\":{:.3f},\"right\":{:.3f},\"bottom\":{:.3f},\"top\":{:.3f},\"area\":{:.2f}}}",
                                     list.empty() ? "" : ",", p.slot, b.x, b.y, b.left, b.right, b.bottom, b.top, b.area);
             }
             return ok(std::format("\"pieces\":[{}]", list));
         }},
        {"move_ground_piece", "PIECE DX DY",
         "Move a loose piece of the ground of pixels so far (m, DY up) as nothing solid is in the way (\"Move a loose piece\")",
         [](Server& s, std::string& args, double) {
             int piece = 0;
             float dx = 0, dy = 0;
             if (!number(args, piece) || !number(args, dx) || !number(args, dy)) return fail("Specify PIECE DX DY.");
             if (!s.ground_.piece(piece)) return fail("There is no such loose piece.");
             const auto moved = s.moveGroundPiece(piece, dx, dy);
             return ok(std::format("\"moved_x\":{:.4f},\"moved_y\":{:.4f},\"blocked\":{}", moved.x, moved.y, moved.blocked));
         }},
        {"end_ground_piece", "PIECE keep|gone",
         "A loose piece of the ground of pixels becomes ground again where it is now, or is gone (\"End a loose piece\")",
         [](Server& s, std::string& args, double) {
             int piece = 0;
             if (!number(args, piece)) return fail("Specify PIECE and keep or gone.");
             const std::string what = nextWord(args);
             if (what != "keep" && what != "gone") return fail("Specify PIECE and keep or gone.");
             return s.endGroundPiece(piece, what == "keep") ? ok() : fail("There is no such loose piece.");
         }},
        {"ground_contact", "X Y [RADIUS]",
         "A map with a ground of pixels: where a circle (m; radius 1 if not given, up to 2) lies in solid ground - "
         "whether it touches, the direction from its middle to that ground (degrees: 0 = right, 90 = up) and how deep "
         "its rim is in it (m); what the rules ask with \"Contact with pixel ground\"",
         [](Server& s, std::string& args, double) {
             float x = 0, y = 0, radius = 1;
             if (!number(args, x) || !number(args, y)) return fail("Specify X Y.");
             number(args, radius);
             if (s.ground_.empty()) return fail("The map has no ground of pixels.");
             const auto hit = s.ground_.contact(x, y, radius);
             return ok(std::format("\"touching\":{},\"direction_deg\":{:.1f},\"depth\":{:.3f}", hit.touching,
                                   hit.direction, hit.depth));
         }},
        {"teleport", "PLAYER_ID X Z [Y [YAW]]",
         "Move a player to a spot (m; onto the ground, or to the height Y: onto a platform; YAW = facing in degrees, "
         "for vehicles the heading)",
         [](Server& s, std::string& args, double) {
             int player = -1;
             float x = 0, z = 0;
             if (!number(args, player) || !number(args, x) || !number(args, z)) return fail("Specify PLAYER_ID X Z.");
             Client* c = s.clientById(player);
             if (!c) return fail("This player does not exist.");
             x = std::clamp(x, -World::kPlayerLimit, World::kPlayerLimit);
             z = std::clamp(z, -World::kPlayerLimit, World::kPlayerLimit);
             const PlayerState before = c->state;
             c->state = spawnPlayerState(s.world_, x, z, before.yaw);
             c->state.powers = before.powers, c->state.figure = before.figure, c->state.pick = before.pick;
             if (float y = 0; number(args, y)) { // in the air above something: falls onto it
                 c->state.feet.y = std::max(c->state.feet.y, y);
                 c->state.onGround = false;
                 if (float yaw = 0; number(args, yaw)) c->state.yaw = std::remainder(yaw * kPi / 180.0f, 2.0f * kPi);
             }
             ++c->life.lives; // the client jumps instead of gliding
             if (c->bot) c->brain.lastFeet = c->state.feet;
             return ok();
         }},
        {"character", "PLAYER_ID [NAME]",
         "Character of a player (rune of the kind Character: movement, figure) – without NAME the list of the "
         "characters and who plays which",
         [](Server& s, std::string& args, double) {
             int player = -1;
             if (!number(args, player)) {
                 std::string list, players;
                 for (const CharacterStyle& c : s.styles_.characters)
                     list += std::format("{}{{\"name\":{},\"movement\":{}}}", list.empty() ? "" : ",", jsonString(c.name),
                                         jsonString(movementKey(c.movement)));
                 for (size_t i = 0; i < s.clients_.size(); ++i)
                     if (s.clients_[i].active)
                         players += std::format("{}{{\"id\":{},\"character\":{},\"camera\":{}}}", players.empty() ? "" : ",",
                                                i, jsonString(s.styles_.character(s.clients_[i].character).name),
                                                jsonString(s.styles_.camera(s.clients_[i].camera).name));
                 return ok(std::format("\"characters\":[{}],\"players\":[{}]", list, players));
             }
             Client* c = s.clientById(player);
             if (!c) return fail("This player does not exist.");
             while (!args.empty() && args.front() == ' ') args.erase(0, 1);
             if (!s.setCharacter(*c, args)) return fail("There is no character of that name (command character).");
             return ok();
         }},
        {"camera", "PLAYER_ID NAME", "Camera of a player (rune of the kind Camera: first person, third person, side)",
         [](Server& s, std::string& args, double) {
             int player = -1;
             if (!number(args, player)) return fail("Specify PLAYER_ID NAME.");
             Client* c = s.clientById(player);
             if (!c) return fail("This player does not exist.");
             while (!args.empty() && args.front() == ' ') args.erase(0, 1);
             if (!s.setCamera(*c, args)) {
                 std::string names;
                 for (const CameraStyle& cam : s.styles_.cameras) names += (names.empty() ? "" : ", ") + cam.name;
                 return fail("There is no camera of that name (cameras: " + names + ").");
             }
             return ok();
         }},
        {"signal", "PLAYER_ID NAME [NUMBER]",
         "Send a signal to the camera graph of a player (like the node \"Signal to the camera\": e.g. a shake)",
         [](Server& s, std::string& args, double) {
             int player = -1;
             if (!number(args, player)) return fail("Specify PLAYER_ID NAME [NUMBER].");
             Client* c = s.clientById(player);
             if (!c) return fail("This player does not exist.");
             while (!args.empty() && args.front() == ' ') args.erase(0, 1);
             const size_t space = args.find(' ');
             double strength = 1;
             if (space != std::string::npos) parse(std::string_view(args).substr(space + 1), strength);
             s.sendSignal(*c, args.substr(0, space), (float)strength);
             return ok();
         }},
        {"tostart", "PLAYER_ID", "A match: player with full health to the start point of the map (like the node)",
         [](Server& s, std::string& args, double now) {
             int player = -1;
             if (!number(args, player) || !s.clientById(player)) return fail("This player does not exist.");
             const double in[1] = {(double)player};
             s.logicNow_ = now;
             s.logicCall(LogicFn::SendPlayerToStart, in, nullptr, {});
             return ok();
         }},
        {"defeat", "PLAYER_ID [BURST]",
         "A match: defeat the player (like the node); BURST 1 = a figure on a map in 2D falls apart into pieces",
         [](Server& s, std::string& args, double now) {
             int player = -1, burst = 0;
             if (!number(args, player) || !s.clientById(player)) return fail("This player does not exist.");
             number(args, burst);
             const double in[2] = {(double)player, (double)burst};
             s.logicNow_ = now;
             s.logicCall(LogicFn::DefeatPlayer, in, nullptr, {});
             return ok();
         }},
        {"backafter", "PLAYER_ID SECONDS", "A match: a defeated player comes back after these seconds (like the node)",
         [](Server& s, std::string& args, double now) {
             int player = -1;
             float seconds = 0;
             if (!number(args, player) || !s.clientById(player)) return fail("This player does not exist.");
             number(args, seconds);
             const double in[2] = {(double)player, (double)seconds};
             s.logicNow_ = now;
             s.logicCall(LogicFn::PlayerBackAfter, in, nullptr, {});
             return ok();
         }},
        {"power", "PLAYER_ID POWER SECONDS",
         "Side view: give a power (1 = double jump; seconds 0 = permanent) or take all with POWER 0",
         [](Server& s, std::string& args, double now) {
             int player = -1, power = 1;
             float seconds = 0;
             if (!number(args, player) || !s.clientById(player)) return fail("This player does not exist.");
             number(args, power);
             number(args, seconds);
             const double in[3] = {(double)player, (double)power, (double)seconds};
             s.logicNow_ = now;
             s.logicCall(power <= 0 ? LogicFn::TakePowers : LogicFn::GivePower, in, nullptr, {});
             return ok(std::format("\"powers\":{}", s.clientById(player)->state.powers));
         }},
        // --- Queries: what the server knows (read only) ---
        {"player", "PLAYER_ID",
         "Everything about a player: health, stamina, position, equipment, bag, resources, deaths, the own structure "
         "they start at (start: a bed), how many structures belong to them, whether they lie in one",
         [](Server& s, std::string& args, double now) {
             int player = -1;
             if (!number(args, player)) return fail("Specify PLAYER_ID (see players).");
             const Client* c = s.clientById(player);
             if (!c) return fail("This player does not exist.");
             return ok(s.playerJson(*c, now));
         }},
        {"players", "", "All players (including the NPC) with all details as for player", [](Server& s, std::string&, double now) {
             std::string list;
             for (const Client& c : s.clients_)
                 if (c.active) list += (list.empty() ? "{" : ",{") + s.playerJson(c, now) + "}";
             return ok(std::format("\"players\":[{}]", list));
         }},
        {"monsters", "",
         "A match: all enemies with template, health, position, whether they walk, whether they are a guard of the map, "
         "whether a blow of theirs is winding up and how many blows they began",
         [](Server& s, std::string&, double) {
             static const char* const kOrders[] = {"usual", "goto", "pursue", "flee", "attack", "hold"}; // Monster::Order
             std::string list;
             for (const Monster& m : s.monsters_)
                 list += std::format("{}{{\"id\":{},\"template\":{},\"health\":{},\"max_health\":{},\"alive\":{},"
                                     "\"x\":{:.1f},\"y\":{:.1f},\"z\":{:.1f},\"moving\":{},\"damage\":{},\"guard\":{},\"order\":{},"
                                     "\"striking\":{},\"blows\":{}}}",
                                     list.empty() ? "" : ",", m.id, jsonString(s.defOf(m).name), m.life.health,
                                     m.maxHealth, m.life.alive() ? "true" : "false", m.state.feet.x, m.state.feet.y, m.state.feet.z,
                                     m.moving ? "true" : "false", m.damage, m.guard ? "true" : "false",
                                     jsonString(kOrders[(size_t)m.order]), m.strikeIn >= 0 ? "true" : "false",
                                     m.swings);
             return ok(std::format("\"enemies\":[{}]", list));
         }},
        {"guards", "[reset]",
         "A match: guards of the map (enemies the scene puts at fixed spots) with object number, template, "
         "spot, health; \"reset\" puts all of them back first, including the defeated ones",
         [](Server& s, std::string& args, double) {
             if (nextWord(args) == "reset") {
                 s.guardsDefeated_.clear();
                 s.placeGuards();
                 s.matchDirty_ = true;
                 s.saveMatch();
                 serverLog("API: guards placed anew");
             }
             std::string list;
             for (const PlacedEnemy& e : s.mapGuards_) {
                 const auto m = std::ranges::find_if(s.monsters_, [&](const Monster& o) {
                     return o.guard && o.entity == e.entity && o.life.alive();
                 });
                 const bool alive = m != s.monsters_.end();
                 list += std::format("{}{{\"object\":{},\"template\":{},\"x\":{:.1f},\"z\":{:.1f},\"alive\":{},"
                                     "\"health\":{},\"enemy_id\":{}}}",
                                     list.empty() ? "" : ",", e.entity,
                                     jsonString(alive ? s.defOf(*m).name : e.templateName), e.position.x, e.position.z,
                                     alive ? "true" : "false", alive ? m->life.health : 0, alive ? m->id : 0);
             }
             return ok(std::format("\"guards\":[{}],\"alive\":{}", list, s.guardCount()));
         }},
        {"objects", "",
         "Live objects of the map (what the logic moves, turns and hides): number, name, offset from its place in the "
         "scene, turn, whether it moves, is hidden or can be used, its rune",
         [](Server& s, std::string&, double) {
             std::string list;
             for (size_t i = 0; i < s.live_.objects().size(); ++i) {
                 const LiveObject& o = s.live_.objects()[i];
                 const ObjectMotion& m = s.motions_[i];
                 list += std::format("{}{{\"object\":{},\"name\":{},\"x\":{:.2f},\"y\":{:.2f},\"z\":{:.2f},\"turn\":{:.0f},"
                                     "\"moving\":{},\"hidden\":{},\"usable\":{},\"rune\":{},\"model\":{},\"at\":[{:.1f},{:.1f},{:.1f}]}}",
                                     list.empty() ? "" : ",", i, jsonString(o.name), o.offset.x, o.offset.y, o.offset.z, o.turn,
                                     m.end > 0 || m.turnEnd > 0 ? "true" : "false", s.live_.hiddenNow((int)i) ? "true" : "false",
                                     o.usable ? "true" : "false", jsonString(o.rune), jsonString(s.scene_->entities[o.at].model), o.center.x, o.center.y, o.center.z);
             }
             return ok(std::format("\"objects\":[{}]", list));
         }},
        {"object", "NUMBER move X Y Z [SECONDS] | turn DEGREES [SECONDS] | show 0|1 | model [FILE] | use PLAYER_ID",
         "A live object of the map (number from the command objects): move it to an offset from its place in the scene, "
         "turn it, hide or show it, give it another model file a template names (nothing = its own) - or let a player use it (as with E: the event \"Player uses an object\")",
         [](Server& s, std::string& args, double now) {
             int index = -1;
             if (!number(args, index) || index < 0 || (size_t)index >= s.live_.objects().size())
                 return fail("There is no live object of that number (command objects).");
             LiveObject& o = s.live_.objects()[(size_t)index];
             ObjectMotion& m = s.motions_[(size_t)index];
             const std::string what = nextWord(args);
             if (what == "move") {
                 Vec3 to;
                 float seconds = 0;
                 if (!number(args, to.x) || !number(args, to.y) || !number(args, to.z)) return fail("Specify X Y Z [SECONDS].");
                 number(args, seconds);
                 m.from = o.offset;
                 m.to = to;
                 m.start = now;
                 m.end = now + std::max((double)seconds, 1e-4);
             } else if (what == "turn") {
                 float degrees = 0, seconds = 0;
                 if (!number(args, degrees)) return fail("Specify DEGREES [SECONDS].");
                 number(args, seconds);
                 m.turnFrom = o.turn;
                 m.turnTo = degrees;
                 m.turnStart = now;
                 m.turnEnd = now + std::max((double)seconds, 1e-4);
             } else if (what == "show") {
                 if (s.live_.set(*s.scene_, index, o.offset, o.turn, nextWord(args) == "0", o.model)) s.objectsChanged();
             } else if (what == "model") {
                 const int model = s.modelNumber(nextQuoted(args));
                 if (s.live_.set(*s.scene_, index, o.offset, o.turn, o.hidden, model)) s.objectsChanged();
             } else if (what == "use") {
                 int player = -1;
                 if (!number(args, player) || !s.clientById(player)) return fail("This player does not exist.");
                 s.fireObjectLogic(LogicEvent::ObjectUsed, index, {(double)player, s.logicTextOf(o.name)});
             } else {
                 return fail("Specify move, turn, show, model or use.");
             }
             return ok();
         }},
        {"action", "PLAYER_ID NAME",
         "As if the player had pressed the key of this action of their character: the event \"Player triggers an "
         "action\" of the rules (abilities)",
         [](Server& s, std::string& args, double) {
             int player = -1;
             if (!number(args, player) || !s.clientById(player)) return fail("This player does not exist.");
             while (!args.empty() && args.front() == ' ') args.erase(0, 1);
             if (args.empty()) {
                 std::string names;
                 for (const CharacterAction& a : s.styles_.character(s.clientById(player)->character).actions)
                     names += std::format("{}{}", names.empty() ? "" : ",", jsonString(a.name));
                 return ok(std::format("\"actions\":[{}]", names));
             }
             s.fireLogic(LogicEvent::PlayerAction, {(double)player, s.logicTextOf(args)});
             return ok();
         }},
        {"button", "PLAYER_ID [NAME [NUMBER]]",
         "As if the player had clicked a button of the screen rune (node \"Draw button\"): the event \"Player pressed a "
         "button\" of the rules with its name and number; without a name: the names of the buttons",
         [](Server& s, std::string& args, double) {
             int player = -1;
             if (!number(args, player) || !s.clientById(player)) return fail("This player does not exist.");
             const std::vector<std::string> names = screenButtonNames(s.styles_.screen);
             while (!args.empty() && args.front() == ' ') args.erase(0, 1);
             if (args.empty()) {
                 std::string list;
                 for (const std::string& name : names) list += std::format("{}{}", list.empty() ? "" : ",", jsonString(name));
                 return ok(std::format("\"buttons\":[{}]", list));
             }
             // The name may contain spaces: a last word that is a number is the number of the button
             int value = 0;
             const size_t split = args.find_last_of(' ');
             if (split != std::string::npos && parse(std::string_view(args).substr(split + 1), value)) args.resize(split);
             while (!args.empty() && args.back() == ' ') args.pop_back();
             if (std::ranges::find(names, args) == names.end()) return fail("The screen rune has no button of this name.");
             s.fireLogic(LogicEvent::ButtonPressed, {(double)player, s.logicTextOf(args), (double)value});
             return ok();
         }},
        {"value", "PLAYER_ID [NAME [NUMBER]]",
         "Values the rules keep per player (nodes \"Value of the player\"; a screen rune shows them): all of them, one, or "
         "set one",
         [](Server& s, std::string& args, double) {
             int player = -1;
             Client* c = number(args, player) ? s.clientById(player) : nullptr;
             if (!c) return fail("This player does not exist.");
             const std::string name = nextWord(args);
             double value = 0;
             if (!name.empty() && number(args, value)) {
                 if (double* slot = s.playerValue(*c, name, true)) {
                     *slot = value;
                     c->screenDirty = true;
                 }
             }
             std::string list;
             for (const auto& [key, amount] : c->values)
                 if (name.empty() || key == name)
                     list += std::format("{}{{\"name\":{},\"value\":{}}}", list.empty() ? "" : ",", jsonString(key), amount);
             return ok(std::format("\"values\":[{}]", list));
         }},
        {"order", "ENEMY_ID usual|hold|attack STRUCTURE|goto X Z|flee X Z [DISTANCE]|pursue PLAYER_ID",
         "Give an enemy an order as the behavior nodes do (enemy ids: command monsters); it applies until the next one",
         [](Server& s, std::string& args, double) {
             int id = -1;
             Monster* m = number(args, id) ? s.monsterById(id) : nullptr;
             if (!m) return fail("There is no enemy of that id (command monsters).");
             const std::string what = nextWord(args);
             float x = 0, z = 0, distance = 20;
             m->orderDone = false;
             m->orderPlace = m->state.feet;
             if (what == "usual") m->order = Monster::Order::None;
             else if (what == "hold") m->order = Monster::Order::Hold;
             else if (what == "attack") {
                 const Structure* st = s.structureNamed(nextQuoted(args));
                 if (!st) return fail("There is no structure of that name (command structures).");
                 m->order = Monster::Order::Attack;
                 m->orderStructure = st->id;
             }
             else if ((what == "goto" || what == "flee") && number(args, x) && number(args, z)) {
                 number(args, distance);
                 m->order = what == "goto" ? Monster::Order::GoTo : Monster::Order::Flee;
                 m->orderPlace = {x, 0, z};
                 m->orderDistance = distance;
             } else if (int player = -1; what == "pursue" && number(args, player) && s.clientById(player)) {
                 m->order = Monster::Order::Pursue;
                 m->orderPlayer = player;
             } else {
                 return fail("Specify usual, hold, attack STRUCTURE, goto X Z, flee X Z [DISTANCE] or pursue PLAYER_ID.");
             }
             return ok();
         }},
        {"shoot", "PLAYER_ID [SPEED DAMAGE RANGE LOOK]",
         "A projectile from the eyes of the player along their view (like the node \"Shoot projectile\"; look 0 = a "
         "ball of fire, 1 = a bullet); without a player the list of those flying",
         [](Server& s, std::string& args, double) {
             int player = -1;
             if (!number(args, player)) {
                 std::string list;
                 for (const Projectile& p : s.projectiles_)
                     list += std::format("{}{{\"id\":{},\"x\":{:.1f},\"y\":{:.1f},\"z\":{:.1f},\"left\":{:.1f}}}", list.empty() ? "" : ",",
                                         p.id, p.position.x, p.position.y, p.position.z, p.left);
                 return ok(std::format("\"projectiles\":[{}]", list));
             }
             const Client* c = s.clientById(player);
             if (!c) return fail("This player does not exist.");
             float speed = 25, damage = 20, range = 40;
             int look = 0;
             number(args, speed), number(args, damage), number(args, range), number(args, look);
             const float sy = std::sin(c->state.yaw), cy = std::cos(c->state.yaw), sp = std::sin(c->state.pitch), cp = std::cos(c->state.pitch);
             const Vec3 direction{sy * cp, sp, -cy * cp};
             s.shoot(c->state.feet + Vec3{0, raceDef(c->race).eyeHeight - 0.15f, 0} + direction * 0.6f, direction, speed, (int)damage,
                     range, player, -2);
             if (!s.projectiles_.empty() && s.projectiles_.back().player == player)
                 s.projectiles_.back().look = (ProjectileLook)std::clamp(look, 0, (int)ProjectileLook::Count - 1);
             return ok(std::format("\"projectiles\":{}", s.projectiles_.size()));
         }},
        {"botbehavior", "PLAYER_ID [SIGHT HEARING MEMORY DISTANCE_FROM DISTANCE_TO SPREAD]",
         "How a computer player perceives and fights (like the node \"Behavior of a computer player\": m, m, s, shares "
         "of its range 0.1-1, degrees); without numbers: what it is",
         [](Server& s, std::string& args, double) {
             int player = -1;
             Client* c = number(args, player) ? s.clientById(player) : nullptr;
             if (!c || !c->bot) return fail("This computer player does not exist.");
             NpcTraits& t = c->traits;
             // Parsed into a copy: a missing number would be read as 0 into the field itself.
             float sight = t.sight, spread = t.aimSpread * 180.0f / kPi, memory = (float)t.memory;
             if (number(args, sight)) {
                 number(args, t.hearShot), number(args, memory), number(args, t.keepFrom), number(args, t.keepTo),
                     number(args, spread);
                 t.sight = std::clamp(sight, 0.0f, 1000.0f), t.hearShot = std::clamp(t.hearShot, 0.0f, 1000.0f);
                 t.memory = std::clamp(memory, 0.0f, 600.0f);
                 t.keepFrom = std::clamp(t.keepFrom, 0.05f, 1.0f), t.keepTo = std::clamp(t.keepTo, 0.05f, 1.0f);
                 t.aimSpread = std::clamp(spread, 0.0f, 45.0f) * kPi / 180.0f;
                 s.newBotLife(*c);
             }
             return ok(std::format("\"sight\":{},\"hearing\":{},\"memory\":{},\"distance_from\":{},\"distance_to\":{},"
                                   "\"spread\":{:.2f},\"distance_now\":{:.2f}", t.sight, t.hearShot, t.memory, t.keepFrom,
                                   t.keepTo, t.aimSpread * 180.0f / kPi, c->brain.keepShare));
         }},
        {"team", "PLAYER_ID [TEAM]",
         "The team of a player (like the node \"Set team of the player\": players of different teams fight each other; "
         "0 = its faction, -1 = a team of its own, against everyone); without a team: what it is",
         [](Server& s, std::string& args, double) {
             int player = -1, team = 0;
             Client* c = number(args, player) ? s.clientById(player) : nullptr;
             if (!c) return fail("This player does not exist.");
             if (number(args, team)) c->team = std::clamp(team, -1, 999);
             return ok(std::format("\"team\":{}", c->team));
         }},
        {"hurt", "PLAYER_ID DAMAGE [BY_PLAYER_ID]",
         "Take health from a player (like the nodes \"Hurt player\" and \"Hurt player by\": caused by another player, "
         "the one hit sees where it came from and a defeat counts for that one)",
         [](Server& s, std::string& args, double now) {
             int player = -1, by = -1;
             float damage = 0;
             Client* c = number(args, player) ? s.clientById(player) : nullptr;
             if (!c) return fail("This player does not exist.");
             if (!number(args, damage) || damage <= 0) return fail("Specify PLAYER_ID DAMAGE [BY_PLAYER_ID].");
             const Client* from = number(args, by) ? s.clientById(by) : nullptr;
             if (by >= 0 && !from) return fail("The player who caused it does not exist.");
             s.hurtPlayer(*c, damage, from, now);
             return ok(std::format("\"health\":{}", c->life.health));
         }},
        {"sound", "PLAYER_ID NAME [LOUDNESS]",
         "Play a sound for a player (like the node \"Play sound\": a WAV of the folder \"sounds\" of the project by its "
         "name, or one of the game: hit, death, jump, landing, swing, owl, bird, ...)",
         [](Server& s, std::string& args, double) {
             int player = -1;
             Client* c = number(args, player) ? s.clientById(player) : nullptr;
             if (!c) return fail("This player does not exist.");
             const std::string name = nextWord(args);
             float loudness = 1;
             number(args, loudness);
             if (name.empty()) return fail("Specify PLAYER_ID NAME [LOUDNESS].");
             s.sendSound(*c, name, loudness, nullptr);
             return ok();
         }},
        {"bots", "[COUNT [CHARACTER]]",
         "Computer players of the match (they drive along the roads of the map; with a character that is no vehicle "
         "they go for the players of another side, else stand): without arguments the list, with COUNT that many join or leave (0 = none), playing CHARACTER "
         "(rune of the kind Character; none = the one of the project)",
         [](Server& s, std::string& args, double now) {
             int count = 0;
             if (number(args, count)) {
                 while (!args.empty() && args.front() == ' ') args.erase(0, 1);
                 if (!args.empty() && s.styles_.characterIndex(args) < 0) return fail("There is no character of that name (command character).");
                 s.setBots(count, args, now);
             }
             std::string list;
             for (size_t i = 0; i < s.clients_.size(); ++i) {
                 const Client& c = s.clients_[i];
                 if (!c.active || !c.bot) continue;
                 list += std::format("{}{{\"id\":{},\"name\":{},\"character\":{},\"figure\":{},\"x\":{:.1f},\"y\":{:.1f},"
                                     "\"z\":{:.1f},\"speed\":{:.1f},\"powers\":{}}}",
                                     list.empty() ? "" : ",", i, jsonString(c.name), jsonString(s.styles_.character(c.character).name),
                                     jsonString(figureKey(c.state.figure)), c.state.feet.x, c.state.feet.y, c.state.feet.z,
                                     c.state.velForward, c.state.powers);
             }
             return ok(std::format("\"bots\":[{}]", list));
         }},
        {"power", "PLAYER_ID NUMBER [SECONDS]",
         "Gives a player a power (1 double jump, 2 boost, 3 spin, 4 hold, 5 shield; SECONDS 0 or none = until taken); "
         "NUMBER 0 takes all powers",
         [](Server& s, std::string& args, double now) {
             int player = -1, power = 0;
             float seconds = 0;
             if (!number(args, player) || !number(args, power)) return fail("Specify PLAYER_ID and NUMBER.");
             if (!args.empty() && !number(args, seconds)) return fail("SECONDS is not a number.");
             Client* c = s.clientById(player);
             if (!c) return fail("This player does not exist.");
             if (power < 0 || power > kPowerCount) return fail("There is no power of that number.");
             if (power == 0) s.takePower(*c, 0);
             else s.givePower(*c, power, seconds, now);
             return ok(std::format("\"powers\":{}", c->state.powers));
         }},
        {"pickups", "",
         "Pickups of the map (jump springs, item boxes): number, kind, position and whether it lies there right now",
         [](Server& s, std::string&, double) {
             std::string list;
             for (size_t i = 0; i < s.pickups_.size(); ++i)
                 list += std::format("{}{{\"number\":{},\"kind\":{},\"x\":{:.1f},\"y\":{:.1f},\"z\":{:.1f},\"there\":{}}}",
                                     list.empty() ? "" : ",", i, s.pickups_[i].kind, s.pickups_[i].position.x,
                                     s.pickups_[i].position.y, s.pickups_[i].position.z, s.pickupBackAt_[i] == 0 ? "true" : "false");
             return ok(std::format("\"pickups\":[{}]", list));
         }},
        {"volumes", "",
         "Volumes of the map (invisible boxes the logic of the project asks about): object number, name, center, "
         "size, rotation and the players standing in them",
         [](Server& s, std::string&, double) {
             std::string list;
             for (size_t v = 0; v < s.volumes_.size(); ++v) {
                 const SceneVolume& volume = s.volumes_[v];
                 std::string players;
                 for (size_t id = 0; id < s.clients_.size(); ++id)
                     if (s.clients_[id].active && (s.clients_[id].inVolumes & (1ull << v)))
                         players += std::format("{}{}", players.empty() ? "" : ",", id);
                 list += std::format("{}{{\"object\":{},\"name\":{},\"x\":{:.1f},\"y\":{:.1f},\"z\":{:.1f},"
                                     "\"width\":{:.1f},\"height\":{:.1f},\"depth\":{:.1f},\"yaw\":{:.0f},\"players\":[{}]}}",
                                     list.empty() ? "" : ",", volume.entity, jsonString(volume.name), volume.center.x,
                                     volume.center.y, volume.center.z, volume.half.x * 2, volume.half.y * 2,
                                     volume.half.z * 2, volume.yaw * 180.0f / 3.14159265f, players);
             }
             return ok(std::format("\"volumes\":[{}]", list));
         }},
        {"props", "",
         "Loose objects of the map (traffic cones, crates – vehicles and figures shove them): number, kind, position, "
         "whether it moves, and whether it still stands upright",
         [](Server& s, std::string&, double) {
             std::string list;
             for (size_t i = 0; i < s.props_.size(); ++i) {
                 const PropPose p = s.props_.pose(i);
                 const bool upright = rotate(p.rotation, {0, 1, 0}).y > 0.95f;
                 list += std::format("{}{{\"index\":{},\"kind\":\"{}\",\"x\":{:.2f},\"y\":{:.2f},\"z\":{:.2f},"
                                     "\"moving\":{},\"upright\":{}}}",
                                     list.empty() ? "" : ",", i, s.props_.kind(i) == LooseKind::Crate ? "crate" : "cone",
                                     p.position.x, p.position.y, p.position.z, s.props_.moving(i), upright);
             }
             return ok(std::format("\"props\":[{}]", list));
         }},
        {"shapes", "",
         "Shapes of the map with collision (box, wedge, stairs = one part per step, sphere): center, footprint, "
         "rotation, bottom and the top face at its four corners (m)",
         [](Server& s, std::string&, double) {
             std::string list;
             for (const ShapeCollider& p : s.shapes_)
                 list += std::format("{}{{\"x\":{:.2f},\"z\":{:.2f},\"width\":{:.2f},\"depth\":{:.2f},\"yaw\":{:.0f},"
                                     "\"bottom\":{:.2f},\"top\":[{:.2f},{:.2f},{:.2f},{:.2f}],\"sphere\":{}}}",
                                     list.empty() ? "" : ",", p.x, p.z, p.halfWidth * 2, p.halfLength * 2,
                                     p.yaw * 180.0f / 3.14159265f, p.bottom, p.top[0], p.top[1], p.top[2], p.top[3],
                                     p.radius > 0 ? "true" : "false");
             return ok(std::format("\"shapes\":[{}]", list));
         }},
        {"materials", "",
         "Materials of the project (templates of the base type \"material\": what shapes of the map are covered with "
         "and what model files show by naming one): name, image files, tile size (m), how many shapes of the map and "
         "how many model files name each (missing: named by a shape, not in the project - those shapes show their "
         "built-in look). Only to look at: the clients draw them",
         [](Server& s, std::string&, double) {
             const std::vector<MaterialDef> defs = Project::materialDefsOf(s.project_.templates);
             auto shapesWith = [&](const std::string& name) {
                 return !s.scene_ ? 0 : (int)std::ranges::count_if(s.scene_->entities, [&](const SceneEntity& e) {
                     return e.material == name && !e.collisionOnly;
                 });
             };
             std::string list, missing;
             for (const MaterialDef& def : defs) {
                 std::string images;
                 for (const std::string& file : def.images()) images += std::format("{}{}", images.empty() ? "" : ",", jsonString(file));
                 const auto models = std::ranges::find(s.modelMaterials_, def.name, &std::pair<std::string, int>::first);
                 list += std::format("{}{{\"name\":{},\"images\":[{}],\"tile\":{:.2f},\"shapes\":{},\"models\":{}}}",
                                     list.empty() ? "" : ",", jsonString(def.name), images, def.tile, shapesWith(def.name),
                                     models == s.modelMaterials_.end() ? 0 : models->second);
             }
             if (s.scene_)
                 for (const std::string& name : s.scene_->materialNames())
                     if (std::ranges::find(defs, name, &MaterialDef::name) == defs.end())
                         missing += std::format("{}{}", missing.empty() ? "" : ",", jsonString(name));
             return ok(std::format("\"materials\":[{}],\"missing\":[{}]", list, missing));
         }},
        {"logic", "",
         "Logic of the match (project from the editor): project, map (scene, empty = a landscape from the seed, see world), the runes "
         "running (those of the project, then the one of the map), play style, phases, how many items, recipes and "
         "kinds of gathering spots its templates give, what is "
         "wrong with the project (problems: missing, runes with errors that do not run), the settings of the world "
         "(those of the project with the number this world has for each), variables of all runes with values, effort "
         "so far, and who brings map and files to a joining player (content: send = the server, installed = every "
         "player has the project)",
         [](Server& s, std::string&, double) {
             std::string variables, phases;
             for (LogicVm& vm : s.logics_) // (a list: one value per entry, "NAME[1]", ...)
                 vm.forEachValue([&](const auto&, int, const std::string& name, double value) {
                     variables += std::format("{}{}:{}", variables.empty() ? "" : ",", jsonString(name), value);
                 });
             for (const ModePhase& p : s.project_.mode.phases)
                 phases += std::format("{}{}", phases.empty() ? "" : ",", jsonString(p.name));
             std::string runes;
             for (const std::string& path : s.logicRunes_)
                 runes += std::format("{}{}", runes.empty() ? "" : ",", jsonString(path));
             std::string problems, settings;
             for (size_t i = 0; i < s.project_.settings.size() && i < s.settingValues_.size(); ++i)
                 settings += std::format("{}{}:{}", settings.empty() ? "" : ",", jsonString(s.project_.settings[i].name),
                                         s.settingValues_[i]);
             const std::string features = std::format(
                 "\"items\":{},\"recipes\":{},\"gathering_kinds\":{},\"gathering_spots\":{}", s.items_ ? s.items_->items.size() : 0,
                 s.recipes_.size(), std::ranges::count_if(s.gatherDefs_, [](const GatherDef& d) { return d.gather; }),
                 s.resources_.size());
             for (const std::string& problem : s.projectProblems_)
                 problems += std::format("{}{}", problems.empty() ? "" : ",", jsonString(plainText(problem)));
             LogicVm::Stats stats;
             for (const LogicVm& vm : s.logics_) {
                 stats.events = std::max(stats.events, vm.stats().events);
                 stats.instructions += vm.stats().instructions;
                 stats.seconds += vm.stats().seconds;
             }
             return ok(std::format("\"project\":{},\"content\":{},\"map\":{},\"landscape\":{},\"runes\":[{}],\"map_rune\":{},\"play\":{},\"game_mode\":{},"
                                   "\"phase\":{},\"phases\":[{}],{},\"problems\":[{}],\"settings\":{{{}}},"
                                   "\"variables\":{{{}}},\"events\":{},\"instructions\":{},\"milliseconds\":{:.3f}",
                                   jsonString(s.project_.name), jsonString(s.project_.sendContent ? "send" : "installed"),
                                   jsonString(s.scene_ ? s.scene_->name : std::string()),
                                   s.world_.settings().empty ? "false" : "true",
                                   runes, jsonString(s.mapRune_), jsonString(s.sideRules() ? "side" : "standard"),
                                   jsonString(s.project_.mode.name),
                                   jsonString(s.project_.mode.phases[(size_t)s.phaseIndex_].name), phases, features,
                                   problems, settings, variables,
                                   stats.events, stats.instructions, stats.seconds * 1000.0));
         }},
        {"setting", "[NAME VALUE]",
         "The settings of the world its project defines (what was chosen when the world was created): without "
         "arguments every setting with its number, its options and what it sets (sets: TEMPLATE.field, empty = only the "
         "rules read it); NAME VALUE sets one (any number - the rules read it the next time they ask, usually at the "
         "start of a match: command restart; a field of a template has it when the server starts the world the next "
         "time) and saves it with the world",
         [](Server& s, std::string& args, double) {
             if (!args.empty()) { // (the name may contain spaces: the last word is the value)
                 const size_t split = args.find_last_of(' ');
                 double value = 0;
                 if (split == std::string::npos || !parse(std::string_view(args).substr(split + 1), value) || !std::isfinite(value))
                     return fail("Expected: NAME VALUE (VALUE is a number).");
                 std::string name = args.substr(0, split);
                 while (!name.empty() && name.back() == ' ') name.pop_back();
                 if (!s.setSetting(name, value)) return fail("The project has no setting of this name (names: command setting).");
                 serverLog("API: Setting {} = {}", name, value);
             }
             std::string list;
             for (size_t i = 0; i < s.project_.settings.size() && i < s.settingValues_.size(); ++i) {
                 const ProjectSetting& setting = s.project_.settings[i];
                 std::string options;
                 for (const SettingOption& option : setting.options)
                     options += std::format("{}{{\"label\":{},\"value\":{}}}", options.empty() ? "" : ",",
                                            jsonString(option.label), option.value);
                 list += std::format("{}{{\"name\":{},\"value\":{},\"standard\":{},\"sets\":{},\"options\":[{}]}}",
                                     list.empty() ? "" : ",", jsonString(setting.name), s.settingValues_[i],
                                     setting.standardValue(), jsonString(setting.sets), options);
             }
             return ok(std::format("\"settings\":[{}]", list));
         }},
        {"variable", "NAME [VALUE]",
         "Set a logic variable, e.g. Runde 5; an entry of a list as NAME[INDEX], e.g. Brett[5] 1 (names: command logic). "
         "Without VALUE: what it is now",
         [](Server& s, std::string& args, double) {
             for (const LogicVm& vm : s.logics_)
                 if (const auto [variable, entry] = vm.program().value(args); variable)
                     return ok(std::format("\"value\":{}", vm.value(*variable, entry)));
             // The name may contain spaces: the last word is the value
             const size_t split = args.find_last_of(' ');
             double value = 0;
             if (split == std::string::npos || !parse(std::string_view(args).substr(split + 1), value))
                 return fail("Expected: NAME of a variable, or NAME VALUE (VALUE is a number; truth: 0 or 1).");
             std::string name = args.substr(0, split);
             while (!name.empty() && name.back() == ' ') name.pop_back();
             bool found = false;
             for (LogicVm& vm : s.logics_)
                 if (const auto [variable, entry] = vm.program().value(name); variable) {
                     vm.setValue(*variable, value, entry);
                     found = true;
                 }
             if (!found) return fail("This variable does not exist (names: command logic).");
             for (Client& c : s.clients_) c.screenDirty = true; // (one shown "for a screen rune")
             s.saveMatch();
             serverLog("API: Variable {} = {}", name, value);
             return ok();
         }},
        {"match", "",
         "A match: phase, time left, start place, enemies (alive, still to come), how many structures stand (which: "
         "command structures)",
         [](Server& s, std::string&, double) {
             const MatchState& d = s.match_;
             const int alive = s.waveMonsters(); // without the guards of the map (separate value)
             return ok(std::format(
                 "\"phase\":{},\"seconds_left\":{:.0f},\"start_x\":{:.1f},\"start_z\":{:.1f},"
                 "\"structures\":{},\"enemies_alive\":{},"
                 "\"enemies_to_come\":{},\"enemies_left\":{},\"players\":{},\"spawn_x\":{:.1f},"
                 "\"spawn_z\":{:.1f},\"area_radius_m\":{:.0f},\"guards_alive\":{},\"guards\":{}",
                 jsonString(phaseKindKey(d.phase)), d.secondsLeft, s.start_.x, s.start_.z, s.structures_.size(),
                 alive, s.enemiesToCome(), d.enemiesLeft,
                 s.activeCount(), d.spawnX, d.spawnZ, areaRadius(s.world_.settings()),
                 s.guardCount(), s.mapGuards_.size()));
         }},
        {"world", "",
         "World: seed, game mode, its landscape (name of the template, empty = a map with its own terrain or a flat ground) with "
         "the values of its fields, weather, length of day and night, trees (felled), players online/maximum",
         [](Server& s, std::string&, double now) {
             const WorldSettings& w = s.world_.settings();
             // The fields of the landscape by the keys of the base type and of its options
             std::string name, values;
             if (w.generated() && (!s.scene_ || s.scene_->terrainMode == Scene::TerrainMode::Seed)) {
                 name = s.scene_ && !s.scene_->landscape.empty() ? s.scene_->landscape : s.project_.landscape;
                 if (const AssetTemplate* landscape = s.project_.findLandscape(name))
                     for (const PropertyDef& def : landscape->def()->properties) {
                         const double value = landscape->value(def.key);
                         values += std::format("{}{}:{}", values.empty() ? "" : ",", jsonString(def.key),
                                               propertyHasText(def.kind)         ? jsonString(landscape->text(def.key))
                                               : def.kind == PropertyKind::Choice ? jsonString(def.options[(size_t)value].key)
                                                                                  : std::format("{}", value));
                     }
             }
             const std::vector<PropertyOption>& weather =
                 std::ranges::find(findBaseType("landscape")->properties, "weather", &PropertyDef::key)->options;
             return ok(std::format(
                 "\"seed\":{},\"mode\":{},\"landscape\":{},\"landscape_values\":{{{}}},"
                 "\"weather\":{},\"day_minutes\":{},\"night_minutes\":{},\"trees\":{},\"trees_felled\":{},"
                 "\"players_online\":{},\"players_max\":{},\"world\":{}",
                 s.world_.seed(), jsonString(w.isMatch() ? "match" : "none"), jsonString(name), values,
                 jsonString(weather[std::min<size_t>(w.weather, weather.size() - 1)].key), w.dayMinutes, w.nightMinutes, s.felling_.size(), s.felling_.felledTrees(now).size(),
                 s.activeCount(), s.config_.maxPlayers, jsonString(pathToUtf8(s.store_.dir().filename()))));
         }},
        {"plants", "[TEMPLATE [X Z]]",
         "The plants of the world by species (templates of the base type plant): how many stand, how many are felled, work until "
         "one of size 1 falls, what it gives. With TEMPLATE the 20 of this species nearest to X Z (0 0): number, position, "
         "size, blow points taken, felled",
         [](Server& s, std::string& args, double) {
             const PlantCatalog& plants = s.world_.plants();
             const std::span<const Tree> trees = s.world_.trees();
             std::string list;
             const std::string name = nextQuoted(args);
             if (name.empty()) {
                 std::vector<std::pair<int, int>> counts(plants.plants.size()); // standing, felled
                 for (size_t i = 0; i < trees.size(); ++i) {
                     auto& [standing, felled] = counts[trees[i].species];
                     ++(s.felling_.standing((int)i) ? standing : felled);
                 }
                 for (size_t k = 0; k < counts.size(); ++k) {
                     const PlantDef& def = plants.plants[k];
                     list += std::format("{}{{\"template\":{},\"standing\":{},\"felled\":{},\"fellable\":{},\"work\":{},"
                                         "\"item\":{},\"yield\":{},\"pieces\":{},\"piece_yield\":{},\"regrow_seconds\":{}}}",
                                         list.empty() ? "" : ",", jsonString(def.name), counts[k].first, counts[k].second,
                                         def.fellable, def.work, jsonString(def.itemId ? def.item : std::string()), def.yield,
                                         def.pieces, def.pieceYield, def.regrow);
                 }
                 return ok("\"plants\":[" + list + "]");
             }
             const int meant = s.project_.meantTemplate(name); // ("Eiche" finds "@Natur/Eiche" too)
             const int species = plants.named(meant < 0 ? name : s.project_.templates[(size_t)meant].name);
             if (species < 0) return fail("No plant template of this name in the project.");
             float x = 0, z = 0;
             number(args, x), number(args, z);
             std::vector<int> found;
             for (size_t i = 0; i < trees.size(); ++i)
                 if (trees[i].species == species) found.push_back((int)i);
             auto away = [&](int i) { return std::hypot(trees[(size_t)i].x - x, trees[(size_t)i].z - z); };
             const size_t shown = std::min<size_t>(found.size(), 20);
             std::ranges::partial_sort(found, found.begin() + (ptrdiff_t)shown, {}, away);
             for (size_t k = 0; k < shown; ++k) {
                 const Tree& t = trees[(size_t)found[k]];
                 list += std::format("{}{{\"tree\":{},\"x\":{:.1f},\"z\":{:.1f},\"size\":{:.2f},\"work_done\":{},\"felled\":{}}}",
                                     list.empty() ? "" : ",", found[k], t.x, t.z, t.scale, s.felling_.damage(found[k]),
                                     !s.felling_.standing(found[k]));
             }
             return ok(std::format("\"template\":{},\"count\":{},\"nearest\":[{}]", jsonString(plants.plants[(size_t)species].name),
                                   found.size(), list));
         }},
        {"pieces", "", "Pieces of chopped trunks that still lie around: tree, number, position (x, z in m) and the item they give",
         [](Server& s, std::string&, double) {
             std::vector<Felling::BilletPile> piles;
             s.felling_.piles(piles);
             std::string list;
             for (const Felling::BilletPile& p : piles)
                 for (int i = 0; i < kMaxBillets; ++i) {
                     if (!(p.mask & (1u << i))) continue;
                     const BilletSpot spot = s.felling_.billetSpotOf(s.world_, p.tree, i);
                     const PlantDef& plant = s.world_.plant(s.world_.trees()[p.tree]);
                     list += std::format("{}{{\"tree\":{},\"index\":{},\"x\":{:.1f},\"z\":{:.1f},\"item\":{},\"count\":{}}}",
                                         list.empty() ? "" : ",", p.tree, i, spot.pos.x, spot.pos.z,
                                         jsonString(plant.itemId ? plant.item : std::string()), plant.pieceYield);
                 }
             return ok("\"pieces\":[" + list + "]");
         }},
        {"time", "[HOURS]",
         "Without a number: time of day, sunrise and sunset, day/night, moon, cloud cover, wind. With a number: set the clock for everyone (0..24)",
         [](Server& s, std::string& args, double) {
             if (args.find_first_not_of(' ') == std::string::npos) {
                 const double serverSeconds = (double)s.tick_ / kTickRate;
                 const uint32_t seed = s.world_.seed();
                 return ok(std::format(
                     "\"clock\":{},\"hours\":{:.2f},\"sunrise\":{:.2f},\"sunset\":{:.2f},\"night\":{},\"moon\":{},\"cloud_cover\":{:.2f},"
                     "\"cirrus\":{:.2f},\"wind\":{:.2f},\"rain\":{:.2f},\"mist\":{:.2f},\"clock_stopped\":{},"
                     "\"weather_fixed\":{}",
                     jsonString(clockText(s.clock_)), s.clock_.hours(), s.clock_.sunrise / 60.0, s.clock_.sunset / 60.0,
                     s.clock_.isNight() ? "true" : "false",
                     jsonString(moonPhaseName(s.clock_.moonPhase)), cloudCover(s.clock_, serverSeconds, seed),
                     cirrusAmount(s.clock_, serverSeconds, seed), windStrength(s.clock_, serverSeconds, seed),
                     rainAmount(s.clock_, serverSeconds, seed), mistAmount(s.clock_),
                     s.clock_.stopped ? "true" : "false", s.clock_.clouds >= 0 ? "true" : "false"));
             }
             float hours = 0;
             if (!number(args, hours)) return fail("HOURS is not a number.");
             s.clock_ = clockAtHours(hours, s.clock_.moonPhase, s.clock_);
             return ok(std::format("\"clock\":{}", jsonString(clockText(s.clock_))));
         }},
        {"clockstop", "0|1", "Stop the clock (1) or let it run again (0)", [](Server& s, std::string& args, double) {
             s.clock_.stopped = nextWord(args) == "1";
             return ok();
         }},
        {"clouds", "0..1|-1", "Fixed cloud cover (0 clear .. 1 overcast) or -1 = weather changes",
         [](Server& s, std::string& args, double) {
             float v = 0;
             if (!number(args, v)) return fail("Specify a number.");
             s.clock_.clouds = v < 0 ? -1.0f : std::min(v, 1.0f);
             return ok();
         }},
        {"wind", "0..1|-1", "Fixed wind strength (1 = storm) or -1 = with the weather", [](Server& s, std::string& args, double) {
             float v = 0;
             if (!number(args, v)) return fail("Specify a number.");
             s.clock_.wind = v < 0 ? -1.0f : std::min(v, 1.0f);
             return ok();
         }},
        {"rain", "0..1|-1", "Fixed rain (0 dry .. 1 downpour) or -1 = with the weather (stormy weather rains under dense clouds)",
         [](Server& s, std::string& args, double) {
             float v = 0;
             if (!number(args, v)) return fail("Specify a number.");
             s.clock_.rain = v < 0 ? -1.0f : std::min(v, 1.0f);
             return ok();
         }},
        {"mist", "0..1|-1", "Mist over the land (0 clear .. 1 you see about a hundred metres) or -1 = none but the ground fog",
         [](Server& s, std::string& args, double) {
             float v = 0;
             if (!number(args, v)) return fail("Specify a number.");
             s.clock_.mist = v < 0 ? -1.0f : std::min(v, 1.0f);
             return ok();
         }},
        {"moon", "0..1", "Moon phase (0 new moon, 0.5 full moon)", [](Server& s, std::string& args, double) {
             float v = 0;
             if (!number(args, v)) return fail("Specify a number.");
             s.clock_.moonPhase = std::clamp(v, 0.0f, 0.999f);
             return ok();
         }},
        {"npcs", "0|1", "Stop the computer opponents (1) or let them run (0)", [](Server& s, std::string& args, double) {
             s.npcsPaused_ = nextWord(args) == "1";
             s.playerListDirty_ = true;
             return ok();
         }},
        {"save", "", "Save world and save states now", [](Server& s, std::string&, double now) {
             s.saveFelled(now);
             const int saved = s.saveAll(now);
             s.saveClock();
             s.saveMatch();
             return ok(std::format("\"saved\":{}", saved));
         }},
        {"let_join", "[0|1]", "Whether new players can join: without an argument how it is, 0 closes the game, 1 opens it "
                              "(the rules may change it again)", [](Server& s, std::string& args, double) {
             int open = -1;
             if (!args.empty()) {
                 if (!number(args, open) || open < 0 || open > 1) return fail("Specify 0 or 1.");
                 s.joinable_ = open == 1;
                 serverLog("API: others can{} join", s.joinable_ ? "" : "not");
             }
             std::string infos;
             for (float info : s.announcement_.info) infos += std::format("{}{}", infos.empty() ? "" : ",", info);
             return ok(std::format("\"open\":{},\"alone\":{},\"infos\":[{}],\"version\":{},\"content\":\"{:08x}\"", s.joinable_ ? "true" : "false",
                                   s.alone_ ? "true" : "false", infos, jsonString(s.announcement_.version), s.announcement_.content));
         }},
        {"kick", "PLAYER_ID", "Remove a player from the server", [](Server& s, std::string& args, double) {
             int player = -1;
             if (!number(args, player)) return fail("Specify PLAYER_ID.");
             Client* c = s.clientById(player);
             if (!c) return fail("This player does not exist.");
             s.dropClient(*c, trKey("Removed from the server"), true);
             return ok();
         }},
    };
    return commands;
}

// All details about a player (JSON fields without braces), for "player" and "players"
std::string Server::playerJson(const Client& c, double now) const {
    std::string equipment, bag, materials;
    for (int slot = 0; slot < kInventorySlotCount; ++slot) {
        const ItemDef* item = findItem(c.inventory.slots[(size_t)slot]);
        if (!item) continue;
        if (slot < kEquipSlotCount)
            equipment += std::format("{}{}:{}", equipment.empty() ? "" : ",", jsonString(slotName(slot)),
                                     jsonString(item->name));
        else
            bag += std::format("{}{{\"id\":{},\"name\":{},\"count\":{}}}", bag.empty() ? "" : ",", item->id,
                               jsonString(item->name), c.inventory.count(slot));
    }
    for (int m = 0; m < kPouchSlots; ++m)
        if (const ItemDef* item = findItem(items().pouch[(size_t)m]))
            materials += std::format("{}{}:{}", materials.empty() ? "" : ",", jsonString(item->name),
                                     c.inventory.materials[(size_t)m]);
    std::string bed = "null"; // the structure of their own they start at
    if (const Structure* own = spawnStructure(c))
        bed = std::format("{{\"template\":{},\"x\":{:.1f},\"z\":{:.1f}}}", jsonString(defOf(*own).name), own->position.x,
                          own->position.z);
    return std::format(
        "\"id\":{},\"name\":{},\"npc\":{},\"faction\":{},\"race\":{},\"health\":{},\"max_health\":{},\"alive\":{},"
        "\"respawn_in_s\":{:.0f},\"protected\":{},\"deaths\":{},\"stamina\":{:.0f},\"x\":{:.1f},\"y\":{:.1f},"
        "\"z\":{:.1f},\"yaw_deg\":{:.0f},\"on_ground\":{},\"start\":{},\"structures\":{},\"lying\":{},\"equipment\":{{{}}},"
        "\"bag\":[{}],\"resources\":{{{}}}",
        &c - clients_.data(), jsonString(c.name), c.bot ? "true" : "false", jsonString(factionDef(c.faction).name),
        jsonString(raceDef(c.race).name), c.life.health, maxHealth(c.inventory.equipment(), vitalsOf(c)),
        c.life.alive() ? "true" : "false", c.life.alive() ? 0.0 : std::max(0.0, c.life.respawnAt - now),
        now < c.life.protectedUntil ? "true" : "false", c.life.lives, staminaTenths(c.state.stamina, vitalsOf(c)) / 10.0f, c.state.feet.x,
        c.state.feet.y, c.state.feet.z, c.state.yaw * 180.0f / kPi, c.state.onGround ? "true" : "false",
        bed, ownedStructures(c, -1), c.state.lying ? "true" : "false", equipment, bag, materials);
}

std::string Server::aiSay(std::string text, bool goesOn, double now) {
    std::string rest = cleanChat(text);
    if (rest.empty()) return fail("Empty text.");
    // Spread longer answers over several lines (at spaces, at most 4)
    for (int lines = 0; !rest.empty() && lines < 4; ++lines) {
        std::string part = rest;
        if (part.size() > (size_t)kMaxChatBytes) {
            size_t cut = part.rfind(' ', kMaxChatBytes);
            if (cut == std::string::npos || cut < 40) cut = kMaxChatBytes;
            while (cut > 0 && ((unsigned char)part[cut] & 0xC0) == 0x80) --cut;
            part = rest.substr(0, cut);
        }
        rest = cleanChat(rest.substr(part.size()));
        addChatLine(ChatLine::Kind::Ai, "KI", part, now);
    }
    aiThinkingUntil_ = goesOn ? now + kAiThinkingSeconds : 0;
    return ok();
}

std::string Server::adminCommand(const std::string& command, std::string args, double now) {
    // ("defense": the older name of the command "match", "billets" that of "pieces")
    const std::string_view asked = command == "defense"   ? std::string_view("match")
                                   : command == "billets" ? std::string_view("pieces")
                                                          : std::string_view(command);
    for (const AdminCommand& c : adminCommands())
        if (asked == c.name) return c.run(*this, args, now);
    return fail(std::format("Unknown command \"{}\" (help shows all).", command));
}

// If requests are waiting and no AI is running, start Claude Code (checked every 0.25 s). If it never asked after it
// ended, the start went wrong (not logged in, network, ...): hint in the chat, the output is in ai.log in the world
// folder
void Server::updateAi(double now) {
    if (tick_ % kChatRepeatTicks != 0) return;
    const bool running = aiRunner_.running();
    if (!running && aiWasRunning_) {
        aiWasRunning_ = false;
        if (aiPolledAt_ < aiStartedAt_) {
            addChatLine(ChatLine::Kind::System, "", trKey("The AI could not answer (output: ai.log in the world folder)."), now);
            aiQueue_.clear();
            aiRetryAt_ = now + 20.0;
        }
        if (aiQueue_.empty()) aiThinkingUntil_ = 0;
        serverLog("AI: Claude Code stopped");
    }
    if (!aiAuto_ || aiQueue_.empty() || running || now < aiRetryAt_) return;
    std::string error;
    if (aiRunner_.start(config_.port, store_.dir() / "ai.log", error)) {
        aiWasRunning_ = true;
        aiStartedAt_ = now;
        aiThinkingUntil_ = now + kAiThinkingSeconds;
        serverLog("AI: Claude Code started");
    } else {
        addChatLine(ChatLine::Kind::System, "", error, now);
        aiQueue_.clear();
        aiThinkingUntil_ = 0;
        aiRetryAt_ = now + 20.0;
    }
}
