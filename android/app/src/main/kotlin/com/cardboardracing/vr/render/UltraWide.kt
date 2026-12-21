package com.cardboardracing.vr.render

import android.annotation.SuppressLint
import android.graphics.SurfaceTexture
import android.hardware.camera2.CameraCaptureSession
import android.hardware.camera2.CameraCharacteristics
import android.hardware.camera2.CameraDevice
import android.hardware.camera2.CameraManager
import android.hardware.camera2.CaptureRequest
import android.hardware.camera2.CaptureResult
import android.hardware.camera2.TotalCaptureResult
import android.hardware.camera2.params.OutputConfiguration
import android.hardware.camera2.params.SessionConfiguration
import android.opengl.GLES11Ext
import android.opengl.GLES20
import android.os.Build
import android.os.Handler
import android.util.Log
import android.util.Size
import android.view.Surface
import com.cardboardracing.vr.cardboard.CameraRig
import com.google.ar.core.Session
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.concurrent.CountDownLatch
import java.util.concurrent.Executors
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicInteger
import kotlin.math.abs

/**
 * Ultra gran angular a la vez que ARCore (documentation/CAMARAS-SIMULTANEAS.md). El S24 no deja abrir dos cámaras
 * traseras, pero sí pedir a la cámara lógica de ARCore (modo compartido) la imagen de otra de sus lentes.
 */
object UltraWide {
    const val TAG = "CRVR-ultra"
    /** Las cámaras se abren y se cierran aquí, de una en una: el teléfono no admite dos a la vez. */
    internal val ctl = Executors.newSingleThreadExecutor { Thread(it, "crvr-ar-ctl") }

    /** Cómo coloca una lente cada dirección en su imagen: fx/ancho, fy/alto, cx/ancho, cy/alto y distorsión radial (kappa 1–3). */
    class Optics(val k: FloatArray, val d: FloatArray)

    /**
     * Lo que la calibración de cada teléfono no acierta, medido con un tablero en una pantalla y seis enfoques
     * (documentation/CAMARAS-SIMULTANEAS.md): giro que le falta a la principal (rad) y su óptica. La focal y la distorsión
     * cambian con el enfoque D (dioptrías): cada pareja es valor con D = 0 y lo que cambia por dioptría.
     */
    /**
     * [lagNs]: con la misma hora, lo que enseña la ultra es 44 ms más viejo que lo que enseña la principal de ARCore (medido con
     * un objeto en movimiento en varios arranques). La hora de la ultra es la buena: da lo mismo cuando se usa sola.
     */
    internal class Correction(val lagNs: Long, val turn: FloatArray, val focal: FloatArray, val k1: FloatArray, val k2: FloatArray)
    private fun correction(model: String) = if (model.startsWith("SM-S921"))
        Correction(44_000_000L, floatArrayOf(-0.00473f, 0.00269f, -0.00037f), floatArrayOf(-0.01149f, 0.00275f), floatArrayOf(0.0788f, -0.0107f), floatArrayOf(-0.0739f, 0.00703f))
    else null

