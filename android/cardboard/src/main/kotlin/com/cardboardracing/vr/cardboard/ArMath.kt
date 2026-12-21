package com.cardboardracing.vr.cardboard

import kotlin.math.PI
import kotlin.math.acos
import kotlin.math.asin
import kotlin.math.atan2
import kotlin.math.cos
import kotlin.math.sin
import kotlin.math.sqrt
import kotlin.math.tan

/**
 * Modo realidad aumentada: el escritorio del PC en una pantalla fija en la habitación, sobre la cámara del teléfono.
 *
 * Convención OpenVR (la del tracking): x derecha, y arriba, −z delante. Cuaterniones (x, y, z, w) cabeza → mundo.
 * La pantalla y su referencia son las mismas que en el PC (windows/video-encoder/.../desktop_math.h): así el ratón por
 * cabeza del PC apunta al mismo sitio que se ve.
 *
 * Dos "mundos":
 *  · el del tracking del teléfono (giroscopio, alta frecuencia, el que recibe el PC): manda la orientación de la vista;
 *  · el de ARCore (cámara, ~30–60 Hz, 6DoF): da la pose de la cámara de cada imagen y la posición de la cabeza.
 * [Alignment] estima la rotación entre ambos comparando la orientación de la cabeza en los dos cuando la cabeza está
 * casi quieta (así el retraso de la cámara no importa).
 */
object ArMath {
    private const val D2R = (PI / 180.0).toFloat()
    private const val R2D = (180.0 / PI).toFloat()

