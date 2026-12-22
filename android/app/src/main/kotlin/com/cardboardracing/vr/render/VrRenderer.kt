package com.cardboardracing.vr.render

import android.graphics.SurfaceTexture
import android.opengl.EGL14
import android.opengl.EGLConfig
import android.opengl.EGLContext
import android.opengl.EGLDisplay
import android.opengl.EGLExt
import android.opengl.EGLSurface
import android.opengl.GLES11Ext
import android.opengl.GLES20
import android.os.Build
import android.os.Handler
import android.os.HandlerThread
import android.os.Process
import android.util.Log
import android.view.Choreographer
import android.view.Surface
import com.cardboardracing.vr.cardboard.ArMath
import com.cardboardracing.vr.cardboard.CameraRig
import com.cardboardracing.vr.cardboard.ToneFit
import com.cardboardracing.vr.cardboard.LensDistortion
import com.cardboardracing.vr.cardboard.Reprojection
import com.cardboardracing.vr.video.Window
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.nio.FloatBuffer
import java.nio.ShortBuffer

/**
 * Render del visor (Fase 4) en un hilo GL propio, sincronizado con la pantalla (Choreographer):
 *  1. MediaCodec decodifica a una SurfaceTexture (textura OES).
 *  2. En cada refresco se toma el frame más reciente y la orientación actual del teléfono, predicha al instante de
 *     presentación previsto, y se dibuja cada ojo con su malla de distorsión. El shader aplica la reproyección
 *     rotacional M = R_frame⁻¹·R_actual a cada dirección antes de leer el frame.
 *  3. Con Android 13+ el instante de presentación previsto sale del FrameTimeline (Choreographer.postVsyncCallback)
 *     y se pasa a eglPresentationTimeANDROID.
 */
class VrRenderer(private val source: Source) {

    /** Datos que el renderer necesita de fuera (llamados en el hilo GL). */
    interface Source {
        /** Orientación actual (x, y, z, w), velocidad angular (rad/s) y hora de la muestra (reloj del teléfono). */
        fun currentPose(q: FloatArray, w: FloatArray): Long
        /** Datos del frame de vídeo con este índice: orientación de render en [q]; devuelve false si no se conoce. */
        fun frameInfo(frameIndex: Int, q: FloatArray, times: LongArray): Boolean
    }

    class Config(
        val lens: LensDistortion?,         // null = vista plana (sin lentes)
        val streamTanL: FloatArray,         // tangentes del stream por ojo: izq, der, abajo, arriba
        val streamTanR: FloatArray,
        val streamWidth: Int, val streamHeight: Int,
        val reprojection: Boolean,
        /** Realidad aumentada: el stream es el escritorio plano y aquí se compone sobre la cámara (ArCamera). */
        val ar: Boolean = false,
        val ipdM: Float = 0.063f,
        /**
         * Pantalla fija delante (visor de dron): el stream es el escritorio plano y se dibuja [arScreen] siempre en el
         * mismo sitio de la vista. No usa la cabeza, la cámara ni la reproyección.
         */
        val headLocked: Boolean = false,
    )

    // --- Realidad aumentada ---
    /** Fondo de realidad aumentada: su hilo se engancha al contexto GL del visor (en el hilo GL). */
    var arCamera: ArBackground? = null
        set(value) {
            if (field === value) return
            val old = field
            field = value
            handler?.post { old?.stopGl(); attachArCamera() }
        }
    @Volatile var arScreen = ArMath.Screen()
    /** Lo incrementa la actividad con cada muestra de tracking marcada como recentrada (el PC recentra con la misma). */
    @Volatile var recenterCount = 0
    @Volatile var arTracking = false
        private set
    @Volatile var arCameraFps = 0f
        private set
    private var eglConfig: EGLConfig? = null
    private val camTextures = IntArray(4)  // ARCore rota entre ellas (ArCamera)
    private val align = ArMath.Alignment()
    private var qRef: FloatArray? = null
    private var refPos = FloatArray(3)
    private var headPos = FloatArray(3)
    private var seenRecenter = 0
    private var newWorld = false    // cámara recién puesta: su origen no tiene nada que ver con el anterior
    /** Imágenes por segundo de la ultra gran angular (0 = no se usa). */
    @Volatile var arUltraFps = 0f
        private set
    private var lastUltraTs = 0L
    private var ultraFrames = 0
    private val mUltra = FloatArray(9)
    private val mDepth = FloatArray(9)
    // Posición de cada ojo vista desde la principal, la ultra y la imagen de la profundidad (m).
    private val eyeMain = Array(2) { FloatArray(3) }
    private val eyeUltra = Array(2) { FloatArray(3) }
    private val eyeDepth = Array(2) { FloatArray(3) }
    private var depthRamp = 0f      // 0 = fondo plano, 1 = con relieve (entra y sale poco a poco)
    private var depthRampNs = 0L
    private var lastDepth: DepthFeed.Depth? = null
    private var lastCamTs = 0L
    private var camFrames = 0

    private var arProgram = 0
    private val mScreen = FloatArray(9)
    private val mCam = FloatArray(9)

    @Volatile var config: Config? = null
    @Volatile var decoderSurface: Surface? = null
        private set

    // Estadísticas (ms)
    val presentToPoseMs = Window()     // muestra de tracking usada en la reproyección → presentación prevista
    val pcToPresentMs = Window()       // inicio del frame en el PC → primera presentación prevista
    val renderMs = Window()            // CPU+GPU por refresco (hasta eglSwapBuffers)
    val headroomMs = Window()          // inicio del render → presentación prevista (profundidad de la cola de Android)
    @Volatile var justInTime = true
    @Volatile var earliestTimeline = true
    /** Modo calibración: rejilla de rectas y centros de lente sobre la imagen (o sobre fondo oscuro si no hay vídeo). */
    @Volatile var calibration = false
    @Volatile var calibrationLens: LensDistortion? = null
    /** Patrón del asistente de calibración del PC: 0 rejilla · 1 lentes · 2 altura · 3 distorsión · 4 escala. */
    @Volatile var calibStep = 0
    @Volatile private var calibRef: FloatArray? = null
    private val calibDelta = FloatArray(9)
    private val qCal = FloatArray(4)
    /** El paso de escala vuelve a tomar como referencia hacia donde mira la cabeza ahora. */
    fun resetCalibRef() { calibRef = null }
    private var lastRenderP95Ns = 2_500_000L
    private val recentRender = FloatArray(64)
    private var recentIdx = 0
    @Volatile var displayFps = 0f
        private set
    @Volatile var newFramesPerSec = 0f
        private set
    @Volatile var usesFrameTimeline = false
        private set

    private var thread: HandlerThread? = null
    private var handler: Handler? = null
    private var eglDisplay: EGLDisplay = EGL14.EGL_NO_DISPLAY
    private var eglContext: EGLContext = EGL14.EGL_NO_CONTEXT
    private var eglSurface: EGLSurface = EGL14.EGL_NO_SURFACE
    private var surfaceTexture: SurfaceTexture? = null
    private var oesTex = 0
    private var program = 0
    private var flatProgram = 0
    private var width = 0
    private var height = 0
    @Volatile private var running = false
    @Volatile private var frameAvailable = false
    private var meshes: Array<Pair<FloatBuffer, ShortBuffer>>? = null
    private var meshLens: LensDistortion? = null
    private val texMatrix = FloatArray(16)
    private val delta = FloatArray(9)
    private val qNow = FloatArray(4)
    private val wNow = FloatArray(3)
    private val qFrame = floatArrayOf(0f, 0f, 0f, 1f)
    private val times = LongArray(2) // [0] pcStart, [1] poseSample
    private var currentFrame = -1
    private var currentFrameShown = false
    private var frameCount = 0
    private var newFrameCount = 0
    private var fpsWindowStart = 0L

