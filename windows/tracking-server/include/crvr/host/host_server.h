// Servidor de sesión del PC: control (TCP), tracking (TCP por USB / UDP por Wi-Fi) y descubrimiento (UDP).
// Un único hilo de red atiende todos los sockets con select(); la UI lee instantáneas con snapshot().
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "crvr/host/clock_sync.h"
#include "crvr/host/tracking_stats.h"
#include "crvr/protocol.h"

namespace crvr::host {

enum class LinkMode { Usb, Wifi };

enum class SessionState {
    Stopped,          // servidor parado
    Listening,        // esperando al teléfono
    AwaitingPairing,  // el teléfono pidió emparejarse (Wi-Fi): falta confirmación en el PC
    Connected,        // sesión de control aceptada
};

const char* stateName(SessionState s);
// Valor de un ajuste en texto legible ("1.5", "sí", "fusion").
std::string paramText(const proto::SetParam& p);

struct HostConfig {
    LinkMode mode = LinkMode::Usb;  // USB: solo 127.0.0.1 (adb reverse). Wi-Fi: todas las interfaces.
    uint16_t controlPort = proto::kPortControl;    // 0 = puerto efímero (pruebas)
    uint16_t trackingPort = proto::kPortTracking;  // TCP y UDP
    uint16_t videoPort = proto::kPortVideo;        // TCP (USB). El vídeo por UDP queda para el modo Wi-Fi (aplazado).
    uint16_t discoveryPort = proto::kPortDiscovery;
    bool enableDiscovery = true;  // solo en modo Wi-Fi
    std::string hostName = "Cardboard Racing VR PC";
    proto::Id128 hostId{};
    std::filesystem::path pairingFile;       // vacío = no persistir emparejamientos
    bool requirePairingForLoopback = false;  // solo para pruebas
    uint32_t pingIntervalMs = 200;
    uint32_t keepaliveIntervalMs = 1000;
    uint32_t sessionTimeoutMs = 3000;
};

struct HostSnapshot {
    SessionState state = SessionState::Stopped;
    LinkMode mode = LinkMode::Usb;
    std::string lastError;
    uint16_t controlPort = 0, trackingPort = 0, videoPort = 0, discoveryPort = 0;  // puertos reales

    std::string controlPeer;
    bool helloValid = false;
    proto::Hello hello;
    uint32_t sessionId = 0;
    uint64_t sessionStartNs = 0;

    bool pairingPending = false;
    uint16_t pairingCode = 0;

    bool trackingBound = false;
    bool trackingOverUdp = false;
    std::string trackingPeer;
    bool hasTracking = false;
    proto::Tracking lastTracking;
    uint64_t lastTrackingAgeMs = 0;
    TrackingStatsSnapshot stats;
    ClockSyncState clock;

    bool hasPhoneStats = false;
    proto::PhoneStats phoneStats;
    std::vector<proto::SetParam> phoneParams;  // ajustes que informa el teléfono (valores tipados)

    // Vídeo (Fase 3)
    bool videoBound = false;
    std::string videoPeer;
    bool streamConfigSent = false;
    std::optional<proto::StreamConfig> streamConfig;
    std::optional<proto::StreamConfigAck> streamAck;
    uint64_t videoFramesSent = 0;
    uint64_t videoBytesSent = 0;
    uint64_t videoSendFailures = 0;
    uint64_t keyframeRequests = 0;

    bool recording = false;
    std::string recordingPath;
    uint64_t recordedSamples = 0;
};

class HostServer {
public:
    using TrackingCallback =
        std::function<void(const proto::Tracking& sample, uint64_t recvNs, std::optional<uint64_t> samplePcNs)>;

    explicit HostServer(HostConfig cfg);
    ~HostServer();
    HostServer(const HostServer&) = delete;
    HostServer& operator=(const HostServer&) = delete;

    bool start(std::string* err);
    void stop();
    bool running() const;
    const HostConfig& config() const;

    HostSnapshot snapshot() const;

    // Comandos (seguros desde cualquier hilo; se ejecutan en el hilo de red).
    void sendRecenter(uint8_t mode);
    void sendParam(const proto::SetParam& p);
    void respondPairing(bool accept);
    void disconnectClient(const std::string& reason);

    // Llamado en el hilo de red por cada muestra (Fase 5: IPC con el driver). Configurar antes de start().
    void setTrackingCallback(TrackingCallback cb);

    // --- Vídeo (Fase 3) ---
    // Configuración del stream que se envía (STREAM_CONFIG) en cuanto el teléfono enlaza el canal de vídeo.
    // nullopt = no hay stream. Si el canal ya está enlazado, se envía enseguida.
    void setStreamConfig(std::optional<proto::StreamConfig> cfg);
    // Llamado (en el hilo de red) cuando el teléfono pide un IDR o se enlaza un canal nuevo. Configurar antes de start().
    void setKeyframeCallback(std::function<void()> cb);
    // Envía un frame por el canal de vídeo (bloquea hasta escribirlo; seguro desde cualquier hilo).
    // false si no hay canal o el envío falló (en ese caso se cierra el canal).
    bool sendVideoFrame(const proto::VideoFrameHeader& h, std::span<const uint8_t> bitstream);
    bool videoReady() const;
    // Última muestra de tracking (reloj del teléfono) y su instante en el reloj del PC (0 si aún no hay reloj).
    bool latestPose(proto::Tracking& t, uint64_t& samplePcNs) const;
    // Instante del PC en el reloj del teléfono (nullopt sin sincronización).
    std::optional<uint64_t> pcToPhone(uint64_t pcNs) const;

    bool startRecording(const std::filesystem::path& csv, std::string* err);
    void stopRecording();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace crvr::host
