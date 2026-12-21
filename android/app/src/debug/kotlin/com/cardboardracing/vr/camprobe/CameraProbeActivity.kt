package com.cardboardracing.vr.camprobe

import android.annotation.SuppressLint
import android.app.Activity
import android.content.pm.PackageManager
import android.graphics.ImageFormat
import android.graphics.Rect
import android.hardware.camera2.CameraCaptureSession
import android.hardware.camera2.CameraCharacteristics
import android.hardware.camera2.CameraDevice
import android.hardware.camera2.CameraManager
import android.hardware.camera2.CaptureRequest
import android.hardware.camera2.CaptureResult
import android.hardware.camera2.TotalCaptureResult
import android.hardware.camera2.params.OutputConfiguration
import android.hardware.camera2.params.SessionConfiguration
import android.media.Image
import android.media.ImageReader
import android.opengl.EGL14
import android.opengl.EGLConfig
import android.opengl.EGLContext
import android.opengl.EGLDisplay
import android.opengl.EGLSurface
import android.opengl.GLES11Ext
import android.opengl.GLES20
import android.os.Bundle
import android.os.Handler
import android.os.HandlerThread
import android.util.Log
import android.util.Range
import android.view.Surface
import android.view.WindowManager
import android.widget.ScrollView
import android.widget.TextView
import com.google.ar.core.CameraConfig
import com.google.ar.core.CameraConfigFilter
import com.google.ar.core.Config
import com.google.ar.core.Session
import com.google.ar.core.TrackingState
import java.util.EnumSet
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import kotlin.math.atan
import kotlin.math.hypot

/**
 * Prueba (solo depuración): ¿puede el teléfono dar la ultra gran angular mientras ARCore usa la principal?
 *
 *   adb shell am start -n com.cardboardracing.vr/.camprobe.CameraProbeActivity
 *   adb logcat -s CRVR-camprobe
 *
 * Con "--ez detalle true" comprueba si el flujo de la física 2 es de verdad más ancho (móvil quieto).
 *
 * No guarda ni envía imágenes: solo cuenta fotogramas, brillo medio y estado del seguimiento.
 */
class CameraProbeActivity : Activity() {

    private lateinit var text: TextView
    private lateinit var manager: CameraManager
    private lateinit var camThread: HandlerThread
    private lateinit var cam: Handler
    @Volatile private var cancelled = false

    override fun onCreate(state: Bundle?) {
        super.onCreate(state)
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        text = TextView(this).apply { textSize = 13f; setPadding(48, 48, 48, 48) }
        setContentView(ScrollView(this).apply { addView(text) })
        manager = getSystemService(CameraManager::class.java)
        camThread = HandlerThread("camprobe").apply { start() }
        cam = Handler(camThread.looper)
        if (checkSelfPermission(android.Manifest.permission.CAMERA) != PackageManager.PERMISSION_GRANTED) {
            log("FIN: falta el permiso de cámara (concédelo en la app principal)")
            return
        }
        Thread({ runAll() }, "camprobe-main").start()
    }

    override fun onStop() {
        super.onStop()
        cancelled = true // la cámara no se puede usar en segundo plano
    }

    override fun onDestroy() {
        super.onDestroy()
        camThread.quitSafely()
    }

    private fun log(s: String) {
        Log.i(TAG, s)
        runOnUiThread { text.append(s + "\n") }
    }

