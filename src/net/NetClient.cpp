#include "net/NetClient.h"

#include <algorithm>
#include <format>
#include <random>

#include "core/Text.h"
#include "logic/FinishedGame.h"
#include "net/Content.h"

namespace {
constexpr double kConnectRetry = 0.5;   // s between connect attempts
constexpr double kConnectTimeout = 6.0; // s until giving up
constexpr double kRelayTimeout = 20.0;  // s, instead of it over a relay (net/Socket.h): it has to find its way first
constexpr double kServerTimeout = 6.0;  // s without a packet -> connection lost
constexpr double kOwnServerTimeout = 60.0; // s, both of them, if the server runs in this program
constexpr double kKeepAlive = 0.25;     // s between inputs of sendInput sparse when nothing changes (ping, timeout)
constexpr double kContentRetry = 0.4;   // s until a requested content chunk is requested again
constexpr int    kContentWindow = 32;   // at most this many chunks in flight at once (38 KB: fits into the
                                        // receive buffer; the pace thus follows the round-trip time of the connection)

uint32_t timeMs(double now) { return (uint32_t)(uint64_t)(now * 1000.0); }
} // namespace

bool NetClient::connect(std::string_view address, std::string_view playerName, std::string_view playerKey, std::string_view race,
                        Faction faction, double now) {
    disconnect();
    error_.clear();
    addressText_ = std::string(address);

    std::string error;
    if (!resolveAddress(address, kDefaultPort, server_, error)) {
        fail(error);
        return false;
    }
    if (!socket_.open(0, error)) {
        fail(error);
        return false;
    }

    if (server_.isRelay()) socket_.useRelay(RelayRole::Client);

    std::random_device rd;
    connectMsg_.nonce = rd();
    connectMsg_.name = sanitizeName(playerName);
    connectMsg_.playerKey = std::string(playerKey);
    connectMsg_.race = std::string(race);
    connectMsg_.faction = faction;
    if (const FinishedGame* game = finishedGame()) {
        connectMsg_.gameVersion = game->version;
        connectMsg_.content = game->content;
    }
    status_ = Status::Connecting;
    connectStarted_ = now;
    lastConnectSent_ = now;
    lastReceived_ = now;
    hasPing_ = false;
    loading_ = false;
    content_ = std::make_shared<std::vector<uint8_t>>();
    send(connectMsg_);
    return true;
}

void NetClient::requestSpawn(float x, float z, float yaw, float y) {
    connectMsg_.wantsSpawn = true;
    connectMsg_.spawnY = y;
    connectMsg_.spawnX = x;
    connectMsg_.spawnZ = z;
    connectMsg_.spawnYaw = yaw;
}

void NetClient::disconnect() {
    if (status_ == Status::Connecting || status_ == Status::Connected) {
        for (int i = 0; i < 2; ++i) send(ClientDisconnectMsg{}); // unreliable, hence twice
    }
    socket_.close();
    if (status_ != Status::Failed) status_ = Status::Idle;
}

void NetClient::fail(std::string reason) {
    socket_.close();
    status_ = Status::Failed;
    error_ = std::move(reason);
}

void NetClient::send(const ClientMessage& message) const { socket_.send(server_, encode(message)); }

