#include "web_server.hpp"
#include "config.hpp"
#include "version.hpp"
#include "i18n.hpp"
#include <thread>
#include <atomic>
#include <string>
#include <vector>
#include <map>
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <cstring>
#include <cstdlib>
#include <sstream>
#include <switch.h>

static std::atomic<bool> g_serverRunning{false};
static std::atomic<bool> g_configDirty{false};
static std::atomic<int> g_serverSocket{-1};
static std::thread g_serverThread;

static const char* kHtmlHeaders =
    "Content-Type: text/html; charset=utf-8\r\nCache-Control: no-store\r\n"
    "Referrer-Policy: no-referrer\r\nX-Frame-Options: DENY\r\nConnection: close\r\n\r\n";

std::string WebServer::GetPin() {
    static const std::string pin = [] {
        char b[8];
        snprintf(b, sizeof(b), "%06u", static_cast<unsigned>(randomGet64() % 1000000ULL));
        return std::string(b);
    }();
    return pin;
}

static bool isValidWebValue(const std::string& k, const std::string& v) {
    if (k == "ocr_api")       return v == "vision" || v == "ocrspace";
    if (k == "translate_api") return v == "deepl" || v == "googlecloud" || v == "mymemory";
    if (k == "translate_mode") return v == "fullscreen" || v == "region" || v == "classic";
    if (k == "overlay_style")  return v == "cinema" || v == "classic";
    if (k == "bridge_enabled") return v == "on" || v == "off";
    if (k == "quick_hotkey") {
        return v == "l3_r3" || v == "l_r_y" || v == "zl_zr_y" || v == "l_r_minus" ||
               v == "zl_dup" || v == "l_r" || v == "l_zr" || v == "zl_zr" ||
               (v.rfind("custom:", 0) == 0 && v.size() > 7 && v.size() < 48);
    }
    return v.size() <= 256;
}

static void sendAll(int sock, const std::string& data) {
    const char* ptr = data.c_str();
    size_t remaining = data.length();
    while (remaining > 0) {
        ssize_t sent = send(sock, ptr, remaining, 0);
        if (sent <= 0) break;
        ptr += sent;
        remaining -= static_cast<size_t>(sent);
    }
}

std::string WebServer::GetLocalIP() {
    u32 ip = 0;
    nifmGetCurrentIpAddress(&ip);
    if (ip == 0) return "127.0.0.1";
    char buf[16];
    snprintf(buf, sizeof(buf), "%d.%d.%d.%d", ip & 0xFF, (ip >> 8) & 0xFF, (ip >> 16) & 0xFF, (ip >> 24) & 0xFF);
    return std::string(buf);
}

static std::string urlDecode(const std::string& str) {
    std::string ret;
    ret.reserve(str.size());
    for (size_t i = 0; i < str.length(); i++) {
        if (str[i] == '%' && i + 2 < str.length()) {
            int ii = 0;
            if (sscanf(str.substr(i + 1, 2).c_str(), "%x", &ii) == 1) {
                ret += static_cast<char>(ii);
                i += 2;
            } else {
                ret += '%';
            }
        } else if (str[i] == '+') {
            ret += ' ';
        } else {
            ret += str[i];
        }
    }
    return ret;
}

static std::map<std::string, std::string> parseFormData(const std::string& body) {
    std::map<std::string, std::string> data;
    std::stringstream ss(body);
    std::string pair;
    while (std::getline(ss, pair, '&')) {
        size_t pos = pair.find('=');
        if (pos != std::string::npos) {
            std::string key = pair.substr(0, pos);
            std::string val = urlDecode(pair.substr(pos + 1));
            data[key] = val;
        }
    }
    return data;
}

static std::string htmlEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        if (c == '&') out += "&amp;";
        else if (c == '<') out += "&lt;";
        else if (c == '>') out += "&gt;";
        else if (c == '"') out += "&quot;";
        else if (c == '\'') out += "&#39;";
        else out += c;
    }
    return out;
}

static std::string W(const std::string& ui, const char* tr, const char* en) {
    return ui == "TR" ? std::string(tr) : I18n::text(ui, en);
}

static std::string opt(const std::string& val, const std::string& label, const std::string& cur) {
    std::string s = "<option value='" + htmlEscape(val) + "'";
    if (val == cur) s += " selected";
    s += ">" + htmlEscape(label) + "</option>";
    return s;
}

