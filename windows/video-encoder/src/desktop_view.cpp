#include "crvr/video/desktop_view.h"

#include <d3dcompiler.h>

#include <cstring>
#include <format>

namespace crvr::video {

using Microsoft::WRL::ComPtr;

namespace {

const char* kShader = R"hlsl(
cbuffer Params : register(b0) {
    float4 q;        // cabeza -> espacio de la pantalla
    float4 tanL;     // izquierda, derecha, arriba, abajo
    float4 tanR;
    float2 size;     // frame SBS en píxeles
    float2 cursor;   // (u, v) del cursor
    float4 geo;      // distancia, radio, medio arco (rad), alto
    float  screenW;  // ancho (plano) o longitud del arco
    float  ipdHalf;
    float2 desk;     // tamaño del escritorio en píxeles
    uint   flags;    // bit0 curva, bit1 cursor visible, bit2 hay escritorio, bit3 plano (AR)
    uint3  pad;
};
Texture2D deskTex : register(t0);
SamplerState samp : register(s0);

float4 vsMain(uint id : SV_VertexID) : SV_Position {
    float2 uv = float2((id << 1) & 2, id & 2);
    return float4(uv * float2(2, -2) + float2(-1, 1), 0, 1);
}

float3 rotateQ(float4 r, float3 v) {
    float3 t = 2.0 * cross(r.xyz, v);
    return v + r.w * t + cross(r.xyz, t);
}

// Rayo -> (u, v). Devuelve false si no corta la superficie.
bool hitScreen(float3 o, float3 d, out float2 uv) {
    uv = float2(-1, -1);
    float D = geo.x, R = geo.y, halfArc = geo.z, H = geo.w;
    if ((flags & 1) == 0) {
        if (d.z > -1e-6) return false;
        float t = (-D - o.z) / d.z;
        if (t <= 0) return false;
        float3 p = o + t * d;
        uv = float2(p.x / screenW + 0.5, 0.5 - p.y / H);
        return true;
    }
    float cz = R - D;
    float a = d.x * d.x + d.z * d.z;
    if (a < 1e-9) return false;
    float b = 2.0 * (o.x * d.x + (o.z - cz) * d.z);
    float c = o.x * o.x + (o.z - cz) * (o.z - cz) - R * R;
    float disc = b * b - 4.0 * a * c;
    if (disc < 0) return false;
    float t = (-b + sqrt(disc)) / (2.0 * a);
    if (t <= 0) return false;
    float3 p = o + t * d;
    float phi = atan2(p.x, -(p.z - cz));
    uv = float2(phi / (2.0 * halfArc) + 0.5, 0.5 - p.y / H);
    return true;
}

// Flecha del cursor en unidades de "píxel de cursor" con la punta en (0,0) e y hacia abajo.
bool arrowAt(float2 p) {
    if (p.x < 0 || p.y < 0 || p.y > 22 || p.x > 14) return false;
    bool head = p.x <= p.y && p.y <= 17.0 - p.x * (5.0 / 12.0);
    float2 axis = normalize(float2(0.42, 0.91));
    float2 rel = p - float2(4.6, 12.0);
    float along = dot(rel, axis);
    float across = abs(rel.x * axis.y - rel.y * axis.x);
    bool tail = along >= 0 && along <= 9.0 && across <= 2.1;
    return head || tail;
}

float3 withCursor(float3 s, float2 uv) {
    if ((flags & 2) == 0) return s;
    float scale = max(desk.y / 960.0, 0.5) * 1.25;
    float2 p = (uv - cursor) * desk / scale;
    if (p.x > -3 && p.y > -3 && p.x < 17 && p.y < 25) {
        bool white = arrowAt(p);
        bool black = false;
        [unroll] for (int k = 0; k < 8; ++k) {
            float ang = k * 0.785398;
            black = black || arrowAt(p + 1.4 * float2(cos(ang), sin(ang)));
        }
        if (black) s = float3(0, 0, 0);
        if (white) s = float3(1, 1, 1);
    }
    return s;
}

float4 psMain(float4 pos : SV_Position) : SV_Target {
    float2 px = pos.xy;
    if (flags & 8) {
        // Realidad aumentada: el escritorio tal cual (con el cursor); el teléfono lo coloca en la habitación.
        float2 uvf = px / size;
        float3 sf = (flags & 4) ? deskTex.SampleLevel(samp, uvf, 0).rgb : float3(0.12, 0.13, 0.15);
        return float4(withCursor(sf, uvf), 1);
    }
    float eyeW = size.x * 0.5;
    uint eye = px.x >= eyeW ? 1 : 0;
    float2 uvEye = float2(px.x - eye * eyeW, px.y) / float2(eyeW, size.y);
    float4 t = eye == 0 ? tanL : tanR;
    float3 dir = normalize(float3(lerp(-t.x, t.y, uvEye.x), lerp(t.z, -t.w, uvEye.y), -1.0));
    float3 o = rotateQ(q, float3(eye == 0 ? -ipdHalf : ipdHalf, 0, 0));
    float3 d = rotateQ(q, dir);

    // Fondo: penumbra con un degradado suave (arriba más claro) para no perder la referencia del horizonte.
    float3 col = lerp(float3(0.035, 0.040, 0.050), float3(0.075, 0.085, 0.105), saturate(d.y * 0.5 + 0.5));

    float2 uv;
    if (hitScreen(o, d, uv)) {
        // Borde con antialias de ~1 píxel de salida.
        float2 fw = max(fwidth(uv), 1e-5);
        float2 inside2 = saturate(min(uv, 1.0 - uv) / fw + 0.5);
        float inside = inside2.x * inside2.y;
        if (inside > 0) {
            float3 s = (flags & 4) ? deskTex.SampleLevel(samp, saturate(uv), 0).rgb : float3(0.12, 0.13, 0.15);
            col = lerp(col, withCursor(s, uv), inside);
        }
    }
    return float4(col, 1);
}
)hlsl";

struct alignas(16) Constants {
    float q[4];
    float tanL[4];
    float tanR[4];
    float size[2];
    float cursor[2];
    float geo[4];
    float screenW;
    float ipdHalf;
    float desk[2];
    uint32_t flags;
    uint32_t pad[3];
};
static_assert(sizeof(Constants) == 112);

bool compile(const char* entry, const char* target, ComPtr<ID3DBlob>& out, std::string* err) {
    ComPtr<ID3DBlob> errors;
    const HRESULT hr = D3DCompile(kShader, std::strlen(kShader), "desktop_view.hlsl", nullptr, nullptr, entry, target,
                                  D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &out, &errors);
    if (FAILED(hr)) {
        if (err) {
            *err = std::format("error al compilar el shader {} (0x{:08X})", entry, static_cast<uint32_t>(hr));
            if (errors) *err += ": " + std::string(static_cast<const char*>(errors->GetBufferPointer()), errors->GetBufferSize());
        }
        return false;
    }
    return true;
}

}  // namespace

