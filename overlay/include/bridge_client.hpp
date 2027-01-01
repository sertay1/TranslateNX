#pragma once
#include "http_client.hpp"
#include "ocr.hpp"
#include <cJSON.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>
#include <switch.h>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace BridgeClient {

static constexpr uint16_t DEFAULT_HTTP_PORT = 8765;
static constexpr uint16_t DISCOVERY_UDP_PORT = 8766;
static constexpr uint16_t DEFAULT_TCP_PORT  = 8767;
static constexpr const char* DISCOVERY_MAGIC = "TRANSLATENX_DISCOVER_V1";

// Bridge Protocol V2 (Ham Kalıcı TCP :8767) İstek Bayrakları
static constexpr uint8_t FLAG_STREAM      = 0x01;
static constexpr uint8_t FLAG_RESET       = 0x02;
static constexpr uint8_t FLAG_ADVANCE     = 0x04;
static constexpr uint8_t FLAG_SCENE_HINT  = 0x08;
static constexpr uint8_t FLAG_CROP_ROI    = 0x10;
static constexpr uint8_t FLAG_INSTANT_SUB = 0x20;

struct BridgeInfo {
    bool        ok = false;
    std::string url;     // örn. "http://192.168.1.25:8765"
    std::string name;    // örn. "PC-SertAy" veya "Galaxy S24"
    std::string device;  // "pc" | "android" | "ios"
    std::string ocr;     // örn. "winocr" | "mlkit"
    std::string tr;      // örn. "google" | "deepl" | "mlkit"
    std::string errorTR;
    std::string errorEN;
};

struct BridgeTranslateResult {
    bool linkLost = false; // yanıt alınamadı: sunucunun durumu bilinmiyor, sonraki karede tam durum istenmeli
    bool                     success  = false;
    bool                     noText   = false;
    bool                     sameText = false;
    bool                     unreachable = false; // TCP bağlantısı kurulamadı (IP değişmiş olabilir)
    unsigned                 ocrMs    = 0;
    unsigned                 trMs     = 0;
    std::vector<OcrWord>     words;
    std::vector<std::string> translatedLines;
    std::string              fullSourceText;
    std::string              errorMsgTR;
    std::string              errorMsgEN;
};

inline std::string normalizeBaseUrl(std::string raw) {
    while (!raw.empty() && std::isspace(static_cast<unsigned char>(raw.front()))) raw.erase(raw.begin());
    while (!raw.empty() && std::isspace(static_cast<unsigned char>(raw.back()))) raw.pop_back();
    if (raw.empty()) return {};
    if (raw.rfind("http://", 0) != 0 && raw.rfind("https://", 0) != 0) {
        raw = "http://" + raw;
    }
    while (!raw.empty() && raw.back() == '/') raw.pop_back();
    // Port yoksa varsayılan 8765 ekle
    size_t schemeEnd = raw.find("://");
    size_t hostStart = (schemeEnd == std::string::npos) ? 0 : schemeEnd + 3;
    size_t slashPos  = raw.find('/', hostStart);
    std::string hostPort = (slashPos == std::string::npos) ? raw.substr(hostStart) : raw.substr(hostStart, slashPos - hostStart);
    if (hostPort.find(':') == std::string::npos) {
        if (slashPos == std::string::npos) raw += ":" + std::to_string(DEFAULT_HTTP_PORT);
        else raw.insert(slashPos, ":" + std::to_string(DEFAULT_HTTP_PORT));
    }
    return raw;
}

inline std::string shortHostLabel(const std::string& url) {
    std::string s = url;
    if (s.rfind("http://", 0) == 0) s.erase(0, 7);
    else if (s.rfind("https://", 0) == 0) s.erase(0, 8);
    size_t slash = s.find('/');
    if (slash != std::string::npos) s.resize(slash);
    return s;
}

inline bool parseInfoJson(const char* jsonStr, const std::string& fallbackIp, BridgeInfo& out) {
    if (!jsonStr || !*jsonStr) return false;
    cJSON* root = cJSON_Parse(jsonStr);
    if (!root) return false;

    cJSON* svc = cJSON_GetObjectItem(root, "service");
    if (!svc || !cJSON_IsString(svc) || std::strcmp(svc->valuestring, "translatenx-bridge") != 0) {
        cJSON_Delete(root);
        return false;
    }

    int port = DEFAULT_HTTP_PORT;
    cJSON* jPort = cJSON_GetObjectItem(root, "port");
    if (jPort && cJSON_IsNumber(jPort) && jPort->valueint > 0 && jPort->valueint <= 65535) {
        port = jPort->valueint;
    }
    if (!fallbackIp.empty()) {
        out.url = "http://" + fallbackIp + ":" + std::to_string(port);
    }

    auto readStr = [&](const char* key, std::string& dst) {
        cJSON* item = cJSON_GetObjectItem(root, key);
        if (item && cJSON_IsString(item) && item->valuestring) dst = item->valuestring;
    };
    readStr("name",   out.name);
    readStr("device", out.device);
    readStr("ocr",    out.ocr);
    readStr("tr",     out.tr);
    out.ok = true;
    cJSON_Delete(root);
    return true;
}

