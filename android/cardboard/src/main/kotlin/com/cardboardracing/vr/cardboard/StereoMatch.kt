package com.cardboardracing.vr.cardboard

import kotlin.math.abs
import kotlin.math.sqrt

/**
 * Empareja la principal y la ultra: están a 1,6 cm, así que cada detalle que ven las dos sale desplazado en horizontal
 * según su distancia. Es la única medida fiable en metros con el teléfono quieto (los puntos de ARCore necesitan moverse)
 * y, como sale de las dos imágenes que hay que unir, da justo el desplazamiento que las hace casar.
 *
 * Las dos llegan ya colocadas en el plano de la ultra con [focal] píxeles por unidad de tangente ([w]×[h], centradas en su
 * eje), la principal como si todo estuviera en el infinito. En vertical no debe haber desplazamiento: lo que quede es error
 * de calibración ([CameraRig.refine]).
 */
class StereoMatch(val w: Int, val h: Int, val focal: Float, private val baseline: Float) {
    /** Puntos encontrados. */
    var n = 0
        private set
    val x = FloatArray(MAX)       // tangentes en la ultra: x derecha, y arriba
    val y = FloatArray(MAX)
    val first = IntArray(MAX + 1) // candidatos del punto i: first[i] hasta first[i + 1]
    val sure = BooleanArray(MAX)  // false: el dibujo se repite y podría ser otro candidato
    val dx = FloatArray(3 * MAX)  // desplazamiento de la principal (px; dy hacia abajo)
    val dy = FloatArray(3 * MAX)

    private val main = IntArray(w * h)
    private val ultra = IntArray(w * h)
    private val sum = IntArray((w + 1) * (h + 1))
    private val from = -Math.round(baseline * NEAR_W * focal) - 1
    private val scores = FloatArray(3 - from + 1)

    /** 1/distancia (1/m) que corresponde a un desplazamiento. */
    fun inverse(dx: Float) = -dx / (focal * baseline)

    /** [rgba] tiene la imagen de la principal y debajo la de la ultra; alfa 0 = fuera de la imagen. */
    fun run(rgba: ByteArray) {
        val size = w * h
        for (i in 0 until size) { main[i] = luma(rgba, 4 * i); ultra[i] = luma(rgba, 4 * (i + size)) }
        // Suma acumulada del contraste horizontal, para elegir el punto con más detalle de cada celda.
        for (v in 0 until h) {
            var s = 0
            for (u in 0 until w) {
                val a = if (u > 0) ultra[v * w + u - 1] else -1
                val b = if (u < w - 1) ultra[v * w + u + 1] else -1
                if (a >= 0 && b >= 0) s += (b - a) * (b - a)
                sum[(v + 1) * (w + 1) + u + 1] = sum[v * (w + 1) + u + 1] + s // puede desbordar: las restas salen bien
            }
        }
        n = 0
        first[0] = 0
        val m = R + 3
        var cy = m
        while (cy < h - m) {
            var cx = m
            while (cx < w - m && n < MAX) {
                var best = N * MIN_CONTRAST
                var bu = -1
                var bv = 0
                var v = cy
                while (v < minOf(cy + CELL, h - m)) {
                    var u = cx
                    while (u < minOf(cx + CELL, w - m)) {
                        val s = box(u, v)
                        if (s > best) { best = s; bu = u; bv = v }
                        u += 3
                    }
                    v += 3
                }
                if (bu >= 0) point(bu, bv)
                cx += CELL
            }
            cy += CELL
        }
    }

    private fun luma(p: ByteArray, i: Int): Int = if (p[i + 3].toInt() == 0) -1 else
        (77 * (p[i].toInt() and 255) + 150 * (p[i + 1].toInt() and 255) + 29 * (p[i + 2].toInt() and 255)) shr 8

    private fun box(u: Int, v: Int): Int {
        val s = w + 1
        return sum[(v + R + 1) * s + u + R + 1] - sum[(v - R) * s + u + R + 1] - sum[(v + R + 1) * s + u - R] + sum[(v - R) * s + u - R]
    }

    private fun point(u: Int, v: Int) {
        // Rápido (una muestra de cada dos) en todo el recorrido; luego se afinan los picos.
        val c = scores
        for (i in c.indices) c[i] = maxOf(score(u, v, from + i, -1, 2), score(u, v, from + i, 0, 2), score(u, v, from + i, 1, 2))
        var end = first[n]
        val begin = end
        var top = -1
        var second = -1
        for (round in 0 until 3) {
            var k = -1
            for (i in 1 until c.size - 1) {
                if (c[i] < 0.75f || c[i] < c[i - 1] || c[i] <= c[i + 1] || i == top || i == second) continue
                if (k < 0 || c[i] > c[k]) k = i
            }
            if (k < 0 || (top >= 0 && c[k] < c[top] - 0.04f)) break
            if (round == 0) top = k else second = k
            if (refine(u, v, from + k, end)) end++
        }
        if (end == begin) return
        // Junto al borde de la principal no se ven todas las posibilidades: hay que mirar si el dibujo se repite en la ultra.
        val cut = u + from - R < 0 || main[v * w + u + from - R] < 0
        sure[n] = end == begin + 1 && !(cut && repeats(u, v, c[top]))
        x[n] = (u + 0.5f - w / 2f) / focal
        y[n] = -(v + 0.5f - h / 2f) / focal
        first[++n] = end
    }

