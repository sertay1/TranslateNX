package com.sertay.translatenxbridge

import kotlinx.atomicfu.locks.SynchronizedObject
import kotlinx.atomicfu.locks.synchronized
import kotlin.concurrent.Volatile
import kotlin.math.abs
import kotlin.math.max
import kotlin.math.min

data class TextBox(
    val x: Double,
    val y: Double,
    val w: Double,
    val h: Double,
    val text: String,
    val lineCount: Int = 1,
    val score: Double = 1.0 // okuyucunun güveni (bilinmiyorsa 1)
)

object BridgeTextLogic {
    private fun isCjkChar(ch: Char): Boolean {
        val c = ch.code
        return c in 0x3040..0x30FF || c in 0x4E00..0x9FFF || c in 0xAC00..0xD7AF
    }

    /** Filters OCR garbage (single stray Latin char, pure numbers/timers, symbol clutter). */
    fun isTranslatableLine(text: String): Boolean {
        val s = text.trim()
        if (s.isEmpty()) return false
        var letters = 0
        var cjk = 0
        var digits = 0
        var nonSpace = 0
        for (ch in s) {
            if (!ch.isWhitespace()) nonSpace++
            when {
                isCjkChar(ch) -> { cjk++; letters++ }
                ch.isLetter() -> letters++
                ch.isDigit() -> digits++
            }
        }
        if (cjk >= 1) return true
        if (letters <= 1) return false
        if (s.length <= 2 && digits > 0) return false
        if (nonSpace >= 4 && letters * 3 < nonSpace) return false
        return true
    }

    private fun endsWithSentenceStop(s: String): Boolean {
        val t = s.trimEnd()
        return t.isNotEmpty() && t.last() in charArrayOf('.', '!', '?', '。', '！', '？', '…')
    }

    private fun endsWithColon(s: String): Boolean {
        val t = s.trimEnd()
        return t.isNotEmpty() && (t.last() == ':' || t.last() == '：')
    }

    private fun startsWithContinuation(s: String): Boolean {
        val t = s.trimStart()
        return t.isNotEmpty() && (t[0].isLowerCase() || t[0] in charArrayOf(',', '.', '!', '?', ';', ':', ')', ']', '"', '\''))
    }

    private fun isLikelySpeaker(s: String): Boolean {
        val t = s.trim()
        if (t.isEmpty() || t.length > 18 || endsWithSentenceStop(t) || endsWithColon(t)) return false
        val words = t.split(Regex("\\s+")).filter { it.isNotEmpty() }
        return words.size in 1..2 && words.all { it[0].isUpperCase() }
    }

    private data class BlockMeta(
        var lastX: Double,
        var lastR: Double,
        var lastY: Double,
        var lastBottom: Double,
        var lastCy: Double,
        var lastH: Double
    )

    private fun hasAnyTextChar(text: String): Boolean =
        text.any { isCjkChar(it) || it.isLetter() }

    private fun mergeSameLineHorizontal(rawBoxes: List<TextBox>): List<TextBox> {
        val items = rawBoxes.filter { hasAnyTextChar(it.text) }.map { it.copy(text = it.text.trim()) }
        if (items.size <= 1) return items

        val sorted = items.sortedWith(compareBy<TextBox>({ it.x }, { it.y }))
        val joined = mutableListOf<TextBox>()
        for (cur in sorted) {
            val cw = cur.w.coerceAtLeast(0.005)
            val ch = cur.h.coerceAtLeast(0.012)
            val cy1 = cur.y + ch
            val ccy = cur.y + ch * 0.5
            val curCharW = cw / cur.text.length.coerceAtLeast(1)

            var bestIdx = -1
            var bestGap = Double.MAX_VALUE
            for (i in joined.indices) {
                val blk = joined[i]
                val bw = blk.w.coerceAtLeast(0.005)
                val bh = blk.h.coerceAtLeast(0.012)
                val bx1 = blk.x + bw
                val by1 = blk.y + bh
                val bcy = blk.y + bh * 0.5

                val maxH = max(bh, ch)
                val minH = min(bh, ch)
                if (maxH / minH > 1.85) continue

                val yOv = min(by1, cy1) - max(blk.y, cur.y)
                if (yOv < minH * 0.42 && abs(bcy - ccy) > minH * 0.40) continue

                val hGap = cur.x - bx1
                val blkCharW = bw / blk.text.length.coerceAtLeast(1)
                val avgCw = max(blkCharW, curCharW)
                val maxGap = min(0.085, max(0.028, avgCw * 2.4))
                if (hGap < -avgCw * 0.9 || hGap > maxGap) continue
                if (blk.text.length + cur.text.length > 240) continue
                if (hGap < bestGap) {
                    bestGap = hGap
                    bestIdx = i
                }
            }

            if (bestIdx >= 0) {
                val blk = joined[bestIdx]
                val nx = min(blk.x, cur.x)
                val ny = min(blk.y, cur.y)
                val nr = max(blk.x + blk.w, cur.x + cw)
                val nb = max(blk.y + blk.h, cy1)
                val bt = blk.text.trimEnd()
                val ct = cur.text.trimStart()
                val combined = when {
                    bt.isNotEmpty() && ct.isNotEmpty() && isCjkChar(bt.last()) && isCjkChar(ct.first()) -> bt + ct
                    ct.isNotEmpty() && ct.first() in ",.!?;:)]" -> bt + ct
                    else -> "$bt $ct"
                }
                joined[bestIdx] = TextBox(nx, ny, (nr - nx).coerceAtLeast(0.02), (nb - ny).coerceAtLeast(0.02), combined, blk.lineCount, max(blk.score, cur.score))
            } else {
                joined.add(cur)
            }
        }
        return joined
    }

