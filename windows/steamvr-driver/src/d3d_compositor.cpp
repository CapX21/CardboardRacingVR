#include "d3d_compositor.h"

#include <d3dcompiler.h>
#include <dxgi1_6.h>

#include <cstring>
#include <format>

namespace crvr::driver {

using Microsoft::WRL::ComPtr;

namespace {

const char* kShader = R"hlsl(
cbuffer Params : register(b0) { float4 uvRect; };  // uMin, vMin, uMax, vMax
Texture2D tex : register(t0);
SamplerState smp : register(s0);
struct V { float4 pos : SV_Position; float2 uv : TEXCOORD0; };
V vsMain(uint id : SV_VertexID) {
    float2 t = float2((id << 1) & 2, id & 2);
    V o;
    o.pos = float4(t * float2(2, -2) + float2(-1, 1), 0, 1);
    o.uv = lerp(uvRect.xy, uvRect.zw, t);
    return o;
}
float4 psMain(V i) : SV_Target { return tex.Sample(smp, i.uv); }
)hlsl";

bool isSrgb(DXGI_FORMAT f) {
    return f == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB || f == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB || f == DXGI_FORMAT_B8G8R8X8_UNORM_SRGB;
}

// Las vistas no pueden usar formatos "typeless": se elige el equivalente UNORM.
DXGI_FORMAT viewFormat(DXGI_FORMAT f) {
    switch (f) {
        case DXGI_FORMAT_R8G8B8A8_TYPELESS: return DXGI_FORMAT_R8G8B8A8_UNORM;
        case DXGI_FORMAT_B8G8R8A8_TYPELESS: return DXGI_FORMAT_B8G8R8A8_UNORM;
        case DXGI_FORMAT_B8G8R8X8_TYPELESS: return DXGI_FORMAT_B8G8R8X8_UNORM;
        case DXGI_FORMAT_R10G10B10A2_TYPELESS: return DXGI_FORMAT_R10G10B10A2_UNORM;
        case DXGI_FORMAT_R16G16B16A16_TYPELESS: return DXGI_FORMAT_R16G16B16A16_FLOAT;
        default: return f;
    }
}

}  // namespace

bool D3DCompositor::init(uint64_t adapterLuid, std::string* err) {
    ComPtr<IDXGIFactory6> factory;
    if (FAILED(CreateDXGIFactory2(0, IID_PPV_ARGS(&factory)))) {
        if (err) *err = "CreateDXGIFactory2";
        return false;
    }
    // Preferencia: la GPU del LUID indicado por el host; si no, la primera NVIDIA de alto rendimiento.
    ComPtr<IDXGIAdapter1> chosen;
    DXGI_ADAPTER_DESC1 desc{};
    for (UINT i = 0;; ++i) {
        ComPtr<IDXGIAdapter1> a;
        if (factory->EnumAdapterByGpuPreference(i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&a)) == DXGI_ERROR_NOT_FOUND) break;
        DXGI_ADAPTER_DESC1 d{};
        a->GetDesc1(&d);
        const uint64_t luid = (static_cast<uint64_t>(static_cast<uint32_t>(d.AdapterLuid.HighPart)) << 32) | d.AdapterLuid.LowPart;
        if (adapterLuid != 0 && luid == adapterLuid) {
            chosen = a;
            desc = d;
            break;
        }
        if (!chosen && d.VendorId == 0x10DE) {
            chosen = a;
            desc = d;
        }
    }
    if (!chosen) {
        if (err) *err = "no hay GPU NVIDIA";
        return false;
    }
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
    if (FAILED(D3D11CreateDevice(chosen.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels, 2,
                                 D3D11_SDK_VERSION, &device_, nullptr, &ctx_))) {
        if (err) *err = "D3D11CreateDevice";
        return false;
    }
    char name[256]{};
    WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, name, sizeof name, nullptr, nullptr);
    adapterName_ = name;

    ComPtr<ID3DBlob> vsb, psb, errors;
    if (FAILED(D3DCompile(kShader, std::strlen(kShader), nullptr, nullptr, nullptr, "vsMain", "vs_5_0", 0, 0, &vsb, &errors)) ||
        FAILED(D3DCompile(kShader, std::strlen(kShader), nullptr, nullptr, nullptr, "psMain", "ps_5_0", 0, 0, &psb, &errors))) {
        if (err) *err = "compilación de shaders";
        return false;
    }
    device_->CreateVertexShader(vsb->GetBufferPointer(), vsb->GetBufferSize(), nullptr, &vs_);
    device_->CreatePixelShader(psb->GetBufferPointer(), psb->GetBufferSize(), nullptr, &ps_);
    D3D11_BUFFER_DESC bd{16, D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0};
    device_->CreateBuffer(&bd, nullptr, &cb_);
    D3D11_SAMPLER_DESC sd{};
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    device_->CreateSamplerState(&sd, &sampler_);
    D3D11_BLEND_DESC bl{};
    bl.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    device_->CreateBlendState(&bl, &blendOpaque_);
    bl.RenderTarget[0].BlendEnable = TRUE;
    bl.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
    bl.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    bl.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    bl.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
    bl.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ZERO;
    bl.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    device_->CreateBlendState(&bl, &blendAlpha_);
    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    device_->CreateRasterizerState(&rd, &raster_);
    return true;
}

