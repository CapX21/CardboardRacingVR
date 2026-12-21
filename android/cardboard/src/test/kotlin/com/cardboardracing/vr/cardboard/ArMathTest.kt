package com.cardboardracing.vr.cardboard

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class ArMathTest {
    private fun assertVec(e: FloatArray, a: FloatArray, tol: Float = 1e-4f) {
        for (i in e.indices) assertEquals("componente $i", e[i], a[i], tol)
    }

    @Test
    fun matrixMatchesRotate() {
        val q = ArMath.normalize(floatArrayOf(0.2f, -0.4f, 0.1f, 0.85f))
        val m = ArMath.matrixOf(q)
        val v = floatArrayOf(0.3f, -0.7f, 0.5f)
        assertVec(ArMath.rotate(q, v), Reprojection.apply(m, v))
    }

    @Test
    fun screenRoundTripFlatAndCurved() {
        for (curv in listOf(0f, 0.25f, 1f)) {
            val s = ArMath.Screen(widthDeg = 100f, curvature = curv, distanceM = 1.5f, aspect = 0.625f)
            for ((u, v) in listOf(0.5f to 0.5f, 0.1f to 0.2f, 0.9f to 0.85f, 0f to 1f)) {
                val p = s.pointAt(u, v)
                val hit = s.intersect(floatArrayOf(0f, 0f, 0f), p)
                assertNotNull("curvatura $curv ($u,$v)", hit)
                assertEquals(u, hit!![0], 1e-3f)
                assertEquals(v, hit[1], 1e-3f)
            }
            // Mirando hacia atrás: el plano no se corta; el cilindro se corta por detrás, fuera del escritorio.
            val back = s.intersect(floatArrayOf(0f, 0f, 0f), floatArrayOf(0f, 0f, 1f))
            if (curv == 0f) assertNull(back) else assertTrue(back == null || back[0] < 0f || back[0] > 1f)
        }
    }

    @Test
    fun screenSeenFromAnEyeOffsetIsConsistent() {
        // Un ojo desplazado 3 cm a la derecha ve el centro de la pantalla un poco a su izquierda, en el mismo punto.
        val s = ArMath.Screen(curvature = 0.25f)
        val eye = floatArrayOf(0.03f, 0f, 0f)
        val c = s.pointAt(0.5f, 0.5f)
        val d = floatArrayOf(c[0] - eye[0], c[1] - eye[1], c[2] - eye[2])
        val hit = s.intersect(eye, d)!!
        assertEquals(0.5f, hit[0], 1e-4f)
        assertEquals(0.5f, hit[1], 1e-4f)
    }

    @Test
    fun headLockedEyesSeeTheScreenAheadWithStereo() {
        // Visor de dron: cabeza siempre en la referencia. Los ojos quedan a ±ipd/2 y lo que cada uno ve de frente cae a la
        // altura del centro de la pantalla, desplazado hacia su lado (el paralaje que da la profundidad de la distancia).
        val s = ArMath.Screen(widthDeg = 70f, curvature = 0f, distanceM = 2f, aspect = 0.5625f)
        val l = ArMath.eyeOrigin(ArMath.HeadLocked.rotation, ArMath.HeadLocked.position, 0, 0.064f)
        val r = ArMath.eyeOrigin(ArMath.HeadLocked.rotation, ArMath.HeadLocked.position, 1, 0.064f)
        assertVec(floatArrayOf(-0.032f, 0f, 0f), l)
        assertVec(floatArrayOf(0.032f, 0f, 0f), r)
        val ahead = floatArrayOf(0f, 0f, -1f)
        val hl = s.intersect(l, ahead)!!
        val hr = s.intersect(r, ahead)!!
        assertEquals(0.5f, hl[1], 1e-5f)
        assertEquals(0.5f, hr[1], 1e-5f)
        assertEquals(0.5f - 0.032f / s.width, hl[0], 1e-5f)
        assertEquals(0.5f + 0.032f / s.width, hr[0], 1e-5f)
        // Con la cabeza girada (lo que hace la realidad aumentada) los ojos sí se moverían: aquí no entra la cabeza.
        val turned = ArMath.eyeOrigin(ArMath.rotationOf(40f, 0f), ArMath.HeadLocked.position, 0, 0.064f)
        assertTrue(kotlin.math.abs(turned[2]) > 0.01f)
    }

    @Test
    fun referenceHasNoRollAndKeepsViewDirection() {
        // Cabeza girada 30° a la derecha, 10° arriba y con 20° de alabeo.
        val head = ArMath.mul(ArMath.rotationOf(30f, 10f), ArMath.axisAngle(0f, 0f, 1f, 0.35f))
        val ref = ArMath.referenceFrom(head)
        val yp = ArMath.yawPitchOf(ref)
        assertEquals(30f, yp[0], 1e-3f)
        assertEquals(10f, yp[1], 1e-3f)
        // Sin alabeo: el eje x de la referencia es horizontal.
        assertEquals(0f, ArMath.rotate(ref, floatArrayOf(1f, 0f, 0f))[1], 1e-5f)
    }

    @Test
    fun alignmentRecoversTheOffsetBetweenWorlds() {
        val a = ArMath.Alignment()
        val worldOffset = ArMath.axisAngle(0f, 1f, 0f, 1.2f) // ARCore y el tracking difieren 69° en yaw
        val head = ArMath.rotationOf(-20f, 5f)
        val qAr = head
        val qTrk = ArMath.mul(worldOffset, head)
        val est = a.update(qTrk, qAr, 0f)
        assertTrue(ArMath.angleBetween(est, worldOffset) < 1e-3f)
        // Con la cabeza moviéndose rápido no se toca la estimación.
        val bogus = a.update(head, qAr, 3f)
        assertTrue(ArMath.angleBetween(bogus, worldOffset) < 1e-3f)
        // Un recentrado del tracking (salto de 40°) con la cabeza quieta se adopta al instante.
        val recentered = ArMath.mul(ArMath.axisAngle(0f, 1f, 0f, 0.7f), worldOffset)
        val est2 = a.update(ArMath.mul(recentered, head), qAr, 0.1f)
        assertTrue(ArMath.angleBetween(est2, recentered) < 1e-3f)
        // Una deriva pequeña (2°) se corrige poco a poco.
        val drifted = ArMath.mul(ArMath.axisAngle(0f, 1f, 0f, 0.035f), recentered)
        var e = est2
        repeat(200) { e = a.update(ArMath.mul(drifted, head), qAr, 0.05f) }
        assertTrue(ArMath.angleBetween(e, drifted) < 1e-3f)
    }
}
