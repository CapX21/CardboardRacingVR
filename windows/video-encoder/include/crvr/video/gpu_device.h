// Dispositivo Direct3D 11 en la GPU dedicada (NVIDIA). En portátiles híbridos (AMD 610M + RTX 5070) la GPU por
// defecto puede ser la integrada; NVENC solo existe en la NVIDIA, así que se elige explícitamente.
#pragma once

#include <d3d11.h>
#include <wrl/client.h>

#include <cstdint>
#include <optional>
#include <string>

namespace crvr::video {

inline constexpr uint32_t kVendorNvidia = 0x10DE;

struct GpuDevice {
    Microsoft::WRL::ComPtr<ID3D11Device> device;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> context;
    std::string adapterName;
    uint32_t vendorId = 0;
    LUID luid{};
    uint64_t dedicatedVideoMemory = 0;
};

// Crea un dispositivo D3D11 (feature level 11.0+) en la primera GPU NVIDIA; si no hay, falla (NVENC no existiría).
std::optional<GpuDevice> createNvidiaDevice(std::string* err);

}  // namespace crvr::video
