#include "crvr/host/driver_bridge.h"

#include "crvr/common/clock.h"
#include "crvr/common/log.h"

namespace crvr::host {

bool DriverBridge::start(std::string* err) {
    stop();
    if (!shm_.create(err)) return false;
    stop_ = false;
    heartbeat_ = std::thread([this] {
        while (!stop_) {
            shm_->hostHeartbeatNs = nowNs();
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    });
    logInfo("IPC con el driver de SteamVR preparado ({})", "Local\\CardboardRacingVR_IPC_v1");
    return true;
}

void DriverBridge::stop() {
    stop_ = true;
    if (heartbeat_.joinable()) heartbeat_.join();
    shm_.close();
}

void DriverBridge::setConfig(const ipc::Config& c) {
    if (shm_.valid()) ipc::seqWrite(shm_->configSeq, shm_->config, c);
}

void DriverBridge::setPhoneConnected(bool c) {
    if (shm_.valid()) shm_->phoneConnected = c ? 1u : 0u;
}

void DriverBridge::publishPose(const proto::Tracking& t, uint64_t samplePcNs) {
    if (!shm_.valid()) return;
    ipc::Pose p;
    for (int i = 0; i < 4; ++i) p.q[i] = t.orientation[static_cast<size_t>(i)];
    p.samplePhoneNs = t.sampleTimeNs;
    p.samplePcNs = samplePcNs;
    p.valid = 1;
    ipc::seqWrite(shm_->poseSeq, shm_->pose, p);
    // Recentrado (teléfono, volante o PC): el driver toma la posición actual de la cabeza como referencia.
    if (t.flags & proto::kTrackingRecentered) shm_->recenterCount.fetch_add(1);
    SetEvent(shm_.poseEvent());
}

DriverStatus DriverBridge::status() const {
    DriverStatus s;
    if (!shm_.valid()) return s;
    s.ipcOpen = true;
    s.driverPid = shm_->driverPid.load();
    const uint64_t hb = shm_->driverHeartbeatNs.load();
    s.driverLoaded = s.driverPid != 0 && hb != 0 && nowNs() - hb < 2'000'000'000ull;
    s.presents = shm_->driverPresents.load();
    s.poseUpdates = shm_->driverPoseUpdates.load();
    char buf[129]{};
    std::memcpy(buf, shm_->driverStatus, 128);
    s.text = buf;
    return s;
}

}  // namespace crvr::host
