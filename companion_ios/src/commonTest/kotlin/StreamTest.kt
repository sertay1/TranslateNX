package com.sertay.translatenxbridge

import io.ktor.network.selector.SelectorManager
import io.ktor.network.sockets.Datagram
import io.ktor.network.sockets.InetSocketAddress
import io.ktor.network.sockets.Socket
import io.ktor.network.sockets.aSocket
import io.ktor.network.sockets.openReadChannel
import io.ktor.network.sockets.openWriteChannel
import io.ktor.utils.io.ByteReadChannel
import io.ktor.utils.io.ByteWriteChannel
import io.ktor.utils.io.readByteArray
import io.ktor.utils.io.readRemaining
import io.ktor.utils.io.writeByteArray
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.runBlocking
import kotlinx.coroutines.withTimeout
import kotlinx.io.Buffer
import kotlinx.io.readByteArray
import kotlin.test.AfterTest
import kotlin.test.BeforeTest
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertIs
import kotlin.test.assertTrue

/** PC köprüsünün canlı akış testleri (tests/test_bridge_pc.py Bridge) */
internal class StreamTest : BridgeEvents {
    private val fake = FakeHost()
    override var settings = Settings()
    private val problems = ArrayList<String>()
    private var switch = SwitchSettings()
    override fun seen() {}
    override fun translated(src: String, tr: String, ocrMs: Long, trMs: Long, netMs: Long) {}
    override fun problem(title: String, detail: String) { problems.add("$title: $detail") }
    override fun exchangeSettings(body: String): String? =
        switch.exchange(body, elapsedMs())?.let { (next, reply) -> switch = next; reply }

    private lateinit var processor: FrameProcessor
    private var server: BridgeServer? = null
    private val selector = SelectorManager(Dispatchers.Default)

    @BeforeTest
    fun setUp() {
        host = fake
        I18n.load("en")
        processor = FrameProcessor(Engine(::problem), this)
    }

    @AfterTest
    fun tearDown() = runBlocking {
        server?.stop()
        selector.close()
    }

    private fun kind(r: TranslateResult) = when {
        !r.ok -> "ERROR"
        r.sameText -> "SAME"
        r.noText -> "CLEAR"
        else -> r.boxes.joinToString("|") { it.tr }
    }

    private suspend fun send(ses: FrameProcessor.StreamSession, text: String, instant: Boolean = true, reset: Boolean = false, dst: String = "tr") =
        kind(processor.processFrame(ses, frame(text), dst, streamMode = true, resetStream = reset, advanceHint = false, sceneHint = false, instantSub = instant))

    private fun frame(text: String) = "\u0001$text".encodeToByteArray()

    private suspend fun untilShown(ses: FrameProcessor.StreamSession, text: String): String {
        repeat(40) {
            delay(50)
            val r = send(ses, text, instant = false)
            if (r != "SAME") return r
        }
        return "SAME"
    }

    @Test
    fun emptyScreenIsClearedOnce() = runBlocking {
        val ses = FrameProcessor.StreamSession()
        assertEquals(listOf("CLEAR", "SAME"), List(2) { send(ses, "") })
    }

    @Test
    fun resetResendsEverything() = runBlocking {
        val ses = FrameProcessor.StreamSession()
        assertEquals("TR:$HELLO", send(ses, HELLO))
        assertEquals("SAME", send(ses, HELLO))
        assertEquals("TR:$HELLO", send(ses, HELLO, reset = true))
        assertEquals("CLEAR", send(ses, ""))
        assertEquals(listOf(HELLO), fake.asked)  // ikincisi önbellekten
    }

    @Test
    fun typewriterWaitsForTheText() = runBlocking {
        val ses = FrameProcessor.StreamSession()
        assertEquals("CLEAR", send(ses, HELLO, instant = false))
        assertEquals("TR:$HELLO", untilShown(ses, HELLO))
        for (n in listOf(8, 14, 20)) assertTrue(send(ses, GATE.take(n), instant = false) in listOf("CLEAR", "SAME"))
        assertEquals("TR:$GATE", untilShown(ses, GATE))
        assertEquals(listOf(HELLO, GATE), fake.asked)  // yarım cümle çevrilmedi
    }

