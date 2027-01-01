import collections
import ctypes
import json
import multiprocessing
import os
import sys
import threading
import time
import webbrowser
from pathlib import Path

# Pencereli programda konsol yoktur: sys.stderr None kalırsa ilerleme yazan kütüphaneler çöker
for _name in ("stdout", "stderr"):
    if getattr(sys, _name) is None:
        setattr(sys, _name, open(os.devnull, "w", encoding="utf-8"))

import webview

import i18n
import switch_settings
import updater
from cloud_engines import AI_PROVIDERS
from bridge_server import BridgeConfig, BridgeServer, get_local_ip
from i18n import T
from model_store import Paused, error_text
from paths import data_dir

APP_VERSION = "2.5.0"
BACKGROUND = "#0E0F12"  # ui/src/app.css --background ile aynı: sayfa yüklenene kadar pencere beyaz parlamasın


def get_resource_path(*parts: str) -> str:
    return os.path.join(getattr(sys, "_MEIPASS", None) or os.path.dirname(os.path.abspath(__file__)), *parts)


def get_legacy_config_path() -> str:
    """V2.0.0 ayarları exe'nin yanına yazıyordu; kullanıcının exe'sinin yerini başlatıcı bildirir."""
    try:
        with open(os.path.join(os.path.dirname(get_config_path()), "launcher.txt"), encoding="utf-8-sig") as f:
            folder = os.path.dirname(f.read())
    except OSError:
        folder = os.path.dirname(os.path.abspath(__file__))
    return os.path.join(folder, "bridge_config.json")


def get_config_path() -> str:
    """API anahtarları içerir: paylaşılabilen uygulama klasörü yerine kullanıcı profiline yazılır."""
    return data_dir("bridge_config.json")


def api_tr_choices() -> list[tuple[str, str]]:
    return [
        ("deepl", "DeepL"),
        ("google_cloud", "Google Cloud"),
        ("azure", "Microsoft Azure"),
        ("mymemory", f"MyMemory ({T('no key needed')})"),
    ] + [(code, f"{T('Custom')} (OpenAI API)" if code == "custom_ai" else p.label) for code, p in AI_PROVIDERS.items()]


API_OCR_CHOICES = [
    ("google_vision", "Google Vision"),
    ("ocrspace", "OCR.space"),
    ("azure_vision", "Azure Vision"),
]
TR_CODES = {"deepl", "google_cloud", "azure", "mymemory", *AI_PROVIDERS}
OCR_CODES = {c for c, _ in API_OCR_CHOICES}
OCR_KEY_ATTR = {"google_vision": "vision_key", "ocrspace": "ocrspace_key", "azure_vision": "azure_vision_key"}
TR_EXTRA = {"azure": "region", "custom_ai": "url"}  # sağlayıcının ek alanı

MAX_STREAM_ROWS = 150


def keep_full_speed() -> None:
    """Windows arkada kalan pencereyi verimlilik moduna alıp yavaşlatır; oyun oynanırken pencere hep arkadadır."""
    if sys.platform != "win32":
        return
    try:
        class PowerThrottling(ctypes.Structure):
            _fields_ = [("Version", ctypes.c_ulong), ("ControlMask", ctypes.c_ulong), ("StateMask", ctypes.c_ulong)]

        k32 = ctypes.WinDLL("kernel32", use_last_error=True)
        k32.GetCurrentProcess.restype = ctypes.c_void_p
        me = ctypes.c_void_p(k32.GetCurrentProcess())
        k32.SetPriorityClass(me, 0x8000)  # ABOVE_NORMAL
        # Yürütme hızı kısma + zamanlayıcı çözünürlüğünü yok sayma: ikisi de kapalı
        for mask in (0x1 | 0x4, 0x1):
            state = PowerThrottling(1, mask, 0)
            if k32.SetProcessInformation(me, 4, ctypes.byref(state), ctypes.sizeof(state)):
                break
    except Exception:
        pass


