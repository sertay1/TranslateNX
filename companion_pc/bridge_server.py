import base64
import collections
from concurrent.futures import Future, ThreadPoolExecutor
import http.client
import ipaddress
import io
import difflib
import errno
import json
import os
import re
import socket
import socketserver
import struct
import subprocess
import sys
import tempfile
import threading
import time
import urllib.parse
import urllib.request
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from typing import Callable, Dict, List, Optional, Tuple
from cloud_engines import AI_PROVIDERS, AiTranslator, run_azure_translate, run_azure_vision_ocr
from i18n import T
from local_engines import OfflineCt2Translator, RapidOcrEngine
from switch_settings import MAX_BODY as MAX_SETTINGS_BODY, SwitchSettings

try:
    from PIL import Image as _PilImage
    from PIL import ImageChops as _PilChops
except Exception:
    _PilImage = None
    _PilChops = None

DISCOVERY_UDP_PORT = 8766
DISCOVERY_MAGIC = b"TRANSLATENX_DISCOVER_V1"
DEFAULT_HTTP_PORT = 8765
FLAG_STREAM = 0x01
FLAG_RESET = 0x02
FLAG_ADVANCE = 0x04
FLAG_SCENE_HINT = 0x08
FLAG_CROP_ROI = 0x10
FLAG_INSTANT_SUB = 0x20
MAX_BOXES = 256
MAX_TEXT_BYTES = 2048


def utf8_prefix(text: str, limit: int) -> bytes:
    """En fazla limit bayt; çok baytlı karakteri ortadan kesmez."""
    raw = text.encode("utf-8")
    return raw if len(raw) <= limit else raw[:limit].decode("utf-8", "ignore").encode("utf-8")


def is_lan_client(ip: str) -> bool:
    """Köprü şifresizdir: yalnızca yerel ağdan gelen bağlantıları kabul et."""
    try:
        a = ipaddress.ip_address(ip)
        return a.is_private or a.is_loopback or a.is_link_local
    except ValueError:
        return False


def get_local_ip() -> str:
    try:
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.connect(("8.8.8.8", 80))
        ip = s.getsockname()[0]
        s.close()
        return ip
    except Exception:
        return "127.0.0.1"


def normalize_compact(text: str) -> str:
    return re.sub(r"[^a-z0-9\u0080-\uffff]+", "", text.lower())


def is_same_text_fuzzy(a: str, b: str) -> bool:
    if not a or not b:
        return False
    if a == b:
        return True
    la, lb = len(a), len(b)
    mx, mn = max(la, lb), min(la, lb)
    # Metin 1+ karakter büyüdüyse ve kısa olan uzunun önekiyse (yavaş daktilo!) ASLA aynı sayma!
    if la != lb:
        shorter, longer = (a, b) if la < lb else (b, a)
        if len(shorter) >= 3 and longer.startswith(shorter):
            return False
        if abs(la - lb) >= 2:
            pref = shorter[:max(3, len(shorter) - 1)]
            if longer.startswith(pref):
                return False
    if mn * 100 < mx * 91:
        return False
    matches = 0
    for i in range(mn):
        if a[i] == b[i] or (i + 1 < lb and a[i] == b[i + 1]) or (i > 0 and a[i] == b[i - 1]):
            matches += 1
    return matches * 100 >= mx * 93


# ─── Titreme önleyici: aynı yazının kare kare farklı okunması ekrana yansımaz (telefonda: Steady.kt) ───
def share_inside(outer: Dict, inner: Dict) -> float:
    """inner kutusunun ne kadarı outer'ın içinde (0..1)"""
    ox = min(outer["x"] + outer["w"], inner["x"] + inner["w"]) - max(outer["x"], inner["x"])
    oy = min(outer["y"] + outer["h"], inner["y"] + inner["h"]) - max(outer["y"], inner["y"])
    return max(0.0, ox) * max(0.0, oy) / max(1e-9, inner["w"] * inner["h"])


def is_part_of(part: str, whole: str) -> bool:
    """part, whole'un bir bölümü mü? (birkaç harfi yanlış okunmuş olabilir)"""
    if not part or part in whole:
        return bool(part)
    block = difflib.SequenceMatcher(None, part, whole, autojunk=False).find_longest_match(0, len(part), 0, len(whole))
    return len(part) >= 6 and block.size * 10 >= len(part) * 6


def is_similar(a: str, b: str) -> bool:
    """Aynı yazının biraz farklı okunmuş hali mi?"""
    return len(a) >= 4 and len(b) >= 4 and difflib.SequenceMatcher(None, a, b, autojunk=False).ratio() >= 0.8


def is_weak(compact: str, score: float = 1.0) -> bool:
    """Desen, ikon ya da süs yanlışlıkla yazı sanılmış olabilir: çok kısa, hep aynı harf ("IIII") veya düşük güvenli okuma"""
    if score < 0.62:
        return True
    return (len(compact) < 4 or len(set(compact)) < 3) and not any(is_cjk_char(c) for c in compact)


# ─── Özel İsim & Konuşmacı Etiketi Koruyucu (Cobra, Bancho Sushi, Zelda vb.) ───
_UI_COMMON_WORDS = frozenset({
    "start", "continue", "back", "next", "skip", "save", "load", "options", "settings", "exit", "quit",
    "cancel", "yes", "no", "ok", "okay", "confirm", "close", "open", "help", "pause", "resume", "retry",
    "menu", "map", "shop", "store", "buy", "sell", "use", "equip", "item", "items", "skill", "skills",
    "magic", "attack", "defend", "run", "wait", "talk", "speak", "examine", "check", "status", "stats",
    "party", "quest", "quests", "mission", "missions", "inventory", "weapons", "weapon", "armor",
    "journal", "log", "controls", "audio", "video", "language", "credits", "press", "hold", "move",
    "jump", "dive", "swim", "fish", "cook", "serve", "craft", "upgrade", "delete", "reset", "apply",
    "done", "ready", "play", "stop", "mute", "easy", "normal", "hard", "auto", "fast", "slow", "day",
    "night", "morning", "afternoon", "evening", "today", "tomorrow", "yesterday", "chapter", "stage",
    "floor", "room", "area", "zone", "boss", "enemy", "ally", "hero", "player", "score", "time", "money",
    "gold", "coins", "rank", "reward", "bonus", "warning", "error", "notice", "tip", "hint", "info",
    "details", "history", "search", "filter", "sort", "all", "none", "more", "less", "empty", "full",
    "locked", "unlocked", "new", "old", "rare", "epic", "legendary", "common", "accept", "decline",
    "enter", "leave", "stay", "go", "come", "look", "take", "give", "drop", "eat", "drink", "sleep",
    "rest", "heal", "revive", "trade", "repair", "select", "change", "edit", "undo", "redo", "clear",
    "remove", "add", "create", "join", "home", "world", "local", "online", "offline", "solo", "story",
    "mode", "tutorial", "practice", "training", "arcade", "campaign", "survival", "versus", "custom",
    "default", "classic", "north", "south", "east", "west", "left", "right", "up", "down", "top",
    "bottom", "center", "inside", "outside", "found", "lost", "received", "obtained", "equipped",
    "learned", "completed", "failed", "cleared", "active", "inactive", "enabled", "disabled", "on", "off",
    "true", "false", "high", "medium", "low", "ultra", "max", "min", "volume", "music", "sound", "sfx",
    "voice", "subtitles", "brightness", "fullscreen", "windowed", "vibration", "camera", "profile",
    "account", "friends", "achievements", "gallery", "extras", "manual", "guide", "about", "loading",
    "victory", "defeat", "game", "over", "level", "hello", "hey", "hi", "bye", "goodbye", "welcome",
    "please", "thanks", "thank", "sorry", "really", "what", "why", "who", "where", "when", "how",
    "here", "there", "now", "then", "never", "always", "maybe", "sure", "fine", "good", "bad", "great",
    "nice", "cool", "wow", "oh", "ah", "uh", "hm", "hmm", "huh", "listen", "careful", "hurry", "quick",
    "danger", "safe", "monday", "tuesday", "wednesday", "thursday", "friday", "saturday", "sunday",
    "january", "february", "march", "april", "may", "june", "july", "august", "september", "october",
    "november", "december", "english", "turkish", "japanese", "chinese", "korean", "french", "german",
    "spanish", "italian", "russian", "portuguese", "the", "this", "that", "these", "those", "my", "your",
    "his", "her", "our", "their", "its", "and", "but", "for", "with", "from", "into", "about", "after",
    "before", "under", "over", "again", "very", "just", "only", "also", "still", "even", "well", "too",
    "king", "queen", "prince", "princess", "lord", "lady", "sir", "captain", "chef", "doctor", "professor",
    "master", "general", "mayor", "elder", "agent", "guard", "merchant", "villager", "stranger", "unknown",
    "system", "narrator", "fish", "sushi", "shark", "ocean", "sea", "boat", "ship", "sword", "shield",
    "potion", "key", "door", "chest", "box", "bag", "ring", "stone", "crystal", "fire", "water", "ice",
    "wind", "earth", "light", "dark", "power", "energy", "health", "stamina", "mana", "oxygen", "depth",
    "weight", "price", "cost", "total", "count", "amount", "target", "goal", "next", "prev", "previous",
})

_KEEP_HONORIFICS = frozenset({"dr.", "mr.", "mrs.", "ms.", "prof.", "st."})
_ROLE_TITLES = frozenset({"princess", "prince", "king", "queen", "captain", "capt.", "chef", "sir", "lady", "lord", "master", "general", "mayor", "elder", "agent", "baron", "duke"})


_EDGE_NOISE_RE = re.compile(r"^[\s▼▲◄►▸▹●○◆◇★☆■□▪▫|_~•·]+|[\s▼▲◄►▸▹●○◆◇★☆■□▪▫|_~•·]+$")


def clean_ocr_text(text: str) -> str:
    """OCR sonrası kenar ikon gürültüsünü, satır sonu tirelerini ve bozuk kesme işaretlerini temizler."""
    t = " ".join((text or "").split()).strip()
    if not t:
        return ""
    t = _EDGE_NOISE_RE.sub("", t).strip()
    # Satır bölünmesiyle ayrılan tireli kelimeleri birleştir ("adven- ture" -> "adventure")
    t = re.sub(r"([A-Za-z]{2,})-\s+([a-z]{2,})", r"\1\2", t)
    # OCR kaynaklı boşluklu kesme işaretlerini düzelt ("don ' t" -> "don't", "Cobra ' s" -> "Cobra's")
    t = re.sub(r"([A-Za-z])\s*['’]\s*([a-z]{1,2})\b", r"\1'\2", t)
    return " ".join(t.split()).strip()


_SENT_START_NON_NAMES = frozenset({
    "well", "hey", "wait", "please", "yes", "no", "now", "then", "here", "there", "actually", "however",
    "meanwhile", "finally", "first", "second", "third", "sorry", "thanks", "thank", "look", "listen",
    "come", "oh", "ah", "uh", "ugh", "hm", "hmm", "huh", "wow", "sure", "fine", "okay", "ok", "still",
    "also", "plus", "anyway", "besides", "instead", "otherwise", "indeed", "perhaps", "maybe", "surely",
    "clearly", "honestly", "luckily", "sadly", "unfortunately", "fortunately", "therefore", "apparently",
    "obviously", "suddenly", "slowly", "quickly", "quietly", "carefully", "stop", "hold", "remember",
    "seriously", "really", "basically", "hello", "hi", "bye", "goodbye", "welcome", "alright", "right",
    "great", "good", "nice", "cool", "hey", "yo", "whoa", "oops", "phew", "man", "boy", "girl", "kid",
    "friend", "partner", "boss", "chief", "sir", "ma'am", "captain", "doctor", "professor", "chef",
})

_POSSESSIVE_COMMON = frozenset({
    "today", "tomorrow", "yesterday", "everyone", "everybody", "someone", "somebody", "anyone", "anybody",
    "nobody", "nothing", "everything", "who", "what", "where", "when", "why", "how", "that", "this",
    "there", "here", "he", "she", "it", "let", "one", "life", "world", "time", "god", "king", "queen",
    "father", "mother", "dad", "mom", "brother", "sister", "friend", "boss", "enemy", "hero", "player",
    "master", "captain", "doctor", "chef", "people", "nature", "earth", "game", "man", "woman", "boy",
    "girl", "child", "kid", "dog", "cat", "fish", "ship", "boat", "town", "city", "village", "kingdom",
})

_GRAMMAR_STOPS = frozenset({
    "the", "a", "an", "my", "your", "his", "her", "our", "their", "its", "this", "that", "these", "those",
    "in", "on", "at", "to", "for", "of", "from", "with", "by", "about", "into", "after", "before", "under",
    "over", "and", "but", "or", "so", "if", "when", "while", "as", "is", "are", "was", "were", "be", "been",
    "do", "does", "did", "can", "could", "will", "would", "should", "must", "may", "might", "have", "has",
    "had", "i", "you", "we", "they", "he", "she", "it", "not", "no", "yes", "all", "some", "any", "many",
    "most", "each", "every", "both", "few", "more", "much", "such", "only", "just", "even", "still", "also",
    "very", "too", "now", "here", "there", "then", "well", "hey", "oh", "ah", "wait", "look", "come", "go",
    "let", "take", "make", "give", "get", "find", "tell", "ask", "keep", "see", "know", "think", "feel",
    "want", "need", "try", "use", "press", "hold", "click", "select", "choose", "open", "close", "save",
    "load", "start", "new", "old", "good", "bad", "big", "small", "great", "long", "little", "next", "last",
    "first", "second", "third", "dont", "don't", "won't", "can't", "didn't", "isn't", "aren't", "wasn't",
})

_COLON_UI_LABELS = frozenset({
    "note", "tip", "hint", "warning", "alert", "notice", "quest", "mission", "objective", "target",
    "location", "area", "zone", "reward", "rewards", "system", "error", "info", "time", "score",
    "level", "stage", "status", "item", "items", "effect", "price", "cost", "total", "hp", "mp", "xp",
    "atk", "def", "spd", "controls", "goal", "task", "step", "rule", "rules", "chapter", "day",
    "quota", "name", "age", "position", "bio", "summary", "profile", "description", "author", "date",
})

# Karmaşık İngilizce cümle içinde büyük harfle yazılabilen gerçek özel isim DIŞI kelimeler
_MID_SENT_ALLOW = frozenset({
    "i", "i'm", "i've", "i'll", "i'd", "ok", "okay", "god", "mom", "dad",
    "tv", "vip", "rpg", "npc", "hp", "mp", "xp", "ai", "ui", "pc", "id", "am", "pm",
    "monday", "tuesday", "wednesday", "thursday", "friday", "saturday", "sunday",
    "january", "february", "march", "april", "may", "june", "july", "august", "september", "october",
    "november", "december", "english", "turkish", "japanese", "chinese", "korean", "french", "german",
    "spanish", "italian", "russian", "portuguese", "arabic", "greek", "latin", "american", "british",
    "mr.", "mrs.", "ms.", "dr.", "prof.", "st.", "sir", "ma'am", "lord", "lady", "king", "queen",
    "prince", "princess", "captain", "chef", "doctor", "professor", "master", "boss", "general", "mayor",
})

# Cümle başında tekil özne olarak gelebilen sıradan İngilizce isim/zamirler (karakter adı sanma!)
_COMMON_START_NOUNS = _UI_COMMON_WORDS | _SENT_START_NON_NAMES | _POSSESSIVE_COMMON | _GRAMMAR_STOPS | frozenset({
    "coffee", "tea", "milk", "juice", "beer", "wine", "soda", "food", "bread", "meat", "rice", "soup",
    "dinner", "lunch", "breakfast", "snack", "drink", "drinks", "rain", "snow", "storm", "weather",
    "traffic", "money", "work", "business", "service", "delivery", "order", "orders", "truth", "love",
    "hate", "fear", "hope", "pain", "luck", "trouble", "peace", "war", "death", "history", "science",
    "nature", "society", "police", "security", "government", "family", "friends", "humans", "monsters",
    "dragons", "vampires", "werewolves", "elves", "orcs", "demons", "angels", "ghosts", "animals",
    "cats", "dogs", "birds", "customers", "guests", "citizens", "soldiers", "guards", "things", "stuff",
    "winter", "summer", "spring", "autumn", "fall", "night", "morning", "evening", "cafe", "bar", "club",
    "house", "building", "street", "road", "bridge", "forest", "mountain", "river", "lake", "island",
    "school", "office", "hospital", "hotel", "restaurant", "kitchen", "library", "church", "castle",
    "car", "bus", "train", "plane", "bike", "phone", "computer", "book", "letter", "note", "paper",
    "son", "daughter", "wife", "husband", "uncle", "aunt", "cousin", "grandpa", "grandma", "baby",
    "everyone", "everybody", "someone", "somebody", "anyone", "anybody", "nobody", "nothing", "everything",
    "something", "mine", "yours", "ours", "theirs", "which", "whose", "whom", "whatever", "whoever",
})

