package com.cardboardracing.vr.render

import android.annotation.SuppressLint
import android.content.Context
import android.graphics.SurfaceTexture
import android.hardware.camera2.CameraCaptureSession
import android.hardware.camera2.CameraCharacteristics
import android.hardware.camera2.CameraDevice
import android.hardware.camera2.CameraManager
import android.hardware.camera2.CameraMetadata
import android.hardware.camera2.CaptureRequest
import android.hardware.camera2.CaptureResult
import android.hardware.camera2.TotalCaptureResult
import android.hardware.camera2.params.OutputConfiguration
import android.hardware.camera2.params.SessionConfiguration
import android.opengl.EGLConfig
import android.opengl.EGLContext
import android.opengl.EGLDisplay
import android.opengl.GLES20
import android.os.Build
import android.os.Handler
import android.os.HandlerThread
import android.os.Process
import android.os.SystemClock
import android.util.Log
import android.util.Range
import android.view.Surface
import com.cardboardracing.vr.cardboard.CameraRig
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicInteger

/**
 * Fondo de RA solo con la ultra gran angular: mucho campo, sin ARCore. La orientación de cada imagen es la del giroscopio en
 * el instante en que se tomó, así que no hay posición (3DoF): la pantalla y la habitación no cambian al desplazarse.
 *
 * [pose] escribe la orientación de la cabeza en un instante (reloj System.nanoTime) y devuelve false si no la sabe.
 * [onLost] avisa, en un hilo cualquiera, de que la cámara no se puede usar.
 */
class WideCamera(private val pose: (Long, FloatArray) -> Boolean, private val onLost: (String) -> Unit) : ArBackground {
    @Volatile override var latest: ArCamera.Snapshot? = null
        private set
    @Volatile var status = "sin iniciar"
        private set
    /** Cabeza ← teléfono según el giro de la pantalla (OrientationPipeline.deviceToHead). */
    @Volatile var deviceToHead = floatArrayOf(0f, 0f, 0f, 1f)

    private var manager: CameraManager? = null
    private var spec: UltraWide.Spec? = null
    @Volatile private var wantResumed = false
    private val turn = AtomicInteger(0)  // para saltarse lo que quede en cola de un cambio anterior
    @Volatile private var opened: Opened? = null
    private val camHandler by lazy { Handler(HandlerThread("crvr-wide").apply { start() }.looper) }
    val created get() = spec != null

    /** Busca la ultra; false si el teléfono no deja abrirla sola. Requiere el permiso de cámara concedido. */
    fun create(context: Context): Boolean {
        if (created) return true
        val m = context.applicationContext.getSystemService(CameraManager::class.java)
        val s = UltraWide.find(m)?.takeIf { it.ultraId in m.cameraIdList }
        if (s == null) status = "este teléfono no deja usar la ultra gran angular sola"
        manager = m
        spec = s
        return s != null
    }

    fun resume() {
        wantResumed = true
        val n = turn.incrementAndGet()
        UltraWide.ctl.execute { if (n == turn.get()) open() }
    }

    fun pause() {
        wantResumed = false
        turn.incrementAndGet()
        UltraWide.ctl.execute { shut() }
    }

    fun close() { pause(); latest = null; spec = null; status = "cerrada" }

    /** Cámara abierta y su salida. */
    private class Opened(val spec: UltraWide.Spec) {
        val texture = SurfaceTexture(false).apply { setDefaultBufferSize(spec.size.width, spec.size.height) }
        val surface = Surface(texture)
        val pending = AtomicInteger(0)
        var device: CameraDevice? = null
        var capture: CameraCaptureSession? = null
        val closed = CountDownLatch(1)
        @Volatile var middleNs = 0L  // del inicio de la exposición al centro de la imagen
        @Volatile var problem: String? = null
        @Volatile var closing = false
    }

    // --- Hilo crvr-ar-ctl ---

