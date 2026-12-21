// Geometría de la pantalla virtual del modo escritorio y mapeo cabeza → ratón. Sin dependencias de Windows (se prueba
// en crvr_tests).
//
// Convención OpenVR: x derecha, y arriba, −z hacia delante. Ángulos en grados: yaw positivo = derecha, pitch
// positivo = arriba.
//
// Pantalla: un tramo de cilindro vertical (o un plano si la curvatura es 0) a `distanceM` del ojo, centrado delante.
// `widthDeg` es el ángulo horizontal que ocuparía la pantalla PLANA equivalente; la curvatura mantiene la anchura
// (longitud del arco), así que al curvarla los bordes se acercan y la imagen envuelve un poco.
//   curvature = 0 → plano; 1 → cilindro con centro en el ojo (todos los puntos a la misma distancia).
//
// Ratón: el cursor está siempre en el centro de la vista. Con la cabeza en (yaw, pitch) respecto a la referencia,
// el ángulo del cursor sobre la pantalla es  a = clamp(g·clamp(ángulo, −límite, +límite), bordes)  con ganancia g y
// límite propios de cada lado. La pantalla se gira lo justo para que ese punto quede en el centro de la vista:
//   ganancia 1 y dentro de límites → la pantalla queda fija en el espacio (lo más natural);
//   ganancia > 1 → menos giro de cabeza para llegar al borde (la pantalla se desplaza un poco con la cabeza);
//   pasado el límite o el borde → el cursor se detiene y la pantalla acompaña a la cabeza.
#pragma once

#include <algorithm>
#include <cmath>
#include <optional>

namespace crvr::video {

struct Vec3 {
    float x = 0, y = 0, z = 0;
};

struct Quat {
    float x = 0, y = 0, z = 0, w = 1;
};

inline Quat qmul(const Quat& a, const Quat& b) {
    return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
            a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}
inline Quat qconj(const Quat& q) { return {-q.x, -q.y, -q.z, q.w}; }
inline Quat qaxis(float ax, float ay, float az, float rad) {
    const float s = std::sin(rad * 0.5f);
    return {ax * s, ay * s, az * s, std::cos(rad * 0.5f)};
}
inline Vec3 qrot(const Quat& q, const Vec3& v) {
    const Vec3 t{2 * (q.y * v.z - q.z * v.y), 2 * (q.z * v.x - q.x * v.z), 2 * (q.x * v.y - q.y * v.x)};
    return {v.x + q.w * t.x + (q.y * t.z - q.z * t.y), v.y + q.w * t.y + (q.z * t.x - q.x * t.z),
            v.z + q.w * t.z + (q.x * t.y - q.y * t.x)};
}

inline constexpr float kDegToRad = 3.14159265358979f / 180.0f;
inline constexpr float kRadToDeg = 180.0f / 3.14159265358979f;

struct YawPitch {
    float yaw = 0, pitch = 0;  // grados
};

// Dirección de la vista (−z de la cabeza) → yaw/pitch.
inline YawPitch yawPitchOf(const Quat& q) {
    const Vec3 f = qrot(q, {0, 0, -1});
    return {std::atan2(f.x, -f.z) * kRadToDeg, std::asin(std::clamp(f.y, -1.0f, 1.0f)) * kRadToDeg};
}
inline Vec3 dirOf(const YawPitch& a) {
    const float y = a.yaw * kDegToRad, p = a.pitch * kDegToRad;
    return {std::sin(y) * std::cos(p), std::sin(p), -std::cos(y) * std::cos(p)};
}
// Rotación sin alabeo que lleva −z a dirOf(a): R = Ry(−yaw)·Rx(pitch).
inline Quat rotationOf(const YawPitch& a) {
    return qmul(qaxis(0, 1, 0, -a.yaw * kDegToRad), qaxis(1, 0, 0, a.pitch * kDegToRad));
}

struct ScreenGeometry {
    float widthDeg = 100.0f;   // ángulo horizontal de la pantalla plana equivalente (20–150)
    float curvature = 0.25f;   // 0 plano … 1 cilindro centrado en el ojo
    float distanceM = 1.5f;    // distancia al centro de la pantalla (afecta solo al estéreo)
    float aspect = 0.625f;     // alto / ancho del escritorio (1200/1920)

    float width() const { return 2.0f * distanceM * std::tan(std::clamp(widthDeg, 20.0f, 150.0f) * 0.5f * kDegToRad); }
    float height() const { return width() * aspect; }
    bool curved() const { return curvature > 1e-3f; }
    float radius() const { return distanceM / std::clamp(curvature, 1e-3f, 1.0f); }
    float halfArc() const { return width() / (2.0f * radius()); }  // radianes
    float centerZ() const { return radius() - distanceM; }          // eje del cilindro en (0, *, centerZ)

    Vec3 pointAt(float u, float v) const {
        const float y = (0.5f - v) * height();
        if (!curved()) return {(u - 0.5f) * width(), y, -distanceM};
        const float phi = (u - 0.5f) * 2.0f * halfArc();
        return {radius() * std::sin(phi), y, centerZ() - radius() * std::cos(phi)};
    }

