package com.cardboardracing.vr.render

import android.app.Activity
import android.content.Context
import android.hardware.camera2.CameraManager
import android.opengl.EGLConfig
import android.opengl.EGLContext
import android.opengl.EGLDisplay
import android.opengl.GLES11Ext
import android.opengl.GLES20
import android.os.Handler
import android.os.HandlerThread
import android.os.Process
import android.util.Log
import com.cardboardracing.vr.cardboard.ArMath
import com.cardboardracing.vr.cardboard.CameraRig
import com.google.ar.core.ArCoreApk
import com.google.ar.core.CameraConfig
import com.google.ar.core.CameraConfigFilter
import com.google.ar.core.Config
import com.google.ar.core.Frame
import com.google.ar.core.Session
import com.google.ar.core.TrackingState
import com.google.ar.core.exceptions.CameraNotAvailableException
import com.google.ar.core.exceptions.UnavailableException
import java.util.EnumSet
import java.util.concurrent.atomic.AtomicInteger

/**
 * Cámara trasera + seguimiento 6DoF con ARCore para el modo realidad aumentada.
 *
 * Session.update() cuesta varios ms: dentro del render del visor bajaba la pantalla de 120 a ~55 Hz. Por eso corre en
 * su propio hilo ("crvr-ar") con un contexto GL compartido con el del visor, en modo BLOCKING (una vuelta por imagen de
 * la cámara). ARCore rota entre varias texturas (setCameraTextureNames): la que se muestra no se sobrescribe mientras
 * el visor la lee, y cada [Snapshot] dice en cuál está su imagen.
 *
 * Si el teléfono lo admite, abre a la vez la ultra gran angular ([UltraWide]) para ampliar el fondo. Si eso falla, vuelve
 * sola al modo normal (solo la principal).
 *
 * La cámara se abre y se cierra en el hilo "crvr-ar-ctl", en orden, para no parar la UI.
 *
 * Hilos: create/resume/pause/close desde la UI; startGl/stopGl desde el hilo GL del visor; [latest] se lee en cualquiera.
 */
class ArCamera : ArBackground {

    /** Imagen de la ultra gran angular con la pose de su mismo instante. */
    class Ultra(
        val textureName: Int,     // GL_TEXTURE_2D, fila 0 = arriba de la imagen
        val qCamera: FloatArray,  // ultra → mundo ARCore
        val k: FloatArray,        // fx/ancho, fy/alto, cx/ancho, cy/alto
        val d: FloatArray,        // distorsión radial
        val offset: FloatArray,   // paralaje con la principal a 1 m (CameraRig)
        val mainPos: FloatArray,  // posición de la principal en ese instante (m, mundo ARCore)
        val timestampNs: Long,
        val seenNs: Long,         // el mismo instante en la hora de la principal (Spec.lagNs)
    )

    /** Datos de una imagen de la cámara (inmutable una vez publicada). */
    class Snapshot(
        val textureName: Int,
        val qCamera: FloatArray,  // cámara física → mundo ARCore (x derecha, y arriba de la imagen, −z mira)
        val headPos: FloatArray,  // dónde estaba al tomar la imagen (m, mundo ARCore)
        val qHead: FloatArray,    // última pose orientada a la pantalla (misma convención que la cabeza del tracking)
        val lastPos: FloatArray,  // y última posición: puede ser de una imagen posterior a esta
        val optics: UltraWide.Optics,
        val imageWidth: Int, val imageHeight: Int,
        val tracking: Boolean,
        val timestampNs: Long,
        val ultra: Ultra? = null,
        val depth: DepthFeed.Depth? = null,
        /** Solo hay ultra ([WideCamera]): sus poses ya están en el mundo del tracking y no hay posición. */
        val wide: Boolean = false,
    ) {
        /** La imagen de [s] con la cabeza donde estaba en [last]. */
        constructor(s: Snapshot, last: Snapshot, ultra: Ultra?, depth: DepthFeed.Depth?) : this(s.textureName, s.qCamera, s.headPos, last.qHead, last.lastPos,
            s.optics, s.imageWidth, s.imageHeight, s.tracking && last.tracking, s.timestampNs, ultra, depth)
    }

