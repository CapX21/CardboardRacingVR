// Cardboard Racing VR — protocolo v1 (implementación C++ de referencia).
// Especificación normativa: shared/protocols/PROTOCOL.md. Cabecera autocontenida (solo librería estándar C++20).
// Todo se serializa en little-endian campo a campo; no se depende del layout de structs del compilador.
#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace crvr::proto {

inline constexpr uint32_t kMagic = 0x52565243u;  // bytes "CRVR"
inline constexpr uint8_t kVersion = 1;
inline constexpr size_t kHeaderSize = 16;
inline constexpr size_t kMaxUdpDatagram = 1400;
inline constexpr size_t kMaxControlPayload = 64 * 1024;
inline constexpr size_t kMaxVideoPayload = 8 * 1024 * 1024;
inline constexpr size_t kMaxString = 255;
inline constexpr size_t kTrackingPayloadSize = 48;
inline constexpr size_t kVideoFrameHeaderSize = 48;
inline constexpr size_t kFragmentHeaderSize = 16;
inline constexpr size_t kMaxFragmentChunk = kMaxUdpDatagram - kHeaderSize - kFragmentHeaderSize;  // 1368

inline constexpr uint16_t kPortControl = 47700;
inline constexpr uint16_t kPortTracking = 47701;
inline constexpr uint16_t kPortVideo = 47702;
inline constexpr uint16_t kPortDiscovery = 47710;

enum class MsgType : uint8_t {
    Discover = 0x01,
    Announce = 0x02,
    Hello = 0x10,
    HelloAck = 0x11,
    PairConfirm = 0x12,
    StreamConfig = 0x13,
    StreamConfigAck = 0x14,
    PhoneStats = 0x15,
    RequestKeyframe = 0x16,
    Recenter = 0x17,
    SetParam = 0x18,
    Bye = 0x19,
    Keepalive = 0x1A,
    ChannelBind = 0x1B,
    ChannelBindAck = 0x1C,
    Tracking = 0x20,
    Ping = 0x30,
    Pong = 0x31,
    VideoFrame = 0x40,
    VideoFragment = 0x41,
};

enum class Transport : uint8_t { UsbAdb = 1, Wifi = 2, UsbTether = 3 };
enum class Codec : uint8_t { H264 = 1, Hevc = 2, Av1 = 3 };
enum class Channel : uint8_t { Tracking = 1, Video = 2 };
enum class HelloResult : uint8_t { Accepted = 0, PairingRequired = 1, VersionMismatch = 2, Busy = 3, Denied = 4 };

// Bits de Hello::sensorFlags
inline constexpr uint8_t kSensorGyro = 1u << 0;
inline constexpr uint8_t kSensorAccel = 1u << 1;
inline constexpr uint8_t kSensorMag = 1u << 2;
inline constexpr uint8_t kSensorGameRotationVector = 1u << 3;
inline constexpr uint8_t kSensorRotationVector = 1u << 4;

// Bits de Tracking::flags
inline constexpr uint32_t kTrackingValid = 1u << 0;
inline constexpr uint32_t kTrackingGyroCalibrated = 1u << 1;
inline constexpr uint32_t kTrackingSourceShift = 2;
inline constexpr uint32_t kTrackingSourceMask = 3u << kTrackingSourceShift;
inline constexpr uint32_t kTrackingRecentered = 1u << 4;
enum class TrackingSource : uint8_t { GameRotationVector = 0, Fusion = 1, RotationVector = 2, FusionMag = 3 };

constexpr TrackingSource trackingSourceOf(uint32_t flags) {
    return static_cast<TrackingSource>((flags & kTrackingSourceMask) >> kTrackingSourceShift);
}

// Bits de VideoFrameHeader::frameFlags
inline constexpr uint8_t kFrameIdr = 1u << 0;
inline constexpr uint8_t kFrameHasParameterSets = 1u << 1;
inline constexpr uint8_t kFrameTestPattern = 1u << 2;

using Id128 = std::array<uint8_t, 16>;