    @SuppressLint("MissingPermission")
    private fun open() {
        val m = manager ?: return
        val sp = spec ?: return
        if (!wantResumed || opened != null) return
        val o = Opened(sp)
        val started = CountDownLatch(1)
        fun fail(why: String) {
            if (o.closing || o.problem != null) return
            o.problem = why
            started.countDown()
            if (opened === o) { status = why; onLost(why) }
        }
        o.texture.setOnFrameAvailableListener({ o.pending.incrementAndGet() }, camHandler)
        val c = m.getCameraCharacteristics(sp.ultraId)
        val results = object : CameraCaptureSession.CaptureCallback() {
            override fun onCaptureCompleted(s: CameraCaptureSession, request: CaptureRequest, r: TotalCaptureResult) {
                o.middleNs = ((r.get(CaptureResult.SENSOR_EXPOSURE_TIME) ?: 0L) + (r.get(CaptureResult.SENSOR_ROLLING_SHUTTER_SKEW) ?: 0L)) / 2
            }
        }
        val onSession = object : CameraCaptureSession.StateCallback() {
            override fun onConfigured(s: CameraCaptureSession) {
                o.capture = s
                try {
                    val b = s.device.createCaptureRequest(CameraDevice.TEMPLATE_RECORD)
                    b.addTarget(o.surface)
                    b.set(CaptureRequest.CONTROL_AE_TARGET_FPS_RANGE, fps(c, sp))
                    b.set(CaptureRequest.CONTROL_VIDEO_STABILIZATION_MODE, CameraMetadata.CONTROL_VIDEO_STABILIZATION_MODE_OFF)
                    s.setRepeatingRequest(b.build(), results, camHandler)
                } catch (e: Exception) { fail("petición: ${e.message}") }
            }
            override fun onActive(s: CameraCaptureSession) = started.countDown()
            override fun onConfigureFailed(s: CameraCaptureSession) = fail("la cámara rechaza el formato")
        }
        try {
            m.openCamera(sp.ultraId, object : CameraDevice.StateCallback() {
                override fun onOpened(d: CameraDevice) {
                    o.device = d
                    try {
                        val out = OutputConfiguration(o.surface)
                        if (Build.VERSION.SDK_INT >= 33) out.timestampBase = OutputConfiguration.TIMESTAMP_BASE_SENSOR
                        d.createCaptureSession(SessionConfiguration(SessionConfiguration.SESSION_REGULAR, listOf(out), { camHandler.post(it) }, onSession))
                    } catch (e: Exception) { fail("sesión: ${e.message}") }
                }
                override fun onClosed(d: CameraDevice) = o.closed.countDown()
                override fun onDisconnected(d: CameraDevice) { o.device = d; fail("la cámara está ocupada por otra app") }
                override fun onError(d: CameraDevice, error: Int) { o.device = d; fail("error $error de la cámara") }
            }, camHandler)
            if (!started.await(5, TimeUnit.SECONDS)) fail("la cámara no arranca")
        } catch (e: Exception) { fail(e.message ?: e.javaClass.simpleName) }
        opened = o
        val why = o.problem
        if (why != null) { status = why; shut(); onLost(why); return }
        status = "ultra %.0f° %d×%d a %d fps".format(sp.fieldDeg, sp.size.width, sp.size.height, fps(c, sp).upper)
        Log.i(TAG, status)
    }

    /** 60 imágenes por segundo si puede: menos saltos y menos borrón. */
    private fun fps(c: CameraCharacteristics, sp: UltraWide.Spec): Range<Int> {
        val min = c.get(CameraCharacteristics.SCALER_STREAM_CONFIGURATION_MAP)?.getOutputMinFrameDuration(SurfaceTexture::class.java, sp.size) ?: 0L
        val top = if (min > 0) ((1_000_000_000L + min / 2) / min).toInt() else 30
        return c.get(CameraCharacteristics.CONTROL_AE_AVAILABLE_TARGET_FPS_RANGES)!!.filter { it.upper <= maxOf(top, 30) }
            .maxWith(compareBy({ it.upper }, { it.lower }))
    }

    private fun shut() {
        val o = opened ?: return
        o.closing = true
        runCatching { o.capture?.close() }
        o.device?.let { it.close(); o.closed.await(3, TimeUnit.SECONDS) }
        synchronized(this) { opened = null; o.surface.release(); o.texture.release() }
    }

    // --- Hilo GL propio ---

    private var glThread: Thread? = null
    @Volatile private var glRunning = false

    override fun startGl(display: EGLDisplay, config: EGLConfig, shared: EGLContext, textures: IntArray) {
        stopGl()
        glRunning = true
        glThread = Thread({
            Process.setThreadPriority(Process.THREAD_PRIORITY_DISPLAY)
            if (!withSharedContext(display, config, shared) { loop() }) status = "no se pudo crear el contexto GL de la cámara"
        }, "crvr-wide-gl").apply { start() }
    }

    override fun stopGl() {
        glRunning = false
        glThread?.join(1000)
        glThread = null
        latest = null
    }

    private fun loop() {
        val oes = IntArray(1)
        var copier: UltraWide.Copier? = null
        var bound: Opened? = null
        val still = FloatArray(3)
        while (glRunning) {
            var snap: ArCamera.Snapshot? = null
            synchronized(this) {
                val o = opened
                if (o != null && o !== bound) {
                    if (oes[0] != 0) GLES20.glDeleteTextures(1, oes, 0)
                    GLES20.glGenTextures(1, oes, 0)
                    runCatching { o.texture.detachFromGLContext() }  // venía de otro contexto
                    o.texture.attachToGLContext(oes[0])
                    copier?.release()
                    copier = UltraWide.Copier(o.spec.size)
                    bound = o
                }
                if (o != null && o.pending.getAndSet(0) > 0) {
                    o.texture.updateTexImage()
                    val ts = o.texture.timestamp
                    // La cámara usa elapsedRealtimeNanos(); el giroscopio, System.nanoTime().
                    val at = ts + o.middleNs - (SystemClock.elapsedRealtimeNanos() - System.nanoTime())
                    val q = FloatArray(4)
                    if (pose(at, q)) {
                        val cam = CameraRig.cameraPose(q, deviceToHead, o.spec.ultraPose)
                        val u = ArCamera.Ultra(copier!!.copy(oes[0]), cam, o.spec.ultra.k, o.spec.ultra.d, still, still, ts, ts)
                        snap = ArCamera.Snapshot(0, cam, still, q, still, o.spec.ultra, o.spec.size.width, o.spec.size.height, false, ts, u, null, wide = true)
                    }
                }
            }
            if (snap != null) { GLES20.glFinish(); latest = snap } else Thread.sleep(1)
        }
        synchronized(this) { bound?.let { if (it === opened) runCatching { it.texture.detachFromGLContext() } } }
        copier?.release()
        if (oes[0] != 0) GLES20.glDeleteTextures(1, oes, 0)
    }

    private companion object { const val TAG = "CRVR-wide" }
}
