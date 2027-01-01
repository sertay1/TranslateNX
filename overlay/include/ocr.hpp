#pragma once
#include "screenshot.hpp"
#include <string>
#include <vector>
#include <cstdint>

struct OcrWord {
    std::string text;
    // normalised koordinatlar [0..1]
    float x = 0, y = 0, w = 0, h = 0;
    int   lineCount = 1; // Birleştirilmiş gerçek görsel satır sayısı (font boyutu hesabı için!)
    // Gaminik tarzı oyunun kendi arka plan / yazı rengiyle yerinde değiştirme (Köprü modundan gelir)
    bool     hasAutoColor = false;
    uint8_t  boxStyle     = 0;        // 0=klasik, 1=Gaminik düz oyun rengi, 2=3D sahne koyu sinema şeridi
    uint32_t bgRgb        = 0x000000;
    uint32_t fgRgb        = 0xFFFFFF;
};

struct OcrResult {
    bool              success = false;
    std::string       fullText;          // tüm metin (çeviri için)
    std::vector<OcrWord> words;          // blok/satır bazlı + koordinatlar
    std::string       errorMsgTR;
    std::string       errorMsgEN;
    bool              noText = false;
};

namespace Ocr {
    OcrResult runOcrSpace(NothrowByteBuffer jpegData,
                          const std::string& apiKey = "",
                          int imgWidth = 1280, int imgHeight = 720);

    OcrResult runGoogleVision(NothrowByteBuffer jpegData,
                              const std::string& apiKey,
                              int imgWidth = 1280, int imgHeight = 720);
}
