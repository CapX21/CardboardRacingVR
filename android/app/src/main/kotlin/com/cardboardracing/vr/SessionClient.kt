package com.cardboardracing.vr

import android.net.ConnectivityManager
import android.net.NetworkCapabilities
import android.util.Log
import com.cardboardracing.vr.protocol.Announce
import com.cardboardracing.vr.protocol.Bye
import com.cardboardracing.vr.protocol.Channel
import com.cardboardracing.vr.protocol.ChannelBind
import com.cardboardracing.vr.protocol.Discover
import com.cardboardracing.vr.protocol.Hello
import com.cardboardracing.vr.protocol.HelloAck
import com.cardboardracing.vr.protocol.HelloResult
import com.cardboardracing.vr.protocol.Keepalive
import com.cardboardracing.vr.protocol.Message
import com.cardboardracing.vr.protocol.MsgType
import com.cardboardracing.vr.protocol.PairConfirm
import com.cardboardracing.vr.protocol.PhoneStats
import com.cardboardracing.vr.protocol.Ping
import com.cardboardracing.vr.protocol.Pong
import com.cardboardracing.vr.protocol.Proto
import com.cardboardracing.vr.protocol.Recenter
import com.cardboardracing.vr.protocol.SetParam
import com.cardboardracing.vr.protocol.RequestKeyframe
import com.cardboardracing.vr.protocol.StreamConfig
import com.cardboardracing.vr.protocol.StreamConfigAck
import com.cardboardracing.vr.protocol.StreamDecoder
import com.cardboardracing.vr.protocol.Tracking
import com.cardboardracing.vr.protocol.Transport
import com.cardboardracing.vr.protocol.VideoFrameHeader
import com.cardboardracing.vr.protocol.parseHeader
import java.io.DataInputStream
import com.cardboardracing.vr.protocol.decodeDatagram
import com.cardboardracing.vr.protocol.decodePayload
import com.cardboardracing.vr.protocol.encode
import com.cardboardracing.vr.tracking.TrackingSample
import java.io.IOException
import java.io.InputStream
import java.io.OutputStream
import java.net.DatagramPacket
import java.net.DatagramSocket
import java.net.Inet4Address
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.Socket
import java.net.SocketTimeoutException
import java.util.concurrent.Executors
import java.util.concurrent.ScheduledExecutorService
import java.util.concurrent.ScheduledFuture
import java.util.concurrent.TimeUnit
import kotlin.math.min

/**
 * Cliente de sesión del teléfono (PROTOCOL.md §5). El teléfono es el cliente:
 *  - USB: conecta a 127.0.0.1 (el PC prepara "adb reverse"); tracking por TCP.
 *  - Wi-Fi: descubre el PC por broadcast UDP o usa la IP manual; tracking por UDP.
 * Reconecta solo, con espera 0,5 → 1 → 2 → 5 s.
 */
