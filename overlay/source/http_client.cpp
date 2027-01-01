#include "http_client.hpp"
#include "debug_log.hpp"
#include "ca_certs.hpp"
#include "version.hpp"
#include <curl/curl.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <sys/stat.h>
#include <switch.h>

#include <cJSON.h>
#include <map>
#include <mutex>

static std::map<std::string, std::string> g_dnsCache;
static std::mutex g_dnsMutex;
static u64 g_dnsFailUntilNs = 0;

static std::string hostFromUrl(const std::string& url) {
    size_t start = url.find("://");
    if (start == std::string::npos) return {};
    start += 3;
    size_t end = url.find('/', start);
    std::string host = url.substr(start, (end == std::string::npos ? url.size() : end) - start);
    size_t colon = host.find(':');
    return (colon == std::string::npos) ? host : host.substr(0, colon);
}

// Önbellekteki IP artık yanıt vermiyorsa unut -> sonraki istek yeniden çözsün
static void forgetDns(const std::string& host) {
    std::lock_guard<std::mutex> lock(g_dnsMutex);
    g_dnsCache.erase(host);
}
static std::atomic<std::atomic<bool>*> g_cancelFlag{nullptr};

static bool checkCancelled() {
    auto* f = g_cancelFlag.load(std::memory_order_acquire);
    return f && f->load(std::memory_order_acquire);
}

static int xferInfoCancelCallback(void*, curl_off_t, curl_off_t, curl_off_t, curl_off_t) {
    return checkCancelled() ? 1 : 0;
}

static void sleepInterruptibleMs(u64 ms) {
    for (u64 elapsed = 0; elapsed < ms && !checkCancelled(); elapsed += 50) {
        svcSleepThread(50'000'000ULL);
    }
}

static std::string safeUrlForLog(const std::string& url) {
    size_t q = url.find('?');
    return (q != std::string::npos) ? url.substr(0, q) : url;
}

// ─── TLS sertifika doğrulaması (varsayılan: AÇIK) ─────────────────────────
static constexpr const char* kCaDir     = "sdmc:/config/translate/ca";
static constexpr const char* kUserCa    = "sdmc:/config/translate/cacert.pem";
static constexpr const char* kIniPath   = "sdmc:/config/translate/config.ini";
static std::atomic<bool>     g_tlsVerify{true};
static std::atomic<bool>     g_caDirReady{false}; // klasör boş/eksikse curl her bağlantıyı reddeder -> CAPATH verme

// config.ini'de "tls_verify=off" yalnızca bilinçli bir kaçış yoludur; güncelleme indirmelerinde yok sayılır.
static bool readTlsVerifySetting() {
    FILE* f = std::fopen(kIniPath, "r");
    if (!f) return true;
    char line[512];
    bool verify = true;
    while (std::fgets(line, sizeof(line), f)) {
        if (std::strncmp(line, "tls_verify", 10) != 0) continue;
        const char* eq = std::strchr(line, '=');
        if (!eq) continue;
        ++eq;
        while (*eq == ' ' || *eq == '\t') ++eq;
        verify = !(std::strncmp(eq, "off", 3) == 0 || *eq == '0' || std::strncmp(eq, "false", 5) == 0);
    }
    std::fclose(f);
    return verify;
}

// Gömülü kök sertifikaları SD karta yazar (eksik veya boyutu farklı olanları yeniler)
static void ensureCaDirectory() {
    mkdir("sdmc:/config", 0777);
    mkdir("sdmc:/config/translate", 0777);
    mkdir(kCaDir, 0777);
    int ready = 0;
    for (const auto& ca : kEmbeddedCaCerts) {
        const std::string path = std::string(kCaDir) + "/" + ca.file;
        const size_t len = std::strlen(ca.pem);
        struct stat st{};
        if (stat(path.c_str(), &st) == 0 && static_cast<size_t>(st.st_size) == len) {
            ++ready;
            continue;
        }
        FILE* f = std::fopen(path.c_str(), "wb");
        if (!f) continue;
        const bool ok = std::fwrite(ca.pem, 1, len, f) == len;
        std::fclose(f);
        if (ok) ++ready;
        else std::remove(path.c_str());
    }
    g_caDirReady.store(ready > 0, std::memory_order_release);
}

