package com.sertay.translatenxbridge

import org.json.JSONObject

/**
 * Overlay ayarlarının köprüdeki kopyası (PC köprüsündeki switch_settings.py ile aynı kurallar).
 *
 * Overlay birkaç saniyede bir POST /settings ile güncel ayarlarını bildirir; burada yapılan değişiklikler aynı isteğin
 * yanıtıyla gider ve overlay onaylayınca (ack) kuyruktan düşer. Switch kapalıyken yapılan değişiklik saklanır.
 *
 * API anahtarları ayrı yürür: overlay yalnızca kayıtlı olup olmadıklarını bildirir. Yeni anahtar, overlay'deki API Anahtarları
 * ekranı açıkken ve oradaki kod buraya doğru yazılınca gönderilir; gidene dek yalnızca bellekte durur.
 */
data class SwitchSettings(
    val state: Map<String, String> = emptyMap(),
    val pending: Map<String, Pair<String, Long>> = emptyMap(),  // anahtar -> (değer, sıra)
    val lastSyncMs: Long = 0L,
    val keys: SwitchKeys = SwitchKeys()
) {
    val known: Boolean get() = state.isNotEmpty()

    fun value(key: String): String = pending[key]?.first ?: state[key].orEmpty()

    /** Son işaretten ne kadar sonra Switch kopmuş sayılır: ayar eşitleyen overlay 2,5 sn'de bir seslenir, eskiler yalnızca çeviride. */
    val lostAfterMs: Long get() = if (lastSyncMs > 0L) 15_000L else 120_000L

    fun isOnline(nowMs: Long): Boolean = lastSyncMs > 0L && nowMs - lastSyncMs < ONLINE_MS

    fun change(key: String, value: String, nowSec: Long): SwitchSettings {
        if (!valid(key, value)) return this
        var seq = pending.values.maxOfOrNull { it.second } ?: 0L
        val next = pending.toMutableMap()
        fun put(k: String, v: String) {
            seq = maxOf(seq + 1, nowSec)
            next[k] = v to seq
        }
        put(key, value)
        // Kutu rengi yalnızca bu stilde görünür (overlay de böyle yapar)
        if (key == "overlay_box_color") put("overlay_style", "classic")
        return copy(pending = next)
    }

    /** Overlay'in isteğini işler; istek bozuksa null. */
    fun exchange(body: String, nowMs: Long): Pair<SwitchSettings, String>? {
        val msg = runCatching { JSONObject(body) }.getOrNull() ?: return null
        val got = msg.optJSONObject("settings") ?: return null
        val ack = (msg.opt("ack") as? Number)?.toLong() ?: return null
        val merged = state.toMutableMap()
        for (k in got.keys()) {
            val v = got.opt(k)
            if (v is String && valid(k, v)) merged[k] = v
        }
        val left = pending.filterValues { it.second > ack }
        val reply = JSONObject()
            .put("ok", true)
            .put("seq", left.values.maxOfOrNull { it.second } ?: 0L)
            .put("set", JSONObject(left.mapValues { it.value.first }))
        return SwitchSettings(merged, left, nowMs, keys.exchange(msg, reply)) to reply.toString()
    }

    fun sendKeys(code: String, values: Map<String, String>, nowMs: Long, nowSec: Long): SwitchSettings =
        copy(keys = keys.send(code, values, isOnline(nowMs), nowSec))

    fun toJson(): String = JSONObject()
        .put("state", JSONObject(state))
        .put("pending", JSONObject(pending.mapValues { JSONObject().put("v", it.value.first).put("s", it.value.second) }))
        .toString()

    companion object {
        const val MAX_BODY = 16 * 1024
        private const val ONLINE_MS = 9000L

        private val HOTKEYS = linkedMapOf(
            "l3_r3" to "L3+R3", "l_r_y" to "L+R+Y", "zl_zr_y" to "ZL+ZR+Y", "l_r_minus" to "L+R+[-]", "zl_dup" to "",
            "l_r" to "L+R", "l_zr" to "L+ZR", "zl_zr" to "ZL+ZR"
        )
        private val ALLOWED: Map<String, List<String>> = mapOf(
            "translate_mode" to listOf("fullscreen", "region", "classic"),
            "quick_hotkey" to HOTKEYS.keys.toList(),
            "overlay_style" to listOf("cinema", "classic"),
            "overlay_opacity" to listOf("50", "70", "85", "100"),
            "overlay_box_color" to listOf("black", "navy", "slate", "purple", "green", "white"),
            "overlay_text_color" to listOf("auto", "white", "yellow", "cyan", "green", "black"),
            "overlay_font_scale" to listOf("auto", "small", "medium", "large"),
            "overlay_box_pad" to listOf("compact", "normal", "large"),
            "overlay_dual" to listOf("off", "on"),
            "bridge_instant_sub" to listOf("off", "on"),
            "trans_cache" to listOf("on", "off"),
            "ocr_api" to listOf("vision", "ocrspace"),
            "translate_api" to listOf("mymemory", "deepl", "googlecloud")
        )
        private val LANG_CODE = Regex("[a-z]{2,3}")
        private val CUSTOM_HOTKEY = Regex("custom:[A-Za-z0-9_+\\-]{1,48}")

        fun valid(key: String, value: String): Boolean = when {
            key == "ui_lang" -> I18n.isSupported(value)
            key == "dst_lang" -> LANG_CODE.matches(value)
            key == "overlay_opacity" -> value.length <= 3 && (value.toIntOrNull() ?: 0) in 20..100
            key == "quick_hotkey" && CUSTOM_HOTKEY.matches(value) -> true
            else -> ALLOWED[key]?.contains(value) == true
        }

        fun fromJson(raw: String?): SwitchSettings = runCatching {
            val o = JSONObject(raw.orEmpty())
            val st = o.optJSONObject("state") ?: JSONObject()
            val pe = o.optJSONObject("pending") ?: JSONObject()
            SwitchSettings(
                st.keys().asSequence().associateWith { st.getString(it) }.filter { valid(it.key, it.value) },
                pe.keys().asSequence().associateWith { k -> pe.getJSONObject(k).let { it.getString("v") to it.getLong("s") } }
                    .filter { valid(it.key, it.value.first) }
            )
        }.getOrDefault(SwitchSettings())

        /** Ayar sayfasının bölümleri: başlık -> (anahtar, ad) */
        fun groups(): List<Pair<String, List<Pair<String, String>>>> = listOf(
            T("Translation") to listOf(
                "dst_lang" to T("Target Language"), "translate_mode" to T("Screen Area"), "quick_hotkey" to T("Hotkey"),
                "bridge_instant_sub" to T("Subtitle Speed"), "trans_cache" to T("Translation Cache")
            ),
            T("Appearance") to listOf(
                "overlay_style" to T("Box Style"), "overlay_box_color" to T("Box Color"), "overlay_text_color" to T("Text Color"),
                "overlay_opacity" to T("Opacity"), "overlay_font_scale" to T("Font Size"), "overlay_box_pad" to T("Box Size"),
                "overlay_dual" to T("Original Text"),
                "ui_lang" to T("UI Language")
            ),
            T("Cloud API") to listOf("ocr_api" to T("OCR API"), "translate_api" to T("Translate API"))
        )

        /** Seçenekler: (değer, ad). Şu anki değer listede yoksa (özel kısayol, ara saydamlık) eklenir. */
        fun options(key: String, current: String): List<Pair<String, String>> = when (key) {
            "dst_lang" -> I18n.targetLanguages()
            "ui_lang" -> I18n.LANGUAGES
            else -> {
                val vals = ALLOWED.getValue(key)
                (if (current.isEmpty() || current in vals) vals else listOf(current) + vals).map { it to label(key, it) }
            }
        }

        private fun label(key: String, v: String): String = when (key) {
            "overlay_opacity" -> "$v%"
            "quick_hotkey" ->
                if (v.startsWith("custom:")) "${T("Custom")}: ${v.removePrefix("custom:").uppercase()}"
                else HOTKEYS[v]?.ifEmpty { "ZL+${T("Up")}" } ?: v
            "bridge_instant_sub" -> if (v == "on") T("Instant") else T("Wait & Translate")
            "trans_cache", "overlay_dual" -> if (v == "on") T("On") else T("Off")
            else -> when (v) {
                "fullscreen" -> T("Full Screen")
                "region" -> T("Selected Area")
                "classic" -> if (key == "translate_mode") T("Classic List") else T("Custom Color")
                "auto" -> T("Auto")
                "cinema" -> T("Cinema")
                "black" -> T("Black")
                "navy" -> T("Dark Navy")
                "slate" -> T("Dark Gray")
                "purple" -> T("Dark Purple")
                "green" -> if (key == "overlay_box_color") T("Dark Green") else T("Green")
                "white" -> T("White")
                "yellow" -> T("Yellow")
                "cyan" -> T("Blue")
                "small" -> T("Small")
                "medium" -> T("Medium")
                "large" -> T("Large")
                "compact" -> T("Compact")
                "normal" -> T("Normal")
                "vision" -> "Google Vision"
                "ocrspace" -> "OCR.space"
                "mymemory" -> "MyMemory"
                "deepl" -> "DeepL"
                "googlecloud" -> "Google Cloud"
                else -> v
            }
        }
    }
}

