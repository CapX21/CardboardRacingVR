package com.cardboardracing.vr.tracking

import kotlin.math.abs
import kotlin.math.acos
import kotlin.math.asin
import kotlin.math.atan2
import kotlin.math.cos
import kotlin.math.max
import kotlin.math.sin
import kotlin.math.sqrt

const val DEG = (Math.PI / 180.0).toFloat()

data class Vec3(val x: Float, val y: Float, val z: Float) {
    operator fun plus(o: Vec3) = Vec3(x + o.x, y + o.y, z + o.z)
    operator fun minus(o: Vec3) = Vec3(x - o.x, y - o.y, z - o.z)
    operator fun times(s: Float) = Vec3(x * s, y * s, z * s)
    fun dot(o: Vec3) = x * o.x + y * o.y + z * o.z
    fun cross(o: Vec3) = Vec3(y * o.z - z * o.y, z * o.x - x * o.z, x * o.y - y * o.x)
    fun length() = sqrt(dot(this))
    fun normalized(): Vec3 {
        val l = length()
        return if (l < 1e-12f) ZERO else this * (1f / l)
    }

    companion object {
        val ZERO = Vec3(0f, 0f, 0f)
    }
}

/** Cuaternión unitario x, y, z, w. v' = q · v · q*. */
data class Quat(val x: Float, val y: Float, val z: Float, val w: Float) {
    operator fun times(b: Quat) = Quat(
        w * b.x + x * b.w + y * b.z - z * b.y,
        w * b.y - x * b.z + y * b.w + z * b.x,
        w * b.z + x * b.y - y * b.x + z * b.w,
        w * b.w - x * b.x - y * b.y - z * b.z,
    )

    fun conjugate() = Quat(-x, -y, -z, w)
    fun norm() = sqrt(x * x + y * y + z * z + w * w)
    fun normalized(): Quat {
        val n = norm()
        return if (n < 1e-12f) IDENTITY else Quat(x / n, y / n, z / n, w / n)
    }

    fun rotate(v: Vec3): Vec3 {
        val u = Vec3(x, y, z)
        val t = u.cross(v) * 2f
        return v + t * w + u.cross(t)
    }

    /** Rotación equivalente expresada como vector eje·ángulo (rad). */
    fun toRotationVector(): Vec3 {
        val q = if (w < 0) Quat(-x, -y, -z, -w) else this
        val s = sqrt(q.x * q.x + q.y * q.y + q.z * q.z)
        if (s < 1e-9f) return Vec3(q.x * 2f, q.y * 2f, q.z * 2f)
        val angle = 2f * atan2(s, q.w)
        return Vec3(q.x, q.y, q.z) * (angle / s)
    }