// Claves de SET_PARAM (ver PROTOCOL.md §6). El teléfono es la autoridad: aplica el valor y lo devuelve con SET_PARAM.
namespace param {
inline constexpr const char* kTrackingSource = "tracking.source";  // str: gameRotationVector | fusion | fusionMag
inline constexpr const char* kSensitivityYaw = "tracking.sensitivityYaw";      // f64, 1.0 = real
inline constexpr const char* kSensitivityPitch = "tracking.sensitivityPitch";  // f64
inline constexpr const char* kSensitivityRoll = "tracking.sensitivityRoll";    // f64
inline constexpr const char* kInvertYaw = "tracking.invertYaw";                // bool
inline constexpr const char* kInvertPitch = "tracking.invertPitch";            // bool
inline constexpr const char* kInvertRoll = "tracking.invertRoll";              // bool
inline constexpr const char* kSmoothing = "tracking.smoothing";  // f64 0..0.95, 0 = sin filtro (filtro adaptativo)
inline constexpr const char* kCalibrate = "tracking.calibrate";  // bool true = calibrar el giroscopio ahora
inline constexpr const char* kCalibrated = "tracking.calibrated";  // bool (solo teléfono → PC)
// Diagnóstico (teléfono → PC, 1 Hz): retardo medio y máximo entre la muestra del sensor y su entrega a la app (ms).
inline constexpr const char* kStatsSensorDelayMs = "stats.sensorDelayMs";
inline constexpr const char* kStatsSensorDelayMaxMs = "stats.sensorDelayMaxMs";
// Vídeo (teléfono → PC, 1 Hz; ms salvo indicación). "Inicio" = comienzo del frame en el PC (poseTargetTimeNs del
// patrón de prueba). Valores −1 = sin datos.
inline constexpr const char* kStatsVideoFps = "stats.video.fps";                // frames mostrados por segundo
inline constexpr const char* kStatsVideoRecvMs = "stats.video.recvMs";          // inicio → frame completo recibido (media)
inline constexpr const char* kStatsVideoRecvP95Ms = "stats.video.recvP95Ms";
inline constexpr const char* kStatsVideoDecodeMs = "stats.video.decodeMs";      // entrada al decodificador → salida
inline constexpr const char* kStatsVideoDecodeP95Ms = "stats.video.decodeP95Ms";
inline constexpr const char* kStatsVideoDisplayMs = "stats.video.displayMs";    // inicio → entregado a la pantalla
inline constexpr const char* kStatsVideoDisplayP95Ms = "stats.video.displayP95Ms";
inline constexpr const char* kStatsVideoPoseMs = "stats.video.poseToDisplayMs";  // muestra de tracking usada → entregado
inline constexpr const char* kStatsVideoPoseP95Ms = "stats.video.poseToDisplayP95Ms";
inline constexpr const char* kStatsVideoDropped = "stats.video.dropped";        // total descartados en el teléfono
inline constexpr const char* kStatsVideoRecoveryMs = "stats.video.recoveryMs";  // hueco detectado → IDR recibido
inline constexpr const char* kStatsVideoDecoder = "stats.video.decoder";        // nombre del decodificador (texto)
// Visor (Fase 4, teléfono → PC): FOV visible del ojo izquierdo en grados (derecho = espejo izquierda↔derecha).
inline constexpr const char* kViewerName = "viewer.name";
inline constexpr const char* kViewerFovLeft = "viewer.fovLeftDeg";
inline constexpr const char* kViewerFovRight = "viewer.fovRightDeg";
inline constexpr const char* kViewerFovDown = "viewer.fovDownDeg";
inline constexpr const char* kViewerFovUp = "viewer.fovUpDeg";
inline constexpr const char* kViewerReprojection = "viewer.reprojection";
// Calibración del visor (ambos sentidos; el teléfono aplica, recorta al rango y devuelve el valor efectivo).
inline constexpr const char* kViewerProfile = "viewer.profile";             // v1 | v2 | flat | custom | url:<perfil>
inline constexpr const char* kViewerInterLensMm = "viewer.interLensMm";     // 50–80
inline constexpr const char* kViewerScreenToLensMm = "viewer.screenToLensMm";  // 25–60
inline constexpr const char* kViewerTrayToLensMm = "viewer.trayToLensMm";   // 15–60
inline constexpr const char* kViewerK1 = "viewer.k1";                       // −0,5–1,5
inline constexpr const char* kViewerK2 = "viewer.k2";                       // −0,5–1,5
inline constexpr const char* kViewerCalibration = "viewer.calibration";     // bool: rejilla de calibración visible
inline constexpr const char* kViewerCalibStep = "viewer.calibStep";        // patrón: 0 rejilla · 1 lentes · 2 altura · 3 distorsión · 4 escala
// Pantalla del teléfono (Fase 4, 1 Hz, ms)
inline constexpr const char* kStatsDisplayFps = "stats.display.fps";
inline constexpr const char* kStatsDisplayPoseMs = "stats.display.poseToPresentMs";
inline constexpr const char* kStatsDisplayPoseP95Ms = "stats.display.poseToPresentP95Ms";
inline constexpr const char* kStatsDisplayPcMs = "stats.display.pcToPresentMs";
inline constexpr const char* kStatsDisplayPcP95Ms = "stats.display.pcToPresentP95Ms";
inline constexpr const char* kStatsDisplayRenderMs = "stats.display.renderMs";
// Realidad aumentada (PC → teléfono)
inline constexpr const char* kArCameras = "ar.cameras";  // 0 principal y ultra · 1 solo la principal · 2 solo la ultra (sin posición)
inline constexpr const char* kArDepth = "ar.depth";      // bool: relieve del fondo (con las dos cámaras)
inline constexpr const char* kStatsAr = "stats.ar";  // estado de la realidad aumentada (texto)
}  // namespace param

