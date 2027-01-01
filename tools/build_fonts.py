"""Overlay ve NRO'nun gömülü yazı tiplerini üretir (yalnızca standart kütüphane).

  python tools/build_fonts.py                 tools/fonts/*.ttf -> overlay + app source/font_data.cpp,
                                              overlay/include/deva_table.hpp, thai_table.hpp
  python tools/build_fonts.py unifont.bin     dosyanın sonundaki yazı tiplerini (tools/fonts/sd) yeniler

Yalnızca kullanılan harfler alınır. Hintçe birleşik harflerin Unicode kodu yoktur: yazı tipinin GSUB tablosundan
bulunup özel alana (U+F400...) konur; hangi harf dizisinin hangisine dönüştüğü deva_table.hpp'dedir.
Sunum biçimi olmayan Peştuca / Sintçe harflerin bağlı biçimleri U+F600..., Tayca işaretlerin harfe göre kaydırılmış
biçimleri U+F700... alanındadır.
"""
import struct
import sys
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
PUA = 0xF400
VIRAMA = 0x94D
ARABIC_PUA = 0xF600     # sıradaki her harf için 4 kod: sonda, başta, ortada, boş
ARABIC_DUAL = [0x067C, 0x067D, 0x0681, 0x0685, 0x069A, 0x06AA, 0x06AB, 0x06BC]
ARABIC_RIGHT = [0x0689, 0x068A, 0x068F, 0x0693, 0x0696, 0x0699, 0x06CD]
THAI_PUA = 0xF700
# overlay/include/ot_shaper.hpp'deki Script sırası
SD_FONTS = ["Bengali", "Gurmukhi", "Gujarati", "Tamil", "Telugu", "Kannada", "Malayalam", "Sinhala", "Khmer", "Myanmar", "Lao",
            "Hebrew", "Ethiopic", "Armenian", "Georgian"]
UNIFONT_SIZE = 16 + 0x10000 * 33


