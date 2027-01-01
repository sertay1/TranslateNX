#pragma once
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>
#include <zlib.h>
#include "rtl_shaper.hpp"

// Gömülü yazı tipleri (font_data.cpp, tools/build_fonts.py üretir). Sıkışık durur, ilk kullanımda açılır.
// Konsolun yazı tipinde her harf yoktur: Vietnamca, Azerice gibi dillerde eksik harf başka yazı tipinden gelince
// aynı kelimede iki ayrı biçim oluşur. Böyle metnin bütün Latin / Yunan / Kiril harfleri gömülü tipten çizilir.
namespace UiFonts {

enum Id { Latin, Arabic, Thai, Devanagari, kCount };

struct Blob {
    const unsigned char* data;
    unsigned             packed;
    unsigned             size;
};
extern const Blob kFonts[];

// Harfin gömülü yazı tipi; yoksa -1. Rakam ve noktalama yalnızca alphabet = true iken verilir
constexpr int fontFor(uint32_t cp, bool alphabet) {
    if ((cp >= 0x0600 && cp <= 0x077F) || (cp >= 0xFB50 && cp <= 0xFDFF) || (cp >= 0xFE70 && cp <= 0xFEFC) ||
        (cp >= 0xF600 && cp <= 0xF63F)) return Arabic;
    if ((cp >= 0x0E00 && cp <= 0x0E7F) || (cp >= 0xF700 && cp <= 0xF8FF)) return Thai;
    if ((cp >= 0x0900 && cp <= 0x097F) || (cp >= 0xF400 && cp <= 0xF5FF)) return Devanagari;
    if (alphabet && ((cp >= 0x20 && cp <= 0x052F) || (cp >= 0x1E00 && cp <= 0x1EFF) || (cp >= 0x2010 && cp <= 0x2044))) return Latin;
    return -1;
}

constexpr bool isAlphabet(uint32_t cp) {
    return (cp >= 0x00C0 && cp <= 0x052F && cp != 0x00D7 && cp != 0x00F7) || (cp >= 0x1E00 && cp <= 0x1EFF);
}

// Japonca yazı tiplerinde Yunan / Kiril harfleri kanji genişliğinde olabilir ("Р у с с к и й"): böyle bloklar yok sayılır.
// adv(kod): harfin genişliği, yoksa 0. Dönüş: 1 Latin ekleri, 2 Yunan, 4 Kiril geniş
template <class Adv>
unsigned wideBlocks(Adv&& adv) {
    const auto wide = [&](uint32_t cp, uint32_t like) { return adv(cp) * 10 > adv(like) * 14 && adv(like) > 0; };
    return (wide(0x0101, 'a') ? 1u : 0u) | (wide(0x03BF, 'o') ? 2u : 0u) | (wide(0x043E, 'o') ? 4u : 0u);
}

constexpr bool inWideBlock(uint32_t cp, unsigned blocks) {
    return ((blocks & 1u) && cp >= 0x0100 && cp <= 0x024F) || ((blocks & 2u) && cp >= 0x0370 && cp <= 0x03FF) ||
           ((blocks & 4u) && cp >= 0x0400 && cp <= 0x052F);
}

inline const unsigned char* data(int id) {
    static std::mutex                 mtx;
    static std::vector<unsigned char> raw[kCount];
    std::lock_guard<std::mutex> lk(mtx);
    std::vector<unsigned char>& v = raw[id];
    if (v.empty()) {
        v.resize(kFonts[id].size);
        uLongf n = kFonts[id].size;
        if (uncompress(v.data(), &n, kFonts[id].data, kFonts[id].packed) != Z_OK || n != kFonts[id].size) {
            v.clear();
            return nullptr;
        }
    }
    return v.data();
}

// Dilin alfabesinde konsol yazı tipinde bulunmayabilecek harfler
constexpr const char* sampleLetters(const char* code) {
    struct S { const char* code; const char* letters; };
    constexpr S k[] = {
        {"AZ", "ƏəĞğİıŞş"}, {"TR", "ĞğİıŞş"}, {"VI", "ĂăĐđĨĩŨũƠơƯưẠạẢảẤấẦầẨẩẪẫẬậẮắẰằẲẳẴẵẶặẸẹẺẻẼẽẾếỀềỂểỄễỆệỈỉỊịỌọỎỏỐốỒồỔổỖỗỘộỚớỜờỞởỠỡỢợỤụỦủỨứỪừỬửỮữỰựỲỳỴỵỶỷỸỹ"},
        {"RO", "ĂăȘșȚț"}, {"CS", "ČčĎďĚěŇňŘřŠšŤťŮůŽž"}, {"SK", "ČčĎďĹĺĽľŇňŔŕŠšŤťŽž"}, {"PL", "ĄąĆćĘęŁłŃńŚśŹźŻż"},
        {"HU", "ŐőŰű"}, {"LT", "ĄąČčĘęĖėĮįŠšŲųŪūŽž"}, {"LV", "ĀāČčĒēĢģĪīĶķĻļŅņŠšŪūŽž"}, {"ET", "ŠšŽž"}, {"HR", "ĆćČčĐđŠšŽž"},
        {"BS", "ĆćČčĐđŠšŽž"}, {"SL", "ČčŠšŽž"}, {"FI", "ŠšŽž"}, {"EL", "ΆΈΉΊΌΎΏάέήίόύώϊϋΐΰς"},
        {"BG", "ЪъЩщЮюЯяЬь"}, {"RU", "ЁёЪъЫыЭэЮюЯя"}, {"UK", "ЄєІіЇїҐґ"}, {"SR", "ЂђЈјЉљЊњЋћЏџ"}, {"MK", "ЃѓЅѕЈјЉљЊњЌќЏџ"},
        {"BE", "ЁёІіЎў"}, {"KK", "ӘәҒғҚқҢңӨөҰұҮүҺһІі"}, {"KY", "ҢңӨөҮү"}, {"MN", "ӨөҮү"}, {"TG", "ҒғӢӣҚқӮӯҲҳҶҷ"},
        {"CY", "ŴŵŶŷ"}, {"EO", "ĈĉĜĝĤĥĴĵŜŝŬŭ"}, {"MT", "ĊċĠġĦħŻż"}, {"MI", "ĀāĒēĪīŌōŪū"}, {"HAW", "ĀāĒēĪīŌōŪūʻ"}, {"SM", "ĀāĒēĪīŌōŪūʻ"},
        {"HA", "ƁɓƊɗƘƙƳƴ"}, {"IG", "ỊịỌọỤụṄṅ"}, {"YO", "ẸẹỌọṢṣ"}, {"IS", "ÐðÞþ"},
    };
    for (const auto& s : k) {
        const char* a = s.code; const char* b = code;
        while (*a && *a == *b) { ++a; ++b; }
        if (*a == *b) return s.letters;
    }
    return "";
}

// has(kod): harf konsolun yazı tipinde var mı? true: metin gömülü tiple çizilmeli
template <class Has>
bool needsAlphabet(const char* s, const char* e, Has&& has) {
    while (s < e) {
        const unsigned char c = static_cast<unsigned char>(*s);
        uint32_t cp = c;
        int      n  = 1;
        if ((c & 0xE0) == 0xC0 && s + 1 < e)      { cp = ((c & 0x1F) << 6) | (s[1] & 0x3F); n = 2; }
        else if ((c & 0xF0) == 0xE0 && s + 2 < e) { cp = ((c & 0x0F) << 12) | ((s[1] & 0x3F) << 6) | (s[2] & 0x3F); n = 3; }
        else if ((c & 0xF8) == 0xF0) n = 4;
        if (n > 1 && n < 4 && isAlphabet(cp) && !has(cp)) return true;
        s += n;
    }
    return false;
}

template <class Has>
bool languageNeedsAlphabet(const std::string& code, Has&& has) {
    const std::string s = sampleLetters(code.c_str());
    return needsAlphabet(s.data(), s.data() + s.size(), has);
}

} // namespace UiFonts
