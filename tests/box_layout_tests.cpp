// Kutu yerleşimini DERLEYİCİ içinde yüzlerce sahte ekranla çalıştırır (bkz. compile_time_tests.cpp):
//   aarch64-none-elf-g++ -std=c++20 -fsyntax-only -fconstexpr-ops-limit=4000000000 -Ioverlay/include -DSEED_BASE=0 tests/box_layout_tests.cpp
#include "box_layout.hpp"
using namespace BoxLayout;

#ifndef SEED_BASE
#define SEED_BASE 0
#endif
#ifndef SCREENS
#define SCREENS 30
#endif

// Sahte yazı tipi: her harf puntonun yarısı
constexpr int fakeWidth(const std::string& s, int fs) { return static_cast<int>(s.size()) * fs / 2; }
constexpr std::vector<std::string> fakeWrap(const std::string& s, int width, int fs) {
    std::vector<std::string> out;
    std::string cur;
    for (size_t p = 0; p < s.size();) {
        size_t e = s.find_first_of(" \n", p);
        if (e == std::string::npos) e = s.size();
        std::string word = s.substr(p, e - p);
        while (fakeWidth(word, fs) > width && word.size() > 1) {   // sığmayan sözcüğü böl
            if (!cur.empty()) { out.push_back(cur); cur.clear(); }
            const size_t k = std::max<size_t>(1, static_cast<size_t>(width * 2 / fs));
            out.push_back(word.substr(0, k)); word.erase(0, k);
        }
        std::string t = cur.empty() ? word : cur + " " + word;
        if (!cur.empty() && fakeWidth(t, fs) > width) { out.push_back(cur); cur = word; } else cur = t;
        if (e < s.size() && s[e] == '\n') { out.push_back(cur); cur.clear(); }
        p = e + 1;
    }
    if (!cur.empty() || out.empty()) out.push_back(cur);
    return out;
}

struct Rng { unsigned s; constexpr int next(int lo, int hi) { s = s * 1664525u + 1013904223u; return lo + static_cast<int>((s >> 8) % static_cast<unsigned>(hi - lo + 1)); } };

constexpr std::string words(Rng& r, int chars) {
    std::string s;
    while (static_cast<int>(s.size()) < chars) { if (!s.empty()) s += ' '; s.append(static_cast<size_t>(r.next(2, 9)), 'a' + static_cast<char>(r.next(0, 25))); }
    return s;
}

constexpr int check(const std::vector<Item>& src, const std::vector<Placed>& out, const Options& o) {
    for (size_t i = 0; i < out.size(); ++i) {
        const auto& a = out[i];
        if (a.x < o.margin || a.y < o.margin || a.x + a.w > o.scrW - o.margin || a.y + a.h > o.scrH - o.margin) return 1; // ekrandan taşma
        for (size_t j = i + 1; j < out.size(); ++j) {
            const auto& b = out[j];
            if (a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h) return 2;                        // üst üste binme
        }
        const int need = textHeight(a.lines.size(), a.fontSize, a.origLines.size(), a.origFont);
        if (a.truncated && !a.origLines.empty()) return 5;                                                                 // orijinal uğruna çeviri kısalmış
        for (const auto& l : a.origLines) if (fakeWidth(l, a.origFont) > a.w) return 6;                                     // orijinal yandan taşıyor
        if (!a.truncated && need > a.h) return 3;                                                                          // yazı kutudan taşıyor
    }
    // Her orijinal yazının merkezi bir kutunun altında kalmalı
    for (const auto& s : src) {
        const int cx = s.x + s.w / 2, cy = s.y + s.h / 2;
        bool covered = false;
        for (const auto& a : out) covered = covered || (cx >= a.x && cx <= a.x + a.w && cy >= a.y && cy <= a.y + a.h);
        if (!covered) return 4;
    }
    return 0;
}

