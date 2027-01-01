<h1 align="center">TranslateNX</h1>

<div align="center">
  <img src="assets/logo.png" alt="TranslateNX Logo" width="160">
</div>

<p align="center">
  <b>(EN)</b> Real-time in-game translation for Nintendo Switch. Use it with your PC or phone without any API key, or on the Switch alone with free API keys.
</p>

<p align="center">
  <b>(TR)</b> Nintendo Switch için anlık oyun içi çeviri. PC veya telefonunla API anahtarı olmadan, ya da ücretsiz API anahtarlarıyla yalnızca Switch'te kullan.
</p>

<div align="center">
  <a href="#en-setup-and-usage-guide"><img src="https://img.shields.io/badge/Language-English-blue?style=for-the-badge" alt="English"></a>
  &nbsp;&nbsp;
  <a href="#tr-kurulum-ve-kullanım-rehberi"><img src="https://img.shields.io/badge/Dil-Türkçe-red?style=for-the-badge" alt="Türkçe"></a>
  &nbsp;&nbsp;
  <a href="https://github.com/sertay1/TranslateNX/releases/latest"><img src="https://img.shields.io/badge/Download-İndir-brightgreen?style=for-the-badge" alt="Download / İndir"></a>
</div>

<br>

<p align="center">
  <img src="assets/TranslateNXBanner.png" alt="Nintendo Switch OLED running TranslateNX on a gaming desk" width="1000">
</p>

---

## (EN) Setup and Usage Guide

### 🚀 Two Ways to Use It