# Cümle başında bir karakter adının arkasından gelen kişi-özne fiilleri ("Freya went...", "Cobra wants...")
_PERSON_ACTION_VERBS = frozenset({
    "is", "was", "has", "had", "will", "would", "can", "could", "should", "must", "might", "may",
    "did", "didn't", "doesn't", "won't", "can't", "isn't", "wasn't", "hasn't", "hadn't", "wouldn't",
    "said", "says", "asked", "asks", "told", "tells", "replied", "answered", "wants", "wanted",
    "loves", "loved", "hates", "hated", "likes", "liked", "went", "goes", "came", "comes", "left",
    "leaves", "knows", "knew", "thinks", "thought", "believes", "feels", "felt", "looks", "looked",
    "seems", "seemed", "smiled", "laughed", "cried", "yelled", "shouted", "whispered", "called",
    "invited", "ordered", "promised", "decided", "forgot", "remembered", "mentioned", "offered",
    "brought", "bought", "gave", "gives", "took", "takes", "made", "makes", "owns", "lives", "works",
    "runs", "plays", "prefers", "hopes", "needs", "needed", "tries", "tried", "found", "lost", "kept",
    "sent", "met", "saw", "heard", "speaks", "spoke", "talks", "talked", "helped", "saved", "killed",
})


class ProperNounGuard:
    """Oyun konuşmacı etiketlerini, CamelCase/BÜYÜK HARF isimleri ve cümle başı/içi özel isimleri korur."""

    def __init__(self) -> None:
        self._known: "collections.deque[str]" = collections.deque(maxlen=48)
        self._user: List[str] = []   # kullanıcının kendi listesi: her zaman korunur
        self._lock = threading.Lock()

    def remember(self, name: str) -> None:
        clean = " ".join(name.split()).strip(" :：-—")
        if not clean or len(clean) < 2 or len(clean) > 26:
            return
        variants = [clean]
        if clean.isupper() and len(clean) >= 3:
            variants.append(clean.title())
        with self._lock:
            for v in variants:
                if v not in self._known:
                    self._known.append(v)

    def set_user_names(self, raw: str) -> None:
        names = {" ".join(n.split()) for n in re.split(r"[,;\n]", raw or "")}
        self._user = sorted((n for n in names if len(n) >= 2), key=len, reverse=True)

    @property
    def user_names(self) -> List[str]:
        return self._user

    def get_known(self) -> List[str]:
        with self._lock:
            return sorted(self._known, key=len, reverse=True)

    @staticmethod
    def _is_camel_case(w: str) -> bool:
        core = w.strip(".,!?:;\"'()[]")
        if len(core) < 3 or "'" in core:
            return False
        return any(core[i].islower() and core[i + 1].isupper() for i in range(len(core) - 1))

    @staticmethod
    def _is_title_word(w: str, allow_all_caps: bool = False) -> bool:
        core = w.strip(".,!?:;\"'()[]")
        if len(core) < 2 or not core[0].isupper():
            return False
        if not allow_all_caps and core.isupper() and len(core) >= 3:
            return False
        return any(ch.isalpha() for ch in core)

    def is_speaker_nameplate(self, box: Dict, all_boxes: List[Dict]) -> bool:
        txt = " ".join(box.get("text", "").split()).strip()
        if not txt or len(txt) > 24 or int(box.get("lines", 1)) > 1:
            return False
        if any(p in txt for p in (".", "!", "?", "。", "！", "？", "…", ",", ";", "/")):
            if not re.match(r"^(?:Dr|Mr|Mrs|Ms|Prof|Capt|St)\.\s+[A-Z][a-zA-Z'\-]+$", txt):
                return False
        words = txt.split()
        if not (1 <= len(words) <= 3):
            return False
        low_all = txt.lower()
        if low_all in _UI_COMMON_WORDS or all(w.lower().strip(".") in _UI_COMMON_WORDS for w in words):
            return False

        known_low = {k.lower() for k in self.get_known()}
        if low_all in known_low:
            return True

        # Kendisinden geniş/uzun bir diyalog kutusunun hemen üstünde/yanında mı? (ALL-CAPS "COBRA", CamelCase "SertAy" dahil!)
        bx, by, bw, bh = box["x"], box["y"], box["w"], box["h"]
        b_bot = by + bh
        near_dialog = False
        for other in all_boxes:
            if other is box:
                continue
            otxt = other.get("text", "")
            if other["w"] >= bw * 1.25 and len(otxt) >= len(txt) + 4:
                dy = other["y"] - b_bot
                horiz_near = (bx <= other["x"] + other["w"] + 0.12) and (bx + bw >= other["x"] - 0.18)
                if -0.10 <= dy <= 0.42 and horiz_near:
                    near_dialog = True
                    break
                dy_below = by - (other["y"] + other["h"])
                if -0.12 <= dy_below <= 0.25 and abs(bx - other["x"]) <= 0.30 and len(words) == 1:
                    near_dialog = True
                    break

        if not all(
            self._is_title_word(w, allow_all_caps=near_dialog)
            or self._is_camel_case(w)
            or w.lower() in _KEEP_HONORIFICS
            for w in words
        ):
            return False

        if near_dialog:
            self.remember(txt)
            return True

        if len(words) == 1 and self._is_camel_case(words[0]):
            self.remember(txt)
            return True

        if len(words) >= 2 and (words[0].lower() in _KEEP_HONORIFICS or words[0].lower() in _ROLE_TITLES):
            self.remember(txt)
            return True

        if len(words) == 2 and all(w.lower() not in _UI_COMMON_WORDS for w in words):
            self.remember(txt)
            return True
        return False

    def mask_text(self, text: str, auto: bool = True) -> Tuple[str, List[Tuple[str, str]]]:
        """auto=False: yalnızca kullanıcının isim listesi korunur, tahmin yapılmaz."""
        if not text or (len(text) < 3 and not self._user):
            return text, []
        masked = text
        repls: List[Tuple[str, str]] = []
        used_idx = 1

        def add_repl(orig: str) -> str:
            nonlocal used_idx
            for tok, val in repls:
                if val == orig:
                    return tok
            tok = f"X{used_idx:03d}X"
            used_idx += 1
            repls.append((tok, orig))
            return tok

        for name in self._user:
            masked = re.sub(r"(?<!\w)" + re.escape(name) + r"(?!\w)",
                            lambda m: add_repl(m.group(0)) if m.group(0)[0] == name[0] or m.group(0).isupper() else m.group(0),
                            masked, flags=re.IGNORECASE)
        if not auto:
            return masked, repls

        # 0) Satır başında "Cobra: ..." veya "Bancho Sushi: ..." konuşmacı öneki varsa koru & öğren!
        m_spk = re.match(r"^([A-Z][A-Za-z'\-]{1,18}(?:\s+[A-Z][A-Za-z'\-]{1,18})?)(\s*:\s+)", masked)
        if m_spk:
            spk = m_spk.group(1)
            spk_words = spk.split()
            if (spk.lower() not in _COLON_UI_LABELS
                    and not all(w.lower() in _UI_COMMON_WORDS for w in spk_words)):
                self.remember(spk)
                masked = add_repl(spk) + m_spk.group(2) + masked[m_spk.end():]

        # 1) Oturum boyunca öğrenilen konuşmacı/karakter isimlerini koru (büyük/küçük harf uyumlu, cümle başında bile!)
        for name in self.get_known():
            if len(name) < 2:
                continue
            pat = r"(?<![A-Za-z0-9])" + re.escape(name) + r"(?![A-Za-z0-9])"
            if re.search(pat, masked, flags=re.IGNORECASE):
                def _repl_known(m: re.Match) -> str:
                    found = m.group(0)
                    # Sadece büyük harfle başlayan veya tamamı büyük eşleşmeleri maskele (küçük harfli ortak kelimeyi bozma!)
                    if found[0].isupper():
                        return add_repl(found)
                    return found
                masked = re.sub(pat, _repl_known, masked, flags=re.IGNORECASE)

        # 2) Dr. / Mr. / Prof. + İsim ve Unvan + İsim kalıplarını koru
        def _repl_hon(m: re.Match) -> str:
            full = m.group(0)
            self.remember(full)
            return add_repl(full)

        masked = re.sub(
            r"\b(?:Dr|Mr|Mrs|Ms|Prof|Capt|St)\.\s+[A-Z][A-Za-z]{1,20}(?:\s+[A-Z][A-Za-z]{1,20})?",
            _repl_hon,
            masked,
        )

        # Tüm cümle ALL-CAPS bağırma ("DON'T MOVE!") veya Title-Case menü ("New Game Settings") mi?
        raw_alpha = [w for w in re.findall(r"[A-Za-z']+", text) if len(w) >= 2]
        is_all_caps_line = (
            len(raw_alpha) >= 2
            and sum(1 for w in raw_alpha if w.isupper()) * 10 >= len(raw_alpha) * 7
        )
        is_title_case_line = (
            2 <= len(raw_alpha) <= 7
            and not any(ch in text for ch in ".!?,;")
            and sum(1 for w in raw_alpha if w[0].isupper()) * 10 >= len(raw_alpha) * 8
        )
        if is_all_caps_line or is_title_case_line:
            return masked, repls

        # 3) Token bazlı: CamelCase + cümle içi tüm büyük harfli özel adlar + cümle başı hitap/iyelik/kişi-özne/çoklu özel ad
        tokens = re.findall(r"[A-Za-z0-9'\-]+|[^A-Za-z0-9'\-]+", masked)
        out_toks: List[str] = []
        at_sent_start = True
        i = 0
        while i < len(tokens):
            tk = tokens[i]
            if not re.match(r"^[A-Za-z]", tk):
                out_toks.append(tk)
                if any(ch in tk for ch in ".!?:\n\"'([—–"):
                    at_sent_start = True
                i += 1
                continue

            if re.match(r"^X\d{3}X(?:'s)?$", tk):
                out_toks.append(tk)
                at_sent_start = False
                i += 1
                continue

            low = tk.lower()
            is_cap = len(tk) >= 2 and tk[0].isupper() and not tk.isupper()
            is_camel = self._is_camel_case(tk)
            is_i = low in ("i", "i'm", "i've", "i'll", "i'd")

            next_word = tokens[i + 2] if (i + 2 < len(tokens) and tokens[i + 1] == " ") else ""
            has_next_cap = (
                bool(next_word)
                and len(next_word) >= 2
                and next_word[0].isupper()
                and not next_word.isupper()
                and next_word.lower() not in _GRAMMAR_STOPS
                and not re.match(r"^X\d{3}X$", next_word)
            )

            is_possessive_name = (
                is_cap and low.endswith("'s") and len(tk) > 3
                and low[:-2] not in _POSSESSIVE_COMMON and low[:-2] not in _GRAMMAR_STOPS
            )
            is_vocative_start = (
                at_sent_start and is_cap and not is_i
                and i + 1 < len(tokens) and tokens[i + 1].startswith(",")
                and low not in _SENT_START_NON_NAMES and low not in _UI_COMMON_WORDS
            )
            is_two_word_proper = (
                is_cap and not is_i and has_next_cap and low not in _GRAMMAR_STOPS
            )
            is_of_proper = (
                is_cap and not is_i and low not in _GRAMMAR_STOPS
                and i + 4 < len(tokens) and tokens[i + 1] == " "
                and tokens[i + 2].lower() in ("of", "de", "van", "von")
                and tokens[i + 3] == " "
                and len(tokens[i + 4]) >= 2 and tokens[i + 4][0].isupper() and not tokens[i + 4].isupper()
                and tokens[i + 4].lower() not in _GRAMMAR_STOPS
            )
            is_subject_name_start = (
                at_sent_start and is_cap and not is_i and len(tk) >= 3
                and low not in _COMMON_START_NOUNS
                and next_word.lower() in _PERSON_ACTION_VERBS
            )
            is_mid_proper = (
                not at_sent_start and is_cap and not is_i and low not in _MID_SENT_ALLOW
            )

            if is_camel or is_mid_proper or is_two_word_proper or is_of_proper or is_possessive_name or is_vocative_start or is_subject_name_start:
                phrase = [tk]
                j = i + 1
                while j + 1 < len(tokens) and len(phrase) < 4:
                    sep, nxt = tokens[j], tokens[j + 1]
                    if (sep == " " and len(nxt) >= 2 and nxt[0].isupper() and not nxt.isupper()
                            and nxt.lower() not in _GRAMMAR_STOPS and not re.match(r"^X\d{3}X$", nxt)):
                        phrase.append(nxt)
                        j += 2
                    elif (
                        sep == " " and nxt.lower() in ("of", "the", "de", "van", "von")
                        and j + 3 < len(tokens) and tokens[j + 2] == " "
                        and len(tokens[j + 3]) >= 2 and tokens[j + 3][0].isupper() and not tokens[j + 3].isupper()
                        and tokens[j + 3].lower() not in _GRAMMAR_STOPS
                    ):
                        # "Planet of Peacecraft", "Legend of Zelda" gibi tek parça özel adlar!
                        phrase.append(nxt)
                        phrase.append(tokens[j + 3])
                        j += 4
                    else:
                        break
                span = " ".join(phrase)
                if span.endswith("'s") and len(span) > 3:
                    root = span[:-2]
                    self.remember(root)
                    out_toks.append(add_repl(root) + "'s")
                else:
                    if len(phrase) >= 2 or is_vocative_start or is_subject_name_start or is_camel or is_mid_proper:
                        self.remember(span)
                    out_toks.append(add_repl(span))
                at_sent_start = False
                i = j
                continue

            out_toks.append(tk)
            at_sent_start = False
            i += 1

        return "".join(out_toks), repls

    @staticmethod
    def _polish_tr_suffix(name: str, suffix: str) -> str:
        """X001X'e -> Cobra'ya, Bancho'in -> Bancho'nun gibi Türkçe ünlü uyumunu düzeltir."""
        low = name.lower()
        vowels = [c for c in low if c in "aeıioöuü"]
        if not vowels:
            return name + "'" + suffix
        last_v = vowels[-1]
        ends_vowel = low[-1] in "aeıioöuü"
        back = last_v in "aıou"
        rounded = last_v in "oöuü"
        s = suffix.lower()
        if s in ("e", "a", "ye", "ya"):
            suf = ("y" if ends_vowel else "") + ("a" if back else "e")
        elif s in ("i", "ı", "u", "ü", "yi", "yı", "yu", "yü"):
            v = ("u" if back else "ü") if rounded else ("ı" if back else "i")
            suf = ("y" if ends_vowel else "") + v
        elif s in ("in", "ın", "un", "ün", "nin", "nın", "nun", "nün"):
            v = ("u" if back else "ü") if rounded else ("ı" if back else "i")
            suf = ("n" if ends_vowel else "") + v + "n"
        elif s in ("de", "da", "te", "ta"):
            hard = low[-1] in "fstkçşhp"
            suf = ("t" if hard else "d") + ("a" if back else "e")
        elif s in ("den", "dan", "ten", "tan"):
            hard = low[-1] in "fstkçşhp"
            suf = ("t" if hard else "d") + ("an" if back else "en")
        else:
            suf = suffix
        return name + "'" + suf

    @classmethod
    def unmask_text(cls, translated: str, repls: List[Tuple[str, str]], dst: str = "tr") -> str:
        if not repls:
            return translated
        out = translated
        is_tr = (dst or "").lower().split("-")[0] == "tr"
        for tok, orig in repls:
            if is_tr:
                out = re.sub(
                    re.escape(tok) + r"['’]([a-zA-ZçğıöşüÇĞİÖŞÜ]{1,4})",
                    lambda m, n=orig: cls._polish_tr_suffix(n, m.group(1)),
                    out,
                    flags=re.IGNORECASE,
                )
            out = re.sub(re.escape(tok), lambda _m, n=orig: n, out, flags=re.IGNORECASE)
        return out


