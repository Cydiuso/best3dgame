// A plugin for playing with friends (platform/OnlinePlugin.h) whose service is a folder of this computer: every program
// started with the same folder is a friend of the others. For tests of the whole way - friends, invitation, joining,
// a match over the relay - with two games and without an account anywhere.
//
// Environment: B3D_TEST_FRIENDS = the folder, B3D_TEST_PLAYER = NUMBER NAME of this player (e.g. "2 Ben").
// Files there: player-N (port, name), lobby-N (the match of player N), member-L-N (player N is in lobby L),
// invite-N (the lobby player N was invited to; the invitation counts as taken at once if B3D_TEST_ACCEPT is set).

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "net/Socket.h"
#include "platform/OnlinePlugin.h"

namespace {
namespace fs = std::filesystem;

std::string environment(const char* name) {
#ifdef _WIN32
    char* text = nullptr;
    size_t size = 0;
    if (_dupenv_s(&text, &size, name) != 0 || !text) return {};
    std::string value = text;
    std::free(text);
    return value;
#else
    const char* text = std::getenv(name);
    return text ? text : "";
#endif
}

class TestPlugin final : public OnlinePlugin {
public:
    int start(const char*, char* problem, int problemSize) override {
        folder_ = environment("B3D_TEST_FRIENDS");
        const std::string player = environment("B3D_TEST_PLAYER");
        const size_t space = player.find(' ');
        std::from_chars(player.data(), player.data() + std::min(space, player.size()), me_);
        if (folder_.empty() || me_ == 0 || space == std::string::npos)
            return std::snprintf(problem, (size_t)problemSize, "B3D_TEST_FRIENDS or B3D_TEST_PLAYER is missing"), 0;
        std::error_code none;
        fs::create_directories(folder_, none);
        std::string error;
        port_ = 0;
        for (uint16_t port = 42000; port < 42100 && port_ == 0; ++port)
            if (socket_.open(port, error)) port_ = port;
        if (port_ == 0) return std::snprintf(problem, (size_t)problemSize, "no free port"), 0;
        write(file("player", me_), std::to_string(port_) + " " + player.substr(space + 1));
        return 1;
    }
    void stop() override {
        withdraw();
        leave();
        std::error_code none;
        fs::remove(file("player", me_), none);
        socket_.close();
    }
    void update() override {
        const fs::path invitation = file("invite", me_);
        if (environment("B3D_TEST_ACCEPT").empty() || !fs::exists(invitation)) return;
        requested_ = std::strtoull(read(invitation).c_str(), nullptr, 10);
        std::error_code none;
        fs::remove(invitation, none);
    }

    void offer(const OnlineMatch& match) override {
        if (offering_ && std::memcmp(&match, &match_, sizeof match) == 0) return;
        match_ = match;
        offering_ = true;
        write(file("lobby", me_), std::string(reinterpret_cast<const char*>(&match), sizeof match));
    }
    void withdraw() override {
        std::error_code none;
        if (offering_) fs::remove(file("lobby", me_), none);
        offering_ = false;
    }
    int  offered() override { return offering_ && match_.open; }
    void invite(uint64_t friendId) override { write(file("invite", friendId), std::to_string(me_)); }

    int friends(OnlineFriend* out, int most) override {
        int count = 0;
        for (uint64_t id = 1; id < 10 && count < most; ++id) {
            const std::string player = id == me_ ? std::string() : read(file("player", id));
            if (player.empty()) continue;
            out[count] = {.id = id, .playing = 1};
            std::snprintf(out[count++].name, sizeof out->name, "%s", player.substr(player.find(' ') + 1).c_str());
        }
        return count;
    }
    int games(OnlineGame* out, int most) override {
        int count = 0;
        for (uint64_t id = 1; id < 10 && count < most; ++id)
            if (OnlineGame game{.lobby = id}; id != me_ && lobby(id, game.match)) out[count++] = game;
        return count;
    }

