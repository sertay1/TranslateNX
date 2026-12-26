"""Arayüz metinleri. Anahtar İngilizce metnin kendisidir; çeviriler i18n/<kod>.json (tools/build_i18n.py üretir)."""
import ctypes
import json
import locale
import os
import sys
from typing import Dict, List, Tuple

LANGUAGES: List[Tuple[str, str]] = [
    ("tr", "Türkçe"), ("en", "English"), ("az", "Azərbaycanca"), ("id", "Bahasa Indonesia"), ("ms", "Bahasa Melayu"),
    ("ca", "Català"), ("cs", "Čeština"), ("da", "Dansk"), ("de", "Deutsch"), ("et", "Eesti"),
    ("es", "Español"), ("tl", "Filipino"), ("fr", "Français"), ("hr", "Hrvatski"), ("it", "Italiano"),
    ("lv", "Latviešu"), ("lt", "Lietuvių"), ("hu", "Magyar"), ("nl", "Nederlands"), ("no", "Norsk"),
    ("pl", "Polski"), ("pt", "Português"), ("ro", "Română"), ("sk", "Slovenčina"), ("sl", "Slovenščina"),
    ("fi", "Suomi"), ("sv", "Svenska"), ("vi", "Tiếng Việt"), ("el", "Ελληνικά"), ("bg", "Български"),
    ("ru", "Русский"), ("sr", "Српски"), ("uk", "Українська"), ("ar", "العربية"),
    ("fa", "فارسی"), ("hi", "हिन्दी"), ("th", "ไทย"), ("ja", "日本語"), ("ko", "한국어"),
    ("zh", "简体中文"), ("zh-tw", "繁體中文"),
]
CODES = {c for c, _ in LANGUAGES}

_table: Dict[str, str] = {}
_names: Dict[str, str] = {}
_current = "en"


def _folder() -> str:
    return os.path.join(getattr(sys, "_MEIPASS", None) or os.path.dirname(os.path.abspath(__file__)), "i18n")


def _read(code: str) -> Dict:
    try:
        with open(os.path.join(_folder(), f"{code}.json"), "r", encoding="utf-8") as f:
            return json.load(f)
    except (OSError, ValueError):
        return {}


def system_language() -> str:
    name = ""
    try:
        if sys.platform == "darwin":
            from Foundation import NSLocale
            name = str(NSLocale.preferredLanguages()[0])
        else:
            name = locale.windows_locale.get(ctypes.windll.kernel32.GetUserDefaultUILanguage(), "")
    except Exception:
        name = os.environ.get("LANG", "")
    name = name.replace("_", "-").lower()
    if name.startswith(("zh-tw", "zh-hk", "zh-mo", "zh-hant")):
        return "zh-tw"
    lang = name.split("-")[0]
    code = {"nb": "no", "nn": "no", "fil": "tl", "in": "id"}.get(lang, lang)
    return code if code in CODES else "en"


def set_language(code: str) -> str:
    """Boş veya bilinmeyen kod: sistem dili. Dönüş: kullanılan dil."""
    global _table, _names, _current
    code = code if code in CODES else system_language()
    data = _read(code)
    names = data.pop("@names", None) or _read("en").get("@names", {})
    _table, _names, _current = data, names, code
    return code


def current() -> str:
    return _current


def table() -> Dict[str, str]:
    return _table


def T(text: str, *args) -> str:
    out = _table.get(text) or text
    return out.replace("{0}", str(args[0])) if args else out


def language_name(code: str) -> str:
    return _names.get(code.lower(), code.upper())


def target_languages() -> List[Tuple[str, str]]:
    """Çeviri hedefleri: (kod, seçili arayüz dilindeki ad), ada göre sıralı."""
    return sorted(_names.items(), key=lambda kv: locale.strxfrm(kv[1]))
