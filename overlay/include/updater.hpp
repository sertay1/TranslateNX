#pragma once
#include "http_client.hpp"
#include "version.hpp"
#include <cJSON.h>
#include <switch.h>
#include <minizip/unzip.h>
#include <sys/stat.h>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace Updater {

static constexpr const char* CURRENT_VERSION = TNX_VERSION;
static constexpr const char* GITHUB_LATEST_API = "https://api.github.com/repos/sertay1/TranslateNX/releases/latest";
static constexpr const char* TEMP_ZIP_PATH = "sdmc:/config/translate/update.zip";

struct ReleaseInfo {
    bool        ok = false;
    bool        hasUpdate = false;
    bool        isOlderRelease = false; // GitHub'daki son sürüm cihazdakinden eskiyse downgrade'i engelle
    std::string latestVersion;   // örn. "2.1.0"
    std::string releaseNotes;
    std::string zipUrl;
    std::string ovlUrl;
    std::string nroUrl;
    std::string zipSha256;       // GitHub'ın yayımladığı dosya özeti ("sha256:..."); yoksa boş
    std::string ovlSha256;
    std::string nroSha256;
    std::string errorMsgTR;
    std::string errorMsgEN;
};

struct InstallResult {
    bool        ok = false;
    bool        updatedOvl = false;
    bool        updatedNro = false;
    std::string errorMsgTR;
    std::string errorMsgEN;
};

inline std::string stripLeadingV(const std::string& s) {
    size_t i = 0;
    while (i < s.size() && (s[i] == 'v' || s[i] == 'V' || s[i] == ' ')) ++i;
    return s.substr(i);
}

inline void parseSemver(const std::string& ver, int& maj, int& min, int& pat) {
    maj = min = pat = 0;
    std::string s = stripLeadingV(ver);
    std::sscanf(s.c_str(), "%d.%d.%d", &maj, &min, &pat);
}

inline bool isNewerVersion(const std::string& latest, const std::string& current) {
    int a1, a2, a3, b1, b2, b3;
    parseSemver(latest, a1, a2, a3);
    parseSemver(current, b1, b2, b3);
    if (a1 != b1) return a1 > b1;
    if (a2 != b2) return a2 > b2;
    return a3 > b3;
}

inline bool endsWithCaseInsensitive(const std::string& str, const std::string& suffix) {
    if (str.size() < suffix.size()) return false;
    size_t off = str.size() - suffix.size();
    for (size_t i = 0; i < suffix.size(); ++i) {
        char a = str[off + i];
        char b = suffix[i];
        if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = static_cast<char>(b - 'A' + 'a');
        if (a != b) return false;
    }
    return true;
}

inline void ensureParentDirs(const std::string& fullPath) {
    // "sdmc:/a/b/c.ovl" -> "sdmc:/a", "sdmc:/a/b"
    size_t pos = fullPath.find(":/");
    if (pos == std::string::npos) pos = 0;
    else pos += 2;
    while ((pos = fullPath.find('/', pos)) != std::string::npos) {
        std::string dir = fullPath.substr(0, pos);
        if (!dir.empty()) mkdir(dir.c_str(), 0777);
        ++pos;
    }
}

inline bool fileExists(const std::string& path) {
    struct stat st{};
    return stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}

// Bozuk/HTML/yarım inmiş güncelleme dosyalarının çalışan .ovl/.nro üzerine yazılmasını engelle
inline bool validateSwitchBinary(const std::string& path, bool requireUltrTail) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    if (std::fseek(f, 0, SEEK_END) != 0) { std::fclose(f); return false; }
    long sz = std::ftell(f);
    if (sz < 16384) { std::fclose(f); return false; }
    char magic[4] = {0};
    if (std::fseek(f, 0x10, SEEK_SET) != 0 || std::fread(magic, 1, 4, f) != 4 ||
        std::memcmp(magic, "NRO0", 4) != 0) {
        std::fclose(f);
        return false;
    }
    if (requireUltrTail) {
        char tail[4] = {0};
        if (std::fseek(f, sz - 4, SEEK_SET) != 0 || std::fread(tail, 1, 4, f) != 4 ||
            std::memcmp(tail, "ULTR", 4) != 0) {
            std::fclose(f);
            return false;
        }
    }
    std::fclose(f);
    return true;
}

