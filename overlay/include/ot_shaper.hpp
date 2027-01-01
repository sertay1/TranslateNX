#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// Bengalce, Pencapça, Güceratça, Tamilce, Teluguca, Kannada, Malayalam, Seylanca, Kmerce, Birmanca ve Laoca için
// küçük bir OpenType yazı motoru: birleşik harfleri ve işaretlerin yerini yazı tipinin GSUB / GPOS tablolarından bulur.
//
// Sonuç yine bir UTF-8 metindir, çizim kodu harfleri eskisi gibi soldan sağa tek tek çizer:
//   U+F0000 | yazı tipi << 10 | glif        o yazı tipinin glifi
//   U+100000 | (x + 128) << 8 | (y + 128)   kalemi x kadar kaydır, sıradaki glifi y kadar yukarı çiz (1/128 em)
namespace OtShaper {

enum Script : uint8_t { Beng, Guru, Gujr, Taml, Telu, Knda, Mlym, Sinh, Khmr, Mymr, Laoo, kShaped, Hebr = kShaped, Ethi, Armn, Geor, kScripts };

constexpr int scriptOf(uint32_t cp) {
    if (cp < 0x0530) return -1;
    if (cp <= 0x058F) return Armn;
    if (cp <= 0x05FF) return Hebr;
    if (cp < 0x0980) return -1;
    if (cp <= 0x09FF) return Beng;
    if (cp <= 0x0A7F) return Guru;
    if (cp <= 0x0AFF) return Gujr;
    if (cp < 0x0B80) return -1;
    if (cp <= 0x0BFF) return Taml;
    if (cp <= 0x0C7F) return Telu;
    if (cp <= 0x0CFF) return Knda;
    if (cp <= 0x0D7F) return Mlym;
    if (cp <= 0x0DFF) return Sinh;
    if (cp >= 0x0E80 && cp <= 0x0EFF) return Laoo;
    if (cp >= 0x1000 && cp <= 0x109F) return Mymr;
    if ((cp >= 0x10A0 && cp <= 0x10FF) || (cp >= 0x1C90 && cp <= 0x1CBF) || (cp >= 0x2D00 && cp <= 0x2D2F)) return Geor;
    if ((cp >= 0x1200 && cp <= 0x139F) || (cp >= 0x2D80 && cp <= 0x2DDF)) return Ethi;
    if (cp >= 0x1780 && cp <= 0x17FF) return Khmr;
    if (cp >= 0xFB1D && cp <= 0xFB4F) return Hebr;
    return -1;
}
constexpr bool isShaped(uint32_t cp) { const int s = scriptOf(cp); return s >= 0 && s < kShaped; }

constexpr uint32_t kGlyphCode = 0xF0000, kMoveCode = 0x100000;
constexpr bool isGlyphCode(uint32_t cp) { return cp >= kGlyphCode && cp < kGlyphCode + (static_cast<uint32_t>(kScripts) << 10); }
constexpr bool isMoveCode(uint32_t cp)  { return cp >= kMoveCode && cp <= 0x10FFFF; }
constexpr int  glyphFont(uint32_t cp)   { return static_cast<int>((cp - kGlyphCode) >> 10); }
constexpr int  glyphIndex(uint32_t cp)  { return static_cast<int>(cp & 0x3FF); }
constexpr int  moveX(uint32_t cp)       { return static_cast<int>((cp >> 8) & 0xFF) - 128; }
constexpr int  moveY(uint32_t cp)       { return static_cast<int>(cp & 0xFF) - 128; }

enum Cat : uint8_t { X, C, Ra, V, N, H, ZWNJ, ZWJ, M, SM, CM, Repha,          // Hint yazıları
                     VPre, VAbv, VBlw, VPst, Rob, Xg, Yg,                      // Kmerce, Birmanca
                     As, MY, MR, MW, MH, A, DB };
enum Pos : uint8_t { pStart, pReph, pPreM, pPreC, pBase, pAfterMain, pAbove, pBeforeSub, pBelow, pAfterSub, pBeforePost, pPost, pAfterPost, pSmvd, pEnd };
enum Mask : uint32_t { mAll = 1, mRphf = 2, mPref = 4, mBlwf = 8, mAbvf = 16, mHalf = 32, mPstf = 64, mInit = 128 };

struct Item {
    uint32_t cp   = 0;
    uint32_t mask = mAll;
    uint16_t gid  = 0;
    uint8_t  cat = X, pos = pEnd, syl = 0;
    bool     sub = false, lig = false, mult = false;
    uint8_t  ligId = 0, ligComp = 0, ligCount = 0;
    int      dx = 0, dy = 0, adv = 0, attach = 0;
};
using Buffer = std::vector<Item>;

class Face {
public:
    // Veri çağıranındır ve Face yaşadıkça durmalıdır (tools/build_fonts.py'nin ürettiği düzen)
    bool init(const uint8_t* data, size_t size, int script) {
        d = data; len = size; id = script;
        const uint32_t cmap = table("cmap"), hhea = table("hhea"), head = table("head");
        hmtx = table("hmtx"); gsub = table("GSUB"); gpos = table("GPOS"); gdef = table("GDEF");
        if (!cmap || !hhea || !head || !hmtx || !gsub) return false;
        cmap12 = cmap + u32(cmap + 8);
        nHm = u16(hhea + 34); upem = u16(head + 18);
        if (!nHm || !upem || u16(cmap12) != 12) return false;
        plan();
        return true;
    }

    uint16_t glyph(uint32_t cp) const {
        uint32_t lo = 0, hi = u32(cmap12 + 12);
        while (lo < hi) {
            const uint32_t mid = (lo + hi) / 2, g = cmap12 + 16 + 12 * mid;
            if (cp < u32(g)) hi = mid;
            else if (cp > u32(g + 4)) lo = mid + 1;
            else return static_cast<uint16_t>(u32(g + 8) + cp - u32(g));
        }
        return 0;
    }

    int advance(uint16_t g) const { return u16(hmtx + 4u * std::min<uint32_t>(g, nHm - 1u)); }
    int unitsPerEm() const { return upem; }

    Buffer layout(const uint32_t* cps, size_t n) const {
        Buffer b;
        prepare(cps, n, b);
        if (id < Khmr)       indic(b);
        else if (id == Khmr) khmer(b);
        else if (id == Mymr) myanmar(b);
        else for (const Stage& s : stages) run(b, s, false);
        b.erase(std::remove_if(b.begin(), b.end(), [](const Item& g) { return g.cp == 0x200C || g.cp == 0x200D; }), b.end());
        position(b);
        return b;
    }

    // Tek yazıya ait parça -> çizim kodları
    void shape(const uint32_t* cps, size_t n, std::string& out) const {
        const Buffer b = layout(cps, n);
        const auto put = [&](uint32_t c) {
            out += static_cast<char>(0xF0 | (c >> 18));
            out += static_cast<char>(0x80 | ((c >> 12) & 0x3F));
            out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (c & 0x3F));
        };
        const auto q = [&](int v) { return (v * 256 + (v < 0 ? -upem : upem)) / (2 * upem); }; // yuvarlanmış 1/128 em
        int pen = 0, want = 0; // pen: çizim kodunun kalemi, want: olması gereken yer
        const auto move = [&](int to, int y) {
            int x = q(to - pen);
            if (x == 0 && y == 0) return;
            do {
                const int step = std::clamp(x, -128, 127);
                x -= step;
                pen += step * upem / 128;
                put(kMoveCode | static_cast<uint32_t>(step + 128) << 8 | static_cast<uint32_t>((x == 0 ? y : 0) + 128));
            } while (x != 0);
        };
        for (const Item& g : b) {
            move(want + g.dx, std::clamp(q(g.dy), -127, 127));
            put(kGlyphCode | static_cast<uint32_t>(id) << 10 | g.gid);
            pen += advance(g.gid);
            want += g.adv;
        }
        move(want, 0);
    }

private:
    struct Use   { uint16_t lookup; uint32_t mask; };
    struct Stage { std::vector<Use> uses; };

