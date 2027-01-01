#pragma once
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>
#include <zlib.h>
#ifdef __SWITCH__
#include <switch.h>
#endif

// Arayüz dilleri. Kaynak metin İngilizcedir ve anahtar olarak kullanılır; Türkçesi kodun içindedir.
// Diğer diller i18n/*.txt dosyalarından tools/build_i18n.py ile i18n_data.cpp'ye sıkıştırılıp gömülür;
// bellekte yalnızca seçili dil açılır. Karşılığı olmayan metin İngilizce görünür.
namespace I18n {

struct Language {
    const char* code;
    const char* name;   // kendi dilindeki adı
};

inline constexpr Language kLanguages[] = {
    {"TR", "Türkçe"}, {"EN", "English"}, {"AZ", "Azərbaycanca"}, {"ID", "Bahasa Indonesia"}, {"MS", "Bahasa Melayu"},
    {"CA", "Català"}, {"CS", "Čeština"}, {"DA", "Dansk"}, {"DE", "Deutsch"}, {"ET", "Eesti"},
    {"ES", "Español"}, {"TL", "Filipino"}, {"FR", "Français"}, {"HR", "Hrvatski"}, {"IT", "Italiano"},
    {"LV", "Latviešu"}, {"LT", "Lietuvių"}, {"HU", "Magyar"}, {"NL", "Nederlands"}, {"NO", "Norsk"},
    {"PL", "Polski"}, {"PT", "Português"}, {"RO", "Română"}, {"SK", "Slovenčina"}, {"SL", "Slovenščina"},
    {"FI", "Suomi"}, {"SV", "Svenska"}, {"VI", "Tiếng Việt"}, {"EL", "Ελληνικά"}, {"BG", "Български"},
    {"RU", "Русский"}, {"SR", "Српски"}, {"UK", "Українська"}, {"AR", "العربية"},
    {"FA", "فارسی"}, {"HI", "हिन्दी"}, {"TH", "ไทย"}, {"JA", "日本語"}, {"KO", "한국어"},
    {"ZH", "简体中文"}, {"ZH-TW", "繁體中文"},
};

inline constexpr const char* kTargets[] = {
    "AF", "SQ", "AM", "AR", "HY", "AZ", "EU", "BE", "BN", "BS", "BG", "CA", "CEB", "NY", "ZH", "CO", "HR", "CS", "DA", "NL",
    "EN", "EO", "ET", "TL", "FI", "FR", "FY", "GL", "KA", "DE", "EL", "GU", "HT", "HA", "HAW", "IW", "HI", "HMN", "HU", "IS",
    "IG", "ID", "GA", "IT", "JA", "JW", "KN", "KK", "KM", "KO", "KY", "LO", "LA", "LV", "LT", "LB", "MK", "MG", "MS", "ML",
    "MT", "MI", "MR", "MN", "MY", "NE", "NO", "PS", "FA", "PL", "PT", "PA", "RO", "RU", "SM", "GD", "SR", "ST", "SN", "SD",
    "SI", "SK", "SL", "SO", "ES", "SU", "SW", "SV", "TG", "TA", "TE", "TH", "TR", "UK", "UR", "UZ", "VI", "CY", "XH", "YI",
    "YO", "ZU",
};

inline bool isSupported(const std::string& code) {
    for (const auto& l : kLanguages) if (code == l.code) return true;
    return false;
}

inline bool isTargetLanguage(const std::string& code) {
    for (const char* t : kTargets) if (code == t) return true;
    return false;
}

inline std::string nativeName(const std::string& code) {
    for (const auto& l : kLanguages) if (code == l.code) return l.name;
    return code;
}

// Arayüz diline karşılık gelen çeviri hedefi
inline std::string targetFor(const std::string& code) {
    return code.rfind("ZH", 0) == 0 ? "ZH" : code;
}

inline std::string systemLanguage() {
#ifdef __SWITCH__
    u64 raw = 0;
    if (R_SUCCEEDED(setInitialize())) {
        if (R_FAILED(setGetSystemLanguage(&raw))) raw = 0;
        setExit();
    }
    char buf[9] = {0};
    std::memcpy(buf, &raw, 8);
    std::string s(buf);
    if (s == "zh-Hant" || s == "zh-TW") return "ZH-TW";
    s = s.substr(0, 2);
    for (char& c : s) if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 32);
    if (isSupported(s)) return s;
#endif
    return "EN";
}

// ── i18n_data.cpp (üretilir) ──
struct Blob {
    const char*          code;
    const unsigned char* data;
    unsigned             packed;
    unsigned             size;
};
extern const uint32_t kHashes[];   // İngilizce metinlerin sıralı karmaları; dil metinleri de aynı sıradadır
extern const unsigned kHashCount;
extern const Blob     kBlobs[];
extern const unsigned kBlobCount;