    private fun runAll() {
        val ultra = describeCameras()
        if (ultra == null) { log("FIN: no hay ultra gran angular accesible"); return }
        val logical = manager.cameraIdList.firstOrNull { ultra in manager.getCameraCharacteristics(it).physicalCameraIds }
        log("ultra gran angular = $ultra · cámara lógica que la incluye = $logical")

        // Campo real de cada vía:  am start … --ez detalle true
        if (intent.getBooleanExtra("detalle", false)) {
            val cc = manager.getCameraCharacteristics("0")
            val zoom = cc.get(CameraCharacteristics.CONTROL_ZOOM_RATIO_RANGE)
            val perCamera = cc.availablePhysicalCameraRequestKeys?.map { it.name }.orEmpty()
            log("cámara 0: zoom $zoom · por cámara física: zoom=${CaptureRequest.CONTROL_ZOOM_RATIO.name in perCamera} recorte=${CaptureRequest.SCALER_CROP_REGION.name in perCamera}")
            for (id in listOf("5", ultra)) manager.getCameraCharacteristics(id).let { k ->
                val fx = k.get(CameraCharacteristics.LENS_INTRINSIC_CALIBRATION)?.getOrNull(0)
                val w = k.get(CameraCharacteristics.SENSOR_INFO_ACTIVE_ARRAY_SIZE)?.width()
                val deg = if (fx != null && fx > 0 && w != null) 2 * Math.toDegrees(atan(w / (2.0 * fx))) else Double.NaN
                log("cámara $id: fx=$fx px, ancho $w px → campo horizontal calibrado %.1f°".format(deg))
            }
            val minZoom = zoom?.lower ?: 1f
            // Referencia: la ultra sola (el móvil debe estar quieto durante la prueba).
            test("R referencia: ultra sola frente a ARCore") { opened ->
                val u = open(ultra, listOf(null)).also(opened::add)
                Thread.sleep(1200)
                reference = u.streams[0].grab()
                log("   referencia ${reference?.w}×${reference?.h}")
            }
            // "--es via L|M|A|Z|C|P|F" elige una; sin él, las que mantienen ARCore en la principal.
            val pick = intent.getStringExtra("via") ?: "CPF"
            if ('L' in pick) test("L lógica sin ARCore, zoom 1: física 5 + $ultra") { opened -> logicalTest(ultra, null, opened) }
            if ('M' in pick) test("M lógica sin ARCore, zoom $minZoom: física 5 + $ultra") { opened -> logicalTest(ultra, minZoom, opened) }
            if ('A' in pick) test("A ARCore compartida + física $ultra, petición de ARCore") { opened -> sharedTest(ultra, opened) }
            if ('Z' in pick) test("Z ARCore + física $ultra, zoom $minZoom para todo") { opened -> sharedTest(ultra, opened, Tweak(zoom = minZoom)) }
            if ('C' in pick) test("C ARCore + física $ultra, recorte completo solo en la $ultra") { opened -> sharedTest(ultra, opened, Tweak(fullCrop = true)) }
            if ('P' in pick) test("P ARCore + física $ultra, zoom $minZoom solo en la $ultra") { opened -> sharedTest(ultra, opened, Tweak(physicalZoom = minZoom)) }
            repeat(pick.count { it == 'F' }) { test("F ARCore atada a la física 5 + física $ultra, zoom $minZoom") { opened -> sharedTest(ultra, opened, Tweak(zoom = minZoom, arPhysical = "5")) } }
            log("FIN")
            return
        }

        test("0 control: ultra sola") { opened ->
            val u = open(ultra, listOf(null)).also(opened::add)
            measure(null, u)
        }
        test("1 principal + ultra, dos cámaras Camera2") { opened ->
            val m = open("0", listOf(null)).also(opened::add)
            val u = open(ultra, listOf(null)).also(opened::add)
            measure(null, m, u)
        }
        test("2 ARCore primero, luego ultra") { opened ->
            val ar = Ar(shared = false).also(opened::add)
            ar.resume()
            log("   ARCore solo: ${ar.sample(2500)}")
            val u = try { open(ultra, listOf(null)).also(opened::add) } catch (e: Exception) { log("   ultra NO abre: ${e.message}"); null }
            measure(ar, *listOfNotNull(u).toTypedArray())
        }
        test("3 ultra primero, luego ARCore") { opened ->
            val u = open(ultra, listOf(null)).also(opened::add)
            val ar = Ar(shared = false).also(opened::add)
            ar.resume()
            measure(ar, u)
        }
        if (logical != null) {
            val others = manager.getCameraCharacteristics(logical).physicalCameraIds.filter { it != ultra }
            for (o in others) test("4 cámara lógica $logical con físicas $o + $ultra") { opened ->
                measure(null, open(logical, listOf(o, ultra)).also(opened::add))
            }
            test("5 control: ARCore compartida + flujo normal") { opened -> sharedTest(null, opened) }
            test("6 ARCore compartida + física $ultra") { opened -> sharedTest(ultra, opened) }
        }
        log("FIN")
    }

