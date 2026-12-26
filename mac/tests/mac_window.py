"""Mac: gerçek pencereyi açar, sayfanın yüklendiğini denetler ve görüntüsünü kaydeder (GitHub derlemesi çalıştırır).

    python tests/mac_window.py <çıktı.png>
"""
import json
import os
import sys
import tempfile
import threading
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "companion_pc"))
home = tempfile.mkdtemp()
os.environ["LOCALAPPDATA"] = home
os.makedirs(os.path.join(home, "TranslateNX"))
Path(home, "TranslateNX/bridge_config.json").write_text(
    json.dumps({"port": 18765, "auto_models": False, "check_updates": False, "ui_lang": "tr"}))

import webview  # noqa: E402
import app_gui  # noqa: E402

text = ""


def snapshot(window, path: str) -> None:
    from PyObjCTools import AppHelper
    from webview.platforms.cocoa import BrowserView
    import AppKit
    done = threading.Event()

    def got(image, _error):
        if image is not None:
            rep = AppKit.NSBitmapImageRep.imageRepWithData_(image.TIFFRepresentation())
            rep.representationUsingType_properties_(AppKit.NSBitmapImageFileTypePNG, None).writeToFile_atomically_(path, True)
        done.set()

    view = BrowserView.instances[window.uid].webview
    AppHelper.callAfter(lambda: view.takeSnapshotWithConfiguration_completionHandler_(None, got))
    done.wait(15)


def look() -> None:
    global text
    try:
        while not webview.windows:
            time.sleep(0.1)
        window = webview.windows[0]
        window.events.loaded.wait(30)
        end = time.time() + 20
        while time.time() < end and not text:
            text = window.evaluate_js("(document.querySelector('aside') || {}).innerText || ''") or ""
            time.sleep(0.3)
        time.sleep(1)
        snapshot(window, os.path.abspath(sys.argv[1]))
    finally:
        webview.windows[0].destroy()


threading.Thread(target=look, daemon=True).start()
threading.Timer(90, lambda: os._exit(2)).start()  # pencere hiç açılmazsa derleme beklemesin
app_gui.main()
print("menü:", text.replace("\n", " | "), flush=True)
os._exit(0 if "Canlı çeviri" in text else 1)
