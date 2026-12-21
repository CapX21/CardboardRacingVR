package com.cardboardracing.vr.video

import android.media.MediaCodec
import android.media.MediaCodecInfo
import android.media.MediaCodecList
import android.media.MediaFormat
import android.os.Handler
import android.os.HandlerThread
import android.os.Process
import android.util.Log
import android.view.Surface
import com.cardboardracing.vr.protocol.AnnexB
import com.cardboardracing.vr.protocol.Codec
import com.cardboardracing.vr.protocol.StreamConfig
import com.cardboardracing.vr.protocol.VideoFrameHeader
import java.nio.ByteBuffer

/**
 * Decodificador de vídeo de baja latencia (Fase 3) con MediaCodec en modo síncrono:
 *  - la entrada se encola desde el hilo de red en cuanto llega cada frame completo;
 *  - un hilo de salida libera cada imagen decodificada hacia la Surface sin esperar (render inmediato);
 *  - OnFrameRenderedListener da el instante real en que el frame se mostró, para medir la latencia.
 * Se configura con el primer IDR (los parámetros del códec van en csd-0/csd-1).
 * En el S24 (Snapdragon) se elige el decodificador "…low_latency" de Qualcomm y se activa su modo de baja latencia.
 */
class VideoDecoder(private val stats: VideoStats, private val onNeedKeyframe: (lastGoodFrame: Int) -> Unit) {

    private val lock = Any()
    @Volatile private var surface: Surface? = null
    private var config: StreamConfig? = null
    private var codec: MediaCodec? = null
    private var outputThread: Thread? = null
    private var renderThread: HandlerThread? = null
    @Volatile private var running = false
    private var waitingForIdr = true
    private var lastGoodFrame = 0
    private var lastQueuedFrame = -1
    private var gapDetectedNs = 0L
    private var lastKeyframeRequestNs = 0L
    @Volatile var decoderName: String = ""
        private set

    /** Datos de cada frame en vuelo, indexados por frameIndex (pts = frameIndex). */
    private class Timing { var frame = -1; var pcStart = 0L; var poseSample = 0L; var received = 0L; var queued = 0L; var decoded = 0L; var released = 0L; val q = FloatArray(4) }
    private val timings = Array(256) { Timing() }

    fun setSurface(s: Surface?) {
        synchronized(lock) {
            if (s === surface) return
            surface = s
            // Cambiar de Surface exige reconfigurar: se espera al próximo IDR.
            releaseCodecLocked()
        }
        if (s != null) requestKeyframe(force = true)
    }

    /** Nueva configuración de stream. Devuelve null si se acepta o el motivo del rechazo. */
    fun configure(cfg: StreamConfig): String? {
        val mime = mimeOf(cfg.codec) ?: return "códec ${cfg.codec} no soportado"
        if (pickDecoder(mime, cfg.streamWidth, cfg.streamHeight) == null && MediaCodecList(MediaCodecList.REGULAR_CODECS).findDecoderForFormat(
                MediaFormat.createVideoFormat(mime, cfg.streamWidth, cfg.streamHeight),
            ) == null
        ) return "no hay decodificador para $mime ${cfg.streamWidth}x${cfg.streamHeight}"
        synchronized(lock) {
            config = cfg
            releaseCodecLocked()
        }
        stats.reset()
        return null
    }

    /** Orientación de render y tiempos (pcStart, poseSample) de un frame reciente; false si ya no está en el anillo. */
    fun frameInfo(frameIndex: Int, q: FloatArray, times: LongArray): Boolean {
        val t = timings[frameIndex and 0xFF]
        if (t.frame != frameIndex) return false
        q[0] = t.q[0]; q[1] = t.q[1]; q[2] = t.q[2]; q[3] = t.q[3]
        times[0] = t.pcStart
        times[1] = t.poseSample
        return true
    }

    fun stop() {
        synchronized(lock) {
            config = null
            releaseCodecLocked()
        }
    }