// Switch'in yerel IP + alt ağ maskesi (host byte order). nifm başarısız olursa bsd soket yedeği kullanılır.
inline bool getLocalIpv4(uint32_t& ipHost, uint32_t& maskHost) {
    u32 ip = 0, mask = 0, gw = 0, dns1 = 0, dns2 = 0;
    bool ok = false;
    if (R_SUCCEEDED(nifmInitialize(NifmServiceType_User))) {
        ok = R_SUCCEEDED(nifmGetCurrentIpConfigInfo(&ip, &mask, &gw, &dns1, &dns2)) && ip != 0;
        nifmExit();
    }
    if (ok) {
        ipHost   = ntohl(ip);
        maskHost = mask ? ntohl(mask) : 0xFFFFFF00u;
        return true;
    }
    int probe = socket(AF_INET, SOCK_DGRAM, 0);
    if (probe >= 0) {
        struct sockaddr_in dst{};
        dst.sin_family      = AF_INET;
        dst.sin_port        = htons(80);
        dst.sin_addr.s_addr = htonl(0x08080808u);
        if (connect(probe, reinterpret_cast<struct sockaddr*>(&dst), sizeof(dst)) == 0) {
            struct sockaddr_in local{};
            socklen_t len = sizeof(local);
            if (getsockname(probe, reinterpret_cast<struct sockaddr*>(&local), &len) == 0 && local.sin_addr.s_addr != 0) {
                ipHost   = ntohl(local.sin_addr.s_addr);
                maskHost = 0xFFFFFF00u;
                close(probe);
                return true;
            }
        }
        close(probe);
    }
    return false;
}

inline std::string ipToString(uint32_t ipHost) {
    char s[32];
    std::snprintf(s, sizeof(s), "%u.%u.%u.%u",
                  (ipHost >> 24) & 0xFFu, (ipHost >> 16) & 0xFFu, (ipHost >> 8) & 0xFFu, ipHost & 0xFFu);
    return s;
}

// Bazı modem/mesh/extender'lar (özellikle Wi-Fi <-> Ethernet ve 2.4/5 GHz arası) UDP broadcast'i
// iletmez; bu yüzden broadcast'e ek olarak tüm alt ağa küçük unicast yoklama paketi gönderilir.
inline bool discover(BridgeInfo& outInfo, int timeoutMs = 1100) {
    outInfo = {};
    int sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (sock < 0) {
        outInfo.errorTR = "UDP soketi açılamadı";
        outInfo.errorEN = "Could not connect — UDP";
        return false;
    }

    int yes = 1;
    setsockopt(sock, SOL_SOCKET, SO_BROADCAST, &yes, sizeof(yes));

    // Switch bsd:u'da ilk sendto broadcast ise ephemeral port atanmayabilir; açık bind şart.
    struct sockaddr_in localBind{};
    localBind.sin_family      = AF_INET;
    localBind.sin_port        = 0;
    localBind.sin_addr.s_addr = htonl(INADDR_ANY);
    bind(sock, reinterpret_cast<struct sockaddr*>(&localBind), sizeof(localBind));

    const size_t magicLen = std::strlen(DISCOVERY_MAGIC);
    auto sendTo = [&](uint32_t ipHost) {
        struct sockaddr_in a{};
        a.sin_family      = AF_INET;
        a.sin_port        = htons(DISCOVERY_UDP_PORT);
        a.sin_addr.s_addr = htonl(ipHost);
        sendto(sock, DISCOVERY_MAGIC, magicLen, 0, reinterpret_cast<struct sockaddr*>(&a), sizeof(a));
    };

    char buf[1024];
    // waitMs süresince yanıt bekler (poll tabanlı; SO_RCVTIMEO'ya güvenmez)
    auto waitReply = [&](int waitMs) -> bool {
        const u64 endNs = armTicksToNs(armGetSystemTick()) + static_cast<u64>(std::max(0, waitMs)) * 1'000'000ULL;
        do {
            if (HttpClient::isCancelled()) return false;
            const u64 nowNs = armTicksToNs(armGetSystemTick());
            int left = (nowNs >= endNs) ? 0 : static_cast<int>((endNs - nowNs) / 1'000'000ULL);
            struct pollfd pfd{};
            pfd.fd     = sock;
            pfd.events = POLLIN;
            int pr = poll(&pfd, 1, std::min(left, 100));
            if (pr > 0 && (pfd.revents & POLLIN)) {
                struct sockaddr_in from{};
                socklen_t fromLen = sizeof(from);
                ssize_t n = recvfrom(sock, buf, sizeof(buf) - 1, 0,
                                     reinterpret_cast<struct sockaddr*>(&from), &fromLen);
                if (n > 0) {
                    buf[n] = '\0';
                    if (parseInfoJson(buf, ipToString(ntohl(from.sin_addr.s_addr)), outInfo)) return true;
                }
            }
        } while (armTicksToNs(armGetSystemTick()) < endNs);
        return false;
    };

    uint32_t myIp = 0, mask = 0;
    const bool haveIp = getLocalIpv4(myIp, mask);
    const int budgetMs = std::max(timeoutMs, 1200);
    bool found = false;

    // 1) Broadcast (255.255.255.255 + alt ağ broadcast)
    sendTo(INADDR_BROADCAST);
    if (haveIp) sendTo(myIp | ~mask);
    found = waitReply(300);

    // 2) Alt ağ unicast taraması (/24'ten büyük ağlarda kendi /24'ümüzle sınırlı)
    if (!found && haveIp && !HttpClient::isCancelled()) {
        uint32_t scanMask = (~mask > 0xFFu) ? 0xFFFFFF00u : mask;
        const uint32_t net   = myIp & scanMask;
        const uint32_t hosts = ~scanMask;
        for (uint32_t h = 1; h < hosts && !found && !HttpClient::isCancelled(); ++h) {
            const uint32_t target = net | h;
            if (target == myIp) continue;
            sendTo(target);
            if ((h & 15u) == 0) found = waitReply(3); // UDP tx tamponunu taşırmadan yanıtları topla
        }
    }

    // 3) Kalan süre boyunca bekle; ortada bir kez daha broadcast
    if (!found) found = waitReply(budgetMs / 2);
    if (!found && !HttpClient::isCancelled()) {
        sendTo(INADDR_BROADCAST);
        if (haveIp) sendTo(myIp | ~mask);
        found = waitReply(budgetMs / 2);
    }

    close(sock);
    if (found) return true;
    outInfo = {};
    if (!haveIp) {
        outInfo.errorTR = "Switch Wi-Fi'ye bağlı değil";
        outInfo.errorEN = "Switch Wi-Fi not connected";
    } else {
        outInfo.errorTR = "Köprü bulunamadı (" + ipToString(myIp) + ") - PC/Tel aynı ağda mı?";
        outInfo.errorEN = "No device found (" + ipToString(myIp) + ") — same Wi-Fi?";
    }
    return false;
}