    const uint8_t* d = nullptr;
    size_t   len = 0;
    int      id = 0, upem = 1000;
    uint32_t cmap12 = 0, hmtx = 0, gsub = 0, gpos = 0, gdef = 0, nHm = 0;
    std::vector<Stage>    stages;                       // sırayla uygulanan harf birleştirme adımları
    std::vector<Use>      place;                        // konumlandırma
    std::vector<uint16_t> rphf, pref, blwf, pstf, vatu;
    mutable uint8_t       nextLig = 0;

    // ── Tablo okuma: sınır dışı okuma 0 verir ──
    uint32_t u16(uint32_t o) const { return o + 2 <= len ? static_cast<uint32_t>(d[o] << 8 | d[o + 1]) : 0; }
    int      s16(uint32_t o) const { return static_cast<int16_t>(u16(o)); }
    uint32_t u32(uint32_t o) const { return u16(o) << 16 | u16(o + 2); }
    static uint32_t tag(const char* t) { return static_cast<uint32_t>(static_cast<uint8_t>(t[0])) << 24 | static_cast<uint32_t>(t[1]) << 16 | static_cast<uint32_t>(t[2]) << 8 | static_cast<uint32_t>(t[3]); }
    uint32_t table(const char* t) const {
        for (uint32_t i = 0; i < u16(4); ++i) if (u32(12 + 16 * i) == tag(t)) return u32(20 + 16 * i);
        return 0;
    }

    int coverage(uint32_t o, uint32_t g) const {
        const uint32_t n = u16(o + 2);
        uint32_t lo = 0, hi = n;
        if (u16(o) == 1) {
            while (lo < hi) {
                const uint32_t mid = (lo + hi) / 2, v = u16(o + 4 + 2 * mid);
                if (g < v) hi = mid; else if (g > v) lo = mid + 1; else return static_cast<int>(mid);
            }
        } else if (u16(o) == 2) {
            while (lo < hi) {
                const uint32_t mid = (lo + hi) / 2, r = o + 4 + 6 * mid;
                if (g < u16(r)) hi = mid; else if (g > u16(r + 2)) lo = mid + 1; else return static_cast<int>(u16(r + 4) + g - u16(r));
            }
        }
        return -1;
    }

    uint32_t classOf(uint32_t o, uint32_t g) const {
        if (u16(o) == 1) {
            const uint32_t s = u16(o + 2);
            return g >= s && g < s + u16(o + 4) ? u16(o + 6 + 2 * (g - s)) : 0;
        }
        if (u16(o) != 2) return 0;
        uint32_t lo = 0, hi = u16(o + 2);
        while (lo < hi) {
            const uint32_t mid = (lo + hi) / 2, r = o + 4 + 6 * mid;
            if (g < u16(r)) hi = mid; else if (g > u16(r + 2)) lo = mid + 1; else return u16(r + 4);
        }
        return 0;
    }

    uint32_t glyphClass(uint32_t g) const { return gdef && u16(gdef + 4) ? classOf(gdef + u16(gdef + 4), g) : 0; }
    bool isMark(const Item& g) const { return glyphClass(g.gid) == 3; }

    // ── Yazı tipinin özellikleri ──
    std::vector<uint16_t> feature(uint32_t base, const char* name) const {
        static constexpr const char* kTags[kShaped][3] = {
            {"bng2", "beng", "DFLT"}, {"gur2", "guru", "DFLT"}, {"gjr2", "gujr", "DFLT"}, {"tml2", "taml", "DFLT"}, {"tel2", "telu", "DFLT"},
            {"knd2", "knda", "DFLT"}, {"mlm2", "mlym", "DFLT"}, {"sinh", "DFLT", "DFLT"}, {"khmr", "DFLT", "DFLT"}, {"mym2", "DFLT", "DFLT"},
            {"lao ", "DFLT", "DFLT"}};
        std::vector<uint16_t> out;
        if (!base) return out;
        const uint32_t sl = base + u16(base + 4), fl = base + u16(base + 6);
        uint32_t lang = 0;
        for (int k = 0; k < 3 && !lang; ++k) {
            for (uint32_t i = 0; i < u16(sl); ++i) {
                if (u32(sl + 2 + 6 * i) != tag(kTags[id][k])) continue;
                const uint32_t s = sl + u16(sl + 6 + 6 * i);
                if (u16(s)) lang = s + u16(s);
            }
        }
        for (uint32_t i = 0; lang && i < u16(lang + 4); ++i) {
            const uint32_t f = u16(lang + 6 + 2 * i);
            if (u32(fl + 2 + 6 * f) != tag(name)) continue;
            const uint32_t ft = fl + u16(fl + 6 + 6 * f);
            for (uint32_t k = 0; k < u16(ft + 2); ++k) out.push_back(static_cast<uint16_t>(u16(ft + 4 + 2 * k)));
        }
        return out;
    }

    void collect(uint32_t base, std::vector<Use>& to, const char* name, uint32_t mask) const {
        for (uint16_t l : feature(base, name)) {
            auto it = std::find_if(to.begin(), to.end(), [l](const Use& u) { return u.lookup == l; });
            if (it != to.end()) it->mask |= mask; else to.push_back({l, mask});
        }
    }

    void stage(std::initializer_list<std::pair<const char*, uint32_t>> list) {
        Stage s;
        for (const auto& f : list) collect(gsub, s.uses, f.first, f.second);
        std::sort(s.uses.begin(), s.uses.end(), [](const Use& a, const Use& b) { return a.lookup < b.lookup; });
        stages.push_back(std::move(s));
    }

    void plan() {
        stages.clear(); place.clear();
        stage({{"locl", mAll}, {"ccmp", mAll}});
        if (id < Khmr) {
            rphf = feature(gsub, "rphf"); pref = feature(gsub, "pref"); blwf = feature(gsub, "blwf");
            pstf = feature(gsub, "pstf"); vatu = feature(gsub, "vatu");
            stage({{"nukt", mAll}}); stage({{"akhn", mAll}}); stage({{"rphf", mRphf}}); stage({{"rkrf", mAll}}); stage({{"pref", mPref}});
            stage({{"blwf", mBlwf}}); stage({{"abvf", mAbvf}}); stage({{"half", mHalf}}); stage({{"pstf", mPstf}}); stage({{"vatu", mAll}}); stage({{"cjct", mAll}});
            stage({{"init", mInit}, {"pres", mAll}, {"abvs", mAll}, {"blws", mAll}, {"psts", mAll}, {"haln", mAll}, {"rlig", mAll}, {"calt", mAll}, {"clig", mAll}, {"rclt", mAll}});
        } else if (id == Khmr) {
            stage({{"pref", mPref}, {"blwf", mBlwf}, {"abvf", mAbvf}, {"pstf", mPstf}});
            stage({{"pres", mAll}, {"abvs", mAll}, {"blws", mAll}, {"psts", mAll}, {"clig", mAll}, {"rlig", mAll}, {"calt", mAll}});
        } else if (id == Mymr) {
            stage({{"rphf", mAll}}); stage({{"pref", mAll}}); stage({{"blwf", mAll}}); stage({{"pstf", mAll}});
            stage({{"pres", mAll}, {"abvs", mAll}, {"blws", mAll}, {"psts", mAll}, {"liga", mAll}, {"clig", mAll}, {"rlig", mAll}, {"calt", mAll}});
        } else {
            stage({{"liga", mAll}, {"clig", mAll}, {"rlig", mAll}, {"calt", mAll}});
        }
        for (const char* f : {"abvm", "blwm", "mark", "mkmk", "dist", "kern"}) collect(gpos, place, f, mAll);
        std::sort(place.begin(), place.end(), [](const Use& a, const Use& b) { return a.lookup < b.lookup; });
    }

    // ── Arama uygulama ──
    struct Ctx { Buffer& b; bool gposTable, perSyl; };

    uint32_t lookupAt(bool pos, uint32_t i) const {
        const uint32_t base = pos ? gpos : gsub, ll = base + u16(base + 8);
        return i < u16(ll) ? ll + u16(ll + 2 + 2 * i) : 0;
    }

