#pragma once
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <cstdint>
#include <string>
#include <vector>
#include <utility>

// Exception-free (nothrow) malloc/realloc tamponu — OOM'da abort/2168-0001 yapmaz!
struct NothrowTextBuffer {
    char*  buf  = nullptr;
    size_t len  = 0;
    size_t cap  = 0;
    bool   oom  = false;

    NothrowTextBuffer() = default;
    ~NothrowTextBuffer() { clear(); }

    NothrowTextBuffer(const NothrowTextBuffer&) = delete;
    NothrowTextBuffer& operator=(const NothrowTextBuffer&) = delete;

    NothrowTextBuffer(NothrowTextBuffer&& o) noexcept
        : buf(o.buf), len(o.len), cap(o.cap), oom(o.oom) {
        o.buf = nullptr; o.len = 0; o.cap = 0; o.oom = false;
    }

    NothrowTextBuffer& operator=(NothrowTextBuffer&& o) noexcept {
        if (this != &o) {
            clear();
            buf = o.buf; len = o.len; cap = o.cap; oom = o.oom;
            o.buf = nullptr; o.len = 0; o.cap = 0; o.oom = false;
        }
        return *this;
    }

    void clear() {
        if (buf) { std::free(buf); buf = nullptr; }
        len = 0;
        cap = 0;
        oom = false;
    }

    void resetKeepCap() {
        len = 0;
        oom = false;
        if (buf) buf[0] = '\0';
    }

    bool append(const char* src, size_t n, size_t maxBytes = 640 * 1024) {
        if (n == 0) return true;
        if (len + n > maxBytes) {
            oom = true;
            return false;
        }
        if (len + n + 1 > cap) {
            // 64 KB'lık adımlarla büyüt (std::string gibi 2x katlayıp 2MB OOM yapma!)
            size_t step = 64 * 1024;
            size_t needed = len + n + 1;
            size_t newCap = (needed < 4096) ? 4096 : ((needed + step - 1) / step) * step;
            if (newCap > maxBytes + 1) newCap = maxBytes + 1;
            char* nb = static_cast<char*>(std::realloc(buf, newCap));
            if (!nb) {
                oom = true;
                return false;
            }
            buf = nb;
            cap = newCap;
        }
        std::memcpy(buf + len, src, n);
        len += n;
        buf[len] = '\0';
        return true;
    }

    const char* c_str() const { return buf ? buf : ""; }
    const char* data()  const { return buf ? buf : ""; }
    size_t      size()  const { return len; }
    bool        empty() const { return len == 0; }
};

struct HttpResponse {
    long              statusCode = 0;
    NothrowTextBuffer body;
    std::string       errorStr;
    bool              ok() const { return statusCode >= 200 && statusCode < 300; }
};

namespace HttpClient {
    // İlk çağrıda curl_global_init yapar (uygulama başında bir kez çağır)
    void init();
    void cleanup();

    // Canlı mod durdurulduğunda aktif HTTP isteklerini anında iptal eder
    void setCancelFlag(std::atomic<bool>* flag);
    bool isCancelled();

    // Tam ekran (1280x720) geçişinden önce boşta duran curl/TLS belleklerini temizler
    void releaseIdleMemory();

    // İlk çeviri gecikmesini sıfırlamak için DNS önbelleğini arka planda önceden ısıtır
    void preResolveHost(const std::string& domain);

    // 0 API kotası harcamadan TCP+TLS el sıkışmasını önceden açıp bağlantı havuzunda sıcak tutar
    void preWarmHost(const std::string& domain);

    // Senkron POST (ham pointer — ekstra std::string kopyası olmadan)
    HttpResponse postRaw(const std::string& url,
                         const char* data,
                         size_t dataLen,
                         const std::vector<std::string>& headers = {});

    // Sıfır ekstra RAM kopyalı akışlı Base64 JSON POST (Google Vision için ~400 KB RAM tasarrufu!)
    HttpResponse postBase64JsonStream(const std::string& url,
                                      const char* prefix,
                                      const uint8_t* rawBytes,
                                      size_t rawLen,
                                      const char* suffix,
                                      const std::vector<std::string>& headers = {});

    // Senkron POST — body: JSON string vb.
    HttpResponse post(const std::string& url,
                      const std::string& body,
                      const std::vector<std::string>& headers = {});

    // Senkron GET
    HttpResponse get(const std::string& url,
                     const std::vector<std::string>& headers = {});

    // Multipart form POST (OCR.space için)
    HttpResponse postMultipart(const std::string& url,
                               const uint8_t* fileData,
                               size_t fileSize,
                               const std::string& fieldName,
                               const std::string& filename,
                               const std::vector<std::pair<std::string,std::string>>& extraFields = {},
                               const std::vector<std::string>& headers = {});

    // Doğrudan dosyaya akışlı indirme (GitHub Release ZIP vb. — sıfır RAM şişmesi + yönlendirme DNS desteği)
    bool downloadToFile(const std::string& url,
                        const std::string& destPath,
                        std::atomic<int>* progressPct,
                        std::string& outErr,
                        const std::vector<std::string>& headers = {});
}