class Font:
    def __init__(self, path: Path):
        self.d = path.read_bytes()
        n = self.u16(4)
        self.t = {}
        for i in range(n):
            tag, _c, off, size = struct.unpack(">4sLLL", self.d[12 + 16 * i:28 + 16 * i])
            self.t[tag.decode()] = (off, size)
        self.cmap = self._cmap()
        self.long_loca = self.u16(self.t["head"][0] + 50)
        self.n_glyphs = self.u16(self.t["maxp"][0] + 4)
        self.n_hm = self.u16(self.t["hhea"][0] + 34)

    def u16(self, o):
        return struct.unpack(">H", self.d[o:o + 2])[0]

    def u32(self, o):
        return struct.unpack(">L", self.d[o:o + 4])[0]

    def _cmap(self):
        base, out = self.t["cmap"][0], {}
        for i in range(self.u16(base + 2)):
            q = base + self.u32(base + 8 + 8 * i)
            fmt = self.u16(q)
            if fmt == 12:
                for k in range(self.u32(q + 12)):
                    a, b, g = struct.unpack(">LLL", self.d[q + 16 + 12 * k:q + 28 + 12 * k])
                    out.update({c: g + c - a for c in range(a, b + 1)})
            elif fmt == 4:
                n = self.u16(q + 6) // 2
                ends, starts = q + 14, q + 16 + 2 * n
                deltas, ranges = starts + 2 * n, starts + 4 * n
                for k in range(n):
                    a, b = self.u16(starts + 2 * k), self.u16(ends + 2 * k)
                    d, r = self.u16(deltas + 2 * k), self.u16(ranges + 2 * k)
                    for c in range(a, min(b, 0xFFFE) + 1):
                        g = c if r == 0 else self.u16(ranges + 2 * k + r + 2 * (c - a))
                        if g and (g + d) & 0xFFFF:
                            out[c] = (g + d) & 0xFFFF
        return out

    def outline(self, gid):
        """İpucu (hinting) komutları atılmış glif verisi ve bileşenleri. (glif, x, y): kaydırılmış glif"""
        if isinstance(gid, tuple):
            gid, x, y = gid
            box = struct.unpack(">4h", self.outline(gid)[0][2:10])
            return struct.pack(">5hHHhh", -1, box[0] + x, box[1] + y, box[2] + x, box[3] + y, 3, gid, x, y), [(12, gid)]
        loca, glyf = self.t["loca"][0], self.t["glyf"][0]
        a, b = ((self.u32(loca + 4 * gid), self.u32(loca + 4 * gid + 4)) if self.long_loca
                else (2 * self.u16(loca + 2 * gid), 2 * self.u16(loca + 2 * gid + 2)))
        g = self.d[glyf + a:glyf + b]
        if not g:
            return b"", []
        contours = struct.unpack(">h", g[:2])[0]
        if contours >= 0:
            p = 10 + 2 * contours
            n = struct.unpack(">H", g[p:p + 2])[0]
            return g[:p] + b"\0\0" + g[p + 2 + n:], []
        p, parts, out = 10, [], bytearray(g)
        while True:
            flags, child = struct.unpack(">HH", g[p:p + 4])
            out[p:p + 2] = struct.pack(">H", flags & ~0x100)
            parts.append((p + 2, child))
            p += 4 + (4 if flags & 1 else 2) + (2 if flags & 8 else 4 if flags & 0x40 else 8 if flags & 0x80 else 0)
            if not flags & 0x20:
                return bytes(out[:p]), parts

    def metrics(self, gid):
        if isinstance(gid, tuple):
            return self.metrics(gid[0])
        h = self.t["hmtx"][0]
        if gid < self.n_hm:
            return struct.unpack(">Hh", self.d[h + 4 * gid:h + 4 * gid + 4])
        return self.u16(h + 4 * (self.n_hm - 1)), struct.unpack(
            ">h", self.d[h + 4 * self.n_hm + 2 * (gid - self.n_hm):][:2])[0]

    def subset(self, chars: dict) -> bytes:
        """chars: kod -> glif numarası"""
        order, index, i = [0], {0: 0}, 0
        for g in chars.values():
            if g not in index:
                index[g] = len(order)
                order.append(g)
        glyf, loca, hmtx = b"", [0], b""
        while i < len(order):
            data, parts = self.outline(order[i])
            data = bytearray(data)
            for pos, child in parts:
                if child not in index:
                    index[child] = len(order)
                    order.append(child)
                data[pos:pos + 2] = struct.pack(">H", index[child])
            glyf += bytes(data) + b"\0" * (-len(data) % 4)
            loca.append(len(glyf))
            hmtx += struct.pack(">Hh", *self.metrics(order[i]))
            i += 1
        return self.write({c: index[g] for c, g in chars.items()}, len(order), glyf, loca, hmtx)

    def strip(self, layout: bool) -> bytes:
        """Bütün glifler yerinde kalır (GSUB / GPOS numaraları değişmesin), yalnızca gereksiz tablolar atılır."""
        glyf, loca, hmtx = b"", [0], b""
        for g in range(self.n_glyphs):
            data = self.outline(g)[0]
            glyf += data + b"\0" * (-len(data) % 4)
            loca.append(len(glyf))
            hmtx += struct.pack(">Hh", *self.metrics(g))
        extra = {t: self.d[o:o + n] for t, (o, n) in self.t.items() if layout and t in ("GDEF", "GPOS", "GSUB")}
        return self.write(self.cmap, self.n_glyphs, glyf, loca, hmtx, extra)

    def write(self, chars, count, glyf, loca, hmtx, extra=None) -> bytes:
        groups = []
        for c in sorted(chars):
            g = chars[c]
            if groups and groups[-1][1] == c - 1 and groups[-1][2] + c - groups[-1][0] == g:
                groups[-1][1] = c
            else:
                groups.append([c, c, g])
        sub = struct.pack(">HHLLL", 12, 0, 16 + 12 * len(groups), 0, len(groups))
        sub += b"".join(struct.pack(">LLL", *g) for g in groups)
        head, hhea, maxp = (bytearray(self.d[o:o + n]) for o, n in (self.t[t] for t in ("head", "hhea", "maxp")))
        head[50:52] = struct.pack(">H", 1)
        hhea[34:36] = maxp[4:6] = struct.pack(">H", count)
        tables = {"cmap": struct.pack(">HHHHL", 0, 1, 3, 10, 12) + sub, "glyf": glyf, "head": bytes(head),
                  "hhea": bytes(hhea), "hmtx": hmtx, "loca": b"".join(struct.pack(">L", v) for v in loca),
                  "maxp": bytes(maxp)}
        tables = dict(sorted({**tables, **(extra or {})}.items()))
        span = 16
        while span * 2 <= len(tables) * 16:
            span *= 2
        out = struct.pack(">LHHHH", 0x00010000, len(tables), span, span.bit_length() - 5, len(tables) * 16 - span)
        off, body = 12 + 16 * len(tables), b""
        for tag, data in tables.items():
            out += struct.pack(">4sLLL", tag.encode(), 0, off + len(body), len(data))
            body += data + b"\0" * (-len(data) % 4)
        return out + body

    # ── GSUB: harf dizisi -> birleşik glif ──
    def _coverage(self, o):
        n = self.u16(o + 2)
        if self.u16(o) == 1:
            return [self.u16(o + 4 + 2 * i) for i in range(n)]
        return [g for i in range(n) for g in range(self.u16(o + 4 + 6 * i), self.u16(o + 6 + 6 * i) + 1)]

    def _wanted(self, table, feature):
        base = self.t[table][0]
        feats, wanted = base + self.u16(base + 6), set()
        for i in range(self.u16(feats)):
            if self.d[feats + 2 + 6 * i:feats + 6 + 6 * i].decode() == feature:
                fo = feats + self.u16(feats + 6 + 6 * i)
                wanted |= {self.u16(fo + 4 + 2 * k) for k in range(self.u16(fo + 2))}
        return base + self.u16(base + 8), sorted(wanted)

    def singles(self, feature=None, lookup=None):
        """{glif: glif} tek harflik değişimler"""
        lookups, wanted = self._wanted("GSUB", feature)
        out = {}
        for li in ([lookup] if lookup is not None else wanted):
            lo = lookups + self.u16(lookups + 2 + 2 * li)
            for k in range(self.u16(lo + 4)):
                so, kind = lo + self.u16(lo + 6 + 2 * k), self.u16(lo)
                if kind == 7:
                    kind, so = self.u16(so + 2), so + self.u32(so + 4)
                if kind == 1:
                    for i, g in enumerate(self._coverage(so + self.u16(so + 2))):
                        out.setdefault(g, (g + self.u16(so + 4)) & 0xFFFF if self.u16(so) == 1 else self.u16(so + 6 + 2 * i))
        return out

    def anchor(self, feature, kind, base, mark):
        """İşaretin (GPOS 4: harfe, 6: işarete) bağlanınca kayacağı yer"""
        lookups, wanted = self._wanted("GPOS", feature)
        for li in wanted:
            lo = lookups + self.u16(lookups + 2 + 2 * li)
            if self.u16(lo) != kind:
                continue
            for k in range(self.u16(lo + 4)):
                so = lo + self.u16(lo + 6 + 2 * k)
                marks, bases = self._coverage(so + self.u16(so + 2)), self._coverage(so + self.u16(so + 4))
                if mark not in marks or base not in bases:
                    continue
                ma, ba, n = so + self.u16(so + 8), so + self.u16(so + 10), self.u16(so + 6)
                rec = ma + 2 + 4 * marks.index(mark)
                off = self.u16(ba + 2 + 2 * (bases.index(base) * n + self.u16(rec)))
                if off:
                    xy = lambda o: struct.unpack(">hh", self.d[o + 2:o + 6])
                    (bx, by), (mx, my) = xy(ba + off), xy(ma + self.u16(rec + 2))
                    return bx - mx, by - my
        return None

    def ligatures(self, feature):
        """[{(glif, ...): glif}, ...] özelliğin her araması için ayrı tablo"""
        (lookups, wanted), result = self._wanted("GSUB", feature), []
        for li in wanted:
            lo, table = lookups + self.u16(lookups + 2 + 2 * li), {}
            for k in range(self.u16(lo + 4)):
                so, kind = lo + self.u16(lo + 6 + 2 * k), self.u16(lo)
                if kind == 7:
                    kind, so = self.u16(so + 2), so + self.u32(so + 4)
                if kind != 4:
                    continue
                for x, first in enumerate(self._coverage(so + self.u16(so + 2))):
                    st = so + self.u16(so + 6 + 2 * x)
                    for y in range(self.u16(st)):
                        lig = st + self.u16(st + 2 + 2 * y)
                        rest = [self.u16(lig + 4 + 2 * z) for z in range(self.u16(lig + 2) - 1)]
                        table.setdefault((first, *rest), self.u16(lig))
            result.append(table)
        return result