    /** Cambios sobre la petición de ARCore. Las claves por cámara física necesitan que la petición se cree con su id. */
    private class Tweak(val zoom: Float? = null, val physicalZoom: Float? = null, val fullCrop: Boolean = false, val arPhysical: String? = null)

    @Volatile private var reference: Gray? = null

    private fun logicalTest(ultra: String, zoom: Float?, opened: MutableList<AutoCloseable>) {
        val c = open("0", listOf("5", ultra), zoom).also(opened::add)
        measure(null, c)
        log("   metadatos: ${c.meta}")
        val main = c.streams[0].grab()
        val u = c.streams[1].grab()
        log("   física 5 en física $ultra: ${fov(main, u)}")
        log("   física $ultra en referencia ultra: ${fov(u, reference)}")
        log("   física 5 en referencia ultra: ${fov(main, reference)}")
    }

    private fun sharedTest(physical: String?, opened: MutableList<AutoCloseable>, tweak: Tweak? = null) {
        val ar = Ar(shared = true).also(opened::add)
        val c = ar.openShared(physical, tweak).also(opened::add)
        opened += AutoCloseable { ar.pause() } // se cierra en orden inverso: pausa, cámara, sesión
        measure(ar, c)
        if (physical != null) {
            log("   metadatos: ${c.meta}")
            val main = ar.grab()
            val u = c.streams[0].grab()
            log("   ${ar.fieldOfView()}")
            log("   ARCore en física $physical: ${fov(main, u)}")
            log("   física $physical en referencia ultra: ${fov(u, reference)}")
            log("   ARCore en referencia ultra: ${fov(main, reference)}")
        }
    }

    private fun test(name: String, body: (MutableList<AutoCloseable>) -> Unit) {
        if (cancelled) { log("[$name] omitida: la prueba salió de pantalla"); return }
        log("[$name]")
        val opened = mutableListOf<AutoCloseable>()
        try {
            body(opened)
        } catch (e: Throwable) {
            log("   FALLA: ${e.javaClass.simpleName}: ${e.message}")
        } finally {
            opened.asReversed().forEach { runCatching { it.close() } }
        }
        Thread.sleep(1200) // que el servicio de cámara suelte los dispositivos
    }

    /** Mide todo a la vez durante 3 s, tras 1,5 s de arranque: una cámara expulsada queda en 0 fps. */
    private fun measure(ar: Ar?, vararg cams: Cam) {
        if (ar != null) ar.sample(1500) else Thread.sleep(1500)
        cams.forEach { it.reset() }
        val t0 = System.nanoTime()
        if (ar != null) log("   ARCore: ${ar.sample(3000)}") else Thread.sleep(3000)
        val s = (System.nanoTime() - t0) / 1e9
        cams.forEach { log("   ${it.report(s)}") }
    }

