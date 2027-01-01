<h1 align="center">TranslateNX V2.5.0</h1>

<div align="center">
  <img src="assets/logo.png" alt="TranslateNX Logo" width="200">
</div>

---

<p align="center">
  <b>(EN)</b> TranslateNX is a standalone real-time translation overlay for the Nintendo Switch. It works on its own with free API keys, or — optionally — with a PC, Mac, Android phone or iPhone on the same Wi-Fi for faster translation without API keys. It seamlessly reads text directly from your games and translates it on-the-fly with custom hotkeys, smart live auto-translate, and 100+ languages, breaking language barriers without needing any game-specific patches or mods.
</p>

<p align="center">
  <b>(TR)</b> TranslateNX, Nintendo Switch için anlık oyun içi çeviri aracıdır. Ücretsiz API anahtarlarıyla tek başına çalışır; istenirse aynı Wi-Fi'daki bir PC, Mac, Android telefon veya iPhone ile, API anahtarı gerekmeden daha hızlı çeviri yapar. Oyunlardaki metinleri doğrudan okuyup özel kısayollar, akıllı canlı çeviri ve 100+ dil desteğiyle anında çevirerek, oyun yamalarına veya modlarına ihtiyaç duymadan dil engellerini ortadan kaldırır.
</p>

<div align="center">
  <a href="#en-setup-and-usage-guide"><img src="https://img.shields.io/badge/Language-English-blue?style=for-the-badge" alt="English"></a>
  &nbsp;&nbsp;
  <a href="#tr-kurulum-ve-kullanım-rehberi"><img src="https://img.shields.io/badge/Dil-Türkçe-red?style=for-the-badge" alt="Türkçe"></a>
</div>

<p align="center">
  <img src="assets/TranslateNXBanner.png" alt="Nintendo Switch OLED running TranslateNX on a gaming desk" width="1000">
</p>

---

## (EN) Setup and Usage Guide

### ✨ Features & What's New

* **Real-Time In-Game Translation:** Trigger instant translation directly inside any game using your hotkey (default `L3 + R3`, or record any 2–3 button combo) without opening the menu or needing game mods.
* **Smart Live Auto-Translate:** Automatically detects new dialogue while you play, with motion filtering and a persistent local translation cache to save your API quota.
* **3 Display Modes:** **Full Screen** (in-place boxes over game text), **Selected Area** (custom subtitle/dialogue region), and **Classic List** (touch-scrollable side panel that also works on 6 MB RAM).
* **Original + Translation:** Turn on **Appearance > Original Text** to see the original on top and its translation below it, handy for learning a language.
* **102 Languages & Universal Font:** Auto-detects the game's source language and translates into 102 target languages with bundled `unifont.bin` fallback (57,086 BMP glyphs) plus Arabic/Persian/Urdu/Hebrew RTL shaping — no missing-glyph boxes.
* **Interface in 41 Languages:** The overlay, the `TranslateNX.nro` app, the Wi-Fi panel and the PC / Mac / Android / iPhone apps are available in English, Türkçe, Azərbaycanca, Bahasa Indonesia, Bahasa Melayu, Català, Čeština, Dansk, Deutsch, Eesti, Español, Filipino, Français, Hrvatski, Italiano, Latviešu, Lietuvių, Magyar, Nederlands, Norsk, Polski, Português, Română, Slovenčina, Slovenščina, Suomi, Svenska, Tiếng Việt, Ελληνικά, Български, Русский, Српски, Українська, العربية, فارسی, हिन्दी, ไทย, 日本語, 한국어, 简体中文 and 繁體中文. It starts in English; choose your language under UI Language.
* **Multiple Service Options:** Supports Google Cloud Vision, OCR.space, DeepL, Google Cloud Translate, and MyMemory, with live Active/Inactive key testing, per-key quota tracking, and instant `config.ini` reload without rebooting UltraHand.
* **Companion App (`TranslateNX.nro`) & Wi-Fi QR Panel:** Full Switch touchscreen support (tap & finger-drag scrolling), all 102 language flags, custom hotkey recorder, live overlay appearance preview, code-protected local Wi-Fi QR dashboard for editing keys from phone/PC, and a built-in GitHub auto-updater in both the overlay and NRO app.

