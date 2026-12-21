package com.cardboardracing.vr.tracking

import android.content.Context
import android.hardware.Sensor
import android.hardware.SensorEvent
import android.hardware.SensorEventListener
import android.hardware.SensorManager
import android.os.Handler
import android.os.HandlerThread
import android.os.Process
import android.os.SystemClock

/** Fuentes de orientación seleccionables (códigos de los bits 2-3 de Tracking.flags). */
enum class TrackingSource(val key: String, val code: Int) {
    GAME_ROTATION_VECTOR("gameRotationVector", 0),
    FUSION("fusion", 1),
    FUSION_MAG("fusionMag", 3);

    companion object {
        fun fromKey(k: String) = entries.firstOrNull { it.key == k }
    }
}

/** Muestra de tracking ya en convención OpenVR. sampleTimeNs en el reloj System.nanoTime(). */
data class TrackingSample(
    val sampleTimeNs: Long,
    val orientation: Quat,
    val angularVelocity: Vec3,
    val source: TrackingSource,
    val gyroCalibrated: Boolean,
    val recentered: Boolean,
    val rateHz: Int,
)

/**
 * Lee los sensores a la máxima frecuencia (sin batching) en un hilo de alta prioridad y entrega
 * muestras OpenVR a [listener] en ese mismo hilo.
 *  - Game Rotation Vector: fusión del sensor hub (≤ 200 Hz en el S24).
 *  - Fusión propia: giroscopio (≤ 416 Hz en el S24) + acelerómetro (+ magnetómetro opcional).
 */
class HeadTracker(context: Context) : SensorEventListener {
    fun interface Listener {
        fun onSample(s: TrackingSample)
    }

    private val sm = context.getSystemService(Context.SENSOR_SERVICE) as SensorManager
    val gyroSensor: Sensor? = sm.getDefaultSensor(Sensor.TYPE_GYROSCOPE)
    val accelSensor: Sensor? = sm.getDefaultSensor(Sensor.TYPE_ACCELEROMETER)
    val magSensor: Sensor? = sm.getDefaultSensor(Sensor.TYPE_MAGNETIC_FIELD)
    val gameRotationSensor: Sensor? = sm.getDefaultSensor(Sensor.TYPE_GAME_ROTATION_VECTOR)
    val rotationSensor: Sensor? = sm.getDefaultSensor(Sensor.TYPE_ROTATION_VECTOR)

    val pipeline = OrientationPipeline()
    @Volatile var listener: Listener? = null
    @Volatile var latest: TrackingSample? = null
        private set
    val history = PoseHistory()

    @Volatile var source: TrackingSource = if (gameRotationSensor != null) TrackingSource.GAME_ROTATION_VECTOR else TrackingSource.FUSION
        private set

    private var thread: HandlerThread? = null
    private var handler: Handler? = null
    private val fusion = MahonyFilter()
    private val calibrator = GyroCalibrator()
    private val biasTracker = GyroBiasTracker()
    @Volatile private var calibrateRequested = true
    private var lastGyro: Vec3? = null
    private var lastGyroT = 0L
    private var lastAccel: Vec3? = null
    private var lastMag: Vec3? = null
    private var bootToMonoNs = 0L
    private var lastOffsetUpdateMs = 0L
    private var rateWindowStartNs = 0L
    private var rateCount = 0
    @Volatile var rateHz = 0
        private set

    /** Retardo medio (último segundo) entre el instante de la muestra y su entrega a la app: latencia del sensor/HAL. */
    @Volatile var deliveryDelayMs = 0f
        private set
    @Volatile var deliveryDelayMaxMs = 0f
        private set
    private var delaySumNs = 0L
    private var delayMaxNs = 0L

    val gyroCalibrated: Boolean get() = calibrator.calibrated

    /** Frecuencia máxima declarada del giroscopio (Hz). */
    val maxGyroRateHz: Int get() = gyroSensor?.minDelay?.takeIf { it > 0 }?.let { 1_000_000 / it } ?: 0

    fun start() {
        if (thread != null) return
        val t = HandlerThread("crvr-sensores", Process.THREAD_PRIORITY_URGENT_DISPLAY).apply { start() }
        thread = t
        handler = Handler(t.looper)
        updateClockOffset()
        handler?.post { registerSensors() }
    }

    fun stop() {
        sm.unregisterListener(this)
        thread?.quitSafely()
        thread = null
        handler = null
        rateHz = 0
    }

