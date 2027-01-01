package com.sertay.translatenxbridge

/** Titreme önleyici: aynı yazının kare kare farklı okunması ekrana yansımaz (PC: bridge_server.py ile aynı kurallar). */
internal object Steady {
    /** inner kutusunun ne kadarı outer'ın içinde (0..1) */
    fun shareInside(ox: Double, oy: Double, ow: Double, oh: Double, ix: Double, iy: Double, iw: Double, ih: Double): Double {
        val w = minOf(ox + ow, ix + iw) - maxOf(ox, ix)
        val h = minOf(oy + oh, iy + ih) - maxOf(oy, iy)
        return if (w <= 0 || h <= 0) 0.0 else w * h / maxOf(1e-9, iw * ih)
    }

    /** part, whole'un bir bölümü mü? (birkaç harfi yanlış okunmuş olabilir) */
    fun isPartOf(part: String, whole: String): Boolean {
        if (part.isEmpty()) return false
        if (part in whole) return true
        if (part.length < 6) return false
        var best = 0
        var prev = IntArray(whole.length + 1)
        for (a in part) {
            val row = IntArray(whole.length + 1)
            for (j in whole.indices) if (whole[j] == a) {
                row[j + 1] = prev[j] + 1
                best = maxOf(best, row[j + 1])
            }
            prev = row
        }
        return best * 10 >= part.length * 6
    }

    /** Aynı yazının biraz farklı okunmuş hali mi? */
    fun isSimilar(a: String, b: String): Boolean {
        if (a.length < 4 || b.length < 4) return false
        var prev = IntArray(b.length + 1)
        for (c in a) {
            val row = IntArray(b.length + 1)
            for (j in b.indices) row[j + 1] = if (b[j] == c) prev[j] + 1 else maxOf(prev[j + 1], row[j])
            prev = row
        }
        return prev[b.length] * 2 * 100 >= (a.length + b.length) * 80
    }

    /** Desen, ikon ya da süs yanlışlıkla yazı sanılmış olabilir: çok kısa, hep aynı harf ("IIII") veya düşük güvenli okuma */
    fun isWeak(compact: String, score: Double = 1.0): Boolean = score < 0.45 ||
        (compact.length < 4 || compact.toSet().size < 3) && compact.none { it in '\u3040'..'\u30FF' || it in '\u4E00'..'\u9FFF' || it in '\uAC00'..'\uD7AF' }
}
