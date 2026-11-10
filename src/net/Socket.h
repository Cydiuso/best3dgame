#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>

// Dünne Hülle um Winsock bzw. BSD-Sockets: IPv4-Adressen und ein nicht blockierender UDP-Socket.

constexpr uint16_t kDefaultPort = 27015;

// Hält Winsock initialisiert, solange ein Objekt lebt (Linux: nichts zu tun)
class NetSystem {
public:
    NetSystem();
    ~NetSystem();
    NetSystem(const NetSystem&) = delete;
    NetSystem& operator=(const NetSystem&) = delete;
};

struct NetAddress {
    uint32_t ip = 0;   // Netzwerk-Byte-Reihenfolge
    uint16_t port = 0; // Host-Byte-Reihenfolge

    std::string toString() const;
    bool operator==(const NetAddress&) const = default;
};

// "host", "host:port", "1.2.3.4:5000". Löst Namen per DNS auf (blockiert kurz).
bool resolveAddress(std::string_view text, uint16_t defaultPort, NetAddress& out, std::string& error);

// IPv4-Adresse dieses Rechners im lokalen Netz (die Schnittstelle, über die ins Internet geroutet wird),
// leer wenn unbekannt. Verschickt nichts.
std::string localNetworkAddress();

class UdpSocket {
public:
    UdpSocket() = default;
    ~UdpSocket() { close(); }
    UdpSocket(const UdpSocket&) = delete;
    UdpSocket& operator=(const UdpSocket&) = delete;

    // port = 0: beliebiger freier Port (Client)
    bool open(uint16_t port, std::string& error);
    void close();
    bool isOpen() const { return socket_ != kInvalid; }

    void send(const NetAddress& to, std::span<const uint8_t> data) const;

    // Liefert die Länge des empfangenen Pakets oder -1, wenn gerade nichts anliegt
    int receive(NetAddress& from, std::span<uint8_t> buffer) const;

    // Wartet höchstens timeoutMs, bis ein Paket anliegt
    void waitReadable(int timeoutMs) const;

private:
    static constexpr uintptr_t kInvalid = ~(uintptr_t)0;
    uintptr_t socket_ = kInvalid; // SOCKET bzw. Dateideskriptor
};
