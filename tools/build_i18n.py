"""Arayüz çevirilerini denetler ve uygulamalara dağıtır.

  python tools/build_i18n.py          i18n/*.txt -> overlay + NRO (i18n_data.cpp), PC, Android ve iPhone (JSON)
  python tools/build_i18n.py --check  yalnızca denetle

Kaynak: i18n/en.txt. Her satır bir metindir ve İngilizcesi anahtardır; "## <no> <hedefler>" bölüm başlığıdır.
Her dil dosyası (i18n/<kod>.txt) aynı bölüm numaralarını ve aynı satır sırasını taşır; boş satır "-" ile yazılır.
Çeviri hedefi olan 102 dilin adları i18n/names.json'dadır (Unicode CLDR'den, tools/LangNames.java).
"""
import json
import re
import sys
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SRC = ROOT / "i18n"
LANGS = ["tr", "az", "id", "ms", "ca", "cs", "da", "de", "et", "es", "tl", "fr", "hr", "it", "lv", "lt",
         "hu", "nl", "no", "pl", "pt", "ro", "sk", "sl", "fi", "sv", "vi", "el", "bg", "ru", "sr", "uk",
         "ar", "fa", "hi", "th", "ja", "ko", "zh", "zh-tw"]


def read(path: Path) -> dict:
    out, cur = {}, None
    for no, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        if line.startswith("## "):
            head = line[3:].split()
            cur = out.setdefault(head[0], (head[1:], []))[1]
        elif line.strip():
            if cur is None:
                sys.exit(f"{path.name}:{no}: bölüm başlığından önce metin var")
            cur.append(line.strip())
    return out


def load() -> tuple[dict, dict]:
    en = read(SRC / "en.txt")
    errors, langs = [], {}
    for code in LANGS:
        path = SRC / f"{code}.txt"
        if not path.exists():
            errors.append(f"{code}: dosya yok")
            continue
        tr, table = read(path), {}
        for sec, (_t, keys) in en.items():
            vals = tr.get(sec, ([], []))[1]
            if len(vals) != len(keys):
                errors.append(f"{code} bölüm {sec}: {len(keys)} satır olmalı, {len(vals)} var")
                continue
            for k, v in zip(keys, vals):
                if v == "-":
                    continue
                for token in ("{0}", "[B]", "[A]", "[+]", "10 MB", "http://", "OCR.space", "Overlay Memory", "Link, Zelda", "2.5.0"):
                    if k.count(token) != v.count(token):
                        errors.append(f"{code} bölüm {sec}: '{token}' uyuşmuyor: {k!r} -> {v!r}")
                table[k] = v
        langs[code] = table
    return en, langs, errors


def fnv(s: str) -> int:
    h = 2166136261
    for b in s.encode("utf-8"):
        h = ((h ^ b) * 16777619) & 0xFFFFFFFF
    return h


def cpp(target: str, en: dict, langs: dict, names: dict) -> str:
    keys = list(dict.fromkeys(k for t, ks in en.values() if target in t for k in ks)) 
    keys = list(dict.fromkeys(keys + list(names["en"].values())))
    by_hash = {fnv(k): k for k in keys}
    if len(by_hash) != len(keys):
        sys.exit("karma çakışması")
    order = sorted(by_hash)
    out = ["// ÜRETİLDİ: tools/build_i18n.py — elle düzenlemeyin", '#include "i18n.hpp"', "", "namespace I18n {", "",
           f"extern const uint32_t kHashes[] = {{"]
    for i in range(0, len(order), 12):
        out.append("    " + " ".join(f"0x{h:08X}u," for h in order[i:i + 12]))
    out += ["};", f"extern const unsigned kHashCount = {len(order)};", ""]
    blobs = []
    for code in LANGS:
        if code == "tr":
            continue  # Türkçesi kodun içinde
        table = dict(langs[code])
        for lang, en_name in names["en"].items():
            table[en_name] = names[code][lang]
        raw = b"".join(table.get(by_hash[h], "").encode("utf-8") + b"\0" for h in order)
        packed = zlib.compress(raw, 9)
        var = "k_" + code.replace("-", "_")
        out.append(f"static const unsigned char {var}[] = {{")
        for i in range(0, len(packed), 32):
            out.append("    " + ",".join(str(b) for b in packed[i:i + 32]) + ",")
        out.append("};")
        blobs.append(f'    {{"{code.upper()}", {var}, {len(packed)}, {len(raw)}}},')
    out += ["", "extern const Blob kBlobs[] = {", *blobs, "};", f"extern const unsigned kBlobCount = {len(blobs)};", "", "} // namespace I18n", ""]
    return "\n".join(out)


def wanted(target: str, targets: list) -> bool:
    """iPhone, PC'nin sayfasını ve Android'in çekirdeğini kullanır: ikisinin metinleri de gerekir."""
    return target in targets or target == "ios" and bool({"pc", "android"} & set(targets))