    private val lock = Any()
    private var session: Session? = null
    private var resumed = false
    private var boundSession: Session? = null
    @Volatile override var latest: Snapshot? = null
        private set
    @Volatile var status: String = "sin iniciar"
        private set
    @Volatile var updateMs: Float = 0f  // coste de la última update() (diagnóstico)
        private set
    /** Ampliar el fondo con la ultra gran angular si se puede. Se aplica al crear la sesión. */
    @Volatile var useUltra = true
        set(value) { field = value; if (value) ultraBroken = false }
    @Volatile private var ultraBroken = false
    /** Relieve del fondo con Depth Anything (necesita la ultra). Se puede cambiar en marcha; sin él las cámaras casan igual. */
    @Volatile var useDepth = true
    /** Estado de la unión de las cámaras y el relieve para el diagnóstico; null si no se usa la ultra. */
    @Volatile var depthStatus: String? = null
        private set
    private val ctl = UltraWide.ctl
    private val camHandler by lazy { Handler(HandlerThread("crvr-cam").apply { start() }.looper) }
    private var context: Context? = null
    private var spec: UltraWide.Spec? = null
    @Volatile private var link: UltraWide.Link? = null  // se cambia en crvr-ar-ctl con [lock]
    private var geometry: IntArray? = null
    @Volatile private var wantResumed = false
    private val turn = AtomicInteger(0)  // para saltarse lo que quede en cola de un cambio anterior
    @Volatile var created = false
        private set

    /**
     * Prepara ARCore (UI). Devuelve false si aún no se puede: instalándose (se reintenta en onResume) o no disponible
     * ([status] explica por qué). Requiere el permiso de cámara concedido. La sesión se crea al abrir la cámara, cuando la
     * anterior ya está cerrada: ARCore se cae si hay dos a la vez.
     */
    fun create(activity: Activity, userRequestedInstall: Boolean): Boolean {
        if (created) return true
        try {
            if (ArCoreApk.getInstance().requestInstall(activity, userRequestedInstall) == ArCoreApk.InstallStatus.INSTALL_REQUESTED) {
                status = "instalando ARCore (Google Play Services para RA)…"
                return false
            }
            synchronized(lock) { context = activity.applicationContext }
            created = true
            return true
        } catch (e: UnavailableException) {
            status = "ARCore no disponible (${e.javaClass.simpleName})"
        } catch (e: Exception) {
            status = "ARCore: ${e.message ?: e.javaClass.simpleName}"
        }
        Log.w(TAG, status)
        return false
    }

    /** Crea y configura la sesión (compartida si hay [sp] y ARCore usa esa misma cámara). */
    private fun newSession(ctx: Context, sp: UltraWide.Spec?): Session {
        var use = sp
        var s = if (sp != null) Session(ctx, EnumSet.of(Session.Feature.SHARED_CAMERA)) else Session(ctx)
        if (sp != null && s.cameraConfig.cameraId != sp.logicalId) {
            s.close()
            use = null
            s = Session(ctx)
        }
        // Cámara a 60 fps si el teléfono lo ofrece: el fondo se mueve con menos saltos.
        if (use == null) {
            val configs = s.getSupportedCameraConfigs(CameraConfigFilter(s).setTargetFps(EnumSet.of(CameraConfig.TargetFps.TARGET_FPS_60)))
            configs.firstOrNull()?.let { s.cameraConfig = it }
        }
        s.configure(Config(s).apply {
            updateMode = Config.UpdateMode.BLOCKING // una vuelta del hilo por imagen nueva
            planeFindingMode = Config.PlaneFindingMode.DISABLED
            lightEstimationMode = Config.LightEstimationMode.DISABLED
            depthMode = Config.DepthMode.DISABLED
            focusMode = Config.FocusMode.AUTO
        })
        synchronized(lock) {
            spec = use
            geometry?.let { s.setDisplayGeometry(it[0], it[1], it[2]) }
        }
        val size = s.cameraConfig.textureSize
        status = "cámara ${size.width}×${size.height} a ${s.cameraConfig.fpsRange.upper} fps" +
            (use?.let { " + ultra %.0f°".format(it.fieldDeg) } ?: "")
        Log.i(TAG, "ARCore listo: $status")
        return s
    }

