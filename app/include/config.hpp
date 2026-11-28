#pragma once
#include <string>
#include <utility>
#include <vector>

struct AppConfig {
    // API Anahtarları
    std::string ocrApiKey;
    std::string visionApiKey;
    std::string deeplApiKey;
    std::string googleTransApiKey;

    // Seçili Servisler (Kutudan çıktığı gibi ücretsiz çalışır)
    std::string ocrApi       = "ocrspace";   // vision | ocrspace
    std::string translateApi = "mymemory";   // deepl | googlecloud | mymemory

    // Dil Ayarları
    std::string sourceLang   = "EN";
    std::string targetLang   = "TR";
    std::string uiLang       = "TR";

    // V2.0.0 Çeviri Modu & Oyun İçi Kısayol
    std::string translateMode = "fullscreen"; // fullscreen | region | classic
    std::string quickHotkey   = "l3_r3";      // l3_r3 | l_r_y | zl_zr_y | l_r_minus | zl_dup | l_r | l_zr | zl_zr | custom:...

    // V2.0.0 Görünüm Ayarları
    int         overlayOpacity   = 80;        // 20..100
    std::string overlayBoxColor  = "black";   // black | navy | slate | purple | green | white
    std::string overlayTextColor = "white";   // white | yellow | cyan | green | black
    bool        overlayBorder    = true;      // on | off
    std::string overlayFontScale = "auto";    // auto | small | medium | large
};

void LoadConfig(AppConfig& cfg);
void UpdateConfigKey(const char* key, const std::string& value);
void UpdateConfigKeys(const std::vector<std::pair<std::string, std::string>>& updates);