def write(path: Path, text: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    if not path.exists() or path.read_text(encoding="utf-8") != text:
        path.write_text(text, encoding="utf-8", newline="\n")
        print("yazıldı:", path.relative_to(ROOT), f"{len(text) >> 10} KB")


# ── Koddaki metinlerin karşılığı var mı? (I18n::detail::resolve ile aynı kural) ──

LIT = r'(?:u8)?"(?:[^"\\\n]|\\.)*"(?:\s*(?:u8)?"(?:[^"\\\n]|\\.)*")*'


def unquote(s: str) -> str:
    t = "".join(re.findall(r'"((?:[^"\\\n]|\\.)*)"', s))
    t = re.sub(r"\\u([0-9A-Fa-f]{4})", lambda m: chr(int(m[1], 16)), t)
    return t.replace('\\"', '"').replace("\\\\", "\\")


def missing(en: str, keys: set) -> list:
    if en in keys or not re.search("[A-Za-z]{2}", en):
        return []
    for sep in ("   ", "  |  ", "  ", " — ", " • ", " · ", ": "):
        if sep in en:
            a, b = en.split(sep, 1)
            return missing(a, keys) + missing(b, keys)
    m = re.fullmatch(r"(.+) \([^(]*\)", en)
    if m and not missing(m[1], keys):
        return []
    core = re.sub(r"^(?:\[[^\]]*\]|[^A-Za-z\[])*", "", en)
    tail = re.sub(r"(?:\[[^\]]*\]|[^A-Za-z\]])*$", "", core)
    if core in keys or tail in keys or tail in BRANDS:
        return []
    if " / " in en:
        a, b = en.split(" / ", 1)
        return missing(a, keys) + missing(b, keys)
    return [en]


BRANDS = {"OCR.space", "Google Vision", "MyMemory", "DeepL", "Google Cloud Translate", "GitHub", "OCR", "HTTP", "UDP", "HTTP ", "MB",
          "translatenx.ovl + TranslateNX.nro", "translatenx.ovl", "TranslateNX.nro", "D-Pad", "ZL+D-Pad", "Switch Wi-Fi", "A", "B", "X"}


def used(target: str) -> dict:
    files = {"switch": ["overlay/source/main.cpp", "overlay/source/ocr.cpp", "overlay/source/translate.cpp",
                        "overlay/source/key_page.cpp", "overlay/include/bridge_client.hpp", "overlay/include/updater.hpp"],
             "app": ["app/source/main.cpp", "app/source/web_server.cpp", "app/source/help_texts.cpp", "overlay/include/updater.hpp"],
             "pc": ["companion_pc/app_gui.py", *(f"companion_pc/ui/src/{f}.tsx" for f in ("main", "live", "settings", "parts", "update")), "companion_pc/bridge_server.py", "companion_pc/cloud_engines.py",
                    "companion_pc/local_engines.py", "companion_pc/model_store.py", "companion_pc/updater.py", "companion_pc/switch_settings.py"],
             "ios": ["companion_pc/ui/src/phone.tsx", *(f"companion_pc/ui/src/{f}.tsx" for f in ("main", "live", "settings", "parts", "update")),
                     *sorted(str(p.relative_to(ROOT)) for p in (ROOT / "companion_ios/src").rglob("*Main/kotlin/*.kt"))],
             "android": sorted(str(p.relative_to(ROOT)) for p in (ROOT / "companion_android/app/src/main/java").rglob("*.kt"))}[target]
    out = {}
    for f in files:
        p = ROOT / f
        if not p.exists():
            continue
        s = p.read_text(encoding="utf-8")
        if target in ("switch", "app"):
            pats = [r"\b(?:L|Lf|W)\(\s*(?:[\w.]+\s*,\s*)?" + LIT + r"\s*,\s*(" + LIT + r")\s*[,)]",
                    r"(?:errorMsgEN|errorEN|errEN|statusEN)\s*=\s*(" + LIT + ")"]
        else:
            s = re.sub(r"\bT\(\s*'([^'\n]*)'", r'T("\1"', s)
            pats = [r"\bT\(\s*(" + LIT + ")"]
        for pat in pats:
            for m in re.finditer(pat, s):
                out.setdefault(unquote(m[1]), f)
    return out


def main() -> None:
    en, langs, errors = load()
    names = json.loads((SRC / "names.json").read_text(encoding="utf-8"))
    for target in ("switch", "app", "pc", "android", "ios"):
        keys = {k for t, ks in en.values() if wanted(target, t) for k in ks} | set(names["en"].values())
        for text, f in used(target).items():
            gaps = missing(text, keys) if target in ("switch", "app") else ([] if text in keys else [text])
            errors += [f"{f}: çeviri listesinde yok ({target}): {g!r}" for g in gaps if g.strip() not in BRANDS]
    if errors:
        print("\n".join(errors))
    if "--check" in sys.argv or errors:
        sys.exit(1 if errors else 0)

    write(ROOT / "overlay/source/i18n_data.cpp", cpp("switch", en, langs, names))
    write(ROOT / "app/source/i18n_data.cpp", cpp("app", en, langs, names))
    for target, folder in (("pc", ROOT / "companion_pc/i18n"), ("android", ROOT / "companion_android/app/src/main/assets/i18n"),
                           ("ios", ROOT / "companion_ios/app/i18n")):
        keys = [k for t, ks in en.values() if wanted(target, t) for k in ks]
        for code in LANGS:
            data = {k: langs[code][k] for k in keys if k in langs[code]}
            if target != "android":
                data["@names"] = names[code]
            write(folder / f"{code}.json", json.dumps(data, ensure_ascii=False, indent=0) + "\n")
    for folder in ("companion_pc/i18n", "companion_ios/app/i18n"):
        write(ROOT / folder / "en.json", json.dumps({"@names": names["en"]}, ensure_ascii=False, indent=0) + "\n")


if __name__ == "__main__":
    main()
