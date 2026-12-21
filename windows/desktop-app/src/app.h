#pragma once

#include <chrono>
#include <memory>
#include <string>
#include <vector>

#include "adb_monitor.h"
#include "crvr/common/net.h"
#include "crvr/common/paths.h"
#include "crvr/host/driver_bridge.h"
#include "crvr/host/host_identity.h"
#include "crvr/host/host_server.h"
#include "crvr/video/video_streamer.h"
#include "game_buttons.h"
#include "gpu_monitor.h"
#include "steam.h"

namespace crvr::app {

class App {
public:
    explicit App(float dpiScale);
    ~App();
    void frame();
    host::HostSnapshot tick();  // lógica sin UI (también con la ventana minimizada)
    void setLaunchedBySteamVR();  // abierta por el driver: SteamVR como fuente en esta sesión

private:
    void startServer();
    void stopServer();
    void setMode(host::LinkMode m);
    void syncFromPhone(const host::HostSnapshot& s);
    void sendNumber(const char* key, double v);
    void sendBool(const char* key, bool v);

    void drawHeader(const host::HostSnapshot& s);
    void drawConnection(const host::HostSnapshot& s, const AdbStatus& adb);
    void drawPhoneInfo(const host::HostSnapshot& s);
    void drawLaunchers();
    void drawOrientation(const host::HostSnapshot& s);
    void drawAdvanced(const host::HostSnapshot& s);
    void drawStats(const host::HostSnapshot& s);
    void drawPhoneStatus(const host::HostSnapshot& s);
    void drawPcStatus();
    void drawTrackingSettings(const host::HostSnapshot& s);
    void drawPairingModal(const host::HostSnapshot& s);
    void drawVideo(const host::HostSnapshot& s);
    void drawViewer(const host::HostSnapshot& s);
    void startVideo();
    void stopVideo();

    float dpi_ = 1.0f;
    KeyValueFile settings_;
    host::HostIdentity identity_;
    std::unique_ptr<host::HostServer> server_;
    host::LinkMode mode_ = host::LinkMode::Usb;
    std::string startError_;
    AdbMonitor adb_;
    GpuMonitor gpu_;
    SteamInfo steam_;
    MinecraftInfo mc_;
    std::chrono::steady_clock::time_point lastMcRefresh_{};
    std::vector<net::LocalAddress> localIps_;
    std::chrono::steady_clock::time_point lastGpuPoll_{}, lastIpRefresh_{};

    // Ajustes de tracking (espejo de los valores que informa el teléfono)
    int source_ = 0;
    float sensYaw_ = 1.0f, sensPitch_ = 1.0f, sensRoll_ = 1.0f;
    bool invYaw_ = false, invPitch_ = false, invRoll_ = false;
    float smoothing_ = 0.0f;
    bool calibrated_ = false;
    uint32_t syncedSession_ = 0;
    bool autoStart_ = true;

    // Recentrado con un botón del volante (Fase 6)
    GameButtons buttons_;
    uint32_t seenPresses_ = 0;
    std::chrono::steady_clock::time_point lastWheelRecenter_{};
    void pollWheelButton(const host::HostSnapshot& s);
    void drawWheelButton();

    // Vídeo (Fase 3: patrón de prueba; Fase 5: frames de SteamVR por IPC)
    host::DriverBridge bridge_;
    bool videoFromSteamVR_ = true;
    bool videoFromDesktop_ = false;  // modo escritorio (tiene prioridad sobre SteamVR)