// Kayıtlı anahtar sayfaya ASLA yazılmaz; yalnızca kayıtlı olup olmadığı gösterilir
static std::string keyField(const char* label, const char* name, const char* example, const std::string& cur, const std::string& ui) {
    const std::string hint = cur.empty()
        ? std::string(example)
        : W(ui, "Kayıtlı. Değiştirmek için yazın, silmek için - girin", "Saved. Type to replace it, or enter - to delete it");
    return std::string("<div class='fg'><label>") + label + "</label><input type='password' autocomplete='off' name='" + name +
           "' placeholder='" + htmlEscape(hint) + "'></div>";
}

// Arapça ve Farsçada sayfa sağdan sola dizilir
static std::string htmlDir(const std::string& ui) {
    return (ui == "AR" || ui == "FA") ? " dir='rtl'" : "";
}

static std::string generatePinHtml(const std::string& ui, bool wrong) {
    return std::string("HTTP/1.1 ") + (wrong ? "403 Forbidden" : "200 OK") + "\r\n" + kHtmlHeaders +
        "<!DOCTYPE html><html" + htmlDir(ui) + "><head><meta charset='UTF-8'><meta name='viewport' content='width=device-width,initial-scale=1'><title>TranslateNX</title>"
        "<style>body{font-family:-apple-system,sans-serif;background:#070b14;color:#f1f5f9;display:flex;justify-content:center;align-items:center;height:100vh;margin:0;text-align:center}"
        "input{padding:12px;font-size:22px;width:170px;text-align:center;letter-spacing:.2em;background:#0e1525;color:#fff;border:1px solid #334155;border-radius:8px}"
        "button{display:block;margin:16px auto 0;padding:12px 30px;background:#06b6d4;color:#fff;border:0;border-radius:8px;font-weight:700;font-size:15px}.e{color:#f87171}</style></head><body><form action='/' method='GET'><h2>TranslateNX</h2><p>" +
        W(ui, "Switch ekranındaki 6 haneli kodu girin", "Enter the 6-digit code shown on your Switch") + "</p>" +
        (wrong ? std::string("<p class='e'>") + W(ui, "Kod yanlış", "Wrong code") + "</p>" : std::string()) +
        "<input name='k' inputmode='numeric' maxlength='6' autocomplete='off' autofocus><button>" + W(ui, "Aç", "Open") + "</button></form></body></html>";
}

