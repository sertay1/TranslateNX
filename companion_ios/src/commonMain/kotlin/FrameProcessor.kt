package com.sertay.translatenxbridge

import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlin.math.abs
import kotlin.math.max
import kotlin.math.min
import kotlin.math.round
import kotlin.math.sqrt

/** Köprünün uygulamaya haber verdikleri */
internal interface BridgeEvents {
    val settings: Settings
    /** Switch'ten bir işaret geldi */
    fun seen()
    fun translated(src: String, tr: String, ocrMs: Long, trMs: Long, netMs: Long)
    fun problem(title: String, detail: String)
    /** Overlay'in POST /settings isteği; bozuksa null */
    fun exchangeSettings(body: String): String?
}

/** Gelen kareyi okur, değişeni bulur ve çevirir (PC: bridge_server.py, Android: BridgeServer.kt ile aynı kurallar). */
internal class FrameProcessor(private val engine: Engine, private val events: BridgeEvents) {
    data class TrackedBox(
        var x: Double,
        var y: Double,
        var w: Double,
        var h: Double,
        var lines: Int,
        var style: Int,
        var bg: Int,
        var fg: Int,
        var src: String,
        var compact: String,
        var tr: String,
        var isNameplate: Boolean = false,
        var miss: Int = 0,
        var refThumb: ByteArray? = null,
        val lastChangeMs: Long = 0L
    ) {
        fun toOutput() = OutputBox(x, y, w, h, lines, style, bg, fg, src, tr)
    }

    data class StagedBox(
        val x: Double,
        val y: Double,
        val w: Double,
        val h: Double,
        val compact: String,
        val firstSeenMs: Long,
        val lastChangeMs: Long,
        val sawGrowth: Boolean,
        val stableFrames: Int,
        val typed: Boolean = false
    )

    /** Harf harf yazılan metnin ne zaman bittiğini oyundan öğrenir (PC: bridge_server.py TypingPace) */
    class TypingPace {
        var waitMs = 0L
            private set
        private var calm = 0

        /** Yazı gapMs durduktan sonra kaldığı yerden devam etti */
        fun paused(gapMs: Long) {
            if (gapMs in 251..3000) {
                waitMs = maxOf(waitMs, gapMs * 5 / 4 + 100).coerceAtMost(1500)
                calm = 0
            }
        }

        fun finished(typed: Boolean) {
            calm = if (typed) 0 else calm + 1
            if (calm >= 8) waitMs = 0
        }

        fun stillNeeded(complete: Boolean): Long = maxOf(if (complete) 280L else 450L, waitMs)
    }

    private val nounGuard = ProperNounGuard()

    /**
     * Tek bir Switch bağlantısının anlık akış durumu. Bağlantıyla doğar ve ölür; synced=false iken "aynı" yanıtı
     * verilmez, ekranın tam durumu (kutular veya temizle) gönderilir. (PC: bridge_server.py StreamSession)
     */
    class StreamSession {
        val mutex = Mutex()
        var key: String = ""
        var lastThumb: ByteArray? = null
        var boxes: List<TrackedBox> = emptyList()
        var staging: List<StagedBox> = emptyList()
        /** Az önce kaldırılan kutular ve anları: yazı hemen geri gelirse beklemeden geri konur */
        var recent: List<Pair<TrackedBox, Long>> = emptyList()
        var pending = false
        var synced = false
        val pace = TypingPace()

        fun reset(newKey: String) {
            key = newKey
            synced = false
            recent = emptyList()
            commit(null, emptyList(), emptyList(), false)
        }

        fun commit(thumb: ByteArray?, b: List<TrackedBox>, s: List<StagedBox>, p: Boolean) {
            lastThumb = thumb; boxes = b; staging = s; pending = p
        }

        fun finish(res: TranslateResult): TranslateResult {
            if (!res.ok) return res
            val wasSynced = synced
            synced = true
            if (!res.sameText || wasSynced) return res
            val visible = boxes.filter { !it.isNameplate }.map { it.toOutput() }
            return if (visible.isEmpty()) TranslateResult(ok = true, noText = true, ocrMs = res.ocrMs)
            else TranslateResult(ok = true, ocrMs = res.ocrMs, boxes = visible)
        }
    }