// Aynı ağdaki tüm aktif PC/Telefon köprülerini toplar (birden fazla cihaz varsa liste göstermek için)
inline bool discoverAll(std::vector<BridgeInfo>& outList, std::string& errTR, std::string& errEN, int timeoutMs = 1300) {
    outList.clear();
    errTR.clear();
    errEN.clear();
    int sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (sock < 0) {
        errTR = "UDP soketi açılamadı";
        errEN = "Could not connect — UDP";
        return false;
    }

    int yes = 1;
    setsockopt(sock, SOL_SOCKET, SO_BROADCAST, &yes, sizeof(yes));

    struct sockaddr_in localBind{};
    localBind.sin_family      = AF_INET;
    localBind.sin_port        = 0;
    localBind.sin_addr.s_addr = htonl(INADDR_ANY);
    bind(sock, reinterpret_cast<struct sockaddr*>(&localBind), sizeof(localBind));

    const size_t magicLen = std::strlen(DISCOVERY_MAGIC);
    auto sendTo = [&](uint32_t ipHost) {
        struct sockaddr_in a{};
        a.sin_family      = AF_INET;
        a.sin_port        = htons(DISCOVERY_UDP_PORT);
        a.sin_addr.s_addr = htonl(ipHost);
        sendto(sock, DISCOVERY_MAGIC, magicLen, 0, reinterpret_cast<struct sockaddr*>(&a), sizeof(a));
    };

    char buf[1024];
    auto collectReplies = [&](int waitMs) {
        const u64 endNs = armTicksToNs(armGetSystemTick()) + static_cast<u64>(std::max(0, waitMs)) * 1'000'000ULL;
        do {
            if (HttpClient::isCancelled()) return;
            const u64 nowNs = armTicksToNs(armGetSystemTick());
            int left = (nowNs >= endNs) ? 0 : static_cast<int>((endNs - nowNs) / 1'000'000ULL);
            struct pollfd pfd{};
            pfd.fd     = sock;
            pfd.events = POLLIN;
            int pr = poll(&pfd, 1, std::min(left, 80));
            if (pr > 0 && (pfd.revents & POLLIN)) {
                struct sockaddr_in from{};
                socklen_t fromLen = sizeof(from);
                ssize_t n = recvfrom(sock, buf, sizeof(buf) - 1, 0,
                                     reinterpret_cast<struct sockaddr*>(&from), &fromLen);
                if (n > 0) {
                    buf[n] = '\0';
                    BridgeInfo info;
                    if (parseInfoJson(buf, ipToString(ntohl(from.sin_addr.s_addr)), info)) {
                        bool dup = false;
                        for (const auto& existing : outList) {
                            if (existing.url == info.url) { dup = true; break; }
                        }
                        if (!dup) outList.push_back(std::move(info));
                    }
                }
            }
        } while (armTicksToNs(armGetSystemTick()) < endNs);
    };

    uint32_t myIp = 0, mask = 0;
    const bool haveIp = getLocalIpv4(myIp, mask);
    const int budgetMs = std::max(timeoutMs, 1200);

    sendTo(INADDR_BROADCAST);
    if (haveIp) sendTo(myIp | ~mask);
    collectReplies(350);

    if (outList.empty() && haveIp && !HttpClient::isCancelled()) {
        uint32_t scanMask = (~mask > 0xFFu) ? 0xFFFFFF00u : mask;
        const uint32_t net   = myIp & scanMask;
        const uint32_t hosts = ~scanMask;
        for (uint32_t h = 1; h < hosts && !HttpClient::isCancelled(); ++h) {
            const uint32_t target = net | h;
            if (target == myIp) continue;
            sendTo(target);
            if ((h & 15u) == 0) collectReplies(3);
        }
    }

    if (outList.empty() && !HttpClient::isCancelled()) {
        sendTo(INADDR_BROADCAST);
        if (haveIp) sendTo(myIp | ~mask);
        collectReplies(budgetMs / 2);
    }

    close(sock);
    if (!outList.empty()) return true;
    if (!haveIp) {
        errTR = "Switch Wi-Fi'ye bağlı değil";
        errEN = "Switch Wi-Fi not connected";
    } else {
        errTR = "Köprü bulunamadı (" + ipToString(myIp) + ") — PC/Tel aynı Wi-Fi'de mi?";
        errEN = "No device found (" + ipToString(myIp) + ") — same Wi-Fi?";
    }
    return false;
}