# ─── Kalıcı Windows Native WinRT OCR İşçisi (~30ms, 0 API kotası, 0 harici paket!) ───
_WIN_OCR_PS_SCRIPT = r'''
[Console]::InputEncoding  = [System.Text.UTF8Encoding]::new($false)
[Console]::OutputEncoding = [System.Text.UTF8Encoding]::new($false)
Add-Type -AssemblyName System.Runtime.WindowsRuntime
$null = [Windows.Storage.Streams.InMemoryRandomAccessStream, Windows.Storage.Streams, ContentType=WindowsRuntime]
$null = [Windows.Storage.Streams.DataWriter, Windows.Storage.Streams, ContentType=WindowsRuntime]
$null = [Windows.Graphics.Imaging.BitmapDecoder, Windows.Graphics.Imaging, ContentType=WindowsRuntime]
$null = [Windows.Graphics.Imaging.SoftwareBitmap, Windows.Graphics.Imaging, ContentType=WindowsRuntime]
$null = [Windows.Media.Ocr.OcrEngine, Windows.Media.Ocr, ContentType=WindowsRuntime]
$null = [Windows.Globalization.Language, Windows.Globalization, ContentType=WindowsRuntime]

$asTaskGeneric = ([System.WindowsRuntimeSystemExtensions].GetMethods() | Where-Object {
    $_.Name -eq 'AsTask' -and $_.GetParameters().Count -eq 1 -and $_.GetParameters()[0].ParameterType.Name -eq 'IAsyncOperation`1'
})[0]

function Await($op, $resultType) {
    $t = $asTaskGeneric.MakeGenericMethod($resultType).Invoke($null, @($op))
    $t.Wait() | Out-Null
    return $t.Result
}

$avail = @([Windows.Media.Ocr.OcrEngine]::AvailableRecognizerLanguages | ForEach-Object { $_.LanguageTag })
$engines = @{}
function Get-OcrEngine([string]$langTag) {
    $key = if ([string]::IsNullOrWhiteSpace($langTag) -or $langTag -eq 'auto') { 'auto' } else { $langTag }
    if ($engines.ContainsKey($key)) { return $engines[$key] }
    $eng = $null
    if ($key -ne 'auto') {
        try {
            $langObj = [Windows.Globalization.Language]::new($key)
            if ([Windows.Media.Ocr.OcrEngine]::IsLanguageSupported($langObj)) {
                $eng = [Windows.Media.Ocr.OcrEngine]::TryCreateFromLanguage($langObj)
            }
        } catch {}
    }
    if ($null -eq $eng) {
        $eng = [Windows.Media.Ocr.OcrEngine]::TryCreateFromUserProfileLanguages()
    }
    $engines[$key] = $eng
    return $eng
}

# İlk motoru ısıt ve hazır sinyali ver
$null = Get-OcrEngine 'auto'
Write-Output (@{ ready = $true; langs = $avail } | ConvertTo-Json -Compress)
[Console]::Out.Flush()

while ($true) {
    $line = [Console]::In.ReadLine()
    if ($null -eq $line) { break }
    $line = $line.Trim()
    if ($line.Length -eq 0) { continue }
    if ($line -eq 'QUIT') { break }
    try {
        $req  = $line | ConvertFrom-Json
        $b64  = [string]$req.b64
        $lang = if ($req.lang) { [string]$req.lang } else { 'auto' }
        $eng  = Get-OcrEngine $lang
        if ($null -eq $eng) {
            Write-Output (@{ ok = $false; error = 'Windows OCR motoru olusturulamadi' } | ConvertTo-Json -Compress)
            [Console]::Out.Flush()
            continue
        }
        $bytes  = [Convert]::FromBase64String($b64)
        $stream = [Windows.Storage.Streams.InMemoryRandomAccessStream]::new()
        $writer = [Windows.Storage.Streams.DataWriter]::new($stream.GetOutputStreamAt(0))
        $writer.WriteBytes($bytes)
        $null   = Await ($writer.StoreAsync()) ([UInt32])
        $writer.DetachStream() | Out-Null
        $writer.Dispose()
        $stream.Seek(0)
        $dec    = Await ([Windows.Graphics.Imaging.BitmapDecoder]::CreateAsync($stream)) ([Windows.Graphics.Imaging.BitmapDecoder])
        $w      = [double]$dec.PixelWidth
        $h      = [double]$dec.PixelHeight
        $bmp    = Await ($dec.GetSoftwareBitmapAsync()) ([Windows.Graphics.Imaging.SoftwareBitmap])
        $res    = Await ($eng.RecognizeAsync($bmp)) ([Windows.Media.Ocr.OcrResult])
        $bmp.Dispose()
        $stream.Dispose()

        $outLines = @()
        if ($w -gt 0 -and $h -gt 0) {
            foreach ($ln in $res.Lines) {
                $txt = ($ln.Text -as [string]).Trim()
                if ([string]::IsNullOrWhiteSpace($txt)) { continue }
                $minX = 1e9; $minY = 1e9; $maxX = 0.0; $maxY = 0.0
                foreach ($wd in $ln.Words) {
                    $r = $wd.BoundingRect
                    if ($r.X -lt $minX) { $minX = $r.X }
                    if ($r.Y -lt $minY) { $minY = $r.Y }
                    if (($r.X + $r.Width) -gt $maxX)  { $maxX = $r.X + $r.Width }
                    if (($r.Y + $r.Height) -gt $maxY) { $maxY = $r.Y + $r.Height }
                }
                if ($maxX -gt $minX -and $maxY -gt $minY) {
                    $outLines += @{
                        text = $txt
                        x = [Math]::Round($minX / $w, 4)
                        y = [Math]::Round($minY / $h, 4)
                        w = [Math]::Round(($maxX - $minX) / $w, 4)
                        h = [Math]::Round(($maxY - $minY) / $h, 4)
                    }
                }
            }
        }
        Write-Output (@{ ok = $true; lines = $outLines } | ConvertTo-Json -Compress -Depth 5)
    } catch {
        Write-Output (@{ ok = $false; error = $_.Exception.Message } | ConvertTo-Json -Compress)
    }
    [Console]::Out.Flush()
}
'''


class WindowsOcrWorker:
    def __init__(self) -> None:
        self._lock = threading.Lock()
        self._proc: Optional[subprocess.Popen] = None
        self._script_path = os.path.join(tempfile.gettempdir(), "translatenx_winocr_worker.ps1")
        self._frame_path = os.path.join(tempfile.gettempdir(), "translatenx_bridge_frame.jpg")
        self.available_langs: List[str] = []
        self._start_locked()

    def _start_locked(self) -> None:
        self._stop_locked()
        if sys.platform != "win32":
            return
        with open(self._script_path, "w", encoding="utf-8") as f:
            f.write(_WIN_OCR_PS_SCRIPT)

        self._proc = subprocess.Popen(
            ["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", self._script_path],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.DEVNULL,
            text=True,
            encoding="utf-8",
            errors="replace",
            creationflags=subprocess.CREATE_NO_WINDOW,
        )
        ready_line = self._proc.stdout.readline() if self._proc.stdout else ""
        if ready_line:
            try:
                info = json.loads(ready_line)
                langs = info.get("langs", [])
                if isinstance(langs, str):
                    langs = [langs]
                self.available_langs = [str(x) for x in langs if x]
            except Exception:
                pass

    def _stop_locked(self) -> None:
        if self._proc is not None:
            try:
                if self._proc.stdin:
                    self._proc.stdin.write("QUIT\n")
                    self._proc.stdin.flush()
            except Exception:
                pass
            try:
                self._proc.terminate()
                self._proc.wait(timeout=1.5)
            except Exception:
                try:
                    self._proc.kill()
                except Exception:
                    pass
            self._proc = None

    def close(self) -> None:
        with self._lock:
            self._stop_locked()

    def recognize(self, jpeg_bytes: bytes, lang: str = "auto") -> Tuple[bool, List[Dict], str]:
        with self._lock:
            if self._proc is None or self._proc.poll() is not None:
                self._start_locked()
            if self._proc is None or not self._proc.stdin or not self._proc.stdout:
                return False, [], f"Windows OCR: {T('Could not start')}"

            # Saf RAM akışı (disk yazımı ve Windows dosya kilidi = 0!)
            b64 = base64.b64encode(jpeg_bytes).decode("ascii")
            req = json.dumps({"b64": b64, "lang": lang or "auto"}, ensure_ascii=False)
            try:
                self._proc.stdin.write(req + "\n")
                self._proc.stdin.flush()
                resp_line = self._proc.stdout.readline()
            except Exception as e:
                self._start_locked()
                return False, [], f"Windows OCR: {e}"

            if not resp_line:
                self._start_locked()
                return False, [], f"Windows OCR: {T('No response')}"

            try:
                data = json.loads(resp_line)
            except Exception as e:
                return False, [], f"Windows OCR: {T('Unexpected response')} ({e})"

            if not data.get("ok"):
                return False, [], str(data.get("error") or f"OCR: {T('Unknown error')}")

            lines = data.get("lines", [])
            if isinstance(lines, dict):
                lines = [lines]
            return True, lines, ""


def is_cjk_char(ch: str) -> bool:
    o = ord(ch)
    return (0x3040 <= o <= 0x30FF) or (0x4E00 <= o <= 0x9FFF) or (0xAC00 <= o <= 0xD7AF)


def is_translatable_line(text: str) -> bool:
    """OCR gürültüsünü (tek harf, saf sayı/saat/skor, sembol yığını) eler."""
    s = text.strip()
    if not s:
        return False
    letters = 0
    cjk = 0
    digits = 0
    for ch in s:
        if is_cjk_char(ch):
            cjk += 1
            letters += 1
        elif ch.isalpha():
            letters += 1
        elif ch.isdigit():
            digits += 1
    if cjk >= 1:
        return True
    if letters == 0:
        return False
    # Tek Latin harf veya sadece "0 0K" / "nc" gibi 1-2 karakterlik kırık gürültüleri ele
    if letters == 1:
        return False
    if len(s) <= 2 and digits > 0:
        return False
    # Harften çok sembol varsa (örn. "|||...", "---+") gürültüdür
    non_space = sum(1 for c in s if not c.isspace())
    if non_space >= 4 and letters * 3 < non_space:
        return False
    return True


def _ends_with_sentence_stop(s: str) -> bool:
    t = s.rstrip()
    return bool(t) and t[-1] in (".", "!", "?", "。", "！", "？", "…")


def _ends_with_colon(s: str) -> bool:
    t = s.rstrip()
    return bool(t) and t[-1] in (":", "：")


def _starts_with_cont(s: str) -> bool:
    t = s.lstrip()
    if not t:
        return False
    return t[0].islower() or t[0] in (",", ".", "!", "?", ";", ":", ")", "]", '"', "'")


def _is_likely_speaker(s: str) -> bool:
    t = s.strip()
    if not t or len(t) > 18 or _ends_with_sentence_stop(t) or _ends_with_colon(t):
        return False
    words = t.split()
    return 1 <= len(words) <= 2 and all(w[0].isupper() or w.isupper() for w in words if w)


def _has_any_text_char(text: str) -> bool:
    s = (text or "").strip()
    return any(is_cjk_char(ch) or ch.isalpha() for ch in s)


def _merge_same_line_horizontal(raw_lines: List[Dict]) -> List[Dict]:
    """Aynı yatay satırdaki bölünmüş kelimeleri (PP-OCRv5 piksel fontları dahil!) soldan sağa birleştirir."""
    items = [dict(ln, text=(ln.get("text") or "").strip(), lines=int(ln.get("lines", 1)))
             for ln in raw_lines if _has_any_text_char(ln.get("text", ""))]
    if len(items) <= 1:
        return items

    # Soldan sağa sırala, her kelimeyi kendisiyle aynı dikey hizada hemen solundaki en yakın parçaya ekle
    items.sort(key=lambda b: (float(b["x"]), float(b["y"])))
    joined: List[Dict] = []
    for cur in items:
        cx0, cy0 = float(cur["x"]), float(cur["y"])
        cw, ch = max(0.005, float(cur["w"])), max(0.012, float(cur["h"]))
        cy1 = cy0 + ch
        ccy = cy0 + ch * 0.5
        cur_char_w = cw / max(1, len(cur["text"]))

        best_idx = -1
        best_gap = 1e9
        for i, blk in enumerate(joined):
            bx0, by0 = float(blk["x"]), float(blk["y"])
            bw, bh = max(0.005, float(blk["w"])), max(0.012, float(blk["h"]))
            bx1, by1 = bx0 + bw, by0 + bh
            bcy = by0 + bh * 0.5

            max_h = max(bh, ch)
            min_h = min(bh, ch)
            if (max_h / min_h) > 1.85:
                continue

            y_ov = min(by1, cy1) - max(by0, cy0)
            if y_ov < min_h * 0.42 and abs(bcy - ccy) > min_h * 0.40:
                continue

            h_gap = cx0 - bx1
            blk_char_w = bw / max(1, len(blk["text"]))
            avg_cw = max(blk_char_w, cur_char_w)
            max_gap = min(0.085, max(0.028, avg_cw * 2.4))
            if h_gap < -avg_cw * 0.9 or h_gap > max_gap:
                continue
            if len(blk["text"]) + len(cur["text"]) > 240:
                continue
            if h_gap < best_gap:
                best_gap = h_gap
                best_idx = i

        if best_idx >= 0:
            blk = joined[best_idx]
            nx = min(float(blk["x"]), cx0)
            ny = min(float(blk["y"]), cy0)
            nr = max(float(blk["x"]) + float(blk["w"]), cx0 + cw)
            nb = max(float(blk["y"]) + float(blk["h"]), cy1)
            blk["x"] = round(nx, 4)
            blk["y"] = round(ny, 4)
            blk["w"] = round(nr - nx, 4)
            blk["h"] = round(nb - ny, 4)
            blk["score"] = max(blk.get("score", 1.0), cur.get("score", 1.0))
            bt = blk["text"].rstrip()
            ct = cur["text"].lstrip()
            if bt and ct and is_cjk_char(bt[-1]) and is_cjk_char(ct[0]):
                blk["text"] = bt + ct
            elif ct and ct[0] in ",.!?;:)]":
                blk["text"] = bt + ct
            else:
                blk["text"] = bt + " " + ct
        else:
            joined.append(cur)
    return joined