    /** Llamado desde el hilo de red con un frame completo. [data] solo es válido durante la llamada. */
    fun onFrame(h: VideoFrameHeader, data: ByteArray, offset: Int, length: Int, receivedNs: Long) {
        stats.onReceived()
        synchronized(lock) {
            val cfg = config ?: return
            if (codec == null) {
                if (!h.isIdr || surface == null) {
                    stats.onDropped()
                    requestKeyframeLocked()
                    return
                }
                if (!createCodecLocked(cfg, data, offset, length)) {
                    stats.onDropped()
                    return
                }
            }
            // Un hueco en la numeración significa que falta un frame del que dependen los siguientes: se descarta
            // todo hasta el próximo IDR (mejor congelar un instante que mostrar imagen corrupta).
            if (!h.isIdr && !waitingForIdr && lastQueuedFrame >= 0 && h.frameIndex != lastQueuedFrame + 1) {
                Log.w(TAG, "Falta el frame ${lastQueuedFrame + 1} (llegó ${h.frameIndex}): se pide un IDR")
                waitingForIdr = true
                gapDetectedNs = System.nanoTime()
                requestKeyframeLocked(force = true)
            }
            if (waitingForIdr && !h.isIdr) {
                stats.onDropped()
                requestKeyframeLocked()
                return
            }
            if (h.isIdr && gapDetectedNs != 0L) {
                stats.recoveryMs.add((System.nanoTime() - gapDetectedNs) / 1e6f)
                gapDetectedNs = 0L
            }
            val c = codec ?: return
            val idx = try {
                c.dequeueInputBuffer(4_000)
            } catch (e: IllegalStateException) {
                Log.w(TAG, "dequeueInputBuffer: ${e.message}")
                releaseCodecLocked()
                return
            }
            if (idx < 0) {
                // Decodificador saturado: el frame se pierde y los siguientes dependen de él.
                stats.onDropped()
                waitingForIdr = true
                requestKeyframeLocked()
                return
            }
            val buf: ByteBuffer = c.getInputBuffer(idx) ?: return
            buf.clear()
            if (buf.capacity() < length) {
                stats.onDropped()
                c.queueInputBuffer(idx, 0, 0, 0, 0)
                waitingForIdr = true
                requestKeyframeLocked()
                return
            }
            buf.put(data, offset, length)
            val t = timings[h.frameIndex and 0xFF]
            t.frame = h.frameIndex
            t.pcStart = h.poseTargetTimeNs
            t.poseSample = h.poseSampleTimeNs
            t.q[0] = h.qx; t.q[1] = h.qy; t.q[2] = h.qz; t.q[3] = h.qw
            t.received = receivedNs
            t.queued = System.nanoTime()
            t.decoded = 0
            val flags = if (h.isIdr) MediaCodec.BUFFER_FLAG_KEY_FRAME else 0
            c.queueInputBuffer(idx, 0, length, h.frameIndex.toLong() and 0xFFFFFFFFL, flags)
            if (h.isIdr) waitingForIdr = false
            lastGoodFrame = h.frameIndex
            lastQueuedFrame = h.frameIndex
            if (t.pcStart > 0) stats.recvMs.add((receivedNs - t.pcStart) / 1e6f)
        }
    }

    // ------------------------------------------------------------------------------------------
    private fun mimeOf(c: Int) = when (c) {
        Codec.HEVC -> MediaFormat.MIMETYPE_VIDEO_HEVC
        Codec.H264 -> MediaFormat.MIMETYPE_VIDEO_AVC
        Codec.AV1 -> MediaFormat.MIMETYPE_VIDEO_AV1
        else -> null
    }

    /** Prefiere un decodificador por hardware con FEATURE_LowLatency (en el S24: c2.qti.*.decoder.low_latency). */
    private fun pickDecoder(mime: String, w: Int, h: Int): String? {
        val infos = MediaCodecList(MediaCodecList.REGULAR_CODECS).codecInfos.filter { info ->
            !info.isEncoder && info.isHardwareAccelerated && !info.name.contains("secure") &&
                info.supportedTypes.any { it.equals(mime, ignoreCase = true) } &&
                runCatching { info.getCapabilitiesForType(mime).videoCapabilities?.isSizeSupported(w, h) == true }.getOrDefault(false)
        }
        val low = infos.firstOrNull {
            runCatching { it.getCapabilitiesForType(mime).isFeatureSupported(MediaCodecInfo.CodecCapabilities.FEATURE_LowLatency) }.getOrDefault(false)
        }
        return (low ?: infos.firstOrNull())?.name
    }

