// Codificador NVENC (H.264 / HEVC) con entrada D3D11, configurado para mínima latencia:
// tuning ULTRA_LOW_LATENCY, sin B-frames, GOP infinito (IDR solo al empezar o bajo demanda), CBR con VBV de un
// frame, parámetros del códec repetidos en cada IDR y modo síncrono (encode + lock en el mismo hilo).
// nvEncodeAPI64.dll se carga en tiempo de ejecución (viene con el driver NVIDIA).
#pragma once

#include <d3d11.h>

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "crvr/protocol.h"

struct _NV_ENCODE_API_FUNCTION_LIST;

namespace crvr::video {

struct EncoderConfig {
    proto::Codec codec = proto::Codec::Hevc;
    uint32_t width = 2560;
    uint32_t height = 1440;
    uint32_t fps = 72;
    uint32_t bitrateKbps = 40000;
    // P1 (más rápido) … P7 (mejor calidad). P1 por defecto: medido en la RTX 5070 Laptop a 1440p, P1 tarda ~35 % menos
    // que P3 (prioridad: latencia).
    int preset = 1;
};

struct EncodedFrame {
    std::vector<uint8_t> data;  // access unit Annex-B
    bool idr = false;
    bool hasParameterSets = false;
};

class NvencEncoder {
public:
    NvencEncoder();
    ~NvencEncoder();
    NvencEncoder(const NvencEncoder&) = delete;
    NvencEncoder& operator=(const NvencEncoder&) = delete;

    // Versión máxima de la API que admite el driver instalado (p. ej. "13.1"); vacío si no hay NVENC.
    static std::string driverApiVersion(std::string* err);

    bool open(ID3D11Device* device, const EncoderConfig& cfg, std::string* err);
    // Codifica la textura (BGRA8, del mismo dispositivo). Bloquea hasta tener el bitstream.
    bool encode(ID3D11Texture2D* texture, bool forceIdr, EncodedFrame& out, std::string* err);
    // Cambia el bitrate sin reiniciar la sesión.
    bool setBitrate(uint32_t kbps, std::string* err);
    void close();

    bool isOpen() const { return encoder_ != nullptr; }
    const EncoderConfig& config() const { return cfg_; }

private:
    bool check(int status, const char* what, std::string* err);
    void fillInitParams();

    HMODULE dll_ = nullptr;
    std::unique_ptr<_NV_ENCODE_API_FUNCTION_LIST> api_;
    void* encoder_ = nullptr;
    void* bitstream_ = nullptr;
    std::map<ID3D11Texture2D*, void*> registered_;
    EncoderConfig cfg_;
    std::unique_ptr<uint8_t[]> initParams_;  // NV_ENC_INITIALIZE_PARAMS (opaco aquí)
    std::unique_ptr<uint8_t[]> encConfig_;   // NV_ENC_CONFIG
    uint64_t frameCounter_ = 0;
};

const char* codecName(proto::Codec c);

}  // namespace crvr::video
