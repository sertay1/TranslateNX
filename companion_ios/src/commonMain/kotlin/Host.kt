package com.sertay.translatenxbridge

import kotlin.time.Clock
import kotlin.time.TimeSource

/** Çözülmüş kare */
interface Picture {
    val width: Int
    val height: Int
    /** 0xRRGGBB */
    fun rgb(x: Int, y: Int): Int
    fun crop(x: Int, y: Int, w: Int, h: Int): Picture
    fun jpeg(): ByteArray
}

class HttpReply(val status: Int, val text: String)

/** Çevrimdışı çeviri (iPhone'da Apple'ın Translation kitaplığı) */
interface OfflineTranslator {
    /** Çevrilebilen dil sayısı; 0: bu telefonda yok */
    val languages: Int
    /** 2 yüklü, 1 indirilebilir, 0 desteklenmiyor */
    suspend fun status(src: String, dst: String): Int
    suspend fun translate(lines: List<String>, src: String, dst: String): List<String>
    /** Dil paketini kullanıcıya sorarak indirir; olmazsa istisna atar */
    suspend fun install(src: String, dst: String)
}

/** Uygulamanın çalıştığı cihazdan istedikleri; testlerde sahtesi verilir. */
interface Host {
    val deviceName: String
    val systemLanguage: String        // "zh-Hant-TW"
    val offline: OfflineTranslator
    fun localIp(): String
    fun asset(path: String): String?  // uygulamayla gelen dosya
    fun loadConfig(): String?
    fun saveConfig(json: String)
    fun compareNames(a: String, b: String, lang: String): Int
    fun decode(jpeg: ByteArray): Picture?
    /** Satır satır yazılar. script: auto | japanese | chinese | korean */
    fun recognize(picture: Picture, script: String): List<TextBox>
    /** Yönlendirme izlenmez: anahtar başka adrese taşınmasın. Zaman aşımında TimeoutException değil, IOException atar. */
    suspend fun http(method: String, url: String, headers: Map<String, String>, body: ByteArray?, timeoutMs: Int): HttpReply
    fun openUrl(url: String)
}

lateinit var host: Host

private val started = TimeSource.Monotonic.markNow()

internal fun elapsedMs(): Long = started.elapsedNow().inWholeMilliseconds + 1
internal fun epochSec(): Long = Clock.System.now().epochSeconds

internal fun urlEncode(text: String): String = buildString {
    for (b in text.encodeToByteArray()) {
        val c = b.toInt() and 0xFF
        if (c < 128 && (c.toChar().isLetterOrDigit() || c.toChar() in "-._~")) append(c.toChar())
        else append('%').append("0123456789ABCDEF"[c shr 4]).append("0123456789ABCDEF"[c and 15])
    }
}