    /** Cámara lógica con la principal y una ultra calibradas. */
    class Spec internal constructor(
        val logicalId: String, val mainId: String, val ultraId: String,
        val zoom: Float,             // zoom con el que la ultra llega sin recortar
        val size: Size,
        val ultra: Optics,
        private val mainK: FloatArray, private val mainD: FloatArray, private val mainArray: Size,  // en píxeles del sensor entero
        private val published: FloatArray,  // giro entre lentes según el teléfono
        private val fix: Correction?,
        val offset: FloatArray,      // paralaje a 1 m (CameraRig.ultraOffset)
        val fieldDeg: Float,
        val ultraPose: FloatArray,   // LENS_POSE_ROTATION de la ultra
    ) {
        val lagNs = fix?.lagNs ?: 0L
        val mainHalfTan = mainArray.width / (2f * mainK[0])

        /** Giro que corrige el publicado; se afina en marcha con lo que se ve en las dos imágenes. */
        @Volatile var turn = fix?.turn ?: FloatArray(3)
            set(value) { field = value; ultraFromMain = CameraRig.corrected(published, value) }
        @Volatile var ultraFromMain = CameraRig.corrected(published, turn)
            private set

        /**
         * Óptica de la principal en una imagen de [w]×[h] (recorte centrado del sensor). La focal cambia un 1,5 % con el enfoque,
         * así que se usa la de la última captura. La de ARCore es fija y se queda corta un 3 %.
         */
        fun mainOptics(r: TotalCaptureResult?, w: Int, h: Int): Optics {
            @Suppress("DEPRECATION")
            val p = r?.physicalCameraResults?.get(mainId)
            val k = p?.get(CaptureResult.LENS_INTRINSIC_CALIBRATION)?.takeIf { it[0] > 0f && it[1] > 0f } ?: mainK
            val focus = (p?.get(CaptureResult.LENS_FOCUS_DISTANCE) ?: 1f).coerceIn(0f, 5f)
            fun at(v: FloatArray) = v[0] + v[1] * focus
            val f = if (fix != null) 1 + at(fix.focal) else 1f
            val scale = minOf(mainArray.width.toFloat() / w, mainArray.height.toFloat() / h)
            val cw = w * scale
            val ch = h * scale
            return Optics(floatArrayOf(f * k[0] / cw, f * k[1] / ch, (k[2] - (mainArray.width - cw) / 2) / cw, (k[3] - (mainArray.height - ch) / 2) / ch),
                if (fix != null) floatArrayOf(at(fix.k1), at(fix.k2), 0f) else mainD)
        }
    }

    /** Busca una ultra utilizable en la cámara trasera del teléfono; null si no hay o falta su calibración. */
    fun find(manager: CameraManager): Spec? = manager.cameraIdList.firstNotNullOfOrNull { id ->
        try { specOf(manager, id) } catch (e: Exception) { Log.w(TAG, "cámara $id: ${e.message}"); null }
    }

    private class Lens(val id: String, c: CameraCharacteristics) {
        val focal = c.get(CameraCharacteristics.LENS_INFO_AVAILABLE_FOCAL_LENGTHS)?.firstOrNull() ?: 0f
        val k = c.get(CameraCharacteristics.LENS_INTRINSIC_CALIBRATION)
        val rot = c.get(CameraCharacteristics.LENS_POSE_ROTATION)
        val pos = c.get(CameraCharacteristics.LENS_POSE_TRANSLATION)
        val array = c.get(CameraCharacteristics.SENSOR_INFO_PRE_CORRECTION_ACTIVE_ARRAY_SIZE)
        val distortion = c.get(CameraCharacteristics.LENS_DISTORTION)?.takeIf { it.size >= 3 } ?: FloatArray(3)
        val sizes = c.get(CameraCharacteristics.SCALER_STREAM_CONFIGURATION_MAP)?.getOutputSizes(SurfaceTexture::class.java).orEmpty()
        val calibrated get() = k != null && k[0] > 0f && k[1] > 0f && rot != null && pos != null && array != null
        val halfTan get() = array!!.width() / (2f * k!![0])
    }