    private fun repeats(u: Int, v: Int, top: Float): Boolean {
        for (s in from..-4) for (q in -1..1) if (score(u, v, s, q, 2, ultra) > top - 0.04f) return true
        return false
    }

    /** Mejor posición con todas las muestras, a fracciones de píxel. */
    private fun refine(u: Int, v: Int, d: Int, out: Int): Boolean {
        var b = -1f
        var px = 0
        var py = 0
        for (q in -2..2) for (p in d - 1..d + 1) {
            val s = score(u, v, p, q, 1)
            if (s > b) { b = s; px = p; py = q }
        }
        if (b < MIN_SCORE) return false
        val l = score(u, v, px - 1, py, 1)
        val r = score(u, v, px + 1, py, 1)
        val t = score(u, v, px, py - 1, 1)
        val e = score(u, v, px, py + 1, 1)
        if (minOf(minOf(l, r), minOf(t, e)) < 0f) return false
        val jxy = -(score(u, v, px + 1, py + 1, 1) + score(u, v, px - 1, py - 1, 1) - score(u, v, px + 1, py - 1, 1) - score(u, v, px - 1, py + 1, 1)) / 4
        val jx = 2 * b - l - r
        val jy = 2 * b - t - e
        val det = jx * jy - jxy * jxy
        if (jx <= 0f || jy <= 0f || det <= 0f || det / jy < MIN_SHARPNESS) return false // un borde no fija su posición a lo largo
        val gx = (r - l) / 2
        val gy = (e - t) / 2
        val ox = (jy * gx - jxy * gy) / det
        val oy = (jx * gy - jxy * gx) / det
        if (abs(ox) > 1f || abs(oy) > 1f) return false
        dx[out] = px + ox
        dy[out] = py + oy
        return true
    }

    /** Parecido (−1 a 1) entre el recuadro de la ultra en (u, v) y el de la principal desplazado, sin contar brillo ni contraste. */
    private fun score(u: Int, v: Int, ox: Int, oy: Int, step: Int, a: IntArray = main): Float {
        val x0 = u + ox - R
        val y0 = v + oy - R
        if (x0 < 0 || x0 + 2 * R >= w || y0 < 0 || y0 + 2 * R >= h) return -1f
        val b = ultra
        var s = 0; var ss = 0; var t = 0; var tt = 0; var st = 0
        var r = 0
        while (r <= 2 * R) {
            var i = (y0 + r) * w + x0
            var j = (v - R + r) * w + u - R
            val end = i + 2 * R
            while (i <= end) {
                val p = a[i]
                val q = b[j]
                if (p < 0 || q < 0) return -1f
                s += p; ss += p * p
                t += q; tt += q * q
                st += p * q
                i += step; j += step
            }
            r += step
        }
        val k = (2 * R / step + 1).let { it * it }.toFloat()
        val va = ss - s.toFloat() * s / k
        val vb = tt - t.toFloat() * t / k
        if (va < 4f * k || vb < 4f * k) return -1f
        return (st - s.toFloat() * t / k) / sqrt(va * vb)
    }

    /** Color medio (r g b de la principal y r g b de la ultra, 0–255) en el punto [i] emparejado en ([px], [py]); a [out] desde [at]. */
    fun color(rgba: ByteArray, i: Int, px: Float, py: Float, out: FloatArray, at: Int): Boolean {
        val u = Math.round(x[i] * focal + w / 2f - 0.5f)
        val v = Math.round(-y[i] * focal + h / 2f - 0.5f)
        val mu = u + Math.round(px)
        val mv = v + Math.round(py)
        if (minOf(u, mu) < R || maxOf(u, mu) >= w - R || minOf(v, mv) < R || maxOf(v, mv) >= h - R) return false
        for (c in 0..2) {
            var a = 0
            var b = 0
            for (r in -R..R step 2) for (q in -R..R step 2) {
                a += rgba[4 * ((mv + r) * w + mu + q) + c].toInt() and 255
                b += rgba[4 * ((v + r + h) * w + u + q) + c].toInt() and 255
            }
            out[at + c] = a / ((R + 1) * (R + 1)).toFloat()
            out[at + 3 + c] = b / ((R + 1) * (R + 1)).toFloat()
        }
        return true
    }

    companion object {
        const val MAX = 1200
        const val R = 8                  // recuadros de 17×17
        const val NEAR_W = 5.6f          // hasta 18 cm
        private const val N = (2 * R + 1) * (2 * R + 1)
        private const val CELL = 15
        private const val MIN_CONTRAST = 6
        private const val MIN_SCORE = 0.85f
        private const val MIN_SHARPNESS = 0.004f
    }
}
