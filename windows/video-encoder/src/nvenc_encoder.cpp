#include "crvr/video/nvenc_encoder.h"

#include <ffnvcodec/nvEncodeAPI.h>

#include <cstring>
#include <format>

#include "crvr/common/log.h"
#include "crvr/video/annexb.h"

namespace crvr::video {

namespace {

using CreateInstanceFn = NVENCSTATUS(NVENCAPI*)(NV_ENCODE_API_FUNCTION_LIST*);
using MaxVersionFn = NVENCSTATUS(NVENCAPI*)(uint32_t*);

HMODULE loadNvenc(std::string* err) {
    HMODULE h = LoadLibraryExW(L"nvEncodeAPI64.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!h) h = LoadLibraryW(L"nvEncodeAPI64.dll");
    if (!h && err) *err = "no se encontró nvEncodeAPI64.dll (¿driver NVIDIA instalado?)";
    return h;
}

const char* statusName(NVENCSTATUS s) {
    switch (s) {
        case NV_ENC_SUCCESS: return "NV_ENC_SUCCESS";
        case NV_ENC_ERR_NO_ENCODE_DEVICE: return "NV_ENC_ERR_NO_ENCODE_DEVICE";
        case NV_ENC_ERR_UNSUPPORTED_DEVICE: return "NV_ENC_ERR_UNSUPPORTED_DEVICE";
        case NV_ENC_ERR_INVALID_ENCODERDEVICE: return "NV_ENC_ERR_INVALID_ENCODERDEVICE";
        case NV_ENC_ERR_INVALID_DEVICE: return "NV_ENC_ERR_INVALID_DEVICE";
        case NV_ENC_ERR_DEVICE_NOT_EXIST: return "NV_ENC_ERR_DEVICE_NOT_EXIST";
        case NV_ENC_ERR_INVALID_PTR: return "NV_ENC_ERR_INVALID_PTR";
        case NV_ENC_ERR_INVALID_EVENT: return "NV_ENC_ERR_INVALID_EVENT";
        case NV_ENC_ERR_INVALID_PARAM: return "NV_ENC_ERR_INVALID_PARAM";
        case NV_ENC_ERR_INVALID_CALL: return "NV_ENC_ERR_INVALID_CALL";
        case NV_ENC_ERR_OUT_OF_MEMORY: return "NV_ENC_ERR_OUT_OF_MEMORY";
        case NV_ENC_ERR_ENCODER_NOT_INITIALIZED: return "NV_ENC_ERR_ENCODER_NOT_INITIALIZED";
        case NV_ENC_ERR_UNSUPPORTED_PARAM: return "NV_ENC_ERR_UNSUPPORTED_PARAM";
        case NV_ENC_ERR_LOCK_BUSY: return "NV_ENC_ERR_LOCK_BUSY";
        case NV_ENC_ERR_NOT_ENOUGH_BUFFER: return "NV_ENC_ERR_NOT_ENOUGH_BUFFER";
        case NV_ENC_ERR_INVALID_VERSION: return "NV_ENC_ERR_INVALID_VERSION";
        case NV_ENC_ERR_MAP_FAILED: return "NV_ENC_ERR_MAP_FAILED";
        case NV_ENC_ERR_NEED_MORE_INPUT: return "NV_ENC_ERR_NEED_MORE_INPUT";
        case NV_ENC_ERR_ENCODER_BUSY: return "NV_ENC_ERR_ENCODER_BUSY";
        case NV_ENC_ERR_GENERIC: return "NV_ENC_ERR_GENERIC";
        case NV_ENC_ERR_INCOMPATIBLE_CLIENT_KEY: return "NV_ENC_ERR_INCOMPATIBLE_CLIENT_KEY";
        case NV_ENC_ERR_UNIMPLEMENTED: return "NV_ENC_ERR_UNIMPLEMENTED";
        case NV_ENC_ERR_RESOURCE_REGISTER_FAILED: return "NV_ENC_ERR_RESOURCE_REGISTER_FAILED";
        case NV_ENC_ERR_RESOURCE_NOT_REGISTERED: return "NV_ENC_ERR_RESOURCE_NOT_REGISTERED";
        case NV_ENC_ERR_RESOURCE_NOT_MAPPED: return "NV_ENC_ERR_RESOURCE_NOT_MAPPED";
        default: return "NVENC (código desconocido)";
    }
}

const GUID& presetGuid(int p) {
    switch (p) {
        case 1: return NV_ENC_PRESET_P1_GUID;
        case 2: return NV_ENC_PRESET_P2_GUID;
        case 3: return NV_ENC_PRESET_P3_GUID;
        case 4: return NV_ENC_PRESET_P4_GUID;
        case 5: return NV_ENC_PRESET_P5_GUID;
        case 6: return NV_ENC_PRESET_P6_GUID;
        default: return NV_ENC_PRESET_P7_GUID;
    }
}

const GUID& codecGuid(proto::Codec c) {
    switch (c) {
        case proto::Codec::H264: return NV_ENC_CODEC_H264_GUID;
        case proto::Codec::Av1: return NV_ENC_CODEC_AV1_GUID;
        default: return NV_ENC_CODEC_HEVC_GUID;
    }
}

}  // namespace

const char* codecName(proto::Codec c) {
    switch (c) {
        case proto::Codec::H264: return "H.264";
        case proto::Codec::Hevc: return "HEVC";
        case proto::Codec::Av1: return "AV1";
    }
    return "?";
}

NvencEncoder::NvencEncoder() = default;
NvencEncoder::~NvencEncoder() { close(); }

std::string NvencEncoder::driverApiVersion(std::string* err) {
    HMODULE h = loadNvenc(err);
    if (!h) return {};
    auto fn = reinterpret_cast<MaxVersionFn>(GetProcAddress(h, "NvEncodeAPIGetMaxSupportedVersion"));
    std::string out;
    uint32_t v = 0;
    if (fn && fn(&v) == NV_ENC_SUCCESS) out = std::format("{}.{}", v >> 4, v & 0xF);
    else if (err) *err = "NvEncodeAPIGetMaxSupportedVersion falló";
    FreeLibrary(h);
    return out;
}

bool NvencEncoder::check(int status, const char* what, std::string* err) {
    if (status == NV_ENC_SUCCESS) return true;
    if (err) {
        *err = std::format("{}: {}", what, statusName(static_cast<NVENCSTATUS>(status)));
        if (encoder_ && api_ && api_->nvEncGetLastErrorString) {
            const char* last = api_->nvEncGetLastErrorString(encoder_);
            if (last && *last) *err += std::format(" ({})", last);
        }
    }
    return false;
}

bool NvencEncoder::open(ID3D11Device* device, const EncoderConfig& cfg, std::string* err) {
    close();
    cfg_ = cfg;
    dll_ = loadNvenc(err);
    if (!dll_) return false;
    auto maxVer = reinterpret_cast<MaxVersionFn>(GetProcAddress(dll_, "NvEncodeAPIGetMaxSupportedVersion"));
    auto create = reinterpret_cast<CreateInstanceFn>(GetProcAddress(dll_, "NvEncodeAPICreateInstance"));
    if (!maxVer || !create) {
        if (err) *err = "nvEncodeAPI64.dll no exporta las funciones esperadas";
        close();
        return false;
    }
    uint32_t ver = 0;
    maxVer(&ver);
    const uint32_t needed = (NVENCAPI_MAJOR_VERSION << 4) | NVENCAPI_MINOR_VERSION;
    if (ver < needed) {
        if (err)
            *err = std::format("el driver NVIDIA admite NVENC API {}.{}, se necesita {}.{} (actualiza el driver)", ver >> 4,
                               ver & 0xF, NVENCAPI_MAJOR_VERSION, NVENCAPI_MINOR_VERSION);
        close();
        return false;
    }
    api_ = std::make_unique<NV_ENCODE_API_FUNCTION_LIST>();
    std::memset(api_.get(), 0, sizeof(NV_ENCODE_API_FUNCTION_LIST));
    api_->version = NV_ENCODE_API_FUNCTION_LIST_VER;
    if (!check(create(api_.get()), "NvEncodeAPICreateInstance", err)) {
        close();
        return false;
    }

    NV_ENC_OPEN_ENCODE_SESSION_EX_PARAMS sp{};
    sp.version = NV_ENC_OPEN_ENCODE_SESSION_EX_PARAMS_VER;
    sp.device = device;
    sp.deviceType = NV_ENC_DEVICE_TYPE_DIRECTX;
    sp.apiVersion = NVENCAPI_VERSION;
    if (!check(api_->nvEncOpenEncodeSessionEx(&sp, &encoder_), "nvEncOpenEncodeSessionEx", err)) {
        encoder_ = nullptr;
        close();
        return false;
    }

    // Configuración de partida del preset con tuning de latencia ultrabaja.
    auto preset = std::make_unique<NV_ENC_PRESET_CONFIG>();
    std::memset(preset.get(), 0, sizeof(NV_ENC_PRESET_CONFIG));
    preset->version = NV_ENC_PRESET_CONFIG_VER;
    preset->presetCfg.version = NV_ENC_CONFIG_VER;
    if (!check(api_->nvEncGetEncodePresetConfigEx(encoder_, codecGuid(cfg.codec), presetGuid(cfg.preset),
                                                  NV_ENC_TUNING_INFO_ULTRA_LOW_LATENCY, preset.get()),
               "nvEncGetEncodePresetConfigEx", err)) {
        close();
        return false;
    }
    encConfig_.reset(new uint8_t[sizeof(NV_ENC_CONFIG)]);
    auto* ec = reinterpret_cast<NV_ENC_CONFIG*>(encConfig_.get());
    std::memcpy(ec, &preset->presetCfg, sizeof(NV_ENC_CONFIG));
    ec->version = NV_ENC_CONFIG_VER;
    ec->gopLength = NVENC_INFINITE_GOPLENGTH;
    ec->frameIntervalP = 1;  // IPPP, sin B-frames
    auto& rc = ec->rcParams;
    rc.rateControlMode = NV_ENC_PARAMS_RC_CBR;
    rc.multiPass = NV_ENC_MULTI_PASS_DISABLED;
    rc.averageBitRate = cfg.bitrateKbps * 1000;
    rc.maxBitRate = cfg.bitrateKbps * 1000;
    rc.vbvBufferSize = rc.averageBitRate / std::max(1u, cfg.fps);  // un frame
    rc.vbvInitialDelay = rc.vbvBufferSize;
    rc.zeroReorderDelay = 1;
    if (cfg.codec == proto::Codec::Hevc) {
        auto& h = ec->encodeCodecConfig.hevcConfig;
        h.idrPeriod = NVENC_INFINITE_GOPLENGTH;
        h.repeatSPSPPS = 1;
        h.chromaFormatIDC = 1;
        h.inputBitDepth = NV_ENC_BIT_DEPTH_8;
        h.outputBitDepth = NV_ENC_BIT_DEPTH_8;
    } else if (cfg.codec == proto::Codec::H264) {
        auto& h = ec->encodeCodecConfig.h264Config;
        h.idrPeriod = NVENC_INFINITE_GOPLENGTH;
        h.repeatSPSPPS = 1;
        h.chromaFormatIDC = 1;
        h.inputBitDepth = NV_ENC_BIT_DEPTH_8;
        h.outputBitDepth = NV_ENC_BIT_DEPTH_8;
    } else {
        if (err) *err = "AV1 no está habilitado en esta versión";
        close();
        return false;
    }

    initParams_.reset(new uint8_t[sizeof(NV_ENC_INITIALIZE_PARAMS)]);
    fillInitParams();
    auto* ip = reinterpret_cast<NV_ENC_INITIALIZE_PARAMS*>(initParams_.get());
    if (!check(api_->nvEncInitializeEncoder(encoder_, ip), "nvEncInitializeEncoder", err)) {
        close();
        return false;
    }

    NV_ENC_CREATE_BITSTREAM_BUFFER bb{};
    bb.version = NV_ENC_CREATE_BITSTREAM_BUFFER_VER;
    if (!check(api_->nvEncCreateBitstreamBuffer(encoder_, &bb), "nvEncCreateBitstreamBuffer", err)) {
        close();
        return false;
    }
    bitstream_ = bb.bitstreamBuffer;
    frameCounter_ = 0;
    logInfo("NVENC abierto: {} {}x{} @ {} fps, {} kbps CBR, preset P{}, latencia ultrabaja", codecName(cfg.codec), cfg.width,
            cfg.height, cfg.fps, cfg.bitrateKbps, cfg.preset);
    return true;
}

void NvencEncoder::fillInitParams() {
    auto* ip = reinterpret_cast<NV_ENC_INITIALIZE_PARAMS*>(initParams_.get());
    std::memset(ip, 0, sizeof(NV_ENC_INITIALIZE_PARAMS));
    ip->version = NV_ENC_INITIALIZE_PARAMS_VER;
    ip->encodeGUID = codecGuid(cfg_.codec);
    ip->presetGUID = presetGuid(cfg_.preset);
    ip->encodeWidth = cfg_.width;
    ip->encodeHeight = cfg_.height;
    ip->darWidth = cfg_.width;
    ip->darHeight = cfg_.height;
    ip->frameRateNum = cfg_.fps;
    ip->frameRateDen = 1;
    ip->enableEncodeAsync = 0;
    ip->enablePTD = 1;
    ip->encodeConfig = reinterpret_cast<NV_ENC_CONFIG*>(encConfig_.get());
    ip->maxEncodeWidth = cfg_.width;
    ip->maxEncodeHeight = cfg_.height;
    ip->tuningInfo = NV_ENC_TUNING_INFO_ULTRA_LOW_LATENCY;
}

bool NvencEncoder::encode(ID3D11Texture2D* texture, bool forceIdr, EncodedFrame& out, std::string* err) {
    if (!encoder_) {
        if (err) *err = "el codificador no está abierto";
        return false;
    }
    void* reg = nullptr;
    if (auto it = registered_.find(texture); it != registered_.end()) {
        reg = it->second;
    } else {
        NV_ENC_REGISTER_RESOURCE rr{};
        rr.version = NV_ENC_REGISTER_RESOURCE_VER;
        rr.resourceType = NV_ENC_INPUT_RESOURCE_TYPE_DIRECTX;
        rr.width = cfg_.width;
        rr.height = cfg_.height;
        rr.pitch = 0;
        rr.resourceToRegister = texture;
        rr.bufferFormat = NV_ENC_BUFFER_FORMAT_ARGB;
        rr.bufferUsage = NV_ENC_INPUT_IMAGE;
        if (!check(api_->nvEncRegisterResource(encoder_, &rr), "nvEncRegisterResource", err)) return false;
        reg = rr.registeredResource;
        registered_[texture] = reg;
    }
    NV_ENC_MAP_INPUT_RESOURCE mr{};
    mr.version = NV_ENC_MAP_INPUT_RESOURCE_VER;
    mr.registeredResource = reg;
    if (!check(api_->nvEncMapInputResource(encoder_, &mr), "nvEncMapInputResource", err)) return false;

    NV_ENC_PIC_PARAMS pp{};
    pp.version = NV_ENC_PIC_PARAMS_VER;
    pp.inputWidth = cfg_.width;
    pp.inputHeight = cfg_.height;
    pp.inputPitch = 0;
    pp.inputBuffer = mr.mappedResource;
    pp.bufferFmt = mr.mappedBufferFmt;
    pp.outputBitstream = bitstream_;
    pp.pictureStruct = NV_ENC_PIC_STRUCT_FRAME;
    pp.frameIdx = static_cast<uint32_t>(frameCounter_);
    pp.inputTimeStamp = frameCounter_++;
    if (forceIdr) pp.encodePicFlags = NV_ENC_PIC_FLAG_FORCEIDR | NV_ENC_PIC_FLAG_OUTPUT_SPSPPS;
    const NVENCSTATUS st = api_->nvEncEncodePicture(encoder_, &pp);
    bool ok = st == NV_ENC_SUCCESS;
    if (!ok) check(st, "nvEncEncodePicture", err);
    if (ok) {
        NV_ENC_LOCK_BITSTREAM lb{};
        lb.version = NV_ENC_LOCK_BITSTREAM_VER;
        lb.outputBitstream = bitstream_;
        lb.doNotWait = 0;
        ok = check(api_->nvEncLockBitstream(encoder_, &lb), "nvEncLockBitstream", err);
        if (ok) {
            const auto* p = static_cast<const uint8_t*>(lb.bitstreamBufferPtr);
            out.data.assign(p, p + lb.bitstreamSizeInBytes);
            out.idr = lb.pictureType == NV_ENC_PIC_TYPE_IDR || lb.pictureType == NV_ENC_PIC_TYPE_I;
            api_->nvEncUnlockBitstream(encoder_, bitstream_);
            const auto info = inspect(cfg_.codec, out.data);
            out.hasParameterSets = info.hasParameterSets;
            out.idr = out.idr || info.hasIdr;
        }
    }
    api_->nvEncUnmapInputResource(encoder_, mr.mappedResource);
    return ok;
}

bool NvencEncoder::setBitrate(uint32_t kbps, std::string* err) {
    if (!encoder_) return false;
    auto* ec = reinterpret_cast<NV_ENC_CONFIG*>(encConfig_.get());
    ec->rcParams.averageBitRate = kbps * 1000;
    ec->rcParams.maxBitRate = kbps * 1000;
    ec->rcParams.vbvBufferSize = ec->rcParams.averageBitRate / std::max(1u, cfg_.fps);
    ec->rcParams.vbvInitialDelay = ec->rcParams.vbvBufferSize;
    NV_ENC_RECONFIGURE_PARAMS rp{};
    rp.version = NV_ENC_RECONFIGURE_PARAMS_VER;
    std::memcpy(&rp.reInitEncodeParams, initParams_.get(), sizeof(NV_ENC_INITIALIZE_PARAMS));
    rp.reInitEncodeParams.encodeConfig = ec;
    if (!check(api_->nvEncReconfigureEncoder(encoder_, &rp), "nvEncReconfigureEncoder", err)) return false;
    cfg_.bitrateKbps = kbps;
    return true;
}

void NvencEncoder::close() {
    if (encoder_ && api_) {
        for (auto& [tex, reg] : registered_) api_->nvEncUnregisterResource(encoder_, reg);
        if (bitstream_) api_->nvEncDestroyBitstreamBuffer(encoder_, bitstream_);
        api_->nvEncDestroyEncoder(encoder_);
    }
    registered_.clear();
    bitstream_ = nullptr;
    encoder_ = nullptr;
    api_.reset();
    if (dll_) FreeLibrary(dll_);
    dll_ = nullptr;
}

}  // namespace crvr::video
