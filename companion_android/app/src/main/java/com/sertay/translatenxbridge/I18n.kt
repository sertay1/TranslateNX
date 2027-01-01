package com.sertay.translatenxbridge

import android.content.Context
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import org.json.JSONObject
import java.util.Locale

/** Arayüz metni. Anahtar İngilizce metnin kendisidir; çeviriler assets/i18n (tools/build_i18n.py üretir). */
fun T(text: String, vararg args: Any): String {
    val out = I18n.table[text] ?: text
    return if (args.isEmpty()) out else out.replace("{0}", args[0].toString())
}

object I18n {
    val LANGUAGES: List<Pair<String, String>> = listOf(
        "tr" to "Türkçe", "en" to "English", "az" to "Azərbaycanca", "id" to "Bahasa Indonesia", "ms" to "Bahasa Melayu",
        "ca" to "Català", "cs" to "Čeština", "da" to "Dansk", "de" to "Deutsch", "et" to "Eesti",
        "es" to "Español", "tl" to "Filipino", "fr" to "Français", "hr" to "Hrvatski", "it" to "Italiano",
        "lv" to "Latviešu", "lt" to "Lietuvių", "hu" to "Magyar", "nl" to "Nederlands", "no" to "Norsk",
        "pl" to "Polski", "pt" to "Português", "ro" to "Română", "sk" to "Slovenčina", "sl" to "Slovenščina",
        "fi" to "Suomi", "sv" to "Svenska", "vi" to "Tiếng Việt", "el" to "Ελληνικά", "bg" to "Български",
        "ru" to "Русский", "sr" to "Српски", "uk" to "Українська", "ar" to "العربية",
        "fa" to "فارسی", "hi" to "हिन्दी", "th" to "ไทย", "ja" to "日本語", "ko" to "한국어",
        "zh" to "简体中文", "zh-tw" to "繁體中文"
    )

    /** Overlay'in çeviri hedefleri */
    private val TARGETS = ("af sq am ar hy az eu be bn bs bg ca ceb ny zh co hr cs da nl en eo et tl fi fr fy gl ka de el gu ht ha haw iw hi hmn hu is ig id ga it ja jw kn kk km ko ky lo la lv lt lb mk mg ms ml mt mi mr mn my ne no ps fa pl pt pa ro ru sm gd sr st sn sd si sk sl so es su sw sv tg ta te th tr uk ur uz vi cy xh yi yo zu ").trim().split(' ')

    // Compose okuduğu için dil değişince ekran kendiliğinden yeniden çizilir
    internal var table: Map<String, String> by mutableStateOf(emptyMap())
        private set
    var code: String by mutableStateOf("en")
        private set

    val isRtl: Boolean get() = code == "ar" || code == "fa"

    fun isSupported(c: String): Boolean = LANGUAGES.any { it.first == c }

    fun fromLocale(loc: Locale): String {
        val lang = when (loc.language) { "in" -> "id"; "nb", "nn" -> "no"; "fil" -> "tl"; else -> loc.language }
        if (lang == "zh" && (loc.script == "Hant" || loc.country in setOf("TW", "HK", "MO"))) return "zh-tw"
        return if (isSupported(lang)) lang else "en"
    }

    /** Boş veya bilinmeyen kod: telefonun dili */
    fun load(context: Context, saved: String) {
        val c = if (isSupported(saved)) saved else fromLocale(Locale.getDefault())
        if (c == code && (c == "en" || table.isNotEmpty())) return
        table = if (c == "en") emptyMap() else runCatching {
            val o = JSONObject(context.assets.open("i18n/$c.json").bufferedReader(Charsets.UTF_8).use { it.readText() })
            o.keys().asSequence().associateWith { o.getString(it) }
        }.getOrDefault(emptyMap())
        code = c
    }

    /** Çeviri hedefleri: (kod, seçili arayüz dilindeki ad), ada göre sıralı */
    fun targetLanguages(): List<Pair<String, String>> {
        val ui = Locale.forLanguageTag(when (code) { "zh-tw" -> "zh-Hant-TW"; "no" -> "nb"; "tl" -> "fil"; else -> code })
        val collator = java.text.Collator.getInstance(ui)
        return TARGETS.map { t ->
            val tag = when (t) { "iw" -> "he"; "jw" -> "jv"; else -> t }
            t to Locale.forLanguageTag(tag).getDisplayLanguage(ui).ifBlank { t }.replaceFirstChar { it.titlecase(ui) }
        }.sortedWith { a, b -> collator.compare(a.second, b.second) }
    }
}
