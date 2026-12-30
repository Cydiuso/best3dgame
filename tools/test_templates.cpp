// Values of templates that change while a match runs (Server::changeTemplates, docs/testing/projects.md): a server like
// the one of a hosted game and players without a window on a line that loses packets, with tools/testprojects/live. In the
// same way the grounds of pixels the rules keep and show again, with tools/testprojects/ground
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <limits>
#include <atomic>
#include <thread>

#include "core/Log.h"
#include "core/System.h"
#include "logic/Project.h"
#include "net/GroundSync.h"
#include "net/Content.h"
#include "net/NetClient.h"
#include "scene/Scene.h"
#include "server/HostedServer.h"

namespace {
namespace fs = std::filesystem;

double nowSeconds() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

void require(bool ok, const std::string& what) {
    if (ok) return;
    std::fprintf(stderr, "FAILED: %s\n", what.c_str());
    std::exit(1);
}

// What a client keeps of the templates: those of the content and every change since (as Game::onTemplates)
struct Player {
    NetClient                  net;
    std::vector<AssetTemplate> templates;
    PlayerCommand              command;
    uint32_t                   revision = 0;
    int                        messages = 0;     // with changes that came
    bool                       confirms = true;  // false: as if its answers were lost

    void join(uint16_t port, char key) {
        net.setOwnServer(true);
        require(net.connect(std::format("127.0.0.1:{}", port), std::string("Player ") + key, std::string(32, key), "", kNoFactionWish,
                            nowSeconds()), "address of the server");
    }

    void update() {
        std::vector<ServerMessage> messagesNow;
        net.update(nowSeconds(), messagesNow);
        require(net.status() != NetClient::Status::Failed, "connection: " + net.error());
        if (net.status() != NetClient::Status::Connected) return;
        if (templates.empty()) {
            ContentPack pack;
            std::string error;
            require(unpackContent(net.content(), pack) && Project::parseTemplates(pack.templates, templates, error), "content " + error);
        }
        ++command.sequence; // (it stands still: the newest command is enough)
        net.sendInput({command}, {}, nowSeconds());
        for (const ServerMessage& message : messagesNow) {
            const auto* msg = std::get_if<TemplatesMsg>(&message);
            if (!msg) continue;
            ++messages;
            for (const TemplatesMsg::Value& value : msg->values) {
                require(value.index < templates.size(), "index of a changed template");
                const TemplateChange change{templates[value.index].name, value.property, value.value, value.text};
                applyTemplateChanges(templates, {&change, 1});
            }
            revision = std::max(revision, msg->revision);
            if (confirms) net.sendTemplatesKnown(revision);
        }
    }

    const TemplateProperty& value(std::string_view name, std::string_view property) const {
        for (const AssetTemplate& t : templates)
            if (t.name == name)
                if (const TemplateProperty* p = t.find(property)) return *p;
        require(false, std::format("\"{}\" of \"{}\" in the content", property, name));
        std::abort();
    }
};

// Lets the players run until `done`, at most `seconds`
template <class Player, class Done> bool runUntil(std::initializer_list<Player*> players, double seconds, Done done) {
    const double end = nowSeconds() + seconds;
    while (!done()) {
        if (nowSeconds() > end) return false;
        for (Player* p : players) p->update();
        std::this_thread::sleep_for(std::chrono::milliseconds(16));
    }
    return true;
}

// The server API over its port, as tools do it: the answer to a command
std::string ask(uint16_t port, const std::string& command) {
    UdpSocket socket;
    std::string error;
    NetAddress server;
    require(socket.open(0, error) && resolveAddress("127.0.0.1", port, server, error), "socket: " + error);
    const std::string text = "B3DAI 1 " + command;
    std::vector<uint8_t> buffer(65536);
    // Packets get lost: ask again. By the clock - on such a line waitReadable returns after 1 ms
    const double end = nowSeconds() + 10;
    for (double again = 0; nowSeconds() < end;) {
        if (nowSeconds() >= again) {
            socket.send(server, {(const uint8_t*)text.data(), text.size()});
            again = nowSeconds() + 0.25;
        }
        socket.waitReadable(50);
        NetAddress from;
        if (const int size = socket.receive(from, buffer); size > 0) return std::string((const char*)buffer.data(), (size_t)size);
    }
    require(false, "no answer to: " + command);
    return {};
}

// What a client keeps of a ground of pixels (as Game::onGround)
struct GroundPlayer {
    NetClient     net;
    PixelGround   ground;
    PlayerCommand command;
    GroundPieceReceiver     pieces;
    std::optional<uint16_t> state;
    int                     updates = 0;

