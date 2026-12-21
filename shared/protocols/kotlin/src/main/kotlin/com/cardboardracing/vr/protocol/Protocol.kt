// Cardboard Racing VR — protocolo v1 (implementación Kotlin). Especificación: shared/protocols/PROTOCOL.md.
// Espejo de shared/protocols/cpp/crvr/protocol.h; ambos se prueban contra tests/protocol-vectors.
package com.cardboardracing.vr.protocol

import java.nio.charset.StandardCharsets

object Proto {
    const val MAGIC: Int = 0x52565243 // bytes "CRVR"
    const val VERSION: Int = 1
    const val HEADER_SIZE = 16
    const val MAX_UDP_DATAGRAM = 1400
    const val MAX_CONTROL_PAYLOAD = 64 * 1024
    const val MAX_VIDEO_PAYLOAD = 8 * 1024 * 1024
    const val MAX_STRING = 255
    const val TRACKING_PAYLOAD_SIZE = 48
    const val TRACKING_MESSAGE_SIZE = HEADER_SIZE + TRACKING_PAYLOAD_SIZE

    const val PORT_CONTROL = 47700
    const val PORT_TRACKING = 47701
    const val PORT_VIDEO = 47702
    const val PORT_DISCOVERY = 47710

    // Hello.sensorFlags
    const val SENSOR_GYRO = 1 shl 0
    const val SENSOR_ACCEL = 1 shl 1
    const val SENSOR_MAG = 1 shl 2
    const val SENSOR_GAME_ROTATION_VECTOR = 1 shl 3
    const val SENSOR_ROTATION_VECTOR = 1 shl 4

    // Tracking.flags
    const val TRACKING_VALID = 1 shl 0
    const val TRACKING_GYRO_CALIBRATED = 1 shl 1
    const val TRACKING_SOURCE_SHIFT = 2
    const val TRACKING_RECENTERED = 1 shl 4
}

