#include "net/Socket.h"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <mstcpip.h>
#include <mswsock.h>
#include <iphlpapi.h>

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

#include <fstream>
#include <sstream>

// Map Winsock names to BSD sockets
using SOCKET = int;
constexpr SOCKET INVALID_SOCKET = -1;
constexpr int    SOCKET_ERROR = -1;
static int  closesocket(SOCKET s) { return ::close(s); }
static int  WSAGetLastError() { return errno; }
#endif

#include <algorithm>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cstring>
#include <format>
#include <vector>

#include "core/Log.h"
#include "core/Text.h"

#ifdef _WIN32
NetSystem::NetSystem() {
    WSADATA data;
    if (WSAStartup(MAKEWORD(2, 2), &data) != 0) fatal("WSAStartup failed.");
}

NetSystem::~NetSystem() { WSACleanup(); }
#else
NetSystem::NetSystem() = default;
NetSystem::~NetSystem() = default;
#endif

namespace {

#ifdef _WIN32
using AddressLength = int;
#else
using AddressLength = socklen_t;
#endif

constexpr uint8_t kMappedPrefix[12] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF}; // ::ffff:0:0/96

NetAddress fromSockaddr(const sockaddr_storage& storage) {
    NetAddress a;
    if (storage.ss_family == AF_INET6) {
        const auto& in6 = reinterpret_cast<const sockaddr_in6&>(storage);
        std::memcpy(a.ip.data(), &in6.sin6_addr, 16);
        a.port = ntohs(in6.sin6_port);
    } else if (storage.ss_family == AF_INET) {
        const auto& in4 = reinterpret_cast<const sockaddr_in&>(storage);
        a = NetAddress::fromIPv4(reinterpret_cast<const uint8_t*>(&in4.sin_addr), ntohs(in4.sin_port));
    }
    return a;
}

// Destination for a socket of family ipv6 ? AF_INET6 : AF_INET. Returns 0 if the address does not fit (IPv6
// destination, but the socket can only do IPv4).
AddressLength toSockaddr(const NetAddress& a, bool ipv6, sockaddr_storage& storage) {
    storage = {};
    if (ipv6) {
        auto& in6 = reinterpret_cast<sockaddr_in6&>(storage);
        in6.sin6_family = AF_INET6;
        std::memcpy(&in6.sin6_addr, a.ip.data(), 16);
        in6.sin6_port = htons(a.port);
        return sizeof(sockaddr_in6);
    }
    if (!a.isIPv4()) return 0;
    auto& in4 = reinterpret_cast<sockaddr_in&>(storage);
    in4.sin_family = AF_INET;
    std::memcpy(&in4.sin_addr, a.ip.data() + 12, 4);
    in4.sin_port = htons(a.port);
    return sizeof(sockaddr_in);
}

bool parsePort(std::string_view text, uint16_t& port) {
    unsigned value = 0;
    auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (ec != std::errc{} || end != text.data() + text.size() || value == 0 || value > 65535) return false;
    port = (uint16_t)value;
    return true;
}

std::string ipText(int family, const void* addr) {
    char text[INET6_ADDRSTRLEN] = {};
    inet_ntop(family, addr, text, sizeof text);
    return text;
}

// Public IPv6 unicast address (2000::/3), no private (fc00::/7) or link-local ones
// Addresses of the relay: a private IPv6 prefix nobody has in their network, then the number of the player; port 0,
// which no packet from the network ever has
constexpr uint8_t          kRelayPrefix[8] = {0xFD, 'b', '3', 'd', 'R', 'e', 'l', 'y'};
constexpr std::string_view kRelayText = "relay:";
std::atomic<PacketRelay*>  packetRelay = nullptr;
constexpr int              kRelayWaitMs = 4; // nothing wakes a waiting socket when something comes over the relay

bool isGlobalIPv6(const uint8_t* bytes) { return (bytes[0] & 0xE0) == 0x20; }

