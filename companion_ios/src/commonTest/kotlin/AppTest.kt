package com.sertay.translatenxbridge

import kotlinx.coroutines.delay
import kotlinx.coroutines.runBlocking
import kotlin.test.BeforeTest
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertTrue

class AppTest {
    private val fake = FakeHost()

    @BeforeTest
    fun setUp() {
        host = fake
    }

    private fun App.state() = JSONObject(snapshot()).getJSONObject("state")
    private fun App.ask(name: String, vararg args: Any) = call(JSONObject().put("name", name).put("args", JSONArray(args.toList())).toString())

    private suspend fun until(what: String, ok: () -> Boolean) {
        repeat(100) { if (ok()) return else delay(20) }
        error(what)
    }

    @Test
    fun settingsAreSavedAndKeysStayWithTheirProvider() {
        val app = App {}
        assertEquals("en", app.state().getString("uiLang"))  // ilk açılış İngilizce
        app.ask("set_tr", "api", "openai")
        app.ask("set_field", "tr_key", "openai", " sk-1 ")
        app.ask("set_field", "tr_model", "openai", "gpt-x")
        app.ask("set_field", "tr_key", "deepl", "dl")
        app.ask("set_field", "tr_key", "evil", "x")
        app.ask("set_ocr", "api", "azure_vision")
        app.ask("set_field", "ocr_extra", "azure_vision", "https://a.azure.com")
        app.ask("set_tr", "free", "openai")
        app.ask("set_language", "tr")
        app.call("bozuk")
        val s = App {}.state()
        val tr = s.getJSONObject("tr")
        assertEquals("free", tr.getString("group"))
        assertEquals("https://a.azure.com", s.getJSONObject("ocr").getString("extra"))
        assertEquals("tr", s.getString("uiLang"))
        assertEquals("Ücretsiz", T("Free"))
        val again = App {}
        again.ask("set_tr", "api", "openai")
        val t2 = again.state().getJSONObject("tr")
        assertEquals(listOf("sk-1", "gpt-x"), listOf(t2.getString("key"), t2.getString("model")))
        assertFalse(t2.has("extra"))
        assertFalse(fake.config!!.contains("evil"))
        assertFalse(again.settings.toString().contains("sk-1"))
    }

    @Test
    fun languagePackIsInstalledWhenOfflineIsChosen() = runBlocking {
        fake.packs["en-tr"] = 1
        val app = App {}
        app.ask("set_tr", "offline", "")
        until("paket kurulmadı") { app.state().getJSONObject("phone").getLong("pack") == 2L }
        assertFalse(app.state().getJSONObject("phone").optBoolean("busy"))
    }

    @Test
    fun switchSettingsReachThePage() = runBlocking {
        val app = App {}
        assertEquals(null, app.exchangeSettings("[]"))
        app.exchangeSettings("""{"ack":0,"settings":{"dst_lang":"ja","ui_lang":"tr"}}""")
        val sw = app.state().getJSONObject("switch")
        assertTrue(sw.optBoolean("online"))
        assertEquals(3, sw.getJSONArray("groups").length())
        assertEquals("Japanese", app.state().getString("target"))
        app.ask("set_switch", "dst_lang", "tr")
        assertTrue("\"dst_lang\":\"tr\"" in app.exchangeSettings("""{"ack":0,"settings":{}}""")!!)
        assertEquals("tr", SwitchSettings.fromJson(JSONObject(fake.config!!).opt("switch").toString()).value("dst_lang"))
    }

    @Test
    fun newVersionIsOfferedOnceAndOpensThePage() = runBlocking {
        fake.http = { _, _, _, _ -> HttpReply(200, """{"tag_name":"V9.1.0","assets":[{"name":"TranslateNX_iPhone.ipa","size":7340032,
            "browser_download_url":"https://github.com/sertay1/TranslateNX/releases/download/V9.1.0/TranslateNX_iPhone.ipa"}]}""") }
        val app = App {}
        until("yeni sürüm yok") { app.state().getJSONObject("update").getString("stage") == "new" }
        val u = app.state().getJSONObject("update")
        assertTrue(u.optBoolean("ask"))
        assertEquals("9.1.0", u.getString("version"))
        app.ask("start_update")
        assertEquals(listOf(Updates.PAGE), fake.opened.toList())
        assertFalse(app.state().getJSONObject("update").optBoolean("ask"))
    }

    @Test
    fun versionsAndForeignFiles() {
        for ((new, old, res) in listOf(Triple("V2.10.0", "2.9.9", true), Triple("v2.5", "2.5.0", false), Triple("yok", "2.5.0", false)))
            assertEquals(res, Updates.isNewer(new, old), new)
        assertEquals("", Updates.parse("""{"tag_name":"V2.6.0","assets":[{"name":"a.ipa","browser_download_url":"https://example.com/a.ipa"}]}""").url)
    }

    @Test
    fun repeatedProblemIsShownOnce() {
        val app = App {}
        repeat(5) { app.problem("OCR", "x") }
        app.translated("a", "b", 1, 2, 3)
        val feed = JSONObject(app.snapshot()).getJSONArray("feed")
        assertEquals(2, feed.length())
        assertEquals("[1,2,3]", feed.getJSONObject(1).getJSONArray("ms").toString())
        assertEquals("connected", app.state().getString("status"))
    }

    @Test
    fun languages() {
        for ((tag, code) in listOf("he-IL" to "en", "nb-NO" to "no", "fil-PH" to "tl", "zh-Hant-HK" to "zh-tw", "zh-Hans-CN" to "zh", "sw" to "en"))
            assertEquals(code, I18n.fromTag(tag), tag)
        I18n.load("")
        assertEquals("tr", I18n.code)
        assertEquals("İbranice", I18n.targetLanguages().first { it.first == "iw" }.second)
    }
}
