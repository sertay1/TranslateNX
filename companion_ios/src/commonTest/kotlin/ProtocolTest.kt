package com.sertay.translatenxbridge

import kotlin.math.abs
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertNotNull
import kotlin.test.assertNull
import kotlin.test.assertTrue


class ProtocolTest {

    @Test
    fun mergeDialogueLines_mergesAdjacentSubtitleLines() {
        val raw = listOf(
            TextBox(0.15, 0.72, 0.70, 0.04, "The legend speaks of a hero"),
            TextBox(0.16, 0.77, 0.65, 0.04, "who wields the sacred blade."),
            TextBox(0.05, 0.05, 0.12, 0.03, "HP 100"),
            TextBox(0.90, 0.90, 0.02, 0.02, "j"),
            TextBox(0.85, 0.90, 0.04, 0.02, "12/30")
        )
        val merged = BridgeTextLogic.mergeDialogueLines(raw)
        assertEquals(2, merged.size)
        assertEquals("HP 100", merged[0].text)
        assertEquals(1, merged[0].lineCount)
        assertEquals(2, merged[1].lineCount)
        assertTrue(merged[1].text.contains("hero who wields"))
    }

    @Test
    fun parseQueryParams_extractsDstAndMode() {
        val q = BridgeTextLogic.parseQueryParams("/translate?dst=tr&mode=live")
        assertEquals("tr", q["dst"])
        assertEquals("live", q["mode"])
    }

    @Test
    fun detectSourceLang_identifiesScriptsAndEuropeanLanguages() {
        assertEquals("ja", BridgeTextLogic.detectSourceLang("こんにちは世界", "auto"))
        assertEquals("ko", BridgeTextLogic.detectSourceLang("안녕하세요", "auto"))
        assertEquals("zh", BridgeTextLogic.detectSourceLang("你好世界", "auto"))
        assertEquals("ja", BridgeTextLogic.detectSourceLang("漢字世界", "japanese"))
        assertEquals("ru", BridgeTextLogic.detectSourceLang("Привет мир, добро пожаловать!", "auto"))
        assertEquals("uk", BridgeTextLogic.detectSourceLang("Привіт світ, як справи?", "auto"))
        assertEquals("el", BridgeTextLogic.detectSourceLang("Καλημέρα κόσμε", "auto"))
        assertEquals("ar", BridgeTextLogic.detectSourceLang("مرحبا بالعالم", "auto"))
        assertEquals("th", BridgeTextLogic.detectSourceLang("สวัสดีชาวโลก", "auto"))
        assertEquals("hi", BridgeTextLogic.detectSourceLang("नमस्ते दुनिया", "auto"))
        assertEquals("de", BridgeTextLogic.detectSourceLang("Ich bin der Held und wir müssen weitergehen.", "auto"))
        assertEquals("fr", BridgeTextLogic.detectSourceLang("Bonjour, nous sommes prêts pour l'aventure.", "auto"))
        assertEquals("es", BridgeTextLogic.detectSourceLang("¡Hola! ¿Dónde está la espada sagrada?", "auto"))
        assertEquals("tr", BridgeTextLogic.detectSourceLang("Görev tamamlandı, şimdi köye dön.", "auto"))
        assertEquals("en", BridgeTextLogic.detectSourceLang("Press A to continue", "auto"))
        assertEquals("en", BridgeTextLogic.detectSourceLang("The legend speaks of a hero who wields the sacred blade.", "auto"))
    }


    @Test
    fun scriptFallbackDetection() {
        assertTrue(BridgeTextLogic.needsScriptFallback(emptyList()))
        assertTrue(BridgeTextLogic.needsScriptFallback(listOf(TextBox(0.1, 0.7, 0.3, 0.05, "| 1 / a ."))))
        assertFalse(BridgeTextLogic.needsScriptFallback(listOf(TextBox(0.1, 0.7, 0.5, 0.05, "Press Start to play"))))
        assertFalse(BridgeTextLogic.needsScriptFallback(listOf(TextBox(0.1, 0.7, 0.5, 0.05, "こんにちは世界"))))

        val jpCounts = BridgeTextLogic.countScriptChars(listOf(TextBox(0.1, 0.7, 0.5, 0.05, "こんにちは世界")))
        assertEquals(5, jpCounts.kana)
        assertEquals(2, jpCounts.cjk)
        assertEquals(0, jpCounts.hangul)
    }

