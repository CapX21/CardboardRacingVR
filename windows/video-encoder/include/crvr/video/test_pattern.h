// Patrón de prueba estéreo side-by-side generado en la GPU (Fase 3).
// Cada ojo ve una esfera de referencia (rejilla cada 10°, horizonte y marcas de dirección) orientada con la pose de
// la cabeza, más un HUD fijo: número de frame, cuadrado de ojo (magenta = izquierdo, cian = derecho), cruz central
// y una barra que avanza cada frame para ver tirones a simple vista.
#pragma once

#include <d3d11.h>
#include <wrl/client.h>

#include <array>
#include <cstdint>
#include <string>

namespace crvr::video {

struct PatternParams {
    uint32_t frameIndex = 0;
    std::array<float, 4> orientation{0, 0, 0, 1};  // cabeza → mundo, convención OpenVR (x, y, z, w)
    // Tangentes del FOV por ojo: izquierda, derecha, arriba, abajo (positivas hacia fuera).
    std::array<float, 4> tanLeftEye{1.0f, 1.0f, 1.0f, 1.0f};
    std::array<float, 4> tanRightEye{1.0f, 1.0f, 1.0f, 1.0f};
    bool worldLocked = true;  // false: la rejilla no gira con la cabeza
    // Iteraciones extra por píxel para simular la carga de un juego: con el patrón solo, la GPU se queda en un
    // estado de bajo consumo (P5) y NVENC va lento; con un juego real estaría en P0.
    uint32_t syntheticWork = 0;
};

class TestPattern {
public:
    bool init(ID3D11Device* device, uint32_t width, uint32_t height, std::string* err);
    // Dibuja en la textura de salida. Devuelve la textura (BGRA8, render target) lista para NVENC.
    ID3D11Texture2D* render(ID3D11DeviceContext* ctx, const PatternParams& p);
    uint32_t width() const { return width_; }
    uint32_t height() const { return height_; }

private:
    Microsoft::WRL::ComPtr<ID3D11Texture2D> tex_;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> rtv_;
    Microsoft::WRL::ComPtr<ID3D11VertexShader> vs_;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> ps_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> cb_;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState> rs_;
    uint32_t width_ = 0, height_ = 0;
};

}  // namespace crvr::video
