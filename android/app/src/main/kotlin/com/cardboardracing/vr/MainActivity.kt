package com.cardboardracing.vr

import android.app.Activity
import android.content.pm.ActivityInfo
import android.content.res.Configuration
import android.net.ConnectivityManager
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.view.View
import android.view.WindowInsets
import android.view.WindowInsetsController
import android.view.WindowManager
import android.widget.AdapterView
import android.widget.ArrayAdapter
import android.widget.Button
import android.widget.CheckBox
import android.widget.EditText
import android.widget.LinearLayout
import android.widget.RadioButton
import android.widget.SeekBar
import android.widget.Spinner
import android.widget.TextView
import android.widget.Toast
import android.view.SurfaceHolder
import android.view.SurfaceView
import android.widget.FrameLayout
import com.cardboardracing.vr.protocol.Params
import com.cardboardracing.vr.protocol.SetParam
import com.cardboardracing.vr.protocol.StreamConfig
import com.cardboardracing.vr.protocol.Transport
import com.cardboardracing.vr.protocol.VideoFrameHeader
import com.cardboardracing.vr.cardboard.LensDistortion
import com.cardboardracing.vr.cardboard.ViewerParams
import com.cardboardracing.vr.render.VrRenderer
import com.cardboardracing.vr.video.VideoDecoder
import com.cardboardracing.vr.video.VideoStats
import com.cardboardracing.vr.tracking.DEG
import com.cardboardracing.vr.tracking.HeadTracker
import com.cardboardracing.vr.tracking.OrientationPipeline
import com.cardboardracing.vr.tracking.TrackingSource
import com.cardboardracing.vr.tracking.toEulerYXZ
import java.util.Locale

class MainActivity : Activity(), SessionClient.Listener {

    private lateinit var settings: AppSettings
    private lateinit var tracker: HeadTracker
    private lateinit var client: SessionClient
    @Volatile private var displayInfo: DisplayInfo? = null
    private val ui = Handler(Looper.getMainLooper())
    private var updatingControls = false
    private var lastCalibrated = false
    private var pairingCode = -1
    private var tickCount = 0

    private val videoStats = VideoStats()
    private lateinit var decoder: VideoDecoder
    @Volatile private var streamConfig: StreamConfig? = null
    private var videoVisible = false
    private lateinit var videoSurface: SurfaceView
    private lateinit var videoStatsText: TextView
    private lateinit var uiRoot: View
    private lateinit var renderer: VrRenderer
    private val arCamera = com.cardboardracing.vr.render.ArCamera()
    private val wideCamera = com.cardboardracing.vr.render.WideCamera({ t, q ->
        tracker.history.at(t)?.let { q[0] = it.x; q[1] = it.y; q[2] = it.z; q[3] = it.w; true } ?: false
    }, { why -> ui.post { if (arWanted && arCameras == AR_WIDE) { android.util.Log.w("CRVR-ar", "sin la ultra sola: $why"); wideFailed = why; restartAr() } } })
    /** Cámaras de la realidad aumentada, elegidas en el PC: las dos, solo la principal o solo la ultra. */
    private var arCameras = AR_BOTH
    private var wideFailed: String? = null
    private val useWide get() = arCameras == AR_WIDE && wideFailed == null
    private var arWanted = false       // el stream actual es de realidad aumentada
    private var activityResumed = false
    @Volatile private var lens: LensDistortion? = null
    private lateinit var viewerButton: Button

    private lateinit var statusDot: View
    private lateinit var statusText: TextView
    private lateinit var statusDetail: TextView
    private lateinit var modeUsb: RadioButton
    private lateinit var modeWifi: RadioButton
    private lateinit var hostInput: EditText
    private lateinit var connectButton: Button
    private lateinit var pairingBox: LinearLayout
    private lateinit var pairingCodeText: TextView
    private lateinit var linkStats: TextView
    private lateinit var eulerText: TextView
    private lateinit var trackingDetail: TextView
    private lateinit var sourceSpinner: Spinner
    private lateinit var sensYaw: SeekBar
    private lateinit var sensPitch: SeekBar
    private lateinit var sensRoll: SeekBar
    private lateinit var sensYawLabel: TextView
    private lateinit var sensPitchLabel: TextView
    private lateinit var sensRollLabel: TextView
    private lateinit var invYaw: CheckBox
    private lateinit var invPitch: CheckBox
    private lateinit var invRoll: CheckBox
    private lateinit var filter: SeekBar
    private lateinit var filterLabel: TextView
    private lateinit var orientationLeft: RadioButton
    private lateinit var orientationRight: RadioButton

    private val sources = TrackingSource.entries.toList()
    private val sourceLabels = listOf("Game Rotation Vector (sensor hub)", "Fusión propia: giroscopio + acelerómetro", "Fusión propia + magnetómetro")

    private val tick = object : Runnable {
        override fun run() {
            refresh()
            ui.postDelayed(this, 100)
        }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setContentView(R.layout.activity_main)
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        settings = AppSettings(this)
        tracker = HeadTracker(this)
        client = SessionClient(
            getSystemService(ConnectivityManager::class.java),
            settings,
            helloFactory = { transport -> DeviceInfo.hello(displayInfo ?: DeviceInfo.display(this), settings, tracker, transport) },
            statsFactory = { phoneStats() },
            listener = this,
        )
        decoder = VideoDecoder(videoStats) { last -> client.sendRequestKeyframe(last) }
        renderer = VrRenderer(object : VrRenderer.Source {
            override fun currentPose(q: FloatArray, w: FloatArray): Long {
                val s = tracker.latest ?: return 0L
                q[0] = s.orientation.x; q[1] = s.orientation.y; q[2] = s.orientation.z; q[3] = s.orientation.w
                w[0] = s.angularVelocity.x; w[1] = s.angularVelocity.y; w[2] = s.angularVelocity.z
                return s.sampleTimeNs
            }
            override fun frameInfo(frameIndex: Int, q: FloatArray, times: LongArray) = decoder.frameInfo(frameIndex, q, times)
        })
        handleIntentExtras(intent)
        applySettingsToTracker() // antes de bindViews: los controles deben nacer con los valores guardados
        bindViews()
        requestedOrientation = if (settings.reverseLandscape) ActivityInfo.SCREEN_ORIENTATION_REVERSE_LANDSCAPE else ActivityInfo.SCREEN_ORIENTATION_LANDSCAPE
        displayInfo = DeviceInfo.display(this)
        Thread { DeviceInfo.decoders() }.start() // precarga la consulta de MediaCodec (lenta)
        setupInsets()
    }

