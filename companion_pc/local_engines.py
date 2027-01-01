import collections
import io
import json
import os
import re
import sys
import threading
import time
import urllib.parse
import urllib.request
from typing import Callable, Dict, List, Optional, Tuple

from i18n import T
from model_store import NLLB_200, OPUS_EN_TR, ModelSpec, download_model, find_model


# Tüm alfabeler için insan-dostu OCR dil listesi (PC arayüzü & RapidOCR)
RAPID_OCR_SCRIPTS = [
    ("auto", "Otomatik"),
    ("latin", "Latin (EN / DE / FR / ES / TR)"),
    ("ja", "Japonca (JA)"),
    ("zh", "Çince Basitleştirilmiş (ZH)"),
    ("zh-tw", "Çince Geleneksel (ZH-TW)"),
    ("ko", "Korece (KO)"),
    ("ru", "Rusça / Kiril (RU / UK / BG)"),
    ("ar", "Arapça / Farsça (AR / FA)"),
    ("el", "Yunanca (EL)"),
    ("th", "Tayca (TH)"),
    ("hi", "Hintçe / Devanagari (HI)"),
]

_AUTO_SCRIPT_LABELS = {
    "latin": "Otomatik (Latin)",
    "zh": "Otomatik (JA/ZH)",
    "ko": "Otomatik (Korece)",
    "ru": "Otomatik (Kiril)",
    "cyrillic": "Otomatik (Kiril)",
}

_ORT_PATCHED = False
# DirectML aynı anda iki iş alınca program çöker: oturum açma ve okuma hep bu kilitle sırayla yapılır
_OCR_LOCK = threading.Lock()


def _patch_ort_for_dml() -> None:
    """RapidOCR'ın OmegaConf DictConfig nesnelerini düz dict'e çevirerek ONNX Runtime DirectML GPU'yu gerçekten çalıştırır."""
    global _ORT_PATCHED
    if _ORT_PATCHED:
        return
    try:
        import onnxruntime as ort
        orig_sess = ort.InferenceSession

        def _to_plain(x):
            if isinstance(x, tuple):
                return tuple(_to_plain(i) for i in x)
            if isinstance(x, list):
                return [_to_plain(i) for i in x]
            if hasattr(x, "items") and not isinstance(x, dict):
                return {str(k): _to_plain(v) for k, v in x.items()}
            if isinstance(x, dict):
                return {str(k): _to_plain(v) for k, v in x.items()}
            return x

        class _PlainProviderSession(orig_sess):
            def __init__(self, path_or_bytes, sess_options=None, providers=None, provider_options=None, **kwargs):
                if providers is not None:
                    providers = [_to_plain(p) for p in providers]
                if provider_options is not None:
                    provider_options = [_to_plain(p) for p in provider_options]
                super().__init__(
                    path_or_bytes,
                    sess_options=sess_options,
                    providers=providers,
                    provider_options=provider_options,
                    **kwargs,
                )

        ort.InferenceSession = _PlainProviderSession
        _ORT_PATCHED = True
    except Exception:
        pass


class _FastDetInput:
    """RapidOCR'ın yazı bulma girdisi hazırlığının aynısı, kanal başına tabloyla: 14 ms yerine ~2 ms."""

    def __init__(self, base) -> None:
        import numpy as np
        self._base = base
        levels = np.arange(256, dtype=np.float64) * base.scale
        self._luts = [((levels - m) / s).astype(np.float32) for m, s in zip(base.mean, base.std)]

    def __call__(self, img):
        import cv2
        import numpy as np
        small = self._base.resize(img)
        if small is None:
            return None
        out = np.empty((1, 3) + small.shape[:2], np.float32)
        for c, ch in enumerate(cv2.split(small)):
            out[0, c] = cv2.LUT(ch, self._luts[c])
        return out