// Source address the system would use for packets to the internet (UDP connect sends nothing)
bool outgoingAddress(int family, sockaddr_storage& local) {
    SOCKET s = ::socket(family, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) return false;
    sockaddr_storage target{};
    AddressLength targetLen = 0;
    if (family == AF_INET6) {
        auto& in6 = reinterpret_cast<sockaddr_in6&>(target);
        in6.sin6_family = AF_INET6;
        in6.sin6_port = htons(53);
        inet_pton(AF_INET6, "2001:4860:4860::8888", &in6.sin6_addr);
        targetLen = sizeof in6;
    } else {
        auto& in4 = reinterpret_cast<sockaddr_in&>(target);
        in4.sin_family = AF_INET;
        in4.sin_port = htons(53);
        inet_pton(AF_INET, "8.8.8.8", &in4.sin_addr);
        targetLen = sizeof in4;
    }
    bool ok = false;
    if (connect(s, reinterpret_cast<const sockaddr*>(&target), targetLen) == 0) {
        AddressLength len = sizeof local;
        ok = getsockname(s, reinterpret_cast<sockaddr*>(&local), &len) == 0;
    }
    closesocket(s);
    return ok;
}

// Stable public IPv6 address of the interface through which the internet is reached.
// For outgoing connections the system usually uses a "privacy" address that changes every few hours – but friends and
// router port forwardings need the fixed one.
std::string publicIPv6() {
    sockaddr_storage local{};
    if (!outgoingAddress(AF_INET6, local)) return {};
    const auto* source = reinterpret_cast<const uint8_t*>(&reinterpret_cast<const sockaddr_in6&>(local).sin6_addr);
    if (!isGlobalIPv6(source)) return {};

#ifdef _WIN32
    // Windows does not say directly which address is temporary. But it uses the temporary one as the source address; if
    // the same interface has another public address, that is the fixed one.
    ULONG size = 16 * 1024;
    std::vector<uint8_t> buffer;
    ULONG result = ERROR_BUFFER_OVERFLOW;
    for (int attempt = 0; attempt < 3 && result == ERROR_BUFFER_OVERFLOW; ++attempt) {
        buffer.resize(size);
        result = GetAdaptersAddresses(AF_INET6,
                                      GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER,
                                      nullptr, reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data()), &size);
    }
    if (result != NO_ERROR) return ipText(AF_INET6, source);
    for (auto* adapter = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data()); adapter; adapter = adapter->Next) {
        bool hasSource = false;
        const uint8_t* other = nullptr;
        for (auto* u = adapter->FirstUnicastAddress; u; u = u->Next) {
            if (u->Address.lpSockaddr->sa_family != AF_INET6) continue;
            const auto* bytes =
                reinterpret_cast<const uint8_t*>(&reinterpret_cast<const sockaddr_in6*>(u->Address.lpSockaddr)->sin6_addr);
            if (std::memcmp(bytes, source, 16) == 0) hasSource = true;
            else if (isGlobalIPv6(bytes) && u->DadState == IpDadStatePreferred && !other) other = bytes;
        }
        if (hasSource) return ipText(AF_INET6, other ? other : source);
    }
    return ipText(AF_INET6, source);
#else
    // /proc/net/if_inet6: address (32 hex digits), index, prefix length, scope, flags, interface
    constexpr unsigned kTemporary = 0x01, kDadFailed = 0x08, kDeprecated = 0x20, kTentative = 0x40;
    struct Entry {
        std::array<uint8_t, 16> bytes;
        unsigned                flags;
        std::string             device;
    };
    std::vector<Entry> entries;
    std::ifstream in("/proc/net/if_inet6");
    for (std::string line; std::getline(in, line);) {
        std::istringstream fields(line);
        std::string hex, index, prefix, scope, flags, device;
        if (!(fields >> hex >> index >> prefix >> scope >> flags >> device) || hex.size() != 32) continue;
        Entry e{.flags = (unsigned)std::stoul(flags, nullptr, 16), .device = device};
        for (int i = 0; i < 16; ++i) e.bytes[(size_t)i] = (uint8_t)std::stoul(hex.substr((size_t)i * 2, 2), nullptr, 16);
        entries.push_back(std::move(e));
    }
    auto sourceEntry = std::ranges::find_if(entries, [&](const Entry& e) { return std::memcmp(e.bytes.data(), source, 16) == 0; });
    if (sourceEntry != entries.end()) {
        for (const Entry& e : entries)
            if (e.device == sourceEntry->device && isGlobalIPv6(e.bytes.data()) &&
                !(e.flags & (kTemporary | kDadFailed | kDeprecated | kTentative)))
                return ipText(AF_INET6, e.bytes.data());
    }
    return ipText(AF_INET6, source);