inline bool ping(const std::string& baseUrl, BridgeInfo& outInfo) {
    outInfo = {};
    std::string norm = normalizeBaseUrl(baseUrl);
    if (norm.empty()) {
        outInfo.errorTR = "Köprü adresi boş";
        outInfo.errorEN = "No device paired";
        return false;
    }

    HttpResponse resp = HttpClient::get(norm + "/ping");
    if (!resp.ok()) {
        outInfo.errorTR = (resp.statusCode == 0)
            ? ("Köprüye bağlanılamadı: " + resp.errorStr)
            : ("Köprü HTTP " + std::to_string(resp.statusCode));
        outInfo.errorEN = (resp.statusCode == 0)
            ? ("Could not reach Bridge: " + resp.errorStr)
            : ("Bridge HTTP " + std::to_string(resp.statusCode));
        return false;
    }

    outInfo.url = norm;
    if (!parseInfoJson(resp.body.c_str(), "", outInfo)) {
        outInfo.errorTR = "Geçersiz Köprü yanıtı";
        outInfo.errorEN = "Unexpected response";
        return false;
    }
    outInfo.url = norm;
    return true;
}

inline BridgeTranslateResult translateImage(const std::string& baseUrl,
                                            const uint8_t* jpegData,
                                            size_t jpegLen,
                                            const std::string& dstLang,
                                            const char* modeStr,
                                            bool resetStream = false,
                                            uint8_t hintFlags = 0) {
    BridgeTranslateResult res;
    std::string norm = normalizeBaseUrl(baseUrl);
    if (norm.empty() || !jpegData || jpegLen == 0) {
        res.errorMsgTR = "Köprü adresi veya görüntü eksik";
        res.errorMsgEN = "No device paired";
        return res;
    }

    std::string lang = dstLang.empty() ? "tr" : dstLang;
    for (char& c : lang) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

    const char* mode = (modeStr && *modeStr) ? modeStr : "normal";
    std::string url = norm + "/translate?dst=" + lang + "&mode=" + mode;
    if (resetStream) url += "&reset=1";
    if (hintFlags & FLAG_ADVANCE) url += "&advance=1";
    if (hintFlags & FLAG_SCENE_HINT) url += "&scene=1";
    if (hintFlags & FLAG_INSTANT_SUB) url += "&instant=1";
    HttpResponse resp = HttpClient::postRaw(
        url,
        reinterpret_cast<const char*>(jpegData),
        jpegLen,
        {"Content-Type: image/jpeg"});

    if (!resp.ok()) {
        res.linkLost = true;
        if (resp.statusCode == 0) {
            res.unreachable = true;
            res.errorMsgTR = "Köprü bağlantısı yok (" + shortHostLabel(norm) + ") — PC/Tel uygulamasını aç";
            res.errorMsgEN = "Bridge unreachable (" + shortHostLabel(norm) + ") — open the PC / Phone app";
        } else {
            res.errorMsgTR = "Köprü Hatası: HTTP " + std::to_string(resp.statusCode);
            res.errorMsgEN = "Bridge: HTTP " + std::to_string(resp.statusCode);
        }
        return res;
    }

    cJSON* root = cJSON_Parse(resp.body.c_str());
    if (!root) {
        res.errorMsgTR = "Köprü yanıtı çözümlenemedi";
        res.errorMsgEN = "Bridge: Unexpected response";
        return res;
    }

    cJSON* jOk = cJSON_GetObjectItem(root, "ok");
    if (jOk && cJSON_IsBool(jOk) && !cJSON_IsTrue(jOk)) {
        cJSON* jErr = cJSON_GetObjectItem(root, "error");
        std::string e = (jErr && cJSON_IsString(jErr) && jErr->valuestring) ? jErr->valuestring : "Unknown error";
        res.errorMsgTR = "Köprü: " + e;
        res.errorMsgEN = "Bridge: " + e;
        cJSON_Delete(root);
        return res;
    }

    cJSON* jOcrMs = cJSON_GetObjectItem(root, "ocr_ms");
    if (jOcrMs && cJSON_IsNumber(jOcrMs) && jOcrMs->valueint >= 0) res.ocrMs = static_cast<unsigned>(jOcrMs->valueint);
    cJSON* jTrMs = cJSON_GetObjectItem(root, "tr_ms");
    if (jTrMs && cJSON_IsNumber(jTrMs) && jTrMs->valueint >= 0) res.trMs = static_cast<unsigned>(jTrMs->valueint);

    cJSON* jSame = cJSON_GetObjectItem(root, "same_text");
    if (jSame && cJSON_IsTrue(jSame)) {
        res.sameText = true;
        res.success  = true;
        cJSON_Delete(root);
        return res;
    }

    cJSON* jNoText = cJSON_GetObjectItem(root, "no_text");
    if (jNoText && cJSON_IsTrue(jNoText)) {
        res.noText = true;
        res.errorMsgTR = "Köprü: Ekranda metin bulunamadı";
        res.errorMsgEN = "Bridge: No text found on screen";
        cJSON_Delete(root);
        return res;
    }

    cJSON* boxes = cJSON_GetObjectItem(root, "boxes");
    if (cJSON_IsArray(boxes)) {
        const int cnt = cJSON_GetArraySize(boxes);
        res.words.reserve(static_cast<size_t>(cnt));
        res.translatedLines.reserve(static_cast<size_t>(cnt));
        for (int i = 0; i < cnt; ++i) {
            cJSON* b = cJSON_GetArrayItem(boxes, i);
            if (!cJSON_IsObject(b)) continue;
            cJSON* jSrc = cJSON_GetObjectItem(b, "src");
            cJSON* jTr  = cJSON_GetObjectItem(b, "tr");
            cJSON* jX   = cJSON_GetObjectItem(b, "x");
            cJSON* jY   = cJSON_GetObjectItem(b, "y");
            cJSON* jW   = cJSON_GetObjectItem(b, "w");
            cJSON* jH   = cJSON_GetObjectItem(b, "h");
            cJSON* jLn  = cJSON_GetObjectItem(b, "lines");
            cJSON* jBg  = cJSON_GetObjectItem(b, "bg");
            cJSON* jFg  = cJSON_GetObjectItem(b, "fg");
            cJSON* jSty = cJSON_GetObjectItem(b, "style");
            std::string src = (jSrc && cJSON_IsString(jSrc) && jSrc->valuestring) ? jSrc->valuestring : "";
            std::string tr  = (jTr  && cJSON_IsString(jTr)  && jTr->valuestring)  ? jTr->valuestring  : src;
            if (tr.empty()) continue;

            OcrWord w;
            w.text = src.empty() ? tr : src;
            w.x = (jX && cJSON_IsNumber(jX)) ? std::clamp(static_cast<float>(jX->valuedouble), 0.0f, 0.98f) : 0.05f;
            w.y = (jY && cJSON_IsNumber(jY)) ? std::clamp(static_cast<float>(jY->valuedouble), 0.0f, 0.98f) : 0.70f;
            w.w = (jW && cJSON_IsNumber(jW)) ? std::clamp(static_cast<float>(jW->valuedouble), 0.02f, 1.0f - w.x) : 0.90f;
            w.h = (jH && cJSON_IsNumber(jH)) ? std::clamp(static_cast<float>(jH->valuedouble), 0.02f, 1.0f - w.y) : 0.12f;
            w.lineCount = (jLn && cJSON_IsNumber(jLn) && jLn->valueint >= 1)
                ? std::clamp(jLn->valueint, 1, 16) : 1;
            if (jBg && cJSON_IsNumber(jBg) && jFg && cJSON_IsNumber(jFg)) {
                w.hasAutoColor = true;
                w.bgRgb        = static_cast<uint32_t>(jBg->valuedouble) & 0xFFFFFFu;
                w.fgRgb        = static_cast<uint32_t>(jFg->valuedouble) & 0xFFFFFFu;
                w.boxStyle     = (jSty && cJSON_IsNumber(jSty)) ? static_cast<uint8_t>(std::clamp(jSty->valueint, 0, 2)) : 1;
            } else if (jSty && cJSON_IsNumber(jSty)) {
                w.boxStyle     = static_cast<uint8_t>(std::clamp(jSty->valueint, 0, 2));
            }
            res.fullSourceText += w.text + "\n";
            res.words.push_back(std::move(w));
            res.translatedLines.push_back(std::move(tr));
        }
    }
    cJSON_Delete(root);

    if (res.words.empty()) {
        res.noText = true;
        res.errorMsgTR = "Köprü: Ekranda metin bulunamadı";
        res.errorMsgEN = "Bridge: No text found on screen";
        return res;
    }

    res.success = true;
    return res;
}

