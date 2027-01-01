#pragma once
#include <string>
#include <vector>

struct TranslateResult {
    bool        success = false;
    bool        transient = false; // hata geçici mi (ağ / 5xx / oran sınırı)? true ise OCR tekrarlanmadan yeniden denenir
    std::string translatedText;
    std::string originalText;
    std::vector<std::string> translatedLines;
    std::string errorMsgTR;
    std::string errorMsgEN;
};

namespace Translate {
    bool isDeepLFreeKey(const std::string& apiKey);

    TranslateResult runMyMemory(const std::vector<std::string>& lines,
                            const std::string& targetLang = "TR");

    TranslateResult runDeepL(const std::vector<std::string>& lines,
                               const std::string& apiKey,
                               const std::string& targetLang);

    TranslateResult runGoogleCloud(const std::vector<std::string>& lines,
                               const std::string& apiKey,
                               const std::string& targetLang);

}

