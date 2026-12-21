package com.cardboardracing.vr.render

import android.content.Context
import android.opengl.GLES11Ext
import android.opengl.GLES20
import android.os.Process
import android.util.Half
import android.util.Log
import com.cardboardracing.vr.cardboard.ArMath
import com.cardboardracing.vr.cardboard.CameraRig
import com.cardboardracing.vr.cardboard.DepthFit
import com.cardboardracing.vr.cardboard.DepthGrid
import com.cardboardracing.vr.cardboard.StereoMatch
import com.cardboardracing.vr.cardboard.ToneFit
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.nio.ShortBuffer
import java.util.concurrent.Executors
import java.util.concurrent.locks.LockSupport
import kotlin.math.abs
import kotlin.math.exp

/**
 * Distancia de cada punto del fondo de RA. Hace falta para que la principal y la ultra casen (están a 1,6 cm) y para que
 * cada ojo vea la habitación desde su sitio.
 *
 * De las dos imágenes del mismo instante salen unos cientos de distancias medidas ([StereoMatch]). Depth Anything
 * ([DepthNet]) da la forma de todo lo demás y se ajusta a esas medidas ([DepthFit], [DepthGrid]). Sin el modelo ([relief]
 * = false, o un teléfono que no puede con él) queda un campo suave: basta para unir las cámaras, pero no para el relieve.
 * De los mismos puntos sale el color ([ToneFit]) y lo que le falta a la calibración del giro entre lentes.
 *
 * El modelo va más despacio que la cámara: entre una salida y la siguiente, [DepthAlign] la lleva a cada imagen nueva.
 *
 * [next] se llama en el hilo GL de ARCore y no espera al modelo; el resto va en el hilo "crvr-depth". Las
 * imágenes no se guardan ni salen del teléfono.
 */
class DepthFeed(private val context: Context, val spec: UltraWide.Spec, val relief: Boolean) {

    /** 1/z de cada punto de una imagen de la ultra (inmutable una vez publicado). */
    class Depth(
        val textureName: Int,      // GL_TEXTURE_2D, un canal, fila 0 = arriba
        val qCamera: FloatArray,   // ultra → mundo ARCore, en el instante de la imagen
        val mainPos: FloatArray,   // posición de la principal en ese instante (m)
        val k: FloatArray, val offset: FloatArray,
        val relief: Boolean,       // false: solo vale para unir las cámaras
        val near: Float,           // 1/z de lo más cercano
        val gain: FloatArray, val gamma: FloatArray,  // color de la ultra (ToneFit)
        val timestampNs: Long,
    )

    private class Job(val ultra: ArCamera.Ultra)
    private class Done(val job: Job, val relief: Boolean, val near: Float, val gain: FloatArray, val gamma: FloatArray)

    @Volatile var status = "cargando"
        private set
    @Volatile private var running = true
    @Volatile private var job: Job? = null         // imágenes leídas, pendientes de analizar
    @Volatile private var result: Done? = null     // salida en [half], pendiente de subir
    @Volatile private var ready = false
    @Volatile private var shaped = false           // el modelo funciona
    private var lastOfferNs = 0L
    private val pixels = ByteBuffer.allocateDirect(4 * N * N).order(ByteOrder.nativeOrder())
    private val pair = ByteBuffer.allocateDirect(8 * PW * PH).order(ByteOrder.nativeOrder())
    private val half: ShortBuffer = ByteBuffer.allocateDirect(2 * N * N).order(ByteOrder.nativeOrder()).asShortBuffer()
    private val focal = PW / 2f / spec.mainHalfTan  // la pareja abarca justo el campo de la principal
    private val worker = Thread(::work, "crvr-depth").apply { start() }