// Eski dosyayı silmeden önce .bak olarak yedekle; rename başarısızsa eski sürümü geri al!
inline bool replaceFileAtomic(const std::string& tmpPath, const std::string& destPath) {
    const std::string bakPath = destPath + ".bak";
    const bool hadOld = fileExists(destPath);
    if (hadOld) {
        std::remove(bakPath.c_str());
        if (std::rename(destPath.c_str(), bakPath.c_str()) != 0) {
            std::remove(tmpPath.c_str());
            return false;
        }
    }
    if (std::rename(tmpPath.c_str(), destPath.c_str()) != 0) {
        std::remove(tmpPath.c_str());
        if (hadOld) std::rename(bakPath.c_str(), destPath.c_str());
        return false;
    }
    if (hadOld) std::remove(bakPath.c_str());
    return true;
}

// İnen dosyanın SHA-256 özetini GitHub'ın bildirdiği özetle karşılaştırır (özet yoksa geçer: TLS zaten zorunlu)
inline bool matchesSha256(const std::string& path, const std::string& expectedHex) {
    if (expectedHex.empty()) return true;
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    Sha256Context ctx;
    sha256ContextCreate(&ctx);
    char buf[8192];
    size_t n = 0;
    while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) sha256ContextUpdate(&ctx, buf, n);
    const bool readOk = std::ferror(f) == 0;
    std::fclose(f);
    u8 hash[SHA256_HASH_SIZE];
    sha256ContextGetHash(&ctx, hash);
    char hex[SHA256_HASH_SIZE * 2 + 1];
    for (size_t i = 0; i < SHA256_HASH_SIZE; ++i) std::snprintf(hex + i * 2, 3, "%02x", hash[i]);
    return readOk && expectedHex == hex;
}

// Aynı sürümde PC uygulamasının ZIP'i de durabilir (TranslateNX_PC_x.y.z.zip); Switch onu indirmemeli
inline bool isCompanionZip(std::string name) {
    for (char& c : name) c = (char)std::tolower((unsigned char)c);
    return name.find("_pc") != std::string::npos || name.find("windows") != std::string::npos ||
           name.find("android") != std::string::npos;
}