#endif
}

} // namespace

bool NetAddress::isIPv4() const { return std::memcmp(ip.data(), kMappedPrefix, 12) == 0; }

NetAddress NetAddress::fromIPv4(const uint8_t bytes[4], uint16_t port) {
    NetAddress a;
    std::memcpy(a.ip.data(), kMappedPrefix, 12);
    std::memcpy(a.ip.data() + 12, bytes, 4);
    a.port = port;
    return a;
}

NetAddress NetAddress::fromRelay(uint64_t peer) {
    NetAddress a;
    std::memcpy(a.ip.data(), kRelayPrefix, 8);
    for (int i = 0; i < 8; ++i) a.ip[(size_t)(8 + i)] = (uint8_t)(peer >> (56 - 8 * i));
    return a;
}

bool NetAddress::isRelay() const { return port == 0 && std::memcmp(ip.data(), kRelayPrefix, 8) == 0; }

uint64_t NetAddress::relayPeer() const {
    uint64_t peer = 0;
    for (int i = 8; i < 16; ++i) peer = peer << 8 | ip[(size_t)i];
    return peer;
}

void setPacketRelay(PacketRelay* relay) { packetRelay = relay; }

bool NetAddress::isLoopback() const {
    static constexpr std::array<uint8_t, 16> kV6{0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1};
    return ip == kV6 || (isIPv4() && ip[12] == 127); // ::ffff:127.x.x.x
}

bool NetAddress::isLocalNetwork() const {
    if (isLoopback()) return true;
    if (isRelay()) return false; // (a player far away)
    if (!isIPv4()) return (ip[0] == 0xFE && (ip[1] & 0xC0) == 0x80) || (ip[0] & 0xFE) == 0xFC; // fe80::/10, fc00::/7
    const uint8_t a = ip[12], b = ip[13];
    return a == 10 || (a == 172 && b >= 16 && b < 32) || (a == 192 && b == 168) || (a == 169 && b == 254);
}

std::string NetAddress::toString() const {
    if (isRelay()) return std::format("{}{}", kRelayText, relayPeer());
    if (isIPv4()) return std::format("{}:{}", ipText(AF_INET, ip.data() + 12), port);
    return std::format("[{}]:{}", ipText(AF_INET6, ip.data()), port);
}

