#include "help_texts.h"
#include "i18n.hpp"
#include "imgui.h"

// Metinler overlay'deki yardımla aynıdır (overlay/source/main.cpp, HelpGui): çeviriler ortak kullanılır.
std::vector<HelpCardData> BuildHelpCards(const std::string& uiLang, const std::string& hotkeyLabel) {
    const std::string hk = hotkeyLabel.empty() ? "L3 + R3" : hotkeyLabel;
    const auto L = [&](const char* tr, const char* en) {
        return I18n::fill(uiLang == "TR" ? std::string(tr) : I18n::text(uiLang, en), hk);
    };

    std::vector<HelpCardData> cards;
    cards.push_back({HelpIcon::Memory, IM_COL32(255, 92, 92, 255), L("Gereksinimler & Bellek", "Requirements & Memory"), {
        "Firmware 23.x+  |  Atmosphère 1.12.1+",
        "Ultrahand Overlay 2.5.4+  |  nx-ovlloader 2.0.3+",
        L("Zorunlu: Ultrahand > + > System > Overlay Memory = 10 MB", "Required: Ultrahand > + > System > Overlay Memory = 10 MB"),
        L("Klasik Liste modu 6 MB bellekle de çalışır.", "Classic List mode also works with 6 MB of memory.")
    }});
    cards.push_back({HelpIcon::Hotkey, IM_COL32(255, 204, 48, 255), L("Kısayol ile Çevir", "In-Game Hotkey"), {
        L("Oyundayken {0} bas: ekran o an çevrilir.", "Press {0} in-game to translate the screen instantly."),
        L("Kutular sen tekrar {0} basana kadar ekranda kalır.", "Boxes stay on screen until you press {0} again."),
        L("Ekran değiştiyse aynı tuş doğrudan yeni yazıyı çevirir.", "If the screen has changed, the same press translates the new text.")
    }});
    cards.push_back({HelpIcon::Live, IM_COL32(52, 228, 132, 255), L("Canlı Çevir", "Live Translate"), {
        L("Oyun oynarken yeni yazıları kendiliğinden bulup çevirir.", "Finds and translates new text by itself while you play."),
        L("Canlı modda {0} duraklatır / devam ettirir.", "Press {0} in Live Mode to pause or resume."),
        L("Daha önce çevrilen yazılar SD karttan anında ve ücretsiz gelir.", "Text translated before comes from the SD card, instantly and for free.")
    }});
    cards.push_back({HelpIcon::Mode, IM_COL32(34, 218, 238, 255), L("Çeviri Modları", "Translation Modes"), {
        L("Tam Ekran: Çeviriyi tüm ekranda yazının üstüne koyar.", "Full Screen: Puts the translation over the text on the whole screen."),
        L("Seçili Alan: Yalnızca seçtiğin bölgeyi çevirir.", "Selected Area: Translates only the area you draw."),
        L("Klasik Liste: Yanda kaydırılabilir panel, az bellek kullanır.", "Classic List: A scrollable side panel that needs little memory."),
        L("Orijinal Metin: Orijinal yazıyı üstte, çevirisini altında gösterir.", "Original Text: Shows the original on top and the translation below it.")
    }});
    cards.push_back({HelpIcon::Area, IM_COL32(168, 122, 255, 255), L("Alan Ayarlama Kontrolleri", "Area Editor Controls"), {
        L("Sol Analog / D-Pad: Taşı  |  Sağ Analog / ZL+D-Pad: Boyut", "Left Stick / D-Pad: Move  |  Right Stick / ZL+D-Pad: Resize"),
        L("Dokunmatik: Çiz  |  A: Kaydet  |  X: Sıfırla  |  B: İptal", "Touch: Draw  |  A: Save  |  X: Reset  |  B: Cancel")
    }});
    cards.push_back({HelpIcon::Live, IM_COL32(0, 240, 232, 255), L("Telefon / PC Bağlantısı (En Hızlı)", "Phone / PC Connection (Fastest)"), {
        L("En iyi performansı bu verir: yazı okuma ve çeviriyi telefonun ya da PC'n yapar.", "Best performance: your phone or PC reads and translates the text."),
        L("1) Telefona veya PC'ye TranslateNX'i kur ve başlat. İkisi de aynı ağda olmalı.", "1) Install and start TranslateNX on the phone or PC, on the same network."),
        L("2) Overlay'de PC / Telefon ile'yi seç; cihaz kendiliğinden bulunur.", "2) Choose With PC / Phone in the overlay; the device is found by itself."),
        L("Overlay ayarlarını bağlıyken telefondan ya da PC'den de değiştirebilirsin.", "While connected, you can also change the overlay settings on the phone or PC."),
        L("Köprü şart değil: kapalıyken Switch, kendi API anahtarlarınla çevirir.", "A Bridge is optional: without it, the Switch translates with your own API keys.")
    }});
    cards.push_back({HelpIcon::Api, IM_COL32(72, 184, 255, 255), L("Ücretsiz API Limitleri", "Free API Limits"), {
        L("Google Vision: Ayda 1.000 ücretsiz istek (önerilen OCR).", "Google Vision: 1,000 free requests a month (recommended OCR)."),
        L("OCR.space: Günde 500 ücretsiz istek, kart gerekmez.", "OCR.space: 500 free requests a day, no card needed."),
        L("DeepL ve Google Translate: Ayda 500.000 karakter ücretsiz.", "DeepL and Google Translate: 500,000 free characters a month.")
    }});
    cards.push_back({HelpIcon::Update, IM_COL32(45, 212, 191, 255), L("Güncellemeler", "Updates"), {
        L("Overlay ve uygulama birlikte güncellenir; ayarların ve anahtarların korunur.", "The overlay and this app are updated together; your settings and keys are kept.")
    }});
    return cards;
}