static void applyTlsPolicy(CURL* curl, bool forceVerify = false) {
    if (!forceVerify && !g_tlsVerify.load(std::memory_order_acquire)) {
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);
        return;
    }
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    if (g_caDirReady.load(std::memory_order_acquire)) curl_easy_setopt(curl, CURLOPT_CAPATH, kCaDir);
    struct stat st{};
    if (stat(kUserCa, &st) == 0 && st.st_size > 0) {
        curl_easy_setopt(curl, CURLOPT_CAINFO, kUserCa);
    }
}

static std::string describeCurlError(CURLcode res) {
    if (res == CURLE_PEER_FAILED_VERIFICATION) {
        return "Sertifika dogrulanamadi - konsol saatini kontrol edin / certificate check failed - check console clock";
    }
    return curl_easy_strerror(res);
}

// ─── Yardımcı: nothrow libcurl veri callback (OOM'da abort/2168-0001 olmaz!) ─
static size_t writeCallback(char* ptr, size_t size, size_t nmemb, void* userdata) {
    auto* buf = static_cast<NothrowTextBuffer*>(userdata);
    const size_t bytes = size * nmemb;
    if (!buf->append(ptr, bytes)) {
        return 0; // RAM yetersiz veya sınır aşıldı -> transferi güvenle iptal et
    }
    return bytes;
}

// ─── Dinamik DNS Çözümleyici (Google DNS JSON API üzerinden) ──────────────
static std::string resolveDomainToIp(const std::string& domain) {
    {
        std::lock_guard<std::mutex> lock(g_dnsMutex);
        auto it = g_dnsCache.find(domain);
        if (it != g_dnsCache.end()) {
            return it->second;
        }
        // Yakın zamanda başarısız olduysa her istekte yeniden bekleme -> doğrudan sistem çözücüsüne düş
        if (g_dnsFailUntilNs > armTicksToNs(armGetSystemTick())) return "";
    }

    // Sertifikadaki ad ile eşleşmesi için IP yerine dns.google adıyla bağlan
    std::string url = "https://dns.google/resolve?name=" + domain + "&type=A";
    NothrowTextBuffer responseBody;

    CURLcode res = CURLE_FAILED_INIT;
    curl_slist* dnsResolve = curl_slist_append(nullptr, "dns.google:443:8.8.8.8,8.8.4.4");
    for (int retry = 0; retry < 2 && !checkCancelled(); retry++) {
        responseBody.resetKeepCap();
        CURL* curl = curl_easy_init();
        if (!curl) break;

        curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, writeCallback);
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, &responseBody);
        curl_easy_setopt(curl, CURLOPT_RESOLVE, dnsResolve);
        curl_easy_setopt(curl, CURLOPT_TIMEOUT, 5L);
        curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 3L);
        applyTlsPolicy(curl);
        curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, xferInfoCancelCallback);
        curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);

        res = curl_easy_perform(curl);
        curl_easy_cleanup(curl);

        if ((res == CURLE_OK && !responseBody.empty()) || checkCancelled()) {
            break;
        }

        sleepInterruptibleMs(200);
    }
    curl_slist_free_all(dnsResolve);

    if (res != CURLE_OK || responseBody.empty()) {
        if (!checkCancelled()) {
            DebugLog::log("DNS", "%s cozulemedi: %s", domain.c_str(), describeCurlError(res).c_str());
            std::lock_guard<std::mutex> lock(g_dnsMutex);
            g_dnsFailUntilNs = armTicksToNs(armGetSystemTick()) + 60'000'000'000ULL;
        }
        return "";
    }

    std::string foundIp;
    cJSON* root = cJSON_Parse(responseBody.c_str());
    if (root) {
        cJSON* answer = cJSON_GetObjectItem(root, "Answer");
        if (cJSON_IsArray(answer)) {
            int count = cJSON_GetArraySize(answer);
            for (int i = 0; i < count; i++) {
                cJSON* item = cJSON_GetArrayItem(answer, i);
                cJSON* type = cJSON_GetObjectItem(item, "type");
                cJSON* data = cJSON_GetObjectItem(item, "data");
                if (type && type->valueint == 1 && data && cJSON_IsString(data)) {
                    foundIp = data->valuestring;
                    break;
                }
            }
        }
        cJSON_Delete(root);
    }

    if (!foundIp.empty()) {
        std::lock_guard<std::mutex> lock(g_dnsMutex);
        g_dnsCache[domain] = foundIp;
    }

    return foundIp;
}

