#include <switch.h>
#include <SDL2/SDL.h>
#include <stdio.h>
#include <cmath>
#include <cstring>
#include <algorithm>
#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include <queue>
#include <utility>

#include "imgui.h"
#include "imgui_impl_sdl2.h"
#include "imgui_impl_sdlrenderer2.h"
#include "config.hpp"
#include "logo_data.h"
#include "help_texts.h"
#include "flags_imgui.hpp"
#include "i18n.hpp"
#include "rtl_shaper.hpp"
#include "ui_fonts.hpp"
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#include "imstb_truetype.h"
#pragma GCC diagnostic pop
#include "web_server.hpp"
#include "version.hpp"
#include "qrcodegen.h"

#include "http_client.hpp"
#include "updater.hpp"
#include "usage_tracker.hpp"
#include "bridge_client.hpp"
#include <cJSON.h>

static std::queue<std::pair<std::string, std::string>> g_configSaveQueue;
static Uint32 g_configSaveTime = 0;

// -------------------------------------------------------
// DİL KODLARI & İSİMLERİ (Türkçe #1 sırada sabit!)
// -------------------------------------------------------
static const int NUM_LANGS = 102;

static const char* LC_EN[] = {
    "TR", "AF", "SQ", "AM", "AR", "HY", "AZ", "EU", "BE", "BN", "BS", "BG", "CA", "CEB", "NY", "ZH", "CO", "HR", "CS", "DA", "NL", "EN", "EO", "ET", "TL", "FI", "FR", "FY", "GL", "KA", "DE", "EL", "GU", "HT", "HA", "HAW", "IW", "HI", "HMN", "HU", "IS", "IG", "ID", "GA", "IT", "JA", "JW", "KN", "KK", "KM", "KO", "KY", "LO", "LA", "LV", "LT", "LB", "MK", "MG", "MS", "ML", "MT", "MI", "MR", "MN", "MY", "NE", "NO", "PS", "FA", "PL", "PT", "PA", "RO", "RU", "SM", "GD", "SR", "ST", "SN", "SD", "SI", "SK", "SL", "SO", "ES", "SU", "SW", "SV", "TG", "TA", "TE", "TH", "UK", "UR", "UZ", "VI", "CY", "XH", "YI", "YO", "ZU"
};
static const char* LANG_NAMES_EN[] = {
    "Turkish", "Afrikaans", "Albanian", "Amharic", "Arabic", "Armenian", "Azerbaijani", "Basque", "Belarusian", "Bengali", "Bosnian", "Bulgarian", "Catalan", "Cebuano", "Chichewa", "Chinese", "Corsican", "Croatian", "Czech", "Danish", "Dutch", "English", "Esperanto", "Estonian", "Filipino", "Finnish", "French", "Frisian", "Galician", "Georgian", "German", "Greek", "Gujarati", "Haitian Creole", "Hausa", "Hawaiian", "Hebrew", "Hindi", "Hmong", "Hungarian", "Icelandic", "Igbo", "Indonesian", "Irish", "Italian", "Japanese", "Javanese", "Kannada", "Kazakh", "Khmer", "Korean", "Kyrgyz", "Lao", "Latin", "Latvian", "Lithuanian", "Luxembourgish", "Macedonian", "Malagasy", "Malay", "Malayalam", "Maltese", "Maori", "Marathi", "Mongolian", "Myanmar (Burmese)", "Nepali", "Norwegian", "Pashto", "Persian", "Polish", "Portuguese", "Punjabi", "Romanian", "Russian", "Samoan", "Scots Gaelic", "Serbian", "Sesotho", "Shona", "Sindhi", "Sinhala", "Slovak", "Slovenian", "Somali", "Spanish", "Sundanese", "Swahili", "Swedish", "Tajik", "Tamil", "Telugu", "Thai", "Ukrainian", "Urdu", "Uzbek", "Vietnamese", "Welsh", "Xhosa", "Yiddish", "Yoruba", "Zulu"
};

static const char* LC_TR[] = {
    "TR", "AF", "DE", "AM", "AR", "SQ", "AZ", "EU", "BE", "BN", "MY", "BS", "BG", "JW", "CS", "NY", "ZH", "DA", "ID", "HY", "EO", "ET", "FA", "NL", "TL", "FI", "FR", "FY", "GL", "CY", "GU", "KA", "HT", "HA", "HAW", "HR", "HI", "HMN", "IW", "IG", "EN", "GA", "GD", "ES", "SV", "IT", "IS", "JA", "KN", "CA", "KK", "KY", "KM", "KO", "CO", "LO", "LA", "PL", "LV", "LT", "LB", "HU", "MK", "ML", "MS", "MG", "MT", "MI", "MR", "MN", "NE", "NO", "UZ", "PA", "PS", "PT", "RO", "RU", "SM", "CEB", "ST", "SI", "SR", "SD", "SK", "SL", "SO", "SU", "SW", "SN", "TG", "TA", "TH", "TE", "UK", "UR", "VI", "XH", "YI", "YO", "EL", "ZU"
};
static const char* LANG_NAMES_TR[] = {
    "Türkçe", "Afrikanca", "Almanca", "Amharca", "Arapça", "Arnavutça", "Azerice", "Baskça", "Belarusça", "Bengalce", "Birmanca", "Boşnakça", "Bulgarca", "Cava Dili", "Çekçe", "Çevaca", "Çince", "Danca", "Endonezce", "Ermenice", "Esperanto", "Estonca", "Farsça", "Felemenkçe", "Filipince", "Fince", "Fransızca", "Frizce", "Galiçyaca", "Gallerce", "Güceratça", "Gürcüce", "Haitice", "Hausaca", "Hawaii Dili", "Hırvatça", "Hintçe", "Hmong", "İbranice", "İgbo", "İngilizce", "İrlandaca", "İskoç Gaelcesi", "İspanyolca", "İsveççe", "İtalyanca", "İzlandaca", "Japonca", "Kannada", "Katalanca", "Kazakça", "Kırgızca", "Kmerce", "Korece", "Korsikaca", "Laoca", "Latince", "Lehçe", "Letonca", "Litvanyaca", "Lüksemburgca", "Macarca", "Makedonca", "Malayalam", "Malayca", "Malgaşça", "Maltaca", "Maori", "Marathi", "Moğolca", "Nepalce", "Norveççe", "Özbekçe", "Pencapça", "Peştuca", "Portekizce", "Romence", "Rusça", "Samoaca", "Sebuano", "Sesotho", "Seylanca", "Sırpça", "Sindhi", "Slovakça", "Slovence", "Somalice", "Sundanca", "Svahili", "Şonaca", "Tacikçe", "Tamilce", "Tayca", "Teluguca", "Ukraynaca", "Urduca", "Vietnamca", "Xhosa", "Yidiş", "Yorubaca", "Yunanca", "Zuluca"
};

static std::string getLangCode(const std::string& uiLang, int idx) {
    if (idx < 0 || idx >= NUM_LANGS) return "";
    return (uiLang == "TR") ? LC_TR[idx] : LC_EN[idx];
}
static std::string getLangName(const std::string& uiLang, int idx) {
    if (idx < 0 || idx >= NUM_LANGS) return "?";
    return (uiLang == "TR") ? std::string(LANG_NAMES_TR[idx]) : I18n::text(uiLang, LANG_NAMES_EN[idx]);
}

static bool compareLang(const std::string& a, const std::string& b) {
    if (a.length() != b.length()) return false;
    for (size_t i = 0; i < a.length(); i++) {
        if (tolower((unsigned char)a[i]) != tolower((unsigned char)b[i])) return false;
    }
    return true;
}

static std::string L(const std::string& uiLang, const char* tr, const char* en) {
    return (uiLang == "TR") ? std::string(tr) : I18n::text(uiLang, en);
}

// Her yazı boyunun iki hâli vardır: konsolun yazı tipi ve bütün Latin / Yunan / Kiril harfleri gömülü tipten olanı.
// Dilin bir harfi konsolda yoksa ikincisi kullanılır; aynı kelimede iki ayrı harf biçimi oluşmaz.
struct FontPair { ImFont* console = nullptr; ImFont* own = nullptr; };
static FontPair             g_fontPairs[3];
static const unsigned char* g_consoleFont = nullptr;
static stbtt_fontinfo       g_consoleInfo;

static bool consoleHas(uint32_t cp) {
    static const unsigned wide = !g_consoleFont ? 0u : UiFonts::wideBlocks([](uint32_t c) {
        int adv = 0, lsb = 0;
        if (stbtt_FindGlyphIndex(&g_consoleInfo, static_cast<int>(c))) stbtt_GetCodepointHMetrics(&g_consoleInfo, static_cast<int>(c), &adv, &lsb);
        return adv;
    });
    return !g_consoleFont || (!UiFonts::inWideBlock(cp, wide) && stbtt_FindGlyphIndex(&g_consoleInfo, static_cast<int>(cp)) != 0);
}

// Başka dildeki tek bir metin için (dil listesindeki adlar) doğru yazı tipi
static ImFont* fontFor(ImFont* font, const std::string& text) {
    if (!UiFonts::needsAlphabet(text.data(), text.data() + text.size(), consoleHas)) return font;
    for (const FontPair& p : g_fontPairs) if (p.console == font && p.own) return p.own;
    return font;
}

// Çevrilmiş metin ayrılan genişliğe sığmıyorsa küçültülmüş punto
static float fitPx(ImFont* font, float px, float maxW, const std::string& text) {
    const float w = font->CalcTextSizeA(px, FLT_MAX, 0.0f, text.c_str()).x;
    return (w > maxW && w > 1.0f) ? std::max(px * 0.6f, px * maxW / w) : px;
}

// ImGui boşluksuz uzun metni harf ortasından bölebilir: bölme yeri Tayca hecenin başına çekilir
static const char* syllableStart(const char* b, const char* w, const char* e) {
    const auto at = [](const char* p) { std::vector<uint32_t> v; RtlShaper::decodeUtf8(std::string(p, 3), v); return v.empty() ? 0u : v[0]; };
    const auto thai = [](const char* p) { return static_cast<unsigned char>(p[0]) == 0xE0 && (static_cast<unsigned char>(p[1]) & 0xFE) == 0xB8; };
    for (const char* p = w; p - b >= 6 && e - p >= 3 && thai(p) && thai(p - 3); p -= 3)
        if (!RtlShaper::staysWithPrevious(at(p - 3), at(p), e - p >= 6 && thai(p + 3) ? at(p + 3) : 0)) return p;
    return w;
}

// Arapça / Farsça / Hintçe / Tayca metni ImGui çizmeden önce satırlara böler ve harf sırasını düzenler
static bool shapeForImGui(ImFont* font, float size, float wrap, const char* b, const char* e, std::string& out) {
    bool need = false;
    for (const char* p = b; p < e && !need; ++p) {
        const unsigned char c = static_cast<unsigned char>(*p);
        need = (c >= 0xD7 && c <= 0xDB) || (c == 0xE0 && p + 1 < e && ((static_cast<unsigned char>(p[1]) & 0xFE) == 0xA4 || (static_cast<unsigned char>(p[1]) & 0xFE) == 0xB8));
    }
    if (!need) return false;
    out.clear();
    while (b < e) {
        const char* nl = static_cast<const char*>(memchr(b, '\n', static_cast<size_t>(e - b)));
        const char* end = nl ? nl : e;
        if (wrap > 0.0f) {
            const char* w = font->CalcWordWrapPosition(size, b, end, wrap);
            if (w > b && w < end) { end = syllableStart(b, w, end); nl = nullptr; }
        }
        out += RtlShaper::shapeLineForDisplay(std::string(b, end));
        b = nl ? end + 1 : end;
        while (!nl && b < e && *b == ' ') ++b;
        if (b < e) out += '\n';
    }
    return true;
}

// -------------------------------------------------------
// OVERLAY İLE BİREBİR KISAYOL KODLAMA / ÇÖZÜMLEME
// -------------------------------------------------------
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
    { HidNpadButton_Up,     "UP",    u8"Yukarı", "Up"  },
    { HidNpadButton_Down,   "DOWN",  u8"Aşağı",  "Down"},
    { HidNpadButton_Left,   "LEFT",  u8"Sol",    "Left"},
    { HidNpadButton_Right,  "RIGHT", u8"Sağ",    "Right"},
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
    for (const auto& d : kHotkeyBits) if (mask & d.bit) ++cnt;
    return cnt;
}

