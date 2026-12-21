// Compositor del driver: recibe las capas de cada ojo (texturas creadas por CreateSwapTextureSet) y las dibuja en
// una textura side-by-side compartida con el host (ranuras IPC con keyed mutex).
#pragma once

#include <d3d11.h>
#include <wrl/client.h>

#include <array>
#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "crvr/common/ipc.h"

namespace crvr::driver {

struct Layer {
    uint64_t texture = 0;               // handle compartido de la textura
    float uMin = 0, vMin = 0, uMax = 1, vMax = 1;
};

class D3DCompositor {
public:
    bool init(uint64_t adapterLuid, std::string* err);
    void shutdown();

    // DirectMode
    bool createSwapSet(uint32_t pid, uint32_t w, uint32_t h, uint32_t format, uint64_t outHandles[3], std::string* err);
    void destroySwapSet(uint64_t anyHandle);
    void destroyAllSwapSets(uint32_t pid);

    // Compone las capas (por ojo, en orden) en una ranura libre. Devuelve el índice de ranura o -1.
    // syncTexture: textura de sincronización del compositor de SteamVR (se espera su keyed mutex).
    int compose(const std::vector<std::array<Layer, 2>>& layers, uint64_t syncTexture, uint32_t eyeW, uint32_t eyeH,
                ipc::Shared* shm);

    std::string adapterName() const { return adapterName_; }
    // Diagnóstico: cuántas texturas de las capas son conocidas (creadas por CreateSwapTextureSet).
    int knownLayerTextures(const std::vector<std::array<Layer, 2>>& layers) {
        std::lock_guard lock(mtx_);
        int n = 0;
        for (const auto& l : layers)
            for (const auto& e : l) n += swap_.count(e.texture) ? 1 : 0;
        return n;
    }

private:
    struct SwapTexture {
        Microsoft::WRL::ComPtr<ID3D11Texture2D> tex;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
        uint32_t pid = 0;
        bool srgb = false;
        uint64_t set[3]{};
    };
    struct Slot {
        Microsoft::WRL::ComPtr<ID3D11Texture2D> tex;
        Microsoft::WRL::ComPtr<IDXGIKeyedMutex> mutex;
        Microsoft::WRL::ComPtr<ID3D11RenderTargetView> rtvLinear, rtvSrgb;
        uint64_t handle = 0;
        uint32_t w = 0, h = 0;
    };
    bool ensureSlots(uint32_t w, uint32_t h);

    Microsoft::WRL::ComPtr<ID3D11Device> device_;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> ctx_;
    Microsoft::WRL::ComPtr<ID3D11VertexShader> vs_;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> ps_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> cb_;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> sampler_;
    Microsoft::WRL::ComPtr<ID3D11BlendState> blendOpaque_, blendAlpha_;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState> raster_;
    std::mutex mtx_;
    std::map<uint64_t, SwapTexture> swap_;
    std::array<Slot, ipc::kFrameSlots> slots_;
    uint32_t nextSlot_ = 0;
    uint64_t syncHandle_ = 0;
    Microsoft::WRL::ComPtr<IDXGIKeyedMutex> syncMutexCached_;
    std::string adapterName_;
};

}  // namespace crvr::driver
