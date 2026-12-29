// Playing with friends over a service (platform/Online.h): addresses of the relay, packets of two sockets over it, who
// counts as far away, and the plugin of the tests (tools/test_online_plugin.cpp) loaded like a real one
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>

#include "net/Protocol.h"
#include "platform/Online.h"

namespace {
void require(bool ok, const char* what) {
    if (ok) return;
    std::fprintf(stderr, "FAILED: %s\n", what);
    std::exit(1);
}

// Host 7 and guest 9 in one program: what one side sends lies ready for the other
struct Loop final : PacketRelay {
    std::deque<std::vector<uint8_t>> toServer, toClient;
    uint64_t lastPeer = 0;
    void send(uint64_t peer, bool server, std::span<const uint8_t> data) override {
        lastPeer = peer;
        (server ? toServer : toClient).emplace_back(data.begin(), data.end());
    }
    int receive(bool asServer, uint64_t& peer, std::span<uint8_t> buffer) override {
        auto& queue = asServer ? toServer : toClient;
        if (queue.empty()) return -1;
        const std::vector<uint8_t> data = std::move(queue.front());
        queue.pop_front();
        std::copy(data.begin(), data.end(), buffer.begin());
        peer = asServer ? 9 : 7;
        return (int)data.size();
    }
};

void setVariable(const char* name, const std::string& value) {
#ifdef _WIN32
    _putenv_s(name, value.c_str());
#else
    setenv(name, value.c_str(), 1);
#endif
}
} // namespace

