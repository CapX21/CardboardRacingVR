package com.cardboardracing.vr.tracking

/** Últimas orientaciones de la cabeza, para saber cuál era en el instante de una imagen de la cámara. */
class PoseHistory(private val size: Int = 512) {
    private val times = LongArray(size)
    private val poses = arrayOfNulls<Quat>(size)
    private var count = 0

    /** Añade una muestra. Si [restart] (se ha recentrado), las anteriores son de otra referencia y se olvidan. */
    @Synchronized fun add(tNs: Long, q: Quat, restart: Boolean = false) {
        if (restart) count = 0
        if (count > 0 && tNs <= times[(count - 1) % size]) return
        if (count == Int.MAX_VALUE) count = 0
        times[count % size] = tNs
        poses[count % size] = q
        count++
    }

    /** Orientación en [tNs], entre las dos muestras vecinas. Fuera de lo guardado, la más cercana; null si no hay ninguna. */
    @Synchronized fun at(tNs: Long): Quat? {
        if (count == 0) return null
        val first = maxOf(0, count - size)
        var lo = first
        var hi = count - 1
        if (tNs <= times[lo % size]) return poses[lo % size]
        if (tNs >= times[hi % size]) return poses[hi % size]
        while (hi - lo > 1) {
            val m = (lo + hi) ushr 1
            if (times[m % size] <= tNs) lo = m else hi = m
        }
        val a = times[lo % size]
        return Quat.slerp(poses[lo % size]!!, poses[hi % size]!!, (tNs - a).toFloat() / (times[hi % size] - a))
    }
}
