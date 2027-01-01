#include "net/Protocol.h"
#include "world/PixelGround.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <type_traits>

static_assert(std::endian::native == std::endian::little, "the protocol writes little endian directly");
// Largest messages: full player list with equipment, felled plants
// per player: id, color, traits (race, faction, NPC in one byte), name length + name, equipment
static_assert(5 + 4 + 2 + kMaxCommandsPerPacket * 17 + kMaxPlayerActions * (11 + kMaxFieldLetters) <= kMaxPacketSize);
static_assert(5 + 1 + 1 + kMaxPlayers * (4 + kMaxNameBytes + 2 * kEquipSlotCount) <= kMaxPacketSize);
// Snapshot: header, clock (time, moon phase) + per player id, state (8 floats, ground, stamina), blows, health,
// revivals, attacker, time until back
static_assert(5 + 12 + 6 + 1 + kMaxPlayers * (1 + 8 * 4 + 1 + 2 + 1 + 2 + 1 + 1 + 1) <= kMaxPacketSize);
static_assert(5 + 4 + 3 + kStructureBytesPerMsg + 20 <= kMaxPacketSize); // StructuresMsg: its limit and one more
static_assert(kMaxStructures * 20 / kStructureBytesPerMsg < 31);         // (the parts are a bit mask at the client)
static_assert(5 + 4 + 1 + 1 + kChatLinesPerMsg * (4 + 1 + 1 + kMaxNameBytes + 1 + kMaxChatBytes) <= kMaxPacketSize); // ChatMsg
static_assert(5 + 4 + 2 * 3 + 2 + kResourcesTakenPerMsg * 2 + 1 + kResourcesDamagedPerMsg * 3 <= kMaxPacketSize);
static_assert(5 + 4 + 1 + kMonstersPerMsg * (2 + 1 + 12 + 1 + 2 + 2 + 1) <= kMaxPacketSize);
static_assert(5 + 4 + 2 * 3 + 2 + kFelledPerMsg * 2 + 1 + kDamagedPerMsg * 3 + 1 + kFallsPerMsg * 5 +
                  1 + kPilesPerMsg * 9 <=
              kMaxPacketSize);

static_assert(5 + 4 + 2 + kContentChunk <= kMaxPacketSize); // ContentMsg
// GroundMsg: either revisions or chunks (the server never sends both in one), and the largest chunk (2 + 4 + 2 x (8 + 512) B)
// always fits into kGroundChunkBytes
static_assert(kGroundRevisionsPerMsg <= 255 && 5 + 4 * 2 + 4 + 2 + kGroundRevisionsPerMsg * 4 + 1 + kGroundStamps * 9 + 1 + 1 <= kMaxPacketSize);
static_assert(5 + 4 * 2 + 4 + 1 + 1 + 1 + kGroundChunkBytes <= kMaxPacketSize && 2 + 4 + 2 * (16 + 64 * 8) <= kGroundChunkBytes);
static_assert(2 + 4 + 2 + PixelGround::kSkinBytes <= (size_t)kGroundChunkBytes);
static_assert(5 + 2 + kGroundRequestChunks * 2 + kGroundRequestParts * 6 <= kMaxPacketSize); // GroundRequestMsg
static_assert(5 + 2 + 4 + 1 + 4 + 1 + kMaxGroundPieces * 12 + 1 + kGroundPieceBytes <= kMaxPacketSize); // GroundPiecesMsg
static_assert(5 + 1 + kMaxObjectsPerMsg * (7 * 4 + 2) <= kMaxPacketSize * 2);  // ObjectsMsg (64 objects: two packets' worth)
static_assert(5 + 1 + kMaxProjectiles * (2 + 6 * 4 + 1) + 2 + kMaxShotNotes * (2 + 2 + 6 * 4 + 2 + 3 * 4 + 1) <= kMaxPacketSize);        // ProjectilesMsg
static_assert(5 + 1 + kPropsPerMsg * (2 + 12 + 8 + 6 + 6) <= kMaxPacketSize); // PropsMsg

int ScreenMsg::List::entryBytes() const {
    int bytes = 1;
    for (float e : entries) {
        if (e != std::floor(e) || std::abs(e) > 32767.0f) return 4;
        if (e < 0.0f || e > 255.0f) bytes = 2;
    }
    return bytes;
}

int ScreenMsg::List::bytes() const {
    return headBytes(name) + (int)std::min<size_t>(entries.size(), kMaxScreenListEntries) * entryBytes();
}
static_assert(5 + 1 + kSignalsPerMsg * (2 + 1 + kMaxSignalNameBytes + 4 + 1 + 12) <= kMaxPacketSize); // SignalMsg

static_assert(5 + 4 + 2 + kMaxTemplatesBytes <= kMaxPacketSize); // TemplatesMsg

namespace {

// The rows of a chunk that are not 0, and of those the ones like the row above (solid rock, a sheer wall): they need not travel
std::pair<uint64_t, uint64_t> groundRows(const std::array<uint64_t, 64>& rows) {
    uint64_t used = 0, same = 0;
    for (size_t r = 0; r < 64; ++r) {
        used |= (uint64_t)(rows[r] != 0) << r;
        same |= (uint64_t)(r > 0 && rows[r] != 0 && rows[r] == rows[r - 1]) << r;
    }
    return {used, same};
}

class Writer {
public:
    explicit Writer(MessageType type) {
        u32(kProtocolMagic);
        u8((uint8_t)type);
    }

    void u8(uint8_t v) { data_.push_back(v); }
    void u16(uint16_t v) { raw(v); }
    void u32(uint32_t v) { raw(v); }
    void f32(float v) { raw(v); }
    void f64(double v) { raw(v); }
    void str(std::string_view s, size_t maxBytes) {
        s = s.substr(0, std::min<size_t>(maxBytes, 255));
        u8((uint8_t)s.size());
        data_.insert(data_.end(), s.begin(), s.end());
    }
    void bytes(std::span<const uint8_t> b) { data_.insert(data_.end(), b.begin(), b.end()); }
    void state(const PlayerState& s) {
        f32(s.feet.x);
        f32(s.feet.y);
        f32(s.feet.z);
        f32(s.yaw);
        f32(s.pitch);
        f32(s.velForward);
        f32(s.velRight);
        f32(s.velY);
        // The character memory mask sits in the spare flag bits:
        // it costs no byte of its own per player in a snapshot.
        static_assert(kCharacterMemory <= 6);
        uint8_t flags = (s.onGround ? 1 : 0) | (s.lying ? 2 : 0);
        for (int i = 0; i < kCharacterMemory; ++i)
            if (s.memory[i] != 0) flags |= (uint8_t)(4u << i);
        u8(flags);
        u16(s.stamina);
        u8(s.airTicks); // side view (rules/SideScroller.h)
        u8(s.jumpBuffer);
        u8(s.sideFlags);
        u8(s.powers);
        u8(s.figure);
        u8(s.pick);
        u8((uint8_t)s.steer);
        u8(s.character);
        u8(s.camera);
        uint32_t held = s.actionsHeld; // seven at a time, the eighth bit says that more follow: mostly one byte
        for (; held > 0x7F; held >>= 7) u8((uint8_t)(held | 0x80));
        u8((uint8_t)held);
        for (int i = 0; i < kCharacterMemory; ++i)
            if (flags & (4u << i)) f32(s.memory[i]);
    }

    std::vector<uint8_t> take() { return std::move(data_); }

private:
    template <class T>
    void raw(T v) {
        uint8_t bytes[sizeof(T)];
        memcpy(bytes, &v, sizeof(T));
        data_.insert(data_.end(), bytes, bytes + sizeof(T));
    }

    std::vector<uint8_t> data_;
};

class Reader {
public:
    explicit Reader(std::span<const uint8_t> data) : data_(data) {}

    bool ok() const { return ok_; }
    bool atEnd() const { return pos_ == data_.size(); }

