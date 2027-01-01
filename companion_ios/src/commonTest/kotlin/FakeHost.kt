package com.sertay.translatenxbridge

import kotlinx.coroutines.delay
import kotlinx.io.IOException

internal const val HELLO = "Hello brave traveler, welcome."
internal const val GATE = "The gate is now open for you."

/** Kare = yazının kendisi. Yazı değişince görüntü de değişir. */
class FakePicture(val text: String, private val level: Int? = null) : Picture {
    override val width = 1280
    override val height = 720
    private val seed = text.hashCode()
    override fun rgb(x: Int, y: Int): Int {
        if (level != null) return level * 0x010101
        if (text.isEmpty() || x !in 217..985 || y !in 554..597) return 0x202830
        return if ((seed shr ((x / 16 + y / 16 * 7) % 31)) and 1 == 1) 0xF0F0F0 else 0x202830
    }
    override fun crop(x: Int, y: Int, w: Int, h: Int) = this
    override fun jpeg() = text.encodeToByteArray()
}

class FakeHost : Host {
    override val deviceName = "Test"
    override var systemLanguage = "tr-TR"
    var config: String? = null
    var translateFails = false
    var translateDelay = 0L
    var readFails = false
    val asked = ArrayList<String>()
    /** Doluysa her karede bunlar okunur; level karenin düz grisi (arka plan kıpırtısı) */
    var reads: List<TextBox>? = null
    var level = 60
    val opened = ArrayList<String>()
    var http: suspend (String, String, Map<String, String>, ByteArray?) -> HttpReply = ::google

    var packs = HashMap<String, Int>()
    override val offline = object : OfflineTranslator {
        override var languages = 20
        override suspend fun status(src: String, dst: String) = packs["$src-$dst"] ?: 0
        override suspend fun translate(lines: List<String>, src: String, dst: String) = lines.map { "$src-$dst:$it" }
        override suspend fun install(src: String, dst: String) {
            if (packs["$src-$dst"] != 1) throw IOException("yok")
            packs["$src-$dst"] = 2
        }
    }

    override fun localIp() = "192.168.1.20"
    override fun asset(path: String) = when (path) {
        "i18n/en.json" -> """{"@names":{"tr":"Turkish","en":"English","ja":"Japanese","iw":"Hebrew"}}"""
        "i18n/tr.json" -> """{"Free":"Ücretsiz","@names":{"tr":"Türkçe","en":"İngilizce","ja":"Japonca","iw":"İbranice"}}"""
        else -> null
    }
    override fun loadConfig() = config
    override fun saveConfig(json: String) { config = json }
    override fun compareNames(a: String, b: String, lang: String) = a.compareTo(b)
    override fun decode(jpeg: ByteArray): Picture = FakePicture(jpeg.decodeToString().trim('\u0001'), if (reads != null) level else null)
    override fun recognize(picture: Picture, script: String): List<TextBox> {
        if (readFails) error("ocr")
        reads?.let { return it }
        val t = (picture as FakePicture).text
        return if (t.isEmpty()) emptyList() else listOf(TextBox(.17, .77, .6, .06, t))
    }
    override suspend fun http(method: String, url: String, headers: Map<String, String>, body: ByteArray?, timeoutMs: Int) =
        http(method, url, headers, body)
    override fun openUrl(url: String) { opened.add(url) }

    private suspend fun google(method: String, url: String, headers: Map<String, String>, body: ByteArray?): HttpReply {
        val q = decode(url.substringAfter("&q=", ""))
        if (q.isEmpty()) return HttpReply(404, "")
        asked.add(q)
        delay(translateDelay)
        if (translateFails) throw IOException("ağ hatası")
        val rows = q.split('\n').joinToString("\n") { "TR:$it" }
        return HttpReply(200, JSONArray(listOf(JSONArray(listOf(JSONArray(listOf(rows, q)))), null, "en")).toString())
    }

    private fun decode(s: String): String {
        val out = ArrayList<Byte>()
        var i = 0
        while (i < s.length) {
            if (s[i] == '%') { out.add(s.substring(i + 1, i + 3).toInt(16).toByte()); i += 3 } else out.add(s[i++].code.toByte())
        }
        return out.toByteArray().decodeToString()
    }
}