    /**
     * Two-stage merger: 1) joins same-line split words horizontally left-to-right,
     * 2) merges vertical paragraph lines into the nearest non-blocked line above (tilted-safe & speaker-safe).
     */
    fun mergeDialogueLines(rawBoxes: List<TextBox>): List<TextBox> {
        val horiz = mergeSameLineHorizontal(rawBoxes)
        val filtered = horiz.mapNotNull { b ->
            val cleaned = cleanOcrText(b.text)
            if (cleaned.isEmpty() || !isTranslatableLine(cleaned)) null else b.copy(text = cleaned)
        }
        if (filtered.size <= 1) return filtered

        val sorted = filtered.sortedWith(compareBy<TextBox>({ it.y }, { it.x }))
        val merged = mutableListOf<TextBox>()
        val metas = mutableListOf<BlockMeta>()

        for (cur in sorted) {
            val curTxt = cur.text
            val curH = cur.h.coerceAtLeast(0.012)
            val curR = cur.x + cur.w
            val curCx = cur.x + cur.w * 0.5
            val curBottom = cur.y + curH
            val curCy = cur.y + curH * 0.5
            val curCont = startsWithContinuation(curTxt)
            val curIsTag = endsWithColon(curTxt)

            var bestI = -1
            var bestDy = Double.MAX_VALUE
            for (i in merged.lastIndex downTo 0) {
                val blk = merged[i]
                val meta = metas[i]
                if (endsWithColon(blk.text)) continue

                val refH = meta.lastH.coerceAtLeast(0.012)
                val maxH = max(refH, curH)
                val minH = min(refH, curH)
                if (maxH / minH > (if (curCont) 2.45 else 1.85)) continue

                val dyCenter = curCy - meta.lastCy
                val maxGap = min(maxH * 1.15, 0.055)
                val vGap = cur.y - meta.lastBottom
                val tiltedNext = cur.y > meta.lastY + 0.008 && curBottom >= meta.lastBottom - 0.025 && dyCenter >= 0.005
                if (!tiltedNext && (dyCenter < minH * 0.22 || vGap < -minH * 0.55)) continue
                if (vGap > maxGap) continue

                val blkR = blk.x + blk.w
                val blkCx = blk.x + blk.w * 0.5
                val lastCx = (meta.lastX + meta.lastR) * 0.5

                if (cur.x > max(blkR, meta.lastR) + 0.025 || curR < min(blk.x, meta.lastX) - 0.025) continue

                var blocked = false
                for (k in merged.indices) {
                    if (k == i) continue
                    val km = metas[k]
                    if (km.lastY > meta.lastY + 0.005 && km.lastY < cur.y - 0.005) {
                        if (!(cur.x > km.lastR + 0.02 || curR < km.lastX - 0.02)) {
                            blocked = true
                            break
                        }
                    }
                }
                if (blocked) continue

                val alignedLeft = abs(cur.x - meta.lastX) <= 0.075 || abs(cur.x - blk.x) <= 0.065
                val alignedCenter = abs(curCx - lastCx) <= 0.080 || abs(curCx - blkCx) <= 0.075
                val tucked = cur.x >= blk.x - 0.030 && curR <= blkR + 0.040
                if (!alignedLeft && !alignedCenter && !tucked) continue

                if (blk.text.length + curTxt.length > 420) continue

                val shouldMerge = when {
                    curCont -> true
                    !endsWithSentenceStop(blk.text) -> {
                        val bothShortMenu = blk.lineCount == 1 && blk.text.length < 15 && curTxt.length < 15 && vGap > maxH * 0.30
                        val curStartsUpper = curTxt.isNotEmpty() && (curTxt[0].isUpperCase() || curTxt[0] in "\"'“‘(")
                        val speakerAbove = blk.lineCount == 1 && isLikelySpeaker(blk.text) &&
                            (curStartsUpper || blk.w < cur.w * 0.65 || curTxt.length >= 12 || vGap > maxH * 0.22)
                        !curIsTag && !bothShortMenu && !speakerAbove
                    }
                    else -> {
                        !curIsTag && vGap <= maxH * 0.60 &&
                            (blk.text.length >= 20 || blk.lineCount >= 2) &&
                            (abs(cur.x - meta.lastX) <= 0.065 || abs(cur.x - blk.x) <= 0.065)
                    }
                }

                if (shouldMerge && dyCenter < bestDy) {
                    bestDy = dyCenter
                    bestI = i
                }
            }

            if (bestI >= 0) {
                val blk = merged[bestI]
                val meta = metas[bestI]
                val blkR = blk.x + blk.w
                val nx = min(blk.x, cur.x)
                val ny = min(blk.y, cur.y)
                val nr = max(blkR, curR)
                val nb = max(blk.y + blk.h, curBottom)
                val combined = if (blk.text.endsWith("-") && blk.text.length > 2) {
                    blk.text.dropLast(1) + curTxt
                } else {
                    blk.text + " " + curTxt
                }
                merged[bestI] = TextBox(
                    x = nx,
                    y = ny,
                    w = (nr - nx).coerceAtLeast(0.02),
                    h = (nb - ny).coerceAtLeast(0.02),
                    text = combined,
                    lineCount = blk.lineCount + cur.lineCount.coerceAtLeast(1),
                    score = max(blk.score, cur.score)
                )
                meta.lastX = cur.x
                meta.lastR = curR
                meta.lastY = cur.y
                meta.lastBottom = curBottom
                meta.lastCy = curCy
                meta.lastH = curH
            } else {
                merged.add(cur)
                metas.add(BlockMeta(cur.x, curR, cur.y, curBottom, curCy, curH))
            }
        }
        return merged
    }

    fun normalizeForDiff(s: String): String =
        s.lowercase().replace(Regex("\\s+"), " ").trim()

    data class ScriptCharCounts(val kana: Int, val hangul: Int, val cjk: Int)

    fun countScriptChars(boxes: List<TextBox>): ScriptCharCounts {
        var kana = 0
        var hangul = 0
        var cjk = 0
        for (b in boxes) {
            for (ch in b.text) {
                val c = ch.code
                when {
                    c in 0x3040..0x30FF -> kana++
                    c in 0xAC00..0xD7AF || c in 0x1100..0x11FF -> hangul++
                    c in 0x4E00..0x9FFF -> cjk++
                }
            }
        }
        return ScriptCharCounts(kana, hangul, cjk)
    }

    /** True when OCR output is empty or mostly non-word garbage (triggers one-time CJK auto-probe). */
    fun needsScriptFallback(boxes: List<TextBox>): Boolean {
        if (boxes.isEmpty()) return true
        var cjkLike = 0
        var letters = 0
        var nonSpace = 0
        var word2Plus = 0
        var curRun = 0
        for (b in boxes) {
            for (ch in b.text) {
                if (!ch.isWhitespace()) nonSpace++
                if (isCjkChar(ch)) {
                    cjkLike++
                    letters++
                    curRun = 0
                } else if (ch.isLetter()) {
                    letters++
                    curRun++
                    if (curRun == 2) word2Plus++
                } else {
                    curRun = 0
                }
            }
            curRun = 0
        }
        if (cjkLike >= 2) return false
        if (nonSpace == 0 || word2Plus == 0) return true
        return letters * 100 < nonSpace * 55
    }