class _FixedWidthRec:
    """Yazı okuma oturumu: girdiyi hazır genişliklerden birine tamamlar.

    DirectML görüntü boyutu her değiştiğinde modeli yeniden derler (satır başına ~18 ms); boyutu sabit
    oturumlarda aynı satır 3-5 ms sürer. Oturumlar arka planda, karelerin arasında teker teker açılır; hazır
    olana kadar asıl oturum çalışır."""

    WIDTHS = (320, 480, 640, 960, 1280, 1920)

    def __init__(self, base) -> None:
        self._base = base
        self._ready: Dict[int, object] = {}
        self._calls = 0
        self._building = False
        self._input = base.session.get_inputs()[0]

    def __getattr__(self, name):
        return getattr(self._base, name)

    def build(self) -> None:
        self._building = True
        try:
            import onnxruntime as ort
            path = self._base.session._model_path
            for w in self.WIDTHS:
                if w in self._ready:
                    continue
                opts = ort.SessionOptions()
                opts.log_severity_level = 4
                for dim, val in zip(self._input.shape, (1, 3, 48, w)):
                    if isinstance(dim, str):
                        opts.add_free_dimension_override_by_name(dim, val)
                with _OCR_LOCK:
                    ses = ort.InferenceSession(path, sess_options=opts,
                                               providers=["DmlExecutionProvider", "CPUExecutionProvider"])
                    self._run(ses, self._blank(w))
                    self._ready[w] = ses
                time.sleep(0.01)  # bekleyen kare araya girsin
        except Exception:
            pass  # asıl oturum çalışmaya devam eder

    @staticmethod
    def _blank(w: int):
        import numpy as np
        return np.zeros((1, 3, 48, w), np.float32)

    def _run(self, ses, x):
        return ses.run(None, {self._input.name: x})[0]

    def __call__(self, x):
        if not self._building:
            self._calls += 1
            if self._calls >= 24:  # yalnızca gerçekten kullanılan alfabe için aç
                self._building = True
                threading.Thread(target=self.build, daemon=True).start()
        n, _c, h, w = x.shape
        if n == 1 and h == 48:
            for fixed in self.WIDTHS:
                if w <= fixed:
                    ses = self._ready.get(fixed)
                    if ses is None:
                        break
                    padded = self._blank(fixed)
                    padded[:, :, :, :w] = x
                    return self._run(ses, padded)
        return self._base(x)


def _speed_up_engine(eng, gpu: bool) -> None:
    det, rec = eng._load_det_model(), eng._load_rec_model()
    fast = _FastDetInput(det.get_preprocess())
    det.get_preprocess = lambda: fast
    rec.rec_batch_num = 1  # toplu okuma kısa satırları en uzununa kadar boşlukla doldurur
    if gpu:
        rec.session = _FixedWidthRec(rec.session)


def _is_garbage_lines(lines: List[Dict]) -> bool:
    if not lines:
        return True
    alpha_count = 0
    for ln in lines:
        txt = str(ln.get("text") or "").strip()
        for ch in txt:
            if ch.isalpha() or ("\u3040" <= ch <= "\u9fff") or ("\uac00" <= ch <= "\ud7af"):
                alpha_count += 1
    return alpha_count < 2