    void join(uint16_t port, char key) {
        net.setOwnServer(true);
        require(net.connect(std::format("127.0.0.1:{}", port), std::string("Player ") + key, std::string(32, key), "", kNoFactionWish,
                            nowSeconds()), "address of the server");
    }

    void update() {
        std::vector<ServerMessage> messages;
        net.update(nowSeconds(), messages);
        require(net.status() != NetClient::Status::Failed, "connection: " + net.error());
        if (net.status() != NetClient::Status::Connected) return;
        if (ground.empty()) {
            ContentPack pack;
            std::string error;
            require(unpackContent(net.content(), pack), "content");
            const std::optional<Scene> scene = Scene::parse(pack.scene, pack.heights, error);
            require(scene && !scene->ground.empty(), "the ground of the map " + error);
            ground = scene->ground;
        }
        ++command.sequence;
        net.sendInput({command}, {}, nowSeconds());
        for (const ServerMessage& message : messages) {
            if (const auto* msg = std::get_if<GroundMsg>(&message)) {
                if (state != msg->state) state = msg->state, pieces.clear();
                if (pieces.ready(*msg, ground, nowSeconds())) use(*msg);
            } else if (const auto* loose = std::get_if<GroundPiecesMsg>(&message); loose && loose->ground == state) pieces.take(*loose, ground, nowSeconds());
        }
        for (const GroundMsg& m : pieces.released(nowSeconds())) use(m);
        if (const GroundRequestMsg want = pieces.missing(nowSeconds()); !want.parts.empty()) net.requestGround(want);
        ++updates;
    }

    void use(const GroundMsg& msg) {
        if (msg.first == 0 && !msg.revisions.empty()) ground.setPrints(msg.prints);
        for (const GroundMsg::Chunk& c : msg.chunks) {
            if ((int32_t)(c.revision - ground.revision(c.index)) < 0) continue;
            ground.setChunk(c.index, c.rows, c.cracks, c.revision);
            pieces.placed(ground, c.index, msg.pieces);
        }
        GroundRequestMsg want;
        for (size_t i = 0; i < msg.revisions.size(); ++i)
            if (ground.revision(msg.first + (int)i) != msg.revisions[i]) want.chunks.push_back((uint16_t)(msg.first + i));
        if (!want.chunks.empty()) net.requestGround(want);
    }

    // All rock there is, in the ground and in loose pieces (pixels)
    int64_t rock() const {
        int64_t n = 0;
        for (int r = 0; r < ground.height(); ++r)
            for (int c = 0; c < ground.width(); ++c) n += ground.solid(c, r);
        for (const GroundPiece& p : ground.pieces()) n += p.pixels;
        return n;
    }