// ─── Ortak curl handle yapılandırması ─────────────────────────────────────
static void configureCurl(CURL* curl, const std::string& url,
                          const std::vector<std::string>& headers,
                          NothrowTextBuffer& responseBody,
                          curl_slist*& headerList,
                          curl_slist*& resolveList) {
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, writeCallback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &responseBody);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 15L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 6L);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    // 10 MB modda (>= 700 KB boş heap) OCR + Çeviri için 2 eşzamanlı sıcak TLS bağlantısı (-300~700ms!);
    // dar bellekte (6 MB Klasik Liste) otomatik 1 bağlantıya düşer (0 OOM riski).
    u64 freeKB = 0, totalKB = 0;
    DebugLog::getRamKB(freeKB, totalKB);
    curl_easy_setopt(curl, CURLOPT_MAXCONNECTS, (freeKB == 0 || freeKB >= 700) ? 2L : 1L);
    curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, "gzip"); // 8x daha küçük sıkıştırılmış JSON yanıtı!
    curl_easy_setopt(curl, CURLOPT_TCP_NODELAY, 1L);       // Nagle gecikmesini kapat (-50~150ms)
    curl_easy_setopt(curl, CURLOPT_TCP_KEEPALIVE, 1L);     // TLS oturumlarını canlı tut
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, xferInfoCancelCallback);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);

    applyTlsPolicy(curl);

    std::string domain;
    size_t start = url.find("://");
    if (start != std::string::npos) {
        start += 3;
        size_t end = url.find('/', start);
        if (end == std::string::npos) end = url.length();
        domain = url.substr(start, end - start);
    }

    // Yerel LAN IP adreslerinde (örn. 192.168.1.25:8765) Google DNS (8.8.8.8) çağırma -> 0ms DNS + internetsiz çalışma!
    auto isIpv4HostPort = [](const std::string& h) -> bool {
        if (h.empty()) return false;
        size_t colon = h.find(':');
        std::string host = (colon == std::string::npos) ? h : h.substr(0, colon);
        if (host.empty()) return false;
        int dots = 0;
        for (char c : host) {
            if (c == '.') dots++;
            else if (c < '0' || c > '9') return false;
        }
        return dots == 3;
    };

    const bool isLanIpv4 = isIpv4HostPort(domain);
    if (isLanIpv4) {
        // Yerel LAN köprüsünde yanlış IP / güvenlik duvarı varsa 30 sn donmadan 3 sn'de dön
        curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 3L);
        curl_easy_setopt(curl, CURLOPT_TIMEOUT, 9L);
    }
    if (!domain.empty() && !isLanIpv4) {
        std::string ip = resolveDomainToIp(domain);
        if (!ip.empty()) {
            std::string resolveStr = domain + ":443:" + ip;
            resolveList = curl_slist_append(resolveList, resolveStr.c_str());
            curl_easy_setopt(curl, CURLOPT_RESOLVE, resolveList);
        }
    }

    // Tüm POST/MIME isteklerinde libcurl'ün 100-continue (+1000ms) beklemesini kapat
    headerList = curl_slist_append(headerList, "Expect:");
    for (const auto& h : headers) {
        headerList = curl_slist_append(headerList, h.c_str());
    }
    if (headerList) {
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headerList);
    }
}

// Yeniden denemenin TEK yeri burasıdır: yalnızca bağlantı kopması/kurulamamasında bir kez.
// Zaman aşımında yeniden DENENMEZ (15 sn'lik beklemeyi ikiye katlar ve OCR kotasını iki kez harcar).
static bool isRetryableCurl(CURLcode res) {
    return res == CURLE_GOT_NOTHING || res == CURLE_RECV_ERROR || res == CURLE_SEND_ERROR ||
           res == CURLE_COULDNT_CONNECT || res == CURLE_COULDNT_RESOLVE_HOST || res == CURLE_SSL_CONNECT_ERROR;
}

