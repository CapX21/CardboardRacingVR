#pragma once

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "crvr/common/adb.h"

namespace crvr::app {

struct AdbStatus {
    bool adbFound = false;
    std::string adbPath;
    std::vector<AdbDevice> devices;
    std::string serial;  // teléfono elegido (primer dispositivo en estado "device")
    std::string model;
    bool reverseOk = false;
    std::string message;  // texto para la UI
};

// Vigila adb en segundo plano: detecta el teléfono y mantiene "adb reverse" de los puertos del protocolo.
class AdbMonitor {
public:
    AdbMonitor();
    ~AdbMonitor();
    AdbMonitor(const AdbMonitor&) = delete;
    AdbMonitor& operator=(const AdbMonitor&) = delete;

    // Con reverse=true (modo USB con servidor activo) configura y vigila adb reverse.
    void setReverseWanted(bool wanted);
    void requestStartPhoneApp();
    void refreshNow();
    AdbStatus status() const;

private:
    void loop();
    void tick();

    mutable std::mutex mtx_;
    AdbStatus status_;
    std::condition_variable cv_;
    std::atomic<bool> stop_{false};
    std::atomic<bool> reverseWanted_{false};
    std::atomic<bool> startAppRequested_{false};
    std::atomic<bool> refresh_{false};
    std::optional<AdbClient> adb_;
    std::string reversedSerial_;
    int ticksSinceVerify_ = 0;
    std::thread thread_;
};

}  // namespace crvr::app