// ------------------------------------------------------------------------------------------------
// Serialización
// ------------------------------------------------------------------------------------------------
class Writer {
public:
    void reserve(size_t n) { buf_.reserve(n); }
    void u8(uint8_t v) { buf_.push_back(v); }
    void u16(uint16_t v) { putLE(v); }
    void u32(uint32_t v) { putLE(v); }
    void u64(uint64_t v) { putLE(v); }
    void f32(float v) {
        uint32_t b = 0;
        std::memcpy(&b, &v, sizeof b);
        putLE(b);
    }
    void f64(double v) {
        uint64_t b = 0;
        std::memcpy(&b, &v, sizeof b);
        putLE(b);
    }
    void bytes(std::span<const uint8_t> b) { buf_.insert(buf_.end(), b.begin(), b.end()); }
    void id(const Id128& v) { bytes(v); }
    // Cadena: u16 longitud + UTF-8, máximo 255 bytes, recortada sin partir un carácter multibyte.
    void str(std::string_view s) {
        size_t n = std::min(s.size(), kMaxString);
        if (n < s.size()) {
            while (n > 0 && (static_cast<uint8_t>(s[n]) & 0xC0u) == 0x80u) --n;
        }
        u16(static_cast<uint16_t>(n));
        buf_.insert(buf_.end(), reinterpret_cast<const uint8_t*>(s.data()), reinterpret_cast<const uint8_t*>(s.data()) + n);
    }
    void patchU32(size_t offset, uint32_t v) {
        for (size_t i = 0; i < 4; ++i) buf_[offset + i] = static_cast<uint8_t>(v >> (8 * i));
    }
    size_t size() const { return buf_.size(); }
    const std::vector<uint8_t>& data() const { return buf_; }
    std::vector<uint8_t> take() { return std::move(buf_); }

private:
    template <class T>
    void putLE(T v) {
        for (size_t i = 0; i < sizeof(T); ++i) buf_.push_back(static_cast<uint8_t>(v >> (8 * i)));
    }
    std::vector<uint8_t> buf_;
};

class Reader {
public:
    explicit Reader(std::span<const uint8_t> d) : d_(d) {}
    bool ok() const { return ok_; }
    size_t remaining() const { return ok_ ? d_.size() - pos_ : 0; }
    uint8_t u8() { return getLE<uint8_t>(); }
    uint16_t u16() { return getLE<uint16_t>(); }
    uint32_t u32() { return getLE<uint32_t>(); }
    uint64_t u64() { return getLE<uint64_t>(); }
    float f32() {
        uint32_t b = getLE<uint32_t>();
        float v = 0;
        std::memcpy(&v, &b, sizeof v);
        return v;
    }
    double f64() {
        uint64_t b = getLE<uint64_t>();
        double v = 0;
        std::memcpy(&v, &b, sizeof v);
        return v;
    }
    Id128 id() {
        Id128 v{};
        if (need(v.size())) {
            std::memcpy(v.data(), d_.data() + pos_, v.size());
            pos_ += v.size();
        }
        return v;
    }
    std::string str() {
        const uint16_t n = u16();
        if (n > kMaxString || !need(n)) {
            ok_ = false;
            return {};
        }
        std::string s(reinterpret_cast<const char*>(d_.data() + pos_), n);
        pos_ += n;
        return s;
    }
    std::span<const uint8_t> rest() {
        if (!ok_) return {};
        auto r = d_.subspan(pos_);
        pos_ = d_.size();
        return r;
    }

private:
    bool need(size_t n) {
        if (!ok_ || d_.size() - pos_ < n) {
            ok_ = false;
            return false;
        }
        return true;
    }
    template <class T>
    T getLE() {
        T v{};
        if (!need(sizeof(T))) return v;
        for (size_t i = 0; i < sizeof(T); ++i) v = static_cast<T>(v | (static_cast<T>(d_[pos_ + i]) << (8 * i)));
        pos_ += sizeof(T);
        return v;
    }
    std::span<const uint8_t> d_;
    size_t pos_ = 0;
    bool ok_ = true;
};

// ------------------------------------------------------------------------------------------------
// Cabecera común
// ------------------------------------------------------------------------------------------------
struct Header {
    uint8_t version = kVersion;
    MsgType type{};
    uint16_t flags = 0;
    uint32_t seq = 0;
    uint32_t payloadLen = 0;
};

inline void writeHeader(Writer& w, MsgType type, uint16_t flags, uint32_t seq, uint32_t payloadLen) {
    w.u32(kMagic);
    w.u8(kVersion);
    w.u8(static_cast<uint8_t>(type));
    w.u16(flags);
    w.u32(seq);
    w.u32(payloadLen);
}