def apply(tables, seq):
    for t in tables:
        out, i = [], 0
        while i < len(seq):
            for n in range(min(5, len(seq) - i), 1, -1):
                if tuple(seq[i:i + n]) in t:
                    out.append(t[tuple(seq[i:i + n])])
                    i += n
                    break
            else:
                out.append(seq[i])
                i += 1
        seq = out
    return seq


def devanagari(font: Font):
    cm = font.cmap
    letters = [c for c in [*range(0x915, 0x93A), *range(0x958, 0x960)] if c in cm]
    base = [t for f in ("akhn", "rkrf", "half", "vatu", "cjct", "pres") for t in font.ligatures(f)]
    chars = {c: cm[c] for c in range(0x900, 0x980) if c in cm}
    entries, where = [], {}   # (dizi, kod, tür) tür: 0 tam harf, 1 yarım harf, 2 işaret

    def add(seq, kind, tables=None):
        got = apply(tables or base, [cm[c] for c in seq])
        if len(got) != 1 or got[0] in chars.values() and got[0] not in where:
            return
        if got[0] not in where:
            where[got[0]] = PUA + len(where)
            chars[where[got[0]]] = got[0]
        entries.append((seq, where[got[0]], kind))

    for a in letters:
        add((a, VIRAMA), 1)
        for b in letters:
            add((a, VIRAMA, b), 0)
            if any(e[0] == (a, VIRAMA, b) for e in entries[-1:]):
                add((a, VIRAMA, b, VIRAMA), 1)
    reph = font.ligatures("rphf")
    add((0x930, VIRAMA), 3, reph)
    marks = font.ligatures("abvs") + font.ligatures("blws")
    for a in chars.copy():
        if 0x900 <= a < 0x980:
            for b in range(0x900, 0x964):
                if b in cm and (a in letters and 0x941 <= b <= 0x944 or 0x93A <= a <= 0x94C and b in (0x901, 0x902)):
                    add((a, b), 0 if a in letters else 2, marks)
    top = entries[[e[2] for e in entries].index(3)][1]   # reph'in kodu: işaretlerle birleşen biçimleri
    cm = {**cm, top: chars[top]}
    for a in range(0x93A, 0x950):
        if a in cm:
            add((a, top, 0x902), 2, marks)
            add((a, top), 2, marks)
    add((top, 0x902), 2, marks)
    entries.sort(key=lambda e: (e[0][0], -len(e[0]), e[0]))
    return chars, entries