inline ReleaseInfo checkLatestRelease() {
    ReleaseInfo info;
    auto resp = HttpClient::get(GITHUB_LATEST_API, {
        "User-Agent: " TNX_USER_AGENT,
        "Accept: application/vnd.github+json"
    });
    if (!resp.ok()) {
        if (resp.statusCode == 404) {
            info.errorMsgTR = "GitHub'da henüz yayınlanmış sürüm (Release) bulunamadı.";
            info.errorMsgEN = "No GitHub release yet";
        } else if (resp.statusCode == 403) {
            info.errorMsgTR = "GitHub API istek limiti doldu, biraz sonra tekrar dene.";
            info.errorMsgEN = "GitHub: Request limit exceeded — try again later";
        } else if (resp.statusCode == 0) {
            info.errorMsgTR = "GitHub'a bağlanılamadı: " + resp.errorStr;
            info.errorMsgEN = "GitHub: Could not connect — " + resp.errorStr;
        } else {
            info.errorMsgTR = "GitHub Hatası: HTTP " + std::to_string(resp.statusCode);
            info.errorMsgEN = "GitHub: HTTP " + std::to_string(resp.statusCode);
        }
        return info;
    }

    cJSON* root = cJSON_Parse(resp.body.c_str());
    if (!root) {
        info.errorMsgTR = "GitHub yanıtı çözümlenemedi.";
        info.errorMsgEN = "GitHub: Unexpected response";
        return info;
    }

    cJSON* tag = cJSON_GetObjectItem(root, "tag_name");
    if (tag && cJSON_IsString(tag) && tag->valuestring) {
        info.latestVersion = stripLeadingV(tag->valuestring);
    }
    cJSON* body = cJSON_GetObjectItem(root, "body");
    if (body && cJSON_IsString(body) && body->valuestring) {
        info.releaseNotes = body->valuestring;
        if (info.releaseNotes.size() > 600) {
            info.releaseNotes.resize(600);
            info.releaseNotes += "...";
        }
    }

    cJSON* assets = cJSON_GetObjectItem(root, "assets");
    if (cJSON_IsArray(assets)) {
        int cnt = cJSON_GetArraySize(assets);
        for (int i = 0; i < cnt; ++i) {
            cJSON* a = cJSON_GetArrayItem(assets, i);
            cJSON* name = cJSON_GetObjectItem(a, "name");
            cJSON* url  = cJSON_GetObjectItem(a, "browser_download_url");
            if (!name || !cJSON_IsString(name) || !url || !cJSON_IsString(url)) continue;
            std::string nm = name->valuestring;
            std::string dl = url->valuestring;
            std::string sha;
            cJSON* digest = cJSON_GetObjectItem(a, "digest");
            if (digest && cJSON_IsString(digest) && std::strncmp(digest->valuestring, "sha256:", 7) == 0) {
                sha = digest->valuestring + 7;
            }
            if (endsWithCaseInsensitive(nm, ".zip") && info.zipUrl.empty() && !isCompanionZip(nm)) {
                info.zipUrl = dl;
                info.zipSha256 = sha;
            } else if (endsWithCaseInsensitive(nm, ".ovl") && info.ovlUrl.empty()) {
                info.ovlUrl = dl;
                info.ovlSha256 = sha;
            } else if (endsWithCaseInsensitive(nm, ".nro") && info.nroUrl.empty()) {
                info.nroUrl = dl;
                info.nroSha256 = sha;
            }
        }
    }
    cJSON_Delete(root);

    if (info.latestVersion.empty()) {
        info.errorMsgTR = "Sürüm etiketi bulunamadı.";
        info.errorMsgEN = "GitHub: Unexpected response";
        return info;
    }
    if (info.zipUrl.empty() && info.ovlUrl.empty() && info.nroUrl.empty()) {
        info.errorMsgTR = "Release içinde indirilebilir .zip / .ovl bulunamadı.";
        info.errorMsgEN = "No downloadable file in the release";
        return info;
    }

    info.ok = true;
    info.hasUpdate = isNewerVersion(info.latestVersion, CURRENT_VERSION);
    info.isOlderRelease = isNewerVersion(CURRENT_VERSION, info.latestVersion);
    return info;
}

inline size_t findDirAnchorCaseInsensitive(const std::string& path, const char* anchor) {
    const size_t aLen = std::strlen(anchor);
    if (path.size() < aLen) return std::string::npos;
    for (size_t i = 0; i + aLen <= path.size(); ++i) {
        if (i > 0 && path[i - 1] != '/') continue;
        bool match = true;
        for (size_t j = 0; j < aLen; ++j) {
            char a = path[i + j];
            char b = anchor[j];
            if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
            if (b >= 'A' && b <= 'Z') b = static_cast<char>(b - 'A' + 'a');
            if (a != b) { match = false; break; }
        }
        if (match) return i;
    }
    return std::string::npos;
}

// Üst klasörlü (örn. TranslateNX_2.0.0/switch/...) veya düz ZIP girişlerini güvenli SD kart yoluna eşle;
// switch/ ve config/ dışındaki artık dosyaları ve config.ini'yi kesinlikle atla.
inline std::string resolveZipDestPath(std::string rel) {
    for (char& ch : rel) if (ch == '\\') ch = '/';
    while (!rel.empty() && (rel[0] == '/' || rel[0] == '.')) {
        if (rel.rfind("./", 0) == 0) rel.erase(0, 2);
        else if (rel[0] == '/') rel.erase(0, 1);
        else break;
    }
    if (rel.empty() || rel.back() == '/') return {};
    if (rel.find("..") != std::string::npos ||
        endsWithCaseInsensitive(rel, "config.ini")) {
        return {};
    }

    size_t swPos = findDirAnchorCaseInsensitive(rel, "switch/");
    if (swPos != std::string::npos) {
        std::string sub = rel.substr(swPos);
        // Eski V1.1.0 tarzı "switch/TranslateNX.nro" varsa standart klasörlü konuma normalize et
        if (endsWithCaseInsensitive(sub, ".nro") && sub.find('/', 7) == std::string::npos) {
            return "sdmc:/switch/TranslateNX/TranslateNX.nro";
        }
        return "sdmc:/" + sub;
    }
    size_t cfgPos = findDirAnchorCaseInsensitive(rel, "config/");
    if (cfgPos != std::string::npos) {
        return "sdmc:/" + rel.substr(cfgPos);
    }

    // Düz ZIP (klasörsüz) desteği
    if (rel.find('/') == std::string::npos) {
        if (endsWithCaseInsensitive(rel, ".ovl")) return "sdmc:/switch/.overlays/" + rel;
        if (endsWithCaseInsensitive(rel, ".nro")) return "sdmc:/switch/TranslateNX/TranslateNX.nro";
        if (endsWithCaseInsensitive(rel, "unifont.bin")) return "sdmc:/config/translate/unifont.bin";
    }
    return {};
}