/** Claves de SET_PARAM (PROTOCOL.md §6). El teléfono es la autoridad y devuelve el valor aplicado. */
object Params {
    const val TRACKING_SOURCE = "tracking.source" // gameRotationVector | fusion | fusionMag
    const val SENSITIVITY_YAW = "tracking.sensitivityYaw"
    const val SENSITIVITY_PITCH = "tracking.sensitivityPitch"
    const val SENSITIVITY_ROLL = "tracking.sensitivityRoll"
    const val INVERT_YAW = "tracking.invertYaw"
    const val INVERT_PITCH = "tracking.invertPitch"
    const val INVERT_ROLL = "tracking.invertRoll"
    const val SMOOTHING = "tracking.smoothing"
    const val CALIBRATE = "tracking.calibrate"
    const val CALIBRATED = "tracking.calibrated"
    // Diagnóstico (teléfono → PC, 1 Hz): retardo medio y máximo sensor → app en ms.
    const val STATS_SENSOR_DELAY_MS = "stats.sensorDelayMs"
    const val STATS_SENSOR_DELAY_MAX_MS = "stats.sensorDelayMaxMs"
    // Vídeo (teléfono → PC, 1 Hz; ms). "Inicio" = comienzo del frame en el PC (poseTargetTimeNs del patrón). −1 = sin datos.
    const val STATS_VIDEO_FPS = "stats.video.fps"
    const val STATS_VIDEO_RECV_MS = "stats.video.recvMs"
    const val STATS_VIDEO_RECV_P95_MS = "stats.video.recvP95Ms"
    const val STATS_VIDEO_DECODE_MS = "stats.video.decodeMs"
    const val STATS_VIDEO_DECODE_P95_MS = "stats.video.decodeP95Ms"
    const val STATS_VIDEO_DISPLAY_MS = "stats.video.displayMs"
    const val STATS_VIDEO_DISPLAY_P95_MS = "stats.video.displayP95Ms"
    const val STATS_VIDEO_POSE_MS = "stats.video.poseToDisplayMs"
    const val STATS_VIDEO_POSE_P95_MS = "stats.video.poseToDisplayP95Ms"
    const val STATS_VIDEO_DROPPED = "stats.video.dropped"
    const val STATS_VIDEO_RECOVERY_MS = "stats.video.recoveryMs"
    // Visor (Fase 4, teléfono → PC al conectar y al cambiar): FOV visible del ojo izquierdo en grados (el derecho es el
    // espejo: izquierda↔derecha), nombre del perfil y si se reproyecta.
    const val VIEWER_NAME = "viewer.name"
    const val VIEWER_FOV_LEFT = "viewer.fovLeftDeg"
    const val VIEWER_FOV_RIGHT = "viewer.fovRightDeg"
    const val VIEWER_FOV_DOWN = "viewer.fovDownDeg"
    const val VIEWER_FOV_UP = "viewer.fovUpDeg"
    const val VIEWER_REPROJECTION = "viewer.reprojection"
    // Calibración del visor (ambos sentidos; el teléfono es la autoridad y devuelve el valor aplicado).
    const val VIEWER_PROFILE = "viewer.profile"               // v1 | v2 | flat | custom | url:<perfil Cardboard>
    const val VIEWER_INTER_LENS_MM = "viewer.interLensMm"     // 50–80
    const val VIEWER_SCREEN_TO_LENS_MM = "viewer.screenToLensMm" // 25–60
    const val VIEWER_TRAY_TO_LENS_MM = "viewer.trayToLensMm"  // 15–60
    const val VIEWER_K1 = "viewer.k1"                         // −0,5–1,5
    const val VIEWER_K2 = "viewer.k2"                         // −0,5–1,5
    const val VIEWER_CALIBRATION = "viewer.calibration"       // bool: rejilla de calibración visible
    const val VIEWER_CALIB_STEP = "viewer.calibStep"          // 0 rejilla · 1 lentes · 2 altura · 3 distorsión · 4 escala (fija en el mundo)
    // Pantalla (Fase 4, teléfono → PC, 1 Hz)
    const val STATS_DISPLAY_FPS = "stats.display.fps"
    const val STATS_DISPLAY_POSE_MS = "stats.display.poseToPresentMs"        // muestra de tracking usada → presentación prevista
    const val STATS_DISPLAY_POSE_P95_MS = "stats.display.poseToPresentP95Ms"
    const val STATS_DISPLAY_PC_MS = "stats.display.pcToPresentMs"            // inicio del frame en el PC → 1ª presentación prevista
    const val STATS_DISPLAY_PC_P95_MS = "stats.display.pcToPresentP95Ms"
    const val STATS_DISPLAY_RENDER_MS = "stats.display.renderMs"             // render del visor por refresco
    const val STATS_VIDEO_DECODER = "stats.video.decoder"
    // Realidad aumentada (PC → teléfono)
    const val AR_CAMERAS = "ar.cameras"   // 0 principal y ultra (6DoF, campo amplio) · 1 solo la principal (6DoF) · 2 solo la ultra (campo amplio, sin posición)
    const val AR_DEPTH = "ar.depth"       // bool: relieve del fondo (con las dos cámaras)
    const val STATS_AR = "stats.ar"                                          // estado de la realidad aumentada (texto)
}

/** Cabecera de 48 bytes que precede al bitstream de cada frame (PROTOCOL.md §8). */
data class VideoFrameHeader(
    val poseSampleTimeNs: Long,
    val poseTargetTimeNs: Long,
    val frameIndex: Int,
    val bitstreamSize: Int,
    val qx: Float, val qy: Float, val qz: Float, val qw: Float,
    val pcLatencyUs: Int,
    val codec: Int,
    val frameFlags: Int,
) {
    val isIdr get() = frameFlags and FLAG_IDR != 0
    val hasParameterSets get() = frameFlags and FLAG_PARAMETER_SETS != 0
    val isTestPattern get() = frameFlags and FLAG_TEST_PATTERN != 0

    fun write(w: ByteWriter) {
        w.u64(poseSampleTimeNs); w.u64(poseTargetTimeNs); w.u32(frameIndex); w.u32(bitstreamSize)
        w.f32(qx); w.f32(qy); w.f32(qz); w.f32(qw); w.u32(pcLatencyUs); w.u8(codec); w.u8(frameFlags); w.u16(0)
    }

    companion object {
        const val SIZE = 48
        const val FLAG_IDR = 1
        const val FLAG_PARAMETER_SETS = 2
        const val FLAG_TEST_PATTERN = 4

        fun read(data: ByteArray, offset: Int): VideoFrameHeader? {
            val r = ByteReader(data, offset, SIZE)
            val h = VideoFrameHeader(
                r.u64(), r.u64(), r.u32(), r.u32(), r.f32(), r.f32(), r.f32(), r.f32(), r.u32(), r.u8(), r.u8(),
            )
            r.u16()
            return if (r.ok) h else null
        }
    }
}

