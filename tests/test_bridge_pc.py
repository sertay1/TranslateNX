"""PC köprüsü testleri: sahte OCR + sahte çeviri, dış ağ yok, yaklaşık 10 sn.

    py tests/test_bridge_pc.py
"""
import hashlib
import http.server
import io
import json
import os
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import time
import unittest
import unittest.mock
from unittest import mock
from pathlib import Path
import urllib.error
import urllib.request
import zlib

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "companion_pc"))
from PIL import Image, ImageDraw  # noqa: E402
import bridge_server as bs  # noqa: E402
import cloud_engines as ce  # noqa: E402
import i18n  # noqa: E402
import local_engines as le  # noqa: E402
import model_store as ms  # noqa: E402
import switch_settings as sset  # noqa: E402
import updater  # noqa: E402

PACKAGE = "TranslateNX_Mac.dmg" if sys.platform == "darwin" else "TranslateNX_PC.exe"
HELLO, GATE = "Hello there, brave traveler!", "The gate is now open, go!"
STREAM = bs.FLAG_STREAM | bs.FLAG_INSTANT_SUB


def frame(text):
    im = Image.new("RGB", (1280, 720), (20, 30, 50))
    if text:
        d = ImageDraw.Draw(im)
        d.rectangle((200, 520, 1080, 660), fill=(0, 0, 0))
        for i in range(40):
            if zlib.crc32(f"{text}{i}".encode()) & 1:
                d.rectangle((220 + i * 20, 560, 232 + i * 20, 600), fill=(255, 255, 255))
    b = io.BytesIO()
    im.save(b, "JPEG", quality=90)
    return b.getvalue()


def kind(r):
    if not r.get("ok"):
        return "ERROR"
    if r.get("same_text"):
        return "SAME"
    return "CLEAR" if r.get("no_text") else "|".join(b["tr"] for b in r["boxes"])


