#include "crvr/host/host_server.h"

#include <windows.h>

#include <atomic>
#include <format>
#include <fstream>
#include <map>
#include <mutex>
#include <thread>

#include "crvr/common/clock.h"
#include "crvr/common/log.h"
#include "crvr/common/net.h"
#include "crvr/common/paths.h"
#include "crvr/host/pairing_store.h"

namespace crvr::host {

const char* stateName(SessionState s) {
    switch (s) {
        case SessionState::Stopped: return "Detenido";
        case SessionState::Listening: return "Esperando al teléfono";
        case SessionState::AwaitingPairing: return "Esperando confirmación de emparejamiento";
        case SessionState::Connected: return "Conectado";
    }
    return "?";
}

namespace {

struct TcpConn {
    net::Socket sock;
    sockaddr_in peer{};
    proto::StreamDecoder decoder{proto::kMaxControlPayload};
    std::vector<uint8_t> out;
    uint32_t txSeq = 0;
    uint64_t lastRecvNs = 0;
    bool bound = false;
    bool closeAfterFlush = false;

    bool active() const { return sock.valid(); }
    void reset() {
        sock.close();
        peer = {};
        decoder.reset();
        out.clear();
        txSeq = 0;
        lastRecvNs = 0;
        bound = false;
        closeAfterFlush = false;
    }
};

}  // namespace

std::string paramText(const proto::SetParam& p) {
    switch (p.valueType) {
        case proto::SetParam::ValueType::Number: return std::format("{:g}", p.number);
        case proto::SetParam::ValueType::String: return p.text;
        case proto::SetParam::ValueType::Bool: return p.flag ? "sí" : "no";
    }
    return {};
}

struct HostServer::Impl {
    explicit Impl(HostConfig c) : cfg(std::move(c)), pairing(cfg.pairingFile) {}

    HostConfig cfg;
    PairingStore pairing;
    TrackingCallback callback;

    std::thread thread;
    std::atomic<bool> stopFlag{false};
    std::atomic<bool> runningFlag{false};
    std::unique_ptr<net::WinsockSession> wsa;

    // --- Solo hilo de red ---
    net::Socket controlListen, trackingListen, trackingUdp, discoveryUdp, videoListen;
    TcpConn control, trackingTcp, videoTcp;
    uint64_t lastKeyframeRequestNs = 0;

    // --- Canal de vídeo: el hilo de red lo abre/cierra; el hilo de vídeo escribe (videoMtx) ---
    std::function<void()> keyframeCb;
    mutable std::mutex videoMtx;
    SOCKET videoSock = INVALID_SOCKET;  // copia del socket de videoTcp mientras está enlazado
    uint32_t videoSeq = 0;
    std::vector<uint8_t> videoBuf;
    std::atomic<bool> videoBroken{false};
    bool udpBound = false;
    sockaddr_in udpPeer{};
    uint32_t udpTxSeq = 0, discoveryTxSeq = 0;
    uint64_t lastKeepaliveNs = 0, lastPingNs = 0;
    uint64_t lastPhoneActivityNs = 0;  // cualquier tráfico del teléfono (control o tracking)
    uint32_t pingId = 0;
    proto::Id128 pendingDeviceId{};
    std::vector<uint8_t> rxBuf = std::vector<uint8_t>(64 * 1024);

    // --- Compartido (mtx) ---
    mutable std::mutex mtx;
    HostSnapshot snap;
    TrackingStats stats;
    ClockSync clock;
    std::map<std::string, proto::SetParam> phoneParams;
    uint64_t lastTrackingRecvNs = 0;

    std::mutex cmdMtx;
    std::vector<std::function<void()>> cmds;

    mutable std::mutex recMtx;
    std::ofstream rec;
    std::filesystem::path recPath;
    uint64_t recCount = 0;

    // ------------------------------------------------------------------------------------------
    void post(std::function<void()> f) {
        std::lock_guard lock(cmdMtx);
        cmds.push_back(std::move(f));
    }

    void runCommands() {
        std::vector<std::function<void()>> local;
        {
            std::lock_guard lock(cmdMtx);
            local.swap(cmds);
        }
        for (auto& f : local) f();
    }

    SessionState state() const {
        std::lock_guard lock(mtx);
        return snap.state;
    }

    void setState(SessionState s) {
        std::lock_guard lock(mtx);
        if (snap.state != s) logInfo("Estado: {}", stateName(s));
        snap.state = s;
    }

    void setError(const std::string& e) {
        std::lock_guard lock(mtx);
        snap.lastError = e;
    }

