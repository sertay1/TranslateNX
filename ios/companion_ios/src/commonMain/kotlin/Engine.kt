package com.sertay.translatenxbridge

import kotlinx.atomicfu.locks.SynchronizedObject
import kotlinx.atomicfu.locks.synchronized
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.async
import kotlinx.coroutines.awaitAll
import kotlinx.coroutines.coroutineScope
import kotlinx.io.IOException
import kotlin.concurrent.Volatile
import kotlin.io.encoding.Base64

/** Yazıyı okur ve çevirir: cihazdaki motorlar, ücretsiz Google ve API'ler */
internal class Engine(private val problem: (title: String, detail: String) -> Unit) {
    private val cloud = CloudEngines()
    private val lock = SynchronizedObject()
    private val cache = LinkedHashMap<String, String>()

    // "auto" cihazın kendi yazı algılamasıdır; hiçbir şey okunamazsa diller sırayla denenir ve bulunan hatırlanır
    @Volatile
    private var script = "auto"
    @Volatile
    private var readOnce = false
    @Volatile
    private var lastProbeMs = 0L

    /** Kullanıcının çevrimdışı istediği ama telefonda bulunmayan son dil çifti */
    @Volatile
    var missingPair: Pair<String, String>? = null

    // ─── Yazı okuma ───

    private fun onDevice(p: Picture): List<TextBox> {
        fun read(s: String) = BridgeTextLogic.mergeDialogueLines(host.recognize(p, s))
        val active = script
        val first = read(active)
        if (!BridgeTextLogic.needsScriptFallback(first)) {
            readOnce = true
            return first
        }
        if (first.isEmpty() && readOnce) return first  // ekranda yazı yok
        val now = elapsedMs()
        if (now - lastProbeMs < PROBE_EVERY_MS) return first
        lastProbeMs = now
        for (s in SCRIPTS) {
            if (s == active) continue
            val boxes = read(s)
            val n = BridgeTextLogic.countScriptChars(boxes)
            val found = when (s) {
                "auto" -> !BridgeTextLogic.needsScriptFallback(boxes)
                "japanese" -> n.kana > 0
                "chinese" -> n.cjk >= 2
                else -> n.hangul > 0
            }
            if (found) {
                script = s
                readOnce = true
                return boxes
            }
        }
        return first
    }

    suspend fun recognize(p: Picture, cfg: Settings): List<TextBox> {
        val key = cfg.ocrKeys[cfg.ocrEngine].orEmpty()
        if (key.isBlank()) return onDevice(p)
        val name = CloudEngines.OCR_CHOICES.firstOrNull { it.first == cfg.ocrEngine }?.second ?: return onDevice(p)
        return try {
            when (cfg.ocrEngine) {
                "google_vision" -> googleVision(p, key)
                "ocrspace" -> ocrSpace(p, key)
                else -> BridgeTextLogic.mergeDialogueLines(CloudEngines.azureRead(p.jpeg(), key, cfg.azureVisionEndpoint))
            }
        } catch (e: CancellationException) {
            throw e
        } catch (e: Exception) {
            problem(name, "${e.message ?: T("Could not connect")} — ${T("using offline OCR")}")
            onDevice(p)
        }
    }

    private suspend fun googleVision(p: Picture, key: String): List<TextBox> {
        val request = JSONObject().put("image", JSONObject().put("content", Base64.encode(p.jpeg())))
            .put("features", JSONArray().put(JSONObject().put("type", "TEXT_DETECTION")))
        val body = JSONObject().put("requests", JSONArray().put(request)).toString().encodeToByteArray()
        // Anahtar adreste değil başlıkta gider
        val json = CloudEngines.http("POST", "https://vision.googleapis.com/v1/images:annotate", mapOf("X-Goog-Api-Key" to key.trim()), body, 5000)
        return BridgeTextLogic.parseGoogleVisionResponse(json, p.width.toDouble(), p.height.toDouble())
    }

    private suspend fun ocrSpace(p: Picture, key: String): List<TextBox> {
        val lang = when (script) { "japanese" -> "jpn"; "chinese" -> "chs"; "korean" -> "kor"; else -> "auto" }
        val form = "base64Image=${urlEncode("data:image/jpeg;base64," + Base64.encode(p.jpeg()))}&OCREngine=2&isOverlayRequired=true&scale=true&language=$lang"
        val json = CloudEngines.http(
            "POST", "https://api.ocr.space/parse/image", mapOf("apikey" to key.trim()), form.encodeToByteArray(), 7000,
            "application/x-www-form-urlencoded; charset=UTF-8"
        )
        if (JSONObject(json).optBoolean("IsErroredOnProcessing")) throw IOException(T("Unexpected response"))
        return BridgeTextLogic.parseOcrSpaceResponse(json, p.width.toDouble(), p.height.toDouble())
    }

