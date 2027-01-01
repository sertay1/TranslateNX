#include "config.hpp"
#include "i18n.hpp"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <switch.h>
#include <sys/stat.h>
#include <vector>

static const char* CONFIG_PATH = "sdmc:/config/translate/config.ini";
static std::mutex  g_configFileMutex;

static std::string sanitizeIniVal(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        if (c != '\r' && c != '\n') out += c;
    }
    return out;
}

static std::string toLowerCopy(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

static std::string iniGet(const char* path, const char* key) {
    FILE* f = fopen(path, "r");
    if (!f) return {};
    char line[512];
    std::string k(key);
    while (fgets(line, sizeof(line), f)) {
        char* eq = strchr(line, '=');
        if (!eq) continue;
        std::string lkey(line, eq - line);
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

static int parseIntSafe(const std::string& s, int fallback) {
    if (s.empty()) return fallback;
    char* end = nullptr;
    long v = std::strtol(s.c_str(), &end, 10);
    if (end == s.c_str()) return fallback;
    return static_cast<int>(v);
}

void LoadConfig(AppConfig& cfg) {
    std::lock_guard<std::mutex> lk(g_configFileMutex);
    FILE* f = fopen(CONFIG_PATH, "r");
    if (!f) {
        mkdir("sdmc:/config", 0777);
        mkdir("sdmc:/config/translate", 0777);
        f = fopen(CONFIG_PATH, "w");
        if (f) {
            fprintf(f, "ocr_api=ocrspace\n");
            fprintf(f, "translate_api=mymemory\n");
            const std::string sysLang = I18n::systemLanguage(); // yalnızca çeviri hedefi için; arayüz İngilizce başlar
            fprintf(f, "dst_lang=%s\n", sysLang == "EN" ? "tr" : toLowerCopy(I18n::targetFor(sysLang)).c_str());
            fprintf(f, "ui_lang=en\n");
            fprintf(f, "ocr_api_key=\n");
            fprintf(f, "vision_api_key=\n");
            fprintf(f, "deepl_api_key=\n");
            fprintf(f, "google_trans_api_key=\n");
            fprintf(f, "translate_mode=fullscreen\n");
            fprintf(f, "quick_hotkey=l3_r3\n");
            fprintf(f, "overlay_style=cinema\n");
            fprintf(f, "overlay_opacity=80\n");
            fprintf(f, "overlay_box_color=black\n");
            fprintf(f, "overlay_text_color=white\n");
            fprintf(f, "overlay_border=on\n");
            fprintf(f, "overlay_font_scale=auto\n");
            fprintf(f, "region_x=0.15\n");
            fprintf(f, "region_y=0.65\n");
            fprintf(f, "region_w=0.70\n");
            fprintf(f, "region_h=0.25\n");
            fprintf(f, "bridge_enabled=off\n");
            fprintf(f, "bridge_url=\n");
            fclose(f);
        }
    } else {
        fclose(f);
    }

    cfg.ocrApiKey         = iniGet(CONFIG_PATH, "ocr_api_key");
    cfg.visionApiKey      = iniGet(CONFIG_PATH, "vision_api_key");
    cfg.deeplApiKey       = iniGet(CONFIG_PATH, "deepl_api_key");
    cfg.googleTransApiKey = iniGet(CONFIG_PATH, "google_trans_api_key");

    std::string ocrStr = toLowerCopy(iniGet(CONFIG_PATH, "ocr_api"));
    cfg.ocrApi = (ocrStr == "vision") ? "vision" : "ocrspace";

    std::string trStr = toLowerCopy(iniGet(CONFIG_PATH, "translate_api"));
    if (trStr == "deepl")                            cfg.translateApi = "deepl";
    else if (trStr == "google" || trStr == "googlecloud") cfg.translateApi = "googlecloud";
    else                                             cfg.translateApi = "mymemory";

    cfg.sourceLang = iniGet(CONFIG_PATH, "src_lang");
    if (cfg.sourceLang.empty()) cfg.sourceLang = "en";
    cfg.targetLang = iniGet(CONFIG_PATH, "dst_lang");
    if (cfg.targetLang.empty()) cfg.targetLang = iniGet(CONFIG_PATH, "target_lang");
    if (cfg.targetLang.empty()) cfg.targetLang = "tr";
    cfg.uiLang = iniGet(CONFIG_PATH, "ui_lang");
    if (cfg.uiLang.empty()) cfg.uiLang = "en";

    for (auto& c : cfg.sourceLang) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    for (auto& c : cfg.targetLang) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    for (auto& c : cfg.uiLang)     c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));

    std::string tmode = toLowerCopy(iniGet(CONFIG_PATH, "translate_mode"));
    if (tmode == "fullscreen" || tmode == "region" || tmode == "classic") {
        cfg.translateMode = tmode;
    } else {
        cfg.translateMode = "fullscreen";
    }

    std::string qhkRaw = iniGet(CONFIG_PATH, "quick_hotkey");
    std::string qhkLow = toLowerCopy(qhkRaw);
    if (qhkLow == "l3_r3" || qhkLow == "l_r_y" || qhkLow == "zl_zr_y" || qhkLow == "l_r_minus" ||
        qhkLow == "zl_dup" || qhkLow == "l_r" || qhkLow == "l_zr" || qhkLow == "zl_zr") {
        cfg.quickHotkey = qhkLow;
    } else if (qhkLow.rfind("custom:", 0) == 0 && qhkRaw.size() > 7) {
        cfg.quickHotkey = "custom:" + qhkRaw.substr(7);
    } else {
        cfg.quickHotkey = "l3_r3";
    }

    // Eski sürümlerin "auto" / "seamless" (kamuflaj) değerleri Sinema'ya döner
    cfg.overlayStyle = (toLowerCopy(iniGet(CONFIG_PATH, "overlay_style")) == "classic") ? "classic" : "cinema";

    cfg.overlayOpacity = std::clamp(parseIntSafe(iniGet(CONFIG_PATH, "overlay_opacity"), 90), 20, 100);

    std::string boxCol = toLowerCopy(iniGet(CONFIG_PATH, "overlay_box_color"));
    if (boxCol == "black" || boxCol == "navy" || boxCol == "slate" ||
        boxCol == "purple" || boxCol == "green" || boxCol == "white") {
        cfg.overlayBoxColor = boxCol;
    } else {
        cfg.overlayBoxColor = "black";
    }

    std::string txtCol = toLowerCopy(iniGet(CONFIG_PATH, "overlay_text_color"));
    if (txtCol == "auto" || txtCol == "white" || txtCol == "yellow" || txtCol == "cyan" ||
        txtCol == "green" || txtCol == "black") {
        cfg.overlayTextColor = txtCol;
    } else {
        cfg.overlayTextColor = "auto";
    }

    std::string brd = toLowerCopy(iniGet(CONFIG_PATH, "overlay_border"));
    if (brd == "off" || brd == "0" || brd == "false") cfg.overlayBorder = false;
    else                                              cfg.overlayBorder = true;

    std::string fsc = toLowerCopy(iniGet(CONFIG_PATH, "overlay_font_scale"));
    if (fsc == "small" || fsc == "medium" || fsc == "large" || fsc == "auto") {
        cfg.overlayFontScale = fsc;
    } else {
        cfg.overlayFontScale = "auto";
    }

    std::string bpad = toLowerCopy(iniGet(CONFIG_PATH, "overlay_box_pad"));
    if (bpad == "compact" || bpad == "normal" || bpad == "large") {
        cfg.overlayBoxPad = bpad;
    } else {
        cfg.overlayBoxPad = "normal";
    }

    std::string dual = toLowerCopy(iniGet(CONFIG_PATH, "overlay_dual"));
    cfg.overlayDual = (dual == "on" || dual == "1" || dual == "true");

    std::string brOn = toLowerCopy(iniGet(CONFIG_PATH, "bridge_enabled"));
    cfg.bridgeEnabled = (brOn == "on" || brOn == "1" || brOn == "true");
    std::string brInst = toLowerCopy(iniGet(CONFIG_PATH, "bridge_instant_sub"));
    cfg.bridgeInstantSub = (brInst == "on" || brInst == "1" || brInst == "true");
    cfg.bridgeUrl     = iniGet(CONFIG_PATH, "bridge_url");
}

void UpdateConfigKeys(const std::vector<std::pair<std::string, std::string>>& updates) {
    if (updates.empty()) return;
    std::lock_guard<std::mutex> lk(g_configFileMutex);
    mkdir("sdmc:/config", 0777);
    mkdir("sdmc:/config/translate", 0777);

    std::vector<std::pair<std::string, std::string>> clean;
    clean.reserve(updates.size());
    for (const auto& kv : updates) {
        std::string v = sanitizeIniVal(kv.second);
        const auto& k = kv.first;
        if (k == "ui_lang" || k == "src_lang" || k == "dst_lang" ||
            k == "ocr_api" || k == "translate_api" || k == "translate_mode" ||
            k == "overlay_style" || k == "overlay_box_color" || k == "overlay_text_color" ||
            k == "overlay_border" || k == "overlay_font_scale" ||
            k == "bridge_enabled" || k == "bridge_instant_sub") {
            v = toLowerCopy(v);
        }
        clean.emplace_back(k, std::move(v));
    }
    std::vector<bool> found(clean.size(), false);

    bool updatingDstLang = false;
    for (const auto& kv : clean) {
        if (kv.first == "dst_lang") { updatingDstLang = true; break; }
    }

    FILE* f = fopen(CONFIG_PATH, "r");
    std::vector<std::string> lines;
    if (f) {
        char line[512];
        while (fgets(line, sizeof(line), f)) {
            std::string s(line);
            if (!s.empty() && s.back() != '\n') s += '\n';
            char* eq = strchr(line, '=');
            if (eq) {
                std::string lkey(line, eq - line);
                while (!lkey.empty() && (lkey.back() == ' ' || lkey.back() == '\t')) lkey.pop_back();
                if (updatingDstLang && lkey == "target_lang") continue;
                bool matched = false;
                for (size_t i = 0; i < clean.size(); ++i) {
                    if (lkey == clean[i].first) {
                        lines.push_back(clean[i].first + "=" + clean[i].second + "\n");
                        found[i] = true;
                        matched = true;
                        break;
                    }
                }
                if (matched) continue;
            }
            lines.push_back(s);
        }
        fclose(f);
    }

    for (size_t i = 0; i < clean.size(); ++i) {
        if (!found[i]) lines.push_back(clean[i].first + "=" + clean[i].second + "\n");
    }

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

void UpdateConfigKey(const char* key, const std::string& value) {
    if (!key) return;
    UpdateConfigKeys({{std::string(key), value}});
}
