package com.cardboardracing.vr

import android.app.Activity
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.media.MediaCodecInfo
import android.media.MediaCodecInfo.VideoCapabilities.PerformancePoint
import android.media.MediaCodecList
import android.os.BatteryManager
import android.os.Build
import android.os.PowerManager
import com.cardboardracing.vr.protocol.Codec
import com.cardboardracing.vr.protocol.DecoderInfo
import com.cardboardracing.vr.protocol.DecoderMode
import com.cardboardracing.vr.protocol.Hello
import com.cardboardracing.vr.protocol.PhoneStats
import com.cardboardracing.vr.protocol.Proto
import com.cardboardracing.vr.tracking.HeadTracker
import kotlin.math.max
import kotlin.math.min

/** Datos de pantalla tomados en el hilo de UI. */
data class DisplayInfo(val widthPx: Int, val heightPx: Int, val xdpi: Float, val ydpi: Float, val refreshRates: List<Float>)

object DeviceInfo {
    /** Tamaños de frame estéreo total candidatos (PROTOCOL.md §6, HELLO). */
    private val candidateSizes = listOf(1920 to 1080, 2560 to 1440, 3840 to 2160)
    private val candidateFps = intArrayOf(240, 165, 144, 120, 90, 72, 60, 30)
    private val mimeToCodec = linkedMapOf("video/hevc" to Codec.HEVC, "video/avc" to Codec.H264, "video/av01" to Codec.AV1)

    @Volatile private var cachedDecoders: List<DecoderInfo>? = null

    fun display(activity: Activity): DisplayInfo {
        val d = activity.display
        val mode = d?.mode
        val w = if (mode != null) max(mode.physicalWidth, mode.physicalHeight) else 0
        val h = if (mode != null) min(mode.physicalWidth, mode.physicalHeight) else 0
        val dm = activity.resources.displayMetrics
        val rates = d?.supportedModes?.map { it.refreshRate }?.distinct()?.sortedDescending() ?: emptyList()
        return DisplayInfo(w, h, dm.xdpi, dm.ydpi, rates)
    }

    /** Decodificadores de vídeo por hardware y sus modos soportados (consulta costosa: se cachea). */
    fun decoders(): List<DecoderInfo> {
        cachedDecoders?.let { return it }
        val out = mutableListOf<DecoderInfo>()
        for (info in MediaCodecList(MediaCodecList.REGULAR_CODECS).codecInfos) {
            if (info.isEncoder || !info.isHardwareAccelerated || info.name.contains("secure")) continue
            for ((mime, codec) in mimeToCodec) {
                if (info.supportedTypes.none { it.equals(mime, ignoreCase = true) }) continue
                val caps = runCatching { info.getCapabilitiesForType(mime) }.getOrNull() ?: continue
                val vc = caps.videoCapabilities ?: continue
                val lowLatency = caps.isFeatureSupported(MediaCodecInfo.CodecCapabilities.FEATURE_LowLatency)
                val modes = candidateSizes.mapNotNull { (w, h) -> maxFps(vc, w, h).takeIf { it > 0 }?.let { DecoderMode(w, h, it) } }
                out += DecoderInfo(codec, info.name, true, lowLatency, modes)
            }
        }
        // Primero los de baja latencia y HEVC.
        val sorted = out.sortedWith(compareByDescending<DecoderInfo> { it.lowLatency }.thenBy { if (it.codec == Codec.HEVC) 0 else it.codec })
        cachedDecoders = sorted
        return sorted
    }

    private fun maxFps(vc: MediaCodecInfo.VideoCapabilities, w: Int, h: Int): Int {
        if (!vc.isSizeSupported(w, h)) return 0
        val points = vc.supportedPerformancePoints
        if (!points.isNullOrEmpty()) {
            for (f in candidateFps) {
                val pp = PerformancePoint(w, h, f)
                if (points.any { it.covers(pp) }) return f
            }
            return 0
        }
        return runCatching { vc.getSupportedFrameRatesFor(w, h).upper.toInt().coerceAtMost(240) }.getOrDefault(0)
    }

    fun hello(display: DisplayInfo, settings: AppSettings, tracker: HeadTracker, transport: Int): Hello {
        var sensors = 0
        if (tracker.gyroSensor != null) sensors = sensors or Proto.SENSOR_GYRO
        if (tracker.accelSensor != null) sensors = sensors or Proto.SENSOR_ACCEL
        if (tracker.magSensor != null) sensors = sensors or Proto.SENSOR_MAG
        if (tracker.gameRotationSensor != null) sensors = sensors or Proto.SENSOR_GAME_ROTATION_VECTOR
        if (tracker.rotationSensor != null) sensors = sensors or Proto.SENSOR_ROTATION_VECTOR
        return Hello(
            deviceId = settings.deviceId,
            transport = transport,
            sensorFlags = sensors,
            deviceModel = Build.MODEL,
            appVersion = BuildConfig.VERSION_NAME,
            displayWidthPx = display.widthPx,
            displayHeightPx = display.heightPx,
            xdpi = display.xdpi,
            ydpi = display.ydpi,
            maxSensorRateHz = tracker.maxGyroRateHz,
            refreshRates = display.refreshRates,
            decoders = decoders(),
            pairingToken = settings.pairingToken,
        )
    }

    /** Estado del teléfono para PHONE_STATS (los campos de vídeo llegan en la Fase 3). */
    fun phoneStats(context: Context, tracker: HeadTracker): PhoneStats {
        val battery = context.registerReceiver(null, IntentFilter(Intent.ACTION_BATTERY_CHANGED))
        val level = battery?.getIntExtra(BatteryManager.EXTRA_LEVEL, -1) ?: -1
        val scale = battery?.getIntExtra(BatteryManager.EXTRA_SCALE, 100) ?: 100
        val tempTenths = battery?.getIntExtra(BatteryManager.EXTRA_TEMPERATURE, 0) ?: 0
        val plugged = (battery?.getIntExtra(BatteryManager.EXTRA_PLUGGED, 0) ?: 0) != 0
        val thermal = (context.getSystemService(Context.POWER_SERVICE) as PowerManager).currentThermalStatus
        return PhoneStats(
            trackingRateHz = tracker.rateHz.toFloat(),
            batteryTempC = tempTenths / 10f,
            batteryPercent = if (level >= 0 && scale > 0) level * 100 / scale else 0,
            thermalStatus = thermal,
            charging = plugged,
        )
    }
}