static std::string formatButtonMask(u64 mask, const std::string& uiLang) {
    mask &= VALID_HOTKEY_BUTTONS;
    std::string out;
    for (const auto& d : kHotkeyBits) {
        if (mask & d.bit) {
            if (!out.empty()) out += " + ";
            out += L(uiLang, d.labelTR, d.labelEN);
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
        while (!tok.empty() && (tok.front() == ' ' || tok.front() == '\t')) tok.erase(tok.begin());
        while (!tok.empty() && (tok.back() == ' ' || tok.back() == '\t' || tok.back() == '\r' || tok.back() == '\n')) tok.pop_back();
        for (char& c : tok) if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
        if (tok == "LS" || tok == "LSTICK") tok = "L3";
        else if (tok == "RS" || tok == "RSTICK") tok = "R3";
        else if (tok == "DUP" || tok == "DDUP") tok = "UP";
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

static u64 readUltraHandComboMask() {
    FILE* f = fopen("sdmc:/config/ultrahand/config.ini", "r");
    if (!f) return parseTokenListMask("ZL+ZR+DDOWN");
    char line[256];
    std::string raw;
    while (fgets(line, sizeof(line), f)) {
        char* eq = strchr(line, '=');
        if (!eq) continue;
        std::string k(line, eq - line);
        while (!k.empty() && (k.back() == ' ' || k.back() == '\t')) k.pop_back();
        if (k == "key_combo") {
            raw = std::string(eq + 1);
            break;
        }
    }
    fclose(f);
    if (raw.empty()) raw = "ZL+ZR+DDOWN";
    return parseTokenListMask(raw);
}

static u64 buildHeldSwitchMask(const bool sdlHeld[SDL_CONTROLLER_BUTTON_MAX], int trigL, int trigR) {
    u64 m = 0;
    if (sdlHeld[SDL_CONTROLLER_BUTTON_B])             m |= HidNpadButton_A;     // Switch fiziksel A
    if (sdlHeld[SDL_CONTROLLER_BUTTON_A])             m |= HidNpadButton_B;     // Switch fiziksel B
    if (sdlHeld[SDL_CONTROLLER_BUTTON_Y])             m |= HidNpadButton_X;     // Switch fiziksel X
    if (sdlHeld[SDL_CONTROLLER_BUTTON_X])             m |= HidNpadButton_Y;     // Switch fiziksel Y
    if (sdlHeld[SDL_CONTROLLER_BUTTON_LEFTSTICK])     m |= HidNpadButton_StickL;
    if (sdlHeld[SDL_CONTROLLER_BUTTON_RIGHTSTICK])    m |= HidNpadButton_StickR;
    if (sdlHeld[SDL_CONTROLLER_BUTTON_LEFTSHOULDER])  m |= HidNpadButton_L;
    if (sdlHeld[SDL_CONTROLLER_BUTTON_RIGHTSHOULDER]) m |= HidNpadButton_R;
    if (trigL > 12000)                                m |= HidNpadButton_ZL;
    if (trigR > 12000)                                m |= HidNpadButton_ZR;
    if (sdlHeld[SDL_CONTROLLER_BUTTON_START])         m |= HidNpadButton_Plus;
    if (sdlHeld[SDL_CONTROLLER_BUTTON_BACK])          m |= HidNpadButton_Minus;
    if (sdlHeld[SDL_CONTROLLER_BUTTON_DPAD_UP])       m |= HidNpadButton_Up;
    if (sdlHeld[SDL_CONTROLLER_BUTTON_DPAD_DOWN])     m |= HidNpadButton_Down;
    if (sdlHeld[SDL_CONTROLLER_BUTTON_DPAD_LEFT])     m |= HidNpadButton_Left;
    if (sdlHeld[SDL_CONTROLLER_BUTTON_DPAD_RIGHT])    m |= HidNpadButton_Right;
    return m & VALID_HOTKEY_BUTTONS;
}

static std::string formatHotkeyDisplay(const std::string& hk, const std::string& uiLang) {
    if (hk.rfind("custom:", 0) == 0) {
        u64 m = parseTokenListMask(hk.substr(7));
        if (countButtonBits(m) >= 2) return formatButtonMask(m, uiLang);
        return L(uiLang, u8"Özel: ", u8"Custom: ") + hk.substr(7);
    }
    if (hk == "l_r_y")     return "L + R + Y";
    if (hk == "zl_zr_y")   return "ZL + ZR + Y";
    if (hk == "l_r_minus") return "L + R + [-]";
    if (hk == "zl_dup")    return "ZL + " + L(uiLang, u8"Yukarı", u8"Up");
    if (hk == "l_r")       return "L + R";
    if (hk == "l_zr")      return "L + ZR";
    if (hk == "zl_zr")     return "ZL + ZR";
    return "L3 + R3";
}

static std::string formatOverlayStyleDisplay(const std::string& s, const std::string& uiLang) {
    return s == "classic" ? L(uiLang, u8"Özel Renk", u8"Custom Color") : L(uiLang, u8"Sinema", u8"Cinema");
}

static std::string formatModeDisplay(const AppConfig& cfg) {
    if (cfg.translateMode == "region")  return L(cfg.uiLang, u8"Seçili Alan", u8"Selected Area");
    if (cfg.translateMode == "classic") return L(cfg.uiLang, u8"Klasik Liste", u8"Classic List");
    return L(cfg.uiLang, u8"Tam Ekran", u8"Full Screen");
}

static std::string formatBoxColorDisplay(const std::string& c, const std::string& uiLang) {
    if (c == "navy")   return L(uiLang, u8"Lacivert", u8"Dark Navy");
    if (c == "slate")  return L(uiLang, u8"Koyu Gri", u8"Dark Gray");
    if (c == "purple") return L(uiLang, u8"Koyu Mor", u8"Dark Purple");
    if (c == "green")  return L(uiLang, u8"Koyu Yeşil", u8"Dark Green");
    if (c == "white")  return L(uiLang, u8"Beyaz", u8"White");
    return L(uiLang, u8"Siyah", u8"Black");
}

static std::string formatTextColorDisplay(const std::string& c, const std::string& uiLang) {
    if (c == "auto")   return L(uiLang, u8"Otomatik", u8"Auto");
    if (c == "yellow") return L(uiLang, u8"Sarı", u8"Yellow");
    if (c == "cyan")   return L(uiLang, u8"Mavi", u8"Blue");
    if (c == "green")  return L(uiLang, u8"Yeşil", u8"Green");
    if (c == "black")  return L(uiLang, u8"Siyah", u8"Black");
    return L(uiLang, u8"Beyaz", u8"White");
}

static std::string formatFontScaleDisplay(const std::string& s, const std::string& uiLang) {
    if (s == "small")  return L(uiLang, u8"Küçük", u8"Small");
    if (s == "medium") return L(uiLang, u8"Orta", u8"Medium");
    if (s == "large")  return L(uiLang, u8"Büyük", u8"Large");
    return L(uiLang, u8"Otomatik", u8"Auto");
}

static std::string formatBoxPadDisplay(const std::string& s, const std::string& uiLang) {
    if (s == "compact") return L(uiLang, u8"Sıkı", u8"Compact");
    if (s == "large")   return L(uiLang, u8"Geniş", u8"Large");
    return L(uiLang, u8"Normal", u8"Normal");
}

static ImU32 colorSwatchU32(const std::string& name, bool isBox, uint8_t alpha = 255) {
    if (name == "auto")   return IM_COL32(190, 210, 230, alpha);
    if (name == "navy")   return IM_COL32(18, 36, 76, alpha);
    if (name == "slate")  return IM_COL32(52, 62, 78, alpha);
    if (name == "purple") return IM_COL32(62, 24, 88, alpha);
    if (name == "green")  return isBox ? IM_COL32(14, 62, 34, alpha) : IM_COL32(72, 244, 124, alpha);
    if (name == "white")  return IM_COL32(246, 248, 252, alpha);
    if (name == "yellow") return IM_COL32(255, 224, 52, alpha);
    if (name == "cyan")   return IM_COL32(34, 238, 242, alpha);
    return IM_COL32(10, 12, 16, alpha);
}

static ImU32 overlayPreviewBorderU32(const std::string& boxColor) {
    if (boxColor == "white")  return IM_COL32(120, 132, 148, 225);
    if (boxColor == "navy")   return IM_COL32(72, 152, 238, 225);
    if (boxColor == "purple") return IM_COL32(176, 118, 244, 225);
    if (boxColor == "green")  return IM_COL32(72, 224, 134, 225);
    return IM_COL32(160, 178, 198, 210);
}

// -------------------------------------------------------
// ARKA PLAN AĞ İŞÇİSİ (GÜNCELLEME + CANLI API TESTİ)
// -------------------------------------------------------
enum class ProbeState : int { Empty = 0, Pending = 1, Testing = 2, Active = 3, Passive = 4 };
enum class UpdateState : int { Idle = 0, Checking = 1, UpToDate = 2, UpdateAvailable = 3, Installing = 4, Installed = 5, Error = 6 };
enum class NetJobKind : int { StartupCheckAndProbe = 0, ProbeOnly = 1, UpdateCheckOnly = 2, UpdateInstall = 3 };

struct NetState {
    std::atomic<bool> cancel{false};
    std::atomic<bool> running{false};
    std::atomic<int>  probeStates[4]{}; // 0:Vision, 1:OCR.Space, 2:DeepL, 3:GoogleCloud
    std::atomic<int>  updateState{static_cast<int>(UpdateState::Checking)};
    std::atomic<int>  installStage{0};
    std::atomic<int>  installPct{0};
    std::mutex        mtx;
    Updater::ReleaseInfo   release;
    Updater::InstallResult installRes;
    std::thread       worker;
    bool              hasThread = false;

    static bool isDeepLFreeKey(const std::string& key) {
        return key.size() >= 3 && key.compare(key.size() - 3, 3, ":fx") == 0;
    }

    static bool probeVision(const std::string& key) {
        if (key.empty()) return false;
        std::string url = "https://vision.googleapis.com/v1/images:annotate?key=" + key;
        auto resp = HttpClient::post(url, "{\"requests\":[]}", {"Content-Type: application/json"});
        return resp.ok();
    }

    static bool probeOcrSpace(const std::string& key) {
        if (key.empty()) return false;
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
        const char* url = isDeepLFreeKey(key)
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

    void stopWorker() {
        if (hasThread) {
            cancel.store(true, std::memory_order_release);
            if (worker.joinable()) worker.join();
            hasThread = false;
        }
        running.store(false, std::memory_order_release);
    }

    void startJob(NetJobKind kind, const AppConfig& cfgSnap) {
        // Kurulum sürerken yarıda kesme!
        if (running.load(std::memory_order_acquire) &&
            updateState.load(std::memory_order_acquire) == static_cast<int>(UpdateState::Installing)) {
            return;
        }
        stopWorker();
        cancel.store(false, std::memory_order_release);
        running.store(true, std::memory_order_release);

        if (kind == NetJobKind::StartupCheckAndProbe || kind == NetJobKind::UpdateCheckOnly) {
            updateState.store(static_cast<int>(UpdateState::Checking), std::memory_order_release);
        }
        if (kind == NetJobKind::StartupCheckAndProbe || kind == NetJobKind::ProbeOnly) {
            const std::string* keys[4] = {
                &cfgSnap.visionApiKey, &cfgSnap.ocrApiKey, &cfgSnap.deeplApiKey, &cfgSnap.googleTransApiKey
            };
            for (int i = 0; i < 4; ++i) {
                probeStates[i].store(static_cast<int>(keys[i]->empty() ? ProbeState::Empty : ProbeState::Pending),
                                     std::memory_order_release);
            }
        }
        if (kind == NetJobKind::UpdateInstall) {
            installStage.store(1, std::memory_order_release);
            installPct.store(0, std::memory_order_release);
            updateState.store(static_cast<int>(UpdateState::Installing), std::memory_order_release);
        }

        AppConfig cfgCopy = cfgSnap;
        worker = std::thread([this, kind, cfgCopy]() {
            HttpClient::setCancelFlag(&cancel);

            auto doUpdateCheck = [&]() {
                if (cancel.load(std::memory_order_acquire)) return;
                Updater::ReleaseInfo info = Updater::checkLatestRelease();
                if (cancel.load(std::memory_order_acquire)) return;
                std::lock_guard<std::mutex> lk(mtx);
                release = std::move(info);
                if (!release.ok) {
                    updateState.store(static_cast<int>(UpdateState::Error), std::memory_order_release);
                } else if (release.hasUpdate) {
                    updateState.store(static_cast<int>(UpdateState::UpdateAvailable), std::memory_order_release);
                } else {
                    updateState.store(static_cast<int>(UpdateState::UpToDate), std::memory_order_release);
                }
            };

            auto doApiProbes = [&]() {
                UsageTracker::syncApiKeys(cfgCopy.ocrApiKey, cfgCopy.visionApiKey,
                                          cfgCopy.googleTransApiKey, cfgCopy.deeplApiKey);
                auto runOne = [&](int idx, bool (*fn)(const std::string&), const std::string& key) {
                    if (cancel.load(std::memory_order_acquire)) return;
                    if (key.empty()) {
                        probeStates[idx].store(static_cast<int>(ProbeState::Empty), std::memory_order_release);
                        return;
                    }
                    probeStates[idx].store(static_cast<int>(ProbeState::Testing), std::memory_order_release);
                    bool ok = fn(key);
                    if (cancel.load(std::memory_order_acquire)) return;
                    probeStates[idx].store(static_cast<int>(ok ? ProbeState::Active : ProbeState::Passive),
                                           std::memory_order_release);
                };
                runOne(0, probeVision,          cfgCopy.visionApiKey);
                runOne(1, probeOcrSpace,        cfgCopy.ocrApiKey);
                runOne(2, probeDeepL,           cfgCopy.deeplApiKey);
                runOne(3, probeGoogleTranslate, cfgCopy.googleTransApiKey);
            };

            if (kind == NetJobKind::StartupCheckAndProbe) {
                doUpdateCheck();
                doApiProbes();
            } else if (kind == NetJobKind::ProbeOnly) {
                doApiProbes();
            } else if (kind == NetJobKind::UpdateCheckOnly) {
                doUpdateCheck();
            } else if (kind == NetJobKind::UpdateInstall) {
                Updater::ReleaseInfo relCopy;
                {
                    std::lock_guard<std::mutex> lk(mtx);
                    relCopy = release;
                }
                Updater::InstallResult res = Updater::downloadAndInstall(relCopy, &installPct, &installStage);
                if (!cancel.load(std::memory_order_acquire)) {
                    std::lock_guard<std::mutex> lk(mtx);
                    installRes = std::move(res);
                    if (installRes.ok) {
                        updateState.store(static_cast<int>(UpdateState::Installed), std::memory_order_release);
                    } else {
                        release.errorMsgTR = installRes.errorMsgTR;
                        release.errorMsgEN = installRes.errorMsgEN;
                        updateState.store(static_cast<int>(UpdateState::Error), std::memory_order_release);
                    }
                }
            }

            HttpClient::setCancelFlag(nullptr);
            running.store(false, std::memory_order_release);
        });
        hasThread = true;
    }
};

// (Tüm 102 ülke bayrağı app/include/flags_imgui.hpp içinde tanımlıdır)

// -------------------------------------------------------
// VEKTÖR İKONLAR (5 SEKME, Wİ-Fİ, HELP, SOSYAL MEDYA)
// -------------------------------------------------------
static void DrawNavIcon(ImDrawList* dl, int tabIdx, ImVec2 c, ImU32 col) {
    if (tabIdx == 0) {
        dl->AddCircle({c.x - 4.5f, c.y}, 4.5f, col, 16, 2.0f);
        dl->AddLine({c.x, c.y}, {c.x + 9.5f, c.y}, col, 2.0f);
        dl->AddLine({c.x + 6.0f, c.y}, {c.x + 6.0f, c.y + 4.0f}, col, 2.0f);
        dl->AddLine({c.x + 9.0f, c.y}, {c.x + 9.0f, c.y + 3.5f}, col, 2.0f);
    } else if (tabIdx == 1) {
        for (int i = -1; i <= 1; ++i) {
            float y = c.y + i * 5.8f;
            dl->AddLine({c.x - 9.0f, y}, {c.x + 9.0f, y}, col, 1.8f);
            float kx = (i == 0) ? (c.x + 3.0f) : (c.x - 3.0f);
            dl->AddCircleFilled({kx, y}, 2.7f, col, 12);
        }
    } else if (tabIdx == 2) {
        // Güncelleme (İndirme oku)
        dl->AddLine({c.x, c.y - 7.5f}, {c.x, c.y + 3.2f}, col, 2.0f);
        dl->AddLine({c.x - 4.2f, c.y - 0.5f}, {c.x, c.y + 3.8f}, col, 2.0f);
        dl->AddLine({c.x + 4.2f, c.y - 0.5f}, {c.x, c.y + 3.8f}, col, 2.0f);
        dl->AddLine({c.x - 7.0f, c.y + 7.2f}, {c.x + 7.0f, c.y + 7.2f}, col, 2.0f);
    } else if (tabIdx == 3) {
        dl->AddRect({c.x - 8.5f, c.y - 7.5f}, {c.x + 8.5f, c.y + 7.5f}, col, 2.5f, 0, 1.8f);
        dl->AddLine({c.x, c.y - 7.5f}, {c.x, c.y + 7.5f}, col, 1.5f);
        dl->AddLine({c.x - 5.5f, c.y - 2.5f}, {c.x - 2.0f, c.y - 2.5f}, col, 1.4f);
        dl->AddLine({c.x + 2.0f, c.y - 2.5f}, {c.x + 5.5f, c.y - 2.5f}, col, 1.4f);
        dl->AddLine({c.x + 2.0f, c.y + 2.0f}, {c.x + 5.5f, c.y + 2.0f}, col, 1.4f);
    } else {
        dl->AddCircleFilled({c.x - 3.6f, c.y - 2.2f}, 4.2f, col, 14);
        dl->AddCircleFilled({c.x + 3.6f, c.y - 2.2f}, 4.2f, col, 14);
        dl->AddTriangleFilled({c.x - 7.5f, c.y - 0.5f}, {c.x + 7.5f, c.y - 0.5f}, {c.x, c.y + 8.0f}, col);
    }
}

static void DrawWifiIcon(ImDrawList* dl, ImVec2 c, ImU32 col) {
    const float pi = 3.1415926f;
    dl->PathArcTo({c.x, c.y + 7.0f}, 15.0f, -pi * 0.78f, -pi * 0.22f, 16);
    dl->PathStroke(col, 0, 2.4f);
    dl->PathArcTo({c.x, c.y + 7.0f}, 10.0f, -pi * 0.76f, -pi * 0.24f, 14);
    dl->PathStroke(col, 0, 2.4f);
    dl->PathArcTo({c.x, c.y + 7.0f}, 5.5f, -pi * 0.74f, -pi * 0.26f, 10);
    dl->PathStroke(col, 0, 2.2f);
    dl->AddCircleFilled({c.x, c.y + 7.5f}, 2.4f, col, 12);
}

static void DrawHelpCardIcon(ImDrawList* dl, HelpIcon icon, ImVec2 c, ImU32 col) {
    switch (icon) {
        case HelpIcon::Memory: {
            dl->AddRect({c.x - 6.5f, c.y - 6.5f}, {c.x + 6.5f, c.y + 6.5f}, col, 2.0f, 0, 1.8f);
            dl->AddRectFilled({c.x - 2.8f, c.y - 2.8f}, {c.x + 2.8f, c.y + 2.8f}, col, 1.0f);
            for (int i = -1; i <= 1; i += 2) {
                dl->AddLine({c.x + i * 3.0f, c.y - 9.5f}, {c.x + i * 3.0f, c.y - 6.5f}, col, 1.6f);
                dl->AddLine({c.x + i * 3.0f, c.y + 6.5f}, {c.x + i * 3.0f, c.y + 9.5f}, col, 1.6f);
                dl->AddLine({c.x - 9.5f, c.y + i * 3.0f}, {c.x - 6.5f, c.y + i * 3.0f}, col, 1.6f);
                dl->AddLine({c.x + 6.5f, c.y + i * 3.0f}, {c.x + 9.5f, c.y + i * 3.0f}, col, 1.6f);
            }
            break;
        }
        case HelpIcon::Hotkey: {
            dl->AddRect({c.x - 9.0f, c.y - 5.5f}, {c.x + 9.0f, c.y + 5.5f}, col, 4.0f, 0, 1.8f);
            dl->AddLine({c.x - 5.5f, c.y}, {c.x - 1.5f, c.y}, col, 1.8f);
            dl->AddLine({c.x - 3.5f, c.y - 2.0f}, {c.x - 3.5f, c.y + 2.0f}, col, 1.8f);
            dl->AddCircleFilled({c.x + 4.5f, c.y - 1.3f}, 1.4f, col, 8);
            dl->AddCircleFilled({c.x + 2.5f, c.y + 1.4f}, 1.4f, col, 8);
            break;
        }
        case HelpIcon::Live: {
            dl->AddCircle({c.x, c.y}, 8.5f, col, 20, 1.8f);
            dl->AddTriangleFilled({c.x - 2.5f, c.y - 4.2f}, {c.x - 2.5f, c.y + 4.2f}, {c.x + 4.8f, c.y}, col);
            break;
        }
        case HelpIcon::Mode: {
            dl->AddRect({c.x - 8.5f, c.y - 6.5f}, {c.x + 8.5f, c.y + 6.5f}, col, 2.0f, 0, 1.8f);
            dl->AddRectFilled({c.x - 5.5f, c.y + 1.0f}, {c.x + 5.5f, c.y + 4.0f}, col, 1.0f);
            break;
        }
        case HelpIcon::Area: {
            float d = 7.5f, s = 4.0f;
            dl->AddLine({c.x - d, c.y - d}, {c.x - d + s, c.y - d}, col, 2.0f);
            dl->AddLine({c.x - d, c.y - d}, {c.x - d, c.y - d + s}, col, 2.0f);
            dl->AddLine({c.x + d, c.y - d}, {c.x + d - s, c.y - d}, col, 2.0f);
            dl->AddLine({c.x + d, c.y - d}, {c.x + d, c.y - d + s}, col, 2.0f);
            dl->AddLine({c.x - d, c.y + d}, {c.x - d + s, c.y + d}, col, 2.0f);
            dl->AddLine({c.x - d, c.y + d}, {c.x - d, c.y + d - s}, col, 2.0f);
            dl->AddLine({c.x + d, c.y + d}, {c.x + d - s, c.y + d}, col, 2.0f);
            dl->AddLine({c.x + d, c.y + d}, {c.x + d, c.y + d - s}, col, 2.0f);
            break;
        }
        case HelpIcon::Api: {
            DrawNavIcon(dl, 0, c, col);
            break;
        }
        case HelpIcon::Update: {
            DrawNavIcon(dl, 2, c, col);
            break;
        }
    }
}

enum class SocialBrand { Instagram, Discord, YouTube, TikTok };

static void DrawSocialBrandIcon(ImDrawList* dl, SocialBrand brand, ImVec2 p, float sz) {
    ImVec2 p2 = {p.x + sz, p.y + sz};
    ImVec2 c  = {p.x + sz * 0.5f, p.y + sz * 0.5f};
    const ImU32 WHITE = IM_COL32(255, 255, 255, 255);

    if (brand == SocialBrand::Instagram) {
        dl->AddRectFilled(p, p2, IM_COL32(218, 42, 122, 255), 10.0f);
        dl->AddCircleFilled({p.x + sz * 0.28f, p2.y - sz * 0.24f}, sz * 0.30f, IM_COL32(252, 152, 48, 120), 18);
        dl->AddCircleFilled({p2.x - sz * 0.24f, p.y + sz * 0.24f}, sz * 0.28f, IM_COL32(138, 46, 224, 110), 18);
        dl->AddRect(p, p2, IM_COL32(255, 165, 210, 175), 10.0f, 0, 1.4f);
        float m = sz * 0.22f;
        dl->AddRect({p.x + m, p.y + m}, {p2.x - m, p2.y - m}, WHITE, 5.5f, 0, 2.2f);
        dl->AddCircle(c, sz * 0.16f, WHITE, 20, 2.2f);
        dl->AddCircleFilled({p2.x - sz * 0.30f, p.y + sz * 0.30f}, 2.0f, WHITE, 10);
    } else if (brand == SocialBrand::Discord) {
        const ImU32 BLURPLE = IM_COL32(88, 101, 242, 255);
        dl->AddRectFilled(p, p2, BLURPLE, 10.0f);
        dl->AddRectFilled({c.x - sz * 0.27f, c.y - sz * 0.14f}, {c.x + sz * 0.27f, c.y + sz * 0.16f}, WHITE, 5.0f);
        dl->AddRectFilled({c.x - sz * 0.22f, c.y - sz * 0.22f}, {c.x - sz * 0.06f, c.y - sz * 0.10f}, WHITE, 2.0f);
        dl->AddRectFilled({c.x + sz * 0.06f, c.y - sz * 0.22f}, {c.x + sz * 0.22f, c.y - sz * 0.10f}, WHITE, 2.0f);
        dl->AddCircleFilled({c.x - sz * 0.11f, c.y + sz * 0.01f}, sz * 0.065f, BLURPLE, 12);
        dl->AddCircleFilled({c.x + sz * 0.11f, c.y + sz * 0.01f}, sz * 0.065f, BLURPLE, 12);
    } else if (brand == SocialBrand::YouTube) {
        dl->AddRectFilled(p, p2, IM_COL32(228, 28, 36, 255), 10.0f);
        dl->AddTriangleFilled(
            {c.x - sz * 0.14f, c.y - sz * 0.19f},
            {c.x - sz * 0.14f, c.y + sz * 0.19f},
            {c.x + sz * 0.21f, c.y}, WHITE);
    } else {
        const ImU32 BG      = IM_COL32(15, 18, 26, 255);
        const ImU32 CYAN    = IM_COL32(0, 242, 234, 255);
        const ImU32 MAGENTA = IM_COL32(255, 0, 80, 255);
        dl->AddRectFilled(p, p2, BG, 10.0f);
        dl->AddRect(p, p2, IM_COL32(75, 90, 115, 220), 10.0f, 0, 1.4f);
        auto drawNote = [&](float ox, float oy, ImU32 col) {
            float sx = c.x + 2.0f + ox, sy = c.y - 10.0f + oy;
            dl->AddRectFilled({sx, sy}, {sx + 3.5f, sy + 16.0f}, col, 1.0f);
            dl->AddRectFilled({sx + 3.0f, sy + 1.0f}, {sx + 9.0f, sy + 4.5f}, col, 1.0f);
            dl->AddCircleFilled({sx - 3.5f, sy + 15.0f}, 5.2f, col, 16);
        };
        drawNote(-1.8f, -1.4f, CYAN);
        drawNote( 1.8f,  1.4f, MAGENTA);
        drawNote( 0.0f,  0.0f, WHITE);
        dl->AddCircleFilled({c.x - 1.5f, c.y + 5.0f}, 2.0f, BG, 10);
    }
}

// Parlayan Neon Yeşil "by SertAy" imzası (katmanlı ışık halesi + yıldız + neon alt şerit!)
static void DrawSertAySignature(ImDrawList* dl, ImFont* fontSmall, ImFont* fontBody, float centerX, float y, Uint32 nowMs) {
    const char* p1   = "by ";
    const char* name = "SertAy";
    ImVec2 s1 = fontSmall->CalcTextSizeA(17.0f, FLT_MAX, 0.0f, p1);
    ImVec2 s2 = fontBody->CalcTextSizeA(22.0f, FLT_MAX, 0.0f, name);

    const float starW  = 16.0f;
    const float totW   = starW + s1.x + s2.x;
    const float startX = centerX - totW * 0.5f;

    // Hafif nefes alan neon parlama (60 FPS)
    const float pulse = 0.78f + 0.22f * std::sin(static_cast<float>(nowMs) * 0.0032f);
    const int glowA1  = static_cast<int>(42.0f * pulse);
    const int glowA2  = static_cast<int>(92.0f * pulse);

    // Parlayan neon yeşil yıldız
    float sx = startX + 6.0f;
    float sy = y + s2.y * 0.52f;
    dl->AddCircleFilled({sx, sy}, 7.5f, IM_COL32(25, 255, 95, glowA1), 16);
    dl->AddLine({sx, sy - 5.5f}, {sx, sy + 5.5f}, IM_COL32(70, 255, 130, 235), 1.6f);
    dl->AddLine({sx - 5.5f, sy}, {sx + 5.5f, sy}, IM_COL32(70, 255, 130, 235), 1.6f);
    dl->AddCircleFilled({sx, sy}, 2.1f, IM_COL32(225, 255, 232, 255), 10);

    float tx = startX + starW;
    dl->AddText(fontSmall, 17.0f, {tx, y + (s2.y - s1.y) * 0.65f}, IM_COL32(146, 206, 166, 230), p1);
    tx += s1.x;

    // Katmanlı neon yeşil dış ışıma (glow)
    dl->AddRectFilled({tx - 6.0f, y - 2.0f}, {tx + s2.x + 6.0f, y + s2.y + 7.0f},
                      IM_COL32(20, 255, 90, static_cast<int>(22.0f * pulse)), 10.0f);
    static constexpr float gx[4] = {-1.8f, 1.8f, 0.0f, 0.0f};
    static constexpr float gy[4] = { 0.0f, 0.0f,-1.6f, 1.6f};
    for (int i = 0; i < 4; ++i) {
        dl->AddText(fontBody, 22.0f, {tx + gx[i], y + gy[i]}, IM_COL32(25, 255, 95, glowA2), name);
    }
    // Parlak neon yeşil çekirdek metin
    dl->AddText(fontBody, 22.0f, {tx, y}, IM_COL32(92, 255, 138, 255), name);

    // Parlayan alt neon çizgi + yumuşak yansıma
    float ulY = y + s2.y + 3.0f;
    dl->AddRectFilled({tx - 3.0f, ulY - 1.5f}, {tx + s2.x + 3.0f, ulY + 4.5f}, IM_COL32(20, 255, 90, glowA1 + 25), 3.0f);
    dl->AddRectFilled({tx, ulY}, {tx + s2.x, ulY + 2.4f}, IM_COL32(62, 255, 118, 255), 1.2f);
    dl->AddRectFilled({tx + s2.x * 0.18f, ulY + 0.4f}, {tx + s2.x * 0.82f, ulY + 1.8f}, IM_COL32(218, 255, 228, 235), 1.0f);
}

// -------------------------------------------------------
// KLAVYE & QR ÜRETİCİ
// -------------------------------------------------------
static std::string openKeyboard(const std::string& cur, const char* guide) {
    SwkbdConfig kbd;
    if (R_FAILED(swkbdCreate(&kbd, 0))) return cur;
    swkbdConfigMakePresetDefault(&kbd);
    swkbdConfigSetInitialText(&kbd, cur.c_str());
    swkbdConfigSetGuideText(&kbd, guide);
    char buf[512] = {0};
    Result rc = swkbdShow(&kbd, buf, sizeof(buf));
    swkbdClose(&kbd);
    return R_SUCCEEDED(rc) ? std::string(buf) : cur;
}

static SDL_Texture* GenerateQRTexture(SDL_Renderer* ren, const std::string& text) {
    uint8_t qrcode[qrcodegen_BUFFER_LEN_MAX];
    uint8_t tempBuffer[qrcodegen_BUFFER_LEN_MAX];
    bool ok = qrcodegen_encodeText(text.c_str(), tempBuffer, qrcode, qrcodegen_Ecc_LOW,
        qrcodegen_VERSION_MIN, qrcodegen_VERSION_MAX, qrcodegen_Mask_AUTO, true);
    if (!ok) return nullptr;

    int size = qrcodegen_getSize(qrcode);
    int scale = 5;
    int texSize = size * scale;

    SDL_Surface* surf = SDL_CreateRGBSurfaceWithFormat(0, texSize, texSize, 32, SDL_PIXELFORMAT_RGBA32);
    if (!surf) return nullptr;

    uint32_t* pixels = static_cast<uint32_t*>(surf->pixels);
    for (int y = 0; y < texSize; y++) {
        for (int x = 0; x < texSize; x++) {
            bool isBlack = qrcodegen_getModule(qrcode, x / scale, y / scale);
            pixels[y * texSize + x] = isBlack ? 0xFF000000 : 0xFFFFFFFF;
        }
    }

    SDL_Texture* tex = SDL_CreateTextureFromSurface(ren, surf);
    SDL_FreeSurface(surf);
    return tex;
}

static std::string maskKeyPreview(const std::string& key) {
    if (key.empty()) return {};
    if (key.size() <= 14) return key;
    return key.substr(0, 8) + "..." + key.substr(key.size() - 5);
}

// -------------------------------------------------------
// MAIN
// -------------------------------------------------------
int main(int argc, char* argv[]) {
    (void)argc; (void)argv;
    plInitialize(PlServiceType_User);
    socketInitializeDefault();
    nifmInitialize(NifmServiceType_User);
    HttpClient::init();

    // Switch dokunmatiğini doğrudan SDL_FINGER* ile 1280x720 mantıksal piksele eşle (çift tıklama/kayma önlenir)
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
    SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER | SDL_INIT_GAMECONTROLLER);

    SDL_Window* win = SDL_CreateWindow("TranslateNX V" TNX_VERSION,
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
        1280, 720,
        SDL_WINDOW_SHOWN | SDL_WINDOW_ALLOW_HIGHDPI);
    if (!win) { HttpClient::cleanup(); nifmExit(); socketExit(); plExit(); return -1; }

    SDL_Renderer* ren = SDL_CreateRenderer(win, -1,
        SDL_RENDERER_PRESENTVSYNC | SDL_RENDERER_ACCELERATED);
    if (!ren) { SDL_DestroyWindow(win); HttpClient::cleanup(); nifmExit(); socketExit(); plExit(); return -1; }

    SDL_RenderSetLogicalSize(ren, 1280, 720);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr; // Sabit 1280x720 arayüz -> SD kartta gereksiz imgui.ini oluşturma

    // --- 3 KATMANLI TİPOGRAFİ (BODY 21px, TITLE 28px, SMALL 17px) ---
    PlFontData fntStd{};
    ImFont* fontBody  = nullptr;
    ImFont* fontTitle = nullptr;
    ImFont* fontSmall = nullptr;

    // Harfler istendikçe çizilir (ImGui 1.92 dinamik atlas): bir yazı tipinde olmayan harf sıradakinden alınır
    if (R_SUCCEEDED(plGetSharedFontByType(&fntStd, PlSharedFontType_Standard)) && fntStd.address &&
        stbtt_InitFont(&g_consoleInfo, static_cast<const unsigned char*>(fntStd.address), 0)) {
        g_consoleFont = static_cast<const unsigned char*>(fntStd.address);
        // Arapça, Tayca, Hintçe hep gömülü tipten; "own" hâlinde Latin / Yunan / Kiril harfleri, rakam ve noktalama da
        static const ImWchar kScripts[]  = {0x0600, 0x077F, 0x0900, 0x097F, 0x0E00, 0x0E7F, 0xF400, 0xF63F, 0xF700, 0xF8FF, 0xFB50, 0xFDFF, 0xFE70, 0xFEFC, 0};
        static const ImWchar kAlphabet[] = {0x0021, 0x052F, 0x0600, 0x077F, 0x0900, 0x097F, 0x0E00, 0x0E7F, 0x1E00, 0x1EFF, 0x2010, 0x2044,
                                            0xF400, 0xF63F, 0xF700, 0xF8FF, 0xFB50, 0xFDFF, 0xFE70, 0xFEFC, 0};
        const auto capHeight = [](const stbtt_fontinfo* f) {
            int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
            return stbtt_GetCodepointBox(f, 'H', &x0, &y0, &x1, &y1) && y1 > 0 ? static_cast<float>(y1) : 0.0f;
        };
        const float cap = capHeight(&g_consoleInfo) * stbtt_ScaleForPixelHeight(&g_consoleInfo, 1.0f);
        const auto build = [&](float px, bool alphabet) -> ImFont* {
            ImFontConfig fc;
            fc.FontDataOwnedByAtlas = false;
            fc.GlyphExcludeRanges   = alphabet ? kAlphabet : kScripts;
            ImFont* font = io.Fonts->AddFontFromMemoryTTF(fntStd.address, fntStd.size, px, &fc);
            fc.MergeMode = true;
            ImFontConfig own = fc;
            own.GlyphExcludeRanges = nullptr;
            for (int id = 0; id < UiFonts::kCount; ++id) {
                const unsigned char* data = UiFonts::data(id);
                stbtt_fontinfo info;
                if (!data || !stbtt_InitFont(&info, data, 0)) continue;
                // Büyük harf boyu konsolun yazı tipiyle aynı olsun; diğer yazılar da aynı orana göre büyür
                const float h     = id == UiFonts::Latin ? capHeight(&info) : 0.0f;
                const float scale = h > 0.0f && cap > 0.0f ? cap / h
                                  : stbtt_ScaleForMappingEmToPixels(&info, 1.0f) * (cap > 0.0f ? cap / 0.72f : 1.0f);
                io.Fonts->AddFontFromMemoryTTF(const_cast<unsigned char*>(data), static_cast<int>(UiFonts::kFonts[id].size),
                                               px * scale / stbtt_ScaleForPixelHeight(&info, 1.0f), &own);
            }
            for (PlSharedFontType t : {PlSharedFontType_ChineseSimplified, PlSharedFontType_ExtChineseSimplified,
                                       PlSharedFontType_ChineseTraditional, PlSharedFontType_KO}) {
                PlFontData fd{};
                if (R_SUCCEEDED(plGetSharedFontByType(&fd, t)) && fd.address) {
                    io.Fonts->AddFontFromMemoryTTF(fd.address, fd.size, px, &fc);
                }
            }
            return font;
        };
        const float sizes[3] = {21.0f, 28.0f, 17.0f};
        for (int i = 0; i < 3; ++i) g_fontPairs[i].console = build(sizes[i], false);
        for (int i = 0; i < 3; ++i) g_fontPairs[i].own     = build(sizes[i], true);
        fontBody  = g_fontPairs[0].console;
        fontTitle = g_fontPairs[1].console;
        fontSmall = g_fontPairs[2].console;
    }
    GImTextShaper = shapeForImGui;
    if (!fontBody)  fontBody  = io.Fonts->AddFontDefault();
    if (!fontTitle) fontTitle = fontBody;
    if (!fontSmall) fontSmall = fontBody;

    ImGui::StyleColorsDark();
    ImGuiStyle& sty = ImGui::GetStyle();
    sty.WindowRounding = 0.0f;
    sty.ChildRounding  = 10.0f;
    sty.FrameRounding  = 8.0f;
    sty.PopupRounding  = 14.0f;
    sty.WindowBorderSize = 0.0f;
    sty.ChildBorderSize  = 0.0f;
    sty.ScrollbarSize    = 8.0f;
    sty.ScrollbarRounding = 6.0f;
    sty.FramePadding = ImVec2(12, 8);
    sty.ItemSpacing  = ImVec2(10, 8);
    sty.Colors[ImGuiCol_WindowBg]      = ImVec4(0.03f, 0.045f, 0.08f, 1.0f);
    sty.Colors[ImGuiCol_ChildBg]       = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
    sty.Colors[ImGuiCol_PopupBg]       = ImVec4(0.055f, 0.08f, 0.14f, 0.98f);
    sty.Colors[ImGuiCol_Border]        = ImVec4(0.12f, 0.24f, 0.38f, 0.85f);
    sty.Colors[ImGuiCol_ScrollbarBg]   = ImVec4(0.04f, 0.06f, 0.11f, 0.6f);
    sty.Colors[ImGuiCol_ScrollbarGrab] = ImVec4(0.05f, 0.72f, 0.78f, 0.85f);
    sty.Colors[ImGuiCol_ScrollbarGrabHovered] = ImVec4(0.10f, 0.88f, 0.92f, 1.0f);

    ImGui_ImplSDL2_InitForSDLRenderer(win, ren);
    ImGui_ImplSDLRenderer2_Init(ren);

    AppConfig cfg;
    LoadConfig(cfg);
    if (!I18n::isSupported(cfg.uiLang)) cfg.uiLang = "EN";
    UsageTracker::syncApiKeys(cfg.ocrApiKey, cfg.visionApiKey, cfg.googleTransApiKey, cfg.deeplApiKey);

    NetState net;
    net.startJob(NetJobKind::StartupCheckAndProbe, cfg);

    SDL_Surface* lsurf = SDL_CreateRGBSurfaceWithFormatFrom(
        (void*)logo_pixels, logo_width, logo_height, 32, logo_width * 4, SDL_PIXELFORMAT_RGBA32);
    SDL_Texture* logoTex = nullptr;
    if (lsurf) { logoTex = SDL_CreateTextureFromSurface(ren, lsurf); SDL_FreeSurface(lsurf); }

    SDL_Texture* qrTex = GenerateQRTexture(ren, "https://linktr.ee/sertay");

    const float W   = 1280.0f;
    const float H   = 720.0f;
    const float SBW = 288.0f;
    const float FTH = 44.0f;
    const float CTH = H - FTH;
    const float CTW = W - SBW;

    static constexpr int NUM_TABS = 5; // 0:API, 1:Ayarlar, 2:Güncelleme, 3:Yardım, 4:İletişim
    int  tab   = 0;
    int  focus = 0;
    bool done  = false;
    int  resetScrollFrames = 0;

    // Akıcı (60 FPS lerp) kaydırma durumu — her sekme açılışta en üstten (0) başlar!
    float smoothScrollY  = 0.0f;
    float targetScrollY  = 0.0f;
    bool  followFocusScroll = false;
    float freeScrollDelta = 0.0f;

    // Switch Dokunmatik Ekran durumu (Dokunma + Akıcı Parmakla Kaydırma + İvme)
    bool         touchActive      = false;
    SDL_FingerID touchFingerId    = 0;
    float        touchStartX      = 0.0f;
    float        touchStartY      = 0.0f;
    float        touchLastY       = 0.0f;
    bool         touchDragging    = false;
    float        touchDragVelY    = 0.0f;
    int          touchClearHoverFrames = 0;

    // Hedef Dil Modalı dokunmatik kaydırma durumu
    bool  langTouchScrollMode = false;
    float langScrollTargetY   = 0.0f;
    float langScrollY         = 0.0f;

    auto switchTab = [&](int newTab) {
        tab = ((newTab % NUM_TABS) + NUM_TABS) % NUM_TABS;
        focus = 0;
        smoothScrollY = 0.0f;
        targetScrollY = 0.0f;
        freeScrollDelta = 0.0f;
        followFocusScroll = false;
        resetScrollFrames = 2;
    };

    int  stick_ly = 0;
    int  stick_ry = 0;
    int  trig_l   = 0;
    int  trig_r   = 0;
    bool dpad_up  = false;
    bool dpad_down = false;
    bool sdlHeld[SDL_CONTROLLER_BUTTON_MAX] = {};
    Uint32 last_focus_move = 0;
    Uint32 wifiToastUntil  = 0;

    auto itemCount = [&]() -> int {
        if (tab == 0) return 5; // Wi-Fi Hero + 4 API Keys
        if (tab == 1) return (cfg.bridgeEnabled ? 2 : 3) + 2 + 7 + 2; // Card1 + Card2(2) + Card3(7) + Card4(2)
        return 0;
    };

    bool showWebModal    = false;
    bool showLangModal   = false;
    bool langModalUi     = false; // true: arayüz dili, false: hedef dil
    bool showHotkeyModal = false;
    bool hotkeyCaptureMode = false;
    int  langModalFocus   = 0;
    int  hotkeyModalFocus = 0;

    // Özel Kısayol Kayıt durumu (Overlay CustomHotkeyCaptureGui ile birebir)
    bool hkWaitRelease = true;
    u64  hkLastMask    = 0;
    u64  hkPeakMask    = 0;
    int  hkHoldFrames  = 0;
    bool hkUhConflict  = false;
    u64  hkUhMask      = readUltraHandComboMask();
    static constexpr int HK_CONFIRM_FRAMES = 28;

    SDL_Texture* dynQrTex = nullptr;
    bool btn_a_pressed = false;
    bool btn_b_pressed = false;
    bool btn_x_pressed = false;
    bool btn_y_pressed = false;
    int  btn_lr_dir = 0;

    while (!done) {
        const bool anyModal = (showWebModal || showLangModal || showHotkeyModal);
        const bool isInstallingUpdate = (net.updateState.load(std::memory_order_acquire) == static_cast<int>(UpdateState::Installing));

        if (touchClearHoverFrames > 0) {
            touchClearHoverFrames--;
            if (touchClearHoverFrames == 0 && !touchActive) {
                io.AddMousePosEvent(-9999.0f, -9999.0f);
            }
        }

        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            ImGui_ImplSDL2_ProcessEvent(&ev);
            if (ev.type == SDL_QUIT && !isInstallingUpdate) done = true;

            // ─── SWITCH DOKUNMATİK EKRAN (DOKUNMA + PARMAKLA KAYDIRMA) ───
            if (ev.type == SDL_FINGERDOWN) {
                if (!touchActive) {
                    const float tx = std::clamp(ev.tfinger.x, 0.0f, 1.0f) * W;
                    const float ty = std::clamp(ev.tfinger.y, 0.0f, 1.0f) * H;
                    touchActive   = true;
                    touchFingerId = ev.tfinger.fingerId;
                    touchStartX   = tx;
                    touchStartY   = ty;
                    touchLastY    = ty;
                    touchDragging = false;
                    touchDragVelY = 0.0f;
                    touchClearHoverFrames = 0;
                    io.AddMouseSourceEvent(ImGuiMouseSource_TouchScreen);
                    io.AddMousePosEvent(tx, ty);
                    io.AddMouseButtonEvent(0, true);
                }
            } else if (ev.type == SDL_FINGERMOTION) {
                if (touchActive && ev.tfinger.fingerId == touchFingerId) {
                    const float tx = std::clamp(ev.tfinger.x, 0.0f, 1.0f) * W;
                    const float ty = std::clamp(ev.tfinger.y, 0.0f, 1.0f) * H;
                    const float dy = ty - touchLastY;
                    const float dist = std::hypot(tx - touchStartX, ty - touchStartY);
                    if (!touchDragging && dist > 14.0f) {
                        touchDragging = true;
                        // Kaydırmaya geçildi -> yanlışlıkla butona tıklanmasını iptal et!
                        io.AddMousePosEvent(-9999.0f, -9999.0f);
                        io.AddMouseButtonEvent(0, false);
                    }
                    if (touchDragging) {
                        if (showLangModal) {
                            langTouchScrollMode = true;
                            langScrollTargetY -= dy;
                            langScrollY -= dy;
                        } else if (!anyModal && touchStartX >= SBW) {
                            followFocusScroll = false;
                            targetScrollY -= dy;
                            smoothScrollY -= dy;
                        }
                        touchDragVelY = -dy;
                    } else {
                        io.AddMousePosEvent(tx, ty);
                    }
                    touchLastY = ty;
                }
            } else if (ev.type == SDL_FINGERUP) {
                if (touchActive && ev.tfinger.fingerId == touchFingerId) {
                    const float tx = std::clamp(ev.tfinger.x, 0.0f, 1.0f) * W;
                    const float ty = std::clamp(ev.tfinger.y, 0.0f, 1.0f) * H;
                    if (!touchDragging) {
                        io.AddMouseSourceEvent(ImGuiMouseSource_TouchScreen);
                        io.AddMousePosEvent(tx, ty);
                        io.AddMouseButtonEvent(0, false);
                        touchClearHoverFrames = 2;
                    } else {
                        // Parmak kaldırıldığında yumuşak kayma ivmesi
                        if (showLangModal) {
                            langScrollTargetY += touchDragVelY * 4.5f;
                        } else if (!anyModal && touchStartX >= SBW) {
                            targetScrollY += touchDragVelY * 4.5f;
                        }
                    }
                    touchActive   = false;
                    touchDragging = false;
                    touchDragVelY = 0.0f;
                }
            }

            if (ev.type == SDL_CONTROLLERBUTTONDOWN || ev.type == SDL_CONTROLLERBUTTONUP) {
                bool pressed = (ev.type == SDL_CONTROLLERBUTTONDOWN);
                int btn = ev.cbutton.button;
                if (btn >= 0 && btn < SDL_CONTROLLER_BUTTON_MAX) {
                    sdlHeld[btn] = pressed;
                }
                if (btn == SDL_CONTROLLER_BUTTON_DPAD_UP)   dpad_up = pressed;
                if (btn == SDL_CONTROLLER_BUTTON_DPAD_DOWN) dpad_down = pressed;

                if (pressed && !hotkeyCaptureMode) {
                    if (btn == SDL_CONTROLLER_BUTTON_START && !isInstallingUpdate) done = true;
                    if (btn == SDL_CONTROLLER_BUTTON_LEFTSHOULDER && !anyModal && !isInstallingUpdate) {
                        switchTab(tab - 1);
                    }
                    if (btn == SDL_CONTROLLER_BUTTON_RIGHTSHOULDER && !anyModal && !isInstallingUpdate) {
                        switchTab(tab + 1);
                    }
                    if (btn == SDL_CONTROLLER_BUTTON_DPAD_UP && (tab == 0 || tab == 1) && !anyModal) {
                        focus--; if (focus < 0) focus = itemCount() - 1;
                        last_focus_move = SDL_GetTicks();
                        followFocusScroll = true;
                    }
                    if (btn == SDL_CONTROLLER_BUTTON_DPAD_DOWN && (tab == 0 || tab == 1) && !anyModal) {
                        focus++; if (focus >= itemCount()) focus = 0;
                        last_focus_move = SDL_GetTicks();
                        followFocusScroll = true;
                    }
                    if (btn == SDL_CONTROLLER_BUTTON_DPAD_LEFT && tab == 1 && !anyModal) {
                        btn_lr_dir = -1;
                    }
                    if (btn == SDL_CONTROLLER_BUTTON_DPAD_RIGHT && tab == 1 && !anyModal) {
                        btn_lr_dir = 1;
                    }
                    if (btn == SDL_CONTROLLER_BUTTON_B) btn_a_pressed = true; // Fiziksel A
                    if (btn == SDL_CONTROLLER_BUTTON_A) btn_b_pressed = true; // Fiziksel B
                    if (btn == SDL_CONTROLLER_BUTTON_Y) btn_x_pressed = true; // Fiziksel X
                    if (btn == SDL_CONTROLLER_BUTTON_X) btn_y_pressed = true; // Fiziksel Y
                }
            }
            if (ev.type == SDL_CONTROLLERAXISMOTION) {
                if (ev.caxis.axis == SDL_CONTROLLER_AXIS_LEFTY)        stick_ly = ev.caxis.value;
                if (ev.caxis.axis == SDL_CONTROLLER_AXIS_RIGHTY)       stick_ry = ev.caxis.value;
                if (ev.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERLEFT)  trig_l   = ev.caxis.value;
                if (ev.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERRIGHT) trig_r   = ev.caxis.value;
            }
        }

        Uint32 now = SDL_GetTicks();
        if (!anyModal && (tab == 0 || tab == 1)) {
            if (now - last_focus_move > 145) {
                if (stick_ly < -20000) {
                    focus--; if (focus < 0) focus = itemCount() - 1;
                    last_focus_move = now;
                    followFocusScroll = true;
                } else if (stick_ly > 20000) {
                    focus++; if (focus >= itemCount()) focus = 0;
                    last_focus_move = now;
                    followFocusScroll = true;
                }
            }
            // Sağ analog ile Tab 0 & Tab 1'de serbest akıcı kaydırma!
            if (stick_ry < -10000) {
                freeScrollDelta += -20.0f * (stick_ry / -32768.0f);
                followFocusScroll = false;
            } else if (stick_ry > 10000) {
                freeScrollDelta +=  20.0f * (stick_ry / 32767.0f);
                followFocusScroll = false;
            }
        }
        if (!anyModal && (tab == 3 || tab == 4)) {
            float speed = 0.0f;
            if (stick_ly < -10000)      speed = -22.0f * (stick_ly / -32768.0f);
            else if (stick_ly > 10000)  speed =  22.0f * (stick_ly / 32767.0f);
            if (stick_ry < -10000)      speed = -22.0f * (stick_ry / -32768.0f);
            else if (stick_ry > 10000)  speed =  22.0f * (stick_ry / 32767.0f);
            if (dpad_up)   speed = -20.0f;
            if (dpad_down) speed =  20.0f;
            freeScrollDelta += speed;
        }

        int maxFocus = std::max(0, itemCount() - 1);
        focus = std::clamp(focus, 0, maxFocus);

        if (WebServer::ConsumeConfigDirty()) {
            LoadConfig(cfg);
            UsageTracker::syncApiKeys(cfg.ocrApiKey, cfg.visionApiKey, cfg.googleTransApiKey, cfg.deeplApiKey);
            wifiToastUntil = now + 3500;
            net.startJob(NetJobKind::ProbeOnly, cfg);
        }

        // Güncelleme durumunu anlık oku
        const UpdateState updSt = static_cast<UpdateState>(net.updateState.load(std::memory_order_acquire));
        Updater::ReleaseInfo relSnap;
        Updater::InstallResult instSnap;
        {
            std::lock_guard<std::mutex> lk(net.mtx);
            relSnap  = net.release;
            instSnap = net.installRes;
        }
        const bool hasNewUpdate = (updSt == UpdateState::UpdateAvailable && !relSnap.latestVersion.empty());

        ImGui_ImplSDLRenderer2_NewFrame();
        ImGui_ImplSDL2_NewFrame();
        if (g_fontPairs[0].own) { // arayüz dili konsolun yazı tipine sığmıyorsa bütün metin gömülü alfabeyle
            static std::string fontLang;
            static bool        ownFont = false;
            if (fontLang != cfg.uiLang) {
                fontLang = cfg.uiLang;
                ownFont  = UiFonts::languageNeedsAlphabet(fontLang, consoleHas);
            }
            fontBody  = ownFont ? g_fontPairs[0].own : g_fontPairs[0].console;
            fontTitle = ownFont ? g_fontPairs[1].own : g_fontPairs[1].console;
            fontSmall = ownFont ? g_fontPairs[2].own : g_fontPairs[2].console;
            io.FontDefault = fontBody;
        }
        ImGui::NewFrame();

        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(ImVec2(W, H));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        ImGui::Begin("##Root", NULL,
            ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
            ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus |
            ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
            ImGuiWindowFlags_NoNav);
        ImGui::PopStyleVar();

        ImDrawList* rdl = ImGui::GetWindowDrawList();

        // Temiz derin gece arka planı (üstteki renkli şerit kaldırıldı)
        rdl->AddRectFilledMultiColor({SBW, 0}, {W, CTH},
            IM_COL32(7, 11, 21, 255), IM_COL32(9, 15, 29, 255),
            IM_COL32(11, 18, 34, 255), IM_COL32(8, 12, 24, 255));

        // ─── SOL SIDEBAR (288px — BÜYÜK LOGO, V2.0.0 ROZETİ YOK, 5 SEKME) ─
        {
            rdl->AddRectFilledMultiColor({0, 0}, {SBW, CTH},
                IM_COL32(10, 15, 27, 255), IM_COL32(10, 15, 27, 255),
                IM_COL32(7, 11, 20, 255), IM_COL32(7, 11, 20, 255));
            rdl->AddLine({SBW, 0}, {SBW, CTH}, IM_COL32(26, 56, 86, 200), 1.5f);

            // Daha büyük Logo (182x182 — V2.0.0 etiketi kaldırıldı, sol altta zaten mevcut)
            const float lw = 182.0f, lh = 182.0f;
            const float lx = (SBW - lw) * 0.5f;
            const float ly = 14.0f;
            if (logoTex) rdl->AddImage((ImTextureID)logoTex, {lx, ly}, {lx + lw, ly + lh});

            // 5 Navigasyon Sekmesi (İkonlu + Güncelleme YENİ rozeti!)
            const std::string tabLabels[NUM_TABS] = {
                L(cfg.uiLang, u8"API Anahtarları",   u8"API Keys"),
                L(cfg.uiLang, u8"Ayarlar",           u8"Settings"),
                L(cfg.uiLang, u8"Güncelleme",        u8"Updates"),
                L(cfg.uiLang, u8"Rehber & Yardım",   u8"Help"),
                L(cfg.uiLang, u8"İletişim & Destek", u8"Contact & Support")
            };
            float ty = ly + lh + 12.0f;
            for (int i = 0; i < NUM_TABS; ++i) {
                const float tx = 16.0f, tw = SBW - 32.0f, th = 46.0f;
                ImGui::SetCursorPos({tx, ty});
                ImGui::PushID(900 + i);
                bool clicked = ImGui::InvisibleButton("##navtab", {tw, th});
                bool hovered = ImGui::IsItemHovered();
                ImGui::PopID();
                if (clicked && !anyModal && !isInstallingUpdate) {
                    switchTab(i);
                }

                const bool active = (tab == i);
                if (active) {
                    rdl->AddRectFilled({tx, ty}, {tx + tw, ty + th}, IM_COL32(13, 56, 92, 245), 9.0f);
                    rdl->AddRect({tx, ty}, {tx + tw, ty + th}, IM_COL32(0, 220, 225, 185), 9.0f, 0, 1.3f);
                    rdl->AddRectFilled({tx + 2.0f, ty + 8.0f}, {tx + 6.0f, ty + th - 8.0f}, IM_COL32(0, 245, 234, 255), 2.5f);
                } else if (hovered) {
                    rdl->AddRectFilled({tx, ty}, {tx + tw, ty + th}, IM_COL32(20, 30, 48, 200), 9.0f);
                }

                ImU32 iconCol = active ? IM_COL32(0, 245, 234, 255)
                              : ((i == 2 && hasNewUpdate) ? IM_COL32(72, 255, 138, 255) : IM_COL32(122, 142, 170, 255));
                ImU32 textCol = active ? IM_COL32(248, 252, 255, 255) : IM_COL32(150, 168, 194, 255);
                DrawNavIcon(rdl, i, {tx + 24.0f, ty + th * 0.5f}, iconCol);
                const float tabPx = fitPx(fontBody, 20.0f, tw - 54.0f - ((i == 2 && hasNewUpdate) ? 62.0f : 0.0f), tabLabels[i]);
                ImVec2 lsz = fontBody->CalcTextSizeA(tabPx, FLT_MAX, 0.0f, tabLabels[i].c_str());
                rdl->AddText(fontBody, tabPx, {tx + 46.0f, ty + (th - lsz.y) * 0.5f}, textCol, tabLabels[i].c_str());

                // Güncelleme varsa sekmede parlayan neon yeşil rozet!
                if (i == 2 && hasNewUpdate) {
                    std::string ntag = L(cfg.uiLang, u8"YENİ", u8"NEW");
                    ImVec2 nsz = fontSmall->CalcTextSizeA(13.5f, FLT_MAX, 0.0f, ntag.c_str());
                    float nw = nsz.x + 14.0f, nh = 20.0f;
                    float nx = tx + tw - nw - 10.0f, ny = ty + (th - nh) * 0.5f;
                    rdl->AddRectFilled({nx, ny}, {nx + nw, ny + nh}, IM_COL32(18, 96, 46, 245), 10.0f);
                    rdl->AddRect({nx, ny}, {nx + nw, ny + nh}, IM_COL32(62, 255, 124, 240), 10.0f, 0, 1.1f);
                    rdl->AddText(fontSmall, 13.5f, {nx + 7.0f, ny + (nh - nsz.y) * 0.5f},
                                 IM_COL32(170, 255, 195, 255), ntag.c_str());
                }
                ty += th + 6.0f;
            }

            // Alt Özet Durum Kartı
            const float sx = 16.0f, sw = SBW - 32.0f, sh = 66.0f, sy = CTH - 134.0f;
            rdl->AddRectFilled({sx, sy}, {sx + sw, sy + sh}, IM_COL32(14, 21, 37, 235), 10.0f);
            rdl->AddRect({sx, sy}, {sx + sw, sy + sh}, IM_COL32(30, 58, 92, 180), 10.0f, 0, 1.0f);
            rdl->AddRectFilled({sx, sy + 8.0f}, {sx + 3.5f, sy + sh - 8.0f}, IM_COL32(0, 230, 225, 235), 2.0f);

            std::string activeLbl = L(cfg.uiLang, u8"AKTİF MOTOR", u8"Active");
            rdl->AddText(fontSmall, 14.0f, {sx + 14.0f, sy + 9.0f}, IM_COL32(105, 138, 175, 255), activeLbl.c_str());

            std::string ocrShort = (cfg.ocrApi == "vision") ? "Vision" : "OCR.s";
            std::string trShort  = (cfg.translateApi == "deepl") ? "DeepL"
                                 : ((cfg.translateApi == "googlecloud") ? "Google" : "MyMem");
            std::string engineTxt = ocrShort + "  +  " + trShort;
            rdl->AddText(fontSmall, 17.0f, {sx + 14.0f, sy + 32.0f}, IM_COL32(236, 245, 255, 255), engineTxt.c_str());
            DrawFlagImGui(rdl, cfg.targetLang, {sx + sw - 40.0f, sy + 34.0f});

            // Parlayan Neon Yeşil "by SertAy" imzası
            DrawSertAySignature(rdl, fontSmall, fontBody, SBW * 0.5f, CTH - 48.0f, now);
        }

        // ─── ANA İÇERİK BAŞLIĞI & GÜNCELLEME BİLDİRİMİ (ALT AÇIKLAMASIZ TEMİZ BAŞLIK) ─
        const float cx = SBW + 28.0f;
        const float cw = CTW - 56.0f;
        {
            const std::string titles[NUM_TABS] = {
                L(cfg.uiLang, u8"API Anahtarları",   u8"API Keys"),
                L(cfg.uiLang, u8"Ayarlar",           u8"Settings"),
                L(cfg.uiLang, u8"Güncelleme",        u8"Updates"),
                L(cfg.uiLang, u8"Rehber & Yardım",   u8"Help"),
                L(cfg.uiLang, u8"İletişim & Destek", u8"Contact & Support")
            };
            rdl->AddText(fontTitle, 28.0f, {cx, 18.0f}, IM_COL32(246, 251, 255, 255), titles[tab].c_str());

            // Sağ üst bildirim / durum kapsülü
            if (now < wifiToastUntil) {
                std::string toast = L(cfg.uiLang, u8"Wi-Fi'dan Kaydedildi!", u8"Saved via Wi-Fi!");
                ImVec2 tsz = fontSmall->CalcTextSizeA(17.0f, FLT_MAX, 0.0f, toast.c_str());
                float bw = tsz.x + 28.0f, bh = 34.0f;
                float bx = cx + cw - bw, by = 15.0f;
                rdl->AddRectFilled({bx, by}, {bx + bw, by + bh}, IM_COL32(14, 72, 44, 245), 17.0f);
                rdl->AddRect({bx, by}, {bx + bw, by + bh}, IM_COL32(52, 232, 134, 240), 17.0f, 0, 1.4f);
                rdl->AddText(fontSmall, 17.0f, {bx + 14.0f, by + (bh - tsz.y) * 0.5f},
                             IM_COL32(140, 255, 190, 255), toast.c_str());
            } else if (hasNewUpdate && tab != 2) {
                std::string upBanner = L(cfg.uiLang, u8"Güncelleme Var: V", u8"New update available!  V") +
                                       relSnap.latestVersion + L(cfg.uiLang, u8"  — Güncelle >", u8"  — Update >");
                ImVec2 usz = fontSmall->CalcTextSizeA(16.5f, FLT_MAX, 0.0f, upBanner.c_str());
                float bw = usz.x + 30.0f, bh = 34.0f;
                float bx = cx + cw - bw, by = 15.0f;
                ImGui::SetCursorPos({bx, by});
                ImGui::PushID(950);
                bool upClick = ImGui::InvisibleButton("##updbanner", {bw, bh});
                bool upHover = ImGui::IsItemHovered();
                ImGui::PopID();
                rdl->AddRectFilled({bx, by}, {bx + bw, by + bh},
                                   upHover ? IM_COL32(20, 110, 56, 250) : IM_COL32(14, 86, 44, 245), 17.0f);
                rdl->AddRect({bx, by}, {bx + bw, by + bh}, IM_COL32(72, 255, 136, 250), 17.0f, 0, 1.6f);
                rdl->AddText(fontSmall, 16.5f, {bx + 15.0f, by + (bh - usz.y) * 0.5f},
                             IM_COL32(215, 255, 226, 255), upBanner.c_str());
                if (upClick && !anyModal && !isInstallingUpdate) {
                    switchTab(2);
                }
            } else if (tab == 0) {
                int activeCnt = 0;
                for (int i = 0; i < 4; ++i) {
                    if (net.probeStates[i].load(std::memory_order_acquire) == static_cast<int>(ProbeState::Active)) activeCnt++;
                }
                std::string badge = std::to_string(activeCnt) + " / 4 " + L(cfg.uiLang, u8"API Aktif", u8"APIs Active");
                ImVec2 bsz = fontSmall->CalcTextSizeA(17.0f, FLT_MAX, 0.0f, badge.c_str());
                float bw = bsz.x + 28.0f, bh = 32.0f;
                float bx = cx + cw - bw, by = 16.0f;
                ImU32 bg = activeCnt > 0 ? IM_COL32(10, 56, 46, 235) : IM_COL32(22, 30, 46, 235);
                ImU32 br = activeCnt > 0 ? IM_COL32(42, 224, 138, 210) : IM_COL32(60, 82, 112, 200);
                ImU32 tc = activeCnt > 0 ? IM_COL32(115, 250, 178, 255) : IM_COL32(158, 174, 198, 255);
                rdl->AddRectFilled({bx, by}, {bx + bw, by + bh}, bg, 16.0f);
                rdl->AddRect({bx, by}, {bx + bw, by + bh}, br, 16.0f, 0, 1.2f);
                rdl->AddText(fontSmall, 17.0f, {bx + 14.0f, by + (bh - bsz.y) * 0.5f}, tc, badge.c_str());
            } else if (tab == 1) {
                std::string pill = formatModeDisplay(cfg) + "  ·  " + formatHotkeyDisplay(cfg.quickHotkey, cfg.uiLang);
                ImVec2 bsz = fontSmall->CalcTextSizeA(17.0f, FLT_MAX, 0.0f, pill.c_str());
                float bw = bsz.x + 28.0f, bh = 32.0f;
                float bx = cx + cw - bw, by = 16.0f;
                rdl->AddRectFilled({bx, by}, {bx + bw, by + bh}, IM_COL32(12, 42, 64, 235), 16.0f);
                rdl->AddRect({bx, by}, {bx + bw, by + bh}, IM_COL32(0, 215, 225, 190), 16.0f, 0, 1.2f);
                rdl->AddText(fontSmall, 17.0f, {bx + 14.0f, by + (bh - bsz.y) * 0.5f},
                             IM_COL32(120, 240, 250, 255), pill.c_str());
            }

            rdl->AddRectFilledMultiColor({cx, 58.0f}, {cx + cw, 59.5f},
                IM_COL32(0, 215, 220, 180), IM_COL32(30, 56, 92, 60),
                IM_COL32(30, 56, 92, 60), IM_COL32(0, 215, 220, 180));
        }

        // ─── WI-FI / QR MODAL (http://IP:8080 + ekranda gösterilen 6 haneli kod) ───────
        if (showWebModal) ImGui::OpenPopup("Web Server");
        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(ImVec2(W, H));
        ImGui::PushStyleColor(ImGuiCol_PopupBg, ImVec4(0.025f, 0.04f, 0.08f, 0.96f));
        ImGui::PushStyleColor(ImGuiCol_Border,  ImVec4(0, 0, 0, 0));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        if (ImGui::BeginPopupModal("Web Server", NULL,
                ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse |
                ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar)) {
            ImGui::PopStyleVar(2);
            ImGui::PopStyleColor(2);

            std::string ip  = WebServer::GetLocalIP();
            std::string url = "http://" + ip + ":8080";
            const std::string pin = WebServer::GetPin();
            if (!dynQrTex) dynQrTex = GenerateQRTexture(ren, url + "/?k=" + pin);
            url += L(cfg.uiLang, "   Kod: ", "   Code: ") + pin;

            ImDrawList* wdl = ImGui::GetWindowDrawList();
            wdl->AddRectFilledMultiColor({0, 0}, {W, H},
                IM_COL32(6, 10, 20, 255), IM_COL32(8, 14, 28, 255),
                IM_COL32(10, 18, 36, 255), IM_COL32(7, 12, 24, 255));

            const float cardW = 620.0f, cardH = 590.0f;
            const float cardX = (W - cardW) * 0.5f, cardY = (H - cardH) * 0.5f;
            wdl->AddRectFilled({cardX, cardY}, {cardX + cardW, cardY + cardH}, IM_COL32(13, 21, 38, 250), 16.0f);
            wdl->AddRect({cardX, cardY}, {cardX + cardW, cardY + cardH}, IM_COL32(0, 215, 225, 170), 16.0f, 0, 1.5f);

            float y = cardY + 26.0f;
            std::string titleTxt = L(cfg.uiLang, u8"Wi-Fi Paneli Aktif", u8"Edit from a phone or PC over Wi-Fi");
            ImVec2 tsz = fontTitle->CalcTextSizeA(28.0f, FLT_MAX, 0.0f, titleTxt.c_str());
            wdl->AddText(fontTitle, 28.0f, {(W - tsz.x) * 0.5f, y}, IM_COL32(0, 244, 236, 255), titleTxt.c_str());
            y += tsz.y + 8.0f;

            std::string subTxt = L(cfg.uiLang,
                u8"Aynı Wi-Fi ağındaki telefon veya PC'den QR okut ya da adresi açıp kodu gir:",
                u8"Scan the QR, or open this address on the same Wi-Fi and enter the code:");
            ImVec2 ssz = fontSmall->CalcTextSizeA(17.0f, FLT_MAX, 0.0f, subTxt.c_str());
            wdl->AddText(fontSmall, 17.0f, {(W - ssz.x) * 0.5f, y}, IM_COL32(158, 180, 208, 255), subTxt.c_str());
            y += ssz.y + 18.0f;

            const float uboxW = 560.0f, uboxH = 48.0f;
            const float uboxX = (W - uboxW) * 0.5f;
            wdl->AddRectFilled({uboxX, y}, {uboxX + uboxW, y + uboxH}, IM_COL32(7, 13, 26, 255), 10.0f);
            wdl->AddRect({uboxX, y}, {uboxX + uboxW, y + uboxH}, IM_COL32(0, 224, 232, 210), 10.0f, 0, 1.5f);
            ImVec2 usz = fontTitle->CalcTextSizeA(25.0f, FLT_MAX, 0.0f, url.c_str());
            wdl->AddText(fontTitle, 25.0f, {uboxX + (uboxW - usz.x) * 0.5f, y + (uboxH - usz.y) * 0.5f},
                         IM_COL32(95, 242, 255, 255), url.c_str());
            y += uboxH + 22.0f;

            if (dynQrTex) {
                const float qrW = 248.0f;
                const float qrX = (W - qrW) * 0.5f;
                wdl->AddRectFilled({qrX - 12.0f, y - 12.0f}, {qrX + qrW + 12.0f, y + qrW + 12.0f},
                                   IM_COL32(255, 255, 255, 255), 12.0f);
                wdl->AddRect({qrX - 14.0f, y - 14.0f}, {qrX + qrW + 14.0f, y + qrW + 14.0f},
                             IM_COL32(0, 230, 225, 160), 14.0f, 0, 2.0f);
                ImGui::SetCursorPos({qrX, y});
                ImGui::Image((ImTextureID)dynQrTex, {qrW, qrW});
                y += qrW + 24.0f;
            }

            if (now < wifiToastUntil) {
                std::string okTxt = L(cfg.uiLang, u8"Değişiklikler Switch'e anında kaydedildi!", u8"Changes apply immediately on the Switch.");
                ImVec2 osz = fontSmall->CalcTextSizeA(17.0f, FLT_MAX, 0.0f, okTxt.c_str());
                wdl->AddText(fontSmall, 17.0f, {(W - osz.x) * 0.5f, y - 6.0f},
                             IM_COL32(72, 242, 148, 255), okTxt.c_str());
            } else {
                std::string tipTxt = L(cfg.uiLang, u8"Kaydettiğinde ayarlar anında Switch'te güncellenir.", u8"Changes apply immediately on the Switch.");
                ImVec2 osz = fontSmall->CalcTextSizeA(17.0f, FLT_MAX, 0.0f, tipTxt.c_str());
                wdl->AddText(fontSmall, 17.0f, {(W - osz.x) * 0.5f, y - 6.0f},
                             IM_COL32(122, 148, 178, 255), tipTxt.c_str());
            }
            y += 24.0f;

            const float bw = 240.0f, bh = 46.0f;
            const float bx = (W - bw) * 0.5f;
            ImGui::SetCursorPos({bx, y});
            ImGui::PushStyleColor(ImGuiCol_Button,        ImVec4(0.08f, 0.38f, 0.64f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.12f, 0.52f, 0.82f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_ButtonActive,  ImVec4(0.08f, 0.45f, 0.72f, 1.0f));
            bool closePressed = ImGui::Button(L(cfg.uiLang, u8"[B]  Paneli Kapat", u8"[B]  Close").c_str(), {bw, bh});
            ImGui::PopStyleColor(3);

            if (closePressed || btn_b_pressed) {
                WebServer::Stop();
                showWebModal = false;
                ImGui::CloseCurrentPopup();
                if (dynQrTex) { SDL_DestroyTexture(dynQrTex); dynQrTex = nullptr; }
                LoadConfig(cfg);
                btn_b_pressed = false;
            }
            ImGui::EndPopup();
        } else {
            ImGui::PopStyleVar(2);
            ImGui::PopStyleColor(2);
        }

        // ─── ÖZEL KISAYOL & HAZIR KISAYOL SEÇİM MODALI (OVERLAY İLE BİREBİR!) ─
        const char* hkModalId = "##HotkeyModal";
        if (showHotkeyModal) ImGui::OpenPopup(hkModalId);
        ImGui::SetNextWindowPos({(W - 560.0f) * 0.5f, (H - 560.0f) * 0.5f}, ImGuiCond_Always);
        ImGui::SetNextWindowSize({560.0f, 560.0f});
        ImGui::PushStyleColor(ImGuiCol_PopupBg, ImVec4(0.048f, 0.075f, 0.135f, 0.99f));
        ImGui::PushStyleColor(ImGuiCol_Border,  ImVec4(0.0f, 0.85f, 0.88f, 0.75f));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(18, 16));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.5f);
        if (ImGui::BeginPopupModal(hkModalId, NULL,
                ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse |
                ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar)) {
            ImGui::PopStyleVar(2);
            ImGui::PopStyleColor(2);

            ImDrawList* mdl = ImGui::GetWindowDrawList();
            ImVec2 mpos = ImGui::GetWindowPos();

            if (hotkeyCaptureMode) {
                // Canlı 2-3 tuş kombinasyonu yakalama (Overlay CustomHotkeyCaptureGui ile birebir!)
                const u64 cur = buildHeldSwitchMask(sdlHeld, trig_l, trig_r);
                if (hkWaitRelease) {
                    if (cur == 0) hkWaitRelease = false;
                } else if (cur == 0) {
                    if (hkPeakMask == HidNpadButton_B) {
                        hotkeyCaptureMode = false;
                        hkLastMask = 0; hkPeakMask = 0; hkHoldFrames = 0; hkUhConflict = false;
                    } else {
                        hkLastMask = 0; hkPeakMask = 0; hkHoldFrames = 0; hkUhConflict = false;
                    }
                } else {
                    hkPeakMask |= cur;
                    const int cnt = countButtonBits(cur);
                    hkUhConflict = (hkUhMask != 0 && cur == hkUhMask);
                    if (cnt >= 2 && !hkUhConflict) {
                        if (cur == hkLastMask) {
                            hkHoldFrames++;
                            if (hkHoldFrames >= HK_CONFIRM_FRAMES) {
                                cfg.quickHotkey = encodeCustomHotkey(cur);
                                UpdateConfigKey("quick_hotkey", cfg.quickHotkey);
                                hotkeyCaptureMode = false;
                                showHotkeyModal   = false;
                                ImGui::CloseCurrentPopup();
                            }
                        } else {
                            hkLastMask = cur;
                            hkHoldFrames = 1;
                        }
                    } else {
                        hkLastMask = cur;
                        hkHoldFrames = 0;
                    }
                }

                std::string cTitle = L(cfg.uiLang, u8"Özel Kısayol Kaydet", u8"Record Custom Hotkey");
                ImVec2 ts = fontTitle->CalcTextSizeA(26.0f, FLT_MAX, 0.0f, cTitle.c_str());
                mdl->AddText(fontTitle, 26.0f, {mpos.x + (560.0f - ts.x) * 0.5f, mpos.y + 30.0f},
                             IM_COL32(0, 244, 236, 255), cTitle.c_str());

                std::string inst1 = L(cfg.uiLang, u8"İstediğin 2 veya 3 tuşa aynı anda bas", u8"Hold any 2 or 3 buttons together");
                std::string inst2 = L(cfg.uiLang, u8"Kaydetmek için ~0.5 sn basılı tut", u8"Hold for ~0.5s to save");
                ImVec2 i1s = fontBody->CalcTextSizeA(20.0f, FLT_MAX, 0.0f, inst1.c_str());
                ImVec2 i2s = fontSmall->CalcTextSizeA(17.0f, FLT_MAX, 0.0f, inst2.c_str());
                mdl->AddText(fontBody, 20.0f, {mpos.x + (560.0f - i1s.x) * 0.5f, mpos.y + 84.0f},
                             IM_COL32(236, 246, 255, 255), inst1.c_str());
                mdl->AddText(fontSmall, 17.0f, {mpos.x + (560.0f - i2s.x) * 0.5f, mpos.y + 114.0f},
                             IM_COL32(138, 168, 198, 255), inst2.c_str());

                // Anlık basılan tuşların büyük kartı
                float bx = mpos.x + 36.0f, by = mpos.y + 168.0f, bw = 488.0f, bh = 128.0f;
                mdl->AddRectFilled({bx, by}, {bx + bw, by + bh}, IM_COL32(8, 14, 28, 255), 14.0f);
                mdl->AddRect({bx, by}, {bx + bw, by + bh},
                             hkUhConflict ? IM_COL32(255, 72, 72, 240)
                                          : (countButtonBits(hkLastMask) >= 2 ? IM_COL32(0, 245, 234, 245) : IM_COL32(42, 70, 108, 200)),
                             14.0f, 0, 2.0f);

                std::string liveTxt = (hkLastMask != 0)
                    ? formatButtonMask(hkLastMask, cfg.uiLang)
                    : L(cfg.uiLang, u8"Tuş bekleniyor...", u8"Waiting for buttons...");
                float liveFs = (hkLastMask != 0) ? 28.0f : 21.0f;
                ImFont* liveFont = (hkLastMask != 0) ? fontTitle : fontBody;
                ImVec2 lds = liveFont->CalcTextSizeA(liveFs, FLT_MAX, 0.0f, liveTxt.c_str());
                ImU32 liveCol = hkUhConflict ? IM_COL32(255, 86, 86, 255)
                              : (countButtonBits(hkLastMask) >= 2 ? IM_COL32(0, 248, 236, 255) : IM_COL32(150, 170, 196, 230));
                mdl->AddText(liveFont, liveFs, {bx + (bw - lds.x) * 0.5f, by + (bh - lds.y) * 0.5f}, liveCol, liveTxt.c_str());

                // İlerleme çubuğu
                float barX = mpos.x + 48.0f, barY = mpos.y + 324.0f, barW = 464.0f, barH = 16.0f;
                mdl->AddRectFilled({barX, barY}, {barX + barW, barY + barH}, IM_COL32(18, 28, 46, 255), 8.0f);
                mdl->AddRect({barX, barY}, {barX + barW, barY + barH}, IM_COL32(52, 86, 122, 220), 8.0f, 0, 1.2f);
                if (hkHoldFrames > 0 && !hkUhConflict) {
                    float fw = barW * std::min(1.0f, static_cast<float>(hkHoldFrames) / static_cast<float>(HK_CONFIRM_FRAMES));
                    if (fw > 4.0f) mdl->AddRectFilled({barX, barY}, {barX + fw, barY + barH}, IM_COL32(0, 242, 232, 255), 8.0f);
                }

                // Uyarı / İpucu
                std::string note;
                ImU32 noteCol = IM_COL32(146, 174, 204, 255);
                if (hkUhConflict) {
                    note = L(cfg.uiLang, u8"UltraHand açma kısayolu ile çakışıyor!", u8"Conflicts with UltraHand combo!");
                    noteCol = IM_COL32(255, 86, 86, 255);
                } else if (countButtonBits(hkLastMask) == 1) {
                    note = L(cfg.uiLang, u8"En az 2 tuş seçmelisin (tek tuş oyunu bozar)", u8"Select at least 2 buttons");
                    noteCol = IM_COL32(255, 206, 54, 255);
                } else {
                    note = L(cfg.uiLang, u8"İptal için tek başına [B]'ye basıp bırak", u8"Tap [B] alone to cancel");
                }
                ImVec2 ns = fontSmall->CalcTextSizeA(17.0f, FLT_MAX, 0.0f, note.c_str());
                mdl->AddText(fontSmall, 17.0f, {mpos.x + (560.0f - ns.x) * 0.5f, mpos.y + 372.0f}, noteCol, note.c_str());

                // Dokunmatik iptal butonu
                ImGui::SetCursorPos({180.0f, 466.0f});
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.14f, 0.20f, 0.32f, 1.0f));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.20f, 0.28f, 0.44f, 1.0f));
                if (ImGui::Button(L(cfg.uiLang, u8"İptal", u8"Cancel").c_str(), {200.0f, 44.0f})) {
                    hotkeyCaptureMode = false;
                }
                ImGui::PopStyleColor(2);
            } else {
                // Hazır kısayollar + "Özel Kısayol Belirle" listesi (9 satır: 0=Özel, 1..8=Hazırlar)
                static const std::vector<std::string> hkPresets = {
                    "l3_r3", "l_r_y", "zl_zr_y", "l_r_minus", "zl_dup", "l_r", "l_zr", "zl_zr"
                };
                const int hkTotal = 1 + static_cast<int>(hkPresets.size());

                {
                    static Uint32 hkRep = 0;
                    static bool hkFirst = false;
                    bool wantUp   = (dpad_up   || stick_ly < -14000 || stick_ry < -14000);
                    bool wantDown = (dpad_down || stick_ly >  14000 || stick_ry >  14000);
                    if (wantUp || wantDown) {
                        Uint32 delay = hkFirst ? 120 : 260;
                        if (now - hkRep > delay) {
                            if (wantUp) { hotkeyModalFocus--; if (hotkeyModalFocus < 0) hotkeyModalFocus = hkTotal - 1; }
                            else        { hotkeyModalFocus++; if (hotkeyModalFocus >= hkTotal) hotkeyModalFocus = 0; }
                            hkRep = now;
                            hkFirst = true;
                        }
                    } else {
                        hkFirst = false;
                        hkRep = 0;
                    }
                }

                std::string mTitle = L(cfg.uiLang, u8"Oyun İçi Kısayol", u8"In-Game Hotkey");
                mdl->AddText(fontTitle, 24.0f, {mpos.x + 20.0f, mpos.y + 16.0f}, IM_COL32(246, 251, 255, 255), mTitle.c_str());
                mdl->AddLine({mpos.x + 18.0f, mpos.y + 52.0f}, {mpos.x + 542.0f, mpos.y + 52.0f}, IM_COL32(34, 62, 96, 180), 1.0f);

                const bool isCurCustom = (cfg.quickHotkey.rfind("custom:", 0) == 0);
                float ry = mpos.y + 62.0f;
                for (int i = 0; i < hkTotal; ++i) {
                    const float rx = mpos.x + 18.0f, rw = 524.0f, rh = 44.0f;
                    const bool isFoc = (hotkeyModalFocus == i);
                    ImGui::SetCursorScreenPos({rx, ry});
                    ImGui::PushID(4000 + i);
                    bool clicked = ImGui::InvisibleButton("##hkopt", {rw, rh});
                    bool hovered = ImGui::IsItemHovered();
                    ImGui::PopID();

                    if (isFoc) {
                        mdl->AddRectFilled({rx, ry}, {rx + rw, ry + rh},
                                           (i == 0) ? IM_COL32(14, 78, 72, 245) : IM_COL32(16, 74, 128, 240), 9.0f);
                        mdl->AddRect({rx, ry}, {rx + rw, ry + rh},
                                     (i == 0) ? IM_COL32(62, 255, 138, 245) : IM_COL32(0, 238, 232, 240), 9.0f, 0, 1.5f);
                    } else if (hovered) {
                        mdl->AddRectFilled({rx, ry}, {rx + rw, ry + rh}, IM_COL32(20, 32, 54, 210), 9.0f);
                    } else if (i == 0) {
                        mdl->AddRectFilled({rx, ry}, {rx + rw, ry + rh}, IM_COL32(10, 44, 46, 220), 9.0f);
                        mdl->AddRect({rx, ry}, {rx + rw, ry + rh}, IM_COL32(36, 168, 120, 180), 9.0f, 0, 1.1f);
                    }

                    if (i == 0) {
                        std::string lbl = L(cfg.uiLang, u8"+ Özel Kısayol Belirle (2-3 Tuş Kaydet)", u8"+ Record Custom Hotkey");
                        ImVec2 lsz = fontBody->CalcTextSizeA(19.5f, FLT_MAX, 0.0f, lbl.c_str());
                        mdl->AddText(fontBody, 19.5f, {rx + 16.0f, ry + (rh - lsz.y) * 0.5f}, IM_COL32(132, 255, 182, 255), lbl.c_str());
                        if (isCurCustom) {
                            std::string curLbl = formatHotkeyDisplay(cfg.quickHotkey, cfg.uiLang);
                            ImVec2 csz = fontSmall->CalcTextSizeA(16.0f, FLT_MAX, 0.0f, curLbl.c_str());
                            mdl->AddText(fontSmall, 16.0f, {rx + rw - csz.x - 16.0f, ry + (rh - csz.y) * 0.5f},
                                         IM_COL32(0, 245, 234, 255), curLbl.c_str());
                        }
                        if (clicked || (isFoc && btn_a_pressed)) {
                            hotkeyCaptureMode = true;
                            hkWaitRelease = true;
                            hkLastMask = 0; hkPeakMask = 0; hkHoldFrames = 0; hkUhConflict = false;
                            hkUhMask = readUltraHandComboMask();
                            btn_a_pressed = false;
                        }
                    } else {
                        const std::string& pid = hkPresets[i - 1];
                        std::string lbl = formatHotkeyDisplay(pid, cfg.uiLang);
                        const bool selected = (!isCurCustom && cfg.quickHotkey == pid);
                        ImVec2 lsz = fontBody->CalcTextSizeA(19.5f, FLT_MAX, 0.0f, lbl.c_str());
                        mdl->AddText(fontBody, 19.5f, {rx + 18.0f, ry + (rh - lsz.y) * 0.5f},
                                     isFoc ? IM_COL32(255, 255, 255, 255) : IM_COL32(204, 218, 236, 255), lbl.c_str());
                        if (selected) {
                            std::string tag = L(cfg.uiLang, u8"Seçili", u8"Active");
                            ImVec2 tsz = fontSmall->CalcTextSizeA(15.5f, FLT_MAX, 0.0f, tag.c_str());
                            mdl->AddText(fontSmall, 15.5f, {rx + rw - tsz.x - 16.0f, ry + (rh - tsz.y) * 0.5f},
                                         IM_COL32(62, 255, 138, 255), tag.c_str());
                        }
                        if (clicked || (isFoc && btn_a_pressed)) {
                            cfg.quickHotkey = pid;
                            UpdateConfigKey("quick_hotkey", pid);
                            showHotkeyModal = false;
                            ImGui::CloseCurrentPopup();
                            btn_a_pressed = false;
                        }
                    }
                    ry += rh + ((i == 0) ? 10.0f : 4.0f);
                }

                // Dokunmatik kapatma butonu + tuş bilgisi
                ImGui::SetCursorPos({180.0f, 514.0f});
                ImGui::PushStyleColor(ImGuiCol_Button,        ImVec4(0.11f, 0.22f, 0.36f, 1.0f));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.16f, 0.32f, 0.52f, 1.0f));
                bool hkCloseBtn = ImGui::Button(L(cfg.uiLang, u8"[B]  Kapat", u8"[B]  Close").c_str(), {200.0f, 34.0f});
                ImGui::PopStyleColor(2);

                if (hkCloseBtn || btn_b_pressed) {
                    showHotkeyModal = false;
                    ImGui::CloseCurrentPopup();
                    btn_b_pressed = false;
                }
            }
            ImGui::EndPopup();
        } else {
            ImGui::PopStyleVar(2);
            ImGui::PopStyleColor(2);
        }

        // ─── KAYDIRILABİLİR ANA İÇERİK ALANI (HER SEKME AYRI ID + EN ÜSTTEN BAŞLAR!) ─
        const float bodyY = 70.0f;
        const float bodyH = CTH - bodyY - 10.0f;
        ImGui::SetCursorPos({cx, bodyY});
        static const char* kBodyIds[NUM_TABS] = {
            "##MainBody0", "##MainBody1", "##MainBody2", "##MainBody3", "##MainBody4"
        };
        ImGui::BeginChild(kBodyIds[tab], {cw, bodyH}, false, ImGuiWindowFlags_NoNav);
        if (resetScrollFrames > 0) {
            smoothScrollY = 0.0f;
            targetScrollY = 0.0f;
            freeScrollDelta = 0.0f;
            followFocusScroll = false;
            ImGui::SetScrollY(0.0f);
        } else {
            // Dokunmatik / scrollbar sürüklemesi dışındaki manuel hareketi yakala
            if (!touchDragging && !followFocusScroll) {
                float curImScroll = ImGui::GetScrollY();
                if (std::fabs(curImScroll - smoothScrollY) > 2.5f) {
                    smoothScrollY = curImScroll;
                    targetScrollY = curImScroll;
                }
            }
            if (freeScrollDelta != 0.0f) {
                targetScrollY = std::clamp(targetScrollY + freeScrollDelta, 0.0f, ImGui::GetScrollMaxY());
                freeScrollDelta = 0.0f;
            }
        }

        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float innerW = cw - 14.0f;
        const float contentOriginY = ImGui::GetCursorScreenPos().y;
        float focusedItemRelY = -1.0f;
        float focusedItemH    = 50.0f;

        // ═══════════════════════════════════════════════════════════════════
        // TAB 0: API ANAHTARLARI + CANLI TEST + KALAN KOTA PANOSU
        // ═══════════════════════════════════════════════════════════════════
        if (tab == 0) {
            if (!anyModal && btn_x_pressed) {
                net.startJob(NetJobKind::ProbeOnly, cfg);
                btn_x_pressed = false;
            }
            if (!anyModal && btn_y_pressed) {
                UsageTracker::resetLocalCounters();
                btn_y_pressed = false;
            }

            // 1) Wi-Fi / QR Hero Kartı (focus == 0 — alt metin kaldırıldı, başlık butonla tam ortalı!)
            {
                const bool isFoc = (focus == 0);
                const float h = 68.0f;
                ImVec2 p = ImGui::GetCursorScreenPos();
                if (isFoc) { focusedItemRelY = p.y - contentOriginY; focusedItemH = h; }

                ImGui::PushID(100);
                bool clicked = ImGui::InvisibleButton("##wificard", {innerW, h});
                bool hovered = ImGui::IsItemHovered();
                ImGui::PopID();

                ImU32 cardBg = isFoc ? IM_COL32(13, 76, 88, 250) : (hovered ? IM_COL32(14, 56, 72, 240) : IM_COL32(11, 42, 58, 240));
                dl->AddRectFilled(p, {p.x + innerW, p.y + h}, cardBg, 12.0f);
                dl->AddRect(p, {p.x + innerW, p.y + h},
                            isFoc ? IM_COL32(0, 248, 236, 255) : IM_COL32(28, 128, 138, 185), 12.0f, 0, isFoc ? 2.2f : 1.2f);
                dl->AddRectFilled({p.x + 2.0f, p.y + 10.0f}, {p.x + 6.5f, p.y + h - 10.0f},
                                  IM_COL32(0, 245, 220, 255), 3.0f);

                dl->AddCircleFilled({p.x + 42.0f, p.y + h * 0.5f}, 21.0f, IM_COL32(0, 235, 215, 42), 24);
                dl->AddCircle({p.x + 42.0f, p.y + h * 0.5f}, 21.0f, IM_COL32(0, 235, 215, 165), 24, 1.4f);
                DrawWifiIcon(dl, {p.x + 42.0f, p.y + h * 0.5f - 1.0f}, IM_COL32(0, 248, 234, 255));

                std::string wt = L(cfg.uiLang, u8"Telefon / PC'den Wi-Fi ile Düzenle (QR)", u8"Edit from a phone or PC over Wi-Fi");
                ImVec2 wts = fontBody->CalcTextSizeA(21.0f, FLT_MAX, 0.0f, wt.c_str());
                dl->AddText(fontBody, 21.0f, {p.x + 78.0f, p.y + (h - wts.y) * 0.5f}, IM_COL32(246, 252, 255, 255), wt.c_str());

                std::string act = L(cfg.uiLang, u8"Paneli Aç  [A]", u8"Open  [A]");
                ImVec2 asz = fontSmall->CalcTextSizeA(16.5f, FLT_MAX, 0.0f, act.c_str());
                float aw = asz.x + 28.0f, ah = 36.0f;
                float ax = p.x + innerW - aw - 18.0f, ay = p.y + (h - ah) * 0.5f;
                dl->AddRectFilled({ax, ay}, {ax + aw, ay + ah},
                                  isFoc ? IM_COL32(0, 228, 215, 255) : IM_COL32(14, 92, 108, 230), 18.0f);
                dl->AddText(fontSmall, 16.5f, {ax + 14.0f, ay + (ah - asz.y) * 0.5f},
                            isFoc ? IM_COL32(8, 22, 32, 255) : IM_COL32(215, 248, 255, 255), act.c_str());

                if (clicked || (isFoc && !anyModal && btn_a_pressed)) {
                    if (!WebServer::IsRunning()) {
                        WebServer::Start();
                        SDL_Delay(80);
                    }
                    showWebModal = true;
                    btn_a_pressed = false;
                }
            }

            ImGui::Dummy({0, 10.0f});

            struct KeyItem {
                int probeIdx;
                const char* name;
                const char* hintTR;
                const char* hintEN;
                const char* iniKey;
                std::string* val;
            };
            KeyItem ocrItems[2] = {
                {0, "Google Cloud Vision", u8"1.000 istek/ay · Önerilen",   u8"1,000 req/mo · Recommended", "vision_api_key", &cfg.visionApiKey},
                {1, "OCR.Space",           u8"500 istek/gün · Kart yok",    u8"500 req/day · No card",      "ocr_api_key",    &cfg.ocrApiKey}
            };
            KeyItem trItems[2] = {
                {2, "DeepL API",              u8"500K kar/ay · Önerilen",   u8"500K chars/mo · Recommended", "deepl_api_key",        &cfg.deeplApiKey},
                {3, "Google Cloud Translate", u8"500K kar/ay · Alternatif", u8"500K chars/mo · Alternative", "google_trans_api_key", &cfg.googleTransApiKey}
            };

            auto drawKeyGroup = [&](const std::string& groupTitle, ImU32 accent, KeyItem* items, int count, int baseFocus) {
                const float hdrH = 36.0f;
                const float rowH = 54.0f;
                const float cardH = hdrH + count * rowH + 12.0f;
                ImVec2 cp = ImGui::GetCursorScreenPos();

                dl->AddRectFilled(cp, {cp.x + innerW, cp.y + cardH}, IM_COL32(13, 20, 35, 240), 12.0f);
                dl->AddRect(cp, {cp.x + innerW, cp.y + cardH}, IM_COL32(32, 54, 84, 185), 12.0f, 0, 1.0f);
                dl->AddRectFilled({cp.x, cp.y + 8.0f}, {cp.x + 4.0f, cp.y + cardH - 8.0f}, accent, 2.0f);

                dl->AddText(fontSmall, 16.5f, {cp.x + 18.0f, cp.y + 10.0f}, accent, groupTitle.c_str());
                dl->AddLine({cp.x + 16.0f, cp.y + hdrH}, {cp.x + innerW - 16.0f, cp.y + hdrH}, IM_COL32(30, 50, 78, 160), 1.0f);

                for (int i = 0; i < count; ++i) {
                    const int fIdx = baseFocus + i;
                    const bool isFoc = (focus == fIdx);
                    const float ry = cp.y + hdrH + 6.0f + i * rowH;
                    const float rx = cp.x + 14.0f;
                    const float rw = innerW - 28.0f;
                    if (isFoc) { focusedItemRelY = ry - contentOriginY; focusedItemH = rowH; }

                    ImGui::SetCursorScreenPos({rx, ry});
                    ImGui::PushID(200 + fIdx);
                    bool clicked = ImGui::InvisibleButton("##keyrow", {rw, rowH - 6.0f});
                    bool hovered = ImGui::IsItemHovered();
                    ImGui::PopID();

                    if (isFoc) {
                        dl->AddRectFilled({rx, ry}, {rx + rw, ry + rowH - 6.0f}, IM_COL32(14, 54, 92, 235), 9.0f);
                        dl->AddRect({rx, ry}, {rx + rw, ry + rowH - 6.0f}, IM_COL32(0, 232, 232, 240), 9.0f, 0, 1.6f);
                    } else if (hovered) {
                        dl->AddRectFilled({rx, ry}, {rx + rw, ry + rowH - 6.0f}, IM_COL32(20, 32, 52, 200), 9.0f);
                    }

                    dl->AddText(fontBody, 19.5f, {rx + 14.0f, ry + 4.0f}, IM_COL32(242, 248, 255, 255), items[i].name);
                    std::string hint = L(cfg.uiLang, items[i].hintTR, items[i].hintEN);
                    dl->AddText(fontSmall, fitPx(fontSmall, 14.5f, 264.0f, hint), {rx + 14.0f, ry + 26.0f}, IM_COL32(126, 150, 180, 255), hint.c_str());

                    // Canlı Test Durum Rozeti (Aktif / Pasif / Test... / Boş)
                    const bool hasKey = !items[i].val->empty();
                    const ProbeState pst = static_cast<ProbeState>(net.probeStates[items[i].probeIdx].load(std::memory_order_acquire));
                    std::string stTxt;
                    ImU32 stBg = IM_COL32(26, 34, 50, 220);
                    ImU32 stBr = IM_COL32(72, 88, 114, 170);
                    ImU32 stTc = IM_COL32(142, 158, 182, 255);
                    if (!hasKey || pst == ProbeState::Empty) {
                        stTxt = L(cfg.uiLang, u8"Boş", u8"Empty");
                    } else if (pst == ProbeState::Testing || pst == ProbeState::Pending) {
                        stTxt = L(cfg.uiLang, u8"Testing...", u8"Testing...");
                        stBg = IM_COL32(10, 52, 72, 235);
                        stBr = IM_COL32(0, 224, 238, 220);
                        stTc = IM_COL32(120, 244, 255, 255);
                    } else if (pst == ProbeState::Active) {
                        stTxt = L(cfg.uiLang, u8"Aktif", u8"Active");
                        stBg = IM_COL32(14, 78, 44, 240);
                        stBr = IM_COL32(58, 242, 134, 225);
                        stTc = IM_COL32(128, 255, 182, 255);
                    } else {
                        stTxt = L(cfg.uiLang, u8"Pasif", u8"Inactive");
                        stBg = IM_COL32(76, 20, 24, 235);
                        stBr = IM_COL32(246, 76, 82, 220);
                        stTc = IM_COL32(255, 146, 150, 255);
                    }

                    const float stPx = fitPx(fontSmall, 15.5f, 78.0f, stTxt);
                    ImVec2 ssz = fontSmall->CalcTextSizeA(stPx, FLT_MAX, 0.0f, stTxt.c_str());
                    float stW = std::max(78.0f, ssz.x + 20.0f), stH = 26.0f;
                    float stX = rx + 286.0f, stY = ry + (rowH - 6.0f - stH) * 0.5f;
                    dl->AddRectFilled({stX, stY}, {stX + stW, stY + stH}, stBg, 13.0f);
                    dl->AddRect({stX, stY}, {stX + stW, stY + stH}, stBr, 13.0f, 0, 1.1f);
                    dl->AddText(fontSmall, stPx, {stX + (stW - ssz.x) * 0.5f, stY + (stH - ssz.y) * 0.5f}, stTc, stTxt.c_str());

                    // Anahtar kutusu
                    float boxX = rx + 392.0f;
                    float boxW = rw - 404.0f;
                    float boxH = 34.0f;
                    float boxY = ry + (rowH - 6.0f - boxH) * 0.5f;
                    dl->AddRectFilled({boxX, boxY}, {boxX + boxW, boxY + boxH}, IM_COL32(7, 12, 23, 240), 7.0f);
                    dl->AddRect({boxX, boxY}, {boxX + boxW, boxY + boxH},
                                isFoc ? IM_COL32(0, 225, 232, 210) : IM_COL32(36, 54, 80, 180), 7.0f, 0, 1.1f);
                    std::string disp = hasKey ? maskKeyPreview(*items[i].val)
                                              : L(cfg.uiLang, u8"Düzenlemek için [A]", u8"Press [A] to edit");
                    const float dPx = fitPx(fontSmall, 16.5f, boxW - 20.0f, disp);
                    ImVec2 dsz = fontSmall->CalcTextSizeA(dPx, FLT_MAX, 0.0f, disp.c_str());
                    dl->AddText(fontSmall, dPx, {boxX + 12.0f, boxY + (boxH - dsz.y) * 0.5f},
                                hasKey ? IM_COL32(215, 238, 255, 255) : IM_COL32(110, 132, 160, 220), disp.c_str());

                    if (clicked || (isFoc && !anyModal && btn_a_pressed)) {
                        focus = fIdx;
                        std::string nk = openKeyboard(*items[i].val, items[i].name);
                        if (nk != *items[i].val) {
                            *items[i].val = nk;
                            UpdateConfigKey(items[i].iniKey, nk);
                            UsageTracker::syncApiKeys(cfg.ocrApiKey, cfg.visionApiKey, cfg.googleTransApiKey, cfg.deeplApiKey);
                            net.startJob(NetJobKind::ProbeOnly, cfg);
                        }
                        btn_a_pressed = false;
                    }
                }

                ImGui::SetCursorScreenPos({cp.x, cp.y + cardH});
                ImGui::Dummy({innerW, 10.0f});
            };

            drawKeyGroup(L(cfg.uiLang, u8"OCR SERVİSLERİ (METİN OKUMA)", u8"OCR"),
                         IM_COL32(255, 198, 48, 255), ocrItems, 2, 1);
            drawKeyGroup(L(cfg.uiLang, u8"ÇEVİRİ SERVİSLERİ (TRANSLATION)", u8"Translation"),
                         IM_COL32(0, 232, 228, 255), trItems, 2, 3);

            // 3) Kalan API Kotaları Panosu (Overlay ApiKeysGui ile birebir — usage.ini ile senkron!)
            {
                UsageSnapshot snap = UsageTracker::getSnapshot();
                const float hdrH = 42.0f;
                const float rowStep = 40.0f;
                const float cardH = hdrH + 5 * rowStep + 34.0f;
                ImVec2 qp = ImGui::GetCursorScreenPos();

                dl->AddRectFilled(qp, {qp.x + innerW, qp.y + cardH}, IM_COL32(11, 18, 32, 245), 12.0f);
                dl->AddRect(qp, {qp.x + innerW, qp.y + cardH}, IM_COL32(32, 74, 106, 200), 12.0f, 0, 1.1f);
                dl->AddRectFilled({qp.x, qp.y + 8.0f}, {qp.x + 4.0f, qp.y + cardH - 8.0f}, IM_COL32(52, 232, 148, 255), 2.0f);

                std::string qTitle = L(cfg.uiLang, u8"KALAN API KOTALARI", u8"Remaining API Quotas");
                dl->AddText(fontSmall, 16.5f, {qp.x + 18.0f, qp.y + 12.0f}, IM_COL32(0, 242, 232, 255), qTitle.c_str());

                // Sağ üst dokunmatik [X] Test Et & [Y] Sıfırla mini butonları
                auto drawMiniBtn = [&](float x, float y, float w, const std::string& lbl, ImU32 brCol, int id) -> bool {
                    ImGui::SetCursorScreenPos({x, y});
                    ImGui::PushID(id);
                    bool clk = ImGui::InvisibleButton("##minibtn", {w, 26.0f});
                    bool hov = ImGui::IsItemHovered();
                    ImGui::PopID();
                    dl->AddRectFilled({x, y}, {x + w, y + 26.0f}, hov ? IM_COL32(26, 48, 74, 240) : IM_COL32(16, 28, 48, 230), 13.0f);
                    dl->AddRect({x, y}, {x + w, y + 26.0f}, brCol, 13.0f, 0, 1.0f);
                    const float bPx = fitPx(fontSmall, 14.5f, w - 12.0f, lbl);
                    ImVec2 ts = fontSmall->CalcTextSizeA(bPx, FLT_MAX, 0.0f, lbl.c_str());
                    dl->AddText(fontSmall, bPx, {x + (w - ts.x) * 0.5f, y + (26.0f - ts.y) * 0.5f},
                                IM_COL32(226, 242, 255, 255), lbl.c_str());
                    return clk;
                };
                if (drawMiniBtn(qp.x + innerW - 246.0f, qp.y + 8.0f, 112.0f, L(cfg.uiLang, u8"[X] Test Et", u8"[X] Test"), IM_COL32(0, 224, 232, 190), 280)) {
                    net.startJob(NetJobKind::ProbeOnly, cfg);
                }
                if (drawMiniBtn(qp.x + innerW - 126.0f, qp.y + 8.0f, 112.0f, L(cfg.uiLang, u8"[Y] Sıfırla", u8"[Y] Reset"), IM_COL32(255, 198, 52, 180), 281)) {
                    UsageTracker::resetLocalCounters();
                }

                dl->AddLine({qp.x + 16.0f, qp.y + hdrH}, {qp.x + innerW - 16.0f, qp.y + hdrH}, IM_COL32(30, 52, 82, 160), 1.0f);

                auto getPst = [&](int idx) -> ProbeState {
                    return static_cast<ProbeState>(net.probeStates[idx].load(std::memory_order_acquire));
                };
                struct QuotaRow {
                    const char* name;
                    std::string tag;
                    int64_t used;
                    int64_t limit;
                    std::string unit;
                    bool isLive;
                    ProbeState st;
                };
                QuotaRow rows[5] = {
                    {"DeepL",         snap.deeplLive ? L(cfg.uiLang, u8"Canlı", u8"Live") : L(cfg.uiLang, u8"Aylık*", u8"Mon*"),
                     snap.deeplUsed,  snap.deeplLimit, L(cfg.uiLang, u8"kar", u8"chr"), snap.deeplLive, getPst(2)},
                    {"Google Vision", L(cfg.uiLang, u8"Aylık*", u8"Mon*"),
                     snap.visionReq,  UsageSnapshot::VISION_MONTHLY_LIMIT, L(cfg.uiLang, u8"istek", u8"req"), false, getPst(0)},
                    {"OCR.Space",     L(cfg.uiLang, u8"Günlük*", u8"Day*"),
                     snap.ocrSpaceReq, UsageSnapshot::OCRSPACE_DAILY_LIMIT, L(cfg.uiLang, u8"istek", u8"req"), false, getPst(1)},
                    {"Google Cloud",  L(cfg.uiLang, u8"Aylık*", u8"Mon*"),
                     snap.googleChars, UsageSnapshot::GOOGLE_MONTHLY_CHARS, L(cfg.uiLang, u8"kar", u8"chr"), false, getPst(3)},
                    {"MyMemory",      L(cfg.uiLang, u8"Günlük*", u8"Day*"),
                     snap.myMemoryChars, UsageSnapshot::MYMEMORY_DAILY_CHARS, L(cfg.uiLang, u8"kar", u8"chr"), false, ProbeState::Active}
                };

                float ry = qp.y + hdrH + 10.0f;
                const float barX = qp.x + 18.0f;
                const float barW = innerW - 36.0f;
                for (int i = 0; i < 5; ++i) {
                    const auto& qr = rows[i];
                    const bool isActive  = (qr.st == ProbeState::Active);
                    const bool isTesting = (qr.st == ProbeState::Testing || qr.st == ProbeState::Pending);
                    int64_t rem = std::max<int64_t>(0, qr.limit - qr.used);
                    float frac = (isActive && qr.limit > 0)
                        ? std::clamp(static_cast<float>(rem) / static_cast<float>(qr.limit), 0.0f, 1.0f)
                        : 0.0f;

                    ImU32 barCol = (frac > 0.45f) ? IM_COL32(48, 232, 128, 255)
                                 : ((frac > 0.15f) ? IM_COL32(255, 194, 42, 255)
                                                   : IM_COL32(246, 68, 72, 255));
                    if (!isActive) barCol = IM_COL32(82, 96, 118, 190);

                    std::string leftStr = isActive ? (std::string(qr.name) + "  [" + qr.tag + "]") : std::string(qr.name);
                    dl->AddText(fontSmall, 16.5f, {barX, ry},
                                isActive ? IM_COL32(236, 245, 255, 255) : IM_COL32(126, 142, 166, 220), leftStr.c_str());

                    std::string rightStr = isActive
                        ? (UsageTracker::formatCompact(rem) + " / " + UsageTracker::formatCompact(qr.limit) + " " + qr.unit)
                        : (isTesting ? L(cfg.uiLang, u8"Test ediliyor...", u8"Testing...")
                                     : L(cfg.uiLang, u8"Pasif — Kota Yok", u8"Inactive — No Quota"));
                    ImVec2 rsz = fontSmall->CalcTextSizeA(16.0f, FLT_MAX, 0.0f, rightStr.c_str());
                    dl->AddText(fontSmall, 16.0f, {barX + barW - rsz.x, ry},
                                !isActive ? IM_COL32(118, 134, 158, 220)
                                          : (qr.isLive ? IM_COL32(0, 245, 236, 255) : barCol), rightStr.c_str());

                    float by = ry + 22.0f;
                    dl->AddRectFilled({barX, by}, {barX + barW, by + 7.0f}, IM_COL32(22, 32, 50, 240), 3.5f);
                    if (isActive && frac > 0.002f) {
                        dl->AddRectFilled({barX, by}, {barX + std::max(6.0f, barW * frac), by + 7.0f}, barCol, 3.5f);
                    }
                    ry += rowStep;
                }

                std::string note = L(cfg.uiLang,
                    u8"* DeepL sunucudan canlı çekilir; diğerleri overlay ile paylaşılan kalıcı cihaz sayacıdır ([Y] sıfırlar).",
                    u8"* DeepL is live; the others are counted on this device.");
                dl->AddText(fontSmall, fitPx(fontSmall, 14.5f, barW, note), {barX, qp.y + cardH - 22.0f}, IM_COL32(118, 146, 178, 235), note.c_str());

                ImGui::SetCursorScreenPos({qp.x, qp.y + cardH});
                ImGui::Dummy({innerW, 10.0f});
            }
        }
        // ═══════════════════════════════════════════════════════════════════
        // TAB 1: AYARLAR (ÖZEL KISAYOL + CANLI GÖRÜNÜM ÖNİZLEMESİ + AKICI KAYDIRMA)
        // ═══════════════════════════════════════════════════════════════════
        else if (tab == 1) {
            // Hedef Dil Seçim Modalı
            const char* langModalId = "##LangPickerModal";
            const int  langCount  = langModalUi ? static_cast<int>(std::size(I18n::kLanguages)) : NUM_LANGS;
            const auto langCodeAt = [&](int n) { return langModalUi ? std::string(I18n::kLanguages[n].code) : getLangCode(cfg.uiLang, n); };
            const auto langNameAt = [&](int n) { return langModalUi ? std::string(I18n::kLanguages[n].name) : getLangName(cfg.uiLang, n); };
            if (showLangModal) ImGui::OpenPopup(langModalId);

            ImGui::SetNextWindowPos({(W - 540.0f) * 0.5f, (H - 560.0f) * 0.5f}, ImGuiCond_Always);
            ImGui::SetNextWindowSize({540.0f, 560.0f});
            ImGui::PushStyleColor(ImGuiCol_PopupBg, ImVec4(0.048f, 0.075f, 0.135f, 0.99f));
            ImGui::PushStyleColor(ImGuiCol_Border,  ImVec4(0.0f, 0.85f, 0.88f, 0.75f));
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(18, 16));
            ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.5f);
            if (ImGui::BeginPopupModal(langModalId, NULL,
                    ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse |
                    ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove)) {
                ImGui::PopStyleVar(2);
                ImGui::PopStyleColor(2);

                {
                    static Uint32 langRepeat = 0;
                    static bool langFirst = false;
                    bool wantUp   = (dpad_up   || stick_ly < -12000 || stick_ry < -12000);
                    bool wantDown = (dpad_down || stick_ly >  12000 || stick_ry >  12000);
                    if (wantUp || wantDown) {
                        Uint32 delay = langFirst ? 105 : 280;
                        if (now - langRepeat > delay) {
                            if (wantUp) { langModalFocus--; if (langModalFocus < 0) langModalFocus = langCount - 1; }
                            else        { langModalFocus++; if (langModalFocus >= langCount) langModalFocus = 0; }
                            langTouchScrollMode = false;
                            langRepeat = now;
                            langFirst = true;
                        }
                    } else {
                        langFirst = false;
                        langRepeat = 0;
                    }
                }

                ImDrawList* mdl = ImGui::GetWindowDrawList();
                ImVec2 mpos = ImGui::GetWindowPos();
                std::string lTitle = langModalUi ? L(cfg.uiLang, u8"Arayüz Dili", u8"UI Language") : L(cfg.uiLang, u8"Hedef Dil", u8"Target Language");
                mdl->AddText(fontTitle, 24.0f, {mpos.x + 18.0f, mpos.y + 14.0f}, IM_COL32(246, 251, 255, 255), lTitle.c_str());
                std::string cntTxt = std::to_string(langCount) + " " + L(cfg.uiLang, u8"Dil", u8"Languages");
                ImVec2 csz = fontSmall->CalcTextSizeA(16.0f, FLT_MAX, 0.0f, cntTxt.c_str());
                mdl->AddText(fontSmall, 16.0f, {mpos.x + 522.0f - csz.x, mpos.y + 20.0f}, IM_COL32(0, 232, 228, 255), cntTxt.c_str());
                mdl->AddLine({mpos.x + 16.0f, mpos.y + 52.0f}, {mpos.x + 524.0f, mpos.y + 52.0f}, IM_COL32(34, 62, 96, 180), 1.0f);

                ImGui::SetCursorPos({18.0f, 60.0f});
                const float btnH = 44.0f, itemSpacingY = 6.0f, actualItemH = btnH + itemSpacingY;
                const float listW = 504.0f, listH = 448.0f;

                ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, itemSpacingY));
                ImGui::BeginChild("##LangListModal", {listW, listH}, false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

                float targetY = langModalFocus * actualItemH;
                float startScreenY = ImGui::GetCursorScreenPos().y;
                float targetScreenY = startScreenY + targetY;

                static float langHighlightY = -1.0f;
                if (langHighlightY < 0.0f) langHighlightY = targetScreenY;
                else langHighlightY += (targetScreenY - langHighlightY) * 0.30f;

                ImDrawList* ldl = ImGui::GetWindowDrawList();
                ImVec2 lpos = ImGui::GetCursorScreenPos();
                float visTop = ImGui::GetWindowPos().y;
                float visBot = visTop + listH;

                if (langHighlightY > visTop - actualItemH && langHighlightY < visBot) {
                    ldl->AddRectFilled({lpos.x, langHighlightY}, {lpos.x + listW - 8.0f, langHighlightY + btnH},
                                       IM_COL32(16, 78, 134, 240), 8.0f);
                    ldl->AddRectFilled({lpos.x, langHighlightY + 6.0f}, {lpos.x + 4.0f, langHighlightY + btnH - 6.0f},
                                       IM_COL32(0, 244, 234, 255), 2.0f);
                }

                for (int n = 0; n < langCount; ++n) {
                    const bool isFoc = (langModalFocus == n);
                    ImVec2 rowPos = ImGui::GetCursorScreenPos();
                    ImGui::PushID(n + 2000);
                    bool clicked = ImGui::InvisibleButton("##langitem", {listW - 8.0f, btnH});
                    bool hovered = ImGui::IsItemHovered();
                    ImGui::PopID();

                    if (hovered && !isFoc) {
                        ldl->AddRectFilled(rowPos, {rowPos.x + listW - 8.0f, rowPos.y + btnH}, IM_COL32(22, 36, 58, 160), 8.0f);
                    }
                    if (rowPos.y + btnH >= visTop && rowPos.y <= visBot) {
                        const std::string code = langCodeAt(n);
                        if (code != "ZH-TW") DrawFlagImGui(ldl, code, {rowPos.x + 16.0f, rowPos.y + (btnH - 18.0f) * 0.5f});
                        const std::string nm = langNameAt(n);
                        ImFont* nameFont = fontFor(fontBody, nm);
                        ImVec2 nsz = nameFont->CalcTextSizeA(21.0f, FLT_MAX, 0.0f, nm.c_str());
                        ldl->AddText(nameFont, 21.0f, {rowPos.x + 56.0f, rowPos.y + (btnH - nsz.y) * 0.5f},
                                     isFoc ? IM_COL32(255, 255, 255, 255) : IM_COL32(204, 218, 236, 255), nm.c_str());
                        ImVec2 cdsz = fontSmall->CalcTextSizeA(15.0f, FLT_MAX, 0.0f, code.c_str());
                        ldl->AddText(fontSmall, 15.0f, {rowPos.x + listW - 28.0f - cdsz.x, rowPos.y + (btnH - cdsz.y) * 0.5f},
                                     isFoc ? IM_COL32(130, 245, 252, 255) : IM_COL32(102, 124, 152, 220), code.c_str());
                    }
                    if (clicked || (isFoc && btn_a_pressed)) {
                        std::string& target = langModalUi ? cfg.uiLang : cfg.targetLang;
                        target = langCodeAt(n);
                        g_configSaveQueue.push({langModalUi ? "ui_lang" : "dst_lang", target});
                        g_configSaveTime = SDL_GetTicks() + 150;
                        showLangModal = false;
                        langHighlightY = -1.0f;
                        langTouchScrollMode = false;
                        ImGui::CloseCurrentPopup();
                        btn_a_pressed = false;
                    }
                }

                const float langMaxScr = ImGui::GetScrollMaxY();
                if (langTouchScrollMode) {
                    langScrollTargetY = std::clamp(langScrollTargetY, 0.0f, langMaxScr);
                    if (!touchDragging) {
                        langScrollY += (langScrollTargetY - langScrollY) * 0.22f;
                    }
                    langScrollY = std::clamp(langScrollY, 0.0f, langMaxScr);
                } else {
                    float idealScrollY = std::clamp(targetY - (listH * 0.5f) + (actualItemH * 0.5f), 0.0f, langMaxScr);
                    if (std::fabs(langHighlightY - targetScreenY) < 0.5f) langScrollY = idealScrollY;
                    else langScrollY += (idealScrollY - langScrollY) * 0.25f;
                    langScrollTargetY = langScrollY;
                }
                ImGui::SetScrollY(langScrollY);

                ImGui::EndChild();
                ImGui::PopStyleVar();

                // Dokunmatik iptal butonu
                ImGui::SetCursorPos({170.0f, 514.0f});
                ImGui::PushStyleColor(ImGuiCol_Button,        ImVec4(0.11f, 0.22f, 0.36f, 1.0f));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.16f, 0.32f, 0.52f, 1.0f));
                bool langCloseBtn = ImGui::Button(L(cfg.uiLang, u8"[B]  İptal", u8"[B]  Cancel").c_str(), {200.0f, 34.0f});
                ImGui::PopStyleColor(2);

                if (langCloseBtn || btn_b_pressed) {
                    showLangModal = false;
                    langHighlightY = -1.0f;
                    langTouchScrollMode = false;
                    ImGui::CloseCurrentPopup();
                    btn_b_pressed = false;
                }
                ImGui::EndPopup();
            } else {
                ImGui::PopStyleVar(2);
                ImGui::PopStyleColor(2);
            }

            auto queueSave = [&](const char* k, const std::string& v) {
                g_configSaveQueue.push({k, v});
                g_configSaveTime = SDL_GetTicks() + 120;
            };
            auto cycleVec = [](const std::vector<std::string>& vals, const std::string& cur, int dir) -> std::string {
                size_t idx = 0;
                for (size_t i = 0; i < vals.size(); ++i) if (vals[i] == cur) { idx = i; break; }
                return vals[(idx + vals.size() + dir) % vals.size()];
            };

            struct SettingCardCtx {
                ImVec2 origin;
                float  hdrH;
                float  extraTopH;
                float  rowH;
                float  cardH;
                int    curRow;
            };
            auto beginSettingCard = [&](const std::string& title, ImU32 accent, int numRows, float extraTopH = 0.0f) -> SettingCardCtx {
                SettingCardCtx ctx;
                ctx.origin    = ImGui::GetCursorScreenPos();
                ctx.hdrH      = 36.0f;
                ctx.extraTopH = extraTopH;
                ctx.rowH      = 50.0f;
                ctx.cardH     = ctx.hdrH + extraTopH + numRows * ctx.rowH + 12.0f;
                ctx.curRow    = 0;

                dl->AddRectFilled(ctx.origin, {ctx.origin.x + innerW, ctx.origin.y + ctx.cardH}, IM_COL32(13, 20, 35, 240), 12.0f);
                dl->AddRect(ctx.origin, {ctx.origin.x + innerW, ctx.origin.y + ctx.cardH}, IM_COL32(32, 54, 84, 185), 12.0f, 0, 1.0f);
                dl->AddRectFilled({ctx.origin.x, ctx.origin.y + 8.0f}, {ctx.origin.x + 4.0f, ctx.origin.y + ctx.cardH - 8.0f}, accent, 2.0f);
                dl->AddText(fontSmall, 16.5f, {ctx.origin.x + 18.0f, ctx.origin.y + 10.0f}, accent, title.c_str());
                dl->AddLine({ctx.origin.x + 16.0f, ctx.origin.y + ctx.hdrH},
                            {ctx.origin.x + innerW - 16.0f, ctx.origin.y + ctx.hdrH}, IM_COL32(30, 50, 78, 160), 1.0f);
                return ctx;
            };
            auto endSettingCard = [&](const SettingCardCtx& ctx) {
                ImGui::SetCursorScreenPos({ctx.origin.x, ctx.origin.y + ctx.cardH});
                ImGui::Dummy({innerW, 12.0f});
            };
            auto drawSettingRow = [&](SettingCardCtx& ctx, int idx, const std::string& label, const std::string& value,
                                      const std::string& flagCode = "", ImU32 swatchCol = 0, int toggleState = -1,
                                      bool openModalOnA = false) -> int {
                const float rx = ctx.origin.x + 14.0f;
                const float ry = ctx.origin.y + ctx.hdrH + ctx.extraTopH + 6.0f + ctx.curRow * ctx.rowH;
                const float rw = innerW - 28.0f;
                const float rh = ctx.rowH - 6.0f;
                ctx.curRow++;

                const bool isFoc = (focus == idx);
                if (isFoc) { focusedItemRelY = ry - contentOriginY; focusedItemH = rh; }

                ImGui::SetCursorScreenPos({rx, ry});
                ImGui::PushID(300 + idx);
                bool clicked = ImGui::InvisibleButton("##setrow", {rw, rh});
                bool hovered = ImGui::IsItemHovered();
                ImGui::PopID();

                if (isFoc) {
                    dl->AddRectFilled({rx, ry}, {rx + rw, ry + rh}, IM_COL32(14, 54, 92, 235), 8.0f);
                    dl->AddRect({rx, ry}, {rx + rw, ry + rh}, IM_COL32(0, 232, 232, 240), 8.0f, 0, 1.5f);
                } else if (hovered) {
                    dl->AddRectFilled({rx, ry}, {rx + rw, ry + rh}, IM_COL32(20, 32, 52, 200), 8.0f);
                }

                const float lblPx = fitPx(fontBody, 19.5f, rw - 398.0f, label);
                ImVec2 lsz = fontBody->CalcTextSizeA(lblPx, FLT_MAX, 0.0f, label.c_str());
                dl->AddText(fontBody, lblPx, {rx + 14.0f, ry + (rh - lsz.y) * 0.5f},
                            isFoc ? IM_COL32(252, 255, 255, 255) : IM_COL32(198, 214, 234, 255), label.c_str());

                const float ctlW = 360.0f, ctlH = 34.0f;
                const float ctlX = rx + rw - ctlW - 10.0f;
                const float ctlY = ry + (rh - ctlH) * 0.5f;

                if (toggleState >= 0) {
                    const bool on = (toggleState == 1);
                    ImVec2 vsz = fontSmall->CalcTextSizeA(17.0f, FLT_MAX, 0.0f, value.c_str());
                    dl->AddText(fontSmall, 17.0f,
                                {ctlX + ctlW - 68.0f - vsz.x, ctlY + (ctlH - vsz.y) * 0.5f},
                                on ? IM_COL32(92, 246, 168, 255) : IM_COL32(142, 158, 180, 255), value.c_str());
                    float swW = 54.0f, swH = 26.0f;
                    float swX = ctlX + ctlW - swW, swY = ctlY + (ctlH - swH) * 0.5f;
                    dl->AddRectFilled({swX, swY}, {swX + swW, swY + swH},
                                      on ? IM_COL32(18, 178, 128, 255) : IM_COL32(42, 52, 72, 255), 13.0f);
                    dl->AddCircleFilled({on ? (swX + swW - 13.0f) : (swX + 13.0f), swY + 13.0f}, 9.5f,
                                        IM_COL32(250, 252, 255, 255), 16);
                } else {
                    dl->AddRectFilled({ctlX, ctlY}, {ctlX + ctlW, ctlY + ctlH}, IM_COL32(7, 13, 26, 240), 8.0f);
                    dl->AddRect({ctlX, ctlY}, {ctlX + ctlW, ctlY + ctlH},
                                isFoc ? IM_COL32(0, 224, 232, 220) : IM_COL32(36, 56, 86, 185), 8.0f, 0, 1.1f);

                    ImU32 arrowCol = isFoc ? IM_COL32(0, 242, 234, 255) : IM_COL32(95, 118, 148, 220);
                    if (!openModalOnA) {
                        dl->AddText(fontBody, 20.0f, {ctlX + 12.0f, ctlY + 5.0f}, arrowCol, "<");
                        dl->AddText(fontBody, 20.0f, {ctlX + ctlW - 22.0f, ctlY + 5.0f}, arrowCol, ">");
                    } else {
                        std::string aTag = "[A]";
                        ImVec2 asz = fontSmall->CalcTextSizeA(14.5f, FLT_MAX, 0.0f, aTag.c_str());
                        dl->AddText(fontSmall, 14.5f, {ctlX + ctlW - asz.x - 12.0f, ctlY + (ctlH - asz.y) * 0.5f},
                                    arrowCol, aTag.c_str());
                    }

                    float extraW = (!flagCode.empty() ? 36.0f : (swatchCol != 0 ? 26.0f : 0.0f));
                    ImFont* valFont = fontFor(fontSmall, value);
                    const float valPx = fitPx(valFont, 18.0f, ctlW - 76.0f - extraW, value);
                    ImVec2 vsz = valFont->CalcTextSizeA(valPx, FLT_MAX, 0.0f, value.c_str());
                    float contentX = ctlX + (ctlW - (vsz.x + extraW)) * 0.5f;
                    if (!flagCode.empty()) {
                        DrawFlagImGui(dl, flagCode, {contentX, ctlY + (ctlH - 18.0f) * 0.5f});
                        contentX += 36.0f;
                    } else if (swatchCol != 0) {
                        dl->AddCircleFilled({contentX + 8.0f, ctlY + ctlH * 0.5f}, 8.0f, swatchCol, 16);
                        dl->AddCircle({contentX + 8.0f, ctlY + ctlH * 0.5f}, 8.0f, IM_COL32(200, 215, 235, 220), 16, 1.2f);
                        contentX += 26.0f;
                    }
                    dl->AddText(valFont, valPx, {contentX, ctlY + (ctlH - vsz.y) * 0.5f},
                                IM_COL32(242, 248, 255, 255), value.c_str());
                }

                // returns: 0 = none, 2 = open modal (A / click), +1/-1 = cycle
                int action = 0;
                if (clicked) {
                    focus = idx;
                    if (openModalOnA) action = 2;
                    else {
                        float mx = ImGui::GetIO().MousePos.x;
                        action = (toggleState < 0 && mx >= ctlX && mx < ctlX + ctlW * 0.45f) ? -1 : 1;
                    }
                }
                if (isFoc && !anyModal) {
                    if (btn_a_pressed) { action = openModalOnA ? 2 : 1; btn_a_pressed = false; }
                    else if (btn_lr_dir != 0) { action = btn_lr_dir; btn_lr_dir = 0; }
                }
                return action;
            };

            int rowIdx = 0;

            // Kart 1: Çeviri Kaynağı (PC / Telefon veya Bulut)
            auto c1 = beginSettingCard(
                L(cfg.uiLang, u8"ÇEVİRİ KAYNAĞI", u8"Translate Source"),
                IM_COL32(0, 232, 228, 255),
                cfg.bridgeEnabled ? 2 : 3);
            if (int dir = drawSettingRow(c1, rowIdx++, L(cfg.uiLang, u8"Kaynak", u8"Source"),
                                         cfg.bridgeEnabled ? L(cfg.uiLang, u8"PC / Telefon", u8"PC / Phone")
                                                           : L(cfg.uiLang, u8"Bulut", u8"Cloud"),
                                         "", 0, cfg.bridgeEnabled ? 1 : 0); dir != 0) {
                cfg.bridgeEnabled = !cfg.bridgeEnabled;
                queueSave("bridge_enabled", cfg.bridgeEnabled ? "on" : "off");
            }
            if (cfg.bridgeEnabled) {
                std::string brDisp = cfg.bridgeUrl.empty()
                    ? L(cfg.uiLang, u8"Cihaz Bul [A]", u8"Find Device [A]")
                    : BridgeClient::shortHostLabel(cfg.bridgeUrl);
                if (int act = drawSettingRow(c1, rowIdx++, L(cfg.uiLang, u8"Cihaz", u8"Device"),
                                             brDisp, "", 0, -1, true); act != 0) {
                    BridgeClient::BridgeInfo found;
                    if (cfg.bridgeUrl.empty() && BridgeClient::discover(found, 900) && !found.url.empty()) {
                        cfg.bridgeUrl     = found.url;
                        cfg.bridgeEnabled = true;
                        UpdateConfigKeys({{"bridge_url", cfg.bridgeUrl}, {"bridge_enabled", "on"}});
                    } else {
                        std::string nk = openKeyboard(cfg.bridgeUrl, "http://192.168.1.x:8765");
                        nk = BridgeClient::normalizeBaseUrl(nk);
                        if (nk != cfg.bridgeUrl) {
                            cfg.bridgeUrl = nk;
                            if (!nk.empty()) cfg.bridgeEnabled = true;
                            UpdateConfigKeys({{"bridge_url", cfg.bridgeUrl}, {"bridge_enabled", cfg.bridgeEnabled ? "on" : "off"}});
                        }
                    }
                }
            } else {
                if (int dir = drawSettingRow(c1, rowIdx++, L(cfg.uiLang, u8"Bulut OCR Servisi", u8"OCR API"),
                                             (cfg.ocrApi == "vision") ? "Google Cloud Vision" : "OCR.Space"); dir != 0) {
                    cfg.ocrApi = (cfg.ocrApi == "vision") ? "ocrspace" : "vision";
                    queueSave("ocr_api", cfg.ocrApi);
                }
                if (int dir = drawSettingRow(c1, rowIdx++, L(cfg.uiLang, u8"Bulut Çeviri Servisi", u8"Translate API"),
                                             (cfg.translateApi == "deepl") ? "DeepL API"
                                             : ((cfg.translateApi == "googlecloud") ? "Google Cloud Translate" : "MyMemory")); dir != 0) {
                    cfg.translateApi = cycleVec({"deepl", "googlecloud", "mymemory"}, cfg.translateApi, dir);
                    queueSave("translate_api", cfg.translateApi);
                }
            }
            endSettingCard(c1);

            // Kart 2: Ekran Alanı & Kısayol (Tam Ekran + Seçili Alan + Klasik Liste tek satırda!)
            auto c2 = beginSettingCard(L(cfg.uiLang, u8"EKRAN ALANI & KISAYOL", u8"Hotkey"), IM_COL32(255, 202, 42, 255), 2);
            if (int dir = drawSettingRow(c2, rowIdx++, L(cfg.uiLang, u8"Ekran Alanı", u8"Screen Area"),
                                         formatModeDisplay(cfg)); dir != 0) {
                cfg.translateMode = cycleVec({"fullscreen", "region", "classic"}, cfg.translateMode, dir);
                queueSave("translate_mode", cfg.translateMode);
            }
            if (int act = drawSettingRow(c2, rowIdx++, L(cfg.uiLang, u8"Oyun İçi Kısayol", u8"In-Game Hotkey"),
                                         formatHotkeyDisplay(cfg.quickHotkey, cfg.uiLang), "", 0, -1, true); act != 0) {
                if (act == 2) {
                    showHotkeyModal   = true;
                    hotkeyCaptureMode = false;
                    hotkeyModalFocus  = 0;
                } else {
                    static const std::vector<std::string> hks = {"l3_r3", "l_r_y", "zl_zr_y", "l_r_minus", "zl_dup", "l_r", "l_zr", "zl_zr"};
                    cfg.quickHotkey = cycleVec(hks, cfg.quickHotkey, act);
                    queueSave("quick_hotkey", cfg.quickHotkey);
                }
            }
            endSettingCard(c2);

            // Kart 3: Görünüm (Overlay) — CANLI ÖNİZLEME KUTUSU İLE!
            const float previewBlockH = 104.0f;
            auto c3 = beginSettingCard(L(cfg.uiLang, u8"GÖRÜNÜM  —  CANLI ÖNİZLEME", u8"Appearance"),
                                       IM_COL32(168, 122, 255, 255), 7, previewBlockH);
            {
                const float px = c3.origin.x + 18.0f;
                const float py = c3.origin.y + c3.hdrH + 10.0f;
                const float pw = innerW - 36.0f;
                const float ph = previewBlockH - 18.0f;
                const bool isCinema = (cfg.overlayStyle != "classic");

                dl->AddRectFilled({px, py}, {px + pw, py + ph}, IM_COL32(28, 72, 102, 255), 10.0f);
                const int cols = 12, rows = 2;
                const float cwCell = pw / cols, chCell = ph / rows;
                for (int r = 0; r < rows; ++r) {
                    for (int c = 0; c < cols; ++c) {
                        if ((r + c) % 2 == 0) {
                            dl->AddRectFilled({px + c * cwCell, py + r * chCell},
                                              {px + (c + 1) * cwCell, py + (r + 1) * chCell},
                                              IM_COL32(42, 98, 134, 255), 0.0f);
                        }
                    }
                }
                dl->AddRect({px, py}, {px + pw, py + ph}, IM_COL32(72, 128, 168, 210), 10.0f, 0, 1.2f);

                std::string sample = isCinema ? L(cfg.uiLang, u8"Sinema Altyazısı", u8"Cinema Subtitle")
                                              : L(cfg.uiLang, u8"Özel Renkli Kutu", u8"Custom Color Box");
                float pfs = 20.0f;
                ImFont* pFont = fontBody;
                if (cfg.overlayFontScale == "small")      { pfs = 15.5f; pFont = fontSmall; }
                else if (cfg.overlayFontScale == "large") { pfs = 25.0f; pFont = fontTitle; }

                const float padExtraW = (cfg.overlayBoxPad == "compact") ? 20.0f : (cfg.overlayBoxPad == "large" ? 64.0f : 40.0f);
                const float padExtraH = (cfg.overlayBoxPad == "compact") ? 12.0f : (cfg.overlayBoxPad == "large" ? 34.0f : 22.0f);
                ImVec2 ssz = pFont->CalcTextSizeA(pfs, FLT_MAX, 0.0f, sample.c_str());
                // Çift dilli gösterim: orijinal metin üstte, biraz küçük ve soluk
                const std::string orig = cfg.overlayDual ? L(cfg.uiLang, u8"Orijinal Metin", u8"Original Text") : std::string();
                const float ofs = pfs * 0.85f;
                const ImVec2 osz = orig.empty() ? ImVec2(0.0f, 0.0f) : pFont->CalcTextSizeA(ofs, FLT_MAX, 0.0f, orig.c_str());
                const float blockH = osz.y + ssz.y;
                float bxW = std::min(pw - 24.0f, std::max(ssz.x, osz.x) + padExtraW);
                float bxH = std::min(ph - 12.0f, blockH + padExtraH);
                float bxX = px + (pw - bxW) * 0.5f;
                float bxY = py + (ph - bxH) * 0.5f;

                uint8_t boxA = static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(cfg.overlayOpacity * 2.55f)), 25, 255));
                const bool autoTxt = (cfg.overlayTextColor == "auto");
                ImU32 txtColU32 = autoTxt
                    ? (cfg.overlayBoxColor == "white" && !isCinema ? IM_COL32(12, 14, 18, 255) : IM_COL32(250, 252, 255, 255))
                    : colorSwatchU32(cfg.overlayTextColor, false, 255);

                if (isCinema) {
                    dl->AddRectFilled({bxX, bxY}, {bxX + bxW, bxY + bxH}, IM_COL32(10, 15, 24, boxA), 8.0f);
                } else {
                    dl->AddRectFilled({bxX, bxY}, {bxX + bxW, bxY + bxH}, colorSwatchU32(cfg.overlayBoxColor, true, boxA), 6.0f);
                    dl->AddRect({bxX, bxY}, {bxX + bxW, bxY + bxH}, overlayPreviewBorderU32(cfg.overlayBoxColor), 6.0f, 0, 1.5f);
                }
                const float txtY = bxY + (bxH - blockH) * 0.5f;
                if (!orig.empty()) {
                    const ImU32 dimCol = (txtColU32 & ~IM_COL32_A_MASK) | (static_cast<ImU32>(178) << IM_COL32_A_SHIFT);
                    dl->AddText(pFont, ofs, {bxX + (bxW - osz.x) * 0.5f, txtY}, dimCol, orig.c_str());
                }
                dl->AddText(pFont, pfs, {bxX + (bxW - ssz.x) * 0.5f, txtY + osz.y}, txtColU32, sample.c_str());
            }

            if (int dir = drawSettingRow(c3, rowIdx++, L(cfg.uiLang, u8"Kutu Stili", u8"Box Style"),
                                         formatOverlayStyleDisplay(cfg.overlayStyle, cfg.uiLang)); dir != 0) {
                cfg.overlayStyle = cycleVec({"cinema", "classic"}, cfg.overlayStyle, dir);
                queueSave("overlay_style", cfg.overlayStyle);
            }
            {
                const bool isCustom = (cfg.overlayStyle == "classic");
                std::string boxLbl = isCustom
                    ? formatBoxColorDisplay(cfg.overlayBoxColor, cfg.uiLang)
                    : L(cfg.uiLang, u8"Otomatik", u8"Auto");
                if (int dir = drawSettingRow(c3, rowIdx++, L(cfg.uiLang, u8"Kutu Rengi", u8"Box Color"),
                                             boxLbl, "", isCustom ? colorSwatchU32(cfg.overlayBoxColor, true) : 0); dir != 0) {
                    cfg.overlayStyle = "classic";
                    queueSave("overlay_style", cfg.overlayStyle);
                    cfg.overlayBoxColor = cycleVec({"black", "navy", "slate", "purple", "green", "white"}, cfg.overlayBoxColor, dir);
                    queueSave("overlay_box_color", cfg.overlayBoxColor);
                }
            }
            if (int dir = drawSettingRow(c3, rowIdx++, L(cfg.uiLang, u8"Yazı Rengi", u8"Text Color"),
                                         formatTextColorDisplay(cfg.overlayTextColor, cfg.uiLang), "",
                                         colorSwatchU32(cfg.overlayTextColor, false)); dir != 0) {
                cfg.overlayTextColor = cycleVec({"auto", "white", "yellow", "cyan", "green", "black"}, cfg.overlayTextColor, dir);
                queueSave("overlay_text_color", cfg.overlayTextColor);
            }
            if (int dir = drawSettingRow(c3, rowIdx++, L(cfg.uiLang, u8"Saydamlık", u8"Opacity"),
                                         std::to_string(cfg.overlayOpacity) + "%"); dir != 0) {
                static const int ops[] = {50, 70, 85, 100};
                int idx = 2, best = 999;
                for (int k = 0; k < 4; ++k) {
                    int d = std::abs(ops[k] - cfg.overlayOpacity);
                    if (d < best) { best = d; idx = k; }
                }
                idx = (idx + 4 + dir) % 4;
                cfg.overlayOpacity = ops[idx];
                queueSave("overlay_opacity", std::to_string(cfg.overlayOpacity));
            }
            if (int dir = drawSettingRow(c3, rowIdx++, L(cfg.uiLang, u8"Yazı Boyutu", u8"Font Size"),
                                         formatFontScaleDisplay(cfg.overlayFontScale, cfg.uiLang)); dir != 0) {
                cfg.overlayFontScale = cycleVec({"auto", "small", "medium", "large"}, cfg.overlayFontScale, dir);
                queueSave("overlay_font_scale", cfg.overlayFontScale);
            }
            if (int dir = drawSettingRow(c3, rowIdx++, L(cfg.uiLang, u8"Kutu Boyutu", u8"Box Size"),
                                         formatBoxPadDisplay(cfg.overlayBoxPad, cfg.uiLang)); dir != 0) {
                cfg.overlayBoxPad = cycleVec({"compact", "normal", "large"}, cfg.overlayBoxPad, dir);
                queueSave("overlay_box_pad", cfg.overlayBoxPad);
            }
            if (drawSettingRow(c3, rowIdx++, L(cfg.uiLang, u8"Orijinal Metin", u8"Original Text"),
                               cfg.overlayDual ? L(cfg.uiLang, u8"Açık", u8"On") : L(cfg.uiLang, u8"Kapalı", u8"Off"),
                               "", 0, cfg.overlayDual ? 1 : 0) != 0) {
                cfg.overlayDual = !cfg.overlayDual;
                queueSave("overlay_dual", cfg.overlayDual ? "on" : "off");
            }
            endSettingCard(c3);

            // Kart 4: Dil Ayarları
            auto c4 = beginSettingCard(L(cfg.uiLang, u8"DİL AYARLARI", u8"Language"), IM_COL32(52, 228, 132, 255), 2);
            std::string dstName = cfg.targetLang;
            for (int l = 0; l < NUM_LANGS; ++l) {
                if (compareLang(cfg.targetLang, getLangCode(cfg.uiLang, l))) {
                    dstName = getLangName(cfg.uiLang, l);
                    break;
                }
            }
            if (int dir = drawSettingRow(c4, rowIdx++, L(cfg.uiLang, u8"Hedef Dil", u8"Target Language"),
                                         dstName, cfg.targetLang, 0, -1, true); dir != 0) {
                showLangModal = true;
                langModalUi = false;
                langTouchScrollMode = false;
                langModalFocus = 0;
                for (int l = 0; l < NUM_LANGS; ++l) {
                    if (compareLang(cfg.targetLang, getLangCode(cfg.uiLang, l))) { langModalFocus = l; break; }
                }
            }
            if (int dir = drawSettingRow(c4, rowIdx++, L(cfg.uiLang, u8"Arayüz Dili", u8"UI Language"),
                                         I18n::nativeName(cfg.uiLang), cfg.uiLang, 0, -1, true); dir != 0) {
                showLangModal = true;
                langModalUi = true;
                langTouchScrollMode = false;
                langModalFocus = 0;
                for (int l = 0; l < static_cast<int>(std::size(I18n::kLanguages)); ++l) {
                    if (cfg.uiLang == I18n::kLanguages[l].code) { langModalFocus = l; break; }
                }
            }
            endSettingCard(c4);
        }
        // ═══════════════════════════════════════════════════════════════════
        // TAB 2: GITHUB GÜNCELLEME (OVL + NRO — OVERLAY UpdateGui İLE BİREBİR!)
        // ═══════════════════════════════════════════════════════════════════
        else if (tab == 2) {
            if (!anyModal && btn_x_pressed && updSt != UpdateState::Checking && updSt != UpdateState::Installing) {
                net.startJob(NetJobKind::UpdateCheckOnly, cfg);
                btn_x_pressed = false;
            }
            if (!anyModal && btn_a_pressed) {
                if (updSt == UpdateState::UpdateAvailable ||
                    (updSt == UpdateState::UpToDate && !relSnap.isOlderRelease)) {
                    net.startJob(NetJobKind::UpdateInstall, cfg);
                    btn_a_pressed = false;
                } else if (updSt == UpdateState::Installed) {
                    done = true;
                    btn_a_pressed = false;
                }
            }

            // 1) Sürüm Bilgi Kartı
            {
                const float cardH = 114.0f;
                ImVec2 vp = ImGui::GetCursorScreenPos();
                dl->AddRectFilled(vp, {vp.x + innerW, vp.y + cardH}, IM_COL32(13, 20, 35, 245), 12.0f);
                dl->AddRect(vp, {vp.x + innerW, vp.y + cardH}, IM_COL32(0, 198, 214, 185), 12.0f, 0, 1.2f);
                dl->AddRectFilled({vp.x, vp.y + 8.0f}, {vp.x + 4.5f, vp.y + cardH - 8.0f}, IM_COL32(0, 238, 232, 255), 2.5f);

                dl->AddText(fontSmall, 16.0f, {vp.x + 22.0f, vp.y + 14.0f}, IM_COL32(115, 206, 235, 255), "GitHub:  sertay1/TranslateNX");
                dl->AddLine({vp.x + 18.0f, vp.y + 42.0f}, {vp.x + innerW - 18.0f, vp.y + 42.0f}, IM_COL32(30, 52, 82, 165), 1.0f);

                // Sol yarı: Mevcut Sürüm | Sağ yarı: Son Sürüm
                float midX = vp.x + innerW * 0.5f;
                dl->AddText(fontSmall, 16.0f, {vp.x + 22.0f, vp.y + 54.0f}, IM_COL32(146, 170, 198, 255),
                            L(cfg.uiLang, u8"Mevcut Sürüm", u8"Current Version").c_str());
                dl->AddText(fontTitle, 25.0f, {vp.x + 22.0f, vp.y + 76.0f}, IM_COL32(0, 242, 234, 255),
                            (std::string("V") + Updater::CURRENT_VERSION).c_str());

                dl->AddLine({midX, vp.y + 52.0f}, {midX, vp.y + cardH - 12.0f}, IM_COL32(30, 52, 82, 165), 1.0f);
                dl->AddText(fontSmall, 16.0f, {midX + 24.0f, vp.y + 54.0f}, IM_COL32(146, 170, 198, 255),
                            L(cfg.uiLang, u8"GitHub Son Sürüm", u8"Latest Version").c_str());
                std::string latestStr = relSnap.latestVersion.empty() ? "..." : ("V" + relSnap.latestVersion);
                ImU32 latestCol = (updSt == UpdateState::UpdateAvailable) ? IM_COL32(72, 255, 138, 255) : IM_COL32(240, 248, 255, 255);
                dl->AddText(fontTitle, 25.0f, {midX + 24.0f, vp.y + 76.0f}, latestCol, latestStr.c_str());

                ImGui::Dummy({innerW, cardH + 14.0f});
            }

            // 2) Durum & İşlem Kartı
            {
                const float stH = 408.0f;
                ImVec2 sp = ImGui::GetCursorScreenPos();
                ImU32 borderCol = IM_COL32(42, 84, 124, 200);
                if (updSt == UpdateState::UpdateAvailable || updSt == UpdateState::Installed) borderCol = IM_COL32(58, 242, 134, 230);
                else if (updSt == UpdateState::Error)                                         borderCol = IM_COL32(246, 72, 78, 230);
                else if (updSt == UpdateState::Checking || updSt == UpdateState::Installing)  borderCol = IM_COL32(0, 232, 238, 220);

                dl->AddRectFilled(sp, {sp.x + innerW, sp.y + stH}, IM_COL32(12, 19, 34, 245), 14.0f);
                dl->AddRect(sp, {sp.x + innerW, sp.y + stH}, borderCol, 14.0f, 0, 1.5f);

                if (updSt == UpdateState::Checking) {
                    const float scx = sp.x + innerW * 0.5f, scy = sp.y + 148.0f;
                    const int step = static_cast<int>((now / 85) % 8);
                    for (int k = 0; k < 8; ++k) {
                        float ang = k * (2.0f * 3.1415926f / 8.0f);
                        int dist = (step - k + 8) % 8;
                        int a = (dist == 0) ? 255 : (dist == 1 ? 190 : (dist == 2 ? 120 : 50));
                        dl->AddCircleFilled({scx + std::cos(ang) * 24.0f, scy + std::sin(ang) * 24.0f},
                                            dist == 0 ? 5.5f : 4.2f, IM_COL32(0, 245, 238, a), 12);
                    }
                    std::string msg = L(cfg.uiLang, u8"GitHub kontrol ediliyor...", u8"Checking GitHub...");
                    ImVec2 ms = fontBody->CalcTextSizeA(22.0f, FLT_MAX, 0.0f, msg.c_str());
                    dl->AddText(fontBody, 22.0f, {sp.x + (innerW - ms.x) * 0.5f, sp.y + 206.0f}, IM_COL32(236, 246, 255, 255), msg.c_str());
                } else if (updSt == UpdateState::UpToDate) {
                    std::string okMsg = relSnap.isOlderRelease
                        ? L(cfg.uiLang, u8"Yüklü Sürüm Daha Yeni!", u8"Installed version is newer!")
                        : L(cfg.uiLang, u8"Sürümünüz Güncel!", u8"You are up to date!");
                    ImVec2 ms = fontTitle->CalcTextSizeA(28.0f, FLT_MAX, 0.0f, okMsg.c_str());
                    dl->AddText(fontTitle, 28.0f, {sp.x + (innerW - ms.x) * 0.5f, sp.y + 84.0f}, IM_COL32(72, 255, 138, 255), okMsg.c_str());

                    std::string s1 = relSnap.isOlderRelease
                        ? L(cfg.uiLang, u8"GitHub'da henüz daha yeni sürüm yok; eski sürüme dönüş engellendi.",
                                        u8"No newer GitHub release yet")
                        : L(cfg.uiLang, u8"config.ini ve tüm API anahtarların güncelleme sırasında korunur.",
                                        u8"Your settings and API keys are kept.");
                    ImVec2 s1s = fontSmall->CalcTextSizeA(17.5f, FLT_MAX, 0.0f, s1.c_str());
                    dl->AddText(fontSmall, 17.5f, {sp.x + (innerW - s1s.x) * 0.5f, sp.y + 132.0f}, IM_COL32(158, 186, 214, 255), s1.c_str());

                    float bw = 280.0f, bh = 48.0f, gap = 24.0f;
                    float by = sp.y + 230.0f;
                    if (relSnap.isOlderRelease) {
                        ImGui::SetCursorScreenPos({sp.x + (innerW - bw) * 0.5f, by});
                        ImGui::PushStyleColor(ImGuiCol_Button,        ImVec4(0.10f, 0.28f, 0.48f, 1.0f));
                        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.14f, 0.38f, 0.64f, 1.0f));
                        if (ImGui::Button(L(cfg.uiLang, u8"[X]  Kontrol Et", u8"[X]  Check").c_str(), {bw, bh})) {
                            net.startJob(NetJobKind::UpdateCheckOnly, cfg);
                        }
                        ImGui::PopStyleColor(2);
                    } else {
                        float bx1 = sp.x + (innerW - (bw * 2 + gap)) * 0.5f;
                        ImGui::SetCursorScreenPos({bx1, by});
                        ImGui::PushStyleColor(ImGuiCol_Button,        ImVec4(0.08f, 0.44f, 0.34f, 1.0f));
                        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.11f, 0.58f, 0.44f, 1.0f));
                        if (ImGui::Button(L(cfg.uiLang, u8"[A]  Yeniden Kur", u8"[A]  Reinstall").c_str(), {bw, bh})) {
                            net.startJob(NetJobKind::UpdateInstall, cfg);
                        }
                        ImGui::PopStyleColor(2);

                        ImGui::SetCursorScreenPos({bx1 + bw + gap, by});
                        ImGui::PushStyleColor(ImGuiCol_Button,        ImVec4(0.10f, 0.28f, 0.48f, 1.0f));
                        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.14f, 0.38f, 0.64f, 1.0f));
                        if (ImGui::Button(L(cfg.uiLang, u8"[X]  Kontrol Et", u8"[X]  Check").c_str(), {bw, bh})) {
                            net.startJob(NetJobKind::UpdateCheckOnly, cfg);
                        }
                        ImGui::PopStyleColor(2);
                    }
                } else if (updSt == UpdateState::UpdateAvailable) {
                    std::string ttl = L(cfg.uiLang, u8"Yeni Güncelleme Hazır: V", u8"New update available!  V") + relSnap.latestVersion;
                    dl->AddText(fontTitle, 26.0f, {sp.x + 28.0f, sp.y + 24.0f}, IM_COL32(72, 255, 138, 255), ttl.c_str());
                    dl->AddLine({sp.x + 24.0f, sp.y + 62.0f}, {sp.x + innerW - 24.0f, sp.y + 62.0f}, IM_COL32(34, 72, 92, 180), 1.0f);

                    std::string notes = relSnap.releaseNotes.empty()
                        ? L(cfg.uiLang, u8"translatenx.ovl ve TranslateNX.nro otomatik olarak indirilecek ve kurulacaktır (config.ini korunur).",
                                        u8"OVL & NRO will be updated automatically.")
                        : relSnap.releaseNotes;
                    dl->AddText(fontSmall, 17.5f, {sp.x + 28.0f, sp.y + 78.0f}, IM_COL32(218, 232, 248, 255),
                                notes.c_str(), nullptr, innerW - 56.0f);

                    float bw = 360.0f, bh = 52.0f;
                    ImGui::SetCursorScreenPos({sp.x + (innerW - bw) * 0.5f, sp.y + stH - 78.0f});
                    ImGui::PushStyleColor(ImGuiCol_Button,        ImVec4(0.08f, 0.56f, 0.34f, 1.0f));
                    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.12f, 0.70f, 0.42f, 1.0f));
                    if (ImGui::Button(L(cfg.uiLang, u8"[A]  Şimdi Güncelle", u8"[A]  Update Now").c_str(), {bw, bh})) {
                        net.startJob(NetJobKind::UpdateInstall, cfg);
                    }
                    ImGui::PopStyleColor(2);
                } else if (updSt == UpdateState::Installing) {
                    const int stg = net.installStage.load(std::memory_order_acquire);
                    const int pct = std::clamp(net.installPct.load(std::memory_order_acquire), 0, 100);
                    std::string sTxt = (stg == 2)
                        ? L(cfg.uiLang, u8"OVL & NRO kuruluyor...", u8"Installing OVL & NRO...")
                        : L(cfg.uiLang, u8"Güncelleme paketi indiriliyor...", u8"Downloading update package...");
                    ImVec2 ss = fontTitle->CalcTextSizeA(24.0f, FLT_MAX, 0.0f, sTxt.c_str());
                    dl->AddText(fontTitle, 24.0f, {sp.x + (innerW - ss.x) * 0.5f, sp.y + 104.0f}, IM_COL32(242, 250, 255, 255), sTxt.c_str());

                    float barX = sp.x + 80.0f, barY = sp.y + 168.0f, barW = innerW - 160.0f, barH = 22.0f;
                    dl->AddRectFilled({barX, barY}, {barX + barW, barY + barH}, IM_COL32(20, 32, 52, 255), 11.0f);
                    dl->AddRect({barX, barY}, {barX + barW, barY + barH}, IM_COL32(0, 215, 228, 220), 11.0f, 0, 1.4f);
                    if (pct > 0) {
                        dl->AddRectFilled({barX, barY}, {barX + std::max(14.0f, barW * (pct / 100.0f)), barY + barH},
                                          IM_COL32(0, 242, 232, 255), 11.0f);
                    }

                    std::string pctStr = std::to_string(pct) + "%";
                    ImVec2 ps = fontTitle->CalcTextSizeA(26.0f, FLT_MAX, 0.0f, pctStr.c_str());
                    dl->AddText(fontTitle, 26.0f, {sp.x + (innerW - ps.x) * 0.5f, sp.y + 214.0f}, IM_COL32(0, 244, 236, 255), pctStr.c_str());

                    std::string warn = L(cfg.uiLang, u8"Lütfen konsolu kapatmayın — config.ini korunuyor.", u8"Do not power off — Your settings and API keys are kept.");
                    ImVec2 ws = fontSmall->CalcTextSizeA(17.0f, FLT_MAX, 0.0f, warn.c_str());
                    dl->AddText(fontSmall, 17.0f, {sp.x + (innerW - ws.x) * 0.5f, sp.y + 276.0f}, IM_COL32(150, 178, 206, 255), warn.c_str());
                } else if (updSt == UpdateState::Installed) {
                    std::string okTxt = L(cfg.uiLang, u8"Güncelleme Tamamlandı!", u8"Update completed!");
                    ImVec2 os = fontTitle->CalcTextSizeA(28.0f, FLT_MAX, 0.0f, okTxt.c_str());
                    dl->AddText(fontTitle, 28.0f, {sp.x + (innerW - os.x) * 0.5f, sp.y + 84.0f}, IM_COL32(72, 255, 138, 255), okTxt.c_str());

                    std::string what;
                    if (instSnap.updatedOvl && instSnap.updatedNro) what = L(cfg.uiLang, u8"Güncellendi: translatenx.ovl + TranslateNX.nro", u8"Updated: translatenx.ovl + TranslateNX.nro");
                    else if (instSnap.updatedOvl)                   what = L(cfg.uiLang, u8"Güncellendi: translatenx.ovl", u8"Updated: translatenx.ovl");
                    else                                            what = L(cfg.uiLang, u8"Güncellendi: TranslateNX.nro", u8"Updated: TranslateNX.nro");
                    ImVec2 ws = fontBody->CalcTextSizeA(20.0f, FLT_MAX, 0.0f, what.c_str());
                    dl->AddText(fontBody, 20.0f, {sp.x + (innerW - ws.x) * 0.5f, sp.y + 142.0f}, IM_COL32(236, 246, 255, 255), what.c_str());

                    float bw = 360.0f, bh = 52.0f;
                    ImGui::SetCursorScreenPos({sp.x + (innerW - bw) * 0.5f, sp.y + 236.0f});
                    ImGui::PushStyleColor(ImGuiCol_Button,        ImVec4(0.08f, 0.48f, 0.68f, 1.0f));
                    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.12f, 0.62f, 0.84f, 1.0f));
                    if (ImGui::Button(L(cfg.uiLang, u8"[A]  Kapat ve Yeniden Aç", u8"[A]  Close & reopen").c_str(), {bw, bh})) {
                        done = true;
                    }
                    ImGui::PopStyleColor(2);
                } else {
                    std::string errT = L(cfg.uiLang, u8"Güncelleme Kontrolü Başarısız", u8"Update Error");
                    ImVec2 es = fontTitle->CalcTextSizeA(25.0f, FLT_MAX, 0.0f, errT.c_str());
                    dl->AddText(fontTitle, 25.0f, {sp.x + (innerW - es.x) * 0.5f, sp.y + 92.0f}, IM_COL32(255, 92, 92, 255), errT.c_str());

                    std::string errM = L(cfg.uiLang, relSnap.errorMsgTR.c_str(), relSnap.errorMsgEN.c_str());
                    if (errM.empty()) errM = L(cfg.uiLang, u8"İnternet bağlantısı veya GitHub erişimi kontrol edin.", u8"Check your internet connection");
                    ImVec2 ms = fontSmall->CalcTextSizeA(18.0f, FLT_MAX, innerW - 100.0f, errM.c_str());
                    dl->AddText(fontSmall, 18.0f, {sp.x + (innerW - ms.x) * 0.5f, sp.y + 148.0f},
                                IM_COL32(255, 198, 200, 255), errM.c_str(), nullptr, innerW - 100.0f);

                    float bw = 280.0f, bh = 48.0f;
                    ImGui::SetCursorScreenPos({sp.x + (innerW - bw) * 0.5f, sp.y + 242.0f});
                    ImGui::PushStyleColor(ImGuiCol_Button,        ImVec4(0.10f, 0.34f, 0.56f, 1.0f));
                    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.14f, 0.46f, 0.72f, 1.0f));
                    if (ImGui::Button(L(cfg.uiLang, u8"[X]  Tekrar Dene", u8"[X]  Retry").c_str(), {bw, bh})) {
                        net.startJob(NetJobKind::UpdateCheckOnly, cfg);
                    }
                    ImGui::PopStyleColor(2);
                }

                ImGui::SetCursorScreenPos({sp.x, sp.y + stH});
                ImGui::Dummy({innerW, 8.0f});
            }
        }
        // ═══════════════════════════════════════════════════════════════════
        // TAB 3: REHBER & YARDIM (OVERLAY StyledHelpView İLE BİREBİR KARTLAR!)
        // ═══════════════════════════════════════════════════════════════════
        else if (tab == 3) {
            {
                const float heroH = 92.0f;
                ImVec2 hp = ImGui::GetCursorScreenPos();
                dl->AddRectFilled(hp, {hp.x + innerW, hp.y + heroH}, IM_COL32(9, 27, 45, 245), 12.0f);
                dl->AddRect(hp, {hp.x + innerW, hp.y + heroH}, IM_COL32(0, 225, 228, 220), 12.0f, 0, 1.4f);
                dl->AddRectFilled({hp.x + 12.0f, hp.y + heroH - 3.0f}, {hp.x + innerW - 12.0f, hp.y + heroH},
                                  IM_COL32(0, 238, 232, 255), 1.5f);

                if (logoTex) {
                    dl->AddImage((ImTextureID)logoTex, {hp.x + 16.0f, hp.y + 12.0f}, {hp.x + 84.0f, hp.y + 80.0f});
                }
                const char* brand = "TranslateNX";
                dl->AddText(fontTitle, 28.0f, {hp.x + 98.0f, hp.y + 16.0f}, IM_COL32(250, 253, 255, 255), brand);
                ImVec2 bsz = fontTitle->CalcTextSizeA(28.0f, FLT_MAX, 0.0f, brand);

                const char* vtag = "v" TNX_VERSION;
                ImVec2 vsz = fontSmall->CalcTextSizeA(15.5f, FLT_MAX, 0.0f, vtag);
                float vbx = hp.x + 110.0f + bsz.x, vby = hp.y + 20.0f;
                dl->AddRectFilled({vbx, vby}, {vbx + vsz.x + 18.0f, vby + 23.0f}, IM_COL32(6, 52, 68, 245), 11.5f);
                dl->AddRect({vbx, vby}, {vbx + vsz.x + 18.0f, vby + 23.0f}, IM_COL32(0, 235, 228, 220), 11.5f, 0, 1.2f);
                dl->AddText(fontSmall, 15.5f, {vbx + 9.0f, vby + (23.0f - vsz.y) * 0.5f}, IM_COL32(0, 245, 236, 255), vtag);

                std::string tagline = L(cfg.uiLang,
                    u8"Nintendo Switch Oyun İçi Anlık & Canlı Çeviri",
                    u8"Nintendo Switch In-Game Instant & Live Translator");
                dl->AddText(fontSmall, 17.0f, {hp.x + 98.0f, hp.y + 52.0f}, IM_COL32(150, 214, 230, 255), tagline.c_str());

                DrawSertAySignature(dl, fontSmall, fontBody, hp.x + innerW - 92.0f, hp.y + 34.0f, now);
                ImGui::Dummy({innerW, heroH + 14.0f});
            }

            auto cards = BuildHelpCards(cfg.uiLang, formatHotkeyDisplay(cfg.quickHotkey, cfg.uiLang));
            const float textWrapW = innerW - 58.0f;

            for (const auto& card : cards) {
                float bulletsH = 0.0f;
                std::vector<float> bHeights;
                bHeights.reserve(card.bullets.size());
                for (const auto& b : card.bullets) {
                    ImVec2 sz = fontSmall->CalcTextSizeA(18.0f, FLT_MAX, textWrapW, b.c_str());
                    float h = std::max(22.0f, sz.y);
                    bHeights.push_back(h);
                    bulletsH += h + 9.0f;
                }
                const float hdrH  = 42.0f;
                const float cardH = hdrH + 12.0f + bulletsH + 6.0f;
                ImVec2 cp = ImGui::GetCursorScreenPos();

                dl->AddRectFilled(cp, {cp.x + innerW, cp.y + cardH}, IM_COL32(13, 20, 35, 240), 12.0f);
                dl->AddRect(cp, {cp.x + innerW, cp.y + cardH}, IM_COL32(34, 54, 84, 185), 12.0f, 0, 1.0f);
                dl->AddRectFilled({cp.x, cp.y + 8.0f}, {cp.x + 4.5f, cp.y + cardH - 8.0f}, card.accentCol, 2.5f);

                DrawHelpCardIcon(dl, card.icon, {cp.x + 26.0f, cp.y + 22.0f}, card.accentCol);
                dl->AddText(fontBody, 20.5f, {cp.x + 46.0f, cp.y + 11.0f}, card.accentCol, card.title.c_str());
                dl->AddLine({cp.x + 16.0f, cp.y + hdrH}, {cp.x + innerW - 16.0f, cp.y + hdrH}, IM_COL32(32, 52, 82, 160), 1.0f);

                float ty = cp.y + hdrH + 12.0f;
                for (size_t i = 0; i < card.bullets.size(); ++i) {
                    dl->AddRectFilled({cp.x + 20.0f, ty + 7.0f}, {cp.x + 25.0f, ty + 12.0f}, card.accentCol, 1.5f);
                    dl->AddText(fontSmall, 18.0f, {cp.x + 36.0f, ty}, IM_COL32(228, 238, 250, 255),
                                card.bullets[i].c_str(), nullptr, textWrapW);
                    ty += bHeights[i] + 9.0f;
                }

                ImGui::Dummy({innerW, cardH + 12.0f});
            }
        }
        // ═══════════════════════════════════════════════════════════════════
        // TAB 4: İLETİŞİM & DESTEK (OVERLAY QR + 4 SOSYAL ROZET TASARIMI!)
        // ═══════════════════════════════════════════════════════════════════
        else if (tab == 4) {
            const float cardH = 540.0f;
            ImVec2 cp = ImGui::GetCursorScreenPos();

            dl->AddRectFilled(cp, {cp.x + innerW, cp.y + cardH}, IM_COL32(12, 20, 36, 245), 14.0f);
            dl->AddRect(cp, {cp.x + innerW, cp.y + cardH}, IM_COL32(34, 68, 102, 200), 14.0f, 0, 1.2f);

            std::string cTitle = L(cfg.uiLang, u8"Geliştiriciye Ulaş & Destek Ol", u8"Contact & Support");
            ImVec2 cts = fontTitle->CalcTextSizeA(26.0f, FLT_MAX, 0.0f, cTitle.c_str());
            dl->AddText(fontTitle, 26.0f, {cp.x + (innerW - cts.x) * 0.5f, cp.y + 24.0f}, IM_COL32(0, 244, 236, 255), cTitle.c_str());

            std::string cSub = L(cfg.uiLang,
                u8"Sorun bildirimi, öneri veya tüm bağlantılar için QR kodu okutabilir ya da sosyal hesaplardan ulaşabilirsin.",
                u8"Scan the QR code for all links");
            const float cPx = fitPx(fontSmall, 17.0f, innerW - 40.0f, cSub);
            ImVec2 css = fontSmall->CalcTextSizeA(cPx, FLT_MAX, 0.0f, cSub.c_str());
            dl->AddText(fontSmall, cPx, {cp.x + (innerW - css.x) * 0.5f, cp.y + 60.0f}, IM_COL32(158, 182, 212, 255), cSub.c_str());

            const float stageY = cp.y + 114.0f;
            const float qrSize = 224.0f;
            const float qrX    = cp.x + (innerW - qrSize) * 0.5f;
            const float qrY    = stageY + 14.0f;

            if (qrTex) {
                dl->AddRectFilled({qrX - 14.0f, qrY - 14.0f}, {qrX + qrSize + 14.0f, qrY + qrSize + 14.0f},
                                  IM_COL32(255, 255, 255, 255), 14.0f);
                dl->AddRect({qrX - 16.0f, qrY - 16.0f}, {qrX + qrSize + 16.0f, qrY + qrSize + 16.0f},
                            IM_COL32(0, 232, 228, 195), 16.0f, 0, 2.0f);
                ImGui::SetCursorScreenPos({qrX, qrY});
                ImGui::Image((ImTextureID)qrTex, {qrSize, qrSize});

                std::string qrCap = "linktr.ee/sertay";
                ImVec2 qcs = fontSmall->CalcTextSizeA(17.0f, FLT_MAX, 0.0f, qrCap.c_str());
                dl->AddText(fontSmall, 17.0f, {qrX + (qrSize - qcs.x) * 0.5f, qrY + qrSize + 24.0f},
                            IM_COL32(95, 245, 210, 255), qrCap.c_str());
            }

            auto drawSocialCard = [&](float x, float y, float w, float h, SocialBrand brand,
                                      const char* platform, const char* handle, ImU32 accent) {
                dl->AddRectFilled({x, y}, {x + w, y + h}, IM_COL32(16, 25, 44, 245), 12.0f);
                dl->AddRect({x, y}, {x + w, y + h}, IM_COL32(42, 66, 102, 185), 12.0f, 0, 1.1f);
                dl->AddRectFilled({x, y + 10.0f}, {x + 4.0f, y + h - 10.0f}, accent, 2.0f);

                DrawSocialBrandIcon(dl, brand, {x + 18.0f, y + (h - 42.0f) * 0.5f}, 42.0f);
                dl->AddText(fontSmall, 15.5f, {x + 74.0f, y + 18.0f}, IM_COL32(142, 166, 198, 255), platform);
                dl->AddText(fontBody, 21.0f, {x + 74.0f, y + 40.0f}, IM_COL32(248, 252, 255, 255), handle);
            };

            const float scW = 286.0f, scH = 88.0f;
            const float leftX  = qrX - scW - 38.0f;
            const float rightX = qrX + qrSize + 38.0f;
            const float topRowY = qrY + 12.0f;
            const float botRowY = qrY + qrSize - scH - 12.0f;

            drawSocialCard(leftX,  topRowY, scW, scH, SocialBrand::Instagram, "Instagram", "@cilsertay",      IM_COL32(242, 72, 148, 255));
            drawSocialCard(leftX,  botRowY, scW, scH, SocialBrand::Discord,   "Discord",   "sertay",          IM_COL32(98, 114, 248, 255));
            drawSocialCard(rightX, topRowY, scW, scH, SocialBrand::YouTube,   "YouTube",   "@SertAy",         IM_COL32(236, 46, 54, 255));
            drawSocialCard(rightX, botRowY, scW, scH, SocialBrand::TikTok,    "TikTok",    "@cilsertay", IM_COL32(0, 240, 232, 255));

            const float pillY = cp.y + cardH - 96.0f;
            std::string ghTxt = "GitHub:  github.com/sertay1/TranslateNX";
            ImVec2 gsz = fontSmall->CalcTextSizeA(17.0f, FLT_MAX, 0.0f, ghTxt.c_str());
            float gw = gsz.x + 34.0f, gh = 34.0f;
            float gx = cp.x + (innerW - gw) * 0.5f;
            dl->AddRectFilled({gx, pillY}, {gx + gw, pillY + gh}, IM_COL32(10, 34, 58, 235), 17.0f);
            dl->AddRect({gx, pillY}, {gx + gw, pillY + gh}, IM_COL32(0, 205, 225, 185), 17.0f, 0, 1.2f);
            dl->AddText(fontSmall, 17.0f, {gx + 17.0f, pillY + (gh - gsz.y) * 0.5f}, IM_COL32(142, 234, 252, 255), ghTxt.c_str());

            DrawSertAySignature(dl, fontSmall, fontBody, cp.x + innerW * 0.5f, cp.y + cardH - 44.0f, now);
            ImGui::SetCursorScreenPos({cp.x, cp.y + cardH});
            ImGui::Dummy({innerW, 8.0f});
        }

        // Akıcı 60 FPS Lerp Kaydırma Uygulaması (sekme değişiminde 2 kare boyunca 0'a sabitler!)
        {
            const float maxScr = ImGui::GetScrollMaxY();
            if (resetScrollFrames > 0) {
                smoothScrollY = 0.0f;
                targetScrollY = 0.0f;
                ImGui::SetScrollY(0.0f);
                resetScrollFrames--;
            } else {
                if (followFocusScroll && focusedItemRelY >= 0.0f) {
                    float ideal = focusedItemRelY - bodyH * 0.42f + focusedItemH * 0.5f;
                    targetScrollY = std::clamp(ideal, 0.0f, maxScr);
                } else {
                    targetScrollY = std::clamp(targetScrollY, 0.0f, maxScr);
                }
                if (touchDragging) {
                    smoothScrollY = std::clamp(smoothScrollY, 0.0f, maxScr);
                    targetScrollY = smoothScrollY;
                } else {
                    const float diff = targetScrollY - smoothScrollY;
                    if (std::fabs(diff) < 0.35f) {
                        smoothScrollY = targetScrollY;
                        followFocusScroll = false;
                    } else {
                        smoothScrollY += diff * 0.16f;
                    }
                }
                ImGui::SetScrollY(smoothScrollY);
            }
        }

        ImGui::EndChild();

        // ─── MODERN ALT BAR (SWITCH TUŞ ROZETLERİ) ─────────────────────────
        {
            rdl->AddRectFilled({0, CTH}, {W, H}, IM_COL32(7, 10, 18, 255));
            rdl->AddLine({0, CTH}, {W, CTH}, IM_COL32(26, 56, 86, 200), 1.5f);

            std::string leftHint = "TranslateNX V" TNX_VERSION;
            ImVec2 lhs = fontSmall->CalcTextSizeA(15.5f, FLT_MAX, 0.0f, leftHint.c_str());
            rdl->AddText(fontSmall, 15.5f, {20.0f, CTH + (FTH - lhs.y) * 0.5f}, IM_COL32(92, 118, 148, 255), leftHint.c_str());

            struct FootHint { const char* key; std::string desc; };
            std::vector<FootHint> hints;
            if (tab == 0) {
                hints = {
                    {"A",   L(cfg.uiLang, u8"Düzenle / Aç", u8"Edit")},
                    {"X",   L(cfg.uiLang, u8"Test Et",      u8"Test")},
                    {"Y",   L(cfg.uiLang, u8"Sıfırla",      u8"Reset")},
                    {"L/R", L(cfg.uiLang, u8"Sekme",        u8"Tab")},
                    {"+",   L(cfg.uiLang, u8"Çıkış",        u8"Exit")}
                };
            } else if (tab == 1) {
                hints = {
                    {"A",   L(cfg.uiLang, u8"Seç / Aç", u8"Select")},
                    {"</>", L(cfg.uiLang, u8"Değiştir", u8"Change")},
                    {"L/R", L(cfg.uiLang, u8"Sekme",    u8"Tab")},
                    {"+",   L(cfg.uiLang, u8"Çıkış",    u8"Exit")}
                };
            } else if (tab == 2) {
                hints = {
                    {"A",   L(cfg.uiLang, u8"Güncelle / Kur", u8"Update")},
                    {"X",   L(cfg.uiLang, u8"Kontrol Et",     u8"Check")},
                    {"L/R", L(cfg.uiLang, u8"Sekme",          u8"Tab")},
                    {"+",   L(cfg.uiLang, u8"Çıkış",          u8"Exit")}
                };
            } else {
                hints = {
                    {"L/R", L(cfg.uiLang, u8"Sekme", u8"Tab")},
                    {"+",   L(cfg.uiLang, u8"Çıkış", u8"Exit")}
                };
                if (tab == 3) {
                    hints.insert(hints.begin(), {"^/v", L(cfg.uiLang, u8"Kaydır", u8"Scroll")});
                }
            }

            float rx = W - 22.0f;
            for (int i = static_cast<int>(hints.size()) - 1; i >= 0; --i) {
                ImVec2 dsz = fontSmall->CalcTextSizeA(16.0f, FLT_MAX, 0.0f, hints[i].desc.c_str());
                ImVec2 ksz = fontSmall->CalcTextSizeA(14.5f, FLT_MAX, 0.0f, hints[i].key);
                float kw = std::max(24.0f, ksz.x + 14.0f);
                float kh = 24.0f;

                rx -= dsz.x;
                rdl->AddText(fontSmall, 16.0f, {rx, CTH + (FTH - dsz.y) * 0.5f}, IM_COL32(162, 182, 206, 255), hints[i].desc.c_str());
                rx -= (kw + 8.0f);
                float ky = CTH + (FTH - kh) * 0.5f;
                rdl->AddRectFilled({rx, ky}, {rx + kw, ky + kh}, IM_COL32(22, 36, 58, 255), 12.0f);
                rdl->AddRect({rx, ky}, {rx + kw, ky + kh}, IM_COL32(0, 210, 220, 175), 12.0f, 0, 1.1f);
                rdl->AddText(fontSmall, 14.5f, {rx + (kw - ksz.x) * 0.5f, ky + (kh - ksz.y) * 0.5f},
                             IM_COL32(236, 248, 255, 255), hints[i].key);
                rx -= 22.0f;
            }
        }

        ImGui::End();

        btn_a_pressed = false;
        btn_b_pressed = false;
        btn_x_pressed = false;
        btn_y_pressed = false;
        btn_lr_dir = 0;

        if (!g_configSaveQueue.empty() && SDL_GetTicks() >= g_configSaveTime) {
            auto pair = g_configSaveQueue.front();
            g_configSaveQueue.pop();
            UpdateConfigKey(pair.first.c_str(), pair.second);
            if (!g_configSaveQueue.empty()) g_configSaveTime = SDL_GetTicks() + 50;
        }

        ImGui::Render();
        SDL_SetRenderDrawColor(ren, 7, 11, 21, 255);
        SDL_RenderClear(ren);
        ImGui_ImplSDLRenderer2_RenderDrawData(ImGui::GetDrawData(), ren);
        SDL_RenderPresent(ren);
    }

    if (!g_configSaveQueue.empty()) {
        std::vector<std::pair<std::string, std::string>> pending;
        while (!g_configSaveQueue.empty()) {
            pending.push_back(std::move(g_configSaveQueue.front()));
            g_configSaveQueue.pop();
        }
        UpdateConfigKeys(pending);
    }

    net.stopWorker();
    WebServer::Stop();
    if (dynQrTex) SDL_DestroyTexture(dynQrTex);
    if (logoTex)  SDL_DestroyTexture(logoTex);
    if (qrTex)    SDL_DestroyTexture(qrTex);
    ImGui_ImplSDLRenderer2_Shutdown();
    ImGui_ImplSDL2_Shutdown();
    ImGui::DestroyContext();
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    SDL_Quit();
    HttpClient::cleanup();
    nifmExit();
    socketExit();
    plExit();
    return 0;
}
