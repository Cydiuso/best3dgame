// Finding games (net/Discovery.h): the code of a game, the question and the answer, and a round trip on this computer
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>

#include "core/Text.h"
#include "logic/FinishedGame.h"
#include "net/Discovery.h"
#include "net/Protocol.h"

namespace {
void require(bool ok, const char* what) {
    if (ok) return;
    std::fprintf(stderr, "FAILED: %s\n", what);
    std::exit(1);
}
} // namespace

int main() {
    NetSystem net;
    // Codes: every released port, letters typed carelessly, a wrong letter
    const uint8_t home[4] = {192, 168, 178, 23};
    for (int i = 0; i < kGamePorts; ++i) {
        const NetAddress address = NetAddress::fromIPv4(home, (uint16_t)(kDefaultPort + i));
        const std::string code = joinCode(address);
        require(code.size() == 9 && code[4] == '-', "form of the code");
        require(parseJoinCode(code) == address, "round trip of the code");
        std::string careless = " ";
        for (char c : code) careless += c == '-' ? ' ' : c == '0' ? 'o' : c == '1' ? 'l' : (char)std::tolower(c);
        require(parseJoinCode(careless) == address, "code typed carelessly");
    }
    require(joinCode(NetAddress::fromIPv4(home, 80)).empty(), "another port has no code");
    int noticed = 0;
    const std::string code = joinCode(NetAddress::fromIPv4(home, kDefaultPort));
    for (size_t i = 0; i < code.size(); ++i) {
        std::string wrong = code;
        if (wrong[i] != '-') wrong[i] = wrong[i] == '7' ? '8' : '7';
        noticed += wrong != code && !parseJoinCode(wrong);
    }
    require(noticed >= 4, "most wrong letters are noticed");
    for (const char* text : {"", "localhost", "192.168.0.10", "[2001:db8::1]:8172", "AAAA-AAA"})
        require(!parseJoinCode(text), "an address is no code");

    // Who counts as the own network
    auto local = [](uint8_t a, uint8_t b) { const uint8_t ip[4] = {a, b, 1, 2}; return NetAddress::fromIPv4(ip, 1).isLocalNetwork(); };
    require(local(127, 0) && local(10, 9) && local(172, 16) && local(172, 31) && local(192, 168) && local(169, 254), "private");
    require(!local(172, 32) && !local(8, 8) && !local(192, 169), "public");

    // The answer is never longer than the question
    const std::vector<uint8_t> query = encodeGameQuery(77);
    require(decodeGameQuery(query) == 77u, "question");
    GameAnnouncement game{.id = 5, .protocol = 94, .players = 2, .maxPlayers = 8, .hosted = true,
                          .name = std::string(90, 'n'), .project = std::string(90, 'p'), .info = {1, 2.5f, -3, 4}, .version = std::string(90, 'v'), .content = 0xFFFFFFFF};
    require(encodeGameAnnouncement(77, game).size() <= query.size(), "an answer longer than the question");
    game.name = "J\xC3\xB6rg", game.project = "CannonBalls", game.version = "1.1", game.content = 0xA1B2C3D4;
    const std::vector<uint8_t> packet = encodeGameAnnouncement(77, game);
    require(!decodeGameAnnouncement(packet, 78), "answer to somebody else");
    for (size_t n = 0; n < packet.size(); ++n) require(!decodeGameAnnouncement(std::span(packet.data(), n), 77), "cut off");
    const auto back = decodeGameAnnouncement(packet, 77);
    require(back && back->name == game.name && back->project == game.project && back->info == game.info && back->hosted &&
            back->players == 2 && back->maxPlayers == 8 && back->protocol == 94 && back->id == 5 && back->version == "1.1" && back->content == 0xA1B2C3D4, "answer");
    std::vector<uint8_t> later = packet;
    later.push_back(7);
    require(decodeGameAnnouncement(later, 77).has_value(), "a later version may say more at the end");

    // Who can be joined: this program is the engine here, it compares the files while joining
    require(!whyNotJoin(*back).empty(), "another protocol");
    game.protocol = kProtocolVersion;
    require(whyNotJoin(game).empty(), "the engine joins a finished game of its protocol");
    require(sameContent(5, 5) && sameContent(0, 5) && sameContent(5, 0) && !sameContent(5, 6), "the same files, or unknown");
    require(plainText(otherVersion("1.1", "1.0")) == "Other version: 1.1, you have 1.0", "names both versions");
    require(plainText(otherVersion("1.0", "1.0")) == "Version 1.0 as well, but with other files", "the same number");
    require(!otherVersion("", "1.0").empty(), "a game that says no version");

    // A server on one of the ports is found, and forgotten once it is gone
    UdpSocket server;
    std::string error;
    uint16_t port = kDefaultPort + kGamePorts - 1;
    while (port >= kDefaultPort && !server.open(port, error)) --port;
    require(server.isOpen(), "no free port");
    GameFinder finder;
    double now = 0;
    auto step = [&](bool answer) {
        finder.update(now);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        uint8_t buffer[512];
        NetAddress from;
        for (int n; (n = server.receive(from, buffer)) >= 0;)
            if (const auto nonce = decodeGameQuery(std::span(buffer, (size_t)n)); nonce && answer)
                server.send(from, encodeGameAnnouncement(*nonce, game));
        now += 0.1;
    };
    auto found = [&] {
        int n = 0;
        for (const GameFinder::Game& g : finder.games()) n += g.id == game.id && g.address.port == port;
        return n;
    };
    for (int i = 0; i < 40; ++i) step(true);
    require(found() == 1, "the game is found once");
    for (int i = 0; i < 70; ++i) step(false);
    require(found() == 0, "a game that is gone is forgotten");
    std::puts("Discovery OK");
}
