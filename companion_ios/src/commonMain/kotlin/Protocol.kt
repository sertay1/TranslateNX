package com.sertay.translatenxbridge

import kotlin.math.abs
import kotlin.math.round

internal data class OutputBox(
    val x: Double,
    val y: Double,
    val w: Double,
    val h: Double,
    val lines: Int,
    val style: Int, // 0=classic, 1=Gaminik flat panel, 2=3D dark cinema pill
    val bg: Int,
    val fg: Int,
    val src: String,
    val tr: String
)

internal data class TranslateResult(
    val ok: Boolean,
    val sameText: Boolean = false,
    val noText: Boolean = false,
    val error: String = "",
    val ocrMs: Long = 0L,
    val trMs: Long = 0L,
    val boxes: List<OutputBox> = emptyList()
)

internal data class TcpV2RequestHeader(
    val flags: Int,
    val dstLang: String,
    val jpegLen: Int
)

internal data class ThumbDiff(
    val same: Boolean,
    val sceneJump: Boolean,
    val diffAbs: ByteArray
)

/**
 * Pure protocol & frame-diff helpers matching overlay/include/bridge_client.hpp and companion_pc/bridge_server.py
 * bit-for-bit.
 */
internal data class CropRoi(
    val rx: Double,
    val ry: Double,
    val rw: Double,
    val rh: Double
)

private class Packet {
    private var buf = ByteArray(512)
    private var size = 0

    fun bytes(b: ByteArray) {
        if (size + b.size > buf.size) buf = buf.copyOf(maxOf(buf.size * 2, size + b.size))
        b.copyInto(buf, size)
        size += b.size
    }

    fun u8(v: Int) = bytes(byteArrayOf(v.toByte()))
    fun u16(v: Int) = bytes(byteArrayOf(v.toByte(), (v shr 8).toByte()))
    fun toByteArray() = buf.copyOf(size)
}

internal object BridgeV2Protocol {
    fun boxesOverlap(
        ax: Double, ay: Double, aw: Double, ah: Double, bx: Double, by: Double, bw: Double, bh: Double
    ): Boolean {
        val ox = minOf(ax + aw, bx + bw) - maxOf(ax, bx)
        val oy = minOf(ay + ah, by + bh) - maxOf(ay, by)
        return ox > 0 && oy > 0 && ox * oy >= 0.15 * minOf(aw * ah, bw * bh)
    }

    const val FLAG_STREAM = 0x01
    const val FLAG_RESET = 0x02
    const val FLAG_ADVANCE = 0x04
    const val FLAG_SCENE_HINT = 0x08
    const val FLAG_CROP_ROI = 0x10
    const val FLAG_INSTANT_SUB = 0x20

    const val THUMB_COLS = 160
    const val THUMB_ROWS = 90
    const val MAX_TCP_JPEG = 4 * 1024 * 1024

    private fun u16(b: ByteArray, at: Int): Int = (b[at].toInt() and 0xFF) or ((b[at + 1].toInt() and 0xFF) shl 8)

    fun decodeCropRoi(buf: ByteArray): CropRoi? {
        if (buf.size != 8) return null
        val rx = u16(buf, 0) / 65535.0
        val ry = u16(buf, 2) / 65535.0
        val rw = (u16(buf, 4) / 65535.0).coerceIn(0.02, maxOf(0.02, 1.0 - rx))
        val rh = (u16(buf, 6) / 65535.0).coerceIn(0.02, maxOf(0.02, 1.0 - ry))
        return CropRoi(rx, ry, rw, rh)
    }

    fun decodeRequestHeader(hdr: ByteArray): TcpV2RequestHeader? {
        if (hdr.size != 13) return null
        if (hdr[0] != 'T'.code.toByte() || hdr[1] != 'X'.code.toByte() ||
            hdr[2] != 'B'.code.toByte() || hdr[3] != '2'.code.toByte()
        ) return null
        val flags = hdr[4].toInt() and 0xFF
        val dstSb = StringBuilder(4)
        for (i in 5..8) {
            val c = hdr[i].toInt() and 0xFF
            if (c == 0) break
            dstSb.append(c.toChar())
        }
        val dst = dstSb.toString().lowercase().ifBlank { "tr" }
        val jpegLen = u16(hdr, 9) or (u16(hdr, 11) shl 16)
        if (jpegLen <= 0 || jpegLen > MAX_TCP_JPEG) return null
        return TcpV2RequestHeader(flags, dst, jpegLen)
    }

    /** En fazla limit bayt; çok baytlı karakteri ortadan kesmez. */
    fun utf8Prefix(text: String, limit: Int): ByteArray {
        val raw = text.encodeToByteArray()
        if (raw.size <= limit) return raw
        var end = limit
        while (end > 0 && (raw[end].toInt() and 0xC0) == 0x80) end--
        return raw.copyOf(end)
    }