    override fun onStart() {
        super.onStart()
        hideSystemBars()
        tracker.pipeline.displayRotation = currentDisplay()?.rotation ?: 1
        turnWide()
        tracker.listener = HeadTracker.Listener {
            if (it.recentered) renderer.recenterCount++ // la realidad aumentada recoloca la pantalla con la misma muestra que el PC
            client.sendTracking(it)
        }
        tracker.start()
        startClient()
        ui.post(tick)
    }

    override fun onStop() {
        ui.removeCallbacks(tick)
        client.stop()
        tracker.listener = null
        tracker.stop()
        super.onStop()
    }

    /**
     * Permite configurar la app desde el PC para pruebas:
     *   adb shell am start -n com.cardboardracing.vr/.MainActivity --es transport wifi --es host 192.168.1.20
     */
    override fun onNewIntent(intent: android.content.Intent) {
        super.onNewIntent(intent)
        if (handleIntentExtras(intent)) {
            modeUsb.isChecked = settings.transport == Transport.USB_ADB
            modeWifi.isChecked = settings.transport == Transport.WIFI
            hostInput.setText(settings.manualHost)
            hostInput.visibility = if (settings.transport == Transport.WIFI) View.VISIBLE else View.GONE
            startClient()
        }
    }

    private fun handleIntentExtras(intent: android.content.Intent?): Boolean {
        val extras = intent?.extras ?: return false
        var changed = false
        when (extras.getString("transport")) {
            "usb" -> { settings.transport = Transport.USB_ADB; changed = true }
            "wifi" -> { settings.transport = Transport.WIFI; changed = true }
        }
        extras.getString("host")?.let { settings.manualHost = it.trim(); changed = true }
        // Pruebas: --es viewer v1|v2|flat|url:<perfil>  --ez reprojection true|false
        extras.getString("viewer")?.let { settings.viewer = it }
        if (extras.containsKey("reprojection")) settings.reprojection = extras.getBoolean("reprojection")
        if (extras.containsKey("calibration") && ::renderer.isInitialized) renderer.calibration = extras.getBoolean("calibration")
        if (extras.containsKey("calibStep") && ::renderer.isInitialized) { renderer.calibStep = extras.getInt("calibStep").coerceIn(0, 4); renderer.resetCalibRef() }
        if (::viewerButton.isInitialized && (extras.containsKey("viewer") || extras.containsKey("reprojection"))) updateViewer()
        return changed
    }

    override fun onConfigurationChanged(newConfig: Configuration) {
        super.onConfigurationChanged(newConfig)
        tracker.pipeline.displayRotation = currentDisplay()?.rotation ?: 1
        turnWide()
        displayInfo = DeviceInfo.display(this)
    }

    private fun currentDisplay(): android.view.Display? = runCatching { getDisplay() }.getOrNull()