class Bridge(unittest.TestCase):
    def setUp(self):
        self.text, self.fail, self.delay = HELLO, False, 0.0
        self.srv = bs.BridgeServer(bs.BridgeConfig())
        self.addCleanup(self.srv.stop)

        def ocr(*_a, **_k):
            if not self.text:
                return True, [], ""
            return True, [{"x": .17, "y": .77, "w": .6, "h": .06, "text": self.text}], ""

        def tr(lines, *_a, **_k):
            time.sleep(self.delay)
            return (False, [], "ağ hatası") if self.fail else (True, ["TR:" + x for x in lines], "")

        self.srv.rapid_ocr.recognize_auto = self.srv.rapid_ocr.recognize = self.srv.win_ocr.recognize = ocr
        self.srv.rapid_ocr.available = True
        self.srv.translator._translate_now = tr

    def send(self, ses, text, **k):
        self.text = text
        k.setdefault("instant_sub", True)
        return kind(self.srv.process_image(frame(text), "tr", "stream", session=ses, transport="TCP V2", **k))

    def test_translation_starts_while_text_settles(self):
        ses, seen, real = bs.StreamSession(), [], self.srv.translator._translate_now

        def slow(lines, *a, **k):
            seen.append(list(lines))
            time.sleep(0.15)
            return real(lines, *a, **k)
        self.srv.translator._translate_now = slow
        self.assertEqual(self.send(ses, HELLO, instant_sub=False), "CLEAR")
        time.sleep(0.02)
        self.assertEqual(seen, [[HELLO]])  # henüz ekrana basılmadı ama çeviri başladı
        for _ in range(20):
            time.sleep(0.05)
            if (r := self.send(ses, HELLO, instant_sub=False)) != "SAME":
                break
        self.assertEqual(r, "TR:" + HELLO)

    def test_paid_service_is_not_asked_for_growing_text(self):
        self.srv.cfg.tr_engine, self.srv.cfg.tr_keys = "deepl", {"deepl": "k"}
        self.srv.translator.prefetch = mock.Mock()
        ses = bs.StreamSession()
        for t in ("The gate", "The gate is now", "The gate is now open", GATE, GATE):
            self.send(ses, t, instant_sub=False)
        self.srv.translator.prefetch.assert_not_called()

    # ── TCP yardımcıları ──
    def listen(self):
        ls = socket.socket()
        ls.bind(("127.0.0.1", 0))
        ls.listen(5)
        self.addCleanup(ls.close)

        def loop():
            while True:
                try:
                    c, a = ls.accept()
                except OSError:
                    return
                threading.Thread(target=self.srv._handle_tcp_v2_client, args=(c, a), daemon=True).start()
        threading.Thread(target=loop, daemon=True).start()
        return ls.getsockname()[1]

    @staticmethod
    def tx(c, text, flags=STREAM):
        j = frame(text)
        c.sendall(struct.pack("<4sB4sI", b"TXB2", flags, b"TR\0\0", len(j)) + j)

    @staticmethod
    def rx(c):
        def exact(n):
            b = b""
            while len(b) < n:
                part = c.recv(n - len(b))
                if not part:
                    raise ConnectionError
                b += part
            return b
        _m, status, _o, _t, count = struct.unpack("<4sBHHH", exact(11))
        out = []
        if status == 1:
            for _ in range(count):
                ls, lt = struct.unpack("<HH", exact(20)[16:])
                exact(ls)
                out.append(exact(lt).decode("utf-8"))
        elif status == 3:
            exact(count)
        return ("SAME", "|".join(out), "CLEAR", "ERROR")[status]

    # ── senkron ──
    def test_lost_response_is_resent_after_reconnect(self):
        port = self.listen()
        a = socket.create_connection(("127.0.0.1", port), 5)
        self.tx(a, HELLO)
        self.assertEqual(self.rx(a), "TR:" + HELLO)
        self.text, self.delay = GATE, 0.4
        self.tx(a, GATE)
        time.sleep(0.1)
        a.close()  # yanıt okunmadan bağlantı koptu
        time.sleep(0.6)
        self.delay = 0.0
        b = socket.create_connection(("127.0.0.1", port), 5)
        self.addCleanup(b.close)
        self.tx(b, GATE)  # RESET bayrağı olmadan bile tam durum gelmeli
        self.assertEqual(self.rx(b), "TR:" + GATE)
        self.tx(b, GATE)
        self.assertEqual(self.rx(b), "SAME")

    def test_new_connection_on_empty_screen_clears_ghost_boxes(self):
        ses = bs.StreamSession()
        self.assertEqual(self.send(ses, ""), "CLEAR")
        self.assertEqual(self.send(ses, ""), "SAME")

    def test_reset_resends_everything(self):
        ses = bs.StreamSession()
        self.send(ses, HELLO)
        self.assertEqual(self.send(ses, HELLO), "SAME")
        self.assertEqual(self.send(ses, HELLO, reset=True), "TR:" + HELLO)

    def test_typewriter_first_answer_is_clear_not_same(self):
        ses = bs.StreamSession()
        self.assertEqual(self.send(ses, HELLO, instant_sub=False), "CLEAR")
        for _ in range(20):
            time.sleep(0.05)
            r = self.send(ses, HELLO, instant_sub=False)
            if r != "SAME":
                break
        self.assertEqual(r, "TR:" + HELLO)

    def _typed_dialog(self, ses, pause, instant=False):
        """Virgülde `pause` saniye duraksayan, harf harf yazılan diyalog. Dönüş: ekrana gelen çeviriler ve yazı bittikten sonra geçen süre."""
        first, whole = "The gate is now open,", "The gate is now open, hurry before it closes."
        shown, end = [], 0.0
        steps = [(first[:n], .06) for n in range(8, len(first), 4)] + [(first, .06)] * max(1, round(pause / .06))
        steps += [(whole[:n], .06) for n in range(len(first) + 4, len(whole), 4)] + [(whole, .05)] * 60
        for text, wait in steps:
            r = self.send(ses, text, instant_sub=instant)
            if text == whole and not end:
                end = time.monotonic()
            if r not in ("SAME", "CLEAR") and (not shown or shown[-1] != r):
                shown.append(r)
            if r == "TR:" + whole:
                return shown, time.monotonic() - end
            time.sleep(wait)
        self.fail(f"çeviri gelmedi: {shown}")

    def test_typed_text_is_translated_once_after_the_pause_is_learned(self):
        ses = bs.StreamSession()
        self._typed_dialog(ses, 0.8)
        for _ in range(2):
            self.send(ses, "", instant_sub=False)
            shown, took = self._typed_dialog(ses, 0.8)
        self.assertEqual(len(shown), 1, shown)
        self.assertLess(took, 2.0)

    def test_text_that_appears_at_once_never_waits_for_the_learned_pause(self):
        ses = bs.StreamSession()
        ses.pace.paused(1.4)
        start = time.monotonic()
        while (r := self.send(ses, HELLO, instant_sub=False)) in ("SAME", "CLEAR") and time.monotonic() - start < 3:
            time.sleep(0.03)
        self.assertEqual(r, "TR:" + HELLO)
        self.assertLess(time.monotonic() - start, 0.7)

    def test_two_consoles_do_not_share_state(self):
        a, b = bs.StreamSession(), bs.StreamSession()
        self.assertEqual(self.send(a, HELLO), "TR:" + HELLO)
        self.assertEqual(self.send(b, GATE), "TR:" + GATE)
        self.assertEqual(self.send(a, HELLO), "SAME")
        self.assertEqual(self.send(b, GATE), "SAME")

    def test_language_change_retranslates(self):
        ses = bs.StreamSession()
        self.send(ses, HELLO)
        r = self.srv.process_image(frame(HELLO), "de", "stream", session=ses, instant_sub=True)
        self.assertEqual(kind(r), "TR:" + HELLO)

    # ── titreme ──
    def feed(self, ses, reads, shake=0, instant=True, wait=0.0):
        """Her kare için okunan satırları [(x, y, w, h, yazı, puan)] verir; dönüş: her kareden sonra Switch'in ekranı."""
        screen, seen = getattr(ses, "screen", ()), []
        for n, lines in enumerate(reads):
            self.srv.rapid_ocr.recognize_auto = lambda *_a, rows=lines, **_k: (
                True, [dict(zip(("x", "y", "w", "h", "text", "score"), r + (1.0,) * (6 - len(r)))) for r in rows], "")
            im = Image.new("RGB", (1280, 720), (60 + (n % 2) * shake,) * 3)  # arka plan kıpırtısı
            b = io.BytesIO()
            im.save(b, "JPEG", quality=90)
            r = self.srv.process_image(b.getvalue(), "tr", "stream", session=ses, transport="TCP V2",
                                       instant_sub=instant, advance_hint=True)
            if not r.get("same_text"):
                screen = tuple(x["src"] for x in r.get("boxes", []))
            seen.append(screen)
            time.sleep(wait)
        ses.screen = screen
        return seen

    L1, L2 = "I have been waiting for you at", "the old bridge since sunrise."
    WHOLE = (.2, .78, .5, .09, L1 + " " + L2)

    def test_unsteady_reading_does_not_blink(self):
        half = (.2, .78, .5, .04, self.L1)
        apart = [(.2, .78, .5, .04, self.L1.upper()), (.2, .83, .5, .04, self.L2.upper())]
        misread = self.WHOLE[:4] + (self.WHOLE[4].replace("waiting", "walt1ng").replace("sunrise", "sunr1se"),)
        for name, odd in {"bir kare okunamadı": [], "bir satırı atlandı": [half], "harfleri farklı okundu": [misread],
                          "ikiye bölündü": apart}.items():
            for shake in (0, 6):
                seen = self.feed(bs.StreamSession(), [[self.WHOLE], odd, [self.WHOLE], odd, [self.WHOLE]], shake)
                self.assertEqual(len(set(seen)), 1, (name, shake, seen))
                self.assertEqual(len(seen[0]), 1, name)

    def test_two_boxes_read_as_one_stay_two(self):
        self.srv.cfg.merge_lines = False
        two = [(.2, .70, .5, .04, self.L1), (.2, .76, .5, .04, self.L2)]
        seen = self.feed(bs.StreamSession(), [two, [(.2, .70, .5, .10, self.L1 + " " + self.L2)], two], 6)
        self.assertEqual(set(seen), {(self.L1, self.L2)})

    def test_noise_next_to_text_never_shows(self):
        ses, noise = bs.StreamSession(), [("IIII", 1.0), ("Wmn vYx oK", .5), ("Eo", 1.0), ("iIl Tj wW", .55)]
        for instant in (True, False):
            reads = [[self.WHOLE, (.75, .6, .08, .05) + noise[i % 4]] if i % 3 else [self.WHOLE] for i in range(16)]
            seen = self.feed(ses, reads, 6, instant, .03)
            self.assertLessEqual({t for s in seen for t in s}, {self.WHOLE[4]}, seen)

    def test_short_menu_word_still_shows(self):
        seen = self.feed(bs.StreamSession(), [[(.4, .4, .05, .05, "Yes")]] * 16, 0, False, .06)
        self.assertEqual(seen[-1], ("Yes",))

    def test_text_that_returns_is_shown_again_at_once(self):
        ses, whole = bs.StreamSession(), (self.WHOLE[4],)
        self.assertTrue(self.feed(ses, [[self.WHOLE]] * 12, 0, False, .05)[-1] == whole)
        seen = self.feed(ses, [[self.WHOLE], [], [], [self.WHOLE]], 90, False)  # ekran karardı ve geri geldi
        self.assertTrue(seen == [whole, (), (), whole], seen)

    def test_changed_and_removed_text_still_clears_at_once(self):
        ses = bs.StreamSession()
        self.assertEqual(self.send(ses, HELLO), "TR:" + HELLO)
        self.assertEqual(self.send(ses, ""), "CLEAR")
        self.assertEqual(self.feed(bs.StreamSession(), [[self.WHOLE], [(.2, .78, .5, .04, GATE)]], 6)[-1], (GATE,))

    # ── hatalar ──
    def test_translation_error_is_retried_on_same_frame(self):
        for inst in (True, False):
            ses, got = bs.StreamSession(), []
            self.fail = True
            for _ in range(14):
                got.append(self.send(ses, HELLO, instant_sub=inst))
                if got[-1] == "ERROR":
                    self.fail = False
                if got[-1].startswith("TR:"):
                    break
                time.sleep(0.06)
            self.assertIn("ERROR", got)
            self.assertEqual(got[-1], "TR:" + HELLO)
            self.assertEqual(got[-2], "ERROR")

    def test_ocr_error_is_retried_on_same_frame(self):
        ses, good = bs.StreamSession(), self.srv.rapid_ocr.recognize_auto
        self.srv.rapid_ocr.recognize_auto = lambda *_: (False, [], "ocr")
        self.assertEqual(self.send(ses, HELLO), "ERROR")
        self.srv.rapid_ocr.recognize_auto = good
        self.assertEqual(self.send(ses, HELLO), "TR:" + HELLO)

    def test_crash_answers_error_instead_of_dropping_connection(self):
        port = self.listen()
        self.srv.rapid_ocr.recognize_auto = lambda *_: 1 / 0
        with socket.create_connection(("127.0.0.1", port), 5) as c:
            self.tx(c, HELLO)
            self.assertEqual(self.rx(c), "ERROR")

    # ── protokol ──
    def test_encoder_limits(self):
        box = {"x": 0, "y": 0, "w": .1, "h": .1, "src": "a", "tr": "ş" * 3000}
        raw = self.srv._encode_tcp_v2_response({"ok": True, "boxes": [box] * 300})
        self.assertEqual(struct.unpack("<H", raw[9:11])[0], 256)
        n = struct.unpack("<H", raw[11 + 18:11 + 20])[0]
        self.assertLessEqual(n, 2048)
        self.assertEqual(raw[11 + 20 + 1:11 + 20 + 1 + n].decode("utf-8"), "ş" * 1024)
        self.assertEqual(len(raw), 11 + 256 * (20 + 1 + n))
        self.assertEqual(bs.utf8_prefix("a" + "ş" * 5, 4).decode("utf-8"), "aş")

    def test_http_fallback_stream(self):
        with socket.socket() as t:
            t.bind(("127.0.0.1", 0))
            self.srv.cfg.port = t.getsockname()[1]
        self.srv._prewarm_translator = lambda: None
        self.srv.start()

        def post(extra=""):
            url = f"http://127.0.0.1:{self.srv.cfg.port}/translate?dst=tr&mode=stream&instant=1{extra}"
            with urllib.request.urlopen(urllib.request.Request(url, data=frame(HELLO)), timeout=5) as r:
                return kind(json.loads(r.read()))
        self.assertEqual([post(), post(), post("&reset=1")], ["TR:" + HELLO, "SAME", "TR:" + HELLO])

    def test_only_lan_clients(self):
        self.assertTrue(all(map(bs.is_lan_client, ("192.168.1.5", "10.0.0.2", "127.0.0.1", "172.20.1.1"))))
        self.assertFalse(any(map(bs.is_lan_client, ("8.8.8.8", "x"))))