void NetClient::update(double now, std::vector<ServerMessage>& messages) {
    if (status_ != Status::Connecting && status_ != Status::Connected) return;

    uint8_t buffer[2048];
    NetAddress from;
    for (int n; (n = socket_.receive(from, buffer)) >= 0;) {
        if (!(from == server_)) continue; // ignore foreign senders
        auto message = decodeServerMessage(std::span(buffer, (size_t)n));
        if (!message) continue;
        lastReceived_ = now;

        if (auto* welcome = std::get_if<WelcomeMsg>(&*message)) {
            if (status_ != Status::Connecting || loading_) continue; // repetition
            playerId_ = welcome->playerId;
            if (welcome->contentSize > kMaxContentBytes) {
                fail(trKey("The content of the server is too large."));
                return;
            }
            if (welcome->contentSize > 0) { // first load the content (map, templates), then continue
                loading_ = true;
                pendingWelcome_ = std::move(*welcome);
                content_ = std::make_shared<std::vector<uint8_t>>(pendingWelcome_.contentSize, uint8_t{0});
                const size_t chunks = (content_->size() + kContentChunk - 1) / kContentChunk;
                chunkHave_.assign(chunks, 0);
                chunkAskedAt_.assign(chunks, -1.0e9);
                chunksReceived_ = firstMissing_ = 0;
                contentStarted_ = now;
                continue;
            }
            content_ = std::make_shared<std::vector<uint8_t>>();
            status_ = Status::Connected;
        } else if (auto* part = std::get_if<ContentMsg>(&*message)) {
            const size_t offset = (size_t)part->index * kContentChunk;
            if (!loading_ || part->index >= chunkHave_.size() || chunkHave_[part->index]) continue;
            // every chunk is full except the last one
            if (part->bytes.size() != std::min<size_t>(kContentChunk, content_->size() - offset)) continue;
            std::copy(part->bytes.begin(), part->bytes.end(), content_->begin() + (ptrdiff_t)offset);
            chunkHave_[part->index] = 1;
            ++chunksReceived_;
            continue;
        } else if (auto* reject = std::get_if<RejectMsg>(&*message)) {
            fail(reject->reason); // packed text of the server (core/Text.h)
            return;
        } else if (auto* bye = std::get_if<ServerDisconnectMsg>(&*message)) {
            fail(bye->reason);
            return;
        } else if (auto* snapshot = std::get_if<SnapshotMsg>(&*message)) {
            if (status_ != Status::Connected) continue;
            float rtt = (float)(timeMs(now) - snapshot->echoClientTimeMs);
            if (snapshot->echoClientTimeMs != 0 && rtt < 5000) {
                pingMs_ = hasPing_ ? pingMs_ + (rtt - pingMs_) * 0.1f : rtt;
                hasPing_ = true;
            }
        } else if (status_ != Status::Connected) {
            continue; // player list or similar before the welcome
        }
        messages.push_back(std::move(*message));
    }

    if (loading_) {
        if (chunksReceived_ == chunkHave_.size()) {
            if (contentHash(*content_) != pendingWelcome_.contentHash) {
                fail(trKey("The content of the server arrived damaged."));
                return;
            }
            loading_ = false;
            contentSeconds_ = now - contentStarted_;
            status_ = Status::Connected;
            messages.push_back(std::move(pendingWelcome_));
        } else if (now - lastReceived_ > (ownServer_ ? kOwnServerTimeout : kServerTimeout)) {
            fail(trKey("Lost the connection to the server (while loading the map)."));
        } else {
            requestContent(now);
        }
    } else if (status_ == Status::Connecting) {
        if (server_.isRelay() && now - connectStarted_ > kRelayTimeout) {
            fail(trKey("Your friend does not answer. Is their game still open?"));
        } else if (!server_.isRelay() && now - connectStarted_ > (ownServer_ ? kOwnServerTimeout : kConnectTimeout)) {
            fail(packText("No answer from {}. Is the game or its server running there, and is the UDP port open?",
                             server_.toString()));
        } else if (now - lastConnectSent_ > kConnectRetry) {
            lastConnectSent_ = now;
            send(connectMsg_);
        }
    } else if (now - lastReceived_ > (ownServer_ ? kOwnServerTimeout : kServerTimeout)) {
        fail(trKey("Lost the connection to the server."));
    }
}

void NetClient::requestContent(double now) {
    while (firstMissing_ < chunkHave_.size() && chunkHave_[firstMissing_]) ++firstMissing_;
    // What is currently in flight (requested, not yet here, not yet overdue) counts towards the window
    int flying = 0;
    for (size_t i = firstMissing_; i < chunkHave_.size(); ++i)
        if (!chunkHave_[i] && now - chunkAskedAt_[i] < kContentRetry) ++flying;
    for (size_t i = firstMissing_; i < chunkHave_.size() && flying < kContentWindow;) {
        if (chunkHave_[i] || now - chunkAskedAt_[i] < kContentRetry) {
            ++i;
            continue;
        }
        // Run of missing chunks in one request
        ContentRequestMsg request{.first = (uint32_t)i, .count = 0};
        while (i < chunkHave_.size() && request.count < kContentChunksPerRequest && flying < kContentWindow &&
               !chunkHave_[i] && now - chunkAskedAt_[i] >= kContentRetry) {
            chunkAskedAt_[i++] = now;
            ++request.count;
            ++flying;
        }
        send(request);
    }
}

void NetClient::sendInput(const std::deque<PlayerCommand>& pending, const std::deque<PlayerAction>& actions,
                          double now, bool sparse) {
    if (status_ != Status::Connected || pending.empty()) return;
    InputMsg msg{.clientTimeMs = timeMs(now)};
    if (sparse) {
        const PlayerCommand& newest = pending.back();
        if (newest.buttons != sentButtons_ || newest.actions != sentActions_) {
            sentButtons_ = newest.buttons;
            sentActions_ = newest.actions;
            changeRepeats_ = 3;
        }
        if (changeRepeats_ == 0 && actions.empty() && now - inputSentAt_ < kKeepAlive) return;
        if (changeRepeats_ > 0) --changeRepeats_;
        inputSentAt_ = now;
        // The oldest unacknowledged command, every one where the keys changed, the newest (the server takes them in
        // order and skips the sequence numbers between them)
        for (size_t i = 0; i < pending.size(); ++i)
            if (i == 0 || i + 1 == pending.size() || pending[i].buttons != pending[i - 1].buttons ||
                pending[i].actions != pending[i - 1].actions)
                msg.commands.push_back(pending[i]);
        if (msg.commands.size() > (size_t)kMaxCommandsPerPacket)
            msg.commands.erase(msg.commands.begin(), msg.commands.end() - kMaxCommandsPerPacket);
    } else {
        size_t first = pending.size() > (size_t)kMaxCommandsPerPacket ? pending.size() - kMaxCommandsPerPacket : 0;
        msg.commands.assign(pending.begin() + (ptrdiff_t)first, pending.end());
    }
    msg.actions.assign(actions.begin(), actions.begin() + (ptrdiff_t)std::min<size_t>(actions.size(), kMaxPlayerActions));
    send(msg);
}
