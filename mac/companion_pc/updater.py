"""GitHub'daki yeni sürümü bulur, indirir ve kurar.

Program tek exe olarak dağıtılır (launcher/Launcher.cs). İndirilen yeni exe `--update <pid>` ile çalıştırılır: bu
programın kapanmasını bekler, kendi içindekini kurar, kullanıcının elindeki exe'yi yeniler ve programı yeniden açar.
Olmazsa eski sürümü `--update-failed` ile açar. macOS'ta aynı işi mac.py yapar.
"""
import ctypes
import json
import os
import re
import shutil
import subprocess
import sys
import time
import urllib.error
import urllib.request
from typing import Callable, NamedTuple, Optional, Tuple

from i18n import T
from model_store import Paused, error_text, fetch
from paths import data_dir

if sys.platform == "darwin":
    import mac

LATEST = "https://api.github.com/repos/sertay1/TranslateNX/releases/latest"
PAGE = "https://github.com/sertay1/TranslateNX/releases/latest"
FILES = "https://github.com/sertay1/TranslateNX/releases/download/"
PACKAGE = r"[\w.-]*_mac[\w.-]*\.dmg" if sys.platform == "darwin" else r"[\w.-]*_pc[\w.-]*\.exe"
RETRY = 2.0   # sn
FAILED_ARG = "--update-failed"


class Release(NamedTuple):
    version: str      # "2.6.0"
    url: str = ""     # bu bilgisayarın paketi; sürümde yoksa boş
    name: str = ""
    size: int = 0
    sha256: str = ""


def parse_version(text: str) -> Tuple[int, ...]:
    m = re.search(r"(\d+)\.(\d+)(?:\.(\d+))?", text)
    return tuple(int(n or 0) for n in m.groups()) if m else ()


def is_newer(latest: str, current: str) -> bool:
    return parse_version(latest) > parse_version(current)


def parse_release(data: dict) -> Release:
    """Bu bilgisayarın paketi: TranslateNX_PC.exe veya TranslateNX_Mac.dmg."""
    version = ".".join(map(str, parse_version(str(data.get("tag_name", "")))))
    if not version:
        raise ValueError(T("Unexpected response"))
    for a in data.get("assets") or []:
        name, url = str(a.get("name", "")), str(a.get("browser_download_url", ""))
        if re.fullmatch(PACKAGE, name, re.I) and url.startswith(FILES):
            digest = str(a.get("digest") or "")
            return Release(version, url, name, int(a.get("size", 0)), digest[7:] if digest.startswith("sha256:") else "")
    return Release(version)


def latest() -> Tuple[Optional[Release], str]:
    """Dönüş: (sürüm, hata metni)"""
    req = urllib.request.Request(LATEST, headers={"User-Agent": "TranslateNX", "Accept": "application/vnd.github+json"})
    try:
        with urllib.request.urlopen(req, timeout=15) as r:
            return parse_release(json.load(r)), ""
    except urllib.error.HTTPError as e:
        return None, T("Request limit exceeded") if e.code in (403, 429) else f"HTTP {e.code}"
    except Exception as e:
        return None, error_text(e)


# ── İndirme ────────────────────────────────────────────────────

def can_install() -> bool:
    return bool(getattr(sys, "frozen", False)) and (sys.platform != "darwin" or mac.can_install())


def download_dir() -> str:
    return data_dir("update")


def download(rel: Release, on_progress: Callable[[int, int], None], should_stop: Callable[[], bool],
             is_busy: Callable[[], bool] = lambda: False) -> str:
    """Kaldığı yerden devam eder; dönüş: inen paket."""
    os.makedirs(download_dir(), exist_ok=True)
    path = os.path.join(download_dir(), f"{rel.version}_{rel.name}")
    done = 0

    def on_bytes(n: int) -> None:
        nonlocal done
        done += n
        on_progress(min(done, rel.size), rel.size)

    need_space(download_dir(), 3 * rel.size)  # paket + içinden çıkacaklar
    fails = 0
    while True:
        done = 0
        have = _size(path + ".part")
        try:
            fetch(rel.url, path, rel.size, rel.sha256, on_bytes, should_stop, is_busy)
            return path
        except OSError:
            # Bağlantı koptu: kaldığı yerden sürdür, üç kez üst üste hiç ilerlemezse bırak
            fails = 0 if _size(path + ".part") > have else fails + 1
            if fails == 3:
                raise
            for _ in range(int(RETRY * 4)):
                if should_stop():
                    raise Paused() from None
                time.sleep(0.25)


def _size(path: str) -> int:
    return os.path.getsize(path) if os.path.isfile(path) else 0


def need_space(folder: str, size: int) -> None:
    need = size + (200 << 20)
    if shutil.disk_usage(folder).free < need:
        raise RuntimeError(T("Not enough disk space ({0} MB needed)", need >> 20))


# ── Kurma ───────────────────────────────────────────────────────

def _run(exe: str, *args: str) -> None:
    # Paketlenmiş program ortamına ve DLL aramasına kendi klasörünü yazar; yenisi onları devralmasın
    env = dict(os.environ, PYINSTALLER_RESET_ENVIRONMENT="1")
    ctypes.windll.kernel32.SetDllDirectoryW(None)
    subprocess.Popen([exe, *args], cwd=os.path.dirname(exe), env=env, close_fds=True)


def start_install(package: str) -> None:
    """Yeni paketi kurucu olarak başlatır; çağıran program hemen kapanmalıdır."""
    if sys.platform == "darwin":
        mac.install(package)
        return
    _run(package, "--update", str(os.getpid()))


def clean_up(current: str) -> None:
    """Açılışta: kurulmuş sürümlerin paketlerini siler. Kurucu birkaç saniye daha açık olabilir."""
    if not can_install():
        return
    if sys.platform == "darwin":
        mac.clean_up()
    if not os.path.isdir(download_dir()):
        return
    old = [os.path.join(download_dir(), n) for n in os.listdir(download_dir()) if not is_newer(n, current)]
    for _ in range(60):
        for path in old:
            try:
                os.remove(path)
            except OSError:
                pass
        old = [p for p in old if os.path.exists(p)]
        if not old:
            return
        time.sleep(0.5)