def merge_dialogue_lines(lines: List[Dict]) -> List[Dict]:
    """İki aşamalı birleştirici: 1) Yatay aynı satır kelimeleri birleştir, 2) Dikey paragraf satırlarını en yakın üst satıra birleştir."""
    # Aşama 1: Önce aynı yatay satırdaki kelimeleri birleştir ('How' 'far' 'along' -> 'How far along')
    horiz = _merge_same_line_horizontal(lines)
    filtered: List[Dict] = []
    for ln in horiz:
        cleaned = clean_ocr_text(ln.get("text", ""))
        if cleaned and is_translatable_line(cleaned):
            ln["text"] = cleaned
            filtered.append(ln)
    if len(filtered) <= 1:
        return filtered

    # Aşama 2: Yukarıdan aşağıya üst kenara (y) göre sırala (kısa son satır 'to die.' eğik uzun satırın üstüne çıkmasın!)
    sorted_lines = sorted(filtered, key=lambda b: (float(b["y"]), float(b["x"])))
    merged: List[Dict] = []
    metas: List[Dict] = []

    for cur in sorted_lines:
        cur_txt = cur["text"].strip()
        cur_h = max(0.012, float(cur["h"]))
        cur_x = float(cur["x"])
        cur_y = float(cur["y"])
        cur_w = float(cur["w"])
        cur_r = cur_x + cur_w
        cur_cx = cur_x + cur_w * 0.5
        cur_cy = cur_y + cur_h * 0.5
        cur_cont = _starts_with_cont(cur_txt)
        cur_is_tag = _ends_with_colon(cur_txt)

        # Sadece dikeyde EN YAKIN üst bloğu bul; arada yatay çakışan başka satır varsa üstüne atlayıp karıştırma!
        best_i = -1
        best_dy = 1e9
        for i in range(len(merged) - 1, -1, -1):
            blk = merged[i]
            meta = metas[i]
            blk_txt = blk["text"].strip()
            if _ends_with_colon(blk_txt):
                continue

            ref_h = max(0.012, meta["last_h"])
            max_h = max(ref_h, cur_h)
            min_h = min(ref_h, cur_h)
            if (max_h / min_h) > (2.45 if cur_cont else 1.85):
                continue

            dy_center = cur_cy - meta["last_cy"]
            max_gap = min(max_h * 1.15, 0.055)
            v_gap = cur_y - meta["last_bottom"]
            cur_bottom = cur_y + cur_h
            # Eğik (tilted) satırlarda bbox örtüşmesi %80'i geçebilir: üst kenar aşağı indiyse ve alt kenar çok geri gitmediyse geçerli alt satırdır!
            tilted_next = (cur_y > meta["last_y"] + 0.008 and cur_bottom >= meta["last_bottom"] - 0.025 and dy_center >= 0.005)
            if not tilted_next and (dy_center < min_h * 0.22 or v_gap < -min_h * 0.55):
                continue
            if v_gap > max_gap:
                continue

            blk_r = blk["x"] + blk["w"]
            blk_cx = blk["x"] + blk["w"] * 0.5
            last_cx = (meta["last_x"] + meta["last_r"]) * 0.5

            if cur_x > max(blk_r, meta["last_r"]) + 0.025 or cur_r < min(blk["x"], meta["last_x"]) - 0.025:
                continue

            # Arada yatay çakışan başka bir blok varsa bu bloğu atlayıp 2 satır yukarıya yapışma!
            blocked_by_intervening = False
            for k in range(len(merged)):
                if k == i:
                    continue
                km = metas[k]
                if meta["last_y"] + 0.005 < km["last_y"] < cur_y - 0.005:
                    if not (cur_x > km["last_r"] + 0.02 or cur_r < km["last_x"] - 0.02):
                        blocked_by_intervening = True
                        break
            if blocked_by_intervening:
                continue

            aligned_left = abs(cur_x - meta["last_x"]) <= 0.075 or abs(cur_x - blk["x"]) <= 0.065
            aligned_center = abs(cur_cx - last_cx) <= 0.080 or abs(cur_cx - blk_cx) <= 0.075
            tucked = cur_x >= blk["x"] - 0.030 and cur_r <= blk_r + 0.040
            if not (aligned_left or aligned_center or tucked):
                continue

            if len(blk_txt) + len(cur_txt) > 420:
                continue

            should_merge = False
            if cur_cont:
                should_merge = True
            elif not _ends_with_sentence_stop(blk_txt):
                both_short_menu = (blk["lines"] == 1 and len(blk_txt) < 15 and len(cur_txt) < 15 and v_gap > max_h * 0.30)
                cur_starts_upper = bool(cur_txt) and (cur_txt[0].isupper() or cur_txt[0] in "\"'“‘(")
                # Konuşmacı adı (Freya / SertAy / COBRA) altındaki cümleyle (ilk kelime bile olsa!) ASLA birleşmez!
                speaker_above = (
                    blk["lines"] == 1
                    and _is_likely_speaker(blk_txt)
                    and (cur_starts_upper or blk["w"] < cur_w * 0.65 or len(cur_txt) >= 12 or v_gap > max_h * 0.22)
                )
                if not cur_is_tag and not both_short_menu and not speaker_above:
                    should_merge = True
            else:
                if (not cur_is_tag and v_gap <= max_h * 0.60 and
                        (len(blk_txt) >= 20 or blk["lines"] >= 2) and
                        (abs(cur_x - meta["last_x"]) <= 0.065 or abs(cur_x - blk["x"]) <= 0.065)):
                    should_merge = True

            if should_merge and dy_center < best_dy:
                best_dy = dy_center
                best_i = i

        if best_i >= 0:
            blk = merged[best_i]
            meta = metas[best_i]
            blk_txt = blk["text"].strip()
            blk_r = blk["x"] + blk["w"]
            nx = min(blk["x"], cur_x)
            ny = min(blk["y"], cur_y)
            nr = max(blk_r, cur_r)
            nb = max(blk["y"] + blk["h"], cur_y + cur_h)
            blk["x"] = round(nx, 4)
            blk["y"] = round(ny, 4)
            blk["w"] = round(nr - nx, 4)
            blk["h"] = round(nb - ny, 4)
            blk["lines"] = blk["lines"] + max(1, cur["lines"])
            blk["score"] = max(blk.get("score", 1.0), cur.get("score", 1.0))
            if blk_txt.endswith("-") and len(blk_txt) > 2:
                blk["text"] = blk_txt[:-1] + cur_txt
            else:
                blk["text"] = blk_txt + " " + cur_txt
            meta["last_x"] = cur_x
            meta["last_r"] = cur_r
            meta["last_y"] = cur_y
            meta["last_bottom"] = cur_y + cur_h
            meta["last_cy"] = cur_cy
            meta["last_h"] = cur_h
        else:
            merged.append(cur)
            metas.append({
                "last_x": cur_x,
                "last_r": cur_r,
                "last_y": cur_y,
                "last_bottom": cur_y + cur_h,
                "last_cy": cur_cy,
                "last_h": cur_h,
            })
    return merged


# ─── Hızlı Çeviri Motoru (Toplu + 6 Paralel Keep-Alive + 4000 LRU Önbellek) ──
class TranslatorEngine:
    def __init__(self) -> None:
        self._cache: "collections.OrderedDict[Tuple[str, str, str, str], str]" = collections.OrderedDict()
        self._cache_lock = threading.Lock()
        self._gtx_idle: List[http.client.HTTPSConnection] = []  # açık bağlantılar iş parçacıkları arasında paylaşılır
        self._ahead_pool = ThreadPoolExecutor(max_workers=2, thread_name_prefix="tx-ahead")
        self._ahead: Dict[str, Future] = {}
        self._pool = ThreadPoolExecutor(max_workers=6, thread_name_prefix="tx-tr")
        self.offline_ct2 = OfflineCt2Translator()
        self.ai = AiTranslator()
        self._max_cache = 4000

    def _cache_get(self, engine: str, src_lang: str, dst: str, src: str) -> Optional[str]:
        key = (engine, src_lang, dst, src)
        with self._cache_lock:
            val = self._cache.get(key)
            if val is not None:
                self._cache.move_to_end(key)
            return val

    def _cache_put(self, engine: str, src_lang: str, dst: str, src: str, tr: str) -> None:
        key = (engine, src_lang, dst, src)
        with self._cache_lock:
            self._cache[key] = tr
            self._cache.move_to_end(key)
            while len(self._cache) > self._max_cache:
                self._cache.popitem(last=False)

    @staticmethod
    def _normalize_google_lang(code: str) -> str:
        c = (code or "tr").strip().lower()
        if c == "zh":
            return "zh-CN"
        if c == "fil":
            return "tl"
        return c

    def prefetch(self, lines: List[str], *args, **kw) -> None:
        """Yazının oturması beklenirken çeviriye arka planda başla; sonucu translate_lines önbellekten alır."""
        lines = [t for t in (" ".join(x.split()) for x in lines) if t and t not in self._ahead]
        if not lines:
            return
        fut = self._ahead_pool.submit(self._translate_now, lines, *args, **kw)
        for t in lines:
            self._ahead[t] = fut

        def done(_f) -> None:
            for t in lines:
                self._ahead.pop(t, None)
        fut.add_done_callback(done)

    def translate_lines(self, lines: List[str], *args, **kw) -> Tuple[bool, List[str], str]:
        for fut in {self._ahead.get(" ".join(t.split())) for t in lines} - {None}:
            ok, _tr, err = fut.result()
            if not ok:  # az önce başarısız oldu: zaman aşımını ikiye katlama, sonraki kare yeniden dener
                return False, [], err
        return self._translate_now(lines, *args, **kw)

    def _translate_now(self, lines: List[str], dst_lang: str, engine: str, api_key: str,
                        src_lang: str = "auto", noun_guard: Optional[ProperNounGuard] = None,
                        keep_proper_nouns: bool = False, opts: Optional[Dict[str, str]] = None) -> Tuple[bool, List[str], str]:
        if not lines:
            return True, [], ""
        dst = (dst_lang or "tr").strip().lower()
        sl = (src_lang or "auto").strip().lower()
        user_names = noun_guard.user_names if noun_guard is not None else []
        opts = opts or {}
        guard_tag = "|".join(opts.get(k, "") for k in ("model", "url")) + ("pn1" if keep_proper_nouns else "pn0") + "|" + ",".join(user_names)
        out = [""] * len(lines)
        missing_idx: List[int] = []
        missing_txt: List[str] = []

        for i, txt in enumerate(lines):
            clean = " ".join(txt.split()).strip()
            if not clean:
                out[i] = ""
                continue
            cached = self._cache_get(f"{engine}:{guard_tag}", sl, dst, clean)
            if cached is not None:
                out[i] = cached
            else:
                missing_idx.append(i)
                missing_txt.append(clean)

        if not missing_txt:
            return True, out, ""

        # Özel isimleri çeviri öncesi maskele (yapay zekâ motorları kendi yönergesiyle korur)
        use_mask = noun_guard is not None and (keep_proper_nouns or bool(user_names)) and engine not in AI_PROVIDERS
        to_send: List[str] = []
        repl_list: List[List[Tuple[str, str]]] = []
        kept_idx: List[int] = []
        kept_txt: List[str] = []
        for i, t in zip(missing_idx, missing_txt):
            repls: List[Tuple[str, str]] = []
            m_txt = t
            if use_mask:
                m_txt, repls = noun_guard.mask_text(t, auto=keep_proper_nouns)
                if repls and not re.search(r"[^\W\d_]", re.sub(r"X\d{3}X", "", m_txt)):
                    out[i] = t  # kutu yalnızca korunan isimden oluşuyor -> çevirmene hiç gönderme
                    continue
            to_send.append(m_txt)
            repl_list.append(repls)
            kept_idx.append(i)
            kept_txt.append(t)
        missing_idx, missing_txt = kept_idx, kept_txt
        if not to_send:
            return True, out, ""

        g_dst = self._normalize_google_lang(dst)
        g_sl = "auto" if sl in ("", "auto", "latin") else sl.split("-")[0]

        try:
            if engine == "offline_ct2":
                tr_off = self.offline_ct2.translate_batch(to_send, dst, sl)
                if tr_off is not None:
                    translated = tr_off
                else:
                    try:
                        translated = self._run_google_free(to_send, g_dst, g_sl)
                    except Exception:
                        raise RuntimeError(T("Offline model is not downloaded and there is no internet connection"))
            elif engine in AI_PROVIDERS and (api_key.strip() or engine == "custom_ai"):
                knames = (user_names + (noun_guard.get_known() if keep_proper_nouns else [])) if noun_guard else None
                translated = self.ai.translate_batch(engine, to_send, dst, api_key.strip(), model=opts.get("model", ""),
                                                     url=opts.get("url", ""), keep_names=knames)
            elif engine == "azure" and api_key.strip():
                translated = run_azure_translate(to_send, dst, api_key.strip(), opts.get("region", ""))
            elif engine == "deepl" and api_key.strip():
                translated = self._run_deepl(to_send, dst, api_key.strip())
            elif engine == "google_cloud" and api_key.strip():
                translated = self._run_google_cloud(to_send, g_dst, api_key.strip())
            elif engine == "mymemory":
                translated = self._run_mymemory(to_send, g_dst)
            else:
                translated = self._run_google_free(to_send, g_dst, g_sl)
        except Exception as e:
            return False, [], str(e) or type(e).__name__
        if len(translated) != len(to_send):
            return False, [], f"{T('Translation')}: {T('Unexpected response')} ({len(translated)}/{len(to_send)})"

        for idx, src_t, tr_t, repls in zip(missing_idx, missing_txt, translated, repl_list):
            final_t = ProperNounGuard.unmask_text(tr_t, repls, dst) if repls else tr_t
            out[idx] = final_t
            self._cache_put(f"{engine}:{guard_tag}", sl, dst, src_t, final_t)
        return True, out, ""

    def _run_google_free(self, texts: List[str], dst: str, sl: str = "auto") -> List[str]:
        # 1) Tek kutu veya temiz '\n' toplu istek (1 HTTP isteği ≈ 180-250ms!)
        if len(texts) == 1:
            return [self._google_gtx_single(texts[0], dst, sl)[0]]
        joined = "\n".join(texts)
        if len(joined) <= 3500:
            tr_all, det_lang = self._google_gtx_single(joined, dst, sl)
            parts = [p.strip() for p in tr_all.split("\n")]
            if len(parts) == len(texts) and all(parts) and (sl != "auto" or det_lang.lower() != dst.lower()):
                return parts
        # 2) Karışık dil veya satır kaymasında 6 paralel Keep-Alive işçisiyle anında çevir!
        futs = [self._pool.submit(self._google_gtx_single, t, dst, sl) for t in texts]
        return [f.result()[0] for f in futs]

    def _google_gtx_single(self, text: str, dst: str, sl: str = "auto") -> Tuple[str, str]:
        qs = urllib.parse.urlencode({
            "client": "gtx",
            "sl": sl or "auto",
            "tl": dst,
            "dt": "t",
            "q": text,
        })
        path = f"/translate_a/single?{qs}"
        headers = {"User-Agent": "Mozilla/5.0", "Connection": "keep-alive"}
        for attempt in range(2):
            conn = None
            try:
                try:
                    conn = self._gtx_idle.pop()
                except IndexError:
                    conn = http.client.HTTPSConnection("translate.googleapis.com", timeout=4)
                conn.request("GET", path, headers=headers)
                resp = conn.getresponse()
                raw = resp.read()
                if resp.status != 200:
                    raise RuntimeError(f"Google Translate HTTP {resp.status}")
                data = json.loads(raw.decode("utf-8"))
                tr_text = "".join(seg[0] for seg in data[0] if seg and seg[0])
                det_lang = str(data[2]) if len(data) > 2 and data[2] else ""
                self._gtx_idle.append(conn)
                return tr_text or text, det_lang
            except Exception as e:
                try:
                    if conn is not None:
                        conn.close()
                except Exception:
                    pass
                # Yalnızca bayat bağlantıda yeniden dene; zaman aşımını ikiye katlama (Switch 8 sn bekler)
                if attempt == 1 or isinstance(e, (TimeoutError, RuntimeError)):
                    raise
        return text, ""

    @staticmethod
    def _run_deepl(texts: List[str], dst: str, api_key: str) -> List[str]:
        up = dst.upper()
        if up == "EN":
            up = "EN-US"
        elif up == "PT":
            up = "PT-PT"
        elif up in ("ZH", "ZH-CN"):
            up = "ZH-HANS"
        elif up == "ZH-TW":
            up = "ZH-HANT"
        elif up == "NO":
            up = "NB"
        host = "api-free.deepl.com" if api_key.lower().endswith(":fx") else "api.deepl.com"
        payload = json.dumps({"text": texts, "target_lang": up}).encode("utf-8")
        req = urllib.request.Request(
            f"https://{host}/v2/translate",
            data=payload,
            headers={
                "Authorization": f"DeepL-Auth-Key {api_key}",
                "Content-Type": "application/json",
            },
        )
        with urllib.request.urlopen(req, timeout=6) as r:
            data = json.loads(r.read().decode("utf-8"))
        return [item["text"] for item in data.get("translations", [])]

    @staticmethod
    def _run_google_cloud(texts: List[str], dst: str, api_key: str) -> List[str]:
        payload = json.dumps({"q": texts, "target": dst, "format": "text"}).encode("utf-8")
        req = urllib.request.Request(
            f"https://translation.googleapis.com/language/translate/v2?key={urllib.parse.quote(api_key)}",
            data=payload,
            headers={"Content-Type": "application/json"},
        )
        with urllib.request.urlopen(req, timeout=6) as r:
            data = json.loads(r.read().decode("utf-8"))
        return [item["translatedText"] for item in data["data"]["translations"]]

    @staticmethod
    def _run_mymemory(texts: List[str], dst: str) -> List[str]:
        out = []
        for t in texts:
            # Servis istek başına 500 bayt kabul eder: uzun metni kesip atmak yerine kelime sınırından böl
            chunks, cur = [], ""
            for w in t.split(" "):
                if cur and len(f"{cur} {w}".encode("utf-8")) > 440:
                    chunks.append(cur)
                    cur = w
                else:
                    cur = f"{cur} {w}" if cur else w
            chunks.append(cur)
            done = []
            for c in chunks:
                qs = urllib.parse.urlencode({"q": c, "langpair": f"Autodetect|{dst}"})
                req = urllib.request.Request(f"https://api.mymemory.translated.net/get?{qs}")
                with urllib.request.urlopen(req, timeout=6) as r:
                    data = json.loads(r.read().decode("utf-8"))
                tr = str((data.get("responseData") or {}).get("translatedText") or "")
                if "DISTINCT LANGUAGES" in tr:
                    tr = c  # metin zaten hedef dilde
                elif data.get("quotaFinished") or "MYMEMORY WARNING" in tr:
                    raise RuntimeError(f"MyMemory: {T('Daily limit reached')}")
                elif not tr or str(data.get("responseStatus", 200)) != "200":
                    raise RuntimeError(f"MyMemory: {data.get('responseDetails') or T('Empty response')}")
                done.append(tr)
            out.append(" ".join(done))
        return out


