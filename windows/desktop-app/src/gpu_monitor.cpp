#include "gpu_monitor.h"

#include <windows.h>

namespace crvr::app {
namespace {

// Subconjunto mínimo de la API de NVML (nvml.h), declarado aquí para no depender del CUDA Toolkit.
using nvmlReturn_t = int;
using nvmlDevice_t = void*;
struct nvmlUtilization_t {
    unsigned int gpu;
    unsigned int memory;
};
constexpr nvmlReturn_t NVML_SUCCESS = 0;
constexpr int NVML_TEMPERATURE_GPU = 0;

using FnInit = nvmlReturn_t (*)();
using FnShutdown = nvmlReturn_t (*)();
using FnGetHandle = nvmlReturn_t (*)(unsigned int, nvmlDevice_t*);
using FnGetName = nvmlReturn_t (*)(nvmlDevice_t, char*, unsigned int);
using FnGetTemp = nvmlReturn_t (*)(nvmlDevice_t, int, unsigned int*);
using FnGetUtil = nvmlReturn_t (*)(nvmlDevice_t, nvmlUtilization_t*);
using FnGetEnc = nvmlReturn_t (*)(nvmlDevice_t, unsigned int*, unsigned int*);

}  // namespace

GpuMonitor::GpuMonitor() {
    HMODULE lib = LoadLibraryExW(L"nvml.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!lib) return;
    lib_ = lib;
    auto init = reinterpret_cast<FnInit>(GetProcAddress(lib, "nvmlInit_v2"));
    auto getHandle = reinterpret_cast<FnGetHandle>(GetProcAddress(lib, "nvmlDeviceGetHandleByIndex_v2"));
    auto getName = reinterpret_cast<FnGetName>(GetProcAddress(lib, "nvmlDeviceGetName"));
    fnTemp_ = reinterpret_cast<void*>(GetProcAddress(lib, "nvmlDeviceGetTemperature"));
    fnUtil_ = reinterpret_cast<void*>(GetProcAddress(lib, "nvmlDeviceGetUtilizationRates"));
    fnEnc_ = reinterpret_cast<void*>(GetProcAddress(lib, "nvmlDeviceGetEncoderUtilization"));
    fnShutdown_ = reinterpret_cast<void*>(GetProcAddress(lib, "nvmlShutdown"));
    if (!init || !getHandle || init() != NVML_SUCCESS) return;
    nvmlDevice_t dev = nullptr;
    if (getHandle(0, &dev) != NVML_SUCCESS) return;
    device_ = dev;
    char name[96] = {};
    if (getName && getName(dev, name, sizeof name) == NVML_SUCCESS) name_ = name;
    poll();
}

GpuMonitor::~GpuMonitor() {
    if (device_ && fnShutdown_) reinterpret_cast<FnShutdown>(fnShutdown_)();
    if (lib_) FreeLibrary(static_cast<HMODULE>(lib_));
}

void GpuMonitor::poll() {
    if (!device_) return;
    unsigned int t = 0;
    if (fnTemp_ && reinterpret_cast<FnGetTemp>(fnTemp_)(device_, NVML_TEMPERATURE_GPU, &t) == NVML_SUCCESS)
        tempC_ = static_cast<int>(t);
    nvmlUtilization_t u{};
    if (fnUtil_ && reinterpret_cast<FnGetUtil>(fnUtil_)(device_, &u) == NVML_SUCCESS) util_ = static_cast<int>(u.gpu);
    unsigned int enc = 0, period = 0;
    if (fnEnc_ && reinterpret_cast<FnGetEnc>(fnEnc_)(device_, &enc, &period) == NVML_SUCCESS) encoder_ = static_cast<int>(enc);
}

}  // namespace crvr::app
