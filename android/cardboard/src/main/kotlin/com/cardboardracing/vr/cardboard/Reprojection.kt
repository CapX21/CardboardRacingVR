package com.cardboardracing.vr.cardboard

/**
 * Reproyección rotacional (3DoF). Cuaterniones (x, y, z, w) cabeza→mundo en convención OpenVR (−Z delante).
 *
 * Un frame se renderizó con la orientación R; se muestra con la orientación actual C. Un píxel cuya dirección en la
 * cabeza actual es d apunta en el mundo a C·d, que en la cabeza del frame es R⁻¹·C·d. La matriz M = R⁻¹·C (3×3) se
 * aplica en el shader a cada dirección antes de buscar el texel en el frame.
 */
object Reprojection {
    fun conj(q: FloatArray) = floatArrayOf(-q[0], -q[1], -q[2], q[3])

    fun mul(a: FloatArray, b: FloatArray) = floatArrayOf(
        a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1],
        a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0],
        a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3],
        a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2],
    )

    /** Matriz 3×3 en orden de columnas (para glUniformMatrix3fv) de M = conj(render)·current. */
    fun deltaMatrix(render: FloatArray, current: FloatArray, out: FloatArray = FloatArray(9)): FloatArray {
        val q = mul(conj(render), current)
        val x = q[0]; val y = q[1]; val z = q[2]; val w = q[3]
        // Columnas
        out[0] = 1 - 2 * (y * y + z * z); out[1] = 2 * (x * y + z * w); out[2] = 2 * (x * z - y * w)
        out[3] = 2 * (x * y - z * w); out[4] = 1 - 2 * (x * x + z * z); out[5] = 2 * (y * z + x * w)
        out[6] = 2 * (x * z + y * w); out[7] = 2 * (y * z - x * w); out[8] = 1 - 2 * (x * x + y * y)
        return out
    }

    /** Aplica M (columnas) a v. */
    fun apply(m: FloatArray, v: FloatArray) = floatArrayOf(
        m[0] * v[0] + m[3] * v[1] + m[6] * v[2],
        m[1] * v[0] + m[4] * v[1] + m[7] * v[2],
        m[2] * v[0] + m[5] * v[1] + m[8] * v[2],
    )

    /**
     * Predice la orientación [dtSec] después de la muestra con la velocidad angular w (rad/s, ejes del mundo):
     * q' = exp(w·dt/2) · q. dt se limita a 50 ms para no extrapolar de más.
     */
    fun predict(q: FloatArray, w: FloatArray, dtSec: Float): FloatArray {
        val dt = dtSec.coerceIn(0f, 0.05f)
        val ax = w[0] * dt; val ay = w[1] * dt; val az = w[2] * dt
        val angle = kotlin.math.sqrt(ax * ax + ay * ay + az * az)
        if (angle < 1e-7f) return q.copyOf()
        val s = kotlin.math.sin(angle / 2) / angle
        val dq = floatArrayOf(ax * s, ay * s, az * s, kotlin.math.cos(angle / 2))
        return mul(dq, q)
    }

    /**
     * Coordenada (u, v) en [0,1]² del frame (u a la derecha, v hacia abajo) donde cae la dirección d de la cabeza del
     * frame, para un ojo con tangentes de FOV (izq, der, abajo, arriba). null si queda detrás o fuera.
     */
    fun frameUv(d: FloatArray, tan: FloatArray): FloatArray? {
        if (d[2] >= -1e-6f) return null
        val tx = d[0] / -d[2]
        val ty = d[1] / -d[2]
        val u = (tx + tan[0]) / (tan[0] + tan[1])
        val v = 1f - (ty + tan[2]) / (tan[2] + tan[3])
        return if (u in 0f..1f && v in 0f..1f) floatArrayOf(u, v) else null
    }
}