bool resolveAddress(std::string_view text, uint16_t defaultPort, NetAddress& out, std::string& error) {
    // Ignore spaces at the edges
    while (!text.empty() && text.front() == ' ') text.remove_prefix(1);
    while (!text.empty() && text.back() == ' ') text.remove_suffix(1);
    if (text.empty()) {
        error = trKey("No server address given.");
        return false;
    }

    if (text.starts_with(kRelayText)) {
        const std::string_view number = text.substr(kRelayText.size());
        uint64_t peer = 0;
        const auto [end, problem] = std::from_chars(number.data(), number.data() + number.size(), peer);
        if (problem == std::errc{} && end == number.data() + number.size() && peer != 0 && packetRelay.load()) {
            out = NetAddress::fromRelay(peer);
            return true;
        }
        error = packText("Server \"{}\" not found.", text);
        return false;
    }

    // Split host and port: "[v6]:port", "v6" (several colons, without port), "host:port", "host"
    std::string_view host = text, portText;
    if (text.front() == '[') {
        size_t close = text.find(']');
        if (close == std::string_view::npos || (close + 1 < text.size() && text[close + 1] != ':')) {
            error = packText("Invalid address \"{}\" (IPv6 with a port like this: [2001:db8::1]:{}).", text, defaultPort);
            return false;
        }
        host = text.substr(1, close - 1);
        if (close + 1 < text.size()) portText = text.substr(close + 2);
    } else if (std::ranges::count(text, ':') == 1) {
        size_t colon = text.find(':');
        host = text.substr(0, colon);
        portText = text.substr(colon + 1);
    }
    uint16_t port = defaultPort;
    if (!portText.empty() && !parsePort(portText, port)) {
        error = packText("Invalid port in \"{}\".", text);
        return false;
    }

    const std::string hostName(host);
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_DGRAM;
    // First as a numeric address, otherwise via DNS – then only address families this machine also has towards the
    // outside
    addrinfo* result = nullptr;
    hints.ai_flags = AI_NUMERICHOST;
    if (getaddrinfo(hostName.c_str(), nullptr, &hints, &result) != 0 || !result) {
        result = nullptr;
        hints.ai_flags = AI_ADDRCONFIG;
        if (getaddrinfo(hostName.c_str(), nullptr, &hints, &result) != 0 || !result) {
            error = packText("Server \"{}\" not found.", hostName);
            return false;
        }
    }
    sockaddr_storage storage{};
    std::memcpy(&storage, result->ai_addr, std::min(sizeof storage, (size_t)result->ai_addrlen));
    freeaddrinfo(result);
    out = fromSockaddr(storage);
    out.port = port;
    return true;
}

LocalAddresses localAddresses() {
    LocalAddresses result;
    sockaddr_storage local{};
    if (outgoingAddress(AF_INET, local)) {
        const auto& in4 = reinterpret_cast<const sockaddr_in&>(local);
        if (in4.sin_addr.s_addr != 0) result.ipv4 = ipText(AF_INET, &in4.sin_addr);
    }
    result.ipv6 = publicIPv6();
    return result;
}

// Prefer an IPv6 socket that handles IPv4 too; without IPv6 on the machine plain IPv4
bool UdpSocket::open(uint16_t port, std::string& error) { return openSocket(true, port, error); }

bool UdpSocket::openBroadcast(std::string& error) {
    if (!openSocket(false, 0, error)) return false;
    int on = 1;
    if (setsockopt((SOCKET)socket_, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&on), sizeof on) == 0) return true;
    error = packText("The socket could not be created (error {}).", WSAGetLastError());
    close();
    return false;
}

bool UdpSocket::openSocket(bool ipv6, uint16_t port, std::string& error) {
    close();
    SOCKET s = ipv6 ? ::socket(AF_INET6, SOCK_DGRAM, IPPROTO_UDP) : INVALID_SOCKET;
    if (s != INVALID_SOCKET) {
        int v6only = 0;
        if (setsockopt(s, IPPROTO_IPV6, IPV6_V6ONLY, reinterpret_cast<const char*>(&v6only), sizeof v6only) != 0) {
            closesocket(s);
            s = INVALID_SOCKET;
        }
    }
    if (s == INVALID_SOCKET) {
        ipv6 = false;
        s = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    }
    if (s == INVALID_SOCKET) {
        error = packText("The socket could not be created (error {}).", WSAGetLastError());
        return false;
    }

    sockaddr_storage addr{};
    AddressLength addrLen = 0;
    if (ipv6) {
        auto& in6 = reinterpret_cast<sockaddr_in6&>(addr);
        in6.sin6_family = AF_INET6;
        in6.sin6_addr = in6addr_any;
        in6.sin6_port = htons(port);
        addrLen = sizeof in6;
    } else {
        auto& in4 = reinterpret_cast<sockaddr_in&>(addr);
        in4.sin_family = AF_INET;
        in4.sin_addr.s_addr = htonl(INADDR_ANY);
        in4.sin_port = htons(port);
        addrLen = sizeof in4;
    }
    if (bind(s, reinterpret_cast<const sockaddr*>(&addr), addrLen) == SOCKET_ERROR) {
        int code = WSAGetLastError();
        closesocket(s);
#ifdef _WIN32
        const bool inUse = code == WSAEADDRINUSE;
#else
        const bool inUse = code == EADDRINUSE;
#endif
        error = inUse ? packText("Port {} is already in use (is the server already running?).", port)
                                      : packText("Port {} could not be opened (error {}).", port, code);
        return false;
    }

#ifdef _WIN32
    u_long nonBlocking = 1;
    ioctlsocket(s, FIONBIO, &nonBlocking);

    // Otherwise Windows reports ICMP "port unreachable" as an error on the next recvfrom
    BOOL reportReset = FALSE;
    DWORD bytes = 0;
    WSAIoctl(s, SIO_UDP_CONNRESET, &reportReset, sizeof reportReset, nullptr, 0, &bytes, nullptr, nullptr);
#else
    fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) | O_NONBLOCK);
    fcntl(s, F_SETFD, FD_CLOEXEC);