    /** Her karede okunan kutuları verir; dönüş: her kareden sonra Switch'in ekranı (PC testindeki feed) */
    private suspend fun feed(ses: FrameProcessor.StreamSession, reads: List<List<TextBox>>, shake: Int, wait: Long = 0): List<List<String>> {
        var screen = emptyList<String>()
        return reads.mapIndexed { n, boxes ->
            fake.reads = boxes
            fake.level = 60 + n % 2 * shake
            val r = processor.processFrame(ses, frame("x"), "tr", true, false, advanceHint = true, sceneHint = false, instantSub = true)
            assertTrue(r.ok)
            if (!r.sameText) screen = r.boxes.map { it.src }
            delay(wait)
            screen
        }.also { fake.reads = null }
    }

    private val first = "I have been waiting for you at"
    private val second = "the old bridge since sunrise."
    private val whole = TextBox(.2, .78, .5, .09, "$first $second", 2)

    @Test
    fun unsteadyReadingDoesNotBlink() = runBlocking {
        val top = TextBox(.2, .78, .5, .04, first)
        val odd = mapOf(
            "okunamadı" to emptyList(), "satır atlandı" to listOf(top),
            "farklı okundu" to listOf(whole.copy(text = whole.text.replace("waiting", "walt1ng").replace("sunrise", "sunr1se"))),
            "bölündü" to listOf(TextBox(.2, .78, .18, .04, first), TextBox(.52, .83, .18, .04, second))
        )
        for ((name, o) in odd) for (shake in listOf(0, 6)) {
            val seen = feed(FrameProcessor.StreamSession(), listOf(listOf(whole), o, listOf(whole), o, listOf(whole)), shake)
            assertEquals(setOf(listOf(whole.text)), seen.toSet(), "$name $shake")
        }
        val two = listOf(TextBox(.1, .70, .25, .04, first), TextBox(.6, .70, .25, .04, second))
        val seen = feed(FrameProcessor.StreamSession(), listOf(two, listOf(TextBox(.1, .70, .75, .04, "$first $second")), two), 6)
        assertEquals(setOf(listOf(first, second)), seen.toSet())
    }

    @Test
    fun noiseNextToTextNeverShows() = runBlocking {
        val noise = listOf(TextBox(.75, .6, .08, .05, "ll"), TextBox(.75, .6, .08, .05, "Wmn vYx oK", score = .3))
        val seen = feed(FrameProcessor.StreamSession(), List(16) { if (it % 3 == 0) listOf(whole) else listOf(whole, noise[it % 2]) }, 6, 30)
        assertEquals(setOf(listOf(whole.text)), seen.toSet())
    }

    @Test
    fun replacedAndRemovedTextLeavesAtOnce() = runBlocking {
        val ses = FrameProcessor.StreamSession()
        assertEquals(listOf(GATE), feed(ses, listOf(listOf(whole), listOf(TextBox(.2, .78, .5, .04, GATE))), 6).last())
    }

    @Test
    fun consolesDoNotShareState() = runBlocking {
        val a = FrameProcessor.StreamSession()
        val b = FrameProcessor.StreamSession()
        assertEquals("TR:$HELLO", send(a, HELLO))
        assertEquals("TR:$GATE", send(b, GATE))
        assertEquals("SAME", send(a, HELLO))
        assertEquals("TR:$HELLO", send(a, HELLO, dst = "de"))  // dil değişince yeniden
    }

    @Test
    fun errorsAreRetriedOnTheSameFrame() = runBlocking {
        val ses = FrameProcessor.StreamSession()
        fake.translateFails = true
        assertEquals("ERROR", send(ses, HELLO))
        fake.translateFails = false
        assertEquals("TR:$HELLO", send(ses, HELLO))
        fake.readFails = true
        assertEquals("ERROR", send(ses, GATE))
        fake.readFails = false
        assertEquals("TR:$GATE", send(ses, GATE))
        assertEquals(2, problems.size)
    }

    @Test
    fun apiFailureFallsBackToFreeAndIsNotRemembered() = runBlocking {
        settings = Settings(trEngine = "deepl", trKeys = mapOf("deepl" to "k"), customNames = "Zelda")
        val google = fake.http
        var deepl = 0
        fake.http = { m, u, h, b ->
            if ("deepl" in u) {
                deepl++
                assertEquals("DeepL-Auth-Key k", h["Authorization"])
                if (deepl == 1) HttpReply(403, """{"message":"x"}""") else HttpReply(200, """{"translations":[{"text":"DL X001X"}]}""")
            } else google(m, u, h, b)
        }
        val ses = FrameProcessor.StreamSession()
        assertEquals("TR:Hello Zelda my friend", send(ses, "Hello Zelda my friend"))
        assertTrue(problems.single().startsWith("DeepL: HTTP 403"), problems.toString())
        assertEquals("DL Zelda", send(ses, "Hello Zelda my friend", reset = true))
    }

