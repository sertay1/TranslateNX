@file:OptIn(ExperimentalForeignApi::class, BetaInteropApi::class)

package com.sertay.translatenxbridge

import io.ktor.network.selector.SelectorManager
import io.ktor.network.sockets.InetSocketAddress
import io.ktor.network.sockets.aSocket
import io.ktor.network.sockets.openReadChannel
import io.ktor.network.sockets.openWriteChannel
import io.ktor.utils.io.readAvailable
import io.ktor.utils.io.writeByteArray
import kotlinx.cinterop.BetaInteropApi
import kotlinx.cinterop.ExperimentalForeignApi
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.runBlocking
import platform.AppKit.NSJPEGFileType
import platform.AppKit.NSBitmapImageRep
import platform.AppKit.NSCalibratedRGBColorSpace
import platform.AppKit.NSColor
import platform.AppKit.NSFont
import platform.AppKit.NSFontAttributeName
import platform.AppKit.NSForegroundColorAttributeName
import platform.AppKit.NSGraphicsContext
import platform.AppKit.NSRectFill
import platform.AppKit.drawAtPoint
import platform.AppKit.representationUsingType
import platform.Foundation.NSMakePoint
import platform.Foundation.NSMakeRect
import platform.Foundation.NSString
import platform.Foundation.create
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertNull
import kotlin.test.assertTrue
import kotlin.time.measureTime

/** Apple kitaplıklarıyla konuşan kısım: gerçek görüntü, gerçek Vision, gerçek ağ isteği */
class AppleHostTest {
    private class MacHost : AppleHost(FakeHost().offline) {
        override val deviceName = "Mac"
        override fun openUrl(url: String) {}
    }

    private val mac = MacHost()

    /** Alttaki koyu kutuda beyaz yazı */
    private fun frame(vararg lines: String): ByteArray {
        val rep = NSBitmapImageRep(
            bitmapDataPlanes = null, pixelsWide = 1280, pixelsHigh = 720, bitsPerSample = 8, samplesPerPixel = 4,
            hasAlpha = true, isPlanar = false, colorSpaceName = NSCalibratedRGBColorSpace, bytesPerRow = 0, bitsPerPixel = 0
        )
        NSGraphicsContext.saveGraphicsState()
        NSGraphicsContext.setCurrentContext(NSGraphicsContext.graphicsContextWithBitmapImageRep(rep))
        NSColor.colorWithCalibratedRed(0.35, 0.55, 0.4, 1.0).set()
        NSRectFill(NSMakeRect(0.0, 0.0, 1280.0, 720.0))
        NSColor.colorWithCalibratedRed(0.08, 0.1, 0.16, 1.0).set()
        NSRectFill(NSMakeRect(140.0, 40.0, 1000.0, 190.0))
        val style = mapOf<Any?, Any?>(NSFontAttributeName to NSFont.systemFontOfSize(36.0), NSForegroundColorAttributeName to NSColor.whiteColor)
        lines.forEachIndexed { i, t -> NSString.create(string = t).drawAtPoint(NSMakePoint(180.0, 160.0 - i * 54), withAttributes = style) }
        NSGraphicsContext.restoreGraphicsState()
        return rep.representationUsingType(NSJPEGFileType, emptyMap<Any?, Any>())!!.toBytes()
    }

    @Test
    fun pictureIsDecodedCroppedAndEncoded() {
        val p = mac.decode(frame("Hello"))!!
        assertEquals(listOf(1280, 720), listOf(p.width, p.height))
        fun near(rgb: Int, r: Int, g: Int, b: Int) = listOf(rgb shr 16 and 255 to r, rgb shr 8 and 255 to g, rgb and 255 to b).all { (x, y) -> x - y in -25..25 }
        assertTrue(near(p.rgb(10, 10), 89, 140, 102), p.rgb(10, 10).toString(16))
        assertTrue(near(p.rgb(1100, 660), 20, 26, 41), p.rgb(1100, 660).toString(16))
        val c = p.crop(140, 490, 1000, 190)
        assertEquals(p.rgb(150, 500), c.rgb(10, 10))
        val again = mac.decode(c.jpeg())!!
        assertEquals(listOf(1000, 190), listOf(again.width, again.height))
        assertNull(mac.decode("bozuk".encodeToByteArray()))
    }