    // --- Hilo GL de ARCore ---
    private val textures = IntArray(3)
    private val target = IntArray(1)   // pareja
    private val fbo = IntArray(1)
    private var align: DepthAlign? = null
    private var raw0: Depth? = null    // última salida, para la imagen de la que salió
    private var current: Depth? = null // la misma, puesta al día
    private var lastUltraNs = 0L
    private var warpMain = 0
    private var warpUltra = 0
    private var next = 0
    private val quad = ByteBuffer.allocateDirect(32).order(ByteOrder.nativeOrder()).asFloatBuffer()
        .put(floatArrayOf(-1f, -1f, 1f, -1f, -1f, 1f, 1f, 1f)).apply { position(0) }

    /**
     * Profundidad para la imagen [u] de la ultra, si la hay. Si [together], [main] es de casi el mismo instante y, cuando
     * toca, se manda a analizar la pareja.
     */
    fun next(u: ArCamera.Ultra, main: ArCamera.Snapshot, together: Boolean): Depth? {
        val go = together && wants()
        val follow = shaped
        val a = align ?: createGl().let { DepthAlign() }.also { align = it }
        val fresh = u.timestampNs != lastUltraNs
        lastUltraNs = u.timestampNs
        if (follow && fresh) a.load(u.textureName)
        val news = poll()
        if (news != null) { raw0 = news; if (news.relief) a.arrived() }
        if (go) offer(u, main, if (follow) a else null)
        val d = raw0 ?: return null
        if (news == null && !fresh) return current
        val t = if (d.relief) a.run(d, u) else 0
        current = if (t == 0) d else Depth(t, u.qCamera, u.mainPos, u.k, u.offset, true, d.near * 1.1f, d.gain, d.gamma, d.timestampNs)
        return current
    }

    /** ¿Toca analizar otra pareja? */
    private fun wants(): Boolean = ready && job == null && result == null &&
        System.nanoTime() - lastOfferNs >= 1_000_000_000L / (if (shaped) MAX_FPS else MAX_FPS_FLAT)

    private fun offer(u: ArCamera.Ultra, main: ArCamera.Snapshot, model: DepthAlign?) {
        lastOfferNs = System.nanoTime()
        for (cap in intArrayOf(GLES20.GL_BLEND, GLES20.GL_DEPTH_TEST, GLES20.GL_SCISSOR_TEST, GLES20.GL_CULL_FACE)) GLES20.glDisable(cap)
        GLES20.glActiveTexture(GLES20.GL_TEXTURE0)
        model?.send(pixels)
        GLES20.glBindFramebuffer(GLES20.GL_FRAMEBUFFER, fbo[0])
        GLES20.glViewport(0, 0, PW, PH)
        GLES20.glUseProgram(warpMain)
        GLES20.glBindTexture(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, main.textureName)
        warp(warpMain, main.optics, ArMath.mul(ArMath.conj(main.qCamera), u.qCamera))
        GLES20.glViewport(0, PH, PW, PH)
        GLES20.glUseProgram(warpUltra)
        GLES20.glBindTexture(GLES20.GL_TEXTURE_2D, u.textureName)
        warp(warpUltra, spec.ultra, floatArrayOf(0f, 0f, 0f, 1f))
        pair.position(0)
        GLES20.glReadPixels(0, 0, PW, 2 * PH, GLES20.GL_RGBA, GLES20.GL_UNSIGNED_BYTE, pair)
        GLES20.glBindFramebuffer(GLES20.GL_FRAMEBUFFER, 0)
        job = Job(u)
        LockSupport.unpark(worker)
    }

    private fun warp(p: Int, o: UltraWide.Optics, turn: FloatArray) {
        GLES20.glUniformMatrix3fv(GLES20.glGetUniformLocation(p, "uTurn"), 1, false, ArMath.matrixOf(turn), 0)
        GLES20.glUniform4f(GLES20.glGetUniformLocation(p, "uK"), o.k[0], o.k[1], o.k[2], o.k[3])
        GLES20.glUniform3f(GLES20.glGetUniformLocation(p, "uD"), o.d[0], o.d[1], o.d[2])
        GLES20.glUniform2f(GLES20.glGetUniformLocation(p, "uHalf"), PW / 2f / focal, PH / 2f / focal)
        GLES20.glUniform1f(GLES20.glGetUniformLocation(p, "uStep"), 0.25f / focal)
        draw(p)
    }