    // ------------------------------------------------------------------------------------------
    private fun bindViews() {
        statusDot = findViewById(R.id.statusDot)
        statusText = findViewById(R.id.statusText)
        statusDetail = findViewById(R.id.statusDetail)
        modeUsb = findViewById(R.id.modeUsb)
        modeWifi = findViewById(R.id.modeWifi)
        hostInput = findViewById(R.id.hostInput)
        connectButton = findViewById(R.id.connectButton)
        pairingBox = findViewById(R.id.pairingBox)
        pairingCodeText = findViewById(R.id.pairingCode)
        linkStats = findViewById(R.id.linkStats)
        eulerText = findViewById(R.id.eulerText)
        trackingDetail = findViewById(R.id.trackingDetail)
        sourceSpinner = findViewById(R.id.sourceSpinner)
        sensYaw = findViewById(R.id.sensYaw)
        sensPitch = findViewById(R.id.sensPitch)
        sensRoll = findViewById(R.id.sensRoll)
        sensYawLabel = findViewById(R.id.sensYawLabel)
        sensPitchLabel = findViewById(R.id.sensPitchLabel)
        sensRollLabel = findViewById(R.id.sensRollLabel)
        invYaw = findViewById(R.id.invYaw)
        invPitch = findViewById(R.id.invPitch)
        invRoll = findViewById(R.id.invRoll)
        filter = findViewById(R.id.filter)
        filterLabel = findViewById(R.id.filterLabel)
        orientationLeft = findViewById(R.id.orientationLeft)
        orientationRight = findViewById(R.id.orientationRight)

        (if (settings.transport == Transport.WIFI) modeWifi else modeUsb).isChecked = true
        hostInput.setText(settings.manualHost)
        hostInput.visibility = if (settings.transport == Transport.WIFI) View.VISIBLE else View.GONE
        modeUsb.setOnClickListener { setTransport(Transport.USB_ADB) }
        modeWifi.setOnClickListener { setTransport(Transport.WIFI) }
        connectButton.setOnClickListener {
            if (client.isRunning) client.stop() else {
                settings.manualHost = hostInput.text.toString().trim()
                startClient()
            }
        }

        findViewById<Button>(R.id.recenterButton).setOnClickListener {
            tracker.recenter(0)
            client.sendRecenterNotice(0)
        }
        findViewById<Button>(R.id.calibrateButton).setOnClickListener { tracker.calibrate() }

        sourceSpinner.adapter = ArrayAdapter(this, android.R.layout.simple_spinner_dropdown_item, sourceLabels)
        sourceSpinner.onItemSelectedListener = object : AdapterView.OnItemSelectedListener {
            override fun onItemSelected(parent: AdapterView<*>?, view: View?, position: Int, id: Long) {
                // Spinner notifica la selección inicial de forma diferida: ignorar si no cambia nada.
                if (updatingControls || sources[position] == tracker.source) return
                applyParam(SetParam.ofString(Params.TRACKING_SOURCE, sources[position].key), fromUser = true)
            }
            override fun onNothingSelected(parent: AdapterView<*>?) {}
        }
        fun seek(bar: SeekBar, key: String, toValue: (Int) -> Double) {
            bar.setOnSeekBarChangeListener(object : SeekBar.OnSeekBarChangeListener {
                override fun onProgressChanged(sb: SeekBar?, progress: Int, fromUser: Boolean) {
                    if (fromUser && !updatingControls) applyParam(SetParam.ofNumber(key, toValue(progress)), fromUser = true)
                }
                override fun onStartTrackingTouch(sb: SeekBar?) {}
                override fun onStopTrackingTouch(sb: SeekBar?) {}
            })
        }
        seek(sensYaw, Params.SENSITIVITY_YAW) { 0.25 + it / 100.0 }
        seek(sensPitch, Params.SENSITIVITY_PITCH) { 0.25 + it / 100.0 }
        seek(sensRoll, Params.SENSITIVITY_ROLL) { 0.25 + it / 100.0 }
        seek(filter, Params.SMOOTHING) { it / 100.0 }
        invYaw.setOnCheckedChangeListener { _, v -> if (!updatingControls) applyParam(SetParam.ofBool(Params.INVERT_YAW, v), true) }
        invPitch.setOnCheckedChangeListener { _, v -> if (!updatingControls) applyParam(SetParam.ofBool(Params.INVERT_PITCH, v), true) }
        invRoll.setOnCheckedChangeListener { _, v -> if (!updatingControls) applyParam(SetParam.ofBool(Params.INVERT_ROLL, v), true) }
        orientationLeft.setOnClickListener { setReverseLandscape(false) }
        orientationRight.setOnClickListener { setReverseLandscape(true) }

        uiRoot = findViewById(R.id.root)
        videoSurface = findViewById(R.id.videoSurface)
        videoStatsText = findViewById(R.id.videoStats)
        videoSurface.holder.addCallback(object : SurfaceHolder.Callback {
            override fun surfaceCreated(holder: SurfaceHolder) {
                val r = holder.surfaceFrame
                renderer.start(holder.surface, r.width(), r.height())
                decoder.setSurface(renderer.decoderSurface)
            }
            override fun surfaceChanged(holder: SurfaceHolder, format: Int, width: Int, height: Int) {
                renderer.resize(width, height)
                arCamera.setDisplayGeometry(currentDisplay()?.rotation ?: 1, width, height)
            }
            override fun surfaceDestroyed(holder: SurfaceHolder) {
                decoder.setSurface(null)
                renderer.stop()
            }
        })
        viewerButton = findViewById(R.id.viewerButton)
        viewerButton.setOnClickListener {
            settings.viewer = when (settings.viewer) { "v2" -> "v1"; "v1" -> "flat"; "flat" -> "v2"; else -> "v2" }
            updateViewer()
        }
        findViewById<Button>(R.id.reprojectionButton).setOnClickListener {
            settings.reprojection = !settings.reprojection
            updateViewer()
        }
        updateViewer()
        // Tocar la imagen vuelve a la interfaz; el botón muestra el vídeo.
        findViewById<FrameLayout>(R.id.frame).setOnClickListener { if (videoVisible) showVideo(false) }
        videoSurface.setOnClickListener { if (videoVisible) showVideo(false) }
        findViewById<Button>(R.id.showVideoButton).setOnClickListener { showVideo(true) }
        updateControls()
    }

    private fun showVideo(show: Boolean) {
        videoVisible = show
        uiRoot.visibility = if (show) View.GONE else View.VISIBLE
    }

    private fun viewerParams(): ViewerParams? = when {
        settings.viewer == "v1" -> ViewerParams.CARDBOARD_V1
        settings.viewer == "flat" -> null
        settings.viewer.startsWith("url:") -> ViewerParams.fromUrl(settings.viewer.removePrefix("url:")) ?: ViewerParams.CARDBOARD_V2
        else -> ViewerParams.CARDBOARD_V2
    }

    /** Recalcula la geometría del visor, la aplica al renderer e informa al PC del FOV. */
    private fun updateViewer() {
        val d = displayInfo ?: DeviceInfo.display(this)
        lens = viewerParams()?.let { LensDistortion.forScreen(it, d.widthPx, d.heightPx, d.xdpi, d.ydpi) }
        renderer.calibrationLens = lens
        val name = lens?.viewer?.model ?: "sin lentes"
        viewerButton.text = "Visor: $name (cambiar)"
        findViewById<Button>(R.id.reprojectionButton).text = "Reproyección: " + if (settings.reprojection) "activada" else "desactivada"
        streamConfig?.let { applyRendererConfig(it) }
        reportViewer()
    }

