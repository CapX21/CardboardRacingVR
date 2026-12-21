package com.cardboardracing.vr.cardboard

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import kotlin.math.PI
import kotlin.math.cos
import kotlin.math.sin

class CardboardTest {
    // Pantalla del Galaxy S24 en apaisado: 2340×1080 px a 415,6 × 418,6 ppp.
    private val s24 = LensDistortion.forScreen(ViewerParams.CARDBOARD_V2, 2340, 1080, 415.636f, 418.563f)

    @Test
    fun distortionInverseRoundTrip() {
        val d = RadialDistortion(floatArrayOf(0.34f, 0.55f))
        for (r in listOf(0.05f, 0.3f, 0.7f, 1.0f)) {
            val p = d.distort(r * 0.6f, r * 0.8f)
            val back = d.distortInverse(p[0], p[1])
            assertEquals(r * 0.6f, back[0], 1e-4f)
            assertEquals(r * 0.8f, back[1], 1e-4f)
        }
    }

    @Test
    fun screenSizeAndLensCentres() {
        assertEquals(0.1430f, s24.screenWidthM, 5e-4f)
        assertEquals(0.0655f, s24.screenHeightM, 5e-4f)
        // Lentes simétricas respecto al centro de la pantalla, separadas inter_lens_distance.
        assertEquals(s24.screenWidthM / 2, (s24.lensCenterX[0] + s24.lensCenterX[1]) / 2, 1e-6f)
        assertEquals(0.0639f, s24.lensCenterX[1] - s24.lensCenterX[0], 1e-6f)
        // Alineación inferior: centro a tray_to_lens − borde.
        assertEquals(0.032f, s24.lensCenterY, 1e-6f)
    }

    @Test
    fun fovIsMirroredAndLimitedByScreenOrViewer() {
        val l = s24.fov[0]
        val r = s24.fov[1]
        assertEquals(l[0], r[1], 1e-6f)
        assertEquals(l[1], r[0], 1e-6f)
        val maxRad = (60.0 * PI / 180).toFloat()
        for (a in l) assertTrue(a > 0f && a <= maxRad + 1e-6f)
        // El lado interior queda limitado por la mitad de la separación de lentes (32 mm a 39 mm de la lente).
        val inner = kotlin.math.atan(s24.distortion.distortRadius(0.03195f / 0.039f))
        assertEquals(minOf(inner, maxRad), l[1], 1e-4f)
    }

    @Test
    fun lensCentreLooksStraightAheadAndScreenPointInverts() {
        val c = s24.virtualTan(0, s24.lensCenterX[0], s24.lensCenterY)
        assertEquals(0f, c[0], 1e-6f)
        assertEquals(0f, c[1], 1e-6f)
        val t = s24.virtualTan(1, s24.lensCenterX[1] + 0.01f, s24.lensCenterY - 0.007f)
        val p = s24.screenPointFor(1, t[0], t[1])
        assertEquals(s24.lensCenterX[1] + 0.01f, p[0], 1e-5f)
        assertEquals(s24.lensCenterY - 0.007f, p[1], 1e-5f)
    }

    @Test
    fun meshCoversEyeHalf() {
        val m = s24.mesh(1, n = 5)
        assertEquals(5 * 5 * 4, m.vertices.size)
        assertEquals(4 * 4 * 6, m.indices.size)
        assertEquals(0f, m.vertices[0], 1e-6f) // ojo derecho empieza en el centro de la pantalla (NDC x = 0)
        assertEquals(-1f, m.vertices[1], 1e-6f)
        val last = m.vertices.size - 4
        assertEquals(1f, m.vertices[last], 1e-6f)
        assertEquals(1f, m.vertices[last + 1], 1e-6f)
    }

    private fun axisAngle(x: Float, y: Float, z: Float, a: Float) =
        floatArrayOf(x * sin(a / 2), y * sin(a / 2), z * sin(a / 2), cos(a / 2))

    @Test
    fun reprojectionCompensatesYaw() {
        // Frame renderizado mirando al frente; la cabeza ya giró 10° a la izquierda (+yaw alrededor de +Y).
        val render = floatArrayOf(0f, 0f, 0f, 1f)
        val current = axisAngle(0f, 1f, 0f, (10 * PI / 180).toFloat())
        val m = Reprojection.deltaMatrix(render, current)
        // Lo que ahora está en el centro de la vista estaba 10° a la izquierda en el frame.
        val d = Reprojection.apply(m, floatArrayOf(0f, 0f, -1f))
        val tan = floatArrayOf(1f, 1f, 1f, 1f)
        val uv = Reprojection.frameUv(d, tan)
        assertNotNull(uv)
        assertEquals(0.5f - kotlin.math.tan((10 * PI / 180).toFloat()) / 2f, uv!![0], 1e-5f)
        assertEquals(0.5f, uv[1], 1e-5f)
        // Sin movimiento, identidad.
        val id = Reprojection.apply(Reprojection.deltaMatrix(current, current), floatArrayOf(0.3f, -0.2f, -1f))
        assertEquals(0.3f, id[0], 1e-5f); assertEquals(-0.2f, id[1], 1e-5f); assertEquals(-1f, id[2], 1e-5f)
        // Hacia atrás no hay imagen.
        assertNull(Reprojection.frameUv(floatArrayOf(0f, 0f, 1f), tan))
    }

    @Test
    fun predictionIntegratesAngularVelocity() {
        val q = floatArrayOf(0f, 0f, 0f, 1f)
        val p = Reprojection.predict(q, floatArrayOf(0f, 2f, 0f), 0.02f) // 2 rad/s durante 20 ms = 0,04 rad
        assertEquals(sin(0.02f), p[1], 1e-6f)
        assertEquals(cos(0.02f), p[3], 1e-6f)
        val capped = Reprojection.predict(q, floatArrayOf(0f, 2f, 0f), 1f) // se limita a 50 ms
        assertEquals(sin(0.05f), capped[1], 1e-6f)
    }

    @Test
    fun viewerParamsProtobufRoundTripAndUrl() {
        val v = ViewerParams.CARDBOARD_V1
        assertEquals(v, ViewerParams.decode(v.encode()))
        assertEquals(v, ViewerParams.fromUrl(v.toUrl()))
        assertNull(ViewerParams.decode(byteArrayOf(0x1A, 0x01)))
    }
}
