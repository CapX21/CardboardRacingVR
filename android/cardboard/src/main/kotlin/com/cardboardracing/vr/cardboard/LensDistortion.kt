package com.cardboardracing.vr.cardboard

import kotlin.math.abs
import kotlin.math.atan
import kotlin.math.min
import kotlin.math.sqrt
import kotlin.math.tan

/** Distorsión radial polinómica p' = p (1 + K1 r² + K2 r⁴ + …), r en unidades tan-ángulo. */
class RadialDistortion(private val k: FloatArray) {
    fun factor(r2: Float): Float {
        var rf = 1f
        var f = 1f
        for (ki in k) { rf *= r2; f += ki * rf }
        return f
    }

    fun distortRadius(r: Float) = r * factor(r * r)

    fun distort(x: Float, y: Float): FloatArray { val f = factor(x * x + y * y); return floatArrayOf(x * f, y * f) }

    /** Inversa numérica por el método de la secante (la distorsión es monótona en el rango útil). */
    fun distortInverse(x: Float, y: Float): FloatArray {
        val radius = sqrt(x * x + y * y)
        if (radius < 1e-7f) return floatArrayOf(0f, 0f)
        var r0 = radius / 2f
        var r1 = radius / 3f
        var dr0 = radius - distortRadius(r0)
        var it = 0
        while (abs(r1 - r0) > 1e-5f && it++ < 50) {
            val dr1 = radius - distortRadius(r1)
            val r2 = r1 - dr1 * ((r1 - r0) / (dr1 - dr0))
            r0 = r1; r1 = r2; dr0 = dr1
        }
        return floatArrayOf(r1 / radius * x, r1 / radius * y)
    }
}

/**
 * Geometría de un visor sobre una pantalla concreta (mismo modelo que el formato de Cardboard):
 * FOV visible por ojo y correspondencia pantalla → dirección de visión ("tan-ángulo virtual").
 *
 * Coordenadas: pantalla apaisada, x hacia la derecha, y hacia arriba, en metros desde la esquina inferior izquierda.
 */
class LensDistortion(val viewer: ViewerParams, val screenWidthM: Float, val screenHeightM: Float) {
    val distortion = RadialDistortion(viewer.distortionCoefficients)

    /** FOV por ojo en radianes: izquierda, derecha, abajo, arriba. Ojo izquierdo = 0. */
    val fov: Array<FloatArray>

    /** Centro de cada lente sobre la pantalla (m). */
    val lensCenterX = FloatArray(2)
    val lensCenterY: Float

    init {
        val d = viewer.screenToLensDistance
        lensCenterY = when (viewer.verticalAlignment) {
            ViewerParams.VerticalAlignment.CENTER -> screenHeightM / 2f
            ViewerParams.VerticalAlignment.BOTTOM -> viewer.trayToLensDistance - BORDER_M
            ViewerParams.VerticalAlignment.TOP -> screenHeightM - viewer.trayToLensDistance + BORDER_M
        }
        lensCenterX[0] = (screenWidthM - viewer.interLensDistance) / 2f
        lensCenterX[1] = (screenWidthM + viewer.interLensDistance) / 2f
        val outer = (screenWidthM - viewer.interLensDistance) / 2f
        val inner = viewer.interLensDistance / 2f
        val bottom = lensCenterY
        val top = screenHeightM - lensCenterY
        fun ang(m: Float) = atan(distortion.distortRadius(m / d))
        val maxDeg = viewer.leftEyeFovAngles
        val left = floatArrayOf(
            min(ang(outer), Math.toRadians(maxDeg[0].toDouble()).toFloat()),
            min(ang(inner), Math.toRadians(maxDeg[1].toDouble()).toFloat()),
            min(ang(bottom), Math.toRadians(maxDeg[2].toDouble()).toFloat()),
            min(ang(top), Math.toRadians(maxDeg[3].toDouble()).toFloat()),
        )
        fov = arrayOf(left, floatArrayOf(left[1], left[0], left[2], left[3]))
    }

    /**
     * Dirección vista a través de la lente (tan-ángulo virtual x, y) para un punto de la pantalla en metros.
     * El punto en pantalla, relativo al centro de la lente y dividido por la distancia pantalla-lente, se distorsiona.
     */
    fun virtualTan(eye: Int, xM: Float, yM: Float): FloatArray {
        val d = viewer.screenToLensDistance
        return distortion.distort((xM - lensCenterX[eye]) / d, (yM - lensCenterY) / d)
    }

    /** Inversa: punto de pantalla (m) donde se ve la dirección virtual (tx, ty). */
    fun screenPointFor(eye: Int, tx: Float, ty: Float): FloatArray {
        val d = viewer.screenToLensDistance
        val s = distortion.distortInverse(tx, ty)
        return floatArrayOf(s[0] * d + lensCenterX[eye], s[1] * d + lensCenterY)
    }

    /** Tangentes del FOV (izq, der, abajo, arriba) del ojo, más un margen [overscan] (fracción) para la reproyección. */
    fun fovTangents(eye: Int, overscan: Float = 0f): FloatArray = FloatArray(4) { tan(fov[eye][it]) * (1f + overscan) }

    /**
     * Malla del ojo: rejilla de n×n vértices que cubre su mitad de pantalla. Por vértice: posición NDC (x, y) de la
     * pantalla completa y tan-ángulo virtual (tx, ty). Índices de triángulos aparte.
     */
    fun mesh(eye: Int, n: Int = 40): Mesh {
        val verts = FloatArray(n * n * 4)
        val halfW = screenWidthM / 2f
        var p = 0
        for (j in 0 until n) for (i in 0 until n) {
            val u = i / (n - 1f)
            val v = j / (n - 1f)
            val xM = eye * halfW + u * halfW
            val yM = v * screenHeightM
            val t = virtualTan(eye, xM, yM)
            verts[p++] = xM / screenWidthM * 2f - 1f
            verts[p++] = yM / screenHeightM * 2f - 1f
            verts[p++] = t[0]
            verts[p++] = t[1]
        }
        val idx = ShortArray((n - 1) * (n - 1) * 6)
        var q = 0
        for (j in 0 until n - 1) for (i in 0 until n - 1) {
            val a = (j * n + i).toShort(); val b = (j * n + i + 1).toShort()
            val c = ((j + 1) * n + i).toShort(); val e = ((j + 1) * n + i + 1).toShort()
            idx[q++] = a; idx[q++] = b; idx[q++] = c; idx[q++] = b; idx[q++] = e; idx[q++] = c
        }
        return Mesh(verts, idx)
    }

    class Mesh(val vertices: FloatArray, val indices: ShortArray)

    companion object {
        /** Borde estándar entre bandeja y pantalla (igual que el SDK de Cardboard). */
        const val BORDER_M = 0.003f

        fun forScreen(viewer: ViewerParams, widthPx: Int, heightPx: Int, xdpi: Float, ydpi: Float) =
            LensDistortion(viewer, widthPx / xdpi * 0.0254f, heightPx / ydpi * 0.0254f)
    }
}
