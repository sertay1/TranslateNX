package com.sertay.translatenxbridge

import kotlin.concurrent.Volatile

/** Arayüz metni. Anahtar İngilizce metnin kendisidir; çeviriler i18n/<kod>.json (tools/build_i18n.py üretir). */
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

    @Volatile
    var table: Map<String, String> = emptyMap()
        private set
    @Volatile
    private var names: Map<String, String> = emptyMap()
    @Volatile
    var code: String = "en"
        private set
    @Volatile
    private var targets: List<Pair<String, String>> = emptyList()

    fun isSupported(c: String): Boolean = LANGUAGES.any { it.first == c }

    /** "zh-Hant-TW" gibi sistem dilinin arayüzdeki karşılığı */
    fun fromTag(tag: String): String {
        val parts = tag.replace('_', '-').split('-')
        val lang = when (val l = parts[0].lowercase()) { "in" -> "id"; "nb", "nn" -> "no"; "fil" -> "tl"; else -> l }
        if (lang == "zh" && parts.drop(1).any { it.lowercase() in setOf("hant", "tw", "hk", "mo") }) return "zh-tw"
        return if (isSupported(lang)) lang else "en"
    }

    private fun read(c: String): JSONObject =
        runCatching { JSONObject(host.asset("i18n/$c.json")!!) }.getOrDefault(JSONObject())

    /** Boş veya bilinmeyen kod: telefonun dili */
    fun load(saved: String) {
        val c = if (isSupported(saved)) saved else fromTag(host.systemLanguage)
        val data = read(c)
        val own = data.optJSONObject("@names") ?: read("en").optJSONObject("@names") ?: JSONObject()
        names = own.keys().asSequence().associateWith { own.optString(it) }
        table = data.keys().asSequence().filter { it != "@names" }.associateWith { data.optString(it) }
        targets = names.toList().sortedWith { a, b -> host.compareNames(a.second, b.second, c) }
        code = c
    }

    /** Çeviri hedefleri: (kod, seçili arayüz dilindeki ad), ada göre sıralı */
    fun targetLanguages(): List<Pair<String, String>> = targets
}