    @Test
    fun tcpV2_decodeHeaderAndEncodeResponse_matchesBinarySpec() {
        // 13-byte TXB2 request header
        val req = "TXB2".encodeToByteArray() + byteArrayOf((BridgeV2Protocol.FLAG_STREAM or BridgeV2Protocol.FLAG_ADVANCE).toByte()) +
            "tr".encodeToByteArray() + byteArrayOf(0, 0) + le(35123, 4)
        val hdr = BridgeV2Protocol.decodeRequestHeader(req)
        assertNotNull(hdr)
        assertEquals(BridgeV2Protocol.FLAG_STREAM or BridgeV2Protocol.FLAG_ADVANCE, hdr.flags)
        assertEquals("tr", hdr.dstLang)
        assertEquals(35123, hdr.jpegLen)

        // Invalid magic returns null
        val bad = req.copyOf()
        bad[0] = 'X'.code.toByte()
        assertNull(BridgeV2Protocol.decodeRequestHeader(bad))

        // TXR2 boxes response with UTF-8 Turkish text and style=1 / style=2
        val res = TranslateResult(
            ok = true,
            ocrMs = 28,
            trMs = 15,
            boxes = listOf(
                OutputBox(0.1, 0.7, 0.8, 0.2, 2, 1, 0xF2E8CD, 0x19140F, "Hello hero!", "Merhaba kahraman! Şğüöç"),
                OutputBox(0.2, 0.8, 0.5, 0.1, 1, 2, 0x0A0F18, 0xFFFFFF, "Danger!", "Tehlike!")
            )
        )
        val pkt = BridgeV2Protocol.encodeResponse(res)
        assertEquals("TXR2", pkt.decodeToString(0, 4))
        assertEquals(listOf(1, 28, 0, 15, 0, 2, 0), pkt.slice(4..10).map { it.toInt() and 0xFF })  // durum, okuma, çeviri, kutu sayısı
        val src = "Hello hero!".encodeToByteArray()
        val tr = "Merhaba kahraman! Şğüöç".encodeToByteArray()
        // Kutu 0: x y w h | satır, stil, zemin, yazı rengi | uzunluklar | metinler
        val box = le(6554, 2) + le(45874, 2) + le(52428, 2) + le(13107, 2) +
            byteArrayOf(2, 1, 0xF2.toByte(), 0xE8.toByte(), 0xCD.toByte(), 0x19, 0x14, 0x0F) + le(src.size, 2) + le(tr.size, 2) + src + tr
        assertEquals(box.toList(), pkt.slice(11 until 11 + box.size))
    }

    private fun le(v: Int, n: Int) = ByteArray(n) { (v shr (8 * it)).toByte() }

    @Test
    fun sceneAwareThumbDiff_detectsStaticSceneJumpAndLocalBoxChange() {
        val sz = BridgeV2Protocol.THUMB_COLS * BridgeV2Protocol.THUMB_ROWS
        val base = ByteArray(sz) { 40.toByte() }
        val same = base.copyOf()
        val dSame = BridgeV2Protocol.computeThumbDiff(same, base)!!
        assertTrue(dSame.same)
        assertFalse(dSame.sceneJump)
        assertFalse(BridgeV2Protocol.isBoxRegionChanged(dSame.diffAbs, 0.1, 0.7, 0.8, 0.2))

        // Only dialogue region changes (e.g., dialog box closed while game background stays static)
        val localMod = base.copyOf()
        for (r in 65 until 82) {
            for (c in 20 until 130) {
                localMod[r * BridgeV2Protocol.THUMB_COLS + c] = 200.toByte()
            }
        }
        val dLocal = BridgeV2Protocol.computeThumbDiff(localMod, base)!!
        assertFalse(dLocal.same)
        assertTrue(BridgeV2Protocol.isBoxRegionChanged(dLocal.diffAbs, 0.1, 0.7, 0.8, 0.2))
        assertFalse(BridgeV2Protocol.isBoxRegionChanged(dLocal.diffAbs, 0.1, 0.05, 0.3, 0.1))

        // Full scene jump
        val jump = ByteArray(sz) { 180.toByte() }
        val dJump = BridgeV2Protocol.computeThumbDiff(jump, base)!!
        assertFalse(dJump.same)
        assertTrue(dJump.sceneJump)
    }

