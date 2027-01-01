package com.sertay.translatenxbridge

import android.content.Context
import android.content.SharedPreferences
import android.os.Build
import android.os.SystemClock
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.flow.updateAndGet
import org.json.JSONObject
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

data class BridgeSettings(
    val port: Int = 8765,
    val ocrEngine: String = "auto",          // auto | google_vision | ocrspace | azure_vision
    val ocrScript: String = "auto",          // auto | latin | japanese | chinese | korean
    val visionApiKey: String = "",
    val ocrSpaceApiKey: String = "",
    val trEngine: String = "google",         // google | mlkit | CloudEngines.TRANSLATE_CHOICES
    val deeplKey: String = "",
    val googleApiKey: String = "",
    val apiKeys: Map<String, String> = emptyMap(),    // sağlayıcı -> anahtar (azure ve yapay zekâ)
    val apiModels: Map<String, String> = emptyMap(),  // sağlayıcı -> kullanıcının yazdığı model
    val azureRegion: String = "",
    val customAiUrl: String = "",
    val azureVisionKey: String = "",
    val azureVisionEndpoint: String = "",
    val keepProperNouns: Boolean = false,    // isimleri tahmin ederek koru (yanlış pozitif üretir)
    val customNames: String = "",            // çevrilmeyecek isimler, virgülle
    val keepScreenOn: Boolean = false,
    val checkUpdates: Boolean = true,        // açılışta GitHub'daki yeni sürüme bak
    val uiLang: String = "en",                // uygulama dili (boş: telefonun dili)
    val deviceName: String = (Build.MODEL ?: "").ifBlank { "Android" }
)

data class LogItem(
    val time: String,
    val title: String,
    val detail: String,
    val isError: Boolean = false,
    val original: String = "",
    val translated: String = "",
    val totalMs: Long = 0L
)

data class BridgeUiState(
    val running: Boolean = false,
    val localIp: String = "127.0.0.1",
    val port: Int = 8765,
    val requestCount: Int = 0,
    val lastOcrMs: Long = 0,
    val lastTrMs: Long = 0,
    val lastSwitchIp: String = "",
    val switchConnected: Boolean = false,
    val streamActive: Boolean = false,
    val settings: BridgeSettings = BridgeSettings(),
    val logs: List<LogItem> = emptyList(),
    val modelDownloading: Boolean = false,
    val modelReady: Boolean = false,
    val detectedScriptLabel: String = "Auto",
    val switchSettings: SwitchSettings = SwitchSettings(),
    val downloadedLanguages: Set<String> = emptySet()
) {
    val bridgeUrl: String get() = "http://$localIp:$port"
    val displayAddress: String get() = "$localIp:$port"
    val lastTotalMs: Long get() = lastOcrMs + lastTrMs
}

internal object BridgeNotificationFormatter {
    fun formatTitle(requestCount: Int, totalMs: Long): String =
        if (requestCount > 0 && totalMs > 0L) {
            "TranslateNX · ${T("Connected")} · $totalMs ms"
        } else {
            "TranslateNX · ${T("Waiting for Switch")}"
        }
}

object BridgeStore {
    private const val PREFS = "translatenx_bridge_prefs"
    private val _state = MutableStateFlow(BridgeUiState())
    val state: StateFlow<BridgeUiState> = _state.asStateFlow()

    @Volatile
    var currentSettings: BridgeSettings = BridgeSettings()
        private set

    private val timeFmt = SimpleDateFormat("HH:mm:ss", Locale.US)

    fun scriptDisplayLabel(script: String, lockedScript: String? = null): String {
        val base = when (script) {
            "latin" -> "Latin"
            "japanese" -> "Japanese"
            "chinese" -> "Chinese"
            "korean" -> "Korean"
            else -> "Auto"
        }
        return if (script == "auto" && !lockedScript.isNullOrBlank()) {
            "Auto (${scriptDisplayLabel(lockedScript)})"
        } else {
            base
        }
    }

    private fun mapFromJson(raw: String?): Map<String, String> = runCatching {
        val o = JSONObject(raw.orEmpty())
        o.keys().asSequence().associateWith { o.optString(it) }
    }.getOrDefault(emptyMap())