// Valida magic y versión. No comprueba que el payload esté completo.
inline std::optional<Header> parseHeader(std::span<const uint8_t> data) {
    if (data.size() < kHeaderSize) return std::nullopt;
    Reader r(data.first(kHeaderSize));
    if (r.u32() != kMagic) return std::nullopt;
    Header h;
    h.version = r.u8();
    if (h.version != kVersion) return std::nullopt;
    h.type = static_cast<MsgType>(r.u8());
    h.flags = r.u16();
    h.seq = r.u32();
    h.payloadLen = r.u32();
    return h;
}

// ------------------------------------------------------------------------------------------------
// Mensajes
// ------------------------------------------------------------------------------------------------
struct Discover {
    static constexpr MsgType kType = MsgType::Discover;
    bool operator==(const Discover&) const = default;
    uint16_t protocolVersion = kVersion;
    Id128 deviceId{};
    std::string deviceName;
    void write(Writer& w) const {
        w.u16(protocolVersion);
        w.id(deviceId);
        w.str(deviceName);
    }
    static Discover read(Reader& r) {
        Discover m;
        m.protocolVersion = r.u16();
        m.deviceId = r.id();
        m.deviceName = r.str();
        return m;
    }
};

struct Announce {
    static constexpr MsgType kType = MsgType::Announce;
    bool operator==(const Announce&) const = default;
    uint16_t protocolVersion = kVersion;
    Id128 hostId{};
    uint16_t controlPort = kPortControl;
    uint16_t trackingPort = kPortTracking;
    uint16_t videoPort = kPortVideo;
    uint8_t pairingRequired = 1;
    std::string hostName;
    void write(Writer& w) const {
        w.u16(protocolVersion);
        w.id(hostId);
        w.u16(controlPort);
        w.u16(trackingPort);
        w.u16(videoPort);
        w.u8(pairingRequired);
        w.str(hostName);
    }
    static Announce read(Reader& r) {
        Announce m;
        m.protocolVersion = r.u16();
        m.hostId = r.id();
        m.controlPort = r.u16();
        m.trackingPort = r.u16();
        m.videoPort = r.u16();
        m.pairingRequired = r.u8();
        m.hostName = r.str();
        return m;
    }
};

struct DecoderMode {
    uint16_t width = 0, height = 0, maxFps = 0;
    bool operator==(const DecoderMode&) const = default;
};

struct DecoderInfo {
    Codec codec = Codec::Hevc;
    std::string name;
    uint8_t hardware = 0;
    uint8_t lowLatency = 0;
    std::vector<DecoderMode> modes;
    bool operator==(const DecoderInfo&) const = default;
};

struct Hello {
    static constexpr MsgType kType = MsgType::Hello;
    bool operator==(const Hello&) const = default;
    uint16_t protocolVersion = kVersion;
    Id128 deviceId{};
    Transport transport = Transport::UsbAdb;
    uint8_t sensorFlags = 0;
    std::string deviceModel;
    std::string appVersion;
    uint16_t displayWidthPx = 0, displayHeightPx = 0;
    float xdpi = 0, ydpi = 0;
    uint16_t maxSensorRateHz = 0;
    std::vector<float> refreshRates;
    std::vector<DecoderInfo> decoders;
    Id128 pairingToken{};
    void write(Writer& w) const {
        w.u16(protocolVersion);
        w.id(deviceId);
        w.u8(static_cast<uint8_t>(transport));
        w.u8(sensorFlags);
        w.str(deviceModel);
        w.str(appVersion);
        w.u16(displayWidthPx);
        w.u16(displayHeightPx);
        w.f32(xdpi);
        w.f32(ydpi);
        w.u16(maxSensorRateHz);
        const size_t nr = std::min<size_t>(refreshRates.size(), 255);
        w.u8(static_cast<uint8_t>(nr));
        for (size_t i = 0; i < nr; ++i) w.f32(refreshRates[i]);
        const size_t nd = std::min<size_t>(decoders.size(), 255);
        w.u8(static_cast<uint8_t>(nd));
        for (size_t i = 0; i < nd; ++i) {
            const auto& d = decoders[i];
            w.u8(static_cast<uint8_t>(d.codec));
            w.str(d.name);
            w.u8(d.hardware);
            w.u8(d.lowLatency);
            const size_t nm = std::min<size_t>(d.modes.size(), 255);
            w.u8(static_cast<uint8_t>(nm));
            for (size_t k = 0; k < nm; ++k) {
                w.u16(d.modes[k].width);
                w.u16(d.modes[k].height);
                w.u16(d.modes[k].maxFps);
            }
        }
        w.id(pairingToken);
    }
    static Hello read(Reader& r) {
        Hello m;
        m.protocolVersion = r.u16();
        m.deviceId = r.id();
        m.transport = static_cast<Transport>(r.u8());
        m.sensorFlags = r.u8();
        m.deviceModel = r.str();
        m.appVersion = r.str();
        m.displayWidthPx = r.u16();
        m.displayHeightPx = r.u16();
        m.xdpi = r.f32();
        m.ydpi = r.f32();
        m.maxSensorRateHz = r.u16();
        const uint8_t nr = r.u8();
        for (uint8_t i = 0; i < nr && r.ok(); ++i) m.refreshRates.push_back(r.f32());
        const uint8_t nd = r.u8();
        for (uint8_t i = 0; i < nd && r.ok(); ++i) {
            DecoderInfo d;
            d.codec = static_cast<Codec>(r.u8());
            d.name = r.str();
            d.hardware = r.u8();
            d.lowLatency = r.u8();
            const uint8_t nm = r.u8();
            for (uint8_t k = 0; k < nm && r.ok(); ++k) {
                DecoderMode mode;
                mode.width = r.u16();
                mode.height = r.u16();
                mode.maxFps = r.u16();
                d.modes.push_back(mode);
            }
            m.decoders.push_back(std::move(d));
        }
        m.pairingToken = r.id();
        return m;
    }
};