    @Test
    fun properNounGuard_protectsSpeakerNamesAndPolishesTurkishSuffixes() {
        val guard = ProperNounGuard()
        val speaker = TextBox(0.08, 0.08, 0.08, 0.08, "Cobra", 1)
        val dialog = TextBox(0.08, 0.45, 0.65, 0.12, "Tell Cobra that Bancho Sushi is in danger!", 1)
        val uiBtn = TextBox(0.05, 0.85, 0.10, 0.06, "Back", 1)
        val all = listOf(speaker, dialog, uiBtn)

        assertTrue(guard.isSpeakerNameplate(speaker, all))
        assertFalse(guard.isSpeakerNameplate(dialog, all))
        assertFalse(guard.isSpeakerNameplate(uiBtn, all))

        val (masked, repls) = guard.maskText(dialog.text)
        assertTrue(masked.contains("X001X"))
        assertTrue(masked.contains("X002X"))
        val restored = ProperNounGuard.unmaskText("X001X'e X002X'in tehlikede olduğunu söyle!", repls, "tr")
        assertTrue(restored.contains("Cobra'ya"))
        assertTrue(restored.contains("Bancho Sushi'nin"))

        // ALL-CAPS nameplate, inline speaker colon, vocative start & possessive (no double-mask!)
        val capsSpeaker = TextBox(0.08, 0.08, 0.08, 0.08, "COBRA", 1)
        assertTrue(guard.isSpeakerNameplate(capsSpeaker, listOf(capsSpeaker, dialog)))
        val (mPoss, rPoss) = guard.maskText("Cobra's boat is at Sea People village!")
        assertTrue(mPoss.contains("X001X's"))
        assertFalse(rPoss.any { it.second.startsWith("X00") })
        assertTrue(rPoss.any { it.second == "Cobra" } && rPoss.any { it.second == "Sea People" })

        val (mVoc, rVoc) = guard.maskText("Link, wake up now!")
        assertTrue(mVoc.startsWith("X001X,") && rVoc.any { it.second == "Link" })

        val (mSubj, rSubj) = guard.maskText("Freya is a writer at Evening Whispers.")
        assertTrue(rSubj.any { it.second == "Freya" } && rSubj.any { it.second == "Evening Whispers" })
        assertTrue(mSubj.contains("X001X"))

        val (_, rCommon) = guard.maskText("Coffee is ready and people are waiting.")
        assertTrue(rCommon.isEmpty())

        val (_, rMenu) = guard.maskText("New Game Settings")
        assertTrue(rMenu.isEmpty())

        val (_, rOf) = guard.maskText("Planet of Peacecraft is launching soon.")
        assertTrue(rOf.any { it.second == "Planet of Peacecraft" })

        // Horizontal same-line word merge (Coffee Talk pixel font) + CamelCase speaker separation!
        val splitWords = listOf(
            TextBox(0.17, 0.27, 0.19, 0.23, "SertAy"),
            TextBox(0.18, 0.53, 0.11, 0.17, "How"),
            TextBox(0.30, 0.53, 0.09, 0.17, "far"),
            TextBox(0.40, 0.51, 0.15, 0.22, "along"),
            TextBox(0.56, 0.55, 0.09, 0.15, "are"),
            TextBox(0.67, 0.51, 0.13, 0.23, "you?")
        )
        val mergedSplit = BridgeTextLogic.mergeDialogueLines(splitWords)
        assertEquals(2, mergedSplit.size)
        assertEquals("SertAy", mergedSplit[0].text)
        assertEquals("How far along are you?", mergedSplit[1].text)
        assertTrue(guard.isSpeakerNameplate(mergedSplit[0], mergedSplit))
        assertFalse(guard.isSpeakerNameplate(mergedSplit[1], mergedSplit))

        assertEquals("We don't know adventure!", BridgeTextLogic.cleanOcrText("▼ We don ' t know adven- ture! ►"))

        // TCP V2 FLAG_CROP_ROI (8-byte ROI payload) decode check
        val roiBuf = le(2621, 2) + le(38010, 2) + le(60292, 2) + le(26214, 2)
        val roi = BridgeV2Protocol.decodeCropRoi(roiBuf)!!
        assertEquals(0.04, roi.rx, 0.002)
        assertEquals(0.58, roi.ry, 0.002)
        assertEquals(0.92, roi.rw, 0.002)
        assertEquals(0.40, roi.rh, 0.002)
    }