    fun setSource(s: TrackingSource) {
        if (s == source) return
        if (s == TrackingSource.GAME_ROTATION_VECTOR && gameRotationSensor == null) return
        source = s
        val h = handler ?: return
        h.post {
            sm.unregisterListener(this)
            fusion.reset()
            pipeline.reset()
            registerSensors()
        }
    }

    fun recenter(mode: Int) {
        handler?.post { pipeline.recenter(mode) } ?: pipeline.recenter(mode)
    }

    fun calibrate() {
        calibrateRequested = true
    }

    private fun registerSensors() {
        val h = handler ?: return
        // samplingPeriodUs = 0 (máxima frecuencia), maxReportLatencyUs = 0 (sin batching).
        fun reg(sensor: Sensor?) {
            if (sensor != null) sm.registerListener(this, sensor, 0, 0, h)
        }
        reg(gyroSensor)
        when (source) {
            TrackingSource.GAME_ROTATION_VECTOR -> reg(gameRotationSensor)
            TrackingSource.FUSION -> reg(accelSensor)
            TrackingSource.FUSION_MAG -> {
                reg(accelSensor)
                reg(magSensor)
            }
        }
    }

    private fun updateClockOffset() {
        // SensorEvent.timestamp usa la base de elapsedRealtimeNanos(); el protocolo usa System.nanoTime().
        bootToMonoNs = SystemClock.elapsedRealtimeNanos() - System.nanoTime()
        lastOffsetUpdateMs = SystemClock.uptimeMillis()
    }

    override fun onAccuracyChanged(sensor: Sensor?, accuracy: Int) {}

    override fun onSensorChanged(e: SensorEvent) {
        if (SystemClock.uptimeMillis() - lastOffsetUpdateMs > 1000) updateClockOffset()
        val t = e.timestamp - bootToMonoNs
        when (e.sensor.type) {
            Sensor.TYPE_GYROSCOPE -> onGyro(Vec3(e.values[0], e.values[1], e.values[2]), t)
            Sensor.TYPE_ACCELEROMETER -> lastAccel = Vec3(e.values[0], e.values[1], e.values[2])
            Sensor.TYPE_MAGNETIC_FIELD -> lastMag = Vec3(e.values[0], e.values[1], e.values[2])
            Sensor.TYPE_GAME_ROTATION_VECTOR, Sensor.TYPE_ROTATION_VECTOR -> {
                if (source == TrackingSource.GAME_ROTATION_VECTOR) emit(Quat.fromAndroidRotationVector(e.values), t, lastGyro)
            }
        }
    }

    private fun onGyro(raw: Vec3, t: Long) {
        if (calibrateRequested) {
            calibrateRequested = false
            calibrator.start(t)
        }
        if (calibrator.feed(raw, t)) biasTracker.bias = calibrator.bias
        val g = biasTracker.update(raw, t)
        val dt = if (lastGyroT != 0L) (t - lastGyroT) / 1e9f else 0f
        lastGyroT = t
        lastGyro = g
        if (source != TrackingSource.GAME_ROTATION_VECTOR) {
            fusion.update(g, lastAccel, if (source == TrackingSource.FUSION_MAG) lastMag else null, dt)
            if (fusion.initialized) emit(fusion.q, t, g)
        }
    }

    private fun emit(qAndroid: Quat, t: Long, gyro: Vec3?) {
        val r = pipeline.process(qAndroid, t, gyro)
        val delay = System.nanoTime() - t
        delaySumNs += delay
        if (delay > delayMaxNs) delayMaxNs = delay
        if (rateWindowStartNs == 0L) rateWindowStartNs = t
        rateCount++
        if (t - rateWindowStartNs >= 1_000_000_000L) {
            rateHz = (rateCount * 1e9 / (t - rateWindowStartNs)).toInt()
            deliveryDelayMs = delaySumNs / rateCount / 1e6f
            deliveryDelayMaxMs = delayMaxNs / 1e6f
            rateCount = 0
            delaySumNs = 0
            delayMaxNs = 0
            rateWindowStartNs = t
        }
        val s = TrackingSample(t, r.orientation, r.angularVelocity, source, calibrator.calibrated, r.recentered, rateHz)
        latest = s
        history.add(t, r.orientation, r.recentered)
        listener?.onSample(s)
    }
}