#endif

    int bufferSize = 1 << 20;
    setsockopt(s, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<const char*>(&bufferSize), sizeof bufferSize);

    // Have the destination address of received IPv6 packets delivered, so answers come from exactly this address
    pktInfo_ = false;
    recvMsg_ = nullptr;
    if (ipv6) {
        int on = 1;
#ifdef _WIN32
        GUID guid = WSAID_WSARECVMSG;
        LPFN_WSARECVMSG recvMsg = nullptr;
        DWORD fnBytes = 0;
        if (WSAIoctl(s, SIO_GET_EXTENSION_FUNCTION_POINTER, &guid, sizeof guid, &recvMsg, sizeof recvMsg, &fnBytes,
                     nullptr, nullptr) == 0 &&
            recvMsg &&
            setsockopt(s, IPPROTO_IPV6, IPV6_PKTINFO, reinterpret_cast<const char*>(&on), sizeof on) == 0) {
            recvMsg_ = reinterpret_cast<void*>(recvMsg);
            pktInfo_ = true;
        }
#else
        pktInfo_ = setsockopt(s, IPPROTO_IPV6, IPV6_RECVPKTINFO, &on, sizeof on) == 0;
#endif
    }

    socket_ = (uintptr_t)s;
    ipv6_ = ipv6;
    return true;
}

void UdpSocket::close() {
    for (const Late& p : late_) sendNow(p.to, p.data, p.hasLocal ? &p.local : nullptr); // (a goodbye held back)
    late_.clear();
    if (socket_ != kInvalid) closesocket((SOCKET)socket_);
    socket_ = kInvalid;
    relayRole_ = RelayRole::None;
}

namespace {
NetTrouble netTrouble;
double steadySeconds() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
} // namespace

void setNetTrouble(const NetTrouble& trouble) { netTrouble = trouble; }

void UdpSocket::send(const NetAddress& to, std::span<const uint8_t> data, const NetAddress* local) const {
    if (!netTrouble.any()) return sendNow(to, data, local);
    if (trouble_.uniform() >= netTrouble.loss)
        late_.push_back({steadySeconds() + (netTrouble.delayMs + netTrouble.jitterMs * trouble_.uniform()) / 1000.0, to,
                         local ? *local : NetAddress{}, local != nullptr, {data.begin(), data.end()}});
    sendDue();
}

void UdpSocket::sendDue() const {
    if (late_.empty()) return;
    const double now = steadySeconds();
    std::erase_if(late_, [&](const Late& p) {
        if (p.due > now) return false;
        sendNow(p.to, p.data, p.hasLocal ? &p.local : nullptr);
        return true;
    });
}