    bool ignored(const Item& g, uint32_t lo) const {
        const uint32_t flag = u16(lo + 2);
        if (!(flag & 0xFF1E)) return false;
        const uint32_t c = glyphClass(g.gid);
        if ((c == 1 && (flag & 2)) || (c == 2 && (flag & 4)) || (c == 3 && (flag & 8))) return true;
        if (c != 3) return false;
        if (flag & 0x10) {
            const uint32_t sets = gdef + u16(gdef + 12), set = u16(lo + 6 + 2 * u16(lo + 4));
            return coverage(sets + u32(sets + 4 + 4 * set), g.gid) < 0;
        }
        return (flag >> 8) && classOf(gdef + u16(gdef + 10), g.gid) != (flag >> 8);
    }

    // Sıradaki / önceki hesaba katılan harf; yoksa -1
    int step(const Ctx& c, int i, int dir, uint32_t lo, uint8_t syl) const {
        for (i += dir; i >= 0 && i < static_cast<int>(c.b.size()); i += dir) {
            if (c.perSyl && c.b[i].syl != syl) return -1;
            if (!ignored(c.b[i], lo)) return i;
        }
        return -1;
    }

    // kind: 0 glif numarası, 1 sınıf, 2 kapsam tablosu (rel'e göre)
    bool matches(int kind, uint32_t value, uint32_t rel, uint32_t g) const {
        return kind == 0 ? value == g : kind == 1 ? classOf(rel, g) == value : coverage(rel + value, g) >= 0;
    }

    static constexpr int kMaxCtx = 32;

    // Bağlam kuralı: geri / girdi / ileri dizileri, sonra iç aramalar
    bool rule(Ctx& c, int i, uint32_t lo, int depth, int kind, uint32_t relB, uint32_t relI, uint32_t relL,
              uint32_t nb, uint32_t oB, uint32_t ni, uint32_t oI, uint32_t nl, uint32_t oL, uint32_t ns, uint32_t oS, int& next) const {
        if (ni == 0 || ni > static_cast<uint32_t>(kMaxCtx)) return false;
        const uint8_t syl = c.b[i].syl;
        std::vector<int> at{i};
        for (uint32_t k = 1; k < ni; ++k) {
            const int j = step(c, at.back(), 1, lo, syl);
            if (j < 0 || !matches(kind, u16(oI + 2 * (k - 1)), relI, c.b[j].gid)) return false;
            at.push_back(j);
        }
        int j = i;
        for (uint32_t k = 0; k < nb; ++k) {
            j = step(c, j, -1, lo, syl);
            if (j < 0 || !matches(kind, u16(oB + 2 * k), relB, c.b[j].gid)) return false;
        }
        j = at.back();
        for (uint32_t k = 0; k < nl; ++k) {
            j = step(c, j, 1, lo, syl);
            if (j < 0 || !matches(kind, u16(oL + 2 * k), relL, c.b[j].gid)) return false;
        }
        int end = at.back() + 1;
        for (uint32_t k = 0; k < ns; ++k) {
            const uint32_t seq = u16(oS + 4 * k), sub = u16(oS + 4 * k + 2);
            if (seq >= at.size()) continue;
            const int before = static_cast<int>(c.b.size());
            int dummy = 0;
            if (at[seq] >= before || !applyAt(c, sub, at[seq], depth + 1, dummy)) continue;
            const int delta = static_cast<int>(c.b.size()) - before;
            if (delta == 0) continue;
            end += delta;
            if (delta > 0) {
                for (size_t m = seq + 1; m < at.size(); ++m) at[m] += delta;
                for (int m = 0; m < delta; ++m) at.insert(at.begin() + static_cast<ptrdiff_t>(seq + 1 + m), at[seq] + 1 + m);
            } else {
                const size_t gone = std::min(at.size() - seq - 1, static_cast<size_t>(-delta));
                at.erase(at.begin() + static_cast<ptrdiff_t>(seq + 1), at.begin() + static_cast<ptrdiff_t>(seq + 1 + gone));
                for (size_t m = seq + 1; m < at.size(); ++m) at[m] += delta;
            }
        }
        next = std::max(end, i + 1);
        return true;
    }

    bool context(Ctx& c, int i, uint32_t lo, uint32_t t, bool chain, int depth, int& next) const {
        const uint32_t fmt = u16(t), g = c.b[i].gid;
        if (fmt == 3) {
            if (!chain) {
                const uint32_t ni = u16(t + 2), ns = u16(t + 4);
                if (!matches(2, u16(t + 6), t, g)) return false;
                return rule(c, i, lo, depth, 2, t, t, t, 0, 0, ni, t + 8, 0, 0, ns, t + 6 + 2 * ni, next);
            }
            const uint32_t nb = u16(t + 2), oB = t + 4, ni = u16(oB + 2 * nb), oI = oB + 2 * nb + 2, nl = u16(oI + 2 * ni), oL = oI + 2 * ni + 2,
                           ns = u16(oL + 2 * nl), oS = oL + 2 * nl + 2;
            if (!ni || !matches(2, u16(oI), t, g)) return false;
            return rule(c, i, lo, depth, 2, t, t, t, nb, oB, ni, oI + 2, nl, oL, ns, oS, next);
        }
        const int cov = coverage(t + u16(t + 2), g);
        if (cov < 0 || (fmt != 1 && fmt != 2)) return false;
        const int kind = fmt == 1 ? 0 : 1;
        const uint32_t defB = t + u16(t + 4), defI = fmt == 2 ? t + u16(t + (chain ? 6 : 4)) : 0, defL = t + u16(t + 8);
        const uint32_t sets = t + (fmt == 1 ? 4 : chain ? 10 : 6), si = fmt == 1 ? static_cast<uint32_t>(cov) : classOf(defI, g);
        if (si >= u16(sets) || !u16(sets + 2 + 2 * si)) return false;
        const uint32_t set = t + u16(sets + 2 + 2 * si);
        for (uint32_t r = 0; r < u16(set); ++r) {
            const uint32_t o = set + u16(set + 2 + 2 * r);
            if (!chain) {
                const uint32_t ni = u16(o);
                if (rule(c, i, lo, depth, kind, 0, defI, 0, 0, 0, ni, o + 4, 0, 0, u16(o + 2), o + 4 + 2 * (ni ? ni - 1 : 0), next)) return true;
                continue;
            }
            const uint32_t nb = u16(o), oB = o + 2, ni = u16(oB + 2 * nb), oI = oB + 2 * nb + 2, nl = u16(oI + 2 * (ni ? ni - 1 : 0)),
                           oL = oI + 2 * (ni ? ni - 1 : 0) + 2, ns = u16(oL + 2 * nl), oS = oL + 2 * nl + 2;
            if (rule(c, i, lo, depth, kind, defB, defI, defL, nb, oB, ni, oI, nl, oL, ns, oS, next)) return true;
        }
        return false;
    }