int main() {
    NetSystem net;
    std::string error;
    NetAddress address;
    const uint64_t id = 76561197960287930ull;
    const NetAddress peer = NetAddress::fromRelay(id);
    require(peer.isRelay() && peer.relayPeer() == id && peer.toString() == "relay:76561197960287930", "address of a player");
    require(!peer.isLoopback() && !peer.isLocalNetwork() && !peer.isIPv4(), "a player over the relay is nobody of the own network");
    require(!resolveAddress(peer.toString(), 1, address, error), "without a service there is nobody to reach");
    Loop relay;
    setPacketRelay(&relay);
    require(resolveAddress(" relay:76561197960287930 ", 1, address, error) && address == peer, "round trip of the address");
    for (const char* wrong : {"relay:", "relay:0", "relay:12x", "relay:99999999999999999999999"})
        require(!resolveAddress(wrong, 1, address, error), wrong);
    NetAddress spoofed = peer;
    spoofed.port = 8172;
    require(!spoofed.isRelay(), "a packet from the network cannot claim to come over the relay");

    // Two sockets
    UdpSocket server, client, outside;
    require(server.open(0, error) && client.open(0, error) && outside.open(0, error), "sockets");
    server.useRelay(RelayRole::Server);
    client.useRelay(RelayRole::Client);
    const uint8_t question[] = {1, 2, 3}, answer[] = {4, 5};
    uint8_t buffer[64];
    client.send(NetAddress::fromRelay(7), question);
    require(relay.lastPeer == 7 && client.receive(address, buffer) == -1, "a question goes to the server only");
    require(outside.receive(address, buffer) == -1, "a socket without a role hears nothing");
    require(server.receive(address, buffer) == 3 && address == NetAddress::fromRelay(9) && buffer[2] == 3, "the question arrives");
    server.send(address, answer);
    require(relay.lastPeer == 9 && client.receive(address, buffer) == 2 && address == NetAddress::fromRelay(7), "the answer arrives");
    client.close();
    require(client.open(0, error), "open again");
    client.send(NetAddress::fromRelay(7), question);
    require(server.receive(address, buffer) == -1, "the role ends with the socket");
    setPacketRelay(nullptr);

    // Addresses of a match
    require(Online::parseLobby(Online::lobbyAddress(id)) == id, "round trip of a match");
    for (const char* wrong : {"", "lobby:", "lobby:x", "relay:5", "127.0.0.1"}) require(Online::parseLobby(wrong) == 0, wrong);

    // No plugin: everything is empty and nothing happens
    {
        Online none;
        none.start("not_there", "1");
        none.update(1);
        none.offer(GameAnnouncement{}, true);
        none.join(5);
        none.invite(5);
        require(!none.running() && none.friends().empty() && none.games().empty() && !none.joining() && !none.takeJoined("x") &&
                !none.canInvite() && none.takeRequested() == 0, "without a plugin");
    }
    {
        Online path;
        path.start("../steam", "1");
        require(!path.running(), "a project cannot name a path");
    }

    // The plugin of the tests, with a friend "Ann" whose match lies in the folder
    const std::filesystem::path folder = std::filesystem::temp_directory_path() / ("b3d-test-online-" + std::to_string(std::random_device{}()));
    std::filesystem::create_directories(folder);
    setVariable("B3D_TEST_FRIENDS", folder.string());
    setVariable("B3D_TEST_PLAYER", "2 Ben");
    auto lobby = [&](const char* project, uint32_t protocol, bool open) {
        OnlineMatch match{.id = 77, .protocol = protocol, .players = 1, .maxPlayers = 4, .info = {3, 2, 1, 0}, .open = open};
        std::snprintf(match.name, sizeof match.name, "Ann");
        std::snprintf(match.project, sizeof match.project, "%s", project);
        std::snprintf(match.version, sizeof match.version, "1.1");
        std::ofstream(folder / "lobby-1", std::ios::binary).write(reinterpret_cast<const char*>(&match), sizeof match);
    };
    std::ofstream(folder / "player-1") << "42099 Ann";
    lobby("Game", kProtocolVersion, true);
    {
        Online online;
        online.start("test", "480");
        require(online.running(), "the plugin of the tests loads (build the target online_test)");
        online.update(10);
        require(online.friends().size() == 1 && online.friends()[0].name == "Ann" && online.friends()[0].playing, "a friend");
        require(online.games().size() == 1 && online.games()[0].address == "lobby:1" && online.games()[0].match.name == "Ann" &&
                online.games()[0].match.info[0] == 3 && online.games()[0].match.id == 77 && online.games()[0].match.maxPlayers == 4 && online.games()[0].match.version == "1.1", "the match of a friend");
        online.join(1);
        auto joined = online.takeJoined("Game");
        require(joined && joined->problem.empty() && joined->address == "relay:1" && !online.joining(), "joining");
        online.join(1);
        joined = online.takeJoined("Other");
        require(joined && !joined->problem.empty(), "another project");
        lobby("Game", kProtocolVersion + 1, true);
        online.join(1);
        joined = online.takeJoined("Game");
        require(joined && !joined->problem.empty(), "another version");
        lobby("Game", kProtocolVersion, false);
        online.update(20);
        require(online.games().empty(), "a closed match is not shown");
        online.join(1);
        joined = online.takeJoined("Game");
        require(joined && !joined->problem.empty(), "a closed match cannot be joined");
        // Hosting
        require(!online.canInvite(), "nothing to invite to");
        online.offer(GameAnnouncement{.protocol = kProtocolVersion, .players = 1, .maxPlayers = 8, .name = std::string(90, 'n')}, false);
        require(!online.canInvite(), "a closed match invites nobody");
        online.offer(GameAnnouncement{.protocol = kProtocolVersion, .players = 1, .maxPlayers = 8, .name = std::string(90, 'n')}, true);
        require(online.canInvite(), "an open match");
        online.invite(1);
        require(online.friends()[0].invited && std::filesystem::exists(folder / "invite-1"), "an invitation");
        online.offer(std::nullopt, false);
        online.update(30);
        require(!online.canInvite() && !online.friends()[0].invited && !std::filesystem::exists(folder / "lobby-2"), "the match is over");
    }
    std::error_code none;
    std::filesystem::remove_all(folder, none);
    std::puts("Playing with friends: all checks passed");
}