enum class MsgType(val code: Int) {
    DISCOVER(0x01), ANNOUNCE(0x02),
    HELLO(0x10), HELLO_ACK(0x11), PAIR_CONFIRM(0x12), STREAM_CONFIG(0x13), STREAM_CONFIG_ACK(0x14),
    PHONE_STATS(0x15), REQUEST_KEYFRAME(0x16), RECENTER(0x17), SET_PARAM(0x18), BYE(0x19), KEEPALIVE(0x1A),
    CHANNEL_BIND(0x1B), CHANNEL_BIND_ACK(0x1C),
    TRACKING(0x20), PING(0x30), PONG(0x31), VIDEO_FRAME(0x40), VIDEO_FRAGMENT(0x41);

    companion object {
        private val byCode = entries.associateBy { it.code }
        fun of(code: Int): MsgType? = byCode[code]
    }
}

object Transport { const val USB_ADB = 1; const val WIFI = 2; const val USB_TETHER = 3 }
object Codec { const val H264 = 1; const val HEVC = 2; const val AV1 = 3 }
object Channel { const val TRACKING = 1; const val VIDEO = 2 }
object HelloResult { const val ACCEPTED = 0; const val PAIRING_REQUIRED = 1; const val VERSION_MISMATCH = 2; const val BUSY = 3; const val DENIED = 4 }

/** Identificador de 128 bits con igualdad por contenido. */
class Id128(bytes: ByteArray = ByteArray(16)) {
    val bytes: ByteArray = bytes.copyOf(16)
    val isZero: Boolean get() = bytes.all { it == 0.toByte() }
    override fun equals(other: Any?) = other is Id128 && bytes.contentEquals(other.bytes)
    override fun hashCode() = bytes.contentHashCode()
    override fun toString() = bytes.joinToString("") { "%02x".format(it) }

    companion object {
        fun fromHex(hex: String): Id128? {
            if (hex.length != 32) return null
            return runCatching { Id128(ByteArray(16) { hex.substring(it * 2, it * 2 + 2).toInt(16).toByte() }) }.getOrNull()
        }
    }
}

// ------------------------------------------------------------------------------------------------
// Serialización little-endian
// ------------------------------------------------------------------------------------------------
class ByteWriter(initialCapacity: Int = 128) {
    private var buf = ByteArray(initialCapacity)
    var size = 0
        private set

    private fun ensure(n: Int) {
        if (size + n > buf.size) buf = buf.copyOf(maxOf(buf.size * 2, size + n))
    }

    fun u8(v: Int) { ensure(1); buf[size++] = v.toByte() }
    fun u16(v: Int) { ensure(2); buf[size++] = v.toByte(); buf[size++] = (v ushr 8).toByte() }
    fun u32(v: Int) { ensure(4); for (i in 0 until 4) buf[size++] = (v ushr (8 * i)).toByte() }
    fun u64(v: Long) { ensure(8); for (i in 0 until 8) buf[size++] = (v ushr (8 * i)).toByte() }
    fun f32(v: Float) = u32(java.lang.Float.floatToRawIntBits(v))
    fun f64(v: Double) = u64(java.lang.Double.doubleToRawLongBits(v))
    fun bytes(b: ByteArray, off: Int = 0, len: Int = b.size) { ensure(len); System.arraycopy(b, off, buf, size, len); size += len }
    fun id(v: Id128) = bytes(v.bytes)

    /** u16 longitud + UTF-8; máximo 255 bytes sin partir caracteres multibyte. */
    fun str(s: String) {
        val utf8 = s.toByteArray(StandardCharsets.UTF_8)
        var n = minOf(utf8.size, Proto.MAX_STRING)
        if (n < utf8.size) while (n > 0 && (utf8[n].toInt() and 0xC0) == 0x80) n--
        u16(n)
        bytes(utf8, 0, n)
    }

    fun patchU32(offset: Int, v: Int) { for (i in 0 until 4) buf[offset + i] = (v ushr (8 * i)).toByte() }
    fun toByteArray(): ByteArray = buf.copyOf(size)
}

class ByteReader(private val data: ByteArray, private var pos: Int = 0, length: Int = data.size - pos) {
    private val end = pos + length
    var ok = true
        private set
    val remaining: Int get() = if (ok) end - pos else 0