class NamesAndConfig(unittest.TestCase):
    def setUp(self):
        self.t, self.g, self.sent = bs.TranslatorEngine(), bs.ProperNounGuard(), []

        def fake(texts, *_a):
            self.sent += texts
            return ["<" + x + ">" for x in texts]
        self.t._run_google_free = fake

    def tr(self, *lines):
        ok, out, err = self.t.translate_lines(list(lines), "tr", "google_free", "", noun_guard=self.g)
        self.assertTrue(ok, err)
        return out

    def test_common_words_reach_translator_by_default(self):
        lines = ["Find the Key to open the Gate.", "He went to the Kitchen.", "Royal Palace"]
        self.tr(*lines)
        self.assertEqual(self.sent, lines)
        self.assertFalse(bs.BridgeConfig().auto_name_guard)

    def test_user_names_are_kept(self):
        self.g.set_user_names("Link, Bancho Sushi")
        self.assertEqual(self.tr("Link", "Talk to Link at Bancho Sushi.", "Open the link."),
                         ["Link", "<Talk to Link at Bancho Sushi.>", "<Open the link.>"])
        self.assertNotIn("Link", " ".join(self.sent))

    def test_missing_lines_are_an_error(self):
        self.t._run_google_free = lambda texts, *_a: texts[:1]
        self.assertFalse(self.t.translate_lines(["a b", "c d"], "tr", "google_free", "")[0])

    def test_api_key_per_provider(self):
        c = bs.BridgeConfig()
        c.load_dict({"tr_engine": "gemini_ai", "tr_key": "abc:fx"})  # eski dosya: DeepL anahtarı Gemini'ye gitmesin
        self.assertEqual((c.tr_key, c.tr_keys), ("", {"deepl": "abc:fx"}))
        c.tr_engine = "deepl"
        d = bs.BridgeConfig()
        d.load_dict(json.loads(json.dumps(c.to_dict())))
        self.assertEqual(d.tr_key, "abc:fx")

    def test_replaced_text_drops_old_box_immediately(self):
        a = {"x": .2, "y": .7, "w": .4, "h": .05}
        self.assertTrue(bs.BridgeServer._overlaps(a, dict(a, y=.72)))
        self.assertFalse(bs.BridgeServer._overlaps(a, dict(a, y=.76)))

    def test_start_does_not_look_up_host_name(self):
        srv = bs.BridgeServer(bs.BridgeConfig())
        srv.cfg.port = 28921
        self.addCleanup(srv.stop)
        with mock.patch("socket.getfqdn", side_effect=AssertionError("ad sorgusu")), \
                mock.patch("socket.gethostbyaddr", side_effect=AssertionError("ad sorgusu")):
            srv.start()
        with urllib.request.urlopen("http://127.0.0.1:28921/ping", timeout=5) as r:
            self.assertTrue(json.load(r)["ok"])

    def test_second_copy_reports_busy_port(self):
        one = bs.BridgeServer(bs.BridgeConfig())
        one.cfg.port = 28911
        one.start()
        self.addCleanup(one.stop)
        two = bs.BridgeServer(bs.BridgeConfig())
        two.PORT_WAIT_S = 0.0
        self.addCleanup(two.stop)
        for port in (28911, 28909):  # HTTP kapısı dolu / yalnızca TCP kapısı dolu
            two.cfg.port = port
            with self.assertRaisesRegex(RuntimeError, "28911"):
                two.start()