    private fun draw(p: Int) {
        GLES20.glUniform1i(GLES20.glGetUniformLocation(p, "uTex"), 0)
        val a = GLES20.glGetAttribLocation(p, "aPos")
        GLES20.glBindBuffer(GLES20.GL_ARRAY_BUFFER, 0)
        GLES20.glEnableVertexAttribArray(a)
        GLES20.glVertexAttribPointer(a, 2, GLES20.GL_FLOAT, false, 8, quad)
        GLES20.glDrawArrays(GLES20.GL_TRIANGLE_STRIP, 0, 4)
        GLES20.glDisableVertexAttribArray(a)
    }

    /** Profundidad nueva si la hay, ya en una textura. */
    private fun poll(): Depth? {
        val r = result ?: return null
        val t = textures[next]
        next = (next + 1) % textures.size
        half.position(0)
        GLES20.glBindTexture(GLES20.GL_TEXTURE_2D, t)
        GLES20.glPixelStorei(GLES20.GL_UNPACK_ALIGNMENT, 2)
        GLES20.glTexSubImage2D(GLES20.GL_TEXTURE_2D, 0, 0, 0, N, N, GLES20.GL_LUMINANCE, HALF_FLOAT_OES, half)
        GLES20.glPixelStorei(GLES20.GL_UNPACK_ALIGNMENT, 4)
        result = null
        val u = r.job.ultra
        return Depth(t, u.qCamera, u.mainPos, u.k, u.offset, r.relief, r.near, r.gain, r.gamma, u.timestampNs)
    }

    private fun createGl() {
        GLES20.glGenTextures(3, textures, 0)
        for (t in textures) {
            texture(t)
            GLES20.glTexImage2D(GLES20.GL_TEXTURE_2D, 0, GLES20.GL_LUMINANCE, N, N, 0, GLES20.GL_LUMINANCE, HALF_FLOAT_OES, null)
        }
        GLES20.glGenTextures(1, target, 0)
        GLES20.glGenFramebuffers(1, fbo, 0)
        texture(target[0])
        GLES20.glTexImage2D(GLES20.GL_TEXTURE_2D, 0, GLES20.GL_RGBA, PW, 2 * PH, 0, GLES20.GL_RGBA, GLES20.GL_UNSIGNED_BYTE, null)
        GLES20.glBindFramebuffer(GLES20.GL_FRAMEBUFFER, fbo[0])
        GLES20.glFramebufferTexture2D(GLES20.GL_FRAMEBUFFER, GLES20.GL_COLOR_ATTACHMENT0, GLES20.GL_TEXTURE_2D, target[0], 0)
        warpMain = VrRenderer.buildProgram(VS_WARP, "#extension GL_OES_EGL_image_external : require\n" + FS_WARP.replace("SAMPLER", "samplerExternalOES"))
        warpUltra = VrRenderer.buildProgram(VS_WARP, FS_WARP.replace("SAMPLER", "sampler2D"))
        val e = GLES20.glGetError()
        if (e != 0) Log.w(TAG, "GL 0x${e.toString(16)}")
    }

    private fun texture(t: Int) {
        GLES20.glBindTexture(GLES20.GL_TEXTURE_2D, t)
        GLES20.glTexParameteri(GLES20.GL_TEXTURE_2D, GLES20.GL_TEXTURE_MIN_FILTER, GLES20.GL_LINEAR)
        GLES20.glTexParameteri(GLES20.GL_TEXTURE_2D, GLES20.GL_TEXTURE_MAG_FILTER, GLES20.GL_LINEAR)
        GLES20.glTexParameteri(GLES20.GL_TEXTURE_2D, GLES20.GL_TEXTURE_WRAP_S, GLES20.GL_CLAMP_TO_EDGE)
        GLES20.glTexParameteri(GLES20.GL_TEXTURE_2D, GLES20.GL_TEXTURE_WRAP_T, GLES20.GL_CLAMP_TO_EDGE)
    }

