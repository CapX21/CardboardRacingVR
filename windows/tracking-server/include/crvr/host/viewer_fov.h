// FOV del visor que informa el teléfono (SET_PARAM viewer.fov*, Fase 4) → tangentes por ojo para el stream.
#pragma once

#include <array>
#include <cmath>
#include <optional>

#include "crvr/host/host_server.h"

namespace crvr::host {

// Tangentes por ojo en el orden izquierda, derecha, arriba, abajo (el de StreamConfig y del patrón de prueba).
using EyeTangents = std::array<std::array<float, 4>, 2>;

// Margen de FOV extra que se renderiza para que la reproyección del teléfono tenga imagen en los bordes.
inline constexpr float kDefaultOverscan = 0.10f;

inline std::optional<EyeTangents> viewerTangents(const HostSnapshot& s, float overscan = kDefaultOverscan) {
    double l = -1, r = -1, d = -1, u = -1;
    for (const auto& p : s.phoneParams) {
        if (p.valueType != proto::SetParam::ValueType::Number) continue;
        if (p.key == proto::param::kViewerFovLeft) l = p.number;
        else if (p.key == proto::param::kViewerFovRight) r = p.number;
        else if (p.key == proto::param::kViewerFovDown) d = p.number;
        else if (p.key == proto::param::kViewerFovUp) u = p.number;
    }
    if (l <= 0 || r <= 0 || d <= 0 || u <= 0) return std::nullopt;
    auto t = [&](double deg) { return static_cast<float>(std::tan(deg * 3.14159265358979 / 180.0)) * (1.0f + overscan); };
    // Ojo izquierdo tal cual; el derecho es su espejo (izquierda ↔ derecha).
    return EyeTangents{{{t(l), t(r), t(u), t(d)}, {t(r), t(l), t(u), t(d)}}};
}

}  // namespace crvr::host
