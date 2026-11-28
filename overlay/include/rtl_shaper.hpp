#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include <algorithm>

// Arapça/Farsça/Urduca harf birleştirme (Contextual Shaping) + İbranice/Arapça Sağdan-Sola (RTL) Görsel Sıralama
// LTR dillerde (Türkçe, İngilizce, Japonca, Hintçe, Tayca vb.) 0 kopya ile doğrudan orijinal metni döndürür.
namespace RtlShaper {

struct ArabicForm {
    uint16_t cp;
    uint16_t iso;
    uint16_t fin;
    uint16_t ini; // 0 = sola bağlanmaz (sağdan bağlanan harfler: ا د ذ ر ز و ...)
    uint16_t med;
};

static constexpr ArabicForm kArabicForms[] = {
    {0x0621, 0xFE80, 0xFE80, 0,      0     }, // ء
    {0x0622, 0xFE81, 0xFE82, 0,      0     }, // آ
    {0x0623, 0xFE83, 0xFE84, 0,      0     }, // أ
    {0x0624, 0xFE85, 0xFE86, 0,      0     }, // ؤ
    {0x0625, 0xFE87, 0xFE88, 0,      0     }, // إ
    {0x0626, 0xFE89, 0xFE8A, 0xFE8B, 0xFE8C}, // ئ
    {0x0627, 0xFE8D, 0xFE8E, 0,      0     }, // ا
    {0x0628, 0xFE8F, 0xFE90, 0xFE91, 0xFE92}, // ب
    {0x0629, 0xFE93, 0xFE94, 0,      0     }, // ة
    {0x062A, 0xFE95, 0xFE96, 0xFE97, 0xFE98}, // ت
    {0x062B, 0xFE99, 0xFE9A, 0xFE9B, 0xFE9C}, // ث
    {0x062C, 0xFE9D, 0xFE9E, 0xFE9F, 0xFEA0}, // ج
    {0x062D, 0xFEA1, 0xFEA2, 0xFEA3, 0xFEA4}, // ح
    {0x062E, 0xFEA5, 0xFEA6, 0xFEA7, 0xFEA8}, // خ
    {0x062F, 0xFEA9, 0xFEAA, 0,      0     }, // د
    {0x0630, 0xFEAB, 0xFEAC, 0,      0     }, // ذ
    {0x0631, 0xFEAD, 0xFEAE, 0,      0     }, // ر
    {0x0632, 0xFEAF, 0xFEB0, 0,      0     }, // ز
    {0x0633, 0xFEB1, 0xFEB2, 0xFEB3, 0xFEB4}, // س
    {0x0634, 0xFEB5, 0xFEB6, 0xFEB7, 0xFEB8}, // ش
    {0x0635, 0xFEB9, 0xFEBA, 0xFEBB, 0xFEBC}, // ص
    {0x0636, 0xFEBD, 0xFEBE, 0xFEBF, 0xFEC0}, // ض
    {0x0637, 0xFEC1, 0xFEC2, 0xFEC3, 0xFEC4}, // ط
    {0x0638, 0xFEC5, 0xFEC6, 0xFEC7, 0xFEC8}, // ظ
    {0x0639, 0xFEC9, 0xFECA, 0xFECB, 0xFECC}, // ع
    {0x063A, 0xFECD, 0xFECE, 0xFECF, 0xFED0}, // غ
    {0x0640, 0x0640, 0x0640, 0x0640, 0x0640}, // ـ (tatweel)
    {0x0641, 0xFED1, 0xFED2, 0xFED3, 0xFED4}, // ف
    {0x0642, 0xFED5, 0xFED6, 0xFED7, 0xFED8}, // ق
    {0x0643, 0xFED9, 0xFEDA, 0xFEDB, 0xFEDC}, // ك
    {0x0644, 0xFEDD, 0xFEDE, 0xFEDF, 0xFEE0}, // ل
    {0x0645, 0xFEE1, 0xFEE2, 0xFEE3, 0xFEE4}, // م
    {0x0646, 0xFEE5, 0xFEE6, 0xFEE7, 0xFEE8}, // ن
    {0x0647, 0xFEE9, 0xFEEA, 0xFEEB, 0xFEEC}, // ه
    {0x0648, 0xFEED, 0xFEEE, 0,      0     }, // و
    {0x0649, 0xFEEF, 0xFEF0, 0,      0     }, // ى
    {0x064A, 0xFEF1, 0xFEF2, 0xFEF3, 0xFEF4}, // ي
    // Farsça / Urduca / Peştuca ek harfler
    {0x067E, 0xFB56, 0xFB57, 0xFB58, 0xFB59}, // پ
    {0x0686, 0xFB7A, 0xFB7B, 0xFB7C, 0xFB7D}, // چ
    {0x0698, 0xFB8A, 0xFB8B, 0,      0     }, // ژ
    {0x06A9, 0xFB8E, 0xFB8F, 0xFB90, 0xFB91}, // ک
    {0x06AF, 0xFB92, 0xFB93, 0xFB94, 0xFB95}, // گ
    {0x06CC, 0xFBFC, 0xFBFD, 0xFBFE, 0xFBFF}, // ی
    {0x06D2, 0xFBAE, 0xFBAF, 0,      0     }, // ے
};

inline const ArabicForm* findArabicForm(uint32_t cp) {
    if (cp < 0x0621 || cp > 0x06D2) return nullptr;
    for (const auto& f : kArabicForms) {
        if (f.cp == cp) return &f;
    }
    return nullptr;
}

inline bool isArabicDiacritic(uint32_t cp) {
    return (cp >= 0x064B && cp <= 0x065F) || cp == 0x0670;
}

inline bool isRtlCodepoint(uint32_t cp) {
    return (cp >= 0x0590 && cp <= 0x05FF) || // İbranice / Yidiş
           (cp >= 0x0600 && cp <= 0x06FF) || // Arapça / Farsça / Urduca
           (cp >= 0x0750 && cp <= 0x077F) || // Arapça Ek
           (cp >= 0xFB50 && cp <= 0xFDFF) || // Arapça Form-A
           (cp >= 0xFE70 && cp <= 0xFEFF);   // Arapça Form-B
}

inline bool isLtrStrong(uint32_t cp) {
    return (cp >= 'A' && cp <= 'Z') || (cp >= 'a' && cp <= 'z') || (cp >= '0' && cp <= '9');
}

inline void decodeUtf8(const std::string& s, std::vector<uint32_t>& out) {
    out.clear();
    out.reserve(s.size());
    size_t i = 0;
    const size_t n = s.size();
    while (i < n) {
        uint8_t c = static_cast<uint8_t>(s[i]);
        if (c < 0x80) {
            out.push_back(c);
            i += 1;
        } else if ((c & 0xE0) == 0xC0 && i + 1 < n) {
            out.push_back(((c & 0x1F) << 6) | (static_cast<uint8_t>(s[i + 1]) & 0x3F));
            i += 2;
        } else if ((c & 0xF0) == 0xE0 && i + 2 < n) {
            out.push_back(((c & 0x0F) << 12) |
                          ((static_cast<uint8_t>(s[i + 1]) & 0x3F) << 6) |
                          (static_cast<uint8_t>(s[i + 2]) & 0x3F));
            i += 3;
        } else if ((c & 0xF8) == 0xF0 && i + 3 < n) {
            out.push_back(((c & 0x07) << 18) |
                          ((static_cast<uint8_t>(s[i + 1]) & 0x3F) << 12) |
                          ((static_cast<uint8_t>(s[i + 2]) & 0x3F) << 6) |
                          (static_cast<uint8_t>(s[i + 3]) & 0x3F));
            i += 4;
        } else {
            i += 1;
        }
    }
}

inline void appendUtf8(std::string& out, uint32_t cp) {
    if (cp < 0x80) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

inline uint32_t mirrorBracket(uint32_t cp) {
    switch (cp) {
        case '(': return ')'; case ')': return '(';
        case '[': return ']'; case ']': return '[';
        case '{': return '}'; case '}': return '{';
        case '<': return '>'; case '>': return '<';
        default: return cp;
    }
}

inline std::string shapeLineForDisplay(const std::string& line) {
    // Hızlı tarama: saf ASCII veya RTL harfi içermeyen dillerde 0 işlem!
    bool maybeRtl = false;
    for (size_t i = 0; i < line.size(); ++i) {
        uint8_t c = static_cast<uint8_t>(line[i]);
        if (c == 0xD6 || c == 0xD7 || c == 0xD8 || c == 0xD9 || c == 0xDA || c == 0xDB || c == 0xDC || c == 0xDD || c == 0xEF) {
            maybeRtl = true;
            break;
        }
    }
    if (!maybeRtl) return line;

    std::vector<uint32_t> cps;
    decodeUtf8(line, cps);
    bool hasRtl = false;
    for (uint32_t cp : cps) {
        if (isRtlCodepoint(cp)) { hasRtl = true; break; }
    }
    if (!hasRtl) return line;

    // 1) Arapça hareke temizleme + harf bağlama (Contextual Shaping + لا ligatürleri)
    std::vector<uint32_t> clean;
    clean.reserve(cps.size());
    for (uint32_t cp : cps) {
        if (!isArabicDiacritic(cp)) clean.push_back(cp);
    }

    std::vector<uint32_t> shaped;
    shaped.reserve(clean.size());
    for (size_t i = 0; i < clean.size(); ++i) {
        const uint32_t cur = clean[i];
        const ArabicForm* fCur = findArabicForm(cur);
        if (!fCur) {
            shaped.push_back(mirrorBracket(cur));
            continue;
        }
        const ArabicForm* fPrev = (i > 0) ? findArabicForm(clean[i - 1]) : nullptr;
        const bool joinPrev = (fPrev && fPrev->ini != 0);

        // ل + ا/أ/إ/آ (Lam-Alef) ligatürü
        if (cur == 0x0644 && i + 1 < clean.size()) {
            uint32_t nxt = clean[i + 1];
            uint16_t ligIso = 0, ligFin = 0;
            if (nxt == 0x0622)      { ligIso = 0xFEF5; ligFin = 0xFEF6; }
            else if (nxt == 0x0623) { ligIso = 0xFEF7; ligFin = 0xFEF8; }
            else if (nxt == 0x0625) { ligIso = 0xFEF9; ligFin = 0xFEFA; }
            else if (nxt == 0x0627) { ligIso = 0xFEFB; ligFin = 0xFEFC; }
            if (ligIso != 0) {
                shaped.push_back(joinPrev ? ligFin : ligIso);
                ++i;
                continue;
            }
        }

        const ArabicForm* fNext = (i + 1 < clean.size()) ? findArabicForm(clean[i + 1]) : nullptr;
        const bool joinNext = (fCur->ini != 0 && fNext != nullptr);

        if (joinPrev && joinNext && fCur->med) shaped.push_back(fCur->med);
        else if (joinPrev && fCur->fin)        shaped.push_back(fCur->fin);
        else if (joinNext && fCur->ini)        shaped.push_back(fCur->ini);
        else                                   shaped.push_back(fCur->iso);
    }

    // 2) Görsel Sağdan-Sola (RTL) sıralama (içerideki Latin/sayı bloklarını LTR koruyarak!)
    std::reverse(shaped.begin(), shaped.end());
    size_t i = 0;
    while (i < shaped.size()) {
        if (isLtrStrong(shaped[i])) {
            size_t j = i + 1;
            while (j < shaped.size() && (isLtrStrong(shaped[j]) || shaped[j] == '.' || shaped[j] == ':' || shaped[j] == '/' || shaped[j] == '-' || shaped[j] == '%')) {
                ++j;
            }
            while (j > i && !isLtrStrong(shaped[j - 1])) --j;
            if (j - i > 1) {
                std::reverse(shaped.begin() + static_cast<ptrdiff_t>(i),
                             shaped.begin() + static_cast<ptrdiff_t>(j));
            }
            i = j;
        } else {
            ++i;
        }
    }

    std::string out;
    out.reserve(line.size() + 16);
    for (uint32_t cp : shaped) appendUtf8(out, cp);
    return out;
}

} // namespace RtlShaper
