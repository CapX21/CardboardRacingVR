package com.cardboardracing.vr.tracking

import kotlin.math.abs
import kotlin.math.sqrt

/**
 * Fusión de sensores tipo Mahony en el marco del mundo de Android (Z hacia arriba).
 * La orientación q lleva vectores del dispositivo al mundo: v_mundo = q · v_disp · q*.
 *
 * - Giroscopio: integración exacta por paso (alta frecuencia, sin deriva de corto plazo).
 * - Acelerómetro: corrige inclinación (pitch/roll) solo cuando |a| ≈ g (sin aceleraciones bruscas).
 * - Magnetómetro (opcional): corrige yaw. Poco fiable cerca de bases direct drive o estructuras de acero.
 */
class MahonyFilter(
    var kp: Float = 0.5f,
    var ki: Float = 0.0f,
    var kpMag: Float = 0.15f,
) {
    var q: Quat = Quat.IDENTITY
        private set
    var initialized = false
        private set
    private var integral = Vec3.ZERO

    fun reset() {
        q = Quat.IDENTITY
        initialized = false
        integral = Vec3.ZERO
    }

    /** Inicializa la inclinación a partir de la gravedad medida (el acelerómetro en reposo apunta hacia arriba). */
    fun initFromAccel(accel: Vec3) {
        if (accel.length() < 1e-3f) return
        q = Quat.fromTwoVectors(accel, Vec3(0f, 0f, 1f))
        integral = Vec3.ZERO
        initialized = true
    }

    /**
     * @param gyro rad/s en ejes del dispositivo (ya sin sesgo)
     * @param accel m/s² en ejes del dispositivo, o null
     * @param mag µT en ejes del dispositivo, o null para no corregir el yaw
     */
    fun update(gyro: Vec3, accel: Vec3?, mag: Vec3?, dt: Float) {
        if (dt <= 0f || dt > 0.1f) return
        if (!initialized) {
            if (accel != null) initFromAccel(accel) else return
        }
        var err = Vec3.ZERO
        if (accel != null) {
            val g = accel.length()
            if (abs(g - GRAVITY) < 0.15f * GRAVITY) {
                val a = accel * (1f / g)
                // "Arriba" del mundo visto desde el dispositivo: tercera fila de la matriz de q.
                val v = Vec3(2f * (q.x * q.z - q.w * q.y), 2f * (q.y * q.z + q.w * q.x), 1f - 2f * (q.x * q.x + q.y * q.y))
                err = err + a.cross(v) * kp
            }
        }
        if (mag != null && mag.length() > 1e-3f) {
            val m = mag.normalized()
            val h = q.rotate(m) // campo en el mundo
            val b = Vec3(0f, sqrt(h.x * h.x + h.y * h.y), h.z) // referencia: componente horizontal hacia +Y
            val w = q.conjugate().rotate(b)
            err = err + m.cross(w) * kpMag
        }
        if (ki > 0f) integral = integral + err * (ki * dt)
        val omega = gyro + err + integral
        q = (q * Quat.fromRotationVector(omega * dt)).normalized()
    }

    companion object {
        const val GRAVITY = 9.80665f
    }
}

/**
 * Corrección continua de deriva: mientras el giroscopio indica reposo (|ω − sesgo| < [stillThreshold]) durante
 * más de [settleNs], el sesgo se acerca lentamente a la lectura (constante de tiempo [timeConstantS]).
 * Reduce la deriva de yaw de la fusión propia en los momentos de cabeza quieta.
 */
class GyroBiasTracker(
    private val stillThreshold: Float = 0.02f, // rad/s
    private val settleNs: Long = 1_000_000_000L,
    private val timeConstantS: Float = 4f,
) {
    var bias = Vec3.ZERO
    private var stillSince = -1L
    private var lastT = -1L

    fun update(rawGyro: Vec3, tNs: Long): Vec3 {
        val dt = if (lastT >= 0 && tNs > lastT) (tNs - lastT) / 1e9f else 0f
        lastT = tNs
        if ((rawGyro - bias).length() < stillThreshold) {
            if (stillSince < 0) stillSince = tNs
            if (tNs - stillSince >= settleNs && dt > 0f) {
                val alpha = (dt / timeConstantS).coerceAtMost(1f)
                bias = bias + (rawGyro - bias) * alpha
            }
        } else {
            stillSince = -1L
        }
        return rawGyro - bias
    }
}

/**
 * Estima el sesgo residual del giroscopio con el teléfono quieto.
 * Si detecta movimiento, reinicia la ventana. Termina cuando acumula [durationNs] de reposo.
 */
class GyroCalibrator(
    private val durationNs: Long = 1_500_000_000L,
    private val motionThreshold: Float = 0.08f, // rad/s
    private val timeoutNs: Long = 15_000_000_000L,
) {
    enum class State { IDLE, COLLECTING, DONE, FAILED }

    var state = State.IDLE
        private set
    var bias = Vec3.ZERO
        private set
    private var sum = Vec3.ZERO
    private var count = 0
    private var windowStart = 0L
    private var startedAt = 0L

    val calibrated: Boolean get() = state == State.DONE || (state == State.COLLECTING && hasPrevious)
    private var hasPrevious = false

    fun start(nowNs: Long) {
        state = State.COLLECTING
        sum = Vec3.ZERO
        count = 0
        windowStart = nowNs
        startedAt = nowNs
    }

    /** Devuelve true en la muestra en la que termina la calibración. */
    fun feed(rawGyro: Vec3, tNs: Long): Boolean {
        if (state != State.COLLECTING) return false
        if ((rawGyro - bias).length() > motionThreshold && rawGyro.length() > motionThreshold) {
            sum = Vec3.ZERO
            count = 0
            windowStart = tNs
            if (tNs - startedAt > timeoutNs) state = State.FAILED
            return false
        }
        sum = sum + rawGyro
        count++
        if (tNs - windowStart >= durationNs && count > 50) {
            bias = sum * (1f / count)
            state = State.DONE
            hasPrevious = true
            return true
        }
        return false
    }
}
