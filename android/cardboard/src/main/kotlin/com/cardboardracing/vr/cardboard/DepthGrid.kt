package com.cardboardracing.vr.cardboard

import kotlin.math.abs
import kotlin.math.ln

/**
 * Corrección local de la profundidad. La recta de [DepthFit] deja errores de un 5–10 % (el modelo no es exacto), que en la
 * unión de las dos cámaras son varios píxeles. Aquí se reparte lo que le falta en cada punto medido por estéreo entre sus
 * vecinos: cercanos en la imagen **y** a una distancia parecida, para que un objeto no arrastre a lo que tiene detrás.
 * Lejos de los puntos la corrección se desvanece y queda la recta.
 */
class DepthGrid {
    private val v = FloatArray(SIZE)       // suma de residuos por celda (con memoria de imágenes anteriores)
    private val k = FloatArray(SIZE)       // y de pesos
    private val oldV = FloatArray(SIZE)
    private val oldK = FloatArray(SIZE)
    private val fineV = FloatArray(SIZE)
    private val fineK = FloatArray(SIZE)
    private val wideV = FloatArray(SIZE)
    private val wideK = FloatArray(SIZE)
    private val tmp = FloatArray(SIZE)
    private val c = FloatArray(SIZE)       // corrección (1/m)
    private val row = FloatArray(NX * NZ)

    /**
     * Recalcula la corrección con [n] puntos: en las tangentes (x, y) de la ultra la recta da w (1/m) y la medida es w + error.
     * Los que no concuerdan con sus vecinos se descartan. De lo anterior se conserva la proporción [keep]: 0 si la cámara se ha
     * movido, casi 1 si está quieta. Devuelve cuántos puntos ha usado.
     */
    fun update(x: FloatArray, y: FloatArray, w: FloatArray, error: FloatArray, n: Int, keep: Float): Int {
        for (i in 0 until SIZE) { v[i] *= keep; k[i] *= keep }
        v.copyInto(oldV); k.copyInto(oldK)
        for (i in 0 until n) add(x[i], y[i], w[i], error[i])
        solve()
        oldV.copyInto(v); oldK.copyInto(k)
        var used = 0
        for (i in 0 until n) if (abs(error[i] - at(x[i], y[i], w[i])) < 0.12f + 0.12f * maxOf(w[i], 0f)) {
            add(x[i], y[i], w[i], error[i])
            used++
        }
        if (used < n) solve() // si no, vale la primera cuenta
        return used
    }

    private fun add(x: Float, y: Float, w: Float, error: Float) {
        val gx = (x + HALF_X) / CELL - 0.5f
        val gy = (y + HALF_Y) / CELL - 0.5f
        val gz = layer(w)
        val x0 = kotlin.math.floor(gx).toInt()
        val y0 = kotlin.math.floor(gy).toInt()
        val z0 = gz.toInt()
        for (i in 0 until 8) {
            val cx = x0 + (i and 1)
            val cy = y0 + (i shr 1 and 1)
            val cz = z0 + (i shr 2)
            if (cx < 0 || cx >= NX || cy < 0 || cy >= NY || cz >= NZ) continue
            val p = (if (i and 1 == 0) 1 - gx + x0 else gx - x0) * (if (i shr 1 and 1 == 0) 1 - gy + y0 else gy - y0) *
                (if (i shr 2 == 0) 1 - gz + z0 else gz - z0)
            val o = (cz * NY + cy) * NX + cx
            v[o] += p * error
            k[o] += p
        }
    }

    private fun solve() {
        v.copyInto(fineV); k.copyInto(fineK)
        smooth(fineV, 2, 1); smooth(fineK, 2, 1)
        fineV.copyInto(wideV); fineK.copyInto(wideK)
        smooth(wideV, 10, 1); smooth(wideK, 10, 1)
        for (i in 0 until SIZE) c[i] = (fineV[i] + 0.05f * wideV[i] / (wideK[i] + 0.002f)) / (fineK[i] + 0.05f)
    }

