package com.cardboardracing.vr.cardboard

import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import java.util.Random
import kotlin.math.PI
import kotlin.math.abs
import kotlin.math.sin

class StereoMatchTest {
    private val w = 320
    private val h = 200
    private val focal = 400f
    private val base = 0.016f

    /** Dibujo suave y sin repeticiones definido en todo el plano: se puede leer a fracciones de píxel. */
    private class Texture(seed: Long) {
        private val r = Random(seed)
        private val waves = Array(60) { doubleArrayOf((r.nextDouble() - 0.5) * 0.9, (r.nextDouble() - 0.5) * 0.9, r.nextDouble() * 2 * PI) }
        fun at(x: Double, y: Double) = 128 + 11 * waves.sumOf { sin(it[0] * x + it[1] * y + it[2]) }
    }

    private fun put(p: ByteArray, i: Int, v: Double) {
        for (c in 0..2) p[4 * i + c] = Math.round(v).coerceIn(0, 255).toInt().toByte()
        p[4 * i + 3] = -1
    }

    /** Principal y ultra de una escena: [inverse] da 1/z en cada píxel de la ultra; [down] es un error vertical (px). */
    private fun scene(inverse: (Int, Int) -> Float, down: Float = 0f, value: (Double, Double) -> Double): ByteArray {
        val p = ByteArray(8 * w * h)
        for (v in 0 until h) for (u in 0 until w) {
            put(p, w * h + v * w + u, value(u.toDouble(), v.toDouble()))
            // La principal ve en (u, v) lo que la ultra en (u + s, v): se busca con la distancia de ese punto.
            var s = 0f
            repeat(4) { s = inverse(Math.round(u + s).coerceIn(0, w - 1), v) * focal * base }
            put(p, v * w + u, value((u + s).toDouble(), (v - down).toDouble()))
        }
        return p
    }

    @Test fun `mide la distancia de cada zona`() {
        val t = Texture(1)
        // A la izquierda a 1 m, a la derecha a 0,33 m.
        val near = { u: Int, _: Int -> if (u < 160) 1f else 3f }
        val m = StereoMatch(w, h, focal, base)
        m.run(scene(near) { x, y -> t.at(x, y) })
        assertTrue("puntos: ${m.n}", m.n > 120)
        assertTrue((0 until m.n).count { m.sure[it] } > 0.9f * m.n)
        val left = ArrayList<Float>()
        val right = ArrayList<Float>()
        for (i in 0 until m.n) {
            val u = m.x[i] * focal + w / 2f
            val z = m.inverse(m.dx[m.first[i]])
            if (u < 120) left += abs(z - 1f) else if (u > 200) right += abs(z - 3f)
        }
        assertTrue(left.size > 30 && right.size > 30)
        assertEquals(0f, left.sorted()[left.size / 2], 0.03f)   // 0,03 1/m son 0,2 px
        assertEquals(0f, right.sorted()[right.size / 2], 0.03f)
        assertTrue(left.sorted()[left.size * 9 / 10] < 0.08f && right.sorted()[right.size * 9 / 10] < 0.08f)
    }

    @Test fun `el error vertical se mide aparte`() {
        val t = Texture(2)
        val m = StereoMatch(w, h, focal, base)
        m.run(scene({ _, _ -> 1.5f }, down = 0.7f) { x, y -> t.at(x, y) })
        assertEquals(0.7f, m.dy.take(m.first[m.n]).sorted()[m.first[m.n] / 2], 0.1f)
    }

    @Test fun `una pared lisa no da puntos y un dibujo repetido los da dudosos`() {
        val m = StereoMatch(w, h, focal, base)
        val r = Random(5)
        m.run(scene({ _, _ -> 1f }) { _, _ -> 120 + r.nextGaussian() })
        assertEquals(0, m.n)
        // Cuadrícula cada 12 px: el mismo dibujo encaja en varios sitios.
        m.run(scene({ _, _ -> 1f }) { x, y -> 128 + 50 * sin(x * 2 * PI / 12) + 50 * sin(y * 2 * PI / 12) })
        assertTrue(m.n > 100)
        for (i in 0 until m.n) assertTrue(!m.sure[i])
    }

    @Test fun `el color se compara en el mismo sitio`() {
        val t = Texture(3)
        val m = StereoMatch(w, h, focal, base)
        val p = scene({ _, _ -> 2f }) { x, y -> t.at(x, y) }
        for (i in 0 until w * h) p[4 * i] = ((p[4 * i].toInt() and 255) / 2).toByte() // la principal, con la mitad de rojo
        m.run(p)
        val out = FloatArray(6)
        assertTrue(m.color(p, m.n / 2, m.dx[m.first[m.n / 2]], 0f, out, 0))
        assertEquals(0.5f, out[0] / out[3], 0.03f)
        assertEquals(1f, out[1] / out[4], 0.03f)
    }
}
