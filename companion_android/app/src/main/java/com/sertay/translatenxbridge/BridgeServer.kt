package com.sertay.translatenxbridge

import android.graphics.BitmapFactory
import android.os.SystemClock
import org.json.JSONArray
import org.json.JSONObject
import java.io.BufferedInputStream
import java.io.ByteArrayOutputStream
import java.io.InputStream
import java.io.OutputStream
import java.net.DatagramPacket
import java.net.DatagramSocket
import java.net.Inet4Address
import java.net.NetworkInterface
import java.net.ServerSocket
import java.net.Socket
import java.net.SocketTimeoutException
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.nio.charset.StandardCharsets
import java.util.concurrent.ExecutorService
import java.util.concurrent.Executors
import java.util.concurrent.atomic.AtomicBoolean
import kotlin.math.abs
import kotlin.math.max
import kotlin.math.min
import kotlin.math.round
import kotlin.math.sqrt

object NetworkUtils {
    fun getLocalIpv4Address(): String {
        return try {
            var fallback: String? = null
            val ifaces = NetworkInterface.getNetworkInterfaces() ?: return "127.0.0.1"
            for (ni in ifaces) {
                if (!ni.isUp || ni.isLoopback || ni.isVirtual) continue
                val name = ni.name.lowercase()
                val isWifi = name.startsWith("wlan") || name.startsWith("eth") || name.startsWith("ap")
                val addrs = ni.inetAddresses
                for (addr in addrs) {
                    if (addr is Inet4Address && !addr.isLoopbackAddress) {
                        val ip = addr.hostAddress ?: continue
                        if (isWifi) return ip
                        if (fallback == null && (ip.startsWith("192.168.") || ip.startsWith("10.") || ip.startsWith("172."))) {
                            fallback = ip
                        }
                    }
                }
            }
            fallback ?: "127.0.0.1"
        } catch (_: Exception) {
            "127.0.0.1"
        }
    }
}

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
 * bit-for-bit (kept Android-free for fast JVM unit testing).
 */