void UdpSocket::sendNow(const NetAddress& to, std::span<const uint8_t> data, const NetAddress* local) const {
    if (socket_ == kInvalid) return;
    if (to.isRelay()) {
        PacketRelay* relay = packetRelay;
        if (relay && relayRole_ != RelayRole::None) relay->send(to.relayPeer(), relayRole_ == RelayRole::Client, data);
        return;
    }
    sockaddr_storage addr{};
    const AddressLength addrLen = toSockaddr(to, ipv6_, addr);
    if (addrLen == 0) return; // IPv6 destination, but this machine has no IPv6

    // With a fixed sender address (IPv6 only; IPv4 machines practically never have several addresses)
    static constexpr std::array<uint8_t, 16> kUnknown{};
    if (local && pktInfo_ && !to.isIPv4() && !local->isIPv4() && local->ip != kUnknown) {
#ifdef _WIN32
        WSABUF buf{(ULONG)data.size(), reinterpret_cast<CHAR*>(const_cast<uint8_t*>(data.data()))};
        alignas(WSACMSGHDR) char control[WSA_CMSG_SPACE(sizeof(IN6_PKTINFO))] = {};
        WSAMSG msg{};
        msg.name = reinterpret_cast<sockaddr*>(&addr);
        msg.namelen = addrLen;
        msg.lpBuffers = &buf;
        msg.dwBufferCount = 1;
        msg.Control = {sizeof control, control};
        WSACMSGHDR* cmsg = WSA_CMSG_FIRSTHDR(&msg);
        cmsg->cmsg_level = IPPROTO_IPV6;
        cmsg->cmsg_type = IPV6_PKTINFO;
        cmsg->cmsg_len = WSA_CMSG_LEN(sizeof(IN6_PKTINFO));
        IN6_PKTINFO info{};
        std::memcpy(&info.ipi6_addr, local->ip.data(), 16);
        std::memcpy(WSA_CMSG_DATA(cmsg), &info, sizeof info);
        DWORD sent = 0;
        if (WSASendMsg((SOCKET)socket_, &msg, 0, &sent, nullptr, nullptr) == 0) return;
#else
        iovec iov{const_cast<uint8_t*>(data.data()), data.size()};
        alignas(cmsghdr) char control[CMSG_SPACE(sizeof(in6_pktinfo))] = {};
        msghdr msg{};
        msg.msg_name = &addr;
        msg.msg_namelen = addrLen;
        msg.msg_iov = &iov;
        msg.msg_iovlen = 1;
        msg.msg_control = control;
        msg.msg_controllen = sizeof control;
        cmsghdr* cmsg = CMSG_FIRSTHDR(&msg);
        cmsg->cmsg_level = IPPROTO_IPV6;
        cmsg->cmsg_type = IPV6_PKTINFO;
        cmsg->cmsg_len = CMSG_LEN(sizeof(in6_pktinfo));
        in6_pktinfo info{};
        std::memcpy(&info.ipi6_addr, local->ip.data(), 16);
        std::memcpy(CMSG_DATA(cmsg), &info, sizeof info);
        if (sendmsg((SOCKET)socket_, &msg, MSG_NOSIGNAL) >= 0) return;
#endif
        // Address gone in the meantime or similar: then just with the one the system chooses
    }

#ifdef _WIN32
    constexpr int kFlags = 0;
#else
    constexpr int kFlags = MSG_NOSIGNAL;
#endif
    sendto((SOCKET)socket_, reinterpret_cast<const char*>(data.data()), (int)data.size(), kFlags,
           reinterpret_cast<const sockaddr*>(&addr), addrLen);
}

int UdpSocket::receiveRelay(NetAddress& from, std::span<uint8_t> buffer) const {
    PacketRelay* relay = packetRelay;
    if (!relay || relayRole_ == RelayRole::None) return -1;
    uint64_t peer = 0;
    const int n = relay->receive(relayRole_ == RelayRole::Server, peer, buffer);
    if (n >= 0) from = NetAddress::fromRelay(peer);
    return n;
}

