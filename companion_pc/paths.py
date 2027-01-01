"""Ayarların, modellerin ve inen güncellemenin durduğu klasör."""
import os
import sys


def data_dir(*parts: str) -> str:
    base = os.environ.get("LOCALAPPDATA") or os.path.expanduser(
        "~/Library/Application Support" if sys.platform == "darwin" else "~")
    return os.path.join(base, "TranslateNX", *parts)
