// Dónde se ve la pantalla del PC en el visor (modo escritorio) y cómo se anuncia al teléfono en STREAM_CONFIG
// (PROTOCOL.md). Sin dependencias de Windows (se prueba en crvr_tests).
#pragma once

#include <array>
#include <cstdint>

#include "crvr/protocol.h"
#include "crvr/video/desktop_math.h"

namespace crvr::video {

enum class DesktopMode : int {
    // Fija en la habitación: el PC dibuja la pantalla virtual en estéreo con la pose de la cabeza (layout 0) y el ratón
    // puede seguir a la cabeza.
    Room = 0,
    // Fija delante de los ojos, como un visor de dron: el PC envía el escritorio plano y el teléfono lo dibuja siempre
    // en el mismo sitio de la vista, sin cámara ni giro de cabeza (layout 2). El ratón es siempre el físico.
    Fixed = 1,
    // Realidad aumentada: el PC envía el escritorio plano y el teléfono lo coloca sobre su cámara (layout 1).
    Ar = 2,
};

inline constexpr int kDesktopModeCount = 3;

// El PC envía el escritorio plano (a su resolución, con el cursor dibujado) y el teléfono dibuja la pantalla.
inline bool desktopFlat(DesktopMode m) { return m != DesktopMode::Room; }

inline uint16_t desktopLayout(DesktopMode m) {
    switch (m) {
        case DesktopMode::Ar: return 1;
        case DesktopMode::Fixed: return 2;
        default: return 0;
    }
}

// Pantalla por defecto de cada modo. Fija delante: más estrecha que el campo de visión de un visor Cardboard (~90°)
// para verla entera sin girar la cabeza, y plana como la imagen de unas gafas FPV.
inline ScreenGeometry defaultGeometry(DesktopMode m) {
    ScreenGeometry g;
    if (m == DesktopMode::Fixed) {
        g.widthDeg = 70.0f;
        g.curvature = 0.0f;
        g.distanceM = 2.0f;
    }
    return g;
}

// Campo de visión de cada ojo del visor en tangentes: izquierda, derecha, arriba, abajo (= host::EyeTangents).
using EyeFovTangents = std::array<std::array<float, 4>, 2>;

// Pantalla fija delante: ¿ven los dos ojos sus cuatro esquinas sin girar la cabeza? Los ojos están en (±ipd/2, 0, 0)
// mirando a −z, como los dibuja el teléfono. Las esquinas son los puntos más extremos también en la pantalla curva.
inline bool fitsInView(const ScreenGeometry& g, float ipdM, const EyeFovTangents& tan) {
    for (int e = 0; e < 2; ++e) {
        const float ex = (e == 0 ? -0.5f : 0.5f) * ipdM;
        for (float u : {0.0f, 1.0f})
            for (float v : {0.0f, 1.0f}) {
                const Vec3 p = g.pointAt(u, v);
                const float depth = -p.z;
                if (depth < 1e-3f) return false;  // tan curva y ancha que el borde queda al lado o detrás del ojo
                const float tx = (p.x - ex) / depth, ty = p.y / depth;
                const auto& t = tan[static_cast<size_t>(e)];
                if (tx < -t[0] || tx > t[1] || ty > t[2] || ty < -t[3]) return false;
            }
    }
    return true;
}

// Mayor tamaño (grados, de 20 a 150) con el que la pantalla fija delante se ve entera con esa curvatura, distancia y
// aspecto; 0 si ni siquiera la de 20° cabe.
inline float maxFittingWidthDeg(ScreenGeometry g, float ipdM, const EyeFovTangents& tan) {
    g.widthDeg = 20.0f;
    if (!fitsInView(g, ipdM, tan)) return 0.0f;
    float lo = 20.0f, hi = 150.0f;
    for (int i = 0; i < 24; ++i) {
        g.widthDeg = 0.5f * (lo + hi);
        (fitsInView(g, ipdM, tan) ? lo : hi) = g.widthDeg;
    }
    return lo;
}

// Pone layout y, si el teléfono dibuja la pantalla, su geometría en eyeFov[0] (ancho en grados, curvatura, distancia).
// Llamar DESPUÉS de rellenar el FOV de los ojos: en los modos planos eyeFov[0] no lleva FOV.
inline void applyDesktopLayout(proto::StreamConfig& sc, DesktopMode m, const ScreenGeometry& g) {
    sc.layout = desktopLayout(m);
    if (desktopFlat(m)) sc.eyeFov[0] = {g.widthDeg, g.curvature, g.distanceM, 0.0f};
}

}  // namespace crvr::video