int UdpSocket::receive(NetAddress& from, std::span<uint8_t> buffer, NetAddress* local) const {
    if (socket_ == kInvalid) return -1;
    sendDue();
    if (local) *local = NetAddress{};
    if (const int n = receiveRelay(from, buffer); n >= 0) return n;
    for (;;) {
        sockaddr_storage addr{};
#ifdef _WIN32
        int n = 0;
        if (pktInfo_) {
            WSABUF buf{(ULONG)buffer.size(), reinterpret_cast<CHAR*>(buffer.data())};
            alignas(WSACMSGHDR) char control[WSA_CMSG_SPACE(sizeof(IN6_PKTINFO)) + 64];
            WSAMSG msg{};
            msg.name = reinterpret_cast<sockaddr*>(&addr);
            msg.namelen = sizeof addr;
            msg.lpBuffers = &buf;
            msg.dwBufferCount = 1;
            msg.Control = {sizeof control, control};
            DWORD received = 0;
            if (reinterpret_cast<LPFN_WSARECVMSG>(recvMsg_)((SOCKET)socket_, &msg, &received, nullptr, nullptr) ==
                SOCKET_ERROR) {
                n = SOCKET_ERROR;
            } else {
                if (msg.dwFlags & MSG_TRUNC) continue; // skip a packet that is too large
                n = (int)received;
                for (WSACMSGHDR* c = WSA_CMSG_FIRSTHDR(&msg); c && local; c = WSA_CMSG_NXTHDR(&msg, c)) {
                    if (c->cmsg_level != IPPROTO_IPV6 || c->cmsg_type != IPV6_PKTINFO) continue;
                    IN6_PKTINFO info;
                    std::memcpy(&info, WSA_CMSG_DATA(c), sizeof info);
                    std::memcpy(local->ip.data(), &info.ipi6_addr, 16);
                }
            }
        } else {
            int addrLen = sizeof addr;
            n = recvfrom((SOCKET)socket_, reinterpret_cast<char*>(buffer.data()), (int)buffer.size(), 0,
                         reinterpret_cast<sockaddr*>(&addr), &addrLen);
        }
        if (n == SOCKET_ERROR) {
            int code = WSAGetLastError();
            if (code == WSAEMSGSIZE || code == WSAECONNRESET) continue; // skip a packet that is too large/rejected
            return -1;                                                   // WSAEWOULDBLOCK: nothing there
        }
#else
        iovec iov{buffer.data(), buffer.size()};
        alignas(cmsghdr) char control[CMSG_SPACE(sizeof(in6_pktinfo)) + 64];
        msghdr msg{};
        msg.msg_name = &addr;
        msg.msg_namelen = sizeof addr;
        msg.msg_iov = &iov;
        msg.msg_iovlen = 1;
        msg.msg_control = control;
        msg.msg_controllen = sizeof control;
        // MSG_TRUNC: returns the real length, so packets that are too large can be detected and skipped
        ssize_t n = recvmsg((SOCKET)socket_, &msg, MSG_TRUNC);
        if (n < 0) {
            if (errno == EINTR || errno == ECONNREFUSED) continue; // skip a rejected packet
            return -1;                                              // EAGAIN: nothing there
        }
        if ((size_t)n > buffer.size()) continue; // skip a packet that is too large
        for (cmsghdr* c = CMSG_FIRSTHDR(&msg); c && local; c = CMSG_NXTHDR(&msg, c)) {
            if (c->cmsg_level != IPPROTO_IPV6 || c->cmsg_type != IPV6_PKTINFO) continue;
            in6_pktinfo info;
            std::memcpy(&info, CMSG_DATA(c), sizeof info);
            std::memcpy(local->ip.data(), &info.ipi6_addr, 16);
        }
#endif
        from = fromSockaddr(addr);
        return (int)n;
    }
}

void UdpSocket::waitReadable(int timeoutMs) const {
    if (socket_ == kInvalid || timeoutMs <= 0) return;
    if (relayRole_ != RelayRole::None && packetRelay.load()) timeoutMs = std::min(timeoutMs, kRelayWaitMs);
    if (!late_.empty()) timeoutMs = 1; // (what is held back has to go out in time)
    fd_set set;
    FD_ZERO(&set);
    FD_SET((SOCKET)socket_, &set);
    timeval tv{.tv_sec = timeoutMs / 1000, .tv_usec = (timeoutMs % 1000) * 1000};
    select((int)socket_ + 1, &set, nullptr, nullptr, &tv); // first parameter is ignored on Windows
}