    // The same pixels and pictures as in the one before
    bool shows(const PixelGround& other) const {
        if (ground.empty() || ground.prints() != other.prints()) return false;
        for (int c = 0; c < ground.chunkCount(); ++c)
            if (!std::ranges::equal(ground.chunkBits(c), other.chunkBits(c))) return false;
        return true;
    }
};

bool taken(const std::string& answer) { return answer.find("\"ok\":true") != std::string::npos; }

// The number the API says of a variable of the rules
double variable(uint16_t port, const std::string& name) {
    const std::string answer = ask(port, "variable " + name), key = "\"value\":";
    const size_t at = answer.find(key);
    require(at != std::string::npos, "variable " + name);
    return std::strtod(answer.c_str() + at + key.size(), nullptr);
}

// Something the rules of tools/testprojects/ground do (runes/Rules.luau), and what comes out of it
double rulesDo(uint16_t port, int thing, double a, double b = 0, double c = 0) {
    static int count = 0;
    const int  order = ++count * 10 + thing; // (a number of its own: asked twice after a lost answer, it is done once)
    for (const auto& [name, value] : {std::pair("A", a), std::pair("B", b), std::pair("C", c), std::pair("Do", (double)order)})
        require(taken(ask(port, std::format("variable {} {}", name, value))), "a variable of the rules");
    for (int i = 0; i < 200 && variable(port, "Done") != order; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(20));
    require(variable(port, "Done") == order, "the rules did it");
    return variable(port, "Result");
}

// A ground a player has built: kept, shown to everybody, also in the next world of the project, and a step undone
void keptGrounds(const fs::path& folder) {
    enum { Stamp = 1, Fill, Dig, Keep, Show, Forget, Has, Remove };
    const std::string project = projectFromArgument(pathToUtf8(fs::path(__FILE__).parent_path() / "testprojects" / "ground"));
    require(project == "Grounds", "project of the test");
    WorldSettings settings;
    settings.mode = 1;
    std::string error;
    auto start = [&](HostedServer& server, const char* world) {
        ServerConfig config;
        config.consoleHelp = false;
        bool runs = false;
        for (config.port = kDefaultPort + kGamePorts - 1; !runs && config.port >= kDefaultPort; --config.port)
            runs = server.start(folder / world, 1, settings, config, error, project);
        require(runs, "server: " + error);
        return server.port();
    };
    PixelGround map, built, cleared;
    {
        HostedServer server;
        const uint16_t port = start(server, "first");
        setNetTrouble({.delayMs = 10, .jitterMs = 5, .loss = 0.1f});
        GroundPlayer player;
        player.join(port, 'a');
        auto wait = [&](const char* what, auto&& done) { require(runUntil({&player}, 20, done), what); };
        wait("the player joins", [&] { return !player.ground.empty(); });
        map = player.ground;
        require(rulesDo(port, Has, 5) == 0 && rulesDo(port, Show, 5) == 0 && rulesDo(port, Show, 0) == 0, "nothing is kept yet");
        for (double wrong : {-16.0, 65.0, 1.5}) require(rulesDo(port, Keep, wrong) == 0 && rulesDo(port, Has, wrong) == 0, "no such place");
        require(rulesDo(port, Fill, 9, 5, 1) > 0 && rulesDo(port, Stamp, 4, 1.5, 1) > 0, "building");
        wait("a picture and a hill reach the player", [&] { return player.ground.prints().size() == 1 && player.ground.solidAt(9, 5); });
        // (a lost chunk is asked for when the revisions come, every 2 s: then all of it is there)
        runUntil({&player}, 5, [] { return false; });
        cleared = player.ground;
        require(rulesDo(port, Keep, 0) == 1 && rulesDo(port, Has, 0) == 1, "a step to go back to");
        require(rulesDo(port, Stamp, 5, 1.5, 2) > 0 && rulesDo(port, Dig, 4, 3, 0.5) > 0, "one more over it, and a hole");
        wait("both reach the player", [&] { return player.ground.prints().size() == 2 && !player.ground.solidAt(4, 3); });
        runUntil({&player}, 5, [] { return false; });
        built = player.ground;
        require(rulesDo(port, Keep, 5) == 1 && rulesDo(port, Has, 5) == 1, "kept");
        require(rulesDo(port, Remove, 0.5, 7) == 0 && rulesDo(port, Remove, 6.9, 5.4) == 1 && variable(port, "Frame") == 2, "the upper picture taken out");
        wait("it is gone for the player", [&] { return player.ground.prints().size() == 1 && !player.ground.solidAt(6.9f, 5.4f); });
        require(rulesDo(port, Show, 0) == 1, "undone");
        wait("the ground before it", [&] { return player.shows(cleared); });
        require(rulesDo(port, Show, 5) == 1, "shown");
        wait("the ground with everything", [&] { return player.shows(built); });
        require(taken(ask(port, "kept_ground keep 6")) && ask(port, "kept_ground has 6").find("\"kept\":true") != std::string::npos &&
                    taken(ask(port, "kept_ground forget 6")) && !taken(ask(port, "kept_ground show 6")) &&
                    !taken(ask(port, "kept_ground keep 65")), "the same by the API");
        require(taken(ask(port, "kept_ground keep -15")) && taken(ask(port, "kept_ground show -15")) &&
                    !taken(ask(port, "kept_ground show -14")) && !taken(ask(port, "kept_ground keep -16")),
                "several steps are remembered in memory");
        setNetTrouble({}); // (asked twice it would take out both)
        require(ask(port, "remove_picture 4 5").find("\"frame\":2") != std::string::npos, "the upper picture by the API");
        require(ask(port, "remove_picture 4 5").find("\"frame\":1") != std::string::npos, "then the lower one");
        player.net.disconnect();
        server.stop();
    }
    setNetTrouble({.delayMs = 10, .jitterMs = 5, .loss = 0.1f});
    HostedServer server; // another world of the project
    const uint16_t port = start(server, "second");
    GroundPlayer player;
    player.join(port, 'b');
    require(runUntil({&player}, 20, [&] { return !player.ground.empty(); }) && player.shows(map), "a new world begins as the map");
    require(rulesDo(port, Has, 5) == 1 && rulesDo(port, Has, 6) == 0 && rulesDo(port, Has, 0) == 0, "only what was kept in a file");
    require(rulesDo(port, Show, 5) == 1, "shown in another world");
    require(runUntil({&player}, 20, [&] { return player.shows(built); }), "and there for the player");
    require(rulesDo(port, Remove, 6.9, 5.4) == 1, "its pictures can still be taken out");
    require(runUntil({&player}, 20, [&] { return !player.ground.solidAt(6.9f, 5.4f) && !player.ground.solidAt(4, 3); }), "with the hole of before");
    rulesDo(port, Forget, 5);
    require(rulesDo(port, Has, 5) == 0 && rulesDo(port, Show, 5) == 0, "forgotten");
    setNetTrouble({});
    player.net.disconnect();
    server.stop();
}
// Rock comes loose, falls and is ground again, on a line that loses packets: whoever watches never sees a hole without the
// piece nor both, one that joins meanwhile sees the same, and in the end all have the same ground
void fallingGround(const fs::path& folder) {
    enum { Fill = 2, Loosen = 9 };
    const std::string project = projectFromArgument(pathToUtf8(fs::path(__FILE__).parent_path() / "testprojects" / "ground"));
    WorldSettings settings;
    settings.mode = 1;
    std::string error;
    HostedServer server;
    ServerConfig config;
    config.consoleHelp = false;
    bool runs = false;
    for (config.port = kDefaultPort + kGamePorts - 1; !runs && config.port >= kDefaultPort; --config.port)
        runs = server.start(folder / "falling", 1, settings, config, error, project);
    require(runs, "server: " + error);
    const uint16_t port = server.port();
    setNetTrouble({.delayMs = 20, .jitterMs = 15, .loss = 0.15f});
    GroundPlayer first, late;
    first.join(port, 'c');
    require(runUntil({&first}, 20, [&] { return !first.ground.empty() && first.state; }), "the player joins");
    const PixelGround& g = first.ground;
    const float x = (g.left + g.right()) / 2, high = g.top() - 2.2f;
    require(rulesDo(port, Fill, x, high, 1.5) > 0, "an island in the air");
    require(runUntil({&first}, 20, [&] { return g.solidAt(x, high) && g.solidAt(x - 1.2f, high) && g.solidAt(x + 1.2f, high); }), "it reaches the player");
    runUntil({&first}, 3, [] { return false; });
    const int64_t rock = first.rock();
    bool sawPiece = false;
    auto whole = [&](GroundPlayer& p, const char* who) {
        require(p.rock() == rock, std::format("{}: all rock is seen, once ({} instead of {} pixels)", who, p.rock(), rock));
        sawPiece |= !p.ground.pieces().empty();
    };
    std::atomic<bool> asked{false};
    std::thread rules([&] { require(rulesDo(port, Loosen, 0.2, 0.5, 1.5) == 1, "one piece comes loose"); asked = true; });
    float highest = g.top(), lowest = highest;
    bool joined = false, lateSaw = false;
    const bool landed = runUntil({&first, &late}, 30, [&] {
        whole(first, "the first player");
        if (!g.pieces().empty()) {
            const float y = g.pieceBox(g.pieces()[0]).y;
            require(y <= lowest + 0.001f, "it only falls");
            lowest = y;
            if (!joined) late.join(port, 'd'), joined = true;
        }
        lateSaw |= !late.ground.pieces().empty();
        return asked && sawPiece && g.pieces().empty();
    });
    rules.join();
    require(landed && lowest < highest - 2.5f && g.layers().size() == 1, "it lands and keeps its look");
    require(lateSaw, "who joins later sees it fall");
    require(runUntil({&first, &late}, 20, [&] { return !late.ground.empty() && late.pieces.complete() && first.shows(late.ground) && late.ground.layers().size() == 1; }), "both have the same ground");
    require(late.rock() == rock, "of the same rock");
    require(ask(port, "loosen_ground 0 0.5").find("\"pieces\":") != std::string::npos && taken(ask(port, "reset_ground")), "by the API");
    require(runUntil({&first, &late}, 20, [&] { return g.pieces().empty() && g.layers().empty() && first.shows(late.ground); }), "a ground restored has none");
    setNetTrouble({});
    first.net.disconnect(), late.net.disconnect();
    server.stop();
}

// The match is left while a piece falls and continued later: it hangs where it was, falls on and becomes ground
void leftInMidFall(const fs::path& folder) {
    enum { Fill = 2, Loosen = 9 };
    const std::string project = projectFromArgument(pathToUtf8(fs::path(__FILE__).parent_path() / "testprojects" / "ground"));
    WorldSettings settings;
    settings.mode = 1;
    std::string error, before;
    int64_t rock = 0;
    for (const bool again : {false, true}) {
        HostedServer server;
        ServerConfig config;
        config.consoleHelp = false;
        bool runs = false;
        for (config.port = kDefaultPort + kGamePorts - 1; !runs && config.port >= kDefaultPort; --config.port)
            runs = server.start(folder / "left", 1, settings, config, error, project);
        require(runs, "server: " + error);
        const uint16_t port = server.port();
        GroundPlayer player;
        const PixelGround& g = player.ground;
        if (!again) {
            player.join(port, 'e');
            require(runUntil({&player}, 20, [&] { return !g.empty() && player.state; }), "the player joins");
            const float x = (g.left + g.right()) / 2, high = g.top() - 2.2f;
            require(rulesDo(port, Fill, x, high, 1.5) > 0 && rulesDo(port, Loosen, 0.2, 0.5, 0) == 1, "a piece that hangs in the air");
            require(taken(ask(port, "move_ground_piece 1 0 -0.7")), "it has come down a little");
            require(runUntil({&player}, 20, [&] { return g.pieces().size() == 1 && g.pieces()[0].down > 0 && player.pieces.complete(); }), "it is seen");
            runUntil({&player}, 3, [] { return false; });
            rock = player.rock();
            before = ask(port, "ground_pieces");
        } else {
            require(ask(port, "ground_pieces") == before, "it is where it was: " + ask(port, "ground_pieces") + " instead of " + before);
            player.join(port, 'e');
            require(runUntil({&player}, 20, [&] { return !g.empty() && g.pieces().size() == 1 && player.pieces.complete(); }), "who comes back sees it");
            runUntil({&player}, 3, [] { return false; });
            require(player.rock() == rock, "no rock is missing");
            require(taken(ask(port, "variable C 1.5")), "it falls on");
            require(runUntil({&player}, 30, [&] { return g.pieces().empty() && g.layers().size() == 1 && player.pieces.complete(); }), "it lands");
            runUntil({&player}, 3, [] { return false; });
            require(player.rock() == rock, "and is ground again, all of it");
        }
        player.net.disconnect();
        server.stop();
    }
}
} // namespace