    private fun need(n: Int): Boolean {
        if (!ok || end - pos < n) { ok = false; return false }
        return true
    }

    fun u8(): Int = if (need(1)) data[pos++].toInt() and 0xFF else 0
    fun u16(): Int {
        if (!need(2)) return 0
        val v = (data[pos].toInt() and 0xFF) or ((data[pos + 1].toInt() and 0xFF) shl 8)
        pos += 2
        return v
    }
    fun u32(): Int {
        if (!need(4)) return 0
        var v = 0
        for (i in 0 until 4) v = v or ((data[pos + i].toInt() and 0xFF) shl (8 * i))
        pos += 4
        return v
    }
    fun u64(): Long {
        if (!need(8)) return 0
        var v = 0L
        for (i in 0 until 8) v = v or ((data[pos + i].toLong() and 0xFF) shl (8 * i))
        pos += 8
        return v
    }
    fun f32(): Float = java.lang.Float.intBitsToFloat(u32())
    fun f64(): Double = java.lang.Double.longBitsToDouble(u64())
    fun id(): Id128 {
        if (!need(16)) return Id128()
        val b = data.copyOfRange(pos, pos + 16)
        pos += 16
        return Id128(b)
    }
    fun str(): String {
        val n = u16()
        if (n > Proto.MAX_STRING || !need(n)) { ok = false; return "" }
        val s = String(data, pos, n, StandardCharsets.UTF_8)
        pos += n
        return s
    }
}

// ------------------------------------------------------------------------------------------------
// Cabecera y mensajes
// ------------------------------------------------------------------------------------------------
data class Header(val type: MsgType, val flags: Int, val seq: Int, val payloadLen: Int)

fun writeHeader(w: ByteWriter, type: MsgType, flags: Int, seq: Int, payloadLen: Int) {
    w.u32(Proto.MAGIC); w.u8(Proto.VERSION); w.u8(type.code); w.u16(flags); w.u32(seq); w.u32(payloadLen)
}

/** Valida magic y versión; null si no es un mensaje v1 o el tipo es desconocido. */
fun parseHeader(data: ByteArray, offset: Int = 0, length: Int = data.size - offset): Header? {
    if (length < Proto.HEADER_SIZE) return null
    val r = ByteReader(data, offset, Proto.HEADER_SIZE)
    if (r.u32() != Proto.MAGIC) return null
    if (r.u8() != Proto.VERSION) return null
    val type = MsgType.of(r.u8()) ?: return null
    val flags = r.u16()
    val seq = r.u32()
    val len = r.u32()
    if (len < 0) return null
    return Header(type, flags, seq, len)
}

sealed interface Message {
    val type: MsgType
    fun write(w: ByteWriter)
}

fun encode(m: Message, seq: Int, flags: Int = 0): ByteArray {
    val w = ByteWriter(Proto.HEADER_SIZE + 64)
    writeHeader(w, m.type, flags, seq, 0)
    m.write(w)
    w.patchU32(12, w.size - Proto.HEADER_SIZE)
    return w.toByteArray()
}

data class Discover(val deviceId: Id128, val deviceName: String, val protocolVersion: Int = Proto.VERSION) : Message {
    override val type get() = MsgType.DISCOVER
    override fun write(w: ByteWriter) { w.u16(protocolVersion); w.id(deviceId); w.str(deviceName) }
    companion object { fun read(r: ByteReader) = Discover(protocolVersion = r.u16(), deviceId = r.id(), deviceName = r.str()) }
}

data class Announce(
    val hostId: Id128, val controlPort: Int, val trackingPort: Int, val videoPort: Int,
    val pairingRequired: Boolean, val hostName: String, val protocolVersion: Int = Proto.VERSION,
) : Message {
    override val type get() = MsgType.ANNOUNCE
    override fun write(w: ByteWriter) {
        w.u16(protocolVersion); w.id(hostId); w.u16(controlPort); w.u16(trackingPort); w.u16(videoPort)
        w.u8(if (pairingRequired) 1 else 0); w.str(hostName)
    }
    companion object {
        fun read(r: ByteReader): Announce {
            val v = r.u16(); val id = r.id(); val c = r.u16(); val t = r.u16(); val vp = r.u16(); val p = r.u8() != 0; val n = r.str()
            return Announce(id, c, t, vp, p, n, v)
        }
    }
}

