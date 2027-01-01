package com.sertay.translatenxbridge

import io.ktor.network.selector.SelectorManager
import io.ktor.network.sockets.BoundDatagramSocket
import io.ktor.network.sockets.Datagram
import io.ktor.network.sockets.InetSocketAddress
import io.ktor.network.sockets.ServerSocket
import io.ktor.network.sockets.Socket
import io.ktor.network.sockets.SocketAddress
import io.ktor.network.sockets.aSocket
import io.ktor.network.sockets.openReadChannel
import io.ktor.network.sockets.openWriteChannel
import io.ktor.utils.io.ByteReadChannel
import io.ktor.utils.io.ByteWriteChannel
import io.ktor.utils.io.readByte
import io.ktor.utils.io.readByteArray
import io.ktor.utils.io.writeByteArray
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.cancelAndJoin
import kotlinx.coroutines.delay
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.withTimeout
import kotlinx.io.Buffer
import kotlinx.io.readByteArray

/** Switch'in bağlandığı köprü: HTTP (8765), kesintisiz TCP akışı (8767) ve cihaz bulma (UDP 8766). */
internal class BridgeServer(
    private val events: BridgeEvents,
    private val processor: FrameProcessor,
    private val port: Int = PORT,
    private val udpPort: Int = DISCOVERY_UDP_PORT
) {
    companion object {
        const val VERSION = "2.5.0"
        const val PORT = 8765
        const val DISCOVERY_UDP_PORT = 8766
        const val DISCOVERY_MAGIC = "TRANSLATENX_DISCOVER_V1"
        private const val MAX_BODY_BYTES = 8 * 1024 * 1024
        private const val MAX_CLIENTS = 32
        private const val HTTP_IDLE_MS = 15_000L
        private const val TCP_IDLE_MS = 300_000L  // tuşla çeviride iki basış arası uzun olabilir
        private const val FRAME_MS = 20_000L
    }

    private var scope: CoroutineScope? = null
    private val sessions = HashMap<String, FrameProcessor.StreamSession>()
    private val sessionsLock = Mutex()

    /** Kapılar açılamazsa istisna atar. */
    suspend fun start() {
        check(scope == null)
        val selector = SelectorManager(Dispatchers.Default)
        val s = CoroutineScope(SupervisorJob() + Dispatchers.Default)
        s.coroutineContext[Job]!!.invokeOnCompletion { selector.close() }
        try {
            val http = aSocket(selector).tcp().bind("0.0.0.0", port) { reuseAddress = true }
            s.accept(http) { client, input, output, ip -> serveHttp(client, input, output, ip) }
            val tcp = aSocket(selector).tcp().bind("0.0.0.0", port + 2) { reuseAddress = true }
            s.accept(tcp) { client, input, output, _ -> serveStream(client, input, output) }
        } catch (e: Exception) {
            s.cancel()
            throw e
        }
        s.launch { discovery(selector) }
        scope = s
    }

    suspend fun stop() {
        val s = scope ?: return
        scope = null
        s.coroutineContext[Job]!!.cancelAndJoin()
        sessionsLock.withLock { sessions.clear() }
    }

    private fun CoroutineScope.accept(
        server: ServerSocket, serve: suspend (Socket, ByteReadChannel, ByteWriteChannel, String) -> Unit
    ) = launch {
        val clients = SupervisorJob(coroutineContext[Job])
        try {
            while (isActive) {
                val client = try {
                    server.accept()
                } catch (e: CancellationException) {
                    throw e
                } catch (e: Exception) {
                    delay(200)
                    continue
                }
                val ip = addressOf(client.remoteAddress)
                // Şifresiz köprü yalnızca yerel ağa hizmet verir
                if (!CloudEngines.isLanAddress(ip) || clients.children.count() >= MAX_CLIENTS) {
                    client.close()
                    continue
                }
                launch(clients) {
                    try {
                        serve(client, client.openReadChannel(), client.openWriteChannel(), ip)
                    } catch (e: CancellationException) {
                        if (!isActive) throw e  // köprü kapanıyor; değilse bağlantı zaman aşımına uğradı
                    } catch (_: Exception) {
                        // Switch bağlantıyı kapattı
                    } finally {
                        client.close()
                    }
                }
            }
        } finally {
            server.close()
        }
    }

    private fun addressOf(a: SocketAddress): String {
        val inet = a as? InetSocketAddress ?: return ""
        val raw = inet.resolveAddress() ?: return inet.hostname
        return if (raw.size < 4) "" else raw.takeLast(4).joinToString(".") { (it.toInt() and 0xFF).toString() }
    }

    internal fun infoJson(): String {
        val cfg = events.settings
        return JSONObject().put("service", "translatenx-bridge").put("v", 2).put("version", VERSION)
            .put("port", port).put("tcp_port", port + 2).put("name", host.deviceName).put("device", "ios")
            .put("ocr", if (cfg.ocrEngine == "auto") "vision" else cfg.ocrEngine).put("tr", cfg.trEngine).toString()
    }

    private suspend fun discovery(selector: SelectorManager) {
        while (true) {
            var socket: BoundDatagramSocket? = null
            try {
                socket = aSocket(selector).udp().bind(InetSocketAddress("0.0.0.0", udpPort)) { reuseAddress = true }
                while (true) {
                    val d = socket.receive()
                    if (!d.packet.readByteArray().decodeToString().trim().startsWith(DISCOVERY_MAGIC)) continue
                    events.seen()
                    socket.send(Datagram(Buffer().apply { write(infoJson().encodeToByteArray()) }, d.address))
                }
            } catch (e: CancellationException) {
                throw e
            } catch (_: Exception) {
                // Yerel ağ izni henüz verilmediyse yanıt gönderilemez; Switch yeniden sorar
            } finally {
                socket?.close()
            }
            delay(300)
        }
    }

    // ─── TCP V2 ───

    private suspend fun serveStream(client: Socket, input: ByteReadChannel, output: ByteWriteChannel) {
        events.seen()
        val session = FrameProcessor.StreamSession()
        while (true) {
            val req = BridgeV2Protocol.decodeRequestHeader(withTimeout(TCP_IDLE_MS) { input.readByteArray(13) }) ?: return
            val began = elapsedMs()
            var roi: CropRoi? = null
            val jpeg = withTimeout(FRAME_MS) {
                if (req.flags and BridgeV2Protocol.FLAG_CROP_ROI != 0) roi = BridgeV2Protocol.decodeCropRoi(input.readByteArray(8))
                input.readByteArray(req.jpegLen)
            }
            fun on(flag: Int) = req.flags and flag != 0
            val res = processor.processFrame(
                session, jpeg, req.dstLang,
                streamMode = on(BridgeV2Protocol.FLAG_STREAM), resetStream = on(BridgeV2Protocol.FLAG_RESET),
                advanceHint = on(BridgeV2Protocol.FLAG_ADVANCE), sceneHint = on(BridgeV2Protocol.FLAG_SCENE_HINT),
                netMs = elapsedMs() - began, roi = roi, instantSub = on(BridgeV2Protocol.FLAG_INSTANT_SUB)
            )
            output.writeByteArray(BridgeV2Protocol.encodeResponse(res))
            output.flush()
            events.seen()
        }
    }

    // ─── HTTP ───

    private suspend fun serveHttp(client: Socket, input: ByteReadChannel, output: ByteWriteChannel, ip: String) {
        while (true) {
            val head = withTimeout(HTTP_IDLE_MS) { readHead(input) } ?: return
            val parts = head[0].split(' ')
            if (parts.size < 2) return
            val method = parts[0].uppercase()
            val headers = head.drop(1).filter { ':' in it }
                .associate { it.substringBefore(':').trim().lowercase() to it.substringAfter(':').trim() }
            if (headers["expect"].equals("100-continue", ignoreCase = true)) {
                output.writeByteArray("HTTP/1.1 100 Continue\r\n\r\n".encodeToByteArray())
                output.flush()
            }
            val length = headers["content-length"]?.toLongOrNull() ?: 0L
            if (length !in 0..MAX_BODY_BYTES) return reply(output, 413, """{"ok":false,"error":"Payload too large"}""", false)
            val body = if (length > 0) withTimeout(FRAME_MS) { input.readByteArray(length.toInt()) } else ByteArray(0)
            val connection = headers["connection"]?.lowercase()
            val keepAlive = if (parts.getOrNull(2) == "HTTP/1.0") connection == "keep-alive" else connection != "close"
            val path = parts[1].substringBefore('?')
            val query = BridgeTextLogic.parseQueryParams(parts[1])

            when {
                method == "GET" && (path == "/ping" || path == "/") -> {
                    if (path == "/ping") events.seen()
                    reply(output, 200, infoJson(), keepAlive)
                }
                method == "POST" && path == "/translate" -> {
                    events.seen()
                    val session = sessionsLock.withLock { sessions.getOrPut(ip) { FrameProcessor.StreamSession() } }
                    val res = processor.processFrame(
                        session, body, query["dst"].orEmpty().lowercase().ifBlank { "tr" },
                        streamMode = query["mode"]?.lowercase() == "stream", resetStream = query["reset"] == "1",
                        advanceHint = query["advance"] == "1", sceneHint = query["scene"] == "1", instantSub = query["instant"] == "1"
                    )
                    reply(output, 200, resultJson(res), keepAlive)
                }
                method == "POST" && path == "/settings" -> {
                    // JSON türü zorunlu: tarayıcıdaki yabancı bir sayfa bu türü izinsiz gönderemez
                    val isJson = headers["content-type"].orEmpty().substringBefore(';').trim().equals("application/json", ignoreCase = true)
                    val answer = if (isJson && body.size in 1..SwitchSettings.MAX_BODY) events.exchangeSettings(body.decodeToString()) else null
                    if (answer != null) events.seen()
                    reply(output, if (answer != null) 200 else 400, answer ?: """{"ok":false,"error":"Invalid settings"}""", keepAlive)
                }
                else -> reply(output, 404, """{"ok":false,"error":"Not found"}""", keepAlive)
            }
            if (!keepAlive) return
        }
    }

    /** İstek satırı ve başlıklar; çok uzunsa veya bağlantı kapandıysa null */
    private suspend fun readHead(input: ByteReadChannel): List<String>? {
        val lines = ArrayList<String>()
        val line = StringBuilder()
        var total = 0
        while (true) {
            val c = (input.readByte().toInt() and 0xFF).toChar()
            if (++total > 16 * 1024) return null
            if (c != '\n') {
                if (c != '\r') line.append(c)
                continue
            }
            if (line.isNotEmpty()) lines.add(line.toString()) else if (lines.isNotEmpty()) return lines
            line.clear()
        }
    }

    private suspend fun reply(output: ByteWriteChannel, status: Int, json: String, keepAlive: Boolean) {
        val body = json.encodeToByteArray()
        val reason = when (status) { 200 -> "OK"; 404 -> "Not Found"; 413 -> "Payload Too Large"; else -> "Error" }
        val head = "HTTP/1.1 $status $reason\r\nContent-Type: application/json; charset=utf-8\r\nContent-Length: ${body.size}\r\n" +
            "Connection: ${if (keepAlive) "keep-alive" else "close"}\r\n\r\n"
        output.writeByteArray(head.encodeToByteArray() + body)
        output.flush()
    }

    private fun resultJson(res: TranslateResult): String {
        val o = JSONObject().put("ok", res.ok)
        if (!res.ok) return o.put("error", res.error).toString()
        o.put("ocr_ms", res.ocrMs).put("tr_ms", res.trMs)
        if (res.sameText) return o.put("same_text", true).toString()
        if (res.noText) o.put("no_text", true)
        return o.put("boxes", JSONArray(res.boxes.map { b ->
            JSONObject().put("x", b.x).put("y", b.y).put("w", b.w).put("h", b.h).put("lines", b.lines).put("style", b.style)
                .put("bg", b.bg).put("fg", b.fg).put("src", b.src).put("tr", b.tr)
        })).toString()
    }
}