    /** Arranca el hilo GL sobre la Surface de la vista. Llamar desde la UI. */
    fun start(output: Surface, w: Int, h: Int) {
        stop()
        val t = HandlerThread("crvr-gl", Process.THREAD_PRIORITY_URGENT_DISPLAY).apply { start() }
        thread = t
        val hd = Handler(t.looper)
        handler = hd
        running = true
        val ready = java.util.concurrent.CountDownLatch(1)
        hd.post {
            try {
                initGl(output, w, h)
            } catch (e: Exception) {
                Log.e(TAG, "No se pudo iniciar OpenGL ES: ${e.message}")
            }
            ready.countDown()
            scheduleNext()
        }
        ready.await(2, java.util.concurrent.TimeUnit.SECONDS)
    }

    fun resize(w: Int, h: Int) { handler?.post { width = w; height = h } }

    fun stop() {
        running = false
        val hd = handler ?: return
        val done = java.util.concurrent.CountDownLatch(1)
        hd.post {
            releaseGl()
            done.countDown()
        }
        done.await(1, java.util.concurrent.TimeUnit.SECONDS)
        thread?.quitSafely()
        thread = null
        handler = null
        decoderSurface = null
    }

    // ------------------------------------------------------------------------------------------
    private fun scheduleNext() {
        if (!running) return
        val ch = Choreographer.getInstance()
        if (Build.VERSION.SDK_INT >= 33) {
            usesFrameTimeline = true
            ch.postVsyncCallback { data ->
                // Render "justo a tiempo": se espera hasta poco antes del plazo de este frame para usar la pose más
                // reciente posible (el render cuesta ~2 ms; margen = p95 del render + 2 ms).
                val now = System.nanoTime()
                val budget = (lastRenderP95Ns + 2_000_000L).coerceIn(3_000_000L, 8_000_000L)
                // Opcionalmente, la línea de tiempo más temprana cuyo plazo aún da para renderizar (menos cola).
                val tl = if (earliestTimeline) {
                    data.frameTimelines.filter { it.deadlineNanos - now > budget }.minByOrNull { it.expectedPresentationTimeNanos }
                        ?: data.preferredFrameTimeline
                } else data.preferredFrameTimeline
                val wait = tl.deadlineNanos - budget - now
                if (justInTime && wait > 0) java.util.concurrent.locks.LockSupport.parkNanos(wait)
                headroomMs.add((tl.expectedPresentationTimeNanos - System.nanoTime()) / 1e6f)
                drawFrame(tl.expectedPresentationTimeNanos)
                scheduleNext()
            }
        } else {
            ch.postFrameCallback { vsyncNs ->
                drawFrame(vsyncNs + 2 * 8_333_333L)
                scheduleNext()
            }
        }
    }

    private fun initGl(output: Surface, w: Int, h: Int) {
        width = w; height = h
        eglDisplay = EGL14.eglGetDisplay(EGL14.EGL_DEFAULT_DISPLAY)
        val ver = IntArray(2)
        check(EGL14.eglInitialize(eglDisplay, ver, 0, ver, 1)) { "eglInitialize" }
        val attribs = intArrayOf(
            EGL14.EGL_RED_SIZE, 8, EGL14.EGL_GREEN_SIZE, 8, EGL14.EGL_BLUE_SIZE, 8,
            EGL14.EGL_RENDERABLE_TYPE, EGL14.EGL_OPENGL_ES2_BIT, EGL14.EGL_NONE,
        )
        val configs = arrayOfNulls<EGLConfig>(1)
        val n = IntArray(1)
        check(EGL14.eglChooseConfig(eglDisplay, attribs, 0, configs, 0, 1, n, 0) && n[0] > 0) { "eglChooseConfig" }
        eglConfig = configs[0]
        eglContext = EGL14.eglCreateContext(eglDisplay, configs[0], EGL14.EGL_NO_CONTEXT, intArrayOf(EGL14.EGL_CONTEXT_CLIENT_VERSION, 2, EGL14.EGL_NONE), 0)
        eglSurface = EGL14.eglCreateWindowSurface(eglDisplay, configs[0], output, intArrayOf(EGL14.EGL_NONE), 0)
        check(EGL14.eglMakeCurrent(eglDisplay, eglSurface, eglSurface, eglContext)) { "eglMakeCurrent" }
        EGL14.eglSwapInterval(eglDisplay, 1)

        val tex = IntArray(1)
        GLES20.glGenTextures(1, tex, 0)
        oesTex = tex[0]
        GLES20.glBindTexture(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, oesTex)
        GLES20.glTexParameteri(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, GLES20.GL_TEXTURE_MIN_FILTER, GLES20.GL_LINEAR)
        GLES20.glTexParameteri(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, GLES20.GL_TEXTURE_MAG_FILTER, GLES20.GL_LINEAR)
        GLES20.glTexParameteri(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, GLES20.GL_TEXTURE_WRAP_S, GLES20.GL_CLAMP_TO_EDGE)
        GLES20.glTexParameteri(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, GLES20.GL_TEXTURE_WRAP_T, GLES20.GL_CLAMP_TO_EDGE)
        val st = SurfaceTexture(oesTex)
        st.setOnFrameAvailableListener({ frameAvailable = true }, handler)
        surfaceTexture = st
        decoderSurface = Surface(st)
        program = buildProgram(VS, FS_LENS)
        flatProgram = buildProgram(VS, FS_FLAT)
        arProgram = buildProgram(VS, FS_AR)
        GLES20.glGenTextures(camTextures.size, camTextures, 0)
        for (t in camTextures) {
            GLES20.glBindTexture(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, t)
            GLES20.glTexParameteri(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, GLES20.GL_TEXTURE_MIN_FILTER, GLES20.GL_LINEAR)
            GLES20.glTexParameteri(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, GLES20.GL_TEXTURE_MAG_FILTER, GLES20.GL_LINEAR)
            GLES20.glTexParameteri(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, GLES20.GL_TEXTURE_WRAP_S, GLES20.GL_CLAMP_TO_EDGE)
            GLES20.glTexParameteri(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, GLES20.GL_TEXTURE_WRAP_T, GLES20.GL_CLAMP_TO_EDGE)
        }
        attachArCamera()
        Log.i(TAG, "OpenGL ES listo ${w}x$h (EGL ${ver[0]}.${ver[1]}), FrameTimeline ${Build.VERSION.SDK_INT >= 33}")
    }

    /** Hilo GL: arranca el hilo de la cámara actual sobre este contexto. */
    private fun attachArCamera() {
        align.reset()
        newWorld = true
        val cam = arCamera ?: return
        val cfg = eglConfig ?: return
        if (eglContext == EGL14.EGL_NO_CONTEXT || camTextures[0] == 0) return
        cam.startGl(eglDisplay, cfg, eglContext, camTextures.copyOf())
    }