bool DesktopView::init(ID3D11Device* device, uint32_t width, uint32_t height, std::string* err) {
    width_ = width;
    height_ = height;
    D3D11_TEXTURE2D_DESC td{};
    td.Width = width;
    td.Height = height;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_RENDER_TARGET;
    if (FAILED(device->CreateTexture2D(&td, nullptr, &tex_)) || FAILED(device->CreateRenderTargetView(tex_.Get(), nullptr, &rtv_))) {
        if (err) *err = "no se pudo crear la textura de la pantalla virtual";
        return false;
    }
    ComPtr<ID3DBlob> vsb, psb;
    if (!compile("vsMain", "vs_5_0", vsb, err) || !compile("psMain", "ps_5_0", psb, err)) return false;
    if (FAILED(device->CreateVertexShader(vsb->GetBufferPointer(), vsb->GetBufferSize(), nullptr, &vs_)) ||
        FAILED(device->CreatePixelShader(psb->GetBufferPointer(), psb->GetBufferSize(), nullptr, &ps_))) {
        if (err) *err = "no se pudieron crear los shaders de la pantalla virtual";
        return false;
    }
    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = sizeof(Constants);
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    D3D11_SAMPLER_DESC sd{};
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    if (FAILED(device->CreateBuffer(&bd, nullptr, &cb_)) || FAILED(device->CreateRasterizerState(&rd, &rs_)) ||
        FAILED(device->CreateSamplerState(&sd, &sampler_))) {
        if (err) *err = "no se pudo crear el estado de la pantalla virtual";
        return false;
    }
    return true;
}

ID3D11Texture2D* DesktopView::render(ID3D11DeviceContext* ctx, ID3D11ShaderResourceView* desktop, const DesktopViewParams& p) {
    D3D11_MAPPED_SUBRESOURCE m{};
    if (SUCCEEDED(ctx->Map(cb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
        Constants c{};
        c.q[0] = p.render.x;
        c.q[1] = p.render.y;
        c.q[2] = p.render.z;
        c.q[3] = p.render.w;
        std::memcpy(c.tanL, p.tanLeftEye.data(), sizeof c.tanL);
        std::memcpy(c.tanR, p.tanRightEye.data(), sizeof c.tanR);
        c.size[0] = static_cast<float>(width_);
        c.size[1] = static_cast<float>(height_);
        c.cursor[0] = p.cursorU;
        c.cursor[1] = p.cursorV;
        const ScreenGeometry& g = p.geometry;
        c.geo[0] = g.distanceM;
        c.geo[1] = g.radius();
        c.geo[2] = g.halfArc();
        c.geo[3] = g.height();
        c.screenW = g.width();
        c.ipdHalf = p.ipdM * 0.5f;
        c.desk[0] = static_cast<float>(p.desktopWidth);
        c.desk[1] = static_cast<float>(p.desktopHeight);
        c.flags = (g.curved() ? 1u : 0u) | (p.cursorVisible ? 2u : 0u) | (desktop ? 4u : 0u) | (p.flat ? 8u : 0u);
        std::memcpy(m.pData, &c, sizeof c);
        ctx->Unmap(cb_.Get(), 0);
    }
    D3D11_VIEWPORT vp{0, 0, static_cast<float>(width_), static_cast<float>(height_), 0, 1};
    ID3D11RenderTargetView* rtv = rtv_.Get();
    ctx->OMSetRenderTargets(1, &rtv, nullptr);
    ctx->RSSetViewports(1, &vp);
    ctx->RSSetState(rs_.Get());
    ctx->IASetInputLayout(nullptr);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(vs_.Get(), nullptr, 0);
    ctx->PSSetShader(ps_.Get(), nullptr, 0);
    ID3D11Buffer* cb = cb_.Get();
    ctx->PSSetConstantBuffers(0, 1, &cb);
    ID3D11SamplerState* s = sampler_.Get();
    ctx->PSSetSamplers(0, 1, &s);
    ctx->PSSetShaderResources(0, 1, &desktop);
    ctx->Draw(3, 0);
    ID3D11ShaderResourceView* noSrv = nullptr;
    ctx->PSSetShaderResources(0, 1, &noSrv);
    ID3D11RenderTargetView* none = nullptr;
    ctx->OMSetRenderTargets(1, &none, nullptr);
    return tex_.Get();
}

}  // namespace crvr::video