def arabic_extra(font: Font):
    """Sunum biçimi olmayan harflerin sonda / başta / ortada biçimleri"""
    fina, init, medi = (font.singles(f) for f in ("fina", "init", "medi"))
    out = {}
    for i, c in enumerate(sorted(ARABIC_DUAL + ARABIC_RIGHT)):
        for k, forms in enumerate((fina, init, medi) if c in ARABIC_DUAL else (fina,)):
            out[ARABIC_PUA + 4 * i + k] = forms[font.cmap[c]]
    return out


def thai_marks(font: Font):
    """Tayca: ton işareti altındaki harfe ve sesliye göre yer değiştirir. Dönüş: (kod -> glif, harf sınıfları, tablo)"""
    cm = font.cmap
    letters, above, below = range(0xE01, 0xE2F), [0xE31, 0xE34, 0xE35, 0xE36, 0xE37, 0xE47, 0xE4D], [0xE38, 0xE39, 0xE3A]
    tones = [0xE48, 0xE49, 0xE4A, 0xE4B, 0xE4C]
    low = font.singles(lookup=2)                     # üstte sesli yokken ton işaretinin alçak biçimi
    short = {**font.singles(lookup=8), **font.singles(lookup=11), **font.singles(lookup=13)}   # altı kesik ญ ฎ ฏ ฐ
    step = 64                                        # 1/32 em: sapma ekranda yarım pikselden az
    codes, chars, rows, classes = {}, {}, [], []

    def code(glyph, x, y, plain):
        assert font.metrics(glyph)[0] == 0
        x, y = step * round(x / step), step * round(y / step)
        if (glyph, x, y) == (cm[plain], 0, 0):
            return plain
        if (glyph, x, y) not in codes:
            codes[glyph, x, y] = THAI_PUA + len(codes)
            chars[THAI_PUA + len(codes) - 1] = (glyph, x, y) if x or y else glyph
        return codes[glyph, x, y]

    def letter(glyph, plain):
        if glyph == cm[plain]:
            return plain
        if (glyph, 0, 0) not in codes:
            codes[glyph, 0, 0] = THAI_PUA + len(codes)
            chars[codes[glyph, 0, 0]] = glyph
        return codes[glyph, 0, 0]

    for c in letters:
        row = []
        for first in [None, *above, *below]:
            base = short.get(cm[c], cm[c]) if first in below else cm[c]
            b = letter(base, c)
            wide = font.metrics(base)[0]             # işaret, kalem harfin sonundayken çizilir
            at = font.anchor("mark", 4, base, cm[first]) or (wide, 0) if first else (0, 0)
            m1 = code(cm[first], at[0] - wide, at[1], first) if first else 0
            for tone in [None, *tones]:
                m2 = 0
                if tone:
                    g = cm[tone] if first in above else low[cm[tone]]
                    if first in above and (up := font.anchor("mkmk", 6, cm[first], g)):
                        xy = at[0] + up[0], at[1] + up[1]
                    else:
                        xy = font.anchor("mark", 4, base, g) or (wide, 0)
                    m2 = code(g, xy[0] - wide, xy[1], tone)
                row.append((0 if b == c else b, m1, m2))
        if row not in rows:
            rows.append(row)
        classes.append(rows.index(row))
    return chars, classes, rows