    private fun applyRendererConfig(cfg: StreamConfig) {
        // STREAM_CONFIG da el FOV por ojo como izquierda, derecha, arriba, abajo (rad); el renderer usa izq, der, abajo, arriba.
        fun tans(e: com.cardboardracing.vr.protocol.EyeFov) =
            floatArrayOf(kotlin.math.tan(e.left), kotlin.math.tan(e.right), kotlin.math.tan(e.down), kotlin.math.tan(e.up))
        // Escritorio plano (realidad aumentada o pantalla fija delante): la pantalla la dibuja el renderer, sin reproyección.
        val ipd = cfg.ipdMeters.takeIf { it in 0.05f..0.08f } ?: 0.063f
        fun flat(ar: Boolean, headLocked: Boolean) = VrRenderer.Config(lens, floatArrayOf(1f, 1f, 1f, 1f), floatArrayOf(1f, 1f, 1f, 1f),
            cfg.streamWidth, cfg.streamHeight, false, ar = ar, ipdM = ipd, headLocked = headLocked)
        renderer.config = when (cfg.layout) {
            StreamConfig.LAYOUT_AR -> flat(ar = true, headLocked = false)
            StreamConfig.LAYOUT_FIXED -> flat(ar = false, headLocked = true)
            else -> VrRenderer.Config(lens, tans(cfg.leftEye), tans(cfg.rightEye), cfg.streamWidth, cfg.streamHeight, settings.reprojection)
        }
    }

    /** Ajuste del visor recibido del PC (calibración con el visor puesto). El resultado se guarda como perfil propio. */
    private fun applyViewerParam(p: SetParam) {
        when (p.key) {
            Params.VIEWER_REPROJECTION -> settings.reprojection = p.flag
            Params.VIEWER_CALIBRATION -> {
                renderer.calibration = p.flag
                if (p.flag) ui.post { showVideo(true) }
            }
            Params.VIEWER_CALIB_STEP -> {
                renderer.calibStep = p.number.toInt().coerceIn(0, 4)
                renderer.resetCalibRef()
                return  // solo cambia el patrón: no hace falta recalcular el visor
            }
            Params.VIEWER_PROFILE -> settings.viewer = when (p.text) {
                "v1", "v2", "flat" -> p.text
                else -> if (p.text.startsWith("url:") && ViewerParams.fromUrl(p.text.removePrefix("url:")) != null) p.text else settings.viewer
            }
            else -> {
                val base = viewerParams() ?: ViewerParams.CARDBOARD_V2
                val v = p.number.toFloat()
                val next = when (p.key) {
                    Params.VIEWER_INTER_LENS_MM -> base.copy(interLensDistance = v.coerceIn(50f, 80f) / 1000f)
                    Params.VIEWER_SCREEN_TO_LENS_MM -> base.copy(screenToLensDistance = v.coerceIn(25f, 60f) / 1000f)
                    Params.VIEWER_TRAY_TO_LENS_MM -> base.copy(trayToLensDistance = v.coerceIn(15f, 60f) / 1000f)
                    Params.VIEWER_K1 -> base.copy(distortionCoefficients = floatArrayOf(v.coerceIn(-0.5f, 1.5f), base.distortionCoefficients.getOrElse(1) { 0f }))
                    else -> base.copy(distortionCoefficients = floatArrayOf(base.distortionCoefficients.getOrElse(0) { 0f }, v.coerceIn(-0.5f, 1.5f)))
                }.copy(vendor = "Cardboard Racing VR", model = "Personalizado")
                settings.viewer = "url:" + next.toUrl()
            }
        }
        updateViewer()
    }

    private fun reportViewer() {
        if (client.state != SessionClient.State.CONNECTED) return
        val l = lens
        val v = viewerParams()
        client.sendParam(SetParam.ofString(Params.VIEWER_PROFILE, if (settings.viewer.startsWith("url:")) "custom" else settings.viewer))
        if (v != null) {
            client.sendParam(SetParam.ofNumber(Params.VIEWER_INTER_LENS_MM, v.interLensDistance * 1000.0))
            client.sendParam(SetParam.ofNumber(Params.VIEWER_SCREEN_TO_LENS_MM, v.screenToLensDistance * 1000.0))
            client.sendParam(SetParam.ofNumber(Params.VIEWER_TRAY_TO_LENS_MM, v.trayToLensDistance * 1000.0))
            client.sendParam(SetParam.ofNumber(Params.VIEWER_K1, v.distortionCoefficients.getOrElse(0) { 0f }.toDouble()))
            client.sendParam(SetParam.ofNumber(Params.VIEWER_K2, v.distortionCoefficients.getOrElse(1) { 0f }.toDouble()))
        }
        client.sendParam(SetParam.ofString(Params.VIEWER_NAME, l?.viewer?.model ?: "sin lentes"))
        client.sendParam(SetParam.ofBool(Params.VIEWER_REPROJECTION, settings.reprojection))
        client.sendParam(SetParam.ofBool(Params.VIEWER_CALIBRATION, renderer.calibration))
        val deg = l?.fov?.get(0)?.map { Math.toDegrees(it.toDouble()) } ?: listOf(45.0, 45.0, 45.0, 45.0)
        client.sendParam(SetParam.ofNumber(Params.VIEWER_FOV_LEFT, deg[0]))
        client.sendParam(SetParam.ofNumber(Params.VIEWER_FOV_RIGHT, deg[1]))
        client.sendParam(SetParam.ofNumber(Params.VIEWER_FOV_DOWN, deg[2]))
        client.sendParam(SetParam.ofNumber(Params.VIEWER_FOV_UP, deg[3]))
    }

    private fun phoneStats(): com.cardboardracing.vr.protocol.PhoneStats {
        val base = DeviceInfo.phoneStats(applicationContext, tracker)
        val s = videoStats.last ?: return base
        return base.copy(
            framesReceived = s.received, framesDecoded = s.decoded, framesPresented = s.presented, framesDropped = s.dropped,
            decodeMsAvg = s.decode?.first ?: 0f, decodeMsP95 = s.decode?.second ?: 0f,
            motionToPhotonMsAvg = s.pose?.first ?: 0f, motionToPhotonMsP95 = s.pose?.second ?: 0f,
        )
    }