    /** Lista las cámaras y devuelve la trasera de mayor campo (null si ninguna supera 90° en diagonal). */
    private fun describeCameras(): String? {
        log("FEATURE_CAMERA_CONCURRENT = ${packageManager.hasSystemFeature(PackageManager.FEATURE_CAMERA_CONCURRENT)} · combinaciones = ${manager.concurrentCameraIds}")
        var best: String? = null
        var bestFov = 90.0
        val ids = manager.cameraIdList.toList()
        for (id in (ids + ids.flatMap { manager.getCameraCharacteristics(it).physicalCameraIds }).distinct()) {
            val c = try { manager.getCameraCharacteristics(id) } catch (e: Exception) { log("cámara $id: ${e.message}"); continue }
            val f = c.get(CameraCharacteristics.LENS_INFO_AVAILABLE_FOCAL_LENGTHS)?.firstOrNull() ?: continue
            val size = c.get(CameraCharacteristics.SENSOR_INFO_PHYSICAL_SIZE) ?: continue
            fun deg(mm: Float) = Math.toDegrees(2 * atan((mm / (2 * f)).toDouble()))
            val diag = deg(hypot(size.width, size.height))
            val back = c.get(CameraCharacteristics.LENS_FACING) == CameraCharacteristics.LENS_FACING_BACK
            log("cámara $id ${if (back) "trasera" else "frontal"}${if (id in ids) "" else " (solo física)"} f=$f mm campo %.0f°×%.0f° diag %.0f° físicas=${c.physicalCameraIds}"
                .format(deg(size.width), deg(size.height), diag))
            if (back && diag > bestFov) { best = id; bestFov = diag }
        }
        return best
    }

    // ---------------------------------------------------------------------------------------------

    /** Un flujo YUV con contador de fotogramas y brillo medio (descarta imágenes negras). */
    private inner class Stream(val label: String) {
        val reader: ImageReader = ImageReader.newInstance(1280, 720, ImageFormat.YUV_420_888, 4)
        @Volatile var frames = 0
        @Volatile var luma = -1
        @Volatile var wanted: CountDownLatch? = null // pide una copia del plano Y (solo en memoria)
        @Volatile var gray: Gray? = null

        fun grab(): Gray? {
            val got = CountDownLatch(1)
            gray = null
            wanted = got
            got.await(1, TimeUnit.SECONDS)
            return gray
        }

        init {
            reader.setOnImageAvailableListener({ r ->
                r.acquireLatestImage()?.use { img ->
                    val p = img.planes[0]
                    var sum = 0L
                    var n = 0
                    for (y in 0 until img.height step 16) for (x in 0 until img.width step 16) {
                        sum += p.buffer.get(y * p.rowStride + x * p.pixelStride).toInt() and 0xff
                        n++
                    }
                    luma = (sum / n).toInt()
                    frames++
                    wanted?.let { gray = Gray(img); wanted = null; it.countDown() }
                }
            }, cam)
        }
    }

    /** Plano Y en memoria; [at] usa coordenadas en semianchos desde el centro (x de −1 a 1). */
    private class Gray(img: Image) {
        val w = img.width
        val h = img.height
        private val stride = img.planes[0].rowStride
        private val data = ByteArray(img.planes[0].buffer.remaining()).also { img.planes[0].buffer.duplicate().get(it) }
        fun at(x: Double, y: Double): Double {
            val px = ((x + 1) * w / 2).toInt()
            val py = (y * w / 2 + h / 2.0).toInt()
            if (px !in 2 until w - 2 || py !in 2 until h - 2) return Double.NaN
            var sum = 0
            for (j in -2..2) for (i in -2..2) sum += data[(py + j) * stride + px + i].toInt() and 0xff
            return sum / 25.0
        }
    }

