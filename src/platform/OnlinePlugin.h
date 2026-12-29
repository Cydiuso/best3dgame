#pragma once

#include <cstddef>
#include <cstdint>

// What a plugin for playing with friends offers the engine: a library of its own in the folder plugins/ beside the
// program (steam.dll / steam.so, sources: plugins/), loaded while the game runs if the project names it (project.txt
// "online steam 480"). The engine itself knows no service and builds, starts and plays without any of them: a service
// comes with an SDK whose licence each user of the engine accepts for themselves (platform/Online.h is the other side).
//
// A service brings two things: the friends (who is there, invite, join) and a way for packets between two players
// that needs no address, no open port and no server of ours. Rules of a match, protocol and server know nothing of it.
//
// Only plain types: engine and plugin may be built apart. All texts are UTF-8 and end with 0.

constexpr int kOnlinePluginVersion = 2; // raised with every change of this file; a plugin of another one is not taken

// The match a player hosts, as friends see it before they join
struct OnlineMatch {
    char     name[64] = {};    // of the player who hosts
    char     project[64] = {}; // only games of the same project find each other
    char     version[32] = {}; // of the project, for people
    uint32_t id = 0;           // random per match: one that is found in the own network too is shown once
    uint32_t protocol = 0;     // another one, or other files (0 = unknown): it is shown, but cannot be joined
    uint32_t content = 0;
    int32_t  players = 0, maxPlayers = 0;
    float    info[4] = {};     // what its rules tell those who look for a game
    int32_t  open = 0;         // 0 = nobody else can join at the moment (whoever is in stays in)
};
struct OnlineGame {
    uint64_t    lobby = 0; // 0 = none
    OnlineMatch match;
};
struct OnlineFriend {
    uint64_t id = 0;
    char     name[64] = {};
    int32_t  playing = 0; // has this game open right now
};
enum class OnlineJoin : int32_t { None, Waiting, Joined, Failed };

class OnlinePlugin {
public:
    // --- Main thread only ---
    // app: the number of the game at the service (project.txt). 0 = failed, why stands in problem (English)
    virtual int  start(const char* app, char* problem, int problemSize) = 0;
    virtual void stop() = 0;
    virtual void update() = 0; // once per picture: what the service has to report

    // Hosting: again whenever something of the match changed. The first call makes it visible to friends.
    // withdraw: the match is over. Packets sent just before (the goodbye) still have to go out.
    virtual void offer(const OnlineMatch& match) = 0;
    virtual void withdraw() = 0;
    virtual int  offered() = 0; // 1 = friends can be invited now
    virtual void invite(uint64_t friendId) = 0;

    // Friends who are online, and the open matches among them. Fill the array, return how many
    virtual int friends(OnlineFriend* out, int most) = 0;
    virtual int games(OnlineGame* out, int most) = 0;

    // Joining: join, then ask joining until it is no longer Waiting. Joined: host is the peer to send to.
    // leave: out of that match again (as withdraw: the goodbye still goes out)
    virtual void       join(uint64_t lobby) = 0;
    virtual OnlineJoin joining(uint64_t* host, OnlineMatch* match) = 0;
    virtual void       leave() = 0;
    virtual uint64_t   requested() = 0; // a match the player chose in the service itself (an invitation taken); 0 = none

    // --- Any thread ---
    // Packets like UDP: may get lost or overtake each other. channel: 0 = to the server of the host, 1 = to a guest.
    // Only who is in the same match may be heard. receive: length, or -1 if nothing is pending
    virtual void send(uint64_t peer, int channel, const uint8_t* data, int size) = 0;
    virtual int  receive(int channel, uint64_t* peer, uint8_t* buffer, int size) = 0;

protected:
    ~OnlinePlugin() = default; // (it belongs to its library)
};

// The one function a plugin exports. nullptr if it does not know this version
#ifdef _WIN32
#define B3D_PLUGIN_EXPORT extern "C" __declspec(dllexport)
#else
#define B3D_PLUGIN_EXPORT extern "C" __attribute__((visibility("default")))
#endif
using OnlinePluginEntry = OnlinePlugin* (*)(int version);
constexpr const char* kOnlinePluginEntry = "b3dOnlinePlugin";