    void join(uint64_t id) override {
        host_ = id;
        state_ = lobby(id, joined_) && joined_.open ? OnlineJoin::Joined : OnlineJoin::Failed;
        if (state_ == OnlineJoin::Joined) write(member(id, me_), "1");
    }
    OnlineJoin joining(uint64_t* host, OnlineMatch* match) override {
        *host = host_, *match = joined_;
        return state_;
    }
    void leave() override {
        std::error_code none;
        if (state_ == OnlineJoin::Joined) fs::remove(member(host_, me_), none);
        state_ = OnlineJoin::None;
    }
    uint64_t requested() override { return std::exchange(requested_, 0); }

    // A packet: channel, sender, then the data. The ports of the others are in their files
    void send(uint64_t peer, int channel, const uint8_t* data, int size) override {
        std::lock_guard lock(mutex_);
        if (peer >= ports_.size()) return;
        uint16_t& port = ports_[peer];
        if (port == 0) port = (uint16_t)std::atoi(read(file("player", peer)).c_str());
        if (port == 0) return;
        std::vector<uint8_t> packet{(uint8_t)channel, (uint8_t)me_};
        packet.insert(packet.end(), data, data + size);
        const uint8_t here[4] = {127, 0, 0, 1};
        socket_.send(NetAddress::fromIPv4(here, port), packet);
    }
    int receive(int channel, uint64_t* peer, uint8_t* buffer, int size) override {
        std::lock_guard lock(mutex_);
        uint8_t packet[2048];
        NetAddress from;
        for (int n; (n = socket_.receive(from, packet)) >= 0;)
            if (n >= 2 && packet[0] < 2) waiting_[packet[0]].emplace_back(packet + 1, packet + n);
        std::vector<std::vector<uint8_t>>& queue = waiting_[channel];
        while (!queue.empty()) {
            const std::vector<uint8_t> next = std::move(queue.front());
            queue.erase(queue.begin());
            *peer = next[0];
            if ((int)next.size() - 1 > size) continue;
            // (like the real one: only who is in the match may be heard)
            if (channel == 0 ? !fs::exists(member(me_, *peer)) && !known_[*peer % known_.size()] : *peer != host_) continue;
            if (channel == 0) known_[*peer % known_.size()] = true; // (the goodbye comes after leaving)
            std::copy(next.begin() + 1, next.end(), buffer);
            return (int)next.size() - 1;
        }
        return -1;
    }

private:
    fs::path file(const char* kind, uint64_t id) const { return fs::path(folder_) / (std::string(kind) + "-" + std::to_string(id)); }
    fs::path member(uint64_t lobby, uint64_t id) const { return file("member", lobby).string() + "-" + std::to_string(id); }
    static void write(const fs::path& path, const std::string& text) { std::ofstream(path, std::ios::binary) << text; }
    static std::string read(const fs::path& path) {
        std::ifstream in(path, std::ios::binary);
        return {std::istreambuf_iterator<char>(in), {}};
    }
    bool lobby(uint64_t id, OnlineMatch& out) const {
        const std::string bytes = read(file("lobby", id));
        if (bytes.size() != sizeof out) return false;
        std::memcpy(&out, bytes.data(), sizeof out);
        return true;
    }

    NetSystem                         net_;
    std::string                       folder_;
    uint64_t                          me_ = 0, host_ = 0, requested_ = 0;
    uint16_t                          port_ = 0;
    OnlineMatch                       match_, joined_;
    bool                              offering_ = false;
    OnlineJoin                        state_ = OnlineJoin::None;
    std::mutex                        mutex_;
    UdpSocket                         socket_;
    std::array<uint16_t, 10>          ports_{};
    std::array<bool, 10>              known_{};
    std::vector<std::vector<uint8_t>> waiting_[2];
};
} // namespace

B3D_PLUGIN_EXPORT OnlinePlugin* b3dOnlinePlugin(int version) {
    static TestPlugin plugin;
    return version == kOnlinePluginVersion ? &plugin : nullptr;
}