    /** 160x90 gri küçük resim: her hücre 4x4 noktanın ortalaması */
    private fun thumbnail(p: Picture): ByteArray {
        val cols = BridgeV2Protocol.THUMB_COLS
        val rows = BridgeV2Protocol.THUMB_ROWS
        val xs = IntArray(cols * 4) { it * p.width / (cols * 4) }
        val ys = IntArray(rows * 4) { it * p.height / (rows * 4) }
        val out = ByteArray(cols * rows)
        for (r in 0 until rows) for (c in 0 until cols) {
            var sum = 0
            for (j in 0 until 4) for (i in 0 until 4) {
                val v = p.rgb(xs[c * 4 + i], ys[r * 4 + j])
                sum += ((v shr 16) and 0xFF) * 77 + ((v shr 8) and 0xFF) * 150 + (v and 0xFF) * 29
            }
            out[r * cols + c] = (sum shr 12).toByte()
        }
        return out
    }

    private fun isFuzzySame(a: String, b: String): Boolean {
        if (a.isEmpty() || b.isEmpty()) return false
        if (a == b) return true
        val mn = min(a.length, b.length)
        val mx = max(a.length, b.length)
        if (a.length != b.length) {
            val shorter = if (a.length < b.length) a else b
            val longer = if (a.length < b.length) b else a
            if (shorter.length >= 3 && longer.startsWith(shorter)) return false
            if (abs(a.length - b.length) >= 2) {
                val pref = shorter.substring(0, max(3, shorter.length - 1).coerceAtMost(shorter.length))
                if (longer.startsWith(pref)) return false
            }
        }
        if (mn * 100 < mx * 91) return false
        var matches = 0
        for (i in 0 until mn) {
            if (a[i] == b[i] || (i + 1 < b.length && a[i] == b[i + 1]) || (i > 0 && a[i] == b[i - 1])) {
                matches++
            }
        }
        return matches * 100 >= mx * 93
    }

    /** cur, prev'in harf harf uzamış hali mi? (son iki harf yarım okunmuş olabilir) */
    private fun typedOn(cur: String, prev: String): Boolean =
        prev.length >= 2 && cur.length > prev.length && cur.startsWith(prev.take((prev.length - 2).coerceAtLeast(2)))

    private fun isGrowingFrom(cur: String, prev: String): Boolean {
        if (prev.length < 4 || cur.length < prev.length + 3) return false
        val pref = prev.substring(0, (prev.length - 2).coerceAtLeast(4))
        return cur.startsWith(pref)
    }

    private fun looksCompleteSentence(text: String, compact: String): Boolean {
        val t = text.trimEnd()
        return t.isNotEmpty() && compact.length >= 8 && t.last() in ".!?。！？…\"'”)]"
    }

    private fun rgbLuma(r: Int, g: Int, b: Int): Double =
        (0.2126 * r + 0.7152 * g + 0.0722 * b) / 255.0