    // ------------------------------------------------------------------------------------------
    bool openSockets(std::string* err) {
        const uint32_t bindAddr = cfg.mode == LinkMode::Usb ? INADDR_LOOPBACK : INADDR_ANY;
        auto cl = net::makeTcpListener(bindAddr, cfg.controlPort, err);
        if (!cl) return false;
        auto tl = net::makeTcpListener(bindAddr, cfg.trackingPort, err);
        if (!tl) return false;
        const uint16_t trackPort = net::localPort(tl->get());
        auto tu = net::makeUdpSocket(bindAddr, trackPort, false, err);
        if (!tu) return false;
        auto vl = net::makeTcpListener(bindAddr, cfg.videoPort, err);
        if (!vl) return false;
        controlListen = std::move(*cl);
        trackingListen = std::move(*tl);
        trackingUdp = std::move(*tu);
        videoListen = std::move(*vl);

        uint16_t discPort = 0;
        if (cfg.mode == LinkMode::Wifi && cfg.enableDiscovery) {
            std::string derr;
            auto du = net::makeUdpSocket(INADDR_ANY, cfg.discoveryPort, true, &derr);
            if (du) {
                discoveryUdp = std::move(*du);
                discPort = net::localPort(discoveryUdp.get());
            } else {
                logWarn("Descubrimiento desactivado: {}", derr);
            }
        }
        std::lock_guard lock(mtx);
        snap.controlPort = net::localPort(controlListen.get());
        snap.trackingPort = trackPort;
        snap.videoPort = net::localPort(videoListen.get());
        snap.discoveryPort = discPort;
        return true;
    }

    void closeAllSockets() {
        dropVideo("servidor detenido");
        control.reset();
        trackingTcp.reset();
        controlListen.close();
        trackingListen.close();
        trackingUdp.close();
        discoveryUdp.close();
        videoListen.close();
        udpBound = false;
    }

    // ------------------------------------------------------------------------------------------
    // Vídeo
    void dropVideo(const std::string& reason) {
        bool had = false;
        {
            std::lock_guard lock(videoMtx);
            had = videoTcp.active();
            videoSock = INVALID_SOCKET;
            videoTcp.reset();
            videoBroken = false;
        }
        std::lock_guard lock(mtx);
        if (had) logInfo("Canal de vídeo cerrado: {}", reason);
        snap.videoBound = false;
        snap.videoPeer.clear();
        snap.streamConfigSent = false;
    }

    // Escribe todo el bloque en el socket de vídeo (no bloqueante) esperando con select. Requiere videoMtx.
    bool videoWriteLocked(const uint8_t* data, size_t n, uint64_t timeoutNs) {
        if (videoSock == INVALID_SOCKET) return false;
        const uint64_t deadline = nowNs() + timeoutNs;
        size_t off = 0;
        while (off < n) {
            const int chunk = static_cast<int>(std::min<size_t>(n - off, 1u << 20));
            const int r = ::send(videoSock, reinterpret_cast<const char*>(data + off), chunk, 0);
            if (r > 0) {
                off += static_cast<size_t>(r);
                continue;
            }
            if (::WSAGetLastError() != WSAEWOULDBLOCK) return false;
            const uint64_t now = nowNs();
            if (now >= deadline) return false;
            fd_set wr;
            FD_ZERO(&wr);
            FD_SET(videoSock, &wr);
            const uint64_t left = deadline - now;
            timeval tv{static_cast<long>(left / 1'000'000'000ull), static_cast<long>((left % 1'000'000'000ull) / 1000)};
            if (::select(0, nullptr, &wr, nullptr, &tv) <= 0) return false;
        }
        return true;
    }

    template <class M>
    bool sendVideoMessage(const M& m) {
        std::lock_guard lock(videoMtx);
        const auto bytes = proto::encode(m, videoSeq++);
        const bool ok = videoWriteLocked(bytes.data(), bytes.size(), 200'000'000ull);
        if (!ok) videoBroken = true;
        return ok;
    }

    void trySendStreamConfig() {
        std::optional<proto::StreamConfig> cfgToSend;
        {
            std::lock_guard lock(mtx);
            if (snap.state != SessionState::Connected || !snap.videoBound || !snap.streamConfig || snap.streamConfigSent) return;
            cfgToSend = snap.streamConfig;
            snap.streamConfigSent = true;
            snap.streamAck.reset();
        }
        sendControl(*cfgToSend);
        logInfo("STREAM_CONFIG {} enviado: códec {}, {}x{} @ {} fps, {} kbps", cfgToSend->configId,
                static_cast<int>(cfgToSend->codec), cfgToSend->streamWidth, cfgToSend->streamHeight, cfgToSend->fps,
                cfgToSend->bitrateKbps);
        if (keyframeCb) keyframeCb();
    }

    void acceptVideo() {
        sockaddr_in peer{};
        int len = sizeof peer;
        const SOCKET s = ::accept(videoListen.get(), reinterpret_cast<sockaddr*>(&peer), &len);
        if (s == INVALID_SOCKET) return;
        if (videoTcp.active()) dropVideo("reemplazado por una conexión nueva");
        net::setNonBlocking(s);
        net::setNoDelay(s);
        int sndbuf = 4 * 1024 * 1024;
        ::setsockopt(s, SOL_SOCKET, SO_SNDBUF, reinterpret_cast<const char*>(&sndbuf), sizeof sndbuf);
        std::lock_guard lock(videoMtx);
        videoTcp.reset();
        videoTcp.sock = net::Socket(s);
        videoTcp.peer = peer;
        videoTcp.lastRecvNs = nowNs();
        logInfo("Conexión de vídeo TCP desde {}", net::toString(peer));
    }

