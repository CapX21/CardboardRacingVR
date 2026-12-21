#include "crvr/video/test_pattern.h"

#include <d3dcompiler.h>

#include <cstring>
#include <format>

namespace crvr::video {

using Microsoft::WRL::ComPtr;

namespace {

const char* kShader = R"hlsl(
cbuffer Params : register(b0) {
    float4 q;        // cabeza -> mundo
    float4 tanL;     // ojo izquierdo: izquierda, derecha, arriba, abajo
    float4 tanR;     // ojo derecho
    float2 size;     // tamaño del frame SBS en píxeles
    uint frame;
    uint flags;      // bit0: rejilla fija al mundo
    uint work;       // iteraciones extra por píxel para simular la carga de un juego (0 = ninguna)
    uint3 pad;
};

float4 vsMain(uint id : SV_VertexID) : SV_Position {
    float2 uv = float2((id << 1) & 2, id & 2);
    return float4(uv * float2(2, -2) + float2(-1, 1), 0, 1);
}

float3 rotateQ(float4 r, float3 v) {
    float3 t = 2.0 * cross(r.xyz, v);
    return v + r.w * t + cross(r.xyz, t);
}

static const uint kSeg[10] = {0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F};

bool inRect(float2 p, float4 r) { return p.x >= r.x && p.x <= r.z && p.y >= r.y && p.y <= r.w; }

// p en [0,1]^2 dentro de la celda (y hacia abajo).
bool segLit(uint d, float2 p) {
    uint m = kSeg[d];
    if ((m & 1)  && inRect(p, float4(0.15, 0.00, 0.85, 0.13))) return true;
    if ((m & 2)  && inRect(p, float4(0.85, 0.08, 1.00, 0.50))) return true;
    if ((m & 4)  && inRect(p, float4(0.85, 0.50, 1.00, 0.92))) return true;
    if ((m & 8)  && inRect(p, float4(0.15, 0.87, 0.85, 1.00))) return true;
    if ((m & 16) && inRect(p, float4(0.00, 0.50, 0.15, 0.92))) return true;
    if ((m & 32) && inRect(p, float4(0.00, 0.08, 0.15, 0.50))) return true;
    if ((m & 64) && inRect(p, float4(0.15, 0.435, 0.85, 0.565))) return true;
    return false;
}

// Número de 'digits' cifras con la esquina superior izquierda en 'origin' y celdas de 'cell' píxeles.
bool numberLit(uint value, uint digits, float2 px, float2 origin, float2 cell) {
    float2 rel = px - origin;
    float pitch = cell.x * 1.35;
    if (rel.x < 0 || rel.y < 0 || rel.y > cell.y || rel.x > pitch * digits) return false;
    uint idx = (uint)(rel.x / pitch);
    float2 p = float2((rel.x - idx * pitch) / cell.x, rel.y / cell.y);
    if (p.x > 1.0) return false;
    uint div = 1;
    for (uint k = idx + 1; k < digits; ++k) div *= 10;
    return segLit((value / div) % 10, p);
}

float markerDist(float3 w, float3 m) { return degrees(acos(clamp(dot(w, normalize(m)), -1.0, 1.0))); }

float4 psMain(float4 pos : SV_Position) : SV_Target {
    float2 px = pos.xy;
    float eyeW = size.x * 0.5;
    uint eye = px.x >= eyeW ? 1 : 0;
    float2 lpx = float2(px.x - eye * eyeW, px.y);
    float2 uv = lpx / float2(eyeW, size.y);
    float4 t = eye == 0 ? tanL : tanR;
    float3 dir = normalize(float3(lerp(-t.x, t.y, uv.x), lerp(t.z, -t.w, uv.y), -1.0));
    float4 rq = (flags & 1) ? q : float4(0, 0, 0, 1);
    float3 w = rotateQ(rq, dir);

    float3 col = w.y >= 0 ? lerp(float3(0.10, 0.14, 0.22), float3(0.03, 0.05, 0.12), saturate(w.y))
                          : lerp(float3(0.16, 0.12, 0.09), float3(0.06, 0.05, 0.04), saturate(-w.y));

    float lat = degrees(asin(clamp(w.y, -1.0, 1.0)));
    float lon = degrees(atan2(w.x, -w.z));
    float2 g10 = float2(lon, lat) / 10.0;
    float2 f10 = max(fwidth(g10), 1e-4);
    float2 d10 = abs(frac(g10 - 0.5) - 0.5) / f10;
    float line10 = 1.0 - saturate(min(d10.x, d10.y) - 0.5);
    float2 g30 = float2(lon, lat) / 30.0;
    float2 f30 = max(fwidth(g30), 1e-4);
    float2 d30 = abs(frac(g30 - 0.5) - 0.5) / f30;
    float line30 = 1.0 - saturate(min(d30.x, d30.y) * 0.5 - 0.5);
    col = lerp(col, float3(0.45, 0.50, 0.58), line10 * 0.55);
    col = lerp(col, float3(0.85, 0.88, 0.92), line30 * 0.85);
    float horizon = 1.0 - saturate(abs(lat) / max(fwidth(lat), 1e-4) * 0.5 - 1.0);
    col = lerp(col, float3(0.18, 0.90, 0.65), horizon);

    // Marcas: delante verde, derecha roja, izquierda azul, detrás amarilla, arriba blanca.
    if (markerDist(w, float3(0, 0, -1)) < 3.0) col = float3(0.10, 0.95, 0.35);
    if (markerDist(w, float3(1, 0, 0)) < 3.0) col = float3(0.95, 0.20, 0.20);
    if (markerDist(w, float3(-1, 0, 0)) < 3.0) col = float3(0.25, 0.45, 1.00);
    if (markerDist(w, float3(0, 0, 1)) < 3.0) col = float3(1.00, 0.85, 0.10);
    if (markerDist(w, float3(0, 1, 0)) < 3.0) col = float3(1.00, 1.00, 1.00);

    // HUD fijo a la vista.
    float s = size.y / 1080.0;
    float2 c = float2(eyeW, size.y) * 0.5;
    float2 dc = abs(lpx - c);
    if ((dc.x < 1.5 * s && dc.y < 24 * s) || (dc.y < 1.5 * s && dc.x < 24 * s)) col = float3(1, 1, 1);
    float2 sq0 = eye == 0 ? float2(60, 60) * s : float2(eyeW - 120 * s, 60 * s);
    if (inRect(lpx, float4(sq0, sq0 + 60 * s))) col = eye == 0 ? float3(1.0, 0.1, 0.9) : float3(0.1, 0.9, 1.0);
    float2 cell = float2(26, 44) * s;
    float2 numOrigin = float2(c.x - cell.x * 1.35 * 3.0, 60 * s);
    if (numberLit(frame % 1000000, 6, lpx, numOrigin, cell)) col = float3(1, 1, 1);
    float barY0 = size.y - 70 * s;
    if (lpx.y > barY0 && lpx.y < barY0 + 30 * s) {
        float x = frac(frame / 120.0) * eyeW;
        col = abs(lpx.x - x) < 6 * s ? float3(1, 1, 1) : col * 0.4;
    }
    // Carga sintética: el resultado apenas cambia el color, pero el compilador no puede eliminar el bucle.
    float acc = px.x * 1e-3 + px.y * 1e-3;
    [loop] for (uint i = 0; i < work; ++i) acc = sin(acc * 1.0001 + 0.5);
    col += acc * 1e-6;
    return float4(col, 1);
}
)hlsl";

struct alignas(16) Constants {
    float q[4];
    float tanL[4];
    float tanR[4];
    float size[2];
    uint32_t frame;
    uint32_t flags;
    uint32_t work;
    uint32_t pad[3];
};
static_assert(sizeof(Constants) == 80);

bool compile(const char* entry, const char* target, ComPtr<ID3DBlob>& out, std::string* err) {
    ComPtr<ID3DBlob> errors;
    const HRESULT hr = D3DCompile(kShader, std::strlen(kShader), "test_pattern.hlsl", nullptr, nullptr, entry, target,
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

bool TestPattern::init(ID3D11Device* device, uint32_t width, uint32_t height, std::string* err) {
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
        if (err) *err = "no se pudo crear la textura del patrón";
        return false;
    }
    ComPtr<ID3DBlob> vsb, psb;
    if (!compile("vsMain", "vs_5_0", vsb, err) || !compile("psMain", "ps_5_0", psb, err)) return false;
    if (FAILED(device->CreateVertexShader(vsb->GetBufferPointer(), vsb->GetBufferSize(), nullptr, &vs_)) ||
        FAILED(device->CreatePixelShader(psb->GetBufferPointer(), psb->GetBufferSize(), nullptr, &ps_))) {
        if (err) *err = "no se pudieron crear los shaders del patrón";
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
    if (FAILED(device->CreateBuffer(&bd, nullptr, &cb_)) || FAILED(device->CreateRasterizerState(&rd, &rs_))) {
        if (err) *err = "no se pudo crear el estado del patrón";
        return false;
    }
    return true;
}

ID3D11Texture2D* TestPattern::render(ID3D11DeviceContext* ctx, const PatternParams& p) {
    D3D11_MAPPED_SUBRESOURCE m{};
    if (SUCCEEDED(ctx->Map(cb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
        Constants c{};
        std::memcpy(c.q, p.orientation.data(), sizeof c.q);
        std::memcpy(c.tanL, p.tanLeftEye.data(), sizeof c.tanL);
        std::memcpy(c.tanR, p.tanRightEye.data(), sizeof c.tanR);
        c.size[0] = static_cast<float>(width_);
        c.size[1] = static_cast<float>(height_);
        c.frame = p.frameIndex;
        c.flags = p.worldLocked ? 1u : 0u;
        c.work = p.syntheticWork;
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
    ctx->Draw(3, 0);
    ID3D11RenderTargetView* none = nullptr;
    ctx->OMSetRenderTargets(1, &none, nullptr);
    return tex_.Get();
}

}  // namespace crvr::video