    /** Detiene el hilo del modelo y borra lo creado en GL (hilo GL de ARCore, con su contexto activo). */
    fun release() {
        running = false
        LockSupport.unpark(worker)
        align?.let {
            it.release()
            GLES20.glDeleteTextures(3, textures, 0)
            GLES20.glDeleteTextures(1, target, 0)
            GLES20.glDeleteFramebuffers(1, fbo, 0)
            GLES20.glDeleteProgram(warpMain)
            GLES20.glDeleteProgram(warpUltra)
        }
        align = null
    }

    // --- Hilo crvr-depth ---

    private fun work() {
        Process.setThreadPriority(Process.THREAD_PRIORITY_DEFAULT)
        if (relief) try {
            DepthNet(context, DepthNet.install(context)).use { net ->
                shaped = true
                ready = true
                loop(net)
            }
            return
        } catch (e: Throwable) { // también UnsatisfiedLinkError: teléfono sin este NPU
            shaped = false
            Log.w(TAG, "sin relieve, solo la unión de las cámaras: ${e.message}")
        }
        ready = true
        try { loop(null) } catch (e: Throwable) { ready = false; status = "error"; Log.w(TAG, "$e") }
    }

    private val match = StereoMatch(PW, PH, focal, spec.offset[0])
    private val colors = ByteArray(8 * PW * PH)
    private val raw = ShortArray(N * N)
    private val grid = DepthGrid()
    private val tone = ToneFit()
    private var fit: DepthFit.Result? = null
    private var fitNs = 0L
    private var lastQ: FloatArray? = null
    private var lastNs = 0L
    // Puntos aceptados
    private val px = FloatArray(StereoMatch.MAX)
    private val py = FloatArray(StereoMatch.MAX)
    private val pw = FloatArray(StereoMatch.MAX)   // 1/z medida
    private val pd = FloatArray(StereoMatch.MAX)   // salida del modelo
    private val pdy = FloatArray(StereoMatch.MAX)
    private val line = FloatArray(StereoMatch.MAX) // 1/z de la recta
    private val rest = FloatArray(StereoMatch.MAX)
    private val samples = FloatArray(6 * StereoMatch.MAX)

