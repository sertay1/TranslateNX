#include "settings_sync.hpp"
#include "bridge_client.hpp"
#include "config.hpp"
#include "debug_log.hpp"
#include "version.hpp"
#include "cJSON.h"
#include <switch.h>
#include <arpa/inet.h>
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <mutex>
#include <netinet/in.h>
#include <poll.h>
#include <string>
#include <sys/socket.h>
#include <unistd.h>

namespace SettingsSync {
namespace {

constexpr u64    kPollMs      = 2500;    // bağlıyken
constexpr u64    kPairMs      = 1000;    // API Anahtarları ekranı açıkken
constexpr u64    kOfflineMs   = 8000;    // köprüye ulaşılamıyor
constexpr u64    kUnsupportMs = 60000;   // eski köprü sürümü bu ucu tanımıyor
constexpr int    kIoTimeoutMs = 1200;
constexpr size_t kMaxReply    = 8 * 1024;

std::atomic<bool> s_stop{true};
std::atomic<bool> s_changed{false};
Thread            s_thread;
bool              s_open = false;
double            s_ack  = 0;
double            s_keyAck = 0;
std::mutex        s_codeMtx;
std::string       s_code;                // API Anahtarları ekranı açıkken gösterilen kod
std::atomic<bool> s_pairing{false};
bool (*s_asleep)()       = nullptr;

int msLeft(u64 endNs) {
    const u64 now = armTicksToNs(armGetSystemTick());
    return now >= endNs ? 0 : static_cast<int>((endNs - now) / 1'000'000ULL);
}

bool waitFd(int fd, short ev, u64 endNs) {
    while (!s_stop.load(std::memory_order_acquire)) {
        const int left = msLeft(endNs);
        if (left <= 0) return false;
        struct pollfd p{fd, ev, 0};
        const int r = poll(&p, 1, std::min(left, 100));
        if (r > 0) return (p.revents & (ev | POLLHUP)) != 0 && !(p.revents & POLLERR);
        if (r < 0 && errno != EINTR) return false;
    }
    return false;
}

// Belleği yormamak için libcurl yerine tek kullanımlık küçük bir istek. HTTP durum kodunu döndürür (0: ulaşılamadı).
int postJson(const std::string& url, const std::string& body, std::string& reply) {
    const std::string host = BridgeClient::shortHostLabel(BridgeClient::normalizeBaseUrl(url));
    const size_t colon = host.rfind(':');
    if (colon == std::string::npos) return 0;
    struct sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port   = htons(static_cast<uint16_t>(std::atoi(host.c_str() + colon + 1)));
    if (inet_pton(AF_INET, host.substr(0, colon).c_str(), &addr.sin_addr) != 1) return 0;

    const int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return 0;
    struct Closer { int fd; ~Closer() { close(fd); } } closer{fd};
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
    const u64 endNs = armTicksToNs(armGetSystemTick()) + static_cast<u64>(kIoTimeoutMs) * 1'000'000ULL;

    if (connect(fd, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) != 0) {
        if (errno != EINPROGRESS || !waitFd(fd, POLLOUT, endNs)) return 0;
        int err = 0;
        socklen_t len = sizeof(err);
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) != 0 || err != 0) return 0;
    }

    std::string req = "POST /settings HTTP/1.1\r\nHost: " + host +
        "\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body;
    for (size_t sent = 0; sent < req.size();) {
        const ssize_t n = send(fd, req.data() + sent, req.size() - sent, 0);
        if (n > 0) { sent += static_cast<size_t>(n); continue; }
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK) && waitFd(fd, POLLOUT, endNs)) continue;
        return 0;
    }

    std::string raw;
    size_t bodyAt = std::string::npos, bodyLen = 0;
    char buf[512];
    while (raw.size() < kMaxReply) {
        if (!waitFd(fd, POLLIN, endNs)) return 0;
        const ssize_t n = recv(fd, buf, sizeof(buf), 0);
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) continue;
        if (n <= 0) break;
        raw.append(buf, static_cast<size_t>(n));
        if (bodyAt == std::string::npos) {
            const size_t h = raw.find("\r\n\r\n");
            if (h == std::string::npos) continue;
            bodyAt = h + 4;
            std::string head = raw.substr(0, h);
            for (char& c : head) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
            const size_t cl = head.find("content-length:");
            if (cl != std::string::npos) bodyLen = std::strtoul(head.c_str() + cl + 15, nullptr, 10);
        }
        if (raw.size() >= bodyAt + bodyLen) break;
    }
    if (bodyAt == std::string::npos || raw.rfind("HTTP/1.", 0) != 0 || raw.size() < 12) return 0;
    reply = raw.substr(bodyAt);
    return std::atoi(raw.c_str() + 9);
}

