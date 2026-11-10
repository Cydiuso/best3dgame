#include "net/Socket.h"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <mstcpip.h>

#ifndef SIO_UDP_CONNRESET
#define SIO_UDP_CONNRESET _WSAIOW(IOC_VENDOR, 12)
#endif
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

// Winsock-Namen auf BSD-Sockets abbilden
using SOCKET = int;
constexpr SOCKET INVALID_SOCKET = -1;
constexpr int    SOCKET_ERROR = -1;
static int  closesocket(SOCKET s) { return ::close(s); }
static int  WSAGetLastError() { return errno; }
#endif

#include <charconv>
#include <format>

#include "core/Log.h"

#ifdef _WIN32
NetSystem::NetSystem() {
    WSADATA data;
    if (WSAStartup(MAKEWORD(2, 2), &data) != 0) fatal("WSAStartup fehlgeschlagen.");
}

NetSystem::~NetSystem() { WSACleanup(); }
#else
NetSystem::NetSystem() = default;
NetSystem::~NetSystem() = default;
#endif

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

std::string localNetworkAddress() {
    SOCKET s = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) return {};
    // connect() bei UDP legt nur das Ziel fest; danach steht in getsockname die Adresse der passenden Schnittstelle
    sockaddr_in target{};
    target.sin_family = AF_INET;
    target.sin_port = htons(53);
    inet_pton(AF_INET, "8.8.8.8", &target.sin_addr);
    std::string result;
    if (connect(s, reinterpret_cast<const sockaddr*>(&target), sizeof target) == 0) {
        sockaddr_in local{};
#ifdef _WIN32
        int len = sizeof local;
#else
        socklen_t len = sizeof local;
#endif
        if (getsockname(s, reinterpret_cast<sockaddr*>(&local), &len) == 0 && local.sin_addr.s_addr != 0) {
            char text[INET_ADDRSTRLEN] = {};
            inet_ntop(AF_INET, &local.sin_addr, text, sizeof text);
            result = text;
        }
    }
    closesocket(s);
    return result;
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
#ifdef _WIN32
        const bool inUse = code == WSAEADDRINUSE;
#else
        const bool inUse = code == EADDRINUSE;
#endif
        error = inUse ? std::format("Port {} ist schon belegt (läuft der Server bereits?).", port)
                                      : std::format("Port {} konnte nicht geöffnet werden (Fehler {}).", port, code);
        return false;
    }

#ifdef _WIN32
    u_long nonBlocking = 1;
    ioctlsocket(s, FIONBIO, &nonBlocking);

    // Windows meldet ICMP "Port unerreichbar" sonst als Fehler beim nächsten recvfrom
    BOOL reportReset = FALSE;
    DWORD bytes = 0;
    WSAIoctl(s, SIO_UDP_CONNRESET, &reportReset, sizeof reportReset, nullptr, 0, &bytes, nullptr, nullptr);
#else
    fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) | O_NONBLOCK);
    fcntl(s, F_SETFD, FD_CLOEXEC);
#endif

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
#ifdef _WIN32
    constexpr int kFlags = 0;
#else
    constexpr int kFlags = MSG_NOSIGNAL;
#endif
    sendto((SOCKET)socket_, reinterpret_cast<const char*>(data.data()), (int)data.size(), kFlags,
           reinterpret_cast<const sockaddr*>(&addr), sizeof addr);
}

int UdpSocket::receive(NetAddress& from, std::span<uint8_t> buffer) const {
    if (socket_ == kInvalid) return -1;
    for (;;) {
        sockaddr_in addr{};
#ifdef _WIN32
        int addrLen = sizeof addr;
        int n = recvfrom((SOCKET)socket_, reinterpret_cast<char*>(buffer.data()), (int)buffer.size(), 0,
                         reinterpret_cast<sockaddr*>(&addr), &addrLen);
        if (n == SOCKET_ERROR) {
            int code = WSAGetLastError();
            if (code == WSAEMSGSIZE || code == WSAECONNRESET) continue; // zu großes/abgewiesenes Paket überspringen
            return -1;                                                   // WSAEWOULDBLOCK: nichts da
        }
#else
        socklen_t addrLen = sizeof addr;
        // MSG_TRUNC: liefert die echte Länge, so lassen sich zu große Pakete erkennen und überspringen
        ssize_t n = recvfrom((SOCKET)socket_, buffer.data(), buffer.size(), MSG_TRUNC,
                             reinterpret_cast<sockaddr*>(&addr), &addrLen);
        if (n < 0) {
            if (errno == EINTR || errno == ECONNREFUSED) continue; // abgewiesenes Paket überspringen
            return -1;                                              // EAGAIN: nichts da
        }
        if ((size_t)n > buffer.size()) continue; // zu großes Paket überspringen
#endif
        from.ip = addr.sin_addr.s_addr;
        from.port = ntohs(addr.sin_port);
        return (int)n;
    }
}

void UdpSocket::waitReadable(int timeoutMs) const {
    if (socket_ == kInvalid || timeoutMs <= 0) return;
    fd_set set;
    FD_ZERO(&set);
    FD_SET((SOCKET)socket_, &set);
    timeval tv{.tv_sec = timeoutMs / 1000, .tv_usec = (timeoutMs % 1000) * 1000};
    select((int)socket_ + 1, &set, nullptr, nullptr, &tv); // erster Parameter wird unter Windows ignoriert
}
