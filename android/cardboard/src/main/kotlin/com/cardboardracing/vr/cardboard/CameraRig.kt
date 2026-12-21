package com.cardboardracing.vr.cardboard

/**
 * Colocación de la ultra gran angular respecto a la cámara principal, a partir de la calibración que publica Android
 * (LENS_POSE_ROTATION / LENS_POSE_TRANSLATION). Sirve para dibujar la ultra alrededor de la imagen de ARCore.
 *
 * Android da, por cámara, el giro de los ejes del teléfono a los de la cámara con x derecha de la imagen, **y abajo** y z
 * hacia delante; aquí (y en ARCore) la cámara es x derecha, y arriba, −z delante. Se pasa de uno a otro girando 180°
 * sobre x.
 */
object CameraRig {
    private fun flip(q: FloatArray) = floatArrayOf(q[0], -q[1], -q[2], q[3])
    private fun flipVec(v: FloatArray) = floatArrayOf(v[0], -v[1], -v[2])

    /** Rotación que pasa una dirección de los ejes de la principal a los de la ultra. */
    fun ultraFromMain(poseMain: FloatArray, poseUltra: FloatArray): FloatArray =
        ArMath.normalize(flip(ArMath.mul(poseUltra, ArMath.conj(poseMain))))

    /**
     * Lo que hay que sumar a la dirección (ya en ejes de la ultra, para un punto a 1 m) por no estar las dos lentes en el
     * mismo sitio. Para un punto a D metros se divide por D.
     */
    fun ultraOffset(poseMain: FloatArray, transMain: FloatArray, poseUltra: FloatArray, transUltra: FloatArray): FloatArray {
        val t = floatArrayOf(transUltra[0] - transMain[0], transUltra[1] - transMain[1], transUltra[2] - transMain[2])
        val inMain = flipVec(ArMath.rotate(poseMain, t))
        val v = ArMath.rotate(ultraFromMain(poseMain, poseUltra), inMain)
        return floatArrayOf(-v[0], -v[1], -v[2])
    }

    /**
     * Pose de una cámara (cámara → mundo) con la cabeza en [qHead], sin ARCore: [deviceToHead] pasa los ejes de la cabeza a
     * los del teléfono según el giro de la pantalla y [lensPose] es LENS_POSE_ROTATION.
     */
    fun cameraPose(qHead: FloatArray, deviceToHead: FloatArray, lensPose: FloatArray): FloatArray =
        ArMath.normalize(ArMath.mul(ArMath.mul(qHead, ArMath.conj(deviceToHead)), ArMath.mul(ArMath.conj(lensPose), floatArrayOf(1f, 0f, 0f, 0f))))

    /** Pose de la ultra (cámara → mundo) a partir de la de la principal en el mismo instante. */
    fun ultraPose(qMainToWorld: FloatArray, ultraFromMain: FloatArray): FloatArray =
        ArMath.mul(qMainToWorld, ArMath.conj(ultraFromMain))

    /**
     * Corrige el giro entre las dos lentes con un giro pequeño de la principal (rad, sobre sus ejes x, y, z). El que publica
     * el teléfono falla en unas décimas de grado: varios píxeles en la unión de las dos imágenes.
     */
    fun corrected(ultraFromMain: FloatArray, turn: FloatArray): FloatArray =
        ArMath.normalize(ArMath.mul(ultraFromMain, ArMath.conj(floatArrayOf(turn[0] / 2, turn[1] / 2, turn[2] / 2, 1f))))

    /**
     * Mejora [turn] con los desplazamientos verticales que quedan entre las dos imágenes (tangentes [x], píxeles [dy] hacia
     * abajo con [focal]). Las lentes están una al lado de la otra, así que ninguna distancia los explica: son error del giro
     * sobre x (todos iguales) o sobre z (crecen con x). El giro sobre y no se puede distinguir de la distancia.
     * [gain] es la parte del error que se corrige cada vez. Devuelve false si no hay datos suficientes.
     */
    fun refine(turn: FloatArray, x: FloatArray, dy: FloatArray, n: Int, focal: Float, gain: Float): Boolean {
        if (n < 40) return false
        val sorted = dy.copyOf(n).also { it.sort() }
        val mid = sorted[n / 2]
        var s = 0f; var sx = 0f; var sy = 0f; var sxx = 0f; var sxy = 0f
        for (i in 0 until n) {
            val e = (dy[i] - mid) / 0.5f
            val w = 1f / (1f + e * e)
            s += w; sx += w * x[i]; sy += w * dy[i]; sxx += w * x[i] * x[i]; sxy += w * x[i] * dy[i]
        }
        val det = s * sxx - sx * sx
        val slope = if (det > 0.01f * s * s) (s * sxy - sx * sy) / det else 0f // todos en la misma columna: no se ve el giro sobre z
        turn[0] -= gain * (sy - slope * sx) / s / focal
        turn[2] -= gain * slope / focal
        return true
    }

    /**
     * Distorsión radial de Android (kappa 1–3): por cuánto se multiplica la tangente ideal para caer en la imagen. Más allá
     * de [LIMIT] el polinomio no vale (llega a doblarse hacia dentro) y se mantiene el último valor.
     */
    fun distortion(x: Float, y: Float, d: FloatArray): Float {
        val r = minOf(x * x + y * y, LIMIT)
        return 1 + r * (d[0] + r * (d[1] + r * d[2]))
    }

    const val LIMIT = 1.4f
}