    void handleVideo(const proto::Header& h, const std::vector<uint8_t>& payload) {
        if (h.type != proto::MsgType::ChannelBind) return;
        const auto m = proto::decode<proto::ChannelBind>(payload);
        uint32_t sid = 0;
        SessionState st = SessionState::Stopped;
        {
            std::lock_guard lock(mtx);
            sid = snap.sessionId;
            st = snap.state;
        }
        if (!m || m->channel != proto::Channel::Video || m->sessionId != sid || st != SessionState::Connected) {
            logWarn("CHANNEL_BIND de vídeo rechazado desde {}", net::toString(videoTcp.peer));
            dropVideo("CHANNEL_BIND no válido");
            return;
        }
        {
            std::lock_guard lock(videoMtx);
            videoTcp.bound = true;
            videoSock = videoTcp.sock.get();
            videoSeq = 0;
            videoBroken = false;
        }
        sendVideoMessage(proto::ChannelBindAck{sid, proto::Channel::Video});
        {
            std::lock_guard lock(mtx);
            snap.videoBound = true;
            snap.videoPeer = net::toString(videoTcp.peer);
            snap.streamConfigSent = false;
        }
        logInfo("Canal de vídeo enlazado por TCP desde {}", net::toString(videoTcp.peer));
        trySendStreamConfig();
    }

    // ------------------------------------------------------------------------------------------
    void flush(TcpConn& c) {
        while (c.active() && !c.out.empty()) {
            const int r = ::send(c.sock.get(), reinterpret_cast<const char*>(c.out.data()), static_cast<int>(c.out.size()), 0);
            if (r > 0) {
                c.out.erase(c.out.begin(), c.out.begin() + r);
            } else {
                if (::WSAGetLastError() == WSAEWOULDBLOCK) return;
                if (&c == &control) {
                    closeSession("error al enviar por control");
                } else {
                    dropTrackingTcp("error al enviar por tracking");
                }
                return;
            }
        }
        if (c.active() && c.out.empty() && c.closeAfterFlush) {
            if (&c == &control) closeSession("sesión cerrada");
            else dropTrackingTcp("cerrado");
        }
    }

    template <class M>
    void sendControl(const M& m) {
        if (!control.active()) return;
        auto bytes = proto::encode(m, control.txSeq++);
        control.out.insert(control.out.end(), bytes.begin(), bytes.end());
        flush(control);
    }

    template <class M>
    void sendTracking(const M& m) {
        if (trackingTcp.active() && trackingTcp.bound) {
            auto bytes = proto::encode(m, trackingTcp.txSeq++);
            trackingTcp.out.insert(trackingTcp.out.end(), bytes.begin(), bytes.end());
            flush(trackingTcp);
        } else if (udpBound) {
            auto bytes = proto::encode(m, udpTxSeq++);
            ::sendto(trackingUdp.get(), reinterpret_cast<const char*>(bytes.data()), static_cast<int>(bytes.size()), 0,
                     reinterpret_cast<const sockaddr*>(&udpPeer), sizeof udpPeer);
        }
    }

    template <class M>
    void sendTrackingTo(bool udp, const sockaddr_in& to, TcpConn* tcp, const M& m) {
        if (udp) {
            auto bytes = proto::encode(m, udpTxSeq++);
            ::sendto(trackingUdp.get(), reinterpret_cast<const char*>(bytes.data()), static_cast<int>(bytes.size()), 0,
                     reinterpret_cast<const sockaddr*>(&to), sizeof to);
        } else if (tcp && tcp->active()) {
            auto bytes = proto::encode(m, tcp->txSeq++);
            tcp->out.insert(tcp->out.end(), bytes.begin(), bytes.end());
            flush(*tcp);
        }
    }

    // ------------------------------------------------------------------------------------------
    void closeSession(const std::string& reason) {
        const bool had = control.active() || trackingTcp.active() || udpBound;
        dropVideo(reason);
        control.reset();
        trackingTcp.reset();
        udpBound = false;
        {
            std::lock_guard lock(mtx);
            snap.controlPeer.clear();
            snap.sessionId = 0;
            snap.pairingPending = false;
            snap.pairingCode = 0;
            snap.trackingBound = false;
            snap.trackingPeer.clear();
        }
        if (had) logInfo("Sesión terminada: {}", reason);
        setState(SessionState::Listening);
    }

    void dropTrackingTcp(const std::string& reason) {
        if (!trackingTcp.active()) return;
        logInfo("Canal de tracking TCP cerrado: {}", reason);
        trackingTcp.reset();
        std::lock_guard lock(mtx);
        if (!udpBound) {
            snap.trackingBound = false;
            snap.trackingPeer.clear();
        }
    }

    // ------------------------------------------------------------------------------------------
    void acceptControl() {
        sockaddr_in peer{};
        int len = sizeof peer;
        const SOCKET s = ::accept(controlListen.get(), reinterpret_cast<sockaddr*>(&peer), &len);
        if (s == INVALID_SOCKET) return;
        net::Socket sock(s);
        net::setNonBlocking(s);
        net::setNoDelay(s);

        const uint64_t now = nowNs();
        const bool busy = control.active() && state() == SessionState::Connected &&
                          now - control.lastRecvNs < 1'500'000'000ull;
        if (busy) {
            proto::HelloAck ack;
            ack.result = proto::HelloResult::Busy;
            ack.hostId = cfg.hostId;
            ack.hostName = cfg.hostName;
            const auto bytes = proto::encode(ack, 0);
            ::send(s, reinterpret_cast<const char*>(bytes.data()), static_cast<int>(bytes.size()), 0);
            logWarn("Conexión de {} rechazada: ya hay una sesión activa", net::toString(peer));
            return;
        }
        if (control.active()) closeSession("reemplazada por una conexión nueva");
        control.reset();
        control.sock = std::move(sock);
        control.peer = peer;
        control.lastRecvNs = now;
        lastPhoneActivityNs = now;
        {
            std::lock_guard lock(mtx);
            snap.controlPeer = net::toString(peer);
        }
        logInfo("Conexión de control desde {}", net::toString(peer));
    }