    bool ligature(Ctx& c, int i, uint32_t lo, uint32_t t) const {
        const int cov = coverage(t + u16(t + 2), c.b[i].gid);
        if (cov < 0) return false;
        const uint32_t set = t + u16(t + 6 + 2 * static_cast<uint32_t>(cov));
        for (uint32_t k = 0; k < u16(set); ++k) {
            const uint32_t lig = set + u16(set + 2 + 2 * k), n = u16(lig + 2);
            if (n == 0 || n > static_cast<uint32_t>(kMaxCtx)) continue;
            int at[kMaxCtx] = {i};
            bool ok = true;
            for (uint32_t m = 1; m < n && ok; ++m) {
                at[m] = step(c, at[m - 1], 1, lo, c.b[i].syl);
                ok = at[m] >= 0 && c.b[at[m]].gid == u16(lig + 4 + 2 * (m - 1));
            }
            if (!ok) continue;
            Item& g = c.b[i];
            const uint32_t glyphClassBefore = glyphClass(g.gid);
            g.gid = static_cast<uint16_t>(u16(lig));
            g.sub = true;
            if (n > 1) {
                // Aradaki işaretler hangi parçanın üstünde? Yalnız işaretlerden ya da harf + işaretlerden oluşan birleşim parça tutmaz
                const auto comps = [](const Item& x) -> int { return x.ligId && !x.ligComp && x.ligCount ? x.ligCount : 1; };
                bool restMarks = true;
                int total = comps(g), last = total, lastId = g.ligId;
                for (uint32_t m = 1; m < n; ++m) restMarks = restMarks && isMark(c.b[at[m]]);
                const bool markLig = restMarks && glyphClassBefore == 3, keeps = !(restMarks && (glyphClassBefore == 1 || glyphClassBefore == 3));
                if (keeps) nextLig = static_cast<uint8_t>(nextLig % 250 + 1);
                const auto move = [&](Item& x) {
                    const int own = x.ligComp ? x.ligComp : last;
                    x.ligId = nextLig; x.ligComp = static_cast<uint8_t>(total - last + std::min(own, last));
                };
                for (uint32_t m = 1; m < n; ++m) {
                    if (keeps) for (int j = at[m - 1] + 1; j < at[m]; ++j) move(c.b[j]);
                    lastId = c.b[at[m]].ligId; last = comps(c.b[at[m]]); total += last;
                }
                if (!markLig && keeps && lastId)
                    for (int j = at[n - 1] + 1; j < static_cast<int>(c.b.size()) && c.b[j].ligId == lastId && c.b[j].ligComp; ++j) move(c.b[j]);
                g.lig = true; g.mult = false;
                if (keeps) { g.ligId = nextLig; g.ligComp = 0; g.ligCount = static_cast<uint8_t>(total); }
                for (uint32_t m = n; m-- > 1;) c.b.erase(c.b.begin() + at[m]);
            }
            return true;
        }
        return false;
    }

    struct Value { int x = 0, y = 0, adv = 0; };
    Value value(uint32_t o, uint32_t fmt) const {
        Value v;
        if (fmt & 1) { v.x = s16(o); o += 2; }
        if (fmt & 2) { v.y = s16(o); o += 2; }
        if (fmt & 4) v.adv = s16(o);
        return v;
    }
    static uint32_t valueSize(uint32_t fmt) { uint32_t n = 0; for (; fmt; fmt &= fmt - 1) n += 2; return n; }
    static void add(Item& g, const Value& v) { g.dx += v.x; g.dy += v.y; g.adv += v.adv; }

    bool attach(Ctx& c, int i, int j, uint32_t markArr, uint32_t mi, uint32_t anchors, uint32_t row, uint32_t classes) const {
        const uint32_t cls = u16(markArr + 2 + 4 * mi), ma = markArr + u16(markArr + 4 + 4 * mi), off = u16(row + 2 * cls);
        if (cls >= classes || !off) return false;
        c.b[i].dx = s16(anchors + off + 2) - s16(ma + 2);
        c.b[i].dy = s16(anchors + off + 4) - s16(ma + 4);
        c.b[i].attach = j - i;
        return true;
    }

    bool place1(Ctx& c, int i, uint32_t lo, uint32_t type, uint32_t t, int depth, int& next) const {
        const uint32_t g = c.b[i].gid, fmt = u16(t);
        next = i + 1;
        if (type == 7 || type == 8) return context(c, i, lo, t, type == 8, depth, next);
        const int cov = coverage(t + u16(t + 2), g);
        if (cov < 0) return false;
        const uint32_t ci = static_cast<uint32_t>(cov);
        if (type == 1) {
            const uint32_t vf = u16(t + 4);
            add(c.b[i], value(fmt == 1 ? t + 6 : t + 8 + ci * valueSize(vf), vf));
            return true;
        }
        if (type == 2) {
            const int j = step(c, i, 1, lo, c.b[i].syl);
            if (j < 0) return false;
            const uint32_t f1 = u16(t + 4), f2 = u16(t + 6), s1 = valueSize(f1), s2 = valueSize(f2), g2 = c.b[j].gid;
            uint32_t rec = 0;
            if (fmt == 1) {
                const uint32_t set = t + u16(t + 10 + 2 * ci);
                for (uint32_t k = 0; k < u16(set) && !rec; ++k) {
                    const uint32_t o = set + 2 + k * (2 + s1 + s2);
                    if (u16(o) == g2) rec = o + 2;
                }
            } else {
                const uint32_t c1 = classOf(t + u16(t + 8), g), c2 = classOf(t + u16(t + 10), g2), n1 = u16(t + 12), n2 = u16(t + 14);
                if (c1 < n1 && c2 < n2) rec = t + 16 + (c1 * n2 + c2) * (s1 + s2);
            }
            if (!rec) return false;
            add(c.b[i], value(rec, f1));
            add(c.b[j], value(rec + s1, f2));
            next = f2 ? j + 1 : j;
            return true;
        }
        if (type < 4 || type > 6) return false;
        const uint32_t classes = u16(t + 6), marks = t + u16(t + 8), bases = t + u16(t + 10);
        int j = i;
        if (type == 6) {
            do { if (--j < 0) return false; } while (ignoredMark(c.b[j], lo));
            if (!isMark(c.b[j])) return false;
            const Item &a = c.b[i], &b = c.b[j];
            const bool same = a.ligId == b.ligId ? (a.ligId == 0 || a.ligComp == b.ligComp) : ((a.ligId > 0 && !a.ligComp) || (b.ligId > 0 && !b.ligComp));
            if (!same) return false;
        } else {
            do { if (--j < 0) return false; } while (isMark(c.b[j]));
        }
        const int bc = coverage(t + u16(t + 4), c.b[j].gid);
        if (bc < 0) return false;
        const uint32_t bi = static_cast<uint32_t>(bc);
        if (type != 5) return attach(c, i, j, marks, ci, bases, bases + 2 + 2 * classes * bi, classes);
        const uint32_t la = bases + u16(bases + 2 + 2 * bi), n = u16(la);
        if (!n) return false;
        const uint32_t comp = c.b[i].ligId && c.b[i].ligId == c.b[j].ligId && c.b[i].ligComp ? std::min<uint32_t>(c.b[i].ligComp, n) - 1 : n - 1;
        return attach(c, i, j, marks, ci, la, la + 2 + 2 * classes * comp, classes);
    }
    bool ignoredMark(const Item& g, uint32_t lo) const { return isMark(g) && ignored(g, lo); }

    bool applyAt(Ctx& c, uint32_t index, int i, int depth, int& next) const {
        const uint32_t lo = lookupAt(c.gposTable, index);
        if (!lo || depth > 6 || ignored(c.b[i], lo)) return false;
        for (uint32_t k = 0; k < u16(lo + 4); ++k) {
            uint32_t type = u16(lo), t = lo + u16(lo + 6 + 2 * k);
            if (type == (c.gposTable ? 9u : 7u)) { type = u16(t + 2); t += u32(t + 4); }
            if (c.gposTable) {
                if (place1(c, i, lo, type, t, depth, next)) return true;
                continue;
            }
            next = i + 1;
            const uint32_t g = c.b[i].gid;
            if (type == 5 || type == 6) {
                if (context(c, i, lo, t, type == 6, depth, next)) return true;
            } else if (type == 4) {
                if (ligature(c, i, lo, t)) return true;
            } else if (type == 1 || type == 2) {
                const int cov = coverage(t + u16(t + 2), g);
                if (cov < 0) continue;
                if (type == 1) {
                    c.b[i].gid = static_cast<uint16_t>(u16(t) == 1 ? g + u16(t + 4) : u16(t + 6 + 2 * static_cast<uint32_t>(cov)));
                    c.b[i].sub = true;
                    return true;
                }
                const uint32_t seq = t + u16(t + 6 + 2 * static_cast<uint32_t>(cov)), n = u16(seq);
                Item base = c.b[i];
                base.sub = true;
                if (n == 0) { c.b.erase(c.b.begin() + i); next = i; return true; }
                if (n > 1) base.mult = true;
                base.gid = static_cast<uint16_t>(u16(seq + 2));
                c.b[i] = base;
                for (uint32_t m = 1; m < n; ++m) {
                    base.gid = static_cast<uint16_t>(u16(seq + 2 + 2 * m));
                    c.b.insert(c.b.begin() + i + static_cast<int>(m), base);
                }
                next = i + static_cast<int>(n);
                return true;
            }
        }
        return false;
    }

