"""Logoyu büyütüp keskinleştirir ve uygulama simgelerini üretir.

  python tools/build_logo.py

Kaynak: tools/logo_source.png. Çıktı: PC penceresindeki logo ve icon.ico, Mac ve iPhone simgesi, Android logosu ve tek renkli simge.
"""
from pathlib import Path

from PIL import Image, ImageDraw, ImageFilter

ROOT = Path(__file__).resolve().parent.parent
PC, RES = ROOT / "companion_pc", ROOT / "companion_android/app/src/main/res"
RED, BLUE, PAPER = (255, 65, 58), (6, 164, 245), (246, 246, 244)
BIG = 8  # kaynak küçük ve kenarları tırtıklı: bu kat büyütülüp eşiklenir


def masks() -> tuple[Image.Image, Image.Image]:
    with Image.open(ROOT / "tools/logo_source.png") as f:
        src = f.convert("RGBA")
    out = []
    for red in (True, False):
        m = Image.new("L", src.size)
        m.putdata([a if (r > b) == red else 0 for r, _g, b, a in src.get_flattened_data()])
        m = m.resize((src.width * BIG, src.height * BIG), Image.LANCZOS).filter(ImageFilter.GaussianBlur(7))
        out.append(m.point(lambda v: 255 if v >= 128 else 0))
    return out[0], out[1]


def paint(red: Image.Image, blue: Image.Image, size: tuple[int, int]) -> Image.Image:
    img = Image.new("RGBA", size, RED + (0,))
    for m, color in ((red, RED), (blue, BLUE)):
        layer = Image.new("RGBA", size, color + (0,))
        layer.putalpha(m.resize(size, Image.LANCZOS))
        img = Image.alpha_composite(img, layer)
    return img


def tile(size: int, k: int) -> Image.Image:
    img = Image.new("RGBA", (size * k, size * k), PAPER + (0,))
    ImageDraw.Draw(img).rounded_rectangle((0, 0, size * k - 1, size * k - 1), round(size * k * 0.22), fill=PAPER + (255,))
    return img


def icon(size: int, red: Image.Image, blue: Image.Image) -> Image.Image:
    k = 8 if size <= 64 else 4
    img, n = tile(size, k), size * k
    if size > 64:  # logonun kendisi
        w = round(n * 0.86)
        logo = paint(red, blue, (w, round(w * red.height / red.width)))
        img.alpha_composite(logo, ((n - w) // 2, (n - logo.height) // 2 + round(n * 0.02)))
    else:  # küçük boyda düğmeler ve ince çerçeve seçilmez: kalın gövde, büyük A文

        def body(color, left: bool) -> Image.Image:
            layer = Image.new("RGBA", (n, n), color + (0,))
            p = ImageDraw.Draw(layer)
            box = (n * 0.045, n * 0.15, n * 0.955, n * 0.79)
            p.rounded_rectangle(box, n * 0.17, fill=color + (255,))
            if not left:  # konuşma balonu ucu
                p.polygon([(n * 0.58, n * 0.76), (n * 0.83, n * 0.76), (n * 0.83, n * 0.95)], fill=color + (255,))
            cut = Image.new("L", (n, n), 0)
            ImageDraw.Draw(cut).rectangle((0, 0, n / 2, n) if left else (n / 2, 0, n, n), fill=255)
            layer.putalpha(Image.composite(layer.getchannel("A"), Image.new("L", (n, n), 0), cut))
            return layer

        img.alpha_composite(body(RED, True))
        img.alpha_composite(body(BLUE, False))
        # Harfler logodan kesilir, beyaz basılır
        for m, box, x in ((red, (143, 72, 220, 150), 0.10), (blue, (220, 70, 292, 150), 0.53)):
            glyph = m.crop(tuple(v * BIG for v in box))
            glyph = glyph.crop(glyph.getbbox())
            h = round(n * 0.40)
            w = round(n * 0.37)
            glyph = glyph.resize((w, h), Image.LANCZOS)
            if size <= 24:
                glyph = glyph.filter(ImageFilter.MaxFilter(2 * (k // 4) + 1))
            img.paste((255, 255, 255, 255), (round(n * x), round(n * 0.27)), glyph)
    return img.resize((size, size), Image.LANCZOS)


def mac_icon(red: Image.Image, blue: Image.Image) -> None:
    """Mac simgelerinin çevresinde boşluk olur: 1024'lük alanda 824'lük kutu."""
    img = Image.new("RGBA", (1024, 1024), PAPER + (0,))
    img.alpha_composite(icon(824, red, blue), (100, 100))
    img.save(PC / "icon.icns", format="ICNS")


def ios_icon(red: Image.Image, blue: Image.Image) -> None:
    """Köşeleri iPhone keser: dolu, saydamsız kare."""
    img = Image.new("RGBA", (1024, 1024), PAPER + (255,))
    logo = paint(red, blue, (840, round(840 * red.height / red.width)))
    img.alpha_composite(logo, (92, (1024 - logo.height) // 2 + 20))
    img.convert("RGB").save(ROOT / "companion_ios/app/Assets.xcassets/AppIcon.appiconset/icon.png", optimize=True)


def main() -> None:
    red, blue = masks()
    mac_icon(red, blue)
    ios_icon(red, blue)
    logo = paint(red, blue, (868, 530))
    logo.save(PC / "logo.png", optimize=True)
    (RES / "drawable-nodpi").mkdir(exist_ok=True)
    logo.save(RES / "drawable-nodpi/logo.png", optimize=True)

    pics = [icon(s, red, blue) for s in (256, 128, 64, 48, 40, 32, 24, 20, 16)]
    pics[0].save(PC / "icon.ico", format="ICO", sizes=[p.size for p in pics], append_images=pics[1:])

    # Android: ön plan 108dp'lik alanın ortasındaki 66dp'ye sığmalı
    fg = Image.new("RGBA", (432, 432), RED + (0,))
    art = paint(red, blue, (262, 160))
    fg.alpha_composite(art, (85, 140))
    fg.save(RES / "drawable-nodpi/ic_launcher_fg_logo.png", optimize=True)
    mono = Image.new("RGBA", fg.size, (255, 255, 255, 0))
    mono.putalpha(fg.getchannel("A"))
    mono.save(RES / "drawable-nodpi/ic_launcher_mono.png", optimize=True)


if __name__ == "__main__":
    main()