    void acceptTracking() {
        sockaddr_in peer{};
        int len = sizeof peer;
        const SOCKET s = ::accept(trackingListen.get(), reinterpret_cast<sockaddr*>(&peer), &len);
        if (s == INVALID_SOCKET) return;
        if (trackingTcp.active()) dropTrackingTcp("reemplazado por una conexión nueva");
        trackingTcp.reset();
        trackingTcp.sock = net::Socket(s);
        net::setNonBlocking(s);
        net::setNoDelay(s);
        trackingTcp.peer = peer;
        trackingTcp.lastRecvNs = nowNs();
        logInfo("Conexión de tracking TCP desde {}", net::toString(peer));
    }

    enum class ConnKind { Control, Tracking, Video };

    void dropConn(ConnKind k, const std::string& reason) {
        switch (k) {
            case ConnKind::Control: closeSession(reason); break;
            case ConnKind::Tracking: dropTrackingTcp(reason); break;
            case ConnKind::Video: dropVideo(reason); break;
        }
    }

    // Lee todo lo disponible; procesa los mensajes de cada bloque con su instante de recepción.
    void readTcp(TcpConn& c, ConnKind kind) {
        for (;;) {
            if (!c.active()) return;
            const int r = ::recv(c.sock.get(), reinterpret_cast<char*>(rxBuf.data()), static_cast<int>(rxBuf.size()), 0);
            if (r > 0) {
                const uint64_t recvNs = nowNs();
                c.lastRecvNs = recvNs;
                if (kind == ConnKind::Control || c.bound) lastPhoneActivityNs = recvNs;
                c.decoder.feed(rxBuf.data(), static_cast<size_t>(r));
                proto::Header h;
                std::vector<uint8_t> payload;
                for (;;) {
                    const auto res = c.decoder.next(h, payload);
                    if (res == proto::StreamDecoder::Result::NeedMore) break;
                    if (res == proto::StreamDecoder::Result::Error) {
                        dropConn(kind, "datos no válidos");
                        return;
                    }
                    switch (kind) {
                        case ConnKind::Control: handleControl(h, payload, recvNs); break;
                        case ConnKind::Tracking: handleTracking(h, payload, recvNs, false, c.peer, &c); break;
                        case ConnKind::Video: handleVideo(h, payload); break;
                    }
                    if (!c.active()) return;
                }
                continue;
            }
            if (r == 0) {
                dropConn(kind, "el teléfono cerró la conexión");
                return;
            }
            const int e = ::WSAGetLastError();
            if (e == WSAEWOULDBLOCK) return;
            dropConn(kind, net::lastErrorText(e));
            return;
        }
    }

    void readTrackingUdp() {
        for (;;) {
            sockaddr_in from{};
            int flen = sizeof from;
            const int r = ::recvfrom(trackingUdp.get(), reinterpret_cast<char*>(rxBuf.data()), static_cast<int>(rxBuf.size()),
                                     0, reinterpret_cast<sockaddr*>(&from), &flen);
            if (r <= 0) return;
            const uint64_t recvNs = nowNs();
            const auto dg = proto::parseDatagram({rxBuf.data(), static_cast<size_t>(r)});
            if (!dg) continue;
            std::vector<uint8_t> payload(dg->payload.begin(), dg->payload.end());
            handleTracking(dg->header, payload, recvNs, true, from, nullptr);
        }
    }

    void readDiscovery() {
        for (;;) {
            sockaddr_in from{};
            int flen = sizeof from;
            const int r = ::recvfrom(discoveryUdp.get(), reinterpret_cast<char*>(rxBuf.data()), static_cast<int>(rxBuf.size()),
                                     0, reinterpret_cast<sockaddr*>(&from), &flen);
            if (r <= 0) return;
            const auto dg = proto::parseDatagram({rxBuf.data(), static_cast<size_t>(r)});
            if (!dg || dg->header.type != proto::MsgType::Discover) continue;
            const auto d = proto::decode<proto::Discover>(dg->payload);
            if (!d) continue;
            proto::Announce a;
            a.hostId = cfg.hostId;
            a.hostName = cfg.hostName;
            {
                std::lock_guard lock(mtx);
                a.controlPort = snap.controlPort;
                a.trackingPort = snap.trackingPort;
            }
            a.videoPort = proto::kPortVideo;
            a.pairingRequired = 1;
            const auto bytes = proto::encode(a, discoveryTxSeq++);
            ::sendto(discoveryUdp.get(), reinterpret_cast<const char*>(bytes.data()), static_cast<int>(bytes.size()), 0,
                     reinterpret_cast<const sockaddr*>(&from), sizeof from);
            logInfo("Descubrimiento: respuesta a '{}' en {}", d->deviceName, net::toString(from));
        }
    }