    void run(Buffer& b, const Stage& s, bool perSyl) const {
        Ctx c{b, false, perSyl};
        for (const Use& u : s.uses) {
            for (int i = 0; i < static_cast<int>(b.size());) {
                int next = i + 1;
                if ((b[i].mask & u.mask) && applyAt(c, u.lookup, i, 0, next)) i = std::max(next, 0); else ++i;
            }
        }
    }

    // Bu harf dizisi verilen özelliklerden biriyle birleşir mi?
    bool would(const std::vector<uint16_t>& lookups, const uint16_t* g, uint32_t n, bool zeroCtx) const {
        for (uint16_t li : lookups) {
            const uint32_t lo = lookupAt(false, li);
            for (uint32_t k = 0; lo && k < u16(lo + 4); ++k) {
                uint32_t type = u16(lo), t = lo + u16(lo + 6 + 2 * k);
                if (type == 7) { type = u16(t + 2); t += u32(t + 4); }
                if (type == 6 && u16(t) == 3) {
                    const uint32_t nb = u16(t + 2), oI = t + 4 + 2 * nb, ni = u16(oI), nl = u16(oI + 2 + 2 * ni);
                    if (ni != n || (zeroCtx && (nb || nl))) continue;
                    bool ok = true;
                    for (uint32_t m = 0; m < n && ok; ++m) ok = coverage(t + u16(oI + 2 + 2 * m), g[m]) >= 0;
                    if (ok) return true;
                    continue;
                }
                if (type == 5 || type == 6) {
                    Buffer b(n);
                    for (uint32_t m = 0; m < n; ++m) b[m].gid = g[m];
                    Ctx c{b, false, false};
                    int next = 0;
                    if (context(c, 0, lo, t, type == 6, 0, next) && next >= 1) return true;
                    continue;
                }
                const int cov = coverage(t + u16(t + 2), g[0]);
                if (cov < 0) continue;
                if (type == 1 || type == 2) { if (n == 1) return true; continue; }
                if (type != 4) continue;
                const uint32_t set = t + u16(t + 6 + 2 * static_cast<uint32_t>(cov));
                for (uint32_t m = 0; m < u16(set); ++m) {
                    const uint32_t lig = set + u16(set + 2 + 2 * m);
                    if (u16(lig + 2) != n) continue;
                    bool ok = true;
                    for (uint32_t q = 1; q < n && ok; ++q) ok = u16(lig + 4 + 2 * (q - 1)) == g[q];
                    if (ok) return true;
                }
            }
        }
        return false;
    }

    // ── Metin -> glif ──
    void prepare(const uint32_t* cps, size_t n, Buffer& b) const {
        b.reserve(n + 8);
        const auto push = [&](uint32_t cp, uint16_t g) { Item it; it.cp = cp; it.gid = g; b.push_back(it); };
        for (size_t i = 0; i < n; ++i) {
            const uint32_t cp = cps[i];
            if (cp == 0x200C || cp == 0x200D) { push(cp, glyph(cp) ? glyph(cp) : glyph(0x20)); continue; }
            if (id == Laoo && cp == 0x0EB3) { // ຳ: halkası ton işaretinin altına girer
                size_t k = b.size();
                while (k > 0 && b[k - 1].cp >= 0x0EC8 && b[k - 1].cp <= 0x0ECC) --k;
                Item ring; ring.cp = 0x0ECD; ring.gid = glyph(0x0ECD);
                b.insert(b.begin() + static_cast<ptrdiff_t>(k), ring);
                push(0x0EB2, glyph(0x0EB2));
                continue;
            }
            if (id == Mymr && cp == 0x1037 && !b.empty() && b.back().cp == 0x103A) { // standart sıra: alt nokta önce
                b.pop_back();
                push(cp, glyph(cp));
                push(0x103A, glyph(0x103A));
                continue;
            }
            uint32_t part[3] = {};
            split(cp, part);
            const uint16_t a = part[0] ? glyph(part[0]) : 0, c2 = part[1] ? glyph(part[1]) : 0, c3 = part[2] ? glyph(part[2]) : 0;
            if (a && c2 && (c3 || !part[2])) {
                push(part[0], a);
                push(part[1], c2);
                if (c3) push(part[2], c3);
            } else {
                push(cp, glyph(cp));
            }
        }
        if (id == Beng || id == Guru) { // tek kodlu noktalı harf yazı tipinde yoksa
            for (size_t i = 0; i < b.size(); ++i) {
                if (b[i].gid) continue;
                static constexpr uint16_t k[][2] = {{0x09DC, 0x09A1}, {0x09DD, 0x09A2}, {0x09DF, 0x09AF}, {0x0A33, 0x0A32}, {0x0A36, 0x0A38},
                                                    {0x0A59, 0x0A16}, {0x0A5A, 0x0A17}, {0x0A5B, 0x0A1C}, {0x0A5E, 0x0A2B}};
                for (const auto& e : k) if (b[i].cp == e[0]) {
                    b[i].cp = e[1]; b[i].gid = glyph(e[1]);
                    Item nukta; nukta.cp = id == Beng ? 0x09BC : 0x0A3C; nukta.gid = glyph(nukta.cp);
                    b.insert(b.begin() + static_cast<ptrdiff_t>(i) + 1, nukta);
                    break;
                }
            }
        }
    }

    static void split(uint32_t cp, uint32_t (&o)[3]) {
        static constexpr uint16_t k[][4] = {
            {0x09CB, 0x09C7, 0x09BE, 0}, {0x09CC, 0x09C7, 0x09D7, 0}, {0x0BCA, 0x0BC6, 0x0BBE, 0}, {0x0BCB, 0x0BC7, 0x0BBE, 0}, {0x0BCC, 0x0BC6, 0x0BD7, 0},
            {0x0C48, 0x0C46, 0x0C56, 0}, {0x0CC0, 0x0CBF, 0x0CD5, 0}, {0x0CC7, 0x0CC6, 0x0CD5, 0}, {0x0CC8, 0x0CC6, 0x0CD6, 0}, {0x0CCA, 0x0CC6, 0x0CC2, 0},
            {0x0CCB, 0x0CC6, 0x0CC2, 0x0CD5}, {0x0D4A, 0x0D46, 0x0D3E, 0}, {0x0D4B, 0x0D47, 0x0D3E, 0}, {0x0D4C, 0x0D46, 0x0D57, 0},
            {0x0DDA, 0x0DD9, 0x0DCA, 0}, {0x0DDC, 0x0DD9, 0x0DCF, 0}, {0x0DDD, 0x0DD9, 0x0DCF, 0x0DCA}, {0x0DDE, 0x0DD9, 0x0DDF, 0},
            // Kmerce: sol parça ayrılır, kalanını yazı tipi kendi çevirir
            {0x17BE, 0x17C1, 0x17BE, 0}, {0x17BF, 0x17C1, 0x17BF, 0}, {0x17C0, 0x17C1, 0x17C0, 0}, {0x17C4, 0x17C1, 0x17C4, 0}, {0x17C5, 0x17C1, 0x17C5, 0}};
        for (const auto& e : k) if (e[0] == cp) { o[0] = e[1]; o[1] = e[2]; o[2] = e[3]; return; }
    }

    static void rotate(Buffer& b, size_t from, size_t to) { // from'daki harf to'ya taşınır, aradakiler kayar
        if (from < to) std::rotate(b.begin() + static_cast<ptrdiff_t>(from), b.begin() + static_cast<ptrdiff_t>(from) + 1, b.begin() + static_cast<ptrdiff_t>(to) + 1);
        else           std::rotate(b.begin() + static_cast<ptrdiff_t>(to), b.begin() + static_cast<ptrdiff_t>(from), b.begin() + static_cast<ptrdiff_t>(from) + 1);
    }

    static bool joiner(const Item& g)    { return g.cat == ZWJ || g.cat == ZWNJ; }
    static bool consonant(const Item& g) { return g.cat == C || g.cat == Ra || g.cat == V || g.cat == CM; }
    static bool halant(const Item& g)    { return g.cat == H && !g.lig; }
    static bool formed(const Item& g)    { return g.lig && !g.mult; }

