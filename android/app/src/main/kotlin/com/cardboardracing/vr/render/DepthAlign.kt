package com.cardboardracing.vr.render

import android.opengl.GLES20
import android.util.Log
import com.cardboardracing.vr.cardboard.ArMath
import java.nio.ByteBuffer
import java.nio.ByteOrder

/**
 * Pone al día la profundidad con cada imagen de la cámara. El modelo da unas 12 por segundo y con 50–130 ms de retraso: sin
 * esto, al mover una mano su relieve se queda donde estaba y el contorno sale borroso y doble.
 *
 *  1. Busca dónde estaba cada zona de la imagen de ahora en la imagen de la que salió la profundidad, de grueso a fino
 *     (65, 130 y 259 píxeles de lado), descontando el giro de la cámara. Donde no hay dibujo que seguir, gana no moverse.
 *  2. Trae de allí la distancia.
 *  3. Ajusta los contornos a los de la imagen: junto a un salto, cada píxel toma la distancia de los vecinos de su color.
 *
 * Todo en la GPU, en el hilo GL de ARCore.
 */
class DepthAlign {
    private class Frame { val textures = IntArray(LEVELS.size); val targets = IntArray(LEVELS.size) }

    /** El teléfono puede dibujar en texturas de media precisión. Si no, se usa la profundidad tal cual. */
    var ok = false
        private set
    private val frames = Array(3) { Frame() }
    private var now = -1       // imagen actual
    private var pending = -1   // la que está analizando el modelo
    private var then = -1      // aquella de la que salió la última profundidad
    private val flow = Frame() // desplazamientos (el nivel 0 no se usa)
    private val depth = IntArray(4)  // sin afinar + 3 salidas por turnos: la que lee el visor no se sobrescribe
    private val depthTargets = IntArray(4)
    private var next = 0
    private val shrink: Int
    private val halve: Int
    private val search: Int
    private val refine: Int
    private val carry: Int
    private val snap: Int
    private val quad = ByteBuffer.allocateDirect(32).order(ByteOrder.nativeOrder()).asFloatBuffer()
        .put(floatArrayOf(-1f, -1f, 1f, -1f, -1f, 1f, 1f, 1f)).apply { position(0) }

    init {
        for (f in frames) create(f.textures, f.targets, LEVELS, GLES20.GL_UNSIGNED_BYTE, GLES20.GL_LINEAR)
        create(flow.textures, flow.targets, LEVELS, GLES20.GL_UNSIGNED_BYTE, GLES20.GL_NEAREST)
        ok = create(depth, depthTargets, IntArray(4) { N }, HALF_FLOAT_OES, GLES20.GL_LINEAR)
        if (!ok) Log.w(DepthNet.TAG, "sin texturas de media precisión: la profundidad no sigue a lo que se mueve")
        shrink = VrRenderer.buildProgram(VS, FS_SHRINK)
        halve = VrRenderer.buildProgram(VS, "precision highp float; uniform sampler2D uNow; varying vec2 vUv; void main() { gl_FragColor = texture2D(uNow, vUv); }")
        search = VrRenderer.buildProgram(VS, FS_MATCH + FS_SEARCH)
        refine = VrRenderer.buildProgram(VS, FS_MATCH + FS_REFINE)
        carry = VrRenderer.buildProgram(VS, FS_MATCH + FS_CARRY)
        snap = VrRenderer.buildProgram(VS, FS_SNAP)
    }

