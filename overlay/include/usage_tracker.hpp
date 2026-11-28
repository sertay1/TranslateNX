#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <mutex>
#include <string>
#include <sys/stat.h>

struct UsageSnapshot {
    static constexpr int64_t VISION_MONTHLY_LIMIT  = 1000;   // Google Vision ücretsiz: 1.000 istek / ay
    static constexpr int64_t OCRSPACE_DAILY_LIMIT  = 500;    // OCR.space ücretsiz: 500 istek / gün
    static constexpr int64_t GOOGLE_MONTHLY_CHARS  = 500000; // Google Translate ücretsiz: 500K kar. / ay
    static constexpr int64_t MYMEMORY_DAILY_CHARS  = 5000;   // MyMemory ücretsiz: ~5.000 kar. / gün
    static constexpr int64_t DEEPL_DEFAULT_LIMIT   = 500000; // DeepL Free: 500K kar. / ay (sunucudan güncellenir)

    std::string day;
    std::string month;

    int64_t visionReq     = 0;
    int64_t ocrSpaceReq   = 0;
    int64_t googleChars   = 0;
    int64_t myMemoryChars = 0;

    int64_t deeplUsed     = 0;
    int64_t deeplLimit    = DEEPL_DEFAULT_LIMIT;
    bool    deeplLive     = false; // true = DeepL /v2/usage sunucusundan canlı çekildi

    std::string visionKeyHash;
    std::string ocrSpaceKeyHash;
    std::string googleKeyHash;
    std::string deeplKeyHash;
};

