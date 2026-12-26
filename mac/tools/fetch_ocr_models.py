"""Yazı okuma modellerini rapidocr klasörüne indirir ki pakete girsinler (PyInstaller'dan önce).

  python tools/fetch_ocr_models.py
"""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "companion_pc"))
from local_engines import RapidOcrEngine  # noqa: E402

engine = RapidOcrEngine()
for script in ("latin", "zh", "ko", "ru"):  # otomatik okumanın kullandıkları
    engine._get_engine(script)
    print(script, "tamam", flush=True)