    uint8_t  u8() { return raw<uint8_t>(); }
    uint16_t u16() { return raw<uint16_t>(); }
    uint32_t u32() { return raw<uint32_t>(); }
    float    f32() {
        float v = raw<float>();
        if (!std::isfinite(v)) ok_ = false; // NaN/Inf have no business in the simulation
        return ok_ ? v : 0.0f;
    }
    double   f64() {
        const double v = raw<double>();
        if (!std::isfinite(v)) ok_ = false;
        return ok_ ? v : 0.0;
    }
    std::string str() {
        size_t n = u8();
        if (!ok_ || pos_ + n > data_.size()) {
            ok_ = false;
            return {};
        }
        std::string s(reinterpret_cast<const char*>(data_.data() + pos_), n);
        pos_ += n;
        return s;
    }
    std::vector<uint8_t> bytes(size_t n) {
        if (!ok_ || pos_ + n > data_.size()) {
            ok_ = false;
            return {};
        }
        std::vector<uint8_t> b(data_.begin() + (ptrdiff_t)pos_, data_.begin() + (ptrdiff_t)(pos_ + n));
        pos_ += n;
        return b;
    }
    PlayerState state() {
        PlayerState s;
        s.feet.x = f32();
        s.feet.y = f32();
        s.feet.z = f32();
        s.yaw = f32();
        s.pitch = f32();
        s.velForward = f32();
        s.velRight = f32();
        s.velY = f32();
        const uint8_t flags = u8();
        s.onGround = (flags & 1) != 0;
        s.lying = (flags & 2) != 0;
        s.stamina = u16(); // (at most what the character has: simulatePlayer)
        s.airTicks = u8();
        s.jumpBuffer = u8();
        s.sideFlags = u8();
        s.powers = u8();
        s.figure = u8();
        s.pick = u8();
        s.steer = (int8_t)std::clamp((int)(int8_t)u8(), -kFullSteer, kFullSteer);
        s.character = u8();
        s.camera = u8();
        s.actionsHeld = 0;
        for (int shift = 0; shift < 32; shift += 7) {
            const uint8_t part = u8();
            s.actionsHeld |= (ActionBits)(part & 0x7F) << shift;
            if (!(part & 0x80)) break;
        }
        for (int i = 0; i < kCharacterMemory; ++i)
            if (flags & (4u << i)) s.memory[i] = f32();
        return s;
    }

private:
    template <class T>
    T raw() {
        if (!ok_ || pos_ + sizeof(T) > data_.size()) {
            ok_ = false;
            return T{};
        }
        T v;
        memcpy(&v, data_.data() + pos_, sizeof(T));
        pos_ += sizeof(T);
        return v;
    }

    std::span<const uint8_t> data_;
    size_t                   pos_ = 0;
    bool                     ok_ = true;
};

// Checks the identifier and returns the message type
std::optional<MessageType> readHeader(Reader& r) {
    if (r.u32() != kProtocolMagic) return std::nullopt;
    uint8_t type = r.u8();
    if (!r.ok()) return std::nullopt;
    return (MessageType)type;
}

template <class T>
std::optional<T> finish(Reader& r, T&& message) {
    if (!r.ok() || !r.atEnd()) return std::nullopt;
    return std::move(message);
}

} // namespace

// ---------------------------------------------------------------------------
// Client -> Server
// ---------------------------------------------------------------------------
std::vector<uint8_t> encode(const ClientMessage& message) {
    return std::visit(
        [](const auto& m) -> std::vector<uint8_t> {
            using T = std::decay_t<decltype(m)>;
            if constexpr (std::is_same_v<T, ConnectMsg>) {
                Writer w(MessageType::Connect);
                w.u16(m.version);
                w.u32(m.nonce);
                w.str(m.name, kMaxNameBytes);
                w.str(m.playerKey, 64);
                w.u8(m.wantsSpawn ? 1 : 0);
                w.f32(m.spawnX);
                w.f32(m.spawnZ);
                w.f32(m.spawnY);
                w.f32(m.spawnYaw);
                w.str(m.race, 64);
                w.u8((uint8_t)m.faction);
                w.str(m.gameVersion, 31);
                w.u32(m.content);
                return w.take();
            } else if constexpr (std::is_same_v<T, InputMsg>) {
                Writer w(MessageType::Input);
                w.u32(m.clientTimeMs);
                size_t count = std::min<size_t>(m.commands.size(), kMaxCommandsPerPacket);
                w.u8((uint8_t)count);
                for (size_t i = m.commands.size() - count; i < m.commands.size(); ++i) { // the newest
                    const PlayerCommand& c = m.commands[i];
                    w.u32(c.sequence);
                    w.f32(c.yaw);
                    w.f32(c.pitch);
                    w.u8(c.buttons);
                    w.u32(c.actions);
                }
                size_t actions = std::min<size_t>(m.actions.size(), kMaxPlayerActions);
                w.u8((uint8_t)actions);
                for (size_t i = 0; i < actions; ++i) {
                    const PlayerAction& a = m.actions[i];
                    w.u32(a.sequence);
                    w.u8((uint8_t)a.kind);
                    if (a.kind == PlayerAction::Kind::Chop) {
                        w.u16(a.index);
                    } else if (a.kind == PlayerAction::Kind::PickBillet) {
                        w.u16(a.index);
                        w.u8(a.target);
                    } else if (a.kind == PlayerAction::Kind::Attack) {
                        w.u8(a.target);
                    } else if (a.kind == PlayerAction::Kind::DebugNpcs || a.kind == PlayerAction::Kind::DebugMoon ||
                               a.kind == PlayerAction::Kind::DebugClockStop ||
                               a.kind == PlayerAction::Kind::DebugClouds ||
                               a.kind == PlayerAction::Kind::DebugCirrus ||
                               a.kind == PlayerAction::Kind::DebugWind || a.kind == PlayerAction::Kind::DebugRain ||
                               a.kind == PlayerAction::Kind::DebugMist ||
                               a.kind == PlayerAction::Kind::DebugMatch) {
                        w.u8(a.to);
                    } else if (a.kind == PlayerAction::Kind::DebugTime || a.kind == PlayerAction::Kind::HitMonster ||
                               a.kind == PlayerAction::Kind::Gather || a.kind == PlayerAction::Kind::Mine ||
                               a.kind == PlayerAction::Kind::RemoveStructure ||
                               a.kind == PlayerAction::Kind::LieDown || a.kind == PlayerAction::Kind::UseObject) {
                        w.u16(a.index);
                    } else if (a.kind == PlayerAction::Kind::Craft) {
                        w.u8(a.to);
                    } else if (a.kind == PlayerAction::Kind::Button || a.kind == PlayerAction::Kind::SubmitText) { // which button, its number
                        w.u16(a.index);
                        w.u32((uint32_t)a.number);
                        if (a.kind == PlayerAction::Kind::SubmitText) w.str(a.letters, kMaxFieldLetters);
                    } else if (a.kind == PlayerAction::Kind::PlaceStructure) {
                        w.u16((uint16_t)a.posX);
                        w.u16((uint16_t)a.posZ);
                        w.u8(a.to);
                        w.u8(a.target);
                    } else {
                        w.u8(a.from);
                        w.u8(a.to);
                    }
                }
                return w.take();
            } else if constexpr (std::is_same_v<T, ChatSendMsg>) {
                Writer w(MessageType::ChatSend);
                w.u32(m.seq);
                w.str(m.text, kMaxChatBytes);
                return w.take();
            } else if constexpr (std::is_same_v<T, ContentRequestMsg>) {
                Writer w(MessageType::ContentRequest);
                w.u32(m.first);
                w.u8(m.count);
                return w.take();
            } else if constexpr (std::is_same_v<T, GroundRequestMsg>) {
                Writer w(MessageType::GroundRequest);
                const size_t count = std::min<size_t>(m.chunks.size(), kGroundRequestChunks);
                w.u8((uint8_t)count);
                for (size_t i = 0; i < count; ++i) w.u16(m.chunks[i]);
                const size_t parts = std::min<size_t>(m.parts.size(), kGroundRequestParts);
                w.u8((uint8_t)parts);
                for (size_t i = 0; i < parts; ++i) w.u32(m.parts[i].number), w.u16(m.parts[i].index);
                return w.take();
            } else if constexpr (std::is_same_v<T, TemplatesKnownMsg>) {
                Writer w(MessageType::TemplatesKnown);
                w.u32(m.revision);
                return w.take();
            } else {
                Writer w(MessageType::ClientDisconnect);
                return w.take();
            }
        },
        message);
}