    private fun reportVideoStats(s: VideoStats.Summary) {
        fun send(key: String, v: Float?) = client.sendParam(SetParam.ofNumber(key, (v ?: -1f).toDouble()))
        send(Params.STATS_VIDEO_FPS, s.fps)
        send(Params.STATS_VIDEO_RECV_MS, s.recv?.first)
        send(Params.STATS_VIDEO_RECV_P95_MS, s.recv?.second)
        send(Params.STATS_VIDEO_DECODE_MS, s.decode?.first)
        send(Params.STATS_VIDEO_DECODE_P95_MS, s.decode?.second)
        // "Pantalla" = imagen entregada a la Surface: en este teléfono onFrameRendered devuelve la misma hora que se le
        // pasa, así que no mide la presentación real (eso llega en la Fase 4 con los timestamps de EGL).
        send(Params.STATS_VIDEO_DISPLAY_MS, s.release?.first)
        send(Params.STATS_VIDEO_DISPLAY_P95_MS, s.release?.second)
        send(Params.STATS_VIDEO_RECOVERY_MS, s.recovery?.first)
        send(Params.STATS_VIDEO_POSE_MS, s.pose?.first)
        send(Params.STATS_VIDEO_POSE_P95_MS, s.pose?.second)
        send(Params.STATS_VIDEO_DROPPED, s.dropped.toFloat())
        client.sendParam(SetParam.ofString(Params.STATS_VIDEO_DECODER, decoder.decoderName))
        if (streamConfig?.layout == StreamConfig.LAYOUT_AR) client.sendParam(SetParam.ofString(Params.STATS_AR, arText()))
        val pose = renderer.presentToPoseMs.drain()
        val pc = renderer.pcToPresentMs.drain()
        val rend = renderer.renderMs.drain()
        lastDisplay = Triple(pose, pc, rend)
        client.sendParam(SetParam.ofNumber(Params.STATS_DISPLAY_FPS, renderer.displayFps.toDouble()))
        send(Params.STATS_DISPLAY_POSE_MS, pose?.first)
        send(Params.STATS_DISPLAY_POSE_P95_MS, pose?.second)
        send(Params.STATS_DISPLAY_PC_MS, pc?.first)
        send(Params.STATS_DISPLAY_PC_P95_MS, pc?.second)
        send(Params.STATS_DISPLAY_RENDER_MS, rend?.second)
        android.util.Log.i("CRVR-gl", String.format(Locale.ROOT,
            "pantalla %.0f Hz | frames nuevos %.0f/s | tracking→presentación %s | PC→presentación %s | render→presentación %s | render p95 %s ms | FrameTimeline %b",
            renderer.displayFps, renderer.newFramesPerSec, fmt(pose), fmt(pc), fmt(renderer.headroomMs.drain()),
            rend?.second?.let { "%.2f".format(Locale.ROOT, it) } ?: "—",
            renderer.usesFrameTimeline))
    }

    private var lastDisplay: Triple<Pair<Float, Float>?, Pair<Float, Float>?, Pair<Float, Float>?>? = null
    private fun fmt(p: Pair<Float, Float>?) = if (p == null) "—" else String.format(Locale.ROOT, "%.1f/%.1f", p.first, p.second)

    /** Estado de la realidad aumentada (cámaras, seguimiento, relieve): se ve aquí y en el PC, nunca sobre la imagen. */
    private fun arText() = if (useWide) String.format(Locale.ROOT, "%.0f fps, solo giro (3DoF) (%s)", renderer.arUltraFps, wideCamera.status)
    else (wideFailed?.takeIf { arCameras == AR_WIDE }?.let { "la ultra sola no funciona: $it · " } ?: "") + String.format(Locale.ROOT, "cámara %.0f fps%s, %s (%s)", renderer.arCameraFps,
        if (renderer.arUltraFps > 0) String.format(Locale.ROOT, ", ultra %.0f fps", renderer.arUltraFps) else "",
        if (renderer.arTracking) "seguimiento 6DoF" else "sin seguimiento", arCamera.status) +
        (arCamera.depthStatus?.let { " · relieve $it" } ?: "")

    private fun videoText(s: VideoStats.Summary?): String {
        val cfg = streamConfig ?: return "Sin stream (el PC aún no ha enviado vídeo)"
        fun f(p: Pair<Float, Float>?) = if (p == null) "—" else String.format(Locale.ROOT, "%.1f/%.1f", p.first, p.second)
        var head = "${cfg.streamWidth}x${cfg.streamHeight}@${cfg.fps} ${cfg.bitrateKbps / 1000} Mbps"
        if (cfg.layout == StreamConfig.LAYOUT_AR) head += " · RA: " + arText()
        else if (cfg.layout == StreamConfig.LAYOUT_FIXED) head += " · pantalla fija delante (visor de dron)"
        if (s == null) return head
        return buildString {
            append(head).append(" · ").append(decoder.decoderName.ifEmpty { "decodificador pendiente" }).append('\n')
            append(String.format(Locale.ROOT, "Mostrados: %.0f fps · recibidos %d · descartados %d\n", s.fps, s.received, s.dropped))
            append("Latencia (media/p95, ms):\n")
            append("  PC→recibido ").append(f(s.recv)).append(" · decodificación ").append(f(s.decode)).append('\n')
            append("  PC→entregado a pantalla ").append(f(s.release)).append(" · pose→entregado ").append(f(s.pose)).append('\n')
            append(String.format(Locale.ROOT, "Visor: pantalla %.0f Hz · PC→presentación %s · tracking→presentación %s",
                renderer.displayFps, fmt(lastDisplay?.second), fmt(lastDisplay?.first)))
        }
    }

