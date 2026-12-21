#pragma once

#include <string>

namespace crvr::app {

// Lectura de la GPU NVIDIA mediante NVML (nvml.dll incluido en el driver; se carga dinámicamente).
class GpuMonitor {
public:
    GpuMonitor();
    ~GpuMonitor();
    GpuMonitor(const GpuMonitor&) = delete;
    GpuMonitor& operator=(const GpuMonitor&) = delete;

    bool available() const { return device_ != nullptr; }
    void poll();
    const std::string& name() const { return name_; }
    int temperatureC() const { return tempC_; }
    int utilizationPct() const { return util_; }
    int encoderPct() const { return encoder_; }

private:
    void* lib_ = nullptr;
    void* device_ = nullptr;
    void* fnTemp_ = nullptr;
    void* fnUtil_ = nullptr;
    void* fnEnc_ = nullptr;
    void* fnShutdown_ = nullptr;
    std::string name_;
    int tempC_ = -1, util_ = -1, encoder_ = -1;
};

}  // namespace crvr::app
