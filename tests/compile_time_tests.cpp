// Gerçek overlay kodunu DERLEYİCİ içinde çalıştırır (bilgisayarda C++ derleyicisi gerekmez):
//   aarch64-none-elf-g++ -std=c++20 -fsyntax-only -Ioverlay/include tests/compile_time_tests.cpp
// Hata varsa static_assert derlemeyi durdurur.
#include "text_utils.hpp"
#include "rtl_shaper.hpp"

using namespace TextUtils;

constexpr std::string repeat(std::string_view unit, int n) {
    std::string s;
    for (int i = 0; i < n; ++i) s += unit;
    return s;
}

constexpr size_t countWords(const std::string& s) {
    size_t n = 0;
    bool in = false;
    for (char c : s) { if (c == ' ') in = false; else if (!in) { in = true; ++n; } }
    return n;
}

// Uzun satır: hiçbir parça sınırı aşmaz ve hiçbir kelime kaybolmaz
constexpr bool longLineKeepsAllWords() {
    const std::string s = repeat("Hello there brave hero. ", 60);
    size_t words = 0;
    for (const auto& p : splitForByteLimit(s, 440)) {
        if (p.empty() || p.size() > 440 || p.back() != '.') return false; // cümle sonunda bölünmeli
        words += countWords(p);
    }
    return words == countWords(s);
}
static_assert(longLineKeepsAllWords());

// Boşluksuz Japonca: UTF-8 karakter ortasından kesilmez, bayt kaybolmaz
constexpr bool cjkNotCutInsideChar() {
    const std::string s = repeat("\xE3\x81\x82", 400);
    size_t total = 0;
    for (const auto& p : splitForByteLimit(s, 440)) {
        if (p.size() > 440 || p.size() % 3 != 0) return false;
        total += p.size();
    }
    return total == s.size();
}
static_assert(cjkNotCutInsideChar());

static_assert(splitForByteLimit("Short line", 440).size() == 1);
static_assert(splitForByteLimit("Short line", 440)[0] == "Short line");
static_assert(splitForByteLimit("   ", 440).empty());
static_assert(splitByMarker("Merhaba ||| D\xC3\xBCnya", "|||").size() == 2);
static_assert(splitByMarker("Merhaba ||| dunya", "|||")[1] == "dunya");
static_assert(decodeHtmlEntities("It&#39;s &quot;new&quot; &amp;lt;") == "It's \"new\" &lt;");

