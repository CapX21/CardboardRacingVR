#include <doctest.h>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#include "crvr/protocol.h"

using namespace crvr::proto;

namespace {

std::vector<uint8_t> readHexFile(const std::filesystem::path& p) {
    std::ifstream in(p);
    REQUIRE(in.good());
    std::stringstream ss;
    ss << in.rdbuf();
    const std::string text = ss.str();
    std::vector<uint8_t> out;
    std::string digits;
    for (char c : text) {
        if (std::isxdigit(static_cast<unsigned char>(c))) digits.push_back(c);
    }
    REQUIRE(digits.size() % 2 == 0);
    for (size_t i = 0; i < digits.size(); i += 2) out.push_back(static_cast<uint8_t>(std::stoi(digits.substr(i, 2), nullptr, 16)));
    return out;
}

template <class M>
M roundTrip(const M& m, uint32_t seq = 3) {
    const auto bytes = encode(m, seq);
    const auto h = parseHeader(bytes);
    REQUIRE(h.has_value());
    CHECK(h->type == M::kType);
    CHECK(h->seq == seq);
    CHECK(h->payloadLen == bytes.size() - kHeaderSize);
    const auto d = decode<M>(std::span<const uint8_t>(bytes).subspan(kHeaderSize));
    REQUIRE(d.has_value());
    return *d;
}

Tracking vectorTracking() {
    Tracking t;
    t.sampleTimeNs = 123456789012345ull;
    t.orientation = {0.0f, 0.70710677f, 0.0f, 0.70710677f};
    t.angularVelocity = {0.0f, 1.5f, 0.0f};
    t.flags = kTrackingValid | kTrackingGyroCalibrated;
    t.lastPresentedFrameIndex = 42;
    t.sampleRateHz = 400;
    return t;
}

}  // namespace

TEST_CASE("TRACKING coincide byte a byte con el vector normativo tracking_v1.hex") {
    const auto expected = readHexFile(std::filesystem::path(CRVR_TEST_VECTORS_DIR) / "tracking_v1.hex");
    const auto bytes = encode(vectorTracking(), 7);
    CHECK(bytes.size() == 64);
    CHECK(bytes.size() - kHeaderSize == kTrackingPayloadSize);
    CHECK(bytes == expected);

    const auto h = parseHeader(expected);
    REQUIRE(h);
    CHECK(h->type == MsgType::Tracking);
    CHECK(h->seq == 7);
    const auto t = decode<Tracking>(std::span<const uint8_t>(expected).subspan(kHeaderSize));
    REQUIRE(t);
    CHECK(*t == vectorTracking());
}

TEST_CASE("Ida y vuelta de todos los mensajes del protocolo v1") {
    Discover disc;
    disc.deviceId[0] = 0xAB;
    disc.deviceName = "Galaxy S24";
    CHECK(roundTrip(disc) == disc);

    Announce ann;
    ann.hostId[15] = 7;
    ann.hostName = "PC-ROG";
    ann.pairingRequired = 1;
    CHECK(roundTrip(ann) == ann);

    Hello hello;
    hello.deviceId[3] = 9;
    hello.transport = Transport::Wifi;
    hello.sensorFlags = kSensorGyro | kSensorAccel | kSensorGameRotationVector;
    hello.deviceModel = "SM-S921U";
    hello.appVersion = "0.2.0";
    hello.displayWidthPx = 2340;
    hello.displayHeightPx = 1080;
    hello.xdpi = 425.0f;
    hello.ydpi = 427.5f;
    hello.maxSensorRateHz = 416;
    hello.refreshRates = {120.0f, 80.0f, 60.0f};
    DecoderInfo hevc;
    hevc.codec = Codec::Hevc;
    hevc.name = "c2.qti.hevc.decoder.low_latency";
    hevc.hardware = 1;
    hevc.lowLatency = 1;
    hevc.modes = {{1920, 1080, 240}, {2560, 1440, 160}, {3840, 2160, 120}};
    hello.decoders = {hevc};
    hello.pairingToken[0] = 1;
    CHECK(roundTrip(hello) == hello);

    HelloAck ack;
    ack.result = HelloResult::PairingRequired;
    ack.sessionId = 0xDEADBEEF;
    ack.hostName = "PC";
    ack.pairingCode = 4821;
    CHECK(roundTrip(ack) == ack);

    PairConfirm pc{1, {}};
    pc.pairingToken[5] = 0x55;
    CHECK(roundTrip(pc) == pc);

    StreamConfig sc;
    sc.configId = 2;
    sc.streamWidth = 2560;
    sc.streamHeight = 1440;
    sc.fps = 90;
    sc.bitrateKbps = 50000;
    sc.eyeFov[0] = {0.9f, 0.8f, 0.85f, 0.85f};
    sc.eyeFov[1] = {0.8f, 0.9f, 0.85f, 0.85f};
    sc.overscan = 0.1f;
    sc.displayHz = 120;
    sc.layout = 1;
    CHECK(roundTrip(sc) == sc);
    sc.layout = 2;  // pantalla fija delante (visor de dron)
    CHECK(roundTrip(sc) == sc);

    StreamConfigAck sca{2, 1, "modo no soportado"};
    CHECK(roundTrip(sca) == sca);

    PhoneStats ps;
    ps.framesReceived = 100;
    ps.decodeMsP95 = 7.5f;
    ps.trackingRateHz = 415.9f;
    ps.batteryTempC = 31.2f;
    ps.batteryPercent = 88;
    ps.thermalStatus = 1;
    ps.charging = 1;
    CHECK(roundTrip(ps) == ps);

    CHECK(roundTrip(RequestKeyframe{77}) == RequestKeyframe{77});
    CHECK(roundTrip(Recenter{1}) == Recenter{1});

    const auto sp1 = SetParam::ofNumber("tracking.sensitivityYaw", 1.25);
    const auto sp2 = SetParam::ofBool("tracking.invertPitch", true);
    const auto sp3 = SetParam::ofString("tracking.source", "fusion");
    CHECK(roundTrip(sp1) == sp1);
    CHECK(roundTrip(sp2) == sp2);
    CHECK(roundTrip(sp3) == sp3);

    Bye bye{3, "adiós"};
    CHECK(roundTrip(bye) == bye);
    CHECK(roundTrip(Keepalive{}) == Keepalive{});
    CHECK(roundTrip(ChannelBind{0x1234, Channel::Video}) == ChannelBind{0x1234, Channel::Video});
    CHECK(roundTrip(ChannelBindAck{0x1234, Channel::Tracking}) == ChannelBindAck{0x1234, Channel::Tracking});
    CHECK(roundTrip(Ping{999, 5}) == Ping{999, 5});
    CHECK(roundTrip(Pong{999, 5, 1000, 1001}) == Pong{999, 5, 1000, 1001});
}