data class DecoderMode(val width: Int, val height: Int, val maxFps: Int)
data class DecoderInfo(val codec: Int, val name: String, val hardware: Boolean, val lowLatency: Boolean, val modes: List<DecoderMode>)

data class Hello(
    val deviceId: Id128,
    val transport: Int,
    val sensorFlags: Int,
    val deviceModel: String,
    val appVersion: String,
    val displayWidthPx: Int,
    val displayHeightPx: Int,
    val xdpi: Float,
    val ydpi: Float,
    val maxSensorRateHz: Int,
    val refreshRates: List<Float>,
    val decoders: List<DecoderInfo>,
    val pairingToken: Id128 = Id128(),
    val protocolVersion: Int = Proto.VERSION,
) : Message {
    override val type get() = MsgType.HELLO
    override fun write(w: ByteWriter) {
        w.u16(protocolVersion); w.id(deviceId); w.u8(transport); w.u8(sensorFlags)
        w.str(deviceModel); w.str(appVersion); w.u16(displayWidthPx); w.u16(displayHeightPx)
        w.f32(xdpi); w.f32(ydpi); w.u16(maxSensorRateHz)
        val rates = refreshRates.take(255)
        w.u8(rates.size); rates.forEach { w.f32(it) }
        val decs = decoders.take(255)
        w.u8(decs.size)
        for (d in decs) {
            w.u8(d.codec); w.str(d.name); w.u8(if (d.hardware) 1 else 0); w.u8(if (d.lowLatency) 1 else 0)
            val modes = d.modes.take(255)
            w.u8(modes.size)
            modes.forEach { w.u16(it.width); w.u16(it.height); w.u16(it.maxFps) }
        }
        w.id(pairingToken)
    }
    companion object {
        fun read(r: ByteReader): Hello {
            val version = r.u16(); val id = r.id(); val transport = r.u8(); val sensors = r.u8()
            val model = r.str(); val app = r.str(); val dw = r.u16(); val dh = r.u16()
            val xdpi = r.f32(); val ydpi = r.f32(); val maxRate = r.u16()
            val rates = List(r.u8()) { r.f32() }
            val decoders = List(r.u8()) {
                val codec = r.u8(); val name = r.str(); val hw = r.u8() != 0; val ll = r.u8() != 0
                DecoderInfo(codec, name, hw, ll, List(r.u8()) { DecoderMode(r.u16(), r.u16(), r.u16()) })
            }
            val token = r.id()
            return Hello(id, transport, sensors, model, app, dw, dh, xdpi, ydpi, maxRate, rates, decoders, token, version)
        }
    }
}

data class HelloAck(
    val result: Int, val sessionId: Int, val hostId: Id128, val hostName: String, val pairingCode: Int,
    val protocolVersion: Int = Proto.VERSION,
) : Message {
    override val type get() = MsgType.HELLO_ACK
    override fun write(w: ByteWriter) { w.u16(protocolVersion); w.u8(result); w.u32(sessionId); w.id(hostId); w.str(hostName); w.u16(pairingCode) }
    companion object {
        fun read(r: ByteReader): HelloAck {
            val v = r.u16(); val res = r.u8(); val sid = r.u32(); val id = r.id(); val name = r.str(); val code = r.u16()
            return HelloAck(res, sid, id, name, code, v)
        }
    }
}

data class PairConfirm(val accepted: Boolean, val pairingToken: Id128) : Message {
    override val type get() = MsgType.PAIR_CONFIRM
    override fun write(w: ByteWriter) { w.u8(if (accepted) 1 else 0); w.id(pairingToken) }
    companion object { fun read(r: ByteReader) = PairConfirm(r.u8() != 0, r.id()) }
}

data class EyeFov(val left: Float, val right: Float, val up: Float, val down: Float)