def run_google_vision_ocr(jpeg_bytes: bytes, api_key: str) -> Tuple[bool, List[Dict], str]:
    b64 = base64.b64encode(jpeg_bytes).decode("ascii")
    body = json.dumps({
        "requests": [{
            "image": {"content": b64},
            "features": [{"type": "DOCUMENT_TEXT_DETECTION"}],
        }]
    }).encode("utf-8")
    url = f"https://vision.googleapis.com/v1/images:annotate?key={urllib.parse.quote(api_key)}"
    req = urllib.request.Request(url, data=body, headers={"Content-Type": "application/json"})
    with urllib.request.urlopen(req, timeout=6) as r:
        data = json.loads(r.read().decode("utf-8"))

    resp0 = (data.get("responses") or [{}])[0]
    if "error" in resp0:
        return False, [], resp0["error"].get("message") or f"Google Vision: {T('Unknown error')}"
    fta = resp0.get("fullTextAnnotation")
    if not fta:
        return True, [], ""

    lines: List[Dict] = []
    for page in fta.get("pages", []):
        pw = float(page.get("width") or 1280)
        ph = float(page.get("height") or 720)
        for blk in page.get("blocks", []):
            for para in blk.get("paragraphs", []):
                words_txt = []
                xs, ys = [], []
                for wd in para.get("words", []):
                    w_str = "".join(sym.get("text", "") for sym in wd.get("symbols", []))
                    if w_str:
                        words_txt.append(w_str)
                    for v in wd.get("boundingBox", {}).get("vertices", []):
                        xs.append(float(v.get("x", 0)))
                        ys.append(float(v.get("y", 0)))
                txt = " ".join(words_txt).strip()
                if txt and xs and ys:
                    x0, x1 = max(0.0, min(xs) / pw), min(1.0, max(xs) / pw)
                    y0, y1 = max(0.0, min(ys) / ph), min(1.0, max(ys) / ph)
                    lines.append({
                        "text": txt,
                        "x": round(x0, 4), "y": round(y0, 4),
                        "w": round(max(0.02, x1 - x0), 4),
                        "h": round(max(0.02, y1 - y0), 4),
                    })
    return True, lines, ""


def run_ocrspace_ocr(jpeg_bytes: bytes, api_key: str) -> Tuple[bool, List[Dict], str]:
    iw, ih = 1280.0, 720.0
    if _PilImage is not None:
        try:
            with _PilImage.open(io.BytesIO(jpeg_bytes)) as im:
                iw, ih = float(im.width), float(im.height)
        except Exception:
            pass
    b64 = base64.b64encode(jpeg_bytes).decode("ascii")
    form = urllib.parse.urlencode({
        "base64Image": f"data:image/jpeg;base64,{b64}",
        "OCREngine": "2",
        "isOverlayRequired": "true",
    }).encode("utf-8")
    req = urllib.request.Request(
        "https://api.ocr.space/parse/image",
        data=form,
        headers={
            "apikey": api_key,
            "Content-Type": "application/x-www-form-urlencoded",
        },
    )
    with urllib.request.urlopen(req, timeout=6) as r:
        data = json.loads(r.read().decode("utf-8"))

    if data.get("IsErroredOnProcessing"):
        em = data.get("ErrorMessage") or data.get("ErrorDetails") or f"OCR.space: {T('Unknown error')}"
        if isinstance(em, list):
            em = "; ".join(str(x) for x in em if x)
        return False, [], str(em)

    parsed = (data.get("ParsedResults") or [{}])[0]
    overlay = parsed.get("TextOverlay") or {}
    raw_lines = overlay.get("Lines") or []
    lines: List[Dict] = []
    for ln in raw_lines:
        txt = str(ln.get("LineText") or "").strip()
        words = ln.get("Words") or []
        if not txt and words:
            txt = " ".join(str(w.get("WordText") or "").strip() for w in words).strip()
        if not txt:
            continue
        xs0, ys0, xs1, ys1 = [], [], [], []
        for wd in words:
            left = float(wd.get("Left", 0))
            top = float(wd.get("Top", 0))
            width = float(wd.get("Width", 0))
            height = float(wd.get("Height", 0))
            if width > 0 and height > 0:
                xs0.append(left)
                ys0.append(top)
                xs1.append(left + width)
                ys1.append(top + height)
        if xs0 and ys0 and iw > 0 and ih > 0:
            x0 = max(0.0, min(xs0) / iw)
            y0 = max(0.0, min(ys0) / ih)
            x1 = min(1.0, max(xs1) / iw)
            y1 = min(1.0, max(ys1) / ih)
        else:
            top = float(ln.get("MinTop", 0))
            h_px = max(12.0, float(ln.get("MaxHeight", 24)))
            x0, x1 = 0.05, 0.95
            y0 = max(0.0, top / max(1.0, ih))
            y1 = min(1.0, (top + h_px) / max(1.0, ih))
        lines.append({
            "text": txt,
            "x": round(x0, 4),
            "y": round(y0, 4),
            "w": round(max(0.02, x1 - x0), 4),
            "h": round(max(0.02, y1 - y0), 4),
        })
    return True, lines, ""


# ─── Ana Bridge Sunucusu (HTTP :8765 + UDP Oto-Keşif :8766) ─────────────────
class BridgeConfig:
    def __init__(self) -> None:
        self.port: int = DEFAULT_HTTP_PORT
        self.ocr_engine: str = "auto"         # auto | rapidocr | winocr | google_vision | ocrspace | azure_vision
        self.ocr_lang: str = "auto"           # auto | latin | ja | zh | zh-tw | ko | ru | ar | el | th | hi | en-US ...
        self.tr_engine: str = "google_free"   # offline_ct2 | google_free | deepl | google_cloud | azure | mymemory | AI_PROVIDERS
        self.vision_key: str = ""
        self.ocrspace_key: str = ""
        self.tr_keys: Dict[str, str] = {}     # sağlayıcı -> anahtar
        self.tr_opts: Dict[str, Dict[str, str]] = {}  # sağlayıcı -> {model, url, region}
        self.azure_vision_key: str = ""
        self.azure_vision_endpoint: str = ""
        self.merge_lines: bool = True
        self.auto_name_guard: bool = False    # isimleri tahmin ederek koru (yanlış pozitif üretir, varsayılan kapalı)
        self.custom_names: str = ""           # kullanıcının çevrilmesini istemediği isimler (virgülle)
        self.instant_subtitles: bool = False
        self.auto_models: bool = True         # çevrimdışı modelleri açılışta kendiliğinden indir
        self.check_updates: bool = True       # açılışta GitHub'daki yeni sürüme bak
        self.ui_lang: str = "en"              # uygulama dili (boş: sistem dili)
        self.switch = SwitchSettings()        # overlay ayarlarının kopyası ve bekleyen değişiklikler

    @property
    def tr_key(self) -> str:
        return self.tr_keys.get(self.tr_engine, "")

    @property
    def tr_opt(self) -> Dict[str, str]:
        return self.tr_opts.get(self.tr_engine, {})

    def to_dict(self) -> Dict:
        return {
            "port": self.port,
            "ocr_engine": self.ocr_engine,
            "ocr_lang": self.ocr_lang,
            "tr_engine": self.tr_engine,
            "vision_key": self.vision_key,
            "ocrspace_key": self.ocrspace_key,
            "tr_keys": self.tr_keys,
            "tr_opts": self.tr_opts,
            "azure_vision_key": self.azure_vision_key,
            "azure_vision_endpoint": self.azure_vision_endpoint,
            "merge_lines": self.merge_lines,
            "auto_name_guard": self.auto_name_guard,
            "custom_names": self.custom_names,
            "instant_subtitles": self.instant_subtitles,
            "auto_models": self.auto_models,
            "check_updates": self.check_updates,
            "ui_lang": self.ui_lang,
            "switch_settings": self.switch.to_dict(),
        }

    def load_dict(self, d: Dict) -> None:
        self.port = int(d.get("port", DEFAULT_HTTP_PORT))
        self.ocr_engine = str(d.get("ocr_engine", "auto"))
        self.ocr_lang = str(d.get("ocr_lang", "auto"))
        self.tr_engine = str(d.get("tr_engine", "google_free"))
        self.vision_key = str(d.get("vision_key", ""))
        self.ocrspace_key = str(d.get("ocrspace_key", ""))
        keys = d.get("tr_keys")
        self.tr_keys = {str(k): str(v) for k, v in keys.items()} if isinstance(keys, dict) else {}
        opts = d.get("tr_opts")
        self.tr_opts = {str(k): {str(a): str(b) for a, b in v.items()} for k, v in opts.items()
                        if isinstance(v, dict)} if isinstance(opts, dict) else {}
        self.azure_vision_key = str(d.get("azure_vision_key", ""))
        self.azure_vision_endpoint = str(d.get("azure_vision_endpoint", ""))
        old_key = str(d.get("tr_key", "")).strip()  # eski sürüm: tek ortak anahtar
        if old_key and not self.tr_keys:
            owner = "deepl" if old_key.lower().endswith(":fx") else self.tr_engine
            if owner in ("deepl", "gemini_ai", "google_cloud"):
                self.tr_keys[owner] = old_key
        self.merge_lines = bool(d.get("merge_lines", True))
        self.auto_name_guard = bool(d.get("auto_name_guard", False))
        self.custom_names = str(d.get("custom_names", ""))
        self.instant_subtitles = bool(d.get("instant_subtitles", False))
        self.auto_models = bool(d.get("auto_models", True))
        self.check_updates = bool(d.get("check_updates", True))
        self.ui_lang = str(d.get("ui_lang", ""))
        self.switch.load_dict(d.get("switch_settings"))


class TypingPace:
    """Harf harf yazılan metnin ne zaman bittiğini oyundan öğrenir.

    Yazı virgülde veya noktada duraksayınca çeviri erken çıkarsa duraksama kadar beklemeyi öğrenir. Bekleme yalnızca
    gerçekten harf harf uzadığı görülen yazıya uygulanır; bir anda beliren yazı hiç bekletilmez.
    """

    MAX_WAIT = 1.5

    def __init__(self) -> None:
        self.wait = 0.0
        self._calm = 0

    def paused(self, gap: float) -> None:
        """Yazı `gap` saniye durduktan sonra kaldığı yerden devam etti."""
        if 0.25 < gap <= 3.0:
            self.wait = min(self.MAX_WAIT, max(self.wait, gap * 1.25 + 0.1))
            self._calm = 0

    def finished(self, typed: bool) -> None:
        self._calm = 0 if typed else self._calm + 1
        if self._calm >= 8:
            self.wait = 0.0  # başka bir oyuna / menüye geçilmiş

    def still_needed(self, complete: bool) -> float:
        return max(0.28 if complete else 0.45, self.wait)


class StreamSession:
    """Tek bir Switch bağlantısının anlık akış durumu.

    Switch'in ekranında ne olduğunu yalnızca bu bağlantıda gönderilen yanıtlar belirler. Bu yüzden durum bağlantıyla
    doğar ve ölür; synced=False iken "aynı" yanıtı verilmez, ekranın tam durumu (kutular veya temizle) gönderilir.
    """

    def __init__(self) -> None:
        self.lock = threading.Lock()
        self.key: Tuple = ()
        self.pace = TypingPace()
        self.reset()

    def reset(self) -> None:
        self.last_thumb = None
        self.boxes: List[Dict] = []
        self.staging: List[Dict] = []
        self.recent: List[Dict] = []  # az önce kaldırılan kutular: yazı hemen geri gelirse beklemeden geri konur
        self.pending = False
        self.synced = False


def exclusive_port(sock: socket.socket) -> None:
    """Windows'ta SO_REUSEADDR aynı kapıyı iki programa birden açtırır; Switch cevap vermeyene düşebilir."""
    if sys.platform == "win32":
        sock.setsockopt(socket.SOL_SOCKET, socket.SO_EXCLUSIVEADDRUSE, 1)
    else:
        sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)


def open_port(open_fn: Callable, wait_s: float):
    """Program kapatılıp hemen açıldığında Windows kapıyı birkaç saniye tutabilir: pes etmeden önce bekle."""
    deadline = time.monotonic() + wait_s
    while True:
        try:
            return open_fn()
        except OSError as e:
            if e.errno not in (errno.EADDRINUSE, errno.EACCES, 10048, 10013) or time.monotonic() >= deadline:
                raise
            time.sleep(0.4)


def port_error(port: int, e: OSError) -> str:
    if e.errno in (errno.EADDRINUSE, errno.EACCES, 10048, 10013):
        return T("Port {0} is in use. TranslateNX may already be open: close the other window and try again.", port)
    return f"{T('Port {0} could not be opened', port)}: {e}"


