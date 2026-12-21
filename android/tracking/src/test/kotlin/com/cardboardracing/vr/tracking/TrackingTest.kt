package com.cardboardracing.vr.tracking

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import kotlin.math.abs

class TrackingTest {

    private fun assertAngle(expectedDeg: Float, actualRad: Float, tolDeg: Float = 0.05f) =
        assertEquals(expectedDeg, actualRad / DEG, tolDeg)

    // Teléfono en el visor, apaisado con la parte superior a la izquierda (ROTATION_90), mirando al norte y nivelado.
    // Columnas de R = ejes del dispositivo en el mundo de Android (X este, Y norte, Z arriba):
    //   X_disp → arriba, Y_disp → oeste, Z_disp (sale de la pantalla hacia los ojos) → sur.
    private val headLevelNorthRot90 = Quat.fromMatrix(0f, -1f, 0f, 0f, 0f, -1f, 1f, 0f, 0f)
    // Mismo con ROTATION_270 (parte superior a la derecha): X_disp → abajo, Y_disp → este, Z_disp → sur.
    private val headLevelNorthRot270 = Quat.fromMatrix(0f, 1f, 0f, 0f, 0f, -1f, -1f, 0f, 0f)

    private fun worldRot(axis: Vec3, deg: Float) = Quat.fromAxisAngle(axis, deg * DEG)

    @Test
    fun eulerIdaYVuelta() {
        for (yaw in listOf(-150f, -45f, 0f, 30f, 170f)) for (pitch in listOf(-60f, 0f, 25f, 80f)) for (roll in listOf(-40f, 0f, 15f)) {
            val e = EulerYXZ(yaw * DEG, pitch * DEG, roll * DEG).toQuat().toEulerYXZ()
            assertAngle(yaw, e.yaw, 0.01f)
            assertAngle(pitch, e.pitch, 0.01f)
            assertAngle(roll, e.roll, 0.01f)
        }
        val forward = Vec3(0f, 0f, -1f)
        assertEquals(-1f, worldRot(Vec3(0f, 1f, 0f), 90f).rotate(forward).x, 1e-5f) // yaw + = izquierda
        assertEquals(1f, worldRot(Vec3(1f, 0f, 0f), 90f).rotate(forward).y, 1e-5f) // pitch + = arriba
    }

    @Test
    fun mapeoAndroidAOpenVrConLaPantallaMirandoALosOjos() {
        val p = OrientationPipeline().apply { displayRotation = 1 }
        val q = p.androidToOpenVr(headLevelNorthRot90)
        assertTrue("nivelado mirando al frente = identidad", Quat.angleBetween(Quat.IDENTITY, q) < 1e-4f)

        // Girar la cabeza 30° a la izquierda (CCW visto desde arriba = +Z de Android)
        val left = p.androidToOpenVr(worldRot(Vec3(0f, 0f, 1f), 30f) * headLevelNorthRot90).toEulerYXZ()
        assertAngle(30f, left.yaw); assertAngle(0f, left.pitch); assertAngle(0f, left.roll)

        // Mirar 20° arriba: rotación alrededor del eje derecho (este = +X de Android)
        val up = p.androidToOpenVr(worldRot(Vec3(1f, 0f, 0f), 20f) * headLevelNorthRot90).toEulerYXZ()
        assertAngle(0f, up.yaw); assertAngle(20f, up.pitch); assertAngle(0f, up.roll)

        // Inclinar la cabeza 15° a la izquierda: el "arriba" se va al oeste = rotación −15° sobre el norte (+Y)
        val tilt = p.androidToOpenVr(worldRot(Vec3(0f, 1f, 0f), -15f) * headLevelNorthRot90).toEulerYXZ()
        assertAngle(0f, tilt.yaw); assertAngle(0f, tilt.pitch); assertAngle(15f, tilt.roll)

        // Con el teléfono girado al otro lado (ROTATION_270) el resultado es el mismo
        p.displayRotation = 3
        assertTrue(Quat.angleBetween(Quat.IDENTITY, p.androidToOpenVr(headLevelNorthRot270)) < 1e-4f)
    }

    @Test
    fun recentradoDeYawYCompleto() {
        val p = OrientationPipeline()
        val heading = worldRot(Vec3(0f, 0f, 1f), 70f) * worldRot(Vec3(1f, 0f, 0f), 10f) * headLevelNorthRot90
        p.process(heading, 1_000_000, null)
        p.recenter(0)
        val r = p.process(heading, 2_000_000, null)
        assertTrue(r.recentered)
        val e = r.orientation.toEulerYXZ()
        assertAngle(0f, e.yaw, 0.1f)
        assertAngle(10f, e.pitch, 0.1f) // el recentrado de yaw conserva la inclinación real
        assertFalse(p.process(heading, 3_000_000, null).recentered)

        p.recenter(1)
        val full = p.process(heading, 4_000_000, null).orientation
        assertTrue(Quat.angleBetween(Quat.IDENTITY, full) < 1e-3f)
    }