    // ------------------------------------------------------------------------------------------
    void handleControl(const proto::Header& h, const std::vector<uint8_t>& payload, uint64_t recvNs) {
        using proto::MsgType;
        switch (h.type) {
            case MsgType::Hello: onHello(payload); break;
            case MsgType::Keepalive: break;
            case MsgType::PhoneStats: {
                if (auto m = proto::decode<proto::PhoneStats>(payload)) {
                    std::lock_guard lock(mtx);
                    snap.phoneStats = *m;
                    snap.hasPhoneStats = true;
                }
                break;
            }
            case MsgType::SetParam: {
                if (auto m = proto::decode<proto::SetParam>(payload)) {
                    std::lock_guard lock(mtx);
                    phoneParams[m->key] = *m;
                }
                break;
            }
            case MsgType::Recenter: logInfo("Recentrado desde el teléfono"); break;
            case MsgType::StreamConfigAck: {
                if (auto m = proto::decode<proto::StreamConfigAck>(payload)) {
                    {
                        std::lock_guard lock(mtx);
                        snap.streamAck = *m;
                    }
                    if (m->result == 0) logInfo("El teléfono aceptó STREAM_CONFIG {}", m->configId);
                    else logWarn("El teléfono rechazó STREAM_CONFIG {} ({}): {}", m->configId, m->result, m->message);
                }
                break;
            }
            case MsgType::RequestKeyframe: {
                // Máximo uno cada 100 ms (PROTOCOL.md §6).
                if (recvNs - lastKeyframeRequestNs >= 100'000'000ull) {
                    lastKeyframeRequestNs = recvNs;
                    {
                        std::lock_guard lock(mtx);
                        ++snap.keyframeRequests;
                    }
                    if (keyframeCb) keyframeCb();
                }
                break;
            }
            case MsgType::Bye: {
                const auto m = proto::decode<proto::Bye>(payload);
                closeSession(m ? "el teléfono se desconectó: " + m->message : "el teléfono se desconectó");
                break;
            }
            case MsgType::Ping: {
                if (auto m = proto::decode<proto::Ping>(payload)) sendControl(proto::Pong{m->t0, m->pingId, recvNs, nowNs()});
                break;
            }
            case MsgType::Pong: {
                if (auto m = proto::decode<proto::Pong>(payload)) {
                    std::lock_guard lock(mtx);
                    clock.addSample(m->t0, m->t1, m->t2, recvNs);
                }
                break;
            }
            default: break;
        }
    }

    void onHello(const std::vector<uint8_t>& payload) {
        const auto hello = proto::decode<proto::Hello>(payload);
        if (!hello) {
            closeSession("HELLO no válido");
            return;
        }
        proto::HelloAck ack;
        ack.hostId = cfg.hostId;
        ack.hostName = cfg.hostName;
        if (hello->protocolVersion != proto::kVersion) {
            ack.result = proto::HelloResult::VersionMismatch;
            logWarn("Versión de protocolo incompatible: {}", hello->protocolVersion);
            sendControl(ack);
            control.closeAfterFlush = true;
            flush(control);
            return;
        }
        const bool loopback = net::isLoopback(control.peer);
        const bool needsPairing = (!loopback || cfg.requirePairingForLoopback) &&
                                  !pairing.isTrusted(hello->deviceId, hello->pairingToken);
        const uint32_t sessionId = randomU32() | 1u;
        ack.sessionId = sessionId;
        {
            std::lock_guard lock(mtx);
            snap.hello = *hello;
            snap.helloValid = true;
            snap.sessionId = sessionId;
            snap.sessionStartNs = nowNs();
            snap.hasTracking = false;
            snap.hasPhoneStats = false;
            snap.trackingBound = false;
            snap.trackingPeer.clear();
            stats.reset();
            clock.reset();
            phoneParams.clear();
            lastTrackingRecvNs = 0;
        }
        logInfo("HELLO de {} (app {}, transporte {}, pantalla {}x{}, sensores 0x{:02x}, máx. {} Hz)", hello->deviceModel,
                hello->appVersion, static_cast<int>(hello->transport), hello->displayWidthPx, hello->displayHeightPx,
                hello->sensorFlags, hello->maxSensorRateHz);
        if (needsPairing) {
            const uint16_t code = static_cast<uint16_t>(1000 + randomU32() % 9000);
            ack.result = proto::HelloResult::PairingRequired;
            ack.pairingCode = code;
            pendingDeviceId = hello->deviceId;
            {
                std::lock_guard lock(mtx);
                snap.pairingPending = true;
                snap.pairingCode = code;
            }
            sendControl(ack);
            setState(SessionState::AwaitingPairing);
            logInfo("Emparejamiento solicitado por {} (código {})", hello->deviceModel, code);
        } else {
            ack.result = proto::HelloResult::Accepted;
            sendControl(ack);
            setState(SessionState::Connected);
        }
    }

