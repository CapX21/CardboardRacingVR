#include "crvr/common/net.h"

#include <iphlpapi.h>
#include <mswsock.h>  // SIO_UDP_CONNRESET

#include <format>

namespace crvr::net {

WinsockSession::WinsockSession() {
    WSADATA data{};
    ok_ = ::WSAStartup(MAKEWORD(2, 2), &data) == 0;
}

WinsockSession::~WinsockSession() {
    if (ok_) ::WSACleanup();
}

std::string lastErrorText(int wsaError) {
    char* msg = nullptr;
    const DWORD n = FormatMessageA(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                                   nullptr, static_cast<DWORD>(wsaError), MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
                                   reinterpret_cast<LPSTR>(&msg), 0, nullptr);
    std::string text = n && msg ? std::string(msg, n) : std::string("error desconocido");
    if (msg) LocalFree(msg);
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r' || text.back() == ' ')) text.pop_back();
    return std::format("{} (WSA {})", text, wsaError);
}

sockaddr_in makeAddr(uint32_t addrHostOrder, uint16_t port) {
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = htonl(addrHostOrder);
    return a;
}

static void setError(std::string* err, const char* what) {
    if (err) *err = std::format("{}: {}", what, lastErrorText(::WSAGetLastError()));
}

std::optional<Socket> makeTcpListener(uint32_t bindAddr, uint16_t port, std::string* err) {
    Socket s(::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
    if (!s.valid()) return setError(err, "socket TCP"), std::nullopt;
    BOOL exclusive = TRUE;  // evita que otro proceso robe el puerto
    ::setsockopt(s.get(), SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&exclusive), sizeof exclusive);
    const sockaddr_in a = makeAddr(bindAddr, port);
    if (::bind(s.get(), reinterpret_cast<const sockaddr*>(&a), sizeof a) != 0) {
        setError(err, std::format("bind TCP {}", port).c_str());
        return std::nullopt;
    }
    if (::listen(s.get(), 4) != 0) return setError(err, "listen"), std::nullopt;
    setNonBlocking(s.get());
    return s;
}

std::optional<Socket> makeUdpSocket(uint32_t bindAddr, uint16_t port, bool allowBroadcast, std::string* err) {
    Socket s(::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP));
    if (!s.valid()) return setError(err, "socket UDP"), std::nullopt;
    BOOL exclusive = TRUE;
    ::setsockopt(s.get(), SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&exclusive), sizeof exclusive);
    if (allowBroadcast) {
        BOOL b = TRUE;
        ::setsockopt(s.get(), SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&b), sizeof b);
    }
    // Sin esto, un ICMP "puerto inalcanzable" hace fallar el siguiente recvfrom con WSAECONNRESET.
    BOOL noReset = FALSE;
    DWORD bytes = 0;
    ::WSAIoctl(s.get(), SIO_UDP_CONNRESET, &noReset, sizeof noReset, nullptr, 0, &bytes, nullptr, nullptr);
    int rcvbuf = 1 << 20;
    ::setsockopt(s.get(), SOL_SOCKET, SO_RCVBUF, reinterpret_cast<const char*>(&rcvbuf), sizeof rcvbuf);
    const sockaddr_in a = makeAddr(bindAddr, port);
    if (::bind(s.get(), reinterpret_cast<const sockaddr*>(&a), sizeof a) != 0) {
        setError(err, std::format("bind UDP {}", port).c_str());
        return std::nullopt;
    }
    setNonBlocking(s.get());
    return s;
}

std::optional<Socket> connectTcp(const std::string& host, uint16_t port, uint32_t timeoutMs, std::string* err) {
    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* res = nullptr;
    if (::getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &res) != 0 || !res) {
        if (err) *err = "no se pudo resolver " + host;
        return std::nullopt;
    }
    Socket s(::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
    if (!s.valid()) {
        ::freeaddrinfo(res);
        return setError(err, "socket"), std::nullopt;
    }
    setNonBlocking(s.get());
    const int rc = ::connect(s.get(), res->ai_addr, static_cast<int>(res->ai_addrlen));
    ::freeaddrinfo(res);
    if (rc != 0 && ::WSAGetLastError() != WSAEWOULDBLOCK) return setError(err, "connect"), std::nullopt;
    fd_set wr, ex;
    FD_ZERO(&wr);
    FD_ZERO(&ex);
    FD_SET(s.get(), &wr);
    FD_SET(s.get(), &ex);
    timeval tv{static_cast<long>(timeoutMs / 1000), static_cast<long>((timeoutMs % 1000) * 1000)};
    if (::select(0, nullptr, &wr, &ex, &tv) <= 0 || FD_ISSET(s.get(), &ex)) {
        if (err) *err = std::format("no se pudo conectar a {}:{}", host, port);
        return std::nullopt;
    }
    setNoDelay(s.get());
    return s;
}

bool setNonBlocking(SOCKET s) {
    u_long mode = 1;
    return ::ioctlsocket(s, FIONBIO, &mode) == 0;
}

bool setNoDelay(SOCKET s) {
    BOOL v = TRUE;
    return ::setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&v), sizeof v) == 0;
}

uint16_t localPort(SOCKET s) {
    sockaddr_in a{};
    int len = sizeof a;
    if (::getsockname(s, reinterpret_cast<sockaddr*>(&a), &len) != 0) return 0;
    return ntohs(a.sin_port);
}

std::string toString(const sockaddr_in& a) {
    char buf[INET_ADDRSTRLEN] = {};
    ::inet_ntop(AF_INET, &a.sin_addr, buf, sizeof buf);
    return std::format("{}:{}", buf, ntohs(a.sin_port));
}

bool isLoopback(const sockaddr_in& a) { return (ntohl(a.sin_addr.s_addr) >> 24) == 127; }

bool sameEndpoint(const sockaddr_in& a, const sockaddr_in& b) {
    return a.sin_addr.s_addr == b.sin_addr.s_addr && a.sin_port == b.sin_port;
}

std::vector<LocalAddress> localIPv4Addresses() {
    std::vector<LocalAddress> out;
    ULONG size = 16 * 1024;
    std::vector<uint8_t> buf(size);
    auto* list = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data());
    ULONG rc = ::GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER,
                                      nullptr, list, &size);
    if (rc == ERROR_BUFFER_OVERFLOW) {
        buf.resize(size);
        list = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data());
        rc = ::GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER,
                                    nullptr, list, &size);
    }
    if (rc != NO_ERROR) return out;
    for (auto* a = list; a; a = a->Next) {
        if (a->OperStatus != IfOperStatusUp || a->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        for (auto* u = a->FirstUnicastAddress; u; u = u->Next) {
            if (u->Address.lpSockaddr->sa_family != AF_INET) continue;
            const auto* sin = reinterpret_cast<const sockaddr_in*>(u->Address.lpSockaddr);
            char ip[INET_ADDRSTRLEN] = {};
            ::inet_ntop(AF_INET, &sin->sin_addr, ip, sizeof ip);
            LocalAddress la;
            la.ip = ip;
            const int n = ::WideCharToMultiByte(CP_UTF8, 0, a->FriendlyName, -1, nullptr, 0, nullptr, nullptr);
            if (n > 1) {
                la.adapter.resize(static_cast<size_t>(n - 1));
                ::WideCharToMultiByte(CP_UTF8, 0, a->FriendlyName, -1, la.adapter.data(), n, nullptr, nullptr);
            }
            la.wireless = a->IfType == IF_TYPE_IEEE80211;
            out.push_back(std::move(la));
        }
    }
    return out;
}

}  // namespace crvr::net