    private fun releaseGl() {
        arCamera?.stopGl() // antes de destruir el contexto compartido y las texturas
        decoderSurface?.release()
        decoderSurface = null
        surfaceTexture?.release()
        surfaceTexture = null
        if (eglDisplay != EGL14.EGL_NO_DISPLAY) {
            if (program != 0) GLES20.glDeleteProgram(program)
            if (flatProgram != 0) GLES20.glDeleteProgram(flatProgram)
            if (arProgram != 0) GLES20.glDeleteProgram(arProgram)
            if (oesTex != 0) GLES20.glDeleteTextures(1, intArrayOf(oesTex), 0)
            if (camTextures[0] != 0) GLES20.glDeleteTextures(camTextures.size, camTextures, 0)
            EGL14.eglMakeCurrent(eglDisplay, EGL14.EGL_NO_SURFACE, EGL14.EGL_NO_SURFACE, EGL14.EGL_NO_CONTEXT)
            EGL14.eglDestroySurface(eglDisplay, eglSurface)
            EGL14.eglDestroyContext(eglDisplay, eglContext)
            EGL14.eglTerminate(eglDisplay)
        }
        program = 0; flatProgram = 0; arProgram = 0; oesTex = 0; camTextures.fill(0)
        eglConfig = null
        meshes = null; meshLens = null
        eglDisplay = EGL14.EGL_NO_DISPLAY; eglContext = EGL14.EGL_NO_CONTEXT; eglSurface = EGL14.EGL_NO_SURFACE
    }

    private fun drawFrame(expectedPresentNs: Long) {
        if (!running || eglSurface == EGL14.EGL_NO_SURFACE) return
        val t0 = System.nanoTime()
        val st = surfaceTexture ?: return
        if (frameAvailable) {
            frameAvailable = false
            runCatching { st.updateTexImage() }
            st.getTransformMatrix(texMatrix)
            val idx = (st.timestamp / 1000L).toInt() // pts del decodificador = frameIndex (µs → ns en la SurfaceTexture)
            if (idx != currentFrame) {
                currentFrame = idx
                currentFrameShown = false
                newFrameCount++
                if (!source.frameInfo(idx, qFrame, times)) { qFrame[0] = 0f; qFrame[1] = 0f; qFrame[2] = 0f; qFrame[3] = 1f; times[0] = 0; times[1] = 0 }
            }
        }
        val cfg = config
        GLES20.glViewport(0, 0, width, height)
        GLES20.glClearColor(0f, 0f, 0f, 1f)
        GLES20.glClear(GLES20.GL_COLOR_BUFFER_BIT)
        val flatScreen = cfg != null && (cfg.ar || cfg.headLocked)
        if (cfg != null && flatScreen && !(calibration && calibrationLens != null)) {
            if (cfg.headLocked) drawHeadLocked(cfg, hasFrame = currentFrame >= 0)
            else drawAr(cfg, expectedPresentNs, hasFrame = currentFrame >= 0)
            if (currentFrame >= 0 && !currentFrameShown && times[0] > 0) pcToPresentMs.add((expectedPresentNs - times[0]) / 1e6f)
            if (currentFrame >= 0) currentFrameShown = true
        } else if (cfg != null && !flatScreen && currentFrame >= 0) {
            val sampleNs = source.currentPose(qNow, wNow)
            val reproject = cfg.reprojection && sampleNs > 0
            if (reproject) {
                val predicted = Reprojection.predict(qNow, wNow, (expectedPresentNs - sampleNs) / 1e9f)
                Reprojection.deltaMatrix(qFrame, predicted, delta)
                presentToPoseMs.add((expectedPresentNs - sampleNs) / 1e6f)
            } else {
                delta.fill(0f); delta[0] = 1f; delta[4] = 1f; delta[8] = 1f
            }
            if (cfg.lens != null) drawLens(cfg, hasFrame = true) else drawFlat(cfg)
            if (!currentFrameShown && times[0] > 0) pcToPresentMs.add((expectedPresentNs - times[0]) / 1e6f)
            currentFrameShown = true
        } else if (calibration) {
            // Sin vídeo, o con la pantalla en RA o fija delante (no pasan por drawLens): solo el patrón sobre fondo oscuro.
            if (cfg?.ar == true) trackAr(arCamera?.latest, expectedPresentNs) // al cerrar el asistente, el fondo tiene que seguir en su sitio
            val l = calibrationLens
            if (l != null) {
                delta.fill(0f); delta[0] = 1f; delta[4] = 1f; delta[8] = 1f
                val one = floatArrayOf(1f, 1f, 1f, 1f)
                drawLens(Config(l, one, one, 2, 1, false), hasFrame = false)
            }
        }
        if (usesFrameTimeline) EGLExt.eglPresentationTimeANDROID(eglDisplay, eglSurface, expectedPresentNs)
        EGL14.eglSwapBuffers(eglDisplay, eglSurface)
        val t1 = System.nanoTime()
        renderMs.add((t1 - t0) / 1e6f)
        recentRender[recentIdx++ and 63] = (t1 - t0).toFloat()
        if ((recentIdx and 63) == 0) lastRenderP95Ns = recentRender.sorted()[60].toLong()
        frameCount++
        if (fpsWindowStart == 0L) fpsWindowStart = t1
        if (t1 - fpsWindowStart >= 1_000_000_000L) {
            val secs = (t1 - fpsWindowStart) / 1e9f
            displayFps = frameCount / secs
            newFramesPerSec = newFrameCount / secs
            arCameraFps = camFrames / secs
            arUltraFps = ultraFrames / secs
            frameCount = 0; newFrameCount = 0; camFrames = 0; ultraFrames = 0; fpsWindowStart = t1
        }
    }

    private fun ensureMeshes(lens: LensDistortion) {
        if (meshLens === lens && meshes != null) return
        meshes = Array(2) { eye ->
            val m = lens.mesh(eye, 40)
            val vb = ByteBuffer.allocateDirect(m.vertices.size * 4).order(ByteOrder.nativeOrder()).asFloatBuffer().put(m.vertices)
            vb.position(0)
            val ib = ByteBuffer.allocateDirect(m.indices.size * 2).order(ByteOrder.nativeOrder()).asShortBuffer().put(m.indices)
            ib.position(0)
            vb to ib
        }
        meshLens = lens
    }