std::optional<ClientMessage> decodeClientMessage(std::span<const uint8_t> packet) {
    Reader r(packet);
    auto type = readHeader(r);
    if (!type) return std::nullopt;

    switch (*type) {
    case MessageType::Connect: {
        ConnectMsg m;
        m.version = r.u16();
        if (r.ok() && m.version != kProtocolVersion) return m; // do not read the rest, the server rejects it
        m.nonce = r.u32();
        m.name = r.str();
        m.playerKey = r.str();
        m.wantsSpawn = r.u8() != 0;
        m.spawnX = r.f32();
        m.spawnZ = r.f32();
        m.spawnY = r.f32();
        m.spawnYaw = r.f32();
        m.race = r.str();
        m.faction = (Faction)r.u8(); // (a wish: the server checks it against the factions of its project)
        m.gameVersion = r.str();
        std::erase_if(m.gameVersion, [](unsigned char c) { return c < 0x20; }); // (it goes into the log)
        m.content = r.u32();
        return finish<ClientMessage>(r, std::move(m));
    }
    case MessageType::Input: {
        InputMsg m;
        m.clientTimeMs = r.u32();
        int count = r.u8();
        if (count > kMaxCommandsPerPacket) return std::nullopt;
        m.commands.resize(count);
        for (PlayerCommand& c : m.commands) {
            c.sequence = r.u32();
            c.yaw = r.f32();
            c.pitch = r.f32();
            c.buttons = r.u8();
            c.actions = r.u32();
        }
        int actions = r.u8();
        if (actions > kMaxPlayerActions) return std::nullopt;
        m.actions.resize(actions);
        for (PlayerAction& a : m.actions) {
            a.sequence = r.u32();
            uint8_t kind = r.u8();
            if (kind > PlayerAction::kLastKind) return std::nullopt;
            a.kind = (PlayerAction::Kind)kind;
            if (a.kind == PlayerAction::Kind::Chop) {
                a.index = r.u16();
            } else if (a.kind == PlayerAction::Kind::PickBillet) {
                a.index = r.u16();
                a.target = r.u8();
            } else if (a.kind == PlayerAction::Kind::Attack) {
                a.target = r.u8();
            } else if (a.kind == PlayerAction::Kind::DebugNpcs || a.kind == PlayerAction::Kind::DebugMoon ||
                       a.kind == PlayerAction::Kind::DebugClockStop || a.kind == PlayerAction::Kind::DebugClouds ||
                       a.kind == PlayerAction::Kind::DebugCirrus || a.kind == PlayerAction::Kind::DebugWind ||
                       a.kind == PlayerAction::Kind::DebugRain || a.kind == PlayerAction::Kind::DebugMist ||
                       a.kind == PlayerAction::Kind::DebugMatch) {
                a.to = r.u8();
            } else if (a.kind == PlayerAction::Kind::DebugTime || a.kind == PlayerAction::Kind::HitMonster ||
                       a.kind == PlayerAction::Kind::Gather || a.kind == PlayerAction::Kind::Mine ||
                       a.kind == PlayerAction::Kind::RemoveStructure || a.kind == PlayerAction::Kind::LieDown ||
                       a.kind == PlayerAction::Kind::UseObject) {
                a.index = r.u16();
            } else if (a.kind == PlayerAction::Kind::Craft) {
                a.to = r.u8();
            } else if (a.kind == PlayerAction::Kind::Button || a.kind == PlayerAction::Kind::SubmitText) {
                a.index = r.u16();
                a.number = std::clamp((int32_t)r.u32(), -kMaxButtonNumber, kMaxButtonNumber);
                if (a.kind == PlayerAction::Kind::SubmitText) {
                    a.letters = r.str();
                    if (a.letters.size() > kMaxFieldLetters) return std::nullopt;
                    for (unsigned char c : a.letters)
                        if (!isFieldLetter(c)) return std::nullopt;
                }
            } else if (a.kind == PlayerAction::Kind::PlaceStructure) {
                a.posX = (int16_t)r.u16();
                a.posZ = (int16_t)r.u16();
                a.to = r.u8();
                a.target = r.u8();
            } else {
                a.from = r.u8();
                a.to = r.u8();
            }
        }
        return finish<ClientMessage>(r, std::move(m));
    }
    case MessageType::ClientDisconnect:
        return finish<ClientMessage>(r, ClientDisconnectMsg{});
    case MessageType::ChatSend: {
        ChatSendMsg m;
        m.seq = r.u32();
        m.text = r.str();
        if (m.text.size() > (size_t)kMaxChatBytes) return std::nullopt;
        return finish<ClientMessage>(r, std::move(m));
    }
    case MessageType::ContentRequest: {
        ContentRequestMsg m;
        m.first = r.u32();
        m.count = r.u8();
        if (m.count == 0 || m.count > kContentChunksPerRequest) return std::nullopt;
        return finish<ClientMessage>(r, m);
    }
    case MessageType::GroundRequest: {
        GroundRequestMsg m;
        const int count = r.u8();
        if (count > kGroundRequestChunks) return std::nullopt;
        m.chunks.resize((size_t)count);
        for (uint16_t& c : m.chunks) c = r.u16();
        const int parts = r.u8();
        if (parts > kGroundRequestParts) return std::nullopt;
        m.parts.resize((size_t)parts);
        for (GroundRequestMsg::Part& p : m.parts) p.number = r.u32(), p.index = r.u16();
        return finish<ClientMessage>(r, std::move(m));
    }
    case MessageType::TemplatesKnown: {
        TemplatesKnownMsg m;
        m.revision = r.u32();
        return finish<ClientMessage>(r, m);
    }
    default:
        return std::nullopt;
    }
}

