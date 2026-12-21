package com.cardboardracing.vr.protocol

import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertTrue
import org.junit.Test

class VideoTest {
    private fun bytes(vararg v: Int) = ByteArray(v.size) { v[it].toByte() }

    @Test
    fun videoFrameHeaderRoundTrip() {
        val h = VideoFrameHeader(123456789L, 987654321L, 42, 1000, 0f, 0.70710677f, 0f, 0.70710677f, 3500, Codec.HEVC,
            VideoFrameHeader.FLAG_IDR or VideoFrameHeader.FLAG_PARAMETER_SETS or VideoFrameHeader.FLAG_TEST_PATTERN)
        val w = ByteWriter()
        h.write(w)
        val b = w.toByteArray()
        assertEquals(VideoFrameHeader.SIZE, b.size)
        val r = VideoFrameHeader.read(b, 0)
        assertEquals(h, r)
        assertTrue(r!!.isIdr && r.hasParameterSets && r.isTestPattern)
    }

    @Test
    fun hevcCodecConfigExtractsVpsSpsPps() {
        // VPS (32), SPS (33), PPS (34) con códigos de inicio de 4 y 3 bytes, y un slice IDR_W_RADL (19).
        val au = bytes(
            0, 0, 0, 1, 0x40, 0x01, 0xAA,
            0, 0, 0, 1, 0x42, 0x01, 0xBB, 0xBB,
            0, 0, 1, 0x44, 0x01, 0xCC,
            0, 0, 0, 1, 0x26, 0x01, 0xDD, 0xDD, 0xDD,
        )
        val nals = AnnexB.split(Codec.HEVC, au, 0, au.size)
        assertEquals(listOf(32, 33, 34, 19), nals.map { it.type })
        assertTrue(AnnexB.isIdr(Codec.HEVC, nals[3].type))
        val csd = AnnexB.codecConfig(Codec.HEVC, au, 0, au.size)
        assertEquals(1, csd.size)
        assertArrayEquals(au.copyOfRange(0, 21), csd[0])
    }

    @Test
    fun h264CodecConfigSplitsSpsAndPps() {
        val au = bytes(0, 0, 0, 1, 0x67, 0x11, 0, 0, 0, 1, 0x68, 0x22, 0, 0, 0, 1, 0x65, 0x33)
        val csd = AnnexB.codecConfig(Codec.H264, au, 0, au.size)
        assertEquals(2, csd.size)
        assertArrayEquals(bytes(0, 0, 0, 1, 0x67, 0x11), csd[0])
        assertArrayEquals(bytes(0, 0, 0, 1, 0x68, 0x22), csd[1])
    }

    @Test
    fun noParametersGivesEmptyConfig() {
        val au = bytes(0, 0, 0, 1, 0x02, 0x01, 0x55)
        assertTrue(AnnexB.codecConfig(Codec.HEVC, au, 0, au.size).isEmpty())
        assertNotNull(AnnexB.split(Codec.HEVC, au, 0, au.size).single())
    }
}
