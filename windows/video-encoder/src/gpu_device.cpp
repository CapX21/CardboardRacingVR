#include "crvr/video/gpu_device.h"

#include <dxgi1_6.h>

#include <format>
#include <vector>

namespace crvr::video {

using Microsoft::WRL::ComPtr;

namespace {
std::string narrow(const wchar_t* w) {
    if (!w) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(n > 0 ? n - 1 : 0), '\0');
    if (n > 1) WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
    return s;
}
}  // namespace

std::optional<GpuDevice> createNvidiaDevice(std::string* err) {
    ComPtr<IDXGIFactory6> factory;
    if (FAILED(CreateDXGIFactory2(0, IID_PPV_ARGS(&factory)))) {
        if (err) *err = "CreateDXGIFactory2 falló";
        return std::nullopt;
    }
    ComPtr<IDXGIAdapter1> chosen;
    DXGI_ADAPTER_DESC1 chosenDesc{};
    for (UINT i = 0;; ++i) {
        ComPtr<IDXGIAdapter1> a;
        if (factory->EnumAdapterByGpuPreference(i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&a)) ==
            DXGI_ERROR_NOT_FOUND)
            break;
        DXGI_ADAPTER_DESC1 d{};
        a->GetDesc1(&d);
        if ((d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) == 0 && d.VendorId == kVendorNvidia) {
            chosen = a;
            chosenDesc = d;
            break;
        }
    }
    if (!chosen) {
        if (err) *err = "no se encontró una GPU NVIDIA (NVENC no disponible)";
        return std::nullopt;
    }
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
    GpuDevice g;
    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    HRESULT hr = D3D11CreateDevice(chosen.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, flags, levels, 2, D3D11_SDK_VERSION,
                                   &g.device, nullptr, &g.context);
    if (FAILED(hr)) {
        if (err) *err = std::format("D3D11CreateDevice falló (0x{:08X})", static_cast<uint32_t>(hr));
        return std::nullopt;
    }
    // El hilo de vídeo y NVENC usan el mismo dispositivo: protección multihilo por seguridad.
    ComPtr<ID3D10Multithread> mt;
    if (SUCCEEDED(g.context.As(&mt))) mt->SetMultithreadProtected(TRUE);
    g.adapterName = narrow(chosenDesc.Description);
    g.vendorId = chosenDesc.VendorId;
    g.luid = chosenDesc.AdapterLuid;
    g.dedicatedVideoMemory = chosenDesc.DedicatedVideoMemory;
    return g;
}

}  // namespace crvr::video