class App:
    """Köprünün pencereden bağımsız hâli. Değişiklikler push() ile sayfaya gider."""

    UPDATE_RETRY = 5.0

    def __init__(self) -> None:
        self.cfg = BridgeConfig()
        self._load_config()
        self._enforce_defaults()
        i18n.set_language(self.cfg.ui_lang)
        self.server: BridgeServer | None = None
        self.push = lambda _msg: None
        self._local_ip = get_local_ip()
        self._lock = threading.RLock()
        self._save_lock = threading.Lock()
        self._dirty: set[str] = set()
        self._wake = threading.Event()
        self._closing = False
        self._status = "waiting"  # waiting | connected | error
        self._seen_at = 0.0  # Switch'ten son işaret
        self._gpu = False
        self._feed: collections.deque[dict] = collections.deque(maxlen=MAX_STREAM_ROWS)
        self._row_id = 0
        self._models_running = False
        self._model_text = ""
        self._model_part = 0.0
        self._models = {"available": True, "missing": False, "have": ""}
        self.close_window = lambda: None
        self._release: updater.Release | None = None
        self._update = {"stage": "", "part": 0.0, "error": "", "ask": False}  # stage: checking | latest | new | downloading | installing
        self._update_stop = False
        # API kartı kapalıyken de son seçilen sağlayıcı hatırlanır
        self._tr_api = self.cfg.tr_engine if self.cfg.tr_engine in TR_CODES else "deepl"
        self._ocr_api = self.cfg.ocr_engine if self.cfg.ocr_engine in OCR_CODES else API_OCR_CHOICES[0][0]

    # ── Ayar dosyası ───────────────────────────────────────────────────

    def _enforce_defaults(self) -> None:
        self.cfg.ocr_lang = "auto"
        self.cfg.instant_subtitles = False
        if self.cfg.ocr_engine != "auto" and self.cfg.ocr_engine not in OCR_CODES:
            self.cfg.ocr_engine = "auto"

    def _load_config(self) -> None:
        p = get_config_path()
        if not os.path.exists(p):
            p = get_legacy_config_path()
        if os.path.exists(p):
            try:
                with open(p, "r", encoding="utf-8") as f:
                    self.cfg.load_dict(json.load(f))
            except Exception:
                pass

    def save(self) -> None:
        self._enforce_defaults()
        try:
            path = get_config_path()
            with self._save_lock:
                os.makedirs(os.path.dirname(path), exist_ok=True)
                with open(path + ".tmp", "w", encoding="utf-8") as f:
                    json.dump(self.cfg.to_dict(), f, indent=2, ensure_ascii=False)
                os.replace(path + ".tmp", path)
        except Exception:
            pass

    # ── Sayfaya giden durum ────────────────────────────────────────────

    def changed(self, *parts: str) -> None:
        with self._lock:
            self._dirty.update(parts or ("state",))
        self._wake.set()

    def push_loop(self) -> None:
        """Değişiklikleri toplayıp sayfaya yollar; 2 saniyede bir bağlantının sürüp sürmediğine bakar."""
        online = keys = None
        while not self._closing:
            self._wake.wait(2.0)
            self._wake.clear()
            if self._status == "connected" and time.monotonic() - self._seen_at > self.cfg.switch.lost_after:
                self._status = "waiting"
                self.changed()
            if online != self.cfg.switch.online:
                online = self.cfg.switch.online
                self.changed()
            if keys != self.cfg.switch.keys_state():
                keys = self.cfg.switch.keys_state()
                self.changed()
            with self._lock:
                parts, self._dirty = self._dirty, set()
            if parts:
                self.push(self.snapshot(parts))
                time.sleep(0.04)

    def snapshot(self, parts=("texts", "state", "feed")) -> dict:
        out = {}
        if "texts" in parts:
            out["texts"] = {"lang": i18n.current(), "table": i18n.table()}
        if "state" in parts:
            out["state"] = self._state()
        if "feed" in parts:
            with self._lock:
                out["feed"] = list(self._feed)
        return out

    def _state(self) -> dict:
        cfg, sw = self.cfg, self.cfg.switch
        opts = cfg.tr_opts.get(self._tr_api, {})
        extra = TR_EXTRA.get(self._tr_api, "")
        tr_choices = api_tr_choices()
        dst = sw.value("dst_lang") if sw.known else ""
        return {
            "version": APP_VERSION,
            "status": self._status,
            "address": f"{self._local_ip}:{cfg.port}",
            "gpu": self._gpu,
            "languages": i18n.LANGUAGES,
            "uiLang": cfg.ui_lang,
            "target": dict(switch_settings.target_languages()).get(dst, dst),
            "tr": {
                "group": {"google_free": "free", "offline_ct2": "offline"}.get(cfg.tr_engine, "api" if cfg.tr_engine in TR_CODES else "free"),
                "provider": self._tr_api,
                "choices": tr_choices,
                "key": None if self._tr_api == "mymemory" else cfg.tr_keys.get(self._tr_api, ""),
                "extra": opts.get(extra, "") if extra else None,
                "model": opts.get("model", "") if self._tr_api in AI_PROVIDERS else None,
            },
            "names": cfg.custom_names,
            "ocr": {
                "group": "api" if cfg.ocr_engine in OCR_CODES else "auto",
                "provider": self._ocr_api,
                "choices": API_OCR_CHOICES,
                "key": getattr(cfg, OCR_KEY_ATTR[self._ocr_api]),
                "extra": cfg.azure_vision_endpoint if self._ocr_api == "azure_vision" else None,
            },
            "models": dict(self._models, paused=not cfg.auto_models, part=self._model_part, text=self._model_text),
            "switch": {
                "known": sw.known,
                "online": sw.online,
                "groups": [
                    {"title": title, "items": [
                        {"key": k, "name": name, "value": sw.value(k), "options": switch_settings.options(k, sw.value(k))} for k, name in items]}
                    for title, items in switch_settings.groups()
                ] if sw.known else [],
                "keys": sw.keys_state(),
            },
            "update": dict(self._update, version=self._release.version if self._release else "", mb=self._release.size >> 20 if self._release else 0, auto=cfg.check_updates),
        }

    # ── Sayfadan gelen istekler ────────────────────────────────────────

    def set_tr(self, group: str, provider: str) -> None:
        if provider in TR_CODES:
            self._tr_api = provider
        self.cfg.tr_engine = {"free": "google_free", "offline": "offline_ct2"}.get(group, self._tr_api)
        self._refresh_models()
        self.save()
        self.changed()

    def set_ocr(self, group: str, provider: str) -> None:
        if provider in OCR_CODES:
            self._ocr_api = provider
        self.cfg.ocr_engine = self._ocr_api if group == "api" else "auto"
        self.save()
        self.changed()

    def set_field(self, name: str, provider: str, value: str) -> None:
        """Yazı kutusu. Sağlayıcı kutuyla birlikte gelir: gecikmiş bir kayıt başka sağlayıcının anahtarını ezmesin."""
        value = value.strip()
        if name == "names":
            self.cfg.custom_names = value
        elif name == "tr_key" and provider in TR_CODES:
            self.cfg.tr_keys[provider] = value
        elif name in ("tr_extra", "tr_model") and provider in TR_CODES:
            key = "model" if name == "tr_model" else TR_EXTRA.get(provider)
            if not key:
                return
            opts = dict(self.cfg.tr_opts.get(provider, {}))
            opts.pop(key, None)
            if value:
                opts[key] = value
            if opts:
                self.cfg.tr_opts[provider] = opts
            else:
                self.cfg.tr_opts.pop(provider, None)
        elif name == "ocr_key" and provider in OCR_CODES:
            setattr(self.cfg, OCR_KEY_ATTR[provider], value)
        elif name == "ocr_extra" and provider == "azure_vision":
            self.cfg.azure_vision_endpoint = value
        else:
            return
        self.save()
        self.changed()

    def set_switch(self, key: str, value: str) -> None:
        if self.cfg.switch.set(key, value):
            self.save()
        self.changed()

    def send_switch_keys(self, code: str, values: dict) -> None:
        self.cfg.switch.send_keys(code, values)
        self.changed()

    def set_language(self, code: str) -> None:
        self.cfg.ui_lang = code if code in i18n.CODES else ""
        i18n.set_language(self.cfg.ui_lang)
        self._refresh_models()
        self.save()
        self.changed("texts", "state")

    def toggle_models(self) -> None:
        self.cfg.auto_models = not self.cfg.auto_models
        self.save()
        self._refresh_models()
        self._start_model_download()

    # ── Güncelleme ─────────────────────────────────────────────────────

    def _set_update(self, **values) -> None:
        self._update.update(values)
        self.changed()

    def set_auto_update(self, on: bool) -> None:
        self.cfg.check_updates = on
        self.save()
        self.changed()

    def dismiss_update(self) -> None:
        self._set_update(ask=False)

    def _claim_update(self, stage: str) -> bool:
        """Aynı anda tek iş: denetleme, indirme veya kurma."""
        with self._lock:
            if self._update["stage"] in ("checking", "downloading", "installing"):
                return False
            self._update_stop = False
            self._set_update(stage=stage, part=0.0, error="", ask=False)
            return True

    def check_update(self, by_user: bool = True) -> None:
        """Açılıştaki denetim sessizdir: yalnızca yeni sürüm varsa sorar, hatayı göstermez."""
        if not self._claim_update("checking"):
            return
        rel, err = updater.latest()
        for _ in range(0 if by_user else 3):  # açılışta Wi-Fi henüz bağlanıyor olabilir
            if not err or self._closing:
                break
            time.sleep(self.UPDATE_RETRY)
            rel, err = updater.latest()
        if rel and updater.is_newer(rel.version, APP_VERSION):
            if rel.url:
                self._release = rel
                self._set_update(stage="new", ask=not by_user)
                return
            err = T("No downloadable file in the release")
        self._release = None
        self._set_update(stage="" if err else "latest", error=err if by_user else "")

    def start_update(self) -> None:
        rel = self._release
        if not rel:
            return
        if not updater.can_install():
            webbrowser.open(updater.PAGE)
            return
        if not self._claim_update("downloading"):
            return
        shown = [-1]

        def progress(done: int, size: int) -> None:
            if done * 200 // size != shown[0]:
                shown[0] = done * 200 // size
                self._set_update(part=done / size)

        package = ""
        try:
            package = updater.download(rel, progress, lambda: self._update_stop or self._closing,
                                       self.server.is_busy if self.server else lambda: False)
            self._set_update(stage="installing")
            updater.start_install(package)
        except Paused:
            self._set_update(stage="new")
            return
        except Exception as e:
            self._set_update(stage="new", error=f"{T('Could not install the update' if package else 'Download failed')}: {error_text(e)}")
            return
        self.close_window()

    def cancel_update(self) -> None:
        self._update_stop = True

    def clear_feed(self) -> None:
        with self._lock:
            self._feed.clear()
        self.changed("feed")

    # ── Köprü ve olayları ──────────────────────────────────────────────

    def _add_row(self, **row) -> None:
        with self._lock:
            self._row_id += 1
            self._feed.append({"id": self._row_id, **row})
        self.changed("feed")

    def _notice(self, text: str, error: bool = False) -> None:
        self._add_row(kind="notice", tr=text, error=error)

    @staticmethod
    def _is_gpu(label) -> bool:
        low = str(label or "").lower()
        return "gpu" in low or "dml" in low or "directml" in low

    def start(self) -> None:
        try:
            self.server = BridgeServer(self.cfg, on_event=self.on_event)
            self.server.start()
        except Exception as e:
            self._fail(str(e))
            return
        if self.server.rapid_ocr.available:
            self._gpu = self._gpu or self._is_gpu(self.server.rapid_ocr.provider_label)
        self._refresh_models()
        self._start_model_download()

    def _fail(self, err: str) -> None:
        self._status = "error"
        print(err, file=sys.stderr, flush=True)
        self._notice(err, error=True)
        self.changed()

    def on_event(self, evt: dict) -> None:
        t = evt.get("type")
        if t in ("discover", "ping", "switch_settings", "translated"):
            self._seen_at = time.monotonic()
            if self._status != "connected":
                self._status = "connected"
                self.changed()
        if t in ("engine_info", "translated") and not self._gpu and self._is_gpu(evt.get("gpu")):
            self._gpu = True
            self.changed()
        if t == "server_error":
            self._fail(str(evt.get("error") or T("Server error")))
        elif t == "switch_settings":
            if evt.get("changed"):
                self.save()
                self.changed()
            else:
                self._wake.set()  # API anahtarlarının durumu değişmiş olabilir
        elif t == "translated":
            self._add_row(kind="tr", src=str(evt.get("preview_src", "")), tr=str(evt.get("preview_tr", "")),
                          ms=[int(evt.get(k, 0)) for k in ("ocr_ms", "tr_ms", "net_ms")])
        elif t == "error":
            self._notice(str(evt.get("error") or T("Unknown error")), error=True)

    # ── Çevrimdışı modeller: açılışta kendiliğinden iner ───────────────

    def _refresh_models(self) -> None:
        off = self.server.translator.offline_ct2 if self.server else None
        if off is not None:
            missing = bool(off.missing_models())
            have = ""
            if missing:
                have = (f"{T('Ready')}: " + ("EN → TR" if off.is_opus_ready() else T("{0} languages", 200))
                        if off.is_any_ready() else T("Google is used until the download finishes"))
            self._models = {"available": bool(off.available), "missing": missing, "have": have}
        self.changed()

    def _start_model_download(self) -> None:
        with self._lock:
            if not self.server or self._models_running or not self.cfg.auto_models:
                return
            if not self.server.translator.offline_ct2.missing_models():
                return
            self._models_running = True
        threading.Thread(target=self._model_worker, daemon=True).start()

    def _model_worker(self) -> None:
        srv = self.server
        off = srv.translator.offline_ct2

        def show(text: str) -> None:
            self._model_text = text
            self.changed()

        def stopped() -> bool:
            return self._closing or not self.cfg.auto_models

        total = sum(m.size for m in off.missing_models()) >> 20
        self._notice(T("Offline translation models are downloading in the background ({0} MB, once). You can keep translating.", total))
        wait, last_err = 15, ""
        while not stopped():
            missing = off.missing_models()
            if not missing:
                break
            spec, shown = missing[0], [-1]

            def progress(done: int, size: int, label=spec.label, shown=shown) -> None:
                pct = done * 100 // size
                if pct != shown[0]:
                    shown[0] = pct
                    self._model_part = done / size
                    show(f"{T('Downloading')}: {label} · {pct}% / {size >> 20} MB")

            ok, err = off.download(spec, on_progress=progress, should_stop=stopped, is_busy=srv.is_busy)
            if ok:
                wait, last_err = 15, ""
                self._notice(f"{T('Offline model ready')}: {spec.label}")
                if self.cfg.tr_engine == "offline_ct2":
                    off.warmup()
                self._refresh_models()
            elif err:
                if err != last_err:
                    last_err = err
                    self._notice(f"{T('Offline model could not be downloaded')}: {err}. {T('It will be retried by itself.')}", error=True)
                show(T("Waiting for connection"))
                for _ in range(wait * 4):
                    if stopped():
                        break
                    time.sleep(0.25)
                wait = min(300, wait * 2)

        self._models_running = False
        self._model_text = ""
        self._refresh_models()
        self._start_model_download()  # durdurulup hemen devam ettirildiyse

    def close(self) -> None:
        self._closing = True
        self._wake.set()
        self.save()
        if self.server:
            try:
                self.server.stop()
            except Exception:
                pass


