package com.cardboardracing.vr.cardboard

import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import java.util.Random

class DepthGridTest {
    private class Set(n: Int) { val x = FloatArray(n); val y = FloatArray(n); val w = FloatArray(n); val e = FloatArray(n) }

    /** [n] puntos en el campo de la principal, con la distancia [w] y el error [e] que se pidan. */
    private fun points(n: Int, w: (Float, Float) -> Float, e: (Float, Float, Float) -> Float): Set {
        val r = Random(4)
        val s = Set(n)
        for (i in 0 until n) {
            s.x[i] = r.nextFloat() * 1.4f - 0.7f
            s.y[i] = r.nextFloat() * 0.8f - 0.4f
            s.w[i] = w(s.x[i], s.y[i])
            s.e[i] = e(s.x[i], s.y[i], s.w[i])
        }
        return s
    }

    @Test fun `corrige alrededor de los puntos y se desvanece lejos`() {
        val g = DepthGrid()
        val s = points(300, { _, _ -> 1f }, { x, _, _ -> 0.3f * x })
        assertEquals(300, g.update(s.x, s.y, s.w, s.e, 300, 0f))
        for (x in listOf(-0.5f, 0f, 0.5f)) assertEquals(0.3f * x, g.at(x, 0.1f, 1f), 0.02f)
        // Justo fuera del borde de la principal sigue; en la otra punta de la ultra, no.
        assertEquals(0.2f, g.at(0.75f, 0f, 1f), 0.04f)
        assertEquals(0f, g.at(0f, -0.95f, 1f), 0.05f)
    }

    @Test fun `un objeto cercano no arrastra a lo que tiene detras`() {
        val g = DepthGrid()
        // Mezclados en la misma zona: a 2 m con error −0,1 y a 0,33 m con error +0,4.
        val r = Random(9)
        val s = points(400, { _, _ -> if (r.nextBoolean()) 0.5f else 3f }, { _, _, w -> if (w < 1f) -0.1f else 0.4f })
        g.update(s.x, s.y, s.w, s.e, 400, 0f)
        assertEquals(-0.1f, g.at(0.2f, 0.1f, 0.5f), 0.02f)
        assertEquals(0.4f, g.at(0.2f, 0.1f, 3f), 0.03f)
    }

    @Test fun `descarta las medidas que no concuerdan con sus vecinas`() {
        val g = DepthGrid()
        val s = points(300, { _, _ -> 1f }, { _, _, _ -> 0.05f })
        for (i in 0 until 300 step 20) s.e[i] = 2.5f
        assertTrue(g.update(s.x, s.y, s.w, s.e, 300, 0f) in 240..285) // los 15 malos y, como mucho, algún vecino
        assertEquals(0.05f, g.at(0f, 0f, 1f), 0.02f)
    }

    @Test fun `con la camara quieta recuerda lo anterior`() {
        val g = DepthGrid()
        val s = points(300, { _, _ -> 1f }, { _, _, _ -> 0.2f })
        g.update(s.x, s.y, s.w, s.e, 300, 0f)
        g.update(s.x, s.y, s.w, s.e, 0, 0.7f)
        assertEquals(0.2f, g.at(0f, 0f, 1f), 0.02f)
        g.update(s.x, s.y, s.w, s.e, 0, 0f)
        assertEquals(0f, g.at(0f, 0f, 1f), 1e-4f)
    }

    @Test fun `escribe la distancia de cada pixel`() {
        val g = DepthGrid()
        val n = 64
        val k = floatArrayOf(0.41f, 0.55f, 0.5f, 0.5f)
        // Mitad de arriba: valor 10000 del modelo (1 1/m); abajo, 30000 (3 1/m).
        val raw = ShortArray(n * n) { if (it / n < n / 2) 10000.toShort() else 30000.toShort() }
        val s = points(400, { _, y -> if (y > 0) 1f else 3f }, { x, y, _ -> if (y > 0) 0.2f else 0.2f * x })
        g.update(s.x, s.y, s.w, s.e, 400, 0f)
        val encode = ShortArray(4096) { it.toShort() } // valor = 1/z · 4095/5
        val out = ShortArray(n * n)
        val near = g.bake(raw, n, 1e-4f, 1f, 0f, k, 0.05f, 5f, encode, out)
        assertEquals(out.max() * 5f / 4095, near, 0.01f)
        fun at(x: Float, y: Float): Float {
            val i = ((k[2] + k[0] * x) * n).toInt()
            val j = ((k[3] - k[1] * y) * n).toInt()
            return out[j * n + i] * 5f / 4095
        }
        assertEquals(1.2f, at(0.3f, 0.2f), 0.03f)
        assertEquals(3.1f, at(0.5f, -0.2f), 0.04f)
        assertEquals(2.9f, at(-0.5f, -0.2f), 0.04f)
        for (v in out) assertTrue(v in 40..4095)
    }
}