    // ── Hint yazıları ──
    static uint32_t virama(int id) { return id == Sinh ? 0x0DCA : 0x09CD + 0x80u * static_cast<uint32_t>(id < Taml ? id : id + 1); }

    void indicClass(Item& g) const {
        const uint32_t cp = g.cp;
        g.cat = X; g.pos = pEnd;
        if (cp == 0x200C) { g.cat = ZWNJ; return; }
        if (cp == 0x200D) { g.cat = ZWJ; return; }
        if (scriptOf(cp) != id) return;
        char side = 0; // işaretin yeri: L sol, R sağ, T üst, B alt
        if (id == Sinh) {
            if (cp <= 0x0D83) g.cat = SM;
            else if (cp <= 0x0D96) g.cat = V;
            else if (cp <= 0x0DC6) g.cat = cp == 0x0DBB ? Ra : C;
            else if (cp == 0x0DCA) g.cat = H;
            else if (cp >= 0x0DCF && cp <= 0x0DDF) side = cp == 0x0DD9 || cp == 0x0DDB ? 'L' : cp == 0x0DD2 || cp == 0x0DD3 ? 'T' : cp == 0x0DD4 || cp == 0x0DD6 ? 'B' : 'R';
            else if (cp == 0x0DF2 || cp == 0x0DF3) side = 'R';
        } else {
            const uint32_t o = cp & 0x7F;
            if (o <= 0x04 && !(id == Beng && o == 0)) g.cat = SM;
            else if (o <= 0x14 || o == 0x60 || o == 0x61) g.cat = V;
            else if (o <= 0x39 || (o >= 0x58 && o <= 0x5F)) g.cat = o == 0x30 ? Ra : C;
            else if (o == 0x3C && id != Mlym) g.cat = N;
            else if (o == 0x4D) g.cat = H;
            else if (o == 0x4E) g.cat = id == Mlym ? Repha : C;
            else if ((o >= 0x3E && o <= 0x4C) || (o >= 0x55 && o <= 0x57) || o == 0x62 || o == 0x63) {
                static constexpr const char* k[] = { // 3E..4C, 55..57, 62, 63
                    "RLRBBBBRRLLRRRR" "RRR" "BB", "RLRBBBBTTTTTTTT" "RRR" "BB", "RLRBBBBTTTTRRRR" "RRR" "BB", "RRTRRRRRLLLRRRR" "RRR" "BB",
                    "TTTRRRRTTTTTTTT" "TBB" "BB", "RTRRRRRTTTTTTTT" "RRR" "BB", "RRRRRBBRLLLRRRR" "RRR" "BB"};
                side = k[id][o <= 0x4C ? o - 0x3E : o <= 0x57 ? 15 + o - 0x55 : 18 + o - 0x62];
            } else if (id == Beng && (o == 0x70 || o == 0x71)) g.cat = o == 0x70 ? Ra : C;
            else if (id == Guru && (o == 0x70 || o == 0x71)) g.cat = SM;
            else if (id == Guru && (o == 0x72 || o == 0x73)) g.cat = C;
            else if (id == Guru && o == 0x75) g.cat = CM;
            else if (id == Mlym && o >= 0x7A) g.cat = C;
        }
        if (g.cat == SM) g.pos = pSmvd;
        if (g.cat == C || g.cat == Ra || g.cat == V || g.cat == CM) g.pos = pBase;
        if (!side) return;
        g.cat = M;
        switch (side) {
            case 'L': g.pos = pPreM; break;
            case 'R': g.pos = id == Telu ? (cp <= 0x0C42 ? pBeforeSub : pAfterSub) : id == Knda ? (cp < 0x0CC3 || cp > 0x0CD6 ? pBeforeSub : pAfterSub)
                            : id == Sinh ? pAfterSub : pAfterPost; break;
            case 'T': g.pos = id == Guru ? pAfterPost : id == Telu || id == Knda ? pBeforeSub : pAfterSub; break;
            default:  g.pos = id == Guru || id == Gujr || id == Taml || id == Mlym ? pAfterPost : id == Telu || id == Knda ? pBeforeSub : pAfterSub; break;
        }
    }

    // Hecenin bittiği yer
    size_t indicSyllable(const Buffer& b, size_t i) const {
        const size_t n = b.size();
        const auto is = [&](size_t k, int cat) { return k < n && b[k].cat == cat; };
        const auto cons = [&](size_t k) { return k < n && (b[k].cat == C || b[k].cat == Ra); };
        const auto nukta = [&](size_t k) { while (is(k, N)) ++k; return k; };
        size_t k = i;
        if (is(k, Repha)) ++k;
        if (is(k, Ra) && is(k + 1, H) && (is(k + 2, V) || (is(k + 2, ZWJ) && is(k + 3, V)))) k += is(k + 2, V) ? 2 : 3; // reph + bağımsız sesli
        if (is(k, V) || cons(k)) {
            k = nukta(k + 1);
            if (is(k, ZWJ) && !is(k + 1, H)) k = nukta(k + 1);
            while (true) { // (virama + ünsüz)*
                size_t j = k;
                if (is(j, ZWJ) || is(j, ZWNJ)) ++j;
                if (!is(j, H)) break;
                ++j;
                if (is(j, ZWJ)) j = nukta(j + 1);
                if (!cons(j)) break;
                k = nukta(j + 1);
            }
        }
        if (is(k, CM)) ++k;
        const size_t before = k;
        if (is(k, H)) {
            ++k;
            if (is(k, ZWJ) || is(k, ZWNJ)) ++k;
        } else {
            if ((is(k, ZWJ) || is(k, ZWNJ)) && is(k + 1, H)) k += 2;
            else while (true) {
                size_t j = k;
                while (is(j, ZWJ) || is(j, ZWNJ)) ++j;
                if (!is(j, M)) break;
                k = nukta(j + 1);
                if (is(k, H)) ++k;
            }
        }
        if ((is(k, ZWJ) || is(k, ZWNJ)) && is(k + 1, SM)) ++k;
        while (is(k, SM)) ++k;
        if (k > before && is(k, ZWNJ)) ++k;
        return std::max(k, i + 1);
    }

    void sortByPos(Buffer& b, size_t s, size_t e) const {
        std::stable_sort(b.begin() + static_cast<ptrdiff_t>(s), b.begin() + static_cast<ptrdiff_t>(e), [](const Item& x, const Item& y) { return x.pos < y.pos; });
    }

    void indic(Buffer& b) const {
        run(b, stages[0], false);
        for (Item& g : b) indicClass(g);
        const uint16_t vg = glyph(virama(id));
        const bool zero = id != Mlym;
        for (Item& g : b) {
            if (g.cat != C && g.cat != Ra) continue;
            const uint16_t a[3] = {vg, g.gid, vg};
            if (would(blwf, a, 2, zero) || would(blwf, a + 1, 2, zero) || would(vatu, a, 2, zero) || would(vatu, a + 1, 2, zero)) g.pos = pBelow;
            else if (would(pstf, a, 2, zero) || would(pstf, a + 1, 2, zero) || would(pref, a, 2, zero) || would(pref, a + 1, 2, zero)) g.pos = pPost;
        }
        uint8_t syl = 0;
        for (size_t s = 0; s < b.size();) {
            const size_t e = indicSyllable(b, s);
            syl = static_cast<uint8_t>(syl % 250 + 1);
            for (size_t k = s; k < e; ++k) b[k].syl = syl;
            indicFirst(b, s, e);
            s = e;
        }
        for (size_t k = 1; k + 1 < stages.size(); ++k) run(b, stages[k], true);
        for (size_t s = 0; s < b.size();) {
            size_t e = s + 1;
            while (e < b.size() && b[e].syl == b[s].syl) ++e;
            indicFinal(b, s, e);
            s = e;
        }
        run(b, stages.back(), true);
    }