class FakeAi(http.server.BaseHTTPRequestHandler):
    """OpenAI / Anthropic / Gemini biçimlerini taklit eden yerel sunucu."""
    protocol_version = "HTTP/1.1"
    seen, models, reject_extra = [], [], False

    def log_message(self, *_a):
        pass

    def _send(self, code, obj):
        raw = json.dumps(obj).encode()
        self.send_response(code)
        self.send_header("Content-Length", str(len(raw)))
        self.end_headers()
        self.wfile.write(raw)

    def do_GET(self):
        self._send(200, {"data": [{"id": m} for m in self.models], "models": [{"name": "models/" + m} for m in self.models]})

    def do_POST(self):
        body = json.loads(self.rfile.read(int(self.headers["Content-Length"])))
        FakeAi.seen.append((self.path, dict(self.headers), body))
        if self.path.startswith("/translate"):
            return self._send(200, [{"translations": [{"text": "TR:" + x["Text"]}]} for x in body])
        gem = ":generateContent" in self.path
        model = self.path.split("/models/")[1].split(":")[0] if gem else body["model"]
        if model not in self.models:
            return self._send(404, {"error": {"message": f"model {model} not found"}})
        if self.reject_extra and ("thinking" in body or "reasoning_effort" in body):
            return self._send(400, {"error": {"message": "Unknown parameter: reasoning_effort"}})
        user = body["contents"][0]["parts"][0]["text"] if gem else body["messages"][-1]["content"]
        lines = json.loads(user[user.rindex("["):] if "\n\n" in user else user)
        ans = "```json\n" + json.dumps(["TR:" + x for x in lines]) + "\n```"
        if gem:
            return self._send(200, {"candidates": [{"content": {"parts": [{"text": ans}]}}]})
        if self.path.endswith("/messages"):
            return self._send(200, {"content": [{"type": "text", "text": ans}]})
        self._send(200, {"choices": [{"message": {"content": ans}}]})


class CloudEngines(unittest.TestCase):
    def setUp(self):
        FakeAi.seen, FakeAi.models, FakeAi.reject_extra = [], [], False
        self.http = http.server.ThreadingHTTPServer(("127.0.0.1", 0), FakeAi)
        self.http.daemon_threads = True
        threading.Thread(target=self.http.serve_forever, daemon=True).start()
        self.addCleanup(self.http.server_close)
        self.addCleanup(self.http.shutdown)
        self.base = f"http://127.0.0.1:{self.http.server_port}"
        old = dict(ce.AI_PROVIDERS)
        self.addCleanup(ce.AI_PROVIDERS.update, old)
        for k, p in old.items():
            if p.base:
                ce.AI_PROVIDERS[k] = p._replace(base=self.base)

    def test_every_provider_translates(self):
        for name, p in list(ce.AI_PROVIDERS.items()):
            FakeAi.models = list(p.models) or ["llama3"]
            tr = bs.TranslatorEngine()
            ok, out, err = tr.translate_lines(["Hello", "New [Game]"], "tr", name, "k1", opts={"url": self.base + "/v1"})
            self.assertEqual((ok, out), (True, ["TR:Hello", "TR:New [Game]"]), (name, err))
            h = {k.lower(): v for k, v in FakeAi.seen[-1][1].items()}
            self.assertIn("k1", " ".join(h.get(x, "") for x in ("authorization", "x-api-key", "x-goog-api-key")), name)
            self.assertNotIn("k1", FakeAi.seen[-1][0])  # anahtar adrese yazılmaz

    def test_retired_model_is_replaced_once(self):
        FakeAi.models = ["gpt-7-luna", "gpt-6.5-luna", "whisper-1"]
        ai = ce.AiTranslator()
        self.assertEqual(ai.translate_batch("openai", ["a"], "tr", "k"), ["TR:a"])
        self.assertEqual(ai.translate_batch("openai", ["b"], "tr", "k"), ["TR:b"])
        self.assertEqual([s[2]["model"] for s in FakeAi.seen], ["gpt-6-luna", "gpt-7-luna", "gpt-7-luna"])

    def test_user_model_is_never_swapped(self):
        FakeAi.models = ["gpt-6-luna"]
        with self.assertRaisesRegex(RuntimeError, "my-model"):
            ce.AiTranslator().translate_batch("openai", ["a"], "tr", "k", model="my-model")

    def test_unsupported_parameter_is_dropped(self):
        FakeAi.models, FakeAi.reject_extra = ["gpt-6-luna"], True
        self.assertEqual(ce.AiTranslator().translate_batch("openai", ["a"], "tr", "k"), ["TR:a"])

    def test_key_is_not_sent_over_plain_http_to_internet(self):
        with self.assertRaisesRegex(RuntimeError, "https"):
            ce.AiTranslator().translate_batch("custom_ai", ["a"], "tr", "k", url="http://example.com/v1")

    def test_answer_parsing(self):
        self.assertEqual(ce.parse_ai_array('<think>[1]</think>Sure: ["a [x]", "b"]', 2), ["a [x]", "b"])
        self.assertEqual(ce.parse_ai_array("Merhaba", 1), ["Merhaba"])
        for bad in ('["a"]', "", "{}"):
            self.assertRaises(RuntimeError, ce.parse_ai_array, bad, 2)

    def test_azure_read_shape(self):
        d = {"metadata": {"width": 1000, "height": 500}, "readResult": {"blocks": [{"lines": [
            {"text": "Hi", "boundingPolygon": [{"x": 100, "y": 50}, {"x": 300, "y": 50}, {"x": 300, "y": 100}, {"x": 100, "y": 100}]}]}]}}
        self.assertEqual(ce.parse_azure_read(d), [{"text": "Hi", "x": .1, "y": .1, "w": .2, "h": .1}])
        self.assertEqual((ce.azure_lang("zh-TW"), ce.azure_lang("tr")), ("zh-Hant", "tr"))


class FakeHub(http.server.BaseHTTPRequestHandler):
    data, cut, asked = {}, 0, []

    def log_message(self, *_a):
        pass

    def do_GET(self):
        body = self.data[self.path.rsplit("/", 1)[1]]
        start = int(self.headers.get("Range", "bytes=0-")[6:-1])
        FakeHub.asked.append((self.path.rsplit("/", 1)[1], start))
        self.send_response(206 if start else 200)
        self.send_header("Content-Length", str(len(body) - start))
        self.end_headers()
        self.wfile.write(body[start:start + self.cut] if self.cut else body[start:])