struct HelloAck {
    static constexpr MsgType kType = MsgType::HelloAck;
    bool operator==(const HelloAck&) const = default;
    uint16_t protocolVersion = kVersion;
    HelloResult result = HelloResult::Accepted;
    uint32_t sessionId = 0;
    Id128 hostId{};
    std::string hostName;
    uint16_t pairingCode = 0;
    void write(Writer& w) const {
        w.u16(protocolVersion);
        w.u8(static_cast<uint8_t>(result));
        w.u32(sessionId);
        w.id(hostId);
        w.str(hostName);
        w.u16(pairingCode);
    }
    static HelloAck read(Reader& r) {
        HelloAck m;
        m.protocolVersion = r.u16();
        m.result = static_cast<HelloResult>(r.u8());
        m.sessionId = r.u32();
        m.hostId = r.id();
        m.hostName = r.str();
        m.pairingCode = r.u16();
        return m;
    }
};

struct PairConfirm {
    static constexpr MsgType kType = MsgType::PairConfirm;
    bool operator==(const PairConfirm&) const = default;
    uint8_t accepted = 0;
    Id128 pairingToken{};
    void write(Writer& w) const {
        w.u8(accepted);
        w.id(pairingToken);
    }
    static PairConfirm read(Reader& r) {
        PairConfirm m;
        m.accepted = r.u8();
        m.pairingToken = r.id();
        return m;
    }
};

struct EyeFov {
    float left = 0, right = 0, up = 0, down = 0;  // radianes, positivos hacia fuera
    bool operator==(const EyeFov&) const = default;
};

struct StreamConfig {
    static constexpr MsgType kType = MsgType::StreamConfig;
    bool operator==(const StreamConfig&) const = default;
    uint32_t configId = 0;
    Codec codec = Codec::Hevc;
    uint8_t videoTransport = 1;  // 1 TCP, 2 UDP
    uint16_t streamWidth = 0, streamHeight = 0;
    uint16_t fps = 0;
    uint32_t bitrateKbps = 0;
    std::array<EyeFov, 2> eyeFov{};
    float ipdMeters = 0.063f;
    float overscan = 0;
    uint16_t displayHz = 0;
    // 0 = estéreo side-by-side (render en el PC). 1 = escritorio plano mono: el teléfono compone la realidad aumentada.
    // 2 = escritorio plano mono que el teléfono dibuja fijo delante de los ojos (visor de dron). En 1 y 2, eyeFov[0]
    // lleva la geometría de la pantalla (ancho en grados, curvatura, distancia; PROTOCOL.md).
    uint16_t layout = 0;
    void write(Writer& w) const {
        w.u32(configId);
        w.u8(static_cast<uint8_t>(codec));
        w.u8(videoTransport);
        w.u16(streamWidth);
        w.u16(streamHeight);
        w.u16(fps);
        w.u32(bitrateKbps);
        for (const auto& e : eyeFov) {
            w.f32(e.left);
            w.f32(e.right);
            w.f32(e.up);
            w.f32(e.down);
        }
        w.f32(ipdMeters);
        w.f32(overscan);
        w.u16(displayHz);
        w.u16(layout);
    }
    static StreamConfig read(Reader& r) {
        StreamConfig m;
        m.configId = r.u32();
        m.codec = static_cast<Codec>(r.u8());
        m.videoTransport = r.u8();
        m.streamWidth = r.u16();
        m.streamHeight = r.u16();
        m.fps = r.u16();
        m.bitrateKbps = r.u32();
        for (auto& e : m.eyeFov) {
            e.left = r.f32();
            e.right = r.f32();
            e.up = r.f32();
            e.down = r.f32();
        }
        m.ipdMeters = r.f32();
        m.overscan = r.f32();
        m.displayHz = r.u16();
        m.layout = r.u16();
        return m;
    }
};

