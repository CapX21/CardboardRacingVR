package com.cardboardracing.vr.tracking

import kotlin.math.PI
import kotlin.math.abs

/**
 * Convierte la orientación de Android (mundo Z arriba, ejes del dispositivo) a la convención de OpenVR
 * (+X derecha, +Y arriba, −Z adelante) y aplica recentrado, sensibilidad, inversión de ejes y filtro.
 * Lógica pura (sin APIs de Android) para poder probarla en la JVM.
 *
 *   q_openvr = Q_WA · q_android · Q_DH(rotación de pantalla)
 *   Q_WA: mundo Android → mundo OpenVR, (x, y, z) → (x, z, −y) = rotación de −90° en X.
 *   Q_DH: ejes de la cabeza → ejes del dispositivo, con la pantalla mirando a los ojos.
 */
class OrientationPipeline {
    /** Surface.ROTATION_0..3 (1 = apaisado con la parte superior del teléfono a la izquierda). */
    @Volatile var displayRotation: Int = 1

    @Volatile var sensitivityYaw = 1f
    @Volatile var sensitivityPitch = 1f
    @Volatile var sensitivityRoll = 1f
    @Volatile var invertYaw = false
    @Volatile var invertPitch = false
    @Volatile var invertRoll = false

    /** 0 = sin filtro; hasta 0.95 = suavizado fuerte de los movimientos lentos (filtro adaptativo tipo One Euro). */
    @Volatile var smoothing = 0f

    private var recenterQ = Quat.IDENTITY
    private var lastRaw: Quat? = null
    private var lastOut: Quat? = null
    private var lastOutT: Long? = null
    private var filtered: Quat? = null
    private var lastRawForSpeed: Quat? = null
    @Volatile var recenterPending = false
        private set

    data class Result(val orientation: Quat, val angularVelocity: Vec3, val recentered: Boolean)

    val mappingIsIdentity: Boolean
        get() = sensitivityYaw == 1f && sensitivityPitch == 1f && sensitivityRoll == 1f && !invertYaw && !invertPitch && !invertRoll

    fun androidToOpenVr(qAndroid: Quat): Quat = (Q_WA * qAndroid * deviceToHead(displayRotation)).normalized()

    /** mode 0: solo yaw (el frente actual pasa a ser −Z). mode 1: la orientación actual pasa a ser la identidad. */
    fun recenter(mode: Int) {
        val raw = lastRaw ?: return
        recenterQ = if (mode == 1) {
            raw.conjugate()
        } else {
            Quat.fromAxisAngle(Vec3(0f, 1f, 0f), -raw.toEulerYXZ().yaw)
        }
        filtered = null
        lastOut = null
        recenterPending = true
    }

    fun reset() {
        recenterQ = Quat.IDENTITY
        lastRaw = null
        lastOut = null
        lastOutT = null
        filtered = null
        lastRawForSpeed = null
    }

    /**
     * @param qAndroid orientación del dispositivo en el mundo de Android
     * @param tNs instante de la muestra (reloj del teléfono)
     * @param gyroDevice velocidad angular en ejes del dispositivo (rad/s), o null
     */
    fun process(qAndroid: Quat, tNs: Long, gyroDevice: Vec3?): Result {
        val raw = androidToOpenVr(qAndroid)
        lastRaw = raw
        var q = (recenterQ * raw).normalized()
        val identity = mappingIsIdentity
        if (!identity) {
            val e = q.toEulerYXZ()
            q = EulerYXZ(
                e.yaw * sensitivityYaw * (if (invertYaw) -1f else 1f),
                e.pitch * sensitivityPitch * (if (invertPitch) -1f else 1f),
                e.roll * sensitivityRoll * (if (invertRoll) -1f else 1f),
            ).toQuat()
        }

        val prevT = lastOutT
        val dt = if (prevT != null && tNs > prevT) (tNs - prevT) / 1e9f else 0f
        val s = smoothing
        if (s > 0f && dt > 0f) {
            val prev = filtered ?: q
            val speed = lastRawForSpeed?.let { Quat.angleBetween(it, q) / dt } ?: 0f
            val minCutoff = 15f + (0.8f - 15f) * (s / 0.95f).coerceIn(0f, 1f)
            val cutoff = minCutoff + 1.5f * speed
            val tau = 1f / (2f * PI.toFloat() * cutoff)
            val alpha = 1f / (1f + tau / dt)
            lastRawForSpeed = q
            q = Quat.slerp(prev, q, alpha)
            filtered = q
        } else {
            lastRawForSpeed = q
            filtered = q
        }

        val omega = if (gyroDevice != null && identity && s <= 0f) {
            (recenterQ * Q_WA * qAndroid).rotate(gyroDevice)
        } else {
            val prev = lastOut
            if (prev != null && dt > 0f) (q * prev.conjugate()).toRotationVector() * (1f / dt) else Vec3.ZERO
        }
        lastOut = q
        lastOutT = tNs
        val rec = recenterPending
        recenterPending = false
        return Result(q, omega, rec)
    }

    companion object {
        private const val H = 0.70710677f
        /** Mundo Android → mundo OpenVR: −90° alrededor de X. */
        val Q_WA = Quat(-H, 0f, 0f, H)

        fun deviceToHead(rotation: Int): Quat = when (rotation and 3) {
            0 -> Quat.IDENTITY                 // vertical (pruebas en la mesa)
            1 -> Quat(0f, 0f, -H, H)          // ROTATION_90: parte superior a la izquierda
            2 -> Quat(0f, 0f, 1f, 0f)          // ROTATION_180
            else -> Quat(0f, 0f, H, H)        // ROTATION_270: parte superior a la derecha
        }

        fun nearlyEqual(a: Float, b: Float, eps: Float = 1e-4f) = abs(a - b) <= eps
    }
}