def thai_header(classes, rows):
    text = ["#pragma once", "#include <cstdint>",
            "// ÜRETİLMİŞ DOSYA: tools/build_fonts.py (Noto Sans Thai GSUB / GPOS tablolarından). Elle düzenlemeyin.",
            "namespace ThaiTable {",
            "// Harfin sınıfı (U+0E01...U+0E2E). kForms[sınıf][ses işareti][ton] = {harf (0: kendisi), ses işareti, ton}",
            "// Ses işareti: yok, 0E31, 0E34-0E37, 0E47, 0E4D, 0E38-0E3A. Ton: yok, 0E48-0E4C",
            f"inline constexpr uint8_t kClass[{len(classes)}] = {{{', '.join(map(str, classes))}}};",
            f"inline constexpr uint16_t kForms[{len(rows)}][11][6][3] = {{"]
    for row in rows:
        text.append("    {")
        for i in range(0, 66, 6):
            text.append("        {" + ", ".join("{" + ", ".join(f"0x{v:04X}" if v else "0" for v in t) + "}" for t in row[i:i + 6]) + "},")
        text.append("    },")
    return "\n".join([*text, "};", "} // namespace ThaiTable", ""])


def append_sd_fonts(path: Path):
    """unifont.bin'in sonuna yazı tiplerini ekler: 'TNXF', sayı, sonra {yer, sıkışık, açık} (küçük uçlu)"""
    data = path.read_bytes()[:UNIFONT_SIZE]
    assert len(data) == UNIFONT_SIZE and data[:4] == b"UNIF"
    off, table, body = UNIFONT_SIZE + 8 + 12 * len(SD_FONTS), b"", b""
    for i, name in enumerate(SD_FONTS):
        raw = Font(ROOT / "tools" / "fonts" / "sd" / f"{name}.ttf").strip(layout=i < 11)
        packed = zlib.compress(raw, 9)
        table += struct.pack("<LLL", off + len(body), len(packed), len(raw))
        body += packed
        print(f"{name}: {len(raw)} -> {len(packed)} bayt")
    path.write_bytes(data + b"TNXF" + struct.pack("<L", len(SD_FONTS)) + table + body)


