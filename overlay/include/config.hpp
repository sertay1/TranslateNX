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
    std::string   uiLang       = "TR";      // arayüz dili (TR, EN)

    std::string   ocrApiKey;                // OCR.space
    std::string   visionApiKey;             // Google Vision

    std::string   deeplApiKey;              // DeepL
    std::string   googleTransApiKey;        // Google Cloud Translate

    // Çeviri modu: fullscreen (tam ekran yerinde), region (seçili alan), classic (sol kenar listesi)
    std::string   translateMode    = "fullscreen";

    // Oyun içi hızlı çeviri kısayolu: l3_r3, l_r_y, zl_zr_y, l_r_minus, zl_dup
    std::string   quickHotkey      = "l3_r3";

    // Ekran üstü (tam ekran / seçili alan) görünüm ayarları
    int           overlayOpacity   = 80;       // 30, 50, 65, 80, 90, 100
    std::string   overlayBoxColor  = "black";  // black, navy, slate, purple, green, white
    std::string   overlayTextColor = "white";  // white, yellow, cyan, green, black
    bool          overlayBorder    = true;     // ince kutu çerçevesi
    std::string   overlayFontScale = "auto";   // small, auto, medium, large

    // Son seçilen bölge (normalize 0..1)
    float         regionX = 0.15f;
    float         regionY = 0.65f;
    float         regionW = 0.70f;
    float         regionH = 0.25f;
};

// SD:/config/translate/config.ini
namespace ConfigManager {
    Config load();
    void   save(const Config& cfg);
}