int main() {
    NetSystem net;
    const fs::path data = fs::temp_directory_path() / std::format("b3d-test-data-{}", std::chrono::steady_clock::now().time_since_epoch().count());
#ifdef _WIN32
    _wputenv_s(L"LOCALAPPDATA", data.c_str());
#else
    setenv("XDG_DATA_HOME", data.string().c_str(), 1);
#endif
    keptGrounds(data / "worlds");
    fallingGround(data / "worlds");
    leftInMidFall(data / "worlds");
    const fs::path world = fs::temp_directory_path() / std::format("b3d-test-templates-{}", std::chrono::steady_clock::now().time_since_epoch().count());
    const std::string project = projectFromArgument(pathToUtf8(fs::path(__FILE__).parent_path() / "testprojects" / "live"));
    require(project == "Live", "project of the test");

    HostedServer server;
    WorldSettings settings;
    settings.mode = 1;
    ServerConfig config;
    config.consoleHelp = false;
    std::string error;
    bool runs = false;
    for (config.port = kDefaultPort + kGamePorts - 1; !runs && config.port >= kDefaultPort; --config.port) // (one that is free)
        runs = server.start(world, 1, settings, config, error, project);
    require(runs, "server: " + error);
    const uint16_t port = server.port();

    // A value set by the API is there for the players, on a line that is late and loses every fifth packet
    setNetTrouble({.delayMs = 20, .jitterMs = 10, .loss = 0.2f});
    Player first, late;
    first.join(port, 'a');
    require(runUntil({&first}, 20, [&] { return !first.templates.empty(); }), "the first player joins");
    require(first.value("Drill", "damage").value == 30 && first.messages == 0, "values of the start");
    require(taken(ask(port, "template Drill damage 77")), "a number by the API");
    require(ask(port, "template Drill damage").find("77") != std::string::npos, "the API says the new value");
    require(runUntil({&first}, 5, [&] { return first.value("Drill", "damage").value == 77; }), "the number reaches the player");

    // Values from another thread (the editor), several at once, one of them twice: the last one counts
    const TemplateChange several[] = {{"Drill", "label", 0, "digs"}, {"Drill", "next", 0, "Drill"}, {"Hammer", "damage", 5, ""},
                                      {"Drill", "picture", 0, "blue.png"}, {"Hammer", "damage", 6, ""}, {"Drill", "strong", 1, ""}};
    server.changeTemplates(several);
    require(runUntil({&first}, 5, [&] { return first.value("Drill", "strong").value == 1 && first.value("Drill", "label").text == "digs"; }),
            "several values reach the player");
    require(first.value("Drill", "next").text == "Drill" && first.value("Hammer", "damage").value == 6 &&
                first.value("Drill", "picture").text == "blue.png", "all of them came");

    const TemplateChange thereAndBack[] = {{"Hammer", "damage", 12, ""}, {"Hammer", "damage", 6, ""}, {"Drill", "label", 0, "deep"}};
    server.changeTemplates(thereAndBack);
    require(runUntil({&first}, 5, [&] { return first.value("Drill", "label").text == "deep"; }) && first.value("Hammer", "damage").value == 6,
            "a value set and set back in one go is as before");

    // Who joins later has the content of the start and gets everything that changed since
    late.join(port, 'b');
    require(runUntil({&first, &late}, 20, [&] { return late.revision == first.revision; }), "the late player has all changes");
    for (const char* property : {"damage", "label", "next", "picture", "strong"})
        require(late.value("Drill", property).value == first.value("Drill", property).value &&
                    late.value("Drill", property).text == first.value("Drill", property).text, std::string("the late player has ") + property);

    // What waits for the next start, or is nothing at all, is refused and changes nothing
    const uint32_t before = first.revision;
    for (const char* wrong : {"template Drill nothing 1", "template Nobody damage 1", "template Drill damage much", "template Drill damage nan",
                              "template Drill picture green.png", "template Wall box_width 3"})
        require(!taken(ask(port, wrong)), std::string("refused: ") + wrong);
    const TemplateChange broken{"Drill", "damage", std::numeric_limits<double>::infinity(), ""};
    server.changeTemplates({&broken, 1});
    require(taken(ask(port, "template Drill damage 77")), "the value that is there already");
    setNetTrouble({});
    runUntil({&first, &late}, 0.6, [] { return false; });
    require(first.revision == before && first.value("Drill", "damage").value == 77, "nothing changed");

    // Repeated until the player confirms, then nothing is sent any more
    first.confirms = false;
    first.messages = late.messages = 0;
    require(taken(ask(port, "template Hammer damage 9")), "one more value");
    runUntil({&first, &late}, 1.5, [] { return false; });
    require(first.messages >= 3 && late.messages <= 2, std::format("repeated for one ({}), not for the other ({})", first.messages, late.messages));
    first.confirms = true;
    runUntil({&first}, 0.6, [] { return false; });
    first.messages = 0;
    runUntil({&first}, 0.6, [] { return false; });
    require(first.messages == 0 && first.value("Hammer", "damage").value == 9, "silence after the answer");

    first.net.disconnect();
    late.net.disconnect();
    server.stop();
    std::error_code ec;
    fs::remove_all(world, ec);
    fs::remove_all(data, ec);
    std::puts("Values of templates and kept grounds in the running match: OK");
    return 0;
}