    private fun drawLens(cfg: Config, hasFrame: Boolean) {
        val lens = cfg.lens ?: return
        ensureMeshes(lens)
        GLES20.glUseProgram(program)
        bindCommon(program)
        GLES20.glUniform1f(GLES20.glGetUniformLocation(program, "uCalib"), if (calibration) 1f else 0f)
        GLES20.glUniform1f(GLES20.glGetUniformLocation(program, "uCalibStep"), calibStep.toFloat())
        if (calibration && calibStep == 4) {
            // Paso de escala: la rejilla se fija en la habitación con el giro de la cabeza desde que empezó el paso.
            if (source.currentPose(qCal, wNow) > 0) {
                val ref = calibRef ?: qCal.copyOf().also { calibRef = it }
                Reprojection.deltaMatrix(ref, qCal, calibDelta)
            }
        } else {
            calibDelta.fill(0f); calibDelta[0] = 1f; calibDelta[4] = 1f; calibDelta[8] = 1f
        }
        GLES20.glUniformMatrix3fv(GLES20.glGetUniformLocation(program, "uCalibDelta"), 1, false, calibDelta, 0)
        GLES20.glUniform1f(GLES20.glGetUniformLocation(program, "uHasFrame"), if (hasFrame) 1f else 0f)
        // Píxel en tan-ángulo: ancho de pantalla / distancia pantalla-lente / píxeles, ×1,3 por el aumento de la lente.
        val tpp = lens.screenWidthM / lens.viewer.screenToLensDistance / width.coerceAtLeast(1) * 1.3f
        GLES20.glUniform2f(GLES20.glGetUniformLocation(program, "uTanPerPixel"), tpp, tpp)
        val aPos = GLES20.glGetAttribLocation(program, "aPos")
        val aTan = GLES20.glGetAttribLocation(program, "aTan")
        for (eye in 0..1) {
            val (vb, ib) = meshes!![eye]
            vb.position(0)
            GLES20.glVertexAttribPointer(aPos, 2, GLES20.GL_FLOAT, false, 16, vb)
            GLES20.glEnableVertexAttribArray(aPos)
            vb.position(2)
            GLES20.glVertexAttribPointer(aTan, 2, GLES20.GL_FLOAT, false, 16, vb)
            GLES20.glEnableVertexAttribArray(aTan)
            val s = if (eye == 0) cfg.streamTanL else cfg.streamTanR
            GLES20.glUniform4f(GLES20.glGetUniformLocation(program, "uStreamTan"), s[0], s[1], s[2], s[3])
            val f = lens.fovTangents(eye)
            GLES20.glUniform4f(GLES20.glGetUniformLocation(program, "uLensTan"), f[0], f[1], f[2], f[3])
            GLES20.glUniform1f(GLES20.glGetUniformLocation(program, "uEye"), eye.toFloat())
            ib.position(0)
            GLES20.glDrawElements(GLES20.GL_TRIANGLES, ib.capacity(), GLES20.GL_UNSIGNED_SHORT, ib)
        }
    }

    /** Vista plana: cada ojo en su mitad de pantalla con su relación de aspecto, con reproyección. */
    private fun drawFlat(cfg: Config) {
        GLES20.glUseProgram(flatProgram)
        bindCommon(flatProgram)
        val aPos = GLES20.glGetAttribLocation(flatProgram, "aPos")
        val aTan = GLES20.glGetAttribLocation(flatProgram, "aTan")
        val eyeAspect = (cfg.streamWidth / 2f) / cfg.streamHeight
        val halfW = width / 2
        for (eye in 0..1) {
            val s = if (eye == 0) cfg.streamTanL else cfg.streamTanR
            var vw = halfW
            var vh = (halfW / eyeAspect).toInt()
            if (vh > height) { vh = height; vw = (height * eyeAspect).toInt() }
            GLES20.glViewport(eye * halfW + (halfW - vw) / 2, (height - vh) / 2, vw, vh)
            // Quad a pantalla completa del viewport con las tangentes del propio stream en las esquinas.
            val q = floatArrayOf(
                -1f, -1f, -s[0], -s[2], 1f, -1f, s[1], -s[2], -1f, 1f, -s[0], s[3], 1f, 1f, s[1], s[3],
            )
            val vb = ByteBuffer.allocateDirect(q.size * 4).order(ByteOrder.nativeOrder()).asFloatBuffer().put(q)
            vb.position(0)
            GLES20.glVertexAttribPointer(aPos, 2, GLES20.GL_FLOAT, false, 16, vb)
            GLES20.glEnableVertexAttribArray(aPos)
            vb.position(2)
            GLES20.glVertexAttribPointer(aTan, 2, GLES20.GL_FLOAT, false, 16, vb)
            GLES20.glEnableVertexAttribArray(aTan)
            GLES20.glUniform4f(GLES20.glGetUniformLocation(flatProgram, "uStreamTan"), s[0], s[1], s[2], s[3])
            GLES20.glUniform1f(GLES20.glGetUniformLocation(flatProgram, "uEye"), eye.toFloat())
            GLES20.glDrawArrays(GLES20.GL_TRIANGLE_STRIP, 0, 4)
        }
        GLES20.glViewport(0, 0, width, height)
    }

    /**
     * Realidad aumentada. Todo en el mundo del tracking (el que también usa el PC para el ratón por cabeza):
     *  · la vista usa la orientación del giroscopio predicha al instante de presentación (alta frecuencia);
     *  · el fondo es la última imagen de la cámara, colocada con SU pose de ARCore pasada al mundo del tracking con la
     *    alineación (así queda quieta en la habitación aunque la imagen llegue con retraso);
     *  · la pantalla es la del PC, delante de la referencia tomada al centrar, y se ve desde la posición real de la
     *    cabeza (ARCore), con estéreo por ojo.
     */
    /** Seguimiento de la RA: casa el giro del teléfono con el de ARCore y sitúa la cabeza. Devuelve el giro de la cabeza. */
    private fun trackAr(snap: ArCamera.Snapshot?, expectedPresentNs: Long): FloatArray {
        if (snap != null && snap.timestampNs != lastCamTs) { lastCamTs = snap.timestampNs; camFrames++ }
        snap?.ultra?.let { if (it.timestampNs != lastUltraTs) { lastUltraTs = it.timestampNs; ultraFrames++ } }
        val sampleNs = source.currentPose(qNow, wNow)
        val head = if (sampleNs > 0) {
            presentToPoseMs.add((expectedPresentNs - sampleNs) / 1e6f)
            Reprojection.predict(qNow, wNow, (expectedPresentNs - sampleNs) / 1e9f)
        } else floatArrayOf(0f, 0f, 0f, 1f)
        val speed = kotlin.math.sqrt(wNow[0] * wNow[0] + wNow[1] * wNow[1] + wNow[2] * wNow[2])
        if (snap != null && snap.tracking && sampleNs > 0) {
            val a = align.update(qNow.copyOf(), snap.qHead, speed)
            headPos = ArMath.rotate(a, snap.lastPos)
            if (newWorld) { newWorld = false; refPos = headPos.copyOf() }
        }
        arTracking = snap?.tracking == true
        val wide = snap?.wide == true
        if (wide) headPos = refPos.copyOf() // sin posición
        // Referencia de la pantalla: al empezar y con cada recentrado (la misma muestra con la que recentra el PC).
        if (sampleNs > 0 && (qRef == null || seenRecenter != recenterCount)) {
            seenRecenter = recenterCount
            qRef = ArMath.referenceFrom(qNow)
            refPos = headPos.copyOf()
        }
        return head
    }

    private fun drawAr(cfg: Config, expectedPresentNs: Long, hasFrame: Boolean) {
        val snap = arCamera?.latest
        val head = trackAr(snap, expectedPresentNs)
        val a = if (snap?.wide == true) NO_TURN else align.value
        val camRel = if (snap != null && a != null) ArMath.mul(ArMath.conj(ArMath.mul(a, snap.qCamera)), head) else null
        val ref = qRef ?: floatArrayOf(0f, 0f, 0f, 1f)
        val refInv = ArMath.conj(ref)
        val qRel = ArMath.mul(refInv, head)
        val hp = ArMath.rotate(refInv, floatArrayOf(headPos[0] - refPos[0], headPos[1] - refPos[1], headPos[2] - refPos[2]))
        if (camRel != null) ArMath.matrixOf(camRel, mCam)
        val ultra = snap?.ultra
        if (ultra != null && a != null) ArMath.matrixOf(ArMath.mul(ArMath.conj(ArMath.mul(a, ultra.qCamera)), head), mUltra)
        placeEyes(cfg, a, head, snap)
        drawScreen(cfg, qRel, hp, hasFrame, snap, hasCam = snap != null && camRel != null && !snap.wide && snap.imageWidth > 0, ultra = if (a != null) ultra else null)
    }

