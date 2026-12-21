package com.cardboardracing.vr.protocol

/** Utilidades para access units H.264/HEVC en formato Annex-B (espejo de windows/video-encoder/.../annexb.h). */
object AnnexB {
    /** Una NAL: [offset] apunta al código de inicio, [dataOffset] al primer byte de la cabecera NAL. */
    data class Nal(val offset: Int, val dataOffset: Int, val size: Int, val type: Int)

    fun nalType(codec: Int, firstByte: Int): Int =
        if (codec == Codec.H264) firstByte and 0x1F else (firstByte ushr 1) and 0x3F

    fun split(codec: Int, data: ByteArray, offset: Int, length: Int): List<Nal> {
        val end = offset + length
        val out = ArrayList<Nal>(8)
        fun findStart(from: Int): Pair<Int, Int> {
            var i = from
            while (i + 3 <= end) {
                if (data[i].toInt() == 0 && data[i + 1].toInt() == 0) {
                    if (data[i + 2].toInt() == 1) return i to 3
                    if (i + 4 <= end && data[i + 2].toInt() == 0 && data[i + 3].toInt() == 1) return i to 4
                }
                i++
            }
            return end to 0
        }
        var (pos, len) = findStart(offset)
        while (pos < end) {
            val dataOff = pos + len
            val (next, nextLen) = findStart(dataOff)
            val type = if (dataOff < end) nalType(codec, data[dataOff].toInt() and 0xFF) else 0
            out += Nal(pos, dataOff, next - pos, type)
            pos = next
            len = nextLen
        }
        return out
    }

    fun isParameterSet(codec: Int, type: Int): Boolean =
        if (codec == Codec.H264) type == 7 || type == 8 else type in 32..34

    fun isIdr(codec: Int, type: Int): Boolean = if (codec == Codec.H264) type == 5 else type in 16..21

    /**
     * Datos de configuración del códec para MediaFormat a partir de un IDR con parámetros:
     * HEVC → una entrada (csd-0 = VPS+SPS+PPS); H.264 → dos (csd-0 = SPS, csd-1 = PPS). Cada una con su código de inicio.
     * Lista vacía si el access unit no trae parámetros.
     */
    fun codecConfig(codec: Int, data: ByteArray, offset: Int, length: Int): List<ByteArray> {
        val nals = split(codec, data, offset, length).filter { isParameterSet(codec, it.type) }
        if (nals.isEmpty()) return emptyList()
        if (codec == Codec.H264) {
            val sps = nals.firstOrNull { it.type == 7 } ?: return emptyList()
            val pps = nals.firstOrNull { it.type == 8 } ?: return emptyList()
            return listOf(data.copyOfRange(sps.offset, sps.offset + sps.size), data.copyOfRange(pps.offset, pps.offset + pps.size))
        }
        val total = nals.sumOf { it.size }
        val csd = ByteArray(total)
        var p = 0
        for (n in nals) {
            System.arraycopy(data, n.offset, csd, p, n.size)
            p += n.size
        }
        return listOf(csd)
    }
}