data class StreamConfig(
    val configId: Int, val codec: Int, val videoTransport: Int, val streamWidth: Int, val streamHeight: Int,
    val fps: Int, val bitrateKbps: Int, val leftEye: EyeFov, val rightEye: EyeFov, val ipdMeters: Float,
    val overscan: Float, val displayHz: Int,
    /**
     * 0 = estéreo side-by-side; 1 = escritorio plano mono (el teléfono compone la realidad aumentada); 2 = escritorio
     * plano mono fijo delante de los ojos (visor de dron). En 1 y 2, [leftEye] lleva la geometría de la pantalla.
     */
    val layout: Int = 0,
) : Message {
    override val type get() = MsgType.STREAM_CONFIG
    override fun write(w: ByteWriter) {
        w.u32(configId); w.u8(codec); w.u8(videoTransport); w.u16(streamWidth); w.u16(streamHeight); w.u16(fps); w.u32(bitrateKbps)
        for (e in listOf(leftEye, rightEye)) { w.f32(e.left); w.f32(e.right); w.f32(e.up); w.f32(e.down) }
        w.f32(ipdMeters); w.f32(overscan); w.u16(displayHz); w.u16(layout)
    }
    companion object {
        const val LAYOUT_STEREO = 0
        const val LAYOUT_AR = 1
        const val LAYOUT_FIXED = 2

        fun read(r: ByteReader): StreamConfig {
            val id = r.u32(); val codec = r.u8(); val vt = r.u8(); val sw = r.u16(); val sh = r.u16(); val fps = r.u16(); val br = r.u32()
            val l = EyeFov(r.f32(), r.f32(), r.f32(), r.f32()); val rr = EyeFov(r.f32(), r.f32(), r.f32(), r.f32())
            val ipd = r.f32(); val os = r.f32(); val hz = r.u16(); val layout = r.u16()
            return StreamConfig(id, codec, vt, sw, sh, fps, br, l, rr, ipd, os, hz, layout)
        }
    }
}

data class StreamConfigAck(val configId: Int, val result: Int, val message: String) : Message {
    override val type get() = MsgType.STREAM_CONFIG_ACK
    override fun write(w: ByteWriter) { w.u32(configId); w.u8(result); w.str(message) }
    companion object { fun read(r: ByteReader) = StreamConfigAck(r.u32(), r.u8(), r.str()) }
}

data class PhoneStats(
    val framesReceived: Int = 0, val framesDecoded: Int = 0, val framesPresented: Int = 0, val framesDropped: Int = 0,
    val displayFrames: Int = 0, val decodeMsAvg: Float = 0f, val decodeMsP95: Float = 0f,
    val motionToPhotonMsAvg: Float = 0f, val motionToPhotonMsP95: Float = 0f, val trackingRateHz: Float = 0f,
    val packetsLost: Int = 0, val batteryTempC: Float = 0f, val batteryPercent: Int = 0, val thermalStatus: Int = 0,
    val charging: Boolean = false,
) : Message {
    override val type get() = MsgType.PHONE_STATS
    override fun write(w: ByteWriter) {
        w.u32(framesReceived); w.u32(framesDecoded); w.u32(framesPresented); w.u32(framesDropped); w.u32(displayFrames)
        w.f32(decodeMsAvg); w.f32(decodeMsP95); w.f32(motionToPhotonMsAvg); w.f32(motionToPhotonMsP95); w.f32(trackingRateHz)
        w.u32(packetsLost); w.f32(batteryTempC); w.u8(batteryPercent); w.u8(thermalStatus); w.u8(if (charging) 1 else 0); w.u8(0)
    }
    companion object {
        fun read(r: ByteReader): PhoneStats {
            val a = r.u32(); val b = r.u32(); val c = r.u32(); val d = r.u32(); val e = r.u32()
            val f = r.f32(); val g = r.f32(); val h = r.f32(); val i = r.f32(); val j = r.f32()
            val k = r.u32(); val l = r.f32(); val m = r.u8(); val n = r.u8(); val o = r.u8() != 0; r.u8()
            return PhoneStats(a, b, c, d, e, f, g, h, i, j, k, l, m, n, o)
        }
    }
}

data class RequestKeyframe(val lastGoodFrameIndex: Int) : Message {
    override val type get() = MsgType.REQUEST_KEYFRAME
    override fun write(w: ByteWriter) = w.u32(lastGoodFrameIndex)
    companion object { fun read(r: ByteReader) = RequestKeyframe(r.u32()) }
}

data class Recenter(val mode: Int) : Message {
    override val type get() = MsgType.RECENTER
    override fun write(w: ByteWriter) = w.u8(mode)
    companion object { fun read(r: ByteReader) = Recenter(r.u8()) }
}

