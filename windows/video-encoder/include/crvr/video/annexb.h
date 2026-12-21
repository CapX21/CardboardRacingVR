// Utilidades para bitstreams H.264/HEVC en formato Annex-B (códigos de inicio 00 00 01 / 00 00 00 01).
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "crvr/protocol.h"

namespace crvr::video {

struct NalUnit {
    size_t offset = 0;      // inicio del código de inicio
    size_t dataOffset = 0;  // primer byte de la cabecera NAL
    size_t size = 0;        // bytes desde offset hasta el siguiente código de inicio (incluido el propio código)
    uint8_t type = 0;
};

// Tipo de NAL según el códec (H.264: 5 bits; HEVC: 6 bits tras el bit prohibido).
inline uint8_t nalType(proto::Codec codec, uint8_t firstByte) {
    return codec == proto::Codec::H264 ? static_cast<uint8_t>(firstByte & 0x1F) : static_cast<uint8_t>((firstByte >> 1) & 0x3F);
}

// Lista las NAL de un access unit Annex-B.
inline std::vector<NalUnit> splitNals(proto::Codec codec, std::span<const uint8_t> data) {
    std::vector<NalUnit> out;
    const size_t n = data.size();
    auto findStart = [&](size_t from, size_t& codeLen) -> size_t {
        for (size_t i = from; i + 3 <= n; ++i) {
            if (data[i] == 0 && data[i + 1] == 0) {
                if (data[i + 2] == 1) {
                    codeLen = 3;
                    return i;
                }
                if (i + 4 <= n && data[i + 2] == 0 && data[i + 3] == 1) {
                    codeLen = 4;
                    return i;
                }
            }
        }
        return n;
    };
    size_t codeLen = 0;
    size_t pos = findStart(0, codeLen);
    while (pos < n) {
        NalUnit u;
        u.offset = pos;
        u.dataOffset = pos + codeLen;
        size_t nextLen = 0;
        const size_t next = findStart(u.dataOffset, nextLen);
        u.size = next - pos;
        if (u.dataOffset < n) u.type = nalType(codec, data[u.dataOffset]);
        out.push_back(u);
        pos = next;
        codeLen = nextLen;
    }
    return out;
}

// NAL de parámetros (H.264: SPS 7, PPS 8; HEVC: VPS 32, SPS 33, PPS 34).
inline bool isParameterSet(proto::Codec codec, uint8_t type) {
    if (codec == proto::Codec::H264) return type == 7 || type == 8;
    return type == 32 || type == 33 || type == 34;
}

// NAL de imagen IDR / IRAP (H.264: 5; HEVC: 16–21).
inline bool isIdrSlice(proto::Codec codec, uint8_t type) {
    if (codec == proto::Codec::H264) return type == 5;
    return type >= 16 && type <= 21;
}

struct AccessUnitInfo {
    bool hasParameterSets = false;
    bool hasIdr = false;
    size_t nalCount = 0;
};

inline AccessUnitInfo inspect(proto::Codec codec, std::span<const uint8_t> data) {
    AccessUnitInfo info;
    for (const auto& u : splitNals(codec, data)) {
        ++info.nalCount;
        if (isParameterSet(codec, u.type)) info.hasParameterSets = true;
        if (isIdrSlice(codec, u.type)) info.hasIdr = true;
    }
    return info;
}

}  // namespace crvr::video