    private val DE_WORDS = setOf(
        "der", "die", "das", "und", "nicht", "ich", "ist", "ein", "eine", "wir", "mit",
        "auf", "für", "haben", "sind", "aber", "auch", "noch", "wird", "kann", "hier", "oder", "wenn"
    )
    private val FR_WORDS = setOf(
        "le", "la", "les", "des", "une", "est", "que", "qui", "dans", "pour", "pas",
        "avec", "vous", "nous", "mais", "tout", "sont", "cette", "elle", "ils", "suis", "très", "bonjour"
    )
    private val ES_WORDS = setOf(
        "el", "los", "las", "una", "que", "por", "con", "para", "está", "pero", "como",
        "más", "esto", "hola", "gracias", "muy", "tengo", "quiero", "donde", "cuando", "eres", "todo"
    )
    private val TR_WORDS = setOf(
        "bir", "ve", "bu", "için", "değil", "ama", "çok", "daha", "gibi", "olan",
        "var", "yok", "ben", "sen", "biz", "nasıl", "neden", "şimdi", "burada", "teşekkürler"
    )
    private val PT_WORDS = setOf(
        "não", "você", "com", "para", "uma", "está", "isso", "muito", "obrigado", "aqui", "mais", "tudo"
    )
    private val IT_WORDS = setOf(
        "che", "non", "per", "sono", "della", "questo", "anche", "tutto", "ciao", "grazie", "dove", "perché"
    )
    private val WORD_SPLIT_REGEX = Regex("[^\\p{L}]+")

    fun detectSourceLang(text: String, ocrScript: String): String {
        var jpKana = 0
        var hangul = 0
        var cjk = 0
        var cyrillic = 0
        var ukrSpec = 0
        var greek = 0
        var arabic = 0
        var thai = 0
        var devanagari = 0

        var deScore = 0
        var frScore = 0
        var esScore = 0
        var trScore = 0
        var ptScore = 0
        var itScore = 0

        for (ch in text) {
            val c = ch.code
            when {
                c in 0x3040..0x30FF -> jpKana++
                c in 0xAC00..0xD7AF || c in 0x1100..0x11FF -> hangul++
                c in 0x4E00..0x9FFF -> cjk++
                c in 0x0400..0x04FF -> {
                    cyrillic++
                    if (ch in "їєґіЇЄҐІ") ukrSpec++
                }
                c in 0x0370..0x03FF -> greek++
                c in 0x0600..0x06FF -> arabic++
                c in 0x0E00..0x0E7F -> thai++
                c in 0x0900..0x097F -> devanagari++
                ch == 'ß' -> deScore += 3
                ch == 'ñ' || ch == 'Ñ' || ch == '¿' || ch == '¡' -> esScore += 3
                ch in "ğşıĞŞİ" -> trScore += 3
                ch in "ãõÃÕ" -> ptScore += 3
                ch in "äÄ" -> deScore += 2
                ch in "öüÖÜ" -> { deScore += 1; trScore += 1 }
                ch in "èêëàâœùûôîÈÊËÀÂŒÙÛÔÎ" -> frScore += 2
                ch in "éÉ" -> { frScore += 1; esScore += 1; ptScore += 1; itScore += 1 }
                ch in "çÇ" -> { frScore += 1; trScore += 1; ptScore += 1 }
                ch in "áíóúÁÍÓÚ" -> { esScore += 1; ptScore += 1 }
            }
        }

        return when {
            jpKana > 0 -> "ja"
            hangul > 0 -> "ko"
            cjk > 0 -> if (ocrScript == "japanese") "ja" else "zh"
            cyrillic >= 2 -> if (ukrSpec > 0) "uk" else "ru"
            greek >= 2 -> "el"
            arabic >= 2 -> "ar"
            thai >= 2 -> "th"
            devanagari >= 2 -> "hi"
            else -> {
                val words = text.lowercase().split(WORD_SPLIT_REGEX).filter { it.length >= 2 }
                for (w in words) {
                    if (w in DE_WORDS) deScore += 2
                    if (w in FR_WORDS) frScore += 2
                    if (w in ES_WORDS) esScore += 2
                    if (w in TR_WORDS) trScore += 2
                    if (w in PT_WORDS) ptScore += 2
                    if (w in IT_WORDS) itScore += 2
                }
                val best = listOf(
                    "de" to deScore,
                    "fr" to frScore,
                    "es" to esScore,
                    "tr" to trScore,
                    "pt" to ptScore,
                    "it" to itScore
                ).maxByOrNull { it.second }
                if (best != null && best.second >= 3) best.first else "en"
            }
        }
    }

    private val EDGE_NOISE_REGEX = Regex("^[\\s▼▲◄►▸▹●○◆◇★☆■□▪▫|_~•·]+|[\\s▼▲◄►▸▹●○◆◇★☆■□▪▫|_~•·]+$")
    private val HYPHEN_WRAP_REGEX = Regex("([A-Za-z]{2,})-\\s+([a-z]{2,})")
    private val SPLIT_APOS_REGEX = Regex("([A-Za-z])\\s*['’]\\s*([a-z]{1,2})\\b")

    /** OCR sonrası kenar ikon gürültüsünü, satır sonu tirelerini ve bozuk kesme işaretlerini temizler. */
    fun cleanOcrText(text: String): String {
        var t = text.replace(Regex("\\s+"), " ").trim()
        if (t.isEmpty()) return ""
        t = EDGE_NOISE_REGEX.replace(t, "").trim()
        t = HYPHEN_WRAP_REGEX.replace(t, "$1$2")
        t = SPLIT_APOS_REGEX.replace(t, "$1'$2")
        return t.replace(Regex("\\s+"), " ").trim()
    }

    fun normalizeGoogleLang(code: String): String = when (val c = code.lowercase().trim()) {
        "zh" -> "zh-CN"
        "fil" -> "tl"
        "" -> "tr"
        else -> c
    }

    fun sourceHintForGoogle(ocrScript: String): String = when (ocrScript) {
        "japanese" -> "ja"
        "chinese" -> "zh-CN"
        "korean" -> "ko"
        else -> "auto"
    }

