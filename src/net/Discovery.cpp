#include "net/Discovery.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <random>

#include "logic/FinishedGame.h"
#include "net/Protocol.h"

namespace {
constexpr std::string_view kQueryMagic = "B3DQ", kAnswerMagic = "B3DR";
constexpr size_t kNameBytes = 64, kVersionBytes = 31;
// magic, nonce, id, protocol, players, most players, hosted, infos, name and project with their length, version, content
constexpr size_t kLongestAnswer = 4 + 4 + 4 + 2 + 3 + GameAnnouncement::kInfos * 4 + 2 * (1 + kNameBytes) + 1 + kVersionBytes + 4;
constexpr size_t kQueryBytes = 256; // (room for what an answer may say one day)
static_assert(kLongestAnswer <= kQueryBytes);
constexpr double kAskEvery = 1.5, kForgetAfter = 5.0, kRetryOpen = 5.0; // s

void put32(std::vector<uint8_t>& out, uint32_t v) {
    for (int i = 0; i < 4; ++i) out.push_back((uint8_t)(v >> (8 * i)));
}
uint32_t get32(std::span<const uint8_t> in, size_t at) {
    return in[at] | (uint32_t)in[at + 1] << 8 | (uint32_t)in[at + 2] << 16 | (uint32_t)in[at + 3] << 24;
}
void putText(std::vector<uint8_t>& out, std::string_view text, size_t most = kNameBytes) {
    size_t n = std::min(text.size(), most);
    while (n > 0 && n < text.size() && ((unsigned char)text[n] & 0xC0) == 0x80) --n; // not inside a character
    out.push_back((uint8_t)n);
    out.insert(out.end(), text.begin(), text.begin() + (ptrdiff_t)n);
}
bool isMagic(std::span<const uint8_t> packet, std::string_view magic) {
    return packet.size() >= magic.size() && std::memcmp(packet.data(), magic.data(), magic.size()) == 0;
}

// (without I, L, O and U: they look like 1, 1, 0 and V)
constexpr std::string_view kCodeLetters = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";
constexpr int kCodeLength = 8; // 40 bits: 32 of the address, 5 of the port, 3 to notice a wrong letter
static_assert(kGamePorts <= 32);

uint64_t checkBits(uint64_t value) { // of the 37 bits before them
    value *= 0x9E3779B97F4A7C15ull;
    return value >> 61;
}
} // namespace

std::vector<uint8_t> encodeGameQuery(uint32_t nonce) {
    std::vector<uint8_t> out(kQueryMagic.begin(), kQueryMagic.end());
    put32(out, nonce);
    out.resize(kQueryBytes, 0);
    return out;
}

std::optional<uint32_t> decodeGameQuery(std::span<const uint8_t> packet) {
    if (packet.size() != kQueryBytes || !isMagic(packet, kQueryMagic)) return std::nullopt;
    return get32(packet, 4);
}

std::vector<uint8_t> encodeGameAnnouncement(uint32_t nonce, const GameAnnouncement& game) {
    std::vector<uint8_t> out(kAnswerMagic.begin(), kAnswerMagic.end());
    put32(out, nonce);
    put32(out, game.id);
    out.push_back((uint8_t)game.protocol);
    out.push_back((uint8_t)(game.protocol >> 8));
    out.push_back((uint8_t)std::clamp(game.players, 0, 255));
    out.push_back((uint8_t)std::clamp(game.maxPlayers, 0, 255));
    out.push_back(game.hosted ? 1 : 0);
    for (float info : game.info) {
        uint32_t bits;
        std::memcpy(&bits, &info, 4);
        put32(out, bits);
    }
    putText(out, game.name);
    putText(out, game.project);
    putText(out, game.version, kVersionBytes);
    put32(out, game.content);
    return out;
}

std::optional<GameAnnouncement> decodeGameAnnouncement(std::span<const uint8_t> packet, uint32_t nonce) {
    constexpr size_t kFixed = 4 + 4 + 4 + 2 + 3 + GameAnnouncement::kInfos * 4;
    if (packet.size() < kFixed || !isMagic(packet, kAnswerMagic) || get32(packet, 4) != nonce) return std::nullopt;
    GameAnnouncement game;
    game.id = get32(packet, 8);
    game.protocol = (uint16_t)(packet[12] | packet[13] << 8);
    game.players = packet[14];
    game.maxPlayers = packet[15];
    game.hosted = packet[16] != 0;
    size_t at = 17;
    for (float& info : game.info) {
        const uint32_t bits = get32(packet, at);
        std::memcpy(&info, &bits, 4);
        if (!std::isfinite(info)) info = 0;
        at += 4;
    }
    for (std::string* text : {&game.name, &game.project, &game.version}) {
        if (at >= packet.size()) return std::nullopt;
        const size_t n = packet[at++];
        if (n > kNameBytes || at + n > packet.size()) return std::nullopt;
        for (uint8_t c : packet.subspan(at, n)) // (no control characters: the texts go into the interface)
            if (c >= 0x20) text->push_back((char)c);
        at += n;
    }
    if (at + 4 > packet.size()) return std::nullopt;
    game.content = get32(packet, at);
    return game;
}