template <typename Rewind>
static CURLcode performWithRetry(CURL* curl, const std::string& url, NothrowTextBuffer& body, Rewind rewind) {
    CURLcode res = CURLE_ABORTED_BY_CALLBACK;
    for (int attempt = 0; attempt < 2 && !checkCancelled(); ++attempt) {
        if (attempt > 0) curl_easy_setopt(curl, CURLOPT_FRESH_CONNECT, 1L); // bayat keep-alive yerine yeni bağlantı
        rewind();
        body.resetKeepCap();
        res = curl_easy_perform(curl);
        if (res == CURLE_OK || body.oom || checkCancelled()) break;
        if (res == CURLE_COULDNT_CONNECT || res == CURLE_OPERATION_TIMEDOUT) forgetDns(hostFromUrl(url));
        if (!isRetryableCurl(res)) break;
        if (attempt == 0) sleepInterruptibleMs(100);
    }
    return res;
}

static CURL* g_curl = nullptr;
static std::mutex g_curlMutex;

static CURL* ensureCurlLocked() {
    if (!g_curl) {
        g_curl = curl_easy_init();
    }
    return g_curl;
}

static void finalizeHttpResponse(CURL* curl, CURLcode res, const char* method,
                                 const std::string& url, HttpResponse& resp) {
    if (res == CURLE_OK) {
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &resp.statusCode);
        if (resp.statusCode != 200) {
            DebugLog::log("HTTP", "%s %s -> HTTP %ld (rx=%zuB)",
                          method, safeUrlForLog(url).c_str(), resp.statusCode, resp.body.size());
        }
    } else if (resp.body.oom) {
        resp.body.clear();
        resp.errorStr = "Yanit cok buyuk / RAM yetersiz";
        DebugLog::log("HTTP", "%s %s -> OOM (yanit tamponu doldu)", method, safeUrlForLog(url).c_str());
    } else {
        resp.errorStr = describeCurlError(res);
        if (!checkCancelled()) {
            DebugLog::log("HTTP", "%s %s -> curl err %d (%s)",
                          method, safeUrlForLog(url).c_str(), static_cast<int>(res), resp.errorStr.c_str());
        }
    }
}

namespace HttpClient {

void init() {
    // libnx varsayılanı bu iş için ayrılan belleği 2256 KB yapar; overlay'in 10 MB'ında çok büyük.
    // Aynı anda en çok birkaç bağlantı var: 488 KB yeter (gönderme penceresi 128 KB, bir kare 100-300 KB).
    static constexpr SocketInitConfig kSockets = {
        .tcp_tx_buf_size     = 32 * 1024,
        .tcp_rx_buf_size     = 32 * 1024,
        .tcp_tx_buf_max_size = 128 * 1024,
        .tcp_rx_buf_max_size = 64 * 1024,
        .udp_tx_buf_size     = 0x2400,
        .udp_rx_buf_size     = 0xA500,
        .sb_efficiency       = 2,
        .num_bsd_sessions    = 3,
        .bsd_service_type    = BsdServiceType_User,
    };
    if (R_FAILED(socketInitialize(&kSockets))) socketInitializeDefault();
    ensureCaDirectory();
    g_tlsVerify.store(readTlsVerifySetting(), std::memory_order_release);
    curl_global_init(CURL_GLOBAL_ALL);
    std::lock_guard<std::mutex> lk(g_curlMutex);
    g_curl = curl_easy_init();
}

void cleanup() {
    g_cancelFlag.store(nullptr, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lk(g_curlMutex);
        if (g_curl) {
            curl_easy_cleanup(g_curl);
            g_curl = nullptr;
        }
    }
    curl_global_cleanup();
    socketExit();
}

void releaseIdleMemory() {
    std::unique_lock<std::mutex> lk(g_curlMutex, std::try_to_lock);
    if (!lk.owns_lock()) return;
    if (g_curl) {
        curl_easy_cleanup(g_curl);
        g_curl = nullptr;
    }
}

void preResolveHost(const std::string& domain) {
    if (!domain.empty() && !checkCancelled()) {
        resolveDomainToIp(domain);
    }
}

void preWarmHost(const std::string& domain) {
    if (domain.empty() || checkCancelled()) return;
    u64 freeKB = 0, totalKB = 0;
    DebugLog::getRamKB(freeKB, totalKB);
    if (freeKB > 0 && freeKB < 700) return; // Dar bellekte ekstra TLS yuvası ayırma

    std::lock_guard<std::mutex> lk(g_curlMutex);
    CURL* curl = ensureCurlLocked();
    if (!curl) return;
    curl_easy_reset(curl);

    NothrowTextBuffer discard;
    curl_slist* headerList = nullptr;
    curl_slist* resolveList = nullptr;
    const std::string url = "https://" + domain + "/";
    configureCurl(curl, url, {}, discard, headerList, resolveList);
    curl_easy_setopt(curl, CURLOPT_NOBODY, 1L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 4L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 3L);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 0L);

