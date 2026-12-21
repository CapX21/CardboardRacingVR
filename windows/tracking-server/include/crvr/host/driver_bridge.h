// Lado host del IPC con el driver de SteamVR: publica la configuración del visor virtual y cada muestra de tracking,
// y expone el estado del driver para la UI. Los frames los consume el hilo de vídeo (VideoStreamer, modo SteamVR).
#pragma once

#include <atomic>
#include <cstdint>
#include <string>
#include <thread>

#include "crvr/common/ipc.h"
#include "crvr/protocol.h"

namespace crvr::host {

struct DriverStatus {
    bool ipcOpen = false;
    bool driverLoaded = false;   // el driver abrió la memoria y está vivo (latido < 2 s)
    uint32_t driverPid = 0;
    uint64_t presents = 0;
    uint64_t poseUpdates = 0;
    std::string text;
};

class DriverBridge {
public:
    ~DriverBridge() { stop(); }
    bool start(std::string* err);
    void stop();
    bool running() const { return shm_.valid(); }

    void setConfig(const ipc::Config& c);
    void setPhoneConnected(bool c);
    void publishPose(const proto::Tracking& t, uint64_t samplePcNs);
    DriverStatus status() const;
    // Pulsa el botón de sistema del mando virtual (abre/cierra el dashboard de SteamVR).
    void pressSystemButton() {
        if (shm_.valid()) shm_->systemButtonRequests.fetch_add(1);
    }
    ipc::Mapping& mapping() { return shm_; }

private:
    ipc::Mapping shm_;
    std::thread heartbeat_;
    std::atomic<bool> stop_{false};
};

}  // namespace crvr::host
