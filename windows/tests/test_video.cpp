// Fase 3: utilidades Annex-B y canal de vídeo del servidor con un teléfono simulado por loopback.
#include <doctest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <functional>
#include <thread>

#include "crvr/common/clock.h"
#include "crvr/common/net.h"
#include "crvr/host/host_server.h"
#include "crvr/video/annexb.h"

using namespace crvr;
using namespace std::chrono_literals;

TEST_CASE("Annex-B: separa NAL HEVC y detecta parámetros e IDR") {
    const std::vector<uint8_t> au = {0, 0, 0, 1, 0x40, 0x01, 0xAA,        // VPS
                                     0, 0, 0, 1, 0x42, 0x01, 0xBB, 0xBB,  // SPS
                                     0, 0, 1, 0x44, 0x01, 0xCC,           // PPS (código de 3 bytes)
                                     0, 0, 0, 1, 0x26, 0x01, 0xDD};       // IDR_W_RADL
    const auto nals = video::splitNals(proto::Codec::Hevc, au);
    REQUIRE(nals.size() == 4);
    CHECK(nals[0].type == 32);
    CHECK(nals[1].type == 33);
    CHECK(nals[2].type == 34);
    CHECK(nals[2].offset == 15);
    CHECK(nals[2].size == 6);
    CHECK(nals[3].type == 19);
    const auto info = video::inspect(proto::Codec::Hevc, au);
    CHECK(info.hasParameterSets);
    CHECK(info.hasIdr);

    const std::vector<uint8_t> pframe = {0, 0, 0, 1, 0x02, 0x01, 0x55};  // TRAIL_R
    const auto pinfo = video::inspect(proto::Codec::Hevc, pframe);
    CHECK_FALSE(pinfo.hasParameterSets);
    CHECK_FALSE(pinfo.hasIdr);

    const std::vector<uint8_t> avc = {0, 0, 0, 1, 0x67, 0x11, 0, 0, 0, 1, 0x68, 0x22, 0, 0, 0, 1, 0x65, 0x33};
    const auto ainfo = video::inspect(proto::Codec::H264, avc);
    CHECK(ainfo.hasParameterSets);
    CHECK(ainfo.hasIdr);
    CHECK(ainfo.nalCount == 3);
}

namespace {

struct Conn {
    net::Socket s;
    proto::StreamDecoder dec{proto::kMaxVideoPayload};
    uint32_t seq = 0;

    template <class M>
    void send(const M& m) {
        const auto b = proto::encode(m, seq++);
        size_t off = 0;
        while (off < b.size()) {
            const int r = ::send(s.get(), reinterpret_cast<const char*>(b.data() + off), static_cast<int>(b.size() - off), 0);
            if (r > 0) off += static_cast<size_t>(r);
            else std::this_thread::sleep_for(1ms);
        }
    }

    // Espera un mensaje del tipo dado (descarta los demás).
    bool wait(proto::MsgType type, std::vector<uint8_t>& payload, int timeoutMs) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
        std::vector<uint8_t> buf(256 * 1024);
        while (std::chrono::steady_clock::now() < deadline) {
            proto::Header h;
            while (dec.next(h, payload) == proto::StreamDecoder::Result::Message)
                if (h.type == type) return true;
            fd_set rd;
            FD_ZERO(&rd);
            FD_SET(s.get(), &rd);
            timeval tv{0, 2000};
            if (::select(0, &rd, nullptr, nullptr, &tv) > 0) {
                const int r = ::recv(s.get(), reinterpret_cast<char*>(buf.data()), static_cast<int>(buf.size()), 0);
                if (r <= 0) return false;
                dec.feed(buf.data(), static_cast<size_t>(r));
            }
        }
        return false;
    }
};

Conn connect(uint16_t port) {
    std::string err;
    auto s = net::connectTcp("127.0.0.1", port, 2000, &err);
    REQUIRE_MESSAGE(s.has_value(), err);
    return Conn{std::move(*s)};
}

bool waitFor(const std::function<bool()>& cond, int ms) {
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (std::chrono::steady_clock::now() < end) {
        if (cond()) return true;
        std::this_thread::sleep_for(5ms);
    }
    return cond();
}

}  // namespace