class RapidOcrEngine:
    """PP-OCRv5/v4 mobile (Gerçek DirectML GPU otomatik, yoksa CPU) — tüm dünya alfabelerini destekler."""

    def __init__(self) -> None:
        self._lock = _OCR_LOCK
        self._engines: Dict[str, object] = {}
        self._auto_locked_script = "latin"
        self._next_probe_at = 0.0
        self._probe_wait = 5.0
        self.provider_label = "CPU"
        self.available = False
        try:
            import rapidocr  # noqa: F401
            self.available = True
        except Exception:
            self.available = False
        if self.available:
            try:
                import onnxruntime as ort
                if "DmlExecutionProvider" in ort.get_available_providers():
                    self.provider_label = "DirectML GPU"
            except Exception:
                pass

    @property
    def locked_script(self) -> str:
        return _AUTO_SCRIPT_LABELS.get(self._auto_locked_script, f"Otomatik ({self._auto_locked_script})")

    def reset_auto_script(self) -> None:
        with self._lock:
            self._auto_locked_script = "latin"
            self._next_probe_at = 0.0
            self._probe_wait = 5.0

    def _resolve_rec_spec(self, script_lang: str):
        from rapidocr import LangRec, OCRVersion
        k = (script_lang or "auto").strip().lower().replace("_", "-")
        if k in ("ja", "jp", "japan", "ja-jp"):
            return "ja", LangRec.JAPAN, OCRVersion.PPOCRV4
        if k in ("zh-tw", "zh-hk", "zh-hant", "cht"):
            return "zh-tw", LangRec.CHINESE_CHT, OCRVersion.PPOCRV3
        if k.startswith("zh") or k.startswith("ch") or k == "cjk":
            return "zh", LangRec.CH, OCRVersion.PPOCRV5
        if k.startswith("ko"):
            return "ko", LangRec.KOREAN, OCRVersion.PPOCRV5
        if k.startswith(("ru", "uk", "be", "bg", "sr", "mk", "kk", "ky", "mn", "cy", "eslav")):
            return "cyrillic", LangRec.CYRILLIC, OCRVersion.PPOCRV5
        if k.startswith(("ar", "fa", "ur", "ps")):
            return "arabic", LangRec.ARABIC, OCRVersion.PPOCRV5
        if k.startswith(("el", "gr")):
            return "el", LangRec.EL, OCRVersion.PPOCRV5
        if k.startswith("th"):
            return "th", LangRec.TH, OCRVersion.PPOCRV5
        if k.startswith(("hi", "mr", "ne", "devanagari")):
            return "devanagari", LangRec.DEVANAGARI, OCRVersion.PPOCRV5
        if k.startswith("ta"):
            return "ta", LangRec.TA, OCRVersion.PPOCRV5
        if k.startswith("te"):
            return "te", LangRec.TE, OCRVersion.PPOCRV5
        if k.startswith("ka"):
            return "ka", LangRec.KA, OCRVersion.PPOCRV4
        return "latin", LangRec.LATIN, OCRVersion.PPOCRV5

    def _get_engine(self, script_lang: str):
        _patch_ort_for_dml()
        from rapidocr import ModelType, OCRVersion, RapidOCR

        cache_key, rec_lang, rec_ver = self._resolve_rec_spec(script_lang)
        if cache_key in self._engines:
            return self._engines[cache_key]

        use_dml = False
        try:
            import onnxruntime as ort
            if "DmlExecutionProvider" in ort.get_available_providers():
                use_dml = True
                self.provider_label = "DirectML GPU"
        except Exception:
            pass

        params = {
            "Global.use_cls": False,
            "EngineConfig.onnxruntime.use_dml": use_dml,
            "EngineConfig.onnxruntime.intra_op_num_threads": 4,
            "EngineConfig.onnxruntime.inter_op_num_threads": 1,
            "Det.ocr_version": OCRVersion.PPOCRV5,
            "Det.model_type": ModelType.MOBILE,
            # Varsayılan "min" kısa kenarı büyütüp alt bölgeyi 2094x512'ye şişiriyordu; "max 960" aynı doğrulukta daha hızlı
            "Det.limit_type": "max",
            "Det.limit_side_len": 960,
            "Rec.ocr_version": rec_ver,
            "Rec.lang_type": rec_lang,
            "Rec.model_type": ModelType.MOBILE,
            "Rec.rec_batch_num": 16,
        }
        eng = RapidOCR(params=params)
        _speed_up_engine(eng, use_dml)
        self._engines[cache_key] = eng
        return eng

    def warmup(self, lang: str = "latin") -> None:
        if not self.available:
            return
        try:
            from PIL import Image, ImageDraw
            # Boş görüntüde yazı okuma modeli hiç çalışmaz, ilk gerçek kareye kalırdı
            dummy = Image.new("RGB", (1280, 720), (16, 16, 16))
            ImageDraw.Draw(dummy).text((300, 560), "The gate is now open", fill=(255, 255, 255), font_size=36)
            target_lang = self._auto_locked_script if (lang or "auto").lower() == "auto" else lang
            with self._lock:
                eng = self._get_engine(target_lang)
                eng(dummy)
            # Kilidin dışında: her oturum kilidi kendi alır, gelen kareler araya girer
            if isinstance(eng.text_rec.session, _FixedWidthRec):
                eng.text_rec.session.build()
        except Exception:
            pass

    def _run_on_image_locked(self, im, lang: str) -> Tuple[int, float, List[Dict]]:
        iw, ih = float(im.width), float(im.height)
        eng = self._get_engine(lang)
        res = eng(im)
        if res is None or res.boxes is None or res.txts is None:
            return 0, 0.0, []
        boxes_list = list(res.boxes)
        txts_list = list(res.txts)
        box_count = len(boxes_list)
        if box_count == 0:
            return 0, 0.0, []
        scores_raw = res.scores if getattr(res, "scores", None) is not None else [1.0] * len(txts_list)
        scores = [float(s) for s in scores_raw]
        avg_conf = sum(scores) / len(scores) if scores else 0.0
        out: List[Dict] = []
        for box, txt, sc in zip(boxes_list, txts_list, scores):
            t = str(txt).strip()
            if not t or sc < 0.45:
                continue
            xs = [float(pt[0]) for pt in box]
            ys = [float(pt[1]) for pt in box]
            x0 = max(0.0, min(xs) / iw)
            y0 = max(0.0, min(ys) / ih)
            x1 = min(1.0, max(xs) / iw)
            y1 = min(1.0, max(ys) / ih)
            out.append({
                "text": t,
                "x": round(x0, 4),
                "y": round(y0, 4),
                "w": round(max(0.02, x1 - x0), 4),
                "h": round(max(0.02, y1 - y0), 4),
                "score": sc,
            })
        return box_count, avg_conf, out

    @staticmethod
    def _to_rgb_image(img_or_bytes):
        from PIL import Image
        if isinstance(img_or_bytes, (bytes, bytearray)):
            return Image.open(io.BytesIO(img_or_bytes)).convert("RGB")
        return img_or_bytes if img_or_bytes.mode == "RGB" else img_or_bytes.convert("RGB")

    def recognize(self, img_or_bytes, lang: str = "latin") -> Tuple[bool, List[Dict], str]:
        if not self.available:
            return False, [], f"RapidOCR: {T('Not installed')}"
        try:
            im = self._to_rgb_image(img_or_bytes)
            if im.width <= 0 or im.height <= 0:
                return True, [], ""
            with self._lock:
                _cnt, _conf, out = self._run_on_image_locked(im, lang)
            return True, out, ""
        except Exception as e:
            return False, [], f"RapidOCR: {e}"

    def recognize_auto(self, img_or_bytes) -> Tuple[bool, List[Dict], str]:
        """Kilitli alfabeyle (varsayılan Latin) okur; düşük güvende diğer alfabeleri yoklar.

        Oyun değişince alfabe de değişebilir: yoklama kalıcı kapanmaz, sonuçsuz kaldıkça seyrekleşir (5 -> 60 sn)."""
        if not self.available:
            return False, [], f"RapidOCR: {T('Not installed')}"
        try:
            im = self._to_rgb_image(img_or_bytes)
            if im.width <= 0 or im.height <= 0:
                return True, [], ""
            with self._lock:
                cur_script = self._auto_locked_script
                box_count, avg_conf, out = self._run_on_image_locked(im, cur_script)
                now = time.monotonic()
                if now >= self._next_probe_at and box_count > 0 and (avg_conf < 0.68 or _is_garbage_lines(out)):
                    best_script, best_conf, best_out = cur_script, avg_conf, out
                    for cand in ("latin", "zh", "ko", "ru"):
                        if cand == cur_script:
                            continue
                        try:
                            c_boxes, c_conf, c_out = self._run_on_image_locked(im, cand)
                        except Exception:
                            # Çevrimdışı PC'de ikincil model önbellekte yoksa sessizce geç
                            continue
                        if c_boxes > 0 and c_conf >= 0.65 and c_conf >= avg_conf + 0.10 and c_conf > best_conf and not _is_garbage_lines(c_out):
                            best_script, best_conf, best_out = cand, c_conf, c_out
                    self._probe_wait = 5.0 if best_script != cur_script else min(60.0, self._probe_wait * 2)
                    self._next_probe_at = time.monotonic() + self._probe_wait
                    self._auto_locked_script = best_script
                    out = best_out
            return True, out, ""
        except Exception as e:
            return False, [], f"RapidOCR: {e}"