    @Test
    fun sensibilidadEInversionDeEjes() {
        val p = OrientationPipeline().apply { sensitivityYaw = 1.5f; invertPitch = true }
        val q = worldRot(Vec3(0f, 0f, 1f), 20f) * worldRot(Vec3(1f, 0f, 0f), 10f) * headLevelNorthRot90
        val e = p.process(q, 1_000, null).orientation.toEulerYXZ()
        assertAngle(30f, e.yaw, 0.1f)
        assertAngle(-10f, e.pitch, 0.1f)
    }

    @Test
    fun velocidadAngularDelGiroscopioEnEjesOpenVr() {
        val p = OrientationPipeline()
        // Girar a la izquierda alrededor de la vertical: en ejes del dispositivo (ROT 90) la vertical es +X_disp.
        val r = p.process(headLevelNorthRot90, 1_000, Vec3(1.2f, 0f, 0f))
        assertEquals(0f, r.angularVelocity.x, 1e-5f)
        assertEquals(1.2f, r.angularVelocity.y, 1e-5f) // +Y OpenVR = yaw a la izquierda
        assertEquals(0f, r.angularVelocity.z, 1e-5f)
    }

    @Test
    fun filtroAdaptativoSuavizaYConverge() {
        val p = OrientationPipeline().apply { smoothing = 0.8f }
        val start = headLevelNorthRot90
        val target = worldRot(Vec3(0f, 0f, 1f), 10f) * headLevelNorthRot90
        p.process(start, 0, null)
        val first = p.process(target, 2_500_000, null).orientation.toEulerYXZ().yaw / DEG
        assertTrue("el primer paso debe quedarse corto: $first", first < 9.9f)
        var last = 0f
        for (i in 2..800) last = p.process(target, i * 2_500_000L, null).orientation.toEulerYXZ().yaw / DEG
        assertEquals(10f, last, 0.05f)

        val noFilter = OrientationPipeline()
        noFilter.process(start, 0, null)
        assertAngle(10f, noFilter.process(target, 2_500_000, null).orientation.toEulerYXZ().yaw)
    }

    @Test
    fun mahonyIntegraElGiroscopio() {
        val f = MahonyFilter()
        val g = Vec3(0f, 0f, MahonyFilter.GRAVITY)
        f.initFromAccel(g)
        repeat(400) { f.update(Vec3(0f, 0f, 1f), g, null, 1f / 400f) } // 1 rad/s durante 1 s alrededor de Z
        val expected = Quat.fromAxisAngle(Vec3(0f, 0f, 1f), 1f)
        assertTrue(Quat.angleBetween(expected, f.q) < 0.01f)
    }

    @Test
    fun mahonyCorrigeLaInclinacionConElAcelerometro() {
        val f = MahonyFilter(kp = 0.5f)
        f.initFromAccel(Vec3(0f, 0f, MahonyFilter.GRAVITY)) // cree que está plano
        val truth = Quat.fromAxisAngle(Vec3(1f, 0f, 0f), 30f * DEG)
        val accel = truth.conjugate().rotate(Vec3(0f, 0f, MahonyFilter.GRAVITY)) // gravedad medida en el dispositivo inclinado
        repeat(400 * 15) { f.update(Vec3.ZERO, accel, null, 1f / 400f) }
        val tiltError = Quat.angleBetween(truth, f.q) / DEG
        assertTrue("error de inclinación $tiltError°", tiltError < 1f)
    }

    @Test
    fun calibradorEstimaElSesgoYReiniciaConMovimiento() {
        val c = GyroCalibrator(durationNs = 1_000_000_000L)
        val bias = Vec3(0.01f, -0.02f, 0.005f)
        var t = 0L
        c.start(t)
        repeat(200) { t += 2_500_000; c.feed(Vec3(0.5f, 0f, 0f), t) } // movimiento: no cuenta
        assertEquals(GyroCalibrator.State.COLLECTING, c.state)
        var done = false
        repeat(500) { t += 2_500_000; if (c.feed(bias, t)) done = true }
        assertTrue(done)
        assertEquals(GyroCalibrator.State.DONE, c.state)
        assertTrue((c.bias - bias).length() < 1e-5f)
    }

    @Test
    fun correccionContinuaDeDerivaEnReposo() {
        val tracker = GyroBiasTracker(timeConstantS = 2f)
        val residual = Vec3(0f, 0f, 0.004f) // 0,23 °/s de sesgo sin corregir
        var t = 0L
        var out = Vec3.ZERO
        repeat(400 * 20) { t += 2_500_000; out = tracker.update(residual, t) } // 20 s quieto a 400 Hz
        assertTrue("sesgo estimado ${tracker.bias}", (tracker.bias - residual).length() < 2e-4f)
        assertTrue(out.length() < 2e-4f)
        // En movimiento no se toca el sesgo
        val before = tracker.bias
        repeat(400) { t += 2_500_000; tracker.update(Vec3(0.8f, 0f, 0f), t) }
        assertEquals(before, tracker.bias)
    }

    @Test
    fun fuentesPorClave() {
        assertEquals(TrackingSource.FUSION, TrackingSource.fromKey("fusion"))
        assertEquals(3, TrackingSource.FUSION_MAG.code)
        assertTrue(abs(OrientationPipeline.Q_WA.norm() - 1f) < 1e-6f)
    }
}
