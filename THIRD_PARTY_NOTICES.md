# Third-party fonts / Üçüncü taraf yazı tipleri

`translatenx.ovl` and `TranslateNX.nro` embed subsets of these fonts (made by `tools/build_fonts.py`; the originals are in `tools/fonts/`) / `translatenx.ovl` ve `TranslateNX.nro` bu yazı tiplerinin küçültülmüş hâllerini içerir (`tools/build_fonts.py` üretir; asılları `tools/fonts/` içindedir):

| File | Font | Copyright | License |
| --- | --- | --- | --- |
| `tools/fonts/arabic.ttf` | Noto Naskh Arabic UI 1.08 | © 2013 Google Inc. | [SIL Open Font License 1.1](https://openfontlicense.org) |
| `tools/fonts/devanagari.ttf` | Noto Sans Devanagari UI 2.000 | © 2015 Google Inc. | [SIL Open Font License 1.1](https://openfontlicense.org) |
| `tools/fonts/thai.ttf` | Noto Sans Thai UI 1.04 | © 2012 Google Inc. | [SIL Open Font License 1.1](https://openfontlicense.org) |
| `tools/fonts/sd/*.ttf` | Noto Sans Armenian 2.008, Bengali 3.011, Ethiopic 2.102, Georgian 2.005, Gujarati 2.106, Gurmukhi 2.004, Hebrew 3.001, Kannada 2.006, Khmer 2.004, Lao 2.003, Malayalam 2.104, Myanmar 2.107, Sinhala 3.000, Tamil 2.004, Telugu 2.005 (stored at the end of `unifont.bin`) | © 2022-2025 [The Noto Project Authors](https://github.com/notofonts) | [SIL Open Font License 1.1](https://openfontlicense.org) |
| `tools/fonts/latin.ttf` | Roboto 2.138 | © 2011 Google Inc. | [Apache License 2.0](https://www.apache.org/licenses/LICENSE-2.0) |

The copyright and license text is also kept inside each font file.
The terms in `LICENSE` do not apply to these fonts. / `LICENSE` dosyasındaki koşullar bu yazı tipleri için geçerli değildir.

# PC and phone interface libraries / PC ve telefon arayüz kitaplıkları

| Used in | Library | License |
| --- | --- | --- |
| PC, iPhone | [HeroUI](https://heroui.com) 3 | Apache License 2.0 |
| PC, iPhone | React, React Aria, Tailwind CSS and their dependencies | MIT, Apache License 2.0 |
| PC, iPhone | [Lucide](https://lucide.dev) icons | ISC |
| PC, iPhone | [Inter](https://rsms.me/inter/) font | SIL Open Font License 1.1 |
| PC | [pywebview](https://pywebview.flowrl.com) | BSD 3-Clause |
| Android | [Jetpack Compose Material 3](https://developer.android.com/jetpack/androidx/releases/compose-material3) | Apache License 2.0 |
| iPhone | [Ktor](https://ktor.io), [kotlinx.coroutines](https://github.com/Kotlin/kotlinx.coroutines), [kotlinx.serialization](https://github.com/Kotlin/kotlinx.serialization), [AtomicFU](https://github.com/Kotlin/kotlinx-atomicfu) | Apache License 2.0 |

Full license texts of the PC libraries / PC kitaplıklarının tam lisans metinleri: `companion_pc/ui/public/licenses.txt`
(in the installed program / kurulu programda: `_internal/ui/dist/licenses.txt`).
