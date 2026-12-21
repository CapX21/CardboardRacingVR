package com.cardboardracing.vr.cardboard

import org.junit.Assert.assertEquals
import org.junit.Test
import java.util.Random
import kotlin.math.pow

class ToneFitTest {
    private fun samples(n: Int, low: Float, high: Float, main: (Float, Int) -> Float): FloatArray {
        val r = Random(6)
        val s = FloatArray(6 * n)
        for (i in 0 until n) for (c in 0..2) {
            val u = low + (high - low) * r.nextFloat()
            s[6 * i + 3 + c] = 255 * u
            s[6 * i + c] = 255 * main(u, c)
            if (i % 9 == 0) s[6 * i + c] = 255 * r.nextFloat() // emparejamientos malos
        }
        return s
    }

    @Test fun `aprende la curva de cada canal`() {
        val curve = { u: Float, c: Int -> 0.8f * (1 - 0.05f * c) * u.pow(1.3f) }
        val f = ToneFit()
        repeat(8) { f.update(samples(200, 0.05f, 0.95f, curve), 200, 0.5f) }
        for (c in 0..2) for (u in listOf(0.1f, 0.4f, 0.9f)) assertEquals(curve(u, c), f.apply(u, c), 0.02f)
    }

    @Test fun `sin claros y oscuros solo cambia el brillo`() {
        val f = ToneFit()
        repeat(8) { f.update(samples(200, 0.48f, 0.52f) { u, _ -> 0.7f * u }, 200, 0.5f) }
        assertEquals(0.35f, f.apply(0.5f, 1), 0.01f)
        assertEquals(1f, f.gamma[1], 0.1f)
    }

    @Test fun `con pocos puntos no toca nada`() {
        val f = ToneFit()
        f.update(samples(8, 0f, 1f) { u, _ -> 0.5f * u }, 8, 1f)
        assertEquals(0.5f, f.apply(0.5f, 0), 1e-3f)
    }
}
