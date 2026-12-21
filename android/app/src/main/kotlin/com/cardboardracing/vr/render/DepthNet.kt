package com.cardboardracing.vr.render

import ai.onnxruntime.OnnxTensor
import ai.onnxruntime.OrtEnvironment
import ai.onnxruntime.OrtSession
import ai.onnxruntime.UInt16Tensor
import android.content.Context
import android.system.Os
import android.util.Log
import com.cardboardracing.vr.BuildConfig
import java.io.File
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.nio.ShortBuffer

/**
 * Depth Anything V2 Small en el NPU del teléfono (ONNX Runtime + QNN). Entra una imagen RGB de [SIZE]×[SIZE] y sale la
 * inversa de la distancia, sin escala: mayor = más cerca.
 *
 * La app lleva el modelo ya compilado para el NPU del Snapdragon 8 Gen 3 ([install]); en otro teléfono el constructor
 * falla. Con [source] (el modelo original, solo en la prueba de depuración) lo compila y lo guarda en [compiled].
 * Se usa desde un solo hilo.
 */
class DepthNet(context: Context, compiled: File, source: File? = null, mode: String = "balanced") : AutoCloseable {
    private val env = OrtEnvironment.getEnvironment()
    private val session: OrtSession
    /** RGB plano (R, luego G, luego B), 16 bits con [quantize]. */
    val input: ShortBuffer = shorts(3 * SIZE * SIZE)
    val output: ShortBuffer = shorts(SIZE * SIZE)
    private val inTensor: OnnxTensor
    private val outTensor: OnnxTensor

    init {
        // El NPU busca aquí su biblioteca.
        Os.setenv("ADSP_LIBRARY_PATH", context.applicationInfo.nativeLibraryDir, true)
        val options = OrtSession.SessionOptions()
        options.setOptimizationLevel(OrtSession.SessionOptions.OptLevel.ALL_OPT)
        // Si algo no cabe en el NPU, mejor fallar que ir a la CPU a 1 fps.
        options.addConfigEntry("session.disable_cpu_ep_fallback", "1")
        if (source != null) {
            compiled.parentFile?.mkdirs()
            options.addConfigEntry("ep.context_enable", "1")
            options.addConfigEntry("ep.context_embed_mode", "0")
            options.addConfigEntry("ep.context_file_path", compiled.path)
        }
        options.addQnn(mapOf(
            "backend_path" to "libQnnHtp.so",
            "htp_performance_mode" to mode,
            "htp_graph_finalization_optimization_mode" to "3",
        ))
        session = env.createSession(source?.path ?: compiled.path, options)
        Log.i(TAG, "modelo ${if (source != null) "compilado" else "cargado"} (${mode})")
        inTensor = UInt16Tensor.create(env, input, longArrayOf(1, 3, SIZE.toLong(), SIZE.toLong()))
        outTensor = UInt16Tensor.create(env, output, longArrayOf(1, 1, SIZE.toLong(), SIZE.toLong()))
    }

    /** Lee [input] y deja el resultado en [output] (sin signo, × [OUT_SCALE]). */
    fun run() {
        session.run(mapOf(session.inputNames.first() to inTensor), emptySet(), mapOf(session.outputNames.first() to outTensor)).close()
    }

    override fun close() {
        inTensor.close()
        outTensor.close()
        session.close()
    }

    companion object {
        const val TAG = "CRVR-depth"
        const val SIZE = 518
        const val OUT_SCALE = 0.00020081116f
        private const val IN_SCALE = 2.1014328e-5f
        private const val IN_ZERO = 9979

        private val FILES = listOf("depth_npu_ctx_qnn.bin", "depth_npu_ctx.onnx")

        /** Copia el modelo compilado de los recursos a un archivo (el NPU no lo lee dentro del APK) y devuelve su ruta. */
        fun install(context: Context): File {
            val dir = File(context.filesDir, "depth-${BuildConfig.VERSION_CODE}")
            if (!File(dir, "ok").exists()) {
                dir.mkdirs()
                for (f in FILES) context.assets.open("depth/$f").use { i -> File(dir, f).outputStream().use { i.copyTo(it) } }
                File(dir, "ok").writeText("")
            }
            return File(dir, FILES.last())
        }

        /** Valor de entrada para cada nivel de color 0–255. */
        val quantize = ShortArray(256) { (Math.round(it / 255f / IN_SCALE) + IN_ZERO).coerceIn(0, 65535).toShort() }

        private fun shorts(n: Int) = ByteBuffer.allocateDirect(2 * n).order(ByteOrder.nativeOrder()).asShortBuffer()
    }
}