TEST_CASE("Cabeceras de vídeo: tamaños fijos de 48 y 16 bytes") {
    VideoFrameHeader vh;
    vh.poseSampleTimeNs = 1;
    vh.frameIndex = 10;
    vh.bitstreamSize = 12345;
    vh.frameFlags = kFrameIdr | kFrameHasParameterSets;
    Writer w;
    vh.write(w);
    CHECK(w.size() == kVideoFrameHeaderSize);
    Reader r(w.data());
    CHECK(VideoFrameHeader::read(r) == vh);

    FragmentHeader fh{10, 2, 9, 12393, 2736};
    Writer w2;
    fh.write(w2);
    CHECK(w2.size() == kFragmentHeaderSize);
    Reader r2(w2.data());
    CHECK(FragmentHeader::read(r2) == fh);
    CHECK(kMaxFragmentChunk == 1368);
}

TEST_CASE("StreamDecoder reensambla mensajes troceados y pegados") {
    std::vector<uint8_t> stream;
    for (uint32_t i = 0; i < 5; ++i) {
        auto t = vectorTracking();
        t.sampleTimeNs += i;
        const auto b = encode(t, i);
        stream.insert(stream.end(), b.begin(), b.end());
    }
    StreamDecoder dec;
    Header h;
    std::vector<uint8_t> payload;
    int got = 0;
    for (size_t off = 0; off < stream.size(); off += 7) {  // trozos de 7 bytes
        const size_t n = std::min<size_t>(7, stream.size() - off);
        dec.feed(stream.data() + off, n);
        while (dec.next(h, payload) == StreamDecoder::Result::Message) {
            const auto t = decode<Tracking>(payload);
            REQUIRE(t);
            CHECK(h.seq == static_cast<uint32_t>(got));
            CHECK(t->sampleTimeNs == 123456789012345ull + static_cast<uint64_t>(got));
            ++got;
        }
    }
    CHECK(got == 5);
}

TEST_CASE("Se rechazan magic, versión y longitudes incorrectas") {
    auto bytes = encode(vectorTracking(), 1);
    auto badMagic = bytes;
    badMagic[0] = 0x00;
    CHECK_FALSE(parseHeader(badMagic).has_value());
    auto badVersion = bytes;
    badVersion[4] = 2;
    CHECK_FALSE(parseHeader(badVersion).has_value());

    // Payload truncado
    CHECK_FALSE(decode<Tracking>(std::span<const uint8_t>(bytes).subspan(kHeaderSize, 20)).has_value());
    // Datagrama con longitud inconsistente
    auto shortDg = bytes;
    shortDg.pop_back();
    CHECK_FALSE(parseDatagram(shortDg).has_value());
    CHECK(parseDatagram(bytes).has_value());

    // Payload declarado demasiado grande en TCP
    StreamDecoder dec(1024);
    Writer w;
    writeHeader(w, MsgType::Hello, 0, 0, 5000);
    dec.feed(w.data().data(), w.size());
    Header h;
    std::vector<uint8_t> p;
    CHECK(dec.next(h, p) == StreamDecoder::Result::Error);
}

TEST_CASE("Las cadenas se recortan a 255 bytes sin partir caracteres UTF-8") {
    std::string s;
    for (int i = 0; i < 200; ++i) s += "ñ";  // 2 bytes cada una → 400 bytes
    Bye b{0, s};
    const auto back = roundTrip(b);
    CHECK(back.message.size() <= kMaxString);
    CHECK(back.message.size() % 2 == 0);
    CHECK(back.message == s.substr(0, back.message.size()));
}
