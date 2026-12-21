package com.cardboardracing.vr

import android.content.Context
import com.cardboardracing.vr.protocol.Id128
import com.cardboardracing.vr.protocol.Transport
import java.security.SecureRandom

/** Ajustes persistentes del teléfono (SharedPreferences). */
class AppSettings(context: Context) {
    private val p = context.getSharedPreferences("crvr", Context.MODE_PRIVATE)

    /** Identificador estable y aleatorio de esta instalación. */
    val deviceId: Id128 = Id128.fromHex(p.getString("device_id", "") ?: "") ?: Id128(ByteArray(16).also { SecureRandom().nextBytes(it) }).also {
        p.edit().putString("device_id", it.toString()).apply()
    }

    var pairingToken: Id128
        get() = Id128.fromHex(p.getString("pairing_token", "") ?: "") ?: Id128()
        set(v) = p.edit().putString("pairing_token", v.toString()).apply()

    var transport: Int
        get() = p.getInt("transport", Transport.USB_ADB)
        set(v) = p.edit().putInt("transport", v).apply()

    var manualHost: String
        get() = p.getString("manual_host", "") ?: ""
        set(v) = p.edit().putString("manual_host", v).apply()

    var source: String
        get() = p.getString("source", "gameRotationVector") ?: "gameRotationVector"
        set(v) = p.edit().putString("source", v).apply()

    var sensYaw: Float
        get() = p.getFloat("sens_yaw", 1f)
        set(v) = p.edit().putFloat("sens_yaw", v).apply()
    var sensPitch: Float
        get() = p.getFloat("sens_pitch", 1f)
        set(v) = p.edit().putFloat("sens_pitch", v).apply()
    var sensRoll: Float
        get() = p.getFloat("sens_roll", 1f)
        set(v) = p.edit().putFloat("sens_roll", v).apply()

    var invYaw: Boolean
        get() = p.getBoolean("inv_yaw", false)
        set(v) = p.edit().putBoolean("inv_yaw", v).apply()
    var invPitch: Boolean
        get() = p.getBoolean("inv_pitch", false)
        set(v) = p.edit().putBoolean("inv_pitch", v).apply()
    var invRoll: Boolean
        get() = p.getBoolean("inv_roll", false)
        set(v) = p.edit().putBoolean("inv_roll", v).apply()

    var smoothing: Float
        get() = p.getFloat("smoothing", 0f)
        set(v) = p.edit().putFloat("smoothing", v).apply()

    /** Visor: "v1", "v2", "flat" (sin lentes) o "url:<URL de perfil Cardboard>". */
    var viewer: String
        get() = p.getString("viewer", "v2") ?: "v2"
        set(v) = p.edit().putString("viewer", v).apply()

    /** Reproyección rotacional en el teléfono (Fase 4). */
    var reprojection: Boolean
        get() = p.getBoolean("reprojection", true)
        set(v) = p.edit().putBoolean("reprojection", v).apply()

    /** false = parte superior del teléfono a la izquierda (apaisado normal); true = a la derecha. */
    var reverseLandscape: Boolean
        get() = p.getBoolean("reverse_landscape", false)
        set(v) = p.edit().putBoolean("reverse_landscape", v).apply()
}