// ─── Bridge Protocol V2: Kalıcı Ham TCP İkili Akış (Sıfır HTTP / Sıfır JSON / ~15-30ms daha hızlı!) ─
class PersistentTcpStream {
    int         m_sock = -1;
    std::string m_host;
    uint16_t    m_port = 0;
    bool        m_timedOut = false;
    int         m_timeouts = 0; // üst üste zaman aşımı

    static bool parseHostAndTcpPort(const std::string& baseUrl, std::string& outHost, uint16_t& outPort) {
        std::string s = normalizeBaseUrl(baseUrl);
        if (s.empty()) return false;
        size_t p = s.find("://");
        if (p != std::string::npos) s.erase(0, p + 3);
        size_t sl = s.find('/');
        if (sl != std::string::npos) s.resize(sl);
        size_t col = s.find(':');
        outHost = (col == std::string::npos) ? s : s.substr(0, col);
        uint16_t httpPort = DEFAULT_HTTP_PORT;
        if (col != std::string::npos) {
            int parsed = std::atoi(s.c_str() + col + 1);
            if (parsed > 0 && parsed <= 65533) httpPort = static_cast<uint16_t>(parsed);
        }
        outPort = static_cast<uint16_t>(httpPort + 2); // 8765 -> 8767
        return !outHost.empty();
    }

