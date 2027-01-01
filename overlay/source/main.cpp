// Switch Translate Overlay — L+R+ZL ile aç
// TESLA_INIT_IMPL sadece bu dosyada tanımlanıyor (tek implementation unit)
#define TESLA_INIT_IMPL
#include "tesla.hpp"

#include "config.hpp"
#include "screenshot.hpp"
#include "http_client.hpp"
#include "ocr.hpp"
#include "translate.hpp"
#include "flags.hpp"
#include "updater.hpp"
#include "usage_tracker.hpp"
#include "debug_log.hpp"
#include "rtl_shaper.hpp"
#include "box_layout.hpp"
#include "bridge_client.hpp"
#include "i18n.hpp"
#include "settings_sync.hpp"
#include "key_page.hpp"
#include "qrcodegen.h"
#include <cJSON.h>

#include <string>
#include <sstream>
#include <thread>
#include <atomic>
#include <mutex>
#include <algorithm>
#include <deque>
#include <functional>
#include <unordered_map>
#include <switch.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <malloc.h>

// ─── Bellek (RAM) Durum Tespiti (2347-0004 OOM Crash Kalkanı) ────────────────
struct OverlayMemoryInfo {
    u64 totalBytes = 0; // UltraHand Overlay Memory limiti (örn. 6MB / 8MB / 10MB)
    u64 usedBytes  = 0;
    u64 freeBytes  = 0; // Sistem boş + allocator serbest bloklar
};

// ─── Görüntü tamponu için ayrılmış tek parça alan ───────────────────────────
// Tam ekran tamponu 3840 KB'lık TEK PARÇA yer ister. Menüye dönüp yeniden açarken araya giren küçük kayıtlar
// yığını böldüğü için toplam boş yer yetse bile açılamıyordu. Alan açılışta bir kez ayrılır; menü tamponu da
// (1376 KB) buradan verilir, böylece parçalanma tam ekranı hiç engelleyemez.
constexpr size_t kFrameArenaBytes = 1280u * 2u * 768u * 2u;   // satır 2560 bayt, yükseklik 128'in katı (768), 2 tampon
constexpr size_t kFrameArenaMin   = 1024u * 1024u;            // daha küçük istekler (soket, iş parçacığı) yığından
static void*             s_frameArena = nullptr;
static std::atomic<bool> s_frameArenaBusy{false};

static void reserveFrameArena() {
    if (s_frameArena || fake_heap_end <= fake_heap_start) return;
    // 10 MB'ın altındaki ayarlarda tam ekran zaten yok: yer Klasik Liste'ye kalsın
    if (static_cast<u64>(fake_heap_end - fake_heap_start) < 7000ULL * 1024ULL) return;
    s_frameArena = memalign(0x1000, kFrameArenaBytes);
}

// libnx'in ayırıcıları (WEAK) — yalnızca görüntü tamponu isteği alana yönlendirilir
extern "C" {
void* __libnx_alloc(size_t size) { return std::malloc(size); }
void* __libnx_aligned_alloc(size_t alignment, size_t size) {
    if (s_frameArena && size >= kFrameArenaMin && size <= kFrameArenaBytes && alignment <= 0x1000 &&
        !s_frameArenaBusy.exchange(true, std::memory_order_acq_rel)) {
        return s_frameArena;
    }
    return memalign(alignment, (size + alignment - 1) & ~(alignment - 1));
}
void __libnx_free(void* p) {
    if (p && p == s_frameArena) { s_frameArenaBusy.store(false, std::memory_order_release); return; }
    std::free(p);
}
}

static OverlayMemoryInfo getOverlayMemoryInfo() {
    OverlayMemoryInfo info;
    if (fake_heap_end > fake_heap_start) {
        info.totalBytes = static_cast<u64>(fake_heap_end - fake_heap_start);
    } else {
        svcGetInfo(&info.totalBytes, InfoType_TotalMemorySize, CUR_PROCESS_HANDLE, 0);
    }
    struct mallinfo mi = mallinfo();
    info.usedBytes = (mi.uordblks > 0) ? static_cast<u64>(mi.uordblks) : 0;
    info.freeBytes = (info.totalBytes > info.usedBytes) ? (info.totalBytes - info.usedBytes) : 0;
    return info;
}

static bool isLowOverlayMemory() {
    auto info = getOverlayMemoryInfo();
    // UltraHand 6 MB -> ~4.2 MB heap, 8 MB -> ~6.2 MB heap, 10 MB -> ~8.2 MB heap.
    // 7.0 MB altı 10 MB'ın altındaki ayarlardır (4 MB / 6 MB / 8 MB).
    return (info.totalBytes > 0 && info.totalBytes < (7000ULL * 1024ULL));
}

static bool hasEnoughRamForFullscreen() {
    if (isLowOverlayMemory()) return false;
    if (s_frameArena) return true; // yer açılışta ayrıldı
    // Alan ayrılamadıysa: menü tamponu (1376 KB) kapanıp 3840 KB açılır -> net ek ihtiyaç ~2.4 MB
    auto info = getOverlayMemoryInfo();
    return tsl::gfx::Renderer::get().isFullscreenMode() || info.freeBytes == 0 || info.freeBytes >= (2700ULL * 1024ULL);
}

static std::string formatMemoryMB(u64 bytes) {
    char buf[32];
    double mb = static_cast<double>(bytes) / (1024.0 * 1024.0);
    std::snprintf(buf, sizeof(buf), "%.1f MB", mb);
    return std::string(buf);
}

// ─── Global durum ─────────────────────────────────────────────────────────
static Config g_config;

// ─── Yardımcı Fonksiyon: UI Çevirisi ─────────────────────────────────────
static std::string L(const std::string& tr, const std::string& en) {
    return g_config.uiLang == "TR" ? tr : I18n::text(g_config.uiLang, en);
}

// "{0}" yerine arg konur
static std::string Lf(const std::string& tr, const std::string& en, const std::string& arg) {
    return I18n::fill(L(tr, en), arg);
}

// Arapça / Farsça / Hintçe metin çizilmeden hemen önce sıraya konur (dil listesindeki adlar her arayüzde böyledir).
// Baştaki boşluklar satır simgesinin payıdır: sağdan sola yazıda sona kaymasın
static bool shapeUiText(const std::string& in, std::string& out) {
    const size_t pad = std::min(in.find_first_not_of(' '), in.size());
    out = in.substr(0, pad) + RtlShaper::shapeLineForDisplay(in.substr(pad));
    return out != in;
}

static void reloadConfigFromDisk() {
    g_config = ConfigManager::load();
    using Fonts = tsl::gfx::FontManager;
    tsl::gfx::Renderer::s_textShaper = shapeUiText;
    RtlShaper::s_engine = SdFonts::shape;
    Fonts::s_ownAlphabetUi   = UiFonts::languageNeedsAlphabet(g_config.uiLang, Fonts::primaryHas);
    Fonts::s_ownAlphabetText = UiFonts::languageNeedsAlphabet(g_config.dstLang, Fonts::primaryHas);
    ult::BACK = L("Geri", "Back");
    ult::OK   = L("Tamam", "OK");
    UsageTracker::syncApiKeys(g_config.ocrApiKey, g_config.visionApiKey,
                              g_config.googleTransApiKey, g_config.deeplApiKey);
}

// Uzaktan (PC / telefon) değişen ayarları arayüze uygular. true: görünüm yenilenmeli
static bool applyRemoteSettings();

// ─── Görünüm Renk Yardımcıları (RGBA4444: her kanal 0..15) ───────────────
static u8 opacityPercentToAlpha4(int pct) {
    int a = static_cast<int>(std::lround((std::clamp(pct, 10, 100) / 100.0f) * 15.0f));
    return static_cast<u8>(std::clamp(a, 1, 15));
}

static tsl::Color getOverlayBoxColor(const Config& cfg) {
    u8 a = opacityPercentToAlpha4(cfg.overlayOpacity);
    if (cfg.overlayBoxColor == "navy")   return tsl::Color(0x1, 0x2, 0x4, a);
    if (cfg.overlayBoxColor == "slate")  return tsl::Color(0x3, 0x3, 0x4, a);
    if (cfg.overlayBoxColor == "purple") return tsl::Color(0x3, 0x1, 0x4, a);
    if (cfg.overlayBoxColor == "green")  return tsl::Color(0x1, 0x3, 0x2, a);
    if (cfg.overlayBoxColor == "white")  return tsl::Color(0xF, 0xF, 0xF, a);
    return tsl::Color(0x0, 0x0, 0x0, a);
}

static tsl::Color getOverlayTextColor(const Config& cfg) {
    if (cfg.overlayTextColor == "yellow") return tsl::Color(0xF, 0xE, 0x3, 0xF);
    if (cfg.overlayTextColor == "cyan")   return tsl::Color(0x4, 0xE, 0xF, 0xF);
    if (cfg.overlayTextColor == "green")  return tsl::Color(0x6, 0xF, 0x6, 0xF);
    if (cfg.overlayTextColor == "black")  return tsl::Color(0x0, 0x0, 0x0, 0xF);
    return tsl::Color(0xF, 0xF, 0xF, 0xF);
}

static tsl::Color getOverlayBorderColor(const Config& cfg) {
    u8 a = static_cast<u8>(std::min(15, static_cast<int>(opacityPercentToAlpha4(cfg.overlayOpacity)) + 3));
    if (cfg.overlayBoxColor == "white") return tsl::Color(0x4, 0x4, 0x5, a);
    return tsl::Color(0x5, 0xB, 0xF, a);
}

static std::string getBoxColorLabel(const std::string& c) {
    if (c == "navy")   return L("Lacivert", "Dark Navy");
    if (c == "slate")  return L("Koyu Gri", "Dark Gray");
    if (c == "purple") return L("Koyu Mor", "Dark Purple");
    if (c == "green")  return L("Koyu Yeşil", "Dark Green");
    if (c == "white")  return L("Beyaz", "White");
    return L("Siyah", "Black");
}

static std::string getTextColorLabel(const std::string& c) {
    if (c == "auto")   return L("Otomatik", "Auto");
    if (c == "yellow") return L("Sarı", "Yellow");
    if (c == "cyan")   return L("Mavi", "Blue");
    if (c == "green")  return L("Yeşil", "Green");
    if (c == "black")  return L("Siyah", "Black");
    return L("Beyaz", "White");
}

static std::string getFontScaleLabel(const std::string& s) {
    if (s == "small")  return L("Küçük", "Small");
    if (s == "medium") return L("Orta", "Medium");
    if (s == "large")  return L("Büyük", "Large");
    return L("Otomatik", "Auto");
}

static std::string getBoxPadLabel(const std::string& s) {
    if (s == "compact") return L("Sıkı", "Compact");
    if (s == "large")   return L("Geniş", "Large");
    return L("Normal", "Normal");
}

static std::string getOverlayStyleLabel(const std::string& s) {
    return s == "classic" ? L("Özel Renk", "Custom Color") : L("Sinema", "Cinema");
}

static std::string getTranslateModeLabel(const std::string& m) {
    if (m == "region")  return L("Seçili Alan", "Selected Area");
    if (m == "classic") return L("Klasik Liste", "Classic List");
    return L("Tam Ekran", "Full Screen");
}

static constexpr u64 VALID_HOTKEY_BUTTONS =
    HidNpadButton_A | HidNpadButton_B | HidNpadButton_X | HidNpadButton_Y |
    HidNpadButton_StickL | HidNpadButton_StickR |
    HidNpadButton_L | HidNpadButton_R | HidNpadButton_ZL | HidNpadButton_ZR |
    HidNpadButton_Plus | HidNpadButton_Minus |
    HidNpadButton_Left | HidNpadButton_Up | HidNpadButton_Right | HidNpadButton_Down;

struct HotkeyBitDef {
    u64         bit;
    const char* token;
    const char* labelTR;
    const char* labelEN;
};

static constexpr HotkeyBitDef kHotkeyBits[] = {
    { HidNpadButton_ZL,     "ZL",    "ZL",     "ZL"    },
    { HidNpadButton_ZR,     "ZR",    "ZR",     "ZR"    },
    { HidNpadButton_L,      "L",     "L",      "L"     },
    { HidNpadButton_R,      "R",     "R",      "R"     },
    { HidNpadButton_StickL, "L3",    "L3",     "L3"    },
    { HidNpadButton_StickR, "R3",    "R3",     "R3"    },
    { HidNpadButton_Up,     "UP",    "Yukarı", "Up"    },
    { HidNpadButton_Down,   "DOWN",  "Aşağı",  "Down"  },
    { HidNpadButton_Left,   "LEFT",  "Sol",    "Left"  },
    { HidNpadButton_Right,  "RIGHT", "Sağ",    "Right" },
    { HidNpadButton_A,      "A",     "A",      "A"     },
    { HidNpadButton_B,      "B",     "B",      "B"     },
    { HidNpadButton_X,      "X",     "X",      "X"     },
    { HidNpadButton_Y,      "Y",     "Y",      "Y"     },
    { HidNpadButton_Plus,   "PLUS",  "[+]",    "[+]"   },
    { HidNpadButton_Minus,  "MINUS", "[-]",    "[-]"   },
};

static int countButtonBits(u64 mask) {
    mask &= VALID_HOTKEY_BUTTONS;
    int cnt = 0;
    for (const auto& d : kHotkeyBits) {
        if (mask & d.bit) ++cnt;
    }
    return cnt;
}

static std::string formatButtonMask(u64 mask, bool compact = false) {
    mask &= VALID_HOTKEY_BUTTONS;
    std::string out;
    for (const auto& d : kHotkeyBits) {
        if (mask & d.bit) {
            if (!out.empty()) out += "+";
            if (compact) {
                if (d.bit == HidNpadButton_Up)         out += "\u2191";
                else if (d.bit == HidNpadButton_Down)  out += "\u2193";
                else if (d.bit == HidNpadButton_Left)  out += "\u2190";
                else if (d.bit == HidNpadButton_Right) out += "\u2192";
                else out += d.labelEN;
            } else {
                out += L(d.labelTR, d.labelEN);
            }
        }
    }
    return out;
}

static std::string encodeCustomHotkey(u64 mask) {
    mask &= VALID_HOTKEY_BUTTONS;
    std::string out = "custom:";
    bool first = true;
    for (const auto& d : kHotkeyBits) {
        if (mask & d.bit) {
            if (!first) out += "+";
            out += d.token;
            first = false;
        }
    }
    return out;
}

static u64 parseTokenListMask(const std::string& s) {
    u64 mask = 0;
    size_t pos = 0;
    while (pos < s.size()) {
        size_t next = s.find('+', pos);
        if (next == std::string::npos) next = s.size();
        std::string tok = s.substr(pos, next - pos);
        for (char& c : tok) if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
        if (tok == "LS" || tok == "LSTICK") tok = "L3";
        else if (tok == "RS" || tok == "RSTICK") tok = "R3";
        else if (tok == "DUP") tok = "UP";
        else if (tok == "DDOWN") tok = "DOWN";
        else if (tok == "DLEFT") tok = "LEFT";
        else if (tok == "DRIGHT") tok = "RIGHT";
        for (const auto& d : kHotkeyBits) {
            if (tok == d.token) { mask |= d.bit; break; }
        }
        pos = next + 1;
    }
    return mask;
}

static u64 getQuickHotkeyMask(const std::string& hk) {
    if (hk.rfind("custom:", 0) == 0) {
        u64 m = parseTokenListMask(hk.substr(7));
        if (countButtonBits(m) >= 2) return m;
    }
    if (hk == "l_r_y")     return HidNpadButton_L | HidNpadButton_R | HidNpadButton_Y;
    if (hk == "zl_zr_y")   return HidNpadButton_ZL | HidNpadButton_ZR | HidNpadButton_Y;
    if (hk == "l_r_minus") return HidNpadButton_L | HidNpadButton_R | HidNpadButton_Minus;
    if (hk == "zl_dup")    return HidNpadButton_ZL | HidNpadButton_Up;
    if (hk == "l_r")       return HidNpadButton_L | HidNpadButton_R;
    if (hk == "l_zr")      return HidNpadButton_L | HidNpadButton_ZR;
    if (hk == "zl_zr")     return HidNpadButton_ZL | HidNpadButton_ZR;
    return HidNpadButton_StickL | HidNpadButton_StickR; // Varsayılan: L3 + R3
}

static std::string getQuickHotkeyLabel(const std::string& hk) {
    if (hk.rfind("custom:", 0) == 0) {
        u64 m = parseTokenListMask(hk.substr(7));
        if (countButtonBits(m) >= 2) return formatButtonMask(m, false);
    }
    if (hk == "l_r_y")     return "L+R+Y";
    if (hk == "zl_zr_y")   return "ZL+ZR+Y";
    if (hk == "l_r_minus") return "L+R+[-]";
    if (hk == "zl_dup")    return "ZL+" + L("Yukarı", "Up");
    if (hk == "l_r")       return "L+R";
    if (hk == "l_zr")      return "L+ZR";
    if (hk == "zl_zr")     return "ZL+ZR";
    return "L3+R3";
}

static std::string getUltraHandComboRaw() {
    std::string raw = ult::parseValueFromIniSection(
        ult::ULTRAHAND_CONFIG_INI_PATH, ult::ULTRAHAND_PROJECT_NAME, ult::KEY_COMBO_STR);
    if (raw.empty()) raw = ult::ULTRAHAND_COMBO_STR;
    return raw;
}

static u64 getUltraHandComboMask() {
    return parseTokenListMask(getUltraHandComboRaw());
}

static std::string getUltraHandComboLabel() {
    u64 m = getUltraHandComboMask();
    if (m != 0) return formatButtonMask(m, true);
    return getUltraHandComboRaw();
}

// ─── Kalıcı + satır bazlı çeviri önbelleği (300 kayıt, SD + RAM, en eski kullanılan silinir) ───
static std::mutex g_transCacheMutex;
static std::unordered_map<std::string, std::string> g_transCache;
static std::deque<std::string> g_transCacheOrder;
static constexpr size_t MAX_TRANS_CACHE_ENTRIES = 300;
static constexpr const char* TRANS_CACHE_PATH = "sdmc:/config/translate/cache.tsv";
static int g_transCacheDirty = 0; // SD'ye henüz yazılmamış yeni kayıt sayısı (g_transCacheMutex ile korunur)

// Motor kimliği anahtara dahil: MyMemory'nin çevirisi DeepL'e geçince geri gelmesin
static const char* cacheEngineTag(TranslateApi api) {
    if (api == TranslateApi::DeepL)       return "d|";
    if (api == TranslateApi::GoogleCloud) return "g|";
    return "m|";
}

static void putTranslationLocked(const std::string& key, const std::string& val) {
    if (g_transCache.find(key) == g_transCache.end()) {
        while (g_transCacheOrder.size() >= MAX_TRANS_CACHE_ENTRIES) {
            g_transCache.erase(g_transCacheOrder.front());
            g_transCacheOrder.pop_front();
        }
        g_transCacheOrder.push_back(key);
    }
    g_transCache[key] = val;
}

static std::string sanitizeCacheField(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        if (c == '\t' || c == '\r' || c == '\n') out += ' ';
        else out += c;
    }
    return out;
}

static void loadTranslationCacheFromDisk() {
    std::lock_guard<std::mutex> lk(g_transCacheMutex);
    FILE* f = std::fopen(TRANS_CACHE_PATH, "rb");
    if (!f) return;
    // Satır uzunluğu sınırsız: sabit tampon uzun kayıtları ortadan bölüp bozuk anahtar üretiyordu
    std::string line;
    auto consume = [&]() {
        while (!line.empty() && line.back() == '\r') line.pop_back();
        const size_t tab = line.find('\t');
        // "d|", "g|", "m|" öneki olmayan eski kayıtların hangi motordan geldiği bilinmiyor -> yükleme
        const bool tagged = line.size() > 2 && line[1] == '|' && (line[0] == 'd' || line[0] == 'g' || line[0] == 'm');
        if (tagged && tab != std::string::npos && tab + 1 < line.size()) {
            putTranslationLocked(line.substr(0, tab), line.substr(tab + 1));
        }
        line.clear();
    };
    char buf[1024];
    size_t n = 0;
    while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) {
        for (size_t i = 0; i < n; ++i) {
            if (buf[i] == '\n') consume();
            else line += buf[i];
        }
    }
    consume();
    std::fclose(f);
}

static void saveTranslationCacheToDiskLocked() {
    static constexpr const char* kTmp = "sdmc:/config/translate/cache.tsv.tmp";
    static constexpr const char* kBak = "sdmc:/config/translate/cache.tsv.bak";
    FILE* f = std::fopen(kTmp, "wb");
    if (!f) return;
    bool ok = true;
    for (const auto& k : g_transCacheOrder) {
        auto it = g_transCache.find(k);
        if (it == g_transCache.end() || it->second.empty()) continue;
        std::string ck = sanitizeCacheField(k);
        std::string cv = sanitizeCacheField(it->second);
        if (std::fwrite(ck.data(), 1, ck.size(), f) != ck.size() ||
            std::fputc('\t', f) == EOF ||
            std::fwrite(cv.data(), 1, cv.size(), f) != cv.size() ||
            std::fputc('\n', f) == EOF) {
            ok = false;
            break;
        }
    }
    if (std::fclose(f) != 0) ok = false;
    if (!ok) {
        std::remove(kTmp);
        return;
    }
    struct stat st{};
    const bool hadOld = (stat(TRANS_CACHE_PATH, &st) == 0);
    if (hadOld) {
        std::remove(kBak);
        if (std::rename(TRANS_CACHE_PATH, kBak) != 0) { std::remove(kTmp); return; }
    }
    if (std::rename(kTmp, TRANS_CACHE_PATH) != 0) {
        std::remove(kTmp);
        if (hadOld) std::rename(kBak, TRANS_CACHE_PATH);
    } else if (hadOld) {
        std::remove(kBak);
    }
}

// Kutular ekrana basıldıktan SONRA çağrılır; en az minNew yeni kayıt varsa SD'ye yazar
static void flushTranslationCache(int minNew) {
    std::lock_guard<std::mutex> lk(g_transCacheMutex);
    if (g_transCacheDirty < minNew || g_transCacheDirty == 0) return;
    saveTranslationCacheToDiskLocked();
    g_transCacheDirty = 0;
}

static size_t getTranslationCacheCount() {
    std::lock_guard<std::mutex> lk(g_transCacheMutex);
    return g_transCache.size();
}

static void clearTranslationCache() {
    std::lock_guard<std::mutex> lk(g_transCacheMutex);
    g_transCache.clear();
    g_transCacheOrder.clear();
    g_transCacheDirty = 0;
    std::remove(TRANS_CACHE_PATH);
}

static std::string normalizeTextCompact(const std::string& src) {
    std::string out;
    out.reserve(src.size());
    bool space = false;
    for (char c : src) {
        if (c == ' ' || c == '\r' || c == '\n' || c == '\t') {
            if (!out.empty()) space = true;
            continue;
        }
        if (space) { out += ' '; space = false; }
        out += c;
    }
    return out;
}

static TranslateResult translateLinesCached(const std::vector<std::string>& lines, const Config& cfg) {
    TranslateResult out;
    if (lines.empty()) {
        out.success = true;
        return out;
    }

    out.translatedLines.resize(lines.size());
    std::vector<size_t> missIndices;
    std::vector<std::string> missLines;
    std::vector<std::string> missKeys;
    missIndices.reserve(lines.size());
    missLines.reserve(lines.size());
    missKeys.reserve(lines.size());

    {
        std::lock_guard<std::mutex> lk(g_transCacheMutex);
        for (size_t i = 0; i < lines.size(); ++i) {
            std::string norm = normalizeTextCompact(lines[i]);
            if (norm.empty()) {
                out.translatedLines[i] = "";
                continue;
            }
            std::string key = cacheEngineTag(cfg.translateApi) + cfg.dstLang + "|" + norm;
            if (cfg.translationCacheEnabled) {
                auto it = g_transCache.find(key);
                if (it != g_transCache.end()) {
                    out.translatedLines[i] = it->second;
                    auto pos = std::find(g_transCacheOrder.begin(), g_transCacheOrder.end(), key);
                    if (pos != g_transCacheOrder.end()) {
                        g_transCacheOrder.erase(pos);
                        g_transCacheOrder.push_back(key);
                    }
                    continue;
                }
            }
            missIndices.push_back(i);
            missLines.push_back(lines[i]);
            missKeys.push_back(std::move(key));
        }
    }

    // Tüm satırlar önbellekten geldi -> 0 Çeviri API isteği!
    if (missLines.empty()) {
        out.success = true;
        return out;
    }

    TranslateResult apiRes;
    if (cfg.translateApi == TranslateApi::DeepL) {
        if (cfg.deeplApiKey.empty()) {
            out.errorMsgTR = "Çeviri Hatası: DeepL API key girilmemiş";
            out.errorMsgEN = "DeepL: API key missing";
            return out;
        }
        std::string deeplTarget = cfg.dstLang;
        std::transform(deeplTarget.begin(), deeplTarget.end(), deeplTarget.begin(), ::toupper);
        apiRes = Translate::runDeepL(missLines, cfg.deeplApiKey, deeplTarget);
    } else if (cfg.translateApi == TranslateApi::GoogleCloud) {
        if (cfg.googleTransApiKey.empty()) {
            out.errorMsgTR = "Çeviri Hatası: Google Cloud API key girilmemiş";
            out.errorMsgEN = "Google Cloud Translate: API key missing";
            return out;
        }
        apiRes = Translate::runGoogleCloud(missLines, cfg.googleTransApiKey, cfg.dstLang);
    } else {
        apiRes = Translate::runMyMemory(missLines, cfg.dstLang);
    }

    if (!apiRes.success) {
        out.transient  = apiRes.transient;
        out.errorMsgTR = apiRes.errorMsgTR;
        out.errorMsgEN = apiRes.errorMsgEN;
        return out;
    }

    {
        std::lock_guard<std::mutex> lk(g_transCacheMutex);
        for (size_t k = 0; k < missIndices.size(); ++k) {
            std::string translated = (k < apiRes.translatedLines.size()) ? apiRes.translatedLines[k] : "";
            if (!translated.empty() && cfg.translationCacheEnabled) {
                putTranslationLocked(missKeys[k], translated);
                ++g_transCacheDirty;
            }
            out.translatedLines[missIndices[k]] = std::move(translated);
        }
    }

    out.success = true;
    return out;
}

// Tam ekran (1280x720 = 3.75 MB bitişik RAM) geçişinden önce heap'i boşalt & birleştir
static void freeTransientMemoryForFullscreen() {
    if (!ult::wallpaperData.empty()) {
        ult::wallpaperData.clear();
        ult::wallpaperData.shrink_to_fit();
    }
    tsl::gfx::FontManager::clearAllCaches();
    HttpClient::releaseIdleMemory();
    ScreenshotCapture::releaseSessionBuffers();
}

// ─── Forward declarations ─────────────────────────────────────────────────
class TranslateGui;
class SettingsGui;
class AppearanceSettingsGui;
class RegionSelectGui;

void reloadOverlay();
void openRegionSelector();
void syncQuickHotkeyMask();
void closeLiveWorker();
void showLowMemoryWarning(bool autoLive, bool forRegionSelect);
void swapToLowMemoryWarning(bool autoLive, bool forRegionSelect);

std::string getLanguageName(const std::string& code);


// ═══════════════════════════════════════════════════════════════════════════
std::string getLanguageName(const std::string& code) {
    if (code == "AF") return L("Afrikanca", "Afrikaans");
    if (code == "AM") return L("Amharca", "Amharic");
    if (code == "AR") return L("Arapça", "Arabic");
    if (code == "AZ") return L("Azerice", "Azerbaijani");
    if (code == "BE") return L("Belarusça", "Belarusian");
    if (code == "BG") return L("Bulgarca", "Bulgarian");
    if (code == "BN") return L("Bengalce", "Bengali");
    if (code == "BS") return L("Boşnakça", "Bosnian");
    if (code == "CA") return L("Katalanca", "Catalan");
    if (code == "CEB") return L("Sebuano", "Cebuano");
    if (code == "CO") return L("Korsikaca", "Corsican");
    if (code == "CS") return L("Çekçe", "Czech");
    if (code == "CY") return L("Gallerce", "Welsh");
    if (code == "DA") return L("Danca", "Danish");
    if (code == "DE") return L("Almanca", "German");
    if (code == "EL") return L("Yunanca", "Greek");
    if (code == "EN") return L("İngilizce", "English");
    if (code == "EO") return L("Esperanto", "Esperanto");
    if (code == "ES") return L("İspanyolca", "Spanish");
    if (code == "ET") return L("Estonca", "Estonian");
    if (code == "EU") return L("Baskça", "Basque");
    if (code == "FA") return L("Farsça", "Persian");
    if (code == "FI") return L("Fince", "Finnish");
    if (code == "FR") return L("Fransızca", "French");
    if (code == "FY") return L("Frizce", "Frisian");
    if (code == "GA") return L("İrlandaca", "Irish");
    if (code == "GD") return L("İskoç Gaelcesi", "Scots Gaelic");
    if (code == "GL") return L("Galiçyaca", "Galician");
    if (code == "GU") return L("Güceratça", "Gujarati");
    if (code == "HA") return L("Hausaca", "Hausa");
    if (code == "HAW") return L("Hawaii Dili", "Hawaiian");
    if (code == "HI") return L("Hintçe", "Hindi");
    if (code == "HMN") return L("Hmong", "Hmong");
    if (code == "HR") return L("Hırvatça", "Croatian");
    if (code == "HT") return L("Haitice", "Haitian Creole");
    if (code == "HU") return L("Macarca", "Hungarian");
    if (code == "HY") return L("Ermenice", "Armenian");
    if (code == "ID") return L("Endonezce", "Indonesian");
    if (code == "IG") return L("İgbo", "Igbo");
    if (code == "IS") return L("İzlandaca", "Icelandic");
    if (code == "IT") return L("İtalyanca", "Italian");
    if (code == "IW") return L("İbranice", "Hebrew");
    if (code == "JA") return L("Japonca", "Japanese");
    if (code == "JW") return L("Cava Dili", "Javanese");
    if (code == "KA") return L("Gürcüce", "Georgian");
    if (code == "KK") return L("Kazakça", "Kazakh");
    if (code == "KM") return L("Kmerce", "Khmer");
    if (code == "KN") return L("Kannada", "Kannada");
    if (code == "KO") return L("Korece", "Korean");
    if (code == "KY") return L("Kırgızca", "Kyrgyz");
    if (code == "LA") return L("Latince", "Latin");
    if (code == "LB") return L("Lüksemburgca", "Luxembourgish");
    if (code == "LO") return L("Laoca", "Lao");
    if (code == "LT") return L("Litvanyaca", "Lithuanian");
    if (code == "LV") return L("Letonca", "Latvian");
    if (code == "MG") return L("Malgaşça", "Malagasy");
    if (code == "MI") return L("Maori", "Maori");
    if (code == "MK") return L("Makedonca", "Macedonian");
    if (code == "ML") return L("Malayalam", "Malayalam");
    if (code == "MN") return L("Moğolca", "Mongolian");
    if (code == "MR") return L("Marathi", "Marathi");
    if (code == "MS") return L("Malayca", "Malay");
    if (code == "MT") return L("Maltaca", "Maltese");
    if (code == "MY") return L("Birmanca", "Myanmar (Burmese)");
    if (code == "NE") return L("Nepalce", "Nepali");
    if (code == "NL") return L("Felemenkçe", "Dutch");
    if (code == "NO") return L("Norveççe", "Norwegian");
    if (code == "NY") return L("Çevaca", "Chichewa");
    if (code == "PA") return L("Pencapça", "Punjabi");
    if (code == "PL") return L("Lehçe", "Polish");
    if (code == "PS") return L("Peştuca", "Pashto");
    if (code == "PT") return L("Portekizce", "Portuguese");
    if (code == "RO") return L("Romence", "Romanian");
    if (code == "RU") return L("Rusça", "Russian");
    if (code == "SD") return L("Sindhi", "Sindhi");
    if (code == "SI") return L("Seylanca", "Sinhala");
    if (code == "SK") return L("Slovakça", "Slovak");
    if (code == "SL") return L("Slovence", "Slovenian");
    if (code == "SM") return L("Samoaca", "Samoan");
    if (code == "SN") return L("Şonaca", "Shona");
    if (code == "SO") return L("Somalice", "Somali");
    if (code == "SQ") return L("Arnavutça", "Albanian");
    if (code == "SR") return L("Sırpça", "Serbian");
    if (code == "ST") return L("Sesotho", "Sesotho");
    if (code == "SU") return L("Sundanca", "Sundanese");
    if (code == "SV") return L("İsveççe", "Swedish");
    if (code == "SW") return L("Svahili", "Swahili");
    if (code == "TA") return L("Tamilce", "Tamil");
    if (code == "TE") return L("Teluguca", "Telugu");
    if (code == "TG") return L("Tacikçe", "Tajik");
    if (code == "TH") return L("Tayca", "Thai");
    if (code == "TL") return L("Filipince", "Filipino");
    if (code == "TR") return L("Türkçe", "Turkish");
    if (code == "UK") return L("Ukraynaca", "Ukrainian");
    if (code == "UR") return L("Urduca", "Urdu");
    if (code == "UZ") return L("Özbekçe", "Uzbek");
    if (code == "VI") return L("Vietnamca", "Vietnamese");
    if (code == "XH") return L("Xhosa", "Xhosa");
    if (code == "YI") return L("Yidiş", "Yiddish");
    if (code == "YO") return L("Yorubaca", "Yoruba");
    if (code == "ZH") return L("Çince", "Chinese");
    if (code == "ZU") return L("Zuluca", "Zulu");
    return code;
}

// ═══════════════════════════════════════════════════════════════════════════
// SAYFA 4: Dil Seçimi
// ═══════════════════════════════════════════════════════════════════════════
static std::string toSortable(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.length(); i++) {
        unsigned char c = s[i];
        if (c == 0xC3 && i + 1 < s.length()) {
            i++; unsigned char c2 = s[i];
            if (c2 == 0x87) out += "C~"; else if (c2 == 0x96) out += "O~"; else if (c2 == 0x9C) out += "U~";
            else if (c2 == 0xA7) out += "c~"; else if (c2 == 0xB6) out += "o~"; else if (c2 == 0xBC) out += "u~";
            else { out += c; out += c2; }
        } else if (c == 0xC4 && i + 1 < s.length()) {
            i++; unsigned char c2 = s[i];
            if (c2 == 0x9E) out += "G~"; else if (c2 == 0x9F) out += "g~";
            else if (c2 == 0xB0) out += "I~"; else if (c2 == 0xB1) out += "i\x01";
            else { out += c; out += c2; }
        } else if (c == 0xC5 && i + 1 < s.length()) {
            i++; unsigned char c2 = s[i];
            if (c2 == 0x9E) out += "S~"; else if (c2 == 0x9F) out += "s~";
            else { out += c; out += c2; }
        } else { out += c; }
    }
    return out;
}

// ═══════════════════════════════════════════════════════════════════════════
// V2.0.0 ÖZEL UI BİLEŞENLERİ (TRANSLATENX LOGOSU + "by SertAy" + VEKTÖR İKONLAR)
// ═══════════════════════════════════════════════════════════════════════════

// TranslateNX Orijinal Vektör/Piksel Logosu (Sol Kırmızı Joy-Con + Sağ Mavi Joy-Con + Konuşma Balonu Ekran + A/文)
static void drawTranslateNxLogo(tsl::gfx::Renderer* r, s32 x, s32 y, bool large = false) {
    const tsl::Color redJoy(0xF, 0x3, 0x3, 0xF);
    const tsl::Color blueJoy(0x0, 0xA, 0xF, 0xF);
    const tsl::Color scrBg(0xF, 0xF, 0xF, 0xF);
    const tsl::Color white(0xF, 0xF, 0xF, 0xF);

    if (!large) {
        // Orta boy 48x28 px logo (Klasik Liste 48px üst çubuğu için net görünüm)
        r->drawRoundedRect(static_cast<float>(x), static_cast<float>(y), 12.0f, 26.0f, 5.0f, redJoy);
        r->drawRect(x + 8, y, 4, 26, redJoy);
        r->drawRect(x + 8, y + 2, 3, 1, white);      // '-' tuşu
        r->drawRect(x + 4, y + 6, 4, 4, white);      // sol analog halkası
        r->drawRect(x + 5, y + 7, 2, 2, redJoy);
        r->drawRect(x + 5, y + 13, 2, 2, white);     // D-Pad 4 nokta
        r->drawRect(x + 3, y + 15, 2, 2, white);
        r->drawRect(x + 7, y + 15, 2, 2, white);
        r->drawRect(x + 5, y + 17, 2, 2, white);
        r->drawRect(x + 6, y + 21, 2, 2, white);     // capture tuşu

        r->drawRoundedRect(static_cast<float>(x + 36), static_cast<float>(y), 12.0f, 26.0f, 5.0f, blueJoy);
        r->drawRect(x + 36, y, 4, 26, blueJoy);
        r->drawRect(x + 37, y + 2, 3, 1, white);     // '+' tuşu
        r->drawRect(x + 38, y + 1, 1, 3, white);
        r->drawRect(x + 41, y + 6, 2, 2, white);     // X/Y/A/B 4 nokta
        r->drawRect(x + 39, y + 8, 2, 2, white);
        r->drawRect(x + 43, y + 8, 2, 2, white);
        r->drawRect(x + 41, y + 10, 2, 2, white);
        r->drawRect(x + 40, y + 14, 4, 4, white);    // sağ analog halkası
        r->drawRect(x + 41, y + 15, 2, 2, blueJoy);
        r->drawRect(x + 39, y + 21, 2, 2, white);    // home tuşu

        r->drawRect(x + 12, y, 12, 2, redJoy);
        r->drawRect(x + 12, y + 24, 12, 2, redJoy);
        r->drawRect(x + 24, y, 12, 2, blueJoy);
        r->drawRect(x + 24, y + 24, 12, 2, blueJoy);
        r->drawRect(x + 12, y + 2, 24, 22, scrBg);
        r->drawRect(x + 30, y + 26, 5, 2, blueJoy);
        r->drawRect(x + 33, y + 28, 4, 2, blueJoy);
        r->drawRect(x + 31, y + 24, 3, 2, scrBg);

        const s32 ax = x + 15, ay = y + 7;
        r->drawRect(ax + 2, ay,     4, 2, redJoy);
        r->drawRect(ax,     ay + 2, 2, 11, redJoy);
        r->drawRect(ax + 6, ay + 2, 2, 11, redJoy);
        r->drawRect(ax + 2, ay + 7, 4, 2, redJoy);

        const s32 bx = x + 25, by = y + 7;
        r->drawRect(bx + 4, by,     2, 2, blueJoy);
        r->drawRect(bx,     by + 2, 10, 2, blueJoy);
        r->drawRect(bx + 2, by + 4, 2, 3, blueJoy);
        r->drawRect(bx + 6, by + 4, 2, 3, blueJoy);
        r->drawRect(bx + 3, by + 7, 4, 2, blueJoy);
        r->drawRect(bx + 1, by + 9, 3, 2, blueJoy);
        r->drawRect(bx + 6, by + 9, 3, 2, blueJoy);
        r->drawRect(bx,     by + 11, 2, 2, blueJoy);
        r->drawRect(bx + 8, by + 11, 2, 2, blueJoy);
    } else {
        // Büyük Başlık & Hero Logosu: 84x52 px (Gövde: 84x48 px + 4px konuşma balonu kuyruğu)
        // 1) Sol Kırmızı Joy-Con (20x48 px)
        r->drawRoundedRect(static_cast<float>(x), static_cast<float>(y), 20.0f, 48.0f, 8.0f, redJoy);
        r->drawRect(x + 12, y, 8, 48, redJoy);
        r->drawRect(x + 12, y + 5, 5, 2, white);     // '-' tuşu
        r->drawRoundedRect(static_cast<float>(x + 5), static_cast<float>(y + 10), 9.0f, 9.0f, 3.0f, white); // sol analog
        r->drawRect(x + 7,  y + 12, 5, 5, redJoy);
        r->drawRect(x + 8,  y + 23, 3, 3, white);    // D-Pad Yukarı
        r->drawRect(x + 4,  y + 27, 3, 3, white);    // D-Pad Sol
        r->drawRect(x + 12, y + 27, 3, 3, white);    // D-Pad Sağ
        r->drawRect(x + 8,  y + 31, 3, 3, white);    // D-Pad Aşağı
        r->drawRect(x + 11, y + 39, 4, 4, white);    // Capture tuşu
        r->drawRect(x + 12, y + 40, 2, 2, redJoy);

        // 2) Sağ Mavi Joy-Con (20x48 px)
        r->drawRoundedRect(static_cast<float>(x + 64), static_cast<float>(y), 20.0f, 48.0f, 8.0f, blueJoy);
        r->drawRect(x + 64, y, 8, 48, blueJoy);
        r->drawRect(x + 67, y + 5, 5, 2, white);     // '+' yatay
        r->drawRect(x + 69, y + 3, 2, 6, white);     // '+' dikey
        r->drawRect(x + 73, y + 11, 3, 3, white);    // X tuşu
        r->drawRect(x + 69, y + 15, 3, 3, white);    // Y tuşu
        r->drawRect(x + 77, y + 15, 3, 3, white);    // A tuşu
        r->drawRect(x + 73, y + 19, 3, 3, white);    // B tuşu
        r->drawRoundedRect(static_cast<float>(x + 70), static_cast<float>(y + 26), 9.0f, 9.0f, 3.0f, white); // sağ analog
        r->drawRect(x + 72, y + 28, 5, 5, blueJoy);
        r->drawRect(x + 69, y + 39, 4, 4, white);    // Home tuşu
        r->drawRect(x + 70, y + 40, 2, 2, blueJoy);

        // 3) Orta Beyaz Ekran (44x48 px) + Konuşma Balonu Kuyruğu
        r->drawRect(x + 20, y,      22, 3, redJoy);
        r->drawRect(x + 20, y + 45, 22, 3, redJoy);
        r->drawRect(x + 42, y,      22, 3, blueJoy);
        r->drawRect(x + 42, y + 45, 22, 3, blueJoy);
        r->drawRect(x + 20, y + 3,  44, 42, scrBg);
        r->drawRect(x + 53, y + 48, 8, 2, blueJoy);
        r->drawRect(x + 56, y + 50, 6, 2, blueJoy);
        r->drawRect(x + 55, y + 45, 4, 3, scrBg);

        // 4) Ekran içi Büyük Kırmızı "A" (16x24 px)
        const s32 ax = x + 23, ay = y + 12;
        r->drawRect(ax + 5,  ay,      6, 3, redJoy);
        r->drawRect(ax + 2,  ay + 3,  3, 5, redJoy);
        r->drawRect(ax + 11, ay + 3,  3, 5, redJoy);
        r->drawRect(ax,      ay + 8,  3, 16, redJoy);
        r->drawRect(ax + 13, ay + 8,  3, 16, redJoy);
        r->drawRect(ax + 3,  ay + 13, 10, 3, redJoy);

        // 5) Ekran içi Büyük Mavi "文" (18x24 px)
        const s32 bx = x + 43, by = y + 12;
        r->drawRect(bx + 7,  by,      4, 4, blueJoy);
        r->drawRect(bx,      by + 4,  18, 3, blueJoy);
        r->drawRect(bx + 3,  by + 7,  3, 5, blueJoy);
        r->drawRect(bx + 12, by + 7,  3, 5, blueJoy);
        r->drawRect(bx + 6,  by + 12, 6, 3, blueJoy);
        r->drawRect(bx + 3,  by + 15, 4, 4, blueJoy);
        r->drawRect(bx + 11, by + 15, 4, 4, blueJoy);
        r->drawRect(bx,      by + 19, 4, 4, blueJoy);
        r->drawRect(bx + 14, by + 19, 4, 4, blueJoy);
    }
}

// ═══════════════════════════════════════════════════════════════════════════
// CANLI KÖPRÜ DURUM & GECİKME PAYLAŞIMI (Başlık rozeti + Bağlantı ekranı)
// ═══════════════════════════════════════════════════════════════════════════
static std::atomic<int>      g_bridgeConnState{0};   // 0=bilinmiyor, 1=bağlı, -1=yok/hata
static std::atomic<unsigned> g_bridgeLastTotalMs{0};
static std::atomic<unsigned> g_bridgeLastOcrMs{0};
static std::atomic<unsigned> g_bridgeLastTrMs{0};
static std::mutex            g_bridgeMetaMtx;
static std::string           g_bridgeDeviceName;
static std::string           g_bridgeEngineLabel;

static void recordBridgeOnline(const std::string& name, const std::string& ocr, const std::string& tr) {
    g_bridgeConnState.store(1, std::memory_order_release);
    std::lock_guard<std::mutex> lk(g_bridgeMetaMtx);
    if (!name.empty()) g_bridgeDeviceName = name;
    if (!ocr.empty() || !tr.empty()) {
        g_bridgeEngineLabel = ocr + (ocr.empty() || tr.empty() ? "" : " + ") + tr;
    }
}

static void recordBridgeLatency(unsigned ocrMs, unsigned trMs, unsigned totalMs) {
    g_bridgeConnState.store(1, std::memory_order_release);
    if (ocrMs > 0)   g_bridgeLastOcrMs.store(ocrMs, std::memory_order_release);
    if (trMs > 0)    g_bridgeLastTrMs.store(trMs, std::memory_order_release);
    if (totalMs > 0) g_bridgeLastTotalMs.store(totalMs, std::memory_order_release);
}

static void recordBridgeOffline() {
    g_bridgeConnState.store(-1, std::memory_order_release);
}

static void clearBridgeRuntimeState() {
    g_bridgeConnState.store(0, std::memory_order_release);
    g_bridgeLastTotalMs.store(0, std::memory_order_release);
    g_bridgeLastOcrMs.store(0, std::memory_order_release);
    g_bridgeLastTrMs.store(0, std::memory_order_release);
    std::lock_guard<std::mutex> lk(g_bridgeMetaMtx);
    g_bridgeDeviceName.clear();
    g_bridgeEngineLabel.clear();
}

static std::string getBridgeDeviceDisplay() {
    {
        std::lock_guard<std::mutex> lk(g_bridgeMetaMtx);
        if (!g_bridgeDeviceName.empty()) return g_bridgeDeviceName;
    }
    if (!g_config.bridgeUrl.empty()) return BridgeClient::shortHostLabel(g_config.bridgeUrl);
    return "";
}

static std::string getBridgeEngineDisplay() {
    std::lock_guard<std::mutex> lk(g_bridgeMetaMtx);
    return g_bridgeEngineLabel;
}

class BrandedOverlayFrame : public tsl::elm::OverlayFrame {
    std::string m_brandTitle;
    bool        m_showModeBadge = false;

public:
    BrandedOverlayFrame(const std::string& title,
                        const std::string& extraFooter = "",
                        bool noClickableItems = false)
        : tsl::elm::OverlayFrame("", "", noClickableItems, "", "", extraFooter),
          m_brandTitle(title) {}

    void setTitle(const std::string& t) {
        m_brandTitle = t;
    }

    void setShowModeBadge(bool show) {
        m_showModeBadge = show;
    }

    bool onTouch(tsl::elm::TouchEvent event, s32 currX, s32 currY, s32 prevX, s32 prevY, s32 initialX, s32 initialY) override {
        // Yardım gibi özel görünümlerde dokunmatik kaydırmanın tüm panel genişliğinde (y=90..647) çalışmasını sağla!
        if (this->m_contentElement && currY >= 90 && currY <= 647) {
            if (this->m_contentElement->onTouch(event, currX, currY, prevX, prevY, initialX, initialY)) {
                return true;
            }
        }
        return tsl::elm::OverlayFrame::onTouch(event, currX, currY, prevX, prevY, initialX, initialY);
    }

    void draw(tsl::gfx::Renderer* r) override {
        applyRemoteSettings();
        tsl::elm::OverlayFrame::draw(r);

        const s32 rightEdge = (tsl::cfg::FramebufferWidth > 448 && ult::useRightAlignment)
            ? tsl::cfg::FramebufferWidth
            : std::min<s32>(tsl::cfg::FramebufferWidth, 448);
        const s32 leftEdge = rightEdge - 448;

        // Kutusuz, şık neon "by SertAy" imzası (sağ üst başlık hizasında)
        constexpr u32 fsBy   = 13;
        constexpr u32 fsName = 19;
        const std::string p1 = "by ";
        const std::string p2 = "Sert";
        const std::string p3 = "Ay";
        const s32 w1 = r->getTextDimensions(p1, false, fsBy).first;
        const s32 w2 = r->getTextDimensions(p2, false, fsName).first;
        const s32 w3 = r->getTextDimensions(p3, false, fsName).first;

        const s32 totalW = 12 + w1 + w2 + w3;
        const s32 startX = rightEdge - totalW - 20;
        const s32 baseY  = 47;

        // Sol üst: Büyük TranslateNX Joy-Con Logosu (84x48 gövde + 4px kuyruk) — Başlık ve V2.0.0 tam ortasına hizalı!
        drawTranslateNxLogo(r, leftEdge + 12, 27, true);
        const s32 titleX = leftEdge + 104;
        const s32 availTitleW = std::max(80, startX - titleX - 8);
        u32 titleFs = 26;
        while (titleFs > 18 && r->getTextDimensions(m_brandTitle, false, titleFs).first > availTitleW) {
            titleFs -= 2;
        }
        r->drawString(m_brandTitle, false, titleX, 49, titleFs, tsl::defaultOverlayColor, availTitleW);
        r->drawString("V" TNX_VERSION, false, titleX + 1, 73, 15, tsl::bannerVersionTextColor);

        // Sol tarafta parlayan turkuaz-beyaz yıldız/elmas ikonu
        const s32 sx = startX + 4;
        const s32 sy = baseY - 7;
        r->drawRect(sx,     sy - 4, 1, 9, tsl::Color(0x0, 0xF, 0xE, 0xD));
        r->drawRect(sx - 4, sy,     9, 1, tsl::Color(0x0, 0xF, 0xE, 0xD));
        r->drawRect(sx - 1, sy - 1, 3, 3, tsl::Color(0xF, 0xF, 0xF, 0xF));
        r->drawRect(sx - 2, sy - 2, 1, 1, tsl::Color(0xF, 0xC, 0x2, 0xB));
        r->drawRect(sx + 2, sy + 2, 1, 1, tsl::Color(0xF, 0xC, 0x2, 0xB));

        // Metin: hafif gölge + canlı çift tonlu neon imza
        s32 tx = startX + 12;
        r->drawString(p1, false, tx, baseY - 1, fsBy, tsl::Color(0xA, 0xC, 0xD, 0xE));
        tx += w1;

        const s32 nameStartX = tx;
        r->drawString(p2, false, tx + 1, baseY + 1, fsName, tsl::Color(0x0, 0x4, 0x5, 0xC));
        r->drawString(p2, false, tx,     baseY,     fsName, tsl::Color(0x0, 0xF, 0xE, 0xF));
        tx += w2;

        const s32 ayStartX = tx;
        r->drawString(p3, false, tx + 1, baseY + 1, fsName, tsl::Color(0x5, 0x3, 0x0, 0xC));
        r->drawString(p3, false, tx,     baseY,     fsName, tsl::Color(0xF, 0xC, 0x2, 0xF));

        // Alt çift renkli ince neon ışık çizgisi (Sert -> turkuaz, Ay -> altın)
        const s32 lineY = baseY + 6;
        r->drawRect(nameStartX, lineY,     w2, 2, tsl::Color(0x0, 0xF, 0xE, 0xF));
        r->drawRect(ayStartX,   lineY,     w3, 2, tsl::Color(0xF, 0xC, 0x2, 0xF));
        r->drawRect(ayStartX - 1, lineY,    2, 2, tsl::Color(0xF, 0xF, 0xF, 0xF));
        // Yumuşak alt yansıma (glow)
        r->drawRect(nameStartX + 2, lineY + 2, w2 - 2, 1, tsl::Color(0x0, 0xB, 0xC, 0x6));
        r->drawRect(ayStartX,       lineY + 2, w3 - 2, 1, tsl::Color(0xC, 0x9, 0x1, 0x6));
    }
};

enum class MenuIcon {
    None,
    Translate,
    Live,
    Mode,
    FullScreen,
    Area,
    ClassicList,
    Help,
    Settings,
    Api,
    Ocr,
    Key,
    Hotkey,
    CustomKey,
    Appearance,
    Language,
    UiLang,
    Update
};

static void drawMenuIcon(tsl::gfx::Renderer* r, MenuIcon icon, s32 x, s32 y, bool focused) {
    // 20x20 keskin vektör piksel ikonlar (RGBA4444)
    const u8 a = focused ? 0xF : 0xD;
    switch (icon) {
        case MenuIcon::Translate: {
            tsl::Color c(0x0, 0xE, 0xF, a);
            tsl::Color c2(0xF, 0xF, 0xF, a);
            r->drawEmptyRect(x + 1, y + 2, 18, 13, c);
            r->drawRect(x + 1, y + 2, 18, 2, c);
            r->drawRect(x + 5, y + 15, 2, 3, c);
            r->drawRect(x + 7, y + 15, 2, 2, c);
            r->drawRect(x + 4, y + 6, 10, 2, c2);
            r->drawRect(x + 4, y + 10, 7, 2, c);
            break;
        }
        case MenuIcon::Live: {
            tsl::Color g(0x2, 0xF, 0x6, a);
            tsl::Color gd(0x1, 0xA, 0x4, a);
            r->drawEmptyRect(x + 1, y + 3, 18, 14, gd);
            r->drawEmptyRect(x + 4, y + 6, 12, 8, g);
            r->drawRect(x + 8, y + 8, 4, 4, g);
            break;
        }
        case MenuIcon::Mode: {
            tsl::Color c(0x5, 0xB, 0xF, a);
            tsl::Color hi(0xF, 0xC, 0x2, a);
            r->drawEmptyRect(x + 1, y + 2, 18, 16, c);
            r->drawRect(x + 4, y + 5, 5, 5, hi);
            r->drawRect(x + 11, y + 5, 5, 5, c);
            r->drawRect(x + 4, y + 12, 12, 3, c);
            break;
        }
        case MenuIcon::FullScreen: {
            tsl::Color c(0x3, 0xD, 0xF, a);
            // 4 köşe genişleme açısı
            r->drawRect(x + 1, y + 2, 6, 2, c); r->drawRect(x + 1, y + 2, 2, 6, c);
            r->drawRect(x + 13, y + 2, 6, 2, c); r->drawRect(x + 17, y + 2, 2, 6, c);
            r->drawRect(x + 1, y + 16, 6, 2, c); r->drawRect(x + 1, y + 12, 2, 6, c);
            r->drawRect(x + 13, y + 16, 6, 2, c); r->drawRect(x + 17, y + 12, 2, 6, c);
            r->drawRect(x + 7, y + 7, 6, 6, tsl::Color(0x0, 0x9, 0xC, a));
            break;
        }
        case MenuIcon::Area: {
            tsl::Color c(0x0, 0xF, 0xD, a);
            tsl::Color dot(0xF, 0xE, 0x3, a);
            r->drawEmptyRect(x + 3, y + 4, 14, 12, c);
            r->drawRect(x + 1, y + 2, 4, 4, dot);
            r->drawRect(x + 15, y + 2, 4, 4, dot);
            r->drawRect(x + 1, y + 14, 4, 4, dot);
            r->drawRect(x + 15, y + 14, 4, 4, dot);
            break;
        }
        case MenuIcon::ClassicList: {
            tsl::Color c(0x9, 0xB, 0xF, a);
            tsl::Color b(0x0, 0xE, 0xF, a);
            r->drawRect(x + 2, y + 3, 3, 3, b);  r->drawRect(x + 7, y + 4, 11, 2, c);
            r->drawRect(x + 2, y + 9, 3, 3, b);  r->drawRect(x + 7, y + 10, 11, 2, c);
            r->drawRect(x + 2, y + 15, 3, 3, b); r->drawRect(x + 7, y + 16, 8, 2, c);
            break;
        }
        case MenuIcon::Help: {
            tsl::Color g(0xF, 0xC, 0x2, a);
            r->drawEmptyRect(x + 2, y + 2, 16, 16, g);
            r->drawRect(x + 7, y + 5, 6, 2, g);
            r->drawRect(x + 11, y + 7, 2, 3, g);
            r->drawRect(x + 9, y + 9, 3, 2, g);
            r->drawRect(x + 9, y + 11, 2, 2, g);
            r->drawRect(x + 9, y + 14, 2, 2, g);
            break;
        }
        case MenuIcon::Settings: {
            tsl::Color c(0xB, 0xD, 0xE, a);
            tsl::Color knob(0x0, 0xE, 0xF, a);
            r->drawRect(x + 2, y + 4, 16, 2, c);  r->drawRect(x + 5, y + 2, 4, 6, knob);
            r->drawRect(x + 2, y + 10, 16, 2, c); r->drawRect(x + 12, y + 8, 4, 6, knob);
            r->drawRect(x + 2, y + 16, 16, 2, c); r->drawRect(x + 7, y + 14, 4, 6, knob);
            break;
        }
        case MenuIcon::Api: {
            tsl::Color c(0xA, 0x7, 0xF, a);
            tsl::Color n(0x0, 0xF, 0xE, a);
            r->drawRect(x + 5, y + 9, 10, 2, c);
            r->drawRect(x + 9, y + 4, 2, 12, c);
            r->drawRect(x + 2, y + 7, 5, 6, n);
            r->drawRect(x + 13, y + 7, 5, 6, n);
            r->drawRect(x + 7, y + 2, 6, 4, c);
            r->drawRect(x + 7, y + 14, 6, 4, c);
            break;
        }
        case MenuIcon::Ocr: {
            tsl::Color c(0x3, 0xD, 0xF, a);
            tsl::Color eye(0xF, 0xF, 0xF, a);
            r->drawEmptyRect(x + 2, y + 5, 16, 10, c);
            r->drawRect(x + 5, y + 3, 10, 2, c);
            r->drawRect(x + 5, y + 15, 10, 2, c);
            r->drawRect(x + 8, y + 8, 4, 4, eye);
            break;
        }
        case MenuIcon::Key: {
            tsl::Color g(0xF, 0xC, 0x2, a);
            r->drawEmptyRect(x + 2, y + 6, 8, 8, g);
            r->drawRect(x + 10, y + 9, 8, 2, g);
            r->drawRect(x + 14, y + 11, 2, 3, g);
            r->drawRect(x + 17, y + 11, 2, 4, g);
            break;
        }
        case MenuIcon::Hotkey: {
            tsl::Color o(0xF, 0x9, 0x2, a);
            tsl::Color b(0xF, 0xF, 0xF, a);
            r->drawEmptyRect(x + 1, y + 4, 18, 12, o);
            r->drawRect(x + 5, y + 7, 2, 6, b);
            r->drawRect(x + 3, y + 9, 6, 2, b);
            r->drawRect(x + 13, y + 8, 2, 2, o);
            r->drawRect(x + 15, y + 10, 2, 2, b);
            break;
        }
        case MenuIcon::Appearance: {
            tsl::Color p(0xF, 0x5, 0xB, a);
            r->drawEmptyRect(x + 2, y + 2, 16, 16, p);
            r->drawRect(x + 4, y + 4, 5, 5, tsl::Color(0x0, 0xE, 0xF, a));
            r->drawRect(x + 11, y + 4, 5, 5, tsl::Color(0xF, 0xC, 0x2, a));
            r->drawRect(x + 4, y + 11, 5, 5, tsl::Color(0x3, 0xF, 0x6, a));
            r->drawRect(x + 11, y + 11, 5, 5, p);
            break;
        }
        case MenuIcon::Language: {
            tsl::Color c(0x4, 0xE, 0xA, a);
            r->drawEmptyRect(x + 2, y + 2, 16, 16, c);
            r->drawRect(x + 2, y + 9, 16, 2, c);
            r->drawRect(x + 9, y + 2, 2, 16, c);
            r->drawEmptyRect(x + 6, y + 2, 8, 16, c);
            break;
        }
        case MenuIcon::UiLang: {
            tsl::Color c(0x6, 0xC, 0xF, a);
            r->drawEmptyRect(x + 2, y + 3, 16, 14, c);
            r->drawRect(x + 5, y + 6, 10, 2, tsl::Color(0xF, 0xF, 0xF, a));
            r->drawRect(x + 9, y + 8, 2, 6, c);
            break;
        }
        case MenuIcon::CustomKey: {
            tsl::Color c(0xF, 0xC, 0x2, a);
            tsl::Color w(0xF, 0xF, 0xF, a);
            r->drawEmptyRect(x + 1, y + 3, 18, 14, c);
            r->drawRect(x + 9, y + 6, 2, 8, w);
            r->drawRect(x + 6, y + 9, 8, 2, w);
            break;
        }
        case MenuIcon::Update: {
            tsl::Color c(0x2, 0xE, 0xC, a);
            tsl::Color w(0xF, 0xF, 0xF, a);
            r->drawEmptyRect(x + 2, y + 2, 16, 16, c);
            r->drawRect(x + 9, y + 5, 2, 7, w);
            r->drawRect(x + 6, y + 9, 8, 2, w);
            r->drawRect(x + 7, y + 11, 6, 2, w);
            r->drawRect(x + 5, y + 14, 10, 2, c);
            break;
        }
        case MenuIcon::None:
            break;
    }
}

class IconListItem : public tsl::elm::ListItem {
    MenuIcon    m_icon = MenuIcon::None;
    std::string m_flagCode;
    std::string m_rawLabel;
    bool        m_loading = false;
    int         m_spinFrame = 0;

    void applyPaddedText() {
        if (!m_flagCode.empty()) {
            this->setText("      " + m_rawLabel);
        } else if (m_icon != MenuIcon::None) {
            this->setText("     " + m_rawLabel);
        } else {
            this->setText(m_rawLabel);
        }
    }

public:
    IconListItem(MenuIcon icon, const std::string& text, const std::string& value = "")
        : tsl::elm::ListItem(icon == MenuIcon::None ? text : ("     " + text), value),
          m_icon(icon), m_rawLabel(text) {}

    void setFlag(const std::string& flagCode) {
        m_flagCode = flagCode;
        applyPaddedText();
    }

    void setLabel(const std::string& text) {
        m_rawLabel = text;
        applyPaddedText();
    }

    void setLoading(bool loading) {
        m_loading = loading;
    }

    void draw(tsl::gfx::Renderer* renderer) override {
        tsl::elm::ListItem::draw(renderer);
        if (!m_flagCode.empty()) {
            s32 fx = this->getX() + 12;
            s32 fy = this->getY() + (this->getHeight() - 17) / 2;
            drawCountryFlag(renderer, m_flagCode, fx, fy, this->m_focused ? 0xF : 0xE);
        } else if (m_icon != MenuIcon::None) {
            s32 ix = this->getX() + 14;
            s32 iy = this->getY() + (this->getHeight() - 20) / 2;
            drawMenuIcon(renderer, m_icon, ix, iy, this->m_focused);
        }
        if (m_loading) {
            // Sağda dönen animasyonlu 4-nokta loading halkası (sıfır ekstra bellek!)
            m_spinFrame = (m_spinFrame + 1) % 32;
            const int step = (m_spinFrame / 4) % 8;
            static constexpr s8 dx[8] = { 0,  5,  7,  5,  0, -5, -7, -5 };
            static constexpr s8 dy[8] = {-7, -5,  0,  5,  7,  5,  0, -5 };
            const s32 cx = this->getX() + this->getWidth() - 96;
            const s32 cy = this->getY() + this->getHeight() / 2;
            for (int k = 0; k < 8; ++k) {
                int dist = (step - k + 8) % 8;
                u8 alpha = (dist == 0) ? 0xF : (dist == 1 ? 0xB : (dist == 2 ? 0x7 : 0x3));
                tsl::Color col = (dist <= 1) ? tsl::Color(0x0, 0xF, 0xF, alpha)
                                             : tsl::Color(0x4, 0xA, 0xD, alpha);
                renderer->drawRect(cx + dx[k] - 1, cy + dy[k] - 1, 3, 3, col);
            }
        }
    }
};

class LanguageSelectGui : public tsl::Gui {
public:
    tsl::elm::Element* createUI() override {
        auto* frame = new BrandedOverlayFrame(L("Hedef Dil", "Target Language"));
        auto* list  = new tsl::elm::List();

        std::vector<std::string> apis(std::begin(I18n::kTargets), std::end(I18n::kTargets));

        // Türkçe her zaman en üstte (1. sırada), diğer tüm diller alfabetik!
        std::sort(apis.begin(), apis.end(), [](const std::string& a, const std::string& b) {
            if (a == "TR" && b != "TR") return true;
            if (b == "TR" && a != "TR") return false;
            return toSortable(getLanguageName(a)) < toSortable(getLanguageName(b));
        });

        for (const auto& langCode : apis) {
            auto* item = new IconListItem(MenuIcon::Language, getLanguageName(langCode),
                                          g_config.dstLang == langCode ? "\uE14B" : "");
            item->setFlag(langCode);
            item->setClickListener([langCode](u64 keys) -> bool {
                if (keys & HidNpadButton_A) {
                    if (g_config.dstLang != langCode) {
                        g_config.dstLang = langCode;
                        ConfigManager::save(g_config);
                        using Fonts = tsl::gfx::FontManager;
                        Fonts::s_ownAlphabetText = UiFonts::languageNeedsAlphabet(langCode, Fonts::primaryHas);
                    }
                    tsl::goBack();
                    return true;
                }
                return false;
            });
            list->addItem(item);
        }

        frame->setContent(list);
        return frame;
    }
};


// ═══════════════════════════════════════════════════════════════════════════
// SAYFA 3: API Anahtarları (Canlı Sıralı Test + Animasyonlu Loading İkonu)
// ═══════════════════════════════════════════════════════════════════════════
class HelpGui;

class ApiKeysGui : public tsl::Gui {
    enum class ProbeState : int { Pending = 0, Testing = 1, Active = 2, Passive = 3 };

    struct SharedProbe {
        std::atomic<bool> cancel{false};
        std::atomic<bool> finished{false};
        std::atomic<int>  states[4]{};
        Config            cfg;
    };

    SharedProbe*  m_probe = nullptr;
    Thread        m_thread{};
    bool          m_threadOpen = false;
    IconListItem* m_items[4] = {nullptr, nullptr, nullptr, nullptr};

    // Telefon / PC'den girme: aynı kod hem tarayıcı sayfasında hem uygulamalarda geçerlidir
    std::string m_code;
    std::string m_address;               // boşsa Wi-Fi yok
    int         m_qrSize = 0;
    uint8_t     m_qr[qrcodegen_BUFFER_LEN_FOR_VERSION(5)]{};

    void openKeyPage() {
        char code[8];
        std::snprintf(code, sizeof(code), "%06u", static_cast<unsigned>(randomGet64() % 1000000ULL));
        m_code = code;
        SettingsSync::setKeyCode(m_code);
        u32 ip = 0, mask = 0;
        if (!BridgeClient::getLocalIpv4(ip, mask) || !KeyPage::start(m_code, [] { return tsl::hlp::isSystemSleeping(); })) return;
        char addr[40];
        std::snprintf(addr, sizeof(addr), "%u.%u.%u.%u:%d", (ip >> 24) & 0xFF, (ip >> 16) & 0xFF, (ip >> 8) & 0xFF, ip & 0xFF, KeyPage::kPort);
        m_address = addr;
        uint8_t tmp[qrcodegen_BUFFER_LEN_FOR_VERSION(5)];
        if (qrcodegen_encodeText(("http://" + m_address + "/?k=" + m_code).c_str(), tmp, m_qr, qrcodegen_Ecc_LOW, 1, 5, qrcodegen_Mask_AUTO, true)) {
            m_qrSize = qrcodegen_getSize(m_qr);
        }
    }

    void drawKeyPageCard(tsl::gfx::Renderer* r, s32 x, s32 y, s32 w, s32 h) const {
        const s32 cy = y + 8, ch = h - 14;
        r->drawRoundedRect(static_cast<float>(x), static_cast<float>(cy), static_cast<float>(w), static_cast<float>(ch), 8.0f,
                           tsl::Color(0x1, 0x2, 0x3, 0xD));
        s32 textX = x + 14;
        if (m_qrSize > 0) {
            constexpr s32 kQuiet = 12; // telefonların kodu seçebilmesi için beyaz kenar
            const s32 cell = std::max<s32>(2, (ch - 2 * kQuiet) / m_qrSize);
            const s32 side = cell * m_qrSize + 2 * kQuiet;
            const s32 qx = x + 8, qy = cy + (ch - side) / 2;
            r->drawRect(qx, qy, side, side, tsl::Color(0xF, 0xF, 0xF, 0xF));
            for (int row = 0; row < m_qrSize; ++row) {
                for (int col = 0; col < m_qrSize; ++col) {
                    int run = 0;
                    while (col + run < m_qrSize && qrcodegen_getModule(m_qr, col + run, row)) ++run;
                    if (run > 0) r->drawRect(qx + kQuiet + col * cell, qy + kQuiet + row * cell, run * cell, cell, tsl::Color(0x0, 0x0, 0x0, 0xF));
                    col += run;
                }
            }
            textX = qx + side + 14;
        }
        const s32 textW = x + w - textX - 10;
        s32 ty = cy + 22;
        const std::string info = m_address.empty()
            ? L("Switch Wi-Fi'ye bağlı değil", "Switch Wi-Fi not connected")
            : L("Telefon / PC'den Wi-Fi ile Düzenle", "Edit from a phone or PC over Wi-Fi");
        for (const auto& ln : tsl::wrapText(info, static_cast<float>(textW), "word", false, "", 0.0f, 14)) {
            r->drawString(ln, false, textX, ty, 14, tsl::Color(0xF, 0xF, 0xF, 0xF), textW);
            ty += 19;
        }
        if (!m_address.empty()) {
            r->drawString(m_address, false, textX, ty + 6, 14, tsl::Color(0x0, 0xE, 0xF, 0xF), textW);
        }
        r->drawString(L("Kod", "Code"), false, textX, cy + ch - 40, 13, tsl::Color(0x9, 0xB, 0xC, 0xF), textW);
        r->drawString(m_code, false, textX, cy + ch - 12, 26, tsl::Color(0xF, 0xF, 0xF, 0xF), textW);
    }

    static bool probeVision(const std::string& key) {
        if (key.empty()) return false;
        std::string url = "https://vision.googleapis.com/v1/images:annotate?key=" + key;
        auto resp = HttpClient::post(url, "{\"requests\":[]}", {"Content-Type: application/json"});
        return resp.ok();
    }

    static bool probeOcrSpace(const std::string& key) {
        if (key.empty()) return false;
        // OCR.space geçersiz anahtarda HTTP 403 + E555 döner; geçerli anahtarda 39ms içinde HTTP 200 döner!
        auto resp = HttpClient::get(
            "https://api.ocr.space/parse/imageurl?url=https://example.com/a.png",
            {"apikey: " + key});
        if (!resp.ok()) return false;
        const char* s = resp.body.c_str();
        if (std::strstr(s, "E555") || std::strstr(s, "API key not valid") ||
            std::strstr(s, "API key is invalid") || std::strstr(s, "Invalid API")) {
            return false;
        }
        return true;
    }

    static bool probeDeepL(const std::string& key) {
        if (key.empty()) return false;
        const char* url = Translate::isDeepLFreeKey(key)
            ? "https://api-free.deepl.com/v2/usage"
            : "https://api.deepl.com/v2/usage";
        auto resp = HttpClient::get(url, {"Authorization: DeepL-Auth-Key " + key});
        if (!resp.ok()) return false;
        cJSON* root = cJSON_Parse(resp.body.c_str());
        if (root) {
            cJSON* cnt = cJSON_GetObjectItem(root, "character_count");
            cJSON* lim = cJSON_GetObjectItem(root, "character_limit");
            if (cnt && cJSON_IsNumber(cnt) && lim && cJSON_IsNumber(lim)) {
                UsageTracker::setDeepLServerUsage(
                    static_cast<int64_t>(cnt->valuedouble),
                    static_cast<int64_t>(lim->valuedouble));
            }
            cJSON_Delete(root);
        }
        return true;
    }

    static bool probeGoogleTranslate(const std::string& key) {
        if (key.empty()) return false;
        std::string url = "https://translation.googleapis.com/language/translate/v2/languages?key=" + key + "&target=en";
        auto resp = HttpClient::get(url);
        return resp.ok();
    }

    static void probeThreadFunc(void* arg) {
        auto* p = static_cast<SharedProbe*>(arg);
        HttpClient::setCancelFlag(&p->cancel);

        auto runOne = [&](int idx, bool (*fn)(const std::string&), const std::string& key) {
            if (p->cancel.load(std::memory_order_acquire)) return;
            if (key.empty()) {
                p->states[idx].store(static_cast<int>(ProbeState::Passive), std::memory_order_release);
                return;
            }
            p->states[idx].store(static_cast<int>(ProbeState::Testing), std::memory_order_release);
            bool ok = fn(key);
            if (p->cancel.load(std::memory_order_acquire)) return;
            p->states[idx].store(static_cast<int>(ok ? ProbeState::Active : ProbeState::Passive), std::memory_order_release);
        };

        runOne(0, probeVision,          p->cfg.visionApiKey);
        runOne(1, probeOcrSpace,        p->cfg.ocrApiKey);
        runOne(2, probeDeepL,           p->cfg.deeplApiKey);
        runOne(3, probeGoogleTranslate, p->cfg.googleTransApiKey);

        HttpClient::setCancelFlag(nullptr);
        p->finished.store(true, std::memory_order_release);
    }

    void stopProbe() {
        if (m_threadOpen && m_probe) {
            m_probe->cancel.store(true, std::memory_order_release);
            threadWaitForExit(&m_thread);
            threadClose(&m_thread);
            m_threadOpen = false;
        }
        delete m_probe;
        m_probe = nullptr;
    }

    void startProbe() {
        stopProbe();
        reloadConfigFromDisk();
        m_probe = new SharedProbe();
        m_probe->cfg = g_config;
        for (int i = 0; i < 4; ++i) {
            m_probe->states[i].store(static_cast<int>(ProbeState::Pending), std::memory_order_release);
        }
        Result rc = threadCreate(&m_thread, probeThreadFunc, m_probe, nullptr, 0x10000, 0x3B, -2);
        if (R_SUCCEEDED(rc) && R_SUCCEEDED(threadStart(&m_thread))) {
            m_threadOpen = true;
        } else {
            if (R_SUCCEEDED(rc)) threadClose(&m_thread);
            for (int i = 0; i < 4; ++i) {
                m_probe->states[i].store(static_cast<int>(ProbeState::Passive), std::memory_order_release);
            }
            m_probe->finished.store(true, std::memory_order_release);
        }
    }

public:
    ~ApiKeysGui() override {
        SettingsSync::setKeyCode("");
        KeyPage::stop();
        stopProbe();
    }

    tsl::elm::Element* createUI() override {
        auto* frame = new BrandedOverlayFrame(
            L("API Anahtarları", "API Keys"),
            "\uE0E2 " + L("Test", "Test") + "   \uE0E3 " + L("Sıfırla", "Reset"),
            true);
        auto* list = new tsl::elm::List();

        const char* names[4] = {
            "Google Vision",
            "OCR.space",
            "DeepL",
            "Google Cloud"
        };
        const MenuIcon icons[4] = {
            MenuIcon::Ocr,
            MenuIcon::Ocr,
            MenuIcon::Translate,
            MenuIcon::Translate
        };

        openKeyPage();
        list->addItem(new tsl::elm::CustomDrawer([this](tsl::gfx::Renderer* r, s32 x, s32 y, s32 w, s32 h) {
            drawKeyPageCard(r, x, y, w, h);
        }), 190);

        for (int i = 0; i < 4; ++i) {
            m_items[i] = new IconListItem(icons[i], names[i], L("Bekliyor", "Waiting"));
            list->addItem(m_items[i]);
        }

        // Tüm 5 API için Kalan Kota / Token Panosu (DeepL sunucudan canlı, diğerleri kalıcı cihaz sayacı)
        list->addItem(new tsl::elm::CustomDrawer([this](tsl::gfx::Renderer* r, s32 x, s32 y, s32 w, s32 h) {
            UsageSnapshot snap = UsageTracker::getSnapshot();
            const s32 cy = y + 10;
            const s32 ch = h - 12;

            r->drawRoundedRect(static_cast<float>(x), static_cast<float>(cy),
                               static_cast<float>(w), static_cast<float>(ch), 8.0f,
                               tsl::Color(0x0, 0x1, 0x2, 0xD));
            r->drawEmptyRect(x, cy, w, ch, tsl::Color(0x2, 0x5, 0x7, 0xB));
            r->drawRect(x + 2, cy + 2, w - 4, 2, tsl::Color(0x0, 0xE, 0xF, 0xE));

            std::string title = L("Kalan API Kotaları", "Remaining API Quotas");
            r->drawString(title, false, x + 12, cy + 22, 15, tsl::Color(0x0, 0xF, 0xE, 0xF), w - 24);

            struct QuotaRow {
                const char* name;
                std::string tag;
                int64_t     used;
                int64_t     limit;
                std::string unit;
                bool        isLive;
                ProbeState  state;
            };

            auto getSt = [&](int idx) -> ProbeState {
                if (!m_probe) return ProbeState::Passive;
                return static_cast<ProbeState>(m_probe->states[idx].load(std::memory_order_acquire));
            };

            QuotaRow rows[5] = {
                {"DeepL",         snap.deeplLive ? L("Canlı", "Live") : L("Aylık*", "Mon*"),
                 snap.deeplUsed,  snap.deeplLimit, L("kar", "chr"), snap.deeplLive, getSt(2)},
                {"Google Vision", L("Aylık*", "Mon*"),
                 snap.visionReq,  UsageSnapshot::VISION_MONTHLY_LIMIT, L("istek", "req"), false, getSt(0)},
                {"OCR.space",     L("Günlük*", "Day*"),
                 snap.ocrSpaceReq, UsageSnapshot::OCRSPACE_DAILY_LIMIT, L("istek", "req"), false, getSt(1)},
                {"Google Cloud",  L("Aylık*", "Mon*"),
                 snap.googleChars, UsageSnapshot::GOOGLE_MONTHLY_CHARS, L("kar", "chr"), false, getSt(3)},
                {"MyMemory",      L("Günlük*", "Day*"),
                 snap.myMemoryChars, UsageSnapshot::MYMEMORY_DAILY_CHARS, L("kar", "chr"), false, ProbeState::Active}
            };

            s32 ry = cy + 44;
            const s32 barX = x + 12;
            const s32 barW = w - 24;
            for (int i = 0; i < 5; ++i) {
                const auto& qr = rows[i];
                const bool isActive  = (qr.state == ProbeState::Active);
                const bool isTesting = (qr.state == ProbeState::Testing || qr.state == ProbeState::Pending);
                int64_t rem = std::max<int64_t>(0, qr.limit - qr.used);
                float remFrac = (isActive && qr.limit > 0)
                    ? std::clamp(static_cast<float>(rem) / static_cast<float>(qr.limit), 0.0f, 1.0f)
                    : 0.0f;

                tsl::Color barCol = (remFrac > 0.45f) ? tsl::Color(0x2, 0xE, 0x6, 0xF)
                                  : ((remFrac > 0.15f) ? tsl::Color(0xF, 0xB, 0x2, 0xF)
                                                       : tsl::Color(0xF, 0x3, 0x3, 0xF));
                if (!isActive) barCol = tsl::Color(0x6, 0x7, 0x8, 0xB);

                // Sol: API adı (Pasifse kota etiketi gösterme)
                std::string leftStr = isActive
                    ? (std::string(qr.name) + " [" + qr.tag + "]")
                    : std::string(qr.name);
                r->drawString(leftStr, false, barX, ry, 13,
                              isActive ? tsl::Color(0xE, 0xF, 0xF, 0xF) : tsl::Color(0x7, 0x8, 0x9, 0xC),
                              barW / 2 + 24);

                // Sağ: Aktifse kalan / toplam kota; Pasifse kota gösterme ("Pasif — Kota Yok")
                std::string rightStr = isActive
                    ? (UsageTracker::formatCompact(rem) + " / " + UsageTracker::formatCompact(qr.limit) + " " + qr.unit)
                    : (isTesting ? L("Test...", "Testing...") : L("Pasif — Kota Yok", "Inactive — No Quota"));
                auto rdim = r->getTextDimensions(rightStr, false, 13);
                r->drawString(rightStr, false, barX + barW - rdim.first, ry, 13,
                              !isActive ? tsl::Color(0x7, 0x8, 0x9, 0xC)
                                        : (qr.isLive ? tsl::Color(0x0, 0xF, 0xE, 0xF) : barCol));

                // İlerleme çubuğu: Sadece AKTİF API'lerde kota çubuğu dolu çizilir; pasifte kota çubuğu boş kalır!
                const s32 by = ry + 6;
                r->drawRect(barX, by, barW, 5, tsl::Color(0x2, 0x3, 0x4, 0x9));
                if (isActive) {
                    s32 fw = static_cast<s32>(std::lround(remFrac * static_cast<float>(barW)));
                    if (fw > 0) {
                        r->drawRect(barX, by, fw, 5, barCol);
                    }
                }
                ry += 34;
            }

            std::string note = L("* DeepL sunucudan canlı; diğerleri cihaz sayacı ([Y] sıfırlar)",
                                 "* DeepL is live; the others are counted on this device.");
            r->drawString(note, false, barX, cy + ch - 8, 11, tsl::Color(0x8, 0xA, 0xB, 0xE), barW);
        }), 246);

        frame->setContent(list);
        startProbe();
        return frame;
    }

    void update() override {
        if (!m_probe) return;
        for (int i = 0; i < 4; ++i) {
            if (!m_items[i]) continue;
            auto st = static_cast<ProbeState>(m_probe->states[i].load(std::memory_order_acquire));
            if (st == ProbeState::Testing) {
                m_items[i]->setLoading(true);
                m_items[i]->setValue(L("Test...", "Testing..."));
                m_items[i]->setValueColor(tsl::Color(0x0, 0xE, 0xF, 0xF));
            } else if (st == ProbeState::Active) {
                m_items[i]->setLoading(false);
                m_items[i]->setValue(L("Aktif", "Active"));
                m_items[i]->setValueColor(tsl::Color(0x3, 0xF, 0x6, 0xF));
            } else if (st == ProbeState::Passive) {
                m_items[i]->setLoading(false);
                m_items[i]->setValue(L("Pasif", "Inactive"));
                m_items[i]->setValueColor(tsl::Color(0xF, 0x4, 0x4, 0xF));
            } else {
                m_items[i]->setLoading(false);
                m_items[i]->setValue(L("Bekliyor", "Waiting"));
                m_items[i]->setValueColor(tsl::Color(0x9, 0x9, 0xA, 0xF));
            }
        }
        if (m_threadOpen && m_probe->finished.load(std::memory_order_acquire)) {
            threadWaitForExit(&m_thread);
            threadClose(&m_thread);
            m_threadOpen = false;
        }
        // Telefon / PC'den yeni anahtar geldi: kendiliğinden yeniden sına
        const Config& was = m_probe->cfg;
        if (!m_threadOpen && (was.visionApiKey != g_config.visionApiKey || was.ocrApiKey != g_config.ocrApiKey ||
                              was.deeplApiKey != g_config.deeplApiKey || was.googleTransApiKey != g_config.googleTransApiKey)) {
            startProbe();
        }
    }

    bool handleInput(u64 keysDown, u64, const HidTouchState&, HidAnalogStickState, HidAnalogStickState) override {
        if (keysDown & HidNpadButton_X) {
            startProbe();
            return true;
        }
        if (keysDown & HidNpadButton_Y) {
            UsageTracker::resetLocalCounters();
            return true;
        }
        return false;
    }
};

// Çift dilli gösterimde orijinal metnin rengi: yazı renginin kutu rengine doğru soluklaştırılmışı
static inline tsl::Color dimTextColor(tsl::Color txt, tsl::Color box) {
    auto mix = [](u8 t, u8 b) { return static_cast<u8>((static_cast<int>(t) * 7 + static_cast<int>(b) * 3 + 5) / 10); };
    return tsl::Color(mix(txt.r, box.r), mix(txt.g, box.g), mix(txt.b, box.b), txt.a);
}

class AppearanceSettingsGui : public tsl::Gui {
    IconListItem* m_styleItem = nullptr;
    IconListItem* m_boxColorItem = nullptr;
    IconListItem* m_textColorItem = nullptr;
    IconListItem* m_opacityItem = nullptr;
    IconListItem* m_fontItem = nullptr;
    IconListItem* m_boxPadItem = nullptr;
    IconListItem* m_dualItem = nullptr;

    void refreshValues() {
        if (m_styleItem) m_styleItem->setValue(getOverlayStyleLabel(g_config.overlayStyle));
        if (m_boxColorItem) {
            const bool isCustom = (g_config.overlayStyle == "classic");
            m_boxColorItem->setValue(isCustom ? getBoxColorLabel(g_config.overlayBoxColor) : L("Otomatik", "Auto"));
        }
        if (m_textColorItem) m_textColorItem->setValue(getTextColorLabel(g_config.overlayTextColor));
        if (m_opacityItem)   m_opacityItem->setValue(std::to_string(g_config.overlayOpacity) + "%");
        if (m_fontItem)      m_fontItem->setValue(getFontScaleLabel(g_config.overlayFontScale));
        if (m_boxPadItem)    m_boxPadItem->setValue(getBoxPadLabel(g_config.overlayBoxPad));
        if (m_dualItem)      m_dualItem->setValue(g_config.overlayDual ? L("Açık", "On") : L("Kapalı", "Off"));
    }

public:
    tsl::elm::Element* createUI() override {
        auto* frame = new BrandedOverlayFrame(L("Görünüm", "Appearance"), "\uE0EB " + L("Değiştir", "Change"));
        auto* list  = new tsl::elm::List();

        // Canlı Önizleme Kutusu
        auto* preview = new tsl::elm::CustomDrawer([](tsl::gfx::Renderer* r, s32 x, s32 y, s32 w, s32 h) {
            const bool isCinema = (g_config.overlayStyle != "classic");
            r->drawRect(x + 4, y + 6, w - 8, h - 12, tsl::Color(0x2, 0x5, 0x7, 0xF));
            r->drawRect(x + 4, y + 6, (w - 8) / 2, (h - 12) / 2, tsl::Color(0x3, 0x7, 0x9, 0xF));
            r->drawRect(x + 4 + (w - 8) / 2, y + 6 + (h - 12) / 2, (w - 8) / 2, (h - 12) / 2, tsl::Color(0x3, 0x7, 0x9, 0xF));

            std::string sample = isCinema ? L("Sinema Altyazısı", "Cinema Subtitle") : L("Özel Renkli Kutu", "Custom Color Box");
            u32 fs = 18;
            if (g_config.overlayFontScale == "small")       fs = 14;
            else if (g_config.overlayFontScale == "medium") fs = 18;
            else if (g_config.overlayFontScale == "large")  fs = 22;

            const s32 padW = (g_config.overlayBoxPad == "compact") ? 14 : (g_config.overlayBoxPad == "large" ? 38 : 26);
            const s32 padH = (g_config.overlayBoxPad == "compact") ? 10 : (g_config.overlayBoxPad == "large" ? 26 : 18);
            auto dims = r->getTextDimensions(sample, false, fs);
            // Çift dilli gösterim: orijinal metin üstte, biraz küçük ve soluk
            const std::string orig = g_config.overlayDual ? L("Orijinal Metin", "Original Text") : std::string();
            const u32 ofs = static_cast<u32>(BoxLayout::origFontFor(static_cast<int>(fs)));
            const s32 origW = orig.empty() ? 0 : r->getTextDimensions(orig, false, ofs).first;
            const s32 origH = orig.empty() ? 0 : static_cast<s32>(ofs) + 5;
            s32 bw = std::min(w - 22, std::max(dims.first, origW) + padW);
            s32 bh = std::min(h - 18, static_cast<s32>(fs) + origH + padH);
            s32 bx = x + (w - bw) / 2;
            s32 by = y + (h - bh) / 2;

            const u8 opA = opacityPercentToAlpha4(g_config.overlayOpacity);
            const bool autoTxt = (g_config.overlayTextColor == "auto");
            tsl::Color txtCol = autoTxt
                ? (g_config.overlayBoxColor == "white" && !isCinema
                    ? tsl::Color(0x0, 0x0, 0x0, 0xF)
                    : tsl::Color(0xF, 0xF, 0xF, 0xF))
                : getOverlayTextColor(g_config);
            tsl::Color bgCol = getOverlayBoxColor(g_config);

            if (isCinema) {
                r->drawRoundedRect(static_cast<float>(bx), static_cast<float>(by),
                                   static_cast<float>(bw), static_cast<float>(bh), 6.0f,
                                   tsl::Color(0x0, 0x1, 0x1, opA));
                bgCol = tsl::Color(0x0, 0x1, 0x1, opA);
            } else {
                r->drawRect(bx, by, bw, bh, getOverlayBoxColor(g_config));
                r->drawEmptyRect(bx, by, bw, bh, getOverlayBorderColor(g_config));
            }
            s32 tx = bx + std::max(6, (bw - dims.first) / 2);
            const s32 top = by + (bh - static_cast<s32>(fs) - origH) / 2;
            if (!orig.empty()) {
                r->drawString(orig, false, bx + std::max(6, (bw - origW) / 2), r->getVerticalCenterBaseline(top, static_cast<s32>(ofs), ofs),
                              ofs, dimTextColor(txtCol, bgCol), bw - 10);
            }
            r->drawString(sample, false, tx, r->getVerticalCenterBaseline(top + origH, static_cast<s32>(fs), fs), fs, txtCol, bw - 10);
        });
        list->addItem(preview, 84);

        m_styleItem = new IconListItem(MenuIcon::Mode, L("Kutu Stili", "Box Style"));
        m_styleItem->setClickListener([this](u64 keys) -> bool {
            static const std::vector<std::string> vals = {"cinema", "classic"};
            int dir = 0;
            if (keys & (HidNpadButton_A | HidNpadButton_Right)) dir = 1;
            else if (keys & HidNpadButton_Left) dir = -1;
            if (dir != 0) {
                size_t idx = 0;
                for (size_t i = 0; i < vals.size(); ++i) {
                    if (vals[i] == g_config.overlayStyle) { idx = i; break; }
                }
                idx = (idx + vals.size() + dir) % vals.size();
                g_config.overlayStyle = vals[idx];
                ConfigManager::save(g_config);
                refreshValues();
                return true;
            }
            return false;
        });
        list->addItem(m_styleItem);

        m_boxColorItem = new IconListItem(MenuIcon::Appearance, L("Kutu Rengi", "Box Color"));
        m_boxColorItem->setClickListener([this](u64 keys) -> bool {
            static const std::vector<std::string> vals = {"black", "navy", "slate", "purple", "green", "white"};
            int dir = 0;
            if (keys & (HidNpadButton_A | HidNpadButton_Right)) dir = 1;
            else if (keys & HidNpadButton_Left) dir = -1;
            if (dir != 0) {
                g_config.overlayStyle = "classic";
                size_t idx = 0;
                for (size_t i = 0; i < vals.size(); ++i) {
                    if (vals[i] == g_config.overlayBoxColor) { idx = i; break; }
                }
                idx = (idx + vals.size() + dir) % vals.size();
                g_config.overlayBoxColor = vals[idx];
                ConfigManager::save(g_config);
                refreshValues();
                return true;
            }
            return false;
        });
        list->addItem(m_boxColorItem);

        m_textColorItem = new IconListItem(MenuIcon::UiLang, L("Yazı Rengi", "Text Color"));
        m_textColorItem->setClickListener([this](u64 keys) -> bool {
            static const std::vector<std::string> vals = {"auto", "white", "yellow", "cyan", "green", "black"};
            int dir = 0;
            if (keys & (HidNpadButton_A | HidNpadButton_Right)) dir = 1;
            else if (keys & HidNpadButton_Left) dir = -1;
            if (dir != 0) {
                size_t idx = 0;
                for (size_t i = 0; i < vals.size(); ++i) {
                    if (vals[i] == g_config.overlayTextColor) { idx = i; break; }
                }
                idx = (idx + vals.size() + dir) % vals.size();
                g_config.overlayTextColor = vals[idx];
                ConfigManager::save(g_config);
                refreshValues();
                return true;
            }
            return false;
        });
        list->addItem(m_textColorItem);

        m_opacityItem = new IconListItem(MenuIcon::Appearance, L("Saydamlık", "Opacity"));
        m_opacityItem->setClickListener([this](u64 keys) -> bool {
            static const std::vector<int> vals = {50, 70, 85, 100};
            int dir = 0;
            if (keys & (HidNpadButton_A | HidNpadButton_Right)) dir = 1;
            else if (keys & HidNpadButton_Left) dir = -1;
            if (dir != 0) {
                size_t idx = 2;
                int bestDiff = 999;
                for (size_t i = 0; i < vals.size(); ++i) {
                    int d = std::abs(vals[i] - g_config.overlayOpacity);
                    if (d < bestDiff) { bestDiff = d; idx = i; }
                }
                idx = (idx + vals.size() + dir) % vals.size();
                g_config.overlayOpacity = vals[idx];
                ConfigManager::save(g_config);
                refreshValues();
                return true;
            }
            return false;
        });
        list->addItem(m_opacityItem);

        m_fontItem = new IconListItem(MenuIcon::UiLang, L("Yazı Boyutu", "Font Size"));
        m_fontItem->setClickListener([this](u64 keys) -> bool {
            static const std::vector<std::string> vals = {"auto", "small", "medium", "large"};
            int dir = 0;
            if (keys & (HidNpadButton_A | HidNpadButton_Right)) dir = 1;
            else if (keys & HidNpadButton_Left) dir = -1;
            if (dir != 0) {
                size_t idx = 0;
                for (size_t i = 0; i < vals.size(); ++i) {
                    if (vals[i] == g_config.overlayFontScale) { idx = i; break; }
                }
                idx = (idx + vals.size() + dir) % vals.size();
                g_config.overlayFontScale = vals[idx];
                ConfigManager::save(g_config);
                refreshValues();
                return true;
            }
            return false;
        });
        list->addItem(m_fontItem);

        m_boxPadItem = new IconListItem(MenuIcon::Area, L("Kutu Boyutu", "Box Size"));
        m_boxPadItem->setClickListener([this](u64 keys) -> bool {
            static const std::vector<std::string> vals = {"compact", "normal", "large"};
            int dir = 0;
            if (keys & (HidNpadButton_A | HidNpadButton_Right)) dir = 1;
            else if (keys & HidNpadButton_Left) dir = -1;
            if (dir != 0) {
                size_t idx = 1;
                for (size_t i = 0; i < vals.size(); ++i) {
                    if (vals[i] == g_config.overlayBoxPad) { idx = i; break; }
                }
                idx = (idx + vals.size() + dir) % vals.size();
                g_config.overlayBoxPad = vals[idx];
                ConfigManager::save(g_config);
                refreshValues();
                return true;
            }
            return false;
        });
        list->addItem(m_boxPadItem);

        // Dil öğrenenler için: orijinal metin üstte, çeviri altta
        m_dualItem = new IconListItem(MenuIcon::Translate, L("Orijinal Metin", "Original Text"));
        m_dualItem->setClickListener([this](u64 keys) -> bool {
            if (!(keys & (HidNpadButton_A | HidNpadButton_Left | HidNpadButton_Right))) return false;
            g_config.overlayDual = !g_config.overlayDual;
            ConfigManager::save(g_config);
            refreshValues();
            return true;
        });
        list->addItem(m_dualItem);

        refreshValues();
        frame->setContent(list);
        return frame;
    }
};

class TranslateModeGui : public tsl::Gui {
    IconListItem* m_fullItem = nullptr;
    IconListItem* m_regionItem = nullptr;
    IconListItem* m_classicItem = nullptr;

    void refreshChecks() {
        if (m_fullItem)    m_fullItem->setValue(g_config.translateMode == "fullscreen" ? "\uE14B" : "");
        if (m_regionItem)  m_regionItem->setValue(g_config.translateMode == "region" ? (L("\uE14B Düzenle", "\uE14B Edit")) : "");
        if (m_classicItem) m_classicItem->setValue(g_config.translateMode == "classic" ? "\uE14B" : "");
    }

public:
    tsl::elm::Element* createUI() override {
        auto* frame = new BrandedOverlayFrame(L("Ekran Alanı", "Screen Area"));
        auto* list  = new tsl::elm::List();

        // Seçili Alan'a basınca doğrudan alan çizim ekranı açılır
        m_regionItem = new IconListItem(MenuIcon::Area, L("Seçili Alan", "Selected Area"));
        m_regionItem->setClickListener([](u64 keys) {
            if (keys & HidNpadButton_A) {
                openRegionSelector();
                return true;
            }
            return false;
        });
        list->addItem(m_regionItem);

        m_fullItem = new IconListItem(MenuIcon::FullScreen, L("Tam Ekran", "Full Screen"));
        m_fullItem->setClickListener([this](u64 keys) {
            if (keys & HidNpadButton_A) {
                g_config.translateMode = "fullscreen";
                ConfigManager::save(g_config);
                refreshChecks();
                tsl::goBack();
                return true;
            }
            return false;
        });
        list->addItem(m_fullItem);

        m_classicItem = new IconListItem(MenuIcon::ClassicList, L("Klasik Liste", "Classic List"));
        m_classicItem->setClickListener([this](u64 keys) {
            if (keys & HidNpadButton_A) {
                g_config.translateMode = "classic";
                ConfigManager::save(g_config);
                refreshChecks();
                tsl::goBack();
                return true;
            }
            return false;
        });
        list->addItem(m_classicItem);

        // Kısa insan dili rehber kartı
        list->addItem(new tsl::elm::CustomDrawer([](tsl::gfx::Renderer* r, s32 x, s32 y, s32 w, s32 h) {
            const s32 by = y + 8;
            const s32 bh = h - 12;
            r->drawRoundedRect(static_cast<float>(x), static_cast<float>(by),
                               static_cast<float>(w), static_cast<float>(bh), 8.0f,
                               tsl::Color(0x1, 0x2, 0x3, 0xC));
            r->drawEmptyRect(x, by, w, bh, tsl::Color(0x0, 0x8, 0xA, 0xB));
            s32 ty = by + 20;
            r->drawString(L("Seçili Alan: Kendi bölgeni çiz", "Selected Area: Draw your own region"),
                          false, x + 12, ty, 13, tsl::Color(0xD, 0xE, 0xF, 0xF), w - 24);
            ty += 20;
            r->drawString(L("Tam Ekran: Menüler, envanter, tabelalar", "Full Screen: Menus, inventory, signs"),
                          false, x + 12, ty, 13, tsl::Color(0xD, 0xE, 0xF, 0xF), w - 24);
            ty += 20;
            r->drawString(L("Klasik Liste: 6 MB RAM / düşük bellek", "Classic List: 6 MB RAM / low memory"),
                          false, x + 12, ty, 13, tsl::Color(0xA, 0xC, 0xD, 0xF), w - 24);
        }), 84);

        refreshChecks();
        frame->setContent(list);
        return frame;
    }

    void update() override {
        if (tsl::gfx::Renderer::get().isFullscreenMode()) {
            tsl::gfx::Renderer::get().requestFullscreenMode(false);
        }
        refreshChecks();
    }
};

static void openCloudApiMenu();
static void swapToMainMenu();

// ═══════════════════════════════════════════════════════════════════════════
// İLK AÇILIŞ & AĞDA BUL SİHİRBAZI (Bölüm 3.2)
// ═══════════════════════════════════════════════════════════════════════════
class ConnectWizardGui : public tsl::Gui {
    struct ScanState {
        std::atomic<bool> cancel{false};
        std::atomic<bool> busy{false};
        std::atomic<bool> done{false};
        std::mutex        mtx;
        std::vector<BridgeClient::BridgeInfo> devices;
        std::string       errTR;
        std::string       errEN;
    };

    BrandedOverlayFrame* m_frame            = nullptr;
    ScanState*           m_scan             = nullptr;
    Thread               m_thread{};
    bool                 m_threadOpen       = false;
    bool                 m_inScanStep       = false;
    bool                 m_swapToMain       = true;
    bool                 m_resultsApplied   = false;
    bool                 m_pendingStartScan = false;
    bool                 m_needsRebuild     = false;
    int                  m_animTick         = 0;
    std::string          m_switchIp;
    std::vector<BridgeClient::BridgeInfo> m_devices;
    std::string          m_errText;

    void joinWorker(bool cancelFirst) {
        if (m_threadOpen && m_scan) {
            if (cancelFirst) m_scan->cancel.store(true, std::memory_order_release);
            threadWaitForExit(&m_thread);
            threadClose(&m_thread);
            m_threadOpen = false;
        }
    }

    static void scanThread(void* arg) {
        auto* s = static_cast<ScanState*>(arg);
        HttpClient::setCancelFlag(&s->cancel);
        std::vector<BridgeClient::BridgeInfo> found;
        std::string eTR, eEN;
        BridgeClient::discoverAll(found, eTR, eEN, 1400);
        HttpClient::setCancelFlag(nullptr);
        if (!s->cancel.load(std::memory_order_acquire)) {
            std::lock_guard<std::mutex> lk(s->mtx);
            s->devices = std::move(found);
            s->errTR   = std::move(eTR);
            s->errEN   = std::move(eEN);
            s->done.store(true, std::memory_order_release);
        }
        s->busy.store(false, std::memory_order_release);
    }

    void startScan(bool initial = false) {
        if (!m_scan) m_scan = new ScanState();
        joinWorker(true);
        m_devices.clear();
        m_errText.clear();
        m_resultsApplied = false;
        m_scan->cancel.store(false, std::memory_order_release);
        m_scan->done.store(false, std::memory_order_release);
        m_scan->busy.store(true, std::memory_order_release);
        {
            std::lock_guard<std::mutex> lk(m_scan->mtx);
            m_scan->devices.clear();
            m_scan->errTR.clear();
            m_scan->errEN.clear();
        }
        uint32_t sip = 0, smask = 0;
        m_switchIp = BridgeClient::getLocalIpv4(sip, smask) ? BridgeClient::ipToString(sip) : "";

        Result rc = threadCreate(&m_thread, scanThread, m_scan, nullptr, 0x10000, 0x3B, -2);
        if (R_SUCCEEDED(rc) && R_SUCCEEDED(threadStart(&m_thread))) {
            m_threadOpen = true;
        } else {
            if (R_SUCCEEDED(rc)) threadClose(&m_thread);
            m_scan->busy.store(false, std::memory_order_release);
            m_scan->done.store(true, std::memory_order_release);
        }
        buildUi(initial);
    }

    void selectDevice(const BridgeClient::BridgeInfo& dev) {
        g_config.bridgeUrl     = dev.url;
        g_config.bridgeEnabled = true;
        g_config.setupDone     = true;
        ConfigManager::save(g_config);
        recordBridgeOnline(dev.name.empty() ? BridgeClient::shortHostLabel(dev.url) : dev.name, dev.ocr, dev.tr);
        if (m_swapToMain) swapToMainMenu();
        else tsl::goBack();
    }

    void buildUi(bool initial = false) {
        if (!m_frame) return;
        auto* list = new tsl::elm::List();

        if (!m_inScanStep) {
            m_frame->setTitle(L("Bağlan", "Connect"));
            m_frame->m_extraFooter = "\uE0E0 " + L("Seç", "Select");

            list->addItem(new tsl::elm::CustomDrawer([](tsl::gfx::Renderer* r, s32 x, s32 y, s32 w, s32 h) {
                r->drawString(L("Nasıl çevirmek istersin?", "How do you want to translate?"),
                              false, x + 8, y + 26, 18, tsl::Color(0x0, 0xF, 0xE, 0xF), w - 16);
                r->drawString(L("İstediğin zaman Bağlantı menüsünden değiştirebilirsin.",
                                "You can switch anytime from the Connection menu."),
                              false, x + 8, y + 48, 12, tsl::Color(0xA, 0xC, 0xD, 0xF), w - 16);
            }), 60);

            auto* bridgeBtn = new IconListItem(MenuIcon::Api, L("PC / Telefon ile", "With PC / Phone"), L("Önerilen", "Recommended"));
            bridgeBtn->setClickListener([this](u64 keys) {
                if (keys & HidNpadButton_A) {
                    m_inScanStep       = true;
                    m_pendingStartScan = true;
                    return true;
                }
                return false;
            });
            list->addItem(bridgeBtn);

            auto* cloudBtn = new IconListItem(MenuIcon::Ocr, L("Sadece Switch (Bulut)", "Switch Only (Cloud)"), L("API key gerekir", "API key needed"));
            cloudBtn->setClickListener([this](u64 keys) {
                if (keys & HidNpadButton_A) {
                    g_config.bridgeEnabled = false;
                    g_config.setupDone     = true;
                    ConfigManager::save(g_config);
                    if (m_swapToMain) swapToMainMenu();
                    else tsl::goBack();
                    return true;
                }
                return false;
            });
            list->addItem(cloudBtn);

            list->addItem(new tsl::elm::CustomDrawer([](tsl::gfx::Renderer* r, s32 x, s32 y, s32 w, s32 h) {
                const s32 by = y + 10;
                const s32 bh = h - 14;
                r->drawRoundedRect(static_cast<float>(x), static_cast<float>(by),
                                   static_cast<float>(w), static_cast<float>(bh), 8.0f,
                                   tsl::Color(0x1, 0x2, 0x3, 0xC));
                r->drawEmptyRect(x, by, w, bh, tsl::Color(0x0, 0x9, 0xB, 0xB));
                r->drawString(L("PC Köprü: Hızlı (<100 ms), ücretsiz, API key gerekmez.",
                                "PC / Phone: Fast, free, no API key needed."),
                              false, x + 12, by + 24, 13, tsl::Color(0x6, 0xF, 0xD, 0xF), w - 24);
                r->drawString(L("Bulut: Sadece Switch üzerinden çalışır (Vision / DeepL).",
                                "Cloud: Runs directly on Switch (Vision / DeepL)."),
                              false, x + 12, by + 48, 13, tsl::Color(0xC, 0xD, 0xE, 0xF), w - 24);
            }), 78);
        } else {
            m_frame->setTitle(L("Ağda Bul", "Find on Network"));
            m_frame->m_extraFooter = "\uE0E3 " + L("Tekrar Ara", "Scan Again");

            // 3 adımlı canlı ilerleme kartı
            list->addItem(new tsl::elm::CustomDrawer([this](tsl::gfx::Renderer* r, s32 x, s32 y, s32 w, s32 h) {
                const s32 by = y + 6;
                const s32 bh = h - 10;
                const bool scanning = (m_scan && m_scan->busy.load(std::memory_order_acquire));
                const bool haveWifi = !m_switchIp.empty();
                const bool foundAny = !m_devices.empty();

                r->drawRoundedRect(static_cast<float>(x), static_cast<float>(by),
                                   static_cast<float>(w), static_cast<float>(bh), 8.0f,
                                   tsl::Color(0x1, 0x2, 0x3, 0xD));
                tsl::Color border = foundAny ? tsl::Color(0x2, 0xE, 0x7, 0xE)
                                  : (!scanning && !foundAny ? tsl::Color(0xF, 0x5, 0x4, 0xD)
                                                            : tsl::Color(0x0, 0xB, 0xD, 0xC));
                r->drawEmptyRect(x, by, w, bh, border);

                // Adım 1: Switch Wi-Fi
                std::string s1 = haveWifi
                    ? (L("1 ✓ Switch Wi-Fi: ", "1 ✓ Switch Wi-Fi: ") + m_switchIp)
                    : L("1 ✕ Switch Wi-Fi bağlı değil", "1 ✕ Switch Wi-Fi not connected");
                r->drawString(s1, false, x + 12, by + 22, 14,
                              haveWifi ? tsl::Color(0x3, 0xF, 0x8, 0xF) : tsl::Color(0xF, 0x5, 0x5, 0xF), w - 24);

                // Adım 2: PC/Tel uygulaması
                std::string s2 = foundAny
                    ? L("2 ✓ PC / Telefon uygulaması aktif", "2 ✓ PC / Phone app active")
                    : L("2 ◌ PC / Telefon uygulamasını aç", "2 ◌ Open PC / Phone Bridge app");
                r->drawString(s2, false, x + 12, by + 44, 14,
                              foundAny ? tsl::Color(0x3, 0xF, 0x8, 0xF) : tsl::Color(0xD, 0xE, 0xF, 0xF), w - 24);

                // Adım 3: Tarama / Sonuç
                if (scanning) {
                    r->drawString(L("3 ◌ Ağda aranıyor...", "3 ◌ Scanning network..."),
                                  false, x + 12, by + 66, 14, tsl::Color(0x0, 0xF, 0xF, 0xF), w - 24);
                    // Hareketli ilerleme çubuğu
                    const s32 barX = x + 12;
                    const s32 barY = by + 76;
                    const s32 barW = w - 24;
                    r->drawRoundedRect(static_cast<float>(barX), static_cast<float>(barY),
                                       static_cast<float>(barW), 6.0f, 3.0f, tsl::Color(0x2, 0x3, 0x4, 0xF));
                    const s32 segW = std::max(40, barW / 3);
                    const s32 pos  = (m_animTick * 6) % std::max(1, barW - segW);
                    r->drawRoundedRect(static_cast<float>(barX + pos), static_cast<float>(barY),
                                       static_cast<float>(segW), 6.0f, 3.0f, tsl::Color(0x0, 0xE, 0xF, 0xF));
                } else if (foundAny) {
                    std::string s3 = L("3 ✓ Bulundu — bağlanmak için seç:", "3 ✓ Found — select to connect:");
                    r->drawString(s3, false, x + 12, by + 68, 14, tsl::Color(0x3, 0xF, 0x8, 0xF), w - 24);
                } else {
                    std::string s3 = m_errText.empty()
                        ? L("3 ✕ Cihaz bulunamadı — aynı Wi-Fi'de mi?", "3 ✕ No device found — same Wi-Fi?")
                        : ("3 ✕ " + m_errText);
                    r->drawString(s3, false, x + 12, by + 68, 13, tsl::Color(0xF, 0x6, 0x5, 0xF), w - 24);
                }
            }), 96);

            // Bulunan tüm cihazları listele (birden fazla cihaz desteği)
            for (size_t i = 0; i < m_devices.size(); ++i) {
                const auto dev = m_devices[i];
                std::string label = dev.name.empty() ? BridgeClient::shortHostLabel(dev.url) : dev.name;
                std::string sub   = BridgeClient::shortHostLabel(dev.url);
                auto* item = new IconListItem(MenuIcon::Api, label, sub);
                item->setClickListener([this, dev](u64 keys) {
                    if (keys & HidNpadButton_A) {
                        selectDevice(dev);
                        return true;
                    }
                    return false;
                });
                list->addItem(item);
            }

            if (!m_scan || !m_scan->busy.load(std::memory_order_acquire)) {
                auto* retryItem = new IconListItem(MenuIcon::Update, L("Tekrar Ara", "Scan Again"));
                retryItem->setClickListener([this](u64 keys) {
                    if (keys & HidNpadButton_A) {
                        m_pendingStartScan = true;
                        return true;
                    }
                    return false;
                });
                list->addItem(retryItem);

                if (m_swapToMain) {
                    auto* skipItem = new IconListItem(MenuIcon::Ocr, L("Şimdilik Bulut Moduna Geç", "Use Cloud Mode Instead"));
                    skipItem->setClickListener([](u64 keys) {
                        if (keys & HidNpadButton_A) {
                            g_config.bridgeEnabled = false;
                            g_config.setupDone     = true;
                            ConfigManager::save(g_config);
                            swapToMainMenu();
                            return true;
                        }
                        return false;
                    });
                    list->addItem(skipItem);
                }
            }
        }

        if (!initial) this->removeFocus();
        m_frame->setContent(list);
        if (!initial) this->restoreFocus();
    }

public:
    explicit ConnectWizardGui(bool startOnScan = false, bool swapToMainOnDone = true)
        : m_inScanStep(startOnScan), m_swapToMain(swapToMainOnDone) {}

    ~ConnectWizardGui() override {
        joinWorker(true);
        delete m_scan;
        m_scan = nullptr;
    }

    tsl::elm::Element* createUI() override {
        m_scan  = new ScanState();
        m_frame = new BrandedOverlayFrame(L("Bağlan", "Connect"), "\uE0E0 " + L("Seç", "Select"));
        if (m_inScanStep) {
            startScan(true);
        } else {
            buildUi(true);
        }
        return m_frame;
    }

    void update() override {
        ++m_animTick;
        if (m_pendingStartScan) {
            m_pendingStartScan = false;
            m_needsRebuild     = false;
            startScan(false);
            return;
        }
        if (m_needsRebuild) {
            m_needsRebuild = false;
            buildUi(false);
            return;
        }
        if (m_inScanStep && m_scan && m_scan->done.load(std::memory_order_acquire) && !m_resultsApplied) {
            m_resultsApplied = true;
            {
                std::lock_guard<std::mutex> lk(m_scan->mtx);
                m_devices = m_scan->devices;
                m_errText = L(m_scan->errTR, m_scan->errEN);
            }
            buildUi(false);
        }
    }

    bool handleInput(u64 keysDown, u64,
                     const HidTouchState&,
                     HidAnalogStickState, HidAnalogStickState) override {
        if (m_inScanStep && (keysDown & HidNpadButton_Y)) {
            if (!m_scan || !m_scan->busy.load(std::memory_order_acquire)) {
                m_pendingStartScan = true;
            }
            return true;
        }
        if (m_inScanStep && m_swapToMain && (keysDown & HidNpadButton_B)) {
            joinWorker(true);
            m_inScanStep   = false;
            m_needsRebuild = true;
            return true;
        }
        return false;
    }
};

// ═══════════════════════════════════════════════════════════════════════════
// BAĞLANTI MENÜSÜ (Bölüm 3.3 — PC Köprü ve Bulut bölümleri net ayrılır)
// ═══════════════════════════════════════════════════════════════════════════
class BridgeMenuGui : public tsl::Gui {
    struct SharedState {
        std::atomic<bool> cancel{false};
        std::atomic<bool> busy{false};
        std::mutex        mtx;
        std::string       statusTR;
        std::string       statusEN;
        bool              statusOk = false;
        std::string       foundUrl;
        std::string       foundName;
        std::string       foundOcr;
        std::string       foundTr;
    };

    BrandedOverlayFrame* m_frame        = nullptr;
    SharedState*         m_shared       = nullptr;
    Thread               m_thread{};
    bool                 m_threadOpen   = false;
    IconListItem*        m_toggleItem   = nullptr;
    IconListItem*        m_discoverItem = nullptr;
    IconListItem*        m_testItem     = nullptr;
    IconListItem*        m_forgetItem   = nullptr;
    IconListItem*        m_ocrItem      = nullptr;
    IconListItem*        m_transItem    = nullptr;
    std::string          m_cachedStatus;
    bool                 m_cachedStatusOk = false;
    std::string          m_switchIp;
    bool                 m_builtBridgeMode = false;
    bool                 m_builtHasUrl     = false;

    void joinWorker(bool cancelFirst) {
        if (m_threadOpen && m_shared) {
            if (cancelFirst) m_shared->cancel.store(true, std::memory_order_release);
            threadWaitForExit(&m_thread);
            threadClose(&m_thread);
            m_threadOpen = false;
        }
    }

    static void pingThread(void* arg) {
        auto* s = static_cast<SharedState*>(arg);
        std::string url;
        {
            std::lock_guard<std::mutex> lk(s->mtx);
            url = s->foundUrl;
        }
        HttpClient::setCancelFlag(&s->cancel);
        BridgeClient::BridgeInfo info;
        bool ok = !url.empty() && BridgeClient::ping(url, info);
        if (!ok && !s->cancel.load(std::memory_order_acquire)) {
            BridgeClient::BridgeInfo found;
            if (BridgeClient::discover(found, 1400) && !found.url.empty()) {
                ok = BridgeClient::ping(found.url, info);
                if (ok) {
                    std::lock_guard<std::mutex> lk(s->mtx);
                    s->foundUrl = found.url;
                }
            } else if (url.empty()) {
                info.errorTR = found.errorTR;
                info.errorEN = found.errorEN;
            }
        }
        HttpClient::setCancelFlag(nullptr);
        if (!s->cancel.load(std::memory_order_acquire)) {
            std::lock_guard<std::mutex> lk(s->mtx);
            s->statusOk = ok;
            if (ok) {
                std::string label = info.name.empty() ? BridgeClient::shortHostLabel(info.url) : info.name;
                s->foundName = label;
                s->foundOcr  = info.ocr;
                s->foundTr   = info.tr;
                s->statusTR  = "Bağlı: " + label;
                s->statusEN  = "Connected: " + label;
            } else {
                s->statusTR = info.errorTR;
                s->statusEN = info.errorEN;
            }
        }
        s->busy.store(false, std::memory_order_release);
    }

    void startAsync(ThreadFunc fn, const std::string& busyTR, const std::string& busyEN) {
        if (!m_shared) m_shared = new SharedState();
        if (m_shared->busy.load(std::memory_order_acquire)) return;
        joinWorker(true);
        m_shared->cancel.store(false, std::memory_order_release);
        m_shared->busy.store(true, std::memory_order_release);
        {
            std::lock_guard<std::mutex> lk(m_shared->mtx);
            m_shared->statusTR  = busyTR;
            m_shared->statusEN  = busyEN;
            m_shared->statusOk  = false;
            m_shared->foundUrl  = g_config.bridgeUrl;
            m_shared->foundName.clear();
            m_shared->foundOcr.clear();
            m_shared->foundTr.clear();
        }
        Result rc = threadCreate(&m_thread, fn, m_shared, nullptr, 0x10000, 0x3B, -2);
        if (R_SUCCEEDED(rc) && R_SUCCEEDED(threadStart(&m_thread))) {
            m_threadOpen = true;
        } else {
            if (R_SUCCEEDED(rc)) threadClose(&m_thread);
            m_shared->busy.store(false, std::memory_order_release);
        }
    }

    void buildList(bool initial = false) {
        if (!m_frame) return;
        m_builtBridgeMode = g_config.bridgeEnabled;
        m_builtHasUrl     = !g_config.bridgeUrl.empty();
        m_discoverItem = nullptr;
        m_testItem     = nullptr;
        m_forgetItem   = nullptr;
        m_ocrItem      = nullptr;
        m_transItem    = nullptr;

        auto* list = new tsl::elm::List();

        // 1) Kaynak (PC / Telefon ↔ Bulut) — tıklama içinde değil update()'te güvenle yenile!
        m_toggleItem = new IconListItem(MenuIcon::Mode, L("Kaynak", "Source"));
        m_toggleItem->setClickListener([](u64 keys) {
            if (keys & (HidNpadButton_A | HidNpadButton_Left | HidNpadButton_Right)) {
                g_config.bridgeEnabled = !g_config.bridgeEnabled;
                g_config.setupDone     = true;
                ConfigManager::save(g_config);
                return true;
            }
            return false;
        });
        list->addItem(m_toggleItem);

        if (g_config.bridgeEnabled) {
            m_discoverItem = new IconListItem(MenuIcon::Api, L("Cihaz Bul", "Find Device"));
            m_discoverItem->setClickListener([](u64 keys) {
                if (keys & HidNpadButton_A) {
                    tsl::changeTo<ConnectWizardGui>(true, false);
                    return true;
                }
                return false;
            });
            list->addItem(m_discoverItem);

            m_testItem = new IconListItem(MenuIcon::Key, L("Bağlantıyı Test Et", "Test Connection"));
            m_testItem->setClickListener([this](u64 keys) {
                if (keys & HidNpadButton_A) {
                    startAsync(pingThread, "Test ediliyor...", "Testing...");
                    return true;
                }
                return false;
            });
            list->addItem(m_testItem);

            // Sade 2 satırlı durum kartı (IP karmaşası yok; PC veya Telefon açıldığında otomatik bağlanır)
            list->addItem(new tsl::elm::CustomDrawer([this](tsl::gfx::Renderer* r, s32 x, s32 y, s32 w, s32 h) {
                const s32 by = y + 8;
                const s32 bh = h - 12;
                const int st = g_bridgeConnState.load(std::memory_order_acquire);
                const std::string dev = getBridgeDeviceDisplay();

                r->drawRoundedRect(static_cast<float>(x), static_cast<float>(by),
                                   static_cast<float>(w), static_cast<float>(bh), 8.0f,
                                   tsl::Color(0x1, 0x2, 0x3, 0xC));
                tsl::Color bCol = (st > 0) ? tsl::Color(0x2, 0xE, 0x7, 0xD)
                                : ((st < 0 || dev.empty()) ? tsl::Color(0xF, 0x5, 0x4, 0xB)
                                                           : tsl::Color(0x0, 0x9, 0xB, 0xB));
                r->drawEmptyRect(x, by, w, bh, bCol);

                tsl::Color dotCol = (st > 0) ? tsl::Color(0x2, 0xF, 0x7, 0xF)
                                  : ((st < 0 || dev.empty()) ? tsl::Color(0xF, 0x5, 0x4, 0xF)
                                                             : tsl::Color(0xF, 0xC, 0x2, 0xF));
                r->drawRoundedRect(static_cast<float>(x + 12), static_cast<float>(by + 15), 7.0f, 7.0f, 3.5f, dotCol);

                std::string line1 = !m_cachedStatus.empty()
                    ? m_cachedStatus
                    : (dev.empty()
                        ? L("Cihaz kurulu değil — 'Cihaz Bul'a bas", "No device paired — press Find Device")
                        : (dev + (st > 0 ? L(" · Bağlı", " · Connected") : L(" · Hazır", " · Ready"))));
                r->drawString(line1, false, x + 25, by + 23, 14, tsl::Color(0xF, 0xF, 0xF, 0xF), w - 36);

                std::string line2 = L("PC veya Telefon uygulaması açıldığında otomatik bağlanır.",
                                      "Auto-connects to whichever PC or Phone app is running.");
                r->drawString(line2, false, x + 12, by + 48, 12, tsl::Color(0x9, 0xB, 0xC, 0xF), w - 24);
            }), 74);
        } else {
            // Yalnızca Bulut modunda görünür (Köprü karmaşası yok!)
            list->addItem(new tsl::elm::CategoryHeader(L("BULUT API", "Cloud API")));

            m_ocrItem = new IconListItem(MenuIcon::Ocr, "OCR API");
            m_ocrItem->setClickListener([this](u64 keys) {
                if (keys & (HidNpadButton_A | HidNpadButton_Left | HidNpadButton_Right)) {
                    g_config.ocrApi = (g_config.ocrApi == OcrApi::GoogleVision) ? OcrApi::OcrSpace : OcrApi::GoogleVision;
                    ConfigManager::save(g_config);
                    refreshValues();
                    return true;
                }
                return false;
            });
            list->addItem(m_ocrItem);

            m_transItem = new IconListItem(MenuIcon::Translate, L("Çeviri API", "Translate API"));
            m_transItem->setClickListener([this](u64 keys) {
                static const std::vector<TranslateApi> vals = {TranslateApi::MyMemory, TranslateApi::DeepL, TranslateApi::GoogleCloud};
                int dir = 0;
                if (keys & (HidNpadButton_A | HidNpadButton_Right)) dir = 1;
                else if (keys & HidNpadButton_Left) dir = -1;
                if (dir != 0) {
                    size_t idx = 0;
                    for (size_t i = 0; i < vals.size(); ++i) {
                        if (vals[i] == g_config.translateApi) { idx = i; break; }
                    }
                    idx = (idx + vals.size() + dir) % vals.size();
                    g_config.translateApi = vals[idx];
                    ConfigManager::save(g_config);
                    refreshValues();
                    return true;
                }
                return false;
            });
            list->addItem(m_transItem);
        }

        // Köprü açıkken de görünür: uygulamalardan anahtar göndermek için bu ekrandaki kod gerekir
        auto* keysItem = new IconListItem(MenuIcon::Key, L("API Anahtarları", "API Keys"));
        keysItem->setClickListener([](u64 keys) {
            if (keys & HidNpadButton_A) {
                tsl::changeTo<ApiKeysGui>();
                return true;
            }
            return false;
        });
        list->addItem(keysItem);

        refreshValues();
        if (!initial) this->removeFocus();
        m_frame->setContent(list);
        if (!initial) this->restoreFocus();
    }

    void refreshValues() {
        if (m_toggleItem) {
            m_toggleItem->setValue(g_config.bridgeEnabled
                ? L("PC / Telefon", "PC / Phone")
                : L("Bulut", "Cloud"));
        }
        if (m_discoverItem) {
            m_discoverItem->setValue("");
        }
        if (m_ocrItem) {
            m_ocrItem->setValue(g_config.ocrApi == OcrApi::GoogleVision ? "Google Vision" : "OCR.space");
        }
        if (m_transItem) {
            m_transItem->setValue(g_config.translateApi == TranslateApi::DeepL ? "DeepL"
                : (g_config.translateApi == TranslateApi::GoogleCloud ? "Google Cloud" : "MyMemory"));
        }
        if (m_shared) {
            std::string found, fName, fOcr, fTr, st;
            bool ok = false;
            bool finished = !m_shared->busy.load(std::memory_order_acquire);
            {
                std::lock_guard<std::mutex> lk(m_shared->mtx);
                st = L(m_shared->statusTR, m_shared->statusEN);
                ok = m_shared->statusOk;
                if (ok && finished) {
                    fName = m_shared->foundName;
                    fOcr  = m_shared->foundOcr;
                    fTr   = m_shared->foundTr;
                    if (!m_shared->foundUrl.empty() &&
                        (!g_config.bridgeEnabled || m_shared->foundUrl != g_config.bridgeUrl)) {
                        found = m_shared->foundUrl;
                    }
                }
            }
            if (!found.empty()) {
                g_config.bridgeUrl     = found;
                g_config.bridgeEnabled = true;
                ConfigManager::save(g_config);
            }
            if (finished && !st.empty()) {
                if (ok) recordBridgeOnline(fName, fOcr, fTr);
                else if (m_cachedStatus != st) recordBridgeOffline();
            }
            if (!st.empty()) {
                m_cachedStatus   = st;
                m_cachedStatusOk = ok;
            }
        }
    }

public:
    ~BridgeMenuGui() override {
        joinWorker(true);
        delete m_shared;
        m_shared = nullptr;
    }

    tsl::elm::Element* createUI() override {
        m_shared = new SharedState();
        m_frame  = new BrandedOverlayFrame(L("Çeviri Kaynağı", "Translate Source"), "\uE0E0 " + L("Seç", "Select"));
        uint32_t sip = 0, smask = 0;
        if (BridgeClient::getLocalIpv4(sip, smask)) {
            m_switchIp = BridgeClient::ipToString(sip);
        }
        buildList(true);
        return m_frame;
    }

    void update() override {
        if (m_builtBridgeMode != g_config.bridgeEnabled || m_builtHasUrl != !g_config.bridgeUrl.empty()) {
            buildList(false);
            return;
        }
        refreshValues();
    }
};

class ApiMenuGui : public tsl::Gui {
    IconListItem* m_ocrItem    = nullptr;
    IconListItem* m_transItem  = nullptr;

    void refreshValues() {
        if (m_ocrItem) {
            m_ocrItem->setValue(g_config.ocrApi == OcrApi::GoogleVision ? "Google Vision" : "OCR.space");
        }
        if (m_transItem) {
            m_transItem->setValue(g_config.translateApi == TranslateApi::DeepL ? "DeepL"
                : (g_config.translateApi == TranslateApi::GoogleCloud ? "Google Cloud" : "MyMemory"));
        }
    }

public:
    tsl::elm::Element* createUI() override {
        auto* frame = new BrandedOverlayFrame(L("Bulut API", "Cloud API"), "\uE0EB " + L("Değiştir", "Change"));
        auto* list  = new tsl::elm::List();

        // 1) OCR API
        m_ocrItem = new IconListItem(MenuIcon::Ocr, "OCR API");
        m_ocrItem->setClickListener([this](u64 keys) {
            if (keys & (HidNpadButton_A | HidNpadButton_Left | HidNpadButton_Right)) {
                g_config.ocrApi = (g_config.ocrApi == OcrApi::GoogleVision) ? OcrApi::OcrSpace : OcrApi::GoogleVision;
                ConfigManager::save(g_config);
                refreshValues();
                return true;
            }
            return false;
        });
        list->addItem(m_ocrItem);

        // 2) Çeviri API
        m_transItem = new IconListItem(MenuIcon::Translate, L("Çeviri API", "Translate API"));
        m_transItem->setClickListener([this](u64 keys) {
            static const std::vector<TranslateApi> vals = {TranslateApi::MyMemory, TranslateApi::DeepL, TranslateApi::GoogleCloud};
            int dir = 0;
            if (keys & (HidNpadButton_A | HidNpadButton_Right)) dir = 1;
            else if (keys & HidNpadButton_Left) dir = -1;
            if (dir != 0) {
                size_t idx = 0;
                for (size_t i = 0; i < vals.size(); ++i) {
                    if (vals[i] == g_config.translateApi) { idx = i; break; }
                }
                idx = (idx + vals.size() + dir) % vals.size();
                g_config.translateApi = vals[idx];
                ConfigManager::save(g_config);
                refreshValues();
                return true;
            }
            return false;
        });
        list->addItem(m_transItem);

        // 3) API Anahtarları (Canlı Test + Sayaç Panosu)
        auto* keysItem = new IconListItem(MenuIcon::Key, L("API Anahtarları", "API Keys"));
        keysItem->setClickListener([](u64 keys) {
            if (keys & HidNpadButton_A) {
                tsl::changeTo<ApiKeysGui>();
                return true;
            }
            return false;
        });
        list->addItem(keysItem);

        refreshValues();
        frame->setContent(list);
        return frame;
    }

    void update() override {
        refreshValues();
    }
};

static void openCloudApiMenu() {
    tsl::changeTo<ApiMenuGui>();
}

// ═══════════════════════════════════════════════════════════════════════════
// ÖZEL KISAYOL KAYIT EKRANI & KISAYOL SEÇİM MENÜSÜ
// ═══════════════════════════════════════════════════════════════════════════
class CustomHotkeyCaptureGui : public tsl::Gui {
    bool m_waitInitialRelease = true;
    u64  m_lastMask = 0;
    u64  m_peakMask = 0;
    int  m_holdFrames = 0;
    bool m_uhConflict = false;
    u64  m_uhMask = 0;

    static constexpr int CONFIRM_FRAMES = 28; // ~0.46 sn basılı tutunca kaydet

public:
    CustomHotkeyCaptureGui() {
        m_uhMask = getUltraHandComboMask();
    }

    tsl::elm::Element* createUI() override {
        auto* frame = new BrandedOverlayFrame(L("Özel Kısayol", "Custom Hotkey"), "", true);
        auto* drawer = new tsl::elm::CustomDrawer([this](tsl::gfx::Renderer* r, s32 x, s32 y, s32 w, s32 h) {
            const s32 cardX = x + 18;
            const s32 cardY = y + 36;
            const s32 cardW = w - 36;
            const s32 cardH = 260;

            r->drawRoundedRect(static_cast<float>(cardX), static_cast<float>(cardY),
                               static_cast<float>(cardW), static_cast<float>(cardH), 10.0f,
                               tsl::Color(0x0, 0x1, 0x2, 0xD));
            r->drawEmptyRect(cardX, cardY, cardW, cardH,
                             m_uhConflict ? tsl::Color(0xF, 0x3, 0x3, 0xF) : tsl::Color(0x0, 0xD, 0xF, 0xD));

            std::string title = L("İstediğin 2 veya 3 tuşa aynı anda bas", "Hold any 2 or 3 buttons together");
            auto tdim = r->getTextDimensions(title, false, 16);
            r->drawString(title, false, cardX + std::max(10, (cardW - tdim.first) / 2),
                          cardY + 34, 16, tsl::Color(0xD, 0xF, 0xF, 0xF), cardW - 20);

            std::string sub = L("Onaylamak için ~0.5 sn basılı tut", "Hold for ~0.5s to save");
            auto sdim = r->getTextDimensions(sub, false, 14);
            r->drawString(sub, false, cardX + std::max(10, (cardW - sdim.first) / 2),
                          cardY + 58, 14, tsl::Color(0x8, 0xB, 0xC, 0xF), cardW - 20);

            // Anlık basılan tuşların büyük görünümü
            std::string liveTxt = (m_lastMask != 0)
                ? formatButtonMask(m_lastMask, false)
                : L("Tuş bekleniyor...", "Waiting for buttons...");
            const u32 liveFs = (m_lastMask != 0) ? 26 : 18;
            auto ldim = r->getTextDimensions(liveTxt, false, liveFs);
            tsl::Color liveCol = m_uhConflict ? tsl::Color(0xF, 0x4, 0x4, 0xF)
                               : (countButtonBits(m_lastMask) >= 2 ? tsl::Color(0x0, 0xF, 0xE, 0xF)
                                                                   : tsl::Color(0xA, 0xB, 0xC, 0xE));
            r->drawString(liveTxt, false, cardX + std::max(10, (cardW - ldim.first) / 2),
                          cardY + 132, liveFs, liveCol, cardW - 20);

            // İlerleme çubuğu
            const s32 barX = cardX + 26;
            const s32 barY = cardY + 168;
            const s32 barW = cardW - 52;
            const s32 barH = 12;
            r->drawRect(barX, barY, barW, barH, tsl::Color(0x2, 0x3, 0x4, 0xD));
            r->drawEmptyRect(barX, barY, barW, barH, tsl::Color(0x4, 0x6, 0x7, 0xD));
            if (m_holdFrames > 0 && !m_uhConflict) {
                s32 fillW = (barW * std::min(m_holdFrames, CONFIRM_FRAMES)) / CONFIRM_FRAMES;
                r->drawRect(barX, barY, fillW, barH, tsl::Color(0x0, 0xF, 0xE, 0xF));
            }

            // Uyarı veya ipucu
            std::string note;
            tsl::Color noteCol(0x9, 0xB, 0xC, 0xE);
            if (m_uhConflict) {
                note = L("UltraHand açma kısayolu ile çakışıyor!", "Conflicts with UltraHand combo!");
                noteCol = tsl::Color(0xF, 0x4, 0x4, 0xF);
            } else if (countButtonBits(m_lastMask) == 1) {
                note = L("En az 2 tuş seçmelisin (tek tuş oyunu bozar)", "Select at least 2 buttons");
                noteCol = tsl::Color(0xF, 0xC, 0x2, 0xF);
            } else {
                note = L("İptal için tek başına [B]'ye basıp bırak", "Tap [B] alone to cancel");
            }
            auto ndim = r->getTextDimensions(note, false, 14);
            r->drawString(note, false, cardX + std::max(10, (cardW - ndim.first) / 2),
                          cardY + 216, 14, noteCol, cardW - 20);
        });
        frame->setContent(drawer);
        return frame;
    }

    bool handleInput(u64, u64 keysHeld, const HidTouchState&,
                     HidAnalogStickState, HidAnalogStickState) override {
        const u64 cur = keysHeld & VALID_HOTKEY_BUTTONS;

        if (m_waitInitialRelease) {
            if (cur == 0) m_waitInitialRelease = false;
            return true;
        }

        if (cur == 0) {
            // Sadece B tuşuna basılıp bırakıldıysa iptal et (ZL+B gibi kombinasyonları bozmaz!)
            if (m_peakMask == HidNpadButton_B) {
                tsl::goBack();
                return true;
            }
            m_lastMask = 0;
            m_peakMask = 0;
            m_holdFrames = 0;
            m_uhConflict = false;
            return true;
        }

        m_peakMask |= cur;
        const int cnt = countButtonBits(cur);
        m_uhConflict = (m_uhMask != 0 && cur == m_uhMask);

        if (cnt >= 2 && !m_uhConflict) {
            if (cur == m_lastMask) {
                m_holdFrames++;
                if (m_holdFrames >= CONFIRM_FRAMES) {
                    g_config.quickHotkey = encodeCustomHotkey(cur);
                    ConfigManager::save(g_config);
                    syncQuickHotkeyMask();
                    tsl::goBack();
                    return true;
                }
            } else {
                m_lastMask = cur;
                m_holdFrames = 1;
            }
        } else {
            m_lastMask = cur;
            m_holdFrames = 0;
        }
        return true;
    }
};

class HotkeySelectGui : public tsl::Gui {
    IconListItem* m_customItem = nullptr;
    std::vector<std::pair<std::string, IconListItem*>> m_presetItems;

    void refreshChecks() {
        const bool isCustom = (g_config.quickHotkey.rfind("custom:", 0) == 0);
        if (m_customItem) {
            m_customItem->setValue(isCustom
                ? (getQuickHotkeyLabel(g_config.quickHotkey) + "  \uE14B")
                : L("Kaydet", "Record"));
        }
        for (auto& kv : m_presetItems) {
            kv.second->setValue((!isCustom && g_config.quickHotkey == kv.first) ? "\uE14B" : "");
        }
    }

public:
    tsl::elm::Element* createUI() override {
        auto* frame = new BrandedOverlayFrame(L("Kısayol", "Hotkey"));
        auto* list  = new tsl::elm::List();

        m_customItem = new IconListItem(MenuIcon::CustomKey, L("Özel Kısayol Belirle", "Record Custom Hotkey"));
        m_customItem->setClickListener([](u64 keys) {
            if (keys & HidNpadButton_A) {
                tsl::changeTo<CustomHotkeyCaptureGui>();
                return true;
            }
            return false;
        });
        list->addItem(m_customItem);

        list->addItem(new tsl::elm::CategoryHeader(L("Hazır Kısayollar", "Preset Hotkeys")));

        static const std::vector<std::string> presets = {
            "l3_r3", "l_r_y", "zl_zr_y", "l_r_minus", "zl_dup", "l_r", "l_zr", "zl_zr"
        };
        m_presetItems.clear();
        for (const auto& id : presets) {
            auto* item = new IconListItem(MenuIcon::Hotkey, getQuickHotkeyLabel(id));
            item->setClickListener([this, id](u64 keys) {
                if (keys & HidNpadButton_A) {
                    g_config.quickHotkey = id;
                    ConfigManager::save(g_config);
                    syncQuickHotkeyMask();
                    refreshChecks();
                    tsl::goBack();
                    return true;
                }
                return false;
            });
            m_presetItems.push_back({id, item});
            list->addItem(item);
        }

        refreshChecks();
        frame->setContent(list);
        return frame;
    }

    void update() override {
        refreshChecks();
    }
};

// ═══════════════════════════════════════════════════════════════════════════
// GITHUB GÜNCELLEME KONTROLÜ VE KURULUMU (OVL + NRO)
// ═══════════════════════════════════════════════════════════════════════════
class UpdateGui : public tsl::Gui {
    enum class State : int {
        Checking = 0,
        UpToDate = 1,
        UpdateAvailable = 2,
        Error = 3,
        Installing = 4,
        Installed = 5
    };

    struct SharedUpdate {
        std::atomic<bool> cancel{false};
        std::atomic<int>  state{static_cast<int>(State::Checking)};
        std::atomic<int>  stage{0};       // 1=İndiriliyor, 2=Kuruluyor
        std::atomic<int>  progress{0};
        std::atomic<bool> workerDone{false};
        std::mutex        mtx;
        Updater::ReleaseInfo   release;
        Updater::InstallResult installRes;
    };

    SharedUpdate* m_shared = nullptr;
    Thread        m_thread{};
    bool          m_threadOpen = false;
    int           m_spinFrame = 0;

    static void checkThreadFunc(void* arg) {
        auto* s = static_cast<SharedUpdate*>(arg);
        HttpClient::setCancelFlag(&s->cancel);
        Updater::ReleaseInfo info = Updater::checkLatestRelease();
        HttpClient::setCancelFlag(nullptr);
        if (!s->cancel.load(std::memory_order_acquire)) {
            std::lock_guard<std::mutex> lk(s->mtx);
            s->release = std::move(info);
            if (!s->release.ok) {
                s->state.store(static_cast<int>(State::Error), std::memory_order_release);
            } else if (s->release.hasUpdate) {
                s->state.store(static_cast<int>(State::UpdateAvailable), std::memory_order_release);
            } else {
                s->state.store(static_cast<int>(State::UpToDate), std::memory_order_release);
            }
        }
        s->workerDone.store(true, std::memory_order_release);
    }

    static void installThreadFunc(void* arg) {
        auto* s = static_cast<SharedUpdate*>(arg);
        Updater::ReleaseInfo copy;
        {
            std::lock_guard<std::mutex> lk(s->mtx);
            copy = s->release;
        }
        HttpClient::setCancelFlag(&s->cancel);
        Updater::InstallResult res = Updater::downloadAndInstall(copy, &s->progress, &s->stage);
        HttpClient::setCancelFlag(nullptr);
        if (!s->cancel.load(std::memory_order_acquire)) {
            std::lock_guard<std::mutex> lk(s->mtx);
            s->installRes = std::move(res);
            s->state.store(static_cast<int>(s->installRes.ok ? State::Installed : State::Error),
                           std::memory_order_release);
            if (!s->installRes.ok) {
                s->release.errorMsgTR = s->installRes.errorMsgTR;
                s->release.errorMsgEN = s->installRes.errorMsgEN;
            }
        }
        s->workerDone.store(true, std::memory_order_release);
    }

    void joinWorker(bool cancelFirst) {
        if (m_threadOpen && m_shared) {
            if (cancelFirst) m_shared->cancel.store(true, std::memory_order_release);
            threadWaitForExit(&m_thread);
            threadClose(&m_thread);
            m_threadOpen = false;
        }
    }

    void startCheck() {
        joinWorker(true);
        if (!m_shared) m_shared = new SharedUpdate();
        m_shared->cancel.store(false, std::memory_order_release);
        m_shared->workerDone.store(false, std::memory_order_release);
        m_shared->progress.store(0, std::memory_order_release);
        m_shared->stage.store(0, std::memory_order_release);
        m_shared->state.store(static_cast<int>(State::Checking), std::memory_order_release);

        Result rc = threadCreate(&m_thread, checkThreadFunc, m_shared, nullptr, 0x10000, 0x3B, -2);
        if (R_SUCCEEDED(rc) && R_SUCCEEDED(threadStart(&m_thread))) {
            m_threadOpen = true;
        } else {
            if (R_SUCCEEDED(rc)) threadClose(&m_thread);
            m_shared->state.store(static_cast<int>(State::Error), std::memory_order_release);
            m_shared->workerDone.store(true, std::memory_order_release);
        }
    }

    void startInstall() {
        joinWorker(false);
        if (!m_shared) return;
        m_shared->cancel.store(false, std::memory_order_release);
        m_shared->workerDone.store(false, std::memory_order_release);
        m_shared->progress.store(0, std::memory_order_release);
        m_shared->stage.store(1, std::memory_order_release);
        m_shared->state.store(static_cast<int>(State::Installing), std::memory_order_release);

        Result rc = threadCreate(&m_thread, installThreadFunc, m_shared, nullptr, 0x10000, 0x3B, -2);
        if (R_SUCCEEDED(rc) && R_SUCCEEDED(threadStart(&m_thread))) {
            m_threadOpen = true;
        } else {
            if (R_SUCCEEDED(rc)) threadClose(&m_thread);
            m_shared->state.store(static_cast<int>(State::Error), std::memory_order_release);
            m_shared->workerDone.store(true, std::memory_order_release);
        }
    }

public:
    ~UpdateGui() override {
        joinWorker(true);
        delete m_shared;
        m_shared = nullptr;
    }

    tsl::elm::Element* createUI() override {
        startCheck();
        auto* frame = new BrandedOverlayFrame(
            L("Güncelleme", "Update"),
            "\uE0E2 " + L("Kontrol Et", "Check"),
            true);

        auto* drawer = new tsl::elm::CustomDrawer([this](tsl::gfx::Renderer* r, s32 x, s32 y, s32 w, s32 h) {
            if (!m_shared) return;
            const State st = static_cast<State>(m_shared->state.load(std::memory_order_acquire));
            const int pct  = m_shared->progress.load(std::memory_order_acquire);
            const int stg  = m_shared->stage.load(std::memory_order_acquire);

            Updater::ReleaseInfo rel;
            Updater::InstallResult ires;
            {
                std::lock_guard<std::mutex> lk(m_shared->mtx);
                rel = m_shared->release;
                ires = m_shared->installRes;
            }

            const s32 cardX = x + 16;
            const s32 cardW = w - 32;
            s32 curY = y + 18;

            // Sürüm Bilgi Kartı
            r->drawRoundedRect(static_cast<float>(cardX), static_cast<float>(curY),
                               static_cast<float>(cardW), 88.0f, 9.0f,
                               tsl::Color(0x0, 0x1, 0x2, 0xD));
            r->drawEmptyRect(cardX, curY, cardW, 88, tsl::Color(0x0, 0xB, 0xD, 0xB));
            r->drawString("GitHub: sertay1/TranslateNX", false, cardX + 14, curY + 24, 14, tsl::Color(0x7, 0xD, 0xF, 0xF));
            r->drawString(L("Mevcut Sürüm:", "Current Version:"), false, cardX + 14, curY + 50, 16, tsl::Color(0xC, 0xD, 0xE, 0xF), cardW - 100);
            r->drawString(std::string("V") + Updater::CURRENT_VERSION, false, cardX + cardW - 76, curY + 50, 16, tsl::Color(0x0, 0xF, 0xE, 0xF));
            r->drawString(L("Son Sürüm:", "Latest Version:"), false, cardX + 14, curY + 74, 16, tsl::Color(0xC, 0xD, 0xE, 0xF), cardW - 100);
            std::string latestStr = rel.latestVersion.empty() ? "..." : ("V" + rel.latestVersion);
            tsl::Color latestCol = (st == State::UpdateAvailable) ? tsl::Color(0x3, 0xF, 0x6, 0xF) : tsl::Color(0xF, 0xF, 0xF, 0xF);
            r->drawString(latestStr, false, cardX + cardW - 76, curY + 74, 16, latestCol);
            curY += 104;

            // Durum Kartı
            const s32 stH = 260;
            tsl::Color borderCol(0x3, 0x6, 0x8, 0xC);
            if (st == State::UpdateAvailable || st == State::Installed) borderCol = tsl::Color(0x2, 0xE, 0x6, 0xF);
            else if (st == State::Error) borderCol = tsl::Color(0xF, 0x3, 0x3, 0xF);
            else if (st == State::Checking || st == State::Installing) borderCol = tsl::Color(0x0, 0xE, 0xF, 0xF);

            r->drawRoundedRect(static_cast<float>(cardX), static_cast<float>(curY),
                               static_cast<float>(cardW), static_cast<float>(stH), 9.0f,
                               tsl::Color(0x0, 0x1, 0x2, 0xC));
            r->drawEmptyRect(cardX, curY, cardW, stH, borderCol);

            if (st == State::Checking) {
                m_spinFrame = (m_spinFrame + 1) % 32;
                const int step = (m_spinFrame / 4) % 8;
                static constexpr s8 dx[8] = { 0,  8, 12,  8,  0, -8, -12, -8 };
                static constexpr s8 dy[8] = {-12, -8,  0,  8, 12,  8,   0, -8 };
                const s32 cx = cardX + cardW / 2;
                const s32 cy = curY + 86;
                for (int k = 0; k < 8; ++k) {
                    int dist = (step - k + 8) % 8;
                    u8 alpha = (dist == 0) ? 0xF : (dist == 1 ? 0xB : (dist == 2 ? 0x7 : 0x3));
                    r->drawRect(cx + dx[k] - 2, cy + dy[k] - 2, 4, 4, tsl::Color(0x0, 0xF, 0xF, alpha));
                }
                std::string msg = L("GitHub kontrol ediliyor...", "Checking GitHub...");
                auto md = r->getTextDimensions(msg, false, 17);
                r->drawString(msg, false, cardX + std::max(10, (cardW - md.first) / 2), curY + 136, 17, tsl::Color(0xE, 0xF, 0xF, 0xF), cardW - 20);
            } else if (st == State::UpToDate) {
                std::string okMsg = rel.isOlderRelease
                    ? L("Yüklü sürüm daha yeni!", "Installed version is newer!")
                    : L("Sürümünüz güncel!", "You are up to date!");
                auto md = r->getTextDimensions(okMsg, false, 20);
                r->drawString(okMsg, false, cardX + std::max(10, (cardW - md.first) / 2), curY + 76, 20, tsl::Color(0x3, 0xF, 0x6, 0xF), cardW - 20);

                std::string sub = rel.isOlderRelease
                    ? L("GitHub'da henüz daha yeni sürüm yok (eski sürüm engellendi)", "No newer GitHub release yet")
                    : L("OVL ve NRO'yu yeniden kurmak için [A]'ya bas", "[A] Reinstall");
                auto sd = r->getTextDimensions(sub, false, 14);
                r->drawString(sub, false, cardX + std::max(10, (cardW - sd.first) / 2), curY + 124, 14, tsl::Color(0xA, 0xC, 0xD, 0xF), cardW - 20);

                std::string cfgSafe = L("config.ini ve API anahtarların korunur.", "Your settings and API keys are kept.");
                auto cd = r->getTextDimensions(cfgSafe, false, 13);
                r->drawString(cfgSafe, false, cardX + std::max(10, (cardW - cd.first) / 2), curY + 154, 13, tsl::Color(0x7, 0xA, 0xB, 0xE), cardW - 20);
            } else if (st == State::UpdateAvailable) {
                std::string ttl = L("Yeni güncelleme hazır!", "New update available!");
                r->drawString(ttl, false, cardX + 16, curY + 34, 19, tsl::Color(0x3, 0xF, 0x6, 0xF), cardW - 32);

                // Kısa sürüm notları (en fazla 6 satır)
                s32 ny = curY + 62;
                if (!rel.releaseNotes.empty()) {
                    auto lines = tsl::wrapText(rel.releaseNotes, static_cast<float>(cardW - 32), "word", false, "", 0.0f, 14);
                    int shown = 0;
                    for (const auto& ln : lines) {
                        if (shown >= 6) break;
                        r->drawString(ln, false, cardX + 16, ny, 14, tsl::Color(0xC, 0xD, 0xE, 0xF), cardW - 32);
                        ny += 19;
                        ++shown;
                    }
                } else {
                    r->drawString(L("OVL ve NRO otomatik güncellenecek.", "OVL & NRO will be updated automatically."),
                                  false, cardX + 16, ny, 14, tsl::Color(0xC, 0xD, 0xE, 0xF), cardW - 32);
                }

                // Alt yeşil "Güncelle" buton şeridi
                const s32 btnX = cardX + 18;
                const s32 btnY = curY + stH - 54;
                const s32 btnW = cardW - 36;
                const s32 btnH = 38;
                r->drawRoundedRect(static_cast<float>(btnX), static_cast<float>(btnY),
                                   static_cast<float>(btnW), static_cast<float>(btnH), 8.0f,
                                   tsl::Color(0x0, 0x5, 0x3, 0xE));
                r->drawEmptyRect(btnX, btnY, btnW, btnH, tsl::Color(0x3, 0xF, 0x6, 0xF));
                std::string btnTxt = L("[A] Güncelle (OVL + NRO)", "[A] Update Now");
                auto bd = r->getTextDimensions(btnTxt, false, 16);
                r->drawString(btnTxt, false, btnX + std::max(8, (btnW - bd.first) / 2),
                              r->getVerticalCenterBaseline(btnY, btnH, 16), 16, tsl::Color(0xF, 0xF, 0xF, 0xF));
            } else if (st == State::Installing) {
                std::string sTxt = (stg == 2)
                    ? L("OVL & NRO kuruluyor...", "Installing OVL & NRO...")
                    : L("Güncelleme paketi indiriliyor...", "Downloading update package...");
                auto sd = r->getTextDimensions(sTxt, false, 17);
                r->drawString(sTxt, false, cardX + std::max(10, (cardW - sd.first) / 2), curY + 76, 17, tsl::Color(0xE, 0xF, 0xF, 0xF), cardW - 20);

                const s32 barX = cardX + 24;
                const s32 barY = curY + 114;
                const s32 barW = cardW - 48;
                const s32 barH = 16;
                r->drawRect(barX, barY, barW, barH, tsl::Color(0x2, 0x3, 0x4, 0xD));
                r->drawEmptyRect(barX, barY, barW, barH, tsl::Color(0x0, 0xD, 0xF, 0xE));
                s32 fillW = (barW * std::clamp(pct, 0, 100)) / 100;
                r->drawRect(barX, barY, fillW, barH, tsl::Color(0x0, 0xF, 0xE, 0xF));

                std::string pctStr = std::to_string(std::clamp(pct, 0, 100)) + "%";
                auto pd = r->getTextDimensions(pctStr, false, 18);
                r->drawString(pctStr, false, cardX + std::max(10, (cardW - pd.first) / 2), curY + 158, 18, tsl::Color(0x0, 0xF, 0xE, 0xF));

                std::string warn = L("Cihazı kapatmayın — config.ini korunuyor", "Do not power off — Your settings and API keys are kept.");
                auto wd = r->getTextDimensions(warn, false, 13);
                r->drawString(warn, false, cardX + std::max(10, (cardW - wd.first) / 2), curY + 206, 13, tsl::Color(0x9, 0xB, 0xC, 0xE), cardW - 20);
            } else if (st == State::Installed) {
                std::string done = L("Güncelleme tamamlandı!", "Update completed!");
                auto dd = r->getTextDimensions(done, false, 20);
                r->drawString(done, false, cardX + std::max(10, (cardW - dd.first) / 2), curY + 64, 20, tsl::Color(0x3, 0xF, 0x6, 0xF), cardW - 20);

                std::string what;
                if (ires.updatedOvl && ires.updatedNro) what = L("Güncellendi: translatenx.ovl + TranslateNX.nro", "Updated: translatenx.ovl + TranslateNX.nro");
                else if (ires.updatedOvl)               what = L("Güncellendi: translatenx.ovl", "Updated: translatenx.ovl");
                else                                    what = L("Güncellendi: TranslateNX.nro", "Updated: TranslateNX.nro");
                auto wd = r->getTextDimensions(what, false, 14);
                r->drawString(what, false, cardX + std::max(10, (cardW - wd.first) / 2), curY + 104, 14, tsl::Color(0xE, 0xF, 0xF, 0xF), cardW - 20);

                std::string restart = L("Yeni sürümü uygulamak için [A] ile kapatıp yeniden aç", "[A] Close & reopen");
                auto rd = r->getTextDimensions(restart, false, 14);
                r->drawString(restart, false, cardX + std::max(10, (cardW - rd.first) / 2), curY + 154, 14, tsl::Color(0x0, 0xF, 0xE, 0xF), cardW - 20);
            } else {
                std::string errTitle = L("Güncelleme Hatası", "Update Error");
                r->drawString(errTitle, false, cardX + 16, curY + 40, 18, tsl::Color(0xF, 0x4, 0x4, 0xF), cardW - 32);
                std::string errMsg = L(rel.errorMsgTR, rel.errorMsgEN);
                if (errMsg.empty()) errMsg = L("Bilinmeyen hata", "Unknown error");
                auto lines = tsl::wrapText(errMsg, static_cast<float>(cardW - 32), "word", false, "", 0.0f, 15);
                s32 ey = curY + 76;
                for (const auto& ln : lines) {
                    r->drawString(ln, false, cardX + 16, ey, 15, tsl::Color(0xF, 0xC, 0xC, 0xF), cardW - 32);
                    ey += 22;
                }
                std::string retry = L("Tekrar denemek için [X]'e bas", "[X] Retry");
                r->drawString(retry, false, cardX + 16, curY + stH - 26, 14, tsl::Color(0xA, 0xC, 0xD, 0xF), cardW - 32);
            }
        });

        frame->setContent(drawer);
        return frame;
    }

    void update() override {
        if (m_threadOpen && m_shared && m_shared->workerDone.load(std::memory_order_acquire)) {
            joinWorker(false);
        }
    }

    bool handleInput(u64 keysDown, u64, const HidTouchState&,
                     HidAnalogStickState, HidAnalogStickState) override {
        if (!m_shared) return false;
        const State st = static_cast<State>(m_shared->state.load(std::memory_order_acquire));

        if (keysDown & HidNpadButton_B) {
            if (st == State::Installing) return true; // Kurulum ortasında yanlışlıkla çıkışı engelle
            tsl::goBack();
            return true;
        }
        if (keysDown & HidNpadButton_X) {
            if (st != State::Checking && st != State::Installing) {
                startCheck();
            }
            return true;
        }
        if (keysDown & HidNpadButton_A) {
            if (st == State::UpdateAvailable) {
                startInstall();
                return true;
            }
            if (st == State::UpToDate) {
                bool isOlder = false;
                {
                    std::lock_guard<std::mutex> lk(m_shared->mtx);
                    isOlder = m_shared->release.isOlderRelease;
                }
                if (!isOlder) {
                    startInstall();
                }
                return true;
            }
            if (st == State::Installed) {
                tsl::Overlay::get()->close();
                return true;
            }
        }
        return false;
    }
};

// ═══════════════════════════════════════════════════════════════════════════
// ALTYAZI DAVRANIŞI ALT MENÜSÜ (Bölüm 3.5)
// ═══════════════════════════════════════════════════════════════════════════
class SubtitleBehaviorGui : public tsl::Gui {
    IconListItem* m_speedItem      = nullptr;
    IconListItem* m_cacheItem      = nullptr;
    IconListItem* m_clearCacheItem = nullptr;
    bool          m_justCleared    = false;

    void refreshValues() {
        if (m_speedItem) {
            m_speedItem->setValue(g_config.bridgeInstantSub
                ? L("Anlık", "Instant")
                : L("Bekle ve Çevir", "Wait & Translate"));
        }
        if (m_cacheItem) {
            m_cacheItem->setValue(g_config.translationCacheEnabled
                ? L("Açık", "On")
                : L("Kapalı", "Off"));
        }
        if (m_clearCacheItem) {
            if (m_justCleared) {
                m_clearCacheItem->setValue(L("Temizlendi!", "Cleared!"));
            } else {
                const size_t cnt = getTranslationCacheCount();
                m_clearCacheItem->setValue(std::to_string(cnt) + L(" kayıt", " entries"));
            }
        }
    }

public:
    tsl::elm::Element* createUI() override {
        auto* frame = new BrandedOverlayFrame(L("Altyazı Davranışı", "Subtitle Behavior"), "\uE0EB " + L("Değiştir", "Change"));
        auto* list  = new tsl::elm::List();

        m_speedItem = new IconListItem(MenuIcon::Live, L("Altyazı Hızı", "Subtitle Speed"));
        m_speedItem->setClickListener([this](u64 keys) {
            if (keys & (HidNpadButton_A | HidNpadButton_Left | HidNpadButton_Right)) {
                g_config.bridgeInstantSub = !g_config.bridgeInstantSub;
                ConfigManager::save(g_config);
                refreshValues();
                return true;
            }
            return false;
        });
        list->addItem(m_speedItem);

        m_cacheItem = new IconListItem(MenuIcon::Ocr, L("Çeviri Önbelleği", "Translation Cache"));
        m_cacheItem->setClickListener([this](u64 keys) {
            if (keys & (HidNpadButton_A | HidNpadButton_Left | HidNpadButton_Right)) {
                g_config.translationCacheEnabled = !g_config.translationCacheEnabled;
                ConfigManager::save(g_config);
                refreshValues();
                return true;
            }
            return false;
        });
        list->addItem(m_cacheItem);

        m_clearCacheItem = new IconListItem(MenuIcon::Update, L("Önbelleği Temizle", "Clear Cache"));
        m_clearCacheItem->setClickListener([this](u64 keys) {
            if (keys & HidNpadButton_A) {
                clearTranslationCache();
                m_justCleared = true;
                refreshValues();
                return true;
            }
            return false;
        });
        list->addItem(m_clearCacheItem);

        list->addItem(new tsl::elm::CustomDrawer([](tsl::gfx::Renderer* r, s32 x, s32 y, s32 w, s32 h) {
            const s32 by = y + 8;
            const s32 bh = h - 12;
            r->drawRoundedRect(static_cast<float>(x), static_cast<float>(by),
                               static_cast<float>(w), static_cast<float>(bh), 8.0f,
                               tsl::Color(0x1, 0x2, 0x3, 0xC));
            r->drawEmptyRect(x, by, w, bh, tsl::Color(0x0, 0x8, 0xA, 0xB));
            r->drawString(L("Anlık: Metin belirir belirmez çevir (0 ms).",
                            "Instant: Translate as soon as text appears."),
                          false, x + 12, by + 22, 13, tsl::Color(0x6, 0xF, 0xF, 0xF), w - 24);
            r->drawString(L("Bekle ve Çevir: Daktilo efekti bitince çevir (önerilen).",
                            "Wait & Translate: Wait until the text is complete (recommended)."),
                          false, x + 12, by + 44, 13, tsl::Color(0xD, 0xE, 0xF, 0xF), w - 24);
            r->drawString(L("Özel İsimleri Koru: PC / Telefon uygulamasından ayarlanır.",
                            "Names to keep untranslated are set in the PC / Phone app."),
                          false, x + 12, by + 68, 12, tsl::Color(0x9, 0xB, 0xC, 0xF), w - 24);
        }), 92);

        refreshValues();
        frame->setContent(list);
        return frame;
    }

    void update() override {
        refreshValues();
    }
};

static std::string uiFlag(const std::string& code) {
    return code == "ZH-TW" ? "" : code;
}

static void setUiLanguage(const std::string& code) {
    g_config.uiLang = code;
    ConfigManager::save(g_config);
    reloadConfigFromDisk();
}

// Arayüz dili listesi (her dil kendi adıyla)
class UiLanguageGui : public tsl::Gui {
public:
    tsl::elm::Element* createUI() override {
        auto* frame = new BrandedOverlayFrame(L("Arayüz Dili", "UI Language"));
        auto* list  = new tsl::elm::List();
        const auto add = [&](const I18n::Language& lang) {
            const std::string code = lang.code;
            auto* item = new IconListItem(MenuIcon::UiLang, lang.name, g_config.uiLang == code ? "\uE14B" : "");
            item->setFlag(uiFlag(code));
            item->setClickListener([code](u64 keys) -> bool {
                if (!(keys & HidNpadButton_A)) return false;
                setUiLanguage(code);
                tsl::goBack();
                return true;
            });
            list->addItem(item);
        };
        for (const auto& l : I18n::kLanguages) add(l);
        list->jumpToItem("", "\uE14B"); // imleç seçili dilde başlar
        frame->setContent(list);
        return frame;
    }
};

class SettingsGui : public tsl::Gui {
    BrandedOverlayFrame* m_frame = nullptr;
    IconListItem* m_appearanceItem = nullptr;
    IconListItem* m_hotkeyItem = nullptr;
    IconListItem* m_dstItem = nullptr;
    IconListItem* m_uiLangItem = nullptr;
    IconListItem* m_updateItem = nullptr;
    std::string m_lastLang;

    void refreshValues() {
        if (m_appearanceItem) m_appearanceItem->setValue(getOverlayStyleLabel(g_config.overlayStyle));
        if (m_hotkeyItem)     m_hotkeyItem->setValue(getQuickHotkeyLabel(g_config.quickHotkey));
        if (m_dstItem) {
            m_dstItem->setValue(getLanguageName(g_config.dstLang));
            m_dstItem->setFlag(g_config.dstLang);
        }
        if (m_uiLangItem) {
            m_uiLangItem->setValue(I18n::nativeName(g_config.uiLang));
            m_uiLangItem->setFlag(uiFlag(g_config.uiLang));
        }
        if (m_updateItem)     m_updateItem->setValue(std::string("V") + Updater::CURRENT_VERSION);
    }

    void buildList() {
        if (!m_frame) return;
        auto* list = new tsl::elm::List();

        // 1) Görünüm
        m_appearanceItem = new IconListItem(MenuIcon::Appearance, L("Görünüm", "Appearance"));
        m_appearanceItem->setClickListener([](u64 keys) {
            if (keys & HidNpadButton_A) {
                tsl::changeTo<AppearanceSettingsGui>();
                return true;
            }
            return false;
        });
        list->addItem(m_appearanceItem);

        // 2) Kısayol
        m_hotkeyItem = new IconListItem(MenuIcon::Hotkey, L("Kısayol", "Hotkey"));
        m_hotkeyItem->setClickListener([](u64 keys) {
            if (keys & HidNpadButton_A) {
                tsl::changeTo<HotkeySelectGui>();
                return true;
            }
            return false;
        });
        list->addItem(m_hotkeyItem);

        // 3) Hedef Dil (Arayüz Dilinin hemen üstünde)
        m_dstItem = new IconListItem(MenuIcon::Language, L("Hedef Dil", "Target Language"));
        m_dstItem->setFlag(g_config.dstLang);
        m_dstItem->setClickListener([](u64 keys) {
            if (keys & HidNpadButton_A) {
                tsl::changeTo<LanguageSelectGui>();
                return true;
            }
            return false;
        });
        list->addItem(m_dstItem);

        // 4) Arayüz Dili
        m_uiLangItem = new IconListItem(MenuIcon::UiLang, L("Arayüz Dili", "UI Language"));
        m_uiLangItem->setFlag(uiFlag(g_config.uiLang));
        m_uiLangItem->setClickListener([](u64 keys) {
            if (keys & HidNpadButton_A) {
                tsl::changeTo<UiLanguageGui>();
                return true;
            }
            return false;
        });
        list->addItem(m_uiLangItem);

        // 5) Güncellemeler
        m_updateItem = new IconListItem(MenuIcon::Update, L("Güncellemeler", "Updates"));
        m_updateItem->setClickListener([](u64 keys) {
            if (keys & HidNpadButton_A) {
                tsl::changeTo<UpdateGui>();
                return true;
            }
            return false;
        });
        list->addItem(m_updateItem);

        refreshValues();
        m_frame->setContent(list);
    }

public:
    tsl::elm::Element* createUI() override {
        m_frame = new BrandedOverlayFrame(L("Ayarlar", "Settings"), "\uE0EB " + L("Değiştir", "Change"));
        m_lastLang = g_config.uiLang;
        buildList();
        return m_frame;
    }

    void update() override {
        if (tsl::gfx::Renderer::get().isFullscreenMode()) {
            tsl::gfx::Renderer::get().requestFullscreenMode(false);
        }
        if (m_lastLang != g_config.uiLang) {
            m_lastLang = g_config.uiLang;
            if (m_frame) {
                m_frame->setTitle(L("Ayarlar", "Settings"));
                m_frame->m_extraFooter = "\uE0EB " + L("Değiştir", "Change");
            }
            if (m_appearanceItem) m_appearanceItem->setLabel(L("Görünüm", "Appearance"));
            if (m_hotkeyItem)     m_hotkeyItem->setLabel(L("Kısayol", "Hotkey"));
            if (m_dstItem)        m_dstItem->setLabel(L("Hedef Dil", "Target Language"));
            if (m_uiLangItem)     m_uiLangItem->setLabel(L("Arayüz Dili", "UI Language"));
            if (m_updateItem)     m_updateItem->setLabel(L("Güncellemeler", "Updates"));
        }
        refreshValues();
    }
};


// ═══════════════════════════════════════════════════════════════════════════
// YARDIM & REHBER (V2.0.0 — KART TABANLI MODERN TASARIM + DOKUNMATİK + QR KOD)
// ═══════════════════════════════════════════════════════════════════════════
struct HelpCard {
    MenuIcon icon = MenuIcon::Help;
    tsl::Color accent{0x0, 0xE, 0xF, 0xF};
    std::string title;
    std::vector<std::string> bullets;
    bool hasQr = false;
};

// https://linktr.ee/sertay için ISO/IEC 18004 Version 2-M (25x25 modül) QR kod (0 byte heap!)
static constexpr uint32_t kSupportQrRows[25] = {
    0x1FDF27Fu, 0x105D741u, 0x174185Du, 0x174C65Du, 0x1749D5Du,
    0x1059E41u, 0x1FD557Fu, 0x001FE00u, 0x0913855u, 0x1073F1Au,
    0x1D11E69u, 0x0917C31u, 0x1A7A7C2u, 0x1266A9Au, 0x1CB64DDu,
    0x0962B2Eu, 0x03F30DDu, 0x1B17B00u, 0x1B59A7Fu, 0x0B13441u,
    0x03F3B5Du, 0x078AC5Du, 0x111C35Du, 0x0B76841u, 0x18BA97Fu
};

static void drawSupportQrCode(tsl::gfx::Renderer* r, s32 x, s32 y) {
    // 25x25 modül * 4px = 100x100 px + 8px beyaz sessiz kenarlık = 116x116 px büyük, uzaktan bile net taranabilir QR!
    r->drawRoundedRect(static_cast<float>(x), static_cast<float>(y), 116.0f, 116.0f, 8.0f, tsl::Color(0xF, 0xF, 0xF, 0xF));
    r->drawEmptyRect(x, y, 116, 116, tsl::Color(0x0, 0xE, 0xF, 0xF));
    const s32 qx = x + 8;
    const s32 qy = y + 8;
    const tsl::Color dark(0x0, 0x0, 0x0, 0xF);
    for (int row = 0; row < 25; ++row) {
        const uint32_t bits = kSupportQrRows[row];
        for (int col = 0; col < 25; ++col) {
            if ((bits >> col) & 1u) {
                r->drawRect(qx + col * 4, qy + row * 4, 4, 4, dark);
            }
        }
    }
}

// 1) Instagram Vektör Logosu (24x24 px — degrade pembe/turuncu/mor kamera + beyaz mercek)
static void drawInstagramLogo(tsl::gfx::Renderer* r, s32 x, s32 y) {
    const tsl::Color pink(0xE, 0x2, 0x7, 0xF);
    const tsl::Color purple(0x9, 0x2, 0xE, 0xF);
    const tsl::Color orange(0xF, 0x9, 0x2, 0xF);
    const tsl::Color white(0xF, 0xF, 0xF, 0xF);

    r->drawRoundedRect(static_cast<float>(x), static_cast<float>(y), 24.0f, 24.0f, 6.0f, pink);
    r->drawRect(x + 2,  y + 2,  10, 6,  purple);
    r->drawRect(x + 2,  y + 16, 10, 6,  orange);
    // Beyaz kamera dış çerçevesi (16x16)
    r->drawEmptyRect(x + 4, y + 4, 16, 16, white);
    r->drawEmptyRect(x + 5, y + 5, 14, 14, white);
    // Orta kamera lens halkası (8x8)
    r->drawEmptyRect(x + 8, y + 8, 8, 8, white);
    r->drawEmptyRect(x + 9, y + 9, 6, 6, white);
    // Sağ üst flaş noktası
    r->drawRect(x + 16, y + 6, 2, 2, white);
}

// 2) YouTube Vektör Logosu (26x20 px — parlak kırmızı ekran + beyaz Play üçgeni)
static void drawYoutubeLogo(tsl::gfx::Renderer* r, s32 x, s32 y) {
    const tsl::Color ytRed(0xF, 0x1, 0x2, 0xF);
    const tsl::Color white(0xF, 0xF, 0xF, 0xF);

    r->drawRoundedRect(static_cast<float>(x), static_cast<float>(y), 26.0f, 20.0f, 5.0f, ytRed);
    // Beyaz Play üçgeni
    r->drawRect(x + 10, y + 5, 2, 10, white);
    r->drawRect(x + 12, y + 6, 2, 8,  white);
    r->drawRect(x + 14, y + 7, 2, 6,  white);
    r->drawRect(x + 16, y + 8, 2, 4,  white);
    r->drawRect(x + 18, y + 9, 1, 2,  white);
}

// 3) Discord Vektör Logosu (24x22 px — Blurple rozet + beyaz Clyde maskotu)
static void drawDiscordLogo(tsl::gfx::Renderer* r, s32 x, s32 y) {
    const tsl::Color blurple(0x5, 0x6, 0xF, 0xF);
    const tsl::Color white(0xF, 0xF, 0xF, 0xF);

    r->drawRoundedRect(static_cast<float>(x), static_cast<float>(y), 24.0f, 22.0f, 6.0f, blurple);
    // Clyde üst kulak/omuzlar
    r->drawRect(x + 5,  y + 5, 5, 2, white);
    r->drawRect(x + 14, y + 5, 5, 2, white);
    // Clyde gövde
    r->drawRect(x + 4,  y + 7, 16, 8, white);
    r->drawRect(x + 3,  y + 9, 18, 5, white);
    // Clyde alt ayak/tutacaklar
    r->drawRect(x + 4,  y + 15, 5, 2, white);
    r->drawRect(x + 15, y + 15, 5, 2, white);
    // Gözler
    r->drawRect(x + 7,  y + 10, 3, 3, blurple);
    r->drawRect(x + 14, y + 10, 3, 3, blurple);
}

// 4) TikTok Vektör Logosu (24x24 px — siyah rozet + turkuaz/pembe 3D glitch müzik notası)
static void drawTiktokLogo(tsl::gfx::Renderer* r, s32 x, s32 y) {
    const tsl::Color bg(0x1, 0x1, 0x2, 0xF);
    const tsl::Color border(0x4, 0x5, 0x6, 0xF);
    const tsl::Color cyan(0x0, 0xF, 0xE, 0xF);
    const tsl::Color magenta(0xF, 0x1, 0x5, 0xF);
    const tsl::Color white(0xF, 0xF, 0xF, 0xF);

    r->drawRoundedRect(static_cast<float>(x), static_cast<float>(y), 24.0f, 24.0f, 6.0f, bg);
    r->drawEmptyRect(x, y, 24, 24, border);

    auto drawNote = [&](s32 ox, s32 oy, const tsl::Color& col) {
        r->drawRect(x + 12 + ox, y + 4 + oy,  3, 13, col); // dikey gövde
        r->drawRect(x + 15 + ox, y + 5 + oy,  3, 3,  col); // sağ üst bayrak
        r->drawRect(x + 17 + ox, y + 7 + oy,  3, 3,  col);
        r->drawRect(x + 6 + ox,  y + 13 + oy, 7, 6,  col); // sol alt yuvarlak nota başı
    };
    drawNote(-1, -1, cyan);
    drawNote( 1,  1, magenta);
    drawNote( 0,  0, white);
    r->drawRect(x + 8, y + 15, 3, 2, bg); // nota içi boşluk
}

class StyledHelpView : public tsl::elm::Element {
    std::vector<HelpCard> m_cards;
    struct CardLayout {
        s32 y = 0;
        s32 h = 0;
        std::vector<std::vector<std::string>> wrappedBullets;
    };
    std::vector<CardLayout> m_layouts;
    bool  m_measured = false;
    float m_scrollY = 0.0f;
    float m_maxScrollY = 0.0f;
    s32   m_heroH = 96;
    s32   m_touchLastY = 0;

    void measureCards(tsl::gfx::Renderer* r) {
        (void)r;
        m_layouts.clear();
        const s32 cardW = 448 - 28; // 420 px tam panel genişliği
        const float fullTextW = static_cast<float>(cardW - 38);
        s32 curY = m_heroH + 14;

        for (const auto& card : m_cards) {
            CardLayout cl;
            cl.y = curY;
            if (card.hasQr) {
                // Büyük 116x116 QR kod + etrafına serpiştirilmiş 4 sosyal medya ikonu & kullanıcı adı
                cl.h = 176;
            } else {
                s32 bodyH = 40; // Üst başlık + ayraç
                for (const auto& b : card.bullets) {
                    auto lines = tsl::wrapText(b, fullTextW, "word", false, "", 0.0f, 15);
                    if (lines.empty()) lines.push_back(b);
                    bodyH += static_cast<s32>(lines.size()) * 20 + 5;
                    cl.wrappedBullets.push_back(std::move(lines));
                }
                cl.h = bodyH + 10;
            }
            curY += cl.h + 12;
            m_layouts.push_back(std::move(cl));
        }

        const s32 viewportH = 550; // 720 - 97 - 73
        m_maxScrollY = std::max(0.0f, static_cast<float>(curY + 8 - viewportH));
        m_measured = true;
    }

public:
    explicit StyledHelpView(std::vector<HelpCard> cards) : m_cards(std::move(cards)) {}

    void layout(u16 parentX, u16 parentY, u16 parentWidth, u16 parentHeight) override {
        this->setBoundaries(parentX, parentY, parentWidth, parentHeight);
        m_measured = false;
    }

    tsl::elm::Element* requestFocus(tsl::elm::Element*, tsl::FocusDirection) override {
        return this;
    }

    bool onTouch(tsl::elm::TouchEvent event, s32 /*currX*/, s32 currY, s32 /*prevX*/, s32 prevY, s32 /*initialX*/, s32 /*initialY*/) override {
        if (event == tsl::elm::TouchEvent::Touch) {
            m_touchLastY = currY;
            return true;
        }
        if (event == tsl::elm::TouchEvent::Scroll || event == tsl::elm::TouchEvent::Hold) {
            s32 refY = (m_touchLastY != 0) ? m_touchLastY : (prevY != 0 ? prevY : currY);
            s32 dy = currY - refY;
            if (dy != 0) {
                m_scrollY = std::clamp(m_scrollY - static_cast<float>(dy), 0.0f, m_maxScrollY);
            }
            m_touchLastY = currY;
            return true;
        }
        if (event == tsl::elm::TouchEvent::Release) {
            m_touchLastY = 0;
            return true;
        }
        return false;
    }

    void draw(tsl::gfx::Renderer* r) override {
        if (!m_measured) measureCards(r);

        const s32 rightEdge = (tsl::cfg::FramebufferWidth > 448 && ult::useRightAlignment)
            ? tsl::cfg::FramebufferWidth
            : std::min<s32>(tsl::cfg::FramebufferWidth, 448);
        const s32 leftEdge = rightEdge - 448;
        const s32 topBound = 97;
        const s32 viewH    = 550;
        const s32 baseX    = leftEdge + 14;
        const s32 cardW    = 448 - 28; // 420 px

        r->enableScissoring(leftEdge, topBound, 448, viewH);

        // 1) Üst Hero Banner Kartı (Büyük Orijinal TranslateNX Joy-Con Logosu ile)
        const s32 heroY = topBound + 10 - static_cast<s32>(m_scrollY);
        if (heroY + m_heroH > topBound && heroY < topBound + viewH) {
            r->drawRoundedRect(static_cast<float>(baseX), static_cast<float>(heroY),
                               static_cast<float>(cardW), static_cast<float>(m_heroH), 10.0f,
                               tsl::Color(0x0, 0x2, 0x3, 0xE));
            r->drawEmptyRect(baseX, heroY, cardW, m_heroH, tsl::Color(0x0, 0xE, 0xF, 0xF));
            // Alt tek renk turkuaz neon şerit
            r->drawRect(baseX + 2, heroY + m_heroH - 3, cardW - 4, 2, tsl::Color(0x0, 0xE, 0xF, 0xF));

            drawTranslateNxLogo(r, baseX + 12, heroY + 11, true);
            r->drawString("TranslateNX", false, baseX + 104, heroY + 44, 24, tsl::Color(0xF, 0xF, 0xF, 0xF));

            // Turkuaz V2.0.0 sürüm rozeti
            const std::string ver = "v" TNX_VERSION;
            auto vdim = r->getTextDimensions(ver, false, 15);
            s32 vbx = baseX + cardW - vdim.first - 24;
            s32 vby = heroY + 24;
            r->drawRoundedRect(static_cast<float>(vbx), static_cast<float>(vby),
                               static_cast<float>(vdim.first + 14), 22.0f, 5.0f,
                               tsl::Color(0x0, 0x4, 0x5, 0xF));
            r->drawEmptyRect(vbx, vby, vdim.first + 14, 22, tsl::Color(0x0, 0xF, 0xE, 0xF));
            r->drawString(ver, false, vbx + 7, r->getVerticalCenterBaseline(vby, 22, 15), 15, tsl::Color(0x0, 0xF, 0xE, 0xF));

            std::string tag = L("Nintendo Switch Oyun İçi Anlık & Canlı Çeviri",
                                "Nintendo Switch In-Game Instant & Live Translator");
            r->drawString(tag, false, baseX + 16, heroY + 80, 15, tsl::Color(0x9, 0xD, 0xE, 0xF), cardW - 28);
        }

        // 2) Renkli Bilgi Kartları
        for (size_t i = 0; i < m_cards.size() && i < m_layouts.size(); ++i) {
            const auto& card = m_cards[i];
            const auto& cl   = m_layouts[i];
            const s32 cy = topBound + 10 + cl.y - static_cast<s32>(m_scrollY);
            if (cy + cl.h < topBound || cy > topBound + viewH) continue;

            // Koyu yarı saydam kart + sol renkli vurgu şeridi
            r->drawRoundedRect(static_cast<float>(baseX), static_cast<float>(cy),
                               static_cast<float>(cardW), static_cast<float>(cl.h), 8.0f,
                               tsl::Color(0x1, 0x1, 0x2, 0xD));
            r->drawEmptyRect(baseX, cy, cardW, cl.h, tsl::Color(0x3, 0x4, 0x5, 0xC));
            r->drawRect(baseX, cy + 4, 4, cl.h - 8, card.accent);

            // Kart başlığı + ikon
            drawMenuIcon(r, card.icon, baseX + 13, cy + 10, true);
            r->drawString(card.title, false, baseX + 41, cy + 27, 19, card.accent, cardW - 50);
            r->drawRect(baseX + 12, cy + 36, cardW - 24, 1, tsl::Color(0x3, 0x4, 0x5, 0x9));

            if (card.hasQr) {
                // Ortada büyük 116x116 QR kod (linktr.ee/sertay) ve etrafına asimetrik/rastgele dizilmiş 4 sosyal medya hesabı!
                const s32 qrX = baseX + 128;
                const s32 qrY = cy + 48;
                drawSupportQrCode(r, qrX, qrY);

                // Sol Üst: Instagram Logosu + cilsertay
                drawInstagramLogo(r, baseX + 10, qrY + 10);
                r->drawString("cilsertay", false, baseX + 39, qrY + 28, 16, tsl::Color(0xF, 0xD, 0xE, 0xF));

                // Sol Alt (sağa kaydırılmış): Discord Logosu + sertay
                drawDiscordLogo(r, baseX + 22, qrY + 72);
                r->drawString("sertay", false, baseX + 52, qrY + 89, 16, tsl::Color(0xD, 0xE, 0xF, 0xF));

                // Sağ Üst (biraz aşağı ve sağa kaydırılmış): YouTube Logosu + SertAy
                drawYoutubeLogo(r, baseX + 262, qrY + 20);
                r->drawString("SertAy", false, baseX + 294, qrY + 36, 16, tsl::Color(0xF, 0xF, 0xF, 0xF));

                // Sağ Alt: TikTok Logosu + cilsertay
                drawTiktokLogo(r, baseX + 252, qrY + 78);
                r->drawString("cilsertay", false, baseX + 281, qrY + 96, 15, tsl::Color(0xC, 0xF, 0xF, 0xF));
                continue;
            }

            // Maddeler
            const s32 maxLineW = cardW - 36;
            s32 ty = cy + 56;
            for (const auto& lines : cl.wrappedBullets) {
                r->drawRect(baseX + 16, ty - 8, 4, 4, card.accent);
                for (const auto& ln : lines) {
                    r->drawString(ln, false, baseX + 26, ty, 15, tsl::Color(0xE, 0xF, 0xF, 0xF), maxLineW);
                    ty += 20;
                }
                ty += 5;
            }
        }

        r->disableScissoring();

        // İnce turkuaz kaydırma çubuğu
        if (m_maxScrollY > 0.0f) {
            float pct = m_scrollY / m_maxScrollY;
            s32 barH = std::max(28, static_cast<s32>((viewH * viewH) / (viewH + m_maxScrollY)));
            s32 barY = topBound + static_cast<s32>(pct * (viewH - barH));
            r->drawRect(leftEdge + 448 - 7, topBound + 6, 3, viewH - 12, tsl::Color(0x2, 0x3, 0x4, 0x8));
            r->drawRect(leftEdge + 448 - 7, barY, 3, barH, tsl::Color(0x0, 0xE, 0xF, 0xE));
        }
    }

    bool handleInput(u64, u64 keysHeld, const HidTouchState&, HidAnalogStickState joyL, HidAnalogStickState joyR) override {
        bool handled = false;
        if ((keysHeld & HidNpadButton_Up) || joyL.y > 10000 || joyR.y > 10000) {
            m_scrollY -= 16.0f;
            handled = true;
        } else if ((keysHeld & HidNpadButton_Down) || joyL.y < -10000 || joyR.y < -10000) {
            m_scrollY += 16.0f;
            handled = true;
        }
        m_scrollY = std::clamp(m_scrollY, 0.0f, m_maxScrollY);
        return handled;
    }
};

class HelpGui : public tsl::Gui {
public:
    tsl::elm::Element* createUI() override {
        auto* frame = new BrandedOverlayFrame(
            L("Yardım", "Help"),
            "\uE0AF\uE0B0 / " + L("Dokun: Kaydır", "Touch: Scroll"),
            true);

        std::vector<HelpCard> cards;
        const std::string hk = getQuickHotkeyLabel(g_config.quickHotkey);

        const tsl::Color red(0xF, 0x5, 0x5, 0xF), gold(0xF, 0xC, 0x2, 0xF), green(0x2, 0xF, 0x6, 0xF), sky(0x3, 0xD, 0xF, 0xF),
                         violet(0xA, 0x7, 0xF, 0xF), aqua(0x0, 0xF, 0xE, 0xF), blue(0x5, 0xB, 0xF, 0xF);
        cards.push_back({MenuIcon::Help, tsl::Color(0x4, 0xE, 0xA, 0xF), L("İletişim & Destek", "Contact & Support"), {}, true});
        cards.push_back({MenuIcon::Settings, red, L("Gereksinimler & Bellek", "Requirements & Memory"), {
            "Firmware 23.x+  |  Atmosphère 1.12.1+",
            "Ultrahand Overlay 2.5.4+  |  nx-ovlloader 2.0.3+",
            L("Zorunlu: Ultrahand > + > System > Overlay Memory = 10 MB", "Required: Ultrahand > + > System > Overlay Memory = 10 MB"),
            L("Klasik Liste modu 6 MB bellekle de çalışır.", "Classic List mode also works with 6 MB of memory.")
        }});
        cards.push_back({MenuIcon::Hotkey, gold, L("Kısayol ile Çevir", "In-Game Hotkey"), {
            Lf("Oyundayken {0} bas: ekran o an çevrilir.", "Press {0} in-game to translate the screen instantly.", hk),
            Lf("Kutular sen tekrar {0} basana kadar ekranda kalır.", "Boxes stay on screen until you press {0} again.", hk),
            L("Ekran değiştiyse aynı tuş doğrudan yeni yazıyı çevirir.", "If the screen has changed, the same press translates the new text.")
        }});
        cards.push_back({MenuIcon::Live, green, L("Canlı Çevir", "Live Translate"), {
            L("Oyun oynarken yeni yazıları kendiliğinden bulup çevirir.", "Finds and translates new text by itself while you play."),
            Lf("Canlı modda {0} duraklatır / devam ettirir.", "Press {0} in Live Mode to pause or resume.", hk),
            L("Daha önce çevrilen yazılar SD karttan anında ve ücretsiz gelir.", "Text translated before comes from the SD card, instantly and for free.")
        }});
        cards.push_back({MenuIcon::Mode, sky, L("Çeviri Modları", "Translation Modes"), {
            L("Tam Ekran: Çeviriyi tüm ekranda yazının üstüne koyar.", "Full Screen: Puts the translation over the text on the whole screen."),
            L("Seçili Alan: Yalnızca seçtiğin bölgeyi çevirir.", "Selected Area: Translates only the area you draw."),
            L("Klasik Liste: Yanda kaydırılabilir panel, az bellek kullanır.", "Classic List: A scrollable side panel that needs little memory."),
            L("Orijinal Metin: Orijinal yazıyı üstte, çevirisini altında gösterir.", "Original Text: Shows the original on top and the translation below it.")
        }});
        cards.push_back({MenuIcon::Area, violet, L("Alan Ayarlama Kontrolleri", "Area Editor Controls"), {
            L("Sol Analog / D-Pad: Taşı  |  Sağ Analog / ZL+D-Pad: Boyut", "Left Stick / D-Pad: Move  |  Right Stick / ZL+D-Pad: Resize"),
            L("Dokunmatik: Çiz  |  A: Kaydet  |  X: Sıfırla  |  B: İptal", "Touch: Draw  |  A: Save  |  X: Reset  |  B: Cancel")
        }});
        cards.push_back({MenuIcon::Live, aqua, L("Telefon / PC Bağlantısı (En Hızlı)", "Phone / PC Connection (Fastest)"), {
            L("En iyi performansı bu verir: yazı okuma ve çeviriyi telefonun ya da PC'n yapar.", "Best performance: your phone or PC reads and translates the text."),
            L("1) Telefona veya PC'ye TranslateNX'i kur ve başlat. İkisi de aynı ağda olmalı.", "1) Install and start TranslateNX on the phone or PC, on the same network."),
            L("2) Overlay'de PC / Telefon ile'yi seç; cihaz kendiliğinden bulunur.", "2) Choose With PC / Phone in the overlay; the device is found by itself."),
            L("Overlay ayarlarını bağlıyken telefondan ya da PC'den de değiştirebilirsin.", "While connected, you can also change the overlay settings on the phone or PC."),
            L("Köprü şart değil: kapalıyken Switch, kendi API anahtarlarınla çevirir.", "A Bridge is optional: without it, the Switch translates with your own API keys.")
        }});
        cards.push_back({MenuIcon::Key, blue, L("Ücretsiz API Limitleri", "Free API Limits"), {
            L("Google Vision: Ayda 1.000 ücretsiz istek (önerilen OCR).", "Google Vision: 1,000 free requests a month (recommended OCR)."),
            L("OCR.space: Günde 500 ücretsiz istek, kart gerekmez.", "OCR.space: 500 free requests a day, no card needed."),
            L("DeepL ve Google Translate: Ayda 500.000 karakter ücretsiz.", "DeepL and Google Translate: 500,000 free characters a month."),
            L("Anahtarları TranslateNX uygulamasından girebilirsin.", "Enter your keys in the TranslateNX app (hbmenu).")
        }});

        frame->setContent(new StyledHelpView(std::move(cards)));
        return frame;
    }
};

// ═══════════════════════════════════════════════════════════════════════════
// EKRAN ÜSTÜ ÇEVİRİ KUTU YERLEŞİMİ (TAM EKRAN 1280x720)
// ═══════════════════════════════════════════════════════════════════════════

struct LaidOutBox {
    s32 x = 0, y = 0, w = 0, h = 0;
    s32 origX = 0, origY = 0;
    s32 padX = 5;
    u32 fontSize = 18;
    bool centerText = false;
    bool rtl = false;           // Arapça/İbranice: satırlar sağa yaslanır
    std::vector<std::string> lines;
    u32 origFont = 0;           // çift dilli gösterim: orijinal metin çevirinin üstünde
    bool origRtl = false;
    std::vector<std::string> origLines;
};

static std::vector<LaidOutBox> buildOnScreenBoxLayout(tsl::gfx::Renderer* r,
                                                      const std::vector<OcrWord>& words,
                                                      const std::vector<std::string>& translated,
                                                      const Config& cfg) {
    std::vector<LaidOutBox> boxes;
    if (words.empty() || translated.empty()) return boxes;

    const s32 scrW = 1280;
    const s32 scrH = 720;
    const s32 padX = (cfg.overlayBoxPad == "compact") ? 3 : (cfg.overlayBoxPad == "large" ? 10 : 5);
    const s32 padY = (cfg.overlayBoxPad == "compact") ? 2 : (cfg.overlayBoxPad == "large" ? 7 : 3);

    size_t count = std::min(words.size(), translated.size());
    std::vector<BoxLayout::Item> items;
    std::vector<BoxLayout::Rect> keepClear; // çevrilmeyen yazılar: başka kutular bunları kapatmasın
    items.reserve(count);
    auto sameShortTextIgnoreCase = [](const std::string& a, const std::string& b) -> bool {
        auto trimFold = [](const std::string& s) {
            size_t lo = 0, hi = s.size();
            while (lo < hi && (s[lo] == ' ' || s[lo] == '\t' || s[lo] == '\r' || s[lo] == '\n')) ++lo;
            while (hi > lo && (s[hi - 1] == ' ' || s[hi - 1] == '\t' || s[hi - 1] == '\r' || s[hi - 1] == '\n')) --hi;
            std::string out;
            out.reserve(hi - lo);
            for (size_t k = lo; k < hi; ++k) {
                unsigned char c = static_cast<unsigned char>(s[k]);
                out += (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : static_cast<char>(c);
            }
            return out;
        };
        std::string fa = trimFold(a);
        return !fa.empty() && fa.size() <= 24 && fa == trimFold(b);
    };

    for (size_t i = 0; i < count; ++i) {
        const auto& w = words[i];
        s32 ox = std::clamp(static_cast<s32>(std::lround(w.x * scrW)), 0, scrW - 8);
        s32 oy = std::clamp(static_cast<s32>(std::lround(w.y * scrH)), 0, scrH - 8);
        s32 ow = std::clamp(static_cast<s32>(std::lround(w.w * scrW)), 16, scrW - ox);
        s32 oh = std::clamp(static_cast<s32>(std::lround(w.h * scrH)), 14, scrH - oy);
        // Çeviri orijinal kısa metinle birebir aynıysa ("Freya" -> "Freya") üstüne gereksiz siyah kutu çizme
        if (translated[i].empty() || translated[i] == " " ||
            (w.lineCount <= 1 && sameShortTextIgnoreCase(w.text, translated[i]))) {
            keepClear.push_back({ox, oy, ox + ow, oy + oh});
            continue;
        }
        BoxLayout::Item it;
        it.x = ox; it.y = oy; it.w = ow; it.h = oh;
        it.lines = std::max(1, w.lineCount);
        it.src   = i;
        it.text  = translated[i];
        if (cfg.overlayDual && w.text != translated[i]) it.orig = w.text;
        items.push_back(std::move(it));
    }
    if (items.empty()) return boxes;

    BoxLayout::Options opt;
    opt.scrW = scrW; opt.scrH = scrH;
    opt.padX = padX; opt.padY = padY;
    opt.fixedFont = (cfg.overlayFontScale == "small") ? 14 : (cfg.overlayFontScale == "medium") ? 18
                  : (cfg.overlayFontScale == "large") ? 22 : 0;

    auto measure = [&](const std::string& s, int fs) -> int {
        tsl::gfx::Renderer::RawTextScope raw;
        return r->getTextDimensions(RtlShaper::shapeLineForDisplay(s), false, static_cast<u32>(fs)).first;
    };
    auto wrap = [&](const std::string& text, int innerW, int fs) {
        const int dir = RtlShaper::isRtlText(text) ? 1 : 0;
        std::vector<std::string> out;
        size_t pos = 0;
        while (pos <= text.size()) {
            const size_t nl = text.find('\n', pos);
            const std::string seg = (nl == std::string::npos) ? text.substr(pos) : text.substr(pos, nl - pos);
            auto part = tsl::wrapText(seg, static_cast<float>(innerW), "word", false, "", 0.0f, static_cast<size_t>(fs));
            // Japonca/Çincede satır sonu noktalaması sınırı aşabilir: bir harf dar kır ki kesilmesin
            if (innerW > fs * 3 && std::any_of(part.begin(), part.end(), [&](const std::string& ln) { return measure(ln, fs) > innerW; }))
                part = tsl::wrapText(seg, static_cast<float>(innerW - fs), "word", false, "", 0.0f, static_cast<size_t>(fs));
            if (part.empty() && !seg.empty()) part.push_back(seg);
            for (auto& ln : part) out.push_back(RtlShaper::shapeLineForDisplay(ln, nullptr, dir));
            if (nl == std::string::npos) break;
            pos = nl + 1;
        }
        if (out.empty()) out.push_back(RtlShaper::shapeLineForDisplay(text, nullptr, dir));
        return out;
    };

    auto placed = BoxLayout::layout(std::move(items), opt, measure, wrap, keepClear);
    boxes.reserve(placed.size());
    for (auto& p : placed) {
        const auto& srcWord = words[p.src];
        LaidOutBox box;
        box.x = p.x; box.y = p.y; box.w = p.w; box.h = p.h;
        box.origX = p.origX; box.origY = p.origY;
        box.padX         = padX;
        box.fontSize     = static_cast<u32>(p.fontSize);
        box.centerText   = p.centerText;
        box.rtl          = RtlShaper::isRtlText(translated[p.src]);
        box.lines        = std::move(p.lines);
        box.origFont     = static_cast<u32>(p.origFont);
        box.origRtl      = RtlShaper::isRtlText(srcWord.text);
        box.origLines    = std::move(p.origLines);
        boxes.push_back(std::move(box));
    }
    return boxes;
}

static void drawOnScreenBoxes(tsl::gfx::Renderer* r, const std::vector<LaidOutBox>& boxes, const Config& cfg, int fadeStep = 4) {
    static constexpr u8 kFadeAlpha[5] = {0x0, 0x5, 0x9, 0xD, 0xF};
    const u8 fadeA = kFadeAlpha[std::clamp(fadeStep, 1, 4)];
    const u8 userAlpha = opacityPercentToAlpha4(cfg.overlayOpacity);
    const u8 effBgA = static_cast<u8>(std::max<int>(1, (static_cast<int>(userAlpha) * static_cast<int>(fadeA) + 7) / 15));
    const bool autoTxt = (cfg.overlayTextColor == "auto");
    const tsl::Color defBoxCol = getOverlayBoxColor(cfg);
    const tsl::Color defTxtCol = getOverlayTextColor(cfg);
    const tsl::Color defBrdCol = getOverlayBorderColor(cfg);

    for (const auto& box : boxes) {
        tsl::Color txtCol = autoTxt
            ? (cfg.overlayBoxColor == "white" ? tsl::Color(0x0, 0x0, 0x0, fadeA) : tsl::Color(0xF, 0xF, 0xF, fadeA))
            : tsl::Color(defTxtCol.r, defTxtCol.g, defTxtCol.b, fadeA);
        tsl::Color bgCol = defBoxCol;
        if (cfg.overlayStyle != "classic") {
            // Sinema altyazısı şeridi: kullanıcının saydamlığı + isteğe bağlı çerçeve & yazı rengi
            const u8 cinBrA = static_cast<u8>(std::min<int>(0x7, fadeA));
            bgCol = tsl::Color(0x0, 0x1, 0x1, effBgA);
            r->drawRoundedRect(static_cast<float>(box.x), static_cast<float>(box.y),
                               static_cast<float>(box.w), static_cast<float>(box.h), 6.0f, bgCol);
            if (cfg.overlayBorder) {
                r->drawEmptyRect(box.x, box.y, box.w, box.h, tsl::Color(0x6, 0x8, 0xA, cinBrA));
            }
            if (autoTxt) txtCol = tsl::Color(0xF, 0xF, 0xF, fadeA);
        } else {
            r->drawRect(box.x, box.y, box.w, box.h, tsl::Color(defBoxCol.r, defBoxCol.g, defBoxCol.b, effBgA));
            if (cfg.overlayBorder) {
                r->drawEmptyRect(box.x, box.y, box.w, box.h, defBrdCol);
            }
        }
        tsl::gfx::Renderer::RawTextScope raw; // satırlar zaten sıralı
        const s32 totalTextH = BoxLayout::textHeight(box.lines.size(), static_cast<int>(box.fontSize),
                                                     box.origLines.size(), static_cast<int>(box.origFont));
        s32 curTop = box.y + std::max(1, (box.h - totalTextH) / 2);
        auto drawBlock = [&](const std::vector<std::string>& lines, u32 fs, bool rtl, tsl::Color col) {
            const s32 lineStep = BoxLayout::lineStep(static_cast<int>(fs), lines.size());
            for (const auto& ln : lines) {
                s32 baseline = r->getVerticalCenterBaseline(curTop, lineStep, fs);
                s32 drawX = box.x + box.padX;
                if (box.centerText || rtl) {
                    s32 lw = r->getTextDimensions(ln, false, fs).first;
                    if (lw < box.w - box.padX * 2) {
                        drawX = box.centerText ? box.x + (box.w - lw) / 2 : box.x + box.w - box.padX - lw;
                    }
                }
                r->drawString(ln, false, drawX, baseline, fs, col, box.w - box.padX * 2 + 2);
                curTop += lineStep;
            }
        };
        if (!box.origLines.empty()) {
            drawBlock(box.origLines, box.origFont, box.origRtl, dimTextColor(txtCol, bgCol));
            curTop += BoxLayout::kDualGap;
        }
        drawBlock(box.lines, box.fontSize, box.rtl, txtCol);
    }
}

// ═══════════════════════════════════════════════════════════════════════════
// BÖLGE SEÇİCİ (SEÇİLİ ALAN KUTUSU — 1280x720 ETKİLEŞİMLİ KUTU)
// ═══════════════════════════════════════════════════════════════════════════
class RegionSelectElement : public tsl::elm::Element {
    float m_x = 192.0f;
    float m_y = 468.0f;
    float m_w = 896.0f;
    float m_h = 180.0f;

    bool m_dragging = false;
    s32  m_dragStartX = 0;
    s32  m_dragStartY = 0;
    int  m_frames = 0;
    bool m_translateAfterSave = true;

    void clampBox() {
        m_w = std::clamp(m_w, 64.0f, 1280.0f);
        m_h = std::clamp(m_h, 36.0f, 720.0f);
        m_x = std::clamp(m_x, 0.0f, 1280.0f - m_w);
        m_y = std::clamp(m_y, 0.0f, 720.0f - m_h);
    }

public:
    explicit RegionSelectElement(bool translateAfterSave = true)
        : m_translateAfterSave(translateAfterSave) {
        m_x = g_config.regionX * 1280.0f;
        m_y = g_config.regionY * 720.0f;
        m_w = g_config.regionW * 1280.0f;
        m_h = g_config.regionH * 720.0f;
        clampBox();
    }

    void resetToDefault() {
        m_x = 0.15f * 1280.0f;
        m_y = 0.65f * 720.0f;
        m_w = 0.70f * 1280.0f;
        m_h = 0.25f * 720.0f;
        clampBox();
    }

    void getNormalized(float& rx, float& ry, float& rw, float& rh) const {
        rx = m_x / 1280.0f;
        ry = m_y / 720.0f;
        rw = m_w / 1280.0f;
        rh = m_h / 720.0f;
    }

    void applyControlInput(u64 keysHeld, const HidAnalogStickState& joyLeft, const HidAnalogStickState& joyRight) {
        constexpr s32 deadzone = 4500;
        constexpr float stickSpeed = 11.0f;

        // Sol analog: kutuyu taşı
        if (std::abs(joyLeft.x) > deadzone) m_x += (static_cast<float>(joyLeft.x) / 32767.0f) * stickSpeed;
        if (std::abs(joyLeft.y) > deadzone) m_y -= (static_cast<float>(joyLeft.y) / 32767.0f) * stickSpeed;

        // Sağ analog: kutuyu boyutlandır
        if (std::abs(joyRight.x) > deadzone) m_w += (static_cast<float>(joyRight.x) / 32767.0f) * stickSpeed;
        if (std::abs(joyRight.y) > deadzone) m_h -= (static_cast<float>(joyRight.y) / 32767.0f) * stickSpeed;

        // D-Pad: normalde taşı, ZL basılıyken boyutlandır, R basılıyken ince ayar (2px)
        const float step = (keysHeld & HidNpadButton_R) ? 2.0f : 6.0f;
        if (keysHeld & HidNpadButton_ZL) {
            if (keysHeld & HidNpadButton_Left)  m_w -= step;
            if (keysHeld & HidNpadButton_Right) m_w += step;
            if (keysHeld & HidNpadButton_Up)    m_h -= step;
            if (keysHeld & HidNpadButton_Down)  m_h += step;
        } else {
            if (keysHeld & HidNpadButton_Left)  m_x -= step;
            if (keysHeld & HidNpadButton_Right) m_x += step;
            if (keysHeld & HidNpadButton_Up)    m_y -= step;
            if (keysHeld & HidNpadButton_Down)  m_y += step;
        }
        clampBox();
    }

    bool onTouch(tsl::elm::TouchEvent event, s32 currX, s32 currY, s32, s32, s32, s32) override {
        if (tsl::cfg::FramebufferWidth < 1280) return false;
        if (event == tsl::elm::TouchEvent::Touch) {
            m_dragging = true;
            m_dragStartX = std::clamp(currX, 0, 1280);
            m_dragStartY = std::clamp(currY, 0, 720);
            return true;
        }
        if ((event == tsl::elm::TouchEvent::Scroll || event == tsl::elm::TouchEvent::Hold) && m_dragging) {
            s32 cx = std::clamp(currX, 0, 1280);
            s32 cy = std::clamp(currY, 0, 720);
            s32 dx = std::abs(cx - m_dragStartX);
            s32 dy = std::abs(cy - m_dragStartY);
            if (dx >= 14 || dy >= 14) {
                m_x = static_cast<float>(std::min(m_dragStartX, cx));
                m_y = static_cast<float>(std::min(m_dragStartY, cy));
                m_w = static_cast<float>(std::max(64, dx));
                m_h = static_cast<float>(std::max(36, dy));
                clampBox();
            }
            return true;
        }
        if (event == tsl::elm::TouchEvent::Release) {
            m_dragging = false;
            return true;
        }
        return false;
    }

    void draw(tsl::gfx::Renderer* r) override {
        r->clearScreen();
        m_frames++;

        // Düşük RAM sebebiyle 1280x720 açılamadıysa (otomatik yeniden deneme sonrası) kullanıcıyı bilgilendir
        if (tsl::cfg::FramebufferWidth < 1280) {
            if (m_frames >= 12) {
                r->drawRect(16, 220, tsl::cfg::FramebufferWidth - 32, 160, tsl::Color(0x1, 0x0, 0x0, 0xE));
                r->drawEmptyRect(16, 220, tsl::cfg::FramebufferWidth - 32, 160, tsl::Color(0xF, 0x4, 0x4, 0xF));
                std::string warn = L("Tam ekran için Overlay Memory 10 MB olmalı! [B] Geri",
                                     "Overlay Memory must be 10 MB for Full Screen!   [B] Back");
                auto lines = tsl::wrapText(warn, static_cast<float>(tsl::cfg::FramebufferWidth - 64), "word", false, "", 0.0f, 18);
                s32 ty = 265;
                for (const auto& ln : lines) {
                    r->drawString(ln, false, 32, ty, 18, tsl::Color(0xF, 0xA, 0xA, 0xF));
                    ty += 26;
                }
            }
            return;
        }

        const s32 bx = static_cast<s32>(std::lround(m_x));
        const s32 by = static_cast<s32>(std::lround(m_y));
        const s32 bw = static_cast<s32>(std::lround(m_w));
        const s32 bh = static_cast<s32>(std::lround(m_h));

        // Kutu dışını hafifçe karart (4 dikdörtgen — kutu içi %100 şeffaf kalır!)
        const tsl::Color dimCol(0x0, 0x0, 0x0, 0x6);
        if (by > 0)              r->drawRect(0, 0, 1280, by, dimCol);
        if (by + bh < 720)       r->drawRect(0, by + bh, 1280, 720 - (by + bh), dimCol);
        if (bx > 0)              r->drawRect(0, by, bx, bh, dimCol);
        if (bx + bw < 1280)      r->drawRect(bx + bw, by, 1280 - (bx + bw), bh, dimCol);

        // Parlak 3px camgöbeği çerçeve
        const tsl::Color frameCol(0x0, 0xE, 0xF, 0xF);
        r->drawEmptyRect(bx, by, bw, bh, frameCol);
        if (bw > 4 && bh > 4) {
            r->drawEmptyRect(bx + 1, by + 1, bw - 2, bh - 2, frameCol);
            r->drawEmptyRect(bx + 2, by + 2, bw - 4, bh - 4, tsl::Color(0x0, 0xA, 0xC, 0xD));
        }

        // 4 köşede belirgin beyaz L-tutamaçları
        const tsl::Color cornerCol(0xF, 0xF, 0xF, 0xF);
        const s32 cl = std::min({20, bw / 3, bh / 3});
        const s32 ct = 4;
        // Sol üst
        r->drawRect(bx - 1, by - 1, cl, ct, cornerCol);
        r->drawRect(bx - 1, by - 1, ct, cl, cornerCol);
        // Sağ üst
        r->drawRect(bx + bw - cl + 1, by - 1, cl, ct, cornerCol);
        r->drawRect(bx + bw - ct + 1, by - 1, ct, cl, cornerCol);
        // Sol alt
        r->drawRect(bx - 1, by + bh - ct + 1, cl, ct, cornerCol);
        r->drawRect(bx - 1, by + bh - cl + 1, ct, cl, cornerCol);
        // Sağ alt
        r->drawRect(bx + bw - cl + 1, by + bh - ct + 1, cl, ct, cornerCol);
        r->drawRect(bx + bw - ct + 1, by + bh - cl + 1, ct, cl, cornerCol);

        // Kutu boyut etiketi
        char dimBuf[32];
        std::snprintf(dimBuf, sizeof(dimBuf), "%d x %d", bw, bh);
        std::string dimStr(dimBuf);
        auto dsz = r->getTextDimensions(dimStr, false, 15);
        s32 tagW = dsz.first + 16;
        s32 tagH = 24;
        s32 tagX = std::clamp(bx, 6, 1280 - tagW - 6);
        s32 tagY = (by >= 32) ? (by - tagH - 4) : (by + 6);
        r->drawRect(tagX, tagY, tagW, tagH, tsl::Color(0x0, 0x0, 0x0, 0xC));
        r->drawString(dimStr, false, tagX + 8, r->getVerticalCenterBaseline(tagY, tagH, 15), 15, tsl::Color(0x0, 0xF, 0xF, 0xF));

        // Alt/Üst kontrol çubuğu (kutuyu kapatmayacak tarafa otomatik yerleşir)
        std::string hint = m_translateAfterSave
            ? L("[Sol Analog/D-Pad] Taşı   [Sağ Analog/ZL+D-Pad] Boyut   [Dokunmatik] Çiz   [A] Kaydet & Çevir   [X] Sıfırla   [B] İptal",
                "[L-Stick/D-Pad] Move   [R-Stick/ZL+D-Pad] Resize   [Touch] Draw   [A] Save & Translate   [X] Reset   [B] Cancel")
            : L("[Sol Analog/D-Pad] Taşı   [Sağ Analog/ZL+D-Pad] Boyut   [Dokunmatik] Çiz   [A] Alanı Kaydet   [X] Sıfırla   [B] İptal",
                "[L-Stick/D-Pad] Move   [R-Stick/ZL+D-Pad] Resize   [Touch] Draw   [A] Save Area   [X] Reset   [B] Cancel");
        constexpr u32 hudFs = 16;
        auto hsz = r->getTextDimensions(hint, false, hudFs);
        s32 hudW = std::min(1264, hsz.first + 28);
        s32 hudH = 34;
        s32 hudX = (1280 - hudW) / 2;
        bool hudTop = (by + bh > 670);
        s32 hudY = hudTop ? 6 : (720 - hudH - 6);

        r->drawRect(hudX, hudY, hudW, hudH, tsl::Color(0x0, 0x0, 0x0, 0xD));
        r->drawEmptyRect(hudX, hudY, hudW, hudH, tsl::Color(0x0, 0xC, 0xE, 0xF));
        r->drawString(hint, false, hudX + std::max(10, (hudW - hsz.first) / 2),
                      r->getVerticalCenterBaseline(hudY, hudH, hudFs), hudFs, tsl::Color(0xF, 0xF, 0xF, 0xF), hudW - 16);
    }

    void layout(u16 parentX, u16 parentY, u16 parentWidth, u16 parentHeight) override {
        this->setBoundaries(parentX, parentY, parentWidth, parentHeight);
    }
};

class RegionSelectGui : public tsl::Gui {
    RegionSelectElement* m_elem = nullptr;
    int  m_frames = 0;
    bool m_retried = false;

public:
    tsl::elm::Element* createUI() override {
        m_elem = new RegionSelectElement(false);
        m_elem->setBoundaries(0, 0, 1280, 720);
        return m_elem;
    }

    void update() override {
        m_frames++;
        if (tsl::cfg::FramebufferWidth < 1280 && !m_retried && m_frames >= 4) {
            m_retried = true;
            freeTransientMemoryForFullscreen();
            tsl::gfx::Renderer::get().requestFullscreenMode(true);
        }
    }

    bool handleInput(u64 keysDown, u64 keysHeld, const HidTouchState&,
                     HidAnalogStickState joyLeft, HidAnalogStickState joyRight) override {
        if (keysDown & HidNpadButton_B) {
            tsl::gfx::Renderer::get().requestFullscreenMode(false);
            tsl::goBack();
            return true;
        }
        if (tsl::cfg::FramebufferWidth < 1280) {
            return true;
        }
        if (m_elem) {
            m_elem->applyControlInput(keysHeld, joyLeft, joyRight);
        }
        if (keysDown & HidNpadButton_X) {
            if (m_elem) m_elem->resetToDefault();
            return true;
        }
        if ((keysDown & HidNpadButton_A) && m_elem) {
            float rx, ry, rw, rh;
            m_elem->getNormalized(rx, ry, rw, rh);
            g_config.regionX = rx;
            g_config.regionY = ry;
            g_config.regionW = rw;
            g_config.regionH = rh;
            g_config.translateMode = "region";
            ConfigManager::save(g_config);

            tsl::gfx::Renderer::get().requestFullscreenMode(false);
            tsl::goBack();
            return true;
        }
        return true; // Diğer yön tuşlarının Tesla odak sistemini tetiklemesini önle
    }
};

void openRegionSelector() {
    closeLiveWorker();
    freeTransientMemoryForFullscreen();
    if (!hasEnoughRamForFullscreen()) {
        showLowMemoryWarning(false, true);
        return;
    }
    tsl::gfx::Renderer::get().requestFullscreenMode(true);
    tsl::changeTo<RegionSelectGui>();
}

// ═══════════════════════════════════════════════════════════════════════════
// OYUN İÇİ ŞEFFAF MOTOR (KISAYOL ENTEGRELİ ÇEVİRİ + AKILLI CANLI ÇEVİRİ)
// ═══════════════════════════════════════════════════════════════════════════
namespace {

constexpr u64 LiveIdleStepMs         = 60;                 // Ekran tarama aralığı (yakalama + analiz süresine EKLENİR)
constexpr u64 LiveSettleStepMs       = 35;                 // Yazı otururken tarama aralığı
constexpr u64 LiveSettleMaxMs        = 600;                // Sahne kıpırdasa da yazı görüldükten en geç bu kadar sonra çevir
constexpr u64 LiveSettleTypingMaxMs  = 1600;               // Yazı oturmadan çizgiler kıpırdıyorsa en uzun bekleme
constexpr u64 LiveTypingMaxMs        = 9000;               // Harf harf GERÇEKTEN uzayan yazıda en uzun bekleme
constexpr u64 LiveOcrCooldownNs      = 250'000'000ULL;     // Normal çeviriler arası güvenlik soğuması
constexpr u64 LiveWasteBackoffNs     = 1'000'000'000ULL;   // Boşa giden OCR sonrası bekleme: 1 -> 2 -> 4 sn (üst üste boşa giderse)
constexpr u64 LiveErrorDelayMs       = 1500;               // Hata sonrası bekleme: 1.5 -> 3 -> 6 -> 12 sn

enum class LiveOcrOutcome {
    NewTranslation,
    SameText,
    NoText,
    StillTyping,    // OCR sürerken yazı uzadı: yarım cümle çevrilmedi
    Error
};

// Harf harf yazılan metnin duraksamalarını oyundan öğrenir. Bekleme yalnızca uzadığı görülen yazıya uygulanır;
// bir anda beliren yazı hiç bekletilmez. (PC: bridge_server.py TypingPace)
struct TypingPace {
    u64 waitMs     = 0;
    int calm       = 0;
    int translated = 0;
    void early() { waitMs = std::min<u64>(1200, waitMs == 0 ? 500 : waitMs + 250); calm = 0; }
    void finished(bool typed) {
        ++translated;
        calm = typed ? 0 : calm + 1;
        if (calm >= 6) waitMs = 0;
    }
    u64 stillNeededMs() const { return std::max<u64>(220, waitMs); }
};

// cur, prev'in uzamış hali mi? (son iki harf yarım okunmuş olabilir)
static bool textTypedOn(const std::string& cur, const std::string& prev) {
    if (prev.size() < 3 || cur.size() <= prev.size()) return false;
    const size_t n = std::max<size_t>(3, prev.size() - 2);
    return cur.compare(0, n, prev, 0, n) == 0;
}

std::atomic<bool>     g_liveStop{true};
std::atomic<bool>     g_liveFinished{true};
std::atomic<bool>     g_liveViewActive{false};
std::atomic<bool>     g_classicSidebarOpen{false};
std::atomic<bool>     g_classicFocusActive{false};
std::atomic<bool>     g_classicFocusRequest{false};
std::atomic<bool>     g_liveAutoMode{true};   // true = Canlı Çeviri, false = Çevir (Kısayol Aç/Kapa)
std::atomic<bool>     g_livePaused{false};    // Canlı Çeviride kısayol ile tek tuşla Duraklat/Devam (0 Token!)
std::atomic<bool>     g_quickTrigger{false};      // Kısayol basıldığında tetiklenir
std::atomic<bool>     g_liveAdvanceHint{false};   // Oyunda A basıldığında diyalog geçişini anında uyandırır
std::atomic<bool>     g_bridgeSceneHint{false};   // Oyunda B/L/R/+/- basıldığında menü kapanışını anında bildirir
std::atomic<bool>     g_bridgeNeedReset{false};   // B/+/- ile kutular anında temizlendiyse sunucuya FLAG_RESET gönderir
std::atomic<u64>      g_quickHotkeyMask{HidNpadButton_StickL | HidNpadButton_StickR};
std::atomic<u64>      g_lastQuickTriggerNs{0};
std::atomic<int>      g_livePhase{0};         // 0=hazır/canlı, 1=çevriliyor, 2=hata, 3=daktilo bekleniyor
std::atomic<uint64_t> g_liveDataVersion{0};

Thread g_liveThread{};
bool   g_liveThreadOpen = false;
Config g_liveConfig;
std::atomic<bool> g_liveConfigForce{false}; // uzaktan değişti: dosya tarihine bakmadan yenile
time_t g_liveConfigMtime = 0;
off_t  g_liveConfigSize  = 0;
bool   g_liveUseRegion = false;
float  g_liveRx = 0.15f, g_liveRy = 0.65f, g_liveRw = 0.70f, g_liveRh = 0.25f;

std::mutex               g_liveMutex;
std::vector<OcrWord>     g_liveWords;
std::vector<std::string> g_liveTranslated;
std::string              g_liveError;

void liveSleepMs(u64 ms, bool wakeOnAdvance = false) {
    if (g_liveStop.load(std::memory_order_acquire)) return;
    // Her durumda Core 3 sistem tuşları (Home/Güç/Ses/SS/UltraHand) için en az 1 kez (25ms) CPU'yu bırak!
    const u64 firstMs = std::clamp<u64>(ms, 25, 60);
    svcSleepThread(firstMs * 1'000'000ULL);
    for (u64 elapsed = firstMs; elapsed < ms && !g_liveStop.load(std::memory_order_acquire); elapsed += 25) {
        if (tsl::hlp::isSystemSleeping()) {
            tsl::hlp::waitWhileSleeping(150'000'000ULL);
            break;
        }
        if (g_quickTrigger.load(std::memory_order_acquire)) break;
        if (wakeOnAdvance && g_liveAdvanceHint.load(std::memory_order_acquire)) break;
        svcSleepThread(25'000'000ULL);
    }
}

// OCR ufak noktalama hatası yapsa bile ("Hello!" vs "Hello.") aynı cümleyi tekrar çevirmeyi & titremeyi önler!
std::string stripToAlnumLower(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        if (c >= 'A' && c <= 'Z') out += static_cast<char>(c - 'A' + 'a');
        else if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c >= 0x80) out += static_cast<char>(c);
    }
    return out;
}

bool areTextsEffectivelySame(const std::string& a, const std::string& b) {
    if (a == b) return true;
    std::string na = stripToAlnumLower(a);
    std::string nb = stripToAlnumLower(b);
    if (na.empty() || nb.empty()) return na == nb;
    if (na == nb) return true;

    const size_t lenA = na.size();
    const size_t lenB = nb.size();
    const size_t maxL = std::max(lenA, lenB);
    const size_t minL = std::min(lenA, lenB);
    if (minL * 100 < maxL * 84) return false; // Uzunluk %16'dan fazla farklıysa yeni cümledir!

    // Hızlı konum + komşuluk eşleşmesi (O(N), 0 ekstra heap!)
    size_t matches = 0;
    for (size_t i = 0; i < minL; ++i) {
        if (na[i] == nb[i] ||
            (i + 1 < lenB && na[i] == nb[i + 1]) ||
            (i > 0 && na[i] == nb[i - 1])) {
            ++matches;
        }
    }
    return (matches * 100 >= maxL * 88);
}

void clearLiveBoxes() {
    std::lock_guard<std::mutex> lk(g_liveMutex);
    if (g_liveWords.empty() && g_liveTranslated.empty()) return;
    g_liveWords.clear();      g_liveWords.shrink_to_fit();
    g_liveTranslated.clear(); g_liveTranslated.shrink_to_fit();
    g_liveError.clear();      g_liveError.shrink_to_fit();
    g_liveDataVersion.fetch_add(1, std::memory_order_acq_rel);
}

bool hasLiveBoxes() {
    std::lock_guard<std::mutex> lk(g_liveMutex);
    return !g_liveWords.empty() && !g_liveTranslated.empty();
}

// Ekrandaki mevcut çeviri kutularının (bölge-içi normalize [0..1]) kapsayıcı dikdörtgenini döndürür
bool getLiveTextRoi(float& rx0, float& ry0, float& rx1, float& ry1) {
    std::lock_guard<std::mutex> lk(g_liveMutex);
    if (g_liveWords.empty() || g_liveTranslated.empty()) return false;
    float minX = 1.0f, minY = 1.0f, maxX = 0.0f, maxY = 0.0f;
    const float baseRx = g_liveUseRegion ? g_liveRx : 0.0f;
    const float baseRy = g_liveUseRegion ? g_liveRy : 0.0f;
    const float baseRw = g_liveUseRegion ? std::max(0.02f, g_liveRw) : 1.0f;
    const float baseRh = g_liveUseRegion ? std::max(0.02f, g_liveRh) : 1.0f;
    for (const auto& w : g_liveWords) {
        const float wx0 = std::clamp((w.x - baseRx) / baseRw, 0.0f, 1.0f);
        const float wy0 = std::clamp((w.y - baseRy) / baseRh, 0.0f, 1.0f);
        const float wx1 = std::clamp((w.x + w.w - baseRx) / baseRw, 0.0f, 1.0f);
        const float wy1 = std::clamp((w.y + w.h - baseRy) / baseRh, 0.0f, 1.0f);
        if (wx0 < minX) minX = wx0;
        if (wy0 < minY) minY = wy0;
        if (wx1 > maxX) maxX = wx1;
        if (wy1 > maxY) maxY = wy1;
    }
    if (minX >= maxX || minY >= maxY) return false;
    rx0 = std::clamp(minX - 0.015f, 0.0f, 1.0f);
    ry0 = std::clamp(minY - 0.015f, 0.0f, 1.0f);
    rx1 = std::clamp(maxX + 0.015f, 0.0f, 1.0f);
    ry1 = std::clamp(maxY + 0.015f, 0.0f, 1.0f);
    return true;
}

bool captureLivePrepared(Screenshot& outShot, float& rx, float& ry, float& rw, float& rh) {
    outShot = ScreenshotCapture::captureGameOnly();
    if (outShot.jpegData.empty()) return false;
    if (g_liveUseRegion) {
        rx = g_liveRx; ry = g_liveRy; rw = g_liveRw; rh = g_liveRh;
        // Canlı Seçili Alan'da gri-ton JPEG (~%40 daha küçük & seri yükleme)
        const bool fastGray = g_liveAutoMode.load(std::memory_order_acquire);
        if (!ScreenshotCapture::cropRegion(outShot, rx, ry, rw, rh, fastGray)) {
            outShot = {};
            return false;
        }
    } else {
        rx = 0.0f; ry = 0.0f; rw = 1.0f; rh = 1.0f;
    }
    return true;
}

// Yakalama başarısızsa belleği açıp yeniden dener; caps:sc oturumunu ScreenshotCapture kendisi tazeler
static bool captureWithRecovery(LiveCaptureScratch& scratch, int attempts) {
    for (int i = 0; i < attempts && !g_liveStop.load(std::memory_order_acquire); ++i) {
        if (i > 0) {
            if (!scratch.ready()) {
                tsl::clearGlyphCacheNow.store(true, std::memory_order_release);
                HttpClient::releaseIdleMemory();
            }
            svcSleepThread(120'000'000ULL);
        }
        if (!scratch.ready()) (void)scratch.allocate();
        if (ScreenshotCapture::captureGameOnlyInto(scratch)) return true;
    }
    return false;
}

static void showCaptureError() {
    {
        std::lock_guard<std::mutex> lk(g_liveMutex);
        g_liveError = L(ScreenshotCapture::lastCaptureError(false), ScreenshotCapture::lastCaptureError(true));
    }
    g_livePhase.store(2, std::memory_order_release);
}

// Canlı döngülerde: yakalama 1,2 sn'dir başarısızsa nedenini göster (sessizce "bağlanıyor"da kalma)
struct CaptureWatch {
    u64  failSinceNs = 0;
    bool shown       = false;
    void failed() {
        const u64 now = armTicksToNs(armGetSystemTick());
        if (failSinceNs == 0) failSinceNs = now;
        else if (now - failSinceNs > 1'200'000'000ULL) { showCaptureError(); shown = true; }
    }
    void ok() {
        failSinceNs = 0;
        if (shown && g_livePhase.load(std::memory_order_acquire) == 2) g_livePhase.store(0, std::memory_order_release);
        shown = false;
    }
};

static unsigned g_lastSettleMs = 0; // yazı görüldükten OCR'a gönderilene kadar geçen süre (debug.log için)

static void refreshLiveConfigIfDiskChanged() {
    struct stat st{};
    if (stat("sdmc:/config/translate/config.ini", &st) != 0) return;
    if (!g_liveConfigForce.exchange(false, std::memory_order_acq_rel) &&
        st.st_mtime == g_liveConfigMtime && st.st_size == g_liveConfigSize) return;
    g_liveConfigMtime = st.st_mtime;
    g_liveConfigSize  = st.st_size;
    Config fresh = ConfigManager::load();
    g_liveConfig.ocrApi            = fresh.ocrApi;
    g_liveConfig.translateApi      = fresh.translateApi;
    g_liveConfig.ocrApiKey         = fresh.ocrApiKey;
    g_liveConfig.visionApiKey      = fresh.visionApiKey;
    g_liveConfig.deeplApiKey       = fresh.deeplApiKey;
    g_liveConfig.googleTransApiKey = fresh.googleTransApiKey;
    g_liveConfig.dstLang           = fresh.dstLang;
    g_liveConfig.uiLang            = fresh.uiLang;
    g_liveConfig.bridgeEnabled      = fresh.bridgeEnabled;
    g_liveConfig.bridgeInstantSub   = fresh.bridgeInstantSub;
    g_liveConfig.bridgeUrl          = fresh.bridgeUrl;
    g_liveConfig.translationCacheEnabled = fresh.translationCacheEnabled;
    UsageTracker::syncApiKeys(fresh.ocrApiKey, fresh.visionApiKey,
                              fresh.googleTransApiKey, fresh.deeplApiKey);
    DebugLog::log("CFG", "config.ini diskten canli yenilendi");
}

// Ortak OCR + Önbellekli Çeviri adımı
LiveOcrOutcome executeInGameOcrAndTranslate(Screenshot shot, float rx, float ry, float rw, float rh,
                                            std::string& lastOcrKey, int& consecutiveErrors,
                                            bool skipSameText, bool hideOnSameText = false,
                                            const std::function<bool()>& grewMeanwhile = {}) {
    refreshLiveConfigIfDiskChanged();
    // Ayar bu sırada köprüye çevrildiyse bulut kotası harcama; runInGameWorker doğru motora geçer
    if (g_liveConfig.bridgeEnabled) return LiveOcrOutcome::Error;
    g_livePhase.store(1, std::memory_order_release);
    const size_t jpegKB = shot.jpegData.size() / 1024u;
    const int    shotW  = shot.width;
    const int    shotH  = shot.height;
    const u64    t0Ns   = armTicksToNs(armGetSystemTick());

    OcrResult ocr;
    if (g_liveConfig.ocrApi == OcrApi::GoogleVision) {
        if (g_liveConfig.visionApiKey.empty()) {
            ocr.errorMsgTR = "Google Vision API key eksik";
            ocr.errorMsgEN = "Google Vision: API key missing";
        } else {
            ocr = Ocr::runGoogleVision(std::move(shot.jpegData), g_liveConfig.visionApiKey, shot.width, shot.height);
        }
    } else {
        ocr = Ocr::runOcrSpace(std::move(shot.jpegData), g_liveConfig.ocrApiKey, shot.width, shot.height);
    }
    shot = {};
    const u64 t1Ns  = armTicksToNs(armGetSystemTick());
    const unsigned ocrMs = static_cast<unsigned>((t1Ns - t0Ns) / 1'000'000ULL);

    if (g_liveStop.load(std::memory_order_acquire)) return LiveOcrOutcome::Error;

    if (!ocr.success) {
        if (ocr.noText) {
            DebugLog::log("OCR", "Metin yok (%ums, %zuKB %dx%d)", ocrMs, jpegKB, shotW, shotH);
            clearLiveBoxes();
            lastOcrKey.clear();
            consecutiveErrors = 0;
            g_livePhase.store(0, std::memory_order_release);
            return LiveOcrOutcome::NoText;
        }
        DebugLog::log("ERR", "OCR hatasi (%ums, %zuKB %dx%d): %s",
                      ocrMs, jpegKB, shotW, shotH, ocr.errorMsgTR.c_str());
        {
            std::lock_guard<std::mutex> lk(g_liveMutex);
            g_liveError = L(ocr.errorMsgTR, ocr.errorMsgEN);
        }
        g_livePhase.store(2, std::memory_order_release);
        consecutiveErrors++;
        return LiveOcrOutcome::Error;
    }

    std::string normText = normalizeTextCompact(ocr.fullText);
    if (hideOnSameText && !normText.empty() && !lastOcrKey.empty() &&
        areTextsEffectivelySame(normText, lastOcrKey)) {
        // Normal modda kutular açıkken kısayola basıldı ve OCR yine aynı metni döndü -> kutuları GERİ AÇMA!
        DebugLog::log("OCR", "Normal mod ayni metin -> kutular gizli kaldi (%ums)", ocrMs);
        clearLiveBoxes();
        lastOcrKey.clear();
        consecutiveErrors = 0;
        g_livePhase.store(0, std::memory_order_release);
        return LiveOcrOutcome::SameText;
    }
    if (skipSameText && !normText.empty() && hasLiveBoxes() &&
        areTextsEffectivelySame(normText, lastOcrKey)) {
        // Aynı cümle (ufak noktalama farkı olsa bile) -> 0 çeviri API + 0 ekran titremesi + kota koruması!
        DebugLog::log("OCR", "Ayni metin atlandi (%ums, %zu satir)", ocrMs, ocr.words.size());
        consecutiveErrors = 0;
        g_livePhase.store(0, std::memory_order_release);
        return LiveOcrOutcome::SameText;
    }

    std::vector<std::string> linesToTranslate;
    std::vector<OcrWord> mappedWords;
    linesToTranslate.reserve(ocr.words.size());
    mappedWords.reserve(ocr.words.size());
    const bool hasCrop = g_liveUseRegion || (rx > 0.001f || ry > 0.001f || rw < 0.999f || rh < 0.999f);
    for (auto& w : ocr.words) {
        if (hasCrop) {
            w.x = rx + w.x * rw;
            w.y = ry + w.y * rh;
            w.w = w.w * rw;
            w.h = w.h * rh;
        }
        linesToTranslate.push_back(w.text);
        mappedWords.push_back(std::move(w));
    }
    // Çeviri HTTP çağrısından önce OCR geçici metinlerini HEMEN serbest bırak!
    ocr = {};

    if (grewMeanwhile && grewMeanwhile()) {
        DebugLog::log("OCR", "Yazi OCR surerken uzadi -> yarim cumle cevrilmedi (%ums)", ocrMs);
        return LiveOcrOutcome::StillTyping;
    }

    // Geçici çeviri hatasında yalnızca ÇEVİRİYİ yeniden dene; OCR sonucu elimizde, kotasını tekrar harcama
    TranslateResult tr;
    const int maxTrAttempts = g_liveAutoMode.load(std::memory_order_acquire) ? 3 : 2;
    for (int attempt = 1; ; ++attempt) {
        tr = translateLinesCached(linesToTranslate, g_liveConfig);
        if (tr.success || !tr.transient || attempt >= maxTrAttempts ||
            g_liveStop.load(std::memory_order_acquire) || g_liveAdvanceHint.load(std::memory_order_acquire)) break;
        DebugLog::log("ERR", "Ceviri denemesi %d basarisiz, tekrar denenecek: %s", attempt, tr.errorMsgTR.c_str());
        {
            std::lock_guard<std::mutex> lk(g_liveMutex);
            g_liveError = L(tr.errorMsgTR, tr.errorMsgEN);
        }
        g_livePhase.store(2, std::memory_order_release);
        liveSleepMs(static_cast<u64>(attempt) * 1500, true);
        g_livePhase.store(1, std::memory_order_release);
    }
    linesToTranslate.clear();
    linesToTranslate.shrink_to_fit();
    const unsigned trMs = static_cast<unsigned>((armTicksToNs(armGetSystemTick()) - t1Ns) / 1'000'000ULL);

    // Kalıcı 512 KB yakalama havuzu zaten başta ayrılıdır; sadece boş heap < 480 KB olursa boştaki TLS/Font'u temizle!
    auto memAfter = getOverlayMemoryInfo();
    if (memAfter.freeBytes > 0 && memAfter.freeBytes < (480ULL * 1024ULL)) {
        DebugLog::log("RAM", "Ceviri sonrasi dusuk RAM (%lluKB) -> bos TLS/Font temizlendi",
                      static_cast<unsigned long long>(memAfter.freeBytes / 1024ULL));
        HttpClient::releaseIdleMemory();
        tsl::clearGlyphCacheNow.store(true, std::memory_order_release);
    }

    if (g_liveStop.load(std::memory_order_acquire)) return LiveOcrOutcome::Error;

    if (tr.success) {
        const size_t lineCnt = mappedWords.size();
        {
            std::lock_guard<std::mutex> lk(g_liveMutex);
            g_liveWords = std::move(mappedWords);
            g_liveTranslated = std::move(tr.translatedLines);
            g_liveError.clear();
            g_liveDataVersion.fetch_add(1, std::memory_order_acq_rel);
        }
        DebugLog::log("OK", "Ceviri tamam (%zu satir, bekleme:%ums OCR:%ums TR:%ums, %zuKB %dx%d)",
                      lineCnt, g_lastSettleMs, ocrMs, trMs, jpegKB, shotW, shotH);
        lastOcrKey = std::move(normText);
        consecutiveErrors = 0;
        g_livePhase.store(0, std::memory_order_release);
        flushTranslationCache(g_liveAutoMode.load(std::memory_order_acquire) ? 6 : 1);
        return LiveOcrOutcome::NewTranslation;
    } else {
        DebugLog::log("ERR", "Ceviri hatasi (OCR:%ums TR:%ums): %s",
                      ocrMs, trMs, tr.errorMsgTR.c_str());
        {
            std::lock_guard<std::mutex> lk(g_liveMutex);
            g_liveError = L(tr.errorMsgTR, tr.errorMsgEN);
        }
        g_livePhase.store(2, std::memory_order_release);
        consecutiveErrors++;
        return LiveOcrOutcome::Error;
    }
}

// ═══════════════════════════════════════════════════════════════════════════
// AYRILMIŞ ANLIK KÖPRÜ MOTORU (PC / TELEFON — SIFIR SWITCH ANALİZİ, ANLIK AKIŞ!)
// Klasik bulut API'li TranslateNX'in SWT/TemporalMask/bekleme/kırpma döngüsünü
// HİÇ çalıştırmaz. Switch sadece donanımsal ham RGB kareyi LAN'dan yollar ve çizer!
// ═══════════════════════════════════════════════════════════════════════════
static void applyBridgeBoxes(BridgeClient::BridgeTranslateResult& br,
                             float rx, float ry, float rw, float rh) {
    const bool hasCrop = g_liveUseRegion || (rx > 0.001f || ry > 0.001f || rw < 0.999f || rh < 0.999f);
    if (hasCrop) {
        for (auto& w : br.words) {
            w.x = rx + w.x * rw;
            w.y = ry + w.y * rh;
            w.w = w.w * rw;
            w.h = w.h * rh;
        }
    }
    std::lock_guard<std::mutex> lk(g_liveMutex);
    g_liveWords      = std::move(br.words);
    g_liveTranslated = std::move(br.translatedLines);
    g_liveError.clear();
    g_liveDataVersion.fetch_add(1, std::memory_order_acq_rel);
}

static void ensureBridgeUrlReady() {
    if (g_liveConfig.bridgeUrl.empty() && !g_liveStop.load(std::memory_order_acquire)) {
        BridgeClient::BridgeInfo discovered;
        if (BridgeClient::discover(discovered, 1200) && !discovered.url.empty()) {
            g_liveConfig.bridgeUrl = discovered.url;
            g_config.bridgeUrl     = discovered.url;
            ConfigManager::save(g_config);
        }
    }
}

static void bridgeSleepInterruptibleMs(u64 ms) {
    for (u64 e = 0; e < ms; e += 5) {
        if (g_liveStop.load(std::memory_order_acquire) ||
            g_quickTrigger.load(std::memory_order_acquire) ||
            g_liveAdvanceHint.load(std::memory_order_acquire) ||
            g_bridgeSceneHint.load(std::memory_order_acquire)) {
            return;
        }
        svcSleepThread(5'000'000ULL);
    }
}

// 0-copy donanım NVJPG + protokol ROI ile TCP V2 gönderimi (Switch CPU'da libjpeg kırpma = 0 ms!)
struct BridgeLink {
    BridgeClient::PersistentTcpStream tcp;
    u64  tcpRetryAtNs = 0;   // TCP V2 kurulamadıysa bu ana kadar HTTP kullan (kalıcı vazgeçme yok)
    bool lastWasHttp  = false;
    bool needFull     = true; // ekranımız ile sunucunun durumu ayrışmış olabilir: tam durum iste
};

static BridgeClient::BridgeTranslateResult sendFrameToBridge(BridgeLink& link,
                                                             LiveCaptureScratch& scratch,
                                                             bool useCrop,
                                                             float& rx, float& ry, float& rw, float& rh,
                                                             const char* modeStr,
                                                             uint8_t hintFlags) {
    constexpr u64 TcpRetryNs = 15'000'000'000ULL;
    const bool isStream = (modeStr && std::strcmp(modeStr, "stream") == 0);
    const uint8_t httpFlags = hintFlags | (g_liveConfig.bridgeInstantSub ? BridgeClient::FLAG_INSTANT_SUB : 0);

    BridgeClient::BridgeTranslateResult br;
    auto finish = [&]() {
        // Yanıt geldiyse sunucu ile eşitiz; gelmediyse sonraki kare tam durum istesin
        link.needFull = br.linkLost || br.unreachable;
        return std::move(br);
    };
    auto tryTcp = [&]() {
        if (!scratch.rawJpeg || scratch.rawJpegLen == 0 ||
            armTicksToNs(armGetSystemTick()) < link.tcpRetryAtNs) return false;
        const uint8_t flags = httpFlags | (isStream ? BridgeClient::FLAG_STREAM : 0) |
                              ((link.needFull || link.lastWasHttp) ? BridgeClient::FLAG_RESET : 0);
        if (link.tcp.sendFrame(g_liveConfig.bridgeUrl, scratch.rawJpeg, scratch.rawJpegLen,
                               g_liveConfig.dstLang, flags, br, useCrop, rx, ry, rw, rh)) {
            link.lastWasHttp = false;
            if (link.tcp.consecutiveTimeouts() >= 2) {
                // Bağlantı kuruluyor ama veri gelmiyor (güvenlik duvarı / ağ): bir süre HTTP yolunu kullan
                link.tcp.clearTimeouts();
                link.tcpRetryAtNs = armTicksToNs(armGetSystemTick()) + TcpRetryNs;
                DebugLog::log("BRG", "TCP V2 yanit vermiyor -> 15 sn HTTP kullanilacak");
            }
            return true;
        }
        return false;
    };
    if (tryTcp()) return finish();

    // TCP V2 bağlantı kuramazsa HTTP :8765 yedeğine düş (eski sunucularla uyumlu)
    Screenshot shot;
    if (!ScreenshotCapture::extractShotFromScratch(scratch, useCrop, rx, ry, rw, rh, false, shot)) {
        br = {};
        br.linkLost   = true;
        br.errorMsgTR = "Ekran görüntüsü hazırlanamadı";
        br.errorMsgEN = "Could not prepare screenshot";
        return finish();
    }
    auto sendHttp = [&]() {
        br = BridgeClient::translateImage(g_liveConfig.bridgeUrl, shot.jpegData.data(), shot.jpegData.size(),
                                          g_liveConfig.dstLang, modeStr,
                                          link.needFull || !link.lastWasHttp, httpFlags);
        link.lastWasHttp = true;
    };
    sendHttp();

    if (br.unreachable && !g_liveStop.load(std::memory_order_acquire)) {
        BridgeClient::BridgeInfo rediscovered;
        if (BridgeClient::discover(rediscovered, 1000) && !rediscovered.url.empty() &&
            rediscovered.url != g_liveConfig.bridgeUrl) {
            DebugLog::log("BRG", "Kopru yeni adreste bulundu: %s", rediscovered.url.c_str());
            g_liveConfig.bridgeUrl = rediscovered.url;
            g_config.bridgeUrl     = rediscovered.url;
            ConfigManager::save(g_config);
            link.tcp.closeConn();
            link.tcpRetryAtNs = 0;
            link.needFull     = true;
            if (!tryTcp()) sendHttp();
        }
    } else if (!br.linkLost) {
        // HTTP çalışıyor ama TCP kurulamadı: her karede 1.5 sn bağlantı denemesi yapma, 15 sn sonra yine dene
        link.tcpRetryAtNs = armTicksToNs(armGetSystemTick()) + TcpRetryNs;
    }
    return finish();
}

// 1) Anlık Köprü Akışı: Kalıcı Ham TCP V2 + 60Hz pasif tuş farkındalığı
static void runBridgeStreamWorker() {
    LiveCaptureScratch scratch;
    scratch.allocate();
    BridgeLink link;
    g_livePaused.store(false, std::memory_order_release);
    g_liveAdvanceHint.store(false, std::memory_order_release);
    g_bridgeSceneHint.store(false, std::memory_order_release);
    g_bridgeNeedReset.store(false, std::memory_order_release);
    g_livePhase.store(1, std::memory_order_release); // Sadece ilk bağlantı karesi için
    ensureBridgeUrlReady();

    int errStreak = 0;
    CaptureWatch capWatch;

    while (!g_liveStop.load(std::memory_order_acquire)) {
        if (tsl::hlp::waitWhileSleeping(150'000'000ULL)) continue;

        if (g_quickTrigger.exchange(false, std::memory_order_acq_rel)) {
            bool nextPause = !g_livePaused.load(std::memory_order_acquire);
            g_livePaused.store(nextPause, std::memory_order_release);
            if (nextPause) {
                clearLiveBoxes();
                g_livePhase.store(0, std::memory_order_release);
            } else {
                link.needFull = true;
            }
        }
        if (g_livePaused.load(std::memory_order_acquire)) {
            svcSleepThread(35'000'000ULL);
            continue;
        }

        refreshLiveConfigIfDiskChanged();
        if (!g_liveConfig.bridgeEnabled) break;

        uint8_t hintFlags = 0;
        if (g_liveAdvanceHint.exchange(false, std::memory_order_acq_rel)) hintFlags |= BridgeClient::FLAG_ADVANCE;
        if (g_bridgeSceneHint.exchange(false, std::memory_order_acq_rel)) {
            hintFlags |= BridgeClient::FLAG_SCENE_HINT;
            // Menü/diyalog kapanma animasyonunun 1-2 kare oturmasını bekle (eski kareyi yanlışlıkla geri çekmesin!)
            svcSleepThread(55'000'000ULL);
            if (g_liveStop.load(std::memory_order_acquire)) break;
        }

        if (!captureWithRecovery(scratch, 1)) {
            if (!scratch.ready()) {
                tsl::clearGlyphCacheNow.store(true, std::memory_order_release);
                HttpClient::releaseIdleMemory();
            }
            capWatch.failed();
            svcSleepThread(100'000'000ULL);
            continue;
        }
        capWatch.ok();

        bool useCrop = g_liveUseRegion;
        float rx = g_liveUseRegion ? g_liveRx : 0.0f;
        float ry = g_liveUseRegion ? g_liveRy : 0.0f;
        float rw = g_liveUseRegion ? g_liveRw : 1.0f;
        float rh = g_liveUseRegion ? g_liveRh : 1.0f;

        if (g_bridgeNeedReset.exchange(false, std::memory_order_acq_rel)) link.needFull = true;
        const bool askedFull = link.needFull;
        const u64 t0Ns = armTicksToNs(armGetSystemTick());
        BridgeClient::BridgeTranslateResult br = sendFrameToBridge(
            link, scratch, useCrop, rx, ry, rw, rh, "stream", hintFlags);
        if (g_liveStop.load(std::memory_order_acquire)) break;
        // Bu kare yoldayken B/+/- ile kutular kapatıldı: eski ekranın çevirisini geri getirme
        if (br.success && g_bridgeNeedReset.load(std::memory_order_acquire)) continue;

        if (!br.success) {
            if (br.noText) {
                g_bridgeConnState.store(1, std::memory_order_release);
                errStreak = 0;
                if (hasLiveBoxes()) clearLiveBoxes();
                g_livePhase.store(0, std::memory_order_release);
                bridgeSleepInterruptibleMs(40);
                continue;
            }
            if (br.unreachable) recordBridgeOffline();
            errStreak++;
            {
                std::lock_guard<std::mutex> lk(g_liveMutex);
                g_liveError = L(br.errorMsgTR, br.errorMsgEN);
            }
            g_livePhase.store(2, std::memory_order_release);
            DebugLog::log("BRG", "Akis hatasi (%d): %s", errStreak, br.errorMsgTR.c_str());
            bridgeSleepInterruptibleMs(errStreak >= 3 ? 1800 : 900);
            continue;
        }

        errStreak = 0;
        g_livePhase.store(0, std::memory_order_release);

        if (br.sameText) {
            // Tam durum istedik ve "aynı" geldi (eski sunucu): sunucuda kutu yok demektir, hayalet kutu bırakma
            if (askedFull && hasLiveBoxes()) clearLiveBoxes();
            // 16ms (60Hz 1 kare!) hızlı yoklama: yeni altyazı/kapanma anında yakalanır!
            bridgeSleepInterruptibleMs(16);
            continue;
        }

        const unsigned totalMs = static_cast<unsigned>((armTicksToNs(armGetSystemTick()) - t0Ns) / 1'000'000ULL);
        const size_t cnt = br.words.size();
        applyBridgeBoxes(br, rx, ry, rw, rh);
        recordBridgeLatency(br.ocrMs, br.trMs, totalMs);
        DebugLog::log("BRG", "TCP/V2 0-copy (%zu kutu, OCR:%ums TR:%ums Top:%ums)", cnt, br.ocrMs, br.trMs, totalMs);
        bridgeSleepInterruptibleMs(16);
    }

    link.tcp.closeConn();
    scratch.release();
}

// 2) Tuşla Köprü Çeviri (Menü / Envanter): Her zaman Tam Ekran ham RGB -> B/+/- basınca 0ms anında temizler!
static void runBridgeHotkeyWorker() {
    LiveCaptureScratch scratch;
    scratch.allocate();
    BridgeLink link;
    ensureBridgeUrlReady();
    std::string lastKey;

    while (!g_liveStop.load(std::memory_order_acquire)) {
        if (tsl::hlp::waitWhileSleeping(150'000'000ULL)) continue;
        if (!g_quickTrigger.exchange(false, std::memory_order_acq_rel)) {
            svcSleepThread(20'000'000ULL);
            continue;
        }
        if (g_liveStop.load(std::memory_order_acquire)) break;

        refreshLiveConfigIfDiskChanged();
        if (!g_liveConfig.bridgeEnabled) {
            g_quickTrigger.store(true, std::memory_order_release); // basış kaybolmasın, bulut motoru çevirsin
            break;
        }
        const bool hadBoxes = hasLiveBoxes();
        g_livePhase.store(1, std::memory_order_release);

        if (!captureWithRecovery(scratch, 5)) {
            showCaptureError();
            liveSleepMs(2200, false);
            if (g_livePhase.load(std::memory_order_acquire) == 2) g_livePhase.store(0, std::memory_order_release);
            continue;
        }

        float rx = g_liveUseRegion ? g_liveRx : 0.0f;
        float ry = g_liveUseRegion ? g_liveRy : 0.0f;
        float rw = g_liveUseRegion ? g_liveRw : 1.0f;
        float rh = g_liveUseRegion ? g_liveRh : 1.0f;

        BridgeClient::BridgeTranslateResult br = sendFrameToBridge(
            link, scratch, g_liveUseRegion, rx, ry, rw, rh, "normal", 0);
        g_quickTrigger.store(false, std::memory_order_release);
        if (g_liveStop.load(std::memory_order_acquire)) break;

        if (!br.success) {
            if (br.noText) {
                clearLiveBoxes();
                lastKey.clear();
                {
                    std::lock_guard<std::mutex> lk(g_liveMutex);
                    g_liveError = L("Ekranda metin bulunamadı", "No text found on screen");
                }
                g_livePhase.store(2, std::memory_order_release);
                liveSleepMs(1400, false);
                if (g_livePhase.load(std::memory_order_acquire) == 2) g_livePhase.store(0, std::memory_order_release);
            } else {
                {
                    std::lock_guard<std::mutex> lk(g_liveMutex);
                    g_liveError = L(br.errorMsgTR, br.errorMsgEN);
                }
                g_livePhase.store(2, std::memory_order_release);
                liveSleepMs(2200, false);
                if (g_livePhase.load(std::memory_order_acquire) == 2) g_livePhase.store(0, std::memory_order_release);
            }
            continue;
        }

        std::string norm = normalizeTextCompact(br.fullSourceText);
        if (hadBoxes && !norm.empty() && !lastKey.empty() && areTextsEffectivelySame(norm, lastKey)) {
            clearLiveBoxes();
            lastKey.clear();
            g_livePhase.store(0, std::memory_order_release);
            continue;
        }

        applyBridgeBoxes(br, rx, ry, rw, rh);
        lastKey = std::move(norm);
        g_livePhase.store(0, std::memory_order_release);
    }

    link.tcp.closeConn();
    scratch.release();
}

static void runCloudWorker() {
    // İlk çeviride DNS ve (Normal modda boştayken) TLS beklemesi olmaması için sunucuları önceden ısıt! (0 kota)
    if (!g_liveStop.load(std::memory_order_acquire)) {
        const std::string ocrHost = (g_liveConfig.ocrApi == OcrApi::GoogleVision)
            ? "vision.googleapis.com" : "api.ocr.space";
        const std::string trHost = (g_liveConfig.translateApi == TranslateApi::DeepL)
            ? (Translate::isDeepLFreeKey(g_liveConfig.deeplApiKey) ? "api-free.deepl.com" : "api.deepl.com")
            : (g_liveConfig.translateApi == TranslateApi::GoogleCloud
                ? "translation.googleapis.com" : "api.mymemory.translated.net");
        HttpClient::preResolveHost(ocrHost);
        HttpClient::preResolveHost(trHost);
        for (const auto& host : {ocrHost, trHost}) {
            if (g_liveStop.load(std::memory_order_acquire) || g_quickTrigger.load(std::memory_order_acquire)) break;
            HttpClient::preWarmHost(host);
        }
    }

    std::string lastOcrKey;
    int consecutiveErrors = 0;

    if (!g_liveAutoMode.load(std::memory_order_acquire)) {
        // ─── NORMAL ÇEVİRİ (OTOMATİK KAPANMA KAPALI — TEK TUŞLA YENİ ÇEVİRİR VEYA AYNI EKRANDA KAPATIR) ───
        auto* lastNormSig = ScreenshotCapture::getPermanentSignatureSlot(0);
        auto* currNormSig = ScreenshotCapture::getPermanentSignatureSlot(1);
        LiveCaptureScratch normScratch;
        normScratch.allocate();
        g_liveAdvanceHint.store(false, std::memory_order_release);

        while (!g_liveStop.load(std::memory_order_acquire)) {
            if (tsl::hlp::waitWhileSleeping(150'000'000ULL)) continue;
            const bool trig = g_quickTrigger.exchange(false, std::memory_order_acq_rel);

            if (!trig) {
                svcSleepThread(22'000'000ULL);
                continue;
            }
            if (g_liveStop.load(std::memory_order_acquire)) break;

            // Kısayola basıldı! Önce güncel oyun karesini çek:
            // - Eğer ekranda kutu varsa VE oyun ekranı hiç değişmemişse -> kutuları kapat (0 API).
            // - Eğer ekrandaki yazı değişmişse -> kapatmakla uğraştırma, TEK TUŞLA direkt yeni ekranı çevir!
            bool capturedIntoScratch = false;
            bool sigOk = false;
            if (captureWithRecovery(normScratch, 5)) {
                capturedIntoScratch = true;
                if (currNormSig) {
                    sigOk = ScreenshotCapture::computeRegionSignatureFromRaw(
                        normScratch.rawJpeg, normScratch.rawJpegLen,
                        g_liveUseRegion, g_liveRx, g_liveRy, g_liveRw, g_liveRh, *currNormSig, &normScratch);
                }
            }

            bool wasShowingBoxes = false;
            if (hasLiveBoxes()) {
                wasShowingBoxes = true;
                bool screenChanged = false;
                if (sigOk && lastNormSig && lastNormSig->valid) {
                    // Önce doğrudan çevrilmiş metin bölgesindeki (ROI) harf-şekli değişimine bak;
                    // arka plan 3D hareketi/parlaklığı (changedBgRatio) aynı ekranda kutuları geri getirmesin!
                    float tx0 = 0.0f, ty0 = 0.0f, tx1 = 1.0f, ty1 = 1.0f;
                    if (getLiveTextRoi(tx0, ty0, tx1, ty1)) {
                        FrameDiff roiDiff = ScreenshotCapture::compareFrameSignaturesRoi(
                            *currNormSig, *lastNormSig, tx0, ty0, tx1, ty1);
                        screenChanged = (roiDiff.strokeDiffRatio >= 0.20f && roiDiff.changedStrokeCells >= 5);
                        if (!screenChanged && !g_liveUseRegion) {
                            FrameDiff fullDiff = ScreenshotCapture::compareFrameSignatures(*currNormSig, *lastNormSig);
                            if (fullDiff.changedBgRatio < 0.20f &&
                                fullDiff.strokeDiffRatio >= 0.35f &&
                                fullDiff.changedStrokeCells >= 28) {
                                screenChanged = true;
                            }
                        }
                    } else {
                        FrameDiff fullDiff = ScreenshotCapture::compareFrameSignatures(*currNormSig, *lastNormSig);
                        screenChanged = (fullDiff.strokeDiffRatio >= 0.22f && fullDiff.changedStrokeCells >= 10);
                    }
                }
                if (!screenChanged) {
                    // Aynı ekran -> kullanıcı orijinal metni görmek için kutuyu gizlemek istedi (0 API!)
                    clearLiveBoxes();
                    lastOcrKey.clear();
                    if (lastNormSig) lastNormSig->valid = false;
                    g_livePhase.store(0, std::memory_order_release);
                    continue;
                }
                // Yazı değişmiş! Eski kutuyu temizle ve aynı basışta hemen yeni ekranı çevir!
                clearLiveBoxes();
            }

            g_livePhase.store(1, std::memory_order_release);
            Screenshot shot;
            float rx = g_liveUseRegion ? g_liveRx : 0.0f;
            float ry = g_liveUseRegion ? g_liveRy : 0.0f;
            float rw = g_liveUseRegion ? g_liveRw : 1.0f;
            float rh = g_liveUseRegion ? g_liveRh : 1.0f;
            bool useCrop = g_liveUseRegion;
            // Küçük dosya için yalnızca yazı bulunan alanı kırp
            if (!useCrop && sigOk && currNormSig) {
                float arx = 0, ary = 0, arw = 1, arh = 1;
                if (ScreenshotCapture::computeActiveStrokeBounds(*currNormSig, arx, ary, arw, arh)) {
                    useCrop = true;
                    rx = arx; ry = ary; rw = arw; rh = arh;
                }
            }

            auto memPre = getOverlayMemoryInfo();
            if (memPre.freeBytes > 0 && memPre.freeBytes < (480ULL * 1024ULL)) {
                HttpClient::releaseIdleMemory();
                tsl::clearGlyphCacheNow.store(true, std::memory_order_release);
            }

            bool shotReady = false;
            if (capturedIntoScratch) {
                shotReady = ScreenshotCapture::extractShotFromScratch(
                    normScratch, useCrop, rx, ry, rw, rh, true, shot);
            }
            if (!shotReady) {
                HttpClient::releaseIdleMemory();
                tsl::clearGlyphCacheNow.store(true, std::memory_order_release);
                if (!captureLivePrepared(shot, rx, ry, rw, rh)) {
                    showCaptureError();
                    liveSleepMs(2200);
                    if (g_livePhase.load(std::memory_order_acquire) == 2) {
                        g_livePhase.store(0, std::memory_order_release);
                    }
                    continue;
                }
            }

            LiveOcrOutcome out = executeInGameOcrAndTranslate(
                std::move(shot), rx, ry, rw, rh, lastOcrKey, consecutiveErrors, false, wasShowingBoxes);
            if (g_liveConfig.bridgeEnabled) {
                g_quickTrigger.store(true, std::memory_order_release);
                break;
            }
            // Çeviri sürerken biriken olası çift-basım tetiklerini temizle
            g_quickTrigger.store(false, std::memory_order_release);
            if (out == LiveOcrOutcome::NewTranslation && sigOk && lastNormSig && currNormSig) {
                *lastNormSig = *currNormSig;
            } else if (out == LiveOcrOutcome::SameText) {
                if (lastNormSig) lastNormSig->valid = false;
            } else if (out == LiveOcrOutcome::NoText && !g_liveStop.load(std::memory_order_acquire)) {
                {
                    std::lock_guard<std::mutex> lk(g_liveMutex);
                    g_liveError = L("Ekranda metin bulunamadı", "No text found on screen");
                }
                g_livePhase.store(2, std::memory_order_release);
                liveSleepMs(1800);
                if (g_livePhase.load(std::memory_order_acquire) == 2) {
                    g_livePhase.store(0, std::memory_order_release);
                }
            } else if (out == LiveOcrOutcome::Error && !g_liveStop.load(std::memory_order_acquire)) {
                liveSleepMs(3000);
                if (g_livePhase.load(std::memory_order_acquire) == 2) {
                    g_livePhase.store(0, std::memory_order_release);
                }
            }
        }

        normScratch.release();
    } else {
        // ─── ZAMANSAL SABİTLİK MASKELİ + SIFIR-PARÇALANMA CANLI ÇEVİRİ MOTORU (0 MALLOC TARAMA + 2x2 HARF ŞEKLİ) ───
        auto* prevSig     = ScreenshotCapture::getPermanentSignatureSlot(0);
        auto* lastOcrSig  = ScreenshotCapture::getPermanentSignatureSlot(1);
        auto* currSig     = ScreenshotCapture::getPermanentSignatureSlot(2);
        auto* currMask    = ScreenshotCapture::getPermanentMaskSlot(0);
        auto* lastOcrMask = ScreenshotCapture::getPermanentMaskSlot(1);
        LiveCaptureScratch scratch;

        if (prevSig && lastOcrSig && currSig && currMask && lastOcrMask && scratch.allocate()) {
            // 96x54 (5.184 hücre) + 1D Stroke-Width Harf-Darbesi Dedektörü + Zamansal Sabitlik Maskesi:
            // Düz 3D kenarları (duvar/ağaç/kılıç/karakter) eler, yalnızca gerçek sabit harfler değişince tetiklenir!
            const int   minPresence         = g_liveUseRegion ? 4     : 8;
            const int   minRunLen           = g_liveUseRegion ? 2     : 4;
            const int   changeCellsEmpty    = g_liveUseRegion ? 6     : 14;
            const float changeRatioEmpty    = g_liveUseRegion ? 0.12f : 0.18f;
            const int   changeCellsActive   = g_liveUseRegion ? 8     : 16;
            const float changeRatioActive   = g_liveUseRegion ? 0.14f : 0.18f;
            const float bgMotionTh          = 0.18f;

            enum class LiveState { Idle, Settling };
            LiveState state = LiveState::Idle;

            bool firstFrame          = true;
            int  stableCount         = 0;
            u64  settleStartNs       = 0;   // bekleme ADIMLA değil SÜREYLE sınırlıdır (konsolda bir adım 150-250 ms sürebilir)
            int  peakCells           = 0;   // bekleme sırasında görülen en çok harf hücresi
            int  growTicks           = 0;   // yazının gerçekten uzadığı adım sayısı (daktilo efekti kanıtı)
            u64  lastGrowNs          = 0;   // yazının son uzadığı an
            int  partialRetries      = 0;   // aynı cümlede yarım kalan OCR sayısı
            TypingPace pace;
            std::string prevText;               // son çevrilen metin (kutular kapansa da durur)
            CaptureWatch capWatch;
            int  missingRoiTicks     = 0;
            int  prevMaskActive      = 0;
            int  consecutiveWaste   = 0;
            bool settleHasRoi        = false;
            float settleRx0 = 0.0f, settleRy0 = 0.0f, settleRx1 = 1.0f, settleRy1 = 1.0f;
            u64  lastOcrNs           = 0;
            u64  lastAdvanceNs       = 0;
            u64  lastBgMoveNs        = 0;
            // Yeni yazı sanılıp kaldırılan kutular: yazının aslında değişmediği anlaşılırsa geri konur
            std::vector<OcrWord>     putAsideWords;
            std::vector<std::string> putAsideLines;
            u64  wasteBackoffUntilNs = 0; // Boşa giden (NoText/SameText) OCR sonrası artan kota kalkanı

            g_liveAdvanceHint.store(false, std::memory_order_release);

            while (!g_liveStop.load(std::memory_order_acquire)) {
                if (tsl::hlp::waitWhileSleeping(150'000'000ULL)) continue;
                const u64  loopNowNs   = armTicksToNs(armGetSystemTick());
                const bool hotkeyHit   = g_quickTrigger.exchange(false, std::memory_order_acq_rel);
                const bool advanceHit  = g_liveAdvanceHint.exchange(false, std::memory_order_acq_rel);
                bool       forced      = false;

                if (hotkeyHit) {
                    // Canlı Modda kısayol (L3+R3): Tek tuşla Duraklat / Devam Et (Savaşta/Gezerken 0 Token!)
                    const bool nowPaused = !g_livePaused.load(std::memory_order_acquire);
                    g_livePaused.store(nowPaused, std::memory_order_release);
                    if (nowPaused) {
                        clearLiveBoxes();
                        lastOcrKey.clear();
                        prevSig->valid     = false;
                        lastOcrSig->valid  = false;
                        *currMask          = TemporalMask{};
                        *lastOcrMask       = TemporalMask{};
                        state              = LiveState::Idle;
                        missingRoiTicks    = 0;
                        g_livePhase.store(0, std::memory_order_release);
                        liveSleepMs(LiveIdleStepMs, false);
                        continue;
                    } else {
                        // Devam edildi -> anında yeni kareyi kontrol et ve kalkanı sıfırla!
                        wasteBackoffUntilNs = 0;
                        forced = true;
                    }
                }

                if (g_livePaused.load(std::memory_order_acquire)) {
                    g_livePhase.store(0, std::memory_order_release);
                    liveSleepMs(140, false);
                    continue;
                }

                if (advanceHit) {
                    lastAdvanceNs = loopNowNs;
                    // Kullanıcı A/B'ye bastı (diyalog açtı/geçti) -> eski boşa-OCR kalkanını anında kaldır!
                    wasteBackoffUntilNs = 0;
                    consecutiveWaste   = 0;
                }
                const bool recentAdvance = (lastAdvanceNs != 0 && (loopNowNs - lastAdvanceNs) < 1'200'000'000ULL);

                // Sabit scratch tamponuna doğrudan oyun karesini çek (0 malloc / 0 realloc / 0 free!)
                if (!captureWithRecovery(scratch, 1)) {
                    if (g_liveStop.load(std::memory_order_acquire)) break;
                    if (!scratch.ready()) {
                        tsl::clearGlyphCacheNow.store(true, std::memory_order_release);
                        HttpClient::releaseIdleMemory();
                    }
                    capWatch.failed();
                    liveSleepMs(120, true);
                    continue;
                }
                capWatch.ok();

                const bool sigOk = ScreenshotCapture::computeRegionSignatureFromRaw(
                    scratch.rawJpeg, scratch.rawJpegLen,
                    g_liveUseRegion, g_liveRx, g_liveRy, g_liveRw, g_liveRh, *currSig, &scratch);
                bool runOcrNow = forced || !sigOk;

                if (!runOcrNow) {
                    const FrameDiff liveStep = prevSig->valid
                        ? ScreenshotCapture::compareFrameSignatures(*currSig, *prevSig)
                        : FrameDiff{};
                    const bool stepBgMoving = prevSig->valid && (liveStep.changedBgRatio > bgMotionTh);
                    if (stepBgMoving) lastBgMoveNs = loopNowNs;

                    // Sıkı Hareket Kilidi:
                    // - Sahne hareket ederken (yürüme/savaş) veya yeni durmuşken (<500ms, A/B yoksa) 3 ardışık sabit kare iste ->
                    //   her adımda/dönüşte yanlış tetiklemeyi keser, yalnızca gerçek sabit savaş altyazısını geçirir!
                    // - Sakin sahnede (RPG/VN/Menü) veya A/B sonrası 2 kare (~150-230ms) ile anında tepki verir!
                    const bool recentlyStopped = !stepBgMoving && !recentAdvance &&
                                                 (lastBgMoveNs != 0) &&
                                                 ((loopNowNs - lastBgMoveNs) < 500'000'000ULL);
                    const int reqMaskAge = (state == LiveState::Idle && (stepBgMoving || recentlyStopped)) ? 3 : 2;
                    ScreenshotCapture::updateTemporalMask(*currSig, *prevSig, reqMaskAge, minRunLen, *currMask);

                    // 1) Ekranda hiç keskin çizgi kalmadıysa kutuları anında temizle (0 API!)
                    if (currSig->activeStrokeCells < minPresence) {
                        if (hasLiveBoxes()) {
                            clearLiveBoxes();
                            lastOcrKey.clear();
                        }
                        lastOcrSig->valid  = false;
                        lastOcrMask->valid = false;
                        *prevSig           = *currSig;
                        state              = LiveState::Idle;
                        stableCount        = 0;
                        missingRoiTicks    = 0;
                        firstFrame         = false;
                        g_livePhase.store(0, std::memory_order_release);
                        liveSleepMs(LiveIdleStepMs, true);
                        continue;
                    }

                    // 2) İlk kare: 75ms'lik tek referans karesi al ki hareketli 3D çimen/aksiyon açılışta hemen elensin!
                    if (firstFrame) {
                        *prevSig = *currSig;
                        firstFrame = false;
                        liveSleepMs(LiveSettleStepMs, true);
                        continue;
                    }

                    const bool boxesUp     = hasLiveBoxes();
                    const int  reqMinCells = boxesUp ? changeCellsActive : changeCellsEmpty;
                    const float reqMinRatio = boxesUp
                        ? (recentAdvance ? 0.10f : changeRatioActive)
                        : changeRatioEmpty;

                    // Ekranda kutular varken mevcut altyazı/diyalog ROI'sinde sabit harf kalmadıysa (2 kare üst üste)
                    // altyazı gerçekten kaybolmuştur -> kutuları temizle (savaşta altyazı duruyorsa ASLA silme!)
                    if (boxesUp && state == LiveState::Idle) {
                        float tx0 = 0.0f, ty0 = 0.0f, tx1 = 1.0f, ty1 = 1.0f;
                        if (getLiveTextRoi(tx0, ty0, tx1, ty1)) {
                            const int roiStable = ScreenshotCapture::countMaskedCellsInRoi(*currMask, tx0, ty0, tx1, ty1);
                            if (roiStable < 2) {
                                missingRoiTicks++;
                                if (missingRoiTicks >= 2) {
                                    clearLiveBoxes();
                                    lastOcrKey.clear();
                                    lastOcrSig->valid  = false;
                                    lastOcrMask->valid = false;
                                    missingRoiTicks    = 0;
                                }
                            } else {
                                missingRoiTicks = 0;
                            }
                        }
                    } else {
                        missingRoiTicks = 0;
                    }

                    const u64 idleStepMs   = recentAdvance ? 30 : LiveIdleStepMs;
                    const u64 settleStepMs = recentAdvance ? 25 : LiveSettleStepMs;

                    // Hem Idle hem Settling'de ortak Harf-Darbesi + Onaylı Konuşma Kutusu ROI doğrulayıcı:
                    // - Hareket hâlinde/hemen sonrasında gevşek eşiklerle ASLA tetiklemez;
                    // - Ekranda onaylı konuşma kutusu varken doğrudan ROI'yi izler -> konuşma değişince asla takılmaz!
                    auto evaluateMaskedChange = [&](FrameDiff& outFullDiff, FrameDiff& outRoiDiff, bool& outHasRoi) -> bool {
                        outFullDiff = {};
                        outRoiDiff  = {};
                        outHasRoi   = false;
                        const int minFreshCells = g_liveUseRegion ? 6 : 12;
                        if (!lastOcrSig->valid || !lastOcrMask->valid) {
                            return currMask->activeCells >= minFreshCells;
                        }

                        outFullDiff = ScreenshotCapture::compareMaskedSignatures(*currSig, *currMask, *lastOcrSig, *lastOcrMask);
                        const bool calmScene = (!stepBgMoving && !recentlyStopped);
                        const float effRatio = calmScene ? reqMinRatio : std::max(reqMinRatio, 0.22f);
                        // Yoğun sabit metinli sahnelerde (örn. Death and Taxes, 180+ harf hücresi) oran seyrelmesine karşı
                        // yalnızca sakin sahnede yüksek mutlak yeni harf eşiği (36+) kabul et!
                        const bool denseStaticNewText = calmScene && (lastOcrMask->activeCells >= 180) &&
                                                        (outFullDiff.changedStrokeCells >= 36);
                        bool fullChanged =
                            (outFullDiff.changedStrokeCells >= reqMinCells && outFullDiff.strokeDiffRatio >= effRatio) ||
                            denseStaticNewText;

                        bool roiChanged = false;
                        float ex0 = 0.0f, ey0 = 0.0f, ex1 = 1.0f, ey1 = 1.0f;
                        if (boxesUp) {
                            float rx0 = 0.0f, ry0 = 0.0f, rx1 = 1.0f, ry1 = 1.0f;
                            if (getLiveTextRoi(rx0, ry0, rx1, ry1)) {
                                outHasRoi = true;
                                // Aynı konuşma kutusunda daha uzun/kısa cümleleri de yakalamak için yatay/dikey hafif genişlet
                                ex0 = std::clamp(rx0 - 0.10f, 0.0f, 1.0f);
                                ey0 = std::clamp(ry0 - 0.025f, 0.0f, 1.0f);
                                ex1 = std::clamp(rx1 + 0.10f, 0.0f, 1.0f);
                                ey1 = std::clamp(ry1 + 0.025f, 0.0f, 1.0f);
                            }
                        } else if (state == LiveState::Settling && settleHasRoi) {
                            // Idle'da eski kutuyu anında temizlediysek Settling son kontrolünde aynı kutu ROI'sini koru!
                            outHasRoi = true;
                            ex0 = settleRx0; ey0 = settleRy0; ex1 = settleRx1; ey1 = settleRy1;
                        }
                        if (outHasRoi) {
                            outRoiDiff = ScreenshotCapture::compareMaskedSignaturesRoi(
                                *currSig, *currMask, *lastOcrSig, *lastOcrMask, ex0, ey0, ex1, ey1);
                            const int   roiMinCells = g_liveUseRegion ? 4 : 6;
                            const float roiMinRatio = recentAdvance ? 0.12f : 0.16f;
                            roiChanged = (outRoiDiff.changedStrokeCells >= roiMinCells &&
                                          outRoiDiff.strokeDiffRatio    >= roiMinRatio);

                            // ROI içi harfler hiç değişmediyse ve dışarıda büyük yeni sabit bir metin bloğu da oluşmadıysa yoksay
                            if (!roiChanged && fullChanged && boxesUp && !recentAdvance) {
                                const bool grewNewBlock = calmScene &&
                                    (currMask->activeCells >= lastOcrMask->activeCells + 16) &&
                                    (outFullDiff.changedStrokeCells >= 28);
                                if (!grewNewBlock) {
                                    fullChanged = false;
                                }
                            }
                        }
                        return roiChanged || fullChanged;
                    };

                    if (state == LiveState::Idle) {
                        // Sabit yatay harf şeridi yoksa (koşma/savaş/kamera dönüşü -> 3D kenarlar maskede 0!): 0 API!
                        if (currMask->activeCells < minPresence) {
                            *prevSig = *currSig;
                            g_livePhase.store(0, std::memory_order_release);
                            liveSleepMs(idleStepMs, true);
                            continue;
                        }

                        // Yalnızca zamansal sabitlik maskesindeki harf hücrelerini (+ aktif konuşma kutusu ROI'sini) kıyasla!
                        FrameDiff ocrDiff{};
                        FrameDiff roiMaskDiff{};
                        bool hasRoi = false;
                        bool textChanged = evaluateMaskedChange(ocrDiff, roiMaskDiff, hasRoi);

                        // Boşa giden OCR (NoText / SameText) sonrası kota kalkanı aktifse:
                        // Yalnızca belirgin yeni sabit metin (≥%40 veya konuşma kutusu ROI ≥%30) gelirse veya A/B basılırsa delinsin!
                        if (textChanged && loopNowNs < wasteBackoffUntilNs) {
                            const bool massiveNewBox = (lastOcrSig->valid && lastOcrMask->valid &&
                                                        ((ocrDiff.strokeDiffRatio >= 0.40f && ocrDiff.changedStrokeCells >= reqMinCells) ||
                                                         (hasRoi && roiMaskDiff.strokeDiffRatio >= 0.30f && roiMaskDiff.changedStrokeCells >= 6)));
                            if (!massiveNewBox) {
                                textChanged = false;
                            }
                        }

                        if (!textChanged) {
                            *prevSig = *currSig;
                            g_livePhase.store(0, std::memory_order_release);
                            liveSleepMs(idleStepMs, true);
                            continue;
                        }

                        // Settling sırasında eski kutuyu temizlesek bile son doğrulamada kullanabilmek için konuşma kutusu ROI'sini sakla
                        settleHasRoi = false;
                        if (boxesUp) {
                            float rx0 = 0.0f, ry0 = 0.0f, rx1 = 1.0f, ry1 = 1.0f;
                            if (getLiveTextRoi(rx0, ry0, rx1, ry1)) {
                                settleHasRoi = true;
                                settleRx0 = std::clamp(rx0 - 0.10f, 0.0f, 1.0f);
                                settleRy0 = std::clamp(ry0 - 0.025f, 0.0f, 1.0f);
                                settleRx1 = std::clamp(rx1 + 0.10f, 0.0f, 1.0f);
                                settleRy1 = std::clamp(ry1 + 0.025f, 0.0f, 1.0f);
                            }
                        }

                        // Gerçek yeni sabit yazı algılandı! Büyük değişimde veya konuşma kutusu içi değişimde eski kutuyu anında temizle (0ms)
                        const bool clearOldNow = recentAdvance || ocrDiff.strokeDiffRatio >= 0.30f ||
                                                 (hasRoi && roiMaskDiff.strokeDiffRatio >= 0.22f);
                        putAsideWords.clear();
                        putAsideLines.clear();
                        if (boxesUp && clearOldNow) {
                            {
                                std::lock_guard<std::mutex> lk(g_liveMutex);
                                putAsideWords = g_liveWords;
                                putAsideLines = g_liveTranslated;
                            }
                            clearLiveBoxes();
                        }

                        // Daktilo akışı & sabitlik doğrulaması için SETTLING durumuna geç (0 token!)
                        *prevSig       = *currSig;
                        prevMaskActive = currMask->activeCells;
                        state          = LiveState::Settling;
                        stableCount    = 0;
                        settleStartNs  = loopNowNs;
                        peakCells      = currSig->activeStrokeCells;
                        growTicks      = 0;
                        lastGrowNs     = loopNowNs;
                        partialRetries = 0;
                        g_livePhase.store(3, std::memory_order_release);
                        liveSleepMs(settleStepMs, false);
                        continue;
                    } else {
                        // ─── STATE: SETTLING (AKSİYONDA SABİT ALTYAZIYI YAKALAR, DAKTİLO BİTENE KADAR BEKLER!) ───
                        *prevSig = *currSig;
                        const u64 settledMs = (loopNowNs - settleStartNs) / 1'000'000ULL;

                        if (currMask->activeCells < minPresence) {
                            // Sabit maske kaybolduysa: sakin sahnede daktilo geçişine kısa tolerans ver, aksiyonda hemen iptal et!
                            if (!stepBgMoving && currSig->activeStrokeCells >= minPresence && settledMs < 400) {
                                prevMaskActive = currMask->activeCells;
                                liveSleepMs(settleStepMs, false);
                                continue;
                            }
                            state = LiveState::Idle;
                            stableCount = 0;
                            g_livePhase.store(0, std::memory_order_release);
                            liveSleepMs(idleStepMs, true);
                            continue;
                        }

                        if (stepBgMoving) {
                            // Savaş/koşma sırasında 3D arka plan hareket etse bile SABİT MASKELİ ALTYAZI durduysa çevir!
                            const bool maskGrowing = (currMask->activeCells > prevMaskActive + 4);
                            prevMaskActive = std::max(prevMaskActive, currMask->activeCells);
                            if (maskGrowing) growTicks++;
                            if (maskGrowing && settledMs < (growTicks >= 3 ? LiveSettleTypingMaxMs : LiveSettleMaxMs)) {
                                stableCount = 0;
                                g_livePhase.store(3, std::memory_order_release);
                                liveSleepMs(settleStepMs, false);
                                continue;
                            }
                        } else {
                            // Sakin sahne (RPG / VN / Menü): harfler akıyorsa (daktilo) bitmesini bekle.
                            // "Uzuyor" = şimdiye dek görülen EN ÇOK harften de fazla harf var. Yanıp sönen ok, su, ateş gibi
                            // kıpırtılar yeni rekor kırmadığı için artık beklemeyi uzatmaz; süre her durumda sınırlıdır.
                            // Ağır yazan oyunda bir adımda tek harf gelir (2-3 hücre): sahne kıpırtısızsa onu da say.
                            const int  growNeed    = (liveStep.changedBgRatio < 0.02f) ? 2 : 4;
                            const bool textGrowing = (currSig->activeStrokeCells >= peakCells + growNeed);
                            if (textGrowing) { peakCells = currSig->activeStrokeCells; growTicks++; lastGrowNs = loopNowNs; }
                            // Geçiş animasyonu (kutu açılıyor/kararma): ekrandaki çizgilerin üçte biri birden değişiyor
                            const bool transition  = (liveStep.changedStrokeCells >= std::max(22, liveStep.activeStrokeUnion / 3));
                            const bool strokeMoving = textGrowing || transition;
                            prevMaskActive = currMask->activeCells;
                            const u64 maxSettleMs = (growTicks >= 3) ? LiveSettleTypingMaxMs : LiveSettleMaxMs;

                            // Harf harf yazıldığı kesinleşti: son harften sonra oyunun duraksaması kadar sessizlik bekle
                            if (growTicks >= 2 && settledMs < LiveTypingMaxMs &&
                                (loopNowNs - lastGrowNs) / 1'000'000ULL < pace.stillNeededMs()) {
                                stableCount = 0;
                                g_livePhase.store(3, std::memory_order_release);
                                liveSleepMs(settleStepMs, false);
                                continue;
                            }

                            if (strokeMoving && settledMs < maxSettleMs) {
                                stableCount = 0;
                                g_livePhase.store(3, std::memory_order_release);
                                liveSleepMs(settleStepMs, false);
                                continue;
                            }

                            stableCount++;
                            const int reqStable = (growTicks >= 2) ? 2 : 1;
                            if (stableCount < reqStable && settledMs < maxSettleMs) {
                                liveSleepMs(settleStepMs, false);
                                continue;
                            }
                        }

                        // Son doğrulama: kararlı sabit yazı maskesi (veya konuşma kutusu ROI'si) gerçekten değişti mi?
                        {
                            FrameDiff finalFull{}, finalRoi{};
                            bool finalHasRoi = false;
                            if (!evaluateMaskedChange(finalFull, finalRoi, finalHasRoi)) {
                                if (!putAsideWords.empty() && !hasLiveBoxes()) {
                                    std::lock_guard<std::mutex> lk(g_liveMutex);
                                    g_liveWords      = std::move(putAsideWords);
                                    g_liveTranslated = std::move(putAsideLines);
                                    g_liveDataVersion.fetch_add(1, std::memory_order_acq_rel);
                                }
                                putAsideWords.clear();
                                putAsideLines.clear();
                                state = LiveState::Idle;
                                stableCount = 0;
                                g_livePhase.store(0, std::memory_order_release);
                                liveSleepMs(idleStepMs, true);
                                continue;
                            }
                        }

                        // Güvenlik soğuması
                        const u64 nowNs    = armTicksToNs(armGetSystemTick());
                        const u64 minGapNs = recentAdvance ? 100'000'000ULL : LiveOcrCooldownNs;
                        g_lastSettleMs = static_cast<unsigned>((nowNs - settleStartNs) / 1'000'000ULL);
                        if (lastOcrNs != 0 && (nowNs - lastOcrNs) < minGapNs) {
                            const u64 remMs = std::min<u64>(250, ((minGapNs - (nowNs - lastOcrNs)) / 1'000'000ULL) + 15);
                            liveSleepMs(remMs, false);
                        }

                        // Hazır! Gerçek, sabit ve yeni cümleyi tek seferde OCR + Çeviri'ye gönder!
                        runOcrNow = true;
                    }
                }

                // ─── OCR + ÖNBELLEKLİ ÇEVİRİ (MASKELİ KIRPMA) ───
                state = LiveState::Idle;
                stableCount = 0;
                missingRoiTicks = 0;
                settleHasRoi = false;
                firstFrame  = false;

                Screenshot shot;
                float rx = g_liveUseRegion ? g_liveRx : 0.0f;
                float ry = g_liveUseRegion ? g_liveRy : 0.0f;
                float rw = g_liveUseRegion ? g_liveRw : 1.0f;
                float rh = g_liveUseRegion ? g_liveRh : 1.0f;
                bool useCrop = g_liveUseRegion;
                // Küçük dosya için yalnızca sabit yazı maskesinin bulunduğu alanı kırp
                if (!useCrop && sigOk) {
                    float arx = 0, ary = 0, arw = 1, arh = 1;
                    if (!forced && currMask->valid && currMask->activeCells >= minPresence &&
                        ScreenshotCapture::computeMaskedBounds(*currMask, arx, ary, arw, arh)) {
                        useCrop = true;
                        rx = arx; ry = ary; rw = arw; rh = arh;
                    } else if (ScreenshotCapture::computeActiveStrokeBounds(*currSig, arx, ary, arw, arh)) {
                        useCrop = true;
                        rx = arx; ry = ary; rw = arw; rh = arh;
                    }
                }

                // Kırpma öncesi boş heap < 480 KB ise boştaki TLS/Font önbelleğini hemen boşalt (0 OOM!)
                auto memPre = getOverlayMemoryInfo();
                if (memPre.freeBytes > 0 && memPre.freeBytes < (480ULL * 1024ULL)) {
                    DebugLog::log("RAM", "Kirma oncesi dusuk RAM (%lluKB) -> bos TLS/Font temizlendi",
                                  static_cast<unsigned long long>(memPre.freeBytes / 1024ULL));
                    HttpClient::releaseIdleMemory();
                    tsl::clearGlyphCacheNow.store(true, std::memory_order_release);
                }

                if (!ScreenshotCapture::extractShotFromScratch(scratch, useCrop, rx, ry, rw, rh, true, shot)) {
                    DebugLog::log("ERR", "extractShotFromScratch basarisiz -> faz 0'a sifirlandi");
                    if (sigOk) {
                        *lastOcrSig = *currSig;
                        *prevSig    = *currSig;
                        if (currMask->valid && currMask->activeCells >= minPresence) {
                            *lastOcrMask = *currMask;
                        } else {
                            ScreenshotCapture::seedTemporalMaskFromSignature(*currSig, minRunLen, *lastOcrMask);
                            *currMask = *lastOcrMask;
                        }
                    }
                    wasteBackoffUntilNs = loopNowNs + LiveWasteBackoffNs;
                    g_livePhase.store(0, std::memory_order_release);
                    tsl::clearGlyphCacheNow.store(true, std::memory_order_release);
                    HttpClient::releaseIdleMemory();
                    liveSleepMs(LiveIdleStepMs, false);
                    continue;
                }

                // OCR yanıtı beklenirken yazı uzadıysa okunan metin yarımdır: çevirme, bitmesini bekle.
                // Yalnızca harf harf yazdığı bilinen oyunda (ve oturumun ilk birkaç çevirisinde) bakılır.
                const bool typedNow   = growTicks >= 2;
                const bool watchTyping = !forced && sigOk && partialRetries < 4 &&
                                         (typedNow || pace.waitMs > 0 || pace.translated < 3);
                auto grewMeanwhile = [&]() -> bool {
                    if (!watchTyping || !ScreenshotCapture::captureGameOnlyInto(scratch)) return false;
                    if (!ScreenshotCapture::computeRegionSignatureFromRaw(
                            scratch.rawJpeg, scratch.rawJpegLen,
                            g_liveUseRegion, g_liveRx, g_liveRy, g_liveRw, g_liveRh, *prevSig, &scratch)) return false;
                    const FrameDiff d = ScreenshotCapture::compareFrameSignatures(*prevSig, *currSig);
                    return d.changedBgRatio < 0.05f && d.changedStrokeCells >= 3 &&
                           prevSig->activeStrokeCells >= currSig->activeStrokeCells + 3;
                };
                LiveOcrOutcome out = executeInGameOcrAndTranslate(std::move(shot), rx, ry, rw, rh, lastOcrKey, consecutiveErrors, !forced,
                                                                  false, grewMeanwhile);
                if (g_liveStop.load(std::memory_order_acquire)) break;

                lastOcrNs = armTicksToNs(armGetSystemTick());
                if (out == LiveOcrOutcome::StillTyping) {
                    pace.early();
                    partialRetries++;
                    state          = LiveState::Settling;
                    settleStartNs  = lastOcrNs;
                    lastGrowNs     = lastOcrNs;
                    peakCells      = prevSig->activeStrokeCells;
                    prevMaskActive = currMask->activeCells;
                    growTicks      = 3;
                    g_livePhase.store(3, std::memory_order_release);
                    continue;
                }
                if (out == LiveOcrOutcome::NewTranslation) {
                    const bool typedOn = textTypedOn(lastOcrKey, prevText);
                    prevText = lastOcrKey;
                    if (typedOn) pace.early(); // bir önceki çeviri bu cümlenin yarısıymış
                    pace.finished(typedNow || typedOn);
                }
                partialRetries = 0;
                growTicks      = 0;
                if (out == LiveOcrOutcome::Error) {
                    if (g_liveConfig.bridgeEnabled) break;
                    // Hatayı okunaklı göster, üst üste hatada beklemeyi katla (1.5 -> 3 -> 6 -> 12 sn)
                    const u64 waitMs = LiveErrorDelayMs << std::clamp(consecutiveErrors - 1, 0, 3);
                    liveSleepMs(LiveErrorDelayMs, false);
                    if (g_livePhase.load(std::memory_order_acquire) == 2) {
                        g_livePhase.store(0, std::memory_order_release);
                    }
                    if (waitMs > LiveErrorDelayMs) liveSleepMs(waitMs - LiveErrorDelayMs, consecutiveErrors < 3);
                } else {
                    if (sigOk) {
                        *lastOcrSig = *currSig;
                        *prevSig    = *currSig;
                        if (currMask->valid && currMask->activeCells >= minPresence) {
                            *lastOcrMask = *currMask;
                        } else {
                            ScreenshotCapture::seedTemporalMaskFromSignature(*currSig, minRunLen, *lastOcrMask);
                            *currMask = *lastOcrMask;
                        }
                    }
                    if (out == LiveOcrOutcome::NoText || out == LiveOcrOutcome::SameText) {
                        // Boşa OCR gitti: ilkinde kısa bekle, üst üste olursa katla (1 -> 2 -> 4 sn)
                        consecutiveWaste++;
                        wasteBackoffUntilNs = lastOcrNs + (LiveWasteBackoffNs << std::min(consecutiveWaste - 1, 2));
                    } else {
                        consecutiveWaste   = 0;
                        wasteBackoffUntilNs = 0;
                    }
                    liveSleepMs(LiveIdleStepMs, true);
                }
            }
        }

        scratch.release();
    }

}

void runInGameWorker(void*) {
    HttpClient::setCancelFlag(&g_liveStop);
    liveSleepMs(80);

    // Köprü ve bulut motorları ayrıdır; ayar oyun içinde diskten değişirse kapanmak yerine diğerine geç
    while (!g_liveStop.load(std::memory_order_acquire)) {
        const bool bridge = g_liveConfig.bridgeEnabled;
        if (!bridge) runCloudWorker();
        else if (g_liveAutoMode.load(std::memory_order_acquire)) runBridgeStreamWorker();
        else runBridgeHotkeyWorker();

        if (g_liveStop.load(std::memory_order_acquire) || g_liveConfig.bridgeEnabled == bridge) break;
        clearLiveBoxes();
        DebugLog::log("WORK", "Motor degisti: %s", g_liveConfig.bridgeEnabled ? "kopru" : "bulut");
    }

    flushTranslationCache(1);
    ScreenshotCapture::releaseSessionBuffers();
    HttpClient::setCancelFlag(nullptr);
    g_livePhase.store(0, std::memory_order_release);
    g_liveStop.store(true, std::memory_order_release);
    g_liveFinished.store(true, std::memory_order_release);
}

void closeLiveWorkerImpl() {
    if (!g_liveThreadOpen) {
        ScreenshotCapture::releaseSessionBuffers();
        return;
    }
    g_liveStop.store(true, std::memory_order_release);
    threadWaitForExit(&g_liveThread);
    threadClose(&g_liveThread);
    g_liveThreadOpen = false;
    {
        std::lock_guard<std::mutex> lk(g_liveMutex);
        g_liveWords.clear();      g_liveWords.shrink_to_fit();
        g_liveTranslated.clear(); g_liveTranslated.shrink_to_fit();
    }
    ScreenshotCapture::releaseSessionBuffers();
    HttpClient::releaseIdleMemory();
    DebugLog::log("WORK", "Oyun ici motor durduruldu");
}

bool liveWorkerBusy() {
    if (g_liveThreadOpen && g_liveFinished.load(std::memory_order_acquire)) {
        closeLiveWorkerImpl();
    }
    return g_liveThreadOpen;
}

bool startInGameWorker(bool autoLive, bool translateImmediately) {
    if (liveWorkerBusy()) return false;
    reloadConfigFromDisk();
    g_liveConfig = g_config;
    struct stat cfgSt{};
    if (stat("sdmc:/config/translate/config.ini", &cfgSt) == 0) {
        g_liveConfigMtime = cfgSt.st_mtime;
        g_liveConfigSize  = cfgSt.st_size;
    } else {
        g_liveConfigMtime = 0;
        g_liveConfigSize  = 0;
    }
    g_liveAutoMode.store(autoLive, std::memory_order_release);
    g_livePaused.store(false, std::memory_order_release);
    g_quickHotkeyMask.store(getQuickHotkeyMask(g_config.quickHotkey), std::memory_order_release);
    g_quickTrigger.store(translateImmediately, std::memory_order_release);
    g_liveUseRegion = (g_config.translateMode == "region");
    g_liveRx = g_config.regionX;
    g_liveRy = g_config.regionY;
    g_liveRw = g_config.regionW;
    g_liveRh = g_config.regionH;

    {
        std::lock_guard<std::mutex> lk(g_liveMutex);
        g_liveWords.clear();
        g_liveTranslated.clear();
        g_liveError.clear();
    }
    g_liveDataVersion.fetch_add(1, std::memory_order_acq_rel);
    g_livePhase.store(translateImmediately ? 1 : 0, std::memory_order_release);
    g_liveStop.store(false, std::memory_order_release);
    g_liveFinished.store(false, std::memory_order_release);

    // 1280x720 FB açıldıktan HEMEN SONRA ve ilk OCR/Font çizilmeden ÖNCE 512 KB oturum havuzunu 1 kez ayır!
    ScreenshotCapture::allocateSessionBuffers();

    // Öncelik 0x3B (59): Core 3 üzerindeki HOS sistem tuşları (Home/Güç/Ses/SS) ve UltraHand (0x2C) HER ZAMAN önceliklidir!
    Result rc = threadCreate(&g_liveThread, runInGameWorker, nullptr, nullptr, 0x20000, 0x3B, -2);
    if (R_FAILED(rc)) {
        DebugLog::log("ERR", "threadCreate basarisiz: rc=0x%08X", rc);
        ScreenshotCapture::releaseSessionBuffers();
        g_liveStop.store(true, std::memory_order_release);
        g_liveFinished.store(true, std::memory_order_release);
        return false;
    }
    if (R_FAILED(threadStart(&g_liveThread))) {
        DebugLog::log("ERR", "threadStart basarisiz");
        threadClose(&g_liveThread);
        ScreenshotCapture::releaseSessionBuffers();
        g_liveStop.store(true, std::memory_order_release);
        g_liveFinished.store(true, std::memory_order_release);
        return false;
    }
    g_liveThreadOpen = true;
    DebugLog::log("WORK", "Oyun ici motor basladi: canli=%d mod=%s bolge=%d",
                  autoLive ? 1 : 0, g_config.translateMode.c_str(), g_liveUseRegion ? 1 : 0);
    return true;
}

class InGameOverlayGui : public tsl::Gui {
    struct ClassicCard {
        std::string fullTr;
        std::string fullOrig;
        std::vector<std::string> trLines;
        std::vector<std::string> origLines;
        bool trRtl = false, origRtl = false;
        s32 y = 0;
        s32 h = 0;
    };

    std::vector<LaidOutBox>  m_boxes;
    std::vector<ClassicCard> m_classicCards;
    uint64_t m_builtVersion = 0;
    int      m_boxFadeStep  = 4;
    bool m_autoLive = true;
    bool m_classicList = false;
    bool m_started = false;
    bool m_retried = false;
    int  m_waitFrames = 0;
    int  m_hintFrames = 0;
    bool m_hintIsClose = false;

    // Klasik Liste dokunmatik kaydırma + detay + geçici TV odağı durumu
    float m_classicScrollY = 0.0f;
    float m_classicMaxScrollY = 0.0f;
    int   m_detailIdx = -1;
    float m_detailScrollY = 0.0f;
    float m_detailMaxScrollY = 0.0f;
    std::vector<std::string> m_detailTrLines;
    std::vector<std::string> m_detailOrigLines;
    bool  m_controllerFocus = false;
    int   m_selectedIdx = 0;

    bool  m_touchActive = false;
    s32   m_touchStartX = 0;
    s32   m_touchStartY = 0;
    s32   m_touchLastY  = 0;
    bool  m_touchMoved  = false;

    static constexpr u32 kClsSubFs   = 15;
    static constexpr s32 kClsLineGap = 6;
    static u32 classicMainFs() {
        return (g_config.overlayFontScale == "small") ? 17 : (g_config.overlayFontScale == "large" ? 22 : 19);
    }
    int  m_shownPhase   = 0; // durum kutusunda yazan aşama
    u64  m_phaseSinceNs = 0;
    u64  m_emptySinceNs = 0; // Klasik Liste: yazı kaybolduktan sonra liste kısa süre durur

    // Sol kenardan kaydırma (Swipe -> TranslateNX ana menü) + UltraHand çıkış bilgisi
    std::string m_uhComboLabel;
    bool        m_swipeTracking = false;
    s32         m_swipeStartX   = 0;
    s32         m_swipeStartY   = 0;
    u64         m_swipeStartNs  = 0;

    void setControllerFocus(bool enabled) {
        if (m_controllerFocus == enabled) return;
        m_controllerFocus = enabled;
        g_classicFocusActive.store(enabled, std::memory_order_release);
        tsl::hlp::requestForeground(enabled);
    }

    void openDetailCard(int idx) {
        if (idx < 0 || idx >= static_cast<int>(m_classicCards.size())) return;
        m_detailIdx = idx;
        m_detailScrollY = 0.0f;
        const float wrapW = static_cast<float>(std::min<s32>(tsl::cfg::FramebufferWidth, 448) - 2 * kClsPadX);
        m_detailTrLines   = tsl::wrapText(m_classicCards[idx].fullTr, wrapW, "word", false, "", 0.0f, 22);
        m_detailOrigLines = tsl::wrapText(m_classicCards[idx].fullOrig, wrapW, "word", false, "", 0.0f, 17);
        if (m_detailTrLines.empty())   m_detailTrLines.push_back(m_classicCards[idx].fullTr);
        if (m_detailOrigLines.empty()) m_detailOrigLines.push_back(m_classicCards[idx].fullOrig);
        for (auto& ln : m_detailTrLines)   ln = RtlShaper::shapeLineForDisplay(ln, nullptr, m_classicCards[idx].trRtl ? 1 : 0);
        for (auto& ln : m_detailOrigLines) ln = RtlShaper::shapeLineForDisplay(ln, nullptr, m_classicCards[idx].origRtl ? 1 : 0);

        const s32 totalH = kClsPadY + 26 + static_cast<s32>(m_detailTrLines.size()) * 29 + 28 +
                           26 + static_cast<s32>(m_detailOrigLines.size()) * 24 + 16;
        m_detailMaxScrollY = std::max(0.0f, static_cast<float>(totalH - kClsViewH));
    }

    void ensureSelectedVisible() {
        if (m_selectedIdx < 0 || m_selectedIdx >= static_cast<int>(m_classicCards.size())) return;
        const auto& c = m_classicCards[m_selectedIdx];
        if (c.y < static_cast<s32>(m_classicScrollY)) {
            m_classicScrollY = static_cast<float>(c.y);
        } else if (c.y + c.h > static_cast<s32>(m_classicScrollY) + kClsViewH) {
            m_classicScrollY = static_cast<float>(c.y + c.h - kClsViewH);
        }
        m_classicScrollY = std::clamp(m_classicScrollY, 0.0f, m_classicMaxScrollY);
    }

    // Klasik Liste paneli: başlık (48) + liste + her zaman görünen alt şerit (44). Durum bilgisi alt şerittedir;
    // liste açıkken üstüne ayrı bir kutu çizilmez.
    static constexpr s32 kClsHeaderH = 48;
    static constexpr s32 kClsFooterH = 44;
    static constexpr s32 kClsViewTop = kClsHeaderH + 1;
    static constexpr s32 kClsViewH   = 720 - kClsViewTop - kClsFooterH;
    static constexpr s32 kClsPadX    = 18;   // yazıların sol / sağ payı
    static constexpr s32 kClsPadY    = 12;   // satır kartının üst / alt payı

    void drawClassicSidebar(tsl::gfx::Renderer* r, const tsl::Color& dotCol, const std::string& status) {
        const s32 panelW   = std::min<s32>(tsl::cfg::FramebufferWidth, 448);
        const s32 footerY  = 720 - kClsFooterH;
        const s32 textW    = panelW - 2 * kClsPadX;
        const bool detail  = m_detailIdx >= 0 && m_detailIdx < static_cast<int>(m_classicCards.size());
        const bool light   = (g_config.overlayBoxColor == "white");
        const tsl::Color accent(0x0, 0xD, 0xE, 0xF);
        const tsl::Color barCol(0x0, 0x1, 0x2, 0xF);
        const tsl::Color hair  = light ? tsl::Color(0x9, 0xA, 0xB, 0x9) : tsl::Color(0x4, 0x5, 0x6, 0x9);
        const tsl::Color txtCol = getOverlayTextColor(g_config);
        const tsl::Color subCol = light ? tsl::Color(0x4, 0x4, 0x5, 0xF) : tsl::Color(0x9, 0xB, 0xC, 0xF);

        r->drawRect(0, 0, panelW, 720, getOverlayBoxColor(g_config));

        // ─── Başlık ───
        r->drawRect(0, 0, panelW, kClsHeaderH, barCol);
        r->drawRect(0, kClsHeaderH, panelW, 1, m_controllerFocus ? accent : tsl::Color(0x3, 0x4, 0x5, 0xF));
        const std::string tip = detail ? L("Kapat", "Hide")
                              : (m_autoLive ? L("Canlı", "Live") : L("Kapat", "Hide"));
        const s32 tipW = std::min<s32>(r->getTextDimensions(tip, false, 15).first, panelW / 2 - 24);
        if (detail) {
            r->drawString(L("\u2039 Listeye Dön", "\u2039 Back to List"), false, kClsPadX, 31, 19, accent, panelW - 2 * kClsPadX);
        } else {
            drawTranslateNxLogo(r, 12, 10, false);
            r->drawString("TranslateNX", false, 68, 31, 20, tsl::Color(0xF, 0xF, 0xF, 0xF));
            r->drawString(tip, false, panelW - tipW - kClsPadX, 30, 15,
                          m_autoLive ? tsl::Color(0x2, 0xF, 0x6, 0xF) : tsl::Color(0xC, 0xD, 0xE, 0xF), tipW + 1);
        }

        // Sağdan sola yazılar panelin sağına yaslanır
        auto lineX = [&](const std::string& ln, bool rtl, u32 fs) -> s32 {
            return rtl ? std::max<s32>(kClsPadX, panelW - kClsPadX - r->getTextDimensions(ln, false, fs).first) : kClsPadX;
        };
        r->enableScissoring(0, kClsViewTop, panelW, kClsViewH);

        if (detail) {
            // ─── TEK METİN (dokunarak / kontrolcüyle kaydırılır) ───
            const auto& card = m_classicCards[m_detailIdx];
            s32 curY = kClsViewTop + kClsPadY - static_cast<s32>(m_detailScrollY);
            r->drawString(L("Çeviri", "Translation"), false, kClsPadX, curY + 16, 14, accent, textW);
            curY += 26;
            {
                tsl::gfx::Renderer::RawTextScope raw; // satırlar zaten sıralı
                for (const auto& ln : m_detailTrLines) {
                    r->drawString(ln, false, lineX(ln, card.trRtl, 22), curY + 22, 22, txtCol, textW);
                    curY += 29;
                }
            }
            curY += 14;
            r->drawRect(kClsPadX, curY, textW, 1, hair);
            curY += 14;
            r->drawString(L("Orijinal Metin", "Original Text"), false, kClsPadX, curY + 16, 14, subCol, textW);
            curY += 26;
            tsl::gfx::Renderer::RawTextScope raw;
            for (const auto& ln : m_detailOrigLines) {
                r->drawString(ln, false, lineX(ln, card.origRtl, 17), curY + 17, 17, subCol, textW);
                curY += 24;
            }
        } else {
            // ─── LİSTE ───
            const u32 mainFs = classicMainFs();
            for (size_t i = 0; i < m_classicCards.size(); ++i) {
                const auto& card = m_classicCards[i];
                const s32 topY = kClsViewTop + card.y - static_cast<s32>(m_classicScrollY);
                if (topY + card.h < kClsViewTop || topY > footerY) continue;

                if (m_controllerFocus && static_cast<int>(i) == m_selectedIdx) {
                    r->drawRect(0, topY, panelW, card.h, light ? tsl::Color(0x0, 0xB, 0xD, 0x5) : tsl::Color(0x0, 0x5, 0x7, 0x9));
                    r->drawRect(0, topY, 4, card.h, accent);
                }

                s32 curY = topY + kClsPadY;
                tsl::gfx::Renderer::RawTextScope raw; // satırlar zaten sıralı
                for (const auto& ln : card.trLines) {
                    r->drawString(ln, false, lineX(ln, card.trRtl, mainFs), curY + static_cast<s32>(mainFs), mainFs, txtCol, textW);
                    curY += static_cast<s32>(mainFs) + kClsLineGap;
                }
                curY += 3;
                for (const auto& ln : card.origLines) {
                    r->drawString(ln, false, lineX(ln, card.origRtl, kClsSubFs), curY + static_cast<s32>(kClsSubFs), kClsSubFs, subCol, textW);
                    curY += static_cast<s32>(kClsSubFs) + 5;
                }
                if (i + 1 < m_classicCards.size()) r->drawRect(kClsPadX, topY + card.h - 1, textW, 1, hair);
            }
        }

        r->disableScissoring();

        // Kaydırma çubuğu (taşan içerik varsa)
        const float activeScroll = detail ? m_detailScrollY : m_classicScrollY;
        const float activeMax    = detail ? m_detailMaxScrollY : m_classicMaxScrollY;
        if (activeMax > 0.0f) {
            const s32 barH = std::max(30, static_cast<s32>((kClsViewH * kClsViewH) / (kClsViewH + activeMax)));
            const s32 barY = kClsViewTop + 4 + static_cast<s32>((activeScroll / activeMax) * (kClsViewH - 8 - barH));
            r->drawRect(panelW - 6, barY, 3, barH, accent);
        }

        // ─── Alt şerit: durum + tuşlar ───
        r->drawRect(0, footerY, panelW, kClsFooterH, barCol);
        r->drawRect(0, footerY, panelW, 1, m_controllerFocus ? accent : tsl::Color(0x3, 0x4, 0x5, 0xF));
        std::string keys;
        if (m_controllerFocus) {
            keys = detail ? L("[\uE0AF\uE0B0] Kaydır   [B] Liste   [X] Kapat", "[\uE0AF\uE0B0] Scroll   [B] List   [X] Hide")
                          : L("[\uE0AF\uE0B0] Kaydır   [A] Detay   [B] Oyun   [X] Kapat", "[\uE0AF\uE0B0] Scroll   [A] Detail   [B] Game   [X] Hide");
        } else {
            keys = L("Çıkış: ", "Exit: ") + m_uhComboLabel + L(" / Sol Kaydır", " / Swipe Left");
        }
        r->drawRect(kClsPadX, footerY + 11, 7, 7, dotCol);
        r->drawString(status, false, kClsPadX + 14, footerY + 19, 14, tsl::Color(0xF, 0xF, 0xF, 0xF), textW - 14);
        r->drawString(keys, false, kClsPadX, footerY + 36, 12, tsl::Color(0x9, 0xB, 0xC, 0xF), textW);
        r->drawRect(panelW - 1, 0, 1, 720, m_controllerFocus ? accent : tsl::Color(0x3, 0x4, 0x5, 0xF));
    }

    // Canlı modda yazı değişirken eldeki liste, yenisi gelene kadar (en çok 1,5 sn) ekranda kalır.
    // Liste oyundaki yazının üstünü örtmediği için eski çeviri yanıltmaz; yanıp sönmesi rahatsız ederdi.
    bool holdClassicList() {
        const bool canHold = m_classicList && m_autoLive && !m_classicCards.empty() && !m_controllerFocus &&
                             !g_livePaused.load(std::memory_order_acquire) && !hasLiveBoxes();
        if (!canHold) { m_emptySinceNs = 0; return false; }
        const u64 now = armTicksToNs(armGetSystemTick());
        if (m_emptySinceNs == 0) m_emptySinceNs = now;
        const int phase = g_livePhase.load(std::memory_order_acquire);
        const u64 limit = (phase == 1 || phase == 3) ? 10'000'000'000ULL : 1'500'000'000ULL;
        if (now - m_emptySinceNs < limit) return true;
        m_emptySinceNs = 0;
        return false;
    }

    void drawOverlay(tsl::gfx::Renderer* r) {
        r->clearScreen();
        if (!m_classicList && tsl::cfg::FramebufferWidth < 1280) return;

        // Yeni çeviri geldiyse yerleşimi yalnızca 1 kez güncelle
        uint64_t curVer = g_liveDataVersion.load(std::memory_order_acquire);
        if (curVer != m_builtVersion && !holdClassicList()) {
            const bool hadContent = m_classicList ? !m_classicCards.empty() : !m_boxes.empty();
            std::vector<OcrWord> words;
            std::vector<std::string> translated;
            {
                std::lock_guard<std::mutex> lk(g_liveMutex);
                words = g_liveWords;
                translated = g_liveTranslated;
            }

            if (m_classicList) {
                m_classicCards.clear();
                m_boxes.clear();
                m_classicScrollY = 0.0f;
                m_detailIdx = -1;
                m_selectedIdx = 0;

                struct Pair { OcrWord w; std::string tr; };
                std::vector<Pair> items;
                size_t cnt = std::min(words.size(), translated.size());
                items.reserve(cnt);
                for (size_t i = 0; i < cnt; ++i) {
                    if (!translated[i].empty() && translated[i] != " ") {
                        items.push_back({words[i], translated[i]});
                    }
                }
                std::sort(items.begin(), items.end(), [](const Pair& a, const Pair& b) {
                    if (std::abs(a.w.y - b.w.y) < 0.05f) return a.w.x < b.w.x;
                    return a.w.y < b.w.y;
                });

                const u32 mainFs = classicMainFs();
                const float wrapW = static_cast<float>(std::min<s32>(tsl::cfg::FramebufferWidth, 448) - 2 * kClsPadX);
                s32 curY = 0;
                for (const auto& it : items) {
                    ClassicCard c;
                    c.fullTr    = it.tr;
                    c.fullOrig  = it.w.text;
                    c.trLines   = tsl::wrapText(it.tr, wrapW, "word", false, "", 0.0f, mainFs);
                    c.origLines = tsl::wrapText(it.w.text, wrapW, "word", false, "", 0.0f, kClsSubFs);
                    if (c.trLines.empty())   c.trLines.push_back(it.tr);
                    if (c.origLines.empty()) c.origLines.push_back(it.w.text);
                    c.trRtl   = RtlShaper::isRtlText(it.tr);
                    c.origRtl = RtlShaper::isRtlText(it.w.text);
                    for (auto& ln : c.trLines)   ln = RtlShaper::shapeLineForDisplay(ln, nullptr, c.trRtl ? 1 : 0);
                    for (auto& ln : c.origLines) ln = RtlShaper::shapeLineForDisplay(ln, nullptr, c.origRtl ? 1 : 0);
                    c.y = curY;
                    c.h = static_cast<s32>(c.trLines.size()) * (static_cast<s32>(mainFs) + kClsLineGap) + 3 +
                          static_cast<s32>(c.origLines.size()) * (static_cast<s32>(kClsSubFs) + 5) + 2 * kClsPadY;
                    curY += c.h;
                    m_classicCards.push_back(std::move(c));
                }
                m_classicMaxScrollY = std::max(0.0f, static_cast<float>(curY - kClsViewH));

                const bool openNow = !m_classicCards.empty();
                g_classicSidebarOpen.store(openNow, std::memory_order_release);
                if (!openNow && m_controllerFocus) {
                    setControllerFocus(false);
                }
            } else {
                m_classicCards.clear();
                g_classicSidebarOpen.store(false, std::memory_order_release);
                m_boxes = buildOnScreenBoxLayout(r, words, translated, g_config);
            }

            m_builtVersion = curVer;
            const bool hasContentNow = m_classicList ? !m_classicCards.empty() : !m_boxes.empty();
            if (!hadContent && hasContentNow) {
                m_boxFadeStep = 1; // 4 karelik (~65ms) ipek gibi yumuşak giriş!
            } else if (!hasContentNow) {
                m_boxFadeStep = 0;
            }
            if (!m_autoLive && !hadContent && hasContentNow) {
                m_hintFrames = 0;
                m_hintIsClose = true;
            }
        }

        if (!m_boxes.empty()) {
            if (m_boxFadeStep < 4) m_boxFadeStep++;
            drawOnScreenBoxes(r, m_boxes, g_config, m_boxFadeStep);
        }

        // Canlı modda aşama saniyede birkaç kez değişebilir: durum kutusunun yazısı ve genişliği titremesin diye
        // yeni aşama ancak kısa süre kalıcıysa yazılır (hata hemen görünür)
        const int livePhase = g_livePhase.load(std::memory_order_acquire);
        const u64 phaseNow  = armTicksToNs(armGetSystemTick());
        if (livePhase == m_shownPhase) {
            m_phaseSinceNs = phaseNow;
        } else if (!m_autoLive || livePhase == 2 || m_shownPhase == 2 || phaseNow - m_phaseSinceNs >= 400'000'000ULL) {
            m_shownPhase   = livePhase;
            m_phaseSinceNs = phaseNow;
        }
        const int phase = m_shownPhase;
        const bool hasContent = m_classicList ? !m_classicCards.empty() : !m_boxes.empty();
        const std::string hk = getQuickHotkeyLabel(g_config.quickHotkey);

        // Sürekli görünen kompakt, yarı saydam bilgi kutusu (rahatsız etmeyen zarif boyut)
        tsl::Color dotCol(0x2, 0xE, 0x5, 0xF);
        std::string line1;
        if (phase == 1) {
            dotCol = tsl::Color(0x0, 0xD, 0xF, 0xF);
            line1 = (m_autoLive && g_liveConfig.bridgeEnabled)
                ? (L("Köprüye bağlanıyor: ", "Connecting to bridge: ") + getBridgeDeviceDisplay())
                : L("Çevriliyor...", "Translating...");
        } else if (phase == 2) {
            dotCol = tsl::Color(0xF, 0x3, 0x3, 0xF);
            std::string errCopy;
            {
                std::lock_guard<std::mutex> lk(g_liveMutex);
                errCopy = g_liveError;
            }
            line1 = errCopy.empty() ? L("Çeviri Hatası", "Translation Error") : errCopy;
        } else if (phase == 3 && m_autoLive) {
            dotCol = tsl::Color(0xF, 0xC, 0x2, 0xF);
            line1 = L("Canlı • Yazı okunuyor...", "Live • Reading text...");
        } else if (m_autoLive && g_livePaused.load(std::memory_order_acquire)) {
            dotCol = tsl::Color(0xF, 0xC, 0x2, 0xF);
            line1 = g_liveConfig.bridgeEnabled
                ? L("Köprü Duraklatıldı • Devam: ", "Paused • Resume: ") + hk
                : L("Canlı Duraklatıldı • Devam: ", "Paused • Resume: ") + hk;
        } else if (m_autoLive) {
            dotCol = tsl::Color(0x2, 0xE, 0x5, 0xF);
            line1 = g_liveConfig.bridgeEnabled
                ? L("Anlık Köprü • Duraklat: ", "Live Translate • Pause: ") + hk
                : L("Canlı Çeviri • Duraklat: ", "Live Translate • Pause: ") + hk;
        } else if (hasContent) {
            dotCol = tsl::Color(0xF, 0xC, 0x2, 0xF);
            line1 = hk + ": " + L("Yeni Çevir / Kapat", "Translate again or hide");
        } else {
            dotCol = tsl::Color(0x0, 0xF, 0xE, 0xF);
            line1 = Lf("Çevirmek için {0} bas", "Press {0} to translate", hk);
        }

        // Klasik Liste açıksa durum bilgisi panelin alt şeridindedir; üstüne ayrı kutu çizilmez
        if (m_classicList && hasContent) {
            drawClassicSidebar(r, dotCol, line1);
            return;
        }

        const std::string line2 = L("Çıkış: ", "Exit: ") + m_uhComboLabel + L(" / Sol Kaydır", " / Swipe Left");

        constexpr u32 fs1 = 13;
        constexpr u32 fs2 = 11;
        auto d1 = r->getTextDimensions(line1, false, fs1);
        auto d2 = r->getTextDimensions(line2, false, fs2);
        const s32 maxAllowedW = m_classicList ? 432 : ((phase == 2) ? 680 : 440);
        const s32 screenW = m_classicList ? std::min<s32>(tsl::cfg::FramebufferWidth, 448) : 1280;

        if (phase == 2 && d1.first + 28 > maxAllowedW) {
            auto errLines = tsl::wrapText(line1, static_cast<float>(maxAllowedW - 28), "word", false, "", 0.0f, fs1);
            if (errLines.size() > 2) errLines.resize(2);
            const s32 pillW = maxAllowedW;
            const s32 pillH = 24 + static_cast<s32>(errLines.size()) * 16;
            const s32 pillX = std::max(8, screenW - pillW - 10);
            const s32 pillY = 6;
            r->drawRoundedRect(static_cast<float>(pillX), static_cast<float>(pillY),
                               static_cast<float>(pillW), static_cast<float>(pillH), 6.0f,
                               tsl::Color(0x2, 0x0, 0x0, 0xC));
            r->drawEmptyRect(pillX, pillY, pillW, pillH, tsl::Color(0xF, 0x3, 0x3, 0xD));
            r->drawRect(pillX + 8, pillY + 7, 7, 7, dotCol);
            s32 ty = pillY + 15;
            for (const auto& el : errLines) {
                r->drawString(el, false, pillX + 20, ty, fs1, tsl::Color(0xF, 0xF, 0xF, 0xF), pillW - 26);
                ty += 16;
            }
            r->drawString(line2, false, pillX + 10, pillY + pillH - 6, fs2, tsl::Color(0xB, 0xC, 0xD, 0xD), pillW - 18);
        } else {
            const s32 pillW = std::min(maxAllowedW, std::max(d1.first + 28, d2.first + 20));
            const s32 pillH = 38;
            const s32 pillX = std::max(8, screenW - pillW - 10);
            const s32 pillY = 6;

            r->drawRoundedRect(static_cast<float>(pillX), static_cast<float>(pillY),
                               static_cast<float>(pillW), static_cast<float>(pillH), 6.0f,
                               tsl::Color(0x0, 0x0, 0x1, 0x9));
            r->drawEmptyRect(pillX, pillY, pillW, pillH, tsl::Color(0x3, 0x6, 0x8, 0x8));
            r->drawRect(pillX + 8, pillY + 7, 7, 7, dotCol);
            r->drawString(line1, false, pillX + 20, pillY + 15, fs1, tsl::Color(0xF, 0xF, 0xF, 0xF), pillW - 26);
            r->drawString(line2, false, pillX + 10, pillY + 31, fs2, tsl::Color(0x9, 0xB, 0xC, 0xD), pillW - 18);
        }
    }

public:
    InGameOverlayGui(bool autoLive, bool classicList)
        : m_autoLive(autoLive), m_classicList(classicList) {
        m_uhComboLabel = getUltraHandComboLabel();
        g_liveStop.store(false, std::memory_order_release);
        g_liveViewActive.store(true, std::memory_order_release);
        g_classicSidebarOpen.store(false, std::memory_order_release);
        g_classicFocusActive.store(false, std::memory_order_release);
        g_classicFocusRequest.store(false, std::memory_order_release);
    }

    bool acceptsInput() const override { return m_controllerFocus; }

    // Sol kenardan kaydırma (Tüm modlarda TranslateNX menüsüne döner!) + Klasik Liste dokunmatik kaydırma
    void onPassiveTouch(u32 touchCount, const HidTouchState& touchPos) override {
        const u64 nowNs = armTicksToNs(armGetSystemTick());

        // 1) Tüm çeviri modlarında ekranın sol kenarından sağa kaydırma -> TranslateNX Ana Menü!
        if (touchCount > 0) {
            const s32 tx = static_cast<s32>(touchPos.x);
            const s32 ty = static_cast<s32>(touchPos.y);
            if (!m_swipeTracking && !m_touchActive && tx <= 52) {
                m_swipeTracking = true;
                m_swipeStartX   = tx;
                m_swipeStartY   = ty;
                m_swipeStartNs  = nowNs;
            } else if (m_swipeTracking) {
                const s32 dx = tx - m_swipeStartX;
                const s32 dy = std::abs(ty - m_swipeStartY);
                if (dy > 75 || (nowNs - m_swipeStartNs) > 500'000'000ULL) {
                    m_swipeTracking = false;
                } else if (dx >= 85 && dy <= 65) {
                    m_swipeTracking = false;
                    m_touchActive   = false;
                    m_touchMoved    = false;
                    g_liveStop.store(true, std::memory_order_release);
                    return;
                }
            }
        } else {
            m_swipeTracking = false;
        }

        // 2) Klasik Liste paneli açıkken pasif dokunmatik kaydırma ve detay açma
        if (!m_classicList || m_classicCards.empty()) {
            m_touchActive = false;
            return;
        }
        const s32 panelW = std::min<s32>(tsl::cfg::FramebufferWidth, 448);

        if (touchCount > 0) {
            // Ultrahand sağ taraftaysa panel ekranın sağındadır: dokunuşu panel koordinatına çevir
            const s32 tx = static_cast<s32>(touchPos.x) - static_cast<s32>(ult::layerEdge);
            const s32 ty = static_cast<s32>(touchPos.y);
            if (!m_touchActive) {
                if (tx >= 0 && tx < panelW) {
                    m_touchActive = true;
                    m_touchStartX = tx;
                    m_touchStartY = ty;
                    m_touchLastY  = ty;
                    m_touchMoved  = false;
                }
            } else {
                const s32 dy = ty - m_touchLastY;
                if (std::abs(ty - m_touchStartY) > 10 || std::abs(tx - m_touchStartX) > 20) {
                    m_touchMoved = true;
                }
                if (m_touchMoved && dy != 0 && std::abs(ty - m_touchStartY) >= std::abs(tx - m_touchStartX) / 2) {
                    if (m_detailIdx >= 0) {
                        m_detailScrollY = std::clamp(m_detailScrollY - static_cast<float>(dy), 0.0f, m_detailMaxScrollY);
                    } else {
                        m_classicScrollY = std::clamp(m_classicScrollY - static_cast<float>(dy), 0.0f, m_classicMaxScrollY);
                    }
                }
                m_touchLastY = ty;
            }
        } else if (m_touchActive) {
            // Parmak kaldırıldı — sürükleme değilse dokunma eylemini işle
            if (!m_touchMoved) {
                if (m_touchStartY >= 720 - kClsFooterH) {
                    // alt şerit: altında kalan karta dokunulmuş sayma
                } else if (m_touchStartY <= kClsHeaderH) {
                    if (m_detailIdx >= 0) {
                        m_detailIdx = -1; // Üst çubuğa dokun -> listeye dön
                    } else if (m_touchStartX >= panelW - 140 && !m_autoLive) {
                        clearLiveBoxes(); // Sağ üst "Kapat" etiketine dokun -> paneli gizle
                    }
                } else if (m_detailIdx >= 0) {
                    m_detailIdx = -1; // Detay ekranında tek dokunuş -> listeye dön
                } else {
                    // Hangi karta dokunulduğunu bul -> detayını aç!
                    const s32 contentY = (m_touchStartY - kClsViewTop) + static_cast<s32>(m_classicScrollY);
                    for (size_t i = 0; i < m_classicCards.size(); ++i) {
                        if (contentY >= m_classicCards[i].y && contentY <= m_classicCards[i].y + m_classicCards[i].h) {
                            m_selectedIdx = static_cast<int>(i);
                            openDetailCard(static_cast<int>(i));
                            break;
                        }
                    }
                }
            }
            m_touchActive = false;
            m_touchMoved  = false;
        }
    }

    // TV / Dock modunda kısayola 0.5 sn basılı tutarak açılan geçici kontrolcü kaydırma modu
    bool handleInput(u64 keysDown, u64 keysHeld, const HidTouchState& touchPos,
                     HidAnalogStickState joyL, HidAnalogStickState joyR) override {
        if (!m_controllerFocus) return false;

        if (keysDown & HidNpadButton_X) {
            setControllerFocus(false);
            clearLiveBoxes();
            return true;
        }
        if (keysDown & HidNpadButton_B) {
            if (m_detailIdx >= 0) {
                m_detailIdx = -1;
            } else {
                setControllerFocus(false); // Odağı anında oyuna geri ver!
            }
            return true;
        }
        if (m_detailIdx >= 0) {
            if ((keysHeld & HidNpadButton_Up) || joyL.y > 10000 || joyR.y > 10000) {
                m_detailScrollY = std::clamp(m_detailScrollY - 14.0f, 0.0f, m_detailMaxScrollY);
            } else if ((keysHeld & HidNpadButton_Down) || joyL.y < -10000 || joyR.y < -10000) {
                m_detailScrollY = std::clamp(m_detailScrollY + 14.0f, 0.0f, m_detailMaxScrollY);
            }
            return true;
        }

        if (!m_classicCards.empty()) {
            if (keysDown & HidNpadButton_Up) {
                m_selectedIdx = std::max(0, m_selectedIdx - 1);
                ensureSelectedVisible();
            } else if (keysDown & HidNpadButton_Down) {
                m_selectedIdx = std::min(static_cast<int>(m_classicCards.size()) - 1, m_selectedIdx + 1);
                ensureSelectedVisible();
            } else if (joyL.y > 10000 || joyR.y > 10000) {
                m_classicScrollY = std::clamp(m_classicScrollY - 14.0f, 0.0f, m_classicMaxScrollY);
            } else if (joyL.y < -10000 || joyR.y < -10000) {
                m_classicScrollY = std::clamp(m_classicScrollY + 14.0f, 0.0f, m_classicMaxScrollY);
            } else if (keysDown & HidNpadButton_A) {
                openDetailCard(m_selectedIdx);
            }
        }
        (void)touchPos;
        return true;
    }

    tsl::elm::Element* createUI() override {
        auto* drawer = new tsl::elm::CustomDrawer([this](tsl::gfx::Renderer* r, s32, s32, s32, s32) {
            drawOverlay(r);
        });
        drawer->setBoundaries(0, 0, m_classicList ? 448 : 1280, 720);
        return drawer;
    }

    void update() override {
        if (applyRemoteSettings()) m_builtVersion = ~0ULL; // kutuları yeni görünümle yeniden diz
        if (g_liveStop.load(std::memory_order_acquire)) {
            g_liveViewActive.store(false, std::memory_order_release);
            g_classicSidebarOpen.store(false, std::memory_order_release);
            g_classicFocusActive.store(false, std::memory_order_release);
            g_classicFocusRequest.store(false, std::memory_order_release);
            m_controllerFocus = false;
            // Çıkmadan önce arka plan worker'ını TAMAMEN kapat (RAM/thread yarışını ve 2347-0004'ü engeller!)
            closeLiveWorkerImpl();
            if (!m_classicList) {
                tsl::gfx::Renderer::get().requestFullscreenMode(false);
            }
            tsl::hlp::requestForeground(true);
            tsl::goBack();
            return;
        }

        if (g_classicFocusRequest.exchange(false, std::memory_order_acq_rel)) {
            if (m_classicList && !m_classicCards.empty()) {
                setControllerFocus(!m_controllerFocus);
            }
        }

        if (!m_started) {
            m_waitFrames++;
            if (!m_classicList && tsl::cfg::FramebufferWidth < 1280) {
                if (!m_retried && m_waitFrames >= 4) {
                    m_retried = true;
                    freeTransientMemoryForFullscreen();
                    tsl::gfx::Renderer::get().requestFullscreenMode(true);
                } else if (m_waitFrames >= 12) {
                    // Tam ekran RAM'i açılamadı -> çökmeden Düşük Bellek Uyarı ekranına geç!
                    DebugLog::log("RAM", "1280x720 tam ekran acilamadi -> dusuk bellek ekranina geciliyor");
                    g_liveViewActive.store(false, std::memory_order_release);
                    g_liveStop.store(true, std::memory_order_release);
                    closeLiveWorkerImpl();
                    tsl::gfx::Renderer::get().requestFullscreenMode(false);
                    tsl::hlp::requestForeground(true);
                    swapToLowMemoryWarning(m_autoLive, false);
                    return;
                }
                return;
            }
            m_started = true;
            m_hintFrames = 0;
            m_hintIsClose = false;
            tsl::hlp::requestForeground(false);
            if (!startInGameWorker(m_autoLive, false)) {
                g_liveStop.store(true, std::memory_order_release);
            }
        } else {
            if (m_hintFrames < 200) m_hintFrames++;
            // Çok metinli oyunlarda (Death and Taxes vb. 20+ kutu) UI thread'inin (0x2C) VSync'i taşıp
            // Core 3'ü (Home/Güç/Ses/SS/UltraHand) %100 kilitlemesini önlemek için her karede CPU'yu bırak!
            svcSleepThread(18'000'000ULL);
        }
    }
};

} // namespace

static bool applyRemoteSettings() {
    if (!SettingsSync::consumeChanged()) return false;
    reloadConfigFromDisk();
    g_liveConfigForce.store(true, std::memory_order_release);
    g_quickHotkeyMask.store(getQuickHotkeyMask(g_config.quickHotkey), std::memory_order_release);
    // Tam Ekran <-> Seçili Alan oyun içinde de geçer; Klasik Liste farklı pencere ister, sonraki açılışta geçerli olur
    if (g_config.translateMode != "classic") g_liveUseRegion = (g_config.translateMode == "region");
    return true;
}

// ═══════════════════════════════════════════════════════════════════════════
// DÜŞÜK BELLEK (RAM) CRASH KALKANI UYARI EKRANI
// ═══════════════════════════════════════════════════════════════════════════
class LowMemoryWarningGui : public tsl::Gui {
    bool m_autoLive = false;
    bool m_forRegionSelect = false;

public:
    LowMemoryWarningGui(bool autoLive, bool forRegionSelect)
        : m_autoLive(autoLive), m_forRegionSelect(forRegionSelect) {}

    tsl::elm::Element* createUI() override {
        auto* frame = new BrandedOverlayFrame(L("Bellek Uyarısı", "Memory Warning"), "", true);
        auto* drawer = new tsl::elm::CustomDrawer([this](tsl::gfx::Renderer* r, s32 x, s32 y, s32 w, s32 h) {
            auto mem = getOverlayMemoryInfo();
            const s32 cardX = x + 16;
            const s32 cardY = y + 20;
            const s32 cardW = w - 32;
            const s32 cardH = 380;

            r->drawRoundedRect(static_cast<float>(cardX), static_cast<float>(cardY),
                               static_cast<float>(cardW), static_cast<float>(cardH), 10.0f,
                               tsl::Color(0x2, 0x1, 0x0, 0xD));
            r->drawEmptyRect(cardX, cardY, cardW, cardH, tsl::Color(0xF, 0x9, 0x1, 0xF));
            r->drawRect(cardX + 2, cardY + 2, cardW - 4, 3, tsl::Color(0xF, 0xB, 0x1, 0xF));

            std::string title = L("Overlay Belleği Düşük!", "Overlay Memory Too Low!");
            r->drawString(title, false, cardX + 16, cardY + 38, 20, tsl::Color(0xF, 0xC, 0x2, 0xF), cardW - 32);

            std::string stat1 = L("Algılanan Bellek: ", "Detected Memory: ") + formatMemoryMB(mem.totalBytes);
            std::string stat2 = L("Kullanılabilir Boş: ", "Available Free: ") + formatMemoryMB(mem.freeBytes);
            std::string stat3 = L("Tam Ekran / Seçili Alan için gerekli: 10 MB",
                                  "Required for Full Screen: 10 MB");
            r->drawString(stat1, false, cardX + 16, cardY + 72,  15, tsl::Color(0xF, 0xF, 0xF, 0xF), cardW - 32);
            r->drawString(stat2, false, cardX + 16, cardY + 96,  15, tsl::Color(0xC, 0xD, 0xE, 0xF), cardW - 32);
            r->drawString(stat3, false, cardX + 16, cardY + 122, 14, tsl::Color(0x0, 0xF, 0xE, 0xF), cardW - 32);

            r->drawRect(cardX + 14, cardY + 138, cardW - 28, 1, tsl::Color(0x6, 0x5, 0x3, 0xC));

            std::string fixTitle = L("Çözüm (5 Saniye — Crash Önler):", "How to fix:");
            r->drawString(fixTitle, false, cardX + 16, cardY + 164, 15, tsl::Color(0xF, 0xC, 0x2, 0xF), cardW - 32);

            std::string step = L("UltraHand menüsünde [+] > System > Overlay Memory ayarını 10 MB yapıp konsolu yeniden başlat.",
                                 "In UltraHand press [+] > System > Overlay Memory, set it to 10 MB, then reboot.");
            auto lines = tsl::wrapText(step, static_cast<float>(cardW - 32), "word", false, "", 0.0f, 14);
            s32 sy = cardY + 190;
            for (const auto& ln : lines) {
                r->drawString(ln, false, cardX + 16, sy, 14, tsl::Color(0xE, 0xF, 0xF, 0xF), cardW - 32);
                sy += 20;
            }

            // Alt aksiyon butonu: Klasik Liste (düşük RAM dostu!)
            const s32 btnX = cardX + 14;
            const s32 btnY = cardY + cardH - 86;
            const s32 btnW = cardW - 28;
            const s32 btnH = 40;
            r->drawRoundedRect(static_cast<float>(btnX), static_cast<float>(btnY),
                               static_cast<float>(btnW), static_cast<float>(btnH), 8.0f,
                               tsl::Color(0x0, 0x4, 0x4, 0xE));
            r->drawEmptyRect(btnX, btnY, btnW, btnH, tsl::Color(0x0, 0xF, 0xE, 0xF));
            std::string btnTxt = m_forRegionSelect
                ? L("[A] Klasik Liste Moduna Geç (Düşük RAM)", "[A] Switch to Classic List (Low RAM)")
                : L("[A] Klasik Liste ile Devam Et (Düşük RAM)", "[A] Continue with Classic List (Low RAM)");
            auto bd = r->getTextDimensions(btnTxt, false, 14);
            r->drawString(btnTxt, false, btnX + std::max(8, (btnW - bd.first) / 2),
                          r->getVerticalCenterBaseline(btnY, btnH, 14), 14, tsl::Color(0xF, 0xF, 0xF, 0xF), btnW - 14);

            std::string backTxt = L("[B] Geri Dön", "[B] Go Back");
            auto bkd = r->getTextDimensions(backTxt, false, 14);
            r->drawString(backTxt, false, cardX + std::max(10, (cardW - bkd.first) / 2),
                          cardY + cardH - 22, 14, tsl::Color(0xA, 0xB, 0xC, 0xF));
        });
        frame->setContent(drawer);
        return frame;
    }

    bool handleInput(u64 keysDown, u64, const HidTouchState&,
                     HidAnalogStickState, HidAnalogStickState) override {
        if (keysDown & HidNpadButton_B) {
            tsl::goBack();
            return true;
        }
        if (keysDown & HidNpadButton_A) {
            if (m_forRegionSelect) {
                g_config.translateMode = "classic";
                ConfigManager::save(g_config);
                tsl::goBack();
                return true;
            }
            tsl::swapTo<InGameOverlayGui>(m_autoLive, true);
            return true;
        }
        return false;
    }
};

void closeLiveWorker() {
    closeLiveWorkerImpl();
}

void syncQuickHotkeyMask() {
    g_quickHotkeyMask.store(getQuickHotkeyMask(g_config.quickHotkey), std::memory_order_release);
}

void showLowMemoryWarning(bool autoLive, bool forRegionSelect) {
    tsl::changeTo<LowMemoryWarningGui>(autoLive, forRegionSelect);
}

void swapToLowMemoryWarning(bool autoLive, bool forRegionSelect) {
    tsl::swapTo<LowMemoryWarningGui>(autoLive, forRegionSelect);
}

// ═══════════════════════════════════════════════════════════════════════════
// ANA MENÜ (V2.0.0 — ÇEVİR, CANLI ÇEVİR, ÇEVİRİ MODU, YARDIM, AYARLAR)
// ═══════════════════════════════════════════════════════════════════════════
class TranslateGui : public tsl::Gui {
    BrandedOverlayFrame* m_frame = nullptr;
    IconListItem* m_liveBtn = nullptr;
    IconListItem* m_hotkeyBtn = nullptr;
    IconListItem* m_areaBtn = nullptr;
    IconListItem* m_connBtn = nullptr;
    IconListItem* m_settingsBtn = nullptr;
    IconListItem* m_helpBtn = nullptr;
    std::string   m_lastLang;

    static void startInGame(bool autoLive) {
        // Önce eski worker'ı TAMAMEN kapat ve belleği serbest bırak (2347-0004 kesin önlem!)
        closeLiveWorker();
        freeTransientMemoryForFullscreen();

        const bool isClassic = (g_config.translateMode == "classic");
        if (!isClassic) {
            if (!hasEnoughRamForFullscreen()) {
                showLowMemoryWarning(autoLive, false);
                return;
            }
            tsl::gfx::Renderer::get().requestFullscreenMode(true);
        }
        tsl::changeTo<InGameOverlayGui>(autoLive, isClassic);
    }

    static bool isBridgeDisconnected() {
        return g_config.bridgeEnabled &&
               (g_config.bridgeUrl.empty() || g_bridgeConnState.load(std::memory_order_acquire) < 0);
    }

    static std::string getConnectionRowValue() {
        if (g_config.bridgeEnabled) {
            std::string dev = getBridgeDeviceDisplay();
            if (dev.empty()) return L("Kurulu değil", "No device paired");
            const int st = g_bridgeConnState.load(std::memory_order_acquire);
            if (st > 0) return dev + L(" · Bağlı", " · Connected");
            if (st < 0) return dev + L(" · Yok", " · Not connected");
            return dev;
        }
        std::string o = (g_config.ocrApi == OcrApi::GoogleVision) ? "Vision" : "OCR.s";
        std::string t = (g_config.translateApi == TranslateApi::DeepL) ? "DeepL"
                      : (g_config.translateApi == TranslateApi::GoogleCloud ? "Google" : "MyMem");
        return o + " + " + t;
    }

    void syncMenuLabels() {
        if (m_liveBtn)     m_liveBtn->setLabel(L("Canlı Çevir", "Live Translate"));
        if (m_hotkeyBtn)   m_hotkeyBtn->setLabel(L("Tuşla Çevir", "Hotkey Translate"));
        if (m_areaBtn)     m_areaBtn->setLabel(L("Ekran Alanı", "Screen Area"));
        if (m_connBtn)     m_connBtn->setLabel(L("Çeviri Kaynağı", "Translate Source"));
        if (m_settingsBtn) m_settingsBtn->setLabel(L("Ayarlar", "Settings"));
        if (m_helpBtn)     m_helpBtn->setLabel(L("Yardım", "Help"));
    }

public:
    tsl::elm::Element* createUI() override {
        m_frame = new BrandedOverlayFrame("TranslateNX");
        m_lastLang = g_config.uiLang;
        auto* list = new tsl::elm::List();

        // 1) Canlı Çevir (yanında turkuaz yazı yok — tertemiz ana menü!)
        m_liveBtn = new IconListItem(MenuIcon::Live, L("Canlı Çevir", "Live Translate"));
        m_liveBtn->setClickListener([](u64 keys) -> bool {
            if (keys & HidNpadButton_A) {
                if (isBridgeDisconnected()) {
                    tsl::changeTo<ConnectWizardGui>(true, false);
                } else {
                    startInGame(true);
                }
                return true;
            }
            return false;
        });
        list->addItem(m_liveBtn);

        // 2) Tuşla Çevir
        m_hotkeyBtn = new IconListItem(MenuIcon::Translate, L("Tuşla Çevir", "Hotkey Translate"));
        m_hotkeyBtn->setClickListener([](u64 keys) -> bool {
            if (keys & HidNpadButton_A) {
                if (isBridgeDisconnected()) {
                    tsl::changeTo<ConnectWizardGui>(true, false);
                } else {
                    startInGame(false);
                }
                return true;
            }
            return false;
        });
        list->addItem(m_hotkeyBtn);

        // 3) Ekran Alanı
        m_areaBtn = new IconListItem(MenuIcon::Mode, L("Ekran Alanı", "Screen Area"));
        m_areaBtn->setClickListener([](u64 keys) -> bool {
            if (keys & HidNpadButton_A) {
                tsl::changeTo<TranslateModeGui>();
                return true;
            }
            return false;
        });
        list->addItem(m_areaBtn);

        // 4) Çeviri Kaynağı (PC/Telefon veya Bulut)
        m_connBtn = new IconListItem(MenuIcon::Api, L("Çeviri Kaynağı", "Translate Source"));
        m_connBtn->setClickListener([](u64 keys) -> bool {
            if (keys & HidNpadButton_A) {
                tsl::changeTo<BridgeMenuGui>();
                return true;
            }
            return false;
        });
        list->addItem(m_connBtn);

        // 5) Ayarlar
        m_settingsBtn = new IconListItem(MenuIcon::Settings, L("Ayarlar", "Settings"));
        m_settingsBtn->setClickListener([](u64 keys) -> bool {
            if (keys & HidNpadButton_A) {
                tsl::changeTo<SettingsGui>();
                return true;
            }
            return false;
        });
        list->addItem(m_settingsBtn);

        // 6) Yardım
        m_helpBtn = new IconListItem(MenuIcon::Help, L("Yardım", "Help"));
        m_helpBtn->setClickListener([](u64 keys) -> bool {
            if (keys & HidNpadButton_A) {
                tsl::changeTo<HelpGui>();
                return true;
            }
            return false;
        });
        list->addItem(m_helpBtn);

        // Düzenli alt durum kartı (Kaynak/Bağlantı + Hedef Dil + Ekran Alanı + Kısayol)
        list->addItem(new tsl::elm::CustomDrawer([](tsl::gfx::Renderer* r, s32 x, s32 y, s32 w, s32 h) {
            const s32 by = y + 8;
            const s32 bh = h - 12;
            r->drawRoundedRect(static_cast<float>(x), static_cast<float>(by),
                               static_cast<float>(w), static_cast<float>(bh), 8.0f,
                               tsl::Color(0x1, 0x2, 0x3, 0xC));
            r->drawEmptyRect(x, by, w, bh, tsl::Color(0x3, 0x5, 0x6, 0xB));

            std::string srcTxt;
            tsl::Color dotCol(0x3, 0xC, 0xF, 0xF);
            if (g_config.bridgeEnabled) {
                const int st = g_bridgeConnState.load(std::memory_order_acquire);
                const unsigned ms = g_bridgeLastTotalMs.load(std::memory_order_acquire);
                if (g_config.bridgeUrl.empty() || st < 0) {
                    srcTxt = L("PC / Tel · Yok", "PC / Phone · Not connected");
                    dotCol = tsl::Color(0xF, 0x4, 0x4, 0xF);
                } else if (ms > 0) {
                    srcTxt = L("PC / Tel · ", "PC / Phone · ") + std::to_string(ms) + " ms";
                    dotCol = tsl::Color(0x2, 0xF, 0x7, 0xF);
                } else {
                    srcTxt = L("PC / Tel · Hazır", "PC / Phone · Ready");
                    dotCol = (st > 0) ? tsl::Color(0x2, 0xF, 0x7, 0xF) : tsl::Color(0xF, 0xC, 0x2, 0xF);
                }
            } else {
                std::string t = (g_config.translateApi == TranslateApi::DeepL) ? "DeepL"
                              : (g_config.translateApi == TranslateApi::GoogleCloud ? "Google" : "MyMem");
                srcTxt = L("Bulut · ", "Cloud · ") + t;
            }

            // Üst satır: sol = Kaynak durumu, sağ = Hedef Dil
            r->drawRoundedRect(static_cast<float>(x + 12), static_cast<float>(by + 13), 7.0f, 7.0f, 3.5f, dotCol);
            r->drawString(srcTxt, false, x + 24, by + 21, 13, tsl::Color(0xF, 0xF, 0xF, 0xF), w / 2 - 16);

            std::string dstTxt = L("Hedef: ", "Target: ") + getLanguageName(g_config.dstLang);
            s32 dstW = r->getTextDimensions(dstTxt, false, 13).first;
            dstW = std::min<s32>(dstW, w / 2 - 24);
            r->drawString(dstTxt, false, x + w - 12 - dstW, by + 21, 13, tsl::Color(0xC, 0xE, 0xF, 0xF), dstW + 1);

            // İnce ayırıcı çizgi
            r->drawRect(x + 12, by + 30, w - 24, 1, tsl::Color(0x3, 0x4, 0x5, 0x8));

            // Alt satır: sol = Ekran Alanı, sağ = Kısayol
            std::string areaTxt = L("Alan: ", "Area: ") + getTranslateModeLabel(g_config.translateMode);
            r->drawString(areaTxt, false, x + 12, by + 48, 12, tsl::Color(0x9, 0xB, 0xC, 0xF), w / 2 - 4);

            std::string hkTxt = getQuickHotkeyLabel(g_config.quickHotkey);
            s32 hkW = r->getTextDimensions(hkTxt, false, 12).first;
            hkW = std::min<s32>(hkW, w / 2 - 24);
            r->drawString(hkTxt, false, x + w - 12 - hkW, by + 48, 12, tsl::Color(0x9, 0xB, 0xC, 0xF), hkW + 1);
        }), 68);

        // Düşük Bellek (6 MB) Algılanırsa Ana Menüde Anında Uyarı Kartı!
        if (isLowOverlayMemory()) {
            list->addItem(new tsl::elm::CustomDrawer([](tsl::gfx::Renderer* r, s32 x, s32 y, s32 w, s32 h) {
                auto mem = getOverlayMemoryInfo();
                const s32 by = y + 6;
                const s32 bh = h - 10;
                r->drawRoundedRect(static_cast<float>(x), static_cast<float>(by),
                                   static_cast<float>(w), static_cast<float>(bh), 8.0f,
                                   tsl::Color(0x2, 0x1, 0x0, 0xD));
                r->drawEmptyRect(x, by, w, bh, tsl::Color(0xF, 0x9, 0x1, 0xE));
                r->drawRect(x + 2, by + 2, 4, bh - 4, tsl::Color(0xF, 0xB, 0x1, 0xF));

                std::string l1 = L("! Bellek Düşük (", "! Low Memory (") + formatMemoryMB(mem.totalBytes) + ")";
                std::string l2 = L("Tam Ekran için UltraHand'de 10 MB yap",
                                   "Set 10 MB in UltraHand for Full Screen");
                std::string l3 = L("veya Klasik Liste modunu kullan.",
                                   "or use Classic List mode.");
                r->drawString(l1, false, x + 14, by + 22, 15, tsl::Color(0xF, 0xC, 0x2, 0xF), w - 22);
                r->drawString(l2, false, x + 14, by + 44, 13, tsl::Color(0xE, 0xF, 0xF, 0xF), w - 22);
                r->drawString(l3, false, x + 14, by + 62, 13, tsl::Color(0xB, 0xD, 0xE, 0xF), w - 22);
            }), 82);
        }

        syncMenuLabels();
        m_frame->setContent(list);
        return m_frame;
    }

    void update() override {
        if (tsl::gfx::Renderer::get().isFullscreenMode()) {
            tsl::gfx::Renderer::get().requestFullscreenMode(false);
        }
        const bool busy = liveWorkerBusy();
        if (m_liveBtn)   m_liveBtn->setValue(busy ? L("Durduruluyor...", "Stopping...") : "");
        if (m_hotkeyBtn) m_hotkeyBtn->setValue(busy ? L("Durduruluyor...", "Stopping...") : "");

        if (m_lastLang != g_config.uiLang) {
            m_lastLang = g_config.uiLang;
            syncMenuLabels();
        }
    }

    bool handleInput(u64 keysDown, u64,
                     const HidTouchState&,
                     HidAnalogStickState, HidAnalogStickState) override {
        if (keysDown & HidNpadButton_Y) {
            tsl::changeTo<SettingsGui>();
            return true;
        }
        return false;
    }
};

static void swapToMainMenu() {
    tsl::swapTo<TranslateGui>();
}

// ═══════════════════════════════════════════════════════════════════════════
// OVERLAY GİRİŞ NOKTASI
// ═══════════════════════════════════════════════════════════════════════════

void reloadOverlay() {
    g_liveStop.store(true, std::memory_order_release);
    tsl::gfx::Renderer::get().requestFullscreenMode(false);
    tsl::swapTo<TranslateGui>(SwapDepth(10));
}

class TranslateOverlay : public tsl::Overlay {
public:
    bool onActivationCombo() override {
        if (!g_liveViewActive.load(std::memory_order_acquire)) return false;
        g_liveStop.store(true, std::memory_order_release);
        return true;
    }

    void onBackgroundInput(u64 keysDown, u64 keysHeld) override {
        static bool s_holdingClassic = false;
        static bool s_holdFired      = false;
        static u64  s_holdStartNs    = 0;
        static bool s_comboLatched   = false;

        if (!g_liveViewActive.load(std::memory_order_acquire)) {
            s_holdingClassic = false;
            s_holdFired = false;
            s_comboLatched = false;
            return;
        }

        // Oyunda A basıldığında diyalog geçişini anında uyandır; B/L/R/+/- basıldığında eski kutuları 0 ms anında temizle!
        if (keysDown & HidNpadButton_A) {
            g_liveAdvanceHint.store(true, std::memory_order_release);
        }
        if (keysDown & (HidNpadButton_B | HidNpadButton_L | HidNpadButton_R | HidNpadButton_Plus | HidNpadButton_Minus)) {
            g_liveAdvanceHint.store(true, std::memory_order_release);
            g_bridgeSceneHint.store(true, std::memory_order_release);
            // Köprü modunda (hem Anlık hem Tuşla) B/+/- basınca menü/diyalog kapanırken kutuları 0 ms anında kaldır!
            if (g_liveConfig.bridgeEnabled &&
                (keysDown & (HidNpadButton_B | HidNpadButton_Plus | HidNpadButton_Minus)) &&
                hasLiveBoxes()) {
                clearLiveBoxes();
                g_bridgeNeedReset.store(true, std::memory_order_release);
            }
        }

        const u64 mask = g_quickHotkeyMask.load(std::memory_order_acquire);
        if (mask == 0) return;

        const bool comboHeld = ((keysHeld & mask) == mask);
        const bool comboDown = comboHeld && ((keysDown & mask) != 0);
        const u64  nowNs     = armTicksToNs(armGetSystemTick());
        if (!comboHeld) {
            s_comboLatched = false;
        }

        // Klasik Liste paneli açıkken: kısa basış = paneli kapat, 0.45 sn basılı tutma = TV/kontrolcü kaydırma odağı!
        if (g_classicSidebarOpen.load(std::memory_order_acquire) &&
            !g_classicFocusActive.load(std::memory_order_acquire)) {
            if (comboHeld) {
                if (!s_holdingClassic) {
                    s_holdingClassic = true;
                    s_holdFired = false;
                    s_holdStartNs = nowNs;
                } else if (!s_holdFired && (nowNs - s_holdStartNs) >= 450'000'000ULL) {
                    s_holdFired = true;
                    g_lastQuickTriggerNs.store(nowNs, std::memory_order_release);
                    g_classicFocusRequest.store(true, std::memory_order_release);
                }
            } else if (s_holdingClassic) {
                const bool wasLong = s_holdFired;
                s_holdingClassic = false;
                s_holdFired = false;
                if (!wasLong) {
                    const u64 prevNs = g_lastQuickTriggerNs.load(std::memory_order_acquire);
                    if (nowNs - prevNs >= 300'000'000ULL) {
                        g_lastQuickTriggerNs.store(nowNs, std::memory_order_release);
                        g_quickTrigger.store(true, std::memory_order_release);
                    }
                }
            }
            return;
        }

        s_holdingClassic = false;
        s_holdFired = false;

        // Kontrolcü odağındayken kısayola tekrar basmak odağı oyuna geri verir
        if (g_classicFocusActive.load(std::memory_order_acquire)) {
            if (comboDown) {
                const u64 prevNs = g_lastQuickTriggerNs.load(std::memory_order_acquire);
                if (nowNs - prevNs >= 450'000'000ULL) {
                    g_lastQuickTriggerNs.store(nowNs, std::memory_order_release);
                    g_classicFocusRequest.store(true, std::memory_order_release);
                }
            }
            return;
        }

        // Tam Ekran / Seçili Alan veya kapalı Klasik Liste -> sıfır gecikmeli anlık tetikleme!
        if (comboDown && !s_comboLatched) {
            s_comboLatched = true;
            // Normal modda çeviri sürerken gelen ikinci basımı kuyruğa alma (çeviri bitince kutular geri sekmesin)
            if (!g_liveAutoMode.load(std::memory_order_acquire) &&
                g_livePhase.load(std::memory_order_acquire) == 1) {
                return;
            }
            const u64 prevNs = g_lastQuickTriggerNs.load(std::memory_order_acquire);
            if (nowNs - prevNs >= 450'000'000ULL) {
                g_lastQuickTriggerNs.store(nowNs, std::memory_order_release);
                g_quickTrigger.store(true, std::memory_order_release);
            }
        }
    }

    void onShow() override {
        reloadConfigFromDisk();
    }

    void onHide() override {
        g_liveStop.store(true, std::memory_order_release);
    }

    void initServices() override {
        // UltraHand duvar kağıdı tamponunu (~645 KB) boşalt -> çeviri motoruna ekstra RAM bırak!
        ult::wallpaperData.clear();
        ult::wallpaperData.shrink_to_fit();
        HttpClient::init();
        ScreenshotCapture::init();
        reloadConfigFromDisk();
        loadTranslationCacheFromDisk();
        SettingsSync::start([] { return tsl::hlp::isSystemSleeping(); });
        DebugLog::log("BOOT", "TranslateNX V" TNX_VERSION " acildi | mod=%s ocr=%s tr=%s lang=%s hk=%s",
                      g_config.translateMode.c_str(),
                      g_config.ocrApi == OcrApi::GoogleVision ? "Vision" : "OcrSpace",
                      g_config.translateApi == TranslateApi::DeepL ? "DeepL" :
                          (g_config.translateApi == TranslateApi::GoogleCloud ? "Google" : "MyMemory"),
                      g_config.dstLang.c_str(),
                      g_config.quickHotkey.c_str());
    }

    void exitServices() override {
        DebugLog::log("EXIT", "TranslateNX overlay kapatiliyor");
        closeLiveWorker();
        SettingsSync::stop();
        ScreenshotCapture::exit();
        HttpClient::cleanup();
        DebugLog::flush();
    }

    std::unique_ptr<tsl::Gui> loadInitialGui() override {
        reloadConfigFromDisk();
        ult::useHapticFeedback = false;
        ult::wallpaperData.clear();
        ult::wallpaperData.shrink_to_fit();
        if (!g_config.setupDone) {
            return initially<ConnectWizardGui>(false, true);
        }
        return initially<TranslateGui>();
    }
};

int main(int argc, char **argv) {
    reserveFrameArena(); // yığın henüz bomboşken
    ult::useHapticFeedback = false;
    return tsl::loop<TranslateOverlay>(argc, argv);
}
