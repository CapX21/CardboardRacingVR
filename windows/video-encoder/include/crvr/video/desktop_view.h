// Pantalla virtual del modo escritorio: dibuja el escritorio capturado sobre un tramo de cilindro (o plano) en estéreo
// side-by-side, con un rayo por píxel desde cada ojo, y el cursor como una flecha en el punto (u, v) que toca.
#pragma once

#include <d3d11.h>
#include <wrl/client.h>

#include <array>
#include <cstdint>
#include <string>

#include "crvr/video/desktop_math.h"

namespace crvr::video {

struct DesktopViewParams {
    Quat render;  // cabeza → espacio de la pantalla (computeDesktopView)
    std::array<float, 4> tanLeftEye{1, 1, 1, 1};
    std::array<float, 4> tanRightEye{1, 1, 1, 1};
    ScreenGeometry geometry;
    float ipdM = 0.063f;
    float cursorU = 0.5f, cursorV = 0.5f;
    bool cursorVisible = true;
    bool flat = false;  // el escritorio tal cual, a todo el frame (modo realidad aumentada)
    uint32_t desktopWidth = 1920, desktopHeight = 1200;
};

class DesktopView {
public:
    bool init(ID3D11Device* device, uint32_t width, uint32_t height, std::string* err);
    // desktop puede ser null (aún sin frame): se dibuja la pantalla vacía.
    ID3D11Texture2D* render(ID3D11DeviceContext* ctx, ID3D11ShaderResourceView* desktop, const DesktopViewParams& p);

private:
    Microsoft::WRL::ComPtr<ID3D11Texture2D> tex_;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> rtv_;
    Microsoft::WRL::ComPtr<ID3D11VertexShader> vs_;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> ps_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> cb_;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState> rs_;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> sampler_;
    uint32_t width_ = 0, height_ = 0;
};

}  // namespace crvr::video