    private fun create(textures: IntArray, targets: IntArray, sizes: IntArray, type: Int, filter: Int): Boolean {
        GLES20.glGenTextures(textures.size, textures, 0)
        GLES20.glGenFramebuffers(targets.size, targets, 0)
        var fine = true
        for (i in textures.indices) {
            GLES20.glBindTexture(GLES20.GL_TEXTURE_2D, textures[i])
            GLES20.glTexImage2D(GLES20.GL_TEXTURE_2D, 0, GLES20.GL_RGBA, sizes[i], sizes[i], 0, GLES20.GL_RGBA, type, null)
            GLES20.glTexParameteri(GLES20.GL_TEXTURE_2D, GLES20.GL_TEXTURE_MIN_FILTER, filter)
            GLES20.glTexParameteri(GLES20.GL_TEXTURE_2D, GLES20.GL_TEXTURE_MAG_FILTER, filter)
            GLES20.glTexParameteri(GLES20.GL_TEXTURE_2D, GLES20.GL_TEXTURE_WRAP_S, GLES20.GL_CLAMP_TO_EDGE)
            GLES20.glTexParameteri(GLES20.GL_TEXTURE_2D, GLES20.GL_TEXTURE_WRAP_T, GLES20.GL_CLAMP_TO_EDGE)
            GLES20.glBindFramebuffer(GLES20.GL_FRAMEBUFFER, targets[i])
            GLES20.glFramebufferTexture2D(GLES20.GL_FRAMEBUFFER, GLES20.GL_COLOR_ATTACHMENT0, GLES20.GL_TEXTURE_2D, textures[i], 0)
            if (GLES20.glCheckFramebufferStatus(GLES20.GL_FRAMEBUFFER) != GLES20.GL_FRAMEBUFFER_COMPLETE) fine = false
        }
        GLES20.glBindFramebuffer(GLES20.GL_FRAMEBUFFER, 0)
        return fine
    }

    /** Imagen nueva de la ultra: se guarda reducida a varios tamaños. */
    fun load(ultra: Int) {
        now = (0..2).first { it != pending && it != then }
        val f = frames[now]
        for (cap in intArrayOf(GLES20.GL_BLEND, GLES20.GL_DEPTH_TEST, GLES20.GL_SCISSOR_TEST, GLES20.GL_CULL_FACE)) GLES20.glDisable(cap)
        pass(shrink, f.targets[0], N, ultra)
        for (i in 1 until LEVELS.size) pass(halve, f.targets[i], LEVELS[i], f.textures[i - 1])
    }

    /** La imagen actual se manda al modelo: la copia en [out] (RGBA, N×N) y la guarda hasta tener su profundidad. */
    fun send(out: ByteBuffer) {
        pending = now
        GLES20.glBindFramebuffer(GLES20.GL_FRAMEBUFFER, frames[now].targets[0])
        out.position(0)
        GLES20.glReadPixels(0, 0, N, N, GLES20.GL_RGBA, GLES20.GL_UNSIGNED_BYTE, out)
        GLES20.glBindFramebuffer(GLES20.GL_FRAMEBUFFER, 0)
    }

    /** Ha llegado la profundidad de la última imagen mandada. */
    fun arrived() { then = pending; pending = -1 }

    /**
     * Profundidad [d] (de la imagen anterior) puesta al día para la imagen [u]. Devuelve la textura, o 0 si no se puede.
     */
    fun run(d: DepthFeed.Depth, u: ArCamera.Ultra): Int {
        if (!ok || now < 0 || then < 0) return 0
        val a = frames[now]
        val b = frames[then]
        val turn = ArMath.matrixOf(ArMath.mul(ArMath.conj(d.qCamera), u.qCamera))  // ahora → entonces
        fun match(p: Int, level: Int, target: Int, prior: Int, priorSize: Int) = pass(p, target, LEVELS[level], a.textures[level]) {
            sampler(p, "uThen", 1, b.textures[level])
            sampler(p, "uFlow", 2, prior)
            GLES20.glUniformMatrix3fv(GLES20.glGetUniformLocation(p, "uTurn"), 1, false, turn, 0)
            GLES20.glUniform4f(GLES20.glGetUniformLocation(p, "uK"), u.k[0], u.k[1], u.k[2], u.k[3])
            GLES20.glUniform1f(GLES20.glGetUniformLocation(p, "uPixel"), 1f / LEVELS[level])
            GLES20.glUniform1f(GLES20.glGetUniformLocation(p, "uPrior"), 1f / priorSize)
            if (p == carry) {
                sampler(p, "uDepth", 3, d.textureName)
                // De un punto en los ejes de entonces a su z en los de ahora: solo hace falta la tercera fila.
                val back = ArMath.conj(ArMath.mul(ArMath.conj(d.qCamera), u.qCamera))
                val m = ArMath.matrixOf(back)
                val s = ArMath.rotate(ArMath.conj(u.qCamera), FloatArray(3) { d.mainPos[it] - u.mainPos[it] })
                GLES20.glUniform4f(GLES20.glGetUniformLocation(p, "uToNow"), m[2], m[5], m[8], s[2])
            }
        }
        match(search, 3, flow.targets[3], 0, 1)
        match(refine, 2, flow.targets[2], flow.textures[3], LEVELS[3])
        match(refine, 1, flow.targets[1], flow.textures[2], LEVELS[2])
        match(carry, 0, depthTargets[0], flow.textures[1], LEVELS[1])
        next = next % 3 + 1
        pass(snap, depthTargets[next], N, a.textures[0]) { sampler(snap, "uDepth", 1, depth[0]) }
        return depth[next]
    }

