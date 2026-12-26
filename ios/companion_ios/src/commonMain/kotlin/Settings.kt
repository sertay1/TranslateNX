package com.sertay.translatenxbridge

/** Kaydedilen ayarlar (PC köprüsündeki BridgeConfig'in karşılığı) */
data class Settings(
    val trEngine: String = "google",                                 // google | offline | CloudEngines.TRANSLATE_CHOICES
    val trKeys: Map<String, String> = emptyMap(),                    // sağlayıcı -> anahtar
    val trOpts: Map<String, Map<String, String>> = emptyMap(),       // sağlayıcı -> region | url | model
    val ocrEngine: String = "auto",                                  // auto | CloudEngines.OCR_CHOICES
    val ocrKeys: Map<String, String> = emptyMap(),
    val azureVisionEndpoint: String = "",
    val keepProperNouns: Boolean = false,                            // isimleri tahmin ederek koruma: yanlış bulduğu için kapalı
    val customNames: String = "",
    val checkUpdates: Boolean = true,
    val uiLang: String = "en"                                        // boş: telefonun dili
) {
    // Yazdırılırsa anahtarlar görünmesin
    override fun toString() = "Settings($trEngine, $ocrEngine)"

    fun toJson(): JSONObject = JSONObject()
        .put("tr_engine", trEngine).put("tr_keys", JSONObject(trKeys)).put("tr_opts", JSONObject(trOpts))
        .put("ocr_engine", ocrEngine).put("ocr_keys", JSONObject(ocrKeys)).put("azure_vision_endpoint", azureVisionEndpoint)
        .put("custom_names", customNames).put("check_updates", checkUpdates).put("ui_lang", uiLang)

    companion object {
        private fun strings(o: JSONObject?): Map<String, String> =
            o?.keys()?.asSequence()?.associateWith { o.optString(it) }.orEmpty()

        fun fromJson(o: JSONObject): Settings {
            val opts = o.optJSONObject("tr_opts")
            return Settings(
                trEngine = o.optString("tr_engine", "google").takeIf { it == "offline" || CloudEngines.isApiTranslator(it) } ?: "google",
                trKeys = strings(o.optJSONObject("tr_keys")),
                trOpts = opts?.keys()?.asSequence()?.associateWith { strings(opts.optJSONObject(it)) }.orEmpty(),
                ocrEngine = o.optString("ocr_engine", "auto").takeIf { CloudEngines.isApiOcr(it) } ?: "auto",
                ocrKeys = strings(o.optJSONObject("ocr_keys")),
                azureVisionEndpoint = o.optString("azure_vision_endpoint"),
                customNames = o.optString("custom_names"),
                checkUpdates = o.optBoolean("check_updates", true),
                uiLang = o.optString("ui_lang", "en")
            )
        }
    }
}
