// The plugin "steam": friends, invitations and packets over Steam (platform/OnlinePlugin.h). Built only if the
// Steamworks SDK lies in third_party/steamworks/sdk - everyone who needs it downloads it from Valve (docs/online.md).
//
// A match is a lobby only friends see. Its data say which game it is; who is a member may send packets to its host.
// The packets go over the relays of Steam: nobody opens a port, and no player learns the IP address of another.

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

#include "steam/steam_api.h"
#include "steam/isteamnetworkingmessages.h"
#include "steam/isteamnetworkingutils.h"

#include "platform/OnlinePlugin.h"

namespace {
constexpr const char* kMark = "best3dgame"; // lobbies of other programs under the same number (480 belongs to everybody)
constexpr double      kLinger = 2.0;        // s a connection stays after the match, for the goodbye
constexpr double      kRetry = 10.0;        // s until a lobby that could not be made is tried again
constexpr double      kRequestLives = 10.0; // s a player may knock before Steam tells us they are in the lobby

double seconds() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

template <size_t N> void copyText(char (&to)[N], const char* from) { std::snprintf(to, N, "%s", from ? from : ""); }

template <class T> T number(const char* text) {
    T value{};
    if (text) std::from_chars(text, text + std::strlen(text), value);
    return value;
}

SteamNetworkingIdentity identityOf(uint64_t id) {
    SteamNetworkingIdentity identity;
    identity.SetSteamID64(id);
    return identity;
}

class SteamPlugin final : public OnlinePlugin {
public:
    int start(const char* app, char* problem, int problemSize) override {
        app_ = number<uint32_t>(app);
        if (app_ == 0) return std::snprintf(problem, (size_t)problemSize, "\"%s\" is no app number", app), 0;
        // Which game this is: Steam itself says it if it started the program, otherwise the project does
#ifdef _WIN32
        if (GetEnvironmentVariableA("SteamAppId", nullptr, 0) == 0) {
            SetEnvironmentVariableA("SteamAppId", app);
            SetEnvironmentVariableA("SteamGameId", app);
        }
#else
        setenv("SteamAppId", app, 0); // (0: what is there stays)
        setenv("SteamGameId", app, 0);
#endif
        SteamErrMsg message{};
        if (SteamAPI_InitEx(&message) != k_ESteamAPIInitResult_OK)
            return std::snprintf(problem, (size_t)problemSize, "%s", message), 0;
        messages_ = SteamNetworkingMessages();
        // Never directly from player to player: that would show each the address of the other
        SteamNetworkingUtils()->SetGlobalConfigValueInt32(k_ESteamNetworkingConfig_P2P_Transport_ICE_Enable,
                                                          k_nSteamNetworkingConfig_P2P_Transport_ICE_Enable_Disable);
        SteamNetworkingUtils()->InitRelayNetworkAccess(); // (takes a few seconds: now, not when somebody joins)
        callbacks_ = new Callbacks(*this);
        return 1;
    }

    void stop() override {
        withdraw();
        leave();
        bool open = false;
        {
            std::lock_guard lock(mutex_);
            open = !peers_.empty();
        }
        if (open) std::this_thread::sleep_for(std::chrono::milliseconds(200)); // (the goodbye goes out)
        closePeers(true);
        created_.Cancel();
        entered_.Cancel();
        delete callbacks_;
        callbacks_ = nullptr;
        SteamAPI_Shutdown();
    }

    void update() override {
        SteamAPI_RunCallbacks();
        const double now = seconds();
        // Who knocked before Steam told us that they are in the lobby
        std::erase_if(knocking_, [&](const auto& k) { return accept(k.first) || now - k.second > kRequestLives; });
        closePeers(false);
    }

    // --- Hosting ---
    void offer(const OnlineMatch& match) override {
        offering_ = true;
        match_ = match;
        if (hostLobby_.IsValid()) return tell();
        if (creating_ || seconds() < retryAt_) return;
        creating_ = true;
        created_.Set(SteamMatchmaking()->CreateLobby(k_ELobbyTypeFriendsOnly, std::clamp(match.maxPlayers, 2, 250)), this,
                     &SteamPlugin::onCreated);
    }

    void withdraw() override {
        offering_ = false;
        if (!hostLobby_.IsValid()) return;
        SteamMatchmaking()->LeaveLobby(hostLobby_);
        hostLobby_ = CSteamID();
        told_.clear();
        knocking_.clear();
        lingerPeers();
    }

    int  offered() override { return hostLobby_.IsValid() && match_.open; }
    void invite(uint64_t friendId) override {
        if (hostLobby_.IsValid()) SteamMatchmaking()->InviteUserToLobby(hostLobby_, CSteamID((uint64)friendId));
    }