    private fun setTransport(t: Int) {
        if (settings.transport == t && client.isRunning) return
        settings.transport = t
        hostInput.visibility = if (t == Transport.WIFI) View.VISIBLE else View.GONE
        settings.manualHost = hostInput.text.toString().trim()
        startClient()
    }

    private fun setReverseLandscape(reverse: Boolean) {
        settings.reverseLandscape = reverse
        requestedOrientation = if (reverse) ActivityInfo.SCREEN_ORIENTATION_REVERSE_LANDSCAPE else ActivityInfo.SCREEN_ORIENTATION_LANDSCAPE
    }

    private fun startClient() {
        pairingCode = -1
        client.start(settings.transport, settings.manualHost)
    }

    private fun applySettingsToTracker() {
        TrackingSource.fromKey(settings.source)?.let { tracker.setSource(it) }
        val p = tracker.pipeline
        p.sensitivityYaw = settings.sensYaw
        p.sensitivityPitch = settings.sensPitch
        p.sensitivityRoll = settings.sensRoll
        p.invertYaw = settings.invYaw
        p.invertPitch = settings.invPitch
        p.invertRoll = settings.invRoll
        p.smoothing = settings.smoothing
    }

    /** Aplica un ajuste (del usuario o del PC), lo guarda y devuelve al PC el valor efectivo. */
    private fun applyParam(p: SetParam, fromUser: Boolean) {
        val pipe = tracker.pipeline
        when (p.key) {
            Params.TRACKING_SOURCE -> TrackingSource.fromKey(p.text)?.let {
                tracker.setSource(it)
                settings.source = tracker.source.key
            }
            Params.SENSITIVITY_YAW -> p.number.toFloat().coerceIn(0.25f, 3f).let { pipe.sensitivityYaw = it; settings.sensYaw = it }
            Params.SENSITIVITY_PITCH -> p.number.toFloat().coerceIn(0.25f, 3f).let { pipe.sensitivityPitch = it; settings.sensPitch = it }
            Params.SENSITIVITY_ROLL -> p.number.toFloat().coerceIn(0.25f, 3f).let { pipe.sensitivityRoll = it; settings.sensRoll = it }
            Params.INVERT_YAW -> { pipe.invertYaw = p.flag; settings.invYaw = p.flag }
            Params.INVERT_PITCH -> { pipe.invertPitch = p.flag; settings.invPitch = p.flag }
            Params.INVERT_ROLL -> { pipe.invertRoll = p.flag; settings.invRoll = p.flag }
            Params.SMOOTHING -> p.number.toFloat().coerceIn(0f, 0.95f).let { pipe.smoothing = it; settings.smoothing = it }
            Params.CALIBRATE -> if (p.flag) tracker.calibrate()
            Params.VIEWER_PROFILE, Params.VIEWER_INTER_LENS_MM, Params.VIEWER_SCREEN_TO_LENS_MM, Params.VIEWER_TRAY_TO_LENS_MM,
            Params.VIEWER_K1, Params.VIEWER_K2, Params.VIEWER_REPROJECTION, Params.VIEWER_CALIBRATION, Params.VIEWER_CALIB_STEP -> {
                applyViewerParam(p)
                return
            }
            else -> return
        }
        if (!fromUser) updateControls() else updateLabels()
        currentParam(p.key)?.let { client.sendParam(it) }
    }

    private fun currentParam(key: String): SetParam? = when (key) {
        Params.TRACKING_SOURCE -> SetParam.ofString(key, tracker.source.key)
        Params.SENSITIVITY_YAW -> SetParam.ofNumber(key, tracker.pipeline.sensitivityYaw.toDouble())
        Params.SENSITIVITY_PITCH -> SetParam.ofNumber(key, tracker.pipeline.sensitivityPitch.toDouble())
        Params.SENSITIVITY_ROLL -> SetParam.ofNumber(key, tracker.pipeline.sensitivityRoll.toDouble())
        Params.INVERT_YAW -> SetParam.ofBool(key, tracker.pipeline.invertYaw)
        Params.INVERT_PITCH -> SetParam.ofBool(key, tracker.pipeline.invertPitch)
        Params.INVERT_ROLL -> SetParam.ofBool(key, tracker.pipeline.invertRoll)
        Params.SMOOTHING -> SetParam.ofNumber(key, tracker.pipeline.smoothing.toDouble())
        Params.CALIBRATED -> SetParam.ofBool(key, tracker.gyroCalibrated)
        else -> null
    }

    private fun reportAllParams() {
        listOf(
            Params.TRACKING_SOURCE, Params.SENSITIVITY_YAW, Params.SENSITIVITY_PITCH, Params.SENSITIVITY_ROLL,
            Params.INVERT_YAW, Params.INVERT_PITCH, Params.INVERT_ROLL, Params.SMOOTHING, Params.CALIBRATED,
        ).forEach { k -> currentParam(k)?.let { client.sendParam(it) } }
    }

    private fun updateControls() {
        updatingControls = true
        val p = tracker.pipeline
        sourceSpinner.setSelection(sources.indexOf(tracker.source).coerceAtLeast(0))
        sensYaw.progress = ((p.sensitivityYaw - 0.25f) * 100).toInt()
        sensPitch.progress = ((p.sensitivityPitch - 0.25f) * 100).toInt()
        sensRoll.progress = ((p.sensitivityRoll - 0.25f) * 100).toInt()
        invYaw.isChecked = p.invertYaw
        invPitch.isChecked = p.invertPitch
        invRoll.isChecked = p.invertRoll
        filter.progress = (p.smoothing * 100).toInt()
        (if (settings.reverseLandscape) orientationRight else orientationLeft).isChecked = true
        updatingControls = false
        updateLabels()
    }

