#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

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
    bool openSocket(bool ipv6, uint16_t port, std::string& error);

    static constexpr uintptr_t kInvalid = ~(uintptr_t)0;
    uintptr_t socket_ = kInvalid; // SOCKET or file descriptor
    bool      ipv6_ = false;      // dual-stack socket; false = IPv4 only (no IPv6 on this machine)
    bool      pktInfo_ = false;   // the system reports the destination address of received IPv6 packets
    void*     recvMsg_ = nullptr; // Windows: WSARecvMsg (only reachable via WSAIoctl)
};