    fun encodeResponse(res: TranslateResult): ByteArray {
        val ocrMs = res.ocrMs.coerceIn(0L, 65535L).toInt()
        val trMs = res.trMs.coerceIn(0L, 65535L).toInt()
        val out = Packet()

        fun writeHeader(status: Int, ocr: Int, tr: Int, count: Int) {
            out.bytes("TXR2".encodeToByteArray())
            out.u8(status)
            out.u16(ocr)
            out.u16(tr)
            out.u16(count)
        }

        if (!res.ok) {
            if (res.noText) {
                writeHeader(2, ocrMs, 0, 0)
                return out.toByteArray()
            }
            val errBytes = utf8Prefix(res.error.ifBlank { "Error" }, 1024)
            val errLen = errBytes.size
            writeHeader(3, ocrMs, trMs, errLen)
            out.bytes(errBytes)
            return out.toByteArray()
        }
        if (res.sameText) {
            writeHeader(0, ocrMs, 0, 0)
            return out.toByteArray()
        }
        if (res.noText) {
            writeHeader(2, ocrMs, 0, 0)
            return out.toByteArray()
        }

        val capped = res.boxes.take(256)
        writeHeader(1, ocrMs, trMs, capped.size)
        for (b in capped) {
            val x16 = round(b.x * 65535.0).toInt().coerceIn(0, 65535)
            val y16 = round(b.y * 65535.0).toInt().coerceIn(0, 65535)
            val w16 = round(b.w * 65535.0).toInt().coerceIn(0, 65535)
            val h16 = round(b.h * 65535.0).toInt().coerceIn(0, 65535)
            val lines = b.lines.coerceIn(1, 16)
            val style = b.style.coerceIn(0, 2)
            val bg = b.bg and 0xFFFFFF
            val fg = b.fg and 0xFFFFFF
            val srcBytes = utf8Prefix(b.src, 2048)
            val trBytes = utf8Prefix(b.tr, 2048)
            val srcLen = srcBytes.size
            val trLen = trBytes.size

            for (v in intArrayOf(x16, y16, w16, h16)) out.u16(v)
            for (v in intArrayOf(lines, style, bg shr 16, bg shr 8, bg, fg shr 16, fg shr 8, fg)) out.u8(v)
            out.u16(srcLen)
            out.u16(trLen)
            out.bytes(srcBytes)
            out.bytes(trBytes)
        }
        return out.toByteArray()
    }

    fun computeThumbDiff(cur: ByteArray, prev: ByteArray): ThumbDiff? {
        if (cur.size != prev.size || cur.isEmpty()) return null
        val diff = ByteArray(cur.size)
        var sum = 0L
        var changedPx = 0
        for (i in cur.indices) {
            val d = abs((cur[i].toInt() and 0xFF) - (prev[i].toInt() and 0xFF))
            diff[i] = d.toByte()
            sum += d
            if (d >= 8) changedPx++
        }
        val meanD = sum.toDouble() / cur.size
        return ThumbDiff(
            same = meanD < 0.35 && changedPx <= 1,
            sceneJump = meanD > 16.0, // PC köprüsüyle aynı eşik
            diffAbs = diff
        )
    }

    fun isBoxRegionChanged(diffAbs: ByteArray, x: Double, y: Double, w: Double, h: Double, minMean: Double = 0.0): Boolean {
        if (diffAbs.size != THUMB_COLS * THUMB_ROWS) return false
        val x0 = (x * THUMB_COLS).toInt().coerceIn(0, THUMB_COLS - 1)
        val y0 = (y * THUMB_ROWS).toInt().coerceIn(0, THUMB_ROWS - 1)
        val x1 = ((x + w) * THUMB_COLS).toInt().coerceIn(x0 + 1, THUMB_COLS)
        val y1 = ((y + h) * THUMB_ROWS).toInt().coerceIn(y0 + 1, THUMB_ROWS)
        var sum = 0L
        var count = 0
        var changedPx = 0
        for (r in y0 until y1) {
            val rowOff = r * THUMB_COLS
            for (c in x0 until x1) {
                val d = diffAbs[rowOff + c].toInt() and 0xFF
                sum += d
                count++
                if (d >= 10) changedPx++
            }
        }
        if (count == 0) return false
        val localMean = sum.toDouble() / count
        return if (minMean > 0) localMean >= minMean else localMean >= 3.5 || changedPx >= 3
    }

    fun isBoxRegionChangedVsRef(
        curThumb: ByteArray?,
        refThumb: ByteArray?,
        fallbackDiff: ByteArray?,
        x: Double,
        y: Double,
        w: Double,
        h: Double,
        minMean: Double = 0.0
    ): Boolean {
        val diff = if (curThumb != null && refThumb != null && curThumb.size == refThumb.size) {
            computeThumbDiff(curThumb, refThumb)?.diffAbs ?: fallbackDiff
        } else fallbackDiff
        return if (diff != null) isBoxRegionChanged(diff, x, y, w, h, minMean) else true
    }
}