    void handleTracking(const proto::Header& h, const std::vector<uint8_t>& payload, uint64_t recvNs, bool udp,
                        const sockaddr_in& from, TcpConn* tcp) {
        using proto::MsgType;
        switch (h.type) {
            case MsgType::ChannelBind: {
                const auto m = proto::decode<proto::ChannelBind>(payload);
                uint32_t sid = 0;
                SessionState st = SessionState::Stopped;
                {
                    std::lock_guard lock(mtx);
                    sid = snap.sessionId;
                    st = snap.state;
                }
                if (!m || m->channel != proto::Channel::Tracking || m->sessionId != sid || st != SessionState::Connected) {
                    logWarn("CHANNEL_BIND rechazado desde {}", net::toString(from));
                    if (!udp && tcp) dropTrackingTcp("CHANNEL_BIND no válido");
                    return;
                }
                if (udp) {
                    udpBound = true;
                    udpPeer = from;
                } else if (tcp) {
                    tcp->bound = true;
                }
                {
                    std::lock_guard lock(mtx);
                    snap.trackingBound = true;
                    snap.trackingOverUdp = udp;
                    snap.trackingPeer = net::toString(from);
                }
                sendTrackingTo(udp, from, tcp, proto::ChannelBindAck{sid, proto::Channel::Tracking});
                lastPingNs = 0;  // sincronizar reloj enseguida
                logInfo("Canal de tracking enlazado por {} desde {}", udp ? "UDP" : "TCP", net::toString(from));
                break;
            }
            case MsgType::Tracking: {
                const bool bound = udp ? (udpBound && net::sameEndpoint(from, udpPeer)) : (tcp && tcp->bound);
                if (!bound) return;
                lastPhoneActivityNs = recvNs;
                if (auto t = proto::decode<proto::Tracking>(payload)) onTracking(h.seq, *t, recvNs, udp);
                break;
            }
            case MsgType::Ping: {
                if (auto m = proto::decode<proto::Ping>(payload))
                    sendTrackingTo(udp, from, tcp, proto::Pong{m->t0, m->pingId, recvNs, nowNs()});
                break;
            }
            case MsgType::Pong: {
                if (auto m = proto::decode<proto::Pong>(payload)) {
                    std::lock_guard lock(mtx);
                    clock.addSample(m->t0, m->t1, m->t2, recvNs);
                }
                break;
            }
            default: break;
        }
    }

    void onTracking(uint32_t seq, const proto::Tracking& t, uint64_t recvNs, bool udp) {
        std::optional<uint64_t> samplePc;
        std::optional<double> latencyMs;
        {
            std::lock_guard lock(mtx);
            const auto cs = clock.state();
            if (cs.valid) {
                samplePc = clock.phoneToPc(t.sampleTimeNs);
                latencyMs = static_cast<double>(static_cast<int64_t>(recvNs) - static_cast<int64_t>(*samplePc)) / 1e6;
            }
            stats.onPacket(seq, udp, recvNs, t.sampleTimeNs, latencyMs);
            snap.lastTracking = t;
            snap.hasTracking = true;
            lastTrackingRecvNs = recvNs;
        }
        if (callback) callback(t, recvNs, samplePc);
        std::lock_guard lock(recMtx);
        if (rec.is_open()) {
            rec << recvNs << ',' << t.sampleTimeNs << ',' << (samplePc ? std::to_string(*samplePc) : std::string()) << ','
                << (latencyMs ? std::format("{:.3f}", *latencyMs) : std::string()) << ',' << seq << ','
                << t.orientation[0] << ',' << t.orientation[1] << ',' << t.orientation[2] << ',' << t.orientation[3] << ','
                << t.angularVelocity[0] << ',' << t.angularVelocity[1] << ',' << t.angularVelocity[2] << ',' << t.flags << ','
                << t.sampleRateHz << '\n';
            if (++recCount % 200 == 0) rec.flush();
        }
    }

    // ------------------------------------------------------------------------------------------
    void timers(uint64_t now) {
        const SessionState st = state();
        if ((st == SessionState::Connected || st == SessionState::AwaitingPairing) && control.active()) {
            if (now - lastKeepaliveNs >= static_cast<uint64_t>(cfg.keepaliveIntervalMs) * 1'000'000ull) {
                lastKeepaliveNs = now;
                sendControl(proto::Keepalive{});
            }
            const uint64_t lastActivity = std::max(control.lastRecvNs, lastPhoneActivityNs);
            if (control.active() && now > lastActivity &&
                now - lastActivity > static_cast<uint64_t>(cfg.sessionTimeoutMs) * 1'000'000ull) {
                closeSession("tiempo de espera agotado (sin datos del teléfono)");
            }
        }
        const bool trackingReady = (trackingTcp.active() && trackingTcp.bound) || udpBound;
        if (trackingReady && now - lastPingNs >= static_cast<uint64_t>(cfg.pingIntervalMs) * 1'000'000ull) {
            lastPingNs = now;
            sendTracking(proto::Ping{nowNs(), ++pingId});
        }
        std::lock_guard lock(mtx);
        stats.tick(now);
    }