class Models(unittest.TestCase):
    def setUp(self):
        FakeHub.data = {"config.json": b"{}", "model.bin": bytes(range(256)) * 4096}
        FakeHub.cut, FakeHub.asked = 0, []
        hub = http.server.ThreadingHTTPServer(("127.0.0.1", 0), FakeHub)
        threading.Thread(target=hub.serve_forever, daemon=True).start()
        self.addCleanup(hub.server_close)
        self.addCleanup(hub.shutdown)
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        for target, name, val in ((ms, "HF_BASE", f"http://127.0.0.1:{hub.server_port}"),
                                  (ms, "model_roots", lambda: [ms.user_models_root()])):
            p = mock.patch.object(target, name, val)
            p.start()
            self.addCleanup(p.stop)
        p = mock.patch.dict(os.environ, LOCALAPPDATA=self.tmp.name)
        p.start()
        self.addCleanup(p.stop)
        big = FakeHub.data["model.bin"]
        self.spec = ms.ModelSpec("m", "M", "a/b", "rev", (
            ms.ModelFile("config.json", 2), ms.ModelFile("model.bin", len(big), hashlib.sha256(big).hexdigest())))

    def test_download_without_console(self):
        seen = []
        with mock.patch.object(sys, "stderr", None), mock.patch.object(sys, "stdout", None):
            res = ms.download_model(self.spec, lambda d, t: seen.append((d, t)))
        self.assertEqual(res, (True, ""))
        self.assertEqual(seen[-1], (self.spec.size, self.spec.size))
        self.assertTrue(ms.find_model(self.spec))

    def test_broken_download_resumes(self):
        FakeHub.cut = 700_000
        ok, err = ms.download_model(self.spec)
        self.assertFalse(ok)
        self.assertTrue(err)
        self.assertEqual(ms.find_model(self.spec), "")
        FakeHub.cut = 0
        self.assertEqual(ms.download_model(self.spec), (True, ""))
        self.assertEqual(FakeHub.asked[-1], ("model.bin", 700_000))

    def test_pause_and_corrupt_file(self):
        self.assertEqual(ms.download_model(self.spec, should_stop=lambda: True), (False, ""))
        good = FakeHub.data["model.bin"]
        FakeHub.data = dict(FakeHub.data, **{"model.bin": b"x" * len(good)})
        ok, err = ms.download_model(self.spec)
        self.assertFalse(ok)
        self.assertIn("damaged", err)
        self.assertEqual(ms.find_model(self.spec), "")
        FakeHub.data = dict(FakeHub.data, **{"model.bin": good})
        self.assertEqual(ms.download_model(self.spec), (True, ""))


class FastOcr(unittest.TestCase):
    def test_detector_input_is_identical(self):
        import numpy as np
        from rapidocr.ch_ppocr_det.utils import DetPreProcess
        base = DetPreProcess(960, "max", [0.485, 0.456, 0.406], [0.229, 0.224, 0.225])
        img = np.random.default_rng(1).integers(0, 256, (720, 1280, 3), np.uint8)
        self.assertLess(float(np.abs(base(img) - le._FastDetInput(base)(img)).max()), 1e-5)

    def test_line_is_padded_to_ready_width(self):
        import numpy as np
        base = mock.MagicMock(return_value="asıl")
        rec = le._FixedWidthRec(base)
        rec._run = lambda ses, x: (ses, x.shape[3], float(x[..., 400:].sum()))
        line = np.ones((1, 3, 48, 400), np.float32)
        self.assertEqual(rec(line), "asıl")  # sabit oturum henüz hazır değil
        rec._ready = {480: "s480"}
        self.assertEqual(rec(line), ("s480", 480, 0.0))
        self.assertEqual(rec(np.ones((1, 3, 48, 2500), np.float32)), "asıl")

    def test_sessions_are_opened_between_frames(self):
        """DirectML aynı anda iki iş alınca program çöker."""
        locked = []

        def session(*_a, **_k):
            locked.append(le._OCR_LOCK.locked())
            return mock.MagicMock()

        base = mock.MagicMock()
        base.session.get_inputs.return_value = [mock.MagicMock(shape=[1, 3, 48, 320])]
        rec = le._FixedWidthRec(base)
        with mock.patch("onnxruntime.InferenceSession", session):
            rec.build()
        self.assertEqual(locked, [True] * len(rec.WIDTHS))
        self.assertEqual(sorted(rec._ready), list(rec.WIDTHS))
        self.assertIs(le.RapidOcrEngine()._lock, le._OCR_LOCK)