namespace UsageTracker {

inline std::string hashApiKey(const std::string& key) {
    if (key.empty()) return {};
    uint64_t h = 14695981039346656037ULL;
    for (unsigned char c : key) {
        h ^= c;
        h *= 1099511628211ULL;
    }
    char buf[20];
    std::snprintf(buf, sizeof(buf), "%016llx", static_cast<unsigned long long>(h));
    return std::string(buf);
}

inline std::mutex& mutex() {
    static std::mutex m;
    return m;
}

inline UsageSnapshot& cache() {
    static UsageSnapshot snap;
    return snap;
}

inline bool& loadedFlag() {
    static bool loaded = false;
    return loaded;
}

inline void currentDateStrings(std::string& outDay, std::string& outMonth) {
    std::time_t now = std::time(nullptr);
    std::tm tmBuf{};
    std::tm* t = localtime_r(&now, &tmBuf);
    char dBuf[32] = "2026-01-01";
    char mBuf[32] = "2026-01";
    if (t) {
        std::snprintf(dBuf, sizeof(dBuf), "%04d-%02d-%02d", t->tm_year + 1900, t->tm_mon + 1, t->tm_mday);
        std::snprintf(mBuf, sizeof(mBuf), "%04d-%02d", t->tm_year + 1900, t->tm_mon + 1);
    }
    outDay   = dBuf;
    outMonth = mBuf;
}

inline void saveLocked(const UsageSnapshot& s) {
    mkdir("sdmc:/config", 0777);
    mkdir("sdmc:/config/translate", 0777);
    static constexpr const char* kPath = "sdmc:/config/translate/usage.ini";
    static constexpr const char* kTmp  = "sdmc:/config/translate/usage.ini.tmp";
    static constexpr const char* kBak  = "sdmc:/config/translate/usage.ini.bak";
    FILE* f = std::fopen(kTmp, "w");
    if (!f) return;
    bool ok = true;
    ok = ok && (std::fprintf(f, "day=%s\n", s.day.c_str()) > 0);
    ok = ok && (std::fprintf(f, "month=%s\n", s.month.c_str()) > 0);
    ok = ok && (std::fprintf(f, "vision_req=%lld\n", static_cast<long long>(s.visionReq)) > 0);
    ok = ok && (std::fprintf(f, "ocrspace_req=%lld\n", static_cast<long long>(s.ocrSpaceReq)) > 0);
    ok = ok && (std::fprintf(f, "google_chars=%lld\n", static_cast<long long>(s.googleChars)) > 0);
    ok = ok && (std::fprintf(f, "mymemory_chars=%lld\n", static_cast<long long>(s.myMemoryChars)) > 0);
    ok = ok && (std::fprintf(f, "deepl_used=%lld\n", static_cast<long long>(s.deeplUsed)) > 0);
    ok = ok && (std::fprintf(f, "deepl_limit=%lld\n", static_cast<long long>(s.deeplLimit)) > 0);
    ok = ok && (std::fprintf(f, "vision_key_hash=%s\n", s.visionKeyHash.c_str()) > 0);
    ok = ok && (std::fprintf(f, "ocrspace_key_hash=%s\n", s.ocrSpaceKeyHash.c_str()) > 0);
    ok = ok && (std::fprintf(f, "google_key_hash=%s\n", s.googleKeyHash.c_str()) > 0);
    ok = ok && (std::fprintf(f, "deepl_key_hash=%s\n", s.deeplKeyHash.c_str()) > 0);
    if (std::fclose(f) != 0) ok = false;
    if (!ok) {
        std::remove(kTmp);
        return;
    }
    struct stat st{};
    const bool hadOld = (stat(kPath, &st) == 0);
    if (hadOld) {
        std::remove(kBak);
        if (std::rename(kPath, kBak) != 0) { std::remove(kTmp); return; }
    }
    if (std::rename(kTmp, kPath) != 0) {
        std::remove(kTmp);
        if (hadOld) std::rename(kBak, kPath);
    } else if (hadOld) {
        std::remove(kBak);
    }
}

inline void ensureLoadedLocked() {
    std::string today, thisMonth;
    currentDateStrings(today, thisMonth);

    UsageSnapshot& s = cache();
    if (!loadedFlag()) {
        loadedFlag() = true;
        s = UsageSnapshot{};
        s.day = today;
        s.month = thisMonth;

        FILE* f = std::fopen("sdmc:/config/translate/usage.ini", "r");
        if (f) {
            char line[128];
            while (std::fgets(line, sizeof(line), f)) {
                char* eq = std::strchr(line, '=');
                if (!eq) continue;
                *eq = '\0';
                char* val = eq + 1;
                size_t vl = std::strlen(val);
                while (vl > 0 && (val[vl - 1] == '\n' || val[vl - 1] == '\r' || val[vl - 1] == ' ')) {
                    val[--vl] = '\0';
                }
                if (std::strcmp(line, "day") == 0)            s.day = val;
                else if (std::strcmp(line, "month") == 0)     s.month = val;
                else if (std::strcmp(line, "vision_req") == 0)     s.visionReq     = std::max<int64_t>(0, std::strtoll(val, nullptr, 10));
                else if (std::strcmp(line, "ocrspace_req") == 0)   s.ocrSpaceReq   = std::max<int64_t>(0, std::strtoll(val, nullptr, 10));
                else if (std::strcmp(line, "google_chars") == 0)   s.googleChars   = std::max<int64_t>(0, std::strtoll(val, nullptr, 10));
                else if (std::strcmp(line, "mymemory_chars") == 0) s.myMemoryChars = std::max<int64_t>(0, std::strtoll(val, nullptr, 10));
                else if (std::strcmp(line, "deepl_used") == 0)     s.deeplUsed     = std::max<int64_t>(0, std::strtoll(val, nullptr, 10));
                else if (std::strcmp(line, "deepl_limit") == 0) {
                    int64_t lim = std::strtoll(val, nullptr, 10);
                    if (lim > 0) s.deeplLimit = lim;
                }
                else if (std::strcmp(line, "vision_key_hash") == 0)   s.visionKeyHash   = val;
                else if (std::strcmp(line, "ocrspace_key_hash") == 0) s.ocrSpaceKeyHash = val;
                else if (std::strcmp(line, "google_key_hash") == 0)   s.googleKeyHash   = val;
                else if (std::strcmp(line, "deepl_key_hash") == 0)    s.deeplKeyHash    = val;
            }
            std::fclose(f);
        }
    }

    // Gün veya ay değiştiyse ilgili kotaları otomatik sıfırla
    bool changed = false;
    if (s.day != today) {
        s.day = today;
        s.ocrSpaceReq   = 0;
        s.myMemoryChars = 0;
        changed = true;
    }
    if (s.month != thisMonth) {
        s.month = thisMonth;
        s.visionReq   = 0;
        s.googleChars = 0;
        changed = true;
    }
    if (changed) saveLocked(s);
}

inline UsageSnapshot getSnapshot() {
    std::lock_guard<std::mutex> lk(mutex());
    ensureLoadedLocked();
    return cache();
}

// API anahtarı değiştiyse yalnızca o servisin yerel sayacını otomatik sıfırla
inline void syncApiKeys(const std::string& ocrKey,
                        const std::string& visionKey,
                        const std::string& googleKey,
                        const std::string& deeplKey) {
    std::lock_guard<std::mutex> lk(mutex());
    ensureLoadedLocked();
    UsageSnapshot& s = cache();
    bool changed = false;

    auto syncOne = [&](std::string& storedHash, const std::string& rawKey, int64_t& counter, bool* liveFlag) {
        std::string nh = hashApiKey(rawKey);
        if (storedHash != nh) {
            if (!storedHash.empty()) {
                counter = 0;
                if (liveFlag) *liveFlag = false;
            }
            storedHash = std::move(nh);
            changed = true;
        }
    };

    syncOne(s.ocrSpaceKeyHash, ocrKey,    s.ocrSpaceReq, nullptr);
    syncOne(s.visionKeyHash,   visionKey, s.visionReq,   nullptr);
    syncOne(s.googleKeyHash,   googleKey, s.googleChars, nullptr);
    syncOne(s.deeplKeyHash,    deeplKey,  s.deeplUsed,   &s.deeplLive);

    if (changed) saveLocked(s);
}

inline void addVisionRequest(int64_t n = 1) {
    if (n <= 0) return;
    std::lock_guard<std::mutex> lk(mutex());
    ensureLoadedLocked();
    cache().visionReq += n;
    saveLocked(cache());
}

inline void addOcrSpaceRequest(int64_t n = 1) {
    if (n <= 0) return;
    std::lock_guard<std::mutex> lk(mutex());
    ensureLoadedLocked();
    cache().ocrSpaceReq += n;
    saveLocked(cache());
}

inline void addGoogleChars(int64_t chars) {
    if (chars <= 0) return;
    std::lock_guard<std::mutex> lk(mutex());
    ensureLoadedLocked();
    cache().googleChars += chars;
    saveLocked(cache());
}

inline void addMyMemoryChars(int64_t chars) {
    if (chars <= 0) return;
    std::lock_guard<std::mutex> lk(mutex());
    ensureLoadedLocked();
    cache().myMemoryChars += chars;
    saveLocked(cache());
}

inline void markMyMemoryExhausted() {
    std::lock_guard<std::mutex> lk(mutex());
    ensureLoadedLocked();
    cache().myMemoryChars = std::max(cache().myMemoryChars, UsageSnapshot::MYMEMORY_DAILY_CHARS);
    saveLocked(cache());
}

inline void markVisionExhausted() {
    std::lock_guard<std::mutex> lk(mutex());
    ensureLoadedLocked();
    cache().visionReq = std::max(cache().visionReq, UsageSnapshot::VISION_MONTHLY_LIMIT);
    saveLocked(cache());
}

inline void markOcrSpaceExhausted() {
    std::lock_guard<std::mutex> lk(mutex());
    ensureLoadedLocked();
    cache().ocrSpaceReq = std::max(cache().ocrSpaceReq, UsageSnapshot::OCRSPACE_DAILY_LIMIT);
    saveLocked(cache());
}

inline void markGoogleExhausted() {
    std::lock_guard<std::mutex> lk(mutex());
    ensureLoadedLocked();
    cache().googleChars = std::max(cache().googleChars, UsageSnapshot::GOOGLE_MONTHLY_CHARS);
    saveLocked(cache());
}

inline void markDeepLExhausted() {
    std::lock_guard<std::mutex> lk(mutex());
    ensureLoadedLocked();
    cache().deeplUsed = std::max(cache().deeplUsed, cache().deeplLimit);
    saveLocked(cache());
}

inline void addDeepLChars(int64_t chars) {
    if (chars <= 0) return;
    std::lock_guard<std::mutex> lk(mutex());
    ensureLoadedLocked();
    cache().deeplUsed += chars;
    saveLocked(cache());
}

inline void setDeepLServerUsage(int64_t used, int64_t limit) {
    std::lock_guard<std::mutex> lk(mutex());
    ensureLoadedLocked();
    cache().deeplUsed  = std::max<int64_t>(0, used);
    if (limit > 0) cache().deeplLimit = limit;
    cache().deeplLive  = true;
    saveLocked(cache());
}

inline void resetLocalCounters() {
    std::lock_guard<std::mutex> lk(mutex());
    ensureLoadedLocked();
    cache().visionReq     = 0;
    cache().ocrSpaceReq   = 0;
    cache().googleChars   = 0;
    cache().myMemoryChars = 0;
    if (!cache().deeplLive) {
        cache().deeplUsed = 0;
    }
    saveLocked(cache());
}

inline std::string formatCompact(int64_t n) {
    if (n < 0) n = 0;
    char buf[32];
    if (n >= 1000000) {
        std::snprintf(buf, sizeof(buf), "%.1fM", static_cast<double>(n) / 1000000.0);
    } else if (n >= 10000) {
        std::snprintf(buf, sizeof(buf), "%.0fK", static_cast<double>(n) / 1000.0);
    } else if (n >= 1000) {
        std::snprintf(buf, sizeof(buf), "%.1fK", static_cast<double>(n) / 1000.0);
    } else {
        std::snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(n));
    }
    return std::string(buf);
}

} // namespace UsageTracker
