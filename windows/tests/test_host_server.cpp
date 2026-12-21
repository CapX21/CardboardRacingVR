// Prueba de integración del servidor con un "teléfono simulado" por loopback (sin red externa ni firewall).
#include <doctest.h>

#include <chrono>
#include <functional>
#include <thread>

#include "crvr/common/clock.h"
#include "crvr/common/net.h"
#include "crvr/common/quat.h"
#include "crvr/host/host_server.h"

using namespace crvr;
using namespace std::chrono_literals;

namespace {

constexpr int64_t kPhoneOffsetNs = 5'000'000'000;  // reloj del teléfono simulado: 5 s por delante del PC
uint64_t phoneNow() { return static_cast<uint64_t>(static_cast<int64_t>(nowNs()) + kPhoneOffsetNs); }

using Handler = std::function<void(const proto::Header&, const std::vector<uint8_t>&)>;

struct FakeTcp {
    net::Socket s;
    proto::StreamDecoder dec;
    uint32_t seq = 0;

    template <class M>
    bool send(const M& m) {
        const auto b = proto::encode(m, seq++);
        size_t off = 0;
        while (off < b.size()) {
            const int r = ::send(s.get(), reinterpret_cast<const char*>(b.data() + off), static_cast<int>(b.size() - off), 0);
            if (r > 0) {
                off += static_cast<size_t>(r);
            } else if (::WSAGetLastError() == WSAEWOULDBLOCK) {
                std::this_thread::sleep_for(1ms);
            } else {
                return false;  // conexión cerrada por el servidor
            }
        }
        return true;
    }

    // Procesa lo disponible durante hasta timeoutMs (0 = un único sondeo sin espera);
    // para en cuanto stop() devuelve true.
    bool pump(int timeoutMs, const Handler& h, const std::function<bool()>& stop = {}) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
        uint8_t buf[4096];
        do {
            fd_set rd;
            FD_ZERO(&rd);
            FD_SET(s.get(), &rd);
            timeval tv{0, timeoutMs == 0 ? 0 : 1000};
            if (::select(0, &rd, nullptr, nullptr, &tv) > 0) {
                const int r = ::recv(s.get(), reinterpret_cast<char*>(buf), sizeof buf, 0);
                if (r <= 0) return false;
                dec.feed(buf, static_cast<size_t>(r));
                proto::Header hd;
                std::vector<uint8_t> p;
                while (dec.next(hd, p) == proto::StreamDecoder::Result::Message) h(hd, p);
            }
            if (stop && stop()) return true;
        } while (std::chrono::steady_clock::now() < deadline);
        return stop ? stop() : true;
    }
};

FakeTcp connectTo(uint16_t port) {
    std::string err;
    auto s = net::connectTcp("127.0.0.1", port, 2000, &err);
    REQUIRE_MESSAGE(s.has_value(), err);
    return FakeTcp{std::move(*s), proto::StreamDecoder{}, 0};
}

proto::Hello fakeHello(proto::Transport t, const proto::Id128& token = {}) {
    proto::Hello h;
    h.deviceId[0] = 0x42;
    h.transport = t;
    h.sensorFlags = proto::kSensorGyro | proto::kSensorAccel | proto::kSensorGameRotationVector;
    h.deviceModel = "TelefonoSimulado";
    h.appVersion = "test";
    h.displayWidthPx = 2340;
    h.displayHeightPx = 1080;
    h.maxSensorRateHz = 416;
    h.pairingToken = token;
    return h;
}

template <class M>
std::optional<M> waitMessage(FakeTcp& c, int timeoutMs, const Handler& others = {}) {
    std::optional<M> got;
    c.pump(timeoutMs,
           [&](const proto::Header& h, const std::vector<uint8_t>& p) {
               if (h.type == M::kType && !got) got = proto::decode<M>(p);
               else if (others) others(h, p);
           },
           [&] { return got.has_value(); });
    return got;
}

bool waitUntil(const std::function<bool()>& cond, int timeoutMs) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (std::chrono::steady_clock::now() < deadline) {
        if (cond()) return true;
        std::this_thread::sleep_for(5ms);
    }
    return cond();
}

host::HostConfig testConfig() {
    host::HostConfig cfg;
    cfg.mode = host::LinkMode::Usb;  // solo 127.0.0.1
    cfg.controlPort = 0;
    cfg.trackingPort = 0;
    cfg.videoPort = 0;
    cfg.pingIntervalMs = 20;
    cfg.hostName = "PC de prueba";
    return cfg;
}

proto::Tracking sampleAt(int i) {
    proto::Tracking t;
    t.sampleTimeNs = phoneNow() - 2'000'000;  // la muestra se tomó 2 ms antes de enviarse
    const Quat q = Quat::fromAxisAngle({0, 1, 0}, static_cast<float>(i) * 0.01f);
    t.orientation = {q.x, q.y, q.z, q.w};
    t.angularVelocity = {0, 1.0f, 0};
    t.flags = proto::kTrackingValid;
    t.sampleRateHz = 400;
    return t;
}

}  // namespace

