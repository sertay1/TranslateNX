#include "help_texts.h"
#include "imgui.h"

std::vector<HelpCardData> BuildHelpCards(const std::string& uiLang, const std::string& hotkeyLabel) {
    std::vector<HelpCardData> cards;
    const std::string hk = hotkeyLabel.empty() ? "L3 + R3" : hotkeyLabel;

    if (uiLang == "EN") {
        cards.push_back({
            HelpIcon::Memory,
            IM_COL32(255, 92, 92, 255),
            u8"Requirements & Memory (Required)",
            {
                u8"Firmware: 23.x and above  |  Atmosphère: 1.12.1+",
                u8"Ultrahand Overlay: 2.5.4+  |  nx-ovlloader: v2.0.3+",
                u8"Memory Setting (Required): Ultrahand > + > System > Overlay Memory = 10 MB",
                u8"Classic List mode also works cleanly on low RAM (6 MB)."
            }
        });
        cards.push_back({
            HelpIcon::Hotkey,
            IM_COL32(255, 204, 48, 255),
            u8"In-Game Hotkey (One-Press Translate)",
            {
                u8"Press " + hk + u8" in-game to translate the screen immediately.",
                u8"Boxes stay on screen until you press " + hk + u8" again.",
                u8"Same screen = hide boxes; new dialogue = translate directly in 1 press!",
                u8"Customize presets or record your own 2-3 button combo in overlay Settings > Hotkey."
            }
        });
        cards.push_back({
            HelpIcon::Live,
            IM_COL32(52, 228, 132, 255),
            u8"Smart Live Auto-Translate",
            {
                u8"Automatically detects and translates new dialogue while you play.",
                u8"Auto-crops active text band for up to 3x faster OCR and motion filtering saves quota.",
                u8"Press " + hk + u8" in Live Mode to Pause / Resume (0 tokens while paused!).",
                u8"160-line persistent SD cache reuses repeated menu/HUD lines in 0ms for free."
            }
        });
        cards.push_back({
            HelpIcon::Mode,
            IM_COL32(34, 218, 238, 255),
            u8"Translation Modes",
            {
                u8"Full Screen: Draws clean in-place translation boxes over all detected text.",
                u8"Selected Area: Opens the area editor and translates only your subtitle/dialogue box.",
                u8"Classic List: Touch-scrollable side panel with full controller focus left in-game."
            }
        });
        cards.push_back({
            HelpIcon::Area,
            IM_COL32(168, 122, 255, 255),
            u8"Area Editor Controls",
            {
                u8"Left Stick / D-Pad: Move box   |   Right Stick / ZL + D-Pad: Resize box",
                u8"Touchscreen: Drag to draw   |   A: Save   |   X: Reset   |   B: Cancel"
            }
        });
        cards.push_back({
            HelpIcon::Api,
            IM_COL32(72, 184, 255, 255),
            u8"Free API Limits & Live Testing",
            {
                u8"Google Cloud Vision: 1,000 free requests/month (Recommended OCR).",
                u8"OCR.Space: 500 free requests/day (Great alternative, no card required).",
                u8"DeepL: 500,000 free chars/month (Recommended)  |  Google Translate: 500K/month.",
                u8"MyMemory: Works out of the box with no API key (limited speed & daily quota).",
                u8"Open overlay Settings > API > API Keys to live-test Active / Inactive status & quotas."
            }
        });
        cards.push_back({
            HelpIcon::Update,
            IM_COL32(45, 212, 191, 255),
            u8"Built-in Auto-Updater",
            {
                u8"Use Settings > Check for Updates inside the overlay to update both translatenx.ovl and TranslateNX.nro directly from GitHub while keeping your config.ini safe."
            }
        });
    } else {
        cards.push_back({
            HelpIcon::Memory,
            IM_COL32(255, 92, 92, 255),
            u8"Gereksinimler & Bellek (Zorunlu)",
            {
                u8"Firmware: 23.x ve üstü  |  Atmosphère: 1.12.1+",
                u8"Ultrahand Overlay: 2.5.4+  |  nx-ovlloader: v2.0.3+",
                u8"Bellek Ayarı (Zorunlu): Ultrahand > + > System > Overlay Memory = 10 MB",
                u8"Düşük RAM (6 MB) ayarında Klasik Liste modu sorunsuz çalışır."
            }
        });
        cards.push_back({
            HelpIcon::Hotkey,
            IM_COL32(255, 204, 48, 255),
            u8"Kısayol ile Çevir (Tek Tuş!)",
            {
                u8"Oyundayken " + hk + u8" tuşuna bas: ekranı o an çevirir.",
                u8"Kutular sen tekrar " + hk + u8" basana kadar ekranda sabit kalır.",
                u8"Aynı ekrandaysa kutuları kapatır; yeni yazı varsa tek tuşla direkt yenisini çevirir!",
                u8"Overlay'de Ayarlar > Kısayol'dan hazır kısayol seçebilir veya kendi 2-3 tuşlu kombinasyonunu kaydedebilirsin."
            }
        });
        cards.push_back({
            HelpIcon::Live,
            IM_COL32(52, 228, 132, 255),
            u8"Canlı Çevir (Otomatik)",
            {
                u8"Oyun oynarken yeni diyalogları otomatik algılayıp çevirir.",
                u8"Aktif yazı şeridini otomatik kırparak 3 kat hızlı çevirir; hareket filtresi kotayı korur.",
                u8"Canlı modda " + hk + u8" tuşu Duraklat / Devam Et yapar (duraklatınca 0 token!).",
                u8"160 satırlık kalıcı SD önbellek aynı menü/HUD yazılarını 0ms'de ücretsiz gösterir."
            }
        });
        cards.push_back({
            HelpIcon::Mode,
            IM_COL32(34, 218, 238, 255),
            u8"Çeviri Modları",
            {
                u8"Tam Ekran: Ekrandaki tüm yazıların üstüne doğrudan yerinde çeviri kutuları çizer.",
                u8"Seçili Alan: Alan ayarlama açılır; sadece seçtiğin altyazı/diyalog bölgesini çevirir.",
                u8"Klasik Liste: Oyun kontrolünü kesmeden sol yan panelde dokunmatik kaydırılabilir kartlar gösterir."
            }
        });
        cards.push_back({
            HelpIcon::Area,
            IM_COL32(168, 122, 255, 255),
            u8"Alan Ayarlama Kontrolleri",
            {
                u8"Sol Analog / D-Pad: Kutuyu taşı   |   Sağ Analog / ZL + D-Pad: Boyutlandır",
                u8"Dokunmatik: Sürükleyip çiz   |   A: Kaydet   |   X: Sıfırla   |   B: İptal"
            }
        });
        cards.push_back({
            HelpIcon::Api,
            IM_COL32(72, 184, 255, 255),
            u8"Ücretsiz API Limitleri & Canlı Test",
            {
                u8"Google Cloud Vision: Aylık 1.000 ücretsiz istek (Önerilen OCR).",
                u8"OCR.Space: Günlük 500 ücretsiz istek (Kart gerektirmez).",
                u8"DeepL: Aylık 500.000 karakter ücretsiz (Önerilen)  |  Google Translate: Aylık 500K.",
                u8"MyMemory: Anahtarsız kutudan çıktığı gibi çalışır (hız ve günlük limit sınırlıdır).",
                u8"Overlay'de Ayarlar > API > API Anahtarları menüsü tüm anahtarları canlı test eder ve kotaları gösterir."
            }
        });
        cards.push_back({
            HelpIcon::Update,
            IM_COL32(45, 212, 191, 255),
            u8"Otomatik Güncelleme",
            {
                u8"Overlay içinden Ayarlar > Güncellemeleri Kontrol Et adımıyla hem translatenx.ovl hem TranslateNX.nro tek tuşla GitHub üzerinden güncellenir (config.ini korunur)."
            }
        });
    }

    return cards;
}
