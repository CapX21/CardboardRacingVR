package com.cardboardracing.vr.video

import java.util.concurrent.atomic.AtomicInteger

/** Ventana de muestras (ms) con media y percentil 95; segura entre hilos. */
class Window(capacity: Int = 512) {
    private val buf = FloatArray(capacity)
    private var next = 0
    private var count = 0

    @Synchronized fun add(v: Float) {
        buf[next] = v
        next = (next + 1) % buf.size
        if (count < buf.size) count++
    }

    /** Media y p95 de lo acumulado desde la última llamada; null si no hubo muestras. Vacía la ventana. */
    @Synchronized fun drain(): Pair<Float, Float>? {
        if (count == 0) return null
        val v = FloatArray(count)
        val start = (next - count + buf.size) % buf.size
        for (i in 0 until count) v[i] = buf[(start + i) % buf.size]
        count = 0
        next = 0
        v.sort()
        val mean = v.average().toFloat()
        val p95 = v[((v.size - 1) * 0.95 + 0.5).toInt().coerceIn(0, v.size - 1)]
        return mean to p95
    }
}

/** Estadísticas de vídeo del teléfono. Se resumen una vez por segundo para PHONE_STATS / SET_PARAM y el HUD. */
class VideoStats {
    val recvMs = Window()
    val decodeMs = Window()
    val displayMs = Window()
    val poseToDisplayMs = Window()
    val releaseMs = Window()             // inicio en el PC → imagen entregada a la Surface
    val renderAfterReleaseMs = Window()  // entrega → instante que informa onFrameRendered (diagnóstico)
    val recoveryMs = Window(64)          // hueco detectado → IDR recibido
    private val received = AtomicInteger()
    private val decoded = AtomicInteger()
    private val presented = AtomicInteger()
    private val dropped = AtomicInteger()
    private var lastPresented = 0
    private var lastSummaryNs = 0L

    fun onReceived() { received.incrementAndGet() }
    fun onDecoded() { decoded.incrementAndGet() }
    fun onPresented() { presented.incrementAndGet() }
    fun onDropped() { dropped.incrementAndGet() }

    fun reset() {
        recvMs.drain(); decodeMs.drain(); displayMs.drain(); poseToDisplayMs.drain(); releaseMs.drain(); renderAfterReleaseMs.drain(); recoveryMs.drain()
        received.set(0); decoded.set(0); presented.set(0); dropped.set(0)
        lastPresented = 0
        lastSummaryNs = 0
    }

    data class Summary(
        val fps: Float, val received: Int, val decoded: Int, val presented: Int, val dropped: Int,
        val recv: Pair<Float, Float>?, val decode: Pair<Float, Float>?, val display: Pair<Float, Float>?, val pose: Pair<Float, Float>?,
        val release: Pair<Float, Float>? = null, val renderAfterRelease: Pair<Float, Float>? = null,
        val recovery: Pair<Float, Float>? = null,
    )

    @Volatile var last: Summary? = null
        private set

    /** Llamar una vez por segundo. */
    @Synchronized fun summarize(): Summary {
        val now = System.nanoTime()
        val p = presented.get()
        val secs = if (lastSummaryNs == 0L) 1.0 else (now - lastSummaryNs) / 1e9
        val fps = ((p - lastPresented) / secs).toFloat()
        lastPresented = p
        lastSummaryNs = now
        val s = Summary(
            fps, received.get(), decoded.get(), p, dropped.get(), recvMs.drain(), decodeMs.drain(), displayMs.drain(),
            poseToDisplayMs.drain(), releaseMs.drain(), renderAfterReleaseMs.drain(), recoveryMs.drain(),
        )
        last = s
        android.util.Log.i(
            "CRVR-video",
            "fps %.0f | recibido %s | decod %s | entregado %s | render-entrega %s | pose %s | descartados %d | recuperación %s".format(
                java.util.Locale.ROOT, fps, f(s.recv), f(s.decode), f(s.release), f(s.renderAfterRelease), f(s.pose), s.dropped, f(s.recovery),
            ),
        )
        return s
    }

    private fun f(p: Pair<Float, Float>?) = if (p == null) "—" else "%.1f/%.1f".format(java.util.Locale.ROOT, p.first, p.second)
}
