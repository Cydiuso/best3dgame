// Values of templates that change while a match runs (Server::changeTemplates, docs/testing/projects.md): a server like
// the one of a hosted game and players without a window on a line that loses packets, with tools/testprojects/live
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <limits>
#include <thread>

#include "core/Log.h"
#include "core/System.h"
#include "logic/Project.h"
#include "net/Content.h"
#include "net/NetClient.h"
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
template <class Done> bool runUntil(std::initializer_list<Player*> players, double seconds, Done done) {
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

bool taken(const std::string& answer) { return answer.find("\"ok\":true") != std::string::npos; }
} // namespace

int main() {
    NetSystem net;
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
    std::puts("Values of templates in the running match: OK");
    return 0;
}