// ---------------------------------------------------------------------------
// Server -> Client
// ---------------------------------------------------------------------------
std::vector<uint8_t> encode(const ServerMessage& message) {
    return std::visit(
        [](const auto& m) -> std::vector<uint8_t> {
            using T = std::decay_t<decltype(m)>;
            if constexpr (std::is_same_v<T, WelcomeMsg>) {
                Writer w(MessageType::Welcome);
                w.u8(m.playerId);
                w.u32(m.worldSeed);
                for (uint8_t v : {m.world.mountains, m.world.innerMountains, m.world.lakes, m.world.rivers,
                                  m.world.trees, m.world.weather})
                    w.u8(v);
                w.u16(m.world.dayMinutes);
                w.u16(m.world.nightMinutes);
                w.u16(m.world.sunrise);
                w.u16(m.world.sunset);
                // (bit 7: no landscape, 6: the players have factions, 5: a bare ground, 4: no pond, 3: no grass)
                w.u8((uint8_t)(m.world.mode | (m.world.empty ? 0x80 : 0) | (m.world.factions ? 0x40 : 0) |
                               (m.world.bare ? 0x20 : 0) | (m.world.pond ? 0 : 0x10) | (m.world.grass ? 0 : 0x08)));
                w.u16(m.world.areaMeters);
                w.u8((uint8_t)m.world.form.hills);
                w.u8(m.world.form.hillHeight);
                w.u16(m.world.form.hillLength);
                w.u8(m.world.form.stepHeight);
                w.u16(m.world.form.mountainsFrom);
                w.u8(m.world.form.mountainHeight);
                w.str(m.world.plants, WorldSettings::kMaxPlantsText);
                w.u32(m.serverTick);
                w.u8(m.maxPlayers);
                w.str(m.serverName, 64);
                w.state(m.spawn);
                w.u8(m.returning ? 1 : 0);
                w.u8((uint8_t)m.race);
                w.u8((uint8_t)m.faction);
                w.str(m.project, 32);
                w.u32(m.contentSize);
                w.u32(m.contentHash);
                return w.take();
            } else if constexpr (std::is_same_v<T, ContentMsg>) {
                Writer w(MessageType::Content);
                w.u32(m.index);
                w.u16((uint16_t)std::min<size_t>(m.bytes.size(), kContentChunk));
                w.bytes(std::span(m.bytes).first(std::min<size_t>(m.bytes.size(), kContentChunk)));
                return w.take();
            } else if constexpr (std::is_same_v<T, RejectMsg>) {
                Writer w(MessageType::Reject);
                w.str(m.reason, 200);
                return w.take();
            } else if constexpr (std::is_same_v<T, SnapshotMsg>) {
                Writer w(MessageType::Snapshot);
                w.u32(m.serverTick);
                w.u32(m.ackSequence);
                w.u32(m.echoClientTimeMs);
                w.f32(m.clock.time);
                w.u8((uint8_t)std::lround(m.clock.moonPhase * 255.0f));
                w.u8(m.clock.stopped ? 1 : 0);
                w.u8(m.clock.clouds < 0 ? 255 : (uint8_t)std::lround(std::min(m.clock.clouds, 1.0f) * 254.0f));
                w.u8(m.clock.cirrus < 0 ? 255 : (uint8_t)std::lround(std::min(m.clock.cirrus, 1.0f) * 254.0f));
                w.u8(m.clock.wind < 0 ? 255 : (uint8_t)std::lround(std::min(m.clock.wind, 1.0f) * 254.0f));
                w.u8(m.clock.rain < 0 ? 255 : (uint8_t)std::lround(std::min(m.clock.rain, 1.0f) * 254.0f));
                w.u8(m.clock.mist < 0 ? 255 : (uint8_t)std::lround(std::min(m.clock.mist, 1.0f) * 254.0f));
                w.u8(m.clock.weather);
                w.u16(m.clock.dayMinutes);
                w.u16(m.clock.nightMinutes);
                w.f32((float)m.clock.cloudX);
                w.f32((float)m.clock.cloudZ);
                size_t count = std::min<size_t>(m.players.size(), kMaxPlayers);
                w.u8((uint8_t)count);
                for (size_t i = 0; i < count; ++i) {
                    w.u8(m.players[i].id);
                    w.state(m.players[i].state);
                    w.u8(m.players[i].chops);
                    w.u16(m.players[i].health);
                    w.u8(m.players[i].lives);
                    w.u8(m.players[i].attacker);
                    w.u8(m.players[i].back);
                }
                return w.take();
            } else if constexpr (std::is_same_v<T, PlayerListMsg>) {
                Writer w(MessageType::PlayerList);
                w.u8(m.npcsPaused ? 1 : 0);
                size_t count = std::min<size_t>(m.players.size(), kMaxPlayers);
                w.u8((uint8_t)count);
                for (size_t i = 0; i < count; ++i) {
                    w.u8(m.players[i].id);
                    w.u8(m.players[i].color);
                    // Traits: bits 0-2 race, 3-4 faction, 5 NPC, 6 figure chosen (saves three bytes per player)
                    static_assert(kMaxRaces <= 8 && kMaxFactions <= 4);
                    w.u8((uint8_t)(((uint8_t)m.players[i].race & 7) | (uint8_t)m.players[i].faction << 3 |
                                   (m.players[i].npc ? 1 << 5 : 0) | (m.players[i].chosen ? 1 << 6 : 0)));
                    w.str(m.players[i].name, kMaxNameBytes);
                    for (ItemId item : m.players[i].equipment) w.u16(item);
                }
                return w.take();
            } else if constexpr (std::is_same_v<T, InventoryMsg>) {
                Writer w(MessageType::Inventory);
                w.u32(m.ackAction);
                w.u32(m.revision);
                w.u32(m.grants);
                for (ItemId item : m.inventory.slots) w.u16(item);
                for (uint16_t count : m.inventory.counts) w.u16(count);
                for (uint32_t amount : m.inventory.materials) w.u32(amount);
                return w.take();
            } else if constexpr (std::is_same_v<T, FellingMsg>) {
                Writer w(MessageType::Felling);
                w.u32(m.revision);
                w.u16(m.treeCount);
                w.u16(m.first);
                w.u16(m.end);
                const size_t felled = std::min<size_t>(m.felled.size(), kFelledPerMsg);
                w.u16((uint16_t)felled);
                for (size_t i = 0; i < felled; ++i) w.u16(m.felled[i]);
                const size_t damaged = std::min<size_t>(m.damaged.size(), kDamagedPerMsg);
                w.u8((uint8_t)damaged);
                for (size_t i = 0; i < damaged; ++i) {
                    w.u16(m.damaged[i].tree);
                    w.u8(m.damaged[i].damage);
                }
                const size_t falls = std::min<size_t>(m.falls.size(), kFallsPerMsg);
                w.u8((uint8_t)falls);
                for (size_t i = 0; i < falls; ++i) {
                    w.u16(m.falls[i].tree);
                    w.u8(m.falls[i].direction);
                    w.u8(m.falls[i].age);
                    w.u8(m.falls[i].hang);
                }
                const size_t billets = std::min<size_t>(m.billets.size(), kPilesPerMsg);
                w.u8((uint8_t)billets);
                for (size_t i = 0; i < billets; ++i) {
                    w.u16(m.billets[i].tree);
                    w.u8(m.billets[i].direction);
                    w.u16(m.billets[i].mask);
                    w.u16((uint16_t)m.billets[i].dx);
                    w.u16((uint16_t)m.billets[i].dz);
                }
                return w.take();
            } else if constexpr (std::is_same_v<T, LogsMsg>) {
                Writer w(MessageType::Logs);
                const size_t count = std::min<size_t>(m.logs.size(), kLogsPerMsg);
                w.u8((uint8_t)count);
                for (size_t i = 0; i < count; ++i) {
                    const LogState& l = m.logs[i];
                    w.u16(l.tree);
                    for (int16_t v : l.base) w.u16((uint16_t)v);
                    for (int16_t v : l.turn) w.u16((uint16_t)v);
                    w.u8(l.moving ? 1 : 0);
                }
                const size_t billets = std::min<size_t>(m.billets.size(), kBilletsPerMsg);
                w.u8((uint8_t)billets);
                for (size_t i = 0; i < billets; ++i) {
                    const BilletState& b = m.billets[i];
                    w.u16(b.tree);
                    w.u8(b.index);
                    for (int16_t v : b.base) w.u16((uint16_t)v);
                    for (int16_t v : b.turn) w.u16((uint16_t)v);
                    w.u8(b.moving ? 1 : 0);
                }
                return w.take();
            } else if constexpr (std::is_same_v<T, MatchMsg>) {
                Writer w(MessageType::Match);
                const MatchState& s = m.state;
                w.u8((uint8_t)s.phase);
                w.f32(s.secondsLeft);
                w.f32(s.spawnX);
                w.f32(s.spawnZ);
                w.u8(s.camp ? 1 : 0);
                w.u8(s.enemiesLeft);
                w.u8(s.changes);
                w.u32(s.pickupsTaken);
                return w.take();
            } else if constexpr (std::is_same_v<T, StructuresMsg>) {
                Writer w(MessageType::Structures);
                w.u32(m.revision);
                w.u8(m.part);
                w.u8(m.parts);
                const size_t count = std::min<size_t>(m.structures.size(), 255);
                w.u8((uint8_t)count);
                for (size_t i = 0; i < count; ++i) {
                    const StructureView& s = m.structures[i];
                    w.u16(s.id);
                    w.u8(s.kind);
                    // bits: 1 in the grid, 2 it has an owner, 4-8 its direction in the grid
                    w.u8((uint8_t)((s.grid ? 1 : 0) | (s.owner != 255 ? 2 : 0) | (s.dir & 3) << 2));
                    w.u16(s.health);
                    if (s.grid) {
                        w.u16((uint16_t)s.i);
                        w.u16((uint16_t)s.j);
                    } else {
                        w.f32(s.position.x);
                        w.f32(s.position.y);
                        w.f32(s.position.z);
                        w.u8((uint8_t)std::lround(std::remainder(s.yaw, 2.0f * kPi) / (2.0f * kPi) * 256.0f) & 0xFF);
                    }
                    if (s.owner != 255) w.u8(s.owner);
                }
                return w.take();
            } else if constexpr (std::is_same_v<T, MonstersMsg>) {
                Writer w(MessageType::Monsters);
                w.u32(m.serverTick);
                const size_t count = std::min<size_t>(m.monsters.size(), kMonstersPerMsg);
                w.u8((uint8_t)count);
                for (size_t i = 0; i < count; ++i) {
                    const MonsterView& v = m.monsters[i];
                    w.u16(v.id);
                    w.u8((uint8_t)v.kind | (v.moving ? 0x80 : 0) | (v.missed ? 0x40 : 0));
                    w.f32(v.feet.x);
                    w.f32(v.feet.y);
                    w.f32(v.feet.z);
                    w.u8((uint8_t)std::lround(std::remainder(v.yaw, 2.0f * kPi) / (2.0f * kPi) * 256.0f) & 0xFF);
                    w.u16(v.health);
                    w.u16(v.maxHealth);
                    w.u8(v.swings);
                }
                return w.take();
            } else if constexpr (std::is_same_v<T, TemplatesMsg>) {
                Writer w(MessageType::Templates);
                w.u32(m.revision);
                w.u16((uint16_t)m.values.size());
                for (const TemplatesMsg::Value& v : m.values) {
                    w.u16(v.index);
                    w.str(v.property, kMaxPropertyBytes);
                    w.f64(v.value);
                    w.u16((uint16_t)v.text.size());
                    w.bytes({(const uint8_t*)v.text.data(), v.text.size()});
                }
                return w.take();
            } else if constexpr (std::is_same_v<T, SignalMsg>) {
                Writer w(MessageType::Signal);
                const size_t count = std::min<size_t>(m.signals.size(), kSignalsPerMsg);
                w.u8((uint8_t)count);
                for (size_t i = 0; i < count; ++i) {
                    w.u16(m.signals[i].id);
                    w.str(m.signals[i].name, kMaxSignalNameBytes);
                    w.f32(m.signals[i].number);
                    w.u8((uint8_t)m.signals[i].kind);
                    w.f32(m.signals[i].at.x);
                    w.f32(m.signals[i].at.y);
                    w.f32(m.signals[i].at.z);
                }
                return w.take();
            } else if constexpr (std::is_same_v<T, ObjectsMsg>) {
                Writer w(MessageType::Objects);
                const size_t count = std::min<size_t>(m.objects.size(), kMaxObjectsPerMsg);
                w.u8((uint8_t)count);
                for (size_t i = 0; i < count; ++i) {
                    const ObjectsMsg::Object& o = m.objects[i];
                    for (const Vec3& v : {o.offset, o.velocity}) w.f32(v.x), w.f32(v.y), w.f32(v.z);
                    w.f32(o.turn);
                    w.u8(o.hidden ? 1 : 0);
                    w.u8(o.model);
                }
                return w.take();
            } else if constexpr (std::is_same_v<T, ProjectilesMsg>) {
                Writer w(MessageType::Projectiles);
                const size_t count = std::min<size_t>(m.projectiles.size(), kMaxProjectiles);
                w.u8((uint8_t)count);
                for (size_t i = 0; i < count; ++i) {
                    const ProjectilesMsg::Projectile& p = m.projectiles[i];
                    w.u16(p.id);
                    for (const Vec3& v : {p.position, p.velocity}) w.f32(v.x), w.f32(v.y), w.f32(v.z);
                    w.u8((uint8_t)p.look);
                }
                const size_t shots = std::min<size_t>(m.shots.size(), kMaxShotNotes), ends = std::min<size_t>(m.ends.size(), kMaxShotNotes);
                w.u8((uint8_t)shots);
                for (size_t i = 0; i < shots; ++i) {
                    const ProjectilesMsg::Shot& s = m.shots[i];
                    w.u16(s.id);
                    w.u8(s.shooter);
                    w.u8((uint8_t)s.look);
                    for (const Vec3& v : {s.origin, s.velocity}) w.f32(v.x), w.f32(v.y), w.f32(v.z);
                }
                w.u8((uint8_t)ends);
                for (size_t i = 0; i < ends; ++i) {
                    const ProjectilesMsg::End& e = m.ends[i];
                    w.u16(e.id);
                    w.f32(e.position.x), w.f32(e.position.y), w.f32(e.position.z);
                    w.u8((uint8_t)e.impact);
                }
                return w.take();
            } else if constexpr (std::is_same_v<T, GroundMsg>) {
                Writer w(MessageType::Ground);
                w.u16(m.count);
                w.u16(m.height);
                w.u16(m.state);
                w.u32((m.pieces & 0x7FFFFFFFu) | (uint32_t)m.noPieces << 31);
                w.u8((uint8_t)m.skinned);
                w.u16(m.first);
                const size_t revisions = std::min<size_t>(m.revisions.size(), kGroundRevisionsPerMsg);
                w.u8((uint8_t)revisions);
                // (they are small numbers nearly always: 1, 2 or 4 bytes each, as the largest of them needs)
                uint32_t largest = 0;
                for (size_t i = 0; i < revisions; ++i) largest = std::max(largest, m.revisions[i]);
                const int each = largest < 0x100 ? 1 : largest < 0x10000 ? 2 : 4;
                if (revisions) w.u8((uint8_t)each);
                for (size_t i = 0; i < revisions; ++i) {
                    if (each == 1) w.u8((uint8_t)m.revisions[i]);
                    else if (each == 2) w.u16((uint16_t)m.revisions[i]);
                    else w.u32(m.revisions[i]);
                }
                if (revisions && !m.first) {
                    const size_t count = std::min<size_t>(m.prints.size(), kGroundStamps);
                    w.u8((uint8_t)count);
                    for (size_t i = 0; i < count; ++i) {
                        const auto& p = m.prints[i];
                        w.u16((uint16_t)p.x), w.u16((uint16_t)p.y), w.u16((uint16_t)p.width), w.u16(p.height), w.u8(p.frame);
                    }
                }
                // (the chunks as long as they fit - the server fills a message only so far, this is the guard)
                size_t chunks = 0, bytes = 0;
                while (chunks < m.chunks.size() && chunks < 255 && bytes + groundChunkBytes(m.chunks[chunks], m.count) <= kGroundChunkBytes)
                    bytes += groundChunkBytes(m.chunks[chunks++], m.count);
                w.u8((uint8_t)chunks);
                for (size_t i = 0; i < chunks; ++i) {
                    const GroundMsg::Chunk& c = m.chunks[i];
                    w.u16(c.index);
                    w.u32(c.revision);
                    if (c.index >= m.count) {
                        w.u16((uint16_t)c.skins.size());
                        w.bytes(c.skins);
                        continue;
                    }
                    for (const std::array<uint64_t, 64>* plane : {&c.rows, &c.cracks}) {
                        const auto [used, same] = groundRows(*plane);
                        w.u32((uint32_t)used), w.u32((uint32_t)(used >> 32));
                        if (used) w.u32((uint32_t)same), w.u32((uint32_t)(same >> 32));
                        for (int row = 0; row < 64; ++row)
                            if ((used & ~same) >> row & 1) w.u32((uint32_t)(*plane)[(size_t)row]), w.u32((uint32_t)((*plane)[(size_t)row] >> 32));
                    }
                }
                return w.take();
            } else if constexpr (std::is_same_v<T, GroundPiecesMsg>) {
                Writer w(MessageType::GroundPieces);
                w.u16(m.ground);
                w.u32((m.state & 0x7FFFFFFFu) | (uint32_t)m.none << 31);
                w.u32(m.tick);
                const size_t places = std::min<size_t>(m.places.size(), kMaxGroundPieces);
                w.u8((uint8_t)places);
                for (size_t i = 0; i < places; ++i) w.u32(m.places[i].number), w.u32((uint32_t)m.places[i].right), w.u32((uint32_t)m.places[i].down);
                size_t parts = 0, bytes = 0;
                while (parts < m.parts.size() && bytes + groundPartBytes(m.parts[parts].bytes.size()) <= kGroundPieceBytes)
                    bytes += groundPartBytes(m.parts[parts++].bytes.size());
                w.u8((uint8_t)parts);
                for (size_t i = 0; i < parts; ++i) {
                    const GroundPiecesMsg::Part& p = m.parts[i];
                    w.u32(p.number), w.u16(p.index), w.u16(p.count), w.u16((uint16_t)p.bytes.size());
                    w.bytes(p.bytes);
                }
                return w.take();
            } else if constexpr (std::is_same_v<T, PropsMsg>) {
                Writer w(MessageType::Props);
                const size_t count = std::min<size_t>(m.props.size(), kPropsPerMsg);
                w.u8((uint8_t)count);
                auto packed = [&](float v, float scale) {
                    w.u16((uint16_t)(int16_t)std::clamp(std::lround(v * scale), -32767L, 32767L));
                };
                for (size_t i = 0; i < count; ++i) {
                    const PropsMsg::Prop& p = m.props[i];
                    w.u16(p.index);
                    w.f32(p.position.x), w.f32(p.position.y), w.f32(p.position.z);
                    const Quat q = normalize(p.rotation);
                    for (float c : {q.x, q.y, q.z, q.w}) packed(c, 32767.0f);
                    for (const Vec3& v : {p.velocity, p.spin}) packed(v.x, 100.0f), packed(v.y, 100.0f), packed(v.z, 100.0f);
                }
                return w.take();
            } else if constexpr (std::is_same_v<T, ScreenMsg>) {
                Writer w(MessageType::Screen);
                w.u16(m.update);
                w.u8(m.part);
                w.u8((uint8_t)(m.parts | (m.full ? 0x80 : 0)));
                const size_t count = std::min<size_t>(m.values.size(), kMaxScreenValues);
                w.u8((uint8_t)count);
                for (size_t i = 0; i < count; ++i) {
                    w.str(m.values[i].name, kMaxScreenNameBytes);
                    w.f32(m.values[i].value);
                }
                const size_t lists = std::min<size_t>(m.lists.size(), kMaxScreenLists);
                w.u8((uint8_t)lists);
                for (size_t i = 0; i < lists; ++i) {
                    const ScreenMsg::List& list = m.lists[i];
                    const size_t entries = std::min<size_t>(list.entries.size(), kMaxScreenListEntries);
                    const int entryBytes = list.entryBytes();
                    w.str(list.name, kMaxScreenNameBytes);
                    w.u16(list.first);
                    w.u16(list.size);
                    w.u16((uint16_t)entries);
                    w.u8((uint8_t)entryBytes);
                    for (size_t e = 0; e < entries; ++e)
                        if (entryBytes == 1) w.u8((uint8_t)list.entries[e]);
                        else if (entryBytes == 2) w.u16((uint16_t)(int16_t)list.entries[e]);
                        else w.f32(list.entries[e]);
                }
                return w.take();
            } else if constexpr (std::is_same_v<T, ChatMsg>) {
                Writer w(MessageType::Chat);
                w.u32(m.ackSeq);
                w.u8(m.aiThinking ? 1 : 0);
                const size_t count = std::min<size_t>(m.lines.size(), kChatLinesPerMsg);
                w.u8((uint8_t)count);
                for (size_t i = m.lines.size() - count; i < m.lines.size(); ++i) { // the newest
                    const ChatLine& l = m.lines[i];
                    w.u32(l.id);
                    w.u8((uint8_t)l.kind);
                    w.str(l.from, kMaxNameBytes);
                    w.str(l.text, kMaxChatBytes);
                }
                return w.take();
            } else if constexpr (std::is_same_v<T, ResourcesMsg>) {
                Writer w(MessageType::Resources);
                w.u32(m.revision);
                w.u16(m.nodeCount);
                w.u16(m.first);
                w.u16(m.end);
                const size_t taken = std::min<size_t>(m.taken.size(), kResourcesTakenPerMsg);
                w.u16((uint16_t)taken);
                for (size_t i = 0; i < taken; ++i) w.u16(m.taken[i]);
                const size_t damaged = std::min<size_t>(m.damaged.size(), kResourcesDamagedPerMsg);
                w.u8((uint8_t)damaged);
                for (size_t i = 0; i < damaged; ++i) {
                    w.u16(m.damaged[i].node);
                    w.u8(m.damaged[i].hits);
                }
                return w.take();
            } else {
                Writer w(MessageType::ServerDisconnect);
                w.str(m.reason, 200);
                return w.take();
            }
        },
        message);
}