inline bool extractZipEntryAtomic(unzFile uf, const std::string& destPath) {
    if (unzOpenCurrentFile(uf) != UNZ_OK) return false;
    ensureParentDirs(destPath);
    std::string tmpPath = destPath + ".tmp";
    FILE* out = std::fopen(tmpPath.c_str(), "wb");
    if (!out) {
        unzCloseCurrentFile(uf);
        return false;
    }

    char buf[16384];
    bool ok = true;
    while (true) {
        if (HttpClient::isCancelled()) { ok = false; break; }
        int readBytes = unzReadCurrentFile(uf, buf, sizeof(buf));
        if (readBytes < 0) { ok = false; break; }
        if (readBytes == 0) break;
        if (std::fwrite(buf, 1, static_cast<size_t>(readBytes), out) != static_cast<size_t>(readBytes)) {
            ok = false;
            break;
        }
    }
    std::fclose(out);
    unzCloseCurrentFile(uf);

    if (!ok) {
        std::remove(tmpPath.c_str());
        return false;
    }
    if (endsWithCaseInsensitive(destPath, ".ovl") && !validateSwitchBinary(tmpPath, true)) {
        std::remove(tmpPath.c_str());
        return false;
    }
    if (endsWithCaseInsensitive(destPath, ".nro") && !validateSwitchBinary(tmpPath, false)) {
        std::remove(tmpPath.c_str());
        return false;
    }
    return replaceFileAtomic(tmpPath, destPath);
}