    private fun tracked(tr: String) =
        FrameProcessor.TrackedBox(0.1, 0.7, 0.5, 0.1, 1, 1, 0, 0xFFFFFF, "src", "src", tr)

    @Test
    fun streamSession_firstAnswerIsFullStateNeverSame() {
        val same = TranslateResult(ok = true, sameText = true, ocrMs = 5)

        // Yeni bağlantı + boş ekran: Switch'te kalmış olabilecek hayalet kutu temizlenmeli
        val empty = FrameProcessor.StreamSession()
        assertTrue(empty.finish(same).noText)
        assertTrue(empty.finish(same).sameText)

        // Hata "eşitlendi" saymaz: sonraki "aynı" yanıtı yine tam kutuları taşımalı
        val ses = FrameProcessor.StreamSession()
        ses.reset("tr")
        assertFalse(ses.finish(TranslateResult(ok = false, error = "x")).ok)
        ses.commit(null, listOf(tracked("Merhaba")), emptyList(), false)
        val full = ses.finish(same)
        assertFalse(full.sameText)
        assertEquals("Merhaba", full.boxes.single().tr)
        assertTrue(ses.finish(same).sameText)

        ses.reset("de")
        assertTrue(ses.boxes.isEmpty())
        assertFalse(ses.synced)
    }

    @Test
    fun utf8Prefix_neverCutsInsideCharacter() {
        assertEquals("aş", BridgeV2Protocol.utf8Prefix("aşşş", 4).decodeToString())
        assertEquals("kısa", BridgeV2Protocol.utf8Prefix("kısa", 2048).decodeToString())
        val long = BridgeV2Protocol.utf8Prefix("あ".repeat(1000), 2048).decodeToString()
        assertEquals("あ".repeat(682), long)
    }

    @Test
    fun userNames_areTheOnlyMasksByDefault() {
        assertFalse(Settings().keepProperNouns)
        val guard = ProperNounGuard()
        val plain = "Find the Key to open the Gate."
        assertEquals(plain, guard.maskText(plain, auto = false).first)

        guard.setUserNames("Link, Bancho Sushi")
        val (m, r) = guard.maskText("Talk to Link at Bancho Sushi, then open the link.", auto = false)
        assertEquals(setOf("Link", "Bancho Sushi"), r.map { it.second }.toSet())
        assertTrue(m.endsWith("open the link."))
    }

    @Test
    fun aiAnswers_areFoundInsideDecoration() {
        assertEquals(listOf("a [x]", "b"), CloudEngines.parseAiArray("<think>[1]</think>Sure:\n```json\n[\"a [x]\", \"b\"]\n```", 2))
        assertEquals(listOf("Merhaba"), CloudEngines.parseAiArray("Merhaba", 1))
        assertTrue(runCatching { CloudEngines.parseAiArray("[\"a\"]", 2) }.isFailure)
        assertEquals("zh-Hant", CloudEngines.azureLang("zh-TW"))
        assertTrue(CloudEngines.splitForMyMemory("kelime ".repeat(200).trim()).all { it.length <= 440 })
    }

    @Test
    fun azureRead_isNormalised() {
        val json = """{"metadata":{"width":1000,"height":500},"readResult":{"blocks":[{"lines":[{"text":"Hi",
            "boundingPolygon":[{"x":100,"y":50},{"x":300,"y":50},{"x":300,"y":100},{"x":100,"y":100}]}]}]}}"""
        val b = CloudEngines.parseAzureRead(json).single()
        assertEquals("Hi", b.text)
        assertEquals(listOf(0.1, 0.1, 0.2, 0.1), listOf(b.x, b.y, b.w, b.h).map { kotlin.math.round(it * 1000) / 1000.0 })
    }



    @Test
    fun replacedText_overlapsOldBox() {
        assertTrue(BridgeV2Protocol.boxesOverlap(.2, .7, .4, .05, .2, .72, .4, .05))
        assertFalse(BridgeV2Protocol.boxesOverlap(.2, .7, .4, .05, .2, .76, .4, .05))
    }