struct StreamConfigAck {
    static constexpr MsgType kType = MsgType::StreamConfigAck;
    bool operator==(const StreamConfigAck&) const = default;
    uint32_t configId = 0;
    uint8_t result = 0;
    std::string message;
    void write(Writer& w) const {
        w.u32(configId);
        w.u8(result);
        w.str(message);
    }
    static StreamConfigAck read(Reader& r) {
        StreamConfigAck m;
        m.configId = r.u32();
        m.result = r.u8();
        m.message = r.str();
        return m;
    }
};

struct PhoneStats {
    static constexpr MsgType kType = MsgType::PhoneStats;
    bool operator==(const PhoneStats&) const = default;
    uint32_t framesReceived = 0, framesDecoded = 0, framesPresented = 0, framesDropped = 0, displayFrames = 0;
    float decodeMsAvg = 0, decodeMsP95 = 0, motionToPhotonMsAvg = 0, motionToPhotonMsP95 = 0, trackingRateHz = 0;
    uint32_t packetsLost = 0;
    float batteryTempC = 0;
    uint8_t batteryPercent = 0, thermalStatus = 0, charging = 0;
    void write(Writer& w) const {
        w.u32(framesReceived);
        w.u32(framesDecoded);
        w.u32(framesPresented);
        w.u32(framesDropped);
        w.u32(displayFrames);
        w.f32(decodeMsAvg);
        w.f32(decodeMsP95);
        w.f32(motionToPhotonMsAvg);
        w.f32(motionToPhotonMsP95);
        w.f32(trackingRateHz);
        w.u32(packetsLost);
        w.f32(batteryTempC);
        w.u8(batteryPercent);
        w.u8(thermalStatus);
        w.u8(charging);
        w.u8(0);
    }
    static PhoneStats read(Reader& r) {
        PhoneStats m;
        m.framesReceived = r.u32();
        m.framesDecoded = r.u32();
        m.framesPresented = r.u32();
        m.framesDropped = r.u32();
        m.displayFrames = r.u32();
        m.decodeMsAvg = r.f32();
        m.decodeMsP95 = r.f32();
        m.motionToPhotonMsAvg = r.f32();
        m.motionToPhotonMsP95 = r.f32();
        m.trackingRateHz = r.f32();
        m.packetsLost = r.u32();
        m.batteryTempC = r.f32();
        m.batteryPercent = r.u8();
        m.thermalStatus = r.u8();
        m.charging = r.u8();
        (void)r.u8();
        return m;
    }
};

struct RequestKeyframe {
    static constexpr MsgType kType = MsgType::RequestKeyframe;
    bool operator==(const RequestKeyframe&) const = default;
    uint32_t lastGoodFrameIndex = 0;
    void write(Writer& w) const { w.u32(lastGoodFrameIndex); }
    static RequestKeyframe read(Reader& r) { return {r.u32()}; }
};

struct Recenter {
    static constexpr MsgType kType = MsgType::Recenter;
    bool operator==(const Recenter&) const = default;
    uint8_t mode = 0;  // 0 = solo yaw, 1 = completo
    void write(Writer& w) const { w.u8(mode); }
    static Recenter read(Reader& r) { return {r.u8()}; }
};

struct SetParam {
    static constexpr MsgType kType = MsgType::SetParam;
    bool operator==(const SetParam&) const = default;
    enum class ValueType : uint8_t { Number = 0, String = 1, Bool = 2 };
    std::string key;
    ValueType valueType = ValueType::Number;
    double number = 0;
    std::string text;
    bool flag = false;
    static SetParam ofNumber(std::string k, double v) {
        SetParam p;
        p.key = std::move(k);
        p.valueType = ValueType::Number;
        p.number = v;
        return p;
    }
    static SetParam ofBool(std::string k, bool v) {
        SetParam p;
        p.key = std::move(k);
        p.valueType = ValueType::Bool;
        p.flag = v;
        return p;
    }
    static SetParam ofString(std::string k, std::string v) {
        SetParam p;
        p.key = std::move(k);
        p.valueType = ValueType::String;
        p.text = std::move(v);
        return p;
    }
    void write(Writer& w) const {
        w.str(key);
        w.u8(static_cast<uint8_t>(valueType));
        switch (valueType) {
            case ValueType::Number: w.f64(number); break;
            case ValueType::String: w.str(text); break;
            case ValueType::Bool: w.u8(flag ? 1 : 0); break;
        }
    }
    static SetParam read(Reader& r) {
        SetParam m;
        m.key = r.str();
        m.valueType = static_cast<ValueType>(r.u8());
        switch (m.valueType) {
            case ValueType::Number: m.number = r.f64(); break;
            case ValueType::String: m.text = r.str(); break;
            case ValueType::Bool: m.flag = r.u8() != 0; break;
            default: (void)r.rest(); break;
        }
        return m;
    }
};