    private fun updateLabels() {
        val p = tracker.pipeline
        sensYawLabel.text = String.format(Locale.ROOT, "Sensibilidad yaw: %.2f×", p.sensitivityYaw)
        sensPitchLabel.text = String.format(Locale.ROOT, "Sensibilidad pitch: %.2f×", p.sensitivityPitch)
        sensRollLabel.text = String.format(Locale.ROOT, "Sensibilidad roll: %.2f×", p.sensitivityRoll)
        filterLabel.text = if (p.smoothing <= 0.001f) "Filtro de vibraciones: desactivado" else String.format(Locale.ROOT, "Filtro de vibraciones: %.2f", p.smoothing)
    }

    private fun refresh() {
        tracker.pipeline.displayRotation = currentDisplay()?.rotation ?: tracker.pipeline.displayRotation
        val s = tracker.latest
        if (s != null) {
            val e = s.orientation.toEulerYXZ()
            eulerText.text = String.format(Locale.ROOT, "Y%+7.1f°  P%+6.1f°  R%+7.1f°", e.yaw / DEG, e.pitch / DEG, e.roll / DEG)
            trackingDetail.text = "${sourceLabels[sources.indexOf(s.source)]} · ${tracker.rateHz} Hz · " +
                if (tracker.gyroCalibrated) "giroscopio calibrado" else "calibrando giroscopio (deja el teléfono quieto)…"
        } else {
            eulerText.text = "—"
            trackingDetail.text = "Esperando sensores…"
        }
        if (++tickCount % 10 == 0) {
            val vs = if (streamConfig != null) videoStats.summarize() else null
            if (client.state == SessionClient.State.CONNECTED) {
                client.sendParam(SetParam.ofNumber(Params.STATS_SENSOR_DELAY_MS, tracker.deliveryDelayMs.toDouble()))
                client.sendParam(SetParam.ofNumber(Params.STATS_SENSOR_DELAY_MAX_MS, tracker.deliveryDelayMaxMs.toDouble()))
                if (vs != null) reportVideoStats(vs)
            }
            videoStatsText.text = videoText(vs)
        }
        val calibrated = tracker.gyroCalibrated
        if (calibrated != lastCalibrated) {
            lastCalibrated = calibrated
            currentParam(Params.CALIBRATED)?.let { client.sendParam(it) }
        }

        val st = client.state
        statusText.text = when (st) {
            SessionClient.State.IDLE -> "Desconectado"
            SessionClient.State.SEARCHING -> "Buscando el PC…"
            SessionClient.State.CONNECTING -> "Conectando…"
            SessionClient.State.PAIRING -> "Emparejando"
            SessionClient.State.CONNECTED -> if (client.trackingBound) "Conectado · enviando tracking" else "Conectado"
            SessionClient.State.WAITING_RETRY -> if (settings.transport == Transport.USB_ADB) "Esperando al PC por USB" else "Esperando al PC"
        }
        statusDetail.text = client.detail
        statusDot.setBackgroundColor(
            getColor(
                when (st) {
                    SessionClient.State.CONNECTED -> R.color.crvr_accent
                    SessionClient.State.IDLE -> R.color.crvr_text_dim
                    else -> R.color.crvr_warning
                },
            ),
        )
        connectButton.text = getString(if (client.isRunning) R.string.disconnect else R.string.connect)
        connectButton.setBackgroundResource(if (client.isRunning) R.drawable.button_secondary else R.drawable.button_primary)
        connectButton.setTextColor(getColor(if (client.isRunning) R.color.crvr_text else R.color.crvr_background))
        pairingBox.visibility = if (st == SessionClient.State.PAIRING && pairingCode >= 0) View.VISIBLE else View.GONE
        pairingCodeText.text = String.format(Locale.ROOT, "%04d", pairingCode.coerceAtLeast(0))
        linkStats.text = buildString {
            append("PC: ").append(client.hostName.ifEmpty { "—" }).append('\n')
            append("Transporte: ").append(if (client.transport == Transport.USB_ADB) "USB (adb reverse, TCP)" else "Wi-Fi (tracking UDP, vídeo TCP)").append('\n')
            append("RTT: ").append(if (client.rttMs >= 0) String.format(Locale.ROOT, "%.2f ms", client.rttMs) else "—").append('\n')
            append("Muestras enviadas: ").append(client.trackingSent)
        }
    }

    // ------------------------------------------------------------------------------------------
    // SessionClient.Listener (hilos de red → UI)
    override fun onState(state: SessionClient.State, detail: String) {}

    override fun onPairingCode(code: Int) {
        ui.post { pairingCode = code }
    }

    override fun onParam(p: SetParam) {
        // Geometría de la pantalla de realidad aumentada, cambiada en vivo desde el PC.
        when (p.key) {
            "desktop.widthDeg" -> { renderer.arScreen = renderer.arScreen.copy(widthDeg = p.number.toFloat().coerceIn(20f, 150f)); return }
            Params.AR_CAMERAS -> { ui.post { setArCameras(p.number.toInt()) }; return }
            Params.AR_DEPTH -> { arCamera.useDepth = p.flag; return }
            "desktop.curvature" -> { renderer.arScreen = renderer.arScreen.copy(curvature = p.number.toFloat().coerceIn(0f, 1f)); return }
            "desktop.distance" -> { renderer.arScreen = renderer.arScreen.copy(distanceM = p.number.toFloat().coerceIn(0.3f, 5f)); return }
        }
        ui.post { applyParam(p, fromUser = false) }
    }

    override fun onRecenter(mode: Int) {
        tracker.recenter(mode)
    }