    fun parseGoogleVisionResponse(jsonBody: String, imgW: Double, imgH: Double): List<TextBox> {
        val wNorm = imgW.coerceAtLeast(1.0)
        val hNorm = imgH.coerceAtLeast(1.0)
        val root = JSONObject(jsonBody)
        val firstResp = root.optJSONArray("responses")?.optJSONObject(0) ?: return emptyList()
        val raw = mutableListOf<TextBox>()

        fun extractBoxFromPoly(poly: JSONObject?): DoubleArray? {
            val verts = poly?.optJSONArray("vertices") ?: return null
            if (verts.length() == 0) return null
            var minX = Double.MAX_VALUE
            var minY = Double.MAX_VALUE
            var maxX = Double.MIN_VALUE
            var maxY = Double.MIN_VALUE
            for (i in 0 until verts.length()) {
                val v = verts.optJSONObject(i) ?: continue
                val vx = v.optDouble("x", 0.0)
                val vy = v.optDouble("y", 0.0)
                if (vx < minX) minX = vx
                if (vy < minY) minY = vy
                if (vx > maxX) maxX = vx
                if (vy > maxY) maxY = vy
            }
            if (minX == Double.MAX_VALUE) return null
            val x = (minX / wNorm).coerceIn(0.0, 0.98)
            val y = (minY / hNorm).coerceIn(0.0, 0.98)
            val w = ((maxX - minX) / wNorm).coerceIn(0.02, 1.0 - x)
            val h = ((maxY - minY) / hNorm).coerceIn(0.02, 1.0 - y)
            return doubleArrayOf(x, y, w, h)
        }

        val full = firstResp.optJSONObject("fullTextAnnotation")
        val pages = full?.optJSONArray("pages")
        if (pages != null && pages.length() > 0) {
            for (pi in 0 until pages.length()) {
                val blocks = pages.optJSONObject(pi)?.optJSONArray("blocks") ?: continue
                for (bi in 0 until blocks.length()) {
                    val paras = blocks.optJSONObject(bi)?.optJSONArray("paragraphs") ?: continue
                    for (qi in 0 until paras.length()) {
                        val para = paras.optJSONObject(qi) ?: continue
                        val words = para.optJSONArray("words") ?: continue
                        val lineSb = StringBuilder()
                        var lMinX = Double.MAX_VALUE
                        var lMinY = Double.MAX_VALUE
                        var lMaxX = Double.MIN_VALUE
                        var lMaxY = Double.MIN_VALUE

                        fun flushLine() {
                            val txt = lineSb.toString().trim()
                            if (txt.isNotEmpty() && lMinX != Double.MAX_VALUE) {
                                val x = (lMinX / wNorm).coerceIn(0.0, 0.98)
                                val y = (lMinY / hNorm).coerceIn(0.0, 0.98)
                                val w = ((lMaxX - lMinX) / wNorm).coerceIn(0.02, 1.0 - x)
                                val h = ((lMaxY - lMinY) / hNorm).coerceIn(0.02, 1.0 - y)
                                raw.add(TextBox(x, y, w, h, txt, 1))
                            }
                            lineSb.clear()
                            lMinX = Double.MAX_VALUE
                            lMinY = Double.MAX_VALUE
                            lMaxX = Double.MIN_VALUE
                            lMaxY = Double.MIN_VALUE
                        }

                        for (wi in 0 until words.length()) {
                            val word = words.optJSONObject(wi) ?: continue
                            val verts = word.optJSONObject("boundingBox")?.optJSONArray("vertices")
                            if (verts != null) {
                                for (vi in 0 until verts.length()) {
                                    val v = verts.optJSONObject(vi) ?: continue
                                    val vx = v.optDouble("x", 0.0)
                                    val vy = v.optDouble("y", 0.0)
                                    if (vx < lMinX) lMinX = vx
                                    if (vy < lMinY) lMinY = vy
                                    if (vx > lMaxX) lMaxX = vx
                                    if (vy > lMaxY) lMaxY = vy
                                }
                            }
                            val syms = word.optJSONArray("symbols") ?: continue
                            var breakType = ""
                            for (si in 0 until syms.length()) {
                                val sym = syms.optJSONObject(si) ?: continue
                                lineSb.append(sym.optString("text", ""))
                                val bt = sym.optJSONObject("property")
                                    ?.optJSONObject("detectedBreak")
                                    ?.optString("type", "") ?: ""
                                if (bt.isNotEmpty()) breakType = bt
                            }
                            when (breakType) {
                                "SPACE", "SURE_SPACE" -> lineSb.append(' ')
                                "EOL_SURE_SPACE", "LINE_BREAK" -> flushLine()
                                "HYPHEN" -> lineSb.append('-')
                            }
                        }
                        flushLine()
                    }
                }
            }
        } else {
            val anns = firstResp.optJSONArray("textAnnotations")
            if (anns != null && anns.length() > 1) {
                for (i in 1 until anns.length()) {
                    val ann = anns.optJSONObject(i) ?: continue
                    val txt = ann.optString("description", "").trim()
                    if (txt.isEmpty()) continue
                    val rect = extractBoxFromPoly(ann.optJSONObject("boundingPoly")) ?: continue
                    raw.add(TextBox(rect[0], rect[1], rect[2], rect[3], txt, 1))
                }
            }
        }
        return mergeDialogueLines(raw)
    }

    fun parseOcrSpaceResponse(jsonBody: String, imgW: Double, imgH: Double): List<TextBox> {
        val wNorm = imgW.coerceAtLeast(1.0)
        val hNorm = imgH.coerceAtLeast(1.0)
        val root = JSONObject(jsonBody)
        val parsed = root.optJSONArray("ParsedResults") ?: return emptyList()
        val raw = mutableListOf<TextBox>()

        for (pi in 0 until parsed.length()) {
            val res = parsed.optJSONObject(pi) ?: continue
            val lines = res.optJSONObject("TextOverlay")?.optJSONArray("Lines") ?: continue
            for (li in 0 until lines.length()) {
                val line = lines.optJSONObject(li) ?: continue
                val txt = line.optString("LineText", "").trim()
                if (txt.isEmpty()) continue
                val words = line.optJSONArray("Words")
                var minX = Double.MAX_VALUE
                var minY = Double.MAX_VALUE
                var maxX = Double.MIN_VALUE
                var maxY = Double.MIN_VALUE
                if (words != null && words.length() > 0) {
                    for (wi in 0 until words.length()) {
                        val w = words.optJSONObject(wi) ?: continue
                        val left = w.optDouble("Left", 0.0)
                        val top = w.optDouble("Top", 0.0)
                        val width = w.optDouble("Width", 0.0)
                        val height = w.optDouble("Height", 0.0)
                        if (left < minX) minX = left
                        if (top < minY) minY = top
                        if (left + width > maxX) maxX = left + width
                        if (top + height > maxY) maxY = top + height
                    }
                }
                if (minX == Double.MAX_VALUE) {
                    minX = 0.05 * wNorm
                    minY = line.optDouble("MinTop", 0.0)
                    maxX = 0.95 * wNorm
                    maxY = minY + line.optDouble("MaxHeight", 0.04 * hNorm)
                }
                val x = (minX / wNorm).coerceIn(0.0, 0.98)
                val y = (minY / hNorm).coerceIn(0.0, 0.98)
                val w = ((maxX - minX) / wNorm).coerceIn(0.02, 1.0 - x)
                val h = ((maxY - minY) / hNorm).coerceIn(0.02, 1.0 - y)
                raw.add(TextBox(x, y, w, h, txt, 1))
            }
        }
        return mergeDialogueLines(raw)
    }

    fun parseQueryParams(pathWithQuery: String): Map<String, String> {
        val qIdx = pathWithQuery.indexOf('?')
        if (qIdx < 0 || qIdx + 1 >= pathWithQuery.length) return emptyMap()
        val out = LinkedHashMap<String, String>()
        for (pair in pathWithQuery.substring(qIdx + 1).split('&')) {
            if (pair.isEmpty()) continue
            val eq = pair.indexOf('=')
            if (eq > 0) {
                out[pair.substring(0, eq)] = pair.substring(eq + 1)
            }
        }
        return out
    }
}

