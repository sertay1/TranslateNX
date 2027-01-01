#include "key_page.hpp"
#include "config.hpp"
#include "debug_log.hpp"
#include "i18n.hpp"
#include "settings_sync.hpp"
#include "version.hpp"
#include <switch.h>
#include <arpa/inet.h>
#include <atomic>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <string>
#include <sys/socket.h>
#include <unistd.h>

namespace KeyPage {
namespace {

constexpr size_t kMaxRequest = 8 * 1024;
constexpr int    kMaxWrong   = 20; // bu kadar yanlış koddan sonra sayfa kapanır (ekranı yeniden açınca yeni kod)

std::atomic<bool> s_stop{true};
Thread            s_thread;
bool              s_open = false;
int               s_listen = -1;
std::string       s_code;
bool (*s_asleep)() = nullptr;

std::string W(const std::string& ui, const char* tr, const char* en) {
    return ui == "TR" ? std::string(tr) : I18n::text(ui, en);
}

std::string escape(const std::string& s) {
    std::string out;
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

// Form gövdesinden / sorgudan tek alan. Yoksa found = false
std::string field(const std::string& form, const char* name, bool* found = nullptr) {
    if (found) *found = false;
    const size_t nameLen = std::strlen(name);
    for (size_t at = 0; at < form.size();) {
        size_t end = form.find('&', at);
        if (end == std::string::npos) end = form.size();
        if (end - at > nameLen && form[at + nameLen] == '=' && form.compare(at, nameLen, name) == 0) {
            if (found) *found = true;
            std::string out;
            for (size_t i = at + nameLen + 1; i < end; ++i) {
                if (form[i] == '+') out += ' ';
                else if (form[i] == '%' && i + 2 < end) {
                    const char hex[3] = {form[i + 1], form[i + 2], 0};
                    out += static_cast<char>(std::strtoul(hex, nullptr, 16));
                    i += 2;
                } else out += form[i];
            }
            return out;
        }
        at = end + 1;
    }
    return {};
}

const char* kStyle =
    "<style>*{box-sizing:border-box}body{margin:0;padding:24px 16px;font:15px/1.5 system-ui,'Segoe UI',sans-serif;background:#0e0f12;color:#fcfcfc}"
    "main{max-width:460px;margin:auto}h1{font-size:22px;margin:0 0 20px}h1 small{font-size:13px;font-weight:400;color:#a3a6ad;margin-inline-start:8px}"
    "section{background:#17191d;border-radius:12px;padding:18px;margin-bottom:12px}label{display:block;font-size:14px;margin-bottom:14px}"
    "input,select{display:block;width:100%;margin-top:6px;padding:11px 12px;font:inherit;color:#fcfcfc;background:#212429;border:1px solid #2b2f36;border-radius:8px}"
    "input:focus,select:focus{outline:2px solid #0a7fd0;outline-offset:-1px}button{width:100%;padding:13px;font:inherit;font-weight:600;color:#fff;background:#0a7fd0;border:0;border-radius:8px}"
    ".ok{color:#4cd787}.bad{color:#ff7a73}</style>";

std::string head(const std::string& ui, bool denied) {
    return std::string("HTTP/1.1 ") + (denied ? "403 Forbidden" : "200 OK") +
           "\r\nContent-Type: text/html; charset=utf-8\r\nCache-Control: no-store\r\nReferrer-Policy: no-referrer\r\n"
           "X-Frame-Options: DENY\r\nConnection: close\r\n\r\n<!DOCTYPE html><html" + ((ui == "AR" || ui == "FA") ? " dir=rtl" : "") +
           "><head><meta charset=utf-8><meta name=viewport content='width=device-width,initial-scale=1'><title>TranslateNX</title>" + kStyle +
           "</head><body><main><h1>TranslateNX<small>V" TNX_VERSION "</small></h1>";
}

std::string codePage(const std::string& ui, bool wrong) {
    std::string h = head(ui, wrong) + "<form><section><label>" + W(ui, "Switch ekranındaki 6 haneli kodu girin", "Enter the 6-digit code shown on your Switch") +
                    "<input name=k inputmode=numeric maxlength=6 autocomplete=off autofocus></label>";
    if (wrong) h += "<p class=bad>" + W(ui, "Kod yanlış", "Wrong code") + "</p>";
    return h + "<button>" + W(ui, "Aç", "Open") + "</button></section></form></main></body></html>";
}

std::string keyInput(const std::string& ui, const char* label, const char* name, const char* example, const std::string& saved) {
    return std::string("<label>") + label + "<input type=password autocomplete=off dir=ltr name=" + name + " placeholder='" +
           (saved.empty() ? std::string(example)
                          : escape(W(ui, "Kayıtlı. Değiştirmek için yazın, silmek için - girin", "Saved. Type to replace it, or enter - to delete it"))) +
           "'></label>";
}

std::string option(const char* value, const char* label, bool on) {
    return std::string("<option value=") + value + (on ? " selected>" : ">") + label + "</option>";
}

std::string keysPage(const Config& c, bool saved) {
    const std::string& ui = c.uiLang;
    std::string h = head(ui, false) + "<form method=post action=/><input type=hidden name=k value=" + s_code + "><section>";
    if (saved) h += "<p class=ok>" + W(ui, "Ayarlar Kaydedildi!", "Settings Saved!") + "</p>";
    h += keyInput(ui, "Google Vision", "vision_api_key", "AIza...", c.visionApiKey);
    h += keyInput(ui, "OCR.space", "ocr_api_key", "K8...", c.ocrApiKey);
    h += keyInput(ui, "DeepL", "deepl_api_key", "...:fx", c.deeplApiKey);
    h += keyInput(ui, "Google Cloud Translate", "google_trans_api_key", "AIza...", c.googleTransApiKey);
    h += "</section><section><label>OCR API<select name=ocr_api>";
    h += option("vision", "Google Vision", c.ocrApi == OcrApi::GoogleVision) + option("ocrspace", "OCR.space", c.ocrApi != OcrApi::GoogleVision);
    h += "</select></label><label>" + W(ui, "Çeviri API", "Translate API") + "<select name=translate_api>";
    h += option("mymemory", "MyMemory", c.translateApi == TranslateApi::MyMemory) + option("deepl", "DeepL", c.translateApi == TranslateApi::DeepL) +
         option("googlecloud", "Google Cloud", c.translateApi == TranslateApi::GoogleCloud);
    return h + "</select></label></section><button>" + W(ui, "Değişiklikleri Kaydet", "Save Changes") + "</button></form></main></body></html>";
}

bool waitFor(int fd, short ev, int ms) {
    for (int t = 0; t < ms && !s_stop.load(std::memory_order_acquire); t += 100) {
        struct pollfd p{fd, ev, 0};
        const int r = poll(&p, 1, 100);
        if (r > 0) return true;
        if (r < 0 && errno != EINTR) return false;
    }
    return false;
}

void sendAll(int fd, const std::string& s) {
    for (size_t at = 0; at < s.size();) {
        const ssize_t n = send(fd, s.data() + at, s.size() - at, 0);
        if (n > 0) at += static_cast<size_t>(n);
        else if (n == 0 || (errno != EAGAIN && errno != EWOULDBLOCK) || !waitFor(fd, POLLOUT, 2000)) return;
    }
}

bool readRequest(int fd, std::string& req, std::string& body) {
    size_t bodyAt = std::string::npos, bodyLen = 0;
    char buf[1024];
    while (req.size() < kMaxRequest) {
        if (!waitFor(fd, POLLIN, 2000)) return false;
        const ssize_t n = recv(fd, buf, sizeof(buf), 0);
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) continue;
        if (n <= 0) return false;
        req.append(buf, static_cast<size_t>(n));
        if (bodyAt == std::string::npos) {
            const size_t h = req.find("\r\n\r\n");
            if (h == std::string::npos) continue;
            bodyAt = h + 4;
            std::string low = req.substr(0, h);
            for (char& c : low) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
            const size_t cl = low.find("content-length:");
            if (cl != std::string::npos) bodyLen = std::strtoul(low.c_str() + cl + 15, nullptr, 10);
            if (bodyLen > kMaxRequest) return false;
        }
        if (req.size() >= bodyAt + bodyLen) {
            body = req.substr(bodyAt, bodyLen);
            return true;
        }
    }
    return false;
}

void serve(int fd, int& wrong) {
    std::string req, body;
    if (!readRequest(fd, req, body)) return;
    const bool post = req.compare(0, 7, "POST / ") == 0;
    if (!post && req.compare(0, 6, "GET / ") != 0 && req.compare(0, 6, "GET /?") != 0) {
        sendAll(fd, "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
        return;
    }
    Config cfg = ConfigManager::snapshot();
    if (!post) {
        const size_t q = req.find('?'), e = req.find(' ', 5);
        body = (q != std::string::npos && e != std::string::npos && q < e) ? req.substr(q + 1, e - q - 1) : std::string();
    }
    bool given = false;
    if (field(body, "k", &given) != s_code) {
        if (given) {
            ++wrong;
            svcSleepThread(700'000'000ULL); // kod tahminini yavaşlat
        }
        sendAll(fd, codePage(cfg.uiLang, given));
        return;
    }
    if (post) {
        int applied = 0;
        for (const char* name : {"vision_api_key", "ocr_api_key", "deepl_api_key", "google_trans_api_key"}) {
            const std::string v = field(body, name);
            if (!v.empty() && ConfigManager::applyKey(cfg, name, v == "-" ? std::string() : v)) ++applied;
        }
        for (const char* name : {"ocr_api", "translate_api"}) {
            if (ConfigManager::applyRemote(cfg, name, field(body, name))) ++applied;
        }
        if (applied > 0) {
            ConfigManager::save(cfg);
            SettingsSync::markChanged();
        }
        DebugLog::log("WEB", "Tarayicidan %d ayar kaydedildi", applied);
    }
    sendAll(fd, keysPage(cfg, post));
}

void worker(void*) {
    int wrong = 0;
    while (!s_stop.load(std::memory_order_acquire) && wrong < kMaxWrong) {
        if (s_asleep && s_asleep()) { svcSleepThread(500'000'000ULL); continue; }
        if (!waitFor(s_listen, POLLIN, 1000)) continue;
        const int fd = accept(s_listen, nullptr, nullptr);
        if (fd < 0) { svcSleepThread(50'000'000ULL); continue; }
        fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
        serve(fd, wrong);
        shutdown(fd, SHUT_WR);
        close(fd);
    }
}

} // namespace

bool start(const std::string& code, bool (*isAsleep)()) {
    if (s_open) return true;
    s_asleep = isAsleep;
    s_listen = socket(AF_INET, SOCK_STREAM, 0);
    if (s_listen < 0) return false;
    int on = 1;
    setsockopt(s_listen, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
    fcntl(s_listen, F_SETFL, fcntl(s_listen, F_GETFL, 0) | O_NONBLOCK);
    struct sockaddr_in a{};
    a.sin_family      = AF_INET;
    a.sin_port        = htons(kPort);
    a.sin_addr.s_addr = INADDR_ANY;
    s_code = code;
    s_stop.store(false, std::memory_order_release);
    const bool ready = bind(s_listen, reinterpret_cast<struct sockaddr*>(&a), sizeof(a)) == 0 && listen(s_listen, 2) == 0;
    if (ready && R_SUCCEEDED(threadCreate(&s_thread, worker, nullptr, nullptr, 0x8000, 0x3B, -2))) {
        if (R_SUCCEEDED(threadStart(&s_thread))) { s_open = true; return true; }
        threadClose(&s_thread);
    }
    DebugLog::log("WEB", "Sayfa acilamadi (errno %d)", errno);
    close(s_listen);
    s_listen = -1;
    return false;
}

void stop() {
    if (!s_open) return;
    s_stop.store(true, std::memory_order_release);
    threadWaitForExit(&s_thread);
    threadClose(&s_thread);
    close(s_listen);
    s_listen = -1;
    s_code.clear();
    s_open = false;
}

} // namespace KeyPage