| | 💻 With PC / Phone (Recommended) | 🎮 Switch Only |
| :--- | :--- | :--- |
| **API key** | Not needed | Needed (free ones are enough) |
| **Speed** | Fastest | Good |
| **You need** | Windows PC, Mac, Android or iPhone on the same Wi-Fi | Just the Switch with internet |
| **Works offline** | Yes (Offline mode) | No |
| **Setup** | [Step 3A](#-step-3a-connect-your-pc-or-phone) | [Step 3B](#-step-3b-switch-only-api-keys) |

Steps 1 and 2 are the same for both. You can switch between the two at any time.

### ⚠️ Step 1: Requirements

* **Firmware:** `23.x` and above
* **Atmosphère:** `1.12.1+`
* **[Ultrahand-Overlay](https://github.com/ppkantorski/Ultrahand-Overlay):** `2.5.4+`
* **[nx-ovlloader](https://github.com/WerWolv/nx-ovlloader):** `v2.0.3+`
* **Overlay Memory:** open the Ultrahand menu, press `+`, go to **System**, set **Overlay Memory** to **10 MB** and reboot. *(6 MB only runs the Classic List mode.)*

> [!IMPORTANT]
> Do not skip the memory setting. It prevents crashes.

### 💾 Step 2: Install on the Switch

**Manual:** download `TranslateNX_2.5.0.zip` from the [latest release](https://github.com/sertay1/TranslateNX/releases/latest) and extract it to the root of your SD card. Your existing settings are kept.

**Or from the Homebrew App Store:**

<div align="center">
  <a href="https://apps.fortheusers.org/switch/TranslateNX">
    <img src="assets/hbappstore.png" alt="HB App Store" width="250">
  </a>
  <br>
  <a href="https://apps.fortheusers.org/switch/TranslateNX">HB Store Download Link</a>
</div>

### 💻 Step 3A: Connect Your PC or Phone

1. Download the app for your device from the [latest release](https://github.com/sertay1/TranslateNX/releases/latest) and open it:

   | Device | File | How to open |
   | :--- | :--- | :--- |
   | **Windows** | `TranslateNX_PC.exe` | Double-click it. Nothing to install. |
   | **Android** 8.0+ | `TranslateNX_Android.apk` | Install it, open it and tap **Start**. |
   | **Mac** (Apple silicon, macOS 14+) | `TranslateNX_Mac.dmg` | Drag it to **Applications**. See the note below. |
   | **iPhone / iPad** (iOS 17.4+) | `TranslateNX_iPhone.ipa` | Install it from a computer. See the note below. |

2. Connect the device to the **same Wi-Fi** as your Switch.
3. In the TranslateNX overlay choose **With PC / Phone**. The device is found automatically.

That's it, you can start translating.

<details>
<summary><b>Notes for Windows, Mac and iPhone</b></summary>

* **Windows:** if the firewall asks, allow it for **private networks**.
* **Mac:** macOS blocks the first start because the app is not signed by Apple. Allow it once under **System Settings > Privacy & Security > Open Anyway**.
* **iPhone / iPad:**
  1. Install the file from a computer with [Sideloadly](https://sideloadly.io) or [AltStore](https://altstore.io).
  2. Turn on **Settings > Privacy & Security > Developer Mode**.
  3. Trust your account under **Settings > General > VPN & Device Management**.
  4. Open the app and allow local network access.
  5. Keep the app open on the screen while you play. iOS stops it in the background.

  With a free Apple account the app has to be refreshed every 7 days.

</details>

<details>
<summary><b>Translation options: Free, Offline, API</b></summary>

* **Free:** Google, needs internet.
* **Offline:** no internet needed. On PC the models download once on first start (about 820 MB). On iPhone it needs iOS 18 or later.
* **API:** your own key for DeepL, Google Cloud, Microsoft Azure, MyMemory, Gemini, OpenAI, Claude, Groq, DeepSeek, Mistral, OpenRouter or an OpenAI-compatible server (Ollama, LM Studio). For reading text: Google Vision, OCR.space or Azure Vision. Leave the model empty to pick a fast one automatically.

Names that should stay as they are (`Link, Zelda`) go into the **names not to translate** field.

</details>

<details>
<summary><b>Changing Switch settings from the app, updates, security</b></summary>

* **Switch settings:** change the target language, screen area, hotkey, box style, colors, font size and more from the app. Changes reach the Switch within a few seconds.
* **Sending API keys:** open **Translate Source > API Keys** in the overlay and type the code shown there into the app.
* **Updates:** the app tells you when a new version is out and installs it only if you choose **Update Now**. On iPhone it opens the download page. You can turn the check off under **Settings > Updates**.
* **Security:** the app has no password and only accepts devices on your local network. Do not run it on public Wi-Fi.

</details>

### 🔑 Step 3B: Switch Only (API Keys)

*Skip this step if you use a PC or phone.*

You need one service to **read** the text and one to **translate** it. Click a service to see how to get its key:

**Reading text (OCR)**

<details>
<summary><b>Google Cloud Vision</b>: 1,000 free uses per month ⭐ Recommended</summary>

1. Go to [Google Cloud Vision](https://cloud.google.com/vision), click **"Try Vision AI Free"** and sign up.
2. On the Cloud Vision API page click **"Enable"**.
3. Go to **Credentials > Create Credentials > API Key**.
4. Under *API restrictions* choose **Cloud Vision API**, click OK, then **Create**.

</details>

<details>
<summary><b>OCR.space</b>: 500 free uses per day, no card needed</summary>

1. Register at [OCR.space](https://ocr.space/OCRAPI).
2. Click the confirmation link in the email. Your key arrives in a second email.

</details>

**Translation**

<details>
<summary><b>DeepL</b>: 500,000 free characters per month ⭐ Recommended</summary>

1. Sign up at [DeepL](https://www.deepl.com), click your profile icon, then **Account**.
2. Go to **API Plans** and choose the **DeepL API Free** plan.
3. Go to **API Keys & Limits** and click **Create Key**.

</details>

<details>
<summary><b>Google Cloud Translate</b>: 500,000 free characters per month</summary>

1. Go to [Google Cloud Translate](https://cloud.google.com/translate) and sign up. Google may ask for card details; it is free as long as you stay within the monthly quota.
2. Enable the **Cloud Translation API**.
3. Go to **Credentials > Create Credentials > API Key**, restrict it to **Cloud Translation API** and click **Create**.

</details>

<details>
<summary><b>MyMemory</b>: 5,000 free characters per day, no key needed</summary>

Built in. Just select it in Settings.

</details>

**Entering your keys** (pick one):

* **With a QR code (easiest):** open **Translate Source > API Keys** in the overlay, or **Edit from a phone or PC over Wi-Fi** in the TranslateNX app in Hbmenu. Scan the code with a phone on the same Wi-Fi and paste your keys.
* **On the Switch:** type them in the TranslateNX app in Hbmenu. Press `X` to test your keys and see the remaining quota.
* **On the SD card:** edit `SD:/config/translate/config.ini`.

### 🎮 Step 4: Start Translating

1. In the game, open Ultrahand: swipe from the left edge of the screen, or press **L + R + D-Pad Down + Right Stick** (or your own combo).
2. Select **TranslateNX**, then choose your **Target Language** in **Settings**. The game's language is detected automatically.
3. Choose how to translate:
   * **Translate:** translates when you press the hotkey (`L3 + R3` by default). Press it again to hide.
   * **Live Translate:** translates new dialogue by itself as you play.

**To update:** open the **Update** section in the overlay or in the TranslateNX app.

<div align="center">
  <img src="assets/TranslateNX4EN.png" alt="TranslateNX Screenshot" width="1000">
</div>

### ✨ Features

* **3 display modes:** Full Screen (boxes over the game text), Selected Area, and Classic List (side panel)
* **Original Text mode:** the original on top and its translation below it, great for learning a language
* **102 target languages** with proper letters for Arabic, Persian, Hindi, Thai and more
* **Interface in 41 languages.** It starts in English; change it under **UI Language**.
* **Your own look:** box style, colors, opacity, font size and hotkey
* **Saves your quota:** repeated text is not translated again
* **No game patches or mods needed**

### 🛠️ Troubleshooting

* **"Certificate check failed":** check that the date and time of your Switch are correct in System Settings.
* **The app is not found:** both devices must be on the same Wi-Fi, and the app must be open. On Windows, allow it through the firewall for private networks.
* **Something else:** the log files are in `SD:/config/translate/`. You can report the problem under [Issues](https://github.com/sertay1/TranslateNX/issues).

---

## (TR) Kurulum ve Kullanım Rehberi

### 🚀 İki Kullanım Yolu

| | 💻 PC / Telefon ile (Önerilen) | 🎮 Yalnızca Switch |
| :--- | :--- | :--- |
| **API anahtarı** | Gerekmez | Gerekir (ücretsizleri yeterli) |
| **Hız** | En hızlısı | İyi |
| **Gerekenler** | Aynı Wi-Fi'da Windows PC, Mac, Android veya iPhone | Yalnızca internete bağlı Switch |
| **İnternetsiz çalışır mı?** | Evet (Çevrimdışı modu) | Hayır |
| **Kurulum** | [3A. Aşama](#-3a-aşama-pc-veya-telefonu-bağlama) | [3B. Aşama](#-3b-aşama-yalnızca-switch-api-anahtarları) |

1. ve 2. aşama ikisinde de aynıdır. İstediğiniz zaman birinden diğerine geçebilirsiniz.

### ⚠️ 1. Aşama: Gereksinimler

* **Firmware:** `23.x` ve üstü
* **Atmosphère:** `1.12.1+`
* **[Ultrahand-Overlay](https://github.com/ppkantorski/Ultrahand-Overlay):** `2.5.4+`
* **[nx-ovlloader](https://github.com/WerWolv/nx-ovlloader):** `v2.0.3+`
* **Overlay Memory:** Ultrahand menüsünü açın, `+` tuşuna basın, **System** bölümünde **Overlay Memory** değerini **10 MB** yapıp konsolu yeniden başlatın. *(6 MB ile yalnızca Klasik Liste modu çalışır.)*

> [!IMPORTANT]
> Bellek ayarını atlamayın, çökmeleri önler.

### 💾 2. Aşama: Switch'e Kurulum

**Elle:** [Son sürümden](https://github.com/sertay1/TranslateNX/releases/latest) `TranslateNX_2.5.0.zip` dosyasını indirip SD kartınızın ana dizinine çıkartın. Mevcut ayarlarınız korunur.

**Ya da Homebrew App Store'dan:**

<div align="center">
  <a href="https://apps.fortheusers.org/switch/TranslateNX">
    <img src="assets/hbappstore.png" alt="HB App Store" width="250">
  </a>
  <br>
  <a href="https://apps.fortheusers.org/switch/TranslateNX">HB Store İndirme Linki</a>
</div>

### 💻 3A. Aşama: PC veya Telefonu Bağlama

1. Cihazınızın uygulamasını [son sürümden](https://github.com/sertay1/TranslateNX/releases/latest) indirip açın:

   | Cihaz | Dosya | Nasıl açılır |
   | :--- | :--- | :--- |
   | **Windows** | `TranslateNX_PC.exe` | Çift tıklayın. Kurulum yok. |
   | **Android** 8.0+ | `TranslateNX_Android.apk` | Kurup açın, **Başlat**'a dokunun. |
   | **Mac** (Apple işlemcili, macOS 14+) | `TranslateNX_Mac.dmg` | **Uygulamalar**'a sürükleyin. Aşağıdaki nota bakın. |
   | **iPhone / iPad** (iOS 17.4+) | `TranslateNX_iPhone.ipa` | Bilgisayardan kurulur. Aşağıdaki nota bakın. |

2. Cihazı Switch ile **aynı Wi-Fi**'a bağlayın.
3. TranslateNX overlay'inde **PC / Telefon ile** seçeneğine girin. Cihaz otomatik bulunur.

Hepsi bu, çeviriye başlayabilirsiniz.

<details>
<summary><b>Windows, Mac ve iPhone için notlar</b></summary>

* **Windows:** Güvenlik duvarı sorarsa **özel ağlar** için izin verin.
* **Mac:** Uygulama Apple tarafından imzalanmadığı için macOS ilk açılışı engeller. Bir kez **Sistem Ayarları > Gizlilik ve Güvenlik > Yine de Aç** ile izin verin.
* **iPhone / iPad:**
  1. Dosyayı bilgisayardan [Sideloadly](https://sideloadly.io) veya [AltStore](https://altstore.io) ile kurun.
  2. **Ayarlar > Gizlilik ve Güvenlik > Geliştirici Modu**'nu açın.
  3. **Ayarlar > Genel > VPN ve Aygıt Yönetimi** bölümünden hesabınıza güvenin.
  4. Uygulamayı açıp yerel ağ iznini verin.
  5. Oynarken uygulama ekranda açık kalsın. iOS arka plandaki uygulamayı durdurur.

  Ücretsiz Apple hesabıyla uygulamanın 7 günde bir yenilenmesi gerekir.

</details>

<details>
<summary><b>Çeviri seçenekleri: Ücretsiz, Çevrimdışı, API</b></summary>

* **Ücretsiz:** Google, internet gerekir.
* **Çevrimdışı:** İnternet gerekmez. PC'de modeller ilk açılışta bir kez iner (yaklaşık 820 MB). iPhone'da iOS 18 veya üstü gerekir.
* **API:** DeepL, Google Cloud, Microsoft Azure, MyMemory, Gemini, OpenAI, Claude, Groq, DeepSeek, Mistral, OpenRouter veya OpenAI uyumlu bir sunucu (Ollama, LM Studio) için kendi anahtarınız. Yazı okumak için: Google Vision, OCR.space veya Azure Vision. Modeli boş bırakırsanız hızlı bir model otomatik seçilir.

Olduğu gibi kalmasını istediğiniz isimleri (`Link, Zelda`) **Çevrilmeyecek isimler** alanına yazın.

</details>

<details>
<summary><b>Switch ayarlarını uygulamadan değiştirme, güncellemeler, güvenlik</b></summary>

* **Switch ayarları:** Hedef dili, ekran alanını, kısayolu, kutu stilini, renkleri, yazı boyutunu ve daha fazlasını uygulamadan değiştirebilirsiniz. Değişiklik birkaç saniyede Switch'e ulaşır.
* **API anahtarı gönderme:** Overlay'de **Çeviri Kaynağı > API Anahtarları**'nı açıp oradaki kodu uygulamaya yazın.
* **Güncellemeler:** Uygulama yeni sürümü haber verir, yalnızca **Şimdi Güncelle** derseniz kurar. iPhone'da indirme sayfasını açar. Denetimi **Ayarlar > Güncellemeler** bölümünden kapatabilirsiniz.
* **Güvenlik:** Uygulamanın şifresi yoktur ve yalnızca yerel ağdaki cihazları kabul eder. Herkese açık Wi-Fi'da çalıştırmayın.

</details>

### 🔑 3B. Aşama: Yalnızca Switch (API Anahtarları)

*PC veya telefon kullanıyorsanız bu aşamayı atlayın.*

Yazıyı **okumak** için bir, **çevirmek** için bir servis gerekir. Anahtarın nasıl alınacağını görmek için servise tıklayın:

**Yazı okuma (OCR)**

<details>
<summary><b>Google Cloud Vision</b>: ayda 1.000 ücretsiz kullanım ⭐ Önerilen</summary>

1. [Google Cloud Vision](https://cloud.google.com/vision) adresinde **"Try Vision AI Free"** butonuna tıklayıp kayıt olun.
2. Cloud Vision API sayfasında **"Enable"** (Etkinleştir) butonuna basın.
3. **Credentials > Create Credentials > API Key** yolunu izleyin.
4. *API restrictions* kısmından **Cloud Vision API**'yi seçip OK'a, ardından **Create**'e basın.

</details>

<details>
<summary><b>OCR.space</b>: günde 500 ücretsiz kullanım, kart gerekmez</summary>

1. [OCR.space](https://ocr.space/OCRAPI) adresinden kayıt olun.
2. E-postadaki onay bağlantısına tıklayın. Anahtarınız ikinci bir e-postayla gelir.

</details>

**Çeviri**

<details>
<summary><b>DeepL</b>: ayda 500.000 ücretsiz karakter ⭐ Önerilen</summary>

1. [DeepL](https://www.deepl.com) sitesine kayıt olun, profil simgenize, ardından **Account / Hesap**'a tıklayın.
2. **API Plans** bölümünden **DeepL API Free** planını seçin.
3. **API Keys & Limits** sekmesinde **Create Key**'e basın.

</details>

<details>
<summary><b>Google Cloud Translate</b>: ayda 500.000 ücretsiz karakter</summary>

1. [Google Cloud Translate](https://cloud.google.com/translate) adresinden kayıt olun. Google kart bilgisi isteyebilir; aylık kotayı aşmadığınız sürece ücretsizdir.
2. **Cloud Translation API**'yi etkinleştirin.
3. **Credentials > Create Credentials > API Key** yolunu izleyin, **Cloud Translation API** kısıtlamasını seçip **Create**'e basın.

</details>

<details>
<summary><b>MyMemory</b>: günde 5.000 ücretsiz karakter, anahtar gerekmez</summary>

Hazır gelir. Ayarlardan seçmeniz yeterli.

</details>

**Anahtarları girme** (birini seçin):

* **QR kodla (en kolayı):** Overlay'de **Çeviri Kaynağı > API Anahtarları**'nı ya da Hbmenu'deki TranslateNX uygulamasında **Telefon / PC'den Wi-Fi ile Düzenle (QR)** panelini açın. Kodu aynı Wi-Fi'daki telefonla okutup anahtarları yapıştırın.
* **Switch'te:** Hbmenu'deki TranslateNX uygulamasında elle yazın. `X` tuşuyla anahtarları test edip kalan kotayı görebilirsiniz.
* **SD kartta:** `SD:/config/translate/config.ini` dosyasını düzenleyin.

### 🎮 4. Aşama: Çeviriye Başlama

1. Oyundayken Ultrahand'i açın: parmağınızı ekranın sol kenarından sağa kaydırın veya **L + R + D-Pad Aşağı + Sağ Analog**'a (ya da kendi kombinasyonunuza) basın.
2. **TranslateNX**'i seçin, **Ayarlar**'dan **Hedef Dil**'i belirleyin. Oyunun dili otomatik algılanır.
3. Nasıl çevireceğinizi seçin:
   * **Çevir:** Kısayola (varsayılan `L3 + R3`) bastığınızda çevirir. Yeniden basınca çeviriyi gizler.
   * **Canlı Çeviri:** Siz oynarken yeni diyalogları kendiliğinden çevirir.

**Güncellemek için:** Overlay'de veya TranslateNX uygulamasında **Güncelleme** bölümünü açın.

<div align="center">
  <img src="assets/TranslateNX4TR.png" alt="TranslateNX Ekran Görüntüsü" width="1000">
</div>

### ✨ Özellikler

* **3 görüntüleme modu:** Tam Ekran (oyun yazısının üstünde kutular), Seçili Alan ve Klasik Liste (yan panel)
* **Orijinal Metin modu:** orijinal yazı üstte, çevirisi altında; dil öğrenmek için birebir
* **102 hedef dil;** Arapça, Farsça, Hintçe, Tayca ve daha fazlasında düzgün harfler
* **41 dilde arayüz.** İngilizce başlar, **Arayüz Dili** ayarından değiştirebilirsiniz.
* **Kendi görünümünüz:** kutu stili, renkler, opaklık, yazı boyutu ve kısayol
* **Kotanızı korur:** tekrarlanan yazı yeniden çevrilmez
* **Oyun yaması veya mod gerekmez**

### 🛠️ Sorun Giderme

* **"Sertifika doğrulanamadı":** Sistem Ayarları'ndan Switch'in tarih ve saatinin doğru olduğunu kontrol edin.
* **Uygulama bulunamıyor:** İki cihaz da aynı Wi-Fi'da, uygulama da açık olmalı. Windows'ta güvenlik duvarında özel ağlar için izin verin.
* **Başka bir sorun:** Günlük dosyaları `SD:/config/translate/` klasöründedir. Sorunu [Issues](https://github.com/sertay1/TranslateNX/issues) bölümünden bildirebilirsiniz.

---

## 🔗 Contact / İletişim

* **All Links / Tüm Bağlantılar:** [linktr.ee/sertay](https://linktr.ee/sertay)
* **Instagram:** `@cilsertay` · **YouTube:** `@SertAy` · **TikTok:** `@cilsertay` · **Discord:** `sertay`

---

## 📄 License / Lisans

Tüm hakları saklıdır (All Rights Reserved) — © 2026 SertAy.  
Bu projenin kodlarının kopyalanması, üzerinde değişiklik yapılması veya izinsiz dağıtılması yasaktır. Lütfen `LICENSE` dosyasını inceleyiniz.

Copying, modifying, or unauthorized distribution of the code is strictly prohibited. Please see the `LICENSE` file for details.