class BridgeServer:
    PORT_WAIT_S = 5.0

    def __init__(self, cfg: BridgeConfig, on_event: Optional[Callable[[Dict], None]] = None) -> None:
        self.cfg = cfg
        self.on_event = on_event
        self.hostname = socket.gethostname() or "TranslateNX-PC"
        self.win_ocr = WindowsOcrWorker()
        self.rapid_ocr = RapidOcrEngine()
        self.translator = TranslatorEngine()
        self.noun_guard = ProperNounGuard()
        self._httpd: Optional[ThreadingHTTPServer] = None
        self._http_thread: Optional[threading.Thread] = None
        self._tcp_sock: Optional[socket.socket] = None
        self._tcp_thread: Optional[threading.Thread] = None
        self._udp_sock: Optional[socket.socket] = None
        self._udp_thread: Optional[threading.Thread] = None
        self._stop_evt = threading.Event()
        self._http_sessions: "collections.OrderedDict[str, StreamSession]" = collections.OrderedDict()
        self._conns: set = set()
        self._state_lock = threading.Lock()
        self._last_error = ("", 0.0)
        self._last_frame_at = -1e9
        self.req_count = 0
        self.last_instant_sub: Optional[bool] = None  # Switch'in son TCP isteğindeki FLAG_INSTANT_SUB (GUI salt okunur gösterir)

    def is_busy(self) -> bool:
        """Switch şu anda kare gönderiyor mu? (Model indirme bu sırada yavaşlar.)"""
        return time.monotonic() - self._last_frame_at < 5.0

    def info_payload(self) -> Dict:
        return {
            "ok": True,
            "service": "translatenx-bridge",
            "v": 2,
            "device": "pc",
            "name": self.hostname,
            "port": self.cfg.port,
            "tcp_port": self.cfg.port + 2,
            "ocr": self.cfg.ocr_engine,
            "tr": self.cfg.tr_engine,
            "instant_sub": bool(self.cfg.instant_subtitles),
            "gpu": self.rapid_ocr.provider_label,
            "ocr_script": self.rapid_ocr.locked_script,
            "ocr_langs": self.win_ocr.available_langs,
        }

    def _resolve_ocr_lang(self, dst_lang: str) -> Tuple[str, str, bool]:
        """Dönüş: (ocr_lang_arg, src_lang_hint, force_rapidocr). Windows'ta kurulu olmayan dil seçildiyse RapidOCR'a otomatik geçer!"""
        req = (self.cfg.ocr_lang or "auto").strip().lower()
        avail = self.win_ocr.available_langs
        use_rapid_base = self.cfg.ocr_engine == "rapidocr" or (self.cfg.ocr_engine == "auto" and self.rapid_ocr.available)

        if req and req not in ("auto", "latin"):
            src_hint = req.split("-")[0]
            if use_rapid_base:
                return req, src_hint, False
            # Windows OCR seçili ama bu dil paketi Windows'ta kurulu mu?
            for tag in avail:
                if tag.lower() == req or tag.lower().startswith(src_hint + "-") or tag.lower() == src_hint:
                    return tag, src_hint, False
            # Windows'ta dil paketi yoksa (örn. JA/KO/RU/AR) RapidOCR varsa otomatik ona düş!
            if self.rapid_ocr.available:
                return req, src_hint, True
            return req, src_hint, False

        if use_rapid_base:
            return ("auto" if req == "auto" else "latin"), "auto", False

        dst_base = (dst_lang or "tr").split("-")[0].lower()
        if dst_base != "en":
            for tag in avail:
                if tag.lower().startswith("en"):
                    return tag, "auto", False
        for tag in avail:
            if tag.split("-")[0].lower() != dst_base:
                return tag, "auto", False
        return "auto", "auto", False

    @staticmethod
    def _compute_fast_thumb(jpeg_bytes: bytes):
        if _PilImage is None:
            return None
        try:
            im = _PilImage.open(io.BytesIO(jpeg_bytes))
            im.draft("L", (160, 90))
            return im.convert("L").resize((160, 90), _PilImage.Resampling.BILINEAR)
        except Exception:
            return None

    @staticmethod
    def _is_thumb_same(a, b) -> bool:
        if a is None or b is None or _PilChops is None:
            return False
        try:
            diff = _PilChops.difference(a, b)
            hist = diff.histogram()
            total = sum(hist)
            if total <= 0:
                return False
            mean_d = sum(i * c for i, c in enumerate(hist)) / total
            # 160x90'da tek satırlık yazı değişimi bile >=10 fark gösteren onlarca piksel üretir!
            changed_px = sum(hist[10:])
            return mean_d < 0.8 and changed_px <= 4
        except Exception:
            return False

    @staticmethod
    def _typed_on(cur: str, prev: str) -> bool:
        """cur, prev'in harf harf uzamış hali mi? (son iki harf yarım okunmuş olabilir)"""
        if len(prev) < 2 or len(cur) <= len(prev):
            return False
        return cur.startswith(prev[:max(2, len(prev) - 2)])

    @staticmethod
    def _is_growing_from(cur: str, prev: str) -> bool:
        if len(prev) < 4 or len(cur) < len(prev) + 3:
            return False
        pref = prev[:max(4, len(prev) - 2)]
        return cur.startswith(pref)

    @staticmethod
    def _rgb_luma(r: int, g: int, b: int) -> float:
        return (0.2126 * r + 0.7152 * g + 0.0722 * b) / 255.0

    @staticmethod
    def _thumb_diff_stats(a, b) -> Tuple[float, int, object]:
        if a is None or b is None or _PilChops is None:
            return 99.0, 999, None
        try:
            diff = _PilChops.difference(a, b)
            hist = diff.histogram()
            total = sum(hist)
            if total <= 0:
                return 0.0, 0, diff
            mean_d = sum(i * c for i, c in enumerate(hist)) / total
            changed_px = sum(hist[8:])
            return mean_d, changed_px, diff
        except Exception:
            return 99.0, 999, None

    @staticmethod
    def _is_box_region_changed(cur_thumb, ref_thumb, fallback_diff, box: Dict, min_mean: float = 0.0) -> bool:
        """Kutunun orijinal referans karesine göre piksel değişimi var mı? (Yumuşak fade-out'ları bile 1. karede yakalar!)"""
        diff_img = None
        if cur_thumb is not None and ref_thumb is not None and _PilChops is not None:
            try:
                diff_img = _PilChops.difference(cur_thumb, ref_thumb)
            except Exception:
                diff_img = fallback_diff
        else:
            diff_img = fallback_diff
        if diff_img is None:
            return True
        iw, ih = diff_img.size
        x0 = max(0, min(iw - 1, int(box["x"] * iw)))
        y0 = max(0, min(ih - 1, int(box["y"] * ih)))
        x1 = max(x0 + 1, min(iw, int((box["x"] + box["w"]) * iw) + 1))
        y1 = max(y0 + 1, min(ih, int((box["y"] + box["h"]) * ih) + 1))
        sub = diff_img.crop((x0, y0, x1, y1))
        hist = sub.histogram()
        total = sum(hist)
        if total <= 0:
            return True
        mean_d = sum(i * c for i, c in enumerate(hist)) / total
        if min_mean > 0:
            return mean_d >= min_mean
        changed_px = sum(hist[10:])
        return mean_d >= 3.5 or changed_px >= 3

    @classmethod
    def _sample_box_colors(cls, rgb_img, box: Dict) -> Tuple[int, int, int]:
        """Kenar varyanslı hibrit renk motoru: her zaman gerçek oyun rengini örnekler + düz zemin style=1, 3D sahne style=2 döner."""
        if rgb_img is None:
            return 0x10141C, 0xF5F7FA, 2
        iw, ih = rgb_img.size
        pix = rgb_img.load()
        x0 = max(0, min(iw - 2, int(round(box["x"] * iw))))
        y0 = max(0, min(ih - 2, int(round(box["y"] * ih))))
        x1 = max(x0 + 1, min(iw - 1, int(round((box["x"] + box["w"]) * iw))))
        y1 = max(y0 + 1, min(ih - 1, int(round((box["y"] + box["h"]) * ih))))

        ring: List[Tuple[int, int, int]] = []
        ty = max(0, y0 - 2)
        by = min(ih - 1, y1 + 2)
        lx = max(0, x0 - 2)
        rx = min(iw - 1, x1 + 2)
        sx = max(1, (x1 - x0) // 10)
        sy = max(1, (y1 - y0) // 6)
        for px in range(x0, x1 + 1, sx):
            ring.append(pix[px, ty])
            ring.append(pix[px, by])
        for py in range(y0, y1 + 1, sy):
            ring.append(pix[lx, py])
            ring.append(pix[rx, py])
        if not ring:
            return 0x10141C, 0xF5F7FA, 2

        rs = sorted(p[0] for p in ring)
        gs = sorted(p[1] for p in ring)
        bs = sorted(p[2] for p in ring)
        mid = len(ring) // 2
        bg_r, bg_g, bg_b = rs[mid], gs[mid], bs[mid]

        # Kenar piksel standart sapması (düz menü/diyalog balonu < 24 -> style=1 | 3D dokulu sahne >= 24 -> style=2)
        var_sum = 0.0
        for pr, pg, pb in ring:
            var_sum += ((pr - bg_r) ** 2 + (pg - bg_g) ** 2 + (pb - bg_b) ** 2) / 3.0
        border_std = (var_sum / len(ring)) ** 0.5
        style = 2 if border_std >= 24.0 else 1

        inside: List[Tuple[int, int, int, int]] = []
        ix_step = max(1, (x1 - x0) // 10)
        iy_step = max(1, (y1 - y0) // 6)
        for py in range(y0, y1 + 1, iy_step):
            for px in range(x0, x1 + 1, ix_step):
                pr, pg, pb = pix[px, py]
                dist2 = (pr - bg_r) ** 2 + (pg - bg_g) ** 2 + (pb - bg_b) ** 2
                inside.append((dist2, pr, pg, pb))

        bg_l = cls._rgb_luma(bg_r, bg_g, bg_b)
        if inside:
            inside.sort(key=lambda t: t[0], reverse=True)
            top_n = max(1, len(inside) // 4)
            top = inside[:top_n]
            fr = sorted(t[1] for t in top)[top_n // 2]
            fg = sorted(t[2] for t in top)[top_n // 2]
            fb = sorted(t[3] for t in top)[top_n // 2]
        else:
            fr, fg, fb = (248, 250, 255) if bg_l < 0.42 else (20, 24, 32)

        fg_l = cls._rgb_luma(fr, fg, fb)
        hi_l, lo_l = max(bg_l, fg_l), min(bg_l, fg_l)
        contrast = (hi_l + 0.05) / (lo_l + 0.05)
        if contrast < 4.5:
            if bg_l < 0.42:
                fr = min(255, int(fr * 0.35 + 248 * 0.65))
                fg = min(255, int(fg * 0.35 + 250 * 0.65))
                fb = min(255, int(fb * 0.35 + 255 * 0.65))
            else:
                fr = int(fr * 0.25 + 16 * 0.75)
                fg = int(fg * 0.25 + 20 * 0.75)
                fb = int(fb * 0.25 + 28 * 0.75)

        return (bg_r << 16) | (bg_g << 8) | bg_b, (fr << 16) | (fg << 8) | fb, style

    @staticmethod
    def _decode_color_sample_img(jpeg_bytes: bytes):
        if _PilImage is None:
            return None
        try:
            im = _PilImage.open(io.BytesIO(jpeg_bytes))
            im.draft("RGB", (320, 180))
            return im.convert("RGB").resize((320, 180), _PilImage.Resampling.BILINEAR)
        except Exception:
            return None

    @staticmethod
    def _overlaps(a: Dict, b: Dict) -> bool:
        ox = min(a["x"] + a["w"], b["x"] + b["w"]) - max(a["x"], b["x"])
        oy = min(a["y"] + a["h"], b["y"] + b["h"]) - max(a["y"], b["y"])
        return ox > 0 and oy > 0 and ox * oy >= 0.15 * min(a["w"] * a["h"], b["w"] * b["h"])

    @staticmethod
    def _box_iou(a: Dict, b: Dict) -> float:
        ax0, ay0, ax1, ay1 = a["x"], a["y"], a["x"] + a["w"], a["y"] + a["h"]
        bx0, by0, bx1, by1 = b["x"], b["y"], b["x"] + b["w"], b["y"] + b["h"]
        ix0, iy0 = max(ax0, bx0), max(ay0, by0)
        ix1, iy1 = min(ax1, bx1), min(ay1, by1)
        if ix1 <= ix0 or iy1 <= iy0:
            return 0.0
        inter = (ix1 - ix0) * (iy1 - iy0)
        union = a["w"] * a["h"] + b["w"] * b["h"] - inter
        return inter / union if union > 1e-6 else 0.0

    @classmethod
    def _match_score(cls, trk: Dict, det: Dict) -> float:
        ax0, ay0, ax1, ay1 = trk["x"], trk["y"], trk["x"] + trk["w"], trk["y"] + trk["h"]
        bx0, by0, bx1, by1 = det["x"], det["y"], det["x"] + det["w"], det["y"] + det["h"]
        ix0, iy0 = max(ax0, bx0), max(ay0, by0)
        ix1, iy1 = min(ax1, bx1), min(ay1, by1)
        inter = max(0.0, ix1 - ix0) * max(0.0, iy1 - iy0)
        a_area = max(1e-6, trk["w"] * trk["h"])
        b_area = max(1e-6, det["w"] * det["h"])
        union = a_area + b_area - inter
        iou = inter / union if union > 1e-6 else 0.0
        if iou >= 0.25:
            return iou + 0.5
        # Ortalanmış veya 1->2 satıra büyüyen daktilo kutusu (küçük kutu büyüğün içindeyse!)
        contain = inter / min(a_area, b_area)
        if contain >= 0.50:
            return 0.48 + contain * 0.2
        tcx, tcy = trk["x"] + trk["w"] * 0.5, trk["y"] + trk["h"] * 0.5
        dcx, dcy = det["x"] + det["w"] * 0.5, det["y"] + det["h"] * 0.5
        dist = ((tcx - dcx) ** 2 + (tcy - dcy) ** 2) ** 0.5
        left_close = abs(trk["x"] - det["x"]) <= 0.065 and abs(trk["y"] - det["y"]) <= 0.055
        if left_close or dist <= 0.075:
            return max(0.05, 0.45 - dist)
        # Aynı yatay bantta büyüyen metin öneki eşleşmesi (satır kaymalarında bile tek kutu kalır!)
        tc = trk.get("compact", "")
        dc = det.get("compact", "")
        if len(tc) >= 5 and len(dc) >= 5 and abs(trk["y"] - det["y"]) <= 0.14:
            shorter, longer = (tc, dc) if len(tc) <= len(dc) else (dc, tc)
            if longer.startswith(shorter[:min(8, len(shorter) - 1)]):
                return 0.35
        return 0.0

    @staticmethod
    def _looks_complete_sentence(text: str, compact: str) -> bool:
        t = (text or "").rstrip()
        if not t:
            return False
        return len(compact) >= 8 and t[-1] in ".!?。！？…\"'”)]"

    def http_session(self, client_ip: str) -> StreamSession:
        with self._state_lock:
            ses = self._http_sessions.setdefault(client_ip, StreamSession())
            self._http_sessions.move_to_end(client_ip)
            while len(self._http_sessions) > 8:
                self._http_sessions.popitem(last=False)
            return ses

    def process_image(self, jpeg_bytes: bytes, dst_lang: str, mode: str,
                      session: Optional[StreamSession] = None, **kw) -> Dict:
        """Hata olursa oturum durumu ilerlemez: aynı kare yeniden gelince iş baştan denenir."""
        ses = session if session is not None else StreamSession()
        self._last_frame_at = time.monotonic()
        with ses.lock:
            try:
                res = self._process(ses, jpeg_bytes, dst_lang, mode, **kw)
            except Exception as e:
                err = f"{type(e).__name__}: {e}"
                self._emit({"type": "error", "error": err})
                return {"ok": False, "error": err, "ocr_ms": 0, "tr_ms": 0}
            if mode == "stream" and res.get("ok"):
                if res.get("same_text") and not ses.synced:
                    visible = [b for b in ses.boxes if not b.get("is_nameplate")]
                    res = {"ok": True, "ocr_ms": res["ocr_ms"], "tr_ms": 0, "boxes": self._public_boxes(visible)}
                    if not visible:
                        res["no_text"] = True
                ses.synced = True
            return res

    @staticmethod
    def _public_boxes(boxes: List[Dict]) -> List[Dict]:
        return [{k: b[k] for k in ("x", "y", "w", "h", "lines", "style", "bg", "fg", "src", "tr")} for b in boxes]

    def _process(self, ses: StreamSession, jpeg_bytes: bytes, dst_lang: str, mode: str,
                      reset: bool = False, advance_hint: bool = False,
                      scene_hint: bool = False, transport: str = "HTTP",
                      roi: Optional[Tuple[float, float, float, float]] = None,
                      instant_sub: bool = False, net_ms: int = 0) -> Dict:
        t0 = time.perf_counter()
        stream_mode = (mode == "stream")
        use_instant = bool(instant_sub or self.cfg.instant_subtitles)
        if transport == "TCP V2":
            prev_sub = self.last_instant_sub
            self.last_instant_sub = bool(instant_sub)
            if prev_sub != self.last_instant_sub:
                self._emit({"type": "subtitle_mode", "instant_sub": self.last_instant_sub})

        self.noun_guard.set_user_names(self.cfg.custom_names)
        keep_pn = bool(self.cfg.auto_name_guard)
        # Dil / motor / bölge değiştiyse ekrandaki eski çeviriler geçersizdir
        key = (dst_lang, roi, self.cfg.tr_engine, self.cfg.ocr_engine, keep_pn, self.cfg.custom_names,
               tuple(sorted(self.cfg.tr_opt.items())))
        if stream_mode and (reset or key != ses.key):
            ses.reset()
            ses.key = key

        # 0) Switch 0-copy ham JPEG gönderdiyse kırpmayı PC'de <1 ms'de yap (Switch CPU'sundan ~55 ms kazanç!)
        work_img = None
        ocr_jpeg = jpeg_bytes
        if roi is not None and _PilImage is not None:
            try:
                rx, ry, rw, rh = roi
                im_full = _PilImage.open(io.BytesIO(jpeg_bytes))
                iw, ih = im_full.size
                x0 = max(0, min(iw - 16, int(round(rx * iw))))
                y0 = max(0, min(ih - 16, int(round(ry * ih))))
                x1 = max(x0 + 16, min(iw, int(round((rx + rw) * iw))))
                y1 = max(y0 + 16, min(ih, int(round((ry + rh) * ih))))
                work_img = im_full.crop((x0, y0, x1, y1)).convert("RGB")
            except Exception:
                work_img = None

        # 1) 160x90 hızlı görsel sahne & piksel farkı (~0.6 ms)
        thumb = None
        diff_img = None
        scene_jump = scene_hint
        if stream_mode:
            if work_img is not None:
                thumb = work_img.convert("L").resize((160, 90), _PilImage.Resampling.BILINEAR)
            else:
                thumb = self._compute_fast_thumb(jpeg_bytes)
            if thumb is not None:
                same_frame = False
                if ses.last_thumb is not None:
                    mean_d, chg_px, diff_img = self._thumb_diff_stats(thumb, ses.last_thumb)
                    if mean_d > 16.0:
                        scene_jump = True
                    same_frame = (
                        not ses.pending
                        and not advance_hint
                        and not scene_hint
                        and mean_d < 0.35
                        and chg_px <= 1
                    )
                if same_frame:
                    ms = max(1, int((time.perf_counter() - t0) * 1000))
                    return {"ok": True, "same_text": True, "ocr_ms": ms, "tr_ms": 0, "boxes": []}

        ocr_lang_used, src_hint, force_rapid = self._resolve_ocr_lang(dst_lang)
        use_google_vis = self.cfg.ocr_engine == "google_vision" and bool(self.cfg.vision_key.strip())
        use_ocrspace = self.cfg.ocr_engine == "ocrspace" and bool(self.cfg.ocrspace_key.strip())
        use_azure = (self.cfg.ocr_engine == "azure_vision" and bool(self.cfg.azure_vision_key.strip())
                     and bool(self.cfg.azure_vision_endpoint.strip()))
        use_rapid = (
            not use_google_vis
            and not use_ocrspace
            and not use_azure
            and (self.cfg.ocr_engine in ("auto", "rapidocr") or force_rapid)
            and self.rapid_ocr.available
        )

        if work_img is not None and not use_rapid:
            buf = io.BytesIO()
            work_img.save(buf, format="JPEG", quality=85)
            ocr_jpeg = buf.getvalue()

        ocr_script_label = ""
        if use_google_vis:
            try:
                ok, raw_lines, err = run_google_vision_ocr(ocr_jpeg, self.cfg.vision_key.strip())
                ocr_script_label = "Google Vision API"
            except Exception as e:
                ok, raw_lines, err = False, [], str(e)
        elif use_ocrspace:
            try:
                ok, raw_lines, err = run_ocrspace_ocr(ocr_jpeg, self.cfg.ocrspace_key.strip())
                ocr_script_label = "OCR.space API"
            except Exception as e:
                ok, raw_lines, err = False, [], str(e)
        elif use_azure:
            # Azure en az 50x50 piksel ister; daha küçük bölge seçilmişse hata metni kullanıcıya gösterilir
            try:
                ok, raw_lines, err = run_azure_vision_ocr(ocr_jpeg, self.cfg.azure_vision_key.strip(),
                                                          self.cfg.azure_vision_endpoint)
                ocr_script_label = "Azure Vision API"
            except Exception as e:
                ok, raw_lines, err = False, [], str(e)
        elif use_rapid:
            if (self.cfg.ocr_lang or "auto").strip().lower() == "auto":
                ok, raw_lines, err = self.rapid_ocr.recognize_auto(work_img if work_img is not None else ocr_jpeg)
                ocr_script_label = self.rapid_ocr.locked_script
            else:
                ok, raw_lines, err = self.rapid_ocr.recognize(work_img if work_img is not None else ocr_jpeg, ocr_lang_used)
                ocr_script_label = f"PP-OCRv5 ({ocr_lang_used})"
        else:
            ok, raw_lines, err = self.win_ocr.recognize(ocr_jpeg, ocr_lang_used)
            ocr_script_label = "Windows OCR"
        t1 = time.perf_counter()
        ocr_ms = int((t1 - t0) * 1000)

        if not ok:
            self._emit({"type": "error", "error": err, "ocr_ms": ocr_ms})
            return {"ok": False, "error": err, "ocr_ms": ocr_ms, "tr_ms": 0}

        grouped_raw = merge_dialogue_lines(raw_lines) if self.cfg.merge_lines else [
            dict(ln, lines=1) for ln in raw_lines if is_translatable_line(ln.get("text", ""))
        ]
        grouped: List[Dict] = []
        for g in grouped_raw:
            cleaned = clean_ocr_text(g.get("text", ""))
            if not cleaned or not is_translatable_line(cleaned):
                continue
            g["text"] = cleaned
            grouped.append(g)

        if grouped:
            if work_img is not None:
                rgb_small = work_img.resize((320, 180), _PilImage.Resampling.BILINEAR)
            else:
                rgb_small = self._decode_color_sample_img(ocr_jpeg)
        else:
            rgb_small = None
        for g in grouped:
            bg, fg, style = self._sample_box_colors(rgb_small, g)
            g["bg"] = bg
            g["fg"] = fg
            g["style"] = style
            g["compact"] = normalize_compact(g["text"])
            g["is_nameplate"] = keep_pn and self.noun_guard.is_speaker_nameplate(g, grouped)

        # ─── NORMAL (TEK KARE) MODU ───
        if not stream_mode:
            if not grouped:
                self._emit({"type": "no_text", "ocr_ms": ocr_ms, "kb": len(jpeg_bytes) // 1024})
                return {"ok": True, "no_text": True, "ocr_ms": ocr_ms, "tr_ms": 0, "boxes": []}
            trans_idx = [i for i, g in enumerate(grouped) if not g["is_nameplate"]]
            src_texts = [grouped[i]["text"] for i in trans_idx]
            tr_map: Dict[int, str] = {}
            tr_ms = 0
            if src_texts:
                ok_tr, tr_lines, err_tr = self.translator.translate_lines(
                    src_texts, dst_lang, self.cfg.tr_engine, self.cfg.tr_key, src_hint,
                    noun_guard=self.noun_guard, keep_proper_nouns=keep_pn, opts=self.cfg.tr_opt,
                )
                tr_ms = int((time.perf_counter() - t1) * 1000)
                if not ok_tr:
                    self._emit({"type": "error", "error": err_tr, "ocr_ms": ocr_ms, "tr_ms": tr_ms})
                    return {"ok": False, "error": err_tr, "ocr_ms": ocr_ms, "tr_ms": tr_ms}
                for gi, tr_t in zip(trans_idx, tr_lines):
                    tr_map[gi] = tr_t
            boxes = [{
                "x": g["x"], "y": g["y"], "w": g["w"], "h": g["h"],
                "lines": int(g.get("lines", 1)), "style": g["style"], "bg": g["bg"], "fg": g["fg"],
                "src": g["text"], "tr": tr_map[i],
            } for i, g in enumerate(grouped) if i in tr_map]
            if not boxes:
                return {"ok": True, "no_text": True, "ocr_ms": ocr_ms, "tr_ms": 0, "boxes": []}
            self.req_count += 1
            self._emit({
                "type": "translated", "mode": mode, "transport": transport, "ocr_ms": ocr_ms, "tr_ms": tr_ms, "net_ms": net_ms,
                "total_ms": ocr_ms + tr_ms, "kb": len(jpeg_bytes) // 1024, "count": len(boxes),
                "preview_src": boxes[0]["src"][:90], "preview_tr": boxes[0]["tr"][:90],
                "instant_sub": self.last_instant_sub, "gpu": self.rapid_ocr.provider_label,
                "ocr_script": ocr_script_label,
            })
            return {"ok": True, "ocr_ms": ocr_ms, "tr_ms": tr_ms, "boxes": boxes}

        # ─── ANLIK AKIŞ: SIFIR-GECİKMELİ TEMİZLİK + DAKTİLO TAMAMLANMA BEKLEMELİ IoU TAKİPÇİSİ ───
        now = time.perf_counter()
        prev_boxes = [dict(b) for b in ses.boxes]
        prev_staging = ses.staging

        for g in grouped:
            g["weak"] = is_weak(g["compact"], g.get("score", 1.0))

        # Aynı paragraf bir karede bütün, ötekinde parça parça okunabilir (ya da bir satırı atlanabilir): kutu yerinde kalsın
        held: set = set()
        used_d: set = set()
        waiting = False
        if not scene_jump:
            for ti, trk in enumerate(prev_boxes):
                if trk.get("is_nameplate"):
                    continue
                parts = [di for di, d in enumerate(grouped)
                         if di not in used_d and not d["is_nameplate"] and share_inside(trk, d) >= 0.6]
                if not parts or not all(is_part_of(grouped[di]["compact"], trk["compact"]) for di in parts):
                    continue
                full = sum(len(grouped[di]["compact"]) for di in parts) >= 0.85 * len(trk["compact"])
                if full and len(parts) == 1:
                    continue  # olağan eşleşme
                if full or not self._is_box_region_changed(thumb, trk.get("ref_thumb"), diff_img, trk):
                    trk["miss"] = 0
                elif trk.get("miss", 0) < 1:
                    trk["miss"] = 1
                    waiting = True
                else:
                    continue
                held.add(ti)
                used_d.update(parts)
            for di, det in enumerate(grouped):
                if di in used_d or det["is_nameplate"]:
                    continue
                inner = [ti for ti, t in enumerate(prev_boxes)
                         if ti not in held and not t.get("is_nameplate") and share_inside(det, t) >= 0.6]
                if (len(inner) >= 2 and all(is_part_of(prev_boxes[ti]["compact"], det["compact"]) for ti in inner)
                        and sum(len(prev_boxes[ti]["compact"]) for ti in inner) >= 0.85 * len(det["compact"])):
                    for ti in inner:
                        prev_boxes[ti]["miss"] = 0
                    held.update(inner)
                    used_d.add(di)

        pairs: List[Tuple[float, int, int]] = []
        for ti, trk in enumerate(prev_boxes):
            for di, det in enumerate(grouped):
                if ti in held or di in used_d:
                    continue
                sc = self._match_score(trk, det)
                if sc > 0.0:
                    pairs.append((sc, ti, di))
        pairs.sort(key=lambda p: p[0], reverse=True)

        matched_t = {}
        matched_d = set()
        for _sc, ti, di in pairs:
            if ti not in matched_t and di not in matched_d:
                matched_t[ti] = di
                matched_d.add(di)

        next_boxes: List[Dict] = []
        next_staging: List[Dict] = []
        need_tr_idx: List[int] = []
        need_tr_txt: List[str] = []
        ahead_txt: List[str] = []
        free_engine = self.cfg.tr_engine in ("offline_ct2", "google_free")
        changed = False
        has_pending = waiting
        next_recent = [r for r in ses.recent if now - r["gone_at"] < 2.0]

        def drop(trk: Dict, may_return: bool = True) -> None:
            nonlocal changed
            if not trk.get("is_nameplate"):
                changed = True
                if may_return and not is_weak(trk["compact"]):
                    next_recent.append(dict(trk, gone_at=now))

        def find_prev_stage(det: Dict) -> Optional[Dict]:
            best, best_sc = None, 0.0
            for st in prev_staging:
                sc = self._match_score(st, det)
                if sc > best_sc:
                    best_sc, best = sc, st
            return best

        def stage_or_commit(det: Dict, grown_from: Optional[Dict] = None, doubt: bool = False) -> None:
            nonlocal changed, has_pending
            if det["is_nameplate"]:
                # Konuşmacı adını takip et ama çevirme ve ekrana kutu basma!
                next_boxes.append({
                    "x": det["x"], "y": det["y"], "w": det["w"], "h": det["h"],
                    "lines": int(det.get("lines", 1)), "style": det["style"], "bg": det["bg"], "fg": det["fg"],
                    "src": det["text"], "compact": det["compact"], "tr": det["text"],
                    "is_nameplate": True, "miss": 0, "ref_thumb": thumb,
                })
                return

            back = next((r for r in next_recent if is_same_text_fuzzy(det["compact"], r["compact"])
                         and self._match_score(r, det) >= 0.45), None)
            if back is not None:
                next_recent.remove(back)
                next_boxes.append(dict(back, x=det["x"], y=det["y"], w=det["w"], h=det["h"], lines=int(det.get("lines", 1)),
                                       miss=0, ref_thumb=thumb))
                changed = True
                return

            st = find_prev_stage(det)
            is_complete = self._looks_complete_sentence(det["text"], det["compact"])

            # Yavaş daktilo koruması: tek harf veya kutu boyutu bile değiştiyse sayacı sıfırla,
            # gerçek sessizlik + ardışık özdeş kare sağlanmadan ASLA erken kutu basma!
            if st is None:
                text_same = False
                first_seen = now
                last_change = now
                saw_growth = typed = grown_from is not None
                stable_frames = 0
                if grown_from is not None:
                    # Bu yazının başı çevrilip gösterilmişti: erken davranmışız, duraksamayı öğren
                    ses.pace.paused(now - grown_from.get("last_change", now))
            else:
                typed = st.get("typed", False)
                first_seen = st["first_seen"]
                size_same = (abs(det["w"] - st["w"]) <= 0.015 and abs(det["h"] - st["h"]) <= 0.015)
                text_same = (det["compact"] == st["compact"])
                if text_same and size_same:
                    last_change = st["last_change"]
                    saw_growth = st["saw_growth"]
                    stable_frames = st.get("stable_frames", 0) + 1
                else:
                    if self._typed_on(det["compact"], st["compact"]):
                        if typed:
                            ses.pace.paused(now - st["last_change"])
                        typed = True
                    last_change = now
                    saw_growth = True
                    stable_frames = 0

            # Yazının oturduğu kesinleşmeden çeviriye arka planda başla: beklerken geçen süre boşa gitmez.
            # Kotalı/ücretli servislerde yalnızca harf harf akmayan ve ikinci kez aynı okunan yazı için.
            ahead = st is not None and text_same and st.get("ahead", False)
            if not ahead and not use_instant and (
                (stable_frames >= 1 and (free_engine or not saw_growth))
                or (free_engine and is_complete and not saw_growth)
            ):
                ahead = True
                ahead_txt.append(det["text"])

            still_for = now - last_change
            # Anlık Altyazı (daktilosuz): 0 ms anında çevir!
            # Bekle ve Çevir: harf harf yazılan metin oyunun duraksamasından uzun süre sabit kalınca; aniden gelen
            # tam cümle >=160 ms + 1 kare sonra çevrilir.
            if det["weak"]:
                ready = still_for >= 0.6 and stable_frames >= 3
            elif use_instant:
                # Kısa yazı ya da ekrandakinin biraz farklı okunmuşu: ikinci karede de aynıysa göster
                sure = not doubt and ((grown_from is not None and len(det["compact"]) >= 6) or st is not None or is_complete or len(det["compact"]) >= 12)
                ready = sure or stable_frames >= 1
            elif (now - first_seen) >= (12.0 if typed else 4.5):
                ready = True
            elif typed:
                ready = (still_for >= ses.pace.still_needed(is_complete) and stable_frames >= 2)
            elif saw_growth:
                ready = (still_for >= 0.28 and stable_frames >= 2)
            elif is_complete and len(det["compact"]) >= 12:
                ready = (still_for >= 0.16 and stable_frames >= 1)
            else:
                ready = (still_for >= 0.26 and stable_frames >= 2)

            if not ready:
                next_staging.append({
                    "x": det["x"], "y": det["y"], "w": det["w"], "h": det["h"],
                    "compact": det["compact"],
                    "first_seen": first_seen,
                    "last_change": last_change,
                    "saw_growth": saw_growth,
                    "typed": typed,
                    "stable_frames": stable_frames,
                    "ahead": ahead,
                })
                has_pending = True
                return

            nb = {
                "x": det["x"], "y": det["y"], "w": det["w"], "h": det["h"],
                "lines": int(det.get("lines", 1)), "style": det["style"], "bg": det["bg"], "fg": det["fg"],
                "src": det["text"], "compact": det["compact"], "tr": det["text"],
                "is_nameplate": False, "miss": 0, "ref_thumb": thumb, "last_change": last_change,
            }
            ses.pace.finished(typed)
            need_tr_idx.append(len(next_boxes))
            need_tr_txt.append(det["text"])
            next_boxes.append(nb)
            changed = True

        for ti, trk in enumerate(prev_boxes):
            if ti in held:
                next_boxes.append(trk)
            elif ti in matched_t:
                det = grouped[matched_t[ti]]
                trk["miss"] = 0
                # Pikseller hiç değişmediyse 1 harflik OCR dalgalanmasında mevcut düzgün çeviriyi bozma!
                px_unchanged = (
                    not scene_jump
                    and not self._is_box_region_changed(thumb, trk.get("ref_thumb"), diff_img, trk)
                    and len(det["compact"]) <= len(trk["compact"]) + 1
                )
                same = is_same_text_fuzzy(det["compact"], trk["compact"])
                if det["compact"] and (same or px_unchanged):
                    # Önce diyalog yokken tek başına görünen konuşmacı adı, altına diyalog gelince anında gizlensin!
                    if det["is_nameplate"] and not trk.get("is_nameplate"):
                        trk["is_nameplate"] = True
                        changed = True
                    moved = same and (abs(det["x"] - trk["x"]) > 0.018 or abs(det["y"] - trk["y"]) > 0.018 or
                                      abs(det["w"] - trk["w"]) > 0.025 or abs(det["h"] - trk["h"]) > 0.022)
                    if moved:
                        trk["x"], trk["y"], trk["w"], trk["h"] = det["x"], det["y"], det["w"], det["h"]
                        trk["bg"], trk["fg"], trk["style"] = det["bg"], det["fg"], det["style"]
                        trk["ref_thumb"] = thumb
                        if not trk.get("is_nameplate"):
                            changed = True
                    next_boxes.append(trk)
                else:
                    # Yazı gerçekten değişti veya büyüdü! ESKİ KUTUYU ANINDA KALDIR, yenisi tam bitince tek seferde çevir!
                    # Yalnız birkaç harfi farklıysa okuma dalgalanmasıdır: yenisi kesinleşene kadar eskisi dursun.
                    grown = self._typed_on(det["compact"], trk["compact"])
                    doubt = (not scene_jump and not grown and not det["is_nameplate"] and not trk.get("is_nameplate")
                             and is_similar(det["compact"], trk["compact"]))
                    if doubt:
                        before = len(next_boxes)
                        stage_or_commit(det, None, True)
                        if len(next_boxes) == before:
                            next_boxes.append(trk)
                    else:
                        drop(trk, not grown)
                        stage_or_commit(det, trk if grown else None)
            else:
                # Yerine yeni bir yazı geldiyse eski çeviri onun üstünde bir kare bile kalmasın
                replaced = any(self._overlaps(trk, d) for d in grouped if not d["weak"])
                # Kutu kayboldu: sahne sıçradıysa veya yazının yeri belirgin değiştiyse 1. KAREDE SİL! Yalnız arkası
                # kıpırdadıysa yazı bir karelik okunamamış olabilir; kutu yanıp sönmesin diye bir kare daha bekle
                pixels_changed = scene_jump or self._is_box_region_changed(thumb, trk.get("ref_thumb"), diff_img, trk, 12.0)
                trk["miss"] = trk.get("miss", 0) + 1
                if not pixels_changed and not replaced and trk["miss"] < 2:
                    has_pending = True
                    next_boxes.append(trk)
                else:
                    drop(trk)

        for di, det in enumerate(grouped):
            if di in matched_d or di in used_d:
                continue
            if det["weak"] and any(share_inside(b, det) >= 0.6 for b in next_boxes):
                continue  # gösterilen yazının içinden okunmuş kırıntı
            stage_or_commit(det)

        ahead_txt = [t for t in ahead_txt if t not in need_tr_txt]
        if ahead_txt:
            self.translator.prefetch(
                ahead_txt, dst_lang, self.cfg.tr_engine, self.cfg.tr_key, src_hint,
                noun_guard=self.noun_guard, keep_proper_nouns=keep_pn, opts=self.cfg.tr_opt,
            )

        tr_ms = 0
        if need_tr_txt:
            ok_tr, tr_lines, err_tr = self.translator.translate_lines(
                need_tr_txt, dst_lang, self.cfg.tr_engine, self.cfg.tr_key, src_hint,
                noun_guard=self.noun_guard, keep_proper_nouns=keep_pn, opts=self.cfg.tr_opt,
            )
            tr_ms = int((time.perf_counter() - t1) * 1000)
            if not ok_tr:
                self._emit({"type": "error", "error": err_tr, "ocr_ms": ocr_ms, "tr_ms": tr_ms})
                return {"ok": False, "error": err_tr, "ocr_ms": ocr_ms, "tr_ms": tr_ms}
            for bi, tr_t in zip(need_tr_idx, tr_lines):
                next_boxes[bi]["tr"] = tr_t

        # Durum yalnızca burada, OCR + çeviri başarıyla bittikten sonra ilerler
        ses.last_thumb, ses.boxes, ses.staging, ses.pending = thumb, next_boxes, next_staging, has_pending
        ses.recent = next_recent

        if not changed:
            return {"ok": True, "same_text": True, "ocr_ms": ocr_ms, "tr_ms": 0, "boxes": []}

        visible_boxes = [b for b in next_boxes if not b.get("is_nameplate")]
        if not visible_boxes:
            self._emit({"type": "cleared", "ocr_ms": ocr_ms})
            return {"ok": True, "no_text": True, "ocr_ms": ocr_ms, "tr_ms": 0, "boxes": []}

        out_boxes = self._public_boxes(visible_boxes)

        if need_tr_idx:
            self.req_count += 1
            first_new = next_boxes[need_tr_idx[0]]
            self._emit({
                "type": "translated", "mode": "stream", "transport": transport, "ocr_ms": ocr_ms, "tr_ms": tr_ms, "net_ms": net_ms,
                "total_ms": ocr_ms + tr_ms, "kb": len(jpeg_bytes) // 1024, "count": len(out_boxes),
                "preview_src": first_new["src"][:90], "preview_tr": first_new["tr"][:90],
                "instant_sub": self.last_instant_sub, "gpu": self.rapid_ocr.provider_label,
                "ocr_script": ocr_script_label,
            })
        return {"ok": True, "ocr_ms": ocr_ms, "tr_ms": tr_ms, "boxes": out_boxes}

    def _emit(self, evt: Dict) -> None:
        if evt.get("type") == "error":
            # Aynı hata her karede yinelenir; listeyi doldurmasın
            now = time.monotonic()
            if evt.get("error") == self._last_error[0] and now - self._last_error[1] < 10.0:
                return
            self._last_error = (evt.get("error"), now)
        if self.on_event:
            try:
                self.on_event(evt)
            except Exception:
                pass

    def start(self) -> None:
        self._stop_evt.clear()
        server_ref = self

        class Handler(BaseHTTPRequestHandler):
            protocol_version = "HTTP/1.1"

            def log_message(self, format, *args):
                pass

            def handle(self):
                if is_lan_client(self.client_address[0]):
                    super().handle()

            def _send_json(self, code: int, obj: Dict) -> None:
                raw = json.dumps(obj, ensure_ascii=False, separators=(",", ":")).encode("utf-8")
                self.send_response(code)
                self.send_header("Content-Type", "application/json; charset=utf-8")
                self.send_header("Content-Length", str(len(raw)))
                self.send_header("Connection", "keep-alive")
                self.end_headers()
                self.wfile.write(raw)

            def do_GET(self):
                parsed = urllib.parse.urlparse(self.path)
                if parsed.path == "/ping":
                    server_ref._emit({"type": "ping", "client_ip": self.client_address[0]})
                    self._send_json(200, server_ref.info_payload())
                else:
                    html = (
                        "<html><body style='background:#070B15;color:#E6F4FF;font-family:Segoe UI,sans-serif;padding:32px'>"
                        "<h2 style='color:#00F0EA'>TranslateNX</h2>"
                        f"<p>OCR: <b>{server_ref.cfg.ocr_engine}</b> | {T('Translation')}: <b>{server_ref.cfg.tr_engine}</b></p>"
                        "</body></html>"
                    ).encode("utf-8")
                    self.send_response(200)
                    self.send_header("Content-Type", "text/html; charset=utf-8")
                    self.send_header("Content-Length", str(len(html)))
                    self.end_headers()
                    self.wfile.write(html)

            def _sync_settings(self) -> None:
                # JSON türü zorunlu: tarayıcıdaki yabancı bir sayfa bu türü izinsiz gönderemez
                ctype = (self.headers.get("Content-Type") or "").split(";")[0].strip().lower()
                clen = self.headers.get("Content-Length") or "0"
                clen = int(clen) if clen.isascii() and clen.isdigit() else 0
                if ctype != "application/json" or not 0 < clen <= MAX_SETTINGS_BODY:
                    self.close_connection = True
                    self._send_json(400, {"ok": False, "error": "Invalid settings"})
                    return
                try:
                    msg = json.loads(self.rfile.read(clen).decode("utf-8"))
                    reply, changed = server_ref.cfg.switch.exchange(msg if isinstance(msg, dict) else {})
                except ValueError:
                    self._send_json(400, {"ok": False, "error": "Invalid settings"})
                    return
                self._send_json(200, reply)
                server_ref._emit({"type": "switch_settings", "changed": changed})

            def do_POST(self):
                parsed = urllib.parse.urlparse(self.path)
                if parsed.path == "/settings":
                    self._sync_settings()
                    return
                if parsed.path != "/translate":
                    self._send_json(404, {"ok": False, "error": "Not found"})
                    return
                clen = int(self.headers.get("Content-Length", "0"))
                if clen <= 0 or clen > 8 * 1024 * 1024:
                    self._send_json(400, {"ok": False, "error": "Invalid image size"})
                    return
                body = self.rfile.read(clen)
                qs = urllib.parse.parse_qs(parsed.query)
                dst = (qs.get("dst") or ["tr"])[0]
                mode = (qs.get("mode") or ["normal"])[0]
                reset = ((qs.get("reset") or ["0"])[0] == "1")
                advance = ((qs.get("advance") or ["0"])[0] == "1")
                scene = ((qs.get("scene") or ["0"])[0] == "1")
                instant = ((qs.get("instant") or ["0"])[0] == "1")
                result = server_ref.process_image(
                    body, dst, mode, session=server_ref.http_session(self.client_address[0]),
                    reset=reset, advance_hint=advance, scene_hint=scene, transport="HTTP", instant_sub=instant,
                )
                self._send_json(200, result)

        class Server(ThreadingHTTPServer):
            allow_reuse_address = False
            daemon_threads = True

            def server_bind(self):
                exclusive_port(self.socket)
                # HTTPServer burada bilgisayarın tam adını ağa sorar; Mac'te cevap gelmezse açılış uzun süre takılır
                socketserver.TCPServer.server_bind(self)
                self.server_name, self.server_port = self.server_address[:2]

        # İki kapı da burada açılır: biri doluysa "Hazır" görünüp Switch'i bekletmek yerine açıkça hata verilir
        try:
            self._httpd = open_port(lambda: Server(("0.0.0.0", self.cfg.port), Handler), self.PORT_WAIT_S)
        except OSError as e:
            raise RuntimeError(port_error(self.cfg.port, e)) from None
        tcp = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        try:
            exclusive_port(tcp)
            open_port(lambda: tcp.bind(("0.0.0.0", self.cfg.port + 2)), self.PORT_WAIT_S)
            tcp.listen(4)
        except OSError as e:
            tcp.close()
            self._httpd.server_close()
            self._httpd = None
            raise RuntimeError(port_error(self.cfg.port + 2, e)) from None
        self._tcp_sock = tcp
        self._http_thread = threading.Thread(target=self._httpd.serve_forever, daemon=True)
        self._http_thread.start()

        self._tcp_thread = threading.Thread(target=self._tcp_v2_loop, daemon=True)
        self._tcp_thread.start()

        self._udp_thread = threading.Thread(target=self._udp_discovery_loop, daemon=True)
        self._udp_thread.start()
        threading.Thread(target=self._prewarm_translator, daemon=True).start()

    @staticmethod
    def _recv_exact(conn: socket.socket, n: int) -> Optional[bytes]:
        buf = bytearray()
        while len(buf) < n:
            chunk = conn.recv(n - len(buf))
            if not chunk:
                return None
            buf.extend(chunk)
        return bytes(buf)

    @staticmethod
    def _encode_tcp_v2_response(res: Dict) -> bytes:
        ocr_ms = max(0, min(65535, int(res.get("ocr_ms", 0))))
        tr_ms = max(0, min(65535, int(res.get("tr_ms", 0))))
        if not res.get("ok"):
            if res.get("no_text"):
                return struct.pack("<4sBHHH", b"TXR2", 2, ocr_ms, 0, 0)
            err_b = utf8_prefix(str(res.get("error", "Error")), 1024)
            return struct.pack("<4sBHHH", b"TXR2", 3, ocr_ms, tr_ms, len(err_b)) + err_b
        if res.get("same_text"):
            return struct.pack("<4sBHHH", b"TXR2", 0, ocr_ms, 0, 0)
        if res.get("no_text"):
            return struct.pack("<4sBHHH", b"TXR2", 2, ocr_ms, 0, 0)
        boxes = (res.get("boxes") or [])[:MAX_BOXES]
        parts = [struct.pack("<4sBHHH", b"TXR2", 1, ocr_ms, tr_ms, len(boxes))]
        for b in boxes:
            x16 = max(0, min(65535, int(round(float(b["x"]) * 65535))))
            y16 = max(0, min(65535, int(round(float(b["y"]) * 65535))))
            w16 = max(0, min(65535, int(round(float(b["w"]) * 65535))))
            h16 = max(0, min(65535, int(round(float(b["h"]) * 65535))))
            lines = max(1, min(16, int(b.get("lines", 1))))
            style = max(0, min(2, int(b.get("style", 1))))
            bg = int(b.get("bg", 0x10141C)) & 0xFFFFFF
            fg = int(b.get("fg", 0xFFFFFF)) & 0xFFFFFF
            src_b = utf8_prefix(str(b.get("src", "")), MAX_TEXT_BYTES)
            tr_b = utf8_prefix(str(b.get("tr", "")), MAX_TEXT_BYTES)
            parts.append(struct.pack(
                "<HHHHBBBBBBBBHH",
                x16, y16, w16, h16,
                lines, style,
                (bg >> 16) & 0xFF, (bg >> 8) & 0xFF, bg & 0xFF,
                (fg >> 16) & 0xFF, (fg >> 8) & 0xFF, fg & 0xFF,
                len(src_b), len(tr_b),
            ))
            parts.append(src_b)
            parts.append(tr_b)
        return b"".join(parts)

    def _handle_tcp_v2_client(self, conn: socket.socket, addr) -> None:
        session = StreamSession()
        with self._state_lock:
            self._conns.add(conn)
        try:
            if not is_lan_client(addr[0]):
                return
            conn.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
            conn.settimeout(300.0)  # tuşla çeviri modunda iki basış arası uzun olabilir
            self._emit({"type": "ping", "client_ip": f"{addr[0]} (TCP V2)"})
            while not self._stop_evt.is_set():
                hdr = self._recv_exact(conn, 13)
                if hdr is None:
                    break
                magic, flags, dst_raw, jpeg_len = struct.unpack("<4sB4sI", hdr)
                if magic != b"TXB2" or jpeg_len == 0 or jpeg_len > 4 * 1024 * 1024:
                    break
                roi = None
                if flags & FLAG_CROP_ROI:
                    roi_b = self._recv_exact(conn, 8)
                    if roi_b is None:
                        break
                    rx16, ry16, rw16, rh16 = struct.unpack("<HHHH", roi_b)
                    rx, ry = rx16 / 65535.0, ry16 / 65535.0
                    rw, rh = max(0.02, rw16 / 65535.0), max(0.02, rh16 / 65535.0)
                    roi = (rx, ry, min(1.0 - rx, rw), min(1.0 - ry, rh))
                rx0 = time.perf_counter()
                jpeg = self._recv_exact(conn, jpeg_len)
                if jpeg is None:
                    break
                net_ms = int((time.perf_counter() - rx0) * 1000)
                dst = dst_raw.split(b"\x00", 1)[0].decode("ascii", errors="ignore") or "tr"
                mode = "stream" if (flags & FLAG_STREAM) else "normal"
                res = self.process_image(
                    jpeg,
                    dst,
                    mode,
                    session=session,
                    reset=bool(flags & FLAG_RESET),
                    advance_hint=bool(flags & FLAG_ADVANCE),
                    scene_hint=bool(flags & FLAG_SCENE_HINT),
                    transport="TCP V2",
                    roi=roi,
                    instant_sub=bool(flags & FLAG_INSTANT_SUB),
                    net_ms=net_ms,
                )
                conn.sendall(self._encode_tcp_v2_response(res))
        except Exception:
            pass
        finally:
            with self._state_lock:
                self._conns.discard(conn)
            try:
                conn.close()
            except Exception:
                pass

    def _tcp_v2_loop(self) -> None:
        sock = self._tcp_sock
        if sock is None:
            return
        sock.settimeout(0.5)
        while not self._stop_evt.is_set():
            try:
                conn, addr = sock.accept()
                threading.Thread(target=self._handle_tcp_v2_client, args=(conn, addr), daemon=True).start()
            except socket.timeout:
                continue
            except Exception:
                if self._stop_evt.is_set():
                    break
        sock.close()

    def _prewarm_translator(self) -> None:
        # Uygulama açılır açılmaz GPU OCR + Yerel Çeviri + Google bağlantısını arka planda ısıt (ilk karede 0 bekleme!)
        try:
            if self.cfg.ocr_engine in ("auto", "rapidocr") and self.rapid_ocr.available:
                self.rapid_ocr.warmup(self.cfg.ocr_lang or "latin")
                self._emit({
                    "type": "engine_info",
                    "gpu": self.rapid_ocr.provider_label,
                    "ocr_script": self.rapid_ocr.locked_script,
                })
        except Exception:
            pass
        try:
            if self.cfg.tr_engine == "offline_ct2":
                self.translator.offline_ct2.warmup()
        except Exception:
            pass
        try:
            self.translator._google_gtx_single("ok", "tr", "en")
        except Exception:
            pass

    def _udp_discovery_loop(self) -> None:
        sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        try:
            sock.bind(("0.0.0.0", DISCOVERY_UDP_PORT))
        except Exception as e:
            sock.close()
            self._emit({"type": "error", "error": f"{T('Port {0} could not be opened', DISCOVERY_UDP_PORT)}: {e}"})
            return
        sock.settimeout(0.5)
        self._udp_sock = sock
        while not self._stop_evt.is_set():
            try:
                data, addr = sock.recvfrom(512)
                if data.strip() == DISCOVERY_MAGIC:
                    reply = json.dumps(self.info_payload(), ensure_ascii=False, separators=(",", ":")).encode("utf-8")
                    sock.sendto(reply, addr)
                    self._emit({"type": "discover", "client_ip": addr[0]})
            except socket.timeout:
                continue
            except Exception:
                if self._stop_evt.is_set():
                    break
        sock.close()

    def stop(self) -> None:
        self._stop_evt.set()
        with self._state_lock:
            open_conns = list(self._conns)
        for c in open_conns:
            try:
                c.shutdown(socket.SHUT_RDWR)
            except OSError:
                pass
        if self._httpd:
            try:
                self._httpd.shutdown()
                self._httpd.server_close()
            except Exception:
                pass
            self._httpd = None
        if self._tcp_sock:
            try:
                self._tcp_sock.close()
            except Exception:
                pass
            self._tcp_sock = None
        if self._udp_sock:
            try:
                self._udp_sock.close()
            except Exception:
                pass
            self._udp_sock = None
        self.win_ocr.close()


if __name__ == "__main__":
    cfg = BridgeConfig()
    srv = BridgeServer(cfg, on_event=lambda e: print("[BRIDGE]", e, flush=True))
    srv.start()
    print(f"TranslateNX -> http://{get_local_ip()}:{cfg.port} (WinOCR langs: {srv.win_ocr.available_langs})", flush=True)
    try:
        while True:
            time.sleep(1)
    except KeyboardInterrupt:
        srv.stop()