    void indicFirst(Buffer& b, size_t start, size_t end) const {
        const bool zero = id != Mlym, explicitReph = id == Telu || id == Sinh;
        bool anyCons = false;
        for (size_t i = start; i < end; ++i) anyCons = anyCons || consonant(b[i]);
        if (!anyCons) return;
        size_t base = end, limit = start;
        bool reph = false;
        if (!rphf.empty() && start + 3 <= end && b[start].cat == Ra && b[start + 1].cat == H && (explicitReph ? b[start + 2].cat == ZWJ : !joiner(b[start + 2]))) {
            const uint16_t g[3] = {b[start].gid, b[start + 1].gid, b[start + 2].gid};
            if (would(rphf, g, 2, zero) || (explicitReph && would(rphf, g, 3, zero))) {
                limit += 2;
                while (limit < end && joiner(b[limit])) ++limit;
                base = start; reph = true;
            }
        } else if (b[start].cat == Repha) {
            ++limit;
            while (limit < end && joiner(b[limit])) ++limit;
            base = start; reph = true;
        }
        if (id == Sinh) {
            if (!reph) base = limit;
            for (size_t i = limit; i < end; ++i) {
                if (!consonant(b[i])) continue;
                if (limit < i && b[i - 1].cat == ZWJ) break;
                base = i;
            }
            for (size_t i = base + 1; i < end; ++i) if (consonant(b[i])) b[i].pos = pBelow;
        } else {
            bool below = false;
            for (size_t i = end; i-- > limit;) {
                if (consonant(b[i])) {
                    base = i;
                    if (b[i].pos != pBelow && (b[i].pos != pPost || below)) break;
                    if (b[i].pos == pBelow) below = true;
                } else if (start < i && b[i].cat == ZWJ && b[i - 1].cat == H) break;
            }
        }
        if (reph && base == start && limit - base <= 2) reph = false;
        for (size_t i = start; i < base; ++i) b[i].pos = std::min<uint8_t>(pPreC, b[i].pos);
        if (base < end) b[base].pos = pBase;
        if (reph) b[start].pos = pReph;

        uint8_t last = pStart;
        for (size_t i = start; i < end; ++i) {
            if (joiner(b[i]) || b[i].cat == N || b[i].cat == CM || b[i].cat == H) {
                b[i].pos = last;
                if (b[i].cat == H && last == pPreM) {
                    for (size_t j = i; j > start; --j) if (b[j - 1].pos != pPreM) { b[i].pos = b[j - 1].pos; break; }
                }
            } else if (b[i].pos != pSmvd) {
                last = b[i].pos;
            }
        }
        size_t prev = base;
        for (size_t i = base + 1; i < end; ++i) {
            if (consonant(b[i])) {
                for (size_t j = prev + 1; j < i; ++j) if (b[j].pos < pSmvd) b[j].pos = b[i].pos;
                prev = i;
            } else if (b[i].cat == M) prev = i;
        }
        sortByPos(b, start, end);
        size_t leftA = end, leftZ = end;
        base = end;
        for (size_t i = start; i < end; ++i) {
            if (b[i].pos == pBase) { base = i; break; }
            if (b[i].pos == pPreM) { if (leftA == end) leftA = i; leftZ = i; }
        }
        if (leftA < leftZ) std::reverse(b.begin() + static_cast<ptrdiff_t>(leftA), b.begin() + static_cast<ptrdiff_t>(leftZ) + 1);

        for (size_t i = start; i < end && b[i].pos == pReph; ++i) b[i].mask |= mRphf;
        const uint32_t pre = mHalf | (id == Telu || id == Knda ? 0u : static_cast<uint32_t>(mBlwf));
        for (size_t i = start; i < base; ++i) b[i].mask |= pre;
        for (size_t i = base + 1; i < end; ++i) b[i].mask |= mBlwf | mAbvf | mPstf;
        if (!pref.empty() && base + 2 < end) {
            for (size_t i = base + 1; i + 1 < end; ++i) {
                const uint16_t g[2] = {b[i].gid, b[i + 1].gid};
                if (would(pref, g, 2, zero)) { b[i].mask |= mPref; b[i + 1].mask |= mPref; break; }
            }
        }
        for (size_t i = start + 1; i < end; ++i) {
            if (b[i].cat != ZWNJ) continue;
            size_t j = i;
            do { --j; b[j].mask &= ~static_cast<uint32_t>(mHalf); } while (j > start && !consonant(b[j]));
        }
    }

    void indicFinal(Buffer& b, size_t start, size_t end) const {
        const uint16_t vg = glyph(virama(id));
        for (size_t i = start; i < end; ++i) if (b[i].gid == vg && b[i].lig && b[i].mult) { b[i].cat = H; b[i].lig = b[i].mult = false; }
        bool tryPref = !pref.empty();
        size_t base = start;
        for (; base < end; ++base) {
            if (b[base].pos < pBase) continue;
            if (tryPref && base + 1 < end) {
                for (size_t i = base + 1; i < end; ++i) {
                    if (!(b[i].mask & mPref)) continue;
                    if (!(b[i].sub && formed(b[i]))) {
                        base = i;
                        while (base < end && halant(b[base])) ++base;
                        if (base < end) b[base].pos = pBase;
                        tryPref = false;
                    }
                    break;
                }
                if (base == end) break;
            }
            if (id == Mlym) {
                for (size_t i = base + 1; i < end; ++i) {
                    while (i < end && joiner(b[i])) ++i;
                    if (i == end || !halant(b[i])) break;
                    ++i;
                    while (i < end && joiner(b[i])) ++i;
                    if (i < end && consonant(b[i]) && b[i].pos == pBelow) { base = i; b[base].pos = pBase; }
                }
            }
            if (start < base && b[base].pos > pBase) --base;
            break;
        }
        if (base == end && start < base && b[base - 1].cat == ZWJ) --base;
        if (base < end) while (start < base && (b[base].cat == N || halant(b[base]))) --base;

        // Soldaki sesli işaret, birleşmemiş virama'dan sonraya gelir
        if (start + 1 < end && start < base) {
            size_t to = base == end ? base - 2 : base - 1;
            if (id == Sinh) { // ZWJ ile bağlanan ünsüzler taban harften sonradır: son ünsüzden önceki son görünür virama
                size_t k = end;
                while (k > start && !consonant(b[k - 1])) --k;
                while (k > start && !halant(b[k - 1])) --k;
                to = k > start ? k - 1 : start;
            } else if (id != Mlym && id != Taml) {
                while (true) {
                    while (to > start && !(b[to].cat == M || halant(b[to]))) --to;
                    if (halant(b[to]) && b[to].pos != pPreM) {
                        if (to + 1 < end && b[to + 1].cat == ZWJ && to > start) { --to; continue; }
                    } else to = start;
                    break;
                }
            }
            if (start < to && b[to].pos != pPreM) {
                for (size_t i = to; i > start; --i) {
                    if (b[i - 1].pos != pPreM) continue;
                    const size_t old = i - 1;
                    if (old < base && base <= to) --base;
                    rotate(b, old, to);
                    --to;
                }
            }
        }

        // Reph (hece başındaki r)
        if (start + 1 < end && b[start].pos == pReph && ((b[start].cat == Repha) != formed(b[start]))) {
            const auto afterHalant = [&](size_t& to) {
                to = start + 1;
                while (to < base && !halant(b[to])) ++to;
                if (to >= base) return false;
                if (to + 1 < base && joiner(b[to + 1])) ++to;
                return true;
            };
            size_t to = 0;
            const uint8_t where = id == Beng ? pAfterSub : id == Guru ? pBeforeSub : id == Gujr ? pBeforePost : id == Mlym ? pAfterMain : pAfterPost;
            bool found = false;
            if (id == Sinh) { // ilk sesli işaretin ya da görünür virama'nın hemen önüne
                to = start + 1;
                while (to < end && !((b[to].cat == M && b[to].pos != pPreM) || b[to].cat == SM || halant(b[to]))) ++to;
                --to;
                found = true;
            } else if (where != pAfterPost) {
                found = afterHalant(to);
                if (!found && where == pAfterMain) {
                    to = base;
                    while (to + 1 < end && b[to + 1].pos <= pAfterMain) ++to;
                    found = to < end;
                }
                if (!found && where == pAfterSub) {
                    to = base;
                    while (to + 1 < end && b[to + 1].pos != pPost && b[to + 1].pos != pAfterPost && b[to + 1].pos != pSmvd) ++to;
                    found = to < end;
                }
            }
            if (!found) found = afterHalant(to);
            if (!found) {
                to = end - 1;
                while (to > start && b[to].pos == pSmvd) --to;
                if (halant(b[to])) for (size_t i = base + 1; i < to; ++i) if (b[i].cat == M) { --to; break; }
            }
            rotate(b, start, to);
            if (start < base && base <= to) --base;
        }

        if (tryPref && base + 1 < end) {
            for (size_t i = base + 1; i < end; ++i) {
                if (!(b[i].mask & mPref)) continue;
                if (formed(b[i])) {
                    size_t to = base;
                    if (id != Mlym && id != Taml) while (to > start && !(b[to - 1].cat == M || halant(b[to - 1]))) --to;
                    if (to > start && halant(b[to - 1]) && to < end && joiner(b[to])) ++to;
                    rotate(b, i, to);
                    if (to <= base && base < i) ++base;
                }
                break;
            }
        }
        if (b[start].pos == pPreM && (start == 0 || b[start - 1].cat == X)) b[start].mask |= mInit;
    }