    // --- Friends ---
    int friends(OnlineFriend* out, int most) override {
        int count = 0;
        const int all = SteamFriends()->GetFriendCount(k_EFriendFlagImmediate);
        for (int i = 0; i < all && count < most; ++i) {
            const CSteamID id = SteamFriends()->GetFriendByIndex(i, k_EFriendFlagImmediate);
            if (SteamFriends()->GetFriendPersonaState(id) == k_EPersonaStateOffline) continue;
            OnlineFriend& f = out[count++];
            f.id = id.ConvertToUint64();
            copyText(f.name, SteamFriends()->GetFriendPersonaName(id));
            FriendGameInfo_t game;
            f.playing = SteamFriends()->GetFriendGamePlayed(id, &game) && game.m_gameID.AppID() == app_;
        }
        return count;
    }

    int games(OnlineGame* out, int most) override {
        int count = 0;
        const int all = SteamFriends()->GetFriendCount(k_EFriendFlagImmediate);
        for (int i = 0; i < all && count < most; ++i) {
            FriendGameInfo_t game;
            if (!SteamFriends()->GetFriendGamePlayed(SteamFriends()->GetFriendByIndex(i, k_EFriendFlagImmediate), &game)) continue;
            if (game.m_gameID.AppID() != app_ || !game.m_steamIDLobby.IsValid()) continue;
            const uint64_t lobby = game.m_steamIDLobby.ConvertToUint64();
            if (std::any_of(out, out + count, [&](const OnlineGame& g) { return g.lobby == lobby; })) continue; // (two friends in one)
            OnlineGame found{.lobby = lobby};
            if (read(game.m_steamIDLobby, found.match)) out[count++] = found;
            SteamMatchmaking()->RequestLobbyData(game.m_steamIDLobby); // (the answer is there the next time)
        }
        return count;
    }

    // --- Joining ---
    void join(uint64_t lobby) override {
        leave();
        join_ = OnlineJoin::Waiting;
        entered_.Set(SteamMatchmaking()->JoinLobby(CSteamID((uint64)lobby)), this, &SteamPlugin::onEntered);
    }

    OnlineJoin joining(uint64_t* host, OnlineMatch* match) override {
        *host = host_;
        *match = joined_;
        return join_;
    }

    void leave() override {
        join_ = OnlineJoin::None;
        host_ = 0;
        if (!guestLobby_.IsValid()) return;
        SteamMatchmaking()->LeaveLobby(guestLobby_);
        guestLobby_ = CSteamID();
        lingerPeers();
    }

    uint64_t requested() override { return std::exchange(requested_, 0); }

    // --- Packets (any thread) ---
    void send(uint64_t peer, int channel, const uint8_t* data, int size) override {
        {
            std::lock_guard lock(mutex_);
            peers_.try_emplace(peer, 0.0);
        }
        messages_->SendMessageToUser(identityOf(peer), data, (uint32)size,
                                     k_nSteamNetworkingSend_UnreliableNoNagle | k_nSteamNetworkingSend_AutoRestartBrokenSession,
                                     channel);
    }

    int receive(int channel, uint64_t* peer, uint8_t* buffer, int size) override {
        SteamNetworkingMessage_t* message = nullptr;
        while (messages_->ReceiveMessagesOnChannel(channel, &message, 1) == 1) {
            const int length = (int)message->m_cbSize;
            *peer = message->m_identityPeer.GetSteamID64();
            const bool fits = length <= size && *peer != 0;
            if (fits) std::memcpy(buffer, message->m_pData, (size_t)length);
            message->Release();
            if (fits) return length;
        }
        return -1;
    }

private:
    // (an object of its own: what is registered here must not be before SteamAPI_InitEx)
    struct Callbacks {
        explicit Callbacks(SteamPlugin& plugin)
            : plugin(plugin), joinRequested(this, &Callbacks::onJoinRequested), sessionRequest(this, &Callbacks::onSessionRequest) {}
        void onJoinRequested(GameLobbyJoinRequested_t* event) { plugin.requested_ = event->m_steamIDLobby.ConvertToUint64(); }
        void onSessionRequest(SteamNetworkingMessagesSessionRequest_t* event) {
            const uint64_t id = event->m_identityRemote.GetSteamID64();
            if (id != 0 && !plugin.accept(id)) plugin.knocking_[id] = seconds();
        }
        SteamPlugin& plugin;
        CCallback<Callbacks, GameLobbyJoinRequested_t>                joinRequested;
        CCallback<Callbacks, SteamNetworkingMessagesSessionRequest_t> sessionRequest;
    };

    void onCreated(LobbyCreated_t* event, bool failed) {
        creating_ = false;
        if (failed || event->m_eResult != k_EResultOK) {
            retryAt_ = seconds() + kRetry;
            return;
        }
        hostLobby_ = CSteamID(event->m_ulSteamIDLobby);
        told_.clear();
        if (offering_) tell();
        else withdraw(); // (the match ended meanwhile)
    }