class RemoteSettings(unittest.TestCase):
    STATE = {"translate_mode": "region", "quick_hotkey": "l3_r3", "overlay_style": "cinema", "overlay_box_color": "black",
             "dst_lang": "tr", "ui_lang": "zh-tw"}

    def setUp(self):
        self.addCleanup(i18n.set_language, i18n.current())

    def test_change_reaches_overlay_until_acknowledged(self):
        srv = bs.BridgeServer(bs.BridgeConfig())
        self.addCleanup(srv.stop)
        with socket.socket() as t:
            t.bind(("127.0.0.1", 0))
            srv.cfg.port = t.getsockname()[1]
        srv._prewarm_translator = lambda: None
        srv.start()

        def post(ack, ctype="application/json", settings=self.STATE):
            req = urllib.request.Request(f"http://127.0.0.1:{srv.cfg.port}/settings",
                                         json.dumps({"ack": ack, "settings": settings}).encode(), {"Content-Type": ctype})
            return json.load(urllib.request.urlopen(req, timeout=5))

        self.assertEqual(post(0), {"ok": True, "seq": 0, "set": {}})
        self.assertEqual(srv.cfg.switch.value("ui_lang"), "zh-tw")
        self.assertTrue(srv.cfg.switch.set("overlay_box_color", "navy"))
        r = post(0)
        self.assertEqual(r["set"], {"overlay_box_color": "navy", "overlay_style": "classic"})
        self.assertEqual(post(0)["set"], r["set"])  # yanıt kaybolduysa yeniden gider
        self.assertEqual(post(r["seq"], settings={**self.STATE, **r["set"]})["set"], {})
        self.assertEqual(srv.cfg.switch.value("overlay_box_color"), "navy")
        for bad in (lambda: post(0, "text/plain"), lambda: post(0, settings=[])):
            with self.assertRaises(urllib.error.HTTPError):
                bad()

    def test_api_keys_go_only_to_the_screen_with_the_code(self):
        def ask(sw, code="", ack=0):
            return sw.exchange({"ack": 0, "settings": {}, "keys": {"deepl_api_key": True}, "key_ack": ack, **({"code": code} if code else {})})[0]
        new = {"deepl_api_key": "-", "ocr_api_key": " K8abc ", "evil": "x"}
        sw = sset.SwitchSettings()
        note = lambda: sw.keys_state()["note"]  # noqa: E731
        ask(sw)
        sw.send_keys("123456", new)
        self.assertEqual(note(), "closed")
        self.assertIn(["deepl_api_key", "DeepL", True], sw.keys_state()["items"])
        ask(sw, "123456")
        for code, values, want in (("654321", new, "wrong"), ("", new, "wrong"), ("123456", {"ocr_api_key": "a b"}, "invalid"), ("123456", new, "sending")):
            sw.send_keys(code, values)
            self.assertEqual(note(), want)
        self.assertNotIn("K8abc", json.dumps([sw.to_dict(), sw.keys_state()]))  # ne diske ne pencereye
        self.assertNotIn("keys", ask(sw, "111111"))  # başka bir cihaz
        self.assertNotIn("keys", ask(sw, "123456"))
        sw.send_keys("123456", new)
        r = ask(sw, "123456")
        self.assertEqual(r["keys"], {"deepl_api_key": "", "ocr_api_key": "K8abc"})
        self.assertNotIn("keys", ask(sw, "123456", r["key_seq"]))
        self.assertEqual((note(), sw.keys_state()["saves"]), ("saved", 1))

    def test_waiting_change_survives_restart_and_bad_values_do_not(self):
        a, b = sset.SwitchSettings(), sset.SwitchSettings()
        a.exchange({"ack": 0, "settings": {**self.STATE, "dst_lang": "x; DROP"}})
        self.assertEqual(a.value("dst_lang"), "")
        for k, v in (("overlay_opacity", "5"), ("translate_mode", "yok"), ("bridge_url", "http://x"), ("ui_lang", "xx")):
            self.assertFalse(a.set(k, v), k)
        self.assertFalse(a.set("overlay_dual", "yes"))
        self.assertTrue(a.set("overlay_dual", "on"))  # orijinal + çeviri altlı üstlü
        self.assertIn("overlay_dual", [k for _, items in sset.groups() for k, _ in items])
        self.assertEqual([v for v, _ in sset.options("overlay_dual", "off")], ["off", "on"])
        self.assertTrue(a.set("overlay_opacity", "70"))
        b.load_dict(json.loads(json.dumps(a.to_dict())))
        self.assertEqual(b.value("overlay_opacity"), "70")
        self.assertIn("overlay_opacity", b.exchange({"ack": 0, "settings": self.STATE})[0]["set"])

    def test_new_install_starts_in_english_with_turkish_first(self):
        self.assertEqual(bs.BridgeConfig().ui_lang, "en")
        self.assertEqual([c for c, _ in i18n.LANGUAGES[:2]], ["tr", "en"])
        old = bs.BridgeConfig()
        old.load_dict({"port": 8765})  # dil ayarı olmayan eski kurulum: sistem dili
        self.assertEqual(old.ui_lang, "")

    @unittest.skipUnless(sys.platform == "win32", "Windows")
    def test_ui_language_follows_windows(self):
        import ctypes
        for lcid, code in ((0x040D, "en"), (0x0414, "no"), (0x0814, "no"), (0x0464, "tl"), (0x040B, "fi"), (0x0404, "zh-tw"), (0x0441, "en")):
            with unittest.mock.patch.object(ctypes.windll.kernel32, "GetUserDefaultUILanguage", lambda v=lcid: v):
                self.assertEqual(i18n.system_language(), code)

    def test_window_font_follows_the_script(self):
        css = (Path(__file__).resolve().parent.parent / "companion_pc/ui/src/app.css").read_text(encoding="utf-8")
        for code, family in (("ja", "Yu Gothic UI"), ("ko", "Malgun Gothic"), ("zh", "Microsoft YaHei UI"),
                             ("zh-tw", "Microsoft JhengHei UI"), ("th", "Leelawadee UI"), ("hi", "Nirmala UI")):
            self.assertIn(f':root:lang({code}) {{ --script-font: "{family}";', css)

    def test_no_direction_marks_reach_the_switch(self):
        for code in ("ar", "fa"):
            i18n.set_language(code)
            self.assertNotIn("\u202b", i18n.T("Switch settings"))
        i18n.set_language("en")

    def test_window_requests_change_only_their_own_setting(self):
        import app_gui
        with tempfile.TemporaryDirectory() as home, unittest.mock.patch.dict(os.environ, {"LOCALAPPDATA": home}):
            app = app_gui.App()
            app.set_tr("api", "deepl")
            app.set_field("tr_key", "deepl", " k1 ")
            app.set_tr("api", "custom_ai")
            app.set_field("tr_key", "deepl", "k2")  # gecikmiş kayıt: seçili sağlayıcınınkini ezmemeli
            app.set_field("tr_extra", "custom_ai", "http://localhost:1/v1")
            app.set_field("tr_model", "custom_ai", "m")
            app.set_field("tr_key", "yok", "x")
            app.set_tr("api", "yok")
            app.set_ocr("api", "azure_vision")
            app.set_field("ocr_key", "azure_vision", "o")
            app.set_ocr("auto", "azure_vision")
            state = json.loads(json.dumps(app.snapshot()))["state"]
            self.assertEqual((state["tr"]["provider"], state["tr"]["key"], state["tr"]["extra"], state["tr"]["model"]),
                             ("custom_ai", "", "http://localhost:1/v1", "m"))
            self.assertEqual((state["ocr"]["group"], state["ocr"]["key"]), ("auto", "o"))
            again = app_gui.App()  # dosyadan
            self.assertEqual(again.cfg.tr_keys, {"deepl": "k2"})
            self.assertEqual((again.cfg.tr_engine, again.cfg.ocr_engine, again.cfg.azure_vision_key), ("custom_ai", "auto", "o"))
            i18n.set_language("en")

    def test_lost_switch_goes_back_to_waiting(self):
        import app_gui
        with tempfile.TemporaryDirectory() as home, unittest.mock.patch.dict(os.environ, {"LOCALAPPDATA": home}):
            app, got = app_gui.App(), []
            app.push = got.append
            app.on_event({"type": "ping"})
            app._seen_at = time.monotonic() - 1000
            t = threading.Thread(target=app.push_loop, daemon=True)
            t.start()
            t.join(0.5)
            app._closing = True
            app._wake.set()
            t.join(5)
            self.assertEqual([m["state"]["status"] for m in got if "state" in m][-1], "waiting")

    def test_every_language_is_complete(self):
        for code, _name in i18n.LANGUAGES:
            i18n.set_language(code)
            self.assertEqual(len(i18n.target_languages()), 102, code)
            for _title, rows in sset.groups():
                for key, _label in rows:
                    labels = [lbl for _, lbl in sset.options(key, "")]
                    self.assertEqual(len(labels), len(set(labels)), (code, key, labels))  # menüde ad ile seçilir
            if code != "en":
                self.assertNotEqual(i18n.T("Target Language"), "Target Language", code)


