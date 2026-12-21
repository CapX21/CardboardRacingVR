package com.cardboardracing.vr.cardboard

import kotlin.math.exp
import kotlin.math.ln
import kotlin.math.pow

/**
 * Iguala el color de la ultra con el de la principal: cada lente expone y revela a su manera, y en la unión se vería un
 * recuadro. Por canal, principal = [gain] · (ultra + [LIFT])^[gamma] − [LIFT], con los colores de 0 a 1 en los puntos que ven
 * las dos. El exponente solo se mueve si hay claros y oscuros con los que medirlo.
 */
class ToneFit {
    val gain = floatArrayOf(1f, 1f, 1f)
    val gamma = floatArrayOf(1f, 1f, 1f)
    private val logGain = FloatArray(3) // ln(principal) para la ultra a su brillo medio, sin contar el exponente

    /** [samples]: por punto, r g b de la principal y r g b de la ultra (0–255). [k] es cuánto se acerca al resultado nuevo. */
    fun update(samples: FloatArray, n: Int, k: Float) {
        if (n < 12) return
        val xs = FloatArray(n)
        val ys = FloatArray(n)
        for (c in 0..2) {
            for (i in 0 until n) {
                xs[i] = ln(samples[6 * i + 3 + c] / 255f + LIFT)
                ys[i] = ln(samples[6 * i + c] / 255f + LIFT)
            }
            var p = gamma[c]
            var o = 0f
            // Mínimos cuadrados quitando peso a los puntos que se salen; el exponente parte del que había.
            repeat(4) { round ->
                val spread = if (round == 0) 1e3f else 0.1f
                var s = 0f; var sx = 0f; var sy = 0f; var sxx = 0f; var sxy = 0f
                for (i in 0 until n) {
                    val e = (ys[i] - p * xs[i] - o) / spread
                    val w = 1f / (1f + e * e)
                    s += w; sx += w * xs[i]; sy += w * ys[i]; sxx += w * xs[i] * xs[i]; sxy += w * xs[i] * ys[i]
                }
                val ridge = 0.03f * s
                p = ((sxy - sx * sy / s + ridge * gamma[c]) / (sxx - sx * sx / s + ridge)).coerceIn(0.5f, 2f)
                o = (sy - p * sx) / s
            }
            gamma[c] += k * (p - gamma[c])
            logGain[c] += k * (o - logGain[c])
            gain[c] = exp(logGain[c]).coerceIn(0.1f, 10f)
        }
    }

    /** Color de la ultra (0–1) igualado; la misma cuenta la hace el visor en la GPU. */
    fun apply(v: Float, c: Int) = maxOf(gain[c] * (v + LIFT).pow(gamma[c]) - LIFT, 0f)

    companion object { const val LIFT = 0.016f }
}