TEST_CASE("Sesión USB: HELLO, tracking por TCP, sincronización de reloj, comandos y BYE") {
    net::WinsockSession wsa;
    REQUIRE(wsa.ok());
    host::HostServer server(testConfig());
    std::string err;
    REQUIRE_MESSAGE(server.start(&err), err);
    const auto s0 = server.snapshot();
    REQUIRE(s0.controlPort != 0);
    REQUIRE(s0.trackingPort != 0);

    auto ctl = connectTo(s0.controlPort);
    ctl.send(fakeHello(proto::Transport::UsbAdb));
    const auto ack = waitMessage<proto::HelloAck>(ctl, 2000);
    REQUIRE(ack);
    CHECK(ack->result == proto::HelloResult::Accepted);
    CHECK(ack->sessionId != 0);
    CHECK(ack->hostName == "PC de prueba");

    auto trk = connectTo(s0.trackingPort);
    trk.send(proto::ChannelBind{ack->sessionId, proto::Channel::Tracking});
    const auto bindAck = waitMessage<proto::ChannelBindAck>(trk, 2000);
    REQUIRE(bindAck);
    CHECK(bindAck->sessionId == ack->sessionId);

    // El teléfono simulado responde a los PING del PC con su propio reloj.
    const Handler answerPings = [&](const proto::Header& h, const std::vector<uint8_t>& p) {
        if (h.type == proto::MsgType::Ping) {
            const auto ping = proto::decode<proto::Ping>(p);
            if (ping) trk.send(proto::Pong{ping->t0, ping->pingId, phoneNow(), phoneNow()});
        }
    };
    // ~0,5 s de muestras a ritmo de ~400 Hz (2,5 ms), atendiendo PING entre medias.
    constexpr int kSamples = 200;
    proto::Tracking last;
    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < kSamples; ++i) {
        last = sampleAt(i);
        REQUIRE(trk.send(last));
        const auto next = t0 + std::chrono::microseconds(2500 * (i + 1));
        do {
            trk.pump(0, answerPings);
        } while (std::chrono::steady_clock::now() < next);
    }
    REQUIRE(waitUntil([&] { return server.snapshot().stats.packets == kSamples; }, 3000));

    const auto s = server.snapshot();
    CHECK(s.state == host::SessionState::Connected);
    CHECK(s.helloValid);
    CHECK(s.hello.deviceModel == "TelefonoSimulado");
    CHECK(s.trackingBound);
    CHECK_FALSE(s.trackingOverUdp);
    CHECK(s.lastTracking == last);
    CHECK(s.stats.lost == 0);
    REQUIRE(s.clock.valid);
    CHECK(std::llabs(s.clock.offsetNs - kPhoneOffsetNs) < 2'000'000);  // < 2 ms de error en loopback
    REQUIRE(s.stats.latencyMs.count > 0);
    CHECK(s.stats.latencyMs.p50 > 1.0f);  // los 2 ms simulados entre muestra y envío
    CHECK(s.stats.latencyMs.p50 < 20.0f);

    server.sendRecenter(0);
    const auto rc = waitMessage<proto::Recenter>(ctl, 2000);
    REQUIRE(rc);
    CHECK(rc->mode == 0);

    server.sendParam(proto::SetParam::ofNumber("tracking.sensitivityYaw", 1.5));
    const auto sp = waitMessage<proto::SetParam>(ctl, 2000);
    REQUIRE(sp);
    CHECK(sp->key == "tracking.sensitivityYaw");
    CHECK(sp->number == doctest::Approx(1.5));

    // El teléfono informa de un ajuste y de su estado.
    ctl.send(proto::SetParam::ofString("tracking.source", "gameRotationVector"));
    proto::PhoneStats ps;
    ps.batteryPercent = 90;
    ps.batteryTempC = 30.5f;
    ctl.send(ps);
    REQUIRE(waitUntil([&] { return server.snapshot().hasPhoneStats; }, 2000));
    const auto s2 = server.snapshot();
    CHECK(s2.phoneStats.batteryPercent == 90);
    REQUIRE(s2.phoneParams.size() == 1);
    CHECK(s2.phoneParams[0].key == "tracking.source");
    CHECK(s2.phoneParams[0].text == "gameRotationVector");

    // Una segunda conexión con la sesión activa se rechaza como ocupada.
    auto intruder = connectTo(s0.controlPort);
    const auto busy = waitMessage<proto::HelloAck>(intruder, 2000);
    REQUIRE(busy);
    CHECK(busy->result == proto::HelloResult::Busy);

    ctl.send(proto::Bye{0, "fin de la prueba"});
    CHECK(waitUntil([&] { return server.snapshot().state == host::SessionState::Listening; }, 2000));
    server.stop();
    CHECK(server.snapshot().state == host::SessionState::Stopped);
}