    // Modo escritorio: la pantalla del PC en una pantalla virtual curva y ratón por giroscopio
    video::DesktopController desktop_;
    void drawDesktop(const host::HostSnapshot& s);
    void loadDesktopSettings();
    void saveDesktopSettings(const video::DesktopSettings& d);
    // Dónde se ve la pantalla: fija en la habitación, fija delante (visor de dron) o en realidad aumentada (sobre la
    // cámara del teléfono, anclada con ARCore). En los dos últimos la dibuja el teléfono.
    video::DesktopMode desktopMode_ = video::DesktopMode::Room;
    void setDesktopMode(video::DesktopMode m);
    // Tamaño, curvatura y distancia: uno para la habitación y la realidad aumentada, otro para la pantalla fija delante.
    video::ScreenGeometry roomGeometry_ = video::defaultGeometry(video::DesktopMode::Room);
    video::ScreenGeometry fixedGeometry_ = video::defaultGeometry(video::DesktopMode::Fixed);
    video::ScreenGeometry& modeGeometry() {
        return desktopMode_ == video::DesktopMode::Fixed ? fixedGeometry_ : roomGeometry_;
    }
    bool arDepth_ = true;            // realidad aumentada: relieve del fondo con la profundidad calculada en el teléfono
    int arCameras_ = 0;              // realidad aumentada: 0 principal y ultra · 1 solo la principal · 2 solo la ultra
    float desktopAspect_ = 0.5625f;  // alto / ancho del monitor principal (lo que se captura)
    void sendDesktopGeometry();
    uint64_t gpuLuid_ = 0;
    bool gpuLuidTried_ = false;
    std::chrono::steady_clock::time_point lastConfigPublish_{};
    // SteamVR: el vídeo arranca solo cuando el driver está cargado y el teléfono conectado (p. ej. si SteamVR lo abrió
    // una web con WebXR y el driver abrió esta app), salvo que el usuario lo haya detenido.
    bool videoStoppedByUser_ = false;
    std::chrono::steady_clock::time_point lastAutoVideo_{};
    void autoStartSteamVrVideo(const host::HostSnapshot& s);
    void publishDriverConfig(const host::HostSnapshot& s);
    video::VideoStreamer streamer_;
    int videoRes_ = 1;      // índice en kResolutions
    int videoFps_ = 1;      // índice en kFrameRates
    int videoCodec_ = 0;    // 0 HEVC, 1 H.264
    int videoBitrateMbps_ = 40;
    int videoPreset_ = 1;
    bool videoWorldLocked_ = true;
    uint32_t videoConfigId_ = 0;

    // Visor (espejo de lo que informa el teléfono)
    int viewerProfile_ = 0;  // 0 v2, 1 v1, 2 sin lentes, 3 personalizado
    float interLensMm_ = 63.9f, screenToLensMm_ = 39.0f, trayToLensMm_ = 35.0f, k1_ = 0.34f, k2_ = 0.55f;
    bool reprojection_ = true, calibration_ = false;
    // Distancia entre TUS pupilas (no la de las lentes): la usa SteamVR para la separación estéreo. Se guarda en el PC.
    float ipdMm_ = 63.0f;
    void setIpd(float mm);
    // Presets del visor con nombre (settings.ini: preset.N = nombre|perfil|lentes|pantalla|bandeja|k1|k2|ipd)
    struct ViewerPreset {
        std::string name;
        int profile = 3;
        float interLens = 63.9f, screenToLens = 39.0f, trayToLens = 35.0f, k1 = 0.34f, k2 = 0.55f, ipd = 63.0f;
    };
    std::vector<ViewerPreset> presets_;
    int presetSel_ = -1;
    char presetName_[64] = {};
    std::string presetMsg_;
    void loadPresets();
    void savePresets();
    void saveCurrentAsPreset(const std::string& name);
    void applyPreset(const ViewerPreset& p);
    void drawPresets(bool connected);
    // Asistente de calibración: guía paso a paso con un patrón distinto en el teléfono para cada ajuste.
    bool wizardOpen_ = false;
    int wizardStep_ = 0, wizardField_ = 0;
    void setWizardStep(int step);
    void closeWizard();
    void drawCalibrationWizard(const host::HostSnapshot& s);
    std::string videoError_;
};

}  // namespace crvr::app
