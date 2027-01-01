#pragma once
#include <string>

enum class OcrApi {
    OcrSpace,
    GoogleVision
};

enum class TranslateApi {
    MyMemory,
    DeepL,
    GoogleCloud
};

struct Config {
    OcrApi        ocrApi       = OcrApi::OcrSpace;
    TranslateApi  translateApi = TranslateApi::MyMemory;

    std::string   dstLang      = "TR";      // hedef dil (TR, EN, vb.)
    std::string   srcLang      = "EN";      // MyMemory requires a source language
    std::string   uiLang       = "TR";      // arayüz dili (I18n::kLanguages)

    std::string   ocrApiKey;                // OCR.space
    std::string   visionApiKey;             // Google Vision

    std::string   deeplApiKey;              // DeepL
    std::string   googleTransApiKey;        // Google Cloud Translate

    // Çeviri modu: fullscreen (tam ekran yerinde), region (seçili alan), classic (sol kenar listesi)
    std::string   translateMode    = "fullscreen";

    // Oyun içi hızlı çeviri kısayolu: l3_r3, l_r_y, zl_zr_y, l_r_minus, zl_dup
    std::string   quickHotkey      = "l3_r3";

    // Ekran üstü (tam ekran / seçili alan) görünüm ayarları
    std::string   overlayStyle     = "cinema"; // cinema (koyu altyazı şeridi) | classic (sabit renk)
    int           overlayOpacity   = 90;       // 30, 50, 65, 80, 90, 100
    std::string   overlayBoxColor  = "black";  // black, navy, slate, purple, green, white
    std::string   overlayTextColor = "auto";   // auto, white, yellow, cyan, green, black
    bool          overlayBorder    = true;     // ince kutu çerçevesi
    std::string   overlayFontScale = "auto";   // small, auto, medium, large
    std::string   overlayBoxPad    = "normal"; // compact, normal, large
    bool          overlayDual      = false;    // kutuda orijinal metin üstte, çeviri altta

    // Son seçilen bölge (normalize 0..1)
    float         regionX = 0.15f;
    float         regionY = 0.65f;
    float         regionW = 0.70f;
    float         regionH = 0.25f;

    // V2.1.0 PC / Telefon Yerel Köprü (Bridge) Modu
    bool          bridgeEnabled      = false;
    bool          bridgeInstantSub   = false; // true: Anlık (0 ms) | false: Bekle ve Çevir
    std::string   bridgeUrl;                 // örn. http://192.168.1.25:8765

    // V2.2.0 UI / Sihirbaz & Önbellek tercihleri
    bool          setupDone               = false;
    bool          translationCacheEnabled = true;
};

// SD:/config/translate/config.ini
namespace ConfigManager {
    Config load();
    Config snapshot();   // son yüklenen / kaydedilen hal (diske gitmez, her iş parçacığından çağrılabilir)
    bool   applyKey(Config& cfg, const std::string& name, const std::string& value);
    bool   applyRemote(Config& cfg, const std::string& key, const std::string& value);
    void   save(const Config& cfg);
}