/**
 * Konuşmacı etiketlerini ve cümle içi özel isimleri (Cobra, Bancho Sushi, Zelda vb.) çevirmeden korur.
 */
class ProperNounGuard {
    companion object {
        private val UI_COMMON_WORDS = setOf(
            "start", "continue", "back", "next", "skip", "save", "load", "options", "settings", "exit", "quit",
            "cancel", "yes", "no", "ok", "okay", "confirm", "close", "open", "help", "pause", "resume", "retry",
            "menu", "map", "shop", "store", "buy", "sell", "use", "equip", "item", "items", "skill", "skills",
            "magic", "attack", "defend", "run", "wait", "talk", "speak", "examine", "check", "status", "stats",
            "party", "quest", "quests", "mission", "missions", "inventory", "weapons", "weapon", "armor",
            "journal", "log", "controls", "audio", "video", "language", "credits", "press", "hold", "move",
            "jump", "dive", "swim", "fish", "cook", "serve", "craft", "upgrade", "delete", "reset", "apply",
            "done", "ready", "play", "stop", "mute", "easy", "normal", "hard", "auto", "fast", "slow", "day",
            "night", "morning", "afternoon", "evening", "today", "tomorrow", "yesterday", "chapter", "stage",
            "floor", "room", "area", "zone", "boss", "enemy", "ally", "hero", "player", "score", "time", "money",
            "gold", "coins", "rank", "reward", "bonus", "warning", "error", "notice", "tip", "hint", "info",
            "details", "history", "search", "filter", "sort", "all", "none", "more", "less", "empty", "full",
            "locked", "unlocked", "new", "old", "rare", "epic", "legendary", "common", "accept", "decline",
            "enter", "leave", "stay", "go", "come", "look", "take", "give", "drop", "eat", "drink", "sleep",
            "rest", "heal", "revive", "trade", "repair", "select", "change", "edit", "undo", "redo", "clear",
            "remove", "add", "create", "join", "home", "world", "local", "online", "offline", "solo", "story",
            "mode", "tutorial", "practice", "training", "arcade", "campaign", "survival", "versus", "custom",
            "default", "classic", "north", "south", "east", "west", "left", "right", "up", "down", "top",
            "bottom", "center", "inside", "outside", "found", "lost", "received", "obtained", "equipped",
            "learned", "completed", "failed", "cleared", "active", "inactive", "enabled", "disabled", "on", "off",
            "true", "false", "high", "medium", "low", "ultra", "max", "min", "volume", "music", "sound", "sfx",
            "voice", "subtitles", "brightness", "fullscreen", "windowed", "vibration", "camera", "profile",
            "account", "friends", "achievements", "gallery", "extras", "manual", "guide", "about", "loading",
            "victory", "defeat", "game", "over", "level", "hello", "hey", "hi", "bye", "goodbye", "welcome",
            "please", "thanks", "thank", "sorry", "really", "what", "why", "who", "where", "when", "how",
            "here", "there", "now", "then", "never", "always", "maybe", "sure", "fine", "good", "bad", "great",
            "nice", "cool", "wow", "oh", "ah", "uh", "hm", "hmm", "huh", "listen", "careful", "hurry", "quick",
            "danger", "safe", "monday", "tuesday", "wednesday", "thursday", "friday", "saturday", "sunday",
            "january", "february", "march", "april", "may", "june", "july", "august", "september", "october",
            "november", "december", "english", "turkish", "japanese", "chinese", "korean", "french", "german",
            "spanish", "italian", "russian", "portuguese", "the", "this", "that", "these", "those", "my", "your",
            "his", "her", "our", "their", "its", "and", "but", "for", "with", "from", "into", "after", "before",
            "under", "over", "again", "very", "just", "only", "also", "still", "even", "well", "too", "king",
            "queen", "prince", "princess", "lord", "lady", "sir", "captain", "chef", "doctor", "professor",
            "master", "general", "mayor", "elder", "agent", "guard", "merchant", "villager", "stranger",
            "unknown", "system", "narrator", "fish", "sushi", "shark", "ocean", "sea", "boat", "ship", "sword",
            "shield", "potion", "key", "door", "chest", "box", "bag", "ring", "stone", "crystal", "fire", "water",
            "ice", "wind", "earth", "light", "dark", "power", "energy", "health", "stamina", "mana", "oxygen"
        )
        private val KEEP_HONORIFICS = setOf("dr.", "mr.", "mrs.", "ms.", "prof.", "st.")
        private val ROLE_TITLES = setOf("princess", "prince", "king", "queen", "captain", "capt.", "chef", "sir", "lady", "lord", "master", "general", "mayor", "elder", "agent")
        private val SENT_START_NON_NAMES = setOf(
            "well", "hey", "wait", "please", "yes", "no", "now", "then", "here", "there", "actually", "however",
            "meanwhile", "finally", "first", "second", "third", "sorry", "thanks", "thank", "look", "listen",
            "come", "oh", "ah", "uh", "ugh", "hm", "hmm", "huh", "wow", "sure", "fine", "okay", "ok", "still",
            "also", "plus", "anyway", "besides", "instead", "otherwise", "indeed", "perhaps", "maybe", "surely",
            "clearly", "honestly", "luckily", "sadly", "unfortunately", "fortunately", "therefore", "apparently",
            "obviously", "suddenly", "slowly", "quickly", "quietly", "carefully", "stop", "hold", "remember",
            "seriously", "really", "basically", "hello", "hi", "bye", "goodbye", "welcome", "alright", "right",
            "great", "good", "nice", "cool", "yo", "whoa", "oops", "phew", "man", "boy", "girl", "kid",
            "friend", "partner", "boss", "chief", "sir", "captain", "doctor", "professor", "chef"
        )
        private val POSSESSIVE_COMMON = setOf(
            "today", "tomorrow", "yesterday", "everyone", "everybody", "someone", "somebody", "anyone", "anybody",
            "nobody", "nothing", "everything", "who", "what", "where", "when", "why", "how", "that", "this",
            "there", "here", "he", "she", "it", "let", "one", "life", "world", "time", "god", "king", "queen",
            "father", "mother", "dad", "mom", "brother", "sister", "friend", "boss", "enemy", "hero", "player",
            "master", "captain", "doctor", "chef", "people", "nature", "earth", "game", "man", "woman", "boy",
            "girl", "child", "kid", "dog", "cat", "fish", "ship", "boat", "town", "city", "village", "kingdom"
        )
        private val GRAMMAR_STOPS = setOf(
            "the", "a", "an", "my", "your", "his", "her", "our", "their", "its", "this", "that", "these", "those",
            "in", "on", "at", "to", "for", "of", "from", "with", "by", "about", "into", "after", "before", "under",
            "over", "and", "but", "or", "so", "if", "when", "while", "as", "is", "are", "was", "were", "be", "been",
            "do", "does", "did", "can", "could", "will", "would", "should", "must", "may", "might", "have", "has",
            "had", "i", "you", "we", "they", "he", "she", "it", "not", "no", "yes", "all", "some", "any", "many",
            "most", "each", "every", "both", "few", "more", "much", "such", "only", "just", "even", "still", "also",
            "very", "too", "now", "here", "there", "then", "well", "hey", "oh", "ah", "wait", "look", "come", "go",
            "let", "take", "make", "give", "get", "find", "tell", "ask", "keep", "see", "know", "think", "feel",
            "want", "need", "try", "use", "press", "hold", "click", "select", "choose", "open", "close", "save",
            "load", "start", "new", "old", "good", "bad", "big", "small", "great", "long", "little", "next", "last",
            "first", "second", "third", "dont", "don't", "won't", "can't", "didn't", "isn't", "aren't", "wasn't"
        )
        private val COLON_UI_LABELS = setOf(
            "note", "tip", "hint", "warning", "alert", "notice", "quest", "mission", "objective", "target",
            "location", "area", "zone", "reward", "rewards", "system", "error", "info", "time", "score",
            "level", "stage", "status", "item", "items", "effect", "price", "cost", "total", "hp", "mp", "xp",
            "atk", "def", "spd", "controls", "goal", "task", "step", "rule", "rules", "chapter", "day",
            "quota", "name", "age", "position", "bio", "summary", "profile", "description", "author", "date"
        )
        private val MID_SENT_ALLOW = setOf(
            "i", "i'm", "i've", "i'll", "i'd", "ok", "okay", "god", "mom", "dad",
            "tv", "vip", "rpg", "npc", "hp", "mp", "xp", "ai", "ui", "pc", "id", "am", "pm",
            "monday", "tuesday", "wednesday", "thursday", "friday", "saturday", "sunday",
            "january", "february", "march", "april", "may", "june", "july", "august", "september", "october",
            "november", "december", "english", "turkish", "japanese", "chinese", "korean", "french", "german",
            "spanish", "italian", "russian", "portuguese", "arabic", "greek", "latin", "american", "british",
            "mr.", "mrs.", "ms.", "dr.", "prof.", "st.", "sir", "ma'am", "lord", "lady", "king", "queen",
            "prince", "princess", "captain", "chef", "doctor", "professor", "master", "boss", "general", "mayor"
        )
        private val COMMON_START_NOUNS = UI_COMMON_WORDS + SENT_START_NON_NAMES + POSSESSIVE_COMMON + GRAMMAR_STOPS + setOf(
            "coffee", "tea", "milk", "juice", "beer", "wine", "soda", "food", "bread", "meat", "rice", "soup",
            "dinner", "lunch", "breakfast", "snack", "drink", "drinks", "rain", "snow", "storm", "weather",
            "traffic", "money", "work", "business", "service", "delivery", "order", "orders", "truth", "love",
            "hate", "fear", "hope", "pain", "luck", "trouble", "peace", "war", "death", "history", "science",
            "nature", "society", "police", "security", "government", "family", "friends", "humans", "monsters",
            "dragons", "vampires", "werewolves", "elves", "orcs", "demons", "angels", "ghosts", "animals",
            "cats", "dogs", "birds", "customers", "guests", "citizens", "soldiers", "guards", "things", "stuff",
            "winter", "summer", "spring", "autumn", "fall", "night", "morning", "evening", "cafe", "bar", "club",
            "house", "building", "street", "road", "bridge", "forest", "mountain", "river", "lake", "island",
            "school", "office", "hospital", "hotel", "restaurant", "kitchen", "library", "church", "castle",
            "car", "bus", "train", "plane", "bike", "phone", "computer", "book", "letter", "note", "paper",
            "son", "daughter", "wife", "husband", "uncle", "aunt", "cousin", "grandpa", "grandma", "baby",
            "everyone", "everybody", "someone", "somebody", "anyone", "anybody", "nobody", "nothing", "everything",
            "something", "mine", "yours", "ours", "theirs", "which", "whose", "whom", "whatever", "whoever"
        )
        private val PERSON_ACTION_VERBS = setOf(
            "is", "was", "has", "had", "will", "would", "can", "could", "should", "must", "might", "may",
            "did", "didn't", "doesn't", "won't", "can't", "isn't", "wasn't", "hasn't", "hadn't", "wouldn't",
            "said", "says", "asked", "asks", "told", "tells", "replied", "answered", "wants", "wanted",
            "loves", "loved", "hates", "hated", "likes", "liked", "went", "goes", "came", "comes", "left",
            "leaves", "knows", "knew", "thinks", "thought", "believes", "feels", "felt", "looks", "looked",
            "seems", "seemed", "smiled", "laughed", "cried", "yelled", "shouted", "whispered", "called",
            "invited", "ordered", "promised", "decided", "forgot", "remembered", "mentioned", "offered",
            "brought", "bought", "gave", "gives", "took", "takes", "made", "makes", "owns", "lives", "works",
            "runs", "plays", "prefers", "hopes", "needs", "needed", "tries", "tried", "found", "lost", "kept",
            "sent", "met", "saw", "heard", "speaks", "spoke", "talks", "talked", "helped", "saved", "killed"
        )
        private val INLINE_SPEAKER_REGEX = Regex("^([A-Z][A-Za-z'\\-]{1,18}(?:\\s+[A-Z][A-Za-z'\\-]{1,18})?)(\\s*:\\s+)")
        private val HON_REGEX = Regex("\\b(?:Dr|Mr|Mrs|Ms|Prof|Capt|St)\\.\\s+[A-Z][A-Za-z]{1,20}(?:\\s+[A-Z][A-Za-z]{1,20})?")
        private val ALPHA_WORD_REGEX = Regex("[A-Za-z']+")
        private val TOKEN_REGEX = Regex("[A-Za-z0-9'\\-]+|[^A-Za-z0-9'\\-]+")
        private val MASK_TOKEN_REGEX = Regex("^X\\d{3}X(?:'s)?$")
        private val NAMEPLATE_HON_REGEX = Regex("^(?:Dr|Mr|Mrs|Ms|Prof|Capt|St)\\.\\s+[A-Z][a-zA-Z'\\-]+$")

        fun polishTurkishSuffix(name: String, suffix: String): String {
            val low = name.lowercase()
            val vowels = low.filter { it in "aeıioöuü" }
            if (vowels.isEmpty()) return "$name'$suffix"
            val lastV = vowels.last()
            val endsVowel = low.last() in "aeıioöuü"
            val back = lastV in "aıou"
            val rounded = lastV in "oöuü"
            val s = suffix.lowercase()
            val suf = when (s) {
                "e", "a", "ye", "ya" -> (if (endsVowel) "y" else "") + (if (back) "a" else "e")
                "i", "ı", "u", "ü", "yi", "yı", "yu", "yü" -> {
                    val v = if (rounded) (if (back) "u" else "ü") else (if (back) "ı" else "i")
                    (if (endsVowel) "y" else "") + v
                }
                "in", "ın", "un", "ün", "nin", "nın", "nun", "nün" -> {
                    val v = if (rounded) (if (back) "u" else "ü") else (if (back) "ı" else "i")
                    (if (endsVowel) "n" else "") + v + "n"
                }
                "de", "da", "te", "ta" -> {
                    val hard = low.last() in "fstkçşhp"
                    (if (hard) "t" else "d") + (if (back) "a" else "e")
                }
                "den", "dan", "ten", "tan" -> {
                    val hard = low.last() in "fstkçşhp"
                    (if (hard) "t" else "d") + (if (back) "an" else "en")
                }
                else -> suffix
            }
            return "$name'$suf"
        }

        fun unmaskText(translated: String, repls: List<Pair<String, String>>, dst: String = "tr"): String {
            if (repls.isEmpty()) return translated
            var out = translated
            val isTr = dst.lowercase().substringBefore('-') == "tr"
            for ((tok, orig) in repls) {
                if (isTr) {
                    val sufRe = Regex(Regex.escape(tok) + "['’]([a-zA-ZçğıöşüÇĞİÖŞÜ]{1,4})", RegexOption.IGNORE_CASE)
                    out = sufRe.replace(out) { m -> polishTurkishSuffix(orig, m.groupValues[1]) }
                }
                val plainRe = Regex(Regex.escape(tok), RegexOption.IGNORE_CASE)
                out = plainRe.replace(out) { Regex.escapeReplacement(orig) }
            }
            return out
        }
    }