std::optional<ServerMessage> decodeServerMessage(std::span<const uint8_t> packet) {
    Reader r(packet);
    auto type = readHeader(r);
    if (!type) return std::nullopt;

    switch (*type) {
    case MessageType::Welcome: {
        WelcomeMsg m;
        m.playerId = r.u8();
        m.worldSeed = r.u32();
        for (uint8_t* v : {&m.world.mountains, &m.world.innerMountains, &m.world.lakes, &m.world.rivers,
                           &m.world.trees, &m.world.weather})
            *v = r.u8();
        m.world.dayMinutes = r.u16();
        m.world.nightMinutes = r.u16();
        m.world.sunrise = r.u16();
        m.world.sunset = r.u16();
        m.world.mode = r.u8();
        m.world.empty = (m.world.mode & 0x80) != 0;
        m.world.factions = (m.world.mode & 0x40) != 0;
        m.world.bare = (m.world.mode & 0x20) != 0;
        m.world.pond = (m.world.mode & 0x10) == 0;
        m.world.grass = (m.world.mode & 0x08) == 0;
        m.world.mode &= 0x07;
        m.world.areaMeters = r.u16();
        m.world.form.hills = (LandForm::Hills)r.u8();
        m.world.form.hillHeight = r.u8();
        m.world.form.hillLength = r.u16();
        m.world.form.stepHeight = r.u8();
        m.world.form.mountainsFrom = r.u16();
        m.world.form.mountainHeight = r.u8();
        m.world.plants = r.str();
        m.world.clamp();
        m.serverTick = r.u32();
        m.maxPlayers = r.u8();
        m.serverName = r.str();
        m.spawn = r.state();
        m.returning = r.u8() != 0;
        m.race = raceFromIndex(r.u8());
        m.faction = factionFromIndex(r.u8());
        m.project = r.str();
        m.contentSize = r.u32();
        m.contentHash = r.u32();
        return finish<ServerMessage>(r, std::move(m));
    }
    case MessageType::Content: {
        ContentMsg m;
        m.index = r.u32();
        const size_t size = r.u16();
        if (size > (size_t)kContentChunk) return std::nullopt;
        m.bytes = r.bytes(size);
        return finish<ServerMessage>(r, std::move(m));
    }
    case MessageType::Reject:
        return finish<ServerMessage>(r, RejectMsg{r.str()});
    case MessageType::Snapshot: {
        SnapshotMsg m;
        m.serverTick = r.u32();
        m.ackSequence = r.u32();
        m.echoClientTimeMs = r.u32();
        const float time = r.f32();
        m.clock.moonPhase = (float)r.u8() / 255.0f;
        m.clock.stopped = r.u8() != 0;
        const uint8_t clouds = r.u8();
        m.clock.clouds = clouds == 255 ? -1.0f : (float)clouds / 254.0f;
        const uint8_t cirrus = r.u8();
        m.clock.cirrus = cirrus == 255 ? -1.0f : (float)cirrus / 254.0f;
        const uint8_t wind = r.u8();
        m.clock.wind = wind == 255 ? -1.0f : (float)wind / 254.0f;
        const uint8_t rain = r.u8(), mist = r.u8();
        m.clock.rain = rain == 255 ? -1.0f : (float)rain / 254.0f;
        m.clock.mist = mist == 255 ? -1.0f : (float)mist / 254.0f;
        WorldSettings world; // only the clock parts: weather type, day and night length
        world.weather = r.u8();
        world.dayMinutes = r.u16();
        world.nightMinutes = r.u16();
        world.clamp();
        m.clock.setWorld(world);
        m.clock.time = std::clamp(time, 0.0f, m.clock.cycleSeconds()); // NaN also falls onto a valid value this way
        const float cloudX = r.f32(), cloudZ = r.f32();
        m.clock.cloudX = std::isfinite(cloudX) ? std::clamp(cloudX, -200000.0f, 200000.0f) : 0.0f;
        m.clock.cloudZ = std::isfinite(cloudZ) ? std::clamp(cloudZ, -200000.0f, 200000.0f) : 0.0f;
        int count = r.u8();
        if (count > kMaxPlayers) return std::nullopt;
        m.players.resize(count);
        for (SnapshotPlayer& p : m.players) {
            p.id = r.u8();
            p.state = r.state();
            p.chops = r.u8();
            p.health = r.u16();
            p.lives = r.u8();
            p.attacker = r.u8();
            p.back = r.u8();
        }
        return finish<ServerMessage>(r, std::move(m));
    }
    case MessageType::PlayerList: {
        PlayerListMsg m;
        m.npcsPaused = r.u8() != 0;
        int count = r.u8();
        if (count > kMaxPlayers) return std::nullopt;
        m.players.resize(count);
        for (PlayerInfo& p : m.players) {
            p.id = r.u8();
            p.color = r.u8();
            const uint8_t traits = r.u8();
            p.race = raceFromIndex(traits & 7);
            p.faction = factionFromIndex((traits >> 3) & 3);
            p.npc = (traits & (1 << 5)) != 0;
            p.chosen = (traits & (1 << 6)) != 0;
            p.name = r.str();
            for (ItemId& item : p.equipment) item = r.u16();
        }
        return finish<ServerMessage>(r, std::move(m));
    }
    case MessageType::Inventory: {
        InventoryMsg m;
        m.ackAction = r.u32();
        m.revision = r.u32();
        m.grants = r.u32();
        for (ItemId& item : m.inventory.slots) item = r.u16();
        for (uint16_t& count : m.inventory.counts) count = r.u16();
        for (uint32_t& amount : m.inventory.materials) amount = r.u32();
        return finish<ServerMessage>(r, std::move(m));
    }
    case MessageType::Felling: {
        FellingMsg m;
        m.revision = r.u32();
        m.treeCount = r.u16();
        m.first = r.u16();
        m.end = r.u16();
        const uint16_t felled = r.u16();
        if (m.first > m.end || m.end > m.treeCount || felled > kFelledPerMsg) return std::nullopt;
        m.felled.resize(felled);
        for (uint16_t& tree : m.felled) tree = r.u16();
        m.damaged.resize(r.u8());
        for (Felling::Damage& d : m.damaged) {
            d.tree = r.u16();
            d.damage = r.u8();
        }
        m.falls.resize(r.u8());
        for (Felling::Fall& f : m.falls) {
            f.tree = r.u16();
            f.direction = r.u8();
            f.age = r.u8();
            f.hang = r.u8();
        }
        m.billets.resize(r.u8());
        for (Felling::BilletPile& b : m.billets) {
            b.tree = r.u16();
            b.direction = r.u8();
            b.mask = r.u16();
            b.dx = (int16_t)r.u16();
            b.dz = (int16_t)r.u16();
        }
        return finish<ServerMessage>(r, std::move(m));
    }
    case MessageType::Logs: {
        LogsMsg m;
        const uint8_t count = r.u8();
        if (count > kLogsPerMsg) return std::nullopt;
        m.logs.resize(count);
        for (LogState& l : m.logs) {
            l.tree = r.u16();
            for (int16_t& v : l.base) v = (int16_t)r.u16();
            for (int16_t& v : l.turn) v = (int16_t)r.u16();
            l.moving = r.u8() != 0;
        }
        const uint8_t billets = r.u8();
        if (billets > kBilletsPerMsg) return std::nullopt;
        m.billets.resize(billets);
        for (BilletState& b : m.billets) {
            b.tree = r.u16();
            b.index = r.u8();
            for (int16_t& v : b.base) v = (int16_t)r.u16();
            for (int16_t& v : b.turn) v = (int16_t)r.u16();
            b.moving = r.u8() != 0;
        }
        return finish<ServerMessage>(r, std::move(m));
    }
    case MessageType::ServerDisconnect:
        return finish<ServerMessage>(r, ServerDisconnectMsg{r.str()});
    case MessageType::Match: {
        MatchMsg m;
        MatchState& s = m.state;
        const uint8_t phase = r.u8();
        if (phase > (uint8_t)PhaseKind::Lost) return std::nullopt;
        s.phase = (PhaseKind)phase;
        s.secondsLeft = r.f32();
        s.spawnX = r.f32();
        s.spawnZ = r.f32();
        s.camp = r.u8() != 0;
        s.enemiesLeft = r.u8();
        s.changes = r.u8();
        s.pickupsTaken = r.u32();
        return finish<ServerMessage>(r, std::move(m));
    }
    case MessageType::Templates: {
        TemplatesMsg m;
        m.revision = r.u32();
        const int count = r.u16();
        if (count > kMaxTemplatesBytes / 13) return std::nullopt; // (13: a value without a name and a text)
        m.values.resize((size_t)count);
        for (TemplatesMsg::Value& v : m.values) {
            v.index = r.u16();
            v.property = r.str();
            v.value = r.f64();
            const std::vector<uint8_t> text = r.bytes(r.u16());
            v.text.assign(text.begin(), text.end());
        }
        return finish<ServerMessage>(r, std::move(m));
    }
    case MessageType::Signal: {
        SignalMsg m;
        const int count = r.u8();
        if (count > kSignalsPerMsg) return std::nullopt;
        m.signals.resize((size_t)count);
        for (SignalMsg::Signal& s : m.signals) {
            s.id = r.u16();
            s.name = r.str();
            s.number = r.f32();
            const uint8_t kind = r.u8();
            if (kind > (uint8_t)SignalMsg::Kind::SoundAt) return std::nullopt;
            s.kind = (SignalMsg::Kind)kind;
            s.at.x = r.f32(), s.at.y = r.f32(), s.at.z = r.f32();
        }
        return finish<ServerMessage>(r, std::move(m));
    }
    case MessageType::Structures: {
        StructuresMsg m;
        m.revision = r.u32();
        m.part = r.u8();
        m.parts = r.u8();
        const int count = r.u8();
        if (m.part >= m.parts || m.parts > 32) return std::nullopt;
        m.structures.resize((size_t)count);
        for (StructureView& s : m.structures) {
            s.id = r.u16();
            s.kind = r.u8();
            const uint8_t bits = r.u8();
            s.grid = (bits & 1) != 0;
            s.health = r.u16();
            if (s.grid) { // (the client fills in the position: the center of the cell or edge on its terrain)
                s.dir = (uint8_t)(bits >> 2 & 3);
                s.i = (int16_t)r.u16();
                s.j = (int16_t)r.u16();
            } else {
                s.position.x = r.f32();
                s.position.y = r.f32();
                s.position.z = r.f32();
                s.yaw = (float)(int8_t)r.u8() / 256.0f * 2.0f * kPi;
            }
            if (bits & 2) s.owner = r.u8();
        }
        return finish<ServerMessage>(r, std::move(m));
    }
    case MessageType::Objects: {
        ObjectsMsg m;
        const int count = r.u8();
        if (count > kMaxObjectsPerMsg) return std::nullopt;
        m.objects.resize((size_t)count);
        for (ObjectsMsg::Object& o : m.objects) {
            for (Vec3* v : {&o.offset, &o.velocity}) v->x = r.f32(), v->y = r.f32(), v->z = r.f32();
            o.turn = r.f32();
            o.hidden = r.u8() != 0;
            o.model = r.u8();
        }
        return finish<ServerMessage>(r, std::move(m));
    }
    case MessageType::Projectiles: {
        ProjectilesMsg m;
        const int count = r.u8();
        if (count > kMaxProjectiles) return std::nullopt;
        m.projectiles.resize((size_t)count);
        for (ProjectilesMsg::Projectile& p : m.projectiles) {
            p.id = r.u16();
            for (Vec3* v : {&p.position, &p.velocity}) v->x = r.f32(), v->y = r.f32(), v->z = r.f32();
            p.look = (ProjectileLook)std::min<int>(r.u8(), (int)ProjectileLook::Count - 1);
        }
        const int shots = r.u8();
        if (shots > kMaxShotNotes) return std::nullopt;
        m.shots.resize((size_t)shots);
        for (ProjectilesMsg::Shot& s : m.shots) {
            s.id = r.u16();
            s.shooter = r.u8();
            s.look = (ProjectileLook)std::min<int>(r.u8(), (int)ProjectileLook::Count - 1);
            for (Vec3* v : {&s.origin, &s.velocity}) v->x = r.f32(), v->y = r.f32(), v->z = r.f32();
        }
        const int ends = r.u8();
        if (ends > kMaxShotNotes) return std::nullopt;
        m.ends.resize((size_t)ends);
        for (ProjectilesMsg::End& e : m.ends) {
            e.id = r.u16();
            e.position.x = r.f32(), e.position.y = r.f32(), e.position.z = r.f32();
            e.impact = (ProjectileImpact)r.u8();
            if (e.impact > ProjectileImpact::Terrain) return std::nullopt;
        }
        return finish<ServerMessage>(r, std::move(m));
    }
    case MessageType::Ground: {
        GroundMsg m;
        m.count = r.u16();
        m.height = r.u16();
        m.state = r.u16();
        const uint32_t pieces = r.u32();
        m.pieces = pieces & 0x7FFFFFFFu, m.noPieces = pieces >> 31 != 0;
        m.skinned = r.u8() != 0;
        m.first = r.u16();
        const int revisions = r.u8();
        if (revisions > kGroundRevisionsPerMsg) return std::nullopt;
        const int bytes = revisions ? r.u8() : 4;
        if (bytes != 1 && bytes != 2 && bytes != 4) return std::nullopt;
        m.revisions.resize((size_t)revisions);
        for (uint32_t& v : m.revisions) v = bytes == 1 ? r.u8() : bytes == 2 ? r.u16() : r.u32();
        if (revisions && !m.first) {
            const int count = r.u8();
            if (count > kGroundStamps) return std::nullopt;
            for (int i = 0; i < count; ++i)
                m.prints.push_back({(int16_t)r.u16(), (int16_t)r.u16(), (int16_t)r.u16(), r.u16(), r.u8()});
        }
        const int chunks = r.u8();
        m.chunks.resize((size_t)chunks);
        for (GroundMsg::Chunk& c : m.chunks) {
            c.index = r.u16();
            c.revision = r.u32();
            if (c.index >= m.count) {
                const size_t bytes = r.u16();
                if (!r.ok() || bytes > PixelGround::kSkinBytes) return std::nullopt;
                c.skins = r.bytes(bytes);
                continue;
            }
            for (std::array<uint64_t, 64>* plane : {&c.rows, &c.cracks}) {
                const uint64_t low = r.u32(), used = low | (uint64_t)r.u32() << 32;
                uint64_t same = used ? r.u32() : 0;
                if (used) same |= (uint64_t)r.u32() << 32;
                for (int row = 0; row < 64; ++row)
                    if (used >> row & same >> row & 1u) (*plane)[(size_t)row] = row ? (*plane)[(size_t)row - 1] : 0;
                    else if (used >> row & 1u) {
                        const uint64_t a = r.u32();
                        (*plane)[(size_t)row] = a | (uint64_t)r.u32() << 32;
                    }
            }
        }
        return finish<ServerMessage>(r, std::move(m));
    }
    case MessageType::GroundPieces: {
        GroundPiecesMsg m;
        m.ground = r.u16();
        const uint32_t state = r.u32();
        m.state = state & 0x7FFFFFFFu, m.none = state >> 31 != 0;
        m.tick = r.u32();
        const int places = r.u8();
        if (places > kMaxGroundPieces) return std::nullopt;
        m.places.resize((size_t)places);
        for (GroundPiecesMsg::Place& p : m.places) p.number = r.u32(), p.right = (int32_t)r.u32(), p.down = (int32_t)r.u32();
        m.parts.resize(r.u8());
        for (GroundPiecesMsg::Part& p : m.parts) {
            p.number = r.u32(), p.index = r.u16(), p.count = r.u16();
            const size_t bytes = r.u16();
            if (!r.ok() || bytes > (size_t)kGroundPieceBytes) return std::nullopt;
            p.bytes = r.bytes(bytes);
        }
        return finish<ServerMessage>(r, std::move(m));
    }
    case MessageType::Props: {
        PropsMsg m;
        const int count = r.u8();
        if (count > kPropsPerMsg) return std::nullopt;
        m.props.resize((size_t)count);
        auto packed = [&](float scale) { return (float)(int16_t)r.u16() / scale; };
        for (PropsMsg::Prop& p : m.props) {
            p.index = r.u16();
            p.position.x = r.f32(), p.position.y = r.f32(), p.position.z = r.f32();
            p.rotation.x = packed(32767.0f), p.rotation.y = packed(32767.0f), p.rotation.z = packed(32767.0f),
            p.rotation.w = packed(32767.0f);
            p.rotation = normalize(p.rotation);
            for (Vec3* v : {&p.velocity, &p.spin}) v->x = packed(100.0f), v->y = packed(100.0f), v->z = packed(100.0f);
        }
        return finish<ServerMessage>(r, std::move(m));
    }
    case MessageType::Screen: {
        ScreenMsg m;
        m.update = r.u16();
        m.part = r.u8();
        const uint8_t parts = r.u8();
        m.parts = parts & 0x7F;
        m.full = (parts & 0x80) != 0;
        if (m.parts < 1 || m.parts > kMaxScreenParts || m.part >= m.parts) return std::nullopt;
        const int count = r.u8();
        if (count > kMaxScreenValues) return std::nullopt;
        m.values.resize((size_t)count);
        for (ScreenMsg::Value& v : m.values) {
            v.name = r.str();
            v.value = r.f32();
        }
        const int lists = r.u8();
        if (lists > kMaxScreenLists) return std::nullopt;
        m.lists.resize((size_t)lists);
        for (ScreenMsg::List& list : m.lists) {
            list.name = r.str();
            list.first = r.u16();
            list.size = r.u16();
            const int entries = r.u16();
            const int entryBytes = r.u8();
            if (list.first + entries > kMaxScreenListEntries || list.size > kMaxScreenListEntries) return std::nullopt;
            if (entryBytes != 1 && entryBytes != 2 && entryBytes != 4) return std::nullopt;
            list.entries.resize((size_t)entries);
            for (float& e : list.entries)
                e = entryBytes == 1 ? (float)r.u8() : entryBytes == 2 ? (float)(int16_t)r.u16() : r.f32();
        }
        return finish<ServerMessage>(r, std::move(m));
    }
    case MessageType::Chat: {
        ChatMsg m;
        m.ackSeq = r.u32();
        m.aiThinking = r.u8() != 0;
        const int count = r.u8();
        if (count > kChatLinesPerMsg) return std::nullopt;
        m.lines.resize((size_t)count);
        for (ChatLine& l : m.lines) {
            l.id = r.u32();
            const uint8_t kind = r.u8();
            if (kind > (uint8_t)ChatLine::Kind::System) return std::nullopt;
            l.kind = (ChatLine::Kind)kind;
            l.from = r.str();
            l.text = r.str();
        }
        return finish<ServerMessage>(r, std::move(m));
    }
    case MessageType::Resources: {
        ResourcesMsg m;
        m.revision = r.u32();
        m.nodeCount = r.u16();
        m.first = r.u16();
        m.end = r.u16();
        const uint16_t taken = r.u16();
        if (m.first > m.end || m.end > m.nodeCount || taken > kResourcesTakenPerMsg) return std::nullopt;
        m.taken.resize(taken);
        for (uint16_t& n : m.taken) n = r.u16();
        const int damaged = r.u8();
        if (damaged > kResourcesDamagedPerMsg) return std::nullopt;
        m.damaged.resize((size_t)damaged);
        for (ResourceField::Damage& d : m.damaged) {
            d.node = r.u16();
            d.hits = r.u8();
        }
        return finish<ServerMessage>(r, std::move(m));
    }
    case MessageType::Monsters: {
        MonstersMsg m;
        m.serverTick = r.u32();
        const int count = r.u8();
        if (count > kMonstersPerMsg) return std::nullopt;
        m.monsters.resize((size_t)count);
        for (MonsterView& v : m.monsters) {
            v.id = r.u16();
            const uint8_t kind = r.u8();
            v.kind = (MonsterKind)(kind & 0x3F);
            v.moving = (kind & 0x80) != 0;
            v.missed = (kind & 0x40) != 0;
            v.feet.x = r.f32();
            v.feet.y = r.f32();
            v.feet.z = r.f32();
            v.yaw = (float)(int8_t)r.u8() / 256.0f * 2.0f * kPi;
            v.health = r.u16();
            v.maxHealth = std::max<uint16_t>(r.u16(), 1);
            v.swings = r.u8();
        }
        return finish<ServerMessage>(r, std::move(m));
    }
    default:
        return std::nullopt;
    }
}

