"""iPhone: uygulamayı simülatörde açar, köprüye gerçek bir kare gönderir ve ekran görüntüsü alır (GitHub derlemesi çalıştırır).

    python3 tests/ios_sim.py <TranslateNX.app> <görüntü klasörü>
"""
import json
import os
import subprocess
import sys
import time
import urllib.request
from pathlib import Path

APP, OUT = sys.argv[1], Path(sys.argv[2])
ID = "com.sertay.translatenx"
BASE = "http://127.0.0.1:8765"  # simülatör Mac'in ağını kullanır
OUT.mkdir(parents=True, exist_ok=True)
problems = []


def sim(*args: str, page: str = "live") -> str:
    env = {**os.environ, "SIMCTL_CHILD_TNX_PAGE": page}
    return subprocess.run(["xcrun", "simctl", *args], check=True, capture_output=True, text=True, timeout=400, env=env).stdout


def ask(path: str, body: bytes | None = None, kind: str = "image/jpeg") -> dict:
    req = urllib.request.Request(BASE + path, body, {"Content-Type": kind})
    with urllib.request.urlopen(req, timeout=40) as r:
        return json.load(r)


def ready(what: str) -> bool:
    end = time.time() + 60
    while time.time() < end:
        try:
            print(what, ask("/ping"), flush=True)
            return True
        except OSError:
            time.sleep(1)
    problems.append(f"{what}: köprü yanıt vermedi")
    return False


def shot(name: str) -> None:
    path = OUT / f"{name}.png"
    sim("io", "booted", "screenshot", str(path))
    print(path, path.stat().st_size, flush=True)
    if path.stat().st_size < 100_000:  # tek renk ekran
        problems.append(f"{name}: sayfa boş görünüyor")


def pick() -> tuple:
    """Seçili Xcode'un desteklediği en yeni iOS'un iPhone Pro'su"""
    sdk = subprocess.run(["xcrun", "--sdk", "iphonesimulator", "--show-sdk-version"], check=True, capture_output=True, text=True).stdout
    newest = tuple(int(n) for n in sdk.split("."))[:2]
    devices = json.loads(sim("list", "devices", "available", "-j"))["devices"]
    found = [(tuple(int(n) for n in runtime.rsplit("iOS-", 1)[1].split("-"))[:2], d["name"], d["udid"])
             for runtime, items in devices.items() if "iOS-" in runtime for d in items if d["name"].startswith("iPhone")]
    return max(found, key=lambda d: (d[0] <= newest, d[0], d[1].endswith("Pro"), d[1]))


def why() -> str:
    """Uygulamanın son iletileri ve varsa çökme raporu"""
    out = []
    for f in sorted(Path.home().glob("Library/Logs/DiagnosticReports/TranslateNX*.ips"))[-1:]:
        report = json.loads(f.read_text().split("\n", 1)[1])
        out += [f"ÇÖKTÜ {report.get('exception')} {report.get('termination')} {report.get('asi')}"]
        thread = next((t for t in report["threads"] if t.get("triggered")), {"frames": []})
        out += ["  " + str(fr.get("symbol", fr.get("imageOffset"))) for fr in thread["frames"][:15]]
    log = subprocess.run(["xcrun", "simctl", "spawn", "booted", "log", "show", "--last", "4m", "--style", "compact",
                          "--predicate", 'process == "TranslateNX"'], capture_output=True, text=True, timeout=120).stdout.splitlines()
    (OUT / "gunluk.txt").write_text("\n".join(log))
    bad = [s[:300] for s in log if any(w in s.lower() for w in ("exception", "fatal", "kotlin", " e  ", "failed", "error"))]
    return "\n".join(out + bad[-25:])


def run() -> None:
    version, name, udid = pick()
    print("cihaz:", name, version, flush=True)
    sim("bootstatus", udid, "-b")
    sim("install", udid, APP)
    sim("launch", udid, ID)
    if ready("açılış"):
        settings = {"dst_lang": "tr", "ui_lang": "en", "translate_mode": "fullscreen", "quick_hotkey": "l3_r3", "bridge_instant_sub": "on",
                    "trans_cache": "on", "overlay_style": "cinema", "overlay_opacity": "85", "overlay_box_color": "black",
                    "overlay_text_color": "auto", "overlay_font_scale": "auto", "overlay_box_pad": "normal", "overlay_dual": "off",
                    "ocr_api": "vision", "translate_api": "mymemory"}
        ask("/settings", json.dumps({"ack": 0, "settings": settings}).encode(), "application/json")
        try:
            answer = ask("/translate?dst=tr", (Path(__file__).parent / "ios_frame.jpg").read_bytes())
            print("çeviri:", json.dumps(answer, ensure_ascii=False), flush=True)
        except OSError as e:
            answer = e
            problems.append(f"kare: {e}")
        # Apple yazı okuma her simülatörde çalışmaz; okumanın kendisini macosArm64Test sınar
        if "gate" not in str(answer):
            print(f"\n::warning title=Kare okunamadı::{str(answer)[:1500]}")
    time.sleep(4)
    shot("canli")
    for page in ("settings", "switch"):
        sim("terminate", udid, ID)
        sim("launch", udid, ID, page=page)
        ready(page)
        time.sleep(4)
        shot(page)
    # Arka plana gidip dönünce köprü yeniden çalışmalı
    sim("launch", udid, "com.apple.mobilesafari")
    time.sleep(40)
    sim("launch", udid, ID)
    ready("dönüş")


try:
    run()
except subprocess.SubprocessError as e:
    problems.append(f"{e} {getattr(e, 'stderr', '')}")
if problems:
    print("\n::error title=Simülatör::" + "\n".join([*problems, why()]).replace("%", "%25").replace("\n", "%0A"))
sys.exit(bool(problems))