    @Test
    fun offlineUsesThePackAndOtherwiseGoogle() = runBlocking {
        settings = Settings(trEngine = "offline")
        val engine = Engine(::problem)
        suspend fun tr(t: String) = engine.translateLines(listOf(t), "tr", settings, ProperNounGuard()).single()
        assertEquals("TR:$HELLO", tr(HELLO))
        assertEquals(null, engine.missingPair)
        fake.packs["en-tr"] = 1
        assertEquals("TR:$HELLO", tr(HELLO))
        assertEquals("en" to "tr", engine.missingPair)
        fake.packs["en-tr"] = 2
        assertEquals("en-tr:$HELLO", tr(HELLO))
        assertEquals(null, engine.missingPair)
    }

    // ─── Gerçek bağlantı ───

    private suspend fun listen(): Int {
        for (attempt in 0..20) {
            val port = 20000 + (elapsedMs() * 7 % 20000).toInt() + attempt * 10
            val s = BridgeServer(this, processor, port, port + 1)
            if (runCatching { s.start() }.isSuccess) {
                server = s
                return port
            }
        }
        error("kapı yok")
    }

    private class Line(val socket: Socket) {
        val input: ByteReadChannel = socket.openReadChannel()
        val output: ByteWriteChannel = socket.openWriteChannel()
    }

    private suspend fun connect(port: Int) = Line(aSocket(selector).tcp().connect("127.0.0.1", port))

    private suspend fun Line.ask(text: String, flags: Int = BridgeV2Protocol.FLAG_STREAM or BridgeV2Protocol.FLAG_INSTANT_SUB): String {
        val j = frame(text)
        output.writeByteArray("TXB2".encodeToByteArray() + flags.toByte() + "TR".encodeToByteArray() + byteArrayOf(0, 0) +
            ByteArray(4) { (j.size shr (8 * it)).toByte() } + (if (flags and BridgeV2Protocol.FLAG_CROP_ROI != 0) ByteArray(8) { -1 } else ByteArray(0)) + j)
        output.flush()
        val h = input.readByteArray(11)
        fun u16(b: ByteArray, at: Int) = (b[at].toInt() and 0xFF) or ((b[at + 1].toInt() and 0xFF) shl 8)
        val count = u16(h, 9)
        return when (h[4].toInt()) {
            0 -> "SAME"
            2 -> "CLEAR"
            3 -> "ERROR:" + input.readByteArray(count).decodeToString()
            else -> List(count) {
                val b = input.readByteArray(20)
                input.readByteArray(u16(b, 16))
                input.readByteArray(u16(b, 18)).decodeToString()
            }.joinToString("|")
        }
    }

    @Test
    fun switchTalksOverTcp() = runBlocking {
        withTimeout(20_000) {
            val port = listen()
            val a = connect(port + 2)
            assertEquals("TR:$HELLO", a.ask(HELLO))
            assertEquals("SAME", a.ask(HELLO))
            assertEquals("CLEAR", a.ask(""))
            assertEquals("TR:$GATE", a.ask(GATE, 0x31))  // seçili alan
            fake.translateFails = true
            assertTrue(a.ask("Something else entirely.").startsWith("ERROR:"))
            fake.translateFails = false
            a.socket.close()
            val b = connect(port + 2)
            assertEquals("TR:$GATE", b.ask(GATE))  // yeni bağlantıya "aynı" denmez
            b.output.writeByteArray(ByteArray(13))  // bozuk başlık: bağlantı kapanır
            b.output.flush()
            assertTrue(runCatching { b.input.readByteArray(1) }.isFailure)
        }
    }

    private suspend fun http(port: Int, request: String): String {
        val c = connect(port)
        c.output.writeByteArray(request.encodeToByteArray())
        c.output.flush()
        return c.input.readRemaining().readByteArray().decodeToString().also { c.socket.close() }
    }