std::string whyNotJoin(const GameAnnouncement& game) {
    const FinishedGame* own = finishedGame();
    if (game.protocol == kProtocolVersion && sameContent(game.content, own ? own->content : 0)) return {};
    return otherVersion(game.version, own ? own->version : std::string());
}

void GameFinder::update(double now) {
    if (!socket_.isOpen()) {
        if (now - failedAt_ < kRetryOpen) return;
        std::string error;
        if (!socket_.openBroadcast(error)) { // (no network: nothing is found)
            failedAt_ = now;
            return;
        }
        nonce_ = std::random_device{}();
        askedAt_ = -100;
        games_.clear();
    }
    if (now - askedAt_ >= kAskEvery) {
        askedAt_ = now;
        const std::vector<uint8_t> query = encodeGameQuery(nonce_);
        constexpr uint8_t kEveryone[4] = {255, 255, 255, 255}, kThisComputer[4] = {127, 0, 0, 1};
        for (int i = 0; i < kGamePorts; ++i) {
            socket_.send(NetAddress::fromIPv4(kThisComputer, (uint16_t)(kDefaultPort + i)), query);
            socket_.send(NetAddress::fromIPv4(kEveryone, (uint16_t)(kDefaultPort + i)), query);
        }
    }
    uint8_t buffer[512];
    NetAddress from;
    for (int n; (n = socket_.receive(from, buffer)) >= 0;) {
        std::optional<GameAnnouncement> game = decodeGameAnnouncement(std::span(buffer, (size_t)n), nonce_);
        if (!game) continue;
        auto known = std::ranges::find(games_, game->id, &Game::id);
        if (known == games_.end()) {
            if (games_.size() >= 64) continue;
            games_.emplace_back();
            known = games_.end() - 1;
            known->address = from;
        }
        static_cast<GameAnnouncement&>(*known) = std::move(*game);
        known->heardAt = now;
    }
    std::erase_if(games_, [&](const Game& g) { return now - g.heardAt > kForgetAfter; });
}

void GameFinder::stop() {
    socket_.close();
    games_.clear();
}

std::string joinCode(const NetAddress& address) {
    if (!address.isIPv4() || !address.isLocalNetwork() || address.port < kDefaultPort || address.port >= kDefaultPort + kGamePorts) return {};
    uint64_t value = 0;
    for (int i = 12; i < 16; ++i) value = value << 8 | address.ip[(size_t)i];
    value = value << 5 | (uint64_t)(address.port - kDefaultPort);
    value = value << 3 | checkBits(value);
    std::string code;
    for (int i = kCodeLength - 1; i >= 0; --i) {
        code += kCodeLetters[(size_t)(value >> (5 * i) & 31)];
        if (i == kCodeLength / 2) code += '-';
    }
    return code;
}

std::optional<NetAddress> parseJoinCode(std::string_view text) {
    uint64_t value = 0;
    int letters = 0;
    for (char c : text) {
        if (c == ' ' || c == '-') continue;
        if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
        if (c == 'O') c = '0';
        if (c == 'I' || c == 'L') c = '1';
        const size_t digit = kCodeLetters.find(c);
        if (digit == std::string_view::npos || ++letters > kCodeLength) return std::nullopt;
        value = value << 5 | (uint64_t)digit;
    }
    if (letters != kCodeLength || (value & 7) != checkBits(value >> 3)) return std::nullopt;
    const int port = (int)(value >> 3 & 31);
    if (port >= kGamePorts) return std::nullopt;
    const uint32_t ip = (uint32_t)(value >> 8);
    const uint8_t bytes[4] = {(uint8_t)(ip >> 24), (uint8_t)(ip >> 16), (uint8_t)(ip >> 8), (uint8_t)ip};
    // (codes are for the own network; a host name of eight letters hardly ever names an address there)
    const NetAddress address = NetAddress::fromIPv4(bytes, (uint16_t)(kDefaultPort + port));
    return address.isLocalNetwork() ? std::optional(address) : std::nullopt;
}