    curl_easy_perform(curl);

    if (headerList) curl_slist_free_all(headerList);
    if (resolveList) curl_slist_free_all(resolveList);
}

void setCancelFlag(std::atomic<bool>* flag) {
    g_cancelFlag.store(flag, std::memory_order_release);
}

bool isCancelled() {
    return checkCancelled();
}

HttpResponse postRaw(const std::string& url,
                     const char* data,
                     size_t dataLen,
                     const std::vector<std::string>& headers) {
    HttpResponse resp;
    std::lock_guard<std::mutex> lk(g_curlMutex);
    CURL* curl = ensureCurlLocked();
    if (!curl) {
        resp.errorStr = "HTTP init failed (low RAM)";
        return resp;
    }
    curl_easy_reset(curl);

    curl_slist* headerList = nullptr;
    curl_slist* resolveList = nullptr;
    configureCurl(curl, url, headers, resp.body, headerList, resolveList);

    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, data);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(dataLen));

    CURLcode res = performWithRetry(curl, url, resp.body, [] {});

    finalizeHttpResponse(curl, res, "POST", url, resp);

    if (headerList) curl_slist_free_all(headerList);
    if (resolveList) curl_slist_free_all(resolveList);
    return resp;
}

struct Base64JsonStreamCtx {
    const char*    prefix = nullptr;
    size_t         prefixLen = 0;
    const uint8_t* raw = nullptr;
    size_t         rawLen = 0;
    size_t         b64Len = 0;
    const char*    suffix = nullptr;
    size_t         suffixLen = 0;
    size_t         totalLen = 0;
    size_t         pos = 0;
};

static size_t base64JsonReadCb(char* dst, size_t size, size_t nmemb, void* userdata) {
    if (checkCancelled()) return CURL_READFUNC_ABORT;
    auto* ctx = static_cast<Base64JsonStreamCtx*>(userdata);
    const size_t maxOut = size * nmemb;
    size_t written = 0;

    static constexpr char kB64[65] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

    while (written < maxOut && ctx->pos < ctx->totalLen) {
        if (ctx->pos < ctx->prefixLen) {
            size_t n = std::min(maxOut - written, ctx->prefixLen - ctx->pos);
            std::memcpy(dst + written, ctx->prefix + ctx->pos, n);
            written += n;
            ctx->pos += n;
        } else if (ctx->pos < ctx->prefixLen + ctx->b64Len) {
            size_t b64Off  = ctx->pos - ctx->prefixLen;
            size_t grp     = b64Off / 4;
            size_t inGrp   = b64Off % 4;
            size_t rawIdx  = grp * 3;
            uint32_t v = (static_cast<uint32_t>(ctx->raw[rawIdx]) << 16);
            if (rawIdx + 1 < ctx->rawLen) v |= (static_cast<uint32_t>(ctx->raw[rawIdx + 1]) << 8);
            if (rawIdx + 2 < ctx->rawLen) v |= static_cast<uint32_t>(ctx->raw[rawIdx + 2]);
            char q[4] = {
                kB64[(v >> 18) & 0x3F],
                kB64[(v >> 12) & 0x3F],
                (rawIdx + 1 < ctx->rawLen) ? kB64[(v >> 6) & 0x3F] : '=',
                (rawIdx + 2 < ctx->rawLen) ? kB64[v & 0x3F] : '='
            };
            size_t n = std::min(maxOut - written, static_cast<size_t>(4 - inGrp));
            std::memcpy(dst + written, q + inGrp, n);
            written += n;
            ctx->pos += n;
        } else {
            size_t sufOff = ctx->pos - (ctx->prefixLen + ctx->b64Len);
            size_t n = std::min(maxOut - written, ctx->suffixLen - sufOff);
            std::memcpy(dst + written, ctx->suffix + sufOff, n);
            written += n;
            ctx->pos += n;
        }
    }
    return written;
}