class Updates(unittest.TestCase):
    """Sahte GitHub: sürüm bilgisi + exe."""

    def setUp(self):
        import app_gui
        self.gui = app_gui
        self.addCleanup(i18n.set_language, i18n.current())
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.home = Path(tmp.name)
        FakeHub.cut, FakeHub.asked = 0, []
        hub = http.server.ThreadingHTTPServer(("127.0.0.1", 0), FakeHub)
        threading.Thread(target=hub.serve_forever, daemon=True).start()
        self.addCleanup(hub.server_close)
        self.addCleanup(hub.shutdown)
        self.base = f"http://127.0.0.1:{hub.server_port}/"
        for p in (mock.patch.multiple(updater, LATEST=self.base + "latest", FILES=self.base, RETRY=0.0),
                  mock.patch.dict(os.environ, LOCALAPPDATA=tmp.name)):
            p.start()
            self.addCleanup(p.stop)

    def publish(self, tag, **change):
        body = tag.encode() + os.urandom(3 << 20)
        name = PACKAGE
        asset = {"name": name, "browser_download_url": self.base + name, "size": len(body),
                 "digest": "sha256:" + hashlib.sha256(body).hexdigest(), **change}
        switch = {"name": "TranslateNX_x.zip", "browser_download_url": self.base + "TranslateNX_x.zip", "size": 1}
        FakeHub.data = {name: body, "latest": json.dumps({"tag_name": tag, "assets": [switch, asset]}).encode()}
        return body

    def test_versions(self):
        for new, old, res in (("V2.10.0", "2.9.9", True), ("v2.5", "2.5.0", False), ("2.5.0", "2.5.0", False), ("V2.0.0", "2.5.0", False), ("yok", "2.5.0", False)):
            self.assertEqual(updater.is_newer(new, old), res, new)

    def test_only_the_pc_package_of_this_project_is_offered(self):
        rel = updater.parse_release({"tag_name": "V2.6.0", "assets": [
            {"name": "TranslateNX_2.6.0.zip", "browser_download_url": self.base + "a"},
            {"name": PACKAGE, "browser_download_url": "https://example.com/" + PACKAGE},
            {"name": "TranslateNX_Android.apk", "browser_download_url": self.base + "b"}]})
        self.assertEqual((rel.version, rel.url), ("2.6.0", ""))
        both = {"tag_name": "V2.6.0", "assets": [{"name": n, "browser_download_url": self.base + n} for n in ("TranslateNX_PC.exe", "TranslateNX_Mac.dmg")]}
        self.assertEqual(updater.parse_release(both).name, PACKAGE)

    def test_startup_asks_once_and_settings_can_turn_it_off(self):
        self.publish("V9.1.0")
        app = self.gui.App()
        app.check_update(False)
        u = app.snapshot()["state"]["update"]
        self.assertEqual((u["stage"], u["version"], u["ask"], u["auto"]), ("new", "9.1.0", True, True))
        app.dismiss_update()
        app.set_auto_update(False)
        u = self.gui.App().snapshot()["state"]["update"]
        self.assertEqual((u["auto"], u["ask"]), (False, False))

    def test_silent_check_hides_errors_and_old_releases(self):
        app = self.gui.App()
        self.publish("V2.0.0")
        app.check_update(False)
        self.assertEqual((app._update["stage"], app._update["ask"]), ("latest", False))
        app.UPDATE_RETRY = 0.01
        with mock.patch.object(updater, "latest", side_effect=[(None, "x"), (updater.Release("9.0.0", "u"), "")]):
            app.check_update(False)
        self.assertEqual((app._update["stage"], app._update["ask"]), ("new", True))
        with mock.patch.object(updater, "LATEST", "http://127.0.0.1:9/"):
            app.check_update(False)
            self.assertEqual((app._update["stage"], app._update["error"]), ("", ""))
            app.check_update()
            self.assertTrue(app._update["error"])

    def install(self, app):
        """start_update: gerçek indirme; inen exe'yi çalıştırmak yerine yolunu döndürür."""
        got = []
        with mock.patch.multiple(updater, can_install=lambda: True, start_install=got.append):
            app.start_update()
        return got

    def test_download_then_close_and_clean_up(self):
        body = self.publish("V9.1.0")
        app = self.gui.App()
        closed = []
        app.close_window = lambda: closed.append(1)
        app.check_update()
        package, = self.install(app)
        self.assertEqual((app._update["stage"], app._update["part"], closed), ("installing", 1.0, [1]))
        self.assertEqual(Path(package).read_bytes(), body)
        newer = Path(updater.download_dir(), f"9.2.0_{PACKAGE}.part")
        newer.write_bytes(b"x")
        with mock.patch.object(updater, "can_install", lambda: True):
            updater.clean_up("9.0.0")  # kurulum olmadı: inen paket bir dahaki denemede yeniden inmesin
            self.assertTrue(os.path.exists(package))
            updater.clean_up("9.1.0")
        self.assertEqual(os.listdir(updater.download_dir()), [newer.name])

    def test_cancel_resume_and_damaged_package(self):
        self.publish("V9.1.0")
        app = self.gui.App()
        app.check_update()
        with mock.patch.object(app, "_claim_update", side_effect=lambda s: (app._update.update(stage=s, error=""), app.cancel_update())):
            self.assertEqual(self.install(app), [])
        self.assertEqual((app._update["stage"], app._update["error"]), ("new", ""))
        with mock.patch.object(FakeHub, "do_GET", lambda h: h.send_error(503)):
            self.assertEqual(self.install(app), [])
        self.assertIn("Download failed: HTTP 503", app._update["error"])
        FakeHub.cut = 700_000  # bağlantı sürekli kopuyor: yine de sonuna kadar iner
        self.assertEqual(len(self.install(app)), 1)
        starts = [at for name, at in FakeHub.asked if name != "latest"][1:]  # ilki iptal edilen istek
        self.assertEqual(starts, [700_000 * i for i in range(len(starts))])

        self.publish("V9.2.0", digest="sha256:" + "0" * 64)
        app = self.gui.App()
        app.check_update()
        self.assertEqual(self.install(app), [])
        self.assertIn("damaged", app._update["error"])


FAKE_APP = """using System; using System.IO;
class P { static void Main(string[] a) {
    string app = AppDomain.CurrentDomain.BaseDirectory;
    File.AppendAllText(Path.Combine(app, @"..\\..\\runs.txt"), File.ReadAllText(Path.Combine(app, "_internal/ünlü.txt")) + "|" + string.Join(" ", a) + "\\n");
} }"""