    private fun specOf(manager: CameraManager, id: String): Spec? {
        val c = manager.getCameraCharacteristics(id)
        if (c.get(CameraCharacteristics.LENS_FACING) != CameraCharacteristics.LENS_FACING_BACK || c.physicalCameraIds.size < 2) return null
        val zoom = c.get(CameraCharacteristics.CONTROL_ZOOM_RATIO_RANGE)?.lower ?: return null
        if (zoom > 0.95f) return null
        val focal = c.get(CameraCharacteristics.LENS_INFO_AVAILABLE_FOCAL_LENGTHS)?.firstOrNull() ?: return null
        val lenses = c.physicalCameraIds.map { Lens(it, manager.getCameraCharacteristics(it)) }.filter { it.calibrated }
        val main = lenses.minByOrNull { abs(it.focal - focal) }?.takeIf { abs(it.focal - focal) < 0.05f } ?: return null
        val ultra = lenses.maxByOrNull { it.halfTan }?.takeIf { it.halfTan > main.halfTan * 1.2f } ?: return null
        val a = ultra.array!!
        val k = ultra.k!!
        // Misma proporción que el sensor: así la imagen es el sensor entero y la calibración vale sin recortes.
        val size = ultra.sizes.filter { it.width <= 1920 && abs(it.width.toFloat() / it.height - a.width().toFloat() / a.height()) < 0.01f }
            .maxByOrNull { it.width } ?: return null
        val fix = correction(Build.MODEL)
        return Spec(id, main.id, ultra.id, zoom, size,
            Optics(floatArrayOf(k[0] / a.width(), k[1] / a.height(), k[2] / a.width(), k[3] / a.height()), ultra.distortion.copyOf(3)),
            main.k!!, main.distortion.copyOf(3), Size(main.array!!.width(), main.array.height()),
            CameraRig.ultraFromMain(main.rot!!, ultra.rot!!), fix,
            CameraRig.ultraOffset(main.rot, main.pos!!, ultra.rot, ultra.pos!!),
            Math.toDegrees(2 * Math.atan(ultra.halfTan.toDouble())).toFloat(), ultra.rot)
    }