TEST_CASE("Sesión con emparejamiento y tracking por UDP con detección de pérdidas") {
    net::WinsockSession wsa;
    auto cfg = testConfig();
    cfg.requirePairingForLoopback = true;  // simula Wi-Fi sin salir de 127.0.0.1
    host::HostServer server(cfg);
    std::string err;
    REQUIRE_MESSAGE(server.start(&err), err);
    const auto s0 = server.snapshot();

    auto ctl = connectTo(s0.controlPort);
    ctl.send(fakeHello(proto::Transport::Wifi));
    const auto ack = waitMessage<proto::HelloAck>(ctl, 2000);
    REQUIRE(ack);
    CHECK(ack->result == proto::HelloResult::PairingRequired);
    CHECK(ack->pairingCode >= 1000);
    CHECK(ack->pairingCode <= 9999);
    REQUIRE(waitUntil([&] { return server.snapshot().pairingPending; }, 1000));
    CHECK(server.snapshot().state == host::SessionState::AwaitingPairing);
    CHECK(server.snapshot().pairingCode == ack->pairingCode);

    server.respondPairing(true);
    const auto pc = waitMessage<proto::PairConfirm>(ctl, 2000);
    REQUIRE(pc);
    CHECK(pc->accepted == 1);
    CHECK(pc->pairingToken != proto::Id128{});
    CHECK(waitUntil([&] { return server.snapshot().state == host::SessionState::Connected; }, 1000));

    // Canal UDP
    auto udp = net::makeUdpSocket(INADDR_LOOPBACK, 0, false, &err);
    REQUIRE_MESSAGE(udp.has_value(), err);
    const sockaddr_in to = net::makeAddr(INADDR_LOOPBACK, s0.trackingPort);
    uint32_t seq = 0;
    auto sendUdp = [&](const auto& m, uint32_t s) {
        const auto b = proto::encode(m, s);
        ::sendto(udp->get(), reinterpret_cast<const char*>(b.data()), static_cast<int>(b.size()), 0,
                 reinterpret_cast<const sockaddr*>(&to), sizeof to);
    };
    sendUdp(proto::ChannelBind{ack->sessionId, proto::Channel::Tracking}, seq++);
    bool bound = false;
    for (int i = 0; i < 200 && !bound; ++i) {
        uint8_t buf[1500];
        const int r = ::recv(udp->get(), reinterpret_cast<char*>(buf), sizeof buf, 0);
        if (r > 0) {
            const auto dg = proto::parseDatagram({buf, static_cast<size_t>(r)});
            bound = dg && dg->header.type == proto::MsgType::ChannelBindAck;
        } else {
            std::this_thread::sleep_for(5ms);
        }
    }
    REQUIRE(bound);

    for (int i = 0; i < 100; ++i) {
        const uint32_t s = seq++;
        if (i == 50) continue;  // datagrama "perdido"
        sendUdp(sampleAt(i), s);
        std::this_thread::sleep_for(1ms);
    }
    REQUIRE(waitUntil([&] { return server.snapshot().stats.packets == 99; }, 3000));
    const auto s = server.snapshot();
    CHECK(s.trackingOverUdp);
    CHECK(s.stats.lost == 1);

    // Reconexión con el token: no vuelve a pedir emparejamiento.
    ctl.send(proto::Bye{0, "reconexión"});
    REQUIRE(waitUntil([&] { return server.snapshot().state == host::SessionState::Listening; }, 2000));
    auto ctl2 = connectTo(s0.controlPort);
    ctl2.send(fakeHello(proto::Transport::Wifi, pc->pairingToken));
    const auto ack2 = waitMessage<proto::HelloAck>(ctl2, 2000);
    REQUIRE(ack2);
    CHECK(ack2->result == proto::HelloResult::Accepted);
    server.stop();
}

TEST_CASE("Un emparejamiento rechazado cierra la sesión") {
    net::WinsockSession wsa;
    auto cfg = testConfig();
    cfg.requirePairingForLoopback = true;
    host::HostServer server(cfg);
    std::string err;
    REQUIRE(server.start(&err));
    auto ctl = connectTo(server.snapshot().controlPort);
    ctl.send(fakeHello(proto::Transport::Wifi));
    REQUIRE(waitMessage<proto::HelloAck>(ctl, 2000));
    REQUIRE(waitUntil([&] { return server.snapshot().pairingPending; }, 1000));
    server.respondPairing(false);
    const auto pc = waitMessage<proto::PairConfirm>(ctl, 2000);
    REQUIRE(pc);
    CHECK(pc->accepted == 0);
    CHECK(waitUntil([&] { return server.snapshot().state == host::SessionState::Listening; }, 2000));
    server.stop();
}