/** Switch'in köprüsüz kullandığı API anahtarları. Yazdırılırsa anahtar görünmesin diye toString boş bırakıldı. */
data class SwitchKeys(
    val has: Map<String, Boolean> = emptyMap(),       // Switch'te kayıtlı anahtarlar
    private val code: String = "",                    // Switch ekranındaki kod; ekran kapalıyken boş
    private val waiting: Map<String, String> = emptyMap(), // Switch'in alması beklenenler ("" = sil)
    private val seq: Long = 0L,
    val note: Note = Note.NONE,
    val saves: Int = 0
) {
    enum class Note { NONE, SENDING, SAVED, WRONG, CLOSED, INVALID }

    override fun toString() = "SwitchKeys($note)"

    fun send(typed: String, values: Map<String, String>, online: Boolean, nowSec: Long): SwitchKeys {
        val clean = NAMES.map { (k, _) -> k to values[k].orEmpty().trim() }.filter { it.second.isNotEmpty() }
            .associate { (k, v) -> k to if (v == "-") "" else v }
        val idle = copy(waiting = emptyMap())
        return when {
            clean.values.any { !KEY.matches(it) } -> idle.copy(note = Note.INVALID)
            !online || code.isEmpty() -> idle.copy(note = Note.CLOSED)
            typed.trim() != code -> idle.copy(note = Note.WRONG)
            clean.isEmpty() -> idle.copy(note = Note.NONE)
            else -> copy(waiting = clean, seq = maxOf(seq + 1, nowSec), note = Note.SENDING)
        }
    }

    fun exchange(msg: JSONObject, reply: JSONObject): SwitchKeys {
        val saved = msg.optJSONObject("keys")
        val shown = (msg.opt("code") as? String)?.takeIf { CODE.matches(it) }.orEmpty()
        val next = copy(has = if (saved == null) emptyMap() else NAMES.associate { (k, _) -> k to (saved.opt(k) == true) }, code = shown)
        return when {
            waiting.isEmpty() -> next
            (msg.opt("key_ack") as? Number)?.toLong() == seq -> next.copy(waiting = emptyMap(), note = Note.SAVED, saves = saves + 1)
            // ekran kapandı ya da istek başka bir cihazdan
            shown != code -> next.copy(waiting = emptyMap(), note = Note.CLOSED)
            else -> {
                reply.put("key_seq", seq).put("keys", JSONObject(waiting))
                next
            }
        }
    }

    companion object {
        val NAMES = listOf(
            "vision_api_key" to "Google Vision", "ocr_api_key" to "OCR.space", "deepl_api_key" to "DeepL",
            "google_trans_api_key" to "Google Cloud Translate"
        )
        private val KEY = Regex("[!-~]{0,256}")
        private val CODE = Regex("[0-9]{6}")
    }
}