    // Karşı taraf 4 sn boyunca hiç veri kabul etmezse vazgeç (yoksa "bağlanıyor" ekranında sonsuza dek kalınır)
    bool sendAll(int fd, const uint8_t* data, size_t len) {
        size_t sent = 0;
        u64 lastProgressNs = armTicksToNs(armGetSystemTick());
        while (sent < len && !HttpClient::isCancelled()) {
            if (armTicksToNs(armGetSystemTick()) - lastProgressNs > 4'000'000'000ULL) { m_timedOut = true; return false; }
            struct pollfd pfd{fd, POLLOUT, 0};
            int pr = poll(&pfd, 1, 200);
            if (pr < 0) return false;
            if (pr == 0) continue;
            ssize_t n = send(fd, data + sent, len - sent, 0);
            if (n <= 0) return false;
            sent += static_cast<size_t>(n);
            lastProgressNs = armTicksToNs(armGetSystemTick());
        }
        return sent == len;
    }

    bool recvAll(int fd, uint8_t* buf, size_t len, int timeoutMs = 9000) {
        size_t got = 0;
        const u64 endNs = armTicksToNs(armGetSystemTick()) + static_cast<u64>(timeoutMs) * 1'000'000ULL;
        while (got < len && !HttpClient::isCancelled()) {
            const u64 nowNs = armTicksToNs(armGetSystemTick());
            if (nowNs >= endNs) { m_timedOut = true; return false; }
            int waitMs = std::min(150, static_cast<int>((endNs - nowNs) / 1'000'000ULL) + 1);
            struct pollfd pfd{fd, POLLIN, 0};
            int pr = poll(&pfd, 1, waitMs);
            if (pr < 0) return false;
            if (pr == 0) continue;
            ssize_t n = recv(fd, buf + got, len - got, 0);
            if (n <= 0) return false;
            got += static_cast<size_t>(n);
        }
        return got == len;
    }

    static inline uint16_t rdU16(const uint8_t* p) {
        return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
    }

    bool ensureConnected(const std::string& host, uint16_t port) {
        if (m_sock >= 0 && m_host == host && m_port == port) return true;
        closeConn();

        struct in_addr addr{};
        if (inet_aton(host.c_str(), &addr) == 0) return false;

        int fd = socket(AF_INET, SOCK_STREAM, 0);
        if (fd < 0) return false;

        int yes = 1;
        setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &yes, sizeof(yes));
        setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, &yes, sizeof(yes));

        // 1.5 sn non-blocking bağlantı (yanlış IP'de asla 30 sn donmaz!)
        int flags = fcntl(fd, F_GETFL, 0);
        if (flags >= 0) fcntl(fd, F_SETFL, flags | O_NONBLOCK);

        struct sockaddr_in sa{};
        sa.sin_family = AF_INET;
        sa.sin_port   = htons(port);
        sa.sin_addr   = addr;