    /** Prepara el relieve del fondo: dónde está cada ojo respecto a cada cámara y a la imagen de la profundidad. */
    private fun placeEyes(cfg: Config, a: FloatArray?, head: FloatArray, snap: ArCamera.Snapshot?) {
        val now = System.nanoTime()
        val dt = ((now - depthRampNs) / 1e9f).coerceIn(0f, 0.1f)
        depthRampNs = now
        if (snap?.wide == true) { depthRamp = 0f; lastDepth = null; return }
        val ultra = snap?.ultra
        val fresh = if (ultra != null && a != null) snap.depth else null
        if (fresh != null) lastDepth = fresh
        depthRamp = (depthRamp + (if (fresh != null) dt else -dt) / DEPTH_FADE_S).coerceIn(0f, 1f)
        val d = lastDepth
        if (depthRamp == 0f) lastDepth = null
        if (d == null || ultra == null || a == null) { depthRamp = 0f; return }
        ArMath.matrixOf(ArMath.mul(ArMath.conj(ArMath.mul(a, d.qCamera)), head), mDepth)
        // En el mundo de ARCore. La imagen que se enseña puede ser anterior a la última posición de la cabeza.
        val headAr = ArMath.mul(ArMath.conj(a), head)
        for (eye in 0..1) {
            // Sin relieve la distancia solo sirve para que casen las cámaras: los dos ojos ven lo que la principal.
            val e = if (d.relief) ArMath.eyeOrigin(headAr, snap.lastPos, eye, cfg.ipdM) else snap.headPos
            from(e, snap.headPos, snap.qCamera, null, eyeMain[eye])
            from(e, ultra.mainPos, ultra.qCamera, ultra.offset, eyeUltra[eye])
            from(e, d.mainPos, d.qCamera, d.offset, eyeDepth[eye])
        }
    }

    private fun from(e: FloatArray, pos: FloatArray, q: FloatArray, offset: FloatArray?, out: FloatArray) {
        val v = ArMath.rotate(ArMath.conj(q), floatArrayOf(e[0] - pos[0], e[1] - pos[1], e[2] - pos[2]))
        for (i in 0..2) out[i] = v[i] + (offset?.get(i) ?: 0f)
    }

    /**
     * Pantalla fija delante (visor de dron): la del PC, siempre en el mismo sitio de la vista, con estéreo por ojo. Es la
     * misma pantalla de la realidad aumentada vista con la cabeza quieta en la referencia: sin giro, sin posición, sin
     * cámara (fondo oscuro) y sin reproyección, así que no se mueve aunque se gire o se mueva la cabeza.
     */
    private fun drawHeadLocked(cfg: Config, hasFrame: Boolean) {
        drawScreen(cfg, ArMath.HeadLocked.rotation, ArMath.HeadLocked.position, hasFrame, snap = null, hasCam = false, ultra = null)
    }