struct Bye {
    static constexpr MsgType kType = MsgType::Bye;
    bool operator==(const Bye&) const = default;
    uint8_t reason = 0;
    std::string message;
    void write(Writer& w) const {
        w.u8(reason);
        w.str(message);
    }
    static Bye read(Reader& r) {
        Bye m;
        m.reason = r.u8();
        m.message = r.str();
        return m;
    }
};

struct Keepalive {
    static constexpr MsgType kType = MsgType::Keepalive;
    bool operator==(const Keepalive&) const = default;
    void write(Writer&) const {}
    static Keepalive read(Reader&) { return {}; }
};

struct ChannelBind {
    static constexpr MsgType kType = MsgType::ChannelBind;
    bool operator==(const ChannelBind&) const = default;
    uint32_t sessionId = 0;
    Channel channel = Channel::Tracking;
    void write(Writer& w) const {
        w.u32(sessionId);
        w.u8(static_cast<uint8_t>(channel));
    }
    static ChannelBind read(Reader& r) {
        ChannelBind m;
        m.sessionId = r.u32();
        m.channel = static_cast<Channel>(r.u8());
        return m;
    }
};

struct ChannelBindAck {
    static constexpr MsgType kType = MsgType::ChannelBindAck;
    bool operator==(const ChannelBindAck&) const = default;
    uint32_t sessionId = 0;
    Channel channel = Channel::Tracking;
    void write(Writer& w) const {
        w.u32(sessionId);
        w.u8(static_cast<uint8_t>(channel));
    }
    static ChannelBindAck read(Reader& r) {
        ChannelBindAck m;
        m.sessionId = r.u32();
        m.channel = static_cast<Channel>(r.u8());
        return m;
    }
};

struct Tracking {
    static constexpr MsgType kType = MsgType::Tracking;
    bool operator==(const Tracking&) const = default;
    uint64_t sampleTimeNs = 0;                        // reloj del teléfono (CLOCK_MONOTONIC)
    std::array<float, 4> orientation{0, 0, 0, 1};     // x, y, z, w — convención OpenVR, recentrada
    std::array<float, 3> angularVelocity{0, 0, 0};    // rad/s, ejes del mundo OpenVR
    uint32_t flags = 0;
    uint32_t lastPresentedFrameIndex = 0;
    uint16_t sampleRateHz = 0;
    void write(Writer& w) const {
        w.u64(sampleTimeNs);
        for (float v : orientation) w.f32(v);
        for (float v : angularVelocity) w.f32(v);
        w.u32(flags);
        w.u32(lastPresentedFrameIndex);
        w.u16(sampleRateHz);
        w.u16(0);
    }
    static Tracking read(Reader& r) {
        Tracking m;
        m.sampleTimeNs = r.u64();
        for (float& v : m.orientation) v = r.f32();
        for (float& v : m.angularVelocity) v = r.f32();
        m.flags = r.u32();
        m.lastPresentedFrameIndex = r.u32();
        m.sampleRateHz = r.u16();
        (void)r.u16();
        return m;
    }
};

struct Ping {
    static constexpr MsgType kType = MsgType::Ping;
    bool operator==(const Ping&) const = default;
    uint64_t t0 = 0;
    uint32_t pingId = 0;
    void write(Writer& w) const {
        w.u64(t0);
        w.u32(pingId);
    }
    static Ping read(Reader& r) {
        Ping m;
        m.t0 = r.u64();
        m.pingId = r.u32();
        return m;
    }
};

struct Pong {
    static constexpr MsgType kType = MsgType::Pong;
    bool operator==(const Pong&) const = default;
    uint64_t t0 = 0;
    uint32_t pingId = 0;
    uint64_t t1 = 0;  // recepción del PING (reloj del que responde)
    uint64_t t2 = 0;  // envío del PONG (reloj del que responde)
    void write(Writer& w) const {
        w.u64(t0);
        w.u32(pingId);
        w.u64(t1);
        w.u64(t2);
    }
    static Pong read(Reader& r) {
        Pong m;
        m.t0 = r.u64();
        m.pingId = r.u32();
        m.t1 = r.u64();
        m.t2 = r.u64();
        return m;
    }
};