    @Test
    fun gameTextIsReadInEveryScript() = runBlocking {
        host = mac
        val samples = listOf(
            listOf("The legend speaks of a hero", "who wields the sacred blade.") to "sacred blade",
            listOf("Köprünün ışıkları söndü,", "çabuk gitmeliyiz.") to "çabuk gitmeliyiz",
            listOf("こんにちは、勇者よ。", "剣を取りなさい。") to "剣",
            listOf("안녕하세요, 용사님.", "검을 드세요.") to "용사",
            listOf("欢迎来到这个世界，", "请拿起你的剑。") to "世界",
            listOf("Добро пожаловать, герой.", "Возьми этот меч.") to "герой"
        )
        val wrong = ArrayList<String>()
        for ((lines, expected) in samples) {
            val engine = Engine { t, d -> println("$t: $d") }
            val picture = mac.decode(frame(*lines.toTypedArray()))!!
            var boxes = emptyList<TextBox>()
            val took = measureTime { boxes = engine.recognize(picture, Settings()) }
            println("OKUMA $took: $boxes")
            // Noktayla biten kısa cümleler ayrı kutuda kalır (TextLogic.mergeDialogueLines)
            val placed = boxes.sumOf { it.lineCount } == 2 && boxes.all { it.x in 0.1..0.18 && it.y in 0.68..0.84 && it.y + it.h < 0.9 }
            if (!placed || boxes.none { expected in it.text }) wrong.add("$expected: $boxes")
        }
        assertEquals(emptyList(), wrong.toList())
    }

    @Test
    fun webRequestsReportRedirectsAndTimeouts() = runBlocking {
        val selector = SelectorManager(Dispatchers.Default)
        val server = aSocket(selector).tcp().bind("127.0.0.1", 0)
        val seen = ArrayList<String>()
        val job = launch(Dispatchers.Default) {
            while (true) {
                val c = server.accept()
                launch {
                    val input = c.openReadChannel()
                    val buf = ByteArray(4096)
                    var text = ""
                    while ("\r\n\r\n" !in text || ("POST" in text && "gövde" !in text)) {
                        val n = input.readAvailable(buf)
                        if (n < 0) break
                        text += buf.decodeToString(0, n)
                    }
                    seen.add(text)
                    if ("/slow" in text) delay(5000)
                    val head = if ("/go" in text) "302 Found\r\nLocation: http://127.0.0.1:1/x" else "200 OK"
                    val body = "şöyle".encodeToByteArray()
                    val out = c.openWriteChannel()
                    out.writeByteArray("HTTP/1.1 $head\r\nContent-Length: ${body.size}\r\nConnection: close\r\n\r\n".encodeToByteArray() + body)
                    out.flushAndClose()
                }
            }
        }
        val base = "http://127.0.0.1:${(server.localAddress as InetSocketAddress).port}"
        val ok = mac.http("POST", "$base/a?q=${urlEncode("ç d")}", mapOf("X-Key" to "k1"), "gövde".encodeToByteArray(), 3000)
        assertEquals("200 şöyle", "${ok.status} ${ok.text}")
        assertTrue("X-Key: k1" in seen[0] && "/a?q=%C3%A7%20d" in seen[0], seen[0])
        assertEquals(302, mac.http("GET", "$base/go", emptyMap(), null, 3000).status)  // anahtar başka adrese gitmez
        assertEquals("No response", runCatching { mac.http("GET", "$base/slow", emptyMap(), null, 700) }.exceptionOrNull()?.message)
        assertEquals("Could not connect", runCatching { mac.http("GET", "http://127.0.0.1:1/", emptyMap(), null, 3000) }.exceptionOrNull()?.message)
        job.cancel()
        server.close()
        selector.close()
    }

    @Test
    fun addressAndNames() {
        println("ADRES ${mac.localIp()} DİL ${mac.systemLanguage}")
        assertTrue(CloudEngines.isLanAddress(mac.localIp()))
        assertTrue(mac.compareNames("Çekçe", "Danca", "tr") < 0)
        assertTrue(mac.compareNames("Çekçe", "Cava", "tr") > 0)
    }
}