    fun setDisplayGeometry(rotation: Int, width: Int, height: Int) {
        synchronized(lock) {
            geometry = intArrayOf(rotation, width, height)
            session?.setDisplayGeometry(rotation, width, height)
        }
    }

    fun resume() {
        wantResumed = true
        val n = turn.incrementAndGet()
        ctl.execute { if (n == turn.get()) openCamera() }
    }

    fun pause() {
        wantResumed = false
        turn.incrementAndGet()
        ctl.execute { closeCamera(synchronized(lock) { session }) }
    }

    fun close() {
        wantResumed = false
        created = false
        turn.incrementAndGet()
        latest = null
        status = "cerrada"
        ctl.execute { destroy() }
    }

    // --- Hilo crvr-ar-ctl ---

    private fun openCamera() {
        if (resumed || !wantResumed) return
        val ctx = synchronized(lock) { context } ?: return
        val s = synchronized(lock) { session } ?: try {
            val wide = if (useUltra && !ultraBroken) UltraWide.find(ctx.getSystemService(CameraManager::class.java)) else null
            newSession(ctx, wide).also { synchronized(lock) { session = it } }
        } catch (e: Exception) {
            status = if (e is UnavailableException) "ARCore no disponible (${e.javaClass.simpleName})" else "ARCore: ${e.message ?: e.javaClass.simpleName}"
            Log.w(TAG, status)
            return
        }
        val sp = synchronized(lock) { spec }
        if (sp == null) {
            synchronized(lock) {
                if (session !== s) return
                try {
                    s.resume()
                    resumed = true
                } catch (e: CameraNotAvailableException) {
                    status = "la cámara está ocupada por otra app"
                }
            }
            return
        }
        var l: UltraWide.Link? = null
        try {
            l = UltraWide.Link(ctx.getSystemService(CameraManager::class.java), s, sp, camHandler) { lost, why ->
                ctl.execute { if (link === lost) withoutUltra(s, why) }
            }
            l.open()
            synchronized(lock) { link = l; resumed = true }
        } catch (e: Exception) {
            synchronized(lock) { link = l }
            withoutUltra(s, e.message ?: e.javaClass.simpleName)
        }
    }

    private fun destroy() {
        val s = synchronized(lock) { session }
        closeCamera(s)
        synchronized(lock) { session = null; boundSession = null }
        s?.close()
    }

    /** Cierra la cámara de [s] y deja la sesión lista para reanudar o destruir. */
    private fun closeCamera(s: Session?) {
        val l: UltraWide.Link?
        synchronized(lock) {
            l = link
            if (s != null && (resumed || l != null)) runCatching { s.pause() }
            resumed = false
        }
        if (l != null) {
            l.close()
            synchronized(lock) { link = null; l.release() }
        }
    }

    /** La ultra no funciona en este teléfono o ha dejado de hacerlo: se sigue solo con la principal. */
    private fun withoutUltra(old: Session, why: String) {
        Log.w(TAG, "sin ultra gran angular: $why")
        ultraBroken = true
        if (synchronized(lock) { session !== old }) return
        destroy()
        openCamera()
    }

    // ---------------------------------------------------------------------------------------------
    // Hilo de ARCore con contexto GL compartido

    private var glThread: Thread? = null
    @Volatile private var glRunning = false

    /** Hilo GL del visor: arranca el hilo de ARCore compartiendo [shared]; [textures] son texturas OES de ese contexto. */
    override fun startGl(display: EGLDisplay, config: EGLConfig, shared: EGLContext, textures: IntArray) {
        stopGl()
        glRunning = true
        glThread = Thread({ glLoop(display, config, shared, textures) }, "crvr-ar").apply { start() }
    }