void D3DCompositor::shutdown() {
    std::lock_guard lock(mtx_);
    swap_.clear();
    for (auto& s : slots_) s = Slot{};
    ctx_.Reset();
    device_.Reset();
}

bool D3DCompositor::createSwapSet(uint32_t pid, uint32_t w, uint32_t h, uint32_t format, uint64_t outHandles[3], std::string* err) {
    std::lock_guard lock(mtx_);
    D3D11_TEXTURE2D_DESC td{};
    td.Width = w;
    td.Height = h;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = static_cast<DXGI_FORMAT>(format);
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    td.MiscFlags = D3D11_RESOURCE_MISC_SHARED;
    SwapTexture made[3];
    for (int i = 0; i < 3; ++i) {
        if (FAILED(device_->CreateTexture2D(&td, nullptr, &made[i].tex))) {
            if (err) *err = std::format("CreateTexture2D {}x{} formato {}", w, h, format);
            return false;
        }
        ComPtr<IDXGIResource> res;
        made[i].tex.As(&res);
        HANDLE hnd = nullptr;
        res->GetSharedHandle(&hnd);
        outHandles[i] = reinterpret_cast<uint64_t>(hnd);
        D3D11_SHADER_RESOURCE_VIEW_DESC sv{};
        sv.Format = viewFormat(td.Format);
        sv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        sv.Texture2D.MipLevels = 1;
        device_->CreateShaderResourceView(made[i].tex.Get(), &sv, &made[i].srv);
        made[i].pid = pid;
        made[i].srgb = isSrgb(td.Format);
    }
    for (int i = 0; i < 3; ++i) {
        std::memcpy(made[i].set, outHandles, sizeof made[i].set);
        swap_[outHandles[i]] = made[i];
    }
    return true;
}

void D3DCompositor::destroySwapSet(uint64_t anyHandle) {
    std::lock_guard lock(mtx_);
    auto it = swap_.find(anyHandle);
    if (it == swap_.end()) return;
    const auto set = it->second;
    for (uint64_t h : set.set) swap_.erase(h);
}

void D3DCompositor::destroyAllSwapSets(uint32_t pid) {
    std::lock_guard lock(mtx_);
    for (auto it = swap_.begin(); it != swap_.end();) it = it->second.pid == pid ? swap_.erase(it) : std::next(it);
}

bool D3DCompositor::ensureSlots(uint32_t w, uint32_t h) {
    if (slots_[0].tex && slots_[0].w == w && slots_[0].h == h) return true;
    for (auto& s : slots_) {
        s = Slot{};
        D3D11_TEXTURE2D_DESC td{};
        td.Width = w;
        td.Height = h;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_B8G8R8A8_TYPELESS;  // vistas UNORM y UNORM_SRGB; el host copia a B8G8R8A8_UNORM
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        td.MiscFlags = D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX;
        if (FAILED(device_->CreateTexture2D(&td, nullptr, &s.tex))) return false;
        s.tex.As(&s.mutex);
        ComPtr<IDXGIResource> res;
        s.tex.As(&res);
        HANDLE hnd = nullptr;
        res->GetSharedHandle(&hnd);
        s.handle = reinterpret_cast<uint64_t>(hnd);
        D3D11_RENDER_TARGET_VIEW_DESC rv{};
        rv.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
        rv.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        device_->CreateRenderTargetView(s.tex.Get(), &rv, &s.rtvLinear);
        rv.Format = DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
        device_->CreateRenderTargetView(s.tex.Get(), &rv, &s.rtvSrgb);
        s.w = w;
        s.h = h;
    }
    return true;
}