    private fun sampler(p: Int, name: String, unit: Int, texture: Int) {
        GLES20.glActiveTexture(GLES20.GL_TEXTURE0 + unit)
        GLES20.glBindTexture(GLES20.GL_TEXTURE_2D, texture)
        GLES20.glUniform1i(GLES20.glGetUniformLocation(p, name), unit)
        GLES20.glActiveTexture(GLES20.GL_TEXTURE0)
    }

    private inline fun pass(p: Int, target: Int, size: Int, image: Int, more: () -> Unit = {}) {
        GLES20.glBindFramebuffer(GLES20.GL_FRAMEBUFFER, target)
        GLES20.glViewport(0, 0, size, size)
        GLES20.glUseProgram(p)
        sampler(p, "uNow", 0, image)
        more()
        val at = GLES20.glGetAttribLocation(p, "aPos")
        GLES20.glBindBuffer(GLES20.GL_ARRAY_BUFFER, 0)
        GLES20.glEnableVertexAttribArray(at)
        GLES20.glVertexAttribPointer(at, 2, GLES20.GL_FLOAT, false, 8, quad)
        GLES20.glDrawArrays(GLES20.GL_TRIANGLE_STRIP, 0, 4)
        GLES20.glDisableVertexAttribArray(at)
        GLES20.glBindFramebuffer(GLES20.GL_FRAMEBUFFER, 0)
    }

    fun release() {
        for (f in frames.toList() + flow) {
            GLES20.glDeleteTextures(f.textures.size, f.textures, 0)
            GLES20.glDeleteFramebuffers(f.targets.size, f.targets, 0)
        }
        GLES20.glDeleteTextures(depth.size, depth, 0)
        GLES20.glDeleteFramebuffers(depthTargets.size, depthTargets, 0)
        for (p in intArrayOf(shrink, halve, search, refine, carry, snap)) GLES20.glDeleteProgram(p)
    }