class PageApi:
    """Sayfanın çağırabildiği işlevler (pywebview alt çizgiyle başlamayan her şeyi açar)."""

    def __init__(self, app: App) -> None:
        self._app = app

    def boot(self) -> dict:
        return self._app.snapshot()

    def set_tr(self, group, provider) -> None:
        self._app.set_tr(str(group), str(provider))

    def set_ocr(self, group, provider) -> None:
        self._app.set_ocr(str(group), str(provider))

    def set_field(self, name, provider, value) -> None:
        self._app.set_field(str(name), str(provider), str(value))

    def set_switch(self, key, value) -> None:
        self._app.set_switch(str(key), str(value))

    def send_switch_keys(self, code, values) -> None:
        self._app.send_switch_keys(str(code), values if isinstance(values, dict) else {})

    def set_language(self, code) -> None:
        self._app.set_language(str(code))

    def toggle_models(self) -> None:
        self._app.toggle_models()

    def clear_feed(self) -> None:
        self._app.clear_feed()

    def check_update(self) -> None:
        self._app.check_update()

    def start_update(self) -> None:
        self._app.start_update()

    def cancel_update(self) -> None:
        self._app.cancel_update()

    def dismiss_update(self) -> None:
        self._app.dismiss_update()

    def set_auto_update(self, on) -> None:
        self._app.set_auto_update(bool(on))

    def open_release(self) -> None:
        webbrowser.open(updater.PAGE)


