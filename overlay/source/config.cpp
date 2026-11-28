#include "config.hpp"
#include <switch.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/stat.h>
#include <vector>
#include <string>
#include <cctype>

static const char* CONFIG_PATH = "sdmc:/config/translate/config.ini";

// ─── Yardımcı: basit INI okuma ─────────────────────────────────────────────
static std::string iniGet(const char* path, const char* key) {
    FILE* f = fopen(path, "r");
    if (!f) return {};
    char line[512];
    std::string k(key);
    while (fgets(line, sizeof(line), f)) {
        char* eq = strchr(line, '=');
        if (!eq) continue;
        std::string lkey(line, eq - line);
        // trim
        while (!lkey.empty() && (lkey.back() == ' ' || lkey.back() == '\t')) lkey.pop_back();
        if (lkey != k) continue;
        std::string val(eq + 1);
        while (!val.empty() && (val.front() == ' ' || val.front() == '\t')) val.erase(val.begin());
        while (!val.empty() && (val.back() == '\n' || val.back() == '\r' || val.back() == ' ' || val.back() == '\t')) val.pop_back();
        fclose(f);
        return val;
    }
    fclose(f);
    return {};
}

static std::string toLowerCopy(std::string s) {
    for (auto& c : s) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
    return s;
}

static float parseFloatSafe(const std::string& s, float fallback) {
    if (s.empty()) return fallback;
    char* end = nullptr;
    float v = std::strtof(s.c_str(), &end);
    if (end == s.c_str()) return fallback;
    return v;
}

static int parseIntSafe(const std::string& s, int fallback) {
    if (s.empty()) return fallback;
    char* end = nullptr;
    long v = std::strtol(s.c_str(), &end, 10);
    if (end == s.c_str()) return fallback;
    return static_cast<int>(v);
}

