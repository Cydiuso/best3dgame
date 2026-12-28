#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "math/Random.h"

// Thin wrapper around Winsock or BSD sockets: IPv6 and IPv4 addresses and a non-blocking UDP socket.
//
// The socket is "dual-stack": an IPv6 socket that also speaks IPv4. IPv4 addresses are kept internally as IPv4-mapped
// IPv6 (::ffff:a.b.c.d), so every peer has exactly one representation. If the machine has no IPv6 at all, the socket
// falls back to plain IPv4.

constexpr uint16_t kDefaultPort = 8172;

// Keeps Winsock initialized while an object lives (Linux: nothing to do)
class NetSystem {
public:
    NetSystem();
    ~NetSystem();
    NetSystem(const NetSystem&) = delete;
    NetSystem& operator=(const NetSystem&) = delete;
};

struct NetAddress {
    std::array<uint8_t, 16> ip{}; // IPv6 in network byte order; IPv4 as ::ffff:a.b.c.d
    uint16_t                port = 0; // host byte order

    bool isIPv4() const;
    static NetAddress fromIPv4(const uint8_t bytes[4], uint16_t port);

    // A player reached over a service instead of the network (PacketRelay): their number there, as "relay:NUMBER"
    static NetAddress fromRelay(uint64_t peer);
    bool     isRelay() const;
    uint64_t relayPeer() const;

    // "1.2.3.4:8172" or "[2001:db8::1]:8172"
    std::string toString() const;
    bool isLoopback() const;     // this computer
    bool isLocalNetwork() const; // this computer or the own network (private and link-local addresses)
    bool operator==(const NetAddress&) const = default;
};

// "host", "host:port", "1.2.3.4:5000", "2001:db8::1", "[2001:db8::1]:5000".
// Resolves names via DNS (blocks briefly).
bool resolveAddress(std::string_view text, uint16_t defaultPort, NetAddress& out, std::string& error);

// Addresses of this machine under which others can reach it (for display when hosting).
// Empty if there are none. Sends nothing.
struct LocalAddresses {
    std::string ipv4; // in the local network, e.g. "192.168.0.10" (over the internet only with port forwarding)
    std::string ipv6; // public, e.g. "2001:db8::1" (stable address, not a changing privacy address)
};
LocalAddresses localAddresses();

// Tests: a bad connection. What every socket of this program sends arrives late, out of order or not at all (one way:
// give it to both programs, or play alone, for both directions). Set once at the start, before any socket is open.
struct NetTrouble {
    int   delayMs = 0;  // every packet
    int   jitterMs = 0; // up to so much more, different for each
    float loss = 0;     // share of packets that never arrive, 0..1
    bool  any() const { return delayMs > 0 || jitterMs > 0 || loss > 0; }
};
void setNetTrouble(const NetTrouble& trouble);

// Another way for packets than the network: a service such as Steam that passes them on between two players
// (platform/Online.h). A socket sends what goes to a relay address over it and receives what comes that way - server and
// client know no difference. Used by the threads of both. Set it while no socket is open, or for good.
class PacketRelay {
public:
    virtual void send(uint64_t peer, bool toServer, std::span<const uint8_t> data) = 0;
    // Length of the packet or -1 if nothing is pending. asServer: what guests sent to the server of this program
    // (it may also be the guest of another one)
    virtual int  receive(bool asServer, uint64_t& peer, std::span<uint8_t> buffer) = 0;

protected:
    ~PacketRelay() = default;
};
void setPacketRelay(PacketRelay* relay);
enum class RelayRole : uint8_t { None, Server, Client };

class UdpSocket {
public:
    UdpSocket() = default;
    ~UdpSocket() { close(); }
    UdpSocket(const UdpSocket&) = delete;
    UdpSocket& operator=(const UdpSocket&) = delete;

    // port = 0: any free port (client). Listens on IPv6 and IPv4.
    bool open(uint16_t port, std::string& error);
    // Any free port, IPv4 only, and packets may go to 255.255.255.255: everybody in the own network
    bool openBroadcast(std::string& error);
    void close();
    // Also take part in what comes over the relay, as one of its two sides (until close)
    void useRelay(RelayRole role) { relayRole_ = role; }
    bool isOpen() const { return socket_ != kInvalid; }

    // local: own sender address (from receive). Without it the system picks one – with IPv6 often a temporary privacy
    // address, not the one the peer wrote to. The client or its router firewall discards answers from it.
    void send(const NetAddress& to, std::span<const uint8_t> data, const NetAddress* local = nullptr) const;

    // Returns the length of the received packet or -1 if nothing is pending.
    // local (optional): own address the packet went to (port 0); all 0 if unknown (e.g. IPv4).
    int receive(NetAddress& from, std::span<uint8_t> buffer, NetAddress* local = nullptr) const;

    // Waits at most timeoutMs until a packet is pending
    void waitReadable(int timeoutMs) const;

private:
    int  receiveRelay(NetAddress& from, std::span<uint8_t> buffer) const;
    bool openSocket(bool ipv6, uint16_t port, std::string& error);
    void sendNow(const NetAddress& to, std::span<const uint8_t> data, const NetAddress* local) const;
    void sendDue() const; // what setNetTrouble held back until now

    struct Late {
        double               due = 0; // s (steady clock)
        NetAddress           to, local;
        bool                 hasLocal = false;
        std::vector<uint8_t> data;
    };
    mutable std::vector<Late> late_;
    mutable Random            trouble_{0x7E57u};

    static constexpr uintptr_t kInvalid = ~(uintptr_t)0;
    uintptr_t socket_ = kInvalid; // SOCKET or file descriptor
    bool      ipv6_ = false;      // dual-stack socket; false = IPv4 only (no IPv6 on this machine)
    RelayRole relayRole_ = RelayRole::None;
    bool      pktInfo_ = false;   // the system reports the destination address of received IPv6 packets
    void*     recvMsg_ = nullptr; // Windows: WSARecvMsg (only reachable via WSAIoctl)
};