    /**
     * Hibrit Gaminik + 3D Sinema renk örnekleyici:
     * Dış çerçeve standart sapması < 24 -> style=1 (oyun kutusu rengiyle birebir Gaminik yama),
     * >= 24 (dokulu 3D sahne) -> style=2 (yarı saydam koyu sinema hapı #0A0F18 + saf beyaz).
     */
    private fun sampleBoxColors(bmp: Picture, box: TextBox): Triple<Int, Int, Int> {
        val iw = bmp.width
        val ih = bmp.height
        if (iw < 4 || ih < 4) return Triple(0x0A0F18, 0xFFFFFF, 2)

        val x0 = round(box.x * iw).toInt().coerceIn(0, iw - 2)
        val y0 = round(box.y * ih).toInt().coerceIn(0, ih - 2)
        val x1 = round((box.x + box.w) * iw).toInt().coerceIn(x0 + 1, iw - 1)
        val y1 = round((box.y + box.h) * ih).toInt().coerceIn(y0 + 1, ih - 1)

        val ringR = ArrayList<Int>(48)
        val ringG = ArrayList<Int>(48)
        val ringB = ArrayList<Int>(48)
        val ty = (y0 - 4).coerceAtLeast(0)
        val by = (y1 + 4).coerceAtMost(ih - 1)
        val lx = (x0 - 4).coerceAtLeast(0)
        val rx = (x1 + 4).coerceAtMost(iw - 1)
        val sx = ((x1 - x0) / 10).coerceAtLeast(1)
        val sy = ((y1 - y0) / 6).coerceAtLeast(1)

        var px = x0
        while (px <= x1) {
            val p1 = bmp.rgb(px, ty)
            ringR.add((p1 shr 16) and 0xFF); ringG.add((p1 shr 8) and 0xFF); ringB.add(p1 and 0xFF)
            val p2 = bmp.rgb(px, by)
            ringR.add((p2 shr 16) and 0xFF); ringG.add((p2 shr 8) and 0xFF); ringB.add(p2 and 0xFF)
            px += sx
        }
        var py = y0
        while (py <= y1) {
            val p1 = bmp.rgb(lx, py)
            ringR.add((p1 shr 16) and 0xFF); ringG.add((p1 shr 8) and 0xFF); ringB.add(p1 and 0xFF)
            val p2 = bmp.rgb(rx, py)
            ringR.add((p2 shr 16) and 0xFF); ringG.add((p2 shr 8) and 0xFF); ringB.add(p2 and 0xFF)
            py += sy
        }
        val n = ringR.size
        if (n == 0) return Triple(0x0A0F18, 0xFFFFFF, 2)

        // Kenar varyansı: karmaşık 3D dokulu sahne ise style=2 koyu sinema hapına geç
        var mr = 0.0; var mg = 0.0; var mb = 0.0
        for (i in 0 until n) { mr += ringR[i]; mg += ringG[i]; mb += ringB[i] }
        mr /= n; mg /= n; mb /= n
        var vr = 0.0; var vg = 0.0; var vb = 0.0
        for (i in 0 until n) {
            val dr = ringR[i] - mr; val dg = ringG[i] - mg; val db = ringB[i] - mb
            vr += dr * dr; vg += dg * dg; vb += db * db
        }
        val ringStd = sqrt((vr + vg + vb) / (3.0 * n))
        val boxStyle = if (ringStd >= 24.0) 2 else 1

        ringR.sort(); ringG.sort(); ringB.sort()
        val mid = n / 2
        val bgR = ringR[mid]; val bgG = ringG[mid]; val bgB = ringB[mid]

        val inside = ArrayList<Long>(80)
        val ixStep = ((x1 - x0) / 10).coerceAtLeast(1)
        val iyStep = ((y1 - y0) / 6).coerceAtLeast(1)
        var iy = y0
        while (iy <= y1) {
            var ix = x0
            while (ix <= x1) {
                val p = bmp.rgb(ix, iy)
                val pr = (p shr 16) and 0xFF
                val pg = (p shr 8) and 0xFF
                val pb = p and 0xFF
                val d2 = ((pr - bgR) * (pr - bgR) + (pg - bgG) * (pg - bgG) + (pb - bgB) * (pb - bgB)).toLong()
                inside.add((d2 shl 24) or (p.toLong() and 0xFFFFFFL))
                ix += ixStep
            }
            iy += iyStep
        }

        val bgL = rgbLuma(bgR, bgG, bgB)
        var fgR: Int
        var fgG: Int
        var fgB: Int
        if (inside.isNotEmpty()) {
            inside.sortDescending()
            val topN = (inside.size / 4).coerceAtLeast(1)
            val frs = IntArray(topN); val fgs = IntArray(topN); val fbs = IntArray(topN)
            for (k in 0 until topN) {
                val rgb = (inside[k] and 0xFFFFFFL).toInt()
                frs[k] = (rgb shr 16) and 0xFF
                fgs[k] = (rgb shr 8) and 0xFF
                fbs[k] = rgb and 0xFF
            }
            frs.sort(); fgs.sort(); fbs.sort()
            fgR = frs[topN / 2]; fgG = fgs[topN / 2]; fgB = fbs[topN / 2]
        } else if (bgL < 0.42) {
            fgR = 248; fgG = 250; fgB = 255
        } else {
            fgR = 20; fgG = 24; fgB = 32
        }

        val fgL = rgbLuma(fgR, fgG, fgB)
        val contrast = (max(bgL, fgL) + 0.05) / (min(bgL, fgL) + 0.05)
        if (contrast < 4.5) {
            if (bgL < 0.42) {
                fgR = (fgR * 0.35 + 248 * 0.65).toInt().coerceIn(0, 255)
                fgG = (fgG * 0.35 + 250 * 0.65).toInt().coerceIn(0, 255)
                fgB = (fgB * 0.35 + 255 * 0.65).toInt().coerceIn(0, 255)
            } else {
                fgR = (fgR * 0.25 + 16 * 0.75).toInt().coerceIn(0, 255)
                fgG = (fgG * 0.25 + 20 * 0.75).toInt().coerceIn(0, 255)
                fgB = (fgB * 0.25 + 28 * 0.75).toInt().coerceIn(0, 255)
            }
        }
        return Triple((bgR shl 16) or (bgG shl 8) or bgB, (fgR shl 16) or (fgG shl 8) or fgB, boxStyle)
    }

