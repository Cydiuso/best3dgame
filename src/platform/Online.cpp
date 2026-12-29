#include "platform/Online.h"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <cstring>
#include <utility>

#include "core/Log.h"
#include "core/System.h"
#include "core/Text.h"
#include "logic/FinishedGame.h"
#include "net/Protocol.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace {
constexpr double           kAskAgain = 1.0;     // s between two looks at friends and their matches
constexpr double           kJoinTimeout = 15.0; // s until the service has to have let us in
constexpr std::string_view kLobby = "lobby:";

void* openLibrary(const std::filesystem::path& file) {
#ifdef _WIN32
    // (altered search path: what the plugin needs itself, e.g. steam_api64.dll, lies beside it and not beside the program)
    return (void*)LoadLibraryExW(file.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
#else
    return dlopen(file.c_str(), RTLD_NOW | RTLD_LOCAL);
#endif
}

void* findFunction(void* library, const char* name) {
#ifdef _WIN32
    return (void*)GetProcAddress((HMODULE)library, name);
#else
    return dlsym(library, name);
#endif
}

void closeLibrary(void* library) {
#ifdef _WIN32
    FreeLibrary((HMODULE)library);
#else
    dlclose(library);
#endif
}

// A name of a project ends up in a path: only a plain file name of the folder plugins/
bool plainName(std::string_view name) {
    return !name.empty() && name.size() <= 32 && std::ranges::all_of(name, [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
    });
}

template <size_t N> void copyText(char (&to)[N], std::string_view from) {
    size_t length = std::min(from.size(), N - 1);
    while (length > 0 && length < from.size() && ((unsigned char)from[length] & 0xC0) == 0x80) --length; // (no half letter)
    std::memcpy(to, from.data(), length);
    to[length] = 0;
}

// (what comes from others need not end)
template <size_t N> std::string readText(const char (&from)[N]) { return std::string(from, std::find(from, from + N, '\0')); }

GameAnnouncement announcementOf(const OnlineMatch& match) {
    GameAnnouncement a{.id = match.id,
                       .protocol = (uint16_t)(match.protocol <= 0xFFFF ? match.protocol : 0),
                       .players = match.players,
                       .maxPlayers = match.maxPlayers,
                       .hosted = true,
                       .name = readText(match.name),
                       .project = readText(match.project),
                       .version = readText(match.version),
                       .content = match.content};
    std::ranges::copy(match.info, a.info.begin());
    return a;
}
} // namespace

Online::~Online() {
    if (!plugin_) return;
    setPacketRelay(nullptr);
    plugin_->stop();
    closeLibrary(library_);
}

void Online::start(const std::string& plugin, const std::string& app) {
    if (started_ || plugin.empty()) return;
    started_ = true;
    if (!plainName(plugin)) return logInfo("Online: \"{}\" is no name of a plugin", plugin);
#ifdef _WIN32
    const std::filesystem::path file = executableDir() / "plugins" / (plugin + ".dll");
#else
    const std::filesystem::path file = executableDir() / "plugins" / (plugin + ".so");
#endif
    std::error_code none;
    if (!std::filesystem::exists(file, none))
        return logInfo("Online: the plugin \"{}\" is not installed (docs/online.md): friends can join in the own network only", plugin);
    library_ = openLibrary(file);
    if (!library_) return logInfo("Online: the plugin \"{}\" cannot be loaded (is a library beside it missing?)", plugin);
    const auto entry = (OnlinePluginEntry)findFunction(library_, kOnlinePluginEntry);
    OnlinePlugin* found = entry ? entry(kOnlinePluginVersion) : nullptr;
    char problem[256] = "it belongs to another version of the engine";
    if (!found || !found->start(app.c_str(), problem, (int)sizeof problem)) {
        problem[sizeof problem - 1] = 0;
        logInfo("Online: {} is not available: {}", plugin, problem);
        closeLibrary(library_);
        library_ = nullptr;
        return;
    }
    plugin_ = found;
    setPacketRelay(this);
    logInfo("Online: {} is ready (app {})", plugin, app);
}

void Online::update(double now) {
    now_ = now;
    if (plugin_) plugin_->update();
}