inline uint32_t hashText(const char* s, size_t n) {
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < n; ++i) { h ^= static_cast<unsigned char>(s[i]); h *= 16777619u; }
    return h;
}

namespace detail {
inline std::mutex            g_mtx;
inline std::string           g_code;
inline std::vector<char>     g_text;
inline std::vector<uint32_t> g_pos;

inline bool ensureLoaded(const std::string& code) {
    if (g_code == code) return !g_pos.empty();
    g_code = code;
    g_text.clear(); g_text.shrink_to_fit();
    g_pos.clear();  g_pos.shrink_to_fit();
    for (unsigned i = 0; i < kBlobCount; ++i) {
        const Blob& b = kBlobs[i];
        if (code != b.code) continue;
        g_text.resize(b.size);
        uLongf n = b.size;
        if (uncompress(reinterpret_cast<Bytef*>(g_text.data()), &n, b.data, b.packed) != Z_OK || n != b.size) {
            g_text.clear();
            return false;
        }
        g_pos.reserve(kHashCount);
        for (uint32_t p = 0; p < b.size && g_pos.size() < kHashCount; p += static_cast<uint32_t>(std::strlen(&g_text[p])) + 1) {
            g_pos.push_back(p);
        }
        if (g_pos.size() != kHashCount) g_pos.clear();
        break;
    }
    return !g_pos.empty();
}

inline bool find(const std::string& en, std::string& out) {
    const uint32_t h = hashText(en.data(), en.size());
    unsigned lo = 0, hi = kHashCount;
    while (lo < hi) {
        const unsigned mid = (lo + hi) / 2;
        if (kHashes[mid] < h) lo = mid + 1; else hi = mid;
    }
    if (lo >= kHashCount || kHashes[lo] != h) return false;
    const char* t = &g_text[g_pos[lo]];
    if (!*t) return false;
    out = t;
    return true;
}

inline bool resolve(const std::string& en, std::string& out, int depth);

inline bool splitAt(const std::string& en, const char* sep, std::string& out, int depth, bool& found) {
    const size_t p = en.find(sep);
    found = p != std::string::npos;
    if (!found) return false;
    const std::string a = en.substr(0, p), b = en.substr(p + std::strlen(sep));
    std::string ta, tb;
    const bool oa = resolve(a, ta, depth + 1), ob = resolve(b, tb, depth + 1);
    if (!oa && !ob) return false;
    out = (oa ? ta : a) + sep + (ob ? tb : b);
    return true;
}

// Tam karşılığı yoksa birleşik metnin parçaları ayrı ayrı çevrilir:
// "Google Vision: Could not connect — time out", "[A] Save   [B] Cancel", "Target: "
// (tools/build_i18n.py içindeki missing() aynı kuralı denetler)
inline bool resolve(const std::string& en, std::string& out, int depth = 0) {
    if (en.empty() || depth > 8) return false;
    if (find(en, out)) return true;

    bool found = false;
    for (const char* sep : {"   ", "  |  ", "  ", " — ", " • ", " · ", ": "}) {
        const bool ok = splitAt(en, sep, out, depth, found);
        if (found) return ok;
    }
    if (en.back() == ')') {
        const size_t p = en.rfind(" (");
        std::string head;
        if (p != std::string::npos && p > 0 && resolve(en.substr(0, p), head, depth + 1)) {
            out = head + en.substr(p);
            return true;
        }
    }
    // Baştaki / sondaki simge, sayı, [tuş] ve noktalama
    auto alpha = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); };
    size_t b = 0, e = en.size();
    while (b < e && !alpha(en[b])) {
        const size_t q = en[b] == '[' ? en.find(']', b) : b;
        if (q == std::string::npos) return false;
        b = q + 1;
    }
    std::string core;
    if (b > 0 && b < e && find(en.substr(b), core)) { out = en.substr(0, b) + core; return true; }
    while (e > b && !alpha(en[e - 1])) {
        const size_t q = en[e - 1] == ']' ? en.rfind('[', e - 1) : e - 1;
        if (q == std::string::npos || q < b) return false;
        e = q;
    }
    if (b < e && (b > 0 || e < en.size()) && find(en.substr(b, e - b), core)) {
        out = en.substr(0, b) + core + en.substr(e);
        return true;
    }
    return splitAt(en, " / ", out, depth, found);
}
} // namespace detail

inline std::string text(const std::string& code, const std::string& en) {
    if (code == "EN") return en;
    std::lock_guard<std::mutex> lk(detail::g_mtx);
    std::string out;
    return (detail::ensureLoaded(code) && detail::resolve(en, out)) ? out : en;
}

// "{0}" yer tutucusunu doldurur
inline std::string fill(std::string s, const std::string& arg) {
    for (size_t p = s.find("{0}"); p != std::string::npos; p = s.find("{0}", p + arg.size())) s.replace(p, 3, arg);
    return s;
}

} // namespace I18n