    @Test
    fun switchSettings_pendingChangeIsSentUntilAcknowledged() {
        val report = """{"ver":"2.5.0","ack":0,"settings":{"dst_lang":"tr","overlay_style":"cinema","evil":"x","translate_mode":"zzz"}}"""
        val (synced, first) = SwitchSettings().exchange(report, 1000L)!!
        assertEquals(mapOf("dst_lang" to "tr", "overlay_style" to "cinema"), synced.state)
        assertEquals(0, JSONObject(first).getJSONObject("set").length())
        assertTrue(synced.isOnline(5000L))
        assertFalse(synced.isOnline(20_000L))

        assertEquals(synced, synced.change("translate_mode", "bozuk", 50L))
        assertEquals("on", synced.change("overlay_dual", "on", 50L).value("overlay_dual"))
        assertEquals("", synced.change("overlay_dual", "yes", 50L).value("overlay_dual"))
        val changed = SwitchSettings.fromJson(synced.change("overlay_box_color", "navy", 50L).toJson())
        assertEquals("classic", changed.value("overlay_style"))   // renk seçilince stil de değişir

        val (_, second) = changed.exchange(report, 2000L)!!
        val sent = JSONObject(second)
        assertEquals("navy", sent.getJSONObject("set").getString("overlay_box_color"))
        val ack = """{"ack":${sent.getLong("seq")},"settings":{"overlay_box_color":"navy","overlay_style":"classic"}}"""
        val (done, third) = changed.exchange(ack, 3000L)!!
        assertTrue(done.pending.isEmpty())
        assertEquals("navy", done.value("overlay_box_color"))
        assertEquals(0L, JSONObject(third).getLong("seq"))

        assertEquals(null, changed.exchange("[]", 0L))
        assertEquals(null, changed.exchange("""{"ack":1}""", 0L))
    }

    @Test
    fun switchKeys_areSentOnlyToTheScreenWithTheCode() {
        fun ask(code: String?, ack: Long = 0) = JSONObject("""{"ack":0,"settings":{},"keys":{"deepl_api_key":true},"key_ack":$ack}""")
            .put("code", code).toString()
        val new = mapOf("deepl_api_key" to "-", "ocr_api_key" to " K8abc ", "evil" to "x")
        val closed = SwitchSettings().exchange(ask(null), 1000L)!!.first
        assertEquals(SwitchKeys.Note.CLOSED, closed.sendKeys("123456", new, 1000L, 50L).keys.note)
        assertEquals(true, closed.keys.has["deepl_api_key"])

        val open = closed.exchange(ask("123456"), 2000L)!!.first
        assertEquals(SwitchKeys.Note.WRONG, open.sendKeys("654321", new, 2000L, 50L).keys.note)
        assertEquals(SwitchKeys.Note.INVALID, open.sendKeys("123456", mapOf("ocr_api_key" to "a b"), 2000L, 50L).keys.note)
        assertEquals(SwitchKeys.Note.CLOSED, open.sendKeys("123456", new, 60_000L, 50L).keys.note)

        val sending = open.sendKeys("123456", new, 2000L, 50L)
        assertFalse(sending.toJson().contains("K8abc"))      // diske yazılmaz
        assertFalse(sending.toString().contains("K8abc"))
        val (stranger, no) = sending.exchange(ask("111111"), 3000L)!!
        assertFalse(no.contains("K8abc"))
        assertFalse(stranger.exchange(ask("123456"), 3000L)!!.second.contains("K8abc"))

        val (sent, reply) = sending.exchange(ask("123456"), 3000L)!!
        val got = JSONObject(reply)
        assertEquals("K8abc", got.getJSONObject("keys").getString("ocr_api_key"))
        assertEquals("", got.getJSONObject("keys").getString("deepl_api_key"))
        assertFalse(got.getJSONObject("keys").has("evil"))
        val (done, last) = sent.exchange(ask("123456", got.getLong("key_seq")), 4000L)!!
        assertEquals(SwitchKeys.Note.SAVED, done.keys.note)
        assertFalse(last.contains("K8abc"))
    }

    @Test
    fun typingPace_learnsPausesAndForgetsThem() {
        val pace = FrameProcessor.TypingPace()
        assertEquals(280L, pace.stillNeeded(true))
        pace.paused(700)
        assertTrue(pace.stillNeeded(true) >= 700)
        repeat(8) { pace.finished(false) }
        assertEquals(280L, pace.stillNeeded(true))
    }


}