    /**
     * ¿Qué parte del ancho de [u] ocupa la imagen [m]? Busca la escala y el desplazamiento con mayor correlación. Con la
     * principal (74°) dentro de la ultra real (104°) debe salir ≈ tan 37°/tan 52° = 0,59; con dos imágenes de igual campo, ≈ 1.
     */
    private fun fov(m: Gray?, u: Gray?): String {
        if (m == null || u == null) return "falta una imagen"
        val pts = (-15..15).flatMap { x -> (-9..9).map { y -> doubleArrayOf(x / 16.0, y / 16.0) } }.map { it + m.at(it[0], it[1]) }.filter { !it[2].isNaN() }
        fun ncc(k: Double, dx: Double, dy: Double): Double {
            var n = 0; var a = 0.0; var b = 0.0; var aa = 0.0; var bb = 0.0; var ab = 0.0
            for (p in pts) {
                val v = u.at(p[0] * k + dx, p[1] * k + dy)
                if (v.isNaN()) continue
                n++; a += p[2]; b += v; aa += p[2] * p[2]; bb += v * v; ab += p[2] * v
            }
            if (n < pts.size * 0.7) return -1.0
            val d = Math.sqrt((aa - a * a / n) * (bb - b * b / n))
            return if (d < 1e-6) -1.0 else (ab - a * b / n) / d
        }
        var best = -1.0
        var scale = 0.0
        var k = 0.35
        while (k < 1.06) {
            for (i in -10..10) for (j in -10..10) {
                val c = ncc(k, i * 0.02, j * 0.02)
                if (c > best) { best = c; scale = k }
            }
            k += 0.02
        }
        return "ocupa %.2f del ancho (correlación %.2f)".format(scale, best)
    }

    private inner class Cam(val id: String, val streams: List<Stream>) : AutoCloseable {
        var device: CameraDevice? = null
        @Volatile var problem: String? = null
        @Volatile var session: CameraCaptureSession? = null
        @Volatile var meta: String = "ninguno"

        /** Último resultado: qué cámara física está activa y qué recorte/zoom declara cada una. */
        val callback = object : CameraCaptureSession.CaptureCallback() {
            override fun onCaptureCompleted(s: CameraCaptureSession, q: CaptureRequest, r: TotalCaptureResult) {
                fun d(x: CaptureResult) = "f=${x.get(CaptureResult.LENS_FOCAL_LENGTH)} zoom=${x.get(CaptureResult.CONTROL_ZOOM_RATIO)} recorte=${x.get(CaptureResult.SCALER_CROP_REGION)}"
                meta = "activa=${r.get(CaptureResult.LOGICAL_MULTI_CAMERA_ACTIVE_PHYSICAL_ID)} ${d(r)}" +
                    r.physicalCameraTotalResults.entries.joinToString("") { " | física ${it.key}: ${d(it.value)}" }
            }
        }

        fun reset() = streams.forEach { it.frames = 0 }
        fun report(s: Double) = "cámara $id: " + streams.joinToString(" · ") { "${it.label} %.1f fps brillo ${it.luma}".format(it.frames / s) } +
            (problem?.let { " · $it" } ?: "")

        @Volatile private var closing = false
        val sessionClosed = CountDownLatch(1)
        val deviceClosed = CountDownLatch(1)
        fun onSessionClosed() { if (!closing) { problem = "sesión cerrada sin pedirlo"; log("   !! cámara $id: $problem") }; sessionClosed.countDown() }

        /** Espera a que la cámara termine de cerrarse: ARCore falla si se destruye antes de recibir onClosed. */
        override fun close() {
            closing = true
            device?.let {
                val t0 = System.nanoTime()
                runCatching { session?.close() }
                val a = session == null || sessionClosed.await(5, TimeUnit.SECONDS)
                it.close()
                val b = deviceClosed.await(5, TimeUnit.SECONDS)
                val drained = CountDownLatch(1) // el código de ARCore que envuelve onClosed sigue tras avisarnos
                cam.post { drained.countDown() }
                drained.await(1, TimeUnit.SECONDS)
                if (session != null) log("   cierre: sesión $a, dispositivo $b, %.0f ms".format((System.nanoTime() - t0) / 1e6))
            }
            streams.forEach { it.reader.close() }
        }
    }

