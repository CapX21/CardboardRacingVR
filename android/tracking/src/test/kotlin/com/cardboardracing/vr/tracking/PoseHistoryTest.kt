package com.cardboardracing.vr.tracking

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test

class PoseHistoryTest {
    private fun yaw(rad: Float) = Quat.fromAxisAngle(Vec3(0f, 1f, 0f), rad)

    @Test fun interpolatesAndClamps() {
        val h = PoseHistory(64)
        assertNull(h.at(5))
        for (i in 0..1000) h.add(i * 5_000_000L, yaw(i * 0.002f)) // da varias vueltas al búfer
        assertEquals(0.0, Quat.angleBetween(h.at(4_902_500_000L)!!, yaw(980.5f * 0.002f)).toDouble(), 1e-3)
        assertEquals(0.0, Quat.angleBetween(h.at(Long.MAX_VALUE)!!, yaw(2f)).toDouble(), 1e-3)
        assertEquals(0.0, Quat.angleBetween(h.at(0)!!, yaw((1001 - 64) * 0.002f)).toDouble(), 1e-3)
    }

    @Test fun recenterForgetsTheOldReference() {
        val h = PoseHistory()
        for (i in 0..10) h.add(i * 10L, yaw(1f))
        h.add(110, yaw(0f), restart = true)
        assertEquals(0.0, Quat.angleBetween(h.at(50)!!, yaw(0f)).toDouble(), 1e-4)
    }
}
