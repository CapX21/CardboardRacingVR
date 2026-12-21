package com.cardboardracing.vr.cardboard

import java.io.ByteArrayOutputStream
import java.util.Base64

/**
 * Parámetros físicos de un visor tipo Cardboard. Mismo significado y unidades (metros, grados) que el mensaje
 * DeviceParams del formato abierto de Google Cardboard (CardboardDevice.proto, Apache-2.0), para poder importar los
 * perfiles de visor de los códigos QR. Implementación propia: no se usa el SDK de Cardboard.
 */
data class ViewerParams(
    val vendor: String,
    val model: String,
    /** Distancia de la pantalla al centro óptico de las lentes. */
    val screenToLensDistance: Float,
    /** Distancia horizontal entre los centros ópticos de las lentes. */
    val interLensDistance: Float,
    /** Ángulos máximos visibles del ojo izquierdo: izquierda, derecha, abajo, arriba (grados). El derecho es el espejo. */
    val leftEyeFovAngles: FloatArray,
    val verticalAlignment: VerticalAlignment,
    /** Con alineación inferior/superior: distancia de la bandeja al centro de las lentes. */
    val trayToLensDistance: Float,
    /** Coeficientes Ki de p' = p (1 + K1 r² + K2 r⁴ + …), r en unidades tan-ángulo. */
    val distortionCoefficients: FloatArray,
) {
    enum class VerticalAlignment(val code: Int) { BOTTOM(0), CENTER(1), TOP(2); companion object { fun of(c: Int) = entries.firstOrNull { it.code == c } ?: BOTTOM } }

    override fun equals(other: Any?): Boolean = other is ViewerParams && vendor == other.vendor && model == other.model &&
        screenToLensDistance == other.screenToLensDistance && interLensDistance == other.interLensDistance &&
        leftEyeFovAngles.contentEquals(other.leftEyeFovAngles) && verticalAlignment == other.verticalAlignment &&
        trayToLensDistance == other.trayToLensDistance && distortionCoefficients.contentEquals(other.distortionCoefficients)

    override fun hashCode(): Int = model.hashCode() * 31 + distortionCoefficients.contentHashCode()

    /** Codificación protobuf de DeviceParams (la misma que llevan los QR de visores, campo "p" de la URL). */
    fun encode(): ByteArray {
        val out = ByteArrayOutputStream()
        fun varint(v: Long) { var x = v; while (x and 0x7F.inv().toLong() != 0L) { out.write(((x and 0x7F) or 0x80).toInt()); x = x ushr 7 }; out.write(x.toInt()) }
        fun key(field: Int, wire: Int) = varint(((field shl 3) or wire).toLong())
        fun f32(v: Float) { val b = java.lang.Float.floatToRawIntBits(v); for (i in 0 until 4) out.write((b ushr (8 * i)) and 0xFF) }
        fun str(field: Int, s: String) { val b = s.toByteArray(Charsets.UTF_8); key(field, 2); varint(b.size.toLong()); out.write(b) }
        fun packed(field: Int, v: FloatArray) { key(field, 2); varint(v.size * 4L); v.forEach { f32(it) } }
        str(1, vendor); str(2, model)
        key(3, 5); f32(screenToLensDistance)
        key(4, 5); f32(interLensDistance)
        packed(5, leftEyeFovAngles)
        key(6, 5); f32(trayToLensDistance)
        packed(7, distortionCoefficients)
        key(11, 0); varint(verticalAlignment.code.toLong())
        return out.toByteArray()
    }

    /** URL equivalente a la de un QR de visor. */
    fun toUrl(): String = "https://google.com/cardboard/cfg?p=" + Base64.getUrlEncoder().withoutPadding().encodeToString(encode())

    companion object {
        /**
         * Valores de referencia publicados para los visores originales (SDK de Cardboard). Sirven de punto de partida:
         * cada visor real debe calibrarse (pantalla de calibración) o importarse desde su QR.
         */
        val CARDBOARD_V1 = ViewerParams(
            "Google, Inc.", "Cardboard v1", 0.042f, 0.060f, floatArrayOf(40f, 40f, 40f, 40f),
            VerticalAlignment.BOTTOM, 0.035f, floatArrayOf(0.441f, 0.156f),
        )
        val CARDBOARD_V2 = ViewerParams(
            "Google, Inc.", "Cardboard I/O 2015", 0.039f, 0.0639f, floatArrayOf(60f, 60f, 60f, 60f),
            VerticalAlignment.BOTTOM, 0.035f, floatArrayOf(0.34f, 0.55f),
        )

        /** Decodifica DeviceParams (protobuf). Campos desconocidos se ignoran; null si el contenido no es válido. */
        fun decode(data: ByteArray): ViewerParams? {
            var vendor = ""; var model = ""; var s2l = 0f; var ild = 0f; var tray = 0.035f
            var fov = floatArrayOf(); var k = floatArrayOf(); var align = VerticalAlignment.BOTTOM
            var p = 0
            fun varint(): Long { var r = 0L; var shift = 0; while (true) { if (p >= data.size) throw IllegalArgumentException("varint"); val b = data[p++].toInt() and 0xFF; r = r or ((b and 0x7F).toLong() shl shift); if (b and 0x80 == 0) return r; shift += 7; if (shift > 63) throw IllegalArgumentException("varint") } }
            fun f32(): Float { if (p + 4 > data.size) throw IllegalArgumentException("f32"); var b = 0; for (i in 0 until 4) b = b or ((data[p + i].toInt() and 0xFF) shl (8 * i)); p += 4; return java.lang.Float.intBitsToFloat(b) }
            return try {
                while (p < data.size) {
                    val tag = varint().toInt()
                    val field = tag ushr 3
                    when (val wire = tag and 7) {
                        0 -> { val v = varint(); if (field == 11) align = VerticalAlignment.of(v.toInt()) }
                        5 -> { val v = f32(); when (field) { 3 -> s2l = v; 4 -> ild = v; 6 -> tray = v; 5 -> fov += v; 7 -> k += v } }
                        2 -> {
                            val len = varint().toInt()
                            if (len < 0 || p + len > data.size) return null
                            val end = p + len
                            when (field) {
                                1 -> vendor = String(data, p, len, Charsets.UTF_8)
                                2 -> model = String(data, p, len, Charsets.UTF_8)
                                5 -> { val l = mutableListOf<Float>(); while (p < end) l += f32(); fov = l.toFloatArray() }
                                7 -> { val l = mutableListOf<Float>(); while (p < end) l += f32(); k = l.toFloatArray() }
                            }
                            p = end
                        }
                        1 -> p += 8
                        else -> return null.also { require(wire in 0..5) }
                    }
                }
                if (s2l <= 0f || ild <= 0f) null
                else ViewerParams(vendor, model, s2l, ild, if (fov.size == 4) fov else floatArrayOf(50f, 50f, 50f, 50f), align, tray, k)
            } catch (_: IllegalArgumentException) {
                null
            }
        }

        /** Acepta "https://google.com/cardboard/cfg?p=…" (o solo el valor de p, en base64 URL-safe). */
        fun fromUrl(url: String): ViewerParams? {
            val p = url.substringAfter("p=", url).substringBefore('&').trim()
            val bytes = runCatching { Base64.getUrlDecoder().decode(p.padEnd((p.length + 3) / 4 * 4, '=')) }.getOrNull() ?: return null
            return decode(bytes)
        }
    }
}