std::string buildState(const Config& c) {
    cJSON* root = cJSON_CreateObject();
    cJSON* set  = cJSON_CreateObject();
    if (!root || !set) { cJSON_Delete(root); cJSON_Delete(set); return {}; }
    cJSON_AddStringToObject(root, "ver", TNX_VERSION);
    cJSON_AddNumberToObject(root, "ack", s_ack);
    auto lower = [](std::string s) {
        for (char& ch : s) if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch + 32);
        return s;
    };
    auto put = [&](const char* k, const std::string& v) { cJSON_AddStringToObject(set, k, v.c_str()); };
    put("translate_mode",     c.translateMode);
    put("quick_hotkey",       c.quickHotkey);
    put("overlay_style",      c.overlayStyle);
    put("overlay_opacity",    std::to_string(c.overlayOpacity));
    put("overlay_box_color",  c.overlayBoxColor);
    put("overlay_text_color", c.overlayTextColor);
    put("overlay_font_scale", c.overlayFontScale);
    put("overlay_box_pad",    c.overlayBoxPad);
    put("overlay_dual",       c.overlayDual ? "on" : "off");
    put("dst_lang",           lower(c.dstLang));
    put("ui_lang",            lower(c.uiLang));
    put("bridge_instant_sub", c.bridgeInstantSub ? "on" : "off");
    put("trans_cache",        c.translationCacheEnabled ? "on" : "off");
    put("ocr_api",            c.ocrApi == OcrApi::GoogleVision ? "vision" : "ocrspace");
    put("translate_api",      c.translateApi == TranslateApi::DeepL ? "deepl" : c.translateApi == TranslateApi::GoogleCloud ? "googlecloud" : "mymemory");
    cJSON_AddItemToObject(root, "settings", set);
    if (cJSON* has = cJSON_AddObjectToObject(root, "keys")) {
        cJSON_AddBoolToObject(has, "vision_api_key",       !c.visionApiKey.empty());
        cJSON_AddBoolToObject(has, "ocr_api_key",          !c.ocrApiKey.empty());
        cJSON_AddBoolToObject(has, "deepl_api_key",        !c.deeplApiKey.empty());
        cJSON_AddBoolToObject(has, "google_trans_api_key", !c.googleTransApiKey.empty());
    }
    cJSON_AddNumberToObject(root, "key_ack", s_keyAck);
    {
        std::lock_guard<std::mutex> lk(s_codeMtx);
        if (!s_code.empty()) cJSON_AddStringToObject(root, "code", s_code.c_str());
    }
    std::string out;
    if (char* txt = cJSON_PrintUnformatted(root)) { out = txt; cJSON_free(txt); }
    cJSON_Delete(root);
    return out;
}