int D3DCompositor::compose(const std::vector<std::array<Layer, 2>>& layers, uint64_t syncTexture, uint32_t eyeW, uint32_t eyeH,
                           ipc::Shared* shm) {
    std::lock_guard lock(mtx_);
    if (!device_) return -1;
    // Espera a que el compositor de SteamVR haya terminado de escribir (keyed mutex de la textura de sincronización).
    ComPtr<IDXGIKeyedMutex> syncMutex;
    if (syncTexture) {
        // Se abre una vez por handle (antes se abría en cada Present).
        if (syncTexture != syncHandle_) {
            syncMutexCached_.Reset();
            ComPtr<ID3D11Texture2D> sync;
            if (SUCCEEDED(device_->OpenSharedResource(reinterpret_cast<HANDLE>(syncTexture), IID_PPV_ARGS(&sync))))
                sync.As(&syncMutexCached_);
            syncHandle_ = syncTexture;
        }
        syncMutex = syncMutexCached_;
        if (syncMutex && syncMutex->AcquireSync(0, 100) != S_OK) syncMutex.Reset();
    }
    int result = -1;
    if (ensureSlots(eyeW * 2, eyeH)) {
        const uint32_t slotIndex = shm ? shm->frameWrite.load() % ipc::kFrameSlots : nextSlot_++ % ipc::kFrameSlots;
        Slot& slot = slots_[slotIndex];
        // Clave 0 = el host ya la leyó. Clave 1 = frame publicado que el host no llegó a leer (solo lee el más reciente):
        // se recupera. Si el host la está leyendo en este momento, ninguna clave está libre y el frame se descarta
        // (nunca se bloquea el compositor de SteamVR).
        if (slot.mutex->AcquireSync(0, 0) == S_OK || slot.mutex->AcquireSync(1, 0) == S_OK) {
            const float clear[4] = {0, 0, 0, 1};
            ctx_->ClearRenderTargetView(slot.rtvLinear.Get(), clear);
            ctx_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            ctx_->IASetInputLayout(nullptr);
            ctx_->VSSetShader(vs_.Get(), nullptr, 0);
            ctx_->PSSetShader(ps_.Get(), nullptr, 0);
            ID3D11Buffer* cb = cb_.Get();
            ctx_->VSSetConstantBuffers(0, 1, &cb);
            ID3D11SamplerState* smp = sampler_.Get();
            ctx_->PSSetSamplers(0, 1, &smp);
            ctx_->RSSetState(raster_.Get());
            for (size_t li = 0; li < layers.size(); ++li) {
                for (int eye = 0; eye < 2; ++eye) {
                    const Layer& L = layers[li][static_cast<size_t>(eye)];
                    auto it = swap_.find(L.texture);
                    if (it == swap_.end()) continue;
                    D3D11_MAPPED_SUBRESOURCE m{};
                    if (SUCCEEDED(ctx_->Map(cb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
                        const float r[4] = {L.uMin, L.vMin, L.uMax, L.vMax};
                        std::memcpy(m.pData, r, sizeof r);
                        ctx_->Unmap(cb_.Get(), 0);
                    }
                    // Fuente sRGB → se lee lineal y se escribe por la vista sRGB; fuente UNORM → copia directa.
                    ID3D11RenderTargetView* rtv = it->second.srgb ? slot.rtvSrgb.Get() : slot.rtvLinear.Get();
                    ctx_->OMSetRenderTargets(1, &rtv, nullptr);
                    ctx_->OMSetBlendState(li == 0 ? blendOpaque_.Get() : blendAlpha_.Get(), nullptr, 0xFFFFFFFF);
                    D3D11_VIEWPORT vp{static_cast<float>(eye * eyeW), 0, static_cast<float>(eyeW), static_cast<float>(eyeH), 0, 1};
                    ctx_->RSSetViewports(1, &vp);
                    ID3D11ShaderResourceView* srv = it->second.srv.Get();
                    ctx_->PSSetShaderResources(0, 1, &srv);
                    ctx_->Draw(3, 0);
                }
            }
            ID3D11ShaderResourceView* none = nullptr;
            ctx_->PSSetShaderResources(0, 1, &none);
            ctx_->OMSetRenderTargets(0, nullptr, nullptr);
            ctx_->Flush();
            slot.mutex->ReleaseSync(1);
            if (shm) {
                auto& s = shm->slots[slotIndex];
                s.sharedHandle = slot.handle;
                s.width = slot.w;
                s.height = slot.h;
            }
            result = static_cast<int>(slotIndex);
        }
    }
    if (syncMutex) syncMutex->ReleaseSync(0);
    return result;
}

}  // namespace crvr::driver
