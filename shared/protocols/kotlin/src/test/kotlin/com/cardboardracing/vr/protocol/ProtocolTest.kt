package com.cardboardracing.vr.protocol

import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File

class ProtocolTest {

    private fun vector(name: String): ByteArray {
        val dir = System.getProperty("crvr.vectorsDir") ?: error("falta crvr.vectorsDir")
        val hex = File(dir, name).readText().filter { it.isLetterOrDigit() }
        return ByteArray(hex.length / 2) { hex.substring(it * 2, it * 2 + 2).toInt(16).toByte() }
    }

    private val vectorTracking = Tracking(
        sampleTimeNs = 123456789012345L,
        qx = 0f, qy = 0.70710677f, qz = 0f, qw = 0.70710677f,
        wx = 0f, wy = 1.5f, wz = 0f,
        flags = Proto.TRACKING_VALID or Proto.TRACKING_GYRO_CALIBRATED,
        lastPresentedFrameIndex = 42,
        sampleRateHz = 400,
    )

    private inline fun <reified T : Message> roundTrip(m: T, seq: Int = 3): T {
        val bytes = encode(m, seq)
        val h = parseHeader(bytes)
        assertNotNull(h)
        assertEquals(m.type, h!!.type)
        assertEquals(seq, h.seq)
        assertEquals(bytes.size - Proto.HEADER_SIZE, h.payloadLen)
        val back = decodePayload(h.type, bytes, Proto.HEADER_SIZE, h.payloadLen)
        assertNotNull(back)
        return back as T
    }

    @Test
    fun trackingCoincideConElVectorNormativo() {
        val expected = vector("tracking_v1.hex")
        val bytes = encode(vectorTracking, 7)
        assertEquals(64, bytes.size)
        assertArrayEquals(expected, bytes)

        val fast = ByteArray(Proto.TRACKING_MESSAGE_SIZE)
        Tracking.encodeInto(fast, 7, 123456789012345L, 0f, 0.70710677f, 0f, 0.70710677f, 0f, 1.5f, 0f, 3, 42, 400)
        assertArrayEquals("la ruta rápida sin reservas debe producir los mismos bytes", expected, fast)

        val (h, m) = decodeDatagram(expected)!!
        assertEquals(MsgType.TRACKING, h.type)
        assertEquals(7, h.seq)
        assertEquals(vectorTracking, m)
    }

    @Test
    fun idaYVueltaDeTodosLosMensajes() {
        val id = Id128(ByteArray(16) { it.toByte() })
        val msgs: List<Message> = listOf(
            Discover(id, "Galaxy S24"),
            Announce(id, 47700, 47701, 47702, true, "PC-ROG"),
            Hello(
                id, Transport.WIFI, Proto.SENSOR_GYRO or Proto.SENSOR_ACCEL, "SM-S921U", "0.2.0", 2340, 1080, 425f, 427.5f, 416,
                listOf(120f, 80f, 60f),
                listOf(DecoderInfo(Codec.HEVC, "c2.qti.hevc.decoder.low_latency", true, true, listOf(DecoderMode(2560, 1440, 160)))),
                Id128(ByteArray(16) { 7 }),
            ),
            HelloAck(HelloResult.PAIRING_REQUIRED, 0x7EADBEEF, id, "PC", 4821),
            PairConfirm(true, id),
            StreamConfig(2, Codec.HEVC, 1, 2560, 1440, 90, 50000, EyeFov(0.9f, 0.8f, 0.85f, 0.85f), EyeFov(0.8f, 0.9f, 0.85f, 0.85f), 0.063f, 0.1f, 120),
            StreamConfigAck(2, 1, "modo no soportado"),
            PhoneStats(trackingRateHz = 415.9f, batteryTempC = 31.2f, batteryPercent = 88, thermalStatus = 1, charging = true),
            RequestKeyframe(77),
            Recenter(1),
            SetParam.ofNumber(Params.SENSITIVITY_YAW, 1.25),
            SetParam.ofBool(Params.INVERT_PITCH, true),
            SetParam.ofString(Params.TRACKING_SOURCE, "fusion"),
            Bye(3, "adiós"),
            Keepalive,
            ChannelBind(0x1234, Channel.VIDEO),
            ChannelBindAck(0x1234, Channel.TRACKING),
            vectorTracking,
            Ping(999, 5),
            Pong(999, 5, 1000, 1001),
        )
        for (m in msgs) assertEquals(m, roundTrip(m))
    }

    @Test
    fun streamDecoderReensamblaTrozos() {
        val stream = (0 until 5).flatMap { encode(vectorTracking.copy(sampleTimeNs = 100L + it), it).toList() }.toByteArray()
        val dec = StreamDecoder()
        var got = 0
        var off = 0
        while (off < stream.size) {
            val n = minOf(7, stream.size - off)
            dec.feed(stream, off, n)
            off += n
            while (true) {
                val (h, payload) = dec.next() ?: break
                val t = decodePayload(h.type, payload) as Tracking
                assertEquals(got, h.seq)
                assertEquals(100L + got, t.sampleTimeNs)
                got++
            }
        }
        assertEquals(5, got)
    }

    @Test
    fun rechazaMagicVersionYTruncados() {
        val bytes = encode(vectorTracking, 1)
        assertNull(parseHeader(bytes.copyOf().also { it[0] = 0 }))
        assertNull(parseHeader(bytes.copyOf().also { it[4] = 2 }))
        assertNull(decodePayload(MsgType.TRACKING, bytes, Proto.HEADER_SIZE, 20))
        assertNull(decodeDatagram(bytes, bytes.size - 1))
        val w = ByteWriter()
        writeHeader(w, MsgType.HELLO, 0, 0, 5000)
        val dec = StreamDecoder(1024)
        dec.feed(w.toByteArray())
        assertNull(dec.next())
        assertTrue(dec.failed)
    }

    @Test
    fun cadenasSeRecortanSinPartirUtf8() {
        val s = "ñ".repeat(200)
        val back = roundTrip(Bye(0, s))
        assertTrue(back.message.toByteArray().size <= Proto.MAX_STRING)
        assertEquals(s.substring(0, back.message.length), back.message)
    }

    @Test
    fun id128Hex() {
        val id = Id128(ByteArray(16) { (it * 17).toByte() })
        assertEquals(id, Id128.fromHex(id.toString()))
        assertNull(Id128.fromHex("zz"))
    }
}