    fun load(context: Context) {
        val sp = context.getSharedPreferences(PREFS, Context.MODE_PRIVATE)
        prefs = sp
        // İlk kurulum İngilizce başlar; bu ayarı hiç olmayan eski kurulum telefonun dilinde kalır
        if (sp.all.isEmpty()) sp.edit().putString("ui_lang", "en").apply()
        val uiLang = sp.getString("ui_lang", "") ?: ""
        val loaded = BridgeSettings(
            port = sp.getInt("port", 8765).coerceIn(1024, 65535),
            ocrEngine = sp.getString("ocr_engine", "auto") ?: "auto",
            ocrScript = "auto",
            visionApiKey = sp.getString("vision_api_key", "") ?: "",
            ocrSpaceApiKey = sp.getString("ocrspace_api_key", "") ?: "",
            trEngine = sp.getString("tr_engine", "google") ?: "google",
            deeplKey = sp.getString("deepl_key", "") ?: "",
            googleApiKey = sp.getString("google_api_key", "") ?: "",
            apiKeys = mapFromJson(sp.getString("api_keys", "")),
            apiModels = mapFromJson(sp.getString("api_models", "")),
            azureRegion = sp.getString("azure_region", "") ?: "",
            customAiUrl = sp.getString("custom_ai_url", "") ?: "",
            azureVisionKey = sp.getString("azure_vision_key", "") ?: "",
            azureVisionEndpoint = sp.getString("azure_vision_endpoint", "") ?: "",
            keepProperNouns = false,
            customNames = sp.getString("custom_names", "") ?: "",
            keepScreenOn = false,
            checkUpdates = sp.getBoolean("check_updates", true),
            uiLang = uiLang,
            deviceName = (Build.MODEL ?: "").ifBlank { "Android" }
        )
        currentSettings = loaded
        I18n.load(context, loaded.uiLang)
        val savedSwitch = SwitchSettings.fromJson(sp.getString("switch_settings", ""))
        val ip = NetworkUtils.getLocalIpv4Address()
        _state.update {
            it.copy(
                settings = loaded,
                port = loaded.port,
                localIp = ip,
                switchSettings = if (it.switchSettings.known) it.switchSettings else savedSwitch,
                detectedScriptLabel = scriptDisplayLabel(loaded.ocrScript)
            )
        }
    }

    fun updateSettings(context: Context, transform: (BridgeSettings) -> BridgeSettings) {
        val prev = currentSettings
        val next = transform(prev).copy(
            ocrScript = "auto",
            keepProperNouns = false,
            keepScreenOn = false
        )
        currentSettings = next
        context.getSharedPreferences(PREFS, Context.MODE_PRIVATE).edit()
            .putInt("port", next.port)
            .putString("ocr_engine", next.ocrEngine)
            .putString("ocr_script", next.ocrScript)
            .putString("vision_api_key", next.visionApiKey)
            .putString("ocrspace_api_key", next.ocrSpaceApiKey)
            .putString("tr_engine", next.trEngine)
            .putString("deepl_key", next.deeplKey)
            .putString("google_api_key", next.googleApiKey)
            .putString("api_keys", JSONObject(next.apiKeys).toString())
            .putString("api_models", JSONObject(next.apiModels).toString())
            .putString("azure_region", next.azureRegion)
            .putString("custom_ai_url", next.customAiUrl)
            .putString("azure_vision_key", next.azureVisionKey)
            .putString("azure_vision_endpoint", next.azureVisionEndpoint)
            .putString("custom_names", next.customNames)
            .putBoolean("keep_screen_on", next.keepScreenOn)
            .putBoolean("check_updates", next.checkUpdates)
            .putString("ui_lang", next.uiLang)
            .apply()
        if (next.uiLang != prev.uiLang) I18n.load(context, next.uiLang)
        _state.update { cur ->
            cur.copy(
                settings = next,
                port = next.port,
                detectedScriptLabel = if (next.ocrScript != prev.ocrScript) {
                    scriptDisplayLabel(next.ocrScript)
                } else {
                    cur.detectedScriptLabel
                }
            )
        }
    }

    // ─── Overlay ayarları ───
    private fun saveSwitch(sp: SharedPreferences?, s: SwitchSettings) {
        sp?.edit()?.putString("switch_settings", s.toJson())?.apply()
    }

    fun changeSwitchSetting(context: Context, key: String, value: String) {
        val next = _state.updateAndGet {
            it.copy(switchSettings = it.switchSettings.change(key, value, System.currentTimeMillis() / 1000))
        }
        saveSwitch(context.getSharedPreferences(PREFS, Context.MODE_PRIVATE), next.switchSettings)
    }