    private fun createCodecLocked(cfg: StreamConfig, data: ByteArray, offset: Int, length: Int): Boolean {
        val mime = mimeOf(cfg.codec) ?: return false
        val s = surface ?: return false
        val csd = AnnexB.codecConfig(cfg.codec, data, offset, length)
        if (csd.isEmpty()) {
            Log.w(TAG, "El IDR no trae parámetros del códec")
            requestKeyframeLocked()
            return false
        }
        val name = pickDecoder(mime, cfg.streamWidth, cfg.streamHeight)
        fun format(vendorKeys: Boolean): MediaFormat = MediaFormat.createVideoFormat(mime, cfg.streamWidth, cfg.streamHeight).apply {
            csd.forEachIndexed { i, b -> setByteBuffer("csd-$i", ByteBuffer.wrap(b)) }
            setInteger(MediaFormat.KEY_MAX_INPUT_SIZE, 4 * 1024 * 1024)
            setInteger(MediaFormat.KEY_LOW_LATENCY, 1)
            setInteger(MediaFormat.KEY_PRIORITY, 0) // tiempo real
            if (vendorKeys) {
                setInteger(MediaFormat.KEY_OPERATING_RATE, Short.MAX_VALUE.toInt())
                setInteger("vendor.qti-ext-dec-low-latency.enable", 1) // Qualcomm
                setInteger("vendor.qti-ext-dec-picture-order.enable", 0)
            }
        }
        for (vendorKeys in listOf(true, false)) {
            val c = try {
                if (name != null) MediaCodec.createByCodecName(name) else MediaCodec.createDecoderByType(mime)
            } catch (e: Exception) {
                Log.e(TAG, "No se pudo crear el decodificador: ${e.message}")
                return false
            }
            try {
                c.configure(format(vendorKeys), s, null, 0)
                val rt = HandlerThread("crvr-video-render", Process.THREAD_PRIORITY_DISPLAY).apply { start() }
                c.start()
                codec = c
                renderThread = rt
                decoderName = c.name + if (vendorKeys) "" else " (sin claves de fabricante)"
                waitingForIdr = true
                running = true
                outputThread = Thread({ outputLoop(c) }, "crvr-video-out").apply { priority = Thread.MAX_PRIORITY; start() }
                Log.i(TAG, "Decodificador $decoderName configurado: ${cfg.streamWidth}x${cfg.streamHeight} @ ${cfg.fps} fps")
                return true
            } catch (e: Exception) {
                Log.w(TAG, "configure(${if (vendorKeys) "con" else "sin"} claves de fabricante) falló: ${e.message}")
                runCatching { c.release() }
            }
        }
        return false
    }

    private fun outputLoop(c: MediaCodec) {
        Process.setThreadPriority(Process.THREAD_PRIORITY_URGENT_DISPLAY)
        val info = MediaCodec.BufferInfo()
        while (running) {
            val idx = try {
                c.dequeueOutputBuffer(info, 10_000)
            } catch (e: IllegalStateException) {
                break
            }
            if (idx < 0) continue
            val now = System.nanoTime()
            val t = timings[(info.presentationTimeUs.toInt()) and 0xFF]
            if (t.frame == info.presentationTimeUs.toInt()) {
                t.decoded = now
                stats.decodeMs.add((now - t.queued) / 1e6f)
            }
            try {
                // render=true: la SurfaceTexture recibe el pts (= frameIndex) como timestamp, y así el renderer sabe
                // qué frame (y con qué orientación) está mostrando. La presentación la decide el renderer.
                val rel = System.nanoTime()
                if (t.frame == info.presentationTimeUs.toInt()) {
                    t.released = rel
                    if (t.pcStart > 0) stats.releaseMs.add((rel - t.pcStart) / 1e6f)
                    if (t.poseSample > 0) stats.poseToDisplayMs.add((rel - t.poseSample) / 1e6f)
                    stats.onPresented()
                }
                c.releaseOutputBuffer(idx, true)
                stats.onDecoded()
            } catch (e: IllegalStateException) {
                break
            }
        }
    }

    private fun onRendered(pts: Long, nanoTime: Long) {
        val t = timings[pts.toInt() and 0xFF]
        if (t.frame != pts.toInt()) return
        stats.onPresented()
        if (t.released > 0) stats.renderAfterReleaseMs.add((nanoTime - t.released) / 1e6f)
        if (t.pcStart > 0) stats.displayMs.add((nanoTime - t.pcStart) / 1e6f)
        if (t.poseSample > 0) stats.poseToDisplayMs.add((nanoTime - t.poseSample) / 1e6f)
    }

    private fun requestKeyframe(force: Boolean = false) {
        synchronized(lock) { requestKeyframeLocked(force) }
    }

    private fun requestKeyframeLocked(force: Boolean = false) {
        val now = System.nanoTime()
        if (!force && now - lastKeyframeRequestNs < 100_000_000L) return
        lastKeyframeRequestNs = now
        onNeedKeyframe(lastGoodFrame)
    }

    private fun releaseCodecLocked() {
        running = false
        val c = codec
        codec = null
        outputThread?.let { runCatching { it.join(200) } }
        outputThread = null
        if (c != null) {
            runCatching { c.stop() }
            runCatching { c.release() }
        }
        renderThread?.quitSafely()
        renderThread = null
        waitingForIdr = true
        lastQueuedFrame = -1
        gapDetectedNs = 0L
    }

    companion object {
        const val TAG = "CRVR-video"
    }
}