    void loop() {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
        while (!stopFlag.load()) {
            runCommands();
            fd_set rd, wr;
            FD_ZERO(&rd);
            FD_ZERO(&wr);
            auto addRead = [&](const net::Socket& s) {
                if (s.valid()) FD_SET(s.get(), &rd);
            };
            addRead(controlListen);
            addRead(trackingListen);
            addRead(trackingUdp);
            addRead(discoveryUdp);
            addRead(control.sock);
            addRead(trackingTcp.sock);
            addRead(videoListen);
            addRead(videoTcp.sock);
            if (control.active() && !control.out.empty()) FD_SET(control.sock.get(), &wr);
            if (trackingTcp.active() && !trackingTcp.out.empty()) FD_SET(trackingTcp.sock.get(), &wr);
            timeval tv{0, 5000};
            const int n = ::select(0, &rd, &wr, nullptr, &tv);
            if (n > 0) {
                // Primero las conexiones existentes; después los accept (que pueden reemplazarlas).
                if (control.active() && FD_ISSET(control.sock.get(), &rd)) readTcp(control, ConnKind::Control);
                if (trackingTcp.active() && FD_ISSET(trackingTcp.sock.get(), &rd)) readTcp(trackingTcp, ConnKind::Tracking);
                if (videoTcp.active() && FD_ISSET(videoTcp.sock.get(), &rd)) readTcp(videoTcp, ConnKind::Video);
                if (trackingUdp.valid() && FD_ISSET(trackingUdp.get(), &rd)) readTrackingUdp();
                if (discoveryUdp.valid() && FD_ISSET(discoveryUdp.get(), &rd)) readDiscovery();
                if (control.active() && FD_ISSET(control.sock.get(), &wr)) flush(control);
                if (trackingTcp.active() && FD_ISSET(trackingTcp.sock.get(), &wr)) flush(trackingTcp);
                if (controlListen.valid() && FD_ISSET(controlListen.get(), &rd)) acceptControl();
                if (trackingListen.valid() && FD_ISSET(trackingListen.get(), &rd)) acceptTracking();
                if (videoListen.valid() && FD_ISSET(videoListen.get(), &rd)) acceptVideo();
            } else if (n < 0) {
                Sleep(1);
            }
            if (videoBroken.load()) dropVideo("error al enviar vídeo");
            timers(nowNs());
        }
        // Despedida educada antes de cerrar.
        if (control.active()) {
            proto::Bye bye;
            bye.message = "el PC detuvo el servidor";
            const auto bytes = proto::encode(bye, control.txSeq++);
            ::send(control.sock.get(), reinterpret_cast<const char*>(bytes.data()), static_cast<int>(bytes.size()), 0);
        }
        closeAllSockets();
    }
};

// ------------------------------------------------------------------------------------------------
HostServer::HostServer(HostConfig cfg) : impl_(std::make_unique<Impl>(std::move(cfg))) {}

HostServer::~HostServer() { stop(); }

const HostConfig& HostServer::config() const { return impl_->cfg; }

bool HostServer::running() const { return impl_->runningFlag.load(); }

bool HostServer::start(std::string* err) {
    auto& d = *impl_;
    if (d.runningFlag) return true;
    d.wsa = std::make_unique<net::WinsockSession>();
    if (!d.wsa->ok()) {
        if (err) *err = "no se pudo inicializar Winsock";
        return false;
    }
    std::string e;
    if (!d.openSockets(&e)) {
        d.closeAllSockets();
        d.setError(e);
        if (err) *err = e;
        logError("No se pudo iniciar el servidor: {}", e);
        return false;
    }
    {
        std::lock_guard lock(d.mtx);
        d.snap = HostSnapshot{};
        d.snap.mode = d.cfg.mode;
        d.snap.controlPort = net::localPort(d.controlListen.get());
        d.snap.trackingPort = net::localPort(d.trackingListen.get());
        d.snap.videoPort = net::localPort(d.videoListen.get());
        d.snap.discoveryPort = d.discoveryUdp.valid() ? net::localPort(d.discoveryUdp.get()) : 0;
        d.snap.state = SessionState::Listening;
    }
    logInfo("Servidor escuchando ({}) en control {} / tracking {} / vídeo {}{}",
            d.cfg.mode == LinkMode::Usb ? "USB, 127.0.0.1" : "Wi-Fi", d.snap.controlPort, d.snap.trackingPort, d.snap.videoPort,
            d.snap.discoveryPort ? std::format(" / descubrimiento {}", d.snap.discoveryPort) : std::string());
    d.stopFlag = false;
    d.runningFlag = true;
    d.thread = std::thread([&d] { d.loop(); });
    return true;
}

void HostServer::stop() {
    auto& d = *impl_;
    if (!d.runningFlag) return;
    d.stopFlag = true;
    if (d.thread.joinable()) d.thread.join();
    d.runningFlag = false;
    stopRecording();
    {
        std::lock_guard lock(d.mtx);
        d.snap.state = SessionState::Stopped;
        d.snap.trackingBound = false;
        d.snap.pairingPending = false;
    }
    d.wsa.reset();
    logInfo("Servidor detenido");
}

HostSnapshot HostServer::snapshot() const {
    const auto& d = *impl_;
    HostSnapshot s;
    {
        std::lock_guard lock(d.mtx);
        s = d.snap;
        s.stats = d.stats.snapshot();
        s.clock = d.clock.state();
        for (const auto& [k, v] : d.phoneParams) s.phoneParams.push_back(v);
        s.lastTrackingAgeMs = d.lastTrackingRecvNs ? (nowNs() - d.lastTrackingRecvNs) / 1'000'000ull : 0;
    }
    std::lock_guard lock(d.recMtx);
    s.recording = d.rec.is_open();
    s.recordingPath = d.recPath.string();
    s.recordedSamples = d.recCount;
    return s;
}

void HostServer::sendRecenter(uint8_t mode) {
    impl_->post([this, mode] {
        if (impl_->state() == SessionState::Connected) impl_->sendControl(proto::Recenter{mode});
    });
}