    @Test
    fun httpAndDiscoveryAnswer() = runBlocking {
        withTimeout(20_000) {
            val port = listen()
            val ping = JSONObject(http(port, "GET /ping HTTP/1.1\r\nConnection: close\r\n\r\n").substringAfter("\r\n\r\n"))
            assertEquals("translatenx-bridge", ping.getString("service"))
            assertEquals((port + 2).toLong(), ping.getLong("tcp_port"))

            fun translate(extra: String) = frame(HELLO).let {
                "POST /translate?dst=tr&mode=stream&instant=1$extra HTTP/1.1\r\nConnection: close\r\nContent-Length: ${it.size}\r\n\r\n${it.decodeToString()}"
            }
            val first = JSONObject(http(port, translate("")).substringAfter("\r\n\r\n"))
            assertEquals("TR:$HELLO", first.getJSONArray("boxes").getJSONObject(0).getString("tr"))
            assertTrue("same_text" in http(port, translate("")))
            assertTrue("TR:" in http(port, translate("&reset=1")))

            val body = """{"ack":0,"settings":{"dst_lang":"tr"}}"""
            fun settings(type: String) = "POST /settings HTTP/1.1\r\nConnection: close\r\nContent-Type: $type\r\nContent-Length: ${body.length}\r\n\r\n$body"
            assertTrue(http(port, settings("text/plain")).startsWith("HTTP/1.1 400"))
            assertTrue(http(port, settings("application/json")).startsWith("HTTP/1.1 200"))
            assertEquals("tr", switch.value("dst_lang"))
            assertTrue(http(port, "GET /etc HTTP/1.0\r\n\r\n").startsWith("HTTP/1.1 404"))
            assertTrue(http(port, "POST /translate HTTP/1.1\r\nContent-Length: 99999999\r\n\r\n").startsWith("HTTP/1.1 413"))

            val udp = aSocket(selector).udp().bind(InetSocketAddress("127.0.0.1", 0))
            val to = InetSocketAddress("127.0.0.1", port + 1)
            udp.send(Datagram(Buffer().apply { write("bozuk".encodeToByteArray()) }, to))
            udp.send(Datagram(Buffer().apply { write(BridgeServer.DISCOVERY_MAGIC.encodeToByteArray()) }, to))
            val answer = withTimeout(3000) { udp.receive() }.packet.readByteArray().decodeToString()
            assertEquals("ios", JSONObject(answer).getString("device"))
            udp.close()
        }
    }

    @Test
    fun serverStopsAndStartsAgainOnTheSamePort() = runBlocking {
        withTimeout(20_000) {
            val port = listen()
            repeat(3) {
                val c = connect(port + 2)
                assertEquals("TR:$HELLO", c.ask(HELLO))
                server!!.stop()
                assertTrue(runCatching { c.ask(HELLO) }.isFailure)
                assertTrue(runCatching { connect(port + 2).ask(HELLO) }.isFailure)
                server!!.start()
            }
        }
    }

    // ─── Bulut ───

    @Test
    fun retiredModelIsReplacedAndRemembered() = runBlocking {
        val models = ArrayList<String>()
        fake.http = { method, url, headers, body ->
            assertEquals("Bearer k", headers["Authorization"])
            if (method == "GET") HttpReply(200, """{"data":[{"id":"gpt-6.5-luna"},{"id":"gpt-7-luna"},{"id":"whisper-1"}]}""")
            else {
                val model = JSONObject(body!!.decodeToString()).getString("model")
                models.add(model)
                if (model == "gpt-6-luna") HttpReply(404, """{"error":{"message":"model not found"}}""")
                else HttpReply(200, """{"choices":[{"message":{"content":"[\"Merhaba\"]"}}]}""")
            }
        }
        val engines = CloudEngines()
        repeat(2) { assertEquals(listOf("Merhaba"), engines.translate("openai", listOf("Hello"), "tr", "k")) }
        assertEquals(listOf("gpt-6-luna", "gpt-7-luna", "gpt-7-luna"), models)
    }

    @Test
    fun plainHttpIsOnlyForLocalServers() = runBlocking {
        for (ok in listOf("http://192.168.1.20:11434/v1", "http://localhost:1234", "http://mac.local/v1")) assertTrue(CloudEngines.isPrivateHost(ok), ok)
        for (bad in listOf("http://example.com/v1", "http://192.168.1.20@example.com/", "http://8.8.8.8/", "http://192.168.1/")) assertFalse(CloudEngines.isPrivateHost(bad), bad)
        val e = runCatching { CloudEngines().translate("custom_ai", listOf("a"), "tr", "k", url = "http://example.com/v1") }.exceptionOrNull()
        assertTrue(assertIs<Exception>(e).message!!.contains("https"))
    }
}