static int base64JsonSeekCb(void* userdata, curl_off_t offset, int origin) {
    auto* ctx = static_cast<Base64JsonStreamCtx*>(userdata);
    long long target = 0;
    if (origin == SEEK_SET)      target = offset;
    else if (origin == SEEK_CUR) target = static_cast<long long>(ctx->pos) + offset;
    else if (origin == SEEK_END) target = static_cast<long long>(ctx->totalLen) + offset;
    else return CURL_SEEKFUNC_FAIL;
    if (target < 0 || static_cast<size_t>(target) > ctx->totalLen) return CURL_SEEKFUNC_FAIL;
    ctx->pos = static_cast<size_t>(target);
    return CURL_SEEKFUNC_OK;
}

HttpResponse postBase64JsonStream(const std::string& url,
                                  const char* prefix,
                                  const uint8_t* rawBytes,
                                  size_t rawLen,
                                  const char* suffix,
                                  const std::vector<std::string>& headers) {
    HttpResponse resp;
    std::lock_guard<std::mutex> lk(g_curlMutex);
    CURL* curl = ensureCurlLocked();
    if (!curl) {
        resp.errorStr = "HTTP init failed (low RAM)";
        return resp;
    }
    curl_easy_reset(curl);

    Base64JsonStreamCtx ctx;
    ctx.prefix    = prefix ? prefix : "";
    ctx.prefixLen = std::strlen(ctx.prefix);
    ctx.raw       = rawBytes;
    ctx.rawLen    = rawLen;
    ctx.b64Len    = ((rawLen + 2) / 3) * 4;
    ctx.suffix    = suffix ? suffix : "";
    ctx.suffixLen = std::strlen(ctx.suffix);
    ctx.totalLen  = ctx.prefixLen + ctx.b64Len + ctx.suffixLen;
    ctx.pos       = 0;

    curl_slist* headerList = nullptr;
    curl_slist* resolveList = nullptr;
    configureCurl(curl, url, headers, resp.body, headerList, resolveList);

    curl_easy_setopt(curl, CURLOPT_POST, 1L);
    curl_easy_setopt(curl, CURLOPT_READFUNCTION, base64JsonReadCb);
    curl_easy_setopt(curl, CURLOPT_READDATA, &ctx);
    curl_easy_setopt(curl, CURLOPT_SEEKFUNCTION, base64JsonSeekCb);
    curl_easy_setopt(curl, CURLOPT_SEEKDATA, &ctx);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(ctx.totalLen));

    CURLcode res = performWithRetry(curl, url, resp.body, [&] { ctx.pos = 0; });

    finalizeHttpResponse(curl, res, "POST", url, resp);

    if (headerList) curl_slist_free_all(headerList);
    if (resolveList) curl_slist_free_all(resolveList);
    return resp;
}

HttpResponse post(const std::string& url,
                  const std::string& body,
                  const std::vector<std::string>& headers) {
    return postRaw(url, body.data(), body.size(), headers);
}

HttpResponse get(const std::string& url,
                 const std::vector<std::string>& headers) {
    HttpResponse resp;
    std::lock_guard<std::mutex> lk(g_curlMutex);
    CURL* curl = ensureCurlLocked();
    if (!curl) {
        resp.errorStr = "HTTP init failed (low RAM)";
        return resp;
    }
    curl_easy_reset(curl);

    curl_slist* headerList = nullptr;
    curl_slist* resolveList = nullptr;
    configureCurl(curl, url, headers, resp.body, headerList, resolveList);

    CURLcode res = performWithRetry(curl, url, resp.body, [] {});

    finalizeHttpResponse(curl, res, "GET", url, resp);

    if (headerList) curl_slist_free_all(headerList);
    if (resolveList) curl_slist_free_all(resolveList);
    return resp;
}

struct ZeroCopyMimeCtx {
    const uint8_t* data = nullptr;
    size_t         size = 0;
    size_t         pos  = 0;
};

