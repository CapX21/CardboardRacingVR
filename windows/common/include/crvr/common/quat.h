// Matemáticas de orientación en la convención de OpenVR: dextrógiro, +X derecha, +Y arriba, −Z adelante.
#pragma once

#include <algorithm>
#include <cmath>

namespace crvr {

inline constexpr float kPi = 3.14159265358979323846f;
inline constexpr float kRadToDeg = 180.0f / kPi;
inline constexpr float kDegToRad = kPi / 180.0f;

struct Vec3 {
    float x = 0, y = 0, z = 0;
    Vec3 operator+(const Vec3& b) const { return {x + b.x, y + b.y, z + b.z}; }
    Vec3 operator-(const Vec3& b) const { return {x - b.x, y - b.y, z - b.z}; }
    Vec3 operator*(float s) const { return {x * s, y * s, z * s}; }
};

inline float dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 cross(const Vec3& a, const Vec3& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline float length(const Vec3& v) { return std::sqrt(dot(v, v)); }

struct Quat {
    float x = 0, y = 0, z = 0, w = 1;

    static Quat fromAxisAngle(Vec3 axis, float angleRad) {
        const float len = length(axis);
        if (len < 1e-12f) return {};
        const float s = std::sin(angleRad * 0.5f) / len;
        return {axis.x * s, axis.y * s, axis.z * s, std::cos(angleRad * 0.5f)};
    }

    Quat operator*(const Quat& b) const {
        return {w * b.x + x * b.w + y * b.z - z * b.y,
                w * b.y - x * b.z + y * b.w + z * b.x,
                w * b.z + x * b.y - y * b.x + z * b.w,
                w * b.w - x * b.x - y * b.y - z * b.z};
    }

    Quat conjugate() const { return {-x, -y, -z, w}; }

    float norm() const { return std::sqrt(x * x + y * y + z * z + w * w); }

    Quat normalized() const {
        const float n = norm();
        if (n < 1e-12f) return {};
        return {x / n, y / n, z / n, w / n};
    }

    // v' = q · v · q*
    Vec3 rotate(const Vec3& v) const {
        const Vec3 u{x, y, z};
        const Vec3 t = cross(u, v) * 2.0f;
        return v + t * w + cross(u, t);
    }
};

// Ángulos de Euler en orden intrínseco Y (yaw) → X (pitch) → Z (roll): q = Ry · Rx · Rz.
// yaw > 0 = girar a la izquierda; pitch > 0 = mirar arriba; roll > 0 = inclinar a la izquierda.
struct EulerYXZ {
    float yaw = 0, pitch = 0, roll = 0;  // radianes
};

inline EulerYXZ toEulerYXZ(const Quat& qIn) {
    const Quat q = qIn.normalized();
    const float m02 = 2.0f * (q.x * q.z + q.w * q.y);
    const float m22 = 1.0f - 2.0f * (q.x * q.x + q.y * q.y);
    const float m12 = 2.0f * (q.y * q.z - q.w * q.x);
    const float m10 = 2.0f * (q.x * q.y + q.w * q.z);
    const float m11 = 1.0f - 2.0f * (q.x * q.x + q.z * q.z);
    EulerYXZ e;
    e.pitch = std::asin(std::clamp(-m12, -1.0f, 1.0f));
    e.yaw = std::atan2(m02, m22);
    e.roll = std::atan2(m10, m11);
    return e;
}

inline Quat fromEulerYXZ(const EulerYXZ& e) {
    return Quat::fromAxisAngle({0, 1, 0}, e.yaw) * Quat::fromAxisAngle({1, 0, 0}, e.pitch) *
           Quat::fromAxisAngle({0, 0, 1}, e.roll);
}

// Ángulo de la rotación relativa entre dos orientaciones (radianes, 0..π).
inline float angleBetween(const Quat& a, const Quat& b) {
    const Quat d = (a.conjugate() * b).normalized();
    return 2.0f * std::acos(std::clamp(std::fabs(d.w), 0.0f, 1.0f));
}

}  // namespace crvr
