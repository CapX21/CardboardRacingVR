// Hilo de vídeo de la Fase 3: genera el patrón de prueba estéreo con la última pose del teléfono, lo codifica con
// NVENC y entrega cada frame (VideoFrameHeader + Annex-B) a un "sink" (el canal de vídeo del servidor de sesión).
// En la Fase 5 el patrón se sustituirá por las texturas que entregue SteamVR; el resto de la ruta no cambia.
#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <thread>

#include "crvr/common/ipc.h"
#include "crvr/common/stats.h"
#include "crvr/protocol.h"
#include "crvr/video/desktop_controller.h"
#include "crvr/video/desktop_mode.h"
#include "crvr/video/nvenc_encoder.h"

namespace crvr::video {

struct StreamSettings {
    EncoderConfig encoder;
    std::array<float, 4> tanLeftEye{1.0f, 1.0f, 1.0f, 1.0f};  // izquierda, derecha, arriba, abajo
    std::array<float, 4> tanRightEye{1.0f, 1.0f, 1.0f, 1.0f};
    bool worldLocked = true;
    uint32_t syntheticGpuWork = 0;  // ver PatternParams::syntheticWork
    // Fase 5: los frames llegan del driver de SteamVR por IPC (ranuras con textura compartida) en vez del patrón.
    bool fromSteamVR = false;
    // Modo escritorio: la pantalla del PC en una pantalla virtual curva (necesita setDesktop()).
    bool fromDesktop = false;
    // Con fromDesktop: dónde se ve la pantalla. En los modos planos (fija delante, realidad aumentada) se envía el
    // escritorio plano con el cursor y el teléfono dibuja la pantalla.
    DesktopMode desktopMode = DesktopMode::Room;
};

struct LatestPose {
    proto::Tracking sample;   // reloj del teléfono
    uint64_t samplePcNs = 0;  // mismo instante en el reloj del PC (0 si aún no hay sincronización)
};

struct StreamerStats {
    bool running = false;
    std::string error;
    std::string gpuName;
    std::string nvencApi;
    StreamSettings settings;
    uint64_t framesEncoded = 0;
    uint64_t framesSent = 0;
    uint64_t framesNotSent = 0;  // sin canal de vídeo o envío fallido
    uint64_t framesLate = 0;     // el ciclo anterior se pasó de tiempo y se saltó un tick
    uint64_t idrFrames = 0;
    uint64_t bytesSent = 0;
    float fps = 0;
    float mbps = 0;
    Summary renderMs, encodeMs, sendMs, frameKB, totalPcMs;
};

class VideoStreamer {
public:
    using PoseProvider = std::function<std::optional<LatestPose>()>;
    using PcToPhone = std::function<std::optional<uint64_t>(uint64_t pcNs)>;
    // Devuelve false si el frame no se pudo enviar (sin canal, error). Se llama en el hilo de vídeo.
    using FrameSink = std::function<bool(const proto::VideoFrameHeader& header, std::span<const uint8_t> bitstream)>;

    VideoStreamer();
    ~VideoStreamer();
    VideoStreamer(const VideoStreamer&) = delete;
    VideoStreamer& operator=(const VideoStreamer&) = delete;

    void setPoseProvider(PoseProvider p);
    void setPcToPhone(PcToPhone f);
    void setSink(FrameSink s);
    // Memoria compartida con el driver (modo SteamVR). Debe vivir mientras el streamer funcione.
    void setIpc(ipc::Mapping* m) { ipc_ = m; }
    // Estado del modo escritorio (ajustes, ratón por cabeza). Debe vivir mientras el streamer funcione.
    void setDesktop(DesktopController* d) { desktop_ = d; }

    // Arranca el hilo; los errores de GPU/NVENC aparecen en stats().error y running pasa a false.
    bool start(const StreamSettings& s, std::string* err);
    void stop();
    bool running() const { return running_.load(); }

    void requestKeyframe() { keyframeRequested_ = true; }
    void setBitrate(uint32_t kbps) { pendingBitrate_ = kbps; }
    StreamerStats stats() const;

private:
    void run(StreamSettings s);

    ipc::Mapping* ipc_ = nullptr;
    DesktopController* desktop_ = nullptr;
    PoseProvider poseProvider_;
    PcToPhone pcToPhone_;
    FrameSink sink_;
    std::thread thread_;
    std::atomic<bool> stop_{false};
    std::atomic<bool> running_{false};
    std::atomic<bool> keyframeRequested_{true};
    std::atomic<uint32_t> pendingBitrate_{0};

    mutable std::mutex mtx_;
    StreamerStats st_;
    RollingSamples renderMs_{600}, encodeMs_{600}, sendMs_{600}, frameKB_{600}, totalMs_{600};
    RateCounter fpsCounter_;
    uint64_t bytesWindow_ = 0;
    uint64_t windowStartNs_ = 0;
};

}  // namespace crvr::video