inline InstallResult downloadAndInstall(const ReleaseInfo& info,
                                        std::atomic<int>* progressPct,
                                        std::atomic<int>* stageOut) {
    // stageOut: 1 = İndiriliyor, 2 = Çıkarılıyor/Kuruluyor
    InstallResult res;
    if (info.isOlderRelease || (!info.latestVersion.empty() && isNewerVersion(CURRENT_VERSION, info.latestVersion))) {
        res.errorMsgTR = "Yüklü sürüm GitHub'daki son sürümden daha yeni; eski sürüme dönülemez.";
        res.errorMsgEN = "Installed version is newer!";
        return res;
    }
    ensureParentDirs(TEMP_ZIP_PATH);

    if (!info.zipUrl.empty()) {
        if (stageOut) stageOut->store(1, std::memory_order_release);
        std::string err;
        if (!HttpClient::downloadToFile(info.zipUrl, TEMP_ZIP_PATH, progressPct, err, {
                "User-Agent: " TNX_USER_AGENT
            })) {
            res.errorMsgTR = "İndirme başarısız: " + err;
            res.errorMsgEN = "Download failed: " + err;
            return res;
        }

        if (!matchesSha256(TEMP_ZIP_PATH, info.zipSha256)) {
            std::remove(TEMP_ZIP_PATH);
            res.errorMsgTR = "İndirilen dosya doğrulanamadı (SHA-256 uyuşmuyor).";
            res.errorMsgEN = "The downloaded file is damaged (SHA-256)";
            return res;
        }

        if (stageOut) stageOut->store(2, std::memory_order_release);
        if (progressPct) progressPct->store(0, std::memory_order_release);

        unzFile uf = unzOpen(TEMP_ZIP_PATH);
        if (!uf) {
            std::remove(TEMP_ZIP_PATH);
            res.errorMsgTR = "ZIP arşivi açılamadı.";
            res.errorMsgEN = "The downloaded file is damaged (ZIP)";
            return res;
        }

        unz_global_info gi{};
        unzGetGlobalInfo(uf, &gi);
        uLong totalEntries = gi.number_entry > 0 ? gi.number_entry : 1;

        std::string extractedNroPath;
        int idx = 0;
        if (unzGoToFirstFile(uf) == UNZ_OK) {
            do {
                if (HttpClient::isCancelled()) break;
                char nameBuf[512] = {0};
                unz_file_info fi{};
                if (unzGetCurrentFileInfo(uf, &fi, nameBuf, sizeof(nameBuf) - 1, nullptr, 0, nullptr, 0) != UNZ_OK) {
                    continue;
                }
                std::string destPath = resolveZipDestPath(nameBuf);
                if (destPath.empty()) {
                    ++idx;
                    continue;
                }

                if (extractZipEntryAtomic(uf, destPath)) {
                    if (endsWithCaseInsensitive(destPath, ".ovl")) res.updatedOvl = true;
                    if (endsWithCaseInsensitive(destPath, ".nro")) {
                        res.updatedNro = true;
                        extractedNroPath = destPath;
                    }
                }

                ++idx;
                if (progressPct) {
                    int pct = static_cast<int>((idx * 100) / static_cast<int>(totalEntries));
                    if (pct > 100) pct = 100;
                    progressPct->store(pct, std::memory_order_release);
                }
            } while (unzGoToNextFile(uf) == UNZ_OK);
        }
        unzClose(uf);
        std::remove(TEMP_ZIP_PATH);

        // Yeni NRO standart klasöre (switch/TranslateNX/TranslateNX.nro) güvenle kurulduysa
        // V1.1.0'dan kalan eski kökteki çift kopyayı temizle (Hbmenu'de tek ikon kalsın)
        if (res.updatedNro && extractedNroPath == "sdmc:/switch/TranslateNX/TranslateNX.nro" &&
            fileExists("sdmc:/switch/TranslateNX.nro")) {
            std::remove("sdmc:/switch/TranslateNX.nro");
        }

        if (HttpClient::isCancelled()) {
            res.errorMsgTR = "Güncelleme iptal edildi.";
            res.errorMsgEN = "Update cancelled";
            return res;
        }
        if (!res.updatedOvl && !res.updatedNro) {
            res.errorMsgTR = "ZIP içinde .ovl veya .nro dosyası kurulamadı.";
            res.errorMsgEN = "Could not install the update";
            return res;
        }
        res.ok = true;
        return res;
    }

    // Yedek: ayrı .ovl / .nro asset'leri
    if (stageOut) stageOut->store(1, std::memory_order_release);
    std::string err;
    if (!info.ovlUrl.empty()) {
        std::string tmp = "sdmc:/switch/.overlays/translatenx.ovl.tmp";
        ensureParentDirs(tmp);
        if (HttpClient::downloadToFile(info.ovlUrl, tmp, progressPct, err, {"User-Agent: " TNX_USER_AGENT})) {
            if (matchesSha256(tmp, info.ovlSha256) && validateSwitchBinary(tmp, true) && replaceFileAtomic(tmp, "sdmc:/switch/.overlays/translatenx.ovl")) {
                res.updatedOvl = true;
            } else {
                std::remove(tmp.c_str());
            }
        }
    }
    if (!info.nroUrl.empty() && !HttpClient::isCancelled()) {
        const std::string nroDest = "sdmc:/switch/TranslateNX/TranslateNX.nro";
        std::string tmp = nroDest + ".tmp";
        ensureParentDirs(tmp);
        if (HttpClient::downloadToFile(info.nroUrl, tmp, progressPct, err, {"User-Agent: " TNX_USER_AGENT})) {
            if (matchesSha256(tmp, info.nroSha256) && validateSwitchBinary(tmp, false) && replaceFileAtomic(tmp, nroDest)) {
                res.updatedNro = true;
                if (fileExists("sdmc:/switch/TranslateNX.nro")) {
                    std::remove("sdmc:/switch/TranslateNX.nro");
                }
            } else {
                std::remove(tmp.c_str());
            }
        }
    }

    if (!res.updatedOvl && !res.updatedNro) {
        res.errorMsgTR = "Güncelleme indirilemedi: " + err;
        res.errorMsgEN = "Download failed: " + err;
        return res;
    }
    res.ok = true;
    return res;
}

} // namespace Updater