def main():
    if len(sys.argv) > 1:
        append_sd_fonts(Path(sys.argv[1]))
        return
    src = ROOT / "tools" / "fonts"
    latin, arabic, thai, deva = (Font(src / f"{n}.ttf") for n in ("latin", "arabic", "thai", "devanagari"))

    def pick(font, *ranges):
        return {c: font.cmap[c] for a, b in ranges for c in range(a, b + 1) if c in font.cmap}

    deva_chars, entries = devanagari(deva)
    thai_chars, classes, forms = thai_marks(thai)
    fonts = [
        ("Latin", latin, pick(latin, (0x20, 0x24F), (0x250, 0x2AF), (0x2B9, 0x2DD), (0x300, 0x36F), (0x370, 0x3FF),
                              (0x400, 0x52F), (0x1E00, 0x1EFF), (0x2010, 0x2044), (0x20A0, 0x20BF), (0x2116, 0x2122))),
        ("Arabic", arabic, pick(arabic, (0x600, 0x6FF), (0x750, 0x77F), (0xFB50, 0xFBFF), (0xFDF2, 0xFDFD), (0xFE70, 0xFEFC))
         | arabic_extra(arabic)),
        ("Thai", thai, pick(thai, (0xE00, 0xE7F)) | thai_chars),
        ("Devanagari", deva, deva_chars),
    ]
    code = ["// ÜRETİLMİŞ DOSYA: tools/build_fonts.py. Elle düzenlemeyin.", '#include "ui_fonts.hpp"', "", "namespace UiFonts {"]
    table = ["const Blob kFonts[kCount] = {"]
    for name, font, chars in fonts:
        raw = font.subset(chars)
        packed = zlib.compress(raw, 9)
        code.append(f"static const unsigned char k{name}[] = {{")
        code += [",".join(map(str, packed[i:i + 40])) + "," for i in range(0, len(packed), 40)]
        code.append("};")
        table.append(f"    {{k{name}, {len(packed)}, {len(raw)}}},")
        print(f"{name}: {len(chars)} harf, {len(raw)} -> {len(packed)} bayt")
    code += table + ["};", "} // namespace UiFonts", ""]
    for app in ("overlay", "app"):
        (ROOT / app / "source" / "font_data.cpp").write_text("\n".join(code), encoding="utf-8", newline="\n")
    rows = [f"    {{{{{', '.join(f'0x{c:04X}' for c in (*seq, 0, 0, 0)[:4])}}}, 0x{cp:04X}, {kind}}}," for seq, cp, kind in entries]
    head = """#pragma once
#include <cstdint>
// ÜRETİLMİŞ DOSYA: tools/build_fonts.py (Noto Sans Devanagari GSUB tablosundan). Elle düzenlemeyin.
namespace DevaTable {
// kind: 0 tam harf, 1 yarım harf (ardından ünsüz gelir), 2 işaret, 3 reph (hece başındaki र्)
// İlk harfe göre sıralı; aynı harfte uzun dizi önce gelir
struct Entry { uint16_t seq[4]; uint16_t out; uint8_t kind; };
inline constexpr Entry kEntries[] = {
"""
    (ROOT / "overlay" / "include" / "deva_table.hpp").write_text(
        head + "\n".join(rows) + "\n};\n} // namespace DevaTable\n", encoding="utf-8", newline="\n")
    (ROOT / "overlay" / "include" / "thai_table.hpp").write_text(thai_header(classes, forms), encoding="utf-8", newline="\n")
    print(f"Hintçe dizi: {len(entries)}, Tayca: {len(thai_chars)} biçim, {len(forms)} sınıf")


if __name__ == "__main__":
    main()
