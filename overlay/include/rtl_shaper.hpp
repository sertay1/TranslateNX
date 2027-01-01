#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include <algorithm>
#include <type_traits>
#include "script_tables.hpp"
#include "deva_table.hpp"
#include "thai_table.hpp"
#include "ot_shaper.hpp"

// Yazıyı ekrana çizilecek sıraya getirir (yazı tipi motoru harfleri soldan sağa, tek tek çizer):
//  - Arapça/Farsça/Urduca/Peştuca/Sintçe: harf bağlama + sağdan sola sıralama
//  - İbranice/Yidiş: sağdan sola sıralama
//  - Tayca: ton işaretleri harfe ve altındaki sesliye göre yer değiştirir
//  - Hint yazıları, Birmanca, Kmerce, Laoca: OpenType kurallarıyla (ot_shaper.hpp); yazı tipi yoksa yalnızca önce çizilen
//    sesli işaretlerin yeri ve iki parçalı sesliler
// Diğer dillerde metin olduğu gibi döner.
namespace RtlShaper {

using ScriptTables::ArabicForm;

constexpr const ArabicForm* findArabicForm(uint32_t cp) {
    if (cp < 0x0620 || cp > 0x06FF) return nullptr;
    for (const auto& f : ScriptTables::kArabicForms) {
        if (f.cp == cp) return &f;
    }
    return nullptr;
}

// Harf bağlamayı etkilemeyen ve çizilmeyen işaretler (hareke, İbranice noktalama)
constexpr bool isDroppedMark(uint32_t cp) {
    return (cp >= 0x064B && cp <= 0x065F) || cp == 0x0670 || (cp >= 0x06D6 && cp <= 0x06ED && cp != 0x06DD && cp != 0x06DE && cp != 0x06E9) ||
           (cp >= 0x0591 && cp <= 0x05BD) || cp == 0x05BF || cp == 0x05C1 || cp == 0x05C2 || cp == 0x05C4 || cp == 0x05C5 || cp == 0x05C7;
}

// Görünmez yön/birleştirme karakterleri: yazı tipinde kutu olarak çizilmesin
constexpr bool isInvisible(uint32_t cp) {
    return (cp >= 0x200B && cp <= 0x200F) || (cp >= 0x202A && cp <= 0x202E) ||
           (cp >= 0x2060 && cp <= 0x2069) || cp == 0x061C || cp == 0xFEFF || cp == 0x00AD;
}

constexpr bool isArabicDigit(uint32_t cp) {
    return (cp >= 0x0660 && cp <= 0x0669) || (cp >= 0x06F0 && cp <= 0x06F9);
}

constexpr bool isDigit(uint32_t cp) { return (cp >= '0' && cp <= '9') || isArabicDigit(cp); }

constexpr bool isRtlCodepoint(uint32_t cp) {
    if (isArabicDigit(cp)) return false;
    return (cp >= 0x0590 && cp <= 0x08FF) || (cp >= 0xF600 && cp <= 0xF63F) || (cp >= 0xFB1D && cp <= 0xFDFF) || (cp >= 0xFE70 && cp <= 0xFEFC);
}

constexpr bool isLtrStrong(uint32_t cp) {
    if ((cp >= 'A' && cp <= 'Z') || (cp >= 'a' && cp <= 'z')) return true;
    if (cp < 0x00C0 || cp == 0x00D7 || cp == 0x00F7) return false;
    if (cp >= 0x2000 && cp <= 0x2BFF) return false;  // noktalama, ok, sembol
    if (cp >= 0x3000 && cp <= 0x3020) return false;
    if (cp >= 0xE000 && cp <= 0xF8FF) return false;  // Switch tuş simgeleri
    return !isRtlCodepoint(cp) && !isArabicDigit(cp);
}

constexpr void decodeUtf8(const std::string& s, std::vector<uint32_t>& out) {
    out.clear();
    out.reserve(s.size());
    const size_t n = s.size();
    auto b = [&](size_t k) { return static_cast<uint32_t>(static_cast<uint8_t>(s[k])); };
    size_t i = 0;
    while (i < n) {
        const uint32_t c = b(i);
        if (c < 0x80) { out.push_back(c); i += 1; }
        else if ((c & 0xE0) == 0xC0 && i + 1 < n) { out.push_back(((c & 0x1F) << 6) | (b(i + 1) & 0x3F)); i += 2; }
        else if ((c & 0xF0) == 0xE0 && i + 2 < n) {
            out.push_back(((c & 0x0F) << 12) | ((b(i + 1) & 0x3F) << 6) | (b(i + 2) & 0x3F)); i += 3;
        } else if ((c & 0xF8) == 0xF0 && i + 3 < n) {
            out.push_back(((c & 0x07) << 18) | ((b(i + 1) & 0x3F) << 12) | ((b(i + 2) & 0x3F) << 6) | (b(i + 3) & 0x3F)); i += 4;
        } else i += 1;
    }
}

constexpr void appendUtf8(std::string& out, uint32_t cp) {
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

constexpr uint32_t mirrorBracket(uint32_t cp) {
    switch (cp) {
        case '(': return ')'; case ')': return '(';
        case '[': return ']'; case ']': return '[';
        case '{': return '}'; case '}': return '{';
        case '<': return '>'; case '>': return '<';
        case 0xAB: return 0xBB; case 0xBB: return 0xAB;
        default: return cp;
    }
}

// ─── Arapça harf bağlama ───
constexpr std::vector<uint32_t> joinArabic(const std::vector<uint32_t>& in) {
    // ZWNJ (200C) Farsçada bağlamayı bilerek keser: önce hesaba kat, sonra at
    std::vector<uint32_t> clean;
    clean.reserve(in.size());
    for (uint32_t cp : in) {
        if (!isDroppedMark(cp) && (!isInvisible(cp) || cp == 0x200C)) clean.push_back(cp);
    }
    std::vector<uint32_t> out;
    out.reserve(clean.size());
    for (size_t i = 0; i < clean.size(); ++i) {
        const uint32_t cur = clean[i];
        const ArabicForm* fCur = findArabicForm(cur);
        if (!fCur) {
            if (cur != 0x200C) out.push_back(cur);
            continue;
        }
        const ArabicForm* fPrev = (i > 0) ? findArabicForm(clean[i - 1]) : nullptr;
        const bool joinPrev = (fPrev && fPrev->ini != 0 && fCur->fin != fCur->iso) ||
                              (fPrev && fPrev->ini != 0 && fCur->ini != 0);

        if (cur == 0x0644 && i + 1 < clean.size()) { // لا
            uint32_t lig = 0;
            switch (clean[i + 1]) {
                case 0x0622: lig = 0xFEF5; break;
                case 0x0623: lig = 0xFEF7; break;
                case 0x0625: lig = 0xFEF9; break;
                case 0x0627: lig = 0xFEFB; break;
                default: break;
            }
            if (lig != 0) {
                out.push_back(joinPrev ? lig + 1 : lig);
                ++i;
                continue;
            }
        }
        const ArabicForm* fNext = (i + 1 < clean.size()) ? findArabicForm(clean[i + 1]) : nullptr;
        // Hemze (ء) sağdan da bağlanmaz; sunum biçimi olmayan harfler (fin == iso) yine de bağlanabilir
        const bool nextJoins = fNext && fNext->cp != 0x0621;
        const bool joinNext  = fCur->ini != 0 && nextJoins;
        if (joinPrev && joinNext)  out.push_back(fCur->med ? fCur->med : fCur->ini);
        else if (joinPrev)         out.push_back(fCur->fin);
        else if (joinNext)         out.push_back(fCur->ini);
        else                       out.push_back(fCur->iso);
    }
    return out;
}

// ─── Sadeleştirilmiş iki yönlü sıralama (UAX #9): satır yönü ilk güçlü harften ───
// forceDir: -1 = ilk güçlü harften, 0 = soldan sağa, 1 = sağdan sola (paragrafın devam satırları için)
constexpr std::vector<uint32_t> reorderBidi(std::vector<uint32_t> v, int forceDir = -1) {
    const size_t n = v.size();
    enum : uint8_t { N, L, R, D }; // nötr, soldan sağa, sağdan sola, sayı
    std::vector<uint8_t> t(n, N);
    bool baseRtl = false, seen = false;
    for (size_t i = 0; i < n; ++i) {
        t[i] = isRtlCodepoint(v[i]) ? R : (isDigit(v[i]) ? D : (isLtrStrong(v[i]) ? L : N));
        if (!seen && (t[i] == R || t[i] == L)) { baseRtl = (t[i] == R); seen = true; }
    }
    if (forceDir >= 0) baseRtl = (forceDir == 1);
    // Sayı ayraçları ve bitişik işaretler sayıyla birlikte kalır: 12:30, 3.5, 50%, -5
    for (size_t i = 0; i < n; ++i) {
        if (t[i] != N) continue;
        const uint32_t c = v[i];
        const bool prevD = i > 0 && t[i - 1] == D, nextD = i + 1 < n && t[i + 1] == D;
        if (prevD && nextD && (c == '.' || c == ',' || c == ':' || c == '/' || c == '-' || c == 0x066B || c == 0x066C)) t[i] = D;
        else if ((prevD && (c == '%' || c == 0x066A)) || (nextD && (c == '+' || c == '-' || c == '$') && !prevD)) t[i] = D;
    }
    // Latin yazıdan hemen sonra gelen sayı Latin bloğun parçasıdır ("Level 5")
    uint8_t strong = baseRtl ? R : L;
    for (size_t i = 0; i < n; ++i) {
        if (t[i] == L || t[i] == R) strong = t[i];
        else if (t[i] == D && strong == L) t[i] = L;
    }
    // İçi yalnız Latin olan ve Latin yazıdan sonra gelen parantez Latin bloğa aittir: "TranslateNX (hbmenu)"
    strong = baseRtl ? R : L;
    for (size_t i = 0; i < n; ++i) {
        if (t[i] == L || t[i] == R) strong = t[i];
        const uint32_t close = v[i] == '(' ? ')' : (v[i] == '[' ? ']' : 0);
        if (close == 0 || t[i] != N || strong != L) continue;
        bool latin = false;
        size_t j = i + 1;
        while (j < n && v[j] != close && t[j] != R) { latin = latin || t[j] == L; ++j; }
        if (j < n && v[j] == close && latin) t[i] = t[j] = L;
    }
    // Nötrler: iki yanı aynı yöndeyse o yön, değilse satır yönü (sayı, sağdan sola sayılır)
    const uint8_t base = baseRtl ? R : L;
    for (size_t i = 0; i < n;) {
        if (t[i] != N) { ++i; continue; }
        size_t j = i;
        while (j < n && t[j] == N) ++j;
        const uint8_t a = (i == 0) ? base : (t[i - 1] == D ? R : t[i - 1]);
        const uint8_t b = (j == n) ? base : (t[j] == D ? R : t[j]);
        for (size_t k = i; k < j; ++k) t[k] = (a == b) ? a : base;
        i = j;
    }
    // Düzeyler: LTR satırda L=0 R=1 D=2; RTL satırda R=1, L=2, D=2
    std::vector<uint8_t> lv(n, 0);
    for (size_t i = 0; i < n; ++i) lv[i] = (t[i] == R) ? 1 : (t[i] == D ? 2 : (baseRtl ? 2 : 0));
    for (size_t i = 0; i < n; ++i) if (lv[i] & 1) v[i] = mirrorBracket(v[i]);
    for (uint8_t level = 2; level >= 1; --level) {
        for (size_t i = 0; i < n;) {
            if (lv[i] < level) { ++i; continue; }
            size_t j = i;
            while (j < n && lv[j] >= level) ++j;
            std::reverse(v.begin() + static_cast<ptrdiff_t>(i), v.begin() + static_cast<ptrdiff_t>(j));
            std::reverse(lv.begin() + static_cast<ptrdiff_t>(i), lv.begin() + static_cast<ptrdiff_t>(j));
            i = j;
        }
    }
    return v;
}

// ─── Hint yazıları / Birmanca / Kmerce ───
constexpr bool isIndicBlock(uint32_t cp) {
    return (cp >= 0x0900 && cp <= 0x0DFF) || (cp >= 0x1000 && cp <= 0x109F) || (cp >= 0x1780 && cp <= 0x17FF);
}

// Söylenişte sonra, yazılışta ÖNCE gelen sesliler
constexpr bool isPreBaseVowel(uint32_t cp) {
    switch (cp) {
        case 0x093F: case 0x09BF: case 0x09C7: case 0x09C8: case 0x0A3F: case 0x0ABF:
        case 0x0B47: case 0x0BC6: case 0x0BC7: case 0x0BC8: case 0x0D46: case 0x0D47: case 0x0D48:
        case 0x0DD9: case 0x0DDB: case 0x1031: case 0x17C1: case 0x17C2: case 0x17C3: return true;
        default: return false;
    }
}

constexpr bool isAnyMark(uint32_t cp) { return ScriptTables::isOverlayMark(cp) || ScriptTables::isSpacingMark(cp); }

// ─── Hintçe, Marathi, Nepalce: birleşik harfler gömülü yazı tipinin özel kodlarına çevrilir ───
constexpr bool isDeva(uint32_t cp) { return cp >= 0x0900 && cp <= 0x097F; }
constexpr bool isDevaConsonant(uint32_t cp) { return (cp >= 0x0915 && cp <= 0x0939) || (cp >= 0x0958 && cp <= 0x095F) || (cp >= 0x0978 && cp <= 0x097F); }
constexpr bool isDevaMatra(uint32_t cp) {
    return cp == 0x093A || cp == 0x093B || cp == 0x093C || (cp >= 0x093E && cp <= 0x094C) || cp == 0x094E || cp == 0x094F ||
           (cp >= 0x0955 && cp <= 0x0957) || cp == 0x0962 || cp == 0x0963;
}

// v[i]'den başlayan en uzun kayıtlı dizi
constexpr const DevaTable::Entry* findDeva(const std::vector<uint32_t>& v, size_t i, bool marks) {
    for (const auto& e : DevaTable::kEntries) {
        if (e.seq[0] != v[i] || (e.kind == 2) != marks || e.kind == 3) continue;
        size_t n = 1;
        while (n < 4 && e.seq[n] != 0 && i + n < v.size() && v[i + n] == e.seq[n]) ++n;
        if (n < 4 && e.seq[n] != 0) continue;
        if (e.kind == 1 && (i + n >= v.size() || !isDevaConsonant(v[i + n]))) continue; // yarım harften sonra ünsüz gelir
        return &e;
    }
    return nullptr;
}
constexpr size_t devaLength(const DevaTable::Entry& e) {
    size_t n = 1;
    while (n < 4 && e.seq[n] != 0) ++n;
    return n;
}
constexpr uint32_t devaReph() {
    for (const auto& e : DevaTable::kEntries) if (e.kind == 3) return e.out;
    return 0;
}

constexpr std::vector<uint32_t> shapeDevanagari(const std::vector<uint32_t>& in) {
    // Alttan noktalı harfler tek koda iner (ड + ़ -> ड़)
    std::vector<uint32_t> v;
    v.reserve(in.size());
    for (uint32_t cp : in) {
        if (cp == 0x093C && !v.empty()) {
            uint32_t to = 0;
            switch (v.back()) {
                case 0x0915: to = 0x0958; break; case 0x0916: to = 0x0959; break; case 0x0917: to = 0x095A; break;
                case 0x091C: to = 0x095B; break; case 0x0921: to = 0x095C; break; case 0x0922: to = 0x095D; break;
                case 0x092B: to = 0x095E; break; case 0x092F: to = 0x095F; break; default: break;
            }
            if (to != 0) { v.back() = to; continue; }
        }
        v.push_back(cp);
    }
    std::vector<uint32_t> out;
    out.reserve(v.size() + 8);
    size_t i = 0;
    while (i < v.size()) {
        if (!isDeva(v[i])) {
            if (!isInvisible(v[i])) out.push_back(v[i]);
            ++i;
            continue;
        }
        const size_t start = out.size();
        const bool reph = v[i] == 0x0930 && i + 2 < v.size() && v[i + 1] == 0x094D && isDevaConsonant(v[i + 2]);
        if (reph) i += 2;
        if (isDevaConsonant(v[i])) {
            while (true) { // ünsüz kümesi
                const DevaTable::Entry* e = findDeva(v, i, false);
                if (e) { out.push_back(e->out); i += devaLength(*e); }
                else   { out.push_back(v[i]); ++i; }
                if (e && e->kind == 1) continue;
                if (i + 1 < v.size() && v[i] == 0x094D && isDevaConsonant(v[i + 1])) { // birleşimi yok: işaret görünür
                    out.push_back(v[i]);
                    ++i;
                    continue;
                }
                break;
            }
        } else {
            out.push_back(v[i]);
            ++i;
        }
        std::vector<uint32_t> marks;
        bool shortI = false;
        for (; i < v.size() && isDevaMatra(v[i]); ++i) {
            if (v[i] == 0x093F) shortI = true;
            else marks.push_back(v[i]);
        }
        if (reph) marks.push_back(devaReph());
        for (; i < v.size() && ((v[i] >= 0x0900 && v[i] <= 0x0903) || v[i] == 0x094D || (v[i] >= 0x0951 && v[i] <= 0x0954)); ++i) marks.push_back(v[i]);
        for (size_t k = 0; k < marks.size();) {
            const DevaTable::Entry* e = findDeva(marks, k, true);
            out.push_back(e ? e->out : marks[k]);
            k += e ? devaLength(*e) : 1;
        }
        if (shortI) out.insert(out.begin() + static_cast<ptrdiff_t>(start), 0x093F); // ि hecenin önüne yazılır
    }
    return out;
}

constexpr std::vector<uint32_t> orderIndic(const std::vector<uint32_t>& in) {
    std::vector<uint32_t> out;
    out.reserve(in.size() + 8);
    auto put = [&](uint32_t cp) {
        if (!isPreBaseVowel(cp)) { out.push_back(cp); return; }
        size_t k = out.size();
        while (k > 0 && isAnyMark(out[k - 1])) --k;            // ünsüzün üstündeki işaretleri atla
        if (k > 0 && isIndicBlock(out[k - 1])) {
            --k;                                               // ünsüzün önüne
            while (cp >= 0x1780 && k >= 2 && out[k - 1] == 0x17D2) k -= 2; // Kmerce alt harf zinciri
        } else {
            k = out.size();
        }
        out.insert(out.begin() + static_cast<ptrdiff_t>(k), cp);
    };
    for (uint32_t cp : in) {
        if (isInvisible(cp)) continue;
        if (isDeva(cp)) { out.push_back(cp); continue; }  // shapeDevanagari sıraladı
        const ScriptTables::Split* sp = nullptr;
        if (isIndicBlock(cp)) {
            for (const auto& s : ScriptTables::kSplitVowels) if (s.cp == cp) { sp = &s; break; }
        }
        if (!sp) { put(cp); continue; }
        put(sp->a);
        put(sp->b);
        if (sp->c) put(sp->c);
    }
    return out;
}

// ─── Tayca ───
constexpr std::vector<uint32_t> shapeThai(const std::vector<uint32_t>& in) {
    const auto vowel = [](uint32_t cp) -> int { // ThaiTable::kForms sırası
        if (cp == 0x0E31) return 1;
        if (cp >= 0x0E34 && cp <= 0x0E37) return static_cast<int>(cp - 0x0E34) + 2;
        if (cp == 0x0E47) return 6;
        if (cp == 0x0E4D) return 7;
        if (cp >= 0x0E38 && cp <= 0x0E3A) return static_cast<int>(cp - 0x0E38) + 8;
        return 0;
    };
    const auto tone = [](uint32_t cp) -> int { return cp >= 0x0E48 && cp <= 0x0E4C ? static_cast<int>(cp - 0x0E48) + 1 : 0; };
    std::vector<uint32_t> out;
    out.reserve(in.size() + 4);
    for (size_t i = 0; i < in.size(); ++i) {
        const uint32_t c = in[i];
        if (c < 0x0E01 || c > 0x0E2E) { if (!isInvisible(c)) out.push_back(c); continue; }
        int v = 0, t = 0;
        bool am = false;
        for (; i + 1 < in.size(); ++i) {
            const uint32_t m = in[i + 1];
            if (!v && vowel(m)) v = vowel(m);
            else if (!t && tone(m)) t = tone(m);
            else if (!v && m == 0x0E33) { v = 7; am = true; ++i; break; } // ำ: halka ton işaretinin altına girer, gövde sonra gelir
            else break;
        }
        const uint16_t (&f)[3] = ThaiTable::kForms[ThaiTable::kClass[c - 0x0E01]][v][t];
        out.push_back(f[0] ? f[0] : c);
        if (f[1]) out.push_back(f[1]);
        if (f[2]) out.push_back(f[2]);
        if (am) out.push_back(0x0E32);
    }
    return out;
}

// ─── Satır bölme: boşluksuz yazılan dillerde hece ortasından bölünmesin ───
// cp, prev ile aynı satırda kalmalı mı? (next: cp'den sonraki harf, yoksa 0)
constexpr bool staysWithPrevious(uint32_t prev, uint32_t cp, uint32_t next) {
    if (isAnyMark(cp) || cp == 0x200C || cp == 0x200D || prev == 0x200D) return true;
    if ((prev >= 0x0E40 && prev <= 0x0E44) || (prev >= 0x0EC0 && prev <= 0x0EC4)) return true; // เ แ โ ใ ไ harften önce yazılır
    if (cp == 0x0E2F || cp == 0x0E30 || cp == 0x0E32 || cp == 0x0E33 || cp == 0x0E45 || cp == 0x0E46) return true;
    if (cp == 0x0EAF || cp == 0x0EB0 || cp == 0x0EB2 || cp == 0x0EB3 || cp == 0x0EBD || cp == 0x0EC6) return true;
    if (next == 0x0E4C || next == 0x0ECC) return true; // okunmayan harf
    const bool virama = prev == 0x1039 || prev == 0x17D2 || prev == 0x0DCA || (prev >= 0x0900 && prev <= 0x0D7F && (prev & 0x7F) == 0x4D);
    if (virama) return true;
    if (cp >= 0x1000 && cp <= 0x1021 && (next == 0x103A || next == 0x1039)) return true; // Birmanca heceyi kapatan ünsüz
    return prev >= 0x0900 && (cp == '.' || cp == ',' || cp == '!' || cp == '?' || cp == ')' || cp == ':' || cp == 0x2026 || cp == 0x104A || cp == 0x104B || cp == 0x17D4);
}

// Bu yazılar SD karttaki yazı tipinden OpenType kurallarıyla çizilir (sd_fonts.hpp bağlar; bağlı değilse eski yol)
inline bool (*s_engine)(int script, const uint32_t* cps, size_t n, std::string& out) = nullptr;

constexpr bool needsEngine(const std::string& text) {
    std::vector<uint32_t> cps;
    decodeUtf8(text, cps);
    for (uint32_t cp : cps) if (OtShaper::isShaped(cp)) return true;
    return false;
}

inline bool shapeWithEngine(const std::vector<uint32_t>& cps, std::string& out) {
    for (size_t i = 0; i < cps.size();) {
        const int s = OtShaper::isShaped(cps[i]) ? OtShaper::scriptOf(cps[i]) : -1;
        if (s < 0) {
            if (!isInvisible(cps[i])) appendUtf8(out, cps[i]);
            ++i;
            continue;
        }
        size_t j = i;
        while (j < cps.size() && (OtShaper::scriptOf(cps[j]) == s || cps[j] == 0x200C || cps[j] == 0x200D)) ++j;
        if (!s_engine(s, cps.data() + i, j - i, out)) return false;
        i = j;
    }
    return true;
}

// Çizim için satırı hazırlar. outRtl: satır sağa yaslanmalı mı?
constexpr std::string shapeLineForDisplay(const std::string& line, bool* outRtl = nullptr, int forceDir = -1) {
    if (outRtl) *outRtl = false;
    bool ascii = true;
    for (char c : line) if (static_cast<unsigned char>(c) >= 0x80) { ascii = false; break; }
    if (ascii) return line;

    std::vector<uint32_t> cps;
    decodeUtf8(line, cps);
    bool hasRtl = false, hasIndic = false, hasDeva = false, hasThai = false, hasEngine = false, hasInvisible = false, seen = false, firstRtl = false;
    for (uint32_t cp : cps) {
        const bool r = isRtlCodepoint(cp);
        if (r || isArabicDigit(cp)) hasRtl = true;
        if (isIndicBlock(cp)) hasIndic = true;
        if (isDeva(cp)) hasDeva = true;
        if (cp >= 0x0E01 && cp <= 0x0E4E) hasThai = true;
        if (OtShaper::isShaped(cp)) hasEngine = true;
        if (isInvisible(cp)) hasInvisible = true;
        if (!seen && (r || isLtrStrong(cp))) { seen = true; firstRtl = r; }
    }
    if (!hasRtl && !hasIndic && !hasThai && !hasEngine && !hasInvisible) return line;
    if (outRtl) *outRtl = firstRtl;
    if (hasThai) cps = shapeThai(cps);
    if (!std::is_constant_evaluated()) {
        if (hasEngine && !hasRtl && s_engine) {
            std::string out;
            if (shapeWithEngine(hasDeva ? shapeDevanagari(cps) : cps, out)) return out;
        }
    }
    if (hasIndic || hasInvisible) {
        if (hasDeva) cps = shapeDevanagari(cps);
        if (!hasRtl) cps = orderIndic(cps);
    }
    if (hasRtl) cps = reorderBidi(joinArabic(cps), forceDir);

    std::string out;
    out.reserve(line.size() + 16);
    for (uint32_t cp : cps) appendUtf8(out, cp);
    return out;
}

// Metnin (paragrafın) yönü: ilk güçlü harf sağdan sola mı?
constexpr bool isRtlText(const std::string& text) {
    std::vector<uint32_t> cps;
    decodeUtf8(text, cps);
    for (uint32_t cp : cps) {
        if (isRtlCodepoint(cp)) return true;
        if (isLtrStrong(cp)) return false;
    }
    return false;
}

} // namespace RtlShaper
