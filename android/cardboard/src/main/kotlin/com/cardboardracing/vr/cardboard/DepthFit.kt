package com.cardboardracing.vr.cardboard

import java.util.Random
import kotlin.math.abs

/**
 * Pasa a metros la salida de Depth Anything. El modelo da la inversa de la distancia sin escala: 1/z = a·d + b, con a y b
 * desconocidos y distintos en cada imagen. Se calculan con los puntos que miden las dos cámaras ([StereoMatch]).
 */
object DepthFit {
    /** 1/z (1/m) = [a]·d + [b]. [error] es el error relativo típico (mediana) y [inliers] los puntos que encajan. */
    class Result(val a: Float, val b: Float, val inliers: Int, val points: Int, val error: Float)

    const val MIN_POINTS = 8

    /**
     * Ajuste robusto de [n] parejas (salida del modelo [d], 1/z medida [y]). Con todos los puntos a distancias parecidas la
     * recta no queda definida: entonces solo se ajusta la escala de [prior] (o de b = 0). Null si no hay datos fiables.
     */
    fun fit(d: FloatArray, y: FloatArray, n: Int, prior: Result?): Result? {
        if (n < MIN_POINTS) return null
        var min = Float.MAX_VALUE
        var max = -Float.MAX_VALUE
        for (i in 0 until n) { min = minOf(min, d[i]); max = maxOf(max, d[i]) }
        val spread = max - min
        var best = 0
        var a = 0f
        var b = 0f
        if (spread > 0.15f * abs(max)) {
            val rnd = Random(7)
            repeat(80) {
                val i = rnd.nextInt(n)
                val j = rnd.nextInt(n)
                if (abs(d[i] - d[j]) < 0.25f * spread) return@repeat
                val ca = (y[i] - y[j]) / (d[i] - d[j])
                if (ca <= 0f) return@repeat
                val cb = y[i] - ca * d[i]
                val c = count(d, y, n, ca, cb)
                if (c > best) { best = c; a = ca; b = cb }
            }
            // Mínimos cuadrados con los que encajan, dos vueltas.
            if (best >= MIN_POINTS) repeat(2) {
                var s = 0.0; var sd = 0.0; var sy = 0.0; var sdd = 0.0; var sdy = 0.0
                for (i in 0 until n) if (fits(d[i], y[i], a, b)) {
                    s++; sd += d[i]; sy += y[i]; sdd += d[i].toDouble() * d[i]; sdy += d[i].toDouble() * y[i]
                }
                val det = s * sdd - sd * sd
                if (det > 1e-9 * s * sdd) {
                    val na = ((s * sdy - sd * sy) / det).toFloat()
                    if (na > 0f) { a = na; b = ((sy - na * sd) / s).toFloat() }
                }
            }
        }
        if (best < MIN_POINTS || best < 0.4f * n) {
            val a0 = prior?.a ?: 1f
            val b0 = prior?.b ?: 0f
            val ratios = (0 until n).mapNotNull { i -> (a0 * d[i] + b0).let { if (it > 1e-3f) y[i] / it else null } }.sorted()
            if (ratios.size < MIN_POINTS) return null
            val k = ratios[ratios.size / 2]
            a = a0 * k
            b = b0 * k
        }
        val inliers = count(d, y, n, a, b)
        if (inliers < MIN_POINTS || inliers < 0.4f * n) return null
        val err = (0 until n).map { abs(a * d[it] + b - y[it]) / maxOf(y[it], 0.2f) }.sorted()[n / 2]
        return Result(a, b, inliers, n, err)
    }

    /** Suaviza de una imagen a otra para que el relieve no tiemble. */
    fun smooth(prev: Result?, now: Result, k: Float = 0.25f): Result =
        if (prev == null) now else Result(prev.a + k * (now.a - prev.a), prev.b + k * (now.b - prev.b), now.inliers, now.points, now.error)

    private fun fits(d: Float, y: Float, a: Float, b: Float) = abs(a * d + b - y) < 0.15f * maxOf(y, 0f) + 0.06f

    private fun count(d: FloatArray, y: FloatArray, n: Int, a: Float, b: Float): Int {
        var c = 0
        for (i in 0 until n) if (fits(d[i], y[i], a, b)) c++
        return c
    }
}