// Yanıttaki değişiklikleri uygular. true: yeni durum hemen bildirilsin
bool applyReply(const std::string& reply) {
    cJSON* root = cJSON_Parse(reply.c_str());
    if (!root) return false;
    cJSON* seq = cJSON_GetObjectItem(root, "seq");
    cJSON* set = cJSON_GetObjectItem(root, "set");
    bool any = false;
    if (seq && cJSON_IsNumber(seq) && set && cJSON_IsObject(set) && set->child) {
        Config cfg = ConfigManager::snapshot();
        int applied = 0;
        for (cJSON* it = set->child; it; it = it->next) {
            if (it->string && cJSON_IsString(it) && it->valuestring &&
                ConfigManager::applyRemote(cfg, it->string, it->valuestring)) ++applied;
        }
        if (applied > 0) {
            ConfigManager::save(cfg);
            s_changed.store(true, std::memory_order_release);
        }
        DebugLog::log("SYNC", "Uzaktan %d ayar uygulandi", applied);
        s_ack = seq->valuedouble; // geçersiz değer de onaylanır; yoksa sonsuza dek yeniden gelir
        any = true;
    }
    // Anahtarlar yalnızca ekran açıkken kabul edilir (uygulama da kod eşleşmeden göndermez)
    cJSON* keySeq = cJSON_GetObjectItem(root, "key_seq");
    cJSON* keys   = cJSON_GetObjectItem(root, "keys");
    if (s_pairing.load(std::memory_order_acquire) && keySeq && cJSON_IsNumber(keySeq) && keys && cJSON_IsObject(keys)) {
        Config cfg = ConfigManager::snapshot();
        int applied = 0;
        for (cJSON* it = keys->child; it; it = it->next) {
            if (it->string && cJSON_IsString(it) && it->valuestring && ConfigManager::applyKey(cfg, it->string, it->valuestring)) ++applied;
        }
        if (applied > 0) {
            ConfigManager::save(cfg);
            s_changed.store(true, std::memory_order_release);
        }
        DebugLog::log("SYNC", "Uygulamadan %d API anahtari alindi", applied);
        s_keyAck = keySeq->valuedouble;
        any = true;
    }
    cJSON_Delete(root);
    return any;
}

void worker(void*) {
    auto pause = [](u64 ms) {
        for (u64 t = 0; t < ms && !s_stop.load(std::memory_order_acquire); t += 100) {
            if (t >= kPairMs && s_pairing.load(std::memory_order_acquire)) return; // kod ekrandayken bekletme
            svcSleepThread(100'000'000ULL);
        }
    };
    while (!s_stop.load(std::memory_order_acquire)) {
        const Config cfg = ConfigManager::snapshot();
        const bool wanted = cfg.bridgeEnabled || s_pairing.load(std::memory_order_acquire);
        if (!wanted || cfg.bridgeUrl.empty() || (s_asleep && s_asleep())) { pause(kPollMs); continue; }
        std::string reply;
        const int code = postJson(cfg.bridgeUrl, buildState(cfg), reply);
        if (code == 200 && applyReply(reply)) continue;
        if (code == 200) pause(kPollMs);
        else if (code == 0) pause(kOfflineMs);
        else {
            // Köprü değişirse beklemeden yeniden dene
            for (u64 t = 0; t < kUnsupportMs && !s_stop.load(std::memory_order_acquire); t += kPollMs) {
                pause(kPollMs);
                if (ConfigManager::snapshot().bridgeUrl != cfg.bridgeUrl) break;
            }
        }
    }
}

} // namespace

void start(bool (*isAsleep)()) {
    if (s_open) return;
    s_asleep = isAsleep;
    s_stop.store(false, std::memory_order_release);
    if (R_FAILED(threadCreate(&s_thread, worker, nullptr, nullptr, 0x6000, 0x3B, -2))) return;
    if (R_FAILED(threadStart(&s_thread))) { threadClose(&s_thread); return; }
    s_open = true;
}

void stop() {
    if (!s_open) return;
    s_stop.store(true, std::memory_order_release);
    threadWaitForExit(&s_thread);
    threadClose(&s_thread);
    s_open = false;
}

void markChanged() {
    s_changed.store(true, std::memory_order_release);
}

void setKeyCode(const std::string& code) {
    std::lock_guard<std::mutex> lk(s_codeMtx);
    s_code = code;
    s_pairing.store(!code.empty(), std::memory_order_release);
}

bool consumeChanged() {
    return s_changed.exchange(false, std::memory_order_acq_rel);
}

} // namespace SettingsSync