void Online::offer(const std::optional<GameAnnouncement>& match, bool open) {
    if (!plugin_) return;
    if (!match) {
        if (std::exchange(offering_, false)) plugin_->withdraw();
        invited_.clear();
        return;
    }
    OnlineMatch m{.id = match->id, .protocol = match->protocol, .content = match->content, .players = match->players, .maxPlayers = match->maxPlayers, .open = open};
    copyText(m.name, match->name);
    copyText(m.project, match->project);
    copyText(m.version, match->version);
    std::ranges::copy(match->info, m.info);
    offering_ = true;
    plugin_->offer(m);
}

const std::vector<Online::Friend>& Online::friends() {
    if (!plugin_ || now_ - friendsAt_ < kAskAgain) return friends_;
    friendsAt_ = now_;
    std::vector<OnlineFriend> found(256);
    found.resize((size_t)std::clamp(plugin_->friends(found.data(), (int)found.size()), 0, (int)found.size()));
    friends_.clear();
    for (const OnlineFriend& f : found) friends_.push_back({f.id, readText(f.name), f.playing != 0, invited_.contains(f.id)});
    std::ranges::sort(friends_, [](const Friend& a, const Friend& b) {
        return a.playing != b.playing ? a.playing : a.name != b.name ? a.name < b.name : a.id < b.id;
    });
    return friends_;
}

void Online::invite(uint64_t friendId) {
    if (!canInvite()) return;
    plugin_->invite(friendId);
    invited_.insert(friendId);
    for (Friend& f : friends_) f.invited |= f.id == friendId;
}

const std::vector<Online::Game>& Online::games() {
    if (!plugin_ || now_ - gamesAt_ < kAskAgain) return games_;
    gamesAt_ = now_;
    std::vector<OnlineGame> found(64);
    found.resize((size_t)std::clamp(plugin_->games(found.data(), (int)found.size()), 0, (int)found.size()));
    games_.clear();
    for (const OnlineGame& g : found)
        if (g.lobby != 0 && g.match.open) games_.push_back({lobbyAddress(g.lobby), announcementOf(g.match)});
    return games_;
}

std::string Online::lobbyAddress(uint64_t lobby) { return std::string(kLobby) + std::to_string(lobby); }

uint64_t Online::parseLobby(std::string_view text) {
    if (!text.starts_with(kLobby)) return 0;
    text.remove_prefix(kLobby.size());
    uint64_t lobby = 0;
    const auto [end, problem] = std::from_chars(text.data(), text.data() + text.size(), lobby);
    return problem == std::errc{} && end == text.data() + text.size() ? lobby : 0;
}

void Online::join(uint64_t lobby) {
    if (!plugin_ || lobby == 0) return;
    leave();
    joining_ = true;
    joinStarted_ = now_;
    plugin_->join(lobby);
}

uint64_t Online::takeRequested() { return plugin_ ? plugin_->requested() : 0; }

std::optional<Online::Joined> Online::takeJoined(std::string_view project) {
    if (!joining_) return std::nullopt;
    uint64_t host = 0;
    OnlineMatch match;
    const OnlineJoin state = plugin_->joining(&host, &match);
    if (state == OnlineJoin::Waiting && now_ - joinStarted_ < kJoinTimeout) return std::nullopt;
    joining_ = false;
    joined_ = true; // (whatever it became: leave() puts an end to it)
    const GameAnnouncement found = announcementOf(match);
    Joined result;
    if (state != OnlineJoin::Joined) result.problem = trKey("This match is over or full.");
    else if (found.project != project) result.problem = packText("This friend plays something else: {}.", found.project);
    else if (std::string other = whyNotJoin(found); !other.empty()) result.problem = std::move(other);
    else result.address = NetAddress::fromRelay(host).toString();
    if (!result.problem.empty()) leave();
    return result;
}

void Online::leave() {
    if (plugin_ && (joining_ || joined_)) plugin_->leave();
    joining_ = joined_ = false;
}

void Online::send(uint64_t peer, bool toServer, std::span<const uint8_t> data) {
    plugin_->send(peer, toServer ? 0 : 1, data.data(), (int)data.size());
}

int Online::receive(bool asServer, uint64_t& peer, std::span<uint8_t> buffer) {
    return plugin_->receive(asServer ? 0 : 1, &peer, buffer.data(), (int)buffer.size());
}
