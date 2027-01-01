#pragma once
#include <algorithm>
#include <cstddef>
#include <string>
#include <vector>

// Ekran üstü çeviri kutularının yerleşimi.
// Kural: her kutu kendi orijinal yazısını örter ve yalnızca BOŞ alana büyür. Yerleşen kutu ve henüz
// yerleşmemiş yazıların asıl alanları engeldir; bu yüzden iki kutu hiçbir zaman üst üste binmez.
// Ölçme ve satır kırma dışarıdan verilir (konsolda yazı tipi motoru, testte sahte ölçü).
namespace BoxLayout {

struct Item {
    int x = 0, y = 0, w = 0, h = 0;
    int lines = 1;
    size_t src = 0;      // renk/stil bilgisinin alınacağı kaynak kutu
    std::string text;
    std::string orig;    // çift dilli gösterimde çevirinin üstüne yazılacak orijinal metin (boş = yalnız çeviri)
    // Yazının mutlaka örtülmesi gereken orta bölümü (layout() doldurur); kutular ayrılırken buradan kesilmez
    int coreX0 = 0, coreY0 = 0, coreX1 = 0, coreY1 = 0;
};

struct Placed {
    int x = 0, y = 0, w = 0, h = 0;
    int origX = 0, origY = 0;
    int fontSize = 16;
    bool centerText = false;
    bool truncated = false;
    size_t src = 0;
    std::vector<std::string> lines;
    int origFont = 0;
    std::vector<std::string> origLines; // boş = yalnız çeviri
};

struct Options {
    int scrW = 1280, scrH = 720;
    int margin = 6;      // ekran kenarı
    int gap = 2;         // komşu kutularla en az boşluk
    int padX = 5, padY = 3;
    int fixedFont = 0;   // 0 = orijinal satır yüksekliğine göre
    int minFont = 10;
};

struct Rect { int x0, y0, x1, y1; };

constexpr int lineStep(int fontSize, size_t lineCount) { return fontSize + (lineCount >= 3 ? 2 : 3); }

// Orijinal metin çeviriden bir boy küçük yazılır
constexpr int origFontFor(int fontSize) { return std::max(std::min(fontSize, 10), (fontSize * 85 + 50) / 100); }
constexpr int kDualGap = 2; // orijinal ile çeviri arasındaki boşluk
constexpr int blockHeight(size_t lines, int fontSize) { return static_cast<int>(lines) * lineStep(fontSize, lines); }
constexpr int textHeight(size_t lines, int fontSize, size_t origLines, int origFont) {
    return blockHeight(lines, fontSize) + (origLines ? blockHeight(origLines, origFont) + kDualGap : 0);
}

constexpr Rect rectOf(const Item& a) { return {a.x, a.y, a.x + a.w, a.y + a.h}; }

// İki metni alt alta birleştirir; biri diğerini zaten içeriyorsa uzun olanı kalır
constexpr std::string joinTexts(const std::string& first, const std::string& second) {
    if (first.find(second) != std::string::npos) return first;
    if (second.find(first) != std::string::npos) return second;
    return first + "\n" + second;
}

// OCR bazen aynı yazıyı iki kez ya da iç içe döndürür: çok örtüşenleri birleştir, az örtüşenleri ortadan ayır
constexpr void separateSources(std::vector<Item>& v) {
    bool again = true;
    while (again) {
        again = false;
        for (size_t i = 0; i < v.size() && !again; ++i) {
            for (size_t j = i + 1; j < v.size(); ++j) {
                Rect a = rectOf(v[i]), b = rectOf(v[j]);
                const int ox = std::min(a.x1, b.x1) - std::max(a.x0, b.x0);
                const int oy = std::min(a.y1, b.y1) - std::max(a.y0, b.y0);
                if (ox <= 0 || oy <= 0) continue;
                const int areaA = v[i].w * v[i].h, areaB = v[j].w * v[j].h;
                const bool nested = ox * oy * 100 >= std::min(areaA, areaB) * 45;
                // Yalnızca kenarından binen kutular, ikisinin de orta bölümü korunabiliyorsa ayrılır; aksi halde
                // ayırmak orijinal yazının bir kısmını açıkta bırakır -> birleştir
                const Item& lf = (v[i].coreX0 <= v[j].coreX0) ? v[i] : v[j];
                const Item& rt = (v[i].coreX0 <= v[j].coreX0) ? v[j] : v[i];
                const Item& tp = (v[i].coreY0 <= v[j].coreY0) ? v[i] : v[j];
                const Item& bt = (v[i].coreY0 <= v[j].coreY0) ? v[j] : v[i];
                const bool canX = lf.coreX1 <= rt.coreX0 && lf.x < rt.x && lf.x + lf.w < rt.x + rt.w &&
                                  std::min(lf.w, rt.w) - ox >= 16;
                const bool canY = tp.coreY1 <= bt.coreY0 && tp.y < bt.y && tp.y + tp.h < bt.y + bt.h &&
                                  std::min(tp.h, bt.h) - oy >= 12;
                const bool splitX = canX && (!canY || ox < oy);
                if (nested || (!canX && !canY)) {
                    Item& big = (areaA >= areaB) ? v[i] : v[j];
                    Item& oth = (areaA >= areaB) ? v[j] : v[i];
                    Item m = big;
                    m.x = std::min(a.x0, b.x0); m.y = std::min(a.y0, b.y0);
                    m.w = std::max(a.x1, b.x1) - m.x; m.h = std::max(a.y1, b.y1) - m.y;
                    m.coreX0 = std::min(big.coreX0, oth.coreX0); m.coreX1 = std::max(big.coreX1, oth.coreX1);
                    m.coreY0 = std::min(big.coreY0, oth.coreY0); m.coreY1 = std::max(big.coreY1, oth.coreY1);
                    const bool bigFirst = (big.y != oth.y) ? big.y < oth.y : big.x <= oth.x;
                    m.text = bigFirst ? joinTexts(big.text, oth.text) : joinTexts(oth.text, big.text);
                    m.orig = bigFirst ? joinTexts(big.orig, oth.orig) : joinTexts(oth.orig, big.orig);
                    if (m.text.size() > std::max(big.text.size(), oth.text.size())) m.lines = big.lines + oth.lines;
                    v[i] = std::move(m);
                    v.erase(v.begin() + static_cast<std::ptrdiff_t>(j));
                    again = true;
                    break;
                }
                if (splitX) {
                    Item& l = (v[i].x <= v[j].x) ? v[i] : v[j];
                    Item& r = (v[i].x <= v[j].x) ? v[j] : v[i];
                    const int mid = std::clamp((r.x + l.x + l.w) / 2, l.coreX1, r.coreX0), rEnd = r.x + r.w;
                    l.w = mid - l.x; r.x = mid; r.w = rEnd - mid;
                } else {
                    Item& t = (v[i].y <= v[j].y) ? v[i] : v[j];
                    Item& u = (v[i].y <= v[j].y) ? v[j] : v[i];
                    const int mid = std::clamp((u.y + t.y + t.h) / 2, t.coreY1, u.coreY0), uEnd = u.y + u.h;
                    t.h = mid - t.y; u.y = mid; u.h = uEnd - mid;
                }
            }
        }
    }
}

template <class Measure, class Wrap>
constexpr std::vector<Placed> layout(std::vector<Item> items, const Options& o, Measure measure, Wrap wrap,
                                     const std::vector<Rect>& keepClear = {}) { // keepClear: çevrilmeyen ama örtülmemesi gereken yazılar
    for (auto& it : items) {
        it.w = std::clamp(it.w, 16, o.scrW - 2 * o.margin);
        it.h = std::clamp(it.h, 12, o.scrH - 2 * o.margin);
        it.x = std::clamp(it.x, o.margin, o.scrW - o.margin - it.w);
        it.y = std::clamp(it.y, o.margin, o.scrH - o.margin - it.h);
        it.coreX0 = it.x + it.w / 4; it.coreX1 = it.x + it.w - it.w / 4;
        it.coreY0 = it.y + it.h / 4; it.coreY1 = it.y + it.h - it.h / 4;
    }
    separateSources(items);

    const size_t n = items.size();
    std::vector<Rect> area(n);            // engel: asıl alan, yerleşince son alan
    std::vector<size_t> order(n);
    for (size_t i = 0; i < n; ++i) { area[i] = rectOf(items[i]); order[i] = i; }
    area.insert(area.end(), keepClear.begin(), keepClear.end());
    std::vector<char> settled(area.size(), 1); // yeri kesinleşenler (keepClear dahil)
    for (size_t i = 0; i < n; ++i) settled[i] = 0;
    // En sıkışık olan (alanına göre metni uzun) önce yer seçer
    auto density = [&](size_t i) { return static_cast<long long>(items[i].text.size()) * 100000 / (items[i].w * items[i].h); };
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        const auto da = density(a), db = density(b);
        return da != db ? da > db : a < b;
    });

    std::vector<Placed> out(n);
    for (size_t idx : order) {
        const Item& it = items[idx];
        const Rect own = area[idx];

        // Kendi şeridindeki (sol/sağ) komşulara kadar yatay boşluk
        auto horizontal = [&](int y0, int y1) {
            Rect lim{o.margin, y0, o.scrW - o.margin, y1};
            for (size_t k = 0; k < area.size(); ++k) {
                if (k == idx || area[k].y1 + o.gap <= y0 || area[k].y0 - o.gap >= y1) continue;
                if (area[k].x1 <= own.x0)      lim.x0 = std::max(lim.x0, std::min(own.x0, area[k].x1 + o.gap));
                else if (area[k].x0 >= own.x1) lim.x1 = std::min(lim.x1, std::max(own.x1, area[k].x0 - o.gap));
            }
            return lim;
        };
        // Verilen genişlikte üst/alt komşulara kadar dikey boşluk. fair: henüz yerleşmemiş komşuyla aradaki boşluk
        // yarı yarıya paylaşılır; yoksa sık menülerde orijinal metin bir satırda görünür, sonrakinde görünmez
        auto vertical = [&](int x0, int x1, bool fair = false) {
            Rect lim{x0, o.margin, x1, o.scrH - o.margin};
            for (size_t k = 0; k < area.size(); ++k) {
                if (k == idx || area[k].x1 + o.gap <= x0 || area[k].x0 - o.gap >= x1) continue;
                const bool share = fair && !settled[k];
                if (area[k].y1 <= own.y0) {
                    const int edge = share ? (area[k].y1 + own.y0 + o.gap + 1) / 2 : area[k].y1 + o.gap;
                    lim.y0 = std::max(lim.y0, std::min(own.y0, edge));
                } else if (area[k].y0 >= own.y1) {
                    const int edge = share ? (own.y1 + area[k].y0 - o.gap) / 2 : area[k].y0 - o.gap;
                    lim.y1 = std::min(lim.y1, std::max(own.y1, edge));
                }
            }
            return lim;
        };

        const Rect hl = horizontal(own.y0, own.y1);
        const int cx = (own.x0 + own.x1) / 2;
        const int offCenter = cx > o.scrW / 2 ? cx - o.scrW / 2 : o.scrW / 2 - cx;
        const bool centered = offCenter <= 95;
        // İstenen genişlikte [x0,x1]: ortalı yazı iki yana, diğerleri önce sağa sonra sola büyür
        auto span = [&](int want) {
            want = std::clamp(want, it.w, hl.x1 - hl.x0);
            int x0 = centered ? cx - want / 2 : own.x0 - o.padX;
            x0 = std::clamp(x0, hl.x0, std::min(own.x0, hl.x1 - want));
            int x1 = std::max(x0 + want, own.x1);
            return Rect{x0, 0, std::min(x1, hl.x1), 0};
        };

        int natural = o.fixedFont;
        if (natural <= 0) {
            const int one = std::max(13, it.h / std::max(1, it.lines));
            natural = std::clamp((one * 70 + 50) / 100, 11, 20);
            natural = ((natural + 1) / 2) * 2;
        }
        const int fullW = std::max(1, measure(it.text, natural));
        // En uzun sözcük: kutu bundan dar seçilip sözcük ortadan bölünmesin (Çince/Tayca gibi boşluksuz yazılarda geçerli değil)
        auto longestWord = [&](const std::string& text) {
            int longest = 0;
            for (size_t p = 0; p < text.size();) {
                size_t e = text.find_first_of(" \n", p);
                if (e == std::string::npos) e = text.size();
                bool spaced = true;
                for (size_t c = p; c < e; ++c) if (static_cast<unsigned char>(text[c]) >= 0xE0) { spaced = false; break; }
                if (e > p && spaced) longest = std::max(longest, measure(text.substr(p, e - p), natural));
                p = e + 1;
            }
            return longest;
        };
        const int longest = longestWord(it.text);
        const int origW = it.orig.empty() ? 0 : std::max(1, measure(it.orig, natural));
        const int origLongest = it.orig.empty() ? 0 : longestWord(it.orig);

        Placed best;
        bool done = false;
        auto attempt = [&](int font, int want, bool tight) {
            const Rect sp = span(want);
            const int inner = sp.x1 - sp.x0 - 2 * o.padX;
            if (inner < 12 || longest * font / natural > inner) return false;
            const Rect vl = vertical(sp.x0, sp.x1);
            int limit = vl.y1 - vl.y0;
            if (tight) limit = std::min(limit, it.h + 2 * o.padY + 6);
            const int estLines = (static_cast<int>(static_cast<long long>(fullW) * font / natural) + inner - 1) / inner;
            if ((estLines - 1) * (font + 2) + 2 * o.padY > limit) return false; // satır kırmadan ele
            auto ls = wrap(it.text, inner, font);
            const int need = static_cast<int>(ls.size()) * lineStep(font, ls.size()) + 2 * o.padY;
            if (need > limit) return false;
            best.fontSize = font;
            best.lines = std::move(ls);
            return true;
        };

        // Çift dilli: orijinal üstte, çeviri altta
        auto attemptDual = [&](int font, int want) {
            const Rect sp = span(want);
            const int inner = sp.x1 - sp.x0 - 2 * o.padX, of = origFontFor(font);
            if (inner < 12 || longest * font / natural > inner || origLongest * of / natural > inner) return false;
            const Rect vl = vertical(sp.x0, sp.x1, true);
            const int limit = vl.y1 - vl.y0 - 2 * o.padY;
            auto atLeast = [&](int width, int f) { return (static_cast<int>(static_cast<long long>(width) * f / natural) + inner - 1) / inner; };
            if ((atLeast(fullW, font) - 1) * (font + 2) + (atLeast(origW, of) - 1) * (of + 2) > limit) return false;
            auto ls = wrap(it.text, inner, font);
            if (textHeight(ls.size(), font, 1, of) > limit) return false;
            auto os = wrap(it.orig, inner, of);
            if (textHeight(ls.size(), font, os.size(), of) > limit) return false;
            best.fontSize = font;
            best.lines = std::move(ls);
            best.origFont = of;
            best.origLines = std::move(os);
            return true;
        };

        const int widths[] = {it.w + 2 * o.padX, it.w + 2 * o.padX + 120, it.w * 3 / 2 + 160, 900, o.scrW};
        int usedW = widths[0];
        const int readable = std::min(natural, 14);
        // 0) Çift dilli gösterim açıksa ikisini birden sığdır; yer yoksa orijinal düşer, çeviri kısalmaz ya da ufalmaz
        const int dualMin = std::max(std::min(natural, 11), natural * 2 / 3);
        if (!it.orig.empty())
            for (int f = natural; !done && f >= dualMin; f -= (f > 14 ? 2 : 1))
                for (int k = 0; !done && k < 5; ++k) { done = attemptDual(f, widths[k]); usedW = widths[k]; }
        // 1) Asıl alana sığdır  2) komşulara kadar boş alanı kullan  3) son çare küçük yazı
        for (int f = natural; !done && f >= readable; f -= 2)
            for (int k = 0; !done && k < 2; ++k) { done = attempt(f, widths[k], true); usedW = widths[k]; }
        for (int f = natural; !done && f >= o.minFont; f -= (f > 14 ? 2 : 1))
            for (int k = 0; !done && k < 5; ++k) { done = attempt(f, widths[k], false); usedW = widths[k]; }

        if (!done) {
            // Hiç yer yok: komşunun üstüne binmek yerine sığan kadarını göster
            usedW = o.scrW;
            const Rect sp = span(usedW);
            const Rect vl = vertical(sp.x0, sp.x1);
            const int room = vl.y1 - vl.y0;
            int f = o.minFont;
            while (f > 8 && lineStep(f, 1) > room) --f;
            best.fontSize = f;
            best.lines = wrap(it.text, std::max(12, sp.x1 - sp.x0 - 2 * o.padX), f);
            size_t fit = std::max<size_t>(1, best.lines.size());
            while (fit > 1 && static_cast<int>(fit) * lineStep(f, fit) > room) --fit;
            if (best.lines.size() > fit) {
                best.lines.resize(fit);
                best.lines.back() += "\xE2\x80\xA6";
                best.truncated = true;
            }
        }

        // Son satırda tek başına kalan kısacık parça (ör. "... köye / dön"): önce kutuyu genişletip satırı azalt,
        // yer yoksa yazıyı bir-iki punto küçült, o da olmazsa satırları birbirine yakın uzunlukta böl
        auto stub = [&](const std::vector<std::string>& ls, const std::string& text, int font) {
            if (ls.size() < 2 || text.find('\n') != std::string::npos) return false;
            int widest = 0;
            for (const auto& l : ls) widest = std::max(widest, measure(l, font));
            return measure(ls.back(), font) * 100 < widest * 40;
        };
        auto untidy = [&](const Placed& p) { return stub(p.lines, it.text, p.fontSize) || stub(p.origLines, it.orig, p.origFont); };
        if (done && untidy(best)) {
            const Placed first = best;
            const int firstW = usedW;
            const bool dual = !best.origLines.empty();
            const size_t rows = first.lines.size() + first.origLines.size();
            bool tidy = false;
            auto tryAt = [&](int font, int want) {
                best = first;
                if (!(dual ? attemptDual(font, want) : attempt(font, want, false))) return false;
                if (best.lines.size() + best.origLines.size() > rows || untidy(best)) return false;
                usedW = want;
                return true;
            };
            const int inner0 = span(firstW).x1 - span(firstW).x0 - 2 * o.padX;
            const int smallest = std::max(std::min(first.fontSize, dual ? dualMin : readable), first.fontSize - 2);
            for (int f = first.fontSize; !tidy && f >= smallest; --f)
                for (int pct : {100, 115, 135, 160}) {
                    if (f == first.fontSize && pct == 100) continue;
                    if ((tidy = tryAt(f, inner0 * pct / 100 + 2 * o.padX))) break;
                }
            if (!tidy) {
                best = first;
                usedW = firstW;
                auto even = [&](std::vector<std::string>& ls, const std::string& text, int font, int minWord) {
                    if (!stub(ls, text, font)) return;
                    for (int pct = 92; pct >= 56; pct -= 6) {
                        const int width = inner0 * pct / 100;
                        if (width < 12 || minWord * font / natural > width) return;
                        auto next = wrap(text, width, font);
                        if (next.size() != ls.size()) return;
                        ls = std::move(next);
                        if (!stub(ls, text, font)) return;
                    }
                };
                even(best.lines, it.text, best.fontSize, longest);
                if (dual) even(best.origLines, it.orig, best.origFont, origLongest);
            }
        }

        int textW = 0;
        for (const auto& l : best.lines) textW = std::max(textW, measure(l, best.fontSize));
        for (const auto& l : best.origLines) textW = std::max(textW, measure(l, best.origFont));
        const Rect sp = span(usedW);
        best.w = std::clamp(std::max(textW, it.w) + 2 * o.padX, it.w, sp.x1 - sp.x0);
        best.centerText = best.lines.size() == 1 && best.origLines.size() <= 1 && (centered || it.w < 140);
        int x = best.centerText || centered ? cx - best.w / 2 : own.x0 - o.padX;
        // Kutu hem seçilen aralıkta kalmalı hem de orijinal yazıyı tümüyle örtmeli
        x = std::clamp(x, std::max(sp.x0, own.x1 - best.w), std::min(own.x0, sp.x1 - best.w));
        best.x = x;
        const Rect vl = vertical(best.x, best.x + best.w, !best.origLines.empty());
        const int need = textHeight(best.lines.size(), best.fontSize, best.origLines.size(), best.origFont) + 2 * o.padY;
        best.h = std::clamp(std::max(need, it.h + 2 * o.padY), it.h, vl.y1 - vl.y0);
        int y = (own.y0 + own.y1) / 2 - best.h / 2;
        y = std::clamp(y, std::max(vl.y0, own.y1 - best.h), std::min(own.y0, vl.y1 - best.h));
        best.y = y;
        best.origX = it.x;
        best.origY = it.y;
        best.src = it.src;
        area[idx] = {best.x, best.y, best.x + best.w, best.y + best.h};
        settled[idx] = 1;
        out[idx] = std::move(best);
    }
    return out;
}

} // namespace BoxLayout