    // ─── Çeviri ───

    /** Çeviri yapılamazsa istisna atar: özgün metni "çeviri" diye döndürmek önbelleğe ve ekrana takılıp kalırdı. */
    suspend fun translateLines(lines: List<String>, dstLang: String, cfg: Settings, nounGuard: ProperNounGuard): List<String> {
        if (lines.isEmpty()) return emptyList()
        val dst = dstLang.lowercase().ifBlank { "tr" }
        val gDst = BridgeTextLogic.normalizeGoogleLang(dst)
        val ai = CloudEngines.PROVIDERS[cfg.trEngine]
        val opts = cfg.trOpts[cfg.trEngine].orEmpty()
        val key = cfg.trKeys[cfg.trEngine].orEmpty()
        val prefix = "${cfg.trEngine}|$opts|${cfg.keepProperNouns}|${cfg.customNames}|$dst|"
        nounGuard.setUserNames(cfg.customNames)

        val clean = lines.map { it.replace(SPACES, " ").trim() }
        val result = synchronized(lock) {
            clean.mapTo(ArrayList<String?>()) { t -> if (t.isEmpty()) "" else cache.remove(prefix + t)?.also { cache[prefix + t] = it } }
        }
        val send = ArrayList<String>()
        val sendIdx = ArrayList<Int>()
        val names = ArrayList<List<Pair<String, String>>>()
        for (i in clean.indices) {
            if (result[i] != null) continue
            // Yapay zekâ isimleri yönergeyle korur; maskeleme cümleyi bozar
            val (masked, repl) = if (ai == null) nounGuard.maskText(clean[i], auto = cfg.keepProperNouns) else clean[i] to emptyList()
            if (repl.isNotEmpty() && masked.replace(MASK_TOKEN, "").none { it.isLetter() }) {
                result[i] = clean[i]  // kutu yalnızca korunan isimden oluşuyor
                continue
            }
            send.add(masked)
            sendIdx.add(i)
            names.add(repl)
        }
        if (send.isEmpty()) return result.map { it.orEmpty() }

        var cacheable = true
        suspend fun apiOrFree(name: String, call: suspend () -> List<String>): List<String> = try {
            call()
        } catch (e: CancellationException) {
            throw e
        } catch (e: Exception) {
            problem(name, "${e.message ?: T("Could not connect")} — ${T("using free translation")}")
            cacheable = false  // servis düzelince asıl motorun çevirisi gelsin
            googleFree(send, gDst)
        }
        val out = when {
            cfg.trEngine == "offline" -> offline(send, dst) ?: run {
                cacheable = false
                googleFree(send, gDst)
            }
            cfg.trEngine == "mymemory" -> apiOrFree("MyMemory") { CloudEngines.myMemory(send, gDst) }
            cfg.trEngine == "deepl" && key.isNotBlank() -> apiOrFree("DeepL") { deepL(send, dst, key) }
            cfg.trEngine == "google_cloud" && key.isNotBlank() -> apiOrFree("Google Cloud") { googleCloud(send, gDst, key) }
            cfg.trEngine == "azure" && key.isNotBlank() ->
                apiOrFree("Azure Translator") { CloudEngines.azureTranslate(send, dst, key, opts["region"].orEmpty()) }
            ai != null && (key.isNotBlank() || cfg.trEngine == "custom_ai") -> apiOrFree(ai.label) {
                val keep = cfg.customNames.split(',').map { it.trim() }.filter { it.isNotEmpty() }
                cloud.translate(cfg.trEngine, send, dst, key, opts["model"].orEmpty(), opts["url"].orEmpty(), keep)
            }
            else -> googleFree(send, gDst)
        }
        if (out.size != send.size) throw IOException("${T("Unexpected response")} (${out.size}/${send.size})")

        synchronized(lock) {
            for (k in send.indices) {
                val src = clean[sendIdx[k]]
                val raw = out[k].ifBlank { src }
                val tr = if (names[k].isNotEmpty()) ProperNounGuard.unmaskText(raw, names[k], dst) else raw
                result[sendIdx[k]] = tr
                if (cacheable) cache[prefix + src] = tr
            }
            while (cache.size > CACHE_SIZE) cache.remove(cache.keys.first())
        }
        return result.map { it.orEmpty() }
    }