    private val lock = SynchronizedObject()
    private val known = ArrayDeque<String>()

    @Volatile
    private var userNames: List<String> = emptyList()   // kullanıcının kendi listesi: her zaman korunur

    fun setUserNames(raw: String) {
        userNames = raw.split(',', ';', '\n').map { it.trim().replace(Regex("\\s+"), " ") }
            .filter { it.length >= 2 }.distinct().sortedByDescending { it.length }
    }

    fun remember(name: String) {
        val clean = name.replace(Regex("\\s+"), " ").trim(' ', ':', '：', '-', '—')
        if (clean.length < 2 || clean.length > 26) return
        val variants = ArrayList<String>(2)
        variants.add(clean)
        if (clean.length >= 3 && clean.all { !it.isLetter() || it.isUpperCase() }) {
            variants.add(clean.lowercase().split(' ').joinToString(" ") { w ->
                w.replaceFirstChar { if (it.isLowerCase()) it.titlecase() else it.toString() }
            })
        }
        synchronized(lock) {
            for (v in variants) {
                if (!known.contains(v)) {
                    if (known.size >= 36) known.removeFirst()
                    known.addLast(v)
                }
            }
        }
    }

    fun getKnown(): List<String> = synchronized(lock) { known.sortedByDescending { it.length } }