    /** Pantalla del PC (y la cámara de fondo si [hasCam]) vista desde la cabeza en [hp] con la orientación [qRel]. */
    private fun drawScreen(cfg: Config, qRel: FloatArray, hp: FloatArray, hasFrame: Boolean, snap: ArCamera.Snapshot?, hasCam: Boolean, ultra: ArCamera.Ultra?) {
        ArMath.matrixOf(qRel, mScreen)
        val p = arProgram
        GLES20.glUseProgram(p)
        GLES20.glActiveTexture(GLES20.GL_TEXTURE0)
        GLES20.glBindTexture(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, oesTex)
        GLES20.glUniform1i(GLES20.glGetUniformLocation(p, "uTex"), 0)
        GLES20.glActiveTexture(GLES20.GL_TEXTURE1)
        GLES20.glBindTexture(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, snap?.textureName ?: 0)
        GLES20.glUniform1i(GLES20.glGetUniformLocation(p, "uCam"), 1)
        GLES20.glActiveTexture(GLES20.GL_TEXTURE0)
        GLES20.glUniformMatrix4fv(GLES20.glGetUniformLocation(p, "uTexMatrix"), 1, false, texMatrix, 0)
        GLES20.glUniformMatrix3fv(GLES20.glGetUniformLocation(p, "uScreenFromEye"), 1, false, mScreen, 0)
        GLES20.glUniformMatrix3fv(GLES20.glGetUniformLocation(p, "uCamFromEye"), 1, false, mCam, 0)
        GLES20.glUniform1f(GLES20.glGetUniformLocation(p, "uHasCam"), if (hasCam) 1f else 0f)
        if (hasCam && snap != null) {
            val o = snap.optics
            GLES20.glUniform4f(GLES20.glGetUniformLocation(p, "uCamK"), o.k[0], o.k[1], o.k[2], o.k[3])
            GLES20.glUniform3f(GLES20.glGetUniformLocation(p, "uCamD"), o.d[0], o.d[1], o.d[2])
        }
        GLES20.glActiveTexture(GLES20.GL_TEXTURE2)
        GLES20.glBindTexture(GLES20.GL_TEXTURE_2D, ultra?.textureName ?: 0)
        GLES20.glUniform1i(GLES20.glGetUniformLocation(p, "uUltra"), 2)
        GLES20.glActiveTexture(GLES20.GL_TEXTURE0)
        GLES20.glUniform1f(GLES20.glGetUniformLocation(p, "uHasUltra"), if (ultra != null) 1f else 0f)
        if (ultra != null) {
            GLES20.glUniformMatrix3fv(GLES20.glGetUniformLocation(p, "uUltraFromEye"), 1, false, mUltra, 0)
            GLES20.glUniform4f(GLES20.glGetUniformLocation(p, "uUltraK"), ultra.k[0], ultra.k[1], ultra.k[2], ultra.k[3])
            GLES20.glUniform3f(GLES20.glGetUniformLocation(p, "uUltraD"), ultra.d[0], ultra.d[1], ultra.d[2])
        }
        val depth = if (ultra != null) lastDepth else null
        GLES20.glActiveTexture(GLES20.GL_TEXTURE3)
        GLES20.glBindTexture(GLES20.GL_TEXTURE_2D, depth?.textureName ?: 0)
        GLES20.glUniform1i(GLES20.glGetUniformLocation(p, "uDepth"), 3)
        GLES20.glActiveTexture(GLES20.GL_TEXTURE0)
        val ramp = if (depth != null) depthRamp else 0f
        GLES20.glUniform1f(GLES20.glGetUniformLocation(p, "uRelief"), ramp)
        if (depth != null) {
            GLES20.glUniformMatrix3fv(GLES20.glGetUniformLocation(p, "uDepthFromEye"), 1, false, mDepth, 0)
            GLES20.glUniform4f(GLES20.glGetUniformLocation(p, "uDepthK"), depth.k[0], depth.k[1], depth.k[2], depth.k[3])
            GLES20.glUniform1f(GLES20.glGetUniformLocation(p, "uNearW"), depth.near)
            GLES20.glUniform1f(GLES20.glGetUniformLocation(p, "uTexel"), 1f / (depth.k[0] * DepthFeed.N))
        }
        // Color de la ultra igualado al de la principal; entra a la vez que la distancia.
        fun tone(v: FloatArray?, i: Int) = 1f + ((v?.get(i) ?: 1f) - 1f) * ramp
        GLES20.glUniform3f(GLES20.glGetUniformLocation(p, "uUltraGain"), tone(depth?.gain, 0), tone(depth?.gain, 1), tone(depth?.gain, 2))
        GLES20.glUniform3f(GLES20.glGetUniformLocation(p, "uUltraGamma"), tone(depth?.gamma, 0), tone(depth?.gamma, 1), tone(depth?.gamma, 2))
        val s = arScreen.copy(aspect = cfg.streamHeight.toFloat() / cfg.streamWidth.coerceAtLeast(1))
        GLES20.glUniform4f(GLES20.glGetUniformLocation(p, "uGeo"), s.distanceM, s.radius, s.halfArc, s.height)
        GLES20.glUniform1f(GLES20.glGetUniformLocation(p, "uScreenW"), s.width)
        GLES20.glUniform1f(GLES20.glGetUniformLocation(p, "uCurved"), if (s.curved) 1f else 0f)
        GLES20.glUniform1f(GLES20.glGetUniformLocation(p, "uHasFrame"), if (hasFrame) 1f else 0f)
        val aPos = GLES20.glGetAttribLocation(p, "aPos")
        val aTan = GLES20.glGetAttribLocation(p, "aTan")
        val uOrigin = GLES20.glGetUniformLocation(p, "uOrigin")
        val uLensTan = GLES20.glGetUniformLocation(p, "uLensTan")
        val uCamOff = GLES20.glGetUniformLocation(p, "uCamOff")
        val uUltraOff = GLES20.glGetUniformLocation(p, "uUltraOff")
        val uDepthOff = GLES20.glGetUniformLocation(p, "uDepthOff")
        val uStepW = GLES20.glGetUniformLocation(p, "uStepW")
        val lens = cfg.lens
        if (lens != null) ensureMeshes(lens)
        for (eye in 0..1) {
            val o = ArMath.eyeOrigin(qRel, hp, eye, cfg.ipdM)
            GLES20.glUniform3f(uOrigin, o[0], o[1], o[2])
            // Mientras no hay distancias: los dos ojos ven lo mismo y las cámaras casan a 1 / FLAT_W.
            val flat = ultra?.offset ?: NO_OFFSET
            val em = eyeMain[eye]; val eu = eyeUltra[eye]; val ed = eyeDepth[eye]
            GLES20.glUniform3f(uCamOff, em[0] * ramp, em[1] * ramp, em[2] * ramp)
            GLES20.glUniform3f(uUltraOff, flat[0] + (eu[0] - flat[0]) * ramp, flat[1] + (eu[1] - flat[1]) * ramp, flat[2] + (eu[2] - flat[2]) * ramp)
            GLES20.glUniform3f(uDepthOff, ed[0], ed[1], ed[2])
            // Cada paso del rayo avanza poco más de un píxel de la profundidad: con más se saltaría los contornos.
            if (depth != null) GLES20.glUniform1f(uStepW, maxOf(depth.near / 24f,
                1.2f / (depth.k[0] * DepthFeed.N * maxOf(kotlin.math.hypot(ed[0], ed[1]), 1e-3f))))
            val vb: FloatBuffer
            if (lens != null) {
                val f = lens.fovTangents(eye)
                GLES20.glUniform4f(uLensTan, f[0], f[1], f[2], f[3])
                val (mv, ib) = meshes!![eye]
                vb = mv
                bindPosTan(aPos, aTan, vb)
                ib.position(0)
                GLES20.glDrawElements(GLES20.GL_TRIANGLES, ib.capacity(), GLES20.GL_UNSIGNED_SHORT, ib)
            } else {
                // Sin lentes: cada ojo en su mitad, ~90° de ancho.
                val halfW = width / 2
                GLES20.glViewport(eye * halfW, 0, halfW, height)
                val ty = height.toFloat() / halfW.coerceAtLeast(1)
                GLES20.glUniform4f(uLensTan, 1f, 1f, ty, ty)
                val q = floatArrayOf(-1f, -1f, -1f, -ty, 1f, -1f, 1f, -ty, -1f, 1f, -1f, ty, 1f, 1f, 1f, ty)
                vb = ByteBuffer.allocateDirect(q.size * 4).order(ByteOrder.nativeOrder()).asFloatBuffer().put(q)
                bindPosTan(aPos, aTan, vb)
                GLES20.glDrawArrays(GLES20.GL_TRIANGLE_STRIP, 0, 4)
            }
        }
        GLES20.glViewport(0, 0, width, height)
    }

    /** Nuevo stream de realidad aumentada: referencia y alineación se recalculan con las próximas muestras. */
    fun resetAr() {
        handler?.post { qRef = null; align.reset(); headPos = FloatArray(3); refPos = FloatArray(3) }
    }

    private fun bindPosTan(aPos: Int, aTan: Int, vb: FloatBuffer) {
        vb.position(0)
        GLES20.glVertexAttribPointer(aPos, 2, GLES20.GL_FLOAT, false, 16, vb)
        GLES20.glEnableVertexAttribArray(aPos)
        vb.position(2)
        GLES20.glVertexAttribPointer(aTan, 2, GLES20.GL_FLOAT, false, 16, vb)
        GLES20.glEnableVertexAttribArray(aTan)
    }

    private fun bindCommon(p: Int) {
        GLES20.glActiveTexture(GLES20.GL_TEXTURE0)
        GLES20.glBindTexture(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, oesTex)
        GLES20.glUniform1i(GLES20.glGetUniformLocation(p, "uTex"), 0)
        GLES20.glUniformMatrix4fv(GLES20.glGetUniformLocation(p, "uTexMatrix"), 1, false, texMatrix, 0)
        GLES20.glUniformMatrix3fv(GLES20.glGetUniformLocation(p, "uDelta"), 1, false, delta, 0)
    }

