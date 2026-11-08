#include "net/Socket.h"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <mstcpip.h>

#ifndef SIO_UDP_CONNRESET
#define SIO_UDP_CONNRESET _WSAIOW(IOC_VENDOR, 12)
#endif

#include <charconv>
#include <format>

#include "core/Log.h"

NetSystem::NetSystem() {
    WSADATA data;
    if (WSAStartup(MAKEWORD(2, 2), &data) != 0) fatal("WSAStartup fehlgeschlagen.");
}

NetSystem::~NetSystem() { WSACleanup(); }

std::string NetAddress::toString() const {
    in_addr a{};
    a.s_addr = ip;
    char text[INET_ADDRSTRLEN] = {};
    inet_ntop(AF_INET, &a, text, sizeof text);
    return std::format("{}:{}", text, port);
}

bool resolveAddress(std::string_view text, uint16_t defaultPort, NetAddress& out, std::string& error) {
    // Leerzeichen am Rand ignorieren
    while (!text.empty() && text.front() == ' ') text.remove_prefix(1);
    while (!text.empty() && text.back() == ' ') text.remove_suffix(1);
    if (text.empty()) {
        error = "Keine Serveradresse angegeben.";
        return false;
    }

    std::string host(text);
    uint16_t port = defaultPort;
    if (size_t colon = host.rfind(':'); colon != std::string::npos) {
        const char* first = host.data() + colon + 1;
        const char* last = host.data() + host.size();
        unsigned value = 0;
        auto [end, ec] = std::from_chars(first, last, value);
        if (ec != std::errc{} || end != last || value == 0 || value > 65535) {
            error = std::format("Ungültiger Port in \"{}\".", text);
            return false;
        }
        port = (uint16_t)value;
        host.resize(colon);
    }

    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    addrinfo* result = nullptr;
    if (getaddrinfo(host.c_str(), nullptr, &hints, &result) != 0 || !result) {
        error = std::format("Server \"{}\" nicht gefunden.", host);
        return false;
    }
    out.ip = reinterpret_cast<const sockaddr_in*>(result->ai_addr)->sin_addr.s_addr;
    out.port = port;
    freeaddrinfo(result);
    return true;
}

bool UdpSocket::open(uint16_t port, std::string& error) {
    close();
    SOCKET s = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) {
        error = std::format("Socket konnte nicht erzeugt werden (Fehler {}).", WSAGetLastError());
        return false;
    }

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(port);
    if (bind(s, reinterpret_cast<const sockaddr*>(&addr), sizeof addr) == SOCKET_ERROR) {
        int code = WSAGetLastError();
        closesocket(s);
        error = code == WSAEADDRINUSE ? std::format("Port {} ist schon belegt (läuft der Server bereits?).", port)
                                      : std::format("Port {} konnte nicht geöffnet werden (Fehler {}).", port, code);
        return false;
    }

    u_long nonBlocking = 1;
    ioctlsocket(s, FIONBIO, &nonBlocking);

    // Windows meldet ICMP "Port unerreichbar" sonst als Fehler beim nächsten recvfrom
    BOOL reportReset = FALSE;
    DWORD bytes = 0;
    WSAIoctl(s, SIO_UDP_CONNRESET, &reportReset, sizeof reportReset, nullptr, 0, &bytes, nullptr, nullptr);

    int bufferSize = 1 << 20;
    setsockopt(s, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<const char*>(&bufferSize), sizeof bufferSize);

    socket_ = (uintptr_t)s;
    return true;
}

void UdpSocket::close() {
    if (socket_ != kInvalid) closesocket((SOCKET)socket_);
    socket_ = kInvalid;
}

void UdpSocket::send(const NetAddress& to, std::span<const uint8_t> data) const {
    if (socket_ == kInvalid) return;
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = to.ip;
    addr.sin_port = htons(to.port);
    sendto((SOCKET)socket_, reinterpret_cast<const char*>(data.data()), (int)data.size(), 0,
           reinterpret_cast<const sockaddr*>(&addr), sizeof addr);
}

int UdpSocket::receive(NetAddress& from, std::span<uint8_t> buffer) const {
    if (socket_ == kInvalid) return -1;
    for (;;) {
        sockaddr_in addr{};
        int addrLen = sizeof addr;
        int n = recvfrom((SOCKET)socket_, reinterpret_cast<char*>(buffer.data()), (int)buffer.size(), 0,
                         reinterpret_cast<sockaddr*>(&addr), &addrLen);
        if (n == SOCKET_ERROR) {
            int code = WSAGetLastError();
            if (code == WSAEMSGSIZE || code == WSAECONNRESET) continue; // zu großes/abgewiesenes Paket überspringen
            return -1;                                                   // WSAEWOULDBLOCK: nichts da
        }
        from.ip = addr.sin_addr.s_addr;
        from.port = ntohs(addr.sin_port);
        return n;
    }
}

void UdpSocket::waitReadable(int timeoutMs) const {
    if (socket_ == kInvalid || timeoutMs <= 0) return;
    fd_set set;
    FD_ZERO(&set);
    FD_SET((SOCKET)socket_, &set);
    timeval tv{.tv_sec = timeoutMs / 1000, .tv_usec = (timeoutMs % 1000) * 1000};
    select(0, &set, nullptr, nullptr, &tv);
}