static size_t mimeMemReadCb(char* buffer, size_t size, size_t nitems, void* arg) {
    if (checkCancelled()) return CURL_READFUNC_ABORT;
    auto* ctx = static_cast<ZeroCopyMimeCtx*>(arg);
    const size_t maxBytes = size * nitems;
    if (ctx->pos >= ctx->size) return 0;
    const size_t n = std::min(maxBytes, ctx->size - ctx->pos);
    std::memcpy(buffer, ctx->data + ctx->pos, n);
    ctx->pos += n;
    return n;
}

static int mimeMemSeekCb(void* arg, curl_off_t offset, int origin) {
    auto* ctx = static_cast<ZeroCopyMimeCtx*>(arg);
    long long target = 0;
    if (origin == SEEK_SET) target = offset;
    else if (origin == SEEK_CUR) target = static_cast<long long>(ctx->pos) + offset;
    else if (origin == SEEK_END) target = static_cast<long long>(ctx->size) + offset;
    else return CURL_SEEKFUNC_FAIL;
    if (target < 0 || static_cast<size_t>(target) > ctx->size) return CURL_SEEKFUNC_FAIL;
    ctx->pos = static_cast<size_t>(target);
    return CURL_SEEKFUNC_OK;
}

HttpResponse postMultipart(const std::string& url,
                           const uint8_t* fileData,
                           size_t fileSize,
                           const std::string& fieldName,
                           const std::string& filename,
                           const std::vector<std::pair<std::string,std::string>>& extraFields,
                           const std::vector<std::string>& headers) {
    HttpResponse resp;
    std::lock_guard<std::mutex> lk(g_curlMutex);
    CURL* curl = ensureCurlLocked();
    if (!curl) {
        resp.errorStr = "HTTP init failed (low RAM)";
        return resp;
    }
    curl_easy_reset(curl);

    curl_mime* form = curl_mime_init(curl);
    if (!form) {
        resp.errorStr = "MIME init failed (low RAM)";
        return resp;
    }

    ZeroCopyMimeCtx memCtx{fileData, fileSize, 0};

    curl_mimepart* part = curl_mime_addpart(form);
    curl_mime_name(part, fieldName.c_str());
    curl_mime_filename(part, filename.c_str());
    curl_mime_data_cb(part, static_cast<curl_off_t>(fileSize), mimeMemReadCb, mimeMemSeekCb, nullptr, &memCtx);
    curl_mime_type(part, "image/jpeg");

    for (const auto& [k, v] : extraFields) {
        curl_mimepart* ep = curl_mime_addpart(form);
        curl_mime_name(ep, k.c_str());
        curl_mime_data(ep, v.c_str(), CURL_ZERO_TERMINATED);
    }

    curl_slist* headerList = nullptr;
    curl_slist* resolveList = nullptr;
    configureCurl(curl, url, headers, resp.body, headerList, resolveList);

    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 20L);
    curl_easy_setopt(curl, CURLOPT_MIMEPOST, form);

    CURLcode res = performWithRetry(curl, url, resp.body, [&] { memCtx.pos = 0; });

    finalizeHttpResponse(curl, res, "POST", url, resp);

    if (headerList) curl_slist_free_all(headerList);
    if (resolveList) curl_slist_free_all(resolveList);
    curl_mime_free(form);
    return resp;
}

struct FileDownloadCtx {
    FILE*             fp = nullptr;
    std::atomic<int>* progressPct = nullptr;
    bool              writeError = false;
};

static size_t fileWriteCallback(char* ptr, size_t size, size_t nmemb, void* userdata) {
    auto* ctx = static_cast<FileDownloadCtx*>(userdata);
    const size_t bytes = size * nmemb;
    if (!ctx || !ctx->fp) return 0;
    size_t written = std::fwrite(ptr, 1, bytes, ctx->fp);
    if (written != bytes) {
        ctx->writeError = true;
        return 0;
    }
    return written;
}

static int fileXferInfoCallback(void* userdata, curl_off_t dltotal, curl_off_t dlnow, curl_off_t, curl_off_t) {
    if (checkCancelled()) return 1;
    auto* ctx = static_cast<FileDownloadCtx*>(userdata);
    if (ctx && ctx->progressPct && dltotal > 0) {
        int pct = static_cast<int>((dlnow * 100) / dltotal);
        if (pct < 0) pct = 0;
        if (pct > 100) pct = 100;
        ctx->progressPct->store(pct, std::memory_order_release);
    }
    return 0;
}