_NON_LATIN_RE = re.compile(r"[\u0370-\u05ff\u0600-\u06ff\u0900-\u097f\u0e00-\u0e7f\u3040-\u30ff\u4e00-\u9fff\uac00-\ud7af]")
_NON_EN_LATIN_RE = re.compile(r"[äöüßÄÖÜéèêëàâçñáíóúýğşıİçöüčćžšđłńśźżőűãõ]")

_NLLB_LANG_MAP: Dict[str, str] = {
    "tr": "tur_Latn",
    "en": "eng_Latn",
    "ja": "jpn_Jpan",
    "jp": "jpn_Jpan",
    "zh": "zho_Hans",
    "zh-cn": "zho_Hans",
    "zh-hans": "zho_Hans",
    "zh-sg": "zho_Hans",
    "zh-tw": "zho_Hant",
    "zh-hk": "zho_Hant",
    "zh-hant": "zho_Hant",
    "ko": "kor_Hang",
    "ru": "rus_Cyrl",
    "de": "deu_Latn",
    "fr": "fra_Latn",
    "es": "spa_Latn",
    "it": "ita_Latn",
    "pt": "por_Latn",
    "pt-br": "por_Latn",
    "pt-pt": "por_Latn",
    "ar": "arb_Arab",
    "el": "ell_Grek",
    "th": "tha_Thai",
    "hi": "hin_Deva",
    "pl": "pol_Latn",
    "nl": "nld_Latn",
    "uk": "ukr_Cyrl",
    "vi": "vie_Latn",
    "id": "ind_Latn",
    "sv": "swe_Latn",
    "cs": "ces_Latn",
    "ro": "ron_Latn",
    "hu": "hun_Latn",
    "fa": "pes_Arab",
    "he": "heb_Hebr",
    "iw": "heb_Hebr",
    "bg": "bul_Cyrl",
    "fi": "fin_Latn",
    "da": "dan_Latn",
    "no": "nob_Latn",
    "nb": "nob_Latn",
    "sk": "slk_Latn",
    "hr": "hrv_Latn",
    "sr": "srp_Cyrl",
    "ca": "cat_Latn",
    "ms": "zsm_Latn",
    "tl": "tgl_Latn",
    "fil": "tgl_Latn",
    "bn": "ben_Beng",
    "ur": "urd_Arab",
    "ta": "tam_Taml",
    "te": "tel_Telu",
    "az": "azj_Latn",
    "ka": "kat_Geor",
    "hy": "hye_Armn",
    "et": "est_Latn",
    "lv": "lvs_Latn",
    "lt": "lit_Latn",
    "sl": "slv_Latn",
    "sq": "als_Latn",
    "mk": "mkd_Cyrl",
    "be": "bel_Cyrl",
    "kk": "kaz_Cyrl",
    "uz": "uzn_Latn",
    "mn": "khk_Cyrl",
    "my": "mya_Mymr",
    "km": "khm_Khmr",
    "lo": "lao_Laoo",
    "ne": "npi_Deva",
    "si": "sin_Sinh",
    "sw": "swh_Latn",
    "af": "afr_Latn",
    "am": "amh_Ethi", "as": "asm_Beng", "ay": "ayr_Latn", "bho": "bho_Deva", "bm": "bam_Latn", "bs": "bos_Latn",
    "ceb": "ceb_Latn", "ckb": "ckb_Arab", "cy": "cym_Latn", "ee": "ewe_Latn", "eo": "epo_Latn", "ga": "gle_Latn",
    "gd": "gla_Latn", "gn": "grn_Latn", "gu": "guj_Gujr", "ha": "hau_Latn", "ht": "hat_Latn", "ig": "ibo_Latn",
    "ilo": "ilo_Latn", "jv": "jav_Latn", "jw": "jav_Latn", "kn": "kan_Knda", "ku": "kmr_Latn", "ky": "kir_Cyrl",
    "lb": "ltz_Latn", "lg": "lug_Latn", "ln": "lin_Latn", "lus": "lus_Latn", "mai": "mai_Deva", "mg": "plt_Latn",
    "mi": "mri_Latn", "ml": "mal_Mlym", "mr": "mar_Deva", "mt": "mlt_Latn", "nso": "nso_Latn", "ny": "nya_Latn",
    "om": "gaz_Latn", "or": "ory_Orya", "pa": "pan_Guru", "ps": "pbt_Arab", "qu": "quy_Latn", "rw": "kin_Latn",
    "sa": "san_Deva", "sd": "snd_Arab", "sm": "smo_Latn", "sn": "sna_Latn", "so": "som_Latn", "st": "sot_Latn",
    "su": "sun_Latn", "tg": "tgk_Cyrl", "ti": "tir_Ethi", "tk": "tuk_Latn", "ts": "tso_Latn", "tt": "tat_Cyrl",
    "ug": "uig_Arab", "xh": "xho_Latn", "yi": "ydd_Hebr", "yo": "yor_Latn", "zu": "zul_Latn", "ak": "aka_Latn",
    "eu": "eus_Latn",
    "gl": "glg_Latn",
    "is": "isl_Latn",
}