TEST_CASE("Canal de vídeo USB: enlace, STREAM_CONFIG/ACK, frames grandes, petición de IDR y cierre") {
    net::WinsockSession wsa;
    REQUIRE(wsa.ok());
    host::HostConfig cfg;
    cfg.mode = host::LinkMode::Usb;
    cfg.controlPort = 0;
    cfg.trackingPort = 0;
    cfg.videoPort = 0;
    host::HostServer server(cfg);
    std::atomic<int> keyframes{0};
    server.setKeyframeCallback([&] { ++keyframes; });
    proto::StreamConfig sc;
    sc.configId = 7;
    sc.streamWidth = 2560;
    sc.streamHeight = 1440;
    sc.fps = 72;
    sc.bitrateKbps = 40000;
    server.setStreamConfig(sc);
    std::string err;
    REQUIRE_MESSAGE(server.start(&err), err);
    const auto s0 = server.snapshot();
    REQUIRE(s0.videoPort != 0);

    // Sin canal de vídeo no se puede enviar.
    CHECK_FALSE(server.sendVideoFrame(proto::VideoFrameHeader{}, std::vector<uint8_t>(10)));

    auto ctl = connect(s0.controlPort);
    proto::Hello hello;
    hello.transport = proto::Transport::UsbAdb;
    hello.deviceModel = "TelefonoSimulado";
    ctl.send(hello);
    std::vector<uint8_t> p;
    REQUIRE(ctl.wait(proto::MsgType::HelloAck, p, 2000));
    const auto ack = proto::decode<proto::HelloAck>(p);
    REQUIRE(ack);
    REQUIRE(ack->result == proto::HelloResult::Accepted);

    // Un enlace con sesión equivocada se rechaza y cierra.
    {
        auto bad = connect(s0.videoPort);
        bad.send(proto::ChannelBind{ack->sessionId + 2, proto::Channel::Video});
        CHECK_FALSE(bad.wait(proto::MsgType::ChannelBindAck, p, 300));
    }

    auto vid = connect(s0.videoPort);
    vid.send(proto::ChannelBind{ack->sessionId, proto::Channel::Video});
    REQUIRE(vid.wait(proto::MsgType::ChannelBindAck, p, 2000));
    REQUIRE(waitFor([&] { return server.videoReady(); }, 1000));

    // Al enlazarse llega STREAM_CONFIG por control y se pide un IDR al codificador.
    REQUIRE(ctl.wait(proto::MsgType::StreamConfig, p, 2000));
    const auto got = proto::decode<proto::StreamConfig>(p);
    REQUIRE(got);
    CHECK(*got == sc);
    CHECK(waitFor([&] { return keyframes.load() >= 1; }, 1000));
    ctl.send(proto::StreamConfigAck{7, 0, "ok"});
    REQUIRE(waitFor([&] { return server.snapshot().streamAck.has_value(); }, 1000));
    CHECK(server.snapshot().streamAck->result == 0);

    // Frames de distintos tamaños (hasta 1,5 MB, mayor que el búfer de envío del socket) llegan íntegros y en orden.
    for (uint32_t i = 0; i < 6; ++i) {
        std::vector<uint8_t> bits(i == 5 ? 1'500'000 : 1000 + i * 30000);
        for (size_t k = 0; k < bits.size(); ++k) bits[k] = static_cast<uint8_t>((k * 31 + i) & 0xFF);
        proto::VideoFrameHeader h;
        h.frameIndex = i;
        h.bitstreamSize = static_cast<uint32_t>(bits.size());
        h.frameFlags = i == 0 ? 3 : 0;
        h.poseSampleTimeNs = 1000 + i;
        // El envío bloquea hasta escribirlo todo: se hace en otro hilo mientras el "teléfono" lee.
        std::atomic<bool> sent{false};
        std::thread tx([&] { sent = server.sendVideoFrame(h, bits); });
        REQUIRE(vid.wait(proto::MsgType::VideoFrame, p, 3000));
        tx.join();
        CHECK(sent.load());
        REQUIRE(p.size() == proto::kVideoFrameHeaderSize + bits.size());
        proto::Reader r(std::span<const uint8_t>(p.data(), proto::kVideoFrameHeaderSize));
        const auto rh = proto::VideoFrameHeader::read(r);
        CHECK(rh == h);
        CHECK(std::equal(bits.begin(), bits.end(), p.begin() + proto::kVideoFrameHeaderSize));
    }
    CHECK(server.snapshot().videoFramesSent == 6);

    // REQUEST_KEYFRAME llama al codificador (limitado a uno cada 100 ms).
    const int before = keyframes.load();
    ctl.send(proto::RequestKeyframe{3});
    ctl.send(proto::RequestKeyframe{3});
    CHECK(waitFor([&] { return keyframes.load() == before + 1; }, 1000));
    std::this_thread::sleep_for(150ms);
    CHECK(keyframes.load() == before + 1);
    CHECK(server.snapshot().keyframeRequests == 1);

    // Si el teléfono cierra el vídeo, el servidor lo detecta y deja de enviar.
    vid.s.close();
    REQUIRE(waitFor([&] { return !server.snapshot().videoBound; }, 2000));
    CHECK_FALSE(server.sendVideoFrame(proto::VideoFrameHeader{}, std::vector<uint8_t>(10)));
    server.stop();
}