def has_webview2() -> bool:
    import winreg
    key = r"Microsoft\EdgeUpdate\Clients\{F3017226-FE2A-4295-8BDF-00C3A9A7E4C5}"
    for root, base in ((winreg.HKEY_LOCAL_MACHINE, "SOFTWARE\\WOW6432Node\\"), (winreg.HKEY_LOCAL_MACHINE, "SOFTWARE\\"),
                       (winreg.HKEY_CURRENT_USER, "Software\\")):
        try:
            with winreg.OpenKey(root, base + key) as k:
                if winreg.QueryValueEx(k, "pv")[0] not in ("", "0.0.0.0"):
                    return True
        except OSError:
            pass
    return False


def dark_title_bar(window) -> None:
    """Başlık çubuğu sayfayla aynı renkte olsun (renk: Windows 11, koyu yazı düzeni: Windows 10)."""
    try:
        hwnd = ctypes.c_void_p(window.native.Handle.ToInt64())
        r, g, b = (int(BACKGROUND[i:i + 2], 16) for i in (1, 3, 5))
        for attr, value in ((20, 1), (35, r | g << 8 | b << 16)):
            ctypes.windll.dwmapi.DwmSetWindowAttribute(hwnd, attr, ctypes.byref(ctypes.c_int(value)), 4)
    except Exception:
        pass


