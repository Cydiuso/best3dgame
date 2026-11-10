#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

// Dünne Hülle um Winsock bzw. BSD-Sockets: IPv6- und IPv4-Adressen und ein nicht blockierender UDP-Socket.
//
// Der Socket ist "Dual-Stack": ein IPv6-Socket, der auch IPv4 spricht. IPv4-Adressen werden dabei intern als
// IPv4-mapped IPv6 (::ffff:a.b.c.d) geführt, so hat jede Gegenstelle genau eine Darstellung. Gibt es auf dem
// Rechner gar kein IPv6, fällt der Socket auf reines IPv4 zurück.

constexpr uint16_t kDefaultPort = 8172;

// Hält Winsock initialisiert, solange ein Objekt lebt (Linux: nichts zu tun)
class NetSystem {
public:
    NetSystem();
    ~NetSystem();
    NetSystem(const NetSystem&) = delete;
    NetSystem& operator=(const NetSystem&) = delete;
};

struct NetAddress {
    std::array<uint8_t, 16> ip{}; // IPv6 in Netzwerk-Byte-Reihenfolge; IPv4 als ::ffff:a.b.c.d
    uint16_t                port = 0; // Host-Byte-Reihenfolge

    bool isIPv4() const;
    static NetAddress fromIPv4(const uint8_t bytes[4], uint16_t port);

    // "1.2.3.4:8172" bzw. "[2001:db8::1]:8172"
    std::string toString() const;
    bool operator==(const NetAddress&) const = default;
};

// "host", "host:port", "1.2.3.4:5000", "2001:db8::1", "[2001:db8::1]:5000".
// Löst Namen per DNS auf (blockiert kurz).
bool resolveAddress(std::string_view text, uint16_t defaultPort, NetAddress& out, std::string& error);

// Adressen dieses Rechners, unter denen ihn andere erreichen können (zum Anzeigen beim Hosten).
// Leer, wenn es keine gibt. Verschickt nichts.
struct LocalAddresses {
    std::string ipv4; // im lokalen Netz, z. B. "192.168.0.10" (über das Internet nur mit Port-Weiterleitung)
    std::string ipv6; // öffentlich, z. B. "2001:db8::1" (stabile Adresse, keine wechselnde Privacy-Adresse)
};
LocalAddresses localAddresses();

class UdpSocket {
public:
    UdpSocket() = default;
    ~UdpSocket() { close(); }
    UdpSocket(const UdpSocket&) = delete;
    UdpSocket& operator=(const UdpSocket&) = delete;

    // port = 0: beliebiger freier Port (Client). Lauscht auf IPv6 und IPv4.
    bool open(uint16_t port, std::string& error);
    void close();
    bool isOpen() const { return socket_ != kInvalid; }

    // local: eigene Absenderadresse (aus receive). Ohne sie wählt das System eine – bei IPv6 oft eine
    // temporäre Privacy-Adresse, nicht die, an die die Gegenstelle geschrieben hat. Deren Antworten
    // verwirft der Client bzw. seine Router-Firewall.
    void send(const NetAddress& to, std::span<const uint8_t> data, const NetAddress* local = nullptr) const;

    // Liefert die Länge des empfangenen Pakets oder -1, wenn gerade nichts anliegt.
    // local (optional): eigene Adresse, an die das Paket ging (Port 0); alles 0, wenn unbekannt (z. B. IPv4).
    int receive(NetAddress& from, std::span<uint8_t> buffer, NetAddress* local = nullptr) const;

    // Wartet höchstens timeoutMs, bis ein Paket anliegt
    void waitReadable(int timeoutMs) const;

private:
    static constexpr uintptr_t kInvalid = ~(uintptr_t)0;
    uintptr_t socket_ = kInvalid; // SOCKET bzw. Dateideskriptor
    bool      ipv6_ = false;      // Dual-Stack-Socket; false = nur IPv4 (kein IPv6 auf diesem Rechner)
    bool      pktInfo_ = false;   // System meldet die Zieladresse empfangener IPv6-Pakete
    void*     recvMsg_ = nullptr; // Windows: WSARecvMsg (nur über WSAIoctl erreichbar)
};
