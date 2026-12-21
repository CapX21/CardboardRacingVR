#include "crvr/video/desktop_capture.h"

#include <dxgi1_5.h>

#include <format>

#include "crvr/common/clock.h"
#include "crvr/common/log.h"

namespace crvr::video {

using Microsoft::WRL::ComPtr;

namespace {
std::string narrow(const wchar_t* w) {
    const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (n <= 1) return {};
    std::string s(static_cast<size_t>(n - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
    return s;
}
}  // namespace

bool DesktopCapture::init(ID3D11Device* device, std::string* err) {
    device_ = device;
    ComPtr<IDXGIDevice> dxgiDev;
    ComPtr<IDXGIAdapter> adapter;
    if (FAILED(device->QueryInterface(IID_PPV_ARGS(&dxgiDev))) || FAILED(dxgiDev->GetAdapter(&adapter))) {
        if (err) *err = "no se pudo obtener la GPU del dispositivo";
        return false;
    }
    ComPtr<IDXGIOutput> chosen;
    for (UINT i = 0;; ++i) {
        ComPtr<IDXGIOutput> o;
        if (adapter->EnumOutputs(i, &o) == DXGI_ERROR_NOT_FOUND) break;
        DXGI_OUTPUT_DESC d{};
        o->GetDesc(&d);
        if (!d.AttachedToDesktop) continue;
        const bool primary = d.DesktopCoordinates.left <= 0 && d.DesktopCoordinates.top <= 0 && d.DesktopCoordinates.right > 0 &&
                             d.DesktopCoordinates.bottom > 0;
        if (!chosen || primary) chosen = o;
        if (primary) break;
    }
    if (!chosen) {
        if (err) *err = "la pantalla no está conectada a la GPU NVIDIA (en modo híbrido la controla la integrada); "
                        "la captura entre GPUs no está implementada";
        return false;
    }
    if (FAILED(chosen.As(&output_))) {
        if (err) *err = "IDXGIOutput1 no disponible";
        return false;
    }
    DXGI_OUTPUT_DESC d{};
    output_->GetDesc(&d);
    rect_ = {d.DesktopCoordinates.left, d.DesktopCoordinates.top, d.DesktopCoordinates.right, d.DesktopCoordinates.bottom};
    outputName_ = narrow(d.DeviceName);
    // Tamaño provisional (el de la pantalla) por si la duplicación aún no se puede abrir.
    width_ = static_cast<uint32_t>(rect_.right - rect_.left);
    height_ = static_cast<uint32_t>(rect_.bottom - rect_.top);
    std::string e;
    if (duplicate(&e)) return true;
    if (lastDupHr_ == E_ACCESSDENIED) {
        // Windows bloqueado o pantalla de UAC: se empieza igualmente y update() reintenta cada 500 ms.
        logWarn("Escritorio: {}; se reintentará al desbloquear", e);
        return true;
    }
    if (err) *err = e;
    return false;
}

bool DesktopCapture::duplicate(std::string* err) {
    dup_.Reset();
    HRESULT hr = E_FAIL;
    // DuplicateOutput1 con BGRA8 (evita formatos HDR); si no existe, DuplicateOutput.
    ComPtr<IDXGIOutput5> o5;
    if (SUCCEEDED(output_.As(&o5))) {
        const DXGI_FORMAT fmts[] = {DXGI_FORMAT_B8G8R8A8_UNORM};
        hr = o5->DuplicateOutput1(device_.Get(), 0, 1, fmts, &dup_);
    }
    if (FAILED(hr)) hr = output_->DuplicateOutput(device_.Get(), &dup_);
    lastDupHr_ = hr;
    if (FAILED(hr)) {
        if (err)
            *err = hr == DXGI_ERROR_NOT_CURRENTLY_AVAILABLE ? "otra aplicación ya está duplicando la pantalla (límite de Windows)"
                   : hr == E_ACCESSDENIED ? "Windows no permite capturar ahora (pantalla de UAC o de bloqueo)"
                                          : std::format("DuplicateOutput falló (0x{:08X})", static_cast<uint32_t>(hr));
        return false;
    }
    DXGI_OUTDUPL_DESC dd{};
    dup_->GetDesc(&dd);
    if (dd.ModeDesc.Width != width_ || dd.ModeDesc.Height != height_ || !tex_) {
        width_ = dd.ModeDesc.Width;
        height_ = dd.ModeDesc.Height;
        D3D11_TEXTURE2D_DESC td{};
        td.Width = width_;
        td.Height = height_;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        tex_.Reset();
        srv_.Reset();
        if (FAILED(device_->CreateTexture2D(&td, nullptr, &tex_)) || FAILED(device_->CreateShaderResourceView(tex_.Get(), nullptr, &srv_))) {
            if (err) *err = "no se pudo crear la textura del escritorio";
            return false;
        }
        hasFrame_ = false;
    }
    if (dd.Rotation != DXGI_MODE_ROTATION_IDENTITY && dd.Rotation != DXGI_MODE_ROTATION_UNSPECIFIED)
        logWarn("Escritorio: pantalla girada; la imagen saldrá rotada");
    logInfo("Escritorio: capturando {} ({}x{})", outputName_, width_, height_);
    return true;
}

bool DesktopCapture::update(ID3D11DeviceContext* ctx, std::string* err) {
    if (!dup_) {
        // Tras perder el acceso (UAC, cambio de modo, bloqueo) se reintenta cada 500 ms.
        const uint64_t now = nowNs();
        if (now - lastRetryNs_ < 500'000'000ull) return true;
        lastRetryNs_ = now;
        std::string e;
        if (!duplicate(&e)) return true;  // seguimos mostrando el último frame
    }
    DXGI_OUTDUPL_FRAME_INFO info{};
    ComPtr<IDXGIResource> res;
    const HRESULT hr = dup_->AcquireNextFrame(0, &info, &res);
    if (hr == DXGI_ERROR_WAIT_TIMEOUT) return true;
    if (hr == DXGI_ERROR_ACCESS_LOST || hr == DXGI_ERROR_INVALID_CALL) {
        dup_.Reset();
        return true;
    }
    if (FAILED(hr)) {
        if (err) *err = std::format("AcquireNextFrame falló (0x{:08X})", static_cast<uint32_t>(hr));
        dup_.Reset();
        return true;
    }
    if (info.LastPresentTime.QuadPart != 0 || !hasFrame_) {
        ComPtr<ID3D11Texture2D> frame;
        if (SUCCEEDED(res.As(&frame))) {
            D3D11_TEXTURE2D_DESC fd{};
            frame->GetDesc(&fd);
            if (fd.Width == width_ && fd.Height == height_ && fd.Format == DXGI_FORMAT_B8G8R8A8_UNORM) {
                ctx->CopyResource(tex_.Get(), frame.Get());
                hasFrame_ = true;
                ++captured_;
            }
        }
    }
    dup_->ReleaseFrame();
    return true;
}

}  // namespace crvr::video
