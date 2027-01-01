"""Çevrimdışı çeviri modellerini indirir ve yerlerini bulur (kaldığı yerden devam, SHA-256 denetimi)."""
import hashlib
import os
import shutil
import sys
import time
import urllib.error
import urllib.request
from typing import Callable, List, NamedTuple, Optional, Tuple

from i18n import T
from paths import data_dir

HF_BASE = "https://huggingface.co"


class ModelFile(NamedTuple):
    name: str
    size: int
    sha256: str = ""   # boşsa yalnızca boyut denetlenir (küçük metin dosyaları)


class ModelSpec(NamedTuple):
    folder: str
    label: str
    repo: str
    revision: str
    files: Tuple[ModelFile, ...]   # model.bin en sonda: o yerindeyse klasör tamdır

    @property
    def size(self) -> int:
        return sum(f.size for f in self.files)


OPUS_EN_TR = ModelSpec(
    "opus-en-tr", "EN → TR", "VoragoStudios/gct-opus-mt-tc-big-en-tr-ct2",
    "db49d0e3e7a42967de5803d84e498bb9876f7d23", (
        ModelFile("config.json", 233),
        ModelFile("shared_vocabulary.json", 1170026),
        ModelFile("source.spm", 796953, "180d3f94ddfee5585d78b702290ded0f4f9bd40f299349c8383b32a579fefad4"),
        ModelFile("target.spm", 833391, "cd0c475692178b6c626aadaef01bd8f98d8053946938e4e67005fc1e4811d797"),
        ModelFile("model.bin", 237977893, "a5a148aae553f2573fd1f9ba735a03385f050437f98e51f8b5c4e4f9c4de3719"),
    ))
NLLB_200 = ModelSpec(
    "nllb-200-600m", "NLLB-200", "JustFrederik/nllb-200-distilled-600M-ct2-int8",
    "302d78f00e6fdb50a1064059df7c392b735e9d05", (
        ModelFile("config.json", 159),
        ModelFile("shared_vocabulary.txt", 2568098),
        ModelFile("sentencepiece.bpe.model", 4852054, "14bb8dfb35c0ffdea7bc01e56cea38b9e3d5efcdcb9c251d6b40538e1aab555a"),
        ModelFile("model.bin", 622595991, "ed1beaf75134de7505315a5223162f56acff397eff6b50638a500d3936fe707b"),
    ))


class Paused(Exception):
    pass


def user_models_root() -> str:
    """Modeller kullanıcı profilinde durur: program klasörü yeni sürümle değişince yeniden inmez."""
    return data_dir("models")


def model_roots() -> List[str]:
    app = os.path.dirname(sys.executable) if getattr(sys, "frozen", False) else os.path.dirname(os.path.abspath(__file__))
    return [user_models_root(), os.path.join(app, "models")]


def is_complete(path: str, spec: ModelSpec) -> bool:
    try:
        return all(os.path.getsize(os.path.join(path, f.name)) == f.size for f in spec.files)
    except OSError:
        return False


def find_model(spec: ModelSpec) -> str:
    """Hazır modelin klasörü; yoksa boş metin."""
    for root in model_roots():
        path = os.path.join(root, spec.folder)
        if is_complete(path, spec):
            return path
    return ""


def error_text(e: Exception) -> str:
    if isinstance(e, urllib.error.HTTPError):
        return f"HTTP {e.code}"
    if isinstance(e, (urllib.error.URLError, TimeoutError, ConnectionError)):
        return T("Could not connect")
    if isinstance(e, PermissionError):
        return T("Access denied")
    return str(e) or type(e).__name__


def fetch(url: str, dst: str, size: int, sha256: str, on_bytes: Callable[[int], None],
          should_stop: Callable[[], bool], is_busy: Callable[[], bool]) -> None:
    """Dosyayı indirir; yarıda kalan .part'tan devam eder. Durdurulursa Paused."""
    if os.path.isfile(dst) and os.path.getsize(dst) == size:
        on_bytes(size)
        return
    part = dst + ".part"
    digest, have = hashlib.sha256(), 0
    if os.path.isfile(part) and os.path.getsize(part) <= size:
        with open(part, "rb") as r:
            for chunk in iter(lambda: r.read(1 << 20), b""):
                digest.update(chunk)
                have += len(chunk)
    if have < size:
        req = urllib.request.Request(url, headers={"User-Agent": "Mozilla/5.0", "Accept-Encoding": "identity"})
        if have:
            req.add_header("Range", f"bytes={have}-")
        with urllib.request.urlopen(req, timeout=20) as resp:
            if have and resp.status != 206:  # sunucu devam etmeyi desteklemedi: baştan
                digest, have = hashlib.sha256(), 0
            on_bytes(have)
            with open(part, "ab" if have else "wb") as w:
                while True:
                    if should_stop():
                        raise Paused()
                    chunk = resp.read(1 << 18)
                    if not chunk:
                        break
                    w.write(chunk)
                    digest.update(chunk)
                    have += len(chunk)
                    on_bytes(len(chunk))
                    if have > size:
                        break
                    if is_busy():
                        time.sleep(0.12)  # çeviri sürerken en çok ~2 MB/sn: Wi-Fi Switch'e kalsın
    else:
        on_bytes(have)
    if have < size:
        raise ConnectionError("indirme yarıda kesildi")
    if have != size or (sha256 and digest.hexdigest() != sha256):
        os.remove(part)
        raise RuntimeError(f"{T('The downloaded file is damaged')} ({os.path.basename(dst)})")
    os.replace(part, dst)


def download_model(spec: ModelSpec, on_progress: Optional[Callable[[int, int], None]] = None,
                   should_stop: Callable[[], bool] = lambda: False,
                   is_busy: Callable[[], bool] = lambda: False) -> Tuple[bool, str]:
    """Dönüş: (tamam mı, hata metni). Durdurulduysa (False, "")."""
    if find_model(spec):
        return True, ""
    folder = os.path.join(user_models_root(), spec.folder)
    done = 0

    def on_bytes(n: int) -> None:
        nonlocal done
        done += n
        if on_progress:
            on_progress(min(done, spec.size), spec.size)

    try:
        os.makedirs(folder, exist_ok=True)
        need = spec.size + (300 << 20)
        if shutil.disk_usage(folder).free < need:
            return False, T("Not enough disk space ({0} MB needed)", need >> 20)
        for f in spec.files:
            fetch(f"{HF_BASE}/{spec.repo}/resolve/{spec.revision}/{f.name}", os.path.join(folder, f.name), f.size, f.sha256,
                  on_bytes, should_stop, is_busy)
        return True, ""
    except Paused:
        return False, ""
    except Exception as e:
        return False, error_text(e)