namespace ConfigManager {

Config load() {
    FILE* f = fopen(CONFIG_PATH, "r");
    if (!f) {
        // Auto-create
        mkdir("sdmc:/config", 0777);
        mkdir("sdmc:/config/translate", 0777);
        f = fopen(CONFIG_PATH, "w");
        if (f) {
            fprintf(f, "ocr_api=ocrspace\n");
            fprintf(f, "translate_api=mymemory\n");
            fprintf(f, "dst_lang=tr\n");
            fprintf(f, "ui_lang=en\n");
            fprintf(f, "ocr_api_key=\n");
            fprintf(f, "vision_api_key=\n");
            fprintf(f, "deepl_api_key=\n");
            fprintf(f, "google_trans_api_key=\n");
            fprintf(f, "translate_mode=fullscreen\n");
            fprintf(f, "quick_hotkey=l3_r3\n");
            fprintf(f, "overlay_opacity=80\n");
            fprintf(f, "overlay_box_color=black\n");
            fprintf(f, "overlay_text_color=white\n");
            fprintf(f, "overlay_border=on\n");
            fprintf(f, "overlay_font_scale=auto\n");
            fprintf(f, "region_x=0.15\n");
            fprintf(f, "region_y=0.65\n");
            fprintf(f, "region_w=0.70\n");
            fprintf(f, "region_h=0.25\n");
            fclose(f);
        }
    } else {
        fclose(f);
    }

    Config cfg;
    std::string ocrStr = iniGet(CONFIG_PATH, "ocr_api");
    if (ocrStr == "vision") cfg.ocrApi = OcrApi::GoogleVision;
    else cfg.ocrApi = OcrApi::OcrSpace;

    std::string transStr = iniGet(CONFIG_PATH, "translate_api");
    if (transStr == "deepl") cfg.translateApi = TranslateApi::DeepL;
    else if (transStr == "googlecloud") cfg.translateApi = TranslateApi::GoogleCloud;
    else cfg.translateApi = TranslateApi::MyMemory;

    cfg.dstLang          = iniGet(CONFIG_PATH, "dst_lang");
    if (cfg.dstLang.empty()) cfg.dstLang = iniGet(CONFIG_PATH, "target_lang");

    cfg.uiLang           = iniGet(CONFIG_PATH, "ui_lang");

    cfg.ocrApiKey        = iniGet(CONFIG_PATH, "ocr_api_key");
    cfg.visionApiKey     = iniGet(CONFIG_PATH, "vision_api_key");

    cfg.deeplApiKey      = iniGet(CONFIG_PATH, "deepl_api_key");
    cfg.googleTransApiKey = iniGet(CONFIG_PATH, "google_trans_api_key");

    if (cfg.dstLang.empty()) cfg.dstLang = "tr";
    if (cfg.uiLang.empty())  cfg.uiLang = "en";

    for (auto& c : cfg.dstLang) c = static_cast<char>(toupper(static_cast<unsigned char>(c)));
    for (auto& c : cfg.uiLang)  c = static_cast<char>(toupper(static_cast<unsigned char>(c)));

    // Çeviri modu
    std::string tmode = toLowerCopy(iniGet(CONFIG_PATH, "translate_mode"));
    if (tmode == "fullscreen" || tmode == "region" || tmode == "classic") {
        cfg.translateMode = tmode;
    }

    // Oyun içi hızlı çeviri kısayolu (hazır kısayollar + özel kullanıcı kombinasyonu)
    std::string qhkRaw = iniGet(CONFIG_PATH, "quick_hotkey");
    std::string qhk = toLowerCopy(qhkRaw);
    if (qhk == "l3_r3" || qhk == "l_r_y" || qhk == "zl_zr_y" || qhk == "l_r_minus" ||
        qhk == "zl_dup" || qhk == "l_r" || qhk == "l_zr" || qhk == "zl_zr") {
        cfg.quickHotkey = qhk;
    } else if (qhk.rfind("custom:", 0) == 0 && qhkRaw.size() > 7) {
        cfg.quickHotkey = "custom:" + qhkRaw.substr(7);
    }

    // Görünüm ayarları
    int op = parseIntSafe(iniGet(CONFIG_PATH, "overlay_opacity"), 80);
    cfg.overlayOpacity = std::clamp(op, 20, 100);

    std::string boxCol = toLowerCopy(iniGet(CONFIG_PATH, "overlay_box_color"));
    if (boxCol == "black" || boxCol == "navy" || boxCol == "slate" ||
        boxCol == "purple" || boxCol == "green" || boxCol == "white") {
        cfg.overlayBoxColor = boxCol;
    }

    std::string txtCol = toLowerCopy(iniGet(CONFIG_PATH, "overlay_text_color"));
    if (txtCol == "white" || txtCol == "yellow" || txtCol == "cyan" ||
        txtCol == "green" || txtCol == "black") {
        cfg.overlayTextColor = txtCol;
    }

    std::string brd = toLowerCopy(iniGet(CONFIG_PATH, "overlay_border"));
    if (brd == "off" || brd == "0" || brd == "false") cfg.overlayBorder = false;
    else if (brd == "on" || brd == "1" || brd == "true") cfg.overlayBorder = true;

    std::string fsc = toLowerCopy(iniGet(CONFIG_PATH, "overlay_font_scale"));
    if (fsc == "small" || fsc == "auto" || fsc == "medium" || fsc == "large") {
        cfg.overlayFontScale = fsc;
    }

    // Seçili bölge
    cfg.regionX = std::clamp(parseFloatSafe(iniGet(CONFIG_PATH, "region_x"), 0.15f), 0.0f, 0.90f);
    cfg.regionY = std::clamp(parseFloatSafe(iniGet(CONFIG_PATH, "region_y"), 0.65f), 0.0f, 0.90f);
    cfg.regionW = std::clamp(parseFloatSafe(iniGet(CONFIG_PATH, "region_w"), 0.70f), 0.05f, 1.0f - cfg.regionX);
    cfg.regionH = std::clamp(parseFloatSafe(iniGet(CONFIG_PATH, "region_h"), 0.25f), 0.05f, 1.0f - cfg.regionY);

    return cfg;
}

void save(const Config& cfg) {
    mkdir("sdmc:/config", 0777);
    mkdir("sdmc:/config/translate", 0777);

    FILE* f = fopen(CONFIG_PATH, "r");
    std::vector<std::string> lines;
    bool foundOcrApi = false, foundTransApi = false, foundDst = false, foundUi = false, foundMode = false, foundHotkey = false;
    bool foundOpacity = false, foundBoxCol = false, foundTxtCol = false, foundBorder = false, foundFont = false;
    bool foundRx = false, foundRy = false, foundRw = false, foundRh = false;

    const char* ocrStr = (cfg.ocrApi == OcrApi::GoogleVision) ? "vision" : "ocrspace";
    const char* transStr = "mymemory";
    if (cfg.translateApi == TranslateApi::DeepL) transStr = "deepl";
    else if (cfg.translateApi == TranslateApi::GoogleCloud) transStr = "googlecloud";

    std::string dl = toLowerCopy(cfg.dstLang);
    std::string ul = toLowerCopy(cfg.uiLang);

    char fbuf[32];
    auto fmtFloat = [&](float v) -> std::string {
        std::snprintf(fbuf, sizeof(fbuf), "%.4f", v);
        return std::string(fbuf);
    };

    if (f) {
        char line[512];
        while (fgets(line, sizeof(line), f)) {
            std::string s(line);
            if (!s.empty() && s.back() != '\n') s += '\n';
            char* eq = strchr(line, '=');
            if (eq) {
                std::string lkey(line, eq - line);
                while (!lkey.empty() && (lkey.back() == ' ' || lkey.back() == '\t')) lkey.pop_back();

                if (lkey == "ocr_api") { lines.push_back("ocr_api=" + std::string(ocrStr) + "\n"); foundOcrApi = true; continue; }
                if (lkey == "translate_api") { lines.push_back("translate_api=" + std::string(transStr) + "\n"); foundTransApi = true; continue; }
                if (lkey == "dst_lang" || lkey == "target_lang") { lines.push_back("dst_lang=" + dl + "\n"); foundDst = true; continue; }
                if (lkey == "ui_lang") { lines.push_back("ui_lang=" + ul + "\n"); foundUi = true; continue; }
                if (lkey == "src_lang" || lkey == "source_lang") { continue; }
                if (lkey == "translate_mode") { lines.push_back("translate_mode=" + cfg.translateMode + "\n"); foundMode = true; continue; }
                if (lkey == "quick_hotkey") { lines.push_back("quick_hotkey=" + cfg.quickHotkey + "\n"); foundHotkey = true; continue; }
                if (lkey == "overlay_opacity") { lines.push_back("overlay_opacity=" + std::to_string(cfg.overlayOpacity) + "\n"); foundOpacity = true; continue; }
                if (lkey == "overlay_box_color") { lines.push_back("overlay_box_color=" + cfg.overlayBoxColor + "\n"); foundBoxCol = true; continue; }
                if (lkey == "overlay_text_color") { lines.push_back("overlay_text_color=" + cfg.overlayTextColor + "\n"); foundTxtCol = true; continue; }
                if (lkey == "overlay_border") { lines.push_back("overlay_border=" + std::string(cfg.overlayBorder ? "on" : "off") + "\n"); foundBorder = true; continue; }
                if (lkey == "overlay_font_scale") { lines.push_back("overlay_font_scale=" + cfg.overlayFontScale + "\n"); foundFont = true; continue; }
                if (lkey == "region_x") { lines.push_back("region_x=" + fmtFloat(cfg.regionX) + "\n"); foundRx = true; continue; }
                if (lkey == "region_y") { lines.push_back("region_y=" + fmtFloat(cfg.regionY) + "\n"); foundRy = true; continue; }
                if (lkey == "region_w") { lines.push_back("region_w=" + fmtFloat(cfg.regionW) + "\n"); foundRw = true; continue; }
                if (lkey == "region_h") { lines.push_back("region_h=" + fmtFloat(cfg.regionH) + "\n"); foundRh = true; continue; }
            }
            lines.push_back(s);
        }
        fclose(f);
    }

    if (!foundOcrApi)   lines.push_back("ocr_api=" + std::string(ocrStr) + "\n");
    if (!foundTransApi) lines.push_back("translate_api=" + std::string(transStr) + "\n");
    if (!foundDst)      lines.push_back("dst_lang=" + dl + "\n");
    if (!foundUi)       lines.push_back("ui_lang=" + ul + "\n");
    if (!foundMode)     lines.push_back("translate_mode=" + cfg.translateMode + "\n");
    if (!foundHotkey)   lines.push_back("quick_hotkey=" + cfg.quickHotkey + "\n");
    if (!foundOpacity)  lines.push_back("overlay_opacity=" + std::to_string(cfg.overlayOpacity) + "\n");
    if (!foundBoxCol)   lines.push_back("overlay_box_color=" + cfg.overlayBoxColor + "\n");
    if (!foundTxtCol)   lines.push_back("overlay_text_color=" + cfg.overlayTextColor + "\n");
    if (!foundBorder)   lines.push_back("overlay_border=" + std::string(cfg.overlayBorder ? "on" : "off") + "\n");
    if (!foundFont)     lines.push_back("overlay_font_scale=" + cfg.overlayFontScale + "\n");
    if (!foundRx)       lines.push_back("region_x=" + fmtFloat(cfg.regionX) + "\n");
    if (!foundRy)       lines.push_back("region_y=" + fmtFloat(cfg.regionY) + "\n");
    if (!foundRw)       lines.push_back("region_w=" + fmtFloat(cfg.regionW) + "\n");
    if (!foundRh)       lines.push_back("region_h=" + fmtFloat(cfg.regionH) + "\n");

    const std::string tmpPath = std::string(CONFIG_PATH) + ".tmp";
    const std::string bakPath = std::string(CONFIG_PATH) + ".bak";
    f = fopen(tmpPath.c_str(), "w");
    if (f) {
        bool writeOk = true;
        for (const auto& l : lines) {
            if (fwrite(l.data(), 1, l.size(), f) != l.size()) {
                writeOk = false;
                break;
            }
        }
        if (fclose(f) != 0) writeOk = false;
        if (writeOk) {
            struct stat st{};
            const bool hadOld = (stat(CONFIG_PATH, &st) == 0);
            if (hadOld) {
                std::remove(bakPath.c_str());
                if (std::rename(CONFIG_PATH, bakPath.c_str()) != 0) {
                    std::remove(tmpPath.c_str());
                    return;
                }
            }
            if (std::rename(tmpPath.c_str(), CONFIG_PATH) != 0) {
                std::remove(tmpPath.c_str());
                if (hadOld) std::rename(bakPath.c_str(), CONFIG_PATH);
            } else if (hadOld) {
                std::remove(bakPath.c_str());
            }
        } else {
            std::remove(tmpPath.c_str());
        }
    }
}

} // namespace ConfigManager