    private fun loop(net: DepthNet?) {
        val rgba = ByteArray(4 * N * N)
        val planes = ShortArray(3 * N * N)
        val out = ShortArray(N * N)
        val encode = ShortArray(4096) { Half.toHalf(it * MAX_W / 4095) }
        val q = DepthNet.quantize
        val pool = Executors.newSingleThreadExecutor { Thread(it, "crvr-stereo") }
        var count = 0
        var points = 0
        var totalMs = 0f
        var netMs = 0f
        var stereoMs = 0f
        var before = 0f
        var after = 0f
        var logNs = System.nanoTime()
        try {
            while (running) {
                val j = job
                if (j == null || result != null) { LockSupport.parkNanos(5_000_000); continue }
                val t0 = System.nanoTime()
                val seam = pool.submit {
                    val t = System.nanoTime()
                    pair.position(0)
                    pair.get(colors)
                    match.run(colors)
                    stereoMs += (System.nanoTime() - t) / 1e6f
                }
                if (net != null) {
                    pixels.position(0)
                    pixels.get(rgba)
                    for (i in 0 until N * N) {
                        planes[i] = q[rgba[4 * i].toInt() and 255]
                        planes[N * N + i] = q[rgba[4 * i + 1].toInt() and 255]
                        planes[2 * N * N + i] = q[rgba[4 * i + 2].toInt() and 255]
                    }
                    net.input.position(0)
                    net.input.put(planes).position(0)
                    val t1 = System.nanoTime()
                    net.run()
                    netMs += (System.nanoTime() - t1) / 1e6f
                    net.output.position(0)
                    net.output.get(raw).position(0)
                }
                seam.get()
                val n = solve(j.ultra, net != null)
                val f = fit
                if (f != null) {
                    val near = grid.bake(raw, N, DepthNet.OUT_SCALE, f.a, f.b, j.ultra.k, MIN_W, MAX_W, encode, out)
                    half.position(0)
                    half.put(out)
                    result = Done(j, net != null, near, tone.gain.copyOf(), tone.gamma.copyOf())
                    if (n > 0) {
                        points += n
                        before += middle(rest, n)
                        for (i in 0 until n) rest[i] -= grid.at(px[i], py[i], line[i])
                        after += middle(rest, n)
                    }
                }
                job = null
                count++
                val now = System.nanoTime()
                totalMs += (now - t0) / 1e6f
                if (now - logNs >= 1_000_000_000L) {
                    val secs = (now - logNs) / 1e9f
                    // De 1/m a píxeles de la ultra: lo que se vería de salto en la unión.
                    val toPx = spec.offset[0] * spec.ultra.k[0] * spec.size.width / count
                    status = if (f == null) "sin puntos" else "%.0f fps, %d puntos, ±%.1f px".format(count / secs, points / count, after * toPx)
                    Log.i(TAG, ("%.1f fps · modelo %.1f ms, estéreo %.1f ms, total %.1f ms · %d puntos · error %.2f px con la recta, %.2f px con la corrección · " +
                        "a %.3f b %.3f · giro %.2f° %.2f° %.2f° · color %.2f^%.2f").format(count / secs, netMs / count, stereoMs / count, totalMs / count,
                        points / count, before * toPx, after * toPx, f?.a ?: 0f, f?.b ?: 0f, deg(0), deg(1), deg(2), tone.gain[1], tone.gamma[1]))
                    count = 0; points = 0; totalMs = 0f; netMs = 0f; stereoMs = 0f; before = 0f; after = 0f; logNs = now
                }
            }
        } finally { pool.shutdown() }
    }

    private fun deg(i: Int) = Math.toDegrees(spec.turn[i].toDouble())

    private fun middle(v: FloatArray, n: Int): Float { val s = FloatArray(n) { abs(v[it]) }; s.sort(); return s[n / 2] }

    /** De los puntos emparejados a la recta, la corrección local, el color y la calibración. Devuelve los puntos usados. */
    private fun solve(u: ArCamera.Ultra, shaped: Boolean): Int {
        val m = match
        var n = 0
        fun accept(i: Int, c: Int) {
            px[n] = m.x[i]; py[n] = m.y[i]
            pw[n] = m.inverse(m.dx[c]); pdy[n] = m.dy[c]
            pd[n] = if (shaped) model(m.x[i], m.y[i], u.k) else 0f
            if (m.color(colors, i, m.dx[c], m.dy[c], samples, 6 * n)) n++
        }
        for (i in 0 until m.n) if (m.sure[i] && plausible(m.first[i])) accept(i, m.first[i])
        val sure = n
        // Cuánto se ha movido la cámara desde la pareja anterior: decide si lo ya calculado sigue valiendo.
        val now = System.nanoTime()
        val moved = lastQ?.let { ArMath.angleBetween(it, u.qCamera) } ?: 9f
        val speed = moved / ((u.timestampNs - lastNs) / 1e9f).coerceAtLeast(0.01f)
        lastQ = u.qCamera
        lastNs = u.timestampNs
        if (speed < 0.1f) {
            val turn = spec.turn.copyOf()
            if (CameraRig.refine(turn, px, pdy, sure, focal, 0.05f) && abs(turn[0]) < 0.03f && abs(turn[2]) < 0.015f) spec.turn = turn
        }
        // Los dudosos (dibujos repetidos), con el candidato que cuadra con los demás.
        val guess = line(sure, shaped)
        if (guess != null) for (i in 0 until m.n) {
            if (m.sure[i]) continue
            val w = guess.a * (if (shaped) model(m.x[i], m.y[i], u.k) else 0f) + guess.b
            val expected = w + (if (fit != null) grid.at(m.x[i], m.y[i], w) else 0f)
            var best = -1
            var gap = 0.05f + 0.12f * maxOf(w, 0f)
            for (c in m.first[i] until m.first[i + 1]) {
                val e = abs(m.inverse(m.dx[c]) - expected)
                if (e < gap && plausible(c)) { gap = e; best = c }
            }
            if (best >= 0) accept(i, best)
        }
        val f = line(n, shaped)
        // Con la cámara quieta, despacio: la escala del modelo tiembla de una imagen a otra.
        if (f != null) { fit = DepthFit.smooth(fit, f, 0.12f + 0.3f * minOf(moved / 0.02f, 1f)); fitNs = now }
        else if (now - fitNs > KEEP_FIT_NS) fit = null
        val use = fit ?: return 0
        for (i in 0 until n) {
            line[i] = use.a * pd[i] + use.b
            rest[i] = pw[i] - line[i]
        }
        grid.update(px, py, line, rest, n, 0.7f * exp(-moved / 0.01f))
        tone.update(samples, n, 0.2f)
        return n
    }