_NLLB_EXACT_RE = re.compile(r"^[a-z]{3}_[A-Z][a-z]{3}$")
_JA_KANA_RE = re.compile(r"[\u3040-\u30ff]")
_KO_HANGUL_RE = re.compile(r"[\uac00-\ud7af\u1100-\u11ff]")
_ZH_CJK_RE = re.compile(r"[\u4e00-\u9fff]")
_CYRILLIC_RE = re.compile(r"[\u0400-\u04ff]")
_UK_SPEC_RE = re.compile(r"[іїєґІЇЄҐ]")
_ARABIC_RE = re.compile(r"[\u0600-\u06ff]")
_FA_SPEC_RE = re.compile(r"[پچژگ]")
_GREEK_RE = re.compile(r"[\u0370-\u03ff]")
_THAI_RE = re.compile(r"[\u0e00-\u0e7f]")
_DEVA_RE = re.compile(r"[\u0900-\u097f]")


def _to_nllb_code(lang_code: str) -> Optional[str]:
    raw = (lang_code or "").strip()
    if not raw:
        return None
    if _NLLB_EXACT_RE.match(raw):
        return raw
    k = raw.lower().replace("_", "-")
    if k in _NLLB_LANG_MAP:
        return _NLLB_LANG_MAP[k]
    base = k.split("-")[0]
    return _NLLB_LANG_MAP.get(base)