    void onEntered(LobbyEnter_t* event, bool failed) {
        if (join_ != OnlineJoin::Waiting) { // (given up meanwhile)
            if (!failed) SteamMatchmaking()->LeaveLobby(CSteamID(event->m_ulSteamIDLobby));
            return;
        }
        join_ = OnlineJoin::Failed;
        if (failed || event->m_EChatRoomEnterResponse != k_EChatRoomEnterResponseSuccess) return;
        guestLobby_ = CSteamID(event->m_ulSteamIDLobby);
        // (a host who is gone leaves the lobby to somebody else: that one has no match for us)
        host_ = number<uint64_t>(SteamMatchmaking()->GetLobbyData(guestLobby_, "host"));
        if (host_ == 0 || host_ != SteamMatchmaking()->GetLobbyOwner(guestLobby_).ConvertToUint64()) return;
        if (!read(guestLobby_, joined_)) return;
        join_ = OnlineJoin::Joined;
        std::lock_guard lock(mutex_);
        peers_[host_] = 0; // (just left and back again: the connection stays)
    }

    // Only what changed: every value is a message to all friends in the lobby
    void tell(const char* key, const std::string& value) {
        std::string& before = told_[key];
        if (before == value && !value.empty()) return;
        if (SteamMatchmaking()->SetLobbyData(hostLobby_, key, value.c_str())) before = value;
    }
    void tell() {
        tell("engine", kMark);
        tell("host", std::to_string(SteamUser()->GetSteamID().ConvertToUint64()));
        tell("name", match_.name);
        tell("project", match_.project);
        tell("version", match_.version);
        tell("content", std::to_string(match_.content));
        tell("id", std::to_string(match_.id));
        tell("protocol", std::to_string(match_.protocol));
        tell("players", std::to_string(match_.players));
        tell("most", std::to_string(match_.maxPlayers));
        char info[128];
        std::snprintf(info, sizeof info, "%.6g %.6g %.6g %.6g", match_.info[0], match_.info[1], match_.info[2], match_.info[3]);
        tell("info", info);
        const std::string open = match_.open ? "1" : "0";
        if (told_["open"] != open) SteamMatchmaking()->SetLobbyJoinable(hostLobby_, match_.open != 0);
        tell("open", open);
    }

    static bool read(CSteamID lobby, OnlineMatch& out) {
        const auto value = [&](const char* key) { return SteamMatchmaking()->GetLobbyData(lobby, key); };
        if (std::strcmp(value("engine"), kMark) != 0) return false;
        out = {};
        copyText(out.name, value("name"));
        copyText(out.project, value("project"));
        copyText(out.version, value("version"));
        out.content = number<uint32_t>(value("content"));
        out.id = number<uint32_t>(value("id"));
        out.protocol = number<uint32_t>(value("protocol"));
        out.players = number<int32_t>(value("players"));
        out.maxPlayers = number<int32_t>(value("most"));
        out.open = number<int32_t>(value("open"));
        const char* text = value("info");
        for (float& n : out.info) {
            char* end = nullptr;
            n = std::strtof(text, &end);
            text = end;
        }
        return true;
    }

    // Only who is in the same match may talk to us
    bool accept(uint64_t id) {
        bool known = id == host_ && host_ != 0;
        if (hostLobby_.IsValid())
            for (int i = 0, n = SteamMatchmaking()->GetNumLobbyMembers(hostLobby_); i < n && !known; ++i)
                known = SteamMatchmaking()->GetLobbyMemberByIndex(hostLobby_, i).ConvertToUint64() == id;
        if (!known) return false;
        {
            std::lock_guard lock(mutex_);
            peers_[id] = 0; // (back again while the old connection was about to close)
        }
        messages_->AcceptSessionWithUser(identityOf(id));
        return true;
    }

    void lingerPeers() {
        std::lock_guard lock(mutex_);
        for (auto& [id, closeAt] : peers_)
            if (closeAt == 0) closeAt = seconds() + kLinger;
    }
    void closePeers(bool all) {
        std::lock_guard lock(mutex_);
        const double now = seconds();
        std::erase_if(peers_, [&](const auto& peer) {
            if (!all && (peer.second == 0 || peer.second > now)) return false;
            messages_->CloseSessionWithUser(identityOf(peer.first));
            return true;
        });
    }

    uint32_t                   app_ = 0;
    ISteamNetworkingMessages*  messages_ = nullptr;
    Callbacks*                 callbacks_ = nullptr;
    // Hosting
    OnlineMatch                        match_;
    CSteamID                           hostLobby_;
    bool                               offering_ = false, creating_ = false;
    double                             retryAt_ = 0;
    std::map<std::string, std::string> told_;
    std::map<uint64_t, double>         knocking_; // who wants to talk but is not in the lobby yet, since when
    CCallResult<SteamPlugin, LobbyCreated_t> created_;
    // Joining
    OnlineJoin  join_ = OnlineJoin::None;
    OnlineMatch joined_;
    CSteamID    guestLobby_;
    uint64_t    host_ = 0, requested_ = 0;
    CCallResult<SteamPlugin, LobbyEnter_t> entered_;
    // Connections: when to close them (0 = in use)
    std::mutex                 mutex_;
    std::map<uint64_t, double> peers_;
};
} // namespace

B3D_PLUGIN_EXPORT OnlinePlugin* b3dOnlinePlugin(int version) {
    static SteamPlugin plugin;
    return version == kOnlinePluginVersion ? &plugin : nullptr;
}