    /** Detiene el hilo (antes de destruir el contexto compartido o las texturas). */
    override fun stopGl() {
        glRunning = false
        glThread?.join(1000)
        glThread = null
        latest = null
        synchronized(lock) { boundSession = null }
    }

    private fun glLoop(display: EGLDisplay, config: EGLConfig, shared: EGLContext, textures: IntArray) {
        Process.setThreadPriority(Process.THREAD_PRIORITY_DISPLAY)
        if (!withSharedContext(display, config, shared) { loop(textures) }) {
            status = "no se pudo crear el contexto GL de la cámara"
            Log.e(TAG, status)
        }
    }

    private fun loop(textures: IntArray) {
        val ultra = UltraFeed()
        var feed: DepthFeed? = null
        var depth: DepthFeed.Depth? = null
        var lastTs = 0L
        val mains = ArrayDeque<Snapshot>() // últimas imágenes de la principal: la ultra llega con retraso
        var lastNewNs = System.nanoTime()
        while (glRunning) {
            val spec = link?.spec
            feed?.let { if (it.spec !== spec || it.relief != useDepth) { it.release(); feed = null; depth = null } }
            if (feed == null && spec != null) context?.let { feed = DepthFeed(it, spec, useDepth) }
            depthStatus = feed?.status
            var snap: Snapshot? = null
            synchronized(lock) {
                val s = session
                if (s != null && resumed) {
                    if (boundSession !== s) {
                        s.setCameraTextureNames(textures)
                        boundSession = s
                        lastNewNs = System.nanoTime()
                    }
                    val l = link
                    val t0 = System.nanoTime()
                    snap = try {
                        val frame = s.update()
                        // Compartida: frame.timestamp cambia en cada vuelta aunque la imagen sea la misma.
                        val ts = if (l != null) frame.androidCameraTimestamp else frame.timestamp
                        if (ts == 0L || (l != null && ts == lastTs)) null
                        else {
                            lastTs = ts
                            val pose = read(frame, ts, l)
                            if (l != null) {
                                val u = ultra.next(l, ts, pose.qCamera, pose.headPos)
                                val main = partner(mains, pose, u)
                                val f = feed
                                if (f != null && u != null)
                                    depth = f.next(u, main, main.tracking && kotlin.math.abs(u.seenNs - main.timestampNs) < 20_000_000L)
                                // Una profundidad vieja (sin puntos, sin seguimiento) es peor que ninguna.
                                Snapshot(main, pose, u, depth?.takeIf { f != null && pose.tracking && ts - it.timestampNs < DEPTH_MAX_AGE_NS })
                            } else pose
                        }
                    } catch (e: Exception) { null }
                    updateMs = (System.nanoTime() - t0) / 1e6f
                    if (snap != null || !wantResumed) lastNewNs = System.nanoTime()
                    else if (l != null && System.nanoTime() - lastNewNs > 4_000_000_000L) {
                        lastNewNs = System.nanoTime()
                        ctl.execute { if (link === l) withoutUltra(s, "4 s sin imágenes") }
                    }
                } else lastNewNs = System.nanoTime()
            }
            if (snap != null) {
                GLES20.glFinish() // la imagen ya está en la textura cuando el visor la vea
                latest = snap
            } else {
                Thread.sleep(if (link != null) 2 else 10)
            }
        }
        feed?.release()
        depthStatus = null
        synchronized(lock) { ultra.release() }
    }

    /**
     * La imagen de la principal que se enseña con la ultra [u]: la del instante más cercano, aunque ya
     * haya otra más nueva. Con las dos de momentos distintos, lo que se mueve sale partido en la unión.
     */
    private fun partner(mains: ArrayDeque<Snapshot>, newest: Snapshot, u: Ultra?): Snapshot {
        mains.addLast(newest)
        while (mains.size > 3) mains.removeFirst() // el visor da 4 texturas a ARCore: estas siguen intactas
        if (u == null || newest.timestampNs - u.seenNs > 150_000_000L) return newest
        val shown = latest?.timestampNs ?: 0L
        return mains.filter { it.timestampNs >= shown }.minByOrNull { kotlin.math.abs(it.timestampNs - u.seenNs) } ?: newest
    }