    // ── Kmerce ──
    void khmer(Buffer& b) const {
        run(b, stages[0], false);
        for (Item& g : b) {
            const uint32_t c = g.cp;
            g.cat = c == 0x200C ? ZWNJ : c == 0x200D ? ZWJ : c == 0x179A ? Ra : c >= 0x1780 && c <= 0x17B3 ? C : c == 0x17D2 ? H
                  : c >= 0x17C1 && c <= 0x17C3 ? VPre : (c >= 0x17B7 && c <= 0x17BA) || c == 0x17BE ? VAbv : c >= 0x17BB && c <= 0x17BD ? VBlw
                  : c == 0x17B6 || c == 0x17BF || c == 0x17C0 || c == 0x17C4 || c == 0x17C5 ? VPst : c == 0x17C9 || c == 0x17CA || c == 0x17CC ? Rob
                  : c == 0x17C6 || c == 0x17CB || (c >= 0x17CD && c <= 0x17D1) ? Xg : c == 0x17C7 || c == 0x17C8 || c == 0x17D3 || c == 0x17DD ? Yg : X;
        }
        uint8_t syl = 0;
        for (size_t s = 0; s < b.size();) {
            size_t e = s + 1;
            if (b[s].cat != X) while (e < b.size() && b[e].cat != X && !((b[e].cat == C || b[e].cat == Ra) && b[e - 1].cat != H)) ++e;
            syl = static_cast<uint8_t>(syl % 250 + 1);
            for (size_t k = s; k < e; ++k) { b[k].syl = syl; if (k > s) b[k].mask |= mBlwf | mAbvf | mPstf; }
            int coengs = 0;
            for (size_t i = s + 1; i < e; ++i) {
                if (b[i].cat == H && coengs <= 2 && i + 1 < e) {
                    ++coengs;
                    if (b[i + 1].cat == Ra) { // ្រ hecenin önüne çizilir
                        b[i].mask |= mPref; b[i + 1].mask |= mPref;
                        rotate(b, i, s);
                        rotate(b, i + 1, s + 1);
                        coengs = 2;
                    }
                } else if (b[i].cat == VPre) {
                    rotate(b, i, s);
                }
            }
            s = e;
        }
        run(b, stages[1], true);
        run(b, stages[2], false);
    }

    // ── Birmanca ──
    void myanmar(Buffer& b) const {
        run(b, stages[0], false);
        for (Item& g : b) {
            const uint32_t c = g.cp;
            g.cat = c == 0x200C ? ZWNJ : c == 0x200D ? ZWJ : c == 0x1004 || c == 0x101B || c == 0x105A ? Ra
                  : (c >= 0x1000 && c <= 0x102A) || c == 0x103F || c == 0x104E || (c >= 0x1050 && c <= 0x1055) || (c >= 0x105B && c <= 0x105D) || c == 0x1061 || c == 0x1065 ||
                    c == 0x1066 || (c >= 0x106E && c <= 0x1070) || (c >= 0x1075 && c <= 0x1081) || c == 0x108E ? C
                  : c == 0x1039 ? H : c == 0x103A ? As : c == 0x103B || c == 0x105E || c == 0x105F ? MY : c == 0x103C ? MR : c == 0x103D || c == 0x1082 ? MW : c == 0x103E || c == 0x1060 ? MH
                  : c == 0x1031 || c == 0x1084 ? VPre : c == 0x102F || c == 0x1030 || c == 0x1058 || c == 0x1059 ? VBlw
                  : c == 0x102D || c == 0x102E || (c >= 0x1033 && c <= 0x1035) || (c >= 0x1071 && c <= 0x1074) || c == 0x1085 || c == 0x1086 || c == 0x109D ? VAbv
                  : c == 0x102B || c == 0x102C || c == 0x1056 || c == 0x1057 || c == 0x1062 || c == 0x1067 || c == 0x1068 || c == 0x1083 ? VPst
                  : c == 0x1032 || c == 0x1036 ? A : c == 0x1037 ? DB : c == 0x1038 || (c >= 0x1063 && c <= 0x106D) || (c >= 0x1087 && c <= 0x108F) || (c >= 0x109A && c <= 0x109C) ? SM : X;
        }
        uint8_t syl = 0;
        for (size_t s = 0; s < b.size();) {
            const auto cons = [&](size_t k) { return k < b.size() && (b[k].cat == C || b[k].cat == Ra); };
            const bool kinzi = s + 3 < b.size() && b[s].cat == Ra && b[s + 1].cat == As && b[s + 2].cat == H && cons(s + 3);
            size_t e = s + (kinzi ? 4 : 1);
            if (b[s].cat != X) while (e < b.size() && b[e].cat != X && !(cons(e) && b[e - 1].cat != H)) ++e;
            syl = static_cast<uint8_t>(syl % 250 + 1);
            for (size_t k = s; k < e; ++k) b[k].syl = syl;
            size_t base = e;
            for (size_t k = s + (kinzi ? 3 : 0); k < e; ++k) if (cons(k)) { base = k; break; }
            if (base < e) {
                size_t i = s;
                for (; i < s + (kinzi ? 3 : 0); ++i) b[i].pos = pAfterMain;
                for (; i < base; ++i) b[i].pos = pPreC;
                b[i++].pos = pBase;
                uint8_t pos = pAfterMain;
                for (; i < e; ++i) {
                    const uint8_t c = b[i].cat;
                    if (c == MR) { b[i].pos = pPreC; continue; }
                    if (c == VPre) { b[i].pos = pPreM; continue; }
                    if (pos == pAfterMain && c == VBlw) { pos = pBelow; b[i].pos = pos; continue; }
                    if (pos == pBelow && c == A) { b[i].pos = pBeforeSub; continue; }
                    if (pos == pBelow && c == VBlw) { b[i].pos = pos; continue; }
                    if (pos == pBelow) pos = pAfterSub;
                    b[i].pos = pos;
                }
                sortByPos(b, s, e);
            }
            s = e;
        }
        for (size_t k = 1; k < stages.size(); ++k) run(b, stages[k], k + 1 < stages.size());
    }

    // ── Konumlar ──
    void position(Buffer& b) const {
        const bool early = id == Mymr || id == Sinh;
        for (Item& g : b) g.adv = early && isMark(g) ? 0 : advance(g.gid);
        Ctx c{b, true, false};
        for (const Use& u : place) {
            for (int i = 0; i < static_cast<int>(b.size());) {
                int next = i + 1;
                if (applyAt(c, u.lookup, i, 0, next)) i = std::max(next, i + 1); else ++i;
            }
        }
        if (id == Laoo) for (Item& g : b) if (isMark(g)) g.adv = 0;
        for (int i = 0; i < static_cast<int>(b.size()); ++i) {
            if (!b[i].attach) continue;
            const int j = i + b[i].attach;
            b[i].dx += b[j].dx;
            b[i].dy += b[j].dy;
            for (int k = j; k < i; ++k) b[i].dx -= b[k].adv;
        }
    }
};

} // namespace OtShaper