// Rastgele ekranlar: örtüşen/iç içe kutular da var; çeviri orijinalden 2,5 kata kadar uzun
constexpr int randomScreens(unsigned base, int count, bool dual) {
    for (int t = 0; t < count; ++t) {
        Rng r{base * 7919u + static_cast<unsigned>(t) * 104729u + 17u};
        std::vector<Item> v;
        const int n = r.next(1, 16);
        for (int i = 0; i < n; ++i) {
            Item it;
            it.lines = r.next(1, 3);
            it.h = it.lines * r.next(16, 32);
            it.w = r.next(30, 520);
            it.x = r.next(6, 1274 - it.w);
            it.y = r.next(6, 714 - it.h);
            it.src = static_cast<size_t>(i);
            it.text = words(r, std::max(3, it.w * it.lines / 11 * r.next(60, 250) / 100));
            if (dual && r.next(0, 9) > 0) it.orig = words(r, std::max(3, it.w * it.lines / 11));
            v.push_back(it);
        }
        Options o;
        const int rc = check(v, layout(v, o, fakeWidth, fakeWrap), o);
        if (rc != 0) return rc * 1000 + t;
    }
    return 0;
}
template <int V, int Tag> struct Result { static_assert(V == 0, "yerlesim hatasi: 1=ekran disi 2=ust uste 3=yazi tasiyor 4=acikta kalan yazi 5=ceviri kisaldi 6=orijinal tasiyor (x1000 + ekran no)"); };
template struct Result<randomScreens(SEED_BASE, SCREENS, false), 0>;
template struct Result<randomScreens(SEED_BASE, SCREENS, true), 3>;   // orijinal + çeviri altlı üstlü

// Sık dizilmiş menü: 14 satır, aralarında 4 piksel; çeviriler uzun
constexpr int denseMenu() {
    std::vector<Item> v;
    for (int i = 0; i < 14; ++i) { Item it; it.x = 80; it.y = 60 + i * 28; it.w = 180; it.h = 24; it.text = "Uzun bir menu secenegi cevirisi burada"; v.push_back(it); }
    Options o;
    const auto out = layout(v, o, fakeWidth, fakeWrap);
    for (const auto& p : out) if (p.fontSize < 14 || p.lines.size() != 1) return 9; // sağdaki boşluğa genişlemeli, küçülmemeli
    return check(v, out, o);
}
template struct Result<denseMenu(), 1>;

// Çift dilli menü: satır aralığı yetiyorsa HER satırda orijinal görünür, yetmiyorsa (uçlar dışında) hiçbirinde
constexpr int dualMenu(int pitch, bool expectOrig) {
    std::vector<Item> v;
    for (int i = 0; i < 12; ++i) {
        Item it; it.x = 80; it.y = 60 + i * pitch; it.w = 180; it.h = 24; it.text = "Menu secenegi cevirisi"; it.orig = "Original menu entry"; v.push_back(it);
    }
    Options o;
    const auto out = layout(v, o, fakeWidth, fakeWrap);
    for (size_t i = 1; i + 1 < out.size(); ++i) if (out[i].origLines.empty() == expectOrig) return 9;
    return check(v, out, o);
}
template struct Result<dualMenu(40, true), 4>;
template struct Result<dualMenu(52, true), 5>;
template struct Result<dualMenu(27, false), 6>;

// Yanında boş yer olan kutuda son satıra tek başına kısacık sözcük düşmez
constexpr int noStub(bool dual) {
    for (int extra = 1; extra <= 12; ++extra) {
        Item it; it.x = 300; it.y = 560; it.w = 420; it.h = 26;
        it.text = "Gun dogumundan beri seni eski koprude bekliyorum " + std::string(static_cast<size_t>(extra), 'x');
        if (dual) it.orig = "I have been waiting for you at the old bridge since dawn";
        Options o;
        const std::vector<Item> v{it};
        const auto out = layout(v, o, fakeWidth, fakeWrap);
        for (const auto* ls : {&out[0].lines, &out[0].origLines}) {
            size_t widest = 0;
            for (const auto& l : *ls) widest = std::max(widest, l.size());
            if (ls->size() > 1 && ls->back().size() * 100 < widest * 40) return 9;
        }
        if (dual && out[0].origLines.empty()) return 8;
        if (const int rc = check(v, out, o)) return rc;
    }
    return 0;
}
template struct Result<noStub(false), 7>;
template struct Result<noStub(true), 8>;

int main() { return 0; }