    private fun rectMatchScore(
        ax: Double, ay: Double, aw: Double, ah: Double, aCompact: String,
        det: TextBox, detCompact: String
    ): Double {
        val ix0 = max(ax, det.x)
        val iy0 = max(ay, det.y)
        val ix1 = min(ax + aw, det.x + det.w)
        val iy1 = min(ay + ah, det.y + det.h)
        val inter = max(0.0, ix1 - ix0) * max(0.0, iy1 - iy0)
        val aArea = max(1e-6, aw * ah)
        val bArea = max(1e-6, det.w * det.h)
        val union = aArea + bArea - inter
        val iou = if (union > 1e-6) inter / union else 0.0
        if (iou >= 0.25) return iou + 0.5
        val contain = inter / min(aArea, bArea)
        if (contain >= 0.50) return 0.48 + contain * 0.2
        val dx = (ax + aw * 0.5) - (det.x + det.w * 0.5)
        val dy = (ay + ah * 0.5) - (det.y + det.h * 0.5)
        val dist = sqrt(dx * dx + dy * dy)
        val leftClose = abs(ax - det.x) <= 0.065 && abs(ay - det.y) <= 0.055
        if (leftClose || dist <= 0.075) return max(0.05, 0.45 - dist)
        if (aCompact.length >= 5 && detCompact.length >= 5 && abs(ay - det.y) <= 0.14) {
            val shorter = if (aCompact.length <= detCompact.length) aCompact else detCompact
            val longer = if (aCompact.length <= detCompact.length) detCompact else aCompact
            val prefLen = min(8, shorter.length - 1).coerceAtLeast(4)
            if (longer.startsWith(shorter.substring(0, prefLen))) return 0.35
        }
        return 0.0
    }

    suspend fun processFrame(
        session: StreamSession,
        jpegBytes: ByteArray,
        dst: String,
        streamMode: Boolean,
        resetStream: Boolean,
        advanceHint: Boolean,
        sceneHint: Boolean,
        netMs: Long = 0L,
        roi: CropRoi? = null,
        instantSub: Boolean = false
    ): TranslateResult = session.mutex.withLock {
        // Hata olursa oturum durumu ilerlemez: aynı kare yeniden gelince iş baştan denenir
        val res = try {
            processLocked(
                session, jpegBytes, dst, streamMode, resetStream, advanceHint, sceneHint, netMs, roi, instantSub
            )
        } catch (e: CancellationException) {
            throw e
        } catch (e: Exception) {
            events.problem(T("Unknown error"), e.message.orEmpty())
            TranslateResult(ok = false, error = e.message ?: T("Unknown error"))
        }
        if (streamMode) session.finish(res) else res
    }