    /**
     * Recoge las imágenes de la ultra en el hilo GL de ARCore. Cada una se publica con la pose de ARCore en su instante
     * ([UltraWide.Spec.lagNs]), entre las de las dos imágenes vecinas de la principal.
     */
    private class UltraFeed {
        private var link: UltraWide.Link? = null
        private var copier: UltraWide.Copier? = null
        private val oes = IntArray(1)
        private val poses = ArrayDeque<Triple<Long, FloatArray, FloatArray>>()
        private var held = 0L  // hora de la imagen que ya está en [oes] pero aún no se ha publicado
        private var current: Ultra? = null

        fun next(l: UltraWide.Link, ts: Long, qMain: FloatArray, posMain: FloatArray): Ultra? {
            if (link !== l) attach(l)
            poses.addLast(Triple(ts, qMain, posMain))
            while (poses.size > 12) poses.removeFirst()
            while (true) {
                if (held == 0L) {
                    if (l.pending.get() <= 0) break
                    l.pending.decrementAndGet()
                    l.texture.updateTexImage()
                    held = l.texture.timestamp
                }
                val seen = held - l.spec.lagNs
                if (seen > ts + 2_000_000L) break // su pose llega con la próxima imagen
                val i = poses.indexOfLast { it.first <= seen + 2_000_000L }
                if (i >= 0) {
                    val a = poses[i]
                    val b = poses.getOrNull(i + 1) ?: a
                    val f = if (b === a) 0f else ((seen - a.first).toFloat() / (b.first - a.first)).coerceIn(0f, 1f)
                    current = Ultra(copier!!.copy(oes[0]), CameraRig.ultraPose(ArMath.between(a.second, b.second, f), l.spec.ultraFromMain), l.spec.ultra.k, l.spec.ultra.d,
                        l.spec.offset, FloatArray(3) { a.third[it] + f * (b.third[it] - a.third[it]) }, held, seen)
                }
                held = 0L
            }
            return current
        }

        private fun attach(l: UltraWide.Link) {
            release()
            GLES20.glGenTextures(1, oes, 0)
            l.texture.attachToGLContext(oes[0])
            copier = UltraWide.Copier(l.spec.size)
            link = l
        }

        fun release() {
            link?.let { runCatching { it.texture.detachFromGLContext() } } // el visor puede reanudar con otro contexto
            link = null
            copier?.release()
            copier = null
            if (oes[0] != 0) GLES20.glDeleteTextures(1, oes, 0)
            oes[0] = 0
            poses.clear()
            held = 0L
            current = null
        }
    }

    private fun read(frame: Frame, timestampNs: Long, link: UltraWide.Link?): Snapshot {
        val cam = frame.camera
        val qCam = FloatArray(4)
        cam.pose.getRotationQuaternion(qCam, 0)
        val head = cam.displayOrientedPose
        val qHead = FloatArray(4)
        head.getRotationQuaternion(qHead, 0)
        val pos = FloatArray(3)
        head.getTranslation(pos, 0)
        val k = cam.textureIntrinsics
        val d = k.imageDimensions
        val optics = link?.let { it.spec.mainOptics(it.lastResult, d[0], d[1]) } ?: k.let {
            val f = it.focalLength
            val p = it.principalPoint
            UltraWide.Optics(floatArrayOf(f[0] / d[0], f[1] / d[1], p[0] / d[0], p[1] / d[1]), FloatArray(3))
        }
        return Snapshot(frame.cameraTextureName, qCam, pos, qHead, pos, optics, d[0], d[1],
            cam.trackingState == TrackingState.TRACKING, timestampNs)
    }

    companion object {
        const val TAG = "CRVR-ar"
        private const val DEPTH_MAX_AGE_NS = 400_000_000L
    }
}