@unittest.skipUnless(sys.platform == "win32", "Windows")
class Launcher(unittest.TestCase):
    """Dağıtılan tek exe: gerçek başlatıcı, içinde hangi sürüm olduğunu runs.txt'ye yazan sahte program."""

    @classmethod
    def setUpClass(cls):
        sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "tools"))
        import pack_pc
        cls.tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.tmp.cleanup)
        root = Path(cls.tmp.name)
        dist = root / "dist"
        (dist / "_internal").mkdir(parents=True)
        (root / "p.cs").write_text(FAKE_APP, encoding="utf-8")
        subprocess.run([str(pack_pc.CSC), "/nologo", "/target:winexe", "/codepage:65001", f"/out:{dist / 'TranslateNX.exe'}", str(root / "p.cs")], check=True)
        cls.exe = {}
        for version in ("1.0.0", "1.1.0"):
            (dist / "_internal/ünlü.txt").write_text(version, encoding="utf-8")
            (dist / f"_internal/only_{version}.txt").write_text("x")
            cls.exe[version] = root / f"{version}.exe"
            with mock.patch("builtins.print"):
                pack_pc.pack(dist, cls.exe[version], version)
            os.remove(dist / f"_internal/only_{version}.txt")

    def setUp(self):
        tmp = tempfile.TemporaryDirectory(ignore_cleanup_errors=True)
        self.addCleanup(tmp.cleanup)
        self.home = Path(tmp.name)
        self.app = self.home / "TranslateNX/app"
        self.mine = self.home / "Masaüstü/Çeviri.exe"  # kullanıcı adını değiştirmiş olabilir
        self.mine.parent.mkdir()
        self.mine.write_bytes(self.exe["1.0.0"].read_bytes())

    def start(self, exe, *args):
        """Dönüş: (çıkış kodu, programın yazdığı satır)"""
        runs = self.home / "runs.txt"
        runs.unlink(missing_ok=True)
        code = subprocess.run([str(exe), *args], env=dict(os.environ, LOCALAPPDATA=str(self.home)), timeout=60).returncode
        end = time.time() + 5
        while time.time() < end and not (runs.exists() and runs.read_text(encoding="utf-8").endswith("\n")):
            time.sleep(0.05)
        time.sleep(0.1)  # sahte program kapansın
        return code, runs.read_text(encoding="utf-8").strip() if runs.exists() else None

    def test_unpacks_once_and_repairs(self):
        self.assertEqual(self.start(self.mine), (0, "1.0.0|"))
        self.assertEqual(sorted(os.listdir(self.mine.parent)), [self.mine.name])  # yanında dosya oluşmaz
        born = os.stat(self.app).st_ctime_ns
        self.assertEqual(self.start(self.mine), (0, "1.0.0|"))
        self.assertEqual(os.stat(self.app).st_ctime_ns, born)
        os.remove(self.app / "_internal/only_1.0.0.txt")
        self.assertEqual(self.start(self.mine), (0, "1.0.0|"))
        self.assertTrue((self.app / "_internal/only_1.0.0.txt").exists())

    def test_update_replaces_app_and_the_users_exe(self):
        self.start(self.mine)
        old = subprocess.Popen([sys.executable, "-c", "import time; time.sleep(1)"])
        self.assertEqual(self.start(self.exe["1.1.0"], "--update", str(old.pid)), (0, "1.1.0|"))
        self.assertIsNotNone(old.poll())  # eski programın kapanmasını bekledi
        self.assertFalse((self.app / "_internal/only_1.0.0.txt").exists())
        self.assertEqual(self.mine.read_bytes(), self.exe["1.1.0"].read_bytes())
        self.assertEqual(sorted(os.listdir(self.mine.parent)), [self.mine.name])
        self.assertEqual(sorted(os.listdir(self.app.parent)), ["app", "launcher.txt"])
        self.assertEqual(self.start(self.exe["1.0.0"]), (0, "1.1.0|"))  # eski exe yeni sürümü geri almaz

    def test_failed_update_keeps_the_old_version(self):
        self.start(self.mine)
        with open(self.app / "_internal/only_1.0.0.txt", "rb"):
            self.assertEqual(self.start(self.exe["1.1.0"], "--update", "0"), (1, "1.0.0|--update-failed"))
        self.assertEqual(self.mine.read_bytes(), self.exe["1.0.0"].read_bytes())
        self.assertEqual(sorted(os.listdir(self.app.parent)), ["app", "launcher.txt"])


@unittest.skipUnless(sys.platform == "darwin", "macOS")
class MacInstall(unittest.TestCase):
    """Gerçek .dmg ile; programı yeniden açan `open` yerine ne istendiğini yazan bir betik konur."""

    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.home = Path(os.path.realpath(tmp.name))
        (self.home / "bin").mkdir()
        fake = self.home / "bin/open"
        fake.write_text(f'#!/bin/sh\necho "$@" > "{self.home}/opened"\n')
        fake.chmod(0o755)
        self.app = self.bundle(self.home / "Uygulamalar ğ", "1.0")
        self.bundle(self.home / "stage", "2.0")
        self.dmg = self.home / "x.dmg"
        subprocess.run(["hdiutil", "create", "-volname", "T", "-srcfolder", str(self.home / "stage"), str(self.dmg)], check=True, capture_output=True)

    @staticmethod
    def bundle(folder, version):
        app = folder / "TranslateNX.app"
        (app / "Contents/MacOS").mkdir(parents=True)
        (app / "Contents/MacOS/TranslateNX").write_text(version)
        return app

    def install(self, before=""):
        """Güncelleyen programın yerine geçen süreç: install'ı çağırıp kapanır."""
        code = f"import sys; sys.path.insert(0, {str(Path(updater.__file__).parent)!r}); sys.executable = {str(self.app / 'Contents/MacOS/TranslateNX')!r}\n" \
               f"import mac; assert mac.can_install(); mac.install({str(self.dmg)!r})\n{before}"
        r = subprocess.run([sys.executable, "-c", code], capture_output=True, text=True, timeout=60,
                           env=dict(os.environ, PATH=f"{self.home / 'bin'}:{os.environ['PATH']}"))
        self.assertEqual(r.returncode, 0, r.stderr)
        opened = self.home / "opened"
        end = time.time() + 10
        while time.time() < end and not (opened.exists() and opened.read_text()):
            time.sleep(0.1)
        return (self.app / "Contents/MacOS/TranslateNX").read_text(), opened.read_text().strip()

    def test_replaces_the_app_after_it_closes(self):
        self.assertEqual(self.install("import time; time.sleep(1); assert open(sys.executable).read() == '1.0'"), ("2.0", str(self.app)))
        import mac
        with mock.patch.object(sys, "executable", str(self.app / "Contents/MacOS/TranslateNX")):
            mac.clean_up()
        self.assertEqual(os.listdir(self.app.parent), ["TranslateNX.app"])

    def test_failure_opens_the_old_version(self):
        self.assertEqual(self.install("import shutil; shutil.rmtree(mac.app_bundle() + '.new')"), ("1.0", f"{self.app} --args --update-failed"))

    def test_running_from_the_disk_image_or_downloads_cannot_update(self):
        import mac
        for path in ("/private/var/folders/x/AppTranslocation/1/d/TranslateNX.app/Contents/MacOS/TranslateNX", "/usr/bin/python3"):
            with mock.patch.object(sys, "executable", path):
                self.assertFalse(mac.can_install())


if __name__ == "__main__":
    unittest.main(verbosity=1)