    private fun isCamelCase(w: String): Boolean {
        val core = w.trim('.', ',', '!', '?', ':', ';', '"', '\'', '(', ')', '[', ']')
        if (core.length < 3 || '\'' in core) return false
        for (i in 0 until core.length - 1) {
            if (core[i].isLowerCase() && core[i + 1].isUpperCase()) return true
        }
        return false
    }

    private fun isTitleWord(w: String, allowAllCaps: Boolean = false): Boolean {
        val core = w.trim('.', ',', '!', '?', ':', ';', '"', '\'', '(', ')', '[', ']')
        if (core.length < 2 || !core[0].isUpperCase()) return false
        if (!allowAllCaps && core.length >= 3 && core.all { !it.isLetter() || it.isUpperCase() }) return false
        return core.any { it.isLetter() }
    }

    fun isSpeakerNameplate(box: TextBox, allBoxes: List<TextBox>): Boolean {
        val txt = box.text.replace(Regex("\\s+"), " ").trim()
        if (txt.isEmpty() || txt.length > 24 || box.lineCount > 1) return false
        if (txt.any { it in ".!?。！？…,;/" } && !NAMEPLATE_HON_REGEX.matches(txt)) return false
        val words = txt.split(' ').filter { it.isNotEmpty() }
        if (words.size !in 1..3) return false
        val lowAll = txt.lowercase()
        if (lowAll in UI_COMMON_WORDS || words.all { it.lowercase().trimEnd('.') in UI_COMMON_WORDS }) return false

        if (getKnown().any { it.equals(txt, ignoreCase = true) }) return true

        val bBot = box.y + box.h
        var nearDialog = false
        for (other in allBoxes) {
            if (other === box) continue
            if (other.w >= box.w * 1.25 && other.text.length >= txt.length + 4) {
                val dy = other.y - bBot
                val horizNear = (box.x <= other.x + other.w + 0.12) && (box.x + box.w >= other.x - 0.18)
                if (dy in -0.10..0.42 && horizNear) { nearDialog = true; break }
                val dyBelow = box.y - (other.y + other.h)
                if (dyBelow in -0.12..0.25 && abs(box.x - other.x) <= 0.30 && words.size == 1) { nearDialog = true; break }
            }
        }
        if (!words.all { isTitleWord(it, allowAllCaps = nearDialog) || isCamelCase(it) || it.lowercase() in KEEP_HONORIFICS }) return false
        if (nearDialog) { remember(txt); return true }
        if (words.size == 1 && isCamelCase(words[0])) { remember(txt); return true }
        if (words.size >= 2 && (words[0].lowercase() in KEEP_HONORIFICS || words[0].lowercase() in ROLE_TITLES)) {
            remember(txt); return true
        }
        if (words.size == 2 && words.all { it.lowercase() !in UI_COMMON_WORDS }) {
            remember(txt); return true
        }
        return false
    }