data class SetParam(val key: String, val valueType: Int, val number: Double = 0.0, val text: String = "", val flag: Boolean = false) : Message {
    override val type get() = MsgType.SET_PARAM
    override fun write(w: ByteWriter) {
        w.str(key); w.u8(valueType)
        when (valueType) {
            NUMBER -> w.f64(number)
            STRING -> w.str(text)
            BOOL -> w.u8(if (flag) 1 else 0)
        }
    }
    companion object {
        const val NUMBER = 0
        const val STRING = 1
        const val BOOL = 2
        fun ofNumber(key: String, v: Double) = SetParam(key, NUMBER, number = v)
        fun ofString(key: String, v: String) = SetParam(key, STRING, text = v)
        fun ofBool(key: String, v: Boolean) = SetParam(key, BOOL, flag = v)
        fun read(r: ByteReader): SetParam {
            val key = r.str()
            return when (val t = r.u8()) {
                NUMBER -> SetParam(key, t, number = r.f64())
                STRING -> SetParam(key, t, text = r.str())
                BOOL -> SetParam(key, t, flag = r.u8() != 0)
                else -> SetParam(key, t)
            }
        }
    }
}

data class Bye(val reason: Int, val message: String) : Message {
    override val type get() = MsgType.BYE
    override fun write(w: ByteWriter) { w.u8(reason); w.str(message) }
    companion object { fun read(r: ByteReader) = Bye(r.u8(), r.str()) }
}

data object Keepalive : Message {
    override val type get() = MsgType.KEEPALIVE
    override fun write(w: ByteWriter) {}
}

data class ChannelBind(val sessionId: Int, val channel: Int) : Message {
    override val type get() = MsgType.CHANNEL_BIND
    override fun write(w: ByteWriter) { w.u32(sessionId); w.u8(channel) }
    companion object { fun read(r: ByteReader) = ChannelBind(r.u32(), r.u8()) }
}

data class ChannelBindAck(val sessionId: Int, val channel: Int) : Message {
    override val type get() = MsgType.CHANNEL_BIND_ACK
    override fun write(w: ByteWriter) { w.u32(sessionId); w.u8(channel) }
    companion object { fun read(r: ByteReader) = ChannelBindAck(r.u32(), r.u8()) }
}

data class Tracking(
    val sampleTimeNs: Long,
    val qx: Float, val qy: Float, val qz: Float, val qw: Float,
    val wx: Float, val wy: Float, val wz: Float,
    val flags: Int,
    val lastPresentedFrameIndex: Int,
    val sampleRateHz: Int,
) : Message {
    override val type get() = MsgType.TRACKING
    override fun write(w: ByteWriter) {
        w.u64(sampleTimeNs); w.f32(qx); w.f32(qy); w.f32(qz); w.f32(qw); w.f32(wx); w.f32(wy); w.f32(wz)
        w.u32(flags); w.u32(lastPresentedFrameIndex); w.u16(sampleRateHz); w.u16(0)
    }
    companion object {
        fun read(r: ByteReader): Tracking {
            val t = r.u64(); val qx = r.f32(); val qy = r.f32(); val qz = r.f32(); val qw = r.f32()
            val wx = r.f32(); val wy = r.f32(); val wz = r.f32(); val f = r.u32(); val lp = r.u32(); val hz = r.u16(); r.u16()
            return Tracking(t, qx, qy, qz, qw, wx, wy, wz, f, lp, hz)
        }

        /** Codifica un TRACKING completo en [dst] (64 bytes) sin reservar memoria: es la ruta caliente a ~400 Hz. */
        fun encodeInto(
            dst: ByteArray, seq: Int, sampleTimeNs: Long,
            qx: Float, qy: Float, qz: Float, qw: Float, wx: Float, wy: Float, wz: Float,
            flags: Int, lastPresentedFrameIndex: Int, sampleRateHz: Int,
        ) {
            require(dst.size >= Proto.TRACKING_MESSAGE_SIZE)
            var p = 0
            fun put32(v: Int) { for (i in 0 until 4) dst[p++] = (v ushr (8 * i)).toByte() }
            fun put16(v: Int) { dst[p++] = v.toByte(); dst[p++] = (v ushr 8).toByte() }
            put32(Proto.MAGIC); dst[p++] = Proto.VERSION.toByte(); dst[p++] = MsgType.TRACKING.code.toByte(); put16(0)
            put32(seq); put32(Proto.TRACKING_PAYLOAD_SIZE)
            for (i in 0 until 8) dst[p++] = (sampleTimeNs ushr (8 * i)).toByte()
            for (f in floatArrayOf(qx, qy, qz, qw, wx, wy, wz)) put32(java.lang.Float.floatToRawIntBits(f))
            put32(flags); put32(lastPresentedFrameIndex); put16(sampleRateHz); put16(0)
        }
    }
}