def _detect_nllb_src(texts: List[str], src_hint: str = "auto") -> str:
    joined = " ".join(texts or [])
    hint = (src_hint or "auto").strip().lower().replace("_", "-")

    # Japonca kana varsa (örn. auto-OCR 'zh' kilidi altında) doğrudan Japonca seç
    if _JA_KANA_RE.search(joined):
        return "jpn_Jpan"

    if hint not in ("", "auto", "latin", "cyrillic", "arabic", "devanagari"):
        mapped = _to_nllb_code(hint)
        if mapped:
            return mapped

    if _KO_HANGUL_RE.search(joined):
        return "kor_Hang"
    if _ZH_CJK_RE.search(joined):
        return "zho_Hans"
    if _CYRILLIC_RE.search(joined):
        return "ukr_Cyrl" if _UK_SPEC_RE.search(joined) else "rus_Cyrl"
    if _ARABIC_RE.search(joined):
        return "pes_Arab" if _FA_SPEC_RE.search(joined) else "arb_Arab"
    if _GREEK_RE.search(joined):
        return "ell_Grek"
    if _THAI_RE.search(joined):
        return "tha_Thai"
    if _DEVA_RE.search(joined):
        return "hin_Deva"

    # Latin dilleri için aksan & belirgin karakter ipuçları
    if re.search(r"[ğşıİĞŞ]", joined):
        return "tur_Latn"
    if re.search(r"[ß]", joined):
        return "deu_Latn"
    if re.search(r"[ñÑ¿¡]", joined):
        return "spa_Latn"
    if re.search(r"[ãõÃÕ]", joined):
        return "por_Latn"
    if re.search(r"[œæŒÆ]", joined):
        return "fra_Latn"
    if re.search(r"[ąćęłńśźżĄĆĘŁŃŚŹŻ]", joined):
        return "pol_Latn"

    low = f" {joined.lower()} "
    if re.search(r"[äöüÄÖÜ]", joined) and re.search(r"\b(der|die|das|und|ist|nicht|ich|ein|eine|mit|für|auf|zu)\b", low):
        return "deu_Latn"
    if re.search(r"[éèêëàâçùûîï]", low) and re.search(r"\b(le|la|les|des|est|pas|vous|nous|dans|pour|avec|une|je|très|c'est)\b", low):
        return "fra_Latn"
    if re.search(r"[áéíóúü]", low) and re.search(r"\b(el|la|los|las|que|por|para|con|una|está|dónde|pero)\b", low):
        return "spa_Latn"
    if re.search(r"[áâàéêíóôúç]", low) and re.search(r"\b(você|para|com|uma|está|onde|não|são|mais)\b", low):
        return "por_Latn"

    return "eng_Latn"