bool downloadToFile(const std::string& url,
                    const std::string& destPath,
                    std::atomic<int>* progressPct,
                    std::string& outErr,
                    const std::vector<std::string>& headers) {
    outErr.clear();
    if (progressPct) progressPct->store(0, std::memory_order_release);

    std::lock_guard<std::mutex> lk(g_curlMutex);
    CURL* curl = ensureCurlLocked();
    if (!curl) {
        outErr = "HTTP init failed (low RAM)";
        return false;
    }

    std::string curUrl = url;
    for (int hop = 0; hop < 6 && !checkCancelled(); ++hop) {
        curl_easy_reset(curl);

        FILE* fp = std::fopen(destPath.c_str(), "wb");
        if (!fp) {
            outErr = "Dosya açılamadı: " + destPath;
            return false;
        }

        FileDownloadCtx ctx;
        ctx.fp = fp;
        ctx.progressPct = progressPct;

        curl_slist* headerList = nullptr;
        curl_slist* resolveList = nullptr;

        curl_easy_setopt(curl, CURLOPT_URL, curUrl.c_str());
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, fileWriteCallback);
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, &ctx);
        curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, fileXferInfoCallback);
        curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &ctx);
        curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
        curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 0L); // Yönlendirmeyi DNS çözümleyerek elle takip et!
        curl_easy_setopt(curl, CURLOPT_TIMEOUT, 120L);
        curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 15L);
        curl_easy_setopt(curl, CURLOPT_MAXCONNECTS, 1L);
        curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
        applyTlsPolicy(curl, true); // çalıştırılabilir dosya iniyor: doğrulama hiçbir ayarla kapatılamaz
        curl_easy_setopt(curl, CURLOPT_USERAGENT, TNX_USER_AGENT);

        std::string domain;
        size_t start = curUrl.find("://");
        if (start != std::string::npos) {
            start += 3;
            size_t end = curUrl.find('/', start);
            if (end == std::string::npos) end = curUrl.length();
            domain = curUrl.substr(start, end - start);
            size_t colon = domain.find(':');
            if (colon != std::string::npos) domain = domain.substr(0, colon);
        }
        if (!domain.empty()) {
            std::string ip = resolveDomainToIp(domain);
            if (!ip.empty()) {
                std::string resolveStr = domain + ":443:" + ip;
                resolveList = curl_slist_append(resolveList, resolveStr.c_str());
                curl_easy_setopt(curl, CURLOPT_RESOLVE, resolveList);
            }
        }

        for (const auto& h : headers) {
            headerList = curl_slist_append(headerList, h.c_str());
        }
        if (headerList) {
            curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headerList);
        }

        CURLcode res = curl_easy_perform(curl);
        long statusCode = 0;
        char* redirectUrl = nullptr;
        if (res == CURLE_OK) {
            curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &statusCode);
            curl_easy_getinfo(curl, CURLINFO_REDIRECT_URL, &redirectUrl);
        }

        std::fclose(fp);
        if (headerList) curl_slist_free_all(headerList);
        if (resolveList) curl_slist_free_all(resolveList);

        if (checkCancelled()) {
            std::remove(destPath.c_str());
            outErr = "İptal edildi";
            return false;
        }
        if (res != CURLE_OK) {
            std::remove(destPath.c_str());
            outErr = ctx.writeError ? "SD kart yazma hatası" : describeCurlError(res);
            return false;
        }
        if ((statusCode == 301 || statusCode == 302 || statusCode == 303 ||
             statusCode == 307 || statusCode == 308) && redirectUrl && *redirectUrl) {
            curUrl = redirectUrl;
            std::remove(destPath.c_str());
            continue;
        }
        if (statusCode >= 200 && statusCode < 300) {
            if (progressPct) progressPct->store(100, std::memory_order_release);
            return true;
        }

        std::remove(destPath.c_str());
        outErr = "HTTP " + std::to_string(statusCode);
        return false;
    }

    std::remove(destPath.c_str());
    outErr = "Çok fazla yönlendirme";
    return false;
}

} // namespace HttpClient