    /** auto=false: yalnızca kullanıcının isim listesi korunur, tahmin yapılmaz. */
    fun maskText(text: String, auto: Boolean = true): Pair<String, List<Pair<String, String>>> {
        if (text.length < 3 && userNames.isEmpty()) return text to emptyList()
        var masked = text
        val repls = ArrayList<Pair<String, String>>()
        var usedIdx = 1

        fun addRepl(orig: String): String {
            for ((tok, v) in repls) if (v == orig) return tok
            val tok = "X${(usedIdx++).toString().padStart(3, '0')}X"
            repls.add(tok to orig)
            return tok
        }

        for (name in userNames) {
            val pat = Regex("(?<![\\p{L}\\p{N}])" + Regex.escape(name) + "(?![\\p{L}\\p{N}])", RegexOption.IGNORE_CASE)
            masked = pat.replace(masked) { m ->
                val v = m.value
                if (v[0] == name[0] || v == v.uppercase()) addRepl(v) else v
            }
        }
        if (!auto) return masked to repls

        // 0) Satır başında "Cobra: ..." veya "Bancho Sushi: ..." konuşmacı öneki varsa koru & öğren!
        val spkMatch = INLINE_SPEAKER_REGEX.find(masked)
        if (spkMatch != null) {
            val spk = spkMatch.groupValues[1]
            val spkWords = spk.split(' ').filter { it.isNotEmpty() }
            if (spk.lowercase() !in COLON_UI_LABELS && !spkWords.all { it.lowercase() in UI_COMMON_WORDS }) {
                remember(spk)
                masked = addRepl(spk) + spkMatch.groupValues[2] + masked.substring(spkMatch.range.last + 1)
            }
        }

        for (name in getKnown()) {
            if (name.length < 2) continue
            val pat = Regex("(?<![A-Za-z0-9])" + Regex.escape(name) + "(?![A-Za-z0-9])", RegexOption.IGNORE_CASE)
            if (pat.containsMatchIn(masked)) {
                masked = pat.replace(masked) { m ->
                    if (m.value.isNotEmpty() && m.value[0].isUpperCase()) addRepl(m.value) else m.value
                }
            }
        }

        masked = HON_REGEX.replace(masked) { m ->
            remember(m.value)
            addRepl(m.value)
        }

        val rawAlpha = ALPHA_WORD_REGEX.findAll(text).map { it.value }.filter { it.length >= 2 }.toList()
        val isAllCapsLine = rawAlpha.size >= 2 &&
            rawAlpha.count { w -> w.all { !it.isLetter() || it.isUpperCase() } } * 10 >= rawAlpha.size * 7
        val isTitleCaseLine = rawAlpha.size in 2..7 &&
            text.none { it in ".!?,;" } &&
            rawAlpha.count { it[0].isUpperCase() } * 10 >= rawAlpha.size * 8
        if (isAllCapsLine || isTitleCaseLine) {
            return masked to repls
        }

        val tokens = TOKEN_REGEX.findAll(masked).map { it.value }.toList()
        val out = StringBuilder(masked.length + 16)
        var atSentStart = true
        var i = 0
        while (i < tokens.size) {
            val tk = tokens[i]
            if (tk.isEmpty() || !tk[0].isLetter()) {
                out.append(tk)
                if (tk.any { it in ".!?:\n\"'([—–" }) atSentStart = true
                i++
                continue
            }
            if (MASK_TOKEN_REGEX.matches(tk)) {
                out.append(tk)
                atSentStart = false
                i++
                continue
            }
            val low = tk.lowercase()
            val isCap = tk.length >= 2 && tk[0].isUpperCase() && !tk.all { !it.isLetter() || it.isUpperCase() }
            val isCamel = isCamelCase(tk)
            val isI = low in setOf("i", "i'm", "i've", "i'll", "i'd")

            val nextWord = if (i + 2 < tokens.size && tokens[i + 1] == " ") tokens[i + 2] else ""
            val hasNextCap = nextWord.length >= 2 && nextWord[0].isUpperCase() &&
                !nextWord.all { !it.isLetter() || it.isUpperCase() } &&
                nextWord.lowercase() !in GRAMMAR_STOPS &&
                !MASK_TOKEN_REGEX.matches(nextWord)

            val isPossessiveName = isCap && low.endsWith("'s") && tk.length > 3 &&
                low.dropLast(2) !in POSSESSIVE_COMMON && low.dropLast(2) !in GRAMMAR_STOPS
            val isVocativeStart = atSentStart && isCap && !isI &&
                i + 1 < tokens.size && tokens[i + 1].startsWith(",") &&
                low !in SENT_START_NON_NAMES && low !in UI_COMMON_WORDS
            val isTwoWordProper = isCap && !isI && hasNextCap && low !in GRAMMAR_STOPS
            val isOfProper = isCap && !isI && low !in GRAMMAR_STOPS &&
                i + 4 < tokens.size && tokens[i + 1] == " " &&
                tokens[i + 2].lowercase() in setOf("of", "de", "van", "von") &&
                tokens[i + 3] == " " &&
                tokens[i + 4].length >= 2 && tokens[i + 4][0].isUpperCase() &&
                !tokens[i + 4].all { !it.isLetter() || it.isUpperCase() } &&
                tokens[i + 4].lowercase() !in GRAMMAR_STOPS
            val isSubjectNameStart = atSentStart && isCap && !isI && tk.length >= 3 &&
                low !in COMMON_START_NOUNS && nextWord.lowercase() in PERSON_ACTION_VERBS
            val isMidProper = !atSentStart && isCap && !isI && low !in MID_SENT_ALLOW

            if (isCamel || isMidProper || isTwoWordProper || isOfProper || isPossessiveName || isVocativeStart || isSubjectNameStart) {
                val phrase = ArrayList<String>(4)
                phrase.add(tk)
                var j = i + 1
                while (j + 1 < tokens.size && phrase.size < 4) {
                    val sep = tokens[j]
                    val nxt = tokens[j + 1]
                    val nxtCap = nxt.length >= 2 && nxt[0].isUpperCase() && !nxt.all { !it.isLetter() || it.isUpperCase() }
                    if (sep == " " && nxtCap && nxt.lowercase() !in GRAMMAR_STOPS && !MASK_TOKEN_REGEX.matches(nxt)) {
                        phrase.add(nxt)
                        j += 2
                    } else if (
                        sep == " " && nxt.lowercase() in setOf("of", "the", "de", "van", "von") &&
                        j + 3 < tokens.size && tokens[j + 2] == " " &&
                        tokens[j + 3].length >= 2 && tokens[j + 3][0].isUpperCase() &&
                        !tokens[j + 3].all { !it.isLetter() || it.isUpperCase() } &&
                        tokens[j + 3].lowercase() !in GRAMMAR_STOPS
                    ) {
                        phrase.add(nxt)
                        phrase.add(tokens[j + 3])
                        j += 4
                    } else break
                }
                val span = phrase.joinToString(" ")
                if (span.endsWith("'s") && span.length > 3) {
                    val root = span.dropLast(2)
                    remember(root)
                    out.append(addRepl(root)).append("'s")
                } else {
                    if (phrase.size >= 2 || isVocativeStart || isSubjectNameStart || isCamel || isMidProper) remember(span)
                    out.append(addRepl(span))
                }
                atSentStart = false
                i = j
                continue
            }
            out.append(tk)
            atSentStart = false
            i++
        }
        return out.toString() to repls
    }
}

internal val MASK_TOKEN = Regex("X\\d{3}X")