    private companion object {
        const val N = DepthNet.SIZE
        val LEVELS = intArrayOf(N, 259, 130, 65)
        const val HALF_FLOAT_OES = 0x8D61
        const val VS = "attribute vec2 aPos; varying vec2 vUv; void main() { vUv = aPos * 0.5 + 0.5; gl_Position = vec4(aPos, 0.0, 1.0); }"

        // Media de 4 muestras: la imagen de 1920 de ancho se reduce a 518.
        const val FS_SHRINK = "precision highp float; uniform sampler2D uNow; varying vec2 vUv; const float h = 0.25 / 518.0; void main() { " +
            "gl_FragColor = 0.25 * (texture2D(uNow, vUv + vec2(-h, -h)) + texture2D(uNow, vUv + vec2(h, -h)) + " +
            "texture2D(uNow, vUv + vec2(-h, h)) + texture2D(uNow, vUv + vec2(h, h))); }"

        // Desplazamientos en píxeles de 518, de −64 a 64, con 16 bits por eje.
        const val FS_MATCH = """precision highp float;
uniform sampler2D uNow; uniform sampler2D uThen; uniform sampler2D uFlow;
uniform mat3 uTurn; uniform vec4 uK; uniform float uPixel; uniform float uPrior;
varying vec2 vUv;
vec4 pack(vec2 f) {
    vec2 v = clamp((f + 64.0) / 128.0, 0.0, 0.9999) * 255.0;
    return vec4(floor(v.x) / 255.0, fract(v.x), floor(v.y) / 255.0, fract(v.y));
}
vec2 flowAt(vec2 uv) { vec4 c = texture2D(uFlow, uv); return (floor(c.xz * 255.0 + 0.5) + c.yw) / 255.0 * 128.0 - 64.0; }
/** Dónde estaría este punto en la imagen de entonces si solo hubiera girado la cámara. */
vec2 before() {
    vec3 p = uTurn * vec3((vUv.x - uK.z) / uK.x, (uK.w - vUv.y) / uK.y, -1.0);
    return vec2(uK.z + uK.x * p.x / -p.z, uK.w + uK.y * p.y / p.z);
}
float cost(vec2 at, vec2 f) {
    vec2 q = at + f / 518.0;
    float s = 0.0;
    for (int i = -1; i <= 1; i++) for (int j = -1; j <= 1; j++) {
        vec2 o = vec2(float(i), float(j)) * uPixel;
        vec3 e = min(abs(texture2D(uNow, vUv + o).rgb - texture2D(uThen, q + o).rgb), 0.3);
        s += e.r + e.g + e.b;
    }
    return s / 27.0 + 0.00015 * length(f);
}
"""
        const val FS_SEARCH = """void main() {
    vec2 at = before();
    vec2 best = vec2(0.0);
    float low = cost(at, best);
    for (int i = -5; i <= 5; i++) for (int j = -5; j <= 5; j++) {
        vec2 f = vec2(float(i), float(j)) * 8.0;
        float c = cost(at, f);
        if (c < low) { low = c; best = f; }
    }
    gl_FragColor = pack(best);
}
"""
        const val FS_REFINE = """void main() {
    vec2 at = before();
    vec2 best = vec2(0.0);
    float low = cost(at, best);
    for (int i = -1; i <= 1; i++) for (int j = -1; j <= 1; j++) {   // lo que siguen las zonas vecinas
        vec2 f = flowAt(vUv + vec2(float(i), float(j)) * uPrior);
        float c = cost(at, f);
        if (c < low) { low = c; best = f; }
    }
    vec2 from = best;
    for (int i = -1; i <= 1; i++) for (int j = -1; j <= 1; j++) {   // y un píxel de este nivel a cada lado
        vec2 f = from + vec2(float(i), float(j)) * 518.0 * uPixel;
        float c = cost(at, f);
        if (c < low) { low = c; best = f; }
    }
    gl_FragColor = pack(best);
}
"""
        const val FS_CARRY = """uniform sampler2D uDepth; uniform vec4 uToNow;
void main() {
    vec2 at = before();
    vec2 best = vec2(0.0);
    float low = cost(at, best);
    for (int i = -1; i <= 1; i++) for (int j = -1; j <= 1; j++) {
        vec2 f = flowAt(vUv + vec2(float(i), float(j)) * uPrior);
        float c = cost(at, f);
        if (c < low) { low = c; best = f; }
    }
    vec2 q = at + best / 518.0;
    float w = texture2D(uDepth, q).r;
    // La cámara también ha avanzado: 1/z visto desde donde está ahora.
    float z = dot(uToNow, vec4((q.x - uK.z) / uK.x, (uK.w - q.y) / uK.y, -1.0, w));
    gl_FragColor = vec4(w / max(-z, 0.2), 0.0, 0.0, 1.0);
}
"""
        const val FS_SNAP = """precision highp float;
uniform sampler2D uNow; uniform sampler2D uDepth; varying vec2 vUv;
const float P = 1.0 / 518.0;
void main() {
    float w = texture2D(uDepth, vUv).r;
    float lo = w;
    float hi = w;
    for (int i = -2; i <= 2; i++) for (int j = -2; j <= 2; j++) {
        float v = texture2D(uDepth, vUv + vec2(float(i), float(j)) * P).r;
        lo = min(lo, v);
        hi = max(hi, v);
    }
    if (hi - lo > 0.08 + 0.1 * hi) {
        // Contorno: o es de lo cercano o de lo lejano, nunca un valor intermedio. Deciden los vecinos de su mismo color.
        vec3 c = texture2D(uNow, vUv).rgb;
        vec2 near = vec2(0.0);
        vec2 far = vec2(0.0);
        for (int i = -3; i <= 3; i++) for (int j = -3; j <= 3; j++) {
            vec2 o = vec2(float(i), float(j));
            vec2 uv = vUv + o * P;
            float v = texture2D(uDepth, uv).r;
            vec3 e = texture2D(uNow, uv).rgb - c;
            float k = exp(-dot(e, e) / 0.005 - dot(o, o) / 12.0) + 1e-5;
            float s = (v - lo) / (hi - lo);
            if (s > 0.7) near += vec2(v, 1.0) * k;
            else if (s < 0.3) far += vec2(v, 1.0) * k;
        }
        if (near.y > far.y) w = near.x / near.y;
        else if (far.y > 0.0) w = far.x / far.y;
    }
    gl_FragColor = vec4(w, 0.0, 0.0, 1.0);
}
"""
    }
}
