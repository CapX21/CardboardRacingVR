#pragma once

#include <winsock2.h>
#include <ws2tcpip.h>

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace crvr::net {

// Inicializa Winsock 2.2 durante la vida del objeto.
class WinsockSession {
public:
    WinsockSession();
    ~WinsockSession();
    WinsockSession(const WinsockSession&) = delete;
    WinsockSession& operator=(const WinsockSession&) = delete;
    bool ok() const { return ok_; }

private:
    bool ok_ = false;
};

// Socket RAII (solo movible).
class Socket {
public:
    Socket() = default;
    explicit Socket(SOCKET s) : s_(s) {}
    ~Socket() { close(); }
    Socket(Socket&& o) noexcept : s_(std::exchange(o.s_, INVALID_SOCKET)) {}
    Socket& operator=(Socket&& o) noexcept {
        if (this != &o) {
            close();
            s_ = std::exchange(o.s_, INVALID_SOCKET);
        }
        return *this;
    }
    Socket(const Socket&) = delete;
    Socket& operator=(const Socket&) = delete;

    bool valid() const { return s_ != INVALID_SOCKET; }
    SOCKET get() const { return s_; }
    void close() {
        if (s_ != INVALID_SOCKET) {
            ::closesocket(s_);
            s_ = INVALID_SOCKET;
        }
    }

private:
    SOCKET s_ = INVALID_SOCKET;
};

std::string lastErrorText(int wsaError);

// bindAddr en orden de host (INADDR_LOOPBACK, INADDR_ANY...). port 0 = efímero.
std::optional<Socket> makeTcpListener(uint32_t bindAddr, uint16_t port, std::string* err);
std::optional<Socket> makeUdpSocket(uint32_t bindAddr, uint16_t port, bool allowBroadcast, std::string* err);
std::optional<Socket> connectTcp(const std::string& host, uint16_t port, uint32_t timeoutMs, std::string* err);

bool setNonBlocking(SOCKET s);
bool setNoDelay(SOCKET s);
uint16_t localPort(SOCKET s);

sockaddr_in makeAddr(uint32_t addrHostOrder, uint16_t port);
std::string toString(const sockaddr_in& a);
bool isLoopback(const sockaddr_in& a);
bool sameEndpoint(const sockaddr_in& a, const sockaddr_in& b);

struct LocalAddress {
    std::string ip;
    std::string adapter;
    bool wireless = false;
};
// Direcciones IPv4 activas (sin loopback) de los adaptadores conectados.
std::vector<LocalAddress> localIPv4Addresses();

}  // namespace crvr::net