def main() -> None:
    windows = sys.platform == "win32"
    keep_full_speed()
    if sys.platform == "darwin":
        import mac
        mac.prepare()
    if windows and not has_webview2():
        # Windows 11'de ve güncel Windows 10'da hazır gelir
        text = "TranslateNX needs Microsoft Edge WebView2 Runtime.\n\nOpen Microsoft's download page?"
        if ctypes.windll.user32.MessageBoxW(None, text, "TranslateNX", 0x4 | 0x40) == 6:
            webbrowser.open("https://developer.microsoft.com/microsoft-edge/webview2/")
        return
    app = App()
    page = os.path.realpath(get_resource_path("ui", "dist", "index.html"))
    window = webview.create_window(
        "TranslateNX", "file:///" + page.replace("\\", "/") if windows else Path(page).as_uri(), js_api=PageApi(app),
        width=1080, height=760, min_size=(900, 640), background_color=BACKGROUND, text_select=True)

    def push(msg: dict) -> None:
        try:
            window.run_js(f"window.tnxPush && window.tnxPush({json.dumps(msg)})")
        except Exception:
            pass  # pencere kapanıyor

    app.push = push
    app.close_window = window.destroy
    if windows:
        window.events.before_show += lambda: dark_title_bar(window)
    else:
        window.events.closing += app.save  # Cmd+Q programı webview.start'a dönmeden kapatır
    window.events.loaded += lambda: threading.Thread(target=app.push_loop, daemon=True).start()
    threading.Thread(target=app.start, daemon=True).start()
    threading.Thread(target=updater.clean_up, args=(APP_VERSION,), daemon=True).start()
    if updater.FAILED_ARG in sys.argv:
        app._update["error"] = T("Could not install the update")
    elif app.cfg.check_updates:
        threading.Thread(target=app.check_update, args=(False,), daemon=True).start()
    if windows:
        webview.start(gui="edgechromium", icon=get_resource_path("icon.ico"))
    else:
        webview.start()
    app.close()


if __name__ == "__main__":
    multiprocessing.freeze_support()  # Mac'te kitaplıkların yardımcı işlemi programı yeniden başlatır: ikinci pencere açılmasın
    main()