static std::string generateHtml(const AppConfig& cfg) {
    const std::string& ui = cfg.uiLang;
    std::stringstream ss;
    ss << "HTTP/1.1 200 OK\r\n" << kHtmlHeaders;
    ss << "<!DOCTYPE html><html" << htmlDir(ui) << "><head><meta charset='UTF-8'><meta name='viewport' content='width=device-width,initial-scale=1'>";
    ss << "<title>TranslateNX V" TNX_VERSION "</title><style>";
    ss << "body{font-family:-apple-system,BlinkMacSystemFont,'Segoe UI',sans-serif;background:#070b14;color:#f1f5f9;margin:0;padding:18px;display:flex;justify-content:center;}";
    ss << ".card{background:#0e1525;border:1px solid #1e3a5f;border-top:3px solid #22d3ee;border-radius:14px;padding:24px;max-width:520px;width:100%;box-shadow:0 16px 36px rgba(0,0,0,.6);}";
    ss << ".hdr{display:flex;justify-content:space-between;align-items:center;border-bottom:1px solid #1e293b;padding-bottom:14px;margin-bottom:18px;}";
    ss << ".title{font-size:22px;font-weight:700;color:#f8fafc;}.ver{display:inline-block;font-size:11px;color:#22d3ee;background:#083344;border:1px solid #06b6d4;padding:2px 8px;border-radius:999px;margin-inline-start:8px;font-weight:700;vertical-align:middle;}";
    ss << ".by{font-size:13px;color:#94a3b8;}.by .s{color:#22d3ee;font-weight:700;}.by .a{color:#facc15;font-weight:700;}";
    ss << ".sec{font-size:12px;text-transform:uppercase;letter-spacing:.08em;color:#38bdf8;margin:18px 0 10px;font-weight:700;}";
    ss << ".fg{margin-bottom:14px;}label{display:block;margin-bottom:6px;color:#cbd5e1;font-size:13px;font-weight:600;}";
    ss << "input,select{width:100%;box-sizing:border-box;padding:11px 13px;background:#070b14;color:#f8fafc;border:1px solid #334155;border-radius:8px;font-size:14px;outline:none;}";
    ss << "input:focus,select:focus{border-color:#22d3ee;}";
    ss << ".grid{display:grid;grid-template-columns:1fr 1fr;gap:12px;}";
    ss << "button{width:100%;padding:13px;margin-top:16px;background:linear-gradient(90deg,#06b6d4,#0284c7);color:#fff;border:none;border-radius:9px;font-size:15px;font-weight:700;cursor:pointer;}";
    ss << ".ft{text-align:center;margin-top:16px;font-size:12px;color:#64748b;}";
    ss << "</style></head><body><div class='card'>";
    ss << "<div class='hdr'><div><span class='title'>TranslateNX</span><span class='ver'>V" TNX_VERSION "</span></div>";
    ss << "<div class='by'>by <span class='s'>Sert</span><span class='a'>Ay</span></div></div>";
    ss << "<form action='/update' method='POST'><input type='hidden' name='k' value='" << WebServer::GetPin() << "'>";

    ss << "<div class='sec'>" << W(ui, "Çeviri Kaynağı", "Translate Source") << "</div>";
    ss << "<div class='grid'>";
    ss << "<div class='fg'><label>" << W(ui, "PC / Telefon", "PC / Phone") << "</label><select name='bridge_enabled'>";
    ss << opt("off", W(ui, "Kapalı", "Off"), cfg.bridgeEnabled ? "on" : "off");
    ss << opt("on", W(ui, "Açık", "On"), cfg.bridgeEnabled ? "on" : "off");
    ss << "</select></div>";
    ss << "<div class='fg'><label>" << W(ui, "Adres", "Address") << "</label>";
    ss << "<input type='text' name='bridge_url' placeholder='http://192.168.1.25:8765' value='" << htmlEscape(cfg.bridgeUrl) << "'></div></div>";

    ss << "<div class='sec'>" << W(ui, "API Anahtarları", "API Keys") << "</div>";
    ss << keyField("Google Cloud Vision API Key", "vision_api_key", "AIza...", cfg.visionApiKey, ui);
    ss << keyField("OCR.Space API Key", "ocr_api_key", "K8...", cfg.ocrApiKey, ui);
    ss << keyField("DeepL API Key", "deepl_api_key", "...:fx", cfg.deeplApiKey, ui);
    ss << keyField("Google Cloud Translate API Key", "google_trans_api_key", "AIza...", cfg.googleTransApiKey, ui);

    ss << "<div class='sec'>" << W(ui, "Ayarlar", "Settings") << "</div>";
    ss << "<div class='grid'>";
    ss << "<div class='fg'><label>OCR API</label><select name='ocr_api'>";
    ss << opt("vision", "Google Vision", cfg.ocrApi);
    ss << opt("ocrspace", "OCR.Space", cfg.ocrApi);
    ss << "</select></div>";

    ss << "<div class='fg'><label>" << W(ui, "Çeviri API", "Translate API") << "</label><select name='translate_api'>";
    ss << opt("deepl", "DeepL", cfg.translateApi);
    ss << opt("googlecloud", "Google Cloud", cfg.translateApi);
    ss << opt("mymemory", "MyMemory", cfg.translateApi);
    ss << "</select></div>";

    ss << "<div class='fg'><label>" << W(ui, "Ekran Alanı", "Screen Area") << "</label><select name='translate_mode'>";
    ss << opt("fullscreen", W(ui, "Tam Ekran", "Full Screen"), cfg.translateMode);
    ss << opt("region", W(ui, "Seçili Alan", "Selected Area"), cfg.translateMode);
    ss << opt("classic", W(ui, "Klasik Liste", "Classic List"), cfg.translateMode);
    ss << "</select></div>";

    ss << "<div class='fg'><label>" << W(ui, "Kutu Stili", "Box Style") << "</label><select name='overlay_style'>";
    ss << opt("cinema",   W(ui, "Sinema", "Cinema"),  cfg.overlayStyle);
    ss << opt("classic",  W(ui, "Özel Renk", "Custom Color"), cfg.overlayStyle);
    ss << "</select></div>";

    ss << "<div class='fg'><label>" << W(ui, "Kısayol", "Hotkey") << "</label><select name='quick_hotkey'>";
    if (cfg.quickHotkey.rfind("custom:", 0) == 0) {
        ss << opt(cfg.quickHotkey, W(ui, "Özel: ", "Custom: ") + cfg.quickHotkey.substr(7), cfg.quickHotkey);
    }
    ss << opt("l3_r3", "L3 + R3", cfg.quickHotkey);
    ss << opt("l_r_y", "L + R + Y", cfg.quickHotkey);
    ss << opt("zl_zr_y", "ZL + ZR + Y", cfg.quickHotkey);
    ss << opt("l_r_minus", "L + R + [-]", cfg.quickHotkey);
    ss << opt("zl_dup", "ZL + " + W(ui, "Yukarı", "Up"), cfg.quickHotkey);
    ss << opt("l_r", "L + R", cfg.quickHotkey);
    ss << opt("l_zr", "L + ZR", cfg.quickHotkey);
    ss << opt("zl_zr", "ZL + ZR", cfg.quickHotkey);
    ss << "</select></div></div>";

    ss << "<button type='submit'>" << W(ui, "Değişiklikleri Kaydet", "Save Changes") << "</button>";
    ss << "</form><div class='ft'>"
       << W(ui, "Değişiklikler Switch'te hemen geçerli olur.", "Changes apply immediately on the Switch.")
       << "</div></div></body></html>";
    return ss.str();
}