    /** Corrección en un punto donde la recta da [w]. */
    fun at(x: Float, y: Float, w: Float): Float {
        val gx = ((x + HALF_X) / CELL - 0.5f).coerceIn(0f, NX - 1.001f)
        slice(y)
        return pick(gx.toInt(), gx - gx.toInt(), layer(w))
    }

    /**
     * Escribe en [out] 1/z de cada píxel de la salida [raw] del modelo ([n]×[n], imagen entera de la ultra con intrínsecos
     * [k4]): recta [a]·[scale]·raw + [b] más la corrección, limitada a [min]–[max] y convertida con [encode]. Devuelve el valor más alto (lo más cercano).
     */
    fun bake(raw: ShortArray, n: Int, scale: Float, a: Float, b: Float, k4: FloatArray, min: Float, max: Float, encode: ShortArray, out: ShortArray): Float {
        var top = 0
        // Lo que depende solo del valor del modelo, en tablas de 4096.
        for (i in 0 until 4096) {
            val w = a * scale * (i * 16 + 8) + b
            line[i] = w
            layers[i] = layer(w)
        }
        for (i in 0 until n) columns[i] = ((((i + 0.5f) / n - k4[2]) / k4[0] + HALF_X) / CELL - 0.5f).coerceIn(0f, NX - 1.001f)
        val step = (encode.size - 1) / max
        for (j in 0 until n) {
            slice(-((j + 0.5f) / n - k4[3]) / k4[1])
            for (i in 0 until n) {
                val r = raw[j * n + i].toInt() and 0xFFFF shr 4
                val gx = columns[i]
                val x0 = gx.toInt()
                val w = line[r] + pick(x0, gx - x0, layers[r])
                val e = ((if (w < min) min else if (w > max) max else w) * step).toInt()
                if (e > top) top = e
                out[j * n + i] = encode[e]
            }
        }
        return top / step
    }

    private val line = FloatArray(4096)
    private val layers = FloatArray(4096)
    private val columns = FloatArray(1024)

    private fun slice(y: Float) {
        val gy = ((y + HALF_Y) / CELL - 0.5f).coerceIn(0f, NY - 1.001f)
        val y0 = gy.toInt()
        val f = gy - y0
        for (z in 0 until NZ) {
            val o = (z * NY + y0) * NX
            for (x in 0 until NX) row[z * NX + x] = c[o + x] + f * (c[o + NX + x] - c[o + x])
        }
    }

    private fun pick(x0: Int, fx: Float, gz: Float): Float {
        val z0 = gz.toInt()
        val fz = gz - z0
        val o = z0 * NX + x0
        val p = row[o] + fx * (row[o + 1] - row[o])
        val q = row[o + NX] + fx * (row[o + NX + 1] - row[o + NX])
        return p + fz * (q - p)
    }

    private fun smooth(a: FloatArray, flat: Int, deep: Int) {
        repeat(flat) { pass(a, 1, NX); pass(a, NX, NY) }
        repeat(deep) { pass(a, NX * NY, NZ) }
    }

    /** Media ponderada (1, 2, 1) con las celdas vecinas en un eje. */
    private fun pass(a: FloatArray, stride: Int, len: Int) {
        for (i in 0 until SIZE) {
            val p = i / stride % len
            tmp[i] = 0.5f * a[i] + 0.25f * ((if (p > 0) a[i - stride] else 0f) + (if (p < len - 1) a[i + stride] else 0f))
        }
        tmp.copyInto(a)
    }

    companion object {
        private const val NX = 26
        private const val NY = 20
        private const val NZ = 14
        private const val SIZE = NX * NY * NZ
        private const val CELL = 0.1f
        private const val HALF_X = 1.3f
        private const val HALF_Y = 1f

        /** Capa de una distancia: cada una abarca un 30 % más que la anterior. */
        private fun layer(w: Float) = ((ln(maxOf(w, 0f) + 0.15f) + 1.9f) / 0.28f).coerceIn(0f, NZ - 1.001f)
    }
}