<div align="center">
  <img src="assets/TranslateNX4EN.png" alt="TranslateNX Screenshot" width="1000">
</div>

### ⚠️ Step 1: Critical Prep & Requirements (Required)

Make sure your Switch meets these minimum versions and memory setting before installing to prevent crashes:

* **Firmware:** `23.x` and above
* **Atmosphère:** `1.12.1+`
* **[Ultrahand-Overlay](https://github.com/ppkantorski/Ultrahand-Overlay):** `2.5.4+`
* **[nx-ovlloader](https://github.com/WerWolv/nx-ovlloader):** `v2.0.3+`
* **Memory Setting (Required):** `Ultrahand > + > System > Overlay Memory = 10 MB` *(6 MB also works in Classic List mode)*

1. Open the Ultrahand menu.
2. Press `+` to open settings, then go to **System**.
3. Set **Overlay Memory** to **10 MB** and reboot your console.

### 💾 Step 2: Installation

**Method 1: Homebrew App Store (Automatic Installation)**
You can download and install **TranslateNX** directly on your Switch via the [HB App Store](https://apps.fortheusers.org/switch/TranslateNX).

<div align="center">
  <a href="https://apps.fortheusers.org/switch/TranslateNX">
    <img src="assets/hbappstore.png" alt="HB App Store" width="250">
  </a>
  <br>
  <a href="https://apps.fortheusers.org/switch/TranslateNX">HB Store Download Link</a>
</div>
<br>

**Method 2: Manual Installation**
You can install the application by downloading it on your computer and transferring it to your SD card:

* Download `TranslateNX_2.5.0.zip` from the [latest release](https://github.com/sertay1/TranslateNX/releases), extract it, and drag all contents directly to the root of your SD card (the files are already placed in their correct paths):
  * `switch/.overlays/translatenx.ovl`
  * `switch/TranslateNX/TranslateNX.nro`
  * `config/translate/unifont.bin`

*(Your existing `config/translate/config.ini` is preserved during updates and automatically created on first launch if missing.)*

### 🔑 Step 3: Getting API Keys

TranslateNX needs services to read (OCR) and translate text. For the best performance, we highly recommend using **Google Cloud Vision** for OCR and **DeepL** for Translation.

#### 🔍 OCR API Options

**1. Google Cloud Vision (1,000 Free Uses/Month) — ⭐ RECOMMENDED**

* Go to [Google Cloud Vision](https://cloud.google.com/vision) and click **"Try Vision AI Free"** to complete registration.
* On the Cloud Vision API page, click the **"Enable"** button.
* Go to the **Credentials** tab on the left menu and select **Create Credentials > API Key** from the top.
* Name your key. Under *API restrictions*, choose **Cloud Vision API**, click OK, and then **Create**. Your API key will appear in seconds.

**2. OCR.space (500 Free Uses/Day — No Card Needed) — Alternative**

* Register at [OCR.space Free Key](https://ocr.space/OCRAPI).
* Click the confirmation link sent to your email. You will receive a second email with your API key seconds after confirming.

#### 🌍 Translation API Options

**1. DeepL (500,000 Free Characters/Month) — ⭐ RECOMMENDED**

* Sign up at [DeepL](https://www.deepl.com), click your profile icon at the top right, then **Account**.
* Go to **API Plans** and subscribe to the **DeepL API Free** plan.
* Go to the **API Keys & Limits** tab and click **Create Key**.
* Name your key and click **Create Key**.

**2. Google Cloud Translate (500,000 Free Characters/Month) — Alternative**
*(Note: Google Cloud may ask for card details during signup, but it is free as long as you stay within the monthly quota.)*

* Go to [Google Cloud Translate](https://cloud.google.com/translate) and register.
* Enable the **Cloud Translation API**.
* Go to **Credentials > Create Credentials > API Key**, restrict it to **Cloud Translation API**, and click **Create**.

**3. MyMemory (5,000 Free Characters/Day) — Built-in Fallback**
Built right into TranslateNX with no API key required. Simply select it in Settings whenever you need a quick fallback.

### 📝 Step 4: Entering API Keys

You can enter your API keys using either of these methods:

* **Method 1 (Via Switch / Wi-Fi QR — Easiest):** Open **TranslateNX** from Hbmenu, select **Wi-Fi / QR Dashboard**, and scan the QR code from your phone or PC on the same Wi-Fi to paste your keys effortlessly — or enter them directly on Switch using the touchscreen / on-screen keyboard. You can also press `X` to live-test your keys and check remaining quotas right away.
* **Method 2 (From the overlay, without leaving the game):** Open **Translate Source > API Keys** in the overlay and scan the QR code shown there. The page works only while that screen is open. If you use the PC / phone app, you can also send the keys from its **Switch settings** page with the 6-digit code on that screen.
* **Method 3 (Via PC):** Connect your Switch to your PC, edit `SD:/config/translate/config.ini`, paste your API keys next to the respective fields, and save. The overlay detects changes live without rebooting UltraHand.

### 🎮 Step 5: How to Use

1. **Open UltraHand:** While in-game, swipe from the left edge of the screen to the right, or press **L + R + D-Pad Down + Right Stick** (or your UltraHand combo).
2. **Launch TranslateNX:** Select **TranslateNX** from the list. *(Tip: Press `Y` while hovering over it to add it to your UltraHand favorites/shortcut.)*
3. **Configure Settings:** Go to **Settings** (either in the overlay or in `TranslateNX.nro`) to select your OCR & Translation APIs, **Target Language** *(source language is detected automatically)*, **Display Mode**, **Appearance**, and **In-Game Hotkey**.
4. **Start Translating:** Choose **Translate** (triggers whenever you press your in-game hotkey) or **Live Translate** (automatically detects and translates new dialogue). Press your hotkey again anytime to hide or re-translate.
5. **Stay Updated:** Open the **Update** section in either the overlay or `TranslateNX.nro` to download and install new releases directly from GitHub while keeping your `config.ini` safe.

### 🖥️ Optional: PC / Phone Bridge

The bridge moves OCR and translation to a PC, Mac, Android phone or iPhone on the same Wi-Fi. No API key is needed.

1. **PC:** download `TranslateNX_PC.exe` and double-click it; there is nothing to extract or install (the first start takes a few seconds longer). **Mac** (Apple silicon, macOS 14 or later): open `TranslateNX_Mac.dmg` and drag TranslateNX to **Applications**. macOS blocks the first start because the app is not signed by Apple: allow it once under **System Settings > Privacy & Security > Open Anyway**. **Android:** install `TranslateNX_Android.apk`, open it and tap **Start**. **iPhone / iPad** (iOS 17.4 or later): install `TranslateNX_iPhone.ipa` from a computer with [Sideloadly](https://sideloadly.io) or [AltStore](https://altstore.io), turn on **Settings > Privacy & Security > Developer Mode**, trust your account under **Settings > General > VPN & Device Management**, open the app and allow local network access. Keep the app open on the screen while you play: iOS stops it in the background. With a free Apple account the app has to be refreshed every 7 days. On Windows, allow it through the firewall for **private networks**.
2. In the TranslateNX overlay choose **With PC / Phone**. The bridge is found automatically.
3. Choose **Free** (Google, needs internet), **Offline** (no internet; on PC the models download by themselves on first start, about 820 MB, once; on iPhone it needs iOS 18 or later and uses Apple's language packs) or **API** (your own key) for translation.
4. Names that should stay as they are (`Link, Zelda`) go into the **names not to translate** field.
5. While connected you can change the overlay settings (target language, screen area, hotkey, subtitle speed, box style, colors, font size, interface language) from the app under **Switch settings**. Changes reach the Switch within a few seconds. API keys can be sent too: open **Translate Source > API Keys** in the overlay and type the code shown there into the app. Saved keys are never shown in the app.
6. **Updates:** when a new release is published on GitHub, the app tells you as it opens and installs it only if you choose **Update Now**. On PC the app closes and opens again by itself; on Android the phone asks you to confirm the installation; on iPhone the release page opens and you install the new version the same way as before. You can check by hand or turn the check off under **Settings > Updates**.

**This is the fastest way to use TranslateNX:** the PC or phone does the heavy work. It is optional; without a bridge the Switch translates directly with your own API keys.

Under **API** in the bridge you can also use DeepL, Google Cloud, Microsoft Azure, MyMemory, Gemini, OpenAI, Claude, Groq, DeepSeek, Mistral, OpenRouter, or your own OpenAI-compatible server (Ollama, LM Studio). For OCR: Google Vision, OCR.space or Azure Vision. Leave the model empty to pick a fast one automatically.

*The bridge has no password and only accepts devices on your local network. Do not run it on public Wi-Fi.*

### 🛠️ Troubleshooting

* **"Certificate check failed":** the console clock is probably wrong. Fix the date in System Settings. As a last resort add `tls_verify=off` to `config.ini`; this lets others on the network intercept your API keys, and updates always stay verified.
* **Logs:** `SD:/config/translate/` contains the log files.

---

## 🔗 Contact and Support

* **All Links & Support:** [linktr.ee/sertay](https://linktr.ee/sertay)
* **Instagram:** `@cilsertay` · **YouTube:** `@SertAy` · **TikTok:** `@cilsertay` · **Discord:** `sertay`

---

## (TR) Kurulum ve Kullanım Rehberi

### ✨ Özellikler ve Yenilikler

* **Oyun İçi Anlık Çeviri:** Menü açmadan doğrudan oyundayken kısayolunuzla (varsayılan `L3 + R3`, veya kendi kaydedeceğiniz 2–3 tuşlu özel kombinasyon) ekrandaki metni oyun modu gerekmeden anında çevirin.
* **Akıllı Canlı Çeviri:** Oyun oynarken yeni diyalogları otomatik algılar; hareket filtresi ve kalıcı yerel çeviri önbelleği sayesinde API kotanızı korur.
* **3 Görüntüleme Modu:** **Tam Ekran** (oyun metinlerinin üstüne yerinde kutular), **Seçili Alan** (özel altyazı/diyalog bölgesi) ve **Klasik Liste** (6 MB RAM'de de çalışan dokunmatik kaydırılabilir yan panel).
* **Orijinal + Çeviri:** **Görünüm > Orijinal Metin** açıkken orijinal yazı üstte, çevirisi altında görünür; dil öğrenenler için.
* **102 Dil ve Evrensel Font:** Oyunun kaynak dilini otomatik algılar ve 102 hedef dile çevirir; dahili `unifont.bin` (57.086 BMP glifi) + Arapça/Farsça/Urduca/İbranice RTL desteği sayesinde tüm alfabeler kare/çarpı olmadan okunur.
* **41 Dilde Arayüz:** Overlay, `TranslateNX.nro`, Wi-Fi paneli; PC, Mac, Android ve iPhone uygulamaları 41 dilde kullanılabilir (Türkçe, İngilizce, Almanca, Arapça, Azerice, Bulgarca, Çekçe, Çince (Basitleştirilmiş ve Geleneksel), Danca, Endonezce, Estonca, Farsça, Felemenkçe, Filipince, Fince, Fransızca, Hintçe, Hırvatça, İspanyolca, İsveççe, İtalyanca, Japonca, Katalanca, Korece, Lehçe, Letonca, Litvanca, Macarca, Malayca, Norveççe, Portekizce, Romence, Rusça, Sırpça, Slovakça, Slovence, Tayca, Ukraynaca, Vietnamca ve Yunanca). İlk kurulumda İngilizce başlar; dilini Arayüz Dili ayarından seçebilirsin.
* **Çoklu Servis Seçeneği:** Google Cloud Vision, OCR.space, DeepL, Google Cloud Translate ve MyMemory destekler; canlı Aktif/Pasif anahtar testi, anahtar bazlı kalan kota takibi ve UltraHand'i yeniden başlatmadan anlık `config.ini` yenileme içerir.
* **Gelişmiş Yardımcı Uygulama (`TranslateNX.nro`) ve Wi-Fi QR Paneli:** Tam Switch dokunmatik ekran desteği (dokunma + parmakla akıcı kaydırma), 102 dil bayrağı, özel kısayol kaydedici, canlı görünüm önizlemesi, telefon/PC'den kod korumalı yerel Wi-Fi QR paneli ve hem overlay hem NRO içinde tek tuşla GitHub otomatik güncelleyici.

<div align="center">
  <img src="assets/TranslateNX4TR.png" alt="TranslateNX Ekran Görüntüsü" width="1000">
</div>

### ⚠️ 1. Aşama: Kritik Ön Hazırlık ve Gerekli Sürümler (Zorunlu)

Cihazın çökmesini (crash) önlemek için kurulumdan önce aşağıdaki minimum sürümlerin ve **UltraHand bellek ayarının** yapılı olması şarttır:

* **Firmware:** `23.x` ve üstü
* **Atmosphère:** `1.12.1+`
* **[Ultrahand-Overlay](https://github.com/ppkantorski/Ultrahand-Overlay):** `2.5.4+`
* **[nx-ovlloader](https://github.com/WerWolv/nx-ovlloader):** `v2.0.3+`
* **Bellek Ayarı (Zorunlu):** `Ultrahand > + > System > Overlay Memory = 10 MB` *(6 MB'de Klasik Liste modu sorunsuz çalışır)*

1. Ultrahand menüsünü açın.
2. `+` tuşuna basarak ayarlara, ardından **System** bölümüne girin.
3. **Overlay Memory** değerini **10 MB** yapıp konsolu yeniden başlatın.

### 💾 2. Aşama: Kurulum

**Yöntem 1: Homebrew App Store (Otomatik Kurulum)**
Uygulamayı doğrudan Switch üzerinden [HB App Store](https://apps.fortheusers.org/switch/TranslateNX) aracılığıyla indirip kurabilirsiniz.

<div align="center">
  <a href="https://apps.fortheusers.org/switch/TranslateNX">
    <img src="assets/hbappstore.png" alt="HB App Store" width="250">
  </a>
  <br>
  <a href="https://apps.fortheusers.org/switch/TranslateNX">HB Store İndirme Linki</a>
</div>
<br>

**Yöntem 2: Manuel Kurulum**
Uygulamayı bilgisayarınıza indirip SD kartınıza atarak kurabilirsiniz:

* [En güncel sürümden](https://github.com/sertay1/TranslateNX/releases) `TranslateNX_2.5.0.zip` dosyasını indirip çıkartın ve tüm içeriği doğrudan SD kartınızın ana dizinine sürükleyip bırakın (dosyalar kendi yollarına hazır yerleştirilmiştir):
  * `switch/.overlays/translatenx.ovl`
  * `switch/TranslateNX/TranslateNX.nro`
  * `config/translate/unifont.bin`

*(Mevcut `config/translate/config.ini` dosyanız güncellemelerde korunur; ilk kurulumda otomatik oluşturulur.)*

### 🔑 3. Aşama: Gerekli API'lerin Alınması

TranslateNX'in en iyi performansla çalışması için iki farklı sisteme ihtiyacı vardır. En iyi, en hızlı ve ücretsiz deneyim için OCR olarak **Google Cloud Vision**, çeviri için ise **DeepL** kullanmanızı tavsiye ederiz.

#### 🔍 OCR API Seçenekleri

**1. Google Cloud Vision (Aylık 1.000 Ücretsiz Kullanım) — ⭐ ÖNERİLEN**

* [Google Cloud Vision](https://cloud.google.com/vision) adresine gidin ve **"Try Vision AI Free"** butonuna tıklayıp kayıt işlemlerini tamamlayın.
* Açılan Cloud Vision API sayfasında **"Enable"** (Etkinleştir) butonuna basın.
* Sol menüden **Credentials** (Kimlik Bilgileri) sekmesine girin ve üstten **Create Credentials > API Key** yolunu izleyin.
* API anahtarınıza bir isim verin. *API restrictions* kısmından **Cloud Vision API**'yi seçip OK'a, ardından **Create**'e basın. Anahtarınız saniyeler içinde oluşacaktır.

**2. OCR.space (Günlük 500 Ücretsiz Kullanım — Kart Gerektirmez) — Alternatif**

* [OCR.space Free Key](https://ocr.space/OCRAPI) adresinden kayıt olun.
* E-posta adresinize gelen onay bağlantısına tıklayın. Onayladıktan saniyeler sonra API anahtarınızın bulunduğu ikinci bir e-posta alacaksınız.

#### 🌍 Çeviri API Seçenekleri

**1. DeepL (Aylık 500.000 Ücretsiz Karakter) — ⭐ ÖNERİLEN**

* [DeepL](https://www.deepl.com) sitesine gidip kayıt olun. Sağ üstteki profil simgenize, ardından **Account / Hesap** butonuna tıklayın.
* **API Plans** menüsüne girin ve ücretsiz **DeepL API Free** planına abone olun.
* **API Keys & Limits** sekmesine tıklayın ve **Create Key** butonuna basın.
* Anahtarınıza bir isim verin ve **Create Key**'e tıklayın.

**2. Google Cloud Translate (Aylık 500.000 Ücretsiz Karakter) — Alternatif**
*(Not: Kayıt sırasında kart bilgisi isteyebilir ancak aylık kotayı aşmadığınız sürece tamamen ücretsizdir.)*

* [Google Cloud Translate](https://cloud.google.com/translate) adresine gidin ve kayıt işlemlerini tamamlayın.
* **Cloud Translation API** sayfasında **"Enable"** butonuna basın.
* **Credentials > Create Credentials > API Key** yolunu izleyip **Cloud Translation API** kısıtlamasını seçin ve **Create** butonuna basın.

**3. MyMemory (Günlük 5.000 Ücretsiz Karakter) — Dahili Kurtarıcı**
TranslateNX içinde hazır kurulu gelir, API anahtarı almanıza gerek yoktur. Ayarlardan doğrudan seçip pratik yedek olarak kullanabilirsiniz.

### 📝 4. Aşama: API Anahtarları Nereye Girilecek?

Aldığınız API anahtarlarını uygulamaya tanıtmak için iki yöntemden birini kullanabilirsiniz:

* **Yöntem 1 (Switch / Wi-Fi QR ile — En Pratik):** Hbmenu üzerinden **TranslateNX** uygulamasını açın, **Telefon / PC'den Wi-Fi ile Düzenle (QR)** panelinden QR kodu okutup aynı Wi-Fi'daki telefon veya bilgisayarınızdan anahtarları kolayca yapıştırın (isterseniz Switch dokunmatik/ekran klavyesiyle de yazabilirsiniz). Aynı ekranda `X` tuşuyla anahtarların çalışıp çalışmadığını ve kalan kotaları anında test edebilirsiniz.
* **Yöntem 2 (Overlay'den, oyundan çıkmadan):** Overlay'de **Çeviri Kaynağı > API Anahtarları**'nı açıp oradaki QR kodu okutun. Sayfa yalnızca o ekran açıkken çalışır. PC / telefon uygulamasını kullanıyorsanız anahtarları, o ekrandaki 6 haneli kodla uygulamanın **Switch ayarları** sayfasından da gönderebilirsiniz.
* **Yöntem 3 (Bilgisayar Üzerinden):** Switch'inizi bilgisayarınıza bağlayın, `SD:/config/translate/config.ini` dosyasını açıp API anahtarlarını ilgili satırlara yapıştırın ve kaydedin. Overlay yeni anahtarları UltraHand'i yeniden başlatmadan otomatik algılar.

### 🎮 5. Aşama: Uygulamanın Kullanımı

1. **UltraHand'i Açın:** Oyundayken parmağınızı ekranın sol kenarından sağa doğru kaydırarak veya **L + R + D-Pad Aşağı + Sağ Analog (R-Stick)** kombinasyonuna basarak UltraHand arayüzünü çağırın.
2. **TranslateNX'i Başlatın:** Listeden **TranslateNX**'i seçip açın. *(İpucu: Üzerindeyken `Y` tuşuna basarak favori kısayol atayabilirsiniz.)*
3. **Ayarları Yapılandırın:** **Ayarlar** bölümünden (overlay içinden veya `TranslateNX.nro` üzerinden) OCR/Çeviri API'lerini, **Hedef Dili** *(kaynak dil otomatik algılanır)*, **Çeviri Modunu**, **Görünümü** ve **Oyun İçi Kısayolu** seçin.
4. **Çeviriye Başlayın:** **Çevir** (kısayolunuza bastığınızda anında çevirir) veya **Canlı Çeviri** (yeni diyalogları otomatik algılayıp çevirir) seçeneğiyle başlayın. Kısayola tekrar basarak çeviriyi gizleyebilir veya yenileyebilirsiniz.
5. **Güncel Kalın:** Hem overlay hem de `TranslateNX.nro` içindeki **Güncelleme** sekmesinden `config.ini` dosyanız korunarak yeni sürümleri doğrudan GitHub üzerinden kurabilirsiniz.

### 🖥️ İsteğe Bağlı: PC / Telefon Köprüsü

Köprü, yazı okuma ve çeviriyi aynı Wi-Fi'daki PC'ye, Mac'e, Android telefona veya iPhone'a yaptırır. API anahtarı gerekmez.

1. **PC:** `TranslateNX_PC.exe` dosyasını indirip çift tıklayın; çıkartma veya kurulum yok (ilk açılış birkaç saniye uzun sürer). **Mac** (Apple işlemcili, macOS 14 veya üstü): `TranslateNX_Mac.dmg` dosyasını açıp TranslateNX'i **Uygulamalar**'a sürükleyin. Uygulama Apple tarafından imzalanmadığı için macOS ilk açılışı engeller: bir kez **Sistem Ayarları > Gizlilik ve Güvenlik > Yine de Aç** ile izin verin. **Android:** `TranslateNX_Android.apk` dosyasını kurup açın ve **Başlat**'a dokunun. **iPhone / iPad** (iOS 17.4 veya üstü): `TranslateNX_iPhone.ipa` dosyasını bilgisayardan [Sideloadly](https://sideloadly.io) veya [AltStore](https://altstore.io) ile kurun, **Ayarlar > Gizlilik ve Güvenlik > Geliştirici Modu**'nu açın, **Ayarlar > Genel > VPN ve Aygıt Yönetimi** bölümünden hesabınıza güvenin, uygulamayı açıp yerel ağ iznini verin. Oynarken uygulama ekranda açık kalsın: iOS arka plandaki uygulamayı durdurur. Ücretsiz Apple hesabıyla uygulamanın 7 günde bir yenilenmesi gerekir. Windows sorarsa güvenlik duvarında **özel ağlar** için izin verin.
2. TranslateNX overlay'inde **PC / Telefon ile** seçeneğine girin. Köprü otomatik bulunur.
3. Çeviri için **Ücretsiz** (Google, internet gerekir), **Çevrimdışı** (internetsiz; PC'de modeller ilk açılışta kendiliğinden iner, yaklaşık 820 MB, bir kez; iPhone'da iOS 18 veya üstü gerekir ve Apple'ın dil paketleri kullanılır) veya **API** (kendi anahtarınız) seçin.
4. Olduğu gibi kalmasını istediğiniz isimleri (`Link, Zelda`) **Çevrilmeyecek isimler** alanına yazın.
5. Bağlıyken overlay ayarlarını (hedef dil, ekran alanı, kısayol, altyazı hızı, kutu stili, renkler, yazı boyutu, arayüz dili) uygulamadaki **Switch ayarları** bölümünden değiştirebilirsiniz. Değişiklik birkaç saniyede Switch'e ulaşır. API anahtarları da gönderilebilir: overlay'de **Çeviri Kaynağı > API Anahtarları**'nı açıp oradaki kodu uygulamaya yazın. Kayıtlı anahtarlar uygulamada hiçbir zaman gösterilmez.
6. **Güncellemeler:** GitHub'da yeni bir sürüm yayınlanınca uygulama açılışta haber verir ve yalnızca **Şimdi Güncelle** derseniz kurar. PC'de uygulama kapanıp kendiliğinden yeniden açılır; Android'de telefon kurulumu onaylamanızı ister; iPhone'da sürüm sayfası açılır, yeni sürümü ilk kurduğunuz gibi kurarsınız. **Ayarlar > Güncellemeler** bölümünden elle denetleyebilir veya açılıştaki denetimi kapatabilirsiniz.

**TranslateNX'i kullanmanın en hızlı yolu budur:** ağır işi PC veya telefon yapar. Zorunlu değildir; köprü olmadan Switch, kendi API anahtarlarınızla doğrudan çeviri yapar.

Köprüde **API** bölümünden DeepL, Google Cloud, Microsoft Azure, MyMemory, Gemini, OpenAI, Claude, Groq, DeepSeek, Mistral, OpenRouter veya kendi OpenAI uyumlu sunucunuz (Ollama, LM Studio) da kullanılabilir. OCR için: Google Vision, OCR.space veya Azure Vision. Modeli boş bırakırsanız hızlı bir model otomatik seçilir.

*Köprünün şifresi yoktur ve yalnızca yerel ağdaki cihazları kabul eder. Herkese açık Wi-Fi'da çalıştırmayın.*

### 🛠️ Sorun Giderme

* **"Sertifika doğrulanamadı":** Büyük olasılıkla konsolun saati yanlıştır; Sistem Ayarları'ndan tarihi düzeltin. Son çare olarak `config.ini` dosyasına `tls_verify=off` ekleyebilirsiniz; bu durumda API anahtarlarınız ağdaki başkaları tarafından ele geçirilebilir. Güncellemeler her zaman doğrulanır.
* **Günlükler:** `SD:/config/translate/` klasöründedir.

---

## 🔗 İletişim ve Destek

* **Tüm Bağlantılar & Destek:** [linktr.ee/sertay](https://linktr.ee/sertay)
* **Instagram:** `@cilsertay` · **YouTube:** `@SertAy` · **TikTok:** `@cilsertay` · **Discord:** `sertay`

---

## 📄 License / Lisans

Tüm hakları saklıdır (All Rights Reserved) — © 2026 SertAy.  
Bu projenin kodlarının kopyalanması, üzerinde değişiklik yapılması veya izinsiz dağıtılması yasaktır. Lütfen `LICENSE` dosyasını inceleyiniz.

Copying, modifying, or unauthorized distribution of the code is strictly prohibited. Please see the `LICENSE` file for details.