    override fun onConnected() {
        ui.post {
            pairingCode = -1
            reportAllParams()
            reportViewer()
        }
    }

    override fun onStreamConfig(cfg: StreamConfig): String? {
        val error = decoder.configure(cfg)
        if (error == null) {
            streamConfig = cfg
            if (cfg.layout == StreamConfig.LAYOUT_AR || cfg.layout == StreamConfig.LAYOUT_FIXED) {
                // layout 1 y 2: eyeFov[0] = (ancho en grados, curvatura, distancia) de la pantalla (PROTOCOL.md).
                renderer.arScreen = com.cardboardracing.vr.cardboard.ArMath.Screen(
                    cfg.leftEye.left.coerceIn(20f, 150f), cfg.leftEye.right.coerceIn(0f, 1f), cfg.leftEye.up.coerceIn(0.3f, 5f))
                if (cfg.layout == StreamConfig.LAYOUT_AR) renderer.resetAr()
            }
            // La cámara solo hace falta en realidad aumentada; la pantalla fija delante va sobre fondo oscuro.
            ui.post { if (cfg.layout == StreamConfig.LAYOUT_AR) startAr() else stopAr() }
            applyRendererConfig(cfg)
            ui.post { showVideo(true) } // el vídeo pasa a primer plano en cuanto el PC empieza a emitir
        }
        return error
    }

    override fun onVideoFrame(h: VideoFrameHeader, data: ByteArray, offset: Int, length: Int, receivedNs: Long) {
        decoder.onFrame(h, data, offset, length, receivedNs)
    }

    override fun onVideoClosed() {
        decoder.stop()
        streamConfig = null
        renderer.config = null
        ui.post {
            stopAr()
            if (videoVisible) showVideo(false)
        }
    }

    // --- Realidad aumentada (cámara + ARCore) ---
    private fun startAr() {
        arWanted = true
        if (checkSelfPermission(android.Manifest.permission.CAMERA) != android.content.pm.PackageManager.PERMISSION_GRANTED) {
            requestPermissions(arrayOf(android.Manifest.permission.CAMERA), REQ_CAMERA)
            return
        }
        if (useWide) {
            if (!wideCamera.create(this)) wideFailed = wideCamera.status
            else {
                turnWide()
                if (activityResumed) wideCamera.resume()
                renderer.arCamera = wideCamera
                preferHighRefresh(true)
                return
            }
        }
        arCamera.useUltra = arCameras == AR_BOTH
        if (!arCamera.create(this, userRequestedInstall = true)) return // se reintenta en onResume (instalación de ARCore)
        val v = videoSurface
        arCamera.setDisplayGeometry(currentDisplay()?.rotation ?: 1, v.width.coerceAtLeast(1), v.height.coerceAtLeast(1))
        if (activityResumed) arCamera.resume()
        renderer.arCamera = arCamera
        preferHighRefresh(true)
    }

    /** Qué cámaras usar de fondo (lo decide el PC). Si están en uso, se reabren. */
    private fun setArCameras(mode: Int) {
        if (arCameras == mode || mode !in AR_BOTH..AR_WIDE) return
        arCameras = mode
        wideFailed = null
        if (arWanted) restartAr()
    }

    private fun turnWide() {
        wideCamera.deviceToHead = OrientationPipeline.deviceToHead(currentDisplay()?.rotation ?: 1).let { floatArrayOf(it.x, it.y, it.z, it.w) }
    }

    private fun restartAr() { closeAr(); startAr() }

    private fun closeAr() {
        renderer.arCamera = null
        if (arCamera.created) arCamera.close()
        if (wideCamera.created) wideCamera.close()
    }

    /** Con la cámara abierta el sistema baja la pantalla a 60 Hz si nadie pide más: se pide el modo más rápido. */
    private fun preferHighRefresh(on: Boolean) {
        val d = currentDisplay() ?: return
        val cur = d.mode
        val best = d.supportedModes.filter { it.physicalWidth == cur.physicalWidth && it.physicalHeight == cur.physicalHeight }
            .maxByOrNull { it.refreshRate }
        window.attributes = window.attributes.apply { preferredDisplayModeId = if (on && best != null) best.modeId else 0 }
    }

    private fun stopAr() {
        preferHighRefresh(false)
        arWanted = false
        closeAr()
    }

    override fun onRequestPermissionsResult(requestCode: Int, permissions: Array<out String>, grantResults: IntArray) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults)
        if (requestCode == REQ_CAMERA && arWanted) {
            if (grantResults.firstOrNull() == android.content.pm.PackageManager.PERMISSION_GRANTED) startAr()
            else Toast.makeText(this, "Sin permiso de cámara: la realidad aumentada se verá sobre fondo oscuro", Toast.LENGTH_LONG).show()
        }
    }

    override fun onResume() {
        super.onResume()
        activityResumed = true
        if (arWanted) startAr()
    }

    override fun onPause() {
        activityResumed = false
        arCamera.pause()
        wideCamera.pause()
        super.onPause()
    }

    // ------------------------------------------------------------------------------------------
    private fun hideSystemBars() {
        window.insetsController?.let {
            it.hide(WindowInsets.Type.systemBars())
            it.systemBarsBehavior = WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
        }
    }

    private fun setupInsets() {
        val root = findViewById<View>(R.id.root)
        val base = root.paddingLeft
        root.setOnApplyWindowInsetsListener { v, insets ->
            val c = insets.getInsets(WindowInsets.Type.displayCutout() or WindowInsets.Type.systemBars())
            v.setPadding(base + c.left, base + c.top, base + c.right, base + c.bottom)
            insets
        }
    }

    companion object {
        private const val REQ_CAMERA = 41
        private const val AR_BOTH = 0   // Params.AR_CAMERAS
        private const val AR_WIDE = 2
    }
}
