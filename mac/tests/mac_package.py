"""Mac: paketlenmiş programı açar, köprüye gerçek bir kare gönderip okunan yazıyı ve süreyi denetler.

    python tests/mac_package.py <TranslateNX.app>
"""
import io
import json
import os
import subprocess
import sys
import tempfile
import time
import urllib.request
from pathlib import Path

from PIL import Image, ImageDraw

URL = "http://127.0.0.1:18765"
home = Path(tempfile.mkdtemp())
(home / "TranslateNX").mkdir()
(home / "TranslateNX/bridge_config.json").write_text(
    json.dumps({"port": 18765, "auto_models": False, "check_updates": False, "ui_lang": "en"}))


def frame(text: str) -> bytes:
    im = Image.new("RGB", (1280, 720), (20, 30, 50))
    d = ImageDraw.Draw(im)
    d.rectangle((200, 520, 1080, 660), fill=(0, 0, 0))
    d.text((240, 560), text, fill=(255, 255, 255), font_size=36)
    b = io.BytesIO()
    im.save(b, "JPEG", quality=90)
    return b.getvalue()


app = subprocess.Popen([os.path.join(sys.argv[1], "Contents/MacOS/TranslateNX")], env=dict(os.environ, LOCALAPPDATA=str(home)))
try:
    start = time.time()
    while True:
        try:
            print("köprü:", json.load(urllib.request.urlopen(URL + "/ping", timeout=2)))
            break
        except OSError:
            if time.time() - start > 60 or app.poll() is not None:
                sys.exit(f"program açılmadı (kod {app.poll()})")
            time.sleep(0.5)
    print(f"açılış {time.time() - start:.1f} sn")
    time.sleep(5)  # motor ısınsın
    ok = 0
    for text in ("The gate is now open, go!", "Hello there, brave traveler!", "You found a small key.", "Press the button to continue."):
        r = json.load(urllib.request.urlopen(urllib.request.Request(URL + "/translate?dst=tr", frame(text)), timeout=60))
        print(text, "->", json.dumps(r, ensure_ascii=False)[:400])
        ok += bool(r.get("ok") and r.get("boxes"))
finally:
    app.terminate()
    app.wait(15)
sys.exit(ok < 4)