internal data class CropRoi(
    val rx: Double,
    val ry: Double,
    val rw: Double,
    val rh: Double
)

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

    fun decodeCropRoi(buf: ByteArray): CropRoi? {
        if (buf.size != 8) return null
        val bb = ByteBuffer.wrap(buf).order(ByteOrder.LITTLE_ENDIAN)
        val rx = (bb.short.toInt() and 0xFFFF) / 65535.0
        val ry = (bb.short.toInt() and 0xFFFF) / 65535.0
        val rw = ((bb.short.toInt() and 0xFFFF) / 65535.0).coerceIn(0.02, 1.0 - rx)
        val rh = ((bb.short.toInt() and 0xFFFF) / 65535.0).coerceIn(0.02, 1.0 - ry)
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
        val jpegLen = ByteBuffer.wrap(hdr, 9, 4).order(ByteOrder.LITTLE_ENDIAN).int
        if (jpegLen <= 0 || jpegLen > MAX_TCP_JPEG) return null
        return TcpV2RequestHeader(flags, dst, jpegLen)
    }

    /** En fazla limit bayt; çok baytlı karakteri ortadan kesmez. */
    fun utf8Prefix(text: String, limit: Int): ByteArray {
        val raw = text.toByteArray(StandardCharsets.UTF_8)
        if (raw.size <= limit) return raw
        var end = limit
        while (end > 0 && (raw[end].toInt() and 0xC0) == 0x80) end--
        return raw.copyOf(end)
    }

    fun encodeResponse(res: TranslateResult): ByteArray {
        val ocrMs = res.ocrMs.coerceIn(0L, 65535L).toInt()
        val trMs = res.trMs.coerceIn(0L, 65535L).toInt()
        val out = ByteArrayOutputStream(256)

        fun writeHeader(status: Int, ocr: Int, tr: Int, count: Int) {
            val bb = ByteBuffer.allocate(11).order(ByteOrder.LITTLE_ENDIAN)
            bb.put('T'.code.toByte()).put('X'.code.toByte()).put('R'.code.toByte()).put('2'.code.toByte())
            bb.put(status.toByte())
            bb.putShort(ocr.toShort())
            bb.putShort(tr.toShort())
            bb.putShort(count.toShort())
            out.write(bb.array())
        }

        if (!res.ok) {
            if (res.noText) {
                writeHeader(2, ocrMs, 0, 0)
                return out.toByteArray()
            }
            val errBytes = utf8Prefix(res.error.ifBlank { "Error" }, 1024)
            val errLen = errBytes.size
            writeHeader(3, ocrMs, trMs, errLen)
            out.write(errBytes, 0, errLen)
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
        val bh = ByteBuffer.allocate(20).order(ByteOrder.LITTLE_ENDIAN)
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

            bh.clear()
            bh.putShort(x16.toShort())
            bh.putShort(y16.toShort())
            bh.putShort(w16.toShort())
            bh.putShort(h16.toShort())
            bh.put(lines.toByte())
            bh.put(style.toByte())
            bh.put(((bg shr 16) and 0xFF).toByte())
            bh.put(((bg shr 8) and 0xFF).toByte())
            bh.put((bg and 0xFF).toByte())
            bh.put(((fg shr 16) and 0xFF).toByte())
            bh.put(((fg shr 8) and 0xFF).toByte())
            bh.put((fg and 0xFF).toByte())
            bh.putShort(srcLen.toShort())
            bh.putShort(trLen.toShort())
            out.write(bh.array())
            out.write(srcBytes, 0, srcLen)
            out.write(trBytes, 0, trLen)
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

class BridgeServer(
    private val engine: OcrAndTranslator
) {
    companion object {
        const val BRIDGE_VERSION = "2.5.0"
        const val DISCOVERY_UDP_PORT = 8766
        const val DISCOVERY_MAGIC = "TRANSLATENX_DISCOVER_V1"
        private const val MAX_BODY_BYTES = 8 * 1024 * 1024
    }

    private val running = AtomicBoolean(false)
    private var serverSocket: ServerSocket? = null
    private var tcpV2Socket: ServerSocket? = null
    private var udpSocket: DatagramSocket? = null
    private var pool: ExecutorService? = null
    private var httpAcceptThread: Thread? = null
    private var tcpV2AcceptThread: Thread? = null
    private var udpThread: Thread? = null

    internal data class TrackedBox(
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

    internal data class StagedBox(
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
    internal class TypingPace {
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

    private val clients: MutableSet<Socket> = java.util.concurrent.ConcurrentHashMap.newKeySet()
    private val httpSessions = java.util.concurrent.ConcurrentHashMap<String, StreamSession>()

    /**
     * Tek bir Switch bağlantısının anlık akış durumu. Bağlantıyla doğar ve ölür; synced=false iken "aynı" yanıtı
     * verilmez, ekranın tam durumu (kutular veya temizle) gönderilir. (PC: bridge_server.py StreamSession)
     */
    internal class StreamSession {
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

    fun start(port: Int) {
        if (running.getAndSet(true)) return
        pool = Executors.newCachedThreadPool()

        val ss = ServerSocket().apply {
            reuseAddress = true
            bind(java.net.InetSocketAddress("0.0.0.0", port))
            soTimeout = 1000
        }
        serverSocket = ss

        httpAcceptThread = Thread({
            while (running.get()) {
                try {
                    val client = ss.accept()
                    client.tcpNoDelay = true
                    client.soTimeout = 15000
                    serve(client) { handleClientConnection(client) }
                } catch (_: SocketTimeoutException) {
                    // Normal accept loop wake-up
                } catch (e: Exception) {
                    if (running.get()) {
                        BridgeStore.logInfo("HTTP", e.message ?: "", isError = true)
                    }
                }
            }
        }, "TranslateNX-HTTP").apply { isDaemon = true; start() }

        // Persistent Binary TCP V2 stream server (port + 2 = 8767)
        try {
            val tss = ServerSocket().apply {
                reuseAddress = true
                bind(java.net.InetSocketAddress("0.0.0.0", port + 2))
                soTimeout = 1000
            }
            tcpV2Socket = tss
            tcpV2AcceptThread = Thread({
                while (running.get()) {
                    try {
                        val client = tss.accept()
                        client.tcpNoDelay = true
                        client.soTimeout = 300_000 // tuşla çeviride iki basış arası uzun olabilir
                        serve(client) { handleTcpV2Client(client) }
                    } catch (_: SocketTimeoutException) {
                        // Normal accept loop wake-up
                    } catch (e: Exception) {
                        if (running.get()) {
                            BridgeStore.logInfo("TCP", e.message ?: "", isError = true)
                        }
                    }
                }
            }, "TranslateNX-TCPV2").apply { isDaemon = true; start() }
        } catch (e: Exception) {
            BridgeStore.logInfo(T("Port {0} could not be opened", port + 2), e.message ?: "", isError = true)
        }

        udpThread = Thread({
            runUdpDiscoveryLoop(port)
        }, "TranslateNX-UDP").apply { isDaemon = true; start() }
    }

    /** Şifresiz köprü yalnızca yerel ağa hizmet verir; bağlantı kopması (IOException) uygulamayı çökertmez. */
    private fun serve(client: Socket, block: () -> Unit) {
        val a = client.inetAddress
        if (!(a.isSiteLocalAddress || a.isLoopbackAddress || a.isLinkLocalAddress)) {
            runCatching { client.close() }
            return
        }
        clients.add(client)
        try {
            pool?.execute {
                try {
                    block()
                } catch (_: Exception) {
                    // Switch bağlantıyı kapattı
                } finally {
                    clients.remove(client)
                    runCatching { client.close() }
                }
            } ?: client.close()
        } catch (_: java.util.concurrent.RejectedExecutionException) {
            clients.remove(client)
            runCatching { client.close() }
        }
    }

    fun stop() {
        if (!running.getAndSet(false)) return
        clients.forEach { runCatching { it.close() } }
        clients.clear()
        runCatching { serverSocket?.close() }
        runCatching { tcpV2Socket?.close() }
        runCatching { udpSocket?.close() }
        serverSocket = null
        tcpV2Socket = null
        udpSocket = null
        runCatching { pool?.shutdownNow() }
        pool = null
    }

    private fun buildInfoJson(port: Int): String {
        val cfg = BridgeStore.currentSettings
        return JSONObject().apply {
            put("service", "translatenx-bridge")
            put("v", 2)
            put("version", BRIDGE_VERSION)
            put("port", port)
            put("tcp_port", port + 2)
            put("name", cfg.deviceName)
            put("device", "android")
            put("ocr", if (cfg.ocrEngine == "auto") "mlkit-${cfg.ocrScript}" else cfg.ocrEngine)
            put("tr", cfg.trEngine)
            put("requests", BridgeStore.state.value.requestCount)
        }.toString()
    }

    private fun runUdpDiscoveryLoop(httpPort: Int) {
        try {
            val ds = DatagramSocket(null).apply {
                reuseAddress = true
                broadcast = true
                bind(java.net.InetSocketAddress("0.0.0.0", DISCOVERY_UDP_PORT))
                soTimeout = 1000
            }
            udpSocket = ds
            val buf = ByteArray(512)
            while (running.get()) {
                try {
                    val pkt = DatagramPacket(buf, buf.size)
                    ds.receive(pkt)
                    val msg = String(pkt.data, pkt.offset, pkt.length, StandardCharsets.UTF_8).trim()
                    if (msg.startsWith(DISCOVERY_MAGIC)) {
                        BridgeStore.recordSwitchSeen(pkt.address.hostAddress ?: "")
                        val reply = buildInfoJson(httpPort).toByteArray(StandardCharsets.UTF_8)
                        val respPkt = DatagramPacket(reply, reply.size, pkt.address, pkt.port)
                        ds.send(respPkt)
                    }
                } catch (_: SocketTimeoutException) {
                    // Normal poll timeout
                } catch (_: Exception) {
                    if (!running.get()) break
                }
            }
        } catch (e: Exception) {
            if (running.get()) {
                BridgeStore.logInfo(T("Port {0} could not be opened", 8766), e.message ?: "", isError = true)
            }
        }
    }

    private fun handleTcpV2Client(socket: Socket) {
        socket.use { sock ->
            val input = BufferedInputStream(sock.getInputStream(), 65536)
            val output = sock.getOutputStream()
            val switchIp = sock.inetAddress.hostAddress ?: ""
            BridgeStore.recordSwitchSeen(switchIp)
            BridgeStore.logInfo(T("Switch connected"), switchIp)
            val session = StreamSession()
            while (running.get() && !sock.isClosed) {
                val hdrBytes = readExactBytes(input, 13) ?: break
                val req = BridgeV2Protocol.decodeRequestHeader(hdrBytes) ?: break
                val roi = if ((req.flags and BridgeV2Protocol.FLAG_CROP_ROI) != 0) {
                    val roiBytes = readExactBytes(input, 8) ?: break
                    BridgeV2Protocol.decodeCropRoi(roiBytes)
                } else null
                val jpeg = readExactBytes(input, req.jpegLen) ?: break
                val res = processFrame(
                    session = session,
                    jpegBytes = jpeg,
                    dst = req.dstLang,
                    streamMode = (req.flags and BridgeV2Protocol.FLAG_STREAM) != 0,
                    resetStream = (req.flags and BridgeV2Protocol.FLAG_RESET) != 0,
                    advanceHint = (req.flags and BridgeV2Protocol.FLAG_ADVANCE) != 0,
                    sceneHint = (req.flags and BridgeV2Protocol.FLAG_SCENE_HINT) != 0,
                    transport = "TCP V2",
                    roi = roi,
                    instantSub = (req.flags and BridgeV2Protocol.FLAG_INSTANT_SUB) != 0
                )
                val packet = BridgeV2Protocol.encodeResponse(res)
                output.write(packet)
                output.flush()
            }
        }
    }

    private fun handleClientConnection(socket: Socket) {
        socket.use { sock ->
            val input = BufferedInputStream(sock.getInputStream(), 32768)
            val output = sock.getOutputStream()

            // HTTP/1.1 Keep-Alive loop so Switch libcurl reuses the warm LAN socket
            while (running.get() && !sock.isClosed) {
                val requestLine = readHttpLine(input) ?: break
                if (requestLine.isEmpty()) continue
                val parts = requestLine.split(' ')
                if (parts.size < 2) break
                val method = parts[0].uppercase()
                val rawTarget = parts[1]
                val httpVer = parts.getOrNull(2) ?: "HTTP/1.1"

                val headers = HashMap<String, String>()
                while (true) {
                    val line = readHttpLine(input) ?: return
                    if (line.isEmpty()) break
                    val colon = line.indexOf(':')
                    if (colon > 0) {
                        val k = line.substring(0, colon).trim().lowercase()
                        val v = line.substring(colon + 1).trim()
                        headers[k] = v
                    }
                }

                if (headers["expect"]?.equals("100-continue", ignoreCase = true) == true) {
                    output.write("HTTP/1.1 100 Continue\r\n\r\n".toByteArray(StandardCharsets.US_ASCII))
                    output.flush()
                }

                val contentLen = headers["content-length"]?.toIntOrNull()?.coerceAtLeast(0) ?: 0
                if (contentLen > MAX_BODY_BYTES) {
                    writeJsonResponse(output, 413, """{"ok":false,"error":"Payload too large"}""", keepAlive = false)
                    break
                }

                val body = if (contentLen > 0) readExactBytes(input, contentLen) ?: break else ByteArray(0)
                val connHdr = headers["connection"]?.lowercase() ?: ""
                val keepAlive = if (httpVer == "HTTP/1.0") connHdr == "keep-alive" else connHdr != "close"

                val pathOnly = rawTarget.substringBefore('?')
                val query = BridgeTextLogic.parseQueryParams(rawTarget)

                when {
                    method == "GET" && (pathOnly == "/ping" || pathOnly == "/") -> {
                        if (pathOnly == "/ping") {
                            val switchIp = sock.inetAddress.hostAddress ?: ""
                            BridgeStore.recordSwitchSeen(switchIp)
                            BridgeStore.logInfo(T("Switch connected"), switchIp)
                        }
                        val json = buildInfoJson(BridgeStore.currentSettings.port)
                        writeJsonResponse(output, 200, json, keepAlive)
                    }
                    method == "POST" && pathOnly == "/translate" -> {
                        val dst = (query["dst"] ?: "tr").lowercase().ifBlank { "tr" }
                        val mode = (query["mode"] ?: "normal").lowercase()
                        val res = processFrame(
                            session = httpSessions.getOrPut(sock.inetAddress.hostAddress ?: "") { StreamSession() },
                            jpegBytes = body,
                            dst = dst,
                            streamMode = mode == "stream",
                            resetStream = query["reset"] == "1",
                            advanceHint = query["advance"] == "1",
                            sceneHint = query["scene"] == "1",
                            transport = "HTTP",
                            instantSub = query["instant"] == "1"
                        )
                        writeJsonResponse(output, 200, formatJsonResponse(res), keepAlive)
                    }
                    method == "POST" && pathOnly == "/settings" -> {
                        // JSON türü zorunlu: tarayıcıdaki yabancı bir sayfa bu türü izinsiz gönderemez
                        val isJson = headers["content-type"].orEmpty().substringBefore(';').trim()
                            .equals("application/json", ignoreCase = true)
                        val reply = if (isJson && body.size in 1..SwitchSettings.MAX_BODY) {
                            BridgeStore.exchangeSwitchSettings(String(body, StandardCharsets.UTF_8))
                        } else null
                        if (reply != null) BridgeStore.recordSwitchSeen(sock.inetAddress.hostAddress ?: "")
                        writeJsonResponse(
                            output, if (reply != null) 200 else 400,
                            reply ?: """{"ok":false,"error":"Invalid settings"}""", keepAlive
                        )
                    }
                    else -> {
                        writeJsonResponse(output, 404, """{"ok":false,"error":"Not found"}""", keepAlive)
                    }
                }

                if (!keepAlive) break
            }
        }
    }

    private fun formatJsonResponse(res: TranslateResult): String {
        if (!res.ok) {
            return JSONObject().put("ok", false).put("error", res.error).toString()
        }
        if (res.sameText) {
            return JSONObject().apply {
                put("ok", true); put("same_text", true); put("ocr_ms", res.ocrMs); put("tr_ms", 0)
            }.toString()
        }
        if (res.noText) {
            return JSONObject().apply {
                put("ok", true); put("no_text", true); put("ocr_ms", res.ocrMs); put("tr_ms", 0); put("boxes", JSONArray())
            }.toString()
        }
        val jBoxes = JSONArray()
        for (b in res.boxes) {
            jBoxes.put(JSONObject().apply {
                put("x", b.x); put("y", b.y); put("w", b.w); put("h", b.h)
                put("lines", b.lines); put("style", b.style); put("bg", b.bg); put("fg", b.fg)
                put("src", b.src); put("tr", b.tr)
            })
        }
        return JSONObject().apply {
            put("ok", true); put("ocr_ms", res.ocrMs); put("tr_ms", res.trMs); put("boxes", jBoxes)
        }.toString()
    }

    private fun computeFastThumb(jpegBytes: ByteArray, roi: CropRoi? = null): ByteArray? {
        return try {
            val opts = BitmapFactory.Options().apply {
                inSampleSize = 8
                inPreferredConfig = android.graphics.Bitmap.Config.RGB_565
            }
            val small = BitmapFactory.decodeByteArray(jpegBytes, 0, jpegBytes.size, opts) ?: return null
            val sw = small.width
            val sh = small.height
            val x0 = if (roi != null) (roi.rx * sw).toInt().coerceIn(0, (sw - 1).coerceAtLeast(0)) else 0
            val y0 = if (roi != null) (roi.ry * sh).toInt().coerceIn(0, (sh - 1).coerceAtLeast(0)) else 0
            val cw = if (roi != null) (roi.rw * sw).toInt().coerceIn(1, (sw - x0).coerceAtLeast(1)) else sw
            val ch = if (roi != null) (roi.rh * sh).toInt().coerceIn(1, (sh - y0).coerceAtLeast(1)) else sh
            val cols = BridgeV2Protocol.THUMB_COLS
            val rows = BridgeV2Protocol.THUMB_ROWS
            val out = ByteArray(cols * rows)
            for (r in 0 until rows) {
                val py = (y0 + r * ch / rows).coerceIn(0, sh - 1)
                for (c in 0 until cols) {
                    val px = (x0 + c * cw / cols).coerceIn(0, sw - 1)
                    val p = small.getPixel(px, py)
                    val luma = (((p shr 16) and 0xFF) * 77 + ((p shr 8) and 0xFF) * 150 + (p and 0xFF) * 29) shr 8
                    out[r * cols + c] = luma.toByte()
                }
            }
            small.recycle()
            out
        } catch (_: Exception) {
            null
        }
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
    private fun sampleBoxColors(bmp: android.graphics.Bitmap, box: TextBox): Triple<Int, Int, Int> {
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
            val p1 = bmp.getPixel(px, ty)
            ringR.add((p1 shr 16) and 0xFF); ringG.add((p1 shr 8) and 0xFF); ringB.add(p1 and 0xFF)
            val p2 = bmp.getPixel(px, by)
            ringR.add((p2 shr 16) and 0xFF); ringG.add((p2 shr 8) and 0xFF); ringB.add(p2 and 0xFF)
            px += sx
        }
        var py = y0
        while (py <= y1) {
            val p1 = bmp.getPixel(lx, py)
            ringR.add((p1 shr 16) and 0xFF); ringG.add((p1 shr 8) and 0xFF); ringB.add(p1 and 0xFF)
            val p2 = bmp.getPixel(rx, py)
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
                val p = bmp.getPixel(ix, iy)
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

    private fun processFrame(
        session: StreamSession,
        jpegBytes: ByteArray,
        dst: String,
        streamMode: Boolean,
        resetStream: Boolean,
        advanceHint: Boolean,
        sceneHint: Boolean,
        transport: String,
        roi: CropRoi? = null,
        instantSub: Boolean = false
    ): TranslateResult = synchronized(session) {
        // Hata olursa oturum durumu ilerlemez: aynı kare yeniden gelince iş baştan denenir
        val res = try {
            processLocked(
                session, jpegBytes, dst, streamMode, resetStream, advanceHint, sceneHint, transport, roi, instantSub
            )
        } catch (e: Exception) {
            BridgeStore.logInfo(T("Unknown error"), e.message ?: e.javaClass.simpleName, isError = true)
            TranslateResult(ok = false, error = e.message ?: e.javaClass.simpleName)
        }
        if (streamMode) session.finish(res) else res
    }

    private fun processLocked(
        ses: StreamSession,
        jpegBytes: ByteArray,
        dst: String,
        streamMode: Boolean,
        resetStream: Boolean,
        advanceHint: Boolean,
        sceneHint: Boolean,
        transport: String,
        roi: CropRoi? = null,
        instantSub: Boolean = false
    ): TranslateResult {
        if (jpegBytes.isEmpty()) {
            return TranslateResult(ok = false, error = "Empty image")
        }
        val cfg = BridgeStore.currentSettings
        val t0 = SystemClock.elapsedRealtime()

        // Dil / motor / bölge değiştiyse ekrandaki eski çeviriler geçersizdir
        val key = "$dst|$roi|${cfg.trEngine}|${cfg.ocrEngine}|${cfg.keepProperNouns}|${cfg.customNames}|${cfg.apiModels[cfg.trEngine]}|${cfg.customAiUrl}"
        if (streamMode && (resetStream || key != ses.key)) ses.reset(key)

        // 1) 160x90 hızlı sahne farkı (bekleyen daktilo/silinme/tuş ipucu yoksa ML Kit hiç çalışmaz!)
        var curThumb: ByteArray? = null
        var thumbDiff: ThumbDiff? = null
        if (streamMode) {
            val thumb = computeFastThumb(jpegBytes, roi)
            curThumb = thumb
            val prev = ses.lastThumb
            if (thumb != null && prev != null) {
                val diff = BridgeV2Protocol.computeThumbDiff(thumb, prev)
                thumbDiff = diff
                if (diff != null && diff.same && !ses.pending && !advanceHint && !sceneHint) {
                    val ms = (SystemClock.elapsedRealtime() - t0).coerceAtLeast(1)
                    return TranslateResult(ok = true, sameText = true, ocrMs = ms)
                }
            }
        }

        val fullBmp = BitmapFactory.decodeByteArray(jpegBytes, 0, jpegBytes.size)
            ?: return TranslateResult(ok = false, error = "Invalid JPEG image")
        val bmp = if (roi != null) {
            val x0 = round(roi.rx * fullBmp.width).toInt().coerceIn(0, (fullBmp.width - 16).coerceAtLeast(0))
            val y0 = round(roi.ry * fullBmp.height).toInt().coerceIn(0, (fullBmp.height - 16).coerceAtLeast(0))
            val cw = round(roi.rw * fullBmp.width).toInt().coerceIn(16, (fullBmp.width - x0).coerceAtLeast(1))
            val ch = round(roi.rh * fullBmp.height).toInt().coerceIn(16, (fullBmp.height - y0).coerceAtLeast(1))
            val cropped = android.graphics.Bitmap.createBitmap(fullBmp, x0, y0, cw, ch)
            if (cropped !== fullBmp) fullBmp.recycle()
            cropped
        } else fullBmp

        val boxes: List<TextBox>
        val colors: List<Triple<Int, Int, Int>>
        try {
            val rawBoxes = engine.recognizeBitmap(bmp, cfg)
            boxes = rawBoxes.mapNotNull { b ->
                val cleaned = BridgeTextLogic.cleanOcrText(b.text)
                if (cleaned.isEmpty() || !BridgeTextLogic.isTranslatableLine(cleaned)) null
                else b.copy(text = cleaned)
            }
            colors = boxes.map { sampleBoxColors(bmp, it) }
        } catch (e: Exception) {
            BridgeStore.logInfo("OCR", e.message ?: T("Unknown error"), isError = true)
            return TranslateResult(ok = false, error = "OCR: ${e.message ?: T("Unknown error")}")
        } finally {
            bmp.recycle()
        }
        val ocrMs = (SystemClock.elapsedRealtime() - t0).coerceAtLeast(1)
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
            val t1 = SystemClock.elapsedRealtime()
            val srcLines = transIndices.map { boxes[it].text }
            val trLines = try {
                engine.translateLines(srcLines, dst, cfg, nounGuard)
            } catch (e: Exception) {
                return translationFailed(e, ocrMs)
            }
            val trMs = (SystemClock.elapsedRealtime() - t1).coerceAtLeast(0)
            val outBoxes = transIndices.mapIndexed { k, bi ->
                val b = boxes[bi]
                val (bg, fg, style) = colors[bi]
                OutputBox(b.x, b.y, b.w, b.h, b.lineCount, style, bg, fg, b.text, trLines.getOrElse(k) { b.text })
            }
            BridgeStore.recordTranslation(
                ocrMs,
                trMs,
                outBoxes.first().tr,
                "$transport NORMAL",
                original = outBoxes.first().src
            )
            return TranslateResult(ok = true, ocrMs = ocrMs, trMs = trMs, boxes = outBoxes)
        }

        // ─── ANLIK AKIŞ: SIFIR-GECİKMELİ TEMİZLİK + DAKTİLO TAMAMLANMA BEKLEMELİ IoU TAKİPÇİSİ ───
        val nowMs = SystemClock.elapsedRealtime()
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

        val t1 = SystemClock.elapsedRealtime()
        var trMs = 0L
        if (needTrTxt.isNotEmpty()) {
            val trLines = try {
                engine.translateLines(needTrTxt, dst, cfg, nounGuard)
            } catch (e: Exception) {
                return translationFailed(e, ocrMs)
            }
            trMs = (SystemClock.elapsedRealtime() - t1).coerceAtLeast(0)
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
            BridgeStore.recordTranslation(
                ocrMs,
                trMs,
                first.tr,
                "$transport CANLI",
                original = first.src
            )
        }
        return TranslateResult(ok = true, ocrMs = ocrMs, trMs = trMs, boxes = outBoxes)
    }

    private fun translationFailed(e: Exception, ocrMs: Long): TranslateResult {
        val msg = e.message ?: e.javaClass.simpleName
        BridgeStore.logInfo(T("Translation"), msg, isError = true)
        return TranslateResult(ok = false, error = msg, ocrMs = ocrMs)
    }

    private fun readHttpLine(input: InputStream): String? {
        val baos = ByteArrayOutputStream(128)
        while (true) {
            val b = try {
                input.read()
            } catch (_: SocketTimeoutException) {
                return null
            } catch (_: Exception) {
                return null
            }
            if (b == -1) return if (baos.size() == 0) null else baos.toString("ISO-8859-1")
            if (b == '\n'.code) break
            if (b != '\r'.code) baos.write(b)
            if (baos.size() > 8192) return null
        }
        return baos.toString("ISO-8859-1")
    }

    private fun readExactBytes(input: InputStream, count: Int): ByteArray? {
        val buf = ByteArray(count)
        var off = 0
        while (off < count) {
            val n = try {
                input.read(buf, off, count - off)
            } catch (_: Exception) {
                return null
            }
            if (n <= 0) return null
            off += n
        }
        return buf
    }

    private fun writeJsonResponse(out: OutputStream, status: Int, jsonBody: String, keepAlive: Boolean) {
        val bodyBytes = jsonBody.toByteArray(StandardCharsets.UTF_8)
        val reason = when (status) {
            200 -> "OK"
            404 -> "Not Found"
            413 -> "Payload Too Large"
            else -> "Error"
        }
        val connValue = if (keepAlive) "keep-alive" else "close"
        val header = buildString {
            append("HTTP/1.1 ").append(status).append(' ').append(reason).append("\r\n")
            append("Content-Type: application/json; charset=utf-8\r\n")
            append("Content-Length: ").append(bodyBytes.size).append("\r\n")
            append("Connection: ").append(connValue).append("\r\n")
            append("\r\n")
        }
        out.write(header.toByteArray(StandardCharsets.US_ASCII))
        out.write(bodyBytes)
        out.flush()
    }
}