    fun sendSwitchKeys(code: String, values: Map<String, String>) = _state.update {
        it.copy(switchSettings = it.switchSettings.sendKeys(code, values, SystemClock.elapsedRealtime(), System.currentTimeMillis() / 1000))
    }

    @Volatile
    var prefs: SharedPreferences? = null  // köprü servisi açıkken eşitlenen ayarlar buraya yazılır

    /** Overlay'in POST /settings isteği. Bozuksa null. */
    fun exchangeSwitchSettings(body: String): String? {
        while (true) {
            val cur = _state.value
            val (next, reply) = cur.switchSettings.exchange(body, SystemClock.elapsedRealtime()) ?: return null
            if (!_state.compareAndSet(cur, cur.copy(switchSettings = next))) continue
            if (next.state != cur.switchSettings.state || next.pending != cur.switchSettings.pending) saveSwitch(prefs, next)
            return reply
        }
    }

    fun setRunning(running: Boolean) {
        val ip = NetworkUtils.getLocalIpv4Address()
        _state.update {
            it.copy(
                running = running,
                localIp = ip,
                lastSwitchIp = if (running) it.lastSwitchIp else "",
                switchConnected = false,
                streamActive = false
            )
        }
    }

    @Volatile
    private var lastSeenMs = 0L

    /** Servis düzenli çağırır: Switch bir süredir ses vermiyorsa yeniden beklemeye geçer. */
    fun expireSwitch(nowMs: Long = SystemClock.elapsedRealtime()) {
        _state.update { cur ->
            if (cur.switchConnected && nowMs - lastSeenMs > cur.switchSettings.lostAfterMs) cur.copy(switchConnected = false, streamActive = false)
            else cur
        }
    }

    fun recordSwitchSeen(ip: String) {
        lastSeenMs = SystemClock.elapsedRealtime()
        val cleanIp = ip.trim()
        _state.update { cur ->
            if (!cur.running) cur
            else cur.copy(
                lastSwitchIp = cleanIp.ifEmpty { cur.lastSwitchIp },
                switchConnected = true
            )
        }
    }

    fun setModelDownloading(downloading: Boolean) {
        _state.update { it.copy(modelDownloading = downloading) }
    }

    fun setModelReady(ready: Boolean) {
        _state.update { it.copy(modelReady = ready) }
    }

    fun setDetectedScriptLabel(label: String) {
        _state.update { if (it.detectedScriptLabel == label) it else it.copy(detectedScriptLabel = label) }
    }

    fun setDownloadedLanguages(langs: Set<String>) {
        val normalized = langs.map { it.lowercase() }.toSet()
        _state.update {
            it.copy(
                downloadedLanguages = normalized,
                modelReady = normalized.size >= 2
            )
        }
    }

    fun recordTranslation(
        ocrMs: Long,
        trMs: Long,
        preview: String,
        modeTag: String,
        original: String = ""
    ) {
        lastSeenMs = SystemClock.elapsedRealtime()
        val totalMs = (ocrMs + trMs).coerceAtLeast(1L)
        _state.update { cur ->
            val item = LogItem(
                time = timeFmt.format(Date()),
                title = "$modeTag • OCR ${ocrMs}ms + ${trMs}ms",
                detail = preview.take(140),
                original = original.take(160),
                translated = preview.take(160),
                totalMs = totalMs
            )
            cur.copy(
                requestCount = cur.requestCount + 1,
                lastOcrMs = ocrMs,
                lastTrMs = trMs,
                switchConnected = true,
                streamActive = true,
                logs = (listOf(item) + cur.logs).take(50)
            )
        }
    }

    private var lastErrorKey = ""
    private var lastErrorAt = 0L

    fun logInfo(title: String, detail: String = "", isError: Boolean = false) {
        if (isError) synchronized(this) {
            // Aynı hata her karede yinelenir; günlüğü doldurmasın
            val now = System.currentTimeMillis()
            val key = "$title|$detail"
            if (key == lastErrorKey && now - lastErrorAt < 10_000L) return
            lastErrorKey = key
            lastErrorAt = now
        }
        _state.update { cur ->
            val item = LogItem(
                time = timeFmt.format(Date()),
                title = title,
                detail = detail.take(160),
                isError = isError
            )
            cur.copy(logs = (listOf(item) + cur.logs).take(35))
        }
    }

    fun clearLogs() {
        _state.update { it.copy(logs = emptyList()) }
    }
}