static bool isAllowedWebKey(const std::string& k) {
    return k == "ocr_api_key" || k == "vision_api_key" || k == "deepl_api_key" ||
           k == "google_trans_api_key" || k == "ocr_api" || k == "translate_api" ||
           k == "translate_mode" || k == "overlay_style" || k == "quick_hotkey" ||
           k == "bridge_enabled" || k == "bridge_url";
}

static void ServerThreadMain() {
    int server_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (server_fd < 0) return;

    int optVal = 1;
    setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &optVal, sizeof(optVal));

    struct sockaddr_in address;
    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = INADDR_ANY;
    address.sin_port = htons(8080);

    if (bind(server_fd, (struct sockaddr*)&address, sizeof(address)) < 0) {
        close(server_fd);
        return;
    }

    if (listen(server_fd, 5) < 0) {
        close(server_fd);
        return;
    }

    g_serverSocket = server_fd;

    while (g_serverRunning) {
        fd_set readfds;
        FD_ZERO(&readfds);
        FD_SET(server_fd, &readfds);

        struct timeval timeout;
        timeout.tv_sec = 0;
        timeout.tv_usec = 50000;

        int activity = select(server_fd + 1, &readfds, NULL, NULL, &timeout);
        if (activity > 0 && FD_ISSET(server_fd, &readfds)) {
            int new_socket = accept(server_fd, NULL, NULL);
            if (new_socket >= 0) {
                struct timeval recv_tv;
                recv_tv.tv_sec = 2;
                recv_tv.tv_usec = 0;
                setsockopt(new_socket, SOL_SOCKET, SO_RCVTIMEO, &recv_tv, sizeof(recv_tv));

                std::string req;
                char buf[2048];
                size_t contentLen = 0;
                size_t headerEnd = std::string::npos;
                while (req.size() < 12288) {
                    ssize_t r = recv(new_socket, buf, sizeof(buf), 0);
                    if (r <= 0) break;
                    req.append(buf, static_cast<size_t>(r));
                    if (headerEnd == std::string::npos) {
                        headerEnd = req.find("\r\n\r\n");
                        if (headerEnd != std::string::npos) {
                            std::string hdrLow = req.substr(0, headerEnd);
                            for (char& ch : hdrLow) if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
                            size_t clPos = hdrLow.find("content-length:");
                            if (clPos != std::string::npos) {
                                contentLen = static_cast<size_t>(std::strtoul(hdrLow.c_str() + clPos + 15, nullptr, 10));
                            }
                            if (req.find("GET ") == 0) break;
                        }
                    }
                    if (headerEnd != std::string::npos && req.size() >= headerEnd + 4 + contentLen) {
                        break;
                    }
                }

                std::string firstLine = req.substr(0, req.find("\r\n"));

                if (firstLine.rfind("GET / ", 0) == 0 || firstLine.rfind("GET /?", 0) == 0 || firstLine.rfind("GET /index", 0) == 0) {
                    AppConfig cfg;
                    LoadConfig(cfg);
                    const size_t q = firstLine.find('?');
                    std::map<std::string, std::string> query;
                    if (q != std::string::npos) {
                        query = parseFormData(firstLine.substr(q + 1, firstLine.find(' ', q) - q - 1));
                    }
                    const bool given = query.count("k") > 0;
                    if (given && query["k"] == WebServer::GetPin()) {
                        sendAll(new_socket, generateHtml(cfg));
                    } else {
                        if (given) svcSleepThread(700'000'000ULL); // kod tahminini yavaşlat
                        sendAll(new_socket, generatePinHtml(cfg.uiLang, given));
                    }
                } else if (firstLine.rfind("POST /update", 0) == 0) {
                    std::map<std::string, std::string> formData;
                    if (headerEnd != std::string::npos) {
                        formData = parseFormData(req.substr(headerEnd + 4));
                    }
                    if (formData["k"] != WebServer::GetPin()) {
                        AppConfig denied;
                        LoadConfig(denied);
                        svcSleepThread(700'000'000ULL);
                        sendAll(new_socket, generatePinHtml(denied.uiLang, true));
                        close(new_socket);
                        continue;
                    }
                    std::vector<std::pair<std::string, std::string>> batch;
                    for (auto& pair : formData) {
                        const std::string& name = pair.first;
                        const bool isKey = name.size() > 8 && name.compare(name.size() - 8, 8, "_api_key") == 0;
                        if (isKey && pair.second.empty()) continue;   // boş bırakıldı -> kayıtlı anahtarı koru
                        if (isKey && pair.second == "-") pair.second.clear();
                        if (isAllowedWebKey(pair.first) && isValidWebValue(pair.first, pair.second)) {
                            batch.emplace_back(pair.first, pair.second);
                        }
                    }
                    if (!batch.empty()) {
                        UpdateConfigKeys(batch);
                        g_configDirty.store(true, std::memory_order_release);
                    }
                    AppConfig cfg;
                    LoadConfig(cfg);
                    const std::string& ui = cfg.uiLang;
                    std::string res = std::string("HTTP/1.1 200 OK\r\n") + kHtmlHeaders +
                        "<!DOCTYPE html><html" + htmlDir(ui) + "><head><meta charset='UTF-8'><meta name='viewport' content='width=device-width,initial-scale=1'>"
                        "<style>body{font-family:-apple-system,sans-serif;background:#070b14;color:#f1f5f9;display:flex;justify-content:center;align-items:center;height:100vh;margin:0;text-align:center;}"
                        ".box{background:#0e1525;border:1px solid #1e3a5f;border-top:3px solid #4ade80;border-radius:14px;padding:28px 34px;}"
                        "h2{color:#4ade80;margin:0 0 14px;}a{display:inline-block;margin-top:14px;padding:11px 24px;background:#06b6d4;color:#fff;text-decoration:none;border-radius:8px;font-weight:700;}</style>"
                        "</head><body><div class='box'><h2>" +
                        W(ui, "Ayarlar Kaydedildi!", "Settings Saved!") +
                        "</h2><p>" +
                        W(ui, "Değişiklikler Switch'te hemen geçerli olur.", "Changes apply immediately on the Switch.") +
                        "</p><a href='/?k=" + WebServer::GetPin() + "'>" +
                        W(ui, "Geri Dön", "Go Back") +
                        "</a></div></body></html>";
                    sendAll(new_socket, res);
                }
                close(new_socket);
            }
        }
    }

    close(server_fd);
    g_serverSocket = -1;
}

void WebServer::Start() {
    if (g_serverRunning) return;
    g_serverRunning = true;
    g_serverThread = std::thread(ServerThreadMain);
}

void WebServer::Stop() {
    if (!g_serverRunning) return;
    g_serverRunning = false;
    if (g_serverThread.joinable()) {
        g_serverThread.join();
    }
}

bool WebServer::IsRunning() {
    return g_serverRunning;
}

bool WebServer::ConsumeConfigDirty() {
    return g_configDirty.exchange(false, std::memory_order_acq_rel);
}