    /** Abre [id] con un flujo por elemento de [physical] (null = flujo normal). Lanza una excepción si no arranca. */
    @SuppressLint("MissingPermission")
    private fun open(id: String, physical: List<String?>, zoom: Float? = null): Cam {
        val c = Cam(id, physical.map { Stream(it?.let { p -> "física $p" } ?: "flujo") })
        val done = CountDownLatch(1)
        fun fail(why: String) { c.problem = why; done.countDown() }
        manager.openCamera(id, object : CameraDevice.StateCallback() {
            override fun onOpened(d: CameraDevice) {
                c.device = d
                try {
                    val outs = c.streams.mapIndexed { i, s -> output(s.reader.surface, physical[i]) }
                    d.createCaptureSession(SessionConfiguration(SessionConfiguration.SESSION_REGULAR, outs, { cam.post(it) },
                        object : CameraCaptureSession.StateCallback() {
                            override fun onConfigured(s: CameraCaptureSession) {
                                try {
                                    val r = d.createCaptureRequest(CameraDevice.TEMPLATE_PREVIEW)
                                    c.streams.forEach { r.addTarget(it.reader.surface) }
                                    zoom?.let { r.set(CaptureRequest.CONTROL_ZOOM_RATIO, it) }
                                    s.setRepeatingRequest(r.build(), c.callback, cam)
                                    done.countDown()
                                } catch (e: Exception) { fail("petición rechazada: ${e.message}") }
                            }
                            override fun onConfigureFailed(s: CameraCaptureSession) = fail("combinación de flujos rechazada")
                        }))
                } catch (e: Exception) { fail("sesión rechazada: ${e.message}") }
            }
            override fun onClosed(d: CameraDevice) = c.deviceClosed.countDown()
            override fun onDisconnected(d: CameraDevice) { d.close(); fail("EXPULSADA (onDisconnected)") }
            override fun onError(d: CameraDevice, error: Int) { d.close(); fail("onError ${errorName(error)}") }
        }, cam)
        val ok = done.await(5, TimeUnit.SECONDS)
        if (!ok || c.problem != null) {
            c.close()
            throw IllegalStateException("cámara $id: ${c.problem ?: "sin respuesta en 5 s"}")
        }
        return c
    }

    private fun output(s: Surface, physical: String?) = OutputConfiguration(s).apply { physical?.let { setPhysicalCameraId(it) } }

    private fun errorName(e: Int) = when (e) {
        CameraDevice.StateCallback.ERROR_CAMERA_IN_USE -> "CAMERA_IN_USE"
        CameraDevice.StateCallback.ERROR_MAX_CAMERAS_IN_USE -> "MAX_CAMERAS_IN_USE"
        CameraDevice.StateCallback.ERROR_CAMERA_DISABLED -> "CAMERA_DISABLED"
        CameraDevice.StateCallback.ERROR_CAMERA_DEVICE -> "CAMERA_DEVICE"
        else -> "CAMERA_SERVICE ($e)"
    }

    // ---------------------------------------------------------------------------------------------