    companion object {
        const val TAG = "CRVR-gl"
        private const val DEPTH_FADE_S = 0.5f
        private val NO_OFFSET = FloatArray(3)
        private val NO_TURN = floatArrayOf(0f, 0f, 0f, 1f)

        internal fun buildProgram(vs: String, fs: String): Int {
            fun shader(type: Int, src: String): Int {
                val s = GLES20.glCreateShader(type)
                GLES20.glShaderSource(s, src)
                GLES20.glCompileShader(s)
                val ok = IntArray(1)
                GLES20.glGetShaderiv(s, GLES20.GL_COMPILE_STATUS, ok, 0)
                check(ok[0] != 0) { "shader: " + GLES20.glGetShaderInfoLog(s) }
                return s
            }
            val p = GLES20.glCreateProgram()
            GLES20.glAttachShader(p, shader(GLES20.GL_VERTEX_SHADER, vs))
            GLES20.glAttachShader(p, shader(GLES20.GL_FRAGMENT_SHADER, fs))
            GLES20.glLinkProgram(p)
            val ok = IntArray(1)
            GLES20.glGetProgramiv(p, GLES20.GL_LINK_STATUS, ok, 0)
            check(ok[0] != 0) { "link: " + GLES20.glGetProgramInfoLog(p) }
            return p
        }

        private const val VS = """
attribute vec2 aPos;
attribute vec2 aTan;
varying vec2 vTan;
void main() { vTan = aTan; gl_Position = vec4(aPos, 0.0, 1.0); }
"""

        // Común: dirección → reproyección → coordenada en la mitad del frame SBS de este ojo.
        private const val FS_COMMON = """
#extension GL_OES_EGL_image_external : require
precision highp float;
uniform samplerExternalOES uTex;
uniform mat4 uTexMatrix;
uniform mat3 uDelta;
uniform vec4 uStreamTan;   // izq, der, abajo, arriba
uniform float uEye;
uniform float uHasFrame;
uniform vec2 uTanPerPixel;  // tamaño aproximado de un píxel en tan-ángulo (sustituye a fwidth, que en GLES2 es una extensión)
varying vec2 vTan;
vec2 fwidthApprox(vec2 v) { return uTanPerPixel / 0.2; }
vec4 sampleStream(vec2 tanDir) {
    vec3 d = uDelta * vec3(tanDir, -1.0);
    if (d.z > -1e-4) return vec4(0.0, 0.0, 0.0, 1.0);
    vec2 t = d.xy / -d.z;
    float u = (t.x + uStreamTan.x) / (uStreamTan.x + uStreamTan.y);
    float v = (t.y + uStreamTan.z) / (uStreamTan.z + uStreamTan.w);   // 0 abajo, 1 arriba
    if (u < 0.0 || u > 1.0 || v < 0.0 || v > 1.0) return vec4(0.0, 0.0, 0.0, 1.0);
    vec2 st = (uTexMatrix * vec4((uEye + u) * 0.5, v, 0.0, 1.0)).xy;
    return texture2D(uTex, st);
}
"""
        private const val FS_LENS = FS_COMMON + """
uniform vec4 uLensTan;
uniform float uCalib;
uniform float uCalibStep;   // 0 rejilla · 1 lentes · 2 altura · 3 distorsión · 4 escala (fija en el mundo)
uniform mat3 uCalibDelta;   // giro de la cabeza desde que empezó el paso 4
float gridLine(vec2 t, float s, float w) {
    vec2 g = abs(fract(t / s + 0.5) - 0.5) * s / uTanPerPixel;
    return 1.0 - clamp(min(g.x, g.y) - w, 0.0, 1.0);
}
float bar(float d, float w) { return 1.0 - clamp(abs(d) / uTanPerPixel.x - w, 0.0, 1.0); }
void main() {
    if (vTan.x < -uLensTan.x || vTan.x > uLensTan.y || vTan.y < -uLensTan.z || vTan.y > uLensTan.w) {
        gl_FragColor = vec4(0.0, 0.0, 0.0, 1.0);
        return;
    }
    vec4 c = uHasFrame > 0.5 ? sampleStream(vTan) : vec4(0.05, 0.05, 0.06, 1.0);
    if (uCalib > 0.5 && uCalibStep > 0.5) {
        c.rgb *= 0.35;   // el vídeo (si lo hay) queda de fondo, atenuado
        vec3 white = vec3(1.0);
        if (uCalibStep < 1.5) {
            // Lentes: una cruz por ojo (verde izquierdo, roja derecho). Bien = se ven como una sola cruz.
            vec3 col = uEye < 0.5 ? vec3(0.2, 1.0, 0.3) : vec3(1.0, 0.25, 0.25);
            float a = max(bar(vTan.x, 2.0) * step(abs(vTan.y), 0.6), bar(vTan.y, 2.0) * step(abs(vTan.x), 0.6));
            float ring = bar(length(vTan) - 0.3, 1.0) * 0.5;
            c.rgb = mix(c.rgb, col, max(a, ring));
        } else if (uCalibStep < 2.5) {
            // Altura: horizonte y anillos concéntricos. Bien = los anillos quedan centrados dentro del círculo de la lente.
            float r = length(vTan);
            float rings = bar(abs(fract(r / 0.2 + 0.5) - 0.5) * 0.2, 1.0) * step(r, 1.3);
            c.rgb = mix(c.rgb, white, max(rings * 0.8, bar(vTan.y, 2.0)));
            c.rgb = mix(c.rgb, vec3(1.0, 0.8, 0.1), bar(vTan.x, 1.0) * 0.8);
        } else if (uCalibStep < 3.5) {
            // Distorsión: rejilla fina (0,1) con líneas gruesas cada 0,5. Bien = todas rectas hasta el borde.
            c.rgb = mix(c.rgb, white, gridLine(vTan, 0.1, 0.5) * 0.6);
            c.rgb = mix(c.rgb, vec3(0.3, 0.8, 1.0), gridLine(vTan, 0.5, 1.5));
        } else {
            // Escala: rejilla fija en la habitación. Bien = al girar la cabeza no se desliza ni "nada".
            vec3 d = uCalibDelta * vec3(vTan, -1.0);
            if (d.z < -1e-3) {
                vec2 t = d.xy / -d.z;
                c.rgb = mix(c.rgb, white, gridLine(t, 0.25, 1.0) * 0.8);
                if (length(t) < 0.03) c.rgb = vec3(1.0, 0.1, 0.1);
            }
        }
    } else if (uCalib > 0.5) {
        // Rejilla de rectas en el espacio virtual (cada 0,2 en tan-ángulo): a través de unas lentes bien calibradas
        // deben verse rectas. Marca roja en el centro óptico de cada lente.
        vec2 g = abs(fract(vTan / 0.2 + 0.5) - 0.5) / fwidthApprox(vTan / 0.2);
        float line = 1.0 - clamp(min(g.x, g.y) - 0.5, 0.0, 1.0);
        c = mix(c, vec4(1.0, 1.0, 1.0, 1.0), line * 0.8);
        if (length(vTan) < 0.015) c = vec4(1.0, 0.1, 0.1, 1.0);
    }
    gl_FragColor = c;
}
"""
        private const val FS_FLAT = FS_COMMON + """
void main() { gl_FragColor = sampleStream(vTan); }
"""

        // Realidad aumentada: fondo = cámara (con su pose), encima la pantalla del PC trazando un rayo por ojo.
        private const val FS_AR = """
#extension GL_OES_EGL_image_external : require
precision highp float;
uniform samplerExternalOES uTex;   // escritorio del PC (plano, mono)
uniform samplerExternalOES uCam;   // cámara trasera (ARCore)
uniform mat4 uTexMatrix;
uniform mat3 uScreenFromEye;       // ojo → espacio de la pantalla (referencia al centrar)
uniform vec3 uOrigin;              // ojo en el espacio de la pantalla (m)
uniform mat3 uCamFromEye;          // ojo → cámara física de la última imagen
uniform vec4 uCamK;                // fx/ancho, fy/alto, cx/ancho, cy/alto
uniform vec3 uCamD;                // distorsión radial
uniform sampler2D uUltra;          // ultra gran angular, alrededor de la principal
uniform mat3 uUltraFromEye;
uniform vec4 uUltraK;
uniform vec3 uUltraD;
uniform vec3 uUltraGain;           // color igualado al de la principal (ToneFit)
uniform vec3 uUltraGamma;
uniform vec3 uUltraOff;            // posición del ojo (o de la principal, sin relieve) vista desde la ultra (m)
uniform vec3 uCamOff;              // posición del ojo vista desde la principal (m); 0 sin relieve
uniform sampler2D uDepth;          // 1/z de cada punto de una imagen de la ultra
uniform mat3 uDepthFromEye;
uniform vec3 uDepthOff;            // posición del ojo vista desde la ultra en esa imagen (m)
uniform vec4 uDepthK;
uniform float uNearW;              // 1/z de lo más cercano: ahí empieza la búsqueda
uniform float uStepW;
uniform float uTexel;              // lado de un píxel de la profundidad, en tangente
uniform float uRelief;             // 0 = fondo plano, 1 = con la distancia de cada punto
uniform float uHasUltra;
uniform vec4 uGeo;                 // distancia, radio, medio arco (rad), alto
uniform float uScreenW;
uniform float uCurved;
uniform float uHasCam;
uniform float uHasFrame;
uniform vec4 uLensTan;             // izq, der, abajo, arriba
varying vec2 vTan;

bool hitScreen(vec3 o, vec3 d, out vec2 uv) {
    uv = vec2(-1.0);
    float D = uGeo.x; float R = uGeo.y; float halfArc = uGeo.z; float H = uGeo.w;
    if (uCurved < 0.5) {
        if (d.z > -1e-6) return false;
        float t = (-D - o.z) / d.z;
        if (t <= 0.0) return false;
        vec3 p = o + t * d;
        uv = vec2(p.x / uScreenW + 0.5, 0.5 - p.y / H);
        return true;
    }
    float cz = R - D;
    float a = d.x * d.x + d.z * d.z;
    if (a < 1e-9) return false;
    float b = 2.0 * (o.x * d.x + (o.z - cz) * d.z);
    float c = o.x * o.x + (o.z - cz) * (o.z - cz) - R * R;
    float disc = b * b - 4.0 * a * c;
    if (disc < 0.0) return false;
    float t = (-b + sqrt(disc)) / (2.0 * a);
    if (t <= 0.0) return false;
    vec3 p = o + t * d;
    float phi = atan(p.x, -(p.z - cz));
    uv = vec2(phi / (2.0 * halfArc) + 0.5, 0.5 - p.y / H);
    return true;
}

const float FLAT_W = 0.5;          // 1/z del fondo plano: 2 m

float depthAt(vec2 t) { return texture2D(uDepth, vec2(uDepthK.z + uDepthK.x * t.x, uDepthK.w - uDepthK.y * t.y)).r; }

/** El rayo en 1/t = w, visto por la ultra: x = 1/z de la superficie que hay ahí, y = 1/z del rayo. Si x >= y ya está dentro. */
vec2 march(vec3 d, float w) {
    vec3 q = d + uDepthOff * w;
    float iz = -1.0 / min(q.z, -1e-3);
    return vec2(depthAt(q.xy * iz), w * iz);
}

/**
 * 1/t del primer punto de la habitación que toca el rayo del ojo (de cerca a lejos). Si el rayo pasa por detrás del borde de
 * algo, ahí hay una parte que las cámaras no ven: se cambia [dir] para tomar el fondo que queda justo al lado.
 */
float findSurface(inout vec3 dir) {
    vec3 d = uDepthFromEye * dir;
    float w = uNearW;
    vec2 p = march(d, w);
    if (p.x >= p.y) return w;
    for (int i = 0; i < 25; i++) {
        float w1 = max(w - uStepW, 0.0);
        vec2 p1 = march(d, w1);
        if (p1.x < p1.y) { w = w1; p = p1; continue; }
        if (p1.x - p.x > 0.1 + 0.12 * p1.x) {        // salto de distancia: el borde de un objeto
            float edge = 0.5 * (p.x + p1.x);
            float a = w;
            float b = w1;
            for (int k = 0; k < 3; k++) {
                float m = 0.5 * (a + b);
                vec2 pm = march(d, m);
                if (pm.x > edge) { b = m; p1 = pm; } else a = m;
            }
            if (p1.x < p1.y) return b * p1.x / p1.y; // entra por delante: toca la cara que da al ojo
            vec3 q = d + uDepthOff * a;
            // Lo muy cercano está desenfocado y su contorno mancha el fondo: cuanto mayor el salto, más se aparta.
            float away = 3.0 + 2.0 * (p1.x - p.x);
            vec2 t = q.xy / -q.z + uDepthOff.xy * (away * uTexel / max(length(uDepthOff.xy), 1e-4));
            float s = depthAt(t);
            dir = (vec3(t, -1.0) - uDepthOff * s) * uDepthFromEye;
            return s;
        }
        for (int k = 0; k < 2; k++) {                // afinar entre los dos últimos pasos
            float m = mix(w, w1, clamp((p.y - p.x) / (p.y - p.x + p1.x - p1.y), 0.1, 0.9));
            vec2 pm = march(d, m);
            if (pm.x >= pm.y) { w1 = m; p1 = pm; } else { w = m; p = pm; }
        }
        return mix(w, w1, (p.y - p.x) / (p.y - p.x + p1.x - p1.y));
    }
    return 0.0;
}

/** Tangente → coordenada en la imagen de una lente. */
vec2 project(vec2 p, vec4 k, vec3 d) {
    float r = min(dot(p, p), ${CameraRig.LIMIT});
    p *= 1.0 + r * (d.x + r * (d.y + r * d.z));
    return vec2(k.z + k.x * p.x, k.w - k.y * p.y);   // imagen: x derecha, y abajo
}

void main() {
    if (vTan.x < -uLensTan.x || vTan.x > uLensTan.y || vTan.y < -uLensTan.z || vTan.y > uLensTan.w) {
        gl_FragColor = vec4(0.0, 0.0, 0.0, 1.0);
        return;
    }
    vec3 dir = vec3(vTan, -1.0);
    vec3 col = vec3(0.04, 0.045, 0.055);
    float w = FLAT_W;
    vec3 look = dir;                   // hacia dónde se mira el fondo
    if (uRelief > 0.0) {
        w = mix(FLAT_W, findSurface(look), uRelief);
        look = mix(dir, look, uRelief);
    }
    if (uHasUltra > 0.5) {
        vec3 du = uUltraFromEye * look + uUltraOff * w;
        if (du.z < -1e-4) {
            vec2 uv = project(du.xy / -du.z, uUltraK, uUltraD);
            if (uv.x >= 0.0 && uv.x <= 1.0 && uv.y >= 0.0 && uv.y <= 1.0)
                col = max(uUltraGain * pow(texture2D(uUltra, uv).rgb + ${ToneFit.LIFT}, uUltraGamma) - ${ToneFit.LIFT}, 0.0);
        }
    }
    if (uHasCam > 0.5) {
        vec3 dc = uCamFromEye * look + uCamOff * w;
        if (dc.z < -1e-4) {
            vec2 uv = project(dc.xy / -dc.z, uCamK, uCamD);
            vec2 e = min(uv, 1.0 - uv);
            float m = min(e.x, e.y);
            // Con la ultra detrás, el borde de la principal se funde con ella.
            if (m >= 0.0) col = mix(col, texture2D(uCam, uv).rgb, uHasUltra > 0.5 ? smoothstep(0.0, 0.06, m) : 1.0);
        }
    }
    vec2 suv;
    if (hitScreen(uOrigin, uScreenFromEye * dir, suv) && suv.x >= 0.0 && suv.x <= 1.0 && suv.y >= 0.0 && suv.y <= 1.0) {
        col = uHasFrame > 0.5 ? texture2D(uTex, (uTexMatrix * vec4(suv.x, 1.0 - suv.y, 0.0, 1.0)).xy).rgb : vec3(0.12, 0.13, 0.15);
    }
    gl_FragColor = vec4(col, 1.0);
}
"""
    }
}