size_t groundChunkBytes(const GroundMsg::Chunk& chunk, int count) {
    if (chunk.index >= count) return 2 + 4 + 2 + chunk.skins.size();
    size_t bytes = 2 + 4;
    for (const auto* plane : {&chunk.rows, &chunk.cracks}) {
        const auto [used, same] = groundRows(*plane);
        bytes += (used ? 16 : 8) + 8 * (size_t)std::popcount(used & ~same);
    }
    return bytes;
}

std::string sanitizeName(std::string_view name, size_t maxBytes) {
    std::string out;
    size_t i = 0;
    while (i < name.size()) {
        auto c = (unsigned char)name[i];
        size_t len = c < 0x80 ? 1 : (c >> 5) == 0x6 ? 2 : (c >> 4) == 0xE ? 3 : (c >> 3) == 0x1E ? 4 : 0;
        if (len == 0 || i + len > name.size()) break; // broken UTF-8: discard the rest
        bool valid = true;
        for (size_t k = 1; k < len; ++k)
            if (((unsigned char)name[i + k] >> 6) != 0x2) valid = false;
        if (!valid) break;
        if (out.size() + len > maxBytes) break;
        if (len > 1 || (c >= 0x20 && c != 0x7F)) out.append(name.substr(i, len));
        i += len;
    }
    // Remove spaces at the edges
    while (!out.empty() && out.back() == ' ') out.pop_back();
    size_t first = out.find_first_not_of(' ');
    return first == std::string::npos ? std::string{} : out.substr(first);
}
