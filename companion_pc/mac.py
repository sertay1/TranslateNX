"""Yalnızca macOS: açılış ayarları ve güncellemenin kurulması."""
import faulthandler
import os
import shutil
import signal
import subprocess
import sys
import tempfile

APP = "TranslateNX.app"

# Program açıkken kendi paketi değiştirilemez: kapanmasını bekler, yenisini yerine koyar, olmazsa eskisini geri getirir
_SWAP = """
while kill -0 "$1" 2>/dev/null; do sleep 0.2; done
if mv "$2" "$2.old"; then
  if mv "$2.new" "$2"; then open "$2"; exit; fi
  mv "$2.old" "$2"
fi
open "$2" --args --update-failed
"""
_activity = None


def prepare() -> None:
    """Pencere açılmadan önce, ana iş parçacığında."""
    global _activity
    faulthandler.register(signal.SIGUSR1)  # takılırsa nerede beklediğini yazdırır (tests/mac_package.py)
    import certifi
    # Paketlenmiş Python'un kök sertifikaları yoktur
    os.environ.setdefault("SSL_CERT_FILE", certifi.where())
    import AppKit
    AppKit.NSApplication.sharedApplication().setAppearance_(
        AppKit.NSAppearance.appearanceNamed_("NSAppearanceNameDarkAqua"))
    # Oyun oynanırken pencere hep arkadadır: App Nap yavaşlatmasın, Mac kendiliğinden uyumasın.
    # NSActivityUserInitiated | NSActivityLatencyCritical
    _activity = AppKit.NSProcessInfo.processInfo().beginActivityWithOptions_reason_(
        0x00FFFFFF | 0xFF00000000, "TranslateNX bridge")


def app_bundle() -> str:
    """Çalışan .app'in yolu; paketlenmemişse boş."""
    path = os.path.abspath(sys.executable)
    for _ in range(3):  # TranslateNX.app/Contents/MacOS/TranslateNX
        path = os.path.dirname(path)
    return path if path.endswith(".app") else ""


def can_install() -> bool:
    """macOS indirilen programı Uygulamalar'a taşınana kadar salt okunur geçici bir yerden çalıştırır."""
    app = app_bundle()
    return bool(app) and "/AppTranslocation/" not in app and all(os.access(p, os.W_OK) for p in (app, os.path.dirname(app)))


def install(dmg: str) -> None:
    """Yeni sürümü yanına kopyalar; çağıran program kapanınca yerine geçer ve açılır."""
    app = app_bundle()
    new = app + ".new"
    clean_up()
    mount = tempfile.mkdtemp(prefix="TranslateNX-")
    try:
        _run("hdiutil", "attach", dmg, "-nobrowse", "-readonly", "-noautoopen", "-mountpoint", mount)
        try:
            _run("ditto", os.path.join(mount, APP), new)
        finally:
            subprocess.run(["hdiutil", "detach", mount, "-force"], capture_output=True)
        subprocess.Popen(["/bin/sh", "-c", _SWAP, "sh", str(os.getpid()), app], start_new_session=True,
                         stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    except BaseException:
        shutil.rmtree(new, ignore_errors=True)
        raise
    finally:
        try:
            os.rmdir(mount)
        except OSError:
            pass


def _run(*cmd: str) -> None:
    r = subprocess.run(cmd, capture_output=True, text=True, errors="replace")
    if r.returncode:
        raise RuntimeError(r.stderr.strip()[-200:] or f"{cmd[0]}: {r.returncode}")


def clean_up() -> None:
    app = app_bundle()
    for path in (app + ".new", app + ".old") if app else ():
        shutil.rmtree(path, ignore_errors=True)
