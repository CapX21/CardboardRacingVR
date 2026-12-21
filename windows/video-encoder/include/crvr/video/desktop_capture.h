// Captura del escritorio con DXGI Desktop Duplication, en la misma GPU que codifica (la NVIDIA controla la pantalla
// del portátil). Sin copias entre GPUs ni a la CPU: cada frame nuevo del escritorio se copia a una textura propia que
// lee el renderizador de la pantalla virtual. Si el escritorio no cambia, se reutiliza el último.
#pragma once

#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

#include <cstdint>
#include <string>

namespace crvr::video {

struct DesktopRect {
    int32_t left = 0, top = 0, right = 0, bottom = 0;  // coordenadas físicas del escritorio virtual de Windows
    int32_t width() const { return right - left; }
    int32_t height() const { return bottom - top; }
};

class DesktopCapture {
public:
    // Monitor principal (el que contiene (0,0)) entre las salidas de la GPU del dispositivo. El hilo que llama debe
    // ser "per-monitor DPI aware v2" (lo hace el streamer) para obtener píxeles reales.
    bool init(ID3D11Device* device, std::string* err);
    // Recoge un frame nuevo si lo hay (sin esperar). false = error grave (la duplicación no se pudo recrear).
    bool update(ID3D11DeviceContext* ctx, std::string* err);

    ID3D11ShaderResourceView* srv() const { return srv_.Get(); }
    bool hasFrame() const { return hasFrame_; }
    uint32_t width() const { return width_; }
    uint32_t height() const { return height_; }
    DesktopRect rect() const { return rect_; }
    std::string outputName() const { return outputName_; }
    uint64_t framesCaptured() const { return captured_; }

private:
    bool duplicate(std::string* err);

    Microsoft::WRL::ComPtr<ID3D11Device> device_;
    Microsoft::WRL::ComPtr<IDXGIOutput1> output_;
    Microsoft::WRL::ComPtr<IDXGIOutputDuplication> dup_;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> tex_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv_;
    uint32_t width_ = 0, height_ = 0;
    DesktopRect rect_;
    std::string outputName_;
    bool hasFrame_ = false;
    uint64_t captured_ = 0;
    uint64_t lastRetryNs_ = 0;
    long lastDupHr_ = 0;  // HRESULT del último DuplicateOutput
};

}  // namespace crvr::video