class SessionClient(
    private val connectivity: ConnectivityManager,
    private val settings: AppSettings,
    private val helloFactory: (transport: Int) -> Hello,
    private val statsFactory: () -> PhoneStats,
    private val listener: Listener,
) {
    enum class State { IDLE, SEARCHING, CONNECTING, PAIRING, CONNECTED, WAITING_RETRY }

    interface Listener {
        fun onState(state: State, detail: String)
        fun onPairingCode(code: Int)
        fun onParam(p: SetParam)
        fun onRecenter(mode: Int)
        fun onConnected()
        /** STREAM_CONFIG del PC (hilo de red). Devuelve null si se acepta o el motivo del rechazo. */
        fun onStreamConfig(cfg: StreamConfig): String?
        /** Frame de vídeo completo (hilo de vídeo). [data] solo es válido durante la llamada. */
        fun onVideoFrame(h: VideoFrameHeader, data: ByteArray, offset: Int, length: Int, receivedNs: Long)
        /** El canal de vídeo se cerró (fin de sesión o error). */
        fun onVideoClosed()
    }

    private data class Target(val host: InetAddress, val controlPort: Int, val trackingPort: Int, val name: String)

    @Volatile var state = State.IDLE
        private set
    @Volatile var detail = ""
        private set
    @Volatile var hostName = ""
        private set
    @Volatile var rttMs = -1f
        private set
    @Volatile var trackingBound = false
        private set
    @Volatile var trackingSent = 0L
        private set
    @Volatile var transport = Transport.USB_ADB
        private set

    @Volatile private var running = false
    // Cada start() abre una generación nueva: un hilo de una sesión anterior nunca toca los sockets de la actual.
    @Volatile private var generation = 0
    private fun alive(gen: Int) = running && gen == generation
    private var sessionThread: Thread? = null
    private var executor: ScheduledExecutorService? = null
    private var periodic: ScheduledFuture<*>? = null

    private val controlLock = Any()
    @Volatile private var control: Socket? = null
    private var controlOut: OutputStream? = null
    private var controlSeq = 0

    private val trackLock = Any()
    @Volatile private var trackTcp: Socket? = null
    private var trackOut: OutputStream? = null
    @Volatile private var trackUdp: DatagramSocket? = null
    private var trackSeq = 0
    private val trackBuf = ByteArray(Proto.TRACKING_MESSAGE_SIZE)
    private val trackPacket = DatagramPacket(trackBuf, trackBuf.size)
    private var trackReader: Thread? = null
    @Volatile private var sessionId = 0
    private var pingId = 0

    private val videoLock = Any()
    @Volatile private var videoSock: Socket? = null
    @Volatile var videoBound = false
        private set
    @Volatile var videoFrames = 0L
        private set
    @Volatile var videoBytes = 0L
        private set

    fun start(transport: Int, manualHost: String) {
        stop()
        this.transport = transport
        val gen = ++generation
        running = true
        executor = Executors.newSingleThreadScheduledExecutor { r -> Thread(r, "crvr-envio").apply { isDaemon = true } }
        sessionThread = Thread({ loop(gen, manualHost.trim()) }, "crvr-sesion").apply { start() }
    }

    fun stop() {
        running = false
        generation++
        val ex = executor
        executor = null
        if (ex != null) {
            // La despedida sale por el hilo de envío (la red no puede usarse desde el hilo de UI).
            if (state == State.CONNECTED) ex.execute { runCatching { sendControl(Bye(0, "el teléfono se desconecta")) } }
            ex.execute { closeAll() }
            ex.shutdown()
            runCatching { ex.awaitTermination(500, TimeUnit.MILLISECONDS) }
        }
        closeAll()
        sessionThread?.interrupt()
        sessionThread = null
        setState(State.IDLE, "")
    }

    val isRunning: Boolean get() = running

    /** Envía un ajuste al PC (seguro desde el hilo de UI). */
    fun sendParam(p: SetParam) {
        executor?.execute { runCatching { sendControl(p) } }
    }

    fun sendRecenterNotice(mode: Int) {
        executor?.execute { runCatching { sendControl(Recenter(mode)) } }
    }

    /** Pide un IDR al PC (seguro desde cualquier hilo; el PC limita a uno cada 100 ms). */
    fun sendRequestKeyframe(lastGoodFrame: Int) {
        if (state != State.CONNECTED) return
        executor?.execute { runCatching { sendControl(RequestKeyframe(lastGoodFrame)) } }
    }

    /** Llamado desde el hilo de sensores (~200–416 Hz). Sin reservas de memoria. */
    fun sendTracking(s: TrackingSample) {
        if (state != State.CONNECTED || !trackingBound) return
        var flags = Proto.TRACKING_VALID or (s.source.code shl Proto.TRACKING_SOURCE_SHIFT)
        if (s.gyroCalibrated) flags = flags or Proto.TRACKING_GYRO_CALIBRATED
        if (s.recentered) flags = flags or Proto.TRACKING_RECENTERED
        synchronized(trackLock) {
            Tracking.encodeInto(
                trackBuf, trackSeq++, s.sampleTimeNs,
                s.orientation.x, s.orientation.y, s.orientation.z, s.orientation.w,
                s.angularVelocity.x, s.angularVelocity.y, s.angularVelocity.z,
                flags, 0, s.rateHz,
            )
            try {
                val out = trackOut
                if (out != null) out.write(trackBuf) else trackUdp?.send(trackPacket)
                trackingSent++
            } catch (e: IOException) {
                // El hilo de sesión detectará la caída por el canal de control.
            }
        }
    }

    // ------------------------------------------------------------------------------------------
    private fun setState(s: State, d: String) {
        state = s
        detail = d
        listener.onState(s, d)
    }

    private fun loop(gen: Int, manualHost: String) {
        var backoff = 500L
        while (alive(gen)) {
            var error = ""
            try {
                val target = resolveTarget(gen, manualHost)
                if (target != null) {
                    runSession(gen, target)
                    backoff = 500
                }
            } catch (e: Exception) {
                error = e.message ?: e.javaClass.simpleName
                if (alive(gen)) Log.w(TAG, "Sesión: $error")
            } finally {
                if (gen == generation) closeAll()
            }
            if (!alive(gen)) break
            setState(State.WAITING_RETRY, "Reintento en ${"%.1f".format(backoff / 1000f)} s${if (error.isNotEmpty()) " · $error" else ""}")
            try {
                Thread.sleep(backoff)
            } catch (_: InterruptedException) {
                break
            }
            backoff = min(backoff * 2, 5000L)
        }
    }

    private fun resolveTarget(gen: Int, manualHost: String): Target? {
        if (transport == Transport.USB_ADB) {
            return Target(InetAddress.getByName("127.0.0.1"), Proto.PORT_CONTROL, Proto.PORT_TRACKING, "PC (USB)")
        }
        if (manualHost.isNotEmpty()) {
            return Target(InetAddress.getByName(manualHost), Proto.PORT_CONTROL, Proto.PORT_TRACKING, manualHost)
        }
        return discover(gen)
    }

    /** Broadcast DISCOVER cada segundo hasta recibir un ANNOUNCE. */
    private fun discover(gen: Int): Target? {
        setState(State.SEARCHING, "Buscando el PC en la red Wi-Fi…")
        DatagramSocket().use { sock ->
            sock.broadcast = true
            sock.soTimeout = 1000
            val discover = encode(Discover(settings.deviceId, android.os.Build.MODEL), 0)
            val rx = ByteArray(1500)
            while (alive(gen)) {
                for (addr in broadcastAddresses()) {
                    runCatching { sock.send(DatagramPacket(discover, discover.size, addr, Proto.PORT_DISCOVERY)) }
                }
                try {
                    val pkt = DatagramPacket(rx, rx.size)
                    sock.receive(pkt)
                    val (h, m) = decodeDatagram(rx, pkt.length) ?: continue
                    if (h.type == MsgType.ANNOUNCE && m is Announce) {
                        Log.i(TAG, "PC encontrado: ${m.hostName} en ${pkt.address.hostAddress}")
                        return Target(pkt.address, m.controlPort, m.trackingPort, m.hostName)
                    }
                } catch (_: SocketTimeoutException) {
                }
            }
        }
        return null
    }

    private fun broadcastAddresses(): List<InetAddress> {
        val out = mutableListOf<InetAddress>(InetAddress.getByName("255.255.255.255"))
        runCatching {
            for (net in listOfNotNull(connectivity.activeNetwork)) {
                val caps = connectivity.getNetworkCapabilities(net) ?: continue
                if (!caps.hasTransport(NetworkCapabilities.TRANSPORT_WIFI) && !caps.hasTransport(NetworkCapabilities.TRANSPORT_ETHERNET)) continue
                val lp = connectivity.getLinkProperties(net) ?: continue
                for (la in lp.linkAddresses) {
                    val a = la.address as? Inet4Address ?: continue
                    val ip = a.address
                    val prefix = la.prefixLength
                    val mask = if (prefix == 0) 0 else (-1 shl (32 - prefix))
                    val ipInt = ((ip[0].toInt() and 0xFF) shl 24) or ((ip[1].toInt() and 0xFF) shl 16) or ((ip[2].toInt() and 0xFF) shl 8) or (ip[3].toInt() and 0xFF)
                    val bc = ipInt or mask.inv()
                    out += InetAddress.getByAddress(byteArrayOf((bc ushr 24).toByte(), (bc ushr 16).toByte(), (bc ushr 8).toByte(), bc.toByte()))
                }
            }
        }
        return out.distinct()
    }

    private fun runSession(gen: Int, target: Target) {
        setState(State.CONNECTING, "Conectando con ${target.name} (${target.host.hostAddress}:${target.controlPort})…")
        val s = Socket()
        s.tcpNoDelay = true
        s.connect(InetSocketAddress(target.host, target.controlPort), 3000)
        s.soTimeout = 3500 // el PC envía KEEPALIVE cada segundo
        synchronized(controlLock) {
            control = s
            controlOut = s.getOutputStream()
            controlSeq = 0
        }
        sendControl(helloFactory(transport))
        val input = s.getInputStream()
        val dec = StreamDecoder()
        val buf = ByteArray(16 * 1024)
        while (alive(gen)) {
            val n = input.read(buf)
            if (n < 0) throw IOException("el PC cerró la conexión")
            val recvT = System.nanoTime()
            dec.feed(buf, 0, n)
            while (true) {
                val (h, payload) = dec.next() ?: break
                val m = decodePayload(h.type, payload) ?: continue
                handleControl(m, target, recvT)
            }
            if (dec.failed) throw IOException("datos de control no válidos")
        }
    }

    private fun handleControl(m: Message, target: Target, recvT: Long) {
        when (m) {
            is HelloAck -> when (m.result) {
                HelloResult.ACCEPTED -> {
                    sessionId = m.sessionId
                    hostName = m.hostName
                    onAccepted(target)
                }
                HelloResult.PAIRING_REQUIRED -> {
                    sessionId = m.sessionId
                    hostName = m.hostName
                    setState(State.PAIRING, "Confirma el código en ${m.hostName}")
                    listener.onPairingCode(m.pairingCode)
                }
                HelloResult.BUSY -> throw IOException("el PC ya tiene otro teléfono conectado")
                HelloResult.VERSION_MISMATCH -> throw IOException("versión de protocolo incompatible con el PC")
                else -> throw IOException("el PC rechazó la conexión")
            }
            is PairConfirm -> {
                if (!m.accepted) throw IOException("emparejamiento rechazado en el PC")
                settings.pairingToken = m.pairingToken
                onAccepted(target)
            }
            is Recenter -> listener.onRecenter(m.mode)
            is StreamConfig -> {
                val error = listener.onStreamConfig(m)
                Log.i(TAG, "STREAM_CONFIG ${m.configId}: ${m.streamWidth}x${m.streamHeight} @ ${m.fps} fps, ${m.bitrateKbps} kbps → ${error ?: "aceptado"}")
                sendControl(StreamConfigAck(m.configId, if (error == null) 0 else 1, error ?: "ok"))
            }
            is SetParam -> listener.onParam(m)
            is Ping -> sendControl(Pong(m.t0, m.pingId, recvT, System.nanoTime()))
            is Bye -> throw IOException("el PC cerró la sesión: ${m.message}")
            else -> Unit // KEEPALIVE y otros
        }
    }

    private fun onAccepted(target: Target) {
        openTrackingChannel(target)
        // Vídeo por TCP en ambos modos. En Wi-Fi el PC escucha en todas las interfaces; si la red se atasca, el host
        // descarta frames (envío no bloqueante) y el teléfono pide un IDR al detectar el hueco.
        openVideoChannel(target)
        periodic = executor?.scheduleAtFixedRate({
            runCatching {
                sendControl(Keepalive)
                sendControl(statsFactory())
                sendTrackingMessage(Ping(System.nanoTime(), ++pingId))
            }
        }, 0, 1, TimeUnit.SECONDS)
        val channel = if (transport == Transport.USB_ADB) "TCP" else "UDP"
        setState(State.CONNECTED, "$hostName · tracking por $channel · vídeo por TCP")
        listener.onConnected()
    }

    private fun openTrackingChannel(target: Target) {
        trackingBound = false
        if (transport == Transport.USB_ADB) {
            val t = Socket()
            t.tcpNoDelay = true
            t.connect(InetSocketAddress(target.host, target.trackingPort), 3000)
            synchronized(trackLock) {
                trackTcp = t
                trackOut = t.getOutputStream()
                trackSeq = 0
            }
            sendTrackingMessage(ChannelBind(sessionId, Channel.TRACKING))
            trackReader = Thread({ readTrackingTcp(t.getInputStream()) }, "crvr-tracking-rx").apply { isDaemon = true; start() }
        } else {
            val u = DatagramSocket()
            u.connect(target.host, target.trackingPort)
            u.soTimeout = 500
            synchronized(trackLock) {
                trackUdp = u
                trackOut = null
                trackSeq = 0
                trackPacket.address = target.host
                trackPacket.port = target.trackingPort
            }
            sendTrackingMessage(ChannelBind(sessionId, Channel.TRACKING))
            trackReader = Thread({ readTrackingUdp(u) }, "crvr-tracking-rx").apply { isDaemon = true; start() }
        }
    }

    private fun openVideoChannel(target: Target) {
        val v = Socket()
        v.tcpNoDelay = true
        v.receiveBufferSize = 4 * 1024 * 1024
        v.connect(InetSocketAddress(target.host, Proto.PORT_VIDEO), 3000)
        synchronized(videoLock) { videoSock = v }
        videoBound = false
        videoFrames = 0
        videoBytes = 0
        val out = v.getOutputStream()
        out.write(encode(ChannelBind(sessionId, Channel.VIDEO), 0))
        out.flush()
        Thread({ readVideo(v) }, "crvr-video-rx").apply {
            isDaemon = true
            priority = Thread.MAX_PRIORITY
            start()
        }
    }

    /** Lee VIDEO_FRAME sin copias intermedias: cabecera de 16 bytes y payload directamente en un búfer reutilizable. */
    private fun readVideo(sock: Socket) {
        android.os.Process.setThreadPriority(android.os.Process.THREAD_PRIORITY_URGENT_DISPLAY)
        val input = DataInputStream(sock.getInputStream().buffered(256 * 1024))
        val head = ByteArray(Proto.HEADER_SIZE)
        var payload = ByteArray(512 * 1024)
        try {
            while (running && !sock.isClosed) {
                input.readFully(head)
                val h = parseHeader(head) ?: throw IOException("cabecera de vídeo no válida")
                if (h.payloadLen > Proto.MAX_VIDEO_PAYLOAD) throw IOException("frame demasiado grande: ${h.payloadLen}")
                if (payload.size < h.payloadLen) payload = ByteArray(h.payloadLen + h.payloadLen / 2)
                input.readFully(payload, 0, h.payloadLen)
                val t = System.nanoTime()
                when (h.type) {
                    MsgType.CHANNEL_BIND_ACK -> {
                        videoBound = true
                        Log.i(TAG, "Canal de vídeo enlazado")
                    }
                    MsgType.VIDEO_FRAME -> {
                        val vh = VideoFrameHeader.read(payload, 0) ?: continue
                        val len = minOf(vh.bitstreamSize, h.payloadLen - VideoFrameHeader.SIZE)
                        videoFrames++
                        videoBytes += h.payloadLen
                        listener.onVideoFrame(vh, payload, VideoFrameHeader.SIZE, len, t)
                    }
                    else -> Unit
                }
            }
        } catch (e: IOException) {
            if (running) Log.i(TAG, "Canal de vídeo cerrado: ${e.message}")
        } finally {
            // Solo si este socket sigue siendo el actual: un hilo de una sesión anterior no debe apagar el stream nuevo.
            if (videoSock === sock || videoSock == null) {
                videoBound = false
                listener.onVideoClosed()
            }
        }
    }

    private fun handleTrackingMessage(m: Message, recvT: Long) {
        when (m) {
            is com.cardboardracing.vr.protocol.ChannelBindAck -> {
                trackingBound = true
                Log.i(TAG, "Canal de tracking enlazado")
            }
            is Ping -> sendTrackingMessage(Pong(m.t0, m.pingId, recvT, System.nanoTime()))
            is Pong -> rttMs = ((recvT - m.t0) - (m.t2 - m.t1)) / 1e6f
            else -> Unit
        }
    }

    private fun readTrackingTcp(input: InputStream) {
        val dec = StreamDecoder()
        val buf = ByteArray(4096)
        try {
            while (running) {
                val n = input.read(buf)
                if (n < 0) break
                val t = System.nanoTime()
                dec.feed(buf, 0, n)
                while (true) {
                    val (h, p) = dec.next() ?: break
                    decodePayload(h.type, p)?.let { handleTrackingMessage(it, t) }
                }
            }
        } catch (_: IOException) {
        }
    }

    private fun readTrackingUdp(sock: DatagramSocket) {
        val rx = ByteArray(1500)
        var lastBind = System.nanoTime()
        while (running && !sock.isClosed) {
            try {
                val pkt = DatagramPacket(rx, rx.size)
                sock.receive(pkt)
                val t = System.nanoTime()
                decodeDatagram(rx, pkt.length)?.let { handleTrackingMessage(it.second, t) }
            } catch (_: SocketTimeoutException) {
            } catch (_: IOException) {
                break
            }
            // Un datagrama de enlace perdido se reintenta cada 0,5 s.
            if (!trackingBound && System.nanoTime() - lastBind > 500_000_000L) {
                lastBind = System.nanoTime()
                sendTrackingMessage(ChannelBind(sessionId, Channel.TRACKING))
            }
        }
    }

    private fun sendControl(m: Message) {
        synchronized(controlLock) {
            val out = controlOut ?: return
            out.write(encode(m, controlSeq++))
            out.flush()
        }
    }

    private fun sendTrackingMessage(m: Message) {
        synchronized(trackLock) {
            val bytes = encode(m, trackSeq++)
            try {
                val out = trackOut
                if (out != null) out.write(bytes) else trackUdp?.send(DatagramPacket(bytes, bytes.size))
            } catch (_: IOException) {
            }
        }
    }

    private fun closeAll() {
        periodic?.cancel(false)
        periodic = null
        trackingBound = false
        synchronized(trackLock) {
            runCatching { trackTcp?.close() }
            runCatching { trackUdp?.close() }
            trackTcp = null
            trackUdp = null
            trackOut = null
        }
        synchronized(videoLock) {
            runCatching { videoSock?.close() }
            videoSock = null
        }
        videoBound = false
        synchronized(controlLock) {
            runCatching { control?.close() }
            control = null
            controlOut = null
        }
        sessionId = 0
        rttMs = -1f
    }

    companion object {
        const val TAG = "CRVR"
    }
}
