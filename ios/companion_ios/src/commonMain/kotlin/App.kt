package com.sertay.translatenxbridge

import kotlinx.atomicfu.locks.SynchronizedObject
import kotlinx.atomicfu.locks.synchronized
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.channels.Channel
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.withTimeoutOrNull
import kotlin.concurrent.Volatile

/**
 * Uygulamanın pencereden bağımsız hâli (PC: app_gui.py App). Sayfa istekleri call() ile gelir,
 * değişiklikler push ile sayfaya gider; ikisi de aynı sözleşmeyi kullanır (companion_pc/ui/src/bridge.ts).
 */
internal class App(private val push: (json: String) -> Unit) : BridgeEvents {
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Default)
    private val lock = SynchronizedObject()
    private val wake = Channel<Unit>(Channel.CONFLATED)
    private val dirty = HashSet<String>()

    @Volatile
    override var settings = Settings()
        private set
    private var switch = SwitchSettings()

    private val engine = Engine(::problem)
    private val server = BridgeServer(this, FrameProcessor(engine, this))
    private val serverLock = Mutex()

    private var status = "waiting"  // waiting | connected | error
    private var seenAt = 0L
    private var ip = ""
    private val feed = ArrayDeque<JSONObject>()
    private var rowId = 0L
    private var lastProblem = ""
    private var lastProblemAt = 0L

    // API kartı kapalıyken de son seçilen sağlayıcı hatırlanır
    private var trApi = "deepl"
    private var ocrApi = "google_vision"

    private class Pack(val from: String = "", val to: String = "", val state: Int = 0, val busy: Boolean = false, val error: String = "")
    private var pack = Pack()

    private var updateStage = ""  // checking | latest | new
    private var updateError = ""
    private var updateAsk = false
    private var release: Release? = null

    init {
        val saved = runCatching { JSONObject(host.loadConfig()!!) }.getOrDefault(JSONObject())
        settings = Settings.fromJson(saved)
        switch = SwitchSettings.fromJson(saved.opt("switch")?.toString())
        if (CloudEngines.isApiTranslator(settings.trEngine)) trApi = settings.trEngine
        if (CloudEngines.isApiOcr(settings.ocrEngine)) ocrApi = settings.ocrEngine
        I18n.load(settings.uiLang)
        ip = host.localIp()
        scope.launch { pushLoop() }
        scope.launch { refreshPack() }
        if (settings.checkUpdates) scope.launch { checkUpdate(byUser = false) }
    }

    // ─── Köprü ───

    /** Uygulama öne geldi */
    fun resume() {
        scope.launch {
            serverLock.withLock {
                server.stop()
                try {
                    server.start()
                    synchronized(lock) { if (status == "error") status = "waiting" }
                } catch (e: CancellationException) {
                    throw e
                } catch (e: Exception) {
                    synchronized(lock) { status = "error" }
                    problem(T("Port {0} could not be opened", BridgeServer.PORT), e.message.orEmpty())
                }
            }
            changed("state")
        }
    }

    /** iPhone uygulamayı durduracak: açık kalan kapılar dönüşte çalışmaz */
    fun pause(done: () -> Unit) {
        scope.launch {
            serverLock.withLock { server.stop() }
            synchronized(lock) { if (status == "connected") status = "waiting" }
            done()
        }
    }

    override fun seen() {
        val fresh = synchronized(lock) {
            seenAt = elapsedMs()
            (status != "connected").also { status = "connected" }
        }
        if (fresh) changed("state")
    }

    override fun translated(src: String, tr: String, ocrMs: Long, trMs: Long, netMs: Long) {
        seen()
        addRow(JSONObject().put("kind", "tr").put("src", src.take(400)).put("tr", tr.take(400)).put("ms", JSONArray(listOf(ocrMs, trMs, netMs))))
        val missing = engine.missingPair
        if (settings.trEngine == "offline" && missing != null && synchronized(lock) { pack.from to pack.to } != missing) {
            scope.launch { refreshPack() }
        }
    }

    override fun problem(title: String, detail: String) {
        val text = if (detail.isEmpty()) title else "$title: $detail"
        synchronized(lock) {
            // Aynı hata her karede yinelenir; listeyi doldurmasın
            val now = elapsedMs()
            if (text == lastProblem && now - lastProblemAt < 10_000L) return
            lastProblem = text
            lastProblemAt = now
        }
        addRow(JSONObject().put("kind", "notice").put("tr", text.take(300)).put("error", true))
    }

    override fun exchangeSettings(body: String): String? {
        val (reply, save) = synchronized(lock) {
            val before = switch
            val (next, answer) = before.exchange(body, elapsedMs()) ?: return null
            switch = next
            answer to (next.state != before.state || next.pending != before.pending)
        }
        if (save) save()
        changed("state")
        if (save) scope.launch { refreshPack() }
        return reply
    }

    private fun addRow(row: JSONObject) {
        synchronized(lock) {
            feed.addLast(row.put("id", ++rowId))
            while (feed.size > MAX_ROWS) feed.removeFirst()
        }
        changed("feed")
    }

    // ─── Sayfaya giden durum ───

    private fun changed(vararg parts: String) {
        synchronized(lock) { dirty.addAll(parts) }
        wake.trySend(Unit)
    }

    private suspend fun pushLoop() {
        var online = false
        while (true) {
            withTimeoutOrNull(2000) { wake.receive() }
            val address = host.localIp()
            val parts = synchronized(lock) {
                if (status == "connected" && elapsedMs() - seenAt > switch.lostAfterMs) {
                    status = "waiting"
                    dirty.add("state")
                }
                if (online != switch.isOnline(elapsedMs()) || address != ip) {
                    online = switch.isOnline(elapsedMs())
                    ip = address
                    dirty.add("state")
                }
                dirty.toSet().also { dirty.clear() }
            }
            if (parts.isEmpty()) continue
            push(snapshot(parts))
            delay(40)
        }
    }

    fun snapshot(parts: Set<String> = setOf("texts", "state", "feed")): String {
        val out = JSONObject()
        if ("texts" in parts) out.put("texts", JSONObject().put("lang", I18n.code).put("table", JSONObject(I18n.table)))
        synchronized(lock) {
            if ("state" in parts) out.put("state", state())
            if ("feed" in parts) out.put("feed", JSONArray(feed))
            return out.toString()
        }
    }

    private fun pairs(list: List<Pair<String, String>>) = JSONArray(list.map { JSONArray(listOf(it.first, it.second)) })

    private fun languageName(code: String): String {
        val c = if (code == "he") "iw" else code
        return I18n.targetLanguages().firstOrNull { it.first == c }?.second ?: code.uppercase()
    }

    /** lock içinde çağrılır */
    private fun state(): JSONObject {
        val cfg = settings
        val opts = cfg.trOpts[trApi].orEmpty()
        val now = elapsedMs()
        val tr = JSONObject()
            .put("group", when { cfg.trEngine == "offline" -> "offline"; CloudEngines.isApiTranslator(cfg.trEngine) -> "api"; else -> "free" })
            .put("provider", trApi).put("choices", pairs(CloudEngines.TRANSLATE_CHOICES))
        if (trApi != "mymemory") tr.put("key", cfg.trKeys[trApi].orEmpty())
        TR_EXTRA[trApi]?.let { tr.put("extra", opts[it].orEmpty()) }
        if (trApi in CloudEngines.PROVIDERS) tr.put("model", opts["model"].orEmpty())
        val ocr = JSONObject()
            .put("group", if (cfg.ocrEngine == "auto") "auto" else "api")
            .put("provider", ocrApi).put("choices", pairs(CloudEngines.OCR_CHOICES)).put("key", cfg.ocrKeys[ocrApi].orEmpty())
        if (ocrApi == "azure_vision") ocr.put("extra", cfg.azureVisionEndpoint)
        val groups = if (!switch.known) emptyList() else SwitchSettings.groups().map { (title, items) ->
            JSONObject().put("title", title).put("items", JSONArray(items.map { (key, name) ->
                val value = switch.value(key)
                JSONObject().put("key", key).put("name", name).put("value", value).put("options", pairs(SwitchSettings.options(key, value)))
            }))
        }
        val keys = switch.keys
        val rel = release
        return JSONObject()
            .put("version", BridgeServer.VERSION).put("status", status).put("address", "$ip:${BridgeServer.PORT}").put("gpu", false)
            .put("languages", pairs(I18n.LANGUAGES)).put("uiLang", cfg.uiLang)
            .put("target", if (switch.known) switch.value("dst_lang").let { if (it.isEmpty()) "" else languageName(it) } else "")
            .put("tr", tr).put("names", cfg.customNames).put("ocr", ocr)
            .put("models", JSONObject().put("available", host.offline.languages > 0).put("missing", pack.state != 2)
                .put("have", "").put("paused", false).put("part", 0).put("text", ""))
            .put("phone", JSONObject().put("languages", host.offline.languages)
                .put("from", languageName(pack.from)).put("to", languageName(pack.to)).put("pack", pack.state)
                .put("busy", pack.busy).put("error", pack.error))
            .put("switch", JSONObject().put("known", switch.known).put("online", switch.isOnline(now)).put("groups", JSONArray(groups))
                .put("keys", JSONObject()
                    .put("items", JSONArray(SwitchKeys.NAMES.map { (k, name) -> JSONArray(listOf(k, name, keys.has[k] == true)) }))
                    .put("note", if (keys.note == SwitchKeys.Note.NONE) "" else keys.note.name.lowercase()).put("saves", keys.saves)))
            .put("update", JSONObject().put("stage", updateStage).put("version", rel?.version.orEmpty()).put("mb", (rel?.size ?: 0L) shr 20)
                .put("part", 0).put("error", updateError).put("ask", updateAsk).put("auto", cfg.checkUpdates))
    }

    // ─── Sayfadan gelen istekler ───

    /** message: {"name": "set_tr", "args": [...]} */
    fun call(message: String) {
        val m = runCatching { JSONObject(message) }.getOrNull() ?: return
        val args = m.optJSONArray("args") ?: JSONArray()
        fun arg(i: Int) = args.optString(i)
        when (m.optString("name")) {
            "boot" -> push(snapshot())
            "set_tr" -> setTr(arg(0), arg(1))
            "set_ocr" -> setOcr(arg(0), arg(1))
            "set_field" -> setField(arg(0), arg(1), arg(2).trim())
            "set_switch" -> {
                synchronized(lock) { switch = switch.change(arg(0), arg(1), epochSec()) }
                save()
                if (arg(0) == "dst_lang") scope.launch { refreshPack() }
            }
            "send_switch_keys" -> {
                val o = args.optJSONObject(1) ?: JSONObject()
                val values = o.keys().asSequence().associateWith { o.optString(it) }
                synchronized(lock) { switch = switch.sendKeys(arg(0), values, elapsedMs(), epochSec()) }
            }
            "set_language" -> {
                edit { it.copy(uiLang = if (I18n.isSupported(arg(0))) arg(0) else "") }
                I18n.load(settings.uiLang)
                changed("texts")
            }
            "install_pack" -> scope.launch { installPack() }
            "clear_feed" -> {
                synchronized(lock) { feed.clear() }
                changed("feed")
            }
            "check_update" -> scope.launch { checkUpdate(byUser = true) }
            "start_update", "open_release" -> {
                synchronized(lock) { updateAsk = false }
                host.openUrl(Updates.PAGE)
            }
            "dismiss_update" -> synchronized(lock) { updateAsk = false }
            "set_auto_update" -> edit { it.copy(checkUpdates = args.opt(0) == true) }
        }
        changed("state")
    }

    private fun edit(change: (Settings) -> Settings) {
        synchronized(lock) { settings = change(settings) }
        save()
    }

    private fun save() = synchronized(lock) {
        host.saveConfig(settings.toJson().put("switch", switch.toJson()).toString())
    }

    private fun setTr(group: String, provider: String) {
        if (CloudEngines.isApiTranslator(provider)) trApi = provider
        edit { it.copy(trEngine = when (group) { "free" -> "google"; "offline" -> "offline"; else -> trApi }) }
        if (group == "offline") scope.launch {
            refreshPack()
            if (synchronized(lock) { pack.state } == 1) installPack()
        }
    }

    private fun setOcr(group: String, provider: String) {
        if (CloudEngines.isApiOcr(provider)) ocrApi = provider
        edit { it.copy(ocrEngine = if (group == "api") ocrApi else "auto") }
    }

    /** Sağlayıcı kutuyla birlikte gelir: gecikmiş bir kayıt başka sağlayıcının anahtarını ezmesin. */
    private fun setField(name: String, provider: String, value: String) {
        fun Map<String, String>.with(key: String) = if (value.isEmpty()) this - key else this + (key to value)
        when {
            name == "names" -> edit { it.copy(customNames = value) }
            name == "ocr_extra" && provider == "azure_vision" -> edit { it.copy(azureVisionEndpoint = value) }
            name == "ocr_key" && CloudEngines.isApiOcr(provider) -> edit { it.copy(ocrKeys = it.ocrKeys.with(provider)) }
            !CloudEngines.isApiTranslator(provider) -> return
            name == "tr_key" -> edit { it.copy(trKeys = it.trKeys.with(provider)) }
            name == "tr_model" || name == "tr_extra" -> {
                val key = if (name == "tr_model") "model" else TR_EXTRA[provider] ?: return
                edit { it.copy(trOpts = it.trOpts + (provider to it.trOpts[provider].orEmpty().with(key))) }
            }
        }
    }

    // ─── Çevrimdışı dil paketi ───

    /** Gösterilecek çift: oyunda gerekip bulunamayan; yoksa İngilizce → Switch'teki hedef dil */
    private suspend fun refreshPack() {
        if (host.offline.languages == 0) return
        val dst = synchronized(lock) { switch.value("dst_lang") }.ifEmpty { I18n.code.takeIf { it != "en" } ?: "tr" }
        val (from, to) = engine.missingPair?.takeIf { it.second == dst } ?: ((if (dst == "en") "ja" else "en") to dst)
        val state = try {
            host.offline.status(from, to)
        } catch (e: CancellationException) {
            throw e
        } catch (e: Exception) {
            0
        }
        synchronized(lock) {
            if (pack.busy) return
            val error = if (pack.from == from && pack.to == to && state == 1) pack.error else ""
            pack = Pack(from, to, state, error = error)
        }
        changed("state")
    }

    private suspend fun installPack() {
        val p = synchronized(lock) {
            if (pack.busy || pack.state != 1) return
            Pack(pack.from, pack.to, pack.state, busy = true).also { pack = it }
        }
        changed("state")
        val error = try {
            host.offline.install(p.from, p.to)
            ""
        } catch (e: CancellationException) {
            throw e
        } catch (e: Exception) {
            T("Offline language pack could not be downloaded")
        }
        synchronized(lock) { pack = Pack(p.from, p.to, p.state, error = error) }
        if (error.isEmpty()) engine.missingPair = null
        refreshPack()
    }

    // ─── Güncelleme ───

    /** Açılıştaki denetim sessizdir: yalnızca yeni sürüm varsa sorar, hatayı göstermez. */
    private suspend fun checkUpdate(byUser: Boolean) {
        synchronized(lock) {
            if (updateStage == "checking") return
            updateStage = "checking"
            updateError = ""
            updateAsk = false
        }
        changed("state")
        var found: Release? = null
        var error = ""
        for (attempt in 0..(if (byUser) 0 else 3)) {  // açılışta Wi-Fi henüz bağlanıyor olabilir
            if (attempt > 0) delay(5000)
            error = try {
                found = Updates.latest()
                ""
            } catch (e: CancellationException) {
                throw e
            } catch (e: Exception) {
                e.message ?: T("Could not connect")
            }
            if (error.isEmpty()) break
        }
        val newer = found?.takeIf { Updates.isNewer(it.version, BridgeServer.VERSION) }
        if (newer != null && newer.url.isEmpty()) error = T("No downloadable file in the release")
        synchronized(lock) {
            release = newer?.takeIf { it.url.isNotEmpty() }
            updateStage = when { release != null -> "new"; error.isEmpty() -> "latest"; else -> "" }
            updateAsk = release != null && !byUser
            updateError = if (byUser) error else ""
        }
        changed("state")
    }

    private companion object {
        const val MAX_ROWS = 150
        val TR_EXTRA = mapOf("azure" to "region", "custom_ai" to "url")  // sağlayıcının ek alanı
    }
}