class OfflineCt2Translator:
    """CTranslate2 INT8 yerel çevrimdışı çevirici: NLLB-200 (200 dil) + hızlı EN->TR (opus-en-tr ~30 ms)."""

    MODELS = (OPUS_EN_TR, NLLB_200)

    def __init__(self) -> None:
        self._lock = threading.Lock()
        self._translator = None
        self._sp_src = None
        self._sp_tgt = None
        self._nllb_translator = None
        self._nllb_sp = None
        self.model_dir = find_model(OPUS_EN_TR)
        self.nllb_dir = find_model(NLLB_200)
        self.available = False
        try:
            import ctranslate2  # noqa: F401
            import sentencepiece  # noqa: F401
            self.available = True
        except Exception:
            self.available = False

    def is_opus_ready(self) -> bool:
        return bool(self.model_dir)

    def is_nllb_ready(self) -> bool:
        return bool(self.nllb_dir)

    def is_any_ready(self) -> bool:
        return self.is_nllb_ready() or self.is_opus_ready()

    def missing_models(self) -> List[ModelSpec]:
        if not self.available:
            return []
        return [m for m, d in zip(self.MODELS, (self.model_dir, self.nllb_dir)) if not d]

    def download(self, spec: ModelSpec, **kw) -> Tuple[bool, str]:
        ok, err = download_model(spec, **kw)
        if ok:
            self.model_dir, self.nllb_dir = find_model(OPUS_EN_TR), find_model(NLLB_200)
        return ok, err

    def _ensure_opus_loaded(self) -> bool:
        if self._translator is not None:
            return True
        if not self.available or not self.is_opus_ready():
            return False
        import ctranslate2
        import sentencepiece as spm

        self._translator = ctranslate2.Translator(
            self.model_dir, device="cpu", compute_type="int8", intra_threads=4
        )
        self._sp_src = spm.SentencePieceProcessor(model_file=os.path.join(self.model_dir, "source.spm"))
        self._sp_tgt = spm.SentencePieceProcessor(model_file=os.path.join(self.model_dir, "target.spm"))
        return True

    def _ensure_nllb_loaded(self) -> bool:
        if self._nllb_translator is not None:
            return True
        if not self.available or not self.is_nllb_ready():
            return False
        import ctranslate2
        import sentencepiece as spm

        self._nllb_translator = ctranslate2.Translator(
            self.nllb_dir, device="cpu", compute_type="int8", intra_threads=4
        )
        self._nllb_sp = spm.SentencePieceProcessor(model_file=os.path.join(self.nllb_dir, "sentencepiece.bpe.model"))
        return True

    def warmup(self) -> None:
        try:
            with self._lock:
                if self.is_opus_ready():
                    self._ensure_opus_loaded()
                if self.is_nllb_ready():
                    self._ensure_nllb_loaded()
        except Exception:
            pass

    @staticmethod
    def _to_nllb_code(lang_code: str) -> Optional[str]:
        return _to_nllb_code(lang_code)

    @staticmethod
    def _detect_nllb_src(texts: List[str], src_hint: str = "auto") -> str:
        return _detect_nllb_src(texts, src_hint)

    @staticmethod
    def is_suitable_for_en_tr(texts: List[str], dst: str, src_lang: str = "auto") -> bool:
        if not texts or (dst or "").lower().split("-")[0] != "tr":
            return False
        sl = (src_lang or "auto").lower().split("-")[0]
        if sl not in ("", "auto", "en", "latin"):
            return False
        joined = " ".join(texts)
        if _NON_LATIN_RE.search(joined):
            return False
        if len(_NON_EN_LATIN_RE.findall(joined)) >= 2:
            return False
        return True

    def translate_batch(self, texts: List[str], dst: str, src_lang: str = "auto") -> Optional[List[str]]:
        if not texts:
            return []

        # 1) Hızlı yol (~30 ms): opus-en-tr diskte hazırsa ve metin EN->TR için uygunsa
        if self.is_opus_ready() and self.is_suitable_for_en_tr(texts, dst, src_lang) and not (
            self.is_nllb_ready() and _detect_nllb_src(texts, src_lang) != "eng_Latn"
        ):
            with self._lock:
                if self._ensure_opus_loaded():
                    toks = [self._sp_src.encode(t, out_type=str) + ["</s>"] for t in texts]
                    outs = self._translator.translate_batch(toks, beam_size=1, max_decoding_length=160)
                    results: List[str] = []
                    for src, o in zip(texts, outs):
                        hyp = [tk for tk in o.hypotheses[0] if tk not in ("</s>", "<pad>", "<unk>")]
                        dec = self._sp_tgt.decode(hyp).strip()
                        results.append(dec or src)
                    return results

        # 2) Evrensel çevrimdışı yol (200 dil): NLLB-200-distilled-600M CT2 INT8
        if self.is_nllb_ready():
            dst_nllb = _to_nllb_code(dst)
            if not dst_nllb:
                return None
            src_nllb = _detect_nllb_src(texts, src_lang)
            if src_nllb == dst_nllb:
                return list(texts)
            with self._lock:
                if not self._ensure_nllb_loaded():
                    return None
                toks = [[src_nllb] + self._nllb_sp.encode(t, out_type=str) + ["</s>"] for t in texts]
                prefixes = [[dst_nllb]] * len(texts)
                outs = self._nllb_translator.translate_batch(
                    toks, target_prefix=prefixes, beam_size=1, max_decoding_length=180
                )
                results = []
                for src, o in zip(texts, outs):
                    hyp = list(o.hypotheses[0])
                    if hyp and hyp[0] == dst_nllb:
                        hyp = hyp[1:]
                    hyp = [tk for tk in hyp if tk not in ("</s>", "<pad>", "<unk>")]
                    dec = self._nllb_sp.decode(hyp).strip()
                    results.append(dec or src)
                return results

        return None