// ─── Yazı sıralama ───
constexpr std::string u8s(std::initializer_list<uint32_t> cps) {
    std::string o;
    for (uint32_t c : cps) RtlShaper::appendUtf8(o, c);
    return o;
}
constexpr bool shapes(std::initializer_list<uint32_t> in, std::initializer_list<uint32_t> want) {
    return RtlShaper::shapeLineForDisplay(u8s(in)) == u8s(want);
}
constexpr bool isRtl(std::initializer_list<uint32_t> in) {
    bool r = false;
    (void)RtlShaper::shapeLineForDisplay(u8s(in), &r);
    return r;
}
// "marhaba": soldan sağa çizilince elif-be-ha-re-mim; harfler bağlı biçimde
static_assert(shapes({0x0645, 0x0631, 0x062D, 0x0628, 0x0627}, {0xFE8E, 0xFE92, 0xFEA3, 0xFEAE, 0xFEE3}));
static_assert(isRtl({0x0645, 0x0631, 0x062D, 0x0628, 0x0627}));
// Harekeli yazım aynı sonucu verir
static_assert(shapes({0x0645, 0x064E, 0x0631, 0x0652, 0x062D, 0x0628, 0x0627}, {0xFE8E, 0xFE92, 0xFEA3, 0xFEAE, 0xFEE3}));
// lam-elif tek harf; "selam"
static_assert(shapes({0x0633, 0x0644, 0x0627, 0x0645}, {0xFEE1, 0xFEFC, 0xFEB3}));
// Urduca: noon ghunna satır sonunda (eski tabloda yoktu), "han" (evet)
static_assert(shapes({0x06C1, 0x0627, 0x06BA}, {0xFB9E, 0xFE8E, 0xFBA8}));
// Farsça ZWNJ harfleri ayırır ve ekrana çizilmez: "mi|khaham" başı
static_assert(shapes({0x0645, 0x06CC, 0x200C, 0x062E, 0x0648}, {0xFEEE, 0xFEA7, 0xFBFD, 0xFEE3}));
// Arapça rakamlar ve sayılar ters dönmez; yüzde sayıyla kalır
static_assert(shapes({0x0628, ' ', 0x0661, 0x0662, 0x0663}, {0x0661, 0x0662, 0x0663, ' ', 0xFE8F}));
static_assert(shapes({0x0628, ' ', '1', '2', ':', '3', '0'}, {'1', '2', ':', '3', '0', ' ', 0xFE8F}));
static_assert(shapes({0x0628, ' ', '5', '0', '%'}, {'5', '0', '%', ' ', 0xFE8F}));
// Arapça içindeki çok kelimeli Latin ad sırasını korur ("Game Over")
static_assert(shapes({0x0628, ' ', 'G', 'o', ' ', 'U', 'p', '!'}, {'!', 'G', 'o', ' ', 'U', 'p', ' ', 0xFE8F}));
// Parantezler aynalanır: ekranda yine "(b)" görünür
static_assert(shapes({'(', 0x0628, ')'}, {'(', 0xFE8F, ')'}));
// Türkçe satırdaki tek Arapça sözcük satırı sağa yaslamaz
static_assert(!isRtl({'A', 'd', ':', ' ', 0x0628, 0x0627}));
static_assert(shapes({'A', ' ', 0x0628, 0x0627, ' ', 'B'}, {'A', ' ', 0xFE8E, 0xFE91, ' ', 'B'}));
// Arapça paragrafın Latin sözcükle başlayan devam satırı da sağdan sola dizilir
static_assert(RtlShaper::shapeLineForDisplay(u8s({'A', ' ', 0x0628}), nullptr, 1) == u8s({0xFE8F, ' ', 'A'}));
static_assert(RtlShaper::isRtlText(u8s({'1', ' ', 0x0628, 'A'})) && !RtlShaper::isRtlText(u8s({'A', 0x0628})));
// İbranice "shalom"
static_assert(shapes({0x05E9, 0x05DC, 0x05D5, 0x05DD}, {0x05DD, 0x05D5, 0x05DC, 0x05E9}));
// Hintçe birleşik harfler: yarım harf + ünsüz, tam birleşim, hece başındaki r'nin üste çıkması, ि bütün kümenin önünde
constexpr uint32_t devaOut(uint32_t a, uint32_t b, uint32_t c, uint32_t d, int kind) {
    for (const auto& e : DevaTable::kEntries)
        if (e.kind == kind && e.seq[0] == a && e.seq[1] == b && e.seq[2] == c && e.seq[3] == d) return e.out;
    return 0;
}
constexpr uint32_t kHalfS = devaOut(0x0938, 0x094D, 0, 0, 1), kKsha = devaOut(0x0915, 0x094D, 0x0937, 0, 0), kReph = devaOut(0x0930, 0x094D, 0, 0, 3);
static_assert(kHalfS && kKsha && kReph);
static_assert(shapes({0x0938, 0x094D, 0x092F, 0x093F}, {0x093F, kHalfS, 0x092F}));       // स्यि
static_assert(shapes({0x0915, 0x094D, 0x0937, 0x0924}, {kKsha, 0x0924}));                 // क्षत
static_assert(shapes({0x0930, 0x094D, 0x0925, 0x093E}, {0x0925, 0x093E, kReph}));         // र्था
static_assert(shapes({0x0924, 0x094D}, {0x0924, 0x094D}) && shapes({0x0921, 0x093C}, {0x095C}));
// Sağdan sola cümlede Latin yazının parantezi Latin blokta kalır: "אב X (Y)."
static_assert(shapes({0x05D0, 0x05D1, ' ', 'X', ' ', '(', 'Y', ')', '.'}, {'.', 'X', ' ', '(', 'Y', ')', ' ', 0x05D1, 0x05D0}));
// Hintçe: kısa i ünsüzün önünde çizilir; Bengalce/Tamilce iki parçalı "o"
static_assert(shapes({0x0915, 0x093F}, {0x093F, 0x0915}));
static_assert(shapes({0x0996, 0x09CB}, {0x09C7, 0x0996, 0x09BE}));
static_assert(shapes({0x0B95, 0x0BCA}, {0x0BC6, 0x0B95, 0x0BBE}));
// Kmerce: sesli, alt harfli kümenin tamamının önüne geçer; Birmanca e
static_assert(shapes({0x1781, 0x17D2, 0x1798, 0x17C2}, {0x17C2, 0x1781, 0x17D2, 0x1798}));
static_assert(shapes({0x101E, 0x103D, 0x1031}, {0x1031, 0x101E, 0x103D}));
// Türkçe, Japonca, Rusça metne dokunulmaz
static_assert(RtlShaper::shapeLineForDisplay("\xC4\x9E\xC3\xBC\xC5\x9F \xC4\xB1 (1)") == "\xC4\x9E\xC3\xBC\xC5\x9F \xC4\xB1 (1)");
static_assert(shapes({0x3053, 0x3093, 0x306B, 0x3002}, {0x3053, 0x3093, 0x306B, 0x3002}));
// Tayca: işaretler harfe göre yer değiştirir. ที่: ton işareti seslinin üstünde; ไม่: sesli yoksa alçakta; ป้า: uzun saplı
// harfte sola kayar; น้ำ: halka ton işaretinin altında, gövde sonda
constexpr uint32_t thaiOut(uint32_t c, int v, int t, int part) { return ThaiTable::kForms[ThaiTable::kClass[c - 0x0E01]][v][t][part]; }
static_assert(shapes({0x0E17, 0x0E35, 0x0E48}, {0x0E17, thaiOut(0x0E17, 3, 1, 1), thaiOut(0x0E17, 3, 1, 2)}));
static_assert(shapes({0x0E44, 0x0E21, 0x0E48}, {0x0E44, 0x0E21, thaiOut(0x0E21, 0, 1, 2)}));
static_assert(shapes({0x0E19, 0x0E49, 0x0E33}, {0x0E19, thaiOut(0x0E19, 7, 2, 1), thaiOut(0x0E19, 7, 2, 2), 0x0E32}));
static_assert(thaiOut(0x0E1B, 0, 2, 2) != thaiOut(0x0E01, 0, 2, 2) && thaiOut(0x0E0D, 8, 0, 0) != 0);
// Hece ortasından satır bölünmez
static_assert(RtlShaper::staysWithPrevious(0x0E40, 0x0E01, 0) && RtlShaper::staysWithPrevious(0x0E01, 0x0E31, 0) && !RtlShaper::staysWithPrevious(0x0E01, 0x0E40, 0x0E21));
static_assert(RtlShaper::staysWithPrevious(0x17D2, 0x1798, 0) && RtlShaper::staysWithPrevious(0x1019, 0x1014, 0x103A) && !RtlShaper::staysWithPrevious('a', 'b', 0));
// Peştuca ړ ve ښ: bağlı biçimler özel kodlarda
constexpr ScriptTables::ArabicForm arabicForm(uint32_t cp) { for (const auto& f : ScriptTables::kArabicForms) if (f.cp == cp) return f; return {}; }
static_assert(arabicForm(0x0693).fin >= 0xF600 && shapes({0x069A, 0x0693}, {arabicForm(0x0693).fin, arabicForm(0x069A).ini}));
static_assert(ScriptTables::isOverlayMark(0x0E31) && !ScriptTables::isOverlayMark(0x0E32) && ScriptTables::isSpacingMark(0x093E));

int main() { return 0; }
