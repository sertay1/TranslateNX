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
#include <initializer_list>
#include <map>
#include <mutex>
#include "i18n.hpp"

static const char* CONFIG_PATH = "sdmc:/config/translate/config.ini";

// ─── Yardımcı: basit INI okuma (dosya yükleme başına bir kez açılır) ──────
using IniMap = std::map<std::string, std::string>;

static IniMap readIni(const char* path) {
    IniMap out;
    FILE* f = fopen(path, "r");
    if (!f) return out;
    char line[512];
    while (fgets(line, sizeof(line), f)) {
        char* eq = strchr(line, '=');
        if (!eq) continue;
        std::string key(line, eq - line);
        while (!key.empty() && (key.back() == ' ' || key.back() == '\t')) key.pop_back();
        std::string val(eq + 1);
        while (!val.empty() && (val.front() == ' ' || val.front() == '\t')) val.erase(val.begin());
        while (!val.empty() && (val.back() == '\n' || val.back() == '\r' || val.back() == ' ' || val.back() == '\t')) val.pop_back();
        out.emplace(std::move(key), std::move(val)); // yinelenen anahtarda ilki geçerli
    }
    fclose(f);
    return out;
}

static bool oneOf(const std::string& v, std::initializer_list<const char*> allowed) {
    for (const char* a : allowed) if (v == a) return true;
    return false;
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

// Ayarları köprüyle eşitleyen iş parçacığı da okuyup yazar: dosya tek elden kullanılır, son hali bellekte durur
static std::recursive_mutex s_mtx;
static Config               s_last;

Config snapshot() {
    std::lock_guard<std::recursive_mutex> lk(s_mtx);
    return s_last;
}

Config load() {
    std::lock_guard<std::recursive_mutex> lk(s_mtx);
    FILE* f = fopen(CONFIG_PATH, "r");
    if (!f) {
        // Auto-create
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

    const IniMap ini = readIni(CONFIG_PATH);
    auto get = [&](const char* key) -> std::string {
        auto it = ini.find(key);
        return it == ini.end() ? std::string() : it->second;
    };

    Config cfg;
    std::string ocrStr = get("ocr_api");
    if (ocrStr == "vision") cfg.ocrApi = OcrApi::GoogleVision;
    else cfg.ocrApi = OcrApi::OcrSpace;

    std::string transStr = get("translate_api");
    if (transStr == "deepl") cfg.translateApi = TranslateApi::DeepL;
    else if (transStr == "googlecloud") cfg.translateApi = TranslateApi::GoogleCloud;
    else cfg.translateApi = TranslateApi::MyMemory;

    cfg.dstLang          = get("dst_lang");
    if (cfg.dstLang.empty()) cfg.dstLang = get("target_lang");

    cfg.uiLang           = get("ui_lang");

    cfg.ocrApiKey        = get("ocr_api_key");
    cfg.visionApiKey     = get("vision_api_key");

    cfg.deeplApiKey      = get("deepl_api_key");
    cfg.googleTransApiKey = get("google_trans_api_key");

    if (cfg.dstLang.empty()) cfg.dstLang = "tr";
    if (cfg.uiLang.empty())  cfg.uiLang = "en";

    for (auto& c : cfg.dstLang) c = static_cast<char>(toupper(static_cast<unsigned char>(c)));
    for (auto& c : cfg.uiLang)  c = static_cast<char>(toupper(static_cast<unsigned char>(c)));
    if (!I18n::isSupported(cfg.uiLang)) cfg.uiLang = "EN";

    // Çeviri modu
    std::string tmode = toLowerCopy(get("translate_mode"));
    if (tmode == "fullscreen" || tmode == "region" || tmode == "classic") {
        cfg.translateMode = tmode;
    }

    // Oyun içi hızlı çeviri kısayolu (hazır kısayollar + özel kullanıcı kombinasyonu)
    std::string qhkRaw = get("quick_hotkey");
    std::string qhk = toLowerCopy(qhkRaw);
    if (qhk == "l3_r3" || qhk == "l_r_y" || qhk == "zl_zr_y" || qhk == "l_r_minus" ||
        qhk == "zl_dup" || qhk == "l_r" || qhk == "l_zr" || qhk == "zl_zr") {
        cfg.quickHotkey = qhk;
    } else if (qhk.rfind("custom:", 0) == 0 && qhkRaw.size() > 7) {
        cfg.quickHotkey = "custom:" + qhkRaw.substr(7);
    }

    // Görünüm ayarları
    // Eski sürümlerin "auto" / "seamless" (kamuflaj) değerleri Sinema'ya döner
    cfg.overlayStyle = (toLowerCopy(get("overlay_style")) == "classic") ? "classic" : "cinema";

    int op = parseIntSafe(get("overlay_opacity"), 80);
    cfg.overlayOpacity = std::clamp(op, 20, 100);

    std::string boxCol = toLowerCopy(get("overlay_box_color"));
    if (boxCol == "black" || boxCol == "navy" || boxCol == "slate" ||
        boxCol == "purple" || boxCol == "green" || boxCol == "white") {
        cfg.overlayBoxColor = boxCol;
    }

    std::string txtCol = toLowerCopy(get("overlay_text_color"));
    if (txtCol == "auto" || txtCol == "white" || txtCol == "yellow" || txtCol == "cyan" ||
        txtCol == "green" || txtCol == "black") {
        cfg.overlayTextColor = txtCol;
    }

    std::string brd = toLowerCopy(get("overlay_border"));
    if (brd == "off" || brd == "0" || brd == "false") cfg.overlayBorder = false;
    else if (brd == "on" || brd == "1" || brd == "true") cfg.overlayBorder = true;

    std::string fsc = toLowerCopy(get("overlay_font_scale"));
    if (fsc == "small" || fsc == "auto" || fsc == "medium" || fsc == "large") {
        cfg.overlayFontScale = fsc;
    }

    std::string bpad = toLowerCopy(get("overlay_box_pad"));
    if (bpad == "compact" || bpad == "normal" || bpad == "large") {
        cfg.overlayBoxPad = bpad;
    }

    std::string dual = toLowerCopy(get("overlay_dual"));
    cfg.overlayDual = (dual == "on" || dual == "1" || dual == "true");

    // Seçili bölge
    cfg.regionX = std::clamp(parseFloatSafe(get("region_x"), 0.15f), 0.0f, 0.90f);
    cfg.regionY = std::clamp(parseFloatSafe(get("region_y"), 0.65f), 0.0f, 0.90f);
    cfg.regionW = std::clamp(parseFloatSafe(get("region_w"), 0.70f), 0.05f, 1.0f - cfg.regionX);
    cfg.regionH = std::clamp(parseFloatSafe(get("region_h"), 0.25f), 0.05f, 1.0f - cfg.regionY);

    // PC / Telefon Yerel Köprü (Bridge) Modu
    std::string brOn = toLowerCopy(get("bridge_enabled"));
    cfg.bridgeEnabled = (brOn == "on" || brOn == "1" || brOn == "true");
    std::string brInst = toLowerCopy(get("bridge_instant_sub"));
    cfg.bridgeInstantSub = (brInst == "on" || brInst == "1" || brInst == "true");
    cfg.bridgeUrl     = get("bridge_url");

    // İlk kurulum sihirbazı & önbellek
    std::string setupStr = toLowerCopy(get("setup_done"));
    if (setupStr == "on" || setupStr == "1" || setupStr == "true") {
        cfg.setupDone = true;
    } else if (setupStr == "off" || setupStr == "0" || setupStr == "false") {
        cfg.setupDone = false;
    } else {
        // Eski kullanıcıda köprü adresi veya herhangi bir API anahtarı kayıtlıysa sihirbazı atla
        cfg.setupDone = cfg.bridgeEnabled || !cfg.bridgeUrl.empty() ||
                        !cfg.ocrApiKey.empty() || !cfg.visionApiKey.empty() ||
                        !cfg.deeplApiKey.empty() || !cfg.googleTransApiKey.empty();
    }

    std::string cacheStr = toLowerCopy(get("trans_cache"));
    if (cacheStr == "off" || cacheStr == "0" || cacheStr == "false") {
        cfg.translationCacheEnabled = false;
    } else {
        cfg.translationCacheEnabled = true;
    }

    s_last = cfg;
    return cfg;
}

// PC, telefon veya tarayıcıdan gelen API anahtarı; boş değer kayıtlı anahtarı siler
bool applyKey(Config& cfg, const std::string& name, const std::string& value) {
    std::string* dst = name == "vision_api_key" ? &cfg.visionApiKey : name == "ocr_api_key" ? &cfg.ocrApiKey
                     : name == "deepl_api_key" ? &cfg.deeplApiKey : name == "google_trans_api_key" ? &cfg.googleTransApiKey : nullptr;
    if (!dst) return false;
    const size_t a = value.find_first_not_of(" \t\r\n"), b = value.find_last_not_of(" \t\r\n");
    const std::string v = (a == std::string::npos) ? std::string() : value.substr(a, b - a + 1);
    if (v.size() > 256) return false;
    for (unsigned char c : v) if (c <= 0x20 || c >= 0x7F) return false; // config.ini satırı bozulmasın
    *dst = v;
    return true;
}

// PC / telefondan gelen tek bir ayar. Tanınmayan anahtar ya da değer yok sayılır.
bool applyRemote(Config& cfg, const std::string& key, const std::string& value) {
    auto pick = [&](std::string& dst, std::initializer_list<const char*> allowed) {
        if (!oneOf(value, allowed)) return false;
        dst = value;
        return true;
    };
    auto onOff = [&](bool& dst) {
        if (!oneOf(value, {"on", "off"})) return false;
        dst = (value == "on");
        return true;
    };
    std::string up = value;
    for (auto& c : up) c = static_cast<char>(toupper(static_cast<unsigned char>(c)));

    if (key == "ocr_api") {
        if (!oneOf(value, {"vision", "ocrspace"})) return false;
        cfg.ocrApi = (value == "vision") ? OcrApi::GoogleVision : OcrApi::OcrSpace;
        return true;
    }
    if (key == "translate_api") {
        if (!oneOf(value, {"mymemory", "deepl", "googlecloud"})) return false;
        cfg.translateApi = value == "deepl" ? TranslateApi::DeepL : value == "googlecloud" ? TranslateApi::GoogleCloud : TranslateApi::MyMemory;
        return true;
    }
    if (key == "translate_mode")     return pick(cfg.translateMode, {"fullscreen", "region", "classic"});
    if (key == "quick_hotkey")       return pick(cfg.quickHotkey, {"l3_r3", "l_r_y", "zl_zr_y", "l_r_minus", "zl_dup", "l_r", "l_zr", "zl_zr"});
    if (key == "overlay_style")      return pick(cfg.overlayStyle, {"cinema", "classic"});
    if (key == "overlay_box_color")  return pick(cfg.overlayBoxColor, {"black", "navy", "slate", "purple", "green", "white"});
    if (key == "overlay_text_color") return pick(cfg.overlayTextColor, {"auto", "white", "yellow", "cyan", "green", "black"});
    if (key == "overlay_font_scale") return pick(cfg.overlayFontScale, {"small", "auto", "medium", "large"});
    if (key == "overlay_box_pad")    return pick(cfg.overlayBoxPad, {"compact", "normal", "large"});
    if (key == "overlay_dual")       return onOff(cfg.overlayDual);
    if (key == "bridge_instant_sub") return onOff(cfg.bridgeInstantSub);
    if (key == "trans_cache")        return onOff(cfg.translationCacheEnabled);
    if (key == "overlay_opacity") {
        const int v = parseIntSafe(value, -1);
        if (v < 20 || v > 100) return false;
        cfg.overlayOpacity = v;
        return true;
    }
    if (key == "ui_lang") {
        if (!I18n::isSupported(up)) return false;
        cfg.uiLang = up;
        return true;
    }
    if (key == "dst_lang") {
        if (!I18n::isTargetLanguage(up)) return false;
        cfg.dstLang = up;
        return true;
    }
    return false;
}

void save(const Config& cfg) {
    std::lock_guard<std::recursive_mutex> lk(s_mtx);
    s_last = cfg;
    mkdir("sdmc:/config", 0777);
    mkdir("sdmc:/config/translate", 0777);

    FILE* f = fopen(CONFIG_PATH, "r");
    std::vector<std::string> lines;
    bool foundOcrApi = false, foundTransApi = false, foundDst = false, foundUi = false, foundMode = false, foundHotkey = false;
    bool foundStyle = false, foundOpacity = false, foundBoxCol = false, foundTxtCol = false, foundBorder = false, foundFont = false, foundBoxPad = false, foundDual = false;
    bool foundRx = false, foundRy = false, foundRw = false, foundRh = false;
    bool foundBrOn = false, foundBrInst = false, foundBrUrl = false;
    bool foundSetup = false, foundCache = false;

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
                if (lkey == "overlay_style") { lines.push_back("overlay_style=" + cfg.overlayStyle + "\n"); foundStyle = true; continue; }
                if (lkey == "overlay_opacity") { lines.push_back("overlay_opacity=" + std::to_string(cfg.overlayOpacity) + "\n"); foundOpacity = true; continue; }
                if (lkey == "overlay_box_color") { lines.push_back("overlay_box_color=" + cfg.overlayBoxColor + "\n"); foundBoxCol = true; continue; }
                if (lkey == "overlay_text_color") { lines.push_back("overlay_text_color=" + cfg.overlayTextColor + "\n"); foundTxtCol = true; continue; }
                if (lkey == "overlay_border") { lines.push_back("overlay_border=" + std::string(cfg.overlayBorder ? "on" : "off") + "\n"); foundBorder = true; continue; }
                if (lkey == "overlay_font_scale") { lines.push_back("overlay_font_scale=" + cfg.overlayFontScale + "\n"); foundFont = true; continue; }
                if (lkey == "overlay_box_pad") { lines.push_back("overlay_box_pad=" + cfg.overlayBoxPad + "\n"); foundBoxPad = true; continue; }
                if (lkey == "overlay_dual") { lines.push_back("overlay_dual=" + std::string(cfg.overlayDual ? "on" : "off") + "\n"); foundDual = true; continue; }
                if (lkey == "region_x") { lines.push_back("region_x=" + fmtFloat(cfg.regionX) + "\n"); foundRx = true; continue; }
                if (lkey == "region_y") { lines.push_back("region_y=" + fmtFloat(cfg.regionY) + "\n"); foundRy = true; continue; }
                if (lkey == "region_w") { lines.push_back("region_w=" + fmtFloat(cfg.regionW) + "\n"); foundRw = true; continue; }
                if (lkey == "region_h") { lines.push_back("region_h=" + fmtFloat(cfg.regionH) + "\n"); foundRh = true; continue; }
                if (lkey == "bridge_enabled") { lines.push_back("bridge_enabled=" + std::string(cfg.bridgeEnabled ? "on" : "off") + "\n"); foundBrOn = true; continue; }
                if (lkey == "bridge_instant_sub") { lines.push_back("bridge_instant_sub=" + std::string(cfg.bridgeInstantSub ? "on" : "off") + "\n"); foundBrInst = true; continue; }
                if (lkey == "bridge_url") { lines.push_back("bridge_url=" + cfg.bridgeUrl + "\n"); foundBrUrl = true; continue; }
                if (lkey == "setup_done") { lines.push_back("setup_done=" + std::string(cfg.setupDone ? "on" : "off") + "\n"); foundSetup = true; continue; }
                if (lkey == "trans_cache") { lines.push_back("trans_cache=" + std::string(cfg.translationCacheEnabled ? "on" : "off") + "\n"); foundCache = true; continue; }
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
    if (!foundStyle)    lines.push_back("overlay_style=" + cfg.overlayStyle + "\n");
    if (!foundOpacity)  lines.push_back("overlay_opacity=" + std::to_string(cfg.overlayOpacity) + "\n");
    if (!foundBoxCol)   lines.push_back("overlay_box_color=" + cfg.overlayBoxColor + "\n");
    if (!foundTxtCol)   lines.push_back("overlay_text_color=" + cfg.overlayTextColor + "\n");
    if (!foundBorder)   lines.push_back("overlay_border=" + std::string(cfg.overlayBorder ? "on" : "off") + "\n");
    if (!foundFont)     lines.push_back("overlay_font_scale=" + cfg.overlayFontScale + "\n");
    if (!foundBoxPad)   lines.push_back("overlay_box_pad=" + cfg.overlayBoxPad + "\n");
    if (!foundDual)     lines.push_back("overlay_dual=" + std::string(cfg.overlayDual ? "on" : "off") + "\n");
    if (!foundRx)       lines.push_back("region_x=" + fmtFloat(cfg.regionX) + "\n");
    if (!foundRy)       lines.push_back("region_y=" + fmtFloat(cfg.regionY) + "\n");
    if (!foundRw)       lines.push_back("region_w=" + fmtFloat(cfg.regionW) + "\n");
    if (!foundRh)       lines.push_back("region_h=" + fmtFloat(cfg.regionH) + "\n");
    if (!foundBrOn)     lines.push_back("bridge_enabled=" + std::string(cfg.bridgeEnabled ? "on" : "off") + "\n");
    if (!foundBrInst)   lines.push_back("bridge_instant_sub=" + std::string(cfg.bridgeInstantSub ? "on" : "off") + "\n");
    if (!foundBrUrl)    lines.push_back("bridge_url=" + cfg.bridgeUrl + "\n");
    if (!foundSetup)    lines.push_back("setup_done=" + std::string(cfg.setupDone ? "on" : "off") + "\n");
    if (!foundCache)    lines.push_back("trans_cache=" + std::string(cfg.translationCacheEnabled ? "on" : "off") + "\n");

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