    /**
     * Cámara abierta en modo compartido: los flujos de ARCore atados a la principal y uno propio de la ultra.
     * [open] y [close] bloquean: se llaman desde un hilo que no sea el de [cam], donde llegan los avisos de la cámara.
     */
    class Link(private val manager: CameraManager, private val session: Session, val spec: Spec, private val cam: Handler,
               private val onLost: (Link, String) -> Unit) {
        val texture = SurfaceTexture(false).apply { setDefaultBufferSize(spec.size.width, spec.size.height) }
        val pending = AtomicInteger(0)  // imágenes de la ultra por recoger
        private val surface = Surface(texture)
        private val shared = session.sharedCamera
        private var device: CameraDevice? = null
        private var capture: CameraCaptureSession? = null
        private val started = CountDownLatch(1)
        private val captureClosed = CountDownLatch(1)
        private val deviceClosed = CountDownLatch(1)
        @Volatile private var problem: String? = null
        @Volatile private var running = false
        @Volatile private var closing = false
        /** Datos de la última captura (la focal de la principal depende del enfoque). */
        @Volatile var lastResult: TotalCaptureResult? = null
            private set
        private var wrongZoom = 0
        private var lastApplyNs = 0L

        init { texture.setOnFrameAvailableListener({ pending.incrementAndGet() }, cam) }

        private fun fail(why: String) {
            if (problem == null) problem = why
            started.countDown()
            if (running && !closing) { running = false; onLost(this, why) }
        }

        private val results = object : CameraCaptureSession.CaptureCallback() {
            /**
             * ARCore pone su propia petición al reanudar, con zoom 1: la ultra llega recortada. Se sustituye por una copia
             * con todos sus ajustes y el zoom mínimo; si ARCore la vuelve a cambiar, se repite.
             */
            override fun onCaptureCompleted(s: CameraCaptureSession, request: CaptureRequest, r: TotalCaptureResult) {
                lastResult = r
                if (!running || closing) return
                val z = r.get(CaptureResult.CONTROL_ZOOM_RATIO) ?: return
                if (abs(z - spec.zoom) < 0.05f) { wrongZoom = 0; return }
                val now = System.nanoTime()
                if (++wrongZoom < 5 || now - lastApplyNs < 500_000_000L) return
                lastApplyNs = now
                wrongZoom = 0
                try { widen(request) } catch (e: Exception) { if (!closing) Log.w(TAG, "zoom: ${e.message}") }
            }
        }

        @Suppress("UNCHECKED_CAST")
        private fun widen(from: CaptureRequest) {
            val s = capture ?: return
            val b = s.device.createCaptureRequest(CameraDevice.TEMPLATE_RECORD)
            for (key in from.keys) {
                if (key == CaptureRequest.SCALER_CROP_REGION || key == CaptureRequest.CONTROL_ZOOM_RATIO) continue
                val v = from.get(key) ?: continue
                runCatching { b.set(key as CaptureRequest.Key<Any>, v) }
            }
            b.set(CaptureRequest.CONTROL_ZOOM_RATIO, spec.zoom)
            shared.arCoreSurfaces.forEach { b.addTarget(it) }
            b.addTarget(surface)
            s.setRepeatingRequest(b.build(), results, cam)
            Log.i(TAG, "ultra ${spec.ultraId} sin recorte (zoom ${spec.zoom})")
        }

        private fun output(s: Surface, id: String) = OutputConfiguration(s).apply {
            setPhysicalCameraId(id)
            // La hora de cada imagen, sin convertir: es con lo que se busca su pose.
            if (Build.VERSION.SDK_INT >= 33 && s === surface) timestampBase = OutputConfiguration.TIMESTAMP_BASE_SENSOR
        }

        /** Abre la cámara y reanuda la sesión de ARCore. Lanza una excepción si el teléfono no lo admite. */
        @SuppressLint("MissingPermission")
        fun open() {
            shared.setAppSurfaces(spec.logicalId, listOf(surface))
            val onSession = object : CameraCaptureSession.StateCallback() {
                override fun onConfigured(s: CameraCaptureSession) {
                    capture = s
                    try {
                        val b = s.device.createCaptureRequest(CameraDevice.TEMPLATE_RECORD)
                        shared.arCoreSurfaces.forEach { b.addTarget(it) }
                        b.addTarget(surface)
                        s.setRepeatingRequest(b.build(), results, cam)
                    } catch (e: Exception) { fail("petición: ${e.message}") }
                }
                override fun onActive(s: CameraCaptureSession) = started.countDown()
                override fun onConfigureFailed(s: CameraCaptureSession) = fail("combinación de flujos rechazada")
                override fun onClosed(s: CameraCaptureSession) = captureClosed.countDown()
            }
            val onDevice = object : CameraDevice.StateCallback() {
                override fun onOpened(d: CameraDevice) {
                    device = d
                    try {
                        d.createCaptureSession(SessionConfiguration(SessionConfiguration.SESSION_REGULAR,
                            shared.arCoreSurfaces.map { output(it, spec.mainId) } + output(surface, spec.ultraId), { cam.post(it) },
                            shared.createARSessionStateCallback(onSession, cam)))
                    } catch (e: Exception) { fail("sesión: ${e.message}") }
                }
                override fun onClosed(d: CameraDevice) = deviceClosed.countDown()
                override fun onDisconnected(d: CameraDevice) { device = d; fail("la cámara está ocupada por otra app") }
                override fun onError(d: CameraDevice, error: Int) { device = d; fail("error $error de la cámara") }
            }
            manager.openCamera(spec.logicalId, shared.createARDeviceStateCallback(onDevice, cam), cam)
            check(started.await(5, TimeUnit.SECONDS)) { "la cámara no arranca" }
            problem?.let { error(it) }
            session.resume()
            shared.setCaptureCallback(results, cam)
            running = true
        }

        /**
         * Cierra la cámara (la sesión de ARCore ya en pausa). Espera a los avisos de cierre: si la sesión de ARCore se
         * destruye antes de recibirlos, ARCore se cae.
         */
        fun close() {
            closing = true
            running = false
            runCatching { capture?.close() }
            if (capture != null) captureClosed.await(3, TimeUnit.SECONDS)
            device?.let { it.close(); deviceClosed.await(3, TimeUnit.SECONDS) }
            val drained = CountDownLatch(1)
            cam.post { drained.countDown() }
            drained.await(1, TimeUnit.SECONDS)
        }

        /** Tras [close], cuando el hilo GL ya no la usa. */
        fun release() { surface.release(); texture.release() }
    }