// Cabecera de 48 bytes que precede al bitstream de cada frame (Fase 3).
struct VideoFrameHeader {
    bool operator==(const VideoFrameHeader&) const = default;
    uint64_t poseSampleTimeNs = 0;
    uint64_t poseTargetTimeNs = 0;
    uint32_t frameIndex = 0;
    uint32_t bitstreamSize = 0;
    std::array<float, 4> renderOrientation{0, 0, 0, 1};
    uint32_t pcLatencyUs = 0;
    Codec codec = Codec::Hevc;
    uint8_t frameFlags = 0;
    void write(Writer& w) const {
        w.u64(poseSampleTimeNs);
        w.u64(poseTargetTimeNs);
        w.u32(frameIndex);
        w.u32(bitstreamSize);
        for (float v : renderOrientation) w.f32(v);
        w.u32(pcLatencyUs);
        w.u8(static_cast<uint8_t>(codec));
        w.u8(frameFlags);
        w.u16(0);
    }
    static VideoFrameHeader read(Reader& r) {
        VideoFrameHeader m;
        m.poseSampleTimeNs = r.u64();
        m.poseTargetTimeNs = r.u64();
        m.frameIndex = r.u32();
        m.bitstreamSize = r.u32();
        for (float& v : m.renderOrientation) v = r.f32();
        m.pcLatencyUs = r.u32();
        m.codec = static_cast<Codec>(r.u8());
        m.frameFlags = r.u8();
        (void)r.u16();
        return m;
    }
};

struct FragmentHeader {
    bool operator==(const FragmentHeader&) const = default;
    uint32_t frameIndex = 0;
    uint16_t fragIndex = 0;
    uint16_t fragCount = 0;
    uint32_t frameTotalSize = 0;
    uint32_t fragOffset = 0;
    void write(Writer& w) const {
        w.u32(frameIndex);
        w.u16(fragIndex);
        w.u16(fragCount);
        w.u32(frameTotalSize);
        w.u32(fragOffset);
    }
    static FragmentHeader read(Reader& r) {
        FragmentHeader m;
        m.frameIndex = r.u32();
        m.fragIndex = r.u16();
        m.fragCount = r.u16();
        m.frameTotalSize = r.u32();
        m.fragOffset = r.u32();
        return m;
    }
};

// ------------------------------------------------------------------------------------------------
// Codificación / decodificación de mensajes completos
// ------------------------------------------------------------------------------------------------
template <class M>
std::vector<uint8_t> encode(const M& m, uint32_t seq, uint16_t flags = 0) {
    Writer w;
    w.reserve(kHeaderSize + 64);
    writeHeader(w, M::kType, flags, seq, 0);
    m.write(w);
    w.patchU32(12, static_cast<uint32_t>(w.size() - kHeaderSize));
    return w.take();
}

// Decodifica el payload de un mensaje. Se aceptan bytes sobrantes al final (extensiones futuras).
template <class M>
std::optional<M> decode(std::span<const uint8_t> payload) {
    Reader r(payload);
    M m = M::read(r);
    if (!r.ok()) return std::nullopt;
    return m;
}

// Decodifica un datagrama UDP completo (cabecera + payload).
struct Datagram {
    Header header;
    std::span<const uint8_t> payload;
};
inline std::optional<Datagram> parseDatagram(std::span<const uint8_t> data) {
    auto h = parseHeader(data);
    if (!h || data.size() != kHeaderSize + h->payloadLen) return std::nullopt;
    return Datagram{*h, data.subspan(kHeaderSize)};
}

// Reensambla mensajes de un flujo TCP.
class StreamDecoder {
public:
    enum class Result { Message, NeedMore, Error };

    explicit StreamDecoder(size_t maxPayload = kMaxControlPayload) : maxPayload_(maxPayload) {}

    void feed(const uint8_t* data, size_t n) {
        if (start_ > 0 && start_ >= buf_.size() / 2) {
            buf_.erase(buf_.begin(), buf_.begin() + static_cast<std::ptrdiff_t>(start_));
            start_ = 0;
        }
        buf_.insert(buf_.end(), data, data + n);
    }

    Result next(Header& header, std::vector<uint8_t>& payload) {
        if (error_) return Result::Error;
        const size_t avail = buf_.size() - start_;
        if (avail < kHeaderSize) return Result::NeedMore;
        auto h = parseHeader(std::span<const uint8_t>(buf_.data() + start_, avail));
        if (!h || h->payloadLen > maxPayload_) {
            error_ = true;
            return Result::Error;
        }
        if (avail < kHeaderSize + h->payloadLen) return Result::NeedMore;
        header = *h;
        const auto* p = buf_.data() + start_ + kHeaderSize;
        payload.assign(p, p + h->payloadLen);
        start_ += kHeaderSize + h->payloadLen;
        return Result::Message;
    }

    bool failed() const { return error_; }
    void reset() {
        buf_.clear();
        start_ = 0;
        error_ = false;
    }

private:
    std::vector<uint8_t> buf_;
    size_t start_ = 0;
    size_t maxPayload_;
    bool error_ = false;
};

}  // namespace crvr::proto