    private suspend fun processLocked(
        ses: StreamSession,
        jpegBytes: ByteArray,
        dst: String,
        streamMode: Boolean,
        resetStream: Boolean,
        advanceHint: Boolean,
        sceneHint: Boolean,
        netMs: Long,
        roi: CropRoi? = null,
        instantSub: Boolean = false
    ): TranslateResult {
        if (jpegBytes.isEmpty()) {
            return TranslateResult(ok = false, error = "Empty image")
        }
        val cfg = events.settings
        val t0 = elapsedMs()

        // Dil / motor / bölge değiştiyse ekrandaki eski çeviriler geçersizdir
        val key = "$dst|$roi|${cfg.trEngine}|${cfg.ocrEngine}|${cfg.keepProperNouns}|${cfg.customNames}|${cfg.trOpts[cfg.trEngine]}"
        if (streamMode && (resetStream || key != ses.key)) ses.reset(key)

        val full = runCatching { host.decode(jpegBytes) }.getOrNull()
            ?: return TranslateResult(ok = false, error = "Invalid JPEG image")
        val bmp = if (roi != null) {
            val x0 = round(roi.rx * full.width).toInt().coerceIn(0, (full.width - 16).coerceAtLeast(0))
            val y0 = round(roi.ry * full.height).toInt().coerceIn(0, (full.height - 16).coerceAtLeast(0))
            val cw = round(roi.rw * full.width).toInt().coerceIn(minOf(16, full.width - x0), full.width - x0)
            val ch = round(roi.rh * full.height).toInt().coerceIn(minOf(16, full.height - y0), full.height - y0)
            full.crop(x0, y0, cw, ch)
        } else full

        // 1) 160x90 hızlı sahne farkı (bekleyen daktilo/silinme/tuş ipucu yoksa yazı okuma hiç çalışmaz!)
        var curThumb: ByteArray? = null
        var thumbDiff: ThumbDiff? = null
        if (streamMode) {
            val thumb = thumbnail(bmp)
            curThumb = thumb
            val prev = ses.lastThumb
            if (prev != null) {
                val diff = BridgeV2Protocol.computeThumbDiff(thumb, prev)
                thumbDiff = diff
                if (diff != null && diff.same && !ses.pending && !advanceHint && !sceneHint) {
                    val ms = (elapsedMs() - t0).coerceAtLeast(1)
                    return TranslateResult(ok = true, sameText = true, ocrMs = ms)
                }
            }
        }

        val boxes: List<TextBox>
        val colors: List<Triple<Int, Int, Int>>
        try {
            val rawBoxes = engine.recognize(bmp, cfg)
            boxes = rawBoxes.mapNotNull { b ->
                val cleaned = BridgeTextLogic.cleanOcrText(b.text)
                if (cleaned.isEmpty() || !BridgeTextLogic.isTranslatableLine(cleaned)) null
                else b.copy(text = cleaned)
            }
            colors = boxes.map { sampleBoxColors(bmp, it) }
        } catch (e: CancellationException) {
            throw e
        } catch (e: Exception) {
            events.problem("OCR", e.message ?: T("Unknown error"))
            return TranslateResult(ok = false, error = "OCR: ${e.message ?: T("Unknown error")}")
        }
        val ocrMs = (elapsedMs() - t0).coerceAtLeast(1)
        val isNameplates = boxes.map { cfg.keepProperNouns && nounGuard.isSpeakerNameplate(it, boxes) }

        // ─── NORMAL (TEK KARE) MODU ───
        if (!streamMode) {
            if (boxes.isEmpty()) {
                return TranslateResult(ok = true, noText = true, ocrMs = ocrMs)
            }
            val transIndices = boxes.indices.filter { !isNameplates[it] }
            if (transIndices.isEmpty()) {
                return TranslateResult(ok = true, noText = true, ocrMs = ocrMs)
            }
            val t1 = elapsedMs()
            val srcLines = transIndices.map { boxes[it].text }
            val trLines = try {
                engine.translateLines(srcLines, dst, cfg, nounGuard)
            } catch (e: CancellationException) {
                throw e
            } catch (e: Exception) {
                return translationFailed(e, ocrMs)
            }
            val trMs = (elapsedMs() - t1).coerceAtLeast(0)
            val outBoxes = transIndices.mapIndexed { k, bi ->
                val b = boxes[bi]
                val (bg, fg, style) = colors[bi]
                OutputBox(b.x, b.y, b.w, b.h, b.lineCount, style, bg, fg, b.text, trLines.getOrElse(k) { b.text })
            }
            events.translated(outBoxes.first().src, outBoxes.first().tr, ocrMs, trMs, netMs)
            return TranslateResult(ok = true, ocrMs = ocrMs, trMs = trMs, boxes = outBoxes)
        }

        // ─── ANLIK AKIŞ: SIFIR-GECİKMELİ TEMİZLİK + DAKTİLO TAMAMLANMA BEKLEMELİ IoU TAKİPÇİSİ ───
        val nowMs = elapsedMs()
        val prevBoxes = ses.boxes.map { it.copy() }
        val prevStaging = ses.staging

        val detCompacts = boxes.map { BridgeTextLogic.normalizeForDiff(it.text) }
        val hardScene = sceneHint || (thumbDiff?.sceneJump == true)

        // Aynı paragraf bir karede bütün, ötekinde parça parça okunabilir (ya da bir satırı atlanabilir): kutu yerinde kalsın
        val weak = detCompacts.mapIndexed { i, c -> Steady.isWeak(c, boxes[i].score) }
        val held = HashSet<Int>()
        val usedD = HashSet<Int>()
        var hasPending = false
        fun regionChanged(trk: TrackedBox, minMean: Double = 0.0) = BridgeV2Protocol.isBoxRegionChangedVsRef(
            curThumb, trk.refThumb, thumbDiff?.diffAbs, trk.x, trk.y, trk.w, trk.h, minMean
        )
        if (!hardScene) {
            for (ti in prevBoxes.indices) {
                val trk = prevBoxes[ti]
                if (trk.isNameplate) continue
                val parts = boxes.indices.filter { di ->
                    di !in usedD && !isNameplates[di] &&
                        boxes[di].let { Steady.shareInside(trk.x, trk.y, trk.w, trk.h, it.x, it.y, it.w, it.h) } >= 0.6
                }
                if (parts.isEmpty() || !parts.all { Steady.isPartOf(detCompacts[it], trk.compact) }) continue
                val full = parts.sumOf { detCompacts[it].length } >= 0.85 * trk.compact.length
                if (full && parts.size == 1) continue // olağan eşleşme
                if (full || !regionChanged(trk)) trk.miss = 0
                else if (trk.miss < 1) { trk.miss = 1; hasPending = true }
                else continue
                held.add(ti)
                usedD.addAll(parts)
            }
            for (di in boxes.indices) {
                if (di in usedD || isNameplates[di]) continue
                val det = boxes[di]
                val inner = prevBoxes.indices.filter { ti ->
                    ti !in held && !prevBoxes[ti].isNameplate &&
                        prevBoxes[ti].let { Steady.shareInside(det.x, det.y, det.w, det.h, it.x, it.y, it.w, it.h) } >= 0.6
                }
                if (inner.size >= 2 && inner.all { Steady.isPartOf(prevBoxes[it].compact, detCompacts[di]) } &&
                    inner.sumOf { prevBoxes[it].compact.length } >= 0.85 * detCompacts[di].length
                ) {
                    inner.forEach { prevBoxes[it].miss = 0 }
                    held.addAll(inner)
                    usedD.add(di)
                }
            }
        }

        val pairs = ArrayList<Triple<Double, Int, Int>>()
        for (ti in prevBoxes.indices) {
            val trk = prevBoxes[ti]
            for (di in boxes.indices) {
                if (ti in held || di in usedD) continue
                val sc = rectMatchScore(trk.x, trk.y, trk.w, trk.h, trk.compact, boxes[di], detCompacts[di])
                if (sc > 0.0) pairs.add(Triple(sc, ti, di))
            }
        }
        pairs.sortByDescending { it.first }

        val matchedT = HashMap<Int, Int>()
        val matchedD = HashSet<Int>()
        for ((_, ti, di) in pairs) {
            if (!matchedT.containsKey(ti) && !matchedD.contains(di)) {
                matchedT[ti] = di
                matchedD.add(di)
            }
        }

        val nextBoxes = ArrayList<TrackedBox>()
        val nextStaging = ArrayList<StagedBox>()
        val needTrIdx = ArrayList<Int>()
        val needTrTxt = ArrayList<String>()
        var changed = false
        val nextRecent = ses.recent.filter { nowMs - it.second < 2000 }.toMutableList()

        fun drop(trk: TrackedBox, mayReturn: Boolean = true) {
            if (trk.isNameplate) return
            changed = true
            if (mayReturn && !Steady.isWeak(trk.compact)) nextRecent.add(trk to nowMs)
        }

        fun findPrevStage(det: TextBox, detCompact: String): StagedBox? {
            var best: StagedBox? = null
            var bestSc = 0.0
            for (st in prevStaging) {
                val sc = rectMatchScore(st.x, st.y, st.w, st.h, st.compact, det, detCompact)
                if (sc > bestSc) { bestSc = sc; best = st }
            }
            return best
        }

        fun stageOrCommit(di: Int, grownFrom: TrackedBox? = null, doubt: Boolean = false) {
            val det = boxes[di]
            val detCompact = detCompacts[di]
            val (bg, fg, style) = colors[di]
            if (isNameplates[di]) {
                nextBoxes.add(
                    TrackedBox(det.x, det.y, det.w, det.h, det.lineCount, style, bg, fg, det.text, detCompact, det.text, true, 0, curThumb)
                )
                return
            }
            val back = nextRecent.firstOrNull { (r, _) ->
                isFuzzySame(detCompact, r.compact) && rectMatchScore(r.x, r.y, r.w, r.h, r.compact, det, detCompact) >= 0.45
            }
            if (back != null) {
                nextRecent.remove(back)
                nextBoxes.add(back.first.copy(x = det.x, y = det.y, w = det.w, h = det.h, lines = det.lineCount, miss = 0, refThumb = curThumb))
                changed = true
                return
            }
            val st = findPrevStage(det, detCompact)
            val isComplete = looksCompleteSentence(det.text, detCompact)

            val firstSeenMs: Long
            val lastChangeMs: Long
            val sawGrowth: Boolean
            val stableFrames: Int
            var typed = st?.typed ?: (grownFrom != null)
            if (st == null) {
                firstSeenMs = nowMs; lastChangeMs = nowMs; sawGrowth = typed; stableFrames = 0
                // Bu yazının başı çevrilip gösterilmişti: erken davranmışız, duraksamayı öğren
                if (grownFrom != null) ses.pace.paused(nowMs - grownFrom.lastChangeMs)
            } else {
                firstSeenMs = st.firstSeenMs
                val sizeSame = abs(det.w - st.w) <= 0.015 && abs(det.h - st.h) <= 0.015
                if (detCompact == st.compact && sizeSame) {
                    lastChangeMs = st.lastChangeMs; sawGrowth = st.sawGrowth; stableFrames = st.stableFrames + 1
                } else {
                    if (typedOn(detCompact, st.compact)) {
                        if (typed) ses.pace.paused(nowMs - st.lastChangeMs)
                        typed = true
                    }
                    lastChangeMs = nowMs; sawGrowth = true; stableFrames = 0
                }
            }

            val stillMs = nowMs - lastChangeMs
            val ready = when {
                weak[di] -> stillMs >= 600L && stableFrames >= 3
                // Kısa yazı ya da ekrandakinin biraz farklı okunmuşu: ikinci karede de aynıysa göster
                instantSub -> stableFrames >= 1 ||
                    (!doubt && ((grownFrom != null && detCompact.length >= 6) || st != null || isComplete || detCompact.length >= 12))
                (nowMs - firstSeenMs) >= (if (typed) 12_000L else 4500L) -> true
                typed -> stillMs >= ses.pace.stillNeeded(isComplete) && stableFrames >= 2
                sawGrowth -> stillMs >= 280L && stableFrames >= 2
                isComplete && detCompact.length >= 12 -> stillMs >= 160L && stableFrames >= 1
                else -> stillMs >= 260L && stableFrames >= 2
            }

            if (!ready) {
                nextStaging.add(StagedBox(det.x, det.y, det.w, det.h, detCompact, firstSeenMs, lastChangeMs, sawGrowth, stableFrames, typed))
                hasPending = true
                return
            }
            val nb = TrackedBox(det.x, det.y, det.w, det.h, det.lineCount, style, bg, fg, det.text, detCompact, det.text, false, 0, curThumb, lastChangeMs)
            ses.pace.finished(typed)
            needTrIdx.add(nextBoxes.size)
            needTrTxt.add(det.text)
            nextBoxes.add(nb)
            changed = true
        }

        for (ti in prevBoxes.indices) {
            val trk = prevBoxes[ti]
            val di = matchedT[ti]
            if (ti in held) {
                nextBoxes.add(trk)
            } else if (di != null) {
                val det = boxes[di]
                val detCompact = detCompacts[di]
                val (bg, fg, style) = colors[di]
                trk.miss = 0
                val pxUnchanged = !hardScene &&
                    !regionChanged(trk) &&
                    detCompact.length <= trk.compact.length + 1
                val same = isFuzzySame(detCompact, trk.compact)
                if (detCompact.isNotEmpty() && (same || pxUnchanged)) {
                    if (isNameplates[di] && !trk.isNameplate) {
                        trk.isNameplate = true
                        changed = true
                    }
                    val moved = same && (abs(det.x - trk.x) > 0.018 ||
                        abs(det.y - trk.y) > 0.018 ||
                        abs(det.w - trk.w) > 0.025 ||
                        abs(det.h - trk.h) > 0.022)
                    if (moved) {
                        trk.x = det.x; trk.y = det.y; trk.w = det.w; trk.h = det.h
                        trk.style = style; trk.bg = bg; trk.fg = fg; trk.refThumb = curThumb
                        if (!trk.isNameplate) changed = true
                    }
                    nextBoxes.add(trk)
                } else {
                    // Yazı değişti! Eski kutuyu anında kaldır, yenisi tam oturunca çevir!
                    // Yalnız birkaç harfi farklıysa okuma dalgalanmasıdır: yenisi kesinleşene kadar eskisi dursun.
                    val grown = typedOn(detCompact, trk.compact)
                    if (!hardScene && !grown && !isNameplates[di] && !trk.isNameplate && Steady.isSimilar(detCompact, trk.compact)) {
                        val before = nextBoxes.size
                        stageOrCommit(di, null, true)
                        if (nextBoxes.size == before) nextBoxes.add(trk)
                    } else {
                        drop(trk, !grown)
                        stageOrCommit(di, trk.takeIf { grown })
                    }
                }
            } else {
                // Yerine yeni bir yazı geldiyse eski çeviri onun üstünde bir kare bile kalmasın
                val replaced = boxes.indices.any {
                    !weak[it] && BridgeV2Protocol.boxesOverlap(trk.x, trk.y, trk.w, trk.h, boxes[it].x, boxes[it].y, boxes[it].w, boxes[it].h)
                }
                // Yazının yeri belirgin değiştiyse hemen sil. Yalnız arkası kıpırdadıysa yazı bir karelik okunamamış
                // olabilir; kutu yanıp sönmesin diye bir kare daha bekle
                trk.miss++
                if (!hardScene && !replaced && trk.miss < 2 && !regionChanged(trk, 12.0)) {
                    hasPending = true
                    nextBoxes.add(trk)
                } else drop(trk)
            }
        }

        for (di in boxes.indices) {
            if (di in matchedD || di in usedD) continue
            val det = boxes[di]
            // Gösterilen yazının içinden okunmuş kırıntı
            if (weak[di] && nextBoxes.any { Steady.shareInside(it.x, it.y, it.w, it.h, det.x, det.y, det.w, det.h) >= 0.6 }) continue
            stageOrCommit(di)
        }

        val t1 = elapsedMs()
        var trMs = 0L
        if (needTrTxt.isNotEmpty()) {
            val trLines = try {
                engine.translateLines(needTrTxt, dst, cfg, nounGuard)
            } catch (e: CancellationException) {
                throw e
            } catch (e: Exception) {
                return translationFailed(e, ocrMs)
            }
            trMs = (elapsedMs() - t1).coerceAtLeast(0)
            for (k in needTrIdx.indices) {
                nextBoxes[needTrIdx[k]].tr = trLines.getOrElse(k) { needTrTxt[k] }
            }
        }

        ses.commit(curThumb, nextBoxes, nextStaging, hasPending)
        ses.recent = nextRecent

        if (!changed) {
            return TranslateResult(ok = true, sameText = true, ocrMs = ocrMs)
        }
        val visibleBoxes = nextBoxes.filter { !it.isNameplate }
        if (visibleBoxes.isEmpty()) {
            return TranslateResult(ok = true, noText = true, ocrMs = ocrMs)
        }

        val outBoxes = visibleBoxes.map { it.toOutput() }
        if (needTrIdx.isNotEmpty()) {
            val first = nextBoxes[needTrIdx[0]]
            events.translated(first.src, first.tr, ocrMs, trMs, netMs)
        }
        return TranslateResult(ok = true, ocrMs = ocrMs, trMs = trMs, boxes = outBoxes)
    }

    private fun translationFailed(e: Exception, ocrMs: Long): TranslateResult {
        val msg = e.message ?: T("Unknown error")
        events.problem(T("Translation"), msg)
        return TranslateResult(ok = false, error = msg, ocrMs = ocrMs)
    }
}