void HostServer::sendParam(const proto::SetParam& p) {
    impl_->post([this, p] {
        if (impl_->state() == SessionState::Connected) impl_->sendControl(p);
    });
}

void HostServer::respondPairing(bool accept) {
    impl_->post([this, accept] {
        auto& d = *impl_;
        if (d.state() != SessionState::AwaitingPairing) return;
        {
            std::lock_guard lock(d.mtx);
            d.snap.pairingPending = false;
        }
        if (accept) {
            const proto::Id128 token = randomId128();
            d.pairing.add(d.pendingDeviceId, token);
            d.sendControl(proto::PairConfirm{1, token});
            d.setState(SessionState::Connected);
            logInfo("Emparejamiento aceptado");
        } else {
            d.sendControl(proto::PairConfirm{0, {}});
            proto::Bye bye;
            bye.message = "emparejamiento rechazado en el PC";
            d.sendControl(bye);
            d.control.closeAfterFlush = true;
            d.flush(d.control);
            logInfo("Emparejamiento rechazado");
        }
    });
}

void HostServer::disconnectClient(const std::string& reason) {
    impl_->post([this, reason] {
        auto& d = *impl_;
        if (!d.control.active()) return;
        proto::Bye bye;
        bye.message = reason;
        d.sendControl(bye);
        d.control.closeAfterFlush = true;
        d.flush(d.control);
    });
}

void HostServer::setTrackingCallback(TrackingCallback cb) { impl_->callback = std::move(cb); }

void HostServer::setStreamConfig(std::optional<proto::StreamConfig> cfg) {
    impl_->post([this, cfg] {
        auto& d = *impl_;
        {
            std::lock_guard lock(d.mtx);
            d.snap.streamConfig = cfg;
            d.snap.streamConfigSent = false;
            d.snap.streamAck.reset();
        }
        d.trySendStreamConfig();
    });
}

void HostServer::setKeyframeCallback(std::function<void()> cb) { impl_->keyframeCb = std::move(cb); }

bool HostServer::sendVideoFrame(const proto::VideoFrameHeader& h, std::span<const uint8_t> bitstream) {
    auto& d = *impl_;
    std::lock_guard lock(d.videoMtx);
    if (d.videoSock == INVALID_SOCKET || d.videoBroken.load()) return false;
    const size_t payload = proto::kVideoFrameHeaderSize + bitstream.size();
    if (payload > proto::kMaxVideoPayload) {
        std::lock_guard l2(d.mtx);
        ++d.snap.videoSendFailures;
        return false;
    }
    proto::Writer w;
    w.reserve(proto::kHeaderSize + payload);
    proto::writeHeader(w, proto::MsgType::VideoFrame, 0, d.videoSeq++, static_cast<uint32_t>(payload));
    h.write(w);
    auto bytes = w.take();
    bytes.insert(bytes.end(), bitstream.begin(), bitstream.end());
    const bool ok = d.videoWriteLocked(bytes.data(), bytes.size(), 250'000'000ull);
    std::lock_guard l2(d.mtx);
    if (ok) {
        ++d.snap.videoFramesSent;
        d.snap.videoBytesSent += bytes.size();
    } else {
        ++d.snap.videoSendFailures;
        d.videoBroken = true;
    }
    return ok;
}

bool HostServer::videoReady() const {
    std::lock_guard lock(impl_->videoMtx);
    return impl_->videoSock != INVALID_SOCKET && !impl_->videoBroken.load();
}

bool HostServer::latestPose(proto::Tracking& t, uint64_t& samplePcNs) const {
    const auto& d = *impl_;
    std::lock_guard lock(d.mtx);
    if (!d.snap.hasTracking || d.snap.state != SessionState::Connected) return false;
    t = d.snap.lastTracking;
    samplePcNs = d.clock.state().valid ? d.clock.phoneToPc(t.sampleTimeNs) : 0;
    return true;
}

std::optional<uint64_t> HostServer::pcToPhone(uint64_t pcNs) const {
    const auto& d = *impl_;
    std::lock_guard lock(d.mtx);
    if (!d.clock.state().valid) return std::nullopt;
    return d.clock.pcToPhone(pcNs);
}

bool HostServer::startRecording(const std::filesystem::path& csv, std::string* err) {
    auto& d = *impl_;
    std::lock_guard lock(d.recMtx);
    if (d.rec.is_open()) d.rec.close();
    std::error_code ec;
    std::filesystem::create_directories(csv.parent_path(), ec);
    d.rec.open(csv, std::ios::trunc);
    if (!d.rec.is_open()) {
        if (err) *err = "no se pudo crear " + csv.string();
        return false;
    }
    d.rec << "recv_pc_ns,sample_phone_ns,sample_pc_ns,latency_ms,seq,qx,qy,qz,qw,wx,wy,wz,flags,rate_hz\n";
    d.recPath = csv;
    d.recCount = 0;
    logInfo("Grabando tracking en {}", csv.string());
    return true;
}

void HostServer::stopRecording() {
    auto& d = *impl_;
    std::lock_guard lock(d.recMtx);
    if (d.rec.is_open()) {
        d.rec.flush();
        d.rec.close();
        logInfo("Grabación terminada: {} muestras", d.recCount);
    }
}

}  // namespace crvr::host
