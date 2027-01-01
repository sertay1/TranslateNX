"""Overlay ayarlarının köprüdeki kopyası.

Overlay birkaç saniyede bir POST /settings ile güncel ayarlarını bildirir; burada yapılan değişiklikler aynı isteğin
yanıtıyla gider ve overlay onaylayınca (ack) kuyruktan düşer. Switch kapalıyken yapılan değişiklik saklanır.

API anahtarları ayrı yürür: overlay yalnızca kayıtlı olup olmadıklarını bildirir. Yeni anahtar, overlay'deki API Anahtarları
ekranı açıkken ve oradaki kod buraya doğru yazılınca gönderilir; gidene dek yalnızca bellekte durur.
"""
import re
import threading
import time
from typing import Dict, List, Tuple

from i18n import CODES, T, target_languages

MAX_BODY = 16 * 1024
ONLINE_S = 9.0

HOTKEYS = [("l3_r3", "L3+R3"), ("l_r_y", "L+R+Y"), ("zl_zr_y", "ZL+ZR+Y"), ("l_r_minus", "L+R+[-]"), ("zl_dup", ""),
           ("l_r", "L+R"), ("l_zr", "L+ZR"), ("zl_zr", "ZL+ZR")]

ALLOWED: Dict[str, Tuple[str, ...]] = {
    "translate_mode": ("fullscreen", "region", "classic"),
    "quick_hotkey": tuple(k for k, _ in HOTKEYS),
    "overlay_style": ("cinema", "classic"),
    "overlay_opacity": ("50", "70", "85", "100"),
    "overlay_box_color": ("black", "navy", "slate", "purple", "green", "white"),
    "overlay_text_color": ("auto", "white", "yellow", "cyan", "green", "black"),
    "overlay_font_scale": ("auto", "small", "medium", "large"),
    "overlay_box_pad": ("compact", "normal", "large"),
    "overlay_dual": ("off", "on"),
    "bridge_instant_sub": ("off", "on"),
    "trans_cache": ("on", "off"),
    "ocr_api": ("vision", "ocrspace"),
    "translate_api": ("mymemory", "deepl", "googlecloud"),
}

KEYS = [("vision_api_key", "Google Vision"), ("ocr_api_key", "OCR.space"), ("deepl_api_key", "DeepL"),
        ("google_trans_api_key", "Google Cloud Translate")]


def valid(key: str, value: str) -> bool:
    if key == "ui_lang":
        return value in CODES
    if key == "dst_lang":
        return re.fullmatch(r"[a-z]{2,3}", value) is not None
    if key == "overlay_opacity":
        return value.isascii() and value.isdigit() and 20 <= int(value[:4]) <= 100
    if key == "quick_hotkey" and re.fullmatch(r"custom:[A-Za-z0-9_+\-]{1,48}", value):
        return True
    return value in ALLOWED.get(key, ())


class SwitchSettings:
    def __init__(self) -> None:
        self._lock = threading.Lock()
        self._state: Dict[str, str] = {}
        self._pending: Dict[str, Tuple[str, int]] = {}  # anahtar -> (değer, sıra)
        self._seq = 0
        self._last_sync = 0.0
        self._has: Dict[str, bool] = {}      # Switch'te kayıtlı anahtarlar
        self._code = ""                      # Switch ekranındaki kod; ekran kapalıyken boş
        self._keys: Dict[str, str] = {}      # Switch'in alması beklenen yeni anahtarlar ("" = sil)
        self._key_seq = 0
        self._key_note = ""                  # "", sending, saved, wrong, closed, invalid
        self._key_saves = 0

    @property
    def known(self) -> bool:
        return bool(self._state)

    @property
    def lost_after(self) -> float:
        """Son işaretten kaç saniye sonra Switch kopmuş sayılır: ayar eşitleyen overlay 2,5 saniyede bir seslenir, eskiler yalnızca çeviride."""
        return 15.0 if self._last_sync > 0 else 120.0

    @property
    def online(self) -> bool:
        return self._last_sync > 0 and time.monotonic() - self._last_sync < ONLINE_S

    def value(self, key: str) -> str:
        with self._lock:
            return self._pending[key][0] if key in self._pending else self._state.get(key, "")

    def set(self, key: str, value: str) -> bool:
        if not valid(key, value):
            return False
        with self._lock:
            changes = {key: value}
            if key == "overlay_box_color":
                changes["overlay_style"] = "classic"  # kutu rengi yalnızca bu stilde görünür (overlay de böyle yapar)
            for k, v in changes.items():
                self._seq = max(self._seq + 1, int(time.time()))
                self._pending[k] = (v, self._seq)
        return True

    def send_keys(self, code: str, values: Dict[str, str]) -> None:
        """Yeni anahtarları kuyruğa alır; değer "-" ise Switch'teki anahtar silinir."""
        clean = {k: str(values.get(k) or "").strip() for k, _ in KEYS}
        clean = {k: "" if v == "-" else v for k, v in clean.items() if v}
        with self._lock:
            self._keys = {}
            if any(not re.fullmatch(r"[!-~]{0,256}", v) for v in clean.values()):
                self._key_note = "invalid"
            elif not self._code or time.monotonic() - self._last_sync > ONLINE_S:
                self._key_note = "closed"
            elif code.strip() != self._code:
                self._key_note = "wrong"
            elif not clean:
                self._key_note = ""
            else:
                self._keys, self._key_note = clean, "sending"
                self._key_seq = max(self._key_seq + 1, int(time.time()))

    def keys_state(self) -> Dict:
        with self._lock:
            return {"items": [[k, name, self._has.get(k, False)] for k, name in KEYS], "note": self._key_note, "saves": self._key_saves}

    def _exchange_keys(self, msg: Dict, reply: Dict) -> None:
        has = msg.get("keys")
        self._has = {k: has.get(k) is True for k, _ in KEYS} if isinstance(has, dict) else {}
        code = msg.get("code")
        code = code if isinstance(code, str) and re.fullmatch(r"[0-9]{6}", code) else ""
        if self._keys:
            if msg.get("key_ack") == self._key_seq:
                self._keys, self._key_note = {}, "saved"
                self._key_saves += 1
            elif code != self._code:
                self._keys, self._key_note = {}, "closed"  # ekran kapandı ya da istek başka bir cihazdan
            else:
                reply.update(key_seq=self._key_seq, keys=dict(self._keys))
        self._code = code

    def exchange(self, msg: Dict) -> Tuple[Dict, bool]:
        """Overlay'in isteğini işler. Dönüş: (yanıt, saklanan durum değişti mi)."""
        got = msg.get("settings")
        ack = msg.get("ack")
        if not isinstance(got, dict) or isinstance(ack, bool) or not isinstance(ack, (int, float)):
            raise ValueError("settings")
        state = {k: v for k, v in got.items() if isinstance(v, str) and valid(k, v)}
        with self._lock:
            before = (dict(self._state), dict(self._pending))
            self._state.update(state)
            self._pending = {k: p for k, p in self._pending.items() if p[1] > ack}
            self._last_sync = time.monotonic()
            reply = {"ok": True, "seq": max((s for _, s in self._pending.values()), default=0),
                     "set": {k: v for k, (v, _) in self._pending.items()}}
            self._exchange_keys(msg, reply)
            return reply, before != (self._state, self._pending)

    def to_dict(self) -> Dict:
        with self._lock:
            return {"state": dict(self._state), "pending": {k: list(p) for k, p in self._pending.items()}}

    def load_dict(self, d: Dict) -> None:
        if not isinstance(d, dict):
            return
        state, pending = d.get("state"), d.get("pending")
        with self._lock:
            if isinstance(state, dict):
                self._state = {str(k): str(v) for k, v in state.items() if valid(str(k), str(v))}
            if isinstance(pending, dict):
                for k, p in pending.items():
                    if isinstance(p, list) and len(p) == 2 and isinstance(p[1], int) and valid(str(k), str(p[0])):
                        self._pending[str(k)] = (str(p[0]), p[1])
                        self._seq = max(self._seq, p[1])


