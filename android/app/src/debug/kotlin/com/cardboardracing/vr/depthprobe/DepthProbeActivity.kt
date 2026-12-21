package com.cardboardracing.vr.depthprobe

import android.app.Activity
import android.os.Bundle
import android.os.PowerManager
import android.util.Log
import android.view.WindowManager
import android.widget.TextView
import com.cardboardracing.vr.render.DepthNet
import java.io.File
import kotlin.concurrent.thread

/**
 * Prueba (solo depuración): ¿cuánto tarda Depth Anything V2 en el NPU?
 *
 *   adb shell am start -n com.cardboardracing.vr/.depthprobe.DepthProbeActivity [--es modo burst] [--ei segundos 10] [--ei fps 0]
 *   adb logcat -s CRVR-depth
 *
 * Con "--ez compilar true" vuelve a compilar el modelo original (.onnx y .data en Android/data/com.cardboardracing.vr/files/depth)
 * y lo deja en files/depth-compilado. Hace falta construir la app con -PdepthCompile (documentation/PROFUNDIDAD-RA.md).
 */
class DepthProbeActivity : Activity() {
    @Volatile private var stop = false

    override fun onCreate(state: Bundle?) {
        super.onCreate(state)
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        val text = TextView(this).apply { textSize = 16f; setPadding(48, 48, 48, 48); text = "Midiendo la profundidad en el NPU…" }
        setContentView(text)
        val mode = intent.getStringExtra("modo") ?: "burst"
        val seconds = intent.getIntExtra("segundos", 10)
        val fps = intent.getIntExtra("fps", 0)
        thread(name = "depthprobe") {
            val r = try { measure(mode, seconds, fps) } catch (e: Throwable) { Log.e(DepthNet.TAG, "FALLO", e); "FALLO: ${e.message}" }
            Log.i(DepthNet.TAG, "RESULTADO $r")
            runOnUiThread { text.text = r }
        }
    }

    private fun measure(mode: String, seconds: Int, fps: Int): String {
        val t0 = System.nanoTime()
        val net = if (intent.getBooleanExtra("compilar", false))
            DepthNet(this, File(filesDir, "depth-compilado/depth_npu_ctx.onnx"), File(getExternalFilesDir("depth"), "depth_anything_v2.onnx"), mode)
        else DepthNet(this, DepthNet.install(this), mode = mode)
        val load = (System.nanoTime() - t0) / 1e6
        net.use {
            // Escena sintética: suelo que se aleja y un cubo claro delante.
            val n = DepthNet.SIZE
            for (y in 0 until n) for (x in 0 until n) {
                val box = x in 200..320 && y in 220..400
                val tile = if (y > n / 2) ((x - n / 2) * 40 / (y - n / 2 + 1) + 4000 / (y - n / 2 + 1)) and 1 else 0
                val v = if (box) 230 else if (y > n / 2) 70 + 60 * tile else 170
                for (c in 0 until 3) it.input.put(c * n * n + y * n + x, DepthNet.quantize[v])
            }
            repeat(3) { _ -> it.run() }
            val times = ArrayList<Double>()
            val end = System.nanoTime() + seconds * 1_000_000_000L
            while (System.nanoTime() < end && !stop) {
                val a = System.nanoTime()
                it.run()
                val ms = (System.nanoTime() - a) / 1e6
                times += ms
                if (fps > 0) Thread.sleep((1000.0 / fps - ms).toLong().coerceAtLeast(0))
            }
            times.sort()
            fun at(x: Int, y: Int) = (it.output.get(y * n + x).toInt() and 0xFFFF) * DepthNet.OUT_SCALE
            val pm = getSystemService(PowerManager::class.java)
            return "modo=%s carga=%.0f ms · p50 %.1f · p95 %.1f · máx %.1f ms (%d) · cubo %.2f suelo cerca %.2f suelo lejos %.2f pared %.2f · térmico %d margen %.2f".format(
                mode, load, times[times.size / 2], times[times.size * 95 / 100], times.last(), times.size,
                at(260, 300), at(259, 510), at(100, 280), at(259, 60), pm.currentThermalStatus, pm.getThermalHeadroom(10))
        }
    }

    override fun onDestroy() { stop = true; super.onDestroy() }
}
