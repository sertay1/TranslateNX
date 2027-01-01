import sys, unicodedata as U
sys.path.insert(0,'tools')
from build_fonts import ARABIC_DUAL, ARABIC_PUA, ARABIC_RIGHT
# --- işaret aralıkları
def ranges(pred,blocks):
    cs=sorted(c for a,b in blocks for c in range(a,b) if pred(c)); o=[]
    for c in cs:
        if o and c==o[-1][1]+1: o[-1][1]=c
        else: o.append([c,c])
    return o
IND=[(0x900,0xF00),(0x1000,0x10A0),(0x1780,0x1800)]
mn=ranges(lambda c:U.category(chr(c))=='Mn',IND); mc=ranges(lambda c:U.category(chr(c))=='Mc',IND)
# --- Arapça biçim tablosu (unicodedata'dan; elle yazım hatası olmasın)
forms={}
for c in list(range(0xFB50,0xFE00))+list(range(0xFE70,0xFEFD)):
    p=U.decomposition(chr(c)).split()
    if len(p)==2 and p[0] in('<isolated>','<final>','<initial>','<medial>'):
        b=int(p[1],16); forms.setdefault(b,{})[p[0][1:-1]]=c
rows=[]
for b in range(0x0620,0x0700):
    if U.category(chr(b)) not in('Lo','Lm'): continue
    f=forms.get(b)
    if f: rows.append((b,f.get('isolated',b),f.get('final',f.get('isolated',b)),f.get('initial',0),f.get('medial',0)))
# sunum biçimi olmayan Peştuca/Sintçe harfler: bağlı biçimleri gömülü yazı tipinin özel kodlarındadır (tools/build_fonts.py)
for i,b in enumerate(sorted(ARABIC_DUAL+ARABIC_RIGHT)):
    assert b not in forms; k=ARABIC_PUA+4*i
    rows.append((b,b,k,k+1,k+2) if b in ARABIC_DUAL else (b,b,k,0,0))
rows=[r for r in rows if r[0]!=0x640]+[(0x640,)*5]
rows.sort()
lam=[(0x0622,0xFEF5,0xFEF6),(0x0623,0xFEF7,0xFEF8),(0x0625,0xFEF9,0xFEFA),(0x0627,0xFEFB,0xFEFC)]
for a,i,f in lam: assert U.decomposition(chr(i)).split()[1:]==['0644','%04X'%a] and U.decomposition(chr(f)).split()[1:]==['0644','%04X'%a]
dec=[]
for a,b in IND:
    for c in range(a,b):
        if U.category(chr(c)) in('Mc','Mn') and 0x980<=c<0xE00:
            n=[ord(x) for x in U.normalize('NFD',chr(c))]
            if len(n)>1: dec.append((c,n+[0]*(3-len(n))))
dec+= [(0x17BE,[0x17C1,0x17B8,0]),(0x17C4,[0x17C1,0x17B6,0])]
def tab(n,r): return "inline constexpr Range %s[] = {\n    %s\n};\n"%(n,",\n    ".join(", ".join("{0x%04X, 0x%04X}"%tuple(x) for x in r[i:i+6]) for i in range(0,len(r),6)))
o='''#pragma once
#include <cstdint>
// ÜRETİLMİŞ DOSYA: tests/gen_script_tables.py (Unicode veritabanından). Elle düzenlemeyin.
namespace ScriptTables {

struct Range { uint16_t lo, hi; };
struct ArabicForm { uint16_t cp, iso, fin, ini, med; }; // ini = 0: sola bağlanmaz
struct Split { uint16_t cp, a, b, c; };                 // iki/üç parçalı sesli işaretler

// Önceki harfin ÜSTÜNE çizilen, yer kaplamayan işaretler (Hint yazıları, Tayca, Laoca, Birmanca, Kmerce)
'''+tab('kOverlayMarks',mn)+'''
// Harfin yanına çizilen sesli işaretler: hücredeki boşluk kırpılır
'''+tab('kSpacingMarks',mc)+'''
inline constexpr ArabicForm kArabicForms[] = {
'''+"\n".join("    {0x%04X, 0x%04X, 0x%04X, 0x%04X, 0x%04X}, // %s"%(r+(U.name(chr(r[0])).replace('ARABIC LETTER ',''),)) for r in rows)+'''
};

inline constexpr Split kSplitVowels[] = {
'''+"\n".join("    {0x%04X, 0x%04X, 0x%04X, 0x%04X},"%((c,)+tuple(n)) for c,n in dec)+'''
};

template <size_t N>
constexpr bool inRanges(const Range (&t)[N], uint32_t cp) {
    if (cp < t[0].lo || cp > t[N - 1].hi) return false;
    size_t lo = 0, hi = N;
    while (lo < hi) {
        const size_t mid = (lo + hi) / 2;
        if (cp > t[mid].hi) lo = mid + 1;
        else if (cp < t[mid].lo) hi = mid;
        else return true;
    }
    return false;
}

constexpr bool isOverlayMark(uint32_t cp) { return inRanges(kOverlayMarks, cp); }
constexpr bool isSpacingMark(uint32_t cp) { return inRanges(kSpacingMarks, cp); }

// Harfleri birbirine değen yazılar: harf arasına ek boşluk konmaz
constexpr bool isJoinedScript(uint32_t cp) {
    return (cp >= 0x0600 && cp <= 0x06FF) || (cp >= 0x0900 && cp <= 0x0DFF) ||
           (cp >= 0x1000 && cp <= 0x109F) || (cp >= 0x1780 && cp <= 0x17FF) ||
           (cp >= 0xFB50 && cp <= 0xFDFF) || (cp >= 0xFE70 && cp <= 0xFEFC);
}

} // namespace ScriptTables
'''
o=o.replace('#include <cstdint>\n','#include <cstddef>\n#include <cstdint>\n',1)
open('overlay/include/script_tables.hpp','w',encoding='utf-8',newline='\n').write(o); print(len(mn),len(mc),len(rows),len(dec))