    /** Sesión de ARCore con su contexto GL fuera de pantalla. Todo desde el hilo de la prueba. */
    private inner class Ar(shared: Boolean) : AutoCloseable {
        private val display: EGLDisplay = EGL14.eglGetDisplay(EGL14.EGL_DEFAULT_DISPLAY)
        private val context: EGLContext
        private val surface: EGLSurface
        private val session: Session
        private var resumed = false
        private var lastTs = 0L

        init {
            EGL14.eglInitialize(display, IntArray(1), 0, IntArray(1), 0)
            val cfg = arrayOfNulls<EGLConfig>(1)
            EGL14.eglChooseConfig(display, intArrayOf(EGL14.EGL_RENDERABLE_TYPE, EGL14.EGL_OPENGL_ES2_BIT,
                EGL14.EGL_SURFACE_TYPE, EGL14.EGL_PBUFFER_BIT, EGL14.EGL_NONE), 0, cfg, 0, 1, IntArray(1), 0)
            context = EGL14.eglCreateContext(display, cfg[0], EGL14.EGL_NO_CONTEXT, intArrayOf(EGL14.EGL_CONTEXT_CLIENT_VERSION, 2, EGL14.EGL_NONE), 0)
            surface = EGL14.eglCreatePbufferSurface(display, cfg[0], intArrayOf(EGL14.EGL_WIDTH, 1, EGL14.EGL_HEIGHT, 1, EGL14.EGL_NONE), 0)
            check(EGL14.eglMakeCurrent(display, surface, surface, context)) { "sin contexto GL" }
            val tex = IntArray(1)
            GLES20.glGenTextures(1, tex, 0)
            GLES20.glBindTexture(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, tex[0])
            session = if (shared) Session(this@CameraProbeActivity, EnumSet.of(Session.Feature.SHARED_CAMERA)) else Session(this@CameraProbeActivity)
            if (shared) {
                val c60 = session.getSupportedCameraConfigs(CameraConfigFilter(session).setTargetFps(EnumSet.of(CameraConfig.TargetFps.TARGET_FPS_60)))
                log("   configuraciones de ARCore a 60 fps en modo compartido: ${c60.size}")
            }
            session.configure(Config(session).apply {
                updateMode = Config.UpdateMode.LATEST_CAMERA_IMAGE
                planeFindingMode = Config.PlaneFindingMode.DISABLED
                lightEstimationMode = Config.LightEstimationMode.DISABLED
                focusMode = Config.FocusMode.AUTO
            })
            session.setCameraTextureName(tex[0])
            session.setDisplayGeometry(Surface.ROTATION_90, 2340, 1080)
            log("   ARCore usa la cámara ${session.cameraConfig.cameraId}, ${session.cameraConfig.textureSize} a ${session.cameraConfig.fpsRange} fps")
        }

        fun resume() { session.resume(); resumed = true }
        fun pause() { if (resumed) session.pause(); resumed = false }

        /** Llama a update() durante [ms] y cuenta imágenes distintas y las que tienen seguimiento 6DoF. */
        fun sample(ms: Long): String {
            var frames = 0
            var tracked = 0
            var error: String? = null
            val t0 = System.nanoTime()
            while (System.nanoTime() - t0 < ms * 1_000_000) {
                try {
                    val f = session.update()
                    // timestamp cambia en cada update() con la cámara compartida; el de la imagen, no.
                    val ts = f.androidCameraTimestamp
                    if (ts != 0L && ts != lastTs) {
                        lastTs = ts
                        frames++
                        if (f.camera.trackingState == TrackingState.TRACKING) tracked++
                    }
                } catch (e: Exception) { error = "${e.javaClass.simpleName} ${e.message ?: ""}"; Thread.sleep(50) }
                Thread.sleep(3)
            }
            val s = (System.nanoTime() - t0) / 1e9
            return "%.1f fps, con seguimiento %d %%".format(frames / s, if (frames > 0) 100 * tracked / frames else 0) + (error?.let { " · $it" } ?: "")
        }

        fun fieldOfView(): String {
            val k = session.update().camera.textureIntrinsics
            return "campo de la imagen de ARCore según sus intrínsecos: %.1f°".format(2 * Math.toDegrees(atan(k.imageDimensions[0] / (2.0 * k.focalLength[0]))))
        }

        /** Copia en memoria de la imagen de CPU de ARCore. */
        fun grab(): Gray? {
            for (i in 0 until 60) {
                try { return session.update().acquireCameraImage().use { Gray(it) } } catch (e: Exception) { Thread.sleep(15) }
            }
            return null
        }

        /** Abre la cámara de ARCore en modo compartido añadiendo un flujo propio (de [physical] si no es null). */
        @SuppressLint("MissingPermission")
        fun openShared(physical: String?, tweak: Tweak? = null): Cam {
            val id = session.cameraConfig.cameraId
            val shared = session.sharedCamera
            val c = Cam(id, listOf(Stream(physical?.let { "física $it" } ?: "flujo")))
            val app = c.streams[0].reader.surface
            shared.setAppSurfaces(id, listOf(app))
            val done = CountDownLatch(1)
            fun fail(why: String) { c.problem = why; done.countDown() }
            val sessionCb = object : CameraCaptureSession.StateCallback() {
                override fun onConfigured(s: CameraCaptureSession) {
                    c.session = s
                    try {
                        val r = s.device.createCaptureRequest(CameraDevice.TEMPLATE_RECORD)
                        shared.arCoreSurfaces.forEach { r.addTarget(it) }
                        r.addTarget(app)
                        s.setRepeatingRequest(r.build(), null, cam)
                    } catch (e: Exception) { fail("petición rechazada: ${e.message}") }
                }
                override fun onActive(s: CameraCaptureSession) = done.countDown()
                override fun onClosed(s: CameraCaptureSession) = c.onSessionClosed()
                override fun onConfigureFailed(s: CameraCaptureSession) = fail("combinación de flujos rechazada")
            }
            val deviceCb = object : CameraDevice.StateCallback() {
                override fun onOpened(d: CameraDevice) {
                    c.device = d
                    try {
                        val ar = shared.arCoreSurfaces
                        log("   flujos de ARCore: ${ar.size}")
                        d.createCaptureSession(SessionConfiguration(SessionConfiguration.SESSION_REGULAR,
                            ar.map { output(it, tweak?.arPhysical) } + output(app, physical), { cam.post(it) },
                            shared.createARSessionStateCallback(sessionCb, cam)))
                    } catch (e: Exception) { fail("sesión rechazada: ${e.message}") }
                }
                override fun onClosed(d: CameraDevice) = c.deviceClosed.countDown()
                override fun onDisconnected(d: CameraDevice) { d.close(); fail("EXPULSADA (onDisconnected)") }
                override fun onError(d: CameraDevice, error: Int) { d.close(); fail("onError ${errorName(error)}") }
            }
            manager.openCamera(id, shared.createARDeviceStateCallback(deviceCb, cam), cam)
            val ok = done.await(6, TimeUnit.SECONDS)
            if (!ok || c.problem != null) {
                c.close()
                throw IllegalStateException("cámara $id: ${c.problem ?: "sin respuesta en 6 s"}")
            }
            resume()
            shared.setCaptureCallback(c.callback, cam)
            // Al reanudar, ARCore pone su propia petición; aquí se sustituye por una igual con otro zoom.
            if (tweak != null) {
                sample(800)
                val s = c.session!!
                val perCamera = physical != null && (tweak.physicalZoom != null || tweak.fullCrop)
                val r = if (perCamera) s.device.createCaptureRequest(CameraDevice.TEMPLATE_RECORD, setOf(physical!!))
                    else s.device.createCaptureRequest(CameraDevice.TEMPLATE_RECORD)
                shared.arCoreSurfaces.forEach { r.addTarget(it) }
                r.addTarget(app)
                r.set(CaptureRequest.CONTROL_AE_TARGET_FPS_RANGE, Range(30, 30)) // como la petición de ARCore
                tweak.zoom?.let { r.set(CaptureRequest.CONTROL_ZOOM_RATIO, it) }
                if (perCamera) {
                    tweak.physicalZoom?.let { r.setPhysicalCameraKey(CaptureRequest.CONTROL_ZOOM_RATIO, it, physical!!) }
                    if (tweak.fullCrop) {
                        val a = manager.getCameraCharacteristics(physical!!).get(CameraCharacteristics.SENSOR_INFO_ACTIVE_ARRAY_SIZE)!!
                        r.setPhysicalCameraKey(CaptureRequest.SCALER_CROP_REGION, Rect(0, 0, a.width(), a.height()), physical)
                    }
                }
                s.setRepeatingRequest(r.build(), c.callback, cam)
            }
            return c
        }

        override fun close() {
            runCatching { pause() }
            session.close()
            EGL14.eglMakeCurrent(display, EGL14.EGL_NO_SURFACE, EGL14.EGL_NO_SURFACE, EGL14.EGL_NO_CONTEXT)
            EGL14.eglDestroySurface(display, surface)
            EGL14.eglDestroyContext(display, context)
        }
    }

    private companion object { const val TAG = "CRVR-camprobe" }
}