    companion object {
        val IDENTITY = Quat(0f, 0f, 0f, 1f)

        fun fromAxisAngle(axis: Vec3, angle: Float): Quat {
            val a = axis.normalized()
            val s = sin(angle * 0.5f)
            return Quat(a.x * s, a.y * s, a.z * s, cos(angle * 0.5f))
        }

        fun fromRotationVector(v: Vec3): Quat {
            val angle = v.length()
            return if (angle < 1e-9f) Quat(v.x * 0.5f, v.y * 0.5f, v.z * 0.5f, 1f).normalized() else fromAxisAngle(v, angle)
        }

        /** Rotación mínima que lleva [from] a [to]. */
        fun fromTwoVectors(from: Vec3, to: Vec3): Quat {
            val f = from.normalized()
            val t = to.normalized()
            val d = f.dot(t)
            if (d < -0.999999f) {
                var axis = Vec3(1f, 0f, 0f).cross(f)
                if (axis.length() < 1e-6f) axis = Vec3(0f, 1f, 0f).cross(f)
                return fromAxisAngle(axis, Math.PI.toFloat())
            }
            val c = f.cross(t)
            return Quat(c.x, c.y, c.z, 1f + d).normalized()
        }

        /** Desde el vector de rotación de Android (TYPE_*ROTATION_VECTOR): x·sin(θ/2), y·sin(θ/2), z·sin(θ/2) [, cos(θ/2)]. */
        fun fromAndroidRotationVector(v: FloatArray): Quat {
            val x = v[0]
            val y = v[1]
            val z = v[2]
            val w = if (v.size >= 4) v[3] else sqrt(max(0f, 1f - x * x - y * y - z * z))
            return Quat(x, y, z, w).normalized()
        }

        /** Desde una matriz de rotación por filas. */
        fun fromMatrix(m00: Float, m01: Float, m02: Float, m10: Float, m11: Float, m12: Float, m20: Float, m21: Float, m22: Float): Quat {
            val tr = m00 + m11 + m22
            return when {
                tr > 0 -> {
                    val s = sqrt(tr + 1f) * 2f
                    Quat((m21 - m12) / s, (m02 - m20) / s, (m10 - m01) / s, 0.25f * s)
                }
                m00 > m11 && m00 > m22 -> {
                    val s = sqrt(1f + m00 - m11 - m22) * 2f
                    Quat(0.25f * s, (m01 + m10) / s, (m02 + m20) / s, (m21 - m12) / s)
                }
                m11 > m22 -> {
                    val s = sqrt(1f + m11 - m00 - m22) * 2f
                    Quat((m01 + m10) / s, 0.25f * s, (m12 + m21) / s, (m02 - m20) / s)
                }
                else -> {
                    val s = sqrt(1f + m22 - m00 - m11) * 2f
                    Quat((m02 + m20) / s, (m12 + m21) / s, 0.25f * s, (m10 - m01) / s)
                }
            }.normalized()
        }

        fun slerp(a: Quat, bIn: Quat, t: Float): Quat {
            var b = bIn
            var d = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w
            if (d < 0) {
                b = Quat(-b.x, -b.y, -b.z, -b.w)
                d = -d
            }
            if (d > 0.9995f) {
                return Quat(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t).normalized()
            }
            val theta = acos(d.coerceIn(-1f, 1f))
            val s = sin(theta)
            val wa = sin((1 - t) * theta) / s
            val wb = sin(t * theta) / s
            return Quat(a.x * wa + b.x * wb, a.y * wa + b.y * wb, a.z * wa + b.z * wb, a.w * wa + b.w * wb)
        }

        fun angleBetween(a: Quat, b: Quat): Float {
            val d = (a.conjugate() * b).normalized()
            return 2f * acos(abs(d.w).coerceIn(0f, 1f))
        }
    }
}

/**
 * Euler en convención OpenVR, orden intrínseco Y → X → Z (q = Ry·Rx·Rz).
 * yaw > 0 = mirar a la izquierda, pitch > 0 = mirar arriba, roll > 0 = inclinar a la izquierda (radianes).
 */
data class EulerYXZ(val yaw: Float, val pitch: Float, val roll: Float)

fun Quat.toEulerYXZ(): EulerYXZ {
    val q = normalized()
    val m02 = 2f * (q.x * q.z + q.w * q.y)
    val m22 = 1f - 2f * (q.x * q.x + q.y * q.y)
    val m12 = 2f * (q.y * q.z - q.w * q.x)
    val m10 = 2f * (q.x * q.y + q.w * q.z)
    val m11 = 1f - 2f * (q.x * q.x + q.z * q.z)
    return EulerYXZ(atan2(m02, m22), asin((-m12).coerceIn(-1f, 1f)), atan2(m10, m11))
}

fun EulerYXZ.toQuat(): Quat =
    Quat.fromAxisAngle(Vec3(0f, 1f, 0f), yaw) * Quat.fromAxisAngle(Vec3(1f, 0f, 0f), pitch) * Quat.fromAxisAngle(Vec3(0f, 0f, 1f), roll)