    /**
     * Copia las imágenes de la ultra a tres texturas normales por turnos: la que mira el visor no se sobrescribe mientras
     * la lee. Todo en el hilo GL de ARCore.
     */
    class Copier(size: Size) {
        private val w = size.width
        private val h = size.height
        private val textures = IntArray(3)
        private val fbo = IntArray(1)
        private var next = 0
        private val program: Int
        private val quad = ByteBuffer.allocateDirect(32).order(ByteOrder.nativeOrder()).asFloatBuffer()
            .put(floatArrayOf(-1f, -1f, 1f, -1f, -1f, 1f, 1f, 1f)).apply { position(0) }

        init {
            GLES20.glGenTextures(3, textures, 0)
            for (t in textures) {
                GLES20.glBindTexture(GLES20.GL_TEXTURE_2D, t)
                GLES20.glTexImage2D(GLES20.GL_TEXTURE_2D, 0, GLES20.GL_RGBA, w, h, 0, GLES20.GL_RGBA, GLES20.GL_UNSIGNED_BYTE, null)
                GLES20.glTexParameteri(GLES20.GL_TEXTURE_2D, GLES20.GL_TEXTURE_MIN_FILTER, GLES20.GL_LINEAR)
                GLES20.glTexParameteri(GLES20.GL_TEXTURE_2D, GLES20.GL_TEXTURE_MAG_FILTER, GLES20.GL_LINEAR)
                GLES20.glTexParameteri(GLES20.GL_TEXTURE_2D, GLES20.GL_TEXTURE_WRAP_S, GLES20.GL_CLAMP_TO_EDGE)
                GLES20.glTexParameteri(GLES20.GL_TEXTURE_2D, GLES20.GL_TEXTURE_WRAP_T, GLES20.GL_CLAMP_TO_EDGE)
            }
            GLES20.glGenFramebuffers(1, fbo, 0)
            program = VrRenderer.buildProgram(VS, FS)
        }

        /** Copia la textura externa [oes] tal cual (fila 0 = arriba de la imagen) y devuelve la textura de destino. */
        fun copy(oes: Int): Int {
            val t = textures[next]
            next = (next + 1) % textures.size
            GLES20.glBindFramebuffer(GLES20.GL_FRAMEBUFFER, fbo[0])
            GLES20.glFramebufferTexture2D(GLES20.GL_FRAMEBUFFER, GLES20.GL_COLOR_ATTACHMENT0, GLES20.GL_TEXTURE_2D, t, 0)
            GLES20.glViewport(0, 0, w, h)
            for (cap in intArrayOf(GLES20.GL_BLEND, GLES20.GL_DEPTH_TEST, GLES20.GL_SCISSOR_TEST, GLES20.GL_CULL_FACE)) GLES20.glDisable(cap)
            GLES20.glUseProgram(program)
            GLES20.glActiveTexture(GLES20.GL_TEXTURE0)
            GLES20.glBindTexture(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, oes)
            GLES20.glUniform1i(GLES20.glGetUniformLocation(program, "uTex"), 0)
            val a = GLES20.glGetAttribLocation(program, "aPos")
            GLES20.glBindBuffer(GLES20.GL_ARRAY_BUFFER, 0)
            GLES20.glEnableVertexAttribArray(a)
            GLES20.glVertexAttribPointer(a, 2, GLES20.GL_FLOAT, false, 8, quad)
            GLES20.glDrawArrays(GLES20.GL_TRIANGLE_STRIP, 0, 4)
            GLES20.glDisableVertexAttribArray(a)
            GLES20.glBindFramebuffer(GLES20.GL_FRAMEBUFFER, 0)
            return t
        }

        fun release() {
            GLES20.glDeleteTextures(3, textures, 0)
            GLES20.glDeleteFramebuffers(1, fbo, 0)
            GLES20.glDeleteProgram(program)
        }

        private companion object {
            const val VS = "attribute vec2 aPos; varying vec2 vUv; void main() { vUv = aPos * 0.5 + 0.5; gl_Position = vec4(aPos, 0.0, 1.0); }"
            const val FS = "#extension GL_OES_EGL_image_external : require\nprecision highp float; uniform samplerExternalOES uTex; " +
                "varying vec2 vUv; void main() { gl_FragColor = vec4(texture2D(uTex, vUv).rgb, 1.0); }"
        }
    }
}