    private fun line(n: Int, shaped: Boolean): DepthFit.Result? {
        if (shaped) return DepthFit.fit(pd, pw, n, fit)
        if (n < DepthFit.MIN_POINTS) return null
        val s = pw.copyOf(n).also { it.sort() }
        return DepthFit.Result(0f, s[n / 2], n, n, 0f)
    }

    private fun plausible(c: Int) = abs(match.dy[c]) < 1.2f && match.inverse(match.dx[c]) > -0.2f

    /** Salida del modelo en la tangente ([x], [y]) de la ultra. */
    private fun model(x: Float, y: Float, k: FloatArray): Float {
        val i = ((k[2] + k[0] * x) * N).toInt().coerceIn(0, N - 1)
        val j = ((k[3] - k[1] * y) * N).toInt().coerceIn(0, N - 1)
        return (raw[j * N + i].toInt() and 0xFFFF) * DepthNet.OUT_SCALE
    }

    companion object {
        const val TAG = DepthNet.TAG
        const val N = DepthNet.SIZE          // lado de la textura
        private const val PW = 592           // pareja principal/ultra, a ~400 px por unidad de tangente
        private const val PH = 336
        private const val MAX_FPS = 15
        private const val MAX_FPS_FLAT = 8
        private const val MIN_W = 0.05f      // 20 m
        private const val MAX_W = 4.99f      // 20 cm (NEAR_W del visor)
        private const val KEEP_FIT_NS = 5_000_000_000L
        private const val HALF_FLOAT_OES = 0x8D61
        // Las dos imágenes en el plano de la ultra (fila 0 = arriba), con la media de 16 muestras por píxel.
        private const val VS_WARP = "attribute vec2 aPos; uniform vec2 uHalf; varying vec2 vT; void main() { vT = vec2(aPos.x, -aPos.y) * uHalf; gl_Position = vec4(aPos, 0.0, 1.0); }"
        private const val FS_WARP = """precision highp float;
uniform SAMPLER uTex; uniform mat3 uTurn; uniform vec4 uK; uniform vec3 uD; uniform float uStep; varying vec2 vT;
void main() {
    vec3 p = uTurn * vec3(vT, -1.0);
    vec2 q = p.xy / -p.z;
    float r = min(dot(q, q), ${CameraRig.LIMIT});
    q *= 1.0 + r * (uD.x + r * (uD.y + r * uD.z));
    vec2 uv = vec2(uK.z + uK.x * q.x, uK.w - uK.y * q.y);
    vec2 e = min(uv, 1.0 - uv);
    if (min(e.x, e.y) < 0.0) { gl_FragColor = vec4(0.0); return; }
    vec3 c = vec3(0.0);
    for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) c += texture2D(uTex, uv + uStep * uK.xy * (vec2(float(i), float(j)) - 1.5)).rgb;
    gl_FragColor = vec4(c / 16.0, 1.0);
}"""
    }
}