def _option_label(key: str, value: str) -> str:
    if key == "overlay_opacity":
        return f"{value}%"
    if key == "quick_hotkey":
        if value.startswith("custom:"):
            return f"{T('Custom')}: {value[7:].upper()}"
        return dict(HOTKEYS).get(value) or "ZL+" + T("Up")
    if key == "bridge_instant_sub":
        return T("Instant") if value == "on" else T("Wait & Translate")
    if key in ("trans_cache", "overlay_dual"):
        return T("On") if value == "on" else T("Off")
    return {
        "fullscreen": T("Full Screen"), "region": T("Selected Area"),
        "classic": T("Classic List") if key == "translate_mode" else T("Custom Color"),
        "auto": T("Auto"), "cinema": T("Cinema"),
        "black": T("Black"), "navy": T("Dark Navy"), "slate": T("Dark Gray"), "purple": T("Dark Purple"),
        "green": T("Dark Green") if key == "overlay_box_color" else T("Green"), "white": T("White"),
        "yellow": T("Yellow"), "cyan": T("Blue"), "small": T("Small"), "medium": T("Medium"), "large": T("Large"),
        "compact": T("Compact"), "normal": T("Normal"),
        "vision": "Google Vision", "ocrspace": "OCR.space", "mymemory": "MyMemory", "deepl": "DeepL", "googlecloud": "Google Cloud",
    }.get(value, value)


def groups() -> List[Tuple[str, List[Tuple[str, str]]]]:
    """Ayar sayfasının bölümleri: (başlık, [(anahtar, ad)])."""
    return [
        (T("Translation"), [
            ("dst_lang", T("Target Language")), ("translate_mode", T("Screen Area")), ("quick_hotkey", T("Hotkey")),
            ("bridge_instant_sub", T("Subtitle Speed")), ("trans_cache", T("Translation Cache")),
        ]),
        (T("Appearance"), [
            ("overlay_style", T("Box Style")), ("overlay_box_color", T("Box Color")), ("overlay_text_color", T("Text Color")),
            ("overlay_opacity", T("Opacity")), ("overlay_font_scale", T("Font Size")), ("overlay_box_pad", T("Box Size")),
            ("overlay_dual", T("Original Text")),
            ("ui_lang", T("UI Language")),
        ]),
        (T("Cloud API"), [("ocr_api", T("OCR API")), ("translate_api", T("Translate API"))]),
    ]


def options(key: str, current: str) -> List[Tuple[str, str]]:
    """Seçenekler: (değer, ad). Overlay'in şu anki değeri listede yoksa (özel kısayol, ara saydamlık) eklenir."""
    from i18n import LANGUAGES
    if key == "dst_lang":
        return target_languages()
    if key == "ui_lang":
        return list(LANGUAGES)
    vals = list(ALLOWED[key])
    if current and current not in vals:
        vals.insert(0, current)
    return [(v, _option_label(key, v)) for v in vals]
