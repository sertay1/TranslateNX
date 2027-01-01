#pragma once
#include <switch.h>
#include <cstdio>
#include <cstdarg>
#include <cstring>
#include <ctime>
#include <mutex>
#include <malloc.h>
#include <sys/stat.h>

extern "C" {
extern char* fake_heap_start;
extern char* fake_heap_end;
}

namespace DebugLog {

inline std::mutex g_mutex;
inline u64        g_bootTick = 0;

inline constexpr const char* kLogDir     = "sdmc:/config/translate";
inline constexpr const char* kLogPath    = "sdmc:/config/translate/debug.log";
inline constexpr const char* kOldLogPath = "sdmc:/config/translate/debug.old.log";
inline constexpr size_t      kMaxLogSize = 64 * 1024; // 64 KB otomatik rotasyon sınırı

// Her satırda SD aç/yaz/kapat canlı modda gecikme yaratıyordu -> satırlar RAM'de birikir;
// tampon dolunca, 5 sn geçince veya hata/başlat/durdur satırında dosyaya yazılır.
inline char   g_buf[4096];
inline size_t g_bufLen      = 0;
inline u64    g_lastFlushMs = 0;

inline void flushLocked() {
    if (g_bufLen == 0) return;
    struct stat st{};
    if (stat(kLogPath, &st) == 0 && static_cast<size_t>(st.st_size) >= kMaxLogSize) {
        std::remove(kOldLogPath);
        std::rename(kLogPath, kOldLogPath);
    }
    FILE* f = std::fopen(kLogPath, "a");
    if (!f) {
        mkdir("sdmc:/config", 0777);
        mkdir(kLogDir, 0777);
        f = std::fopen(kLogPath, "a");
    }
    if (f) {
        std::fwrite(g_buf, 1, g_bufLen, f);
        std::fclose(f);
    }
    g_bufLen = 0;
}

inline void flush() {
    std::lock_guard<std::mutex> lk(g_mutex);
    flushLocked();
}

inline void getRamKB(u64& outFreeKB, u64& outTotalKB) {
    u64 totalB = (fake_heap_end > fake_heap_start)
        ? static_cast<u64>(fake_heap_end - fake_heap_start)
        : 0;
    if (totalB == 0) {
        svcGetInfo(&totalB, InfoType_TotalMemorySize, CUR_PROCESS_HANDLE, 0);
    }
    struct mallinfo mi = mallinfo();
    u64 usedB = (mi.uordblks > 0) ? static_cast<u64>(mi.uordblks) : 0;
    u64 freeB = (totalB > usedB) ? (totalB - usedB) : 0;
    outFreeKB  = freeB / 1024ULL;
    outTotalKB = totalB / 1024ULL;
}

inline void log(const char* tag, const char* fmt, ...) __attribute__((format(printf, 2, 3)));

inline void log(const char* tag, const char* fmt, ...) {
    std::lock_guard<std::mutex> lk(g_mutex);
    const u64 nowTick = armGetSystemTick();
    if (g_bootTick == 0) g_bootTick = nowTick;
    const u64 upMs = armTicksToNs(nowTick - g_bootTick) / 1'000'000ULL;

    u64 freeKB = 0, totalKB = 0;
    getRamKB(freeKB, totalKB);

    std::time_t now = std::time(nullptr);
    std::tm tmBuf{};
    localtime_r(&now, &tmBuf);

    char msg[340];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(msg, sizeof(msg), fmt, args);
    va_end(args);

    char line[480];
    int len = std::snprintf(
        line, sizeof(line),
        "[%04d-%02d-%02d %02d:%02d:%02d +%llu.%03llus] [RAM:%llu/%lluKB] [%s] %s\n",
        tmBuf.tm_year + 1900, tmBuf.tm_mon + 1, tmBuf.tm_mday,
        tmBuf.tm_hour, tmBuf.tm_min, tmBuf.tm_sec,
        static_cast<unsigned long long>(upMs / 1000ULL),
        static_cast<unsigned long long>(upMs % 1000ULL),
        static_cast<unsigned long long>(freeKB),
        static_cast<unsigned long long>(totalKB),
        tag ? tag : "LOG",
        msg);
    if (len <= 0) return;
    if (static_cast<size_t>(len) >= sizeof(line)) len = static_cast<int>(sizeof(line) - 1);

    if (g_bufLen + static_cast<size_t>(len) > sizeof(g_buf)) flushLocked();
    std::memcpy(g_buf + g_bufLen, line, static_cast<size_t>(len));
    g_bufLen += static_cast<size_t>(len);

    const bool urgent = tag && (std::strcmp(tag, "ERR") == 0 || std::strcmp(tag, "WORK") == 0 || std::strcmp(tag, "RAM") == 0);
    if (urgent || upMs - g_lastFlushMs >= 5000) {
        flushLocked();
        g_lastFlushMs = upMs;
    }
}

} // namespace DebugLog
