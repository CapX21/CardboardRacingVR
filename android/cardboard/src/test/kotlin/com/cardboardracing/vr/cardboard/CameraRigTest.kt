package com.cardboardracing.vr.cardboard

import kotlin.math.PI
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class CameraRigTest {
    // Valores que publica el Galaxy S24 (cámaras físicas 5 y 2).
    private val main = floatArrayOf(0.70710677f, -0.70710677f, 0f, 0f)
    private val ultra = floatArrayOf(0.70440078f, -0.70980227f, -0.00014457f, -0.0003768f)
    private val zero = FloatArray(3)

    private fun assertVec(e: FloatArray, a: FloatArray, tol: Float) { for (i in e.indices) assertEquals("componente $i", e[i], a[i], tol) }

    @Test
    fun sameCameraNeedsNoCorrection() {
        val q = CameraRig.ultraFromMain(main, main)
        assertTrue(ArMath.angleBetween(q, floatArrayOf(0f, 0f, 0f, 1f)) < 1e-3f)
        assertVec(zero, CameraRig.ultraOffset(main, zero, main, zero), 1e-6f)
    }

    @Test
    fun s24CamerasAreAlmostParallel() {
        val deg = ArMath.angleBetween(CameraRig.ultraFromMain(main, ultra), floatArrayOf(0f, 0f, 0f, 1f)) * 180 / PI.toFloat()
        assertTrue("giro $deg°", deg in 0.2f..1f)
    }

    @Test
    fun lensAboveOnThePhoneIsToTheLeftInTheImage() {
        // Con el sensor a 90°, la x de la imagen apunta hacia abajo del teléfono: una lente 1,6 cm más arriba está a la
        // izquierda, y desde ella las cosas se ven desplazadas a la derecha.
        val o = CameraRig.ultraOffset(main, zero, main, floatArrayOf(0f, 0.016f, 0f))
        assertVec(floatArrayOf(0.016f, 0f, 0f), o, 1e-5f)
    }

    @Test
    fun ultraPoseSeesTheSameWorldDirection() {
        val world = ArMath.normalize(floatArrayOf(0.1f, 0.3f, -0.2f, 0.9f))
        val rel = ArMath.normalize(floatArrayOf(0.05f, -0.02f, 0.01f, 1f))
        val dMain = floatArrayOf(0.2f, -0.1f, -1f)
        val viaMain = ArMath.rotate(world, dMain)
        val viaUltra = ArMath.rotate(CameraRig.ultraPose(world, rel), ArMath.rotate(rel, dMain))
        assertVec(viaMain, viaUltra, 1e-5f)
    }

    /** Desplazamiento vertical (px, hacia abajo) que se vería en la tangente (x, y) de la ultra si el giro real es [real] y se usa [used]. */
    private fun vertical(base: FloatArray, real: FloatArray, used: FloatArray, x: Float, y: Float, focal: Float): Float {
        // Qué dirección de la principal corresponde a ese punto, y dónde la coloca en la ultra la calibración usada.
        val dir = ArMath.rotate(ArMath.conj(CameraRig.corrected(base, real)), floatArrayOf(x, y, -1f))
        val back = ArMath.rotate(CameraRig.corrected(base, used), dir)
        return -(back[1] / -back[2] - y) * focal
    }

    @Test fun `el giro entre lentes se corrige solo con los desplazamientos verticales`() {
        val base = ArMath.normalize(floatArrayOf(0.0004f, 0.0002f, 0.0038f, 1f))
        val real = floatArrayOf(-0.0061f, 0.002f, -0.0009f)
        val turn = floatArrayOf(0f, 0.002f, 0f)
        val x = FloatArray(80) { -0.7f + 1.4f * (it % 10) / 9f }
        val y = FloatArray(80) { -0.4f + 0.8f * (it / 10) / 7f }
        repeat(60) {
            val dy = FloatArray(80) { i -> vertical(base, real, turn, x[i], y[i], 400f) }
            for (i in 0 until 80 step 9) dy[i] += 6f // emparejamientos malos
            assertTrue(CameraRig.refine(turn, x, dy, 80, 400f, 0.2f))
        }
        assertEquals(real[0], turn[0], 1e-4f)
        assertEquals(real[2], turn[2], 1e-4f)
        assertEquals(0.002f, turn[1], 0f) // no se puede ver: no se toca
        assertTrue(!CameraRig.refine(turn, x, FloatArray(80), 20, 400f, 0.2f))
    }

    @Test fun `la distorsion no se dobla en las esquinas`() {
        val d = floatArrayOf(0.0055f, 0.0091f, -0.0083f)
        assertEquals(1f, CameraRig.distortion(0f, 0f, d), 0f)
        assertEquals(1 + 0.25f * 0.0055f + 0.0625f * 0.0091f - 0.015625f * 0.0083f, CameraRig.distortion(0.3f, 0.4f, d), 1e-6f)
        var last = 0f
        for (i in 1..60) { val r = i * 0.05f; val out = r * CameraRig.distortion(r, 0f, d); assertTrue(out > last); last = out }
    }

    /** Ultra del S24 y teléfono apaisado: la imagen queda derecha y mira hacia donde mira la cabeza. */
    @Test fun cameraPoseWithoutArCore() {
        val h = 0.70710677f
        val lens = floatArrayOf(0.70440078f, -0.70980227f, -0.00014457f, -0.0003768f)
        val turned = ArMath.rotationOf(30f, 10f)
        val q = CameraRig.cameraPose(turned, floatArrayOf(0f, 0f, -h, h), lens)
        assertTrue(ArMath.angleBetween(q, turned) < 0.01f)
        // Apaisado al revés: la cámara está girada 180° respecto a la cabeza.
        val back = CameraRig.cameraPose(floatArrayOf(0f, 0f, 0f, 1f), floatArrayOf(0f, 0f, h, h), lens)
        val x = ArMath.rotate(back, floatArrayOf(1f, 0f, 0f))
        val z = ArMath.rotate(back, floatArrayOf(0f, 0f, -1f))
        assertTrue(x[0] < -0.999f && z[2] < -0.999f)
    }

    @Test fun betweenTwoTurns() {
        val a = ArMath.rotationOf(10f, 0f)
        val b = ArMath.rotationOf(14f, 0f)
        val opposite = FloatArray(4) { -b[it] } // el mismo giro con el signo cambiado
        for (q in listOf(b, opposite)) assertTrue(ArMath.angleBetween(ArMath.between(a, q, 0.25f), ArMath.rotationOf(11f, 0f)) < 1e-3f)
    }
}