    /** null: bu dil çifti telefonda yok (ücretsiz Google kullanılır) */
    private suspend fun offline(lines: List<String>, dst: String): List<String>? {
        if (host.offline.languages == 0) return null
        val src = BridgeTextLogic.detectSourceLang(lines.joinToString(" "), script)
        if (src == dst.substringBefore('-')) return lines
        when (host.offline.status(src, dst)) {
            2 -> {
                if (missingPair == src to dst) missingPair = null
                return try {
                    host.offline.translate(lines, src, dst)
                } catch (e: CancellationException) {
                    throw e
                } catch (e: Exception) {
                    problem(T("Offline"), "${e.message ?: T("Unknown error")} — ${T("using free translation")}")
                    null
                }
            }
            1 -> missingPair = src to dst
        }
        return null
    }

    private suspend fun googleFree(lines: List<String>, dst: String): List<String> {
        if (lines.size == 1) return listOf(gtx(lines[0], dst).first)
        val joined = lines.joinToString("\n")
        if (joined.length <= 3500) {
            val (all, detected) = gtx(joined, dst)
            val split = all.split('\n').map { it.trim() }
            if (split.size == lines.size && split.none { it.isEmpty() } && !detected.equals(dst, ignoreCase = true)) return split
        }
        // Karışık dil veya satır kaymasında satır satır
        return coroutineScope { lines.map { async { gtx(it, dst).first } }.awaitAll() }
    }

    private suspend fun gtx(text: String, dst: String): Pair<String, String> {
        val url = "https://translate.googleapis.com/translate_a/single?client=gtx&sl=auto&tl=${urlEncode(dst)}&dt=t&q=${urlEncode(text)}"
        val r = host.http("GET", url, mapOf("User-Agent" to "Mozilla/5.0"), null, 4000)
        if (r.status !in 200..299) throw IOException("Google Translate: HTTP ${r.status}")
        val root = JSONArray(r.text)
        val parts = root.optJSONArray(0) ?: throw IOException("Google Translate: ${T("Empty response")}")
        val out = (0 until parts.length()).joinToString("") { parts.optJSONArray(it)?.optString(0).orEmpty() }
        return out.trim().ifEmpty { text } to root.optString(2)
    }

    private suspend fun deepL(lines: List<String>, dst: String, key: String): List<String> {
        val server = if (key.trim().endsWith(":fx")) "api-free.deepl.com" else "api.deepl.com"
        val target = when (dst) {
            "en" -> "EN-US"
            "pt" -> "PT-BR"
            "zh", "zh-cn" -> "ZH-HANS"
            "zh-tw" -> "ZH-HANT"
            "no" -> "NB"
            else -> dst.uppercase()
        }
        val body = JSONObject().put("text", JSONArray(lines)).put("target_lang", target).toString().encodeToByteArray()
        val json = CloudEngines.http("POST", "https://$server/v2/translate", mapOf("Authorization" to "DeepL-Auth-Key ${key.trim()}"), body, 5000)
        val rows = JSONObject(json).optJSONArray("translations") ?: throw IOException(T("Empty response"))
        return List(rows.length()) { rows.getJSONObject(it).getString("text") }
    }

    private suspend fun googleCloud(lines: List<String>, dst: String, key: String): List<String> {
        val body = JSONObject().put("q", JSONArray(lines)).put("target", dst).put("format", "text").toString().encodeToByteArray()
        val json = CloudEngines.http(
            "POST", "https://translation.googleapis.com/language/translate/v2", mapOf("X-Goog-Api-Key" to key.trim()), body, 5000)
        val rows = JSONObject(json).optJSONObject("data")?.optJSONArray("translations") ?: throw IOException(T("Empty response"))
        return List(rows.length()) { rows.getJSONObject(it).getString("translatedText") }
    }

    private companion object {
        val SPACES = Regex("\\s+")
        val SCRIPTS = listOf("auto", "japanese", "chinese", "korean")
        const val PROBE_EVERY_MS = 1500L
        const val CACHE_SIZE = 3000
    }
}
