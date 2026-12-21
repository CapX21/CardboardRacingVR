package com.cardboardracing.vr.cardboard

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import java.util.Random

class DepthFitTest {
    private fun data(n: Int, a: Float, b: Float, near: Float, far: Float, bad: Int = 0, noise: Float = 0.03f): Pair<FloatArray, FloatArray> {
        val r = Random(3)
        val d = FloatArray(n)
        val y = FloatArray(n)
        for (i in 0 until n) {
            val z = near + (far - near) * r.nextFloat()
            d[i] = (1 / z - b) / a
            y[i] = 1 / z * (1 + noise * r.nextGaussian().toFloat())
            if (i < bad) y[i] = 0.2f + 3f * r.nextFloat()
        }
        return d to y
    }

    @Test fun `recupera la escala con ruido y un tercio de puntos malos`() {
        val (d, y) = data(90, 0.35f, 0.08f, 0.5f, 5f, bad = 30)
        val f = DepthFit.fit(d, y, 90, null)!!
        assertEquals(0.35f, f.a, 0.02f)
        assertEquals(0.08f, f.b, 0.04f)
        assertTrue(f.inliers >= 55)
    }

    @Test fun `una pared plana solo cambia la escala anterior`() {
        val (d, y) = data(40, 0.7f, 0.2f, 1.98f, 2.02f, noise = 0.01f)
        val f = DepthFit.fit(d, y, 40, DepthFit.Result(0.35f, 0.1f, 40, 40, 0f))!!
        assertEquals(0.5f, f.a * d[0] + f.b, 0.02f)
        assertEquals(0.1f / 0.35f, f.b / f.a, 1e-3f)
    }

    @Test fun `sin puntos suficientes o sin relacion no hay ajuste`() {
        val (d, y) = data(7, 0.35f, 0.1f, 0.5f, 5f)
        assertNull(DepthFit.fit(d, y, 7, null))
        // Relación invertida: lo que el modelo ve cerca, las cámaras lo miden lejos.
        val dd = FloatArray(60) { 1f + it * 0.1f }
        val yy = FloatArray(60) { 3f / (1f + it * 0.3f) }
        assertNull(DepthFit.fit(dd, yy, 60, null))
    }
}