    struct Hit {
        float u = 0, v = 0;
    };
    // Rayo (origen o, dirección d) → coordenadas (u, v) del escritorio; nullopt si no corta la superficie de la pantalla.
    // u, v pueden quedar fuera de [0, 1] (el rayo pasa por fuera del escritorio).
    std::optional<Hit> intersect(const Vec3& o, const Vec3& d) const {
        Vec3 p;
        if (!curved()) {
            if (d.z >= -1e-6f) return std::nullopt;
            const float t = (-distanceM - o.z) / d.z;
            if (t <= 0) return std::nullopt;
            p = {o.x + t * d.x, o.y + t * d.y, o.z + t * d.z};
            return Hit{p.x / width() + 0.5f, 0.5f - p.y / height()};
        }
        const float cz = centerZ(), r = radius();
        const float a = d.x * d.x + d.z * d.z;
        if (a < 1e-9f) return std::nullopt;
        const float b = 2.0f * (o.x * d.x + (o.z - cz) * d.z);
        const float c = o.x * o.x + (o.z - cz) * (o.z - cz) - r * r;
        const float disc = b * b - 4 * a * c;
        if (disc < 0) return std::nullopt;
        const float t = (-b + std::sqrt(disc)) / (2 * a);  // raíz lejana: el ojo está dentro del cilindro
        if (t <= 0) return std::nullopt;
        p = {o.x + t * d.x, o.y + t * d.y, o.z + t * d.z};
        const float phi = std::atan2(p.x, -(p.z - cz));
        return Hit{phi / (2.0f * halfArc()) + 0.5f, 0.5f - p.y / height()};
    }

    // Ángulos (vistos desde el ojo) de los bordes: derecha (= izquierda por simetría) y arriba (= abajo).
    YawPitch edges() const {
        const Vec3 r = pointAt(1.0f, 0.5f);
        return {std::atan2(r.x, -r.z) * kRadToDeg, std::atan2(height() * 0.5f, distanceM) * kRadToDeg};
    }
};

struct HeadMouseConfig {
    float gainLeft = 1.0f, gainRight = 1.0f, gainUp = 1.0f, gainDown = 1.0f;          // 0,1–5
    float limitLeft = 60.0f, limitRight = 60.0f, limitUp = 45.0f, limitDown = 45.0f;  // grados de giro de cabeza
};

// Ángulo del cursor sobre la pantalla para una cabeza en `head` (relativa a la referencia).
inline YawPitch cursorAngles(const YawPitch& head, const HeadMouseConfig& c, const ScreenGeometry& g) {
    const YawPitch e = g.edges();
    const float yaw = std::clamp(head.yaw, -std::max(c.limitLeft, 0.0f), std::max(c.limitRight, 0.0f));
    const float pitch = std::clamp(head.pitch, -std::max(c.limitDown, 0.0f), std::max(c.limitUp, 0.0f));
    YawPitch a{yaw * (yaw < 0 ? c.gainLeft : c.gainRight), pitch * (pitch < 0 ? c.gainDown : c.gainUp)};
    a.yaw = std::clamp(a.yaw, -e.yaw, e.yaw);
    a.pitch = std::clamp(a.pitch, -e.pitch, e.pitch);
    return a;
}

// Ángulo → (u, v) del escritorio, desde el centro de los ojos. Se limita a [0, 1] (las esquinas del cilindro).
inline ScreenGeometry::Hit uvOfAngles(const YawPitch& a, const ScreenGeometry& g) {
    ScreenGeometry::Hit h{0.5f, 0.5f};
    if (auto hit = g.intersect({0, 0, 0}, dirOf(a))) h = *hit;
    h.u = std::clamp(h.u, 0.0f, 1.0f);
    h.v = std::clamp(h.v, 0.0f, 1.0f);
    return h;
}

// (u, v) → ángulo visto desde el centro de los ojos (inversa de uvOfAngles dentro de la pantalla).
inline YawPitch anglesOfUv(float u, float v, const ScreenGeometry& g) {
    const Vec3 p = g.pointAt(u, v);
    const float hz = std::sqrt(p.x * p.x + p.z * p.z);
    return {std::atan2(p.x, -p.z) * kRadToDeg, std::atan2(p.y, hz) * kRadToDeg};
}

struct DesktopViewState {
    Quat render;               // ojo → espacio de la pantalla (lo usa el shader)
    float cursorU = 0.5f, cursorV = 0.5f;
    YawPitch head;             // cabeza respecto a la referencia (diagnóstico)
};

// qRef: referencia (yaw/pitch al centrar, sin alabeo). qHead: orientación actual de la cabeza.
// headMouse = true: el cursor sigue a la cabeza (y queda en el centro de la vista).
// headMouse = false: el cursor está en (realU, realV) (ratón físico) y la pantalla queda fija en el espacio.
inline DesktopViewState computeDesktopView(const Quat& qRef, const Quat& qHead, bool headMouse, const HeadMouseConfig& c,
                                           const ScreenGeometry& g, float realU = 0.5f, float realV = 0.5f) {
    DesktopViewState s;
    const Quat rel = qmul(qconj(qRef), qHead);
    s.head = yawPitchOf(rel);
    if (!headMouse) {
        s.render = rel;
        s.cursorU = realU;
        s.cursorV = realV;
        return s;
    }
    const YawPitch a = cursorAngles(s.head, c, g);
    const ScreenGeometry::Hit uv = uvOfAngles(a, g);
    s.cursorU = uv.u;
    s.cursorV = uv.v;
    // A lleva la dirección del cursor a la de la vista: A = R(cabeza)·R(cursor)⁻¹; render = A⁻¹·rel.
    const YawPitch ac = anglesOfUv(uv.u, uv.v, g);  // ángulo exacto tras limitar a [0, 1]
    const Quat anchor = qmul(rotationOf(s.head), qconj(rotationOf(ac)));
    s.render = qmul(qconj(anchor), rel);
    return s;
}

// Referencia al centrar: solo yaw y pitch de la cabeza (sin alabeo, para que la pantalla no salga torcida).
inline Quat referenceFrom(const Quat& qHead) { return rotationOf(yawPitchOf(qHead)); }

}  // namespace crvr::video