    fun mul(a: FloatArray, b: FloatArray) = Reprojection.mul(a, b)
    /** Giro entre [a] ([f] = 0) y [b] ([f] = 1), para dos giros parecidos. */
    fun between(a: FloatArray, b: FloatArray, f: Float): FloatArray {
        val s = if (a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3] < 0) -f else f
        return normalize(FloatArray(4) { a[it] * (1 - f) + b[it] * s })
    }

    fun conj(q: FloatArray) = Reprojection.conj(q)

    fun rotate(q: FloatArray, v: FloatArray): FloatArray {
        val tx = 2 * (q[1] * v[2] - q[2] * v[1]); val ty = 2 * (q[2] * v[0] - q[0] * v[2]); val tz = 2 * (q[0] * v[1] - q[1] * v[0])
        return floatArrayOf(
            v[0] + q[3] * tx + (q[1] * tz - q[2] * ty),
            v[1] + q[3] * ty + (q[2] * tx - q[0] * tz),
            v[2] + q[3] * tz + (q[0] * ty - q[1] * tx),
        )
    }

    /**
     * Ojo [eye] (0 izquierdo, 1 derecho) en el espacio de la pantalla: la cabeza está en [headPos] con la orientación [q]
     * y los ojos a ±ipd/2 sobre su eje x.
     */
    fun eyeOrigin(q: FloatArray, headPos: FloatArray, eye: Int, ipdM: Float): FloatArray {
        val off = rotate(q, floatArrayOf(if (eye == 0) -ipdM / 2 else ipdM / 2, 0f, 0f))
        return floatArrayOf(headPos[0] + off[0], headPos[1] + off[1], headPos[2] + off[2])
    }

    /**
     * Pantalla fija delante (visor de dron): la cabeza se queda siempre en la referencia, sin giro y en el origen, así que
     * la pantalla no se mueve aunque se gire o se mueva la cabeza. Solo lectura.
     */
    object HeadLocked {
        val rotation = floatArrayOf(0f, 0f, 0f, 1f)
        val position = FloatArray(3)
    }

    /** Matriz 3×3 de q en orden de columnas (glUniformMatrix3fv): M·v = rotate(q, v). */
    fun matrixOf(q: FloatArray, out: FloatArray = FloatArray(9)): FloatArray =
        Reprojection.deltaMatrix(floatArrayOf(0f, 0f, 0f, 1f), q, out)

    fun axisAngle(ax: Float, ay: Float, az: Float, rad: Float): FloatArray {
        val s = sin(rad / 2)
        return floatArrayOf(ax * s, ay * s, az * s, cos(rad / 2))
    }

    fun normalize(q: FloatArray): FloatArray {
        val n = sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]).coerceAtLeast(1e-9f)
        return floatArrayOf(q[0] / n, q[1] / n, q[2] / n, q[3] / n)
    }

    /** Ángulo (rad) entre dos orientaciones. */
    fun angleBetween(a: FloatArray, b: FloatArray): Float {
        val d = kotlin.math.abs(a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3]).coerceAtMost(1f)
        return 2f * acos(d)
    }

    fun slerp(a: FloatArray, bIn: FloatArray, t: Float): FloatArray {
        var b = bIn
        var d = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3]
        if (d < 0) { b = floatArrayOf(-b[0], -b[1], -b[2], -b[3]); d = -d }
        if (d > 0.9995f) return normalize(FloatArray(4) { a[it] + (b[it] - a[it]) * t })
        val th = acos(d)
        val s = sin(th)
        val wa = sin((1 - t) * th) / s; val wb = sin(t * th) / s
        return FloatArray(4) { a[it] * wa + b[it] * wb }
    }

    /** Dirección de la vista (−z de la cabeza) → (yaw, pitch) en grados; yaw positivo = derecha. */
    fun yawPitchOf(q: FloatArray): FloatArray {
        val f = rotate(q, floatArrayOf(0f, 0f, -1f))
        return floatArrayOf(atan2(f[0], -f[2]) * R2D, asin(f[1].coerceIn(-1f, 1f)) * R2D)
    }

    /** Rotación sin alabeo que lleva −z a la dirección (yaw, pitch): Ry(−yaw)·Rx(pitch). */
    fun rotationOf(yawDeg: Float, pitchDeg: Float): FloatArray =
        mul(axisAngle(0f, 1f, 0f, -yawDeg * D2R), axisAngle(1f, 0f, 0f, pitchDeg * D2R))

    /** Referencia al centrar: solo yaw y pitch de la cabeza (igual que referenceFrom() del PC). */
    fun referenceFrom(qHead: FloatArray): FloatArray {
        val yp = yawPitchOf(qHead)
        return rotationOf(yp[0], yp[1])
    }

    /** Pantalla virtual: tramo de cilindro vertical (o plano) a [distanceM], centrada delante de la referencia. */
    data class Screen(
        val widthDeg: Float = 100f,
        val curvature: Float = 0.25f,
        val distanceM: Float = 1.5f,
        val aspect: Float = 0.625f, // alto / ancho del escritorio
    ) {
        val width: Float get() = 2f * distanceM * tan(widthDeg.coerceIn(20f, 150f) * 0.5f * D2R)
        val height: Float get() = width * aspect
        val curved: Boolean get() = curvature > 1e-3f
        val radius: Float get() = distanceM / curvature.coerceIn(1e-3f, 1f)
        val halfArc: Float get() = width / (2f * radius)
        val centerZ: Float get() = radius - distanceM

        fun pointAt(u: Float, v: Float): FloatArray {
            val y = (0.5f - v) * height
            if (!curved) return floatArrayOf((u - 0.5f) * width, y, -distanceM)
            val phi = (u - 0.5f) * 2f * halfArc
            return floatArrayOf(radius * sin(phi), y, centerZ - radius * cos(phi))
        }

        /** Rayo (origen o, dirección d, en el espacio de la pantalla) → (u, v) del escritorio, o null si no la corta. */
        fun intersect(o: FloatArray, d: FloatArray): FloatArray? {
            if (!curved) {
                if (d[2] >= -1e-6f) return null
                val t = (-distanceM - o[2]) / d[2]
                if (t <= 0) return null
                val px = o[0] + t * d[0]; val py = o[1] + t * d[1]
                return floatArrayOf(px / width + 0.5f, 0.5f - py / height)
            }
            val cz = centerZ; val r = radius
            val a = d[0] * d[0] + d[2] * d[2]
            if (a < 1e-9f) return null
            val b = 2f * (o[0] * d[0] + (o[2] - cz) * d[2])
            val c = o[0] * o[0] + (o[2] - cz) * (o[2] - cz) - r * r
            val disc = b * b - 4 * a * c
            if (disc < 0) return null
            val t = (-b + sqrt(disc)) / (2 * a)
            if (t <= 0) return null
            val px = o[0] + t * d[0]; val py = o[1] + t * d[1]; val pz = o[2] + t * d[2]
            val phi = atan2(px, -(pz - cz))
            return floatArrayOf(phi / (2f * halfArc) + 0.5f, 0.5f - py / height)
        }
    }

    /**
     * Rotación mundo de ARCore → mundo del tracking: A tal que qTracking ≈ A·qArCore (misma cabeza, misma convención).
     * Se fija con la primera muestra, se salta a la nueva estimación si difiere más de [snapDeg] (recentrado del
     * tracking) y si no se acerca poco a poco, solo con la cabeza casi quieta (la pose de la cámara llega con retraso).
     */
    class Alignment(private val snapDeg: Float = 5f, private val stillRadPerSec: Float = 0.35f, private val rate: Float = 0.05f) {
        var value: FloatArray? = null
            private set

        fun update(qTracking: FloatArray, qArCore: FloatArray, angularSpeedRadPerSec: Float): FloatArray {
            val est = normalize(mul(qTracking, conj(qArCore)))
            val cur = value
            value = when {
                cur == null -> est
                angleBetween(cur, est) > snapDeg * D2R && angularSpeedRadPerSec < stillRadPerSec -> est
                angularSpeedRadPerSec < stillRadPerSec -> normalize(slerp(cur, est, rate))
                else -> cur
            }
            return value!!
        }

        fun reset() { value = null }
    }
}