        int rc = connect(fd, reinterpret_cast<struct sockaddr*>(&sa), sizeof(sa));
        if (rc < 0) {
            if (errno != EINPROGRESS) {
                close(fd);
                return false;
            }
            const u64 endNs = armTicksToNs(armGetSystemTick()) + 1'500'000'000ULL;
            bool connected = false;
            while (!HttpClient::isCancelled() && armTicksToNs(armGetSystemTick()) < endNs) {
                struct pollfd pfd{fd, POLLOUT, 0};
                int pr = poll(&pfd, 1, 100);
                if (pr > 0) {
                    int soErr = 0;
                    socklen_t slen = sizeof(soErr);
                    if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &soErr, &slen) == 0 && soErr == 0) {
                        connected = true;
                    }
                    break;
                } else if (pr < 0) {
                    break;
                }
            }
            if (!connected) {
                close(fd);
                return false;
            }
        }
        if (flags >= 0) fcntl(fd, F_SETFL, flags);
        m_sock = fd;
        m_host = host;
        m_port = port;
        return true;
    }

public:
    ~PersistentTcpStream() { closeConn(); }

    int  consecutiveTimeouts() const { return m_timeouts; }
    void clearTimeouts() { m_timeouts = 0; }

    void closeConn() {
        if (m_sock >= 0) {
            close(m_sock);
            m_sock = -1;
        }
        m_host.clear();
        m_port = 0;
    }

    // Dönen bool: TCP V2 protokolü ile iletişim kurulduysa true; sunucu V2 desteklemiyorsa false (HTTP yedeğine düş!)
    bool sendFrame(const std::string& baseUrl,
                   const uint8_t* jpegData,
                   size_t jpegLen,
                   const std::string& dstLang,
                   uint8_t flags,
                   BridgeTranslateResult& outRes,
                   bool hasRoi = false,
                   float rx = 0.0f, float ry = 0.0f, float rw = 1.0f, float rh = 1.0f) {
        outRes = {};
        if (!jpegData || jpegLen == 0 || jpegLen > 4u * 1024u * 1024u) return false;

        std::string host;
        uint16_t port = 0;
        if (!parseHostAndTcpPort(baseUrl, host, port)) return false;

        const bool useRoi = hasRoi && (rx > 0.002f || ry > 0.002f || rw < 0.995f || rh < 0.995f);
        const uint8_t sendFlags = useRoi ? static_cast<uint8_t>(flags | FLAG_CROP_ROI) : flags;

        auto lost = [&](const char* tr, const char* en) {
            closeConn();
            outRes = {};
            outRes.linkLost   = true;
            outRes.errorMsgTR = tr;
            outRes.errorMsgEN = en;
            return true;
        };

        for (int attempt = 0; attempt < 2 && !HttpClient::isCancelled(); ++attempt) {
            const bool reused = (m_sock >= 0 && m_host == host && m_port == port);
            if (!ensureConnected(host, port)) return false;
            // Yeni bağlantı = sunucu ekranımızda ne olduğunu bilmiyor -> tam durum iste
            const uint8_t frameFlags = (!reused && (sendFlags & FLAG_STREAM))
                ? static_cast<uint8_t>(sendFlags | FLAG_RESET) : sendFlags;

            uint8_t hdr[21] = {'T', 'X', 'B', '2', frameFlags, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
            std::string lang = dstLang.empty() ? "tr" : dstLang;
            for (size_t i = 0; i < 4 && i < lang.size(); ++i) {
                hdr[5 + i] = static_cast<uint8_t>(std::tolower(static_cast<unsigned char>(lang[i])));
            }
            const uint32_t jl = static_cast<uint32_t>(jpegLen);
            hdr[9]  = static_cast<uint8_t>(jl & 0xFFu);
            hdr[10] = static_cast<uint8_t>((jl >> 8) & 0xFFu);
            hdr[11] = static_cast<uint8_t>((jl >> 16) & 0xFFu);
            hdr[12] = static_cast<uint8_t>((jl >> 24) & 0xFFu);

            size_t hdrLen = 13;
            if (useRoi) {
                auto enc16 = [](float v) -> uint16_t {
                    float c = std::clamp(v, 0.0f, 1.0f);
                    return static_cast<uint16_t>(c * 65535.0f + 0.5f);
                };
                const uint16_t rx16 = enc16(rx), ry16 = enc16(ry), rw16 = enc16(rw), rh16 = enc16(rh);
                hdr[13] = static_cast<uint8_t>(rx16 & 0xFFu); hdr[14] = static_cast<uint8_t>(rx16 >> 8);
                hdr[15] = static_cast<uint8_t>(ry16 & 0xFFu); hdr[16] = static_cast<uint8_t>(ry16 >> 8);
                hdr[17] = static_cast<uint8_t>(rw16 & 0xFFu); hdr[18] = static_cast<uint8_t>(rw16 >> 8);
                hdr[19] = static_cast<uint8_t>(rh16 & 0xFFu); hdr[20] = static_cast<uint8_t>(rh16 >> 8);
                hdrLen = 21;
            }

            // Yalnızca boştayken kapanmış eski bağlantıda bir kez yeniden dene. Zaman aşımında aynı (artık eski)
            // kareyi tekrar yollama: sunucuyu ikinci kez meşgul eder, sonraki döngü zaten taze kare çeker.
            uint8_t rhdr[11];
            m_timedOut = false;
            if (!sendAll(m_sock, hdr, hdrLen) || !sendAll(m_sock, jpegData, jpegLen) ||
                !recvAll(m_sock, rhdr, sizeof(rhdr))) {
                if (m_timedOut) ++m_timeouts;
                if (m_timedOut) return lost("Köprü yanıt vermedi (zaman aşımı)", "Bridge did not answer (timeout)");
                closeConn();
                if (reused) continue;
                return false;
            }
            if (rhdr[0] != 'T' || rhdr[1] != 'X' || rhdr[2] != 'R' || rhdr[3] != '2') {
                closeConn();
                return false;
            }

            m_timeouts = 0;
            const uint8_t  status = rhdr[4];
            outRes.ocrMs = rdU16(rhdr + 5);
            outRes.trMs  = rdU16(rhdr + 7);
            const uint16_t count = rdU16(rhdr + 9);

            if (status == 0) { // STATUS_SAME
                outRes.sameText = true;
                outRes.success  = true;
                return true;
            }
            if (status == 2) { // STATUS_CLEAR
                outRes.noText     = true;
                outRes.errorMsgTR = "Köprü: Ekranda metin bulunamadı";
                outRes.errorMsgEN = "Bridge: No text found on screen";
                return true;
            }
            if (status == 3) { // STATUS_ERROR
                std::string err(count, '\0');
                if (count > 0 && !recvAll(m_sock, reinterpret_cast<uint8_t*>(err.data()), count)) {
                    return lost("Köprü yanıtı yarım kaldı", "Bridge response was cut off");
                }
                outRes.errorMsgTR = "Köprü: " + err;
                outRes.errorMsgEN = "Bridge: " + err;
                return true;
            }
            if (status == 1) { // STATUS_BOXES
                outRes.words.reserve(count);
                outRes.translatedLines.reserve(count);
                for (uint16_t i = 0; i < count; ++i) {
                    uint8_t bmeta[20];
                    if (!recvAll(m_sock, bmeta, sizeof(bmeta))) {
                        return lost("Köprü yanıtı yarım kaldı", "Bridge response was cut off");
                    }
                    OcrWord w;
                    w.x = std::clamp(static_cast<float>(rdU16(bmeta + 0)) / 65535.0f, 0.0f, 0.98f);
                    w.y = std::clamp(static_cast<float>(rdU16(bmeta + 2)) / 65535.0f, 0.0f, 0.98f);
                    w.w = std::clamp(static_cast<float>(rdU16(bmeta + 4)) / 65535.0f, 0.02f, 1.0f - w.x);
                    w.h = std::clamp(static_cast<float>(rdU16(bmeta + 6)) / 65535.0f, 0.02f, 1.0f - w.y);
                    w.lineCount    = std::clamp(static_cast<int>(bmeta[8]), 1, 16);
                    w.boxStyle     = bmeta[9];
                    w.hasAutoColor = (w.boxStyle == 1);
                    w.bgRgb = (static_cast<uint32_t>(bmeta[10]) << 16) | (static_cast<uint32_t>(bmeta[11]) << 8) | bmeta[12];
                    w.fgRgb = (static_cast<uint32_t>(bmeta[13]) << 16) | (static_cast<uint32_t>(bmeta[14]) << 8) | bmeta[15];
                    const uint16_t srcLen = rdU16(bmeta + 16);
                    const uint16_t trLen  = rdU16(bmeta + 18);

                    std::string src(srcLen, '\0');
                    std::string tr(trLen, '\0');
                    if (srcLen > 0 && !recvAll(m_sock, reinterpret_cast<uint8_t*>(src.data()), srcLen)) {
                        return lost("Köprü yanıtı yarım kaldı", "Bridge response was cut off");
                    }
                    if (trLen > 0 && !recvAll(m_sock, reinterpret_cast<uint8_t*>(tr.data()), trLen)) {
                        return lost("Köprü yanıtı yarım kaldı", "Bridge response was cut off");
                    }
                    if (tr.empty()) continue;
                    w.text = src.empty() ? tr : src;
                    outRes.fullSourceText += w.text + "\n";
                    outRes.words.push_back(std::move(w));
                    outRes.translatedLines.push_back(std::move(tr));
                }
                if (outRes.words.empty()) {
                    outRes.noText = true;
                } else {
                    outRes.success = true;
                }
                return true;
            }
            return lost("Köprü yanıtı yarım kaldı", "Bridge response was cut off");
        }
        return false;
    }
};

} // namespace BridgeClient