data class Ping(val t0: Long, val pingId: Int) : Message {
    override val type get() = MsgType.PING
    override fun write(w: ByteWriter) { w.u64(t0); w.u32(pingId) }
    companion object { fun read(r: ByteReader) = Ping(r.u64(), r.u32()) }
}

data class Pong(val t0: Long, val pingId: Int, val t1: Long, val t2: Long) : Message {
    override val type get() = MsgType.PONG
    override fun write(w: ByteWriter) { w.u64(t0); w.u32(pingId); w.u64(t1); w.u64(t2) }
    companion object { fun read(r: ByteReader) = Pong(r.u64(), r.u32(), r.u64(), r.u64()) }
}

/** Decodifica el payload de un mensaje (sin cabecera). null si está truncado o el tipo no se decodifica aquí. */
fun decodePayload(type: MsgType, data: ByteArray, offset: Int = 0, length: Int = data.size - offset): Message? {
    val r = ByteReader(data, offset, length)
    val m: Message = when (type) {
        MsgType.DISCOVER -> Discover.read(r)
        MsgType.ANNOUNCE -> Announce.read(r)
        MsgType.HELLO -> Hello.read(r)
        MsgType.HELLO_ACK -> HelloAck.read(r)
        MsgType.PAIR_CONFIRM -> PairConfirm.read(r)
        MsgType.STREAM_CONFIG -> StreamConfig.read(r)
        MsgType.STREAM_CONFIG_ACK -> StreamConfigAck.read(r)
        MsgType.PHONE_STATS -> PhoneStats.read(r)
        MsgType.REQUEST_KEYFRAME -> RequestKeyframe.read(r)
        MsgType.RECENTER -> Recenter.read(r)
        MsgType.SET_PARAM -> SetParam.read(r)
        MsgType.BYE -> Bye.read(r)
        MsgType.KEEPALIVE -> Keepalive
        MsgType.CHANNEL_BIND -> ChannelBind.read(r)
        MsgType.CHANNEL_BIND_ACK -> ChannelBindAck.read(r)
        MsgType.TRACKING -> Tracking.read(r)
        MsgType.PING -> Ping.read(r)
        MsgType.PONG -> Pong.read(r)
        MsgType.VIDEO_FRAME, MsgType.VIDEO_FRAGMENT -> return null // Fase 3
    }
    return if (r.ok) m else null
}

/** Decodifica un datagrama UDP completo (cabecera + payload con longitud exacta). */
fun decodeDatagram(data: ByteArray, length: Int = data.size): Pair<Header, Message>? {
    val h = parseHeader(data, 0, length) ?: return null
    if (length != Proto.HEADER_SIZE + h.payloadLen) return null
    val m = decodePayload(h.type, data, Proto.HEADER_SIZE, h.payloadLen) ?: return null
    return h to m
}

/** Reensambla mensajes de un flujo TCP. */
class StreamDecoder(private val maxPayload: Int = Proto.MAX_CONTROL_PAYLOAD) {
    private var buf = ByteArray(4096)
    private var start = 0
    private var end = 0
    var failed = false
        private set

    fun feed(data: ByteArray, offset: Int = 0, length: Int = data.size - offset) {
        if (start > 0 && start == end) { start = 0; end = 0 }
        if (end + length > buf.size) {
            val used = end - start
            val newBuf = if (used + length > buf.size) ByteArray(maxOf(buf.size * 2, used + length)) else buf
            System.arraycopy(buf, start, newBuf, 0, used)
            buf = newBuf; start = 0; end = used
        }
        System.arraycopy(data, offset, buf, end, length)
        end += length
    }

    /** Siguiente mensaje completo (cabecera + payload copiado), o null si faltan datos o hay error. */
    fun next(): Pair<Header, ByteArray>? {
        if (failed || end - start < Proto.HEADER_SIZE) return null
        val h = parseHeader(buf, start, end - start)
        if (h == null || h.payloadLen > maxPayload) { failed = true; return null }
        if (end - start < Proto.HEADER_SIZE + h.payloadLen) return null
        val payload = buf.copyOfRange(start + Proto.HEADER_SIZE, start + Proto.HEADER_SIZE + h.payloadLen)
        start += Proto.HEADER_SIZE + h.payloadLen
        return h to payload
    }
}
