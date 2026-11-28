#include "translate.hpp"
#include "http_client.hpp"
#include "usage_tracker.hpp"
#include <switch.h>
#include <cstring>
#include <cJSON.h>

// ─── URL encode (MyMemory için) ────────────────────────────────────────────
static std::string urlEncode(const std::string& s) {
    std::string out;
    out.reserve(s.size() * 3);
    static const char* hex = "0123456789ABCDEF";
    for (unsigned char c : s) {
        if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out += static_cast<char>(c);
        } else {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 0xF];
        }
    }
    return out;
}

static bool isRetryableHttpStatus(long code) {
    return code == 0 || code == 408 || code == 500 || code == 502 || code == 503 || code == 504;
}

static void sleepRetryInterruptibleMs(u64 ms) {
    for (u64 elapsed = 0; elapsed < ms && !HttpClient::isCancelled(); elapsed += 50) {
        svcSleepThread(50'000'000ULL);
    }
}

static std::string normalizeLowerLang(const std::string& lang) {
    std::string out = lang;
    for (size_t i = 0; i < out.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(out[i]);
        // zh-CN / zh-TW / pt-BR gibi tire sonrası bölge kodunu koru, dil kısmını küçült
        if (i > 0 && out[i - 1] == '-') break;
        if (c >= 'A' && c <= 'Z') out[i] = static_cast<char>(c - 'A' + 'a');
    }
    return out;
}

static int64_t countUtf8Chars(const std::string& s) {
    int64_t n = 0;
    for (unsigned char c : s) {
        if ((c & 0xC0u) != 0x80u) ++n;
    }
    return n;
}

static std::string normalizeDeepLTarget(const std::string& lang) {
    std::string up = lang;
    for (auto& c : up) {
        unsigned char uc = static_cast<unsigned char>(c);
        if (uc >= 'a' && uc <= 'z') c = static_cast<char>(uc - 'a' + 'A');
    }
    if (up == "EN") return "EN-US";
    if (up == "PT") return "PT-PT";
    if (up == "ZH" || up == "ZH-CN") return "ZH-HANS";
    if (up == "ZH-TW") return "ZH-HANT";
    if (up == "NO") return "NB";
    return up;
}

namespace Translate {

bool isDeepLFreeKey(const std::string& apiKey) {
    if (apiKey.size() < 3) return true;
    const size_t n = apiKey.size();
    return apiKey[n - 3] == ':' &&
           (apiKey[n - 2] == 'f' || apiKey[n - 2] == 'F') &&
           (apiKey[n - 1] == 'x' || apiKey[n - 1] == 'X');
}

static std::string trimEdges(const std::string& s) {
    size_t a = 0;
    while (a < s.size() && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
    size_t b = s.size();
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
    return s.substr(a, b - a);
}

static std::vector<std::string> splitByMarker(const std::string& text, const std::string& delim) {
    std::vector<std::string> out;
    size_t start = 0;
    while (true) {
        size_t p = text.find(delim, start);
        if (p == std::string::npos) {
            out.push_back(trimEdges(text.substr(start)));
            break;
        }
        out.push_back(trimEdges(text.substr(start, p - start)));
        start = p + delim.size();
    }
    return out;
}

TranslateResult runMyMemory(const std::vector<std::string>& lines, const std::string& targetLang) {
    TranslateResult result;
    if (lines.empty()) {
        result.errorMsgTR = "Çeviri: OCR'dan metin gelmedi";
        result.errorMsgEN = "Translation: No text from OCR";
        return result;
    }

    const std::string normLang = normalizeLowerLang(targetLang);
    result.translatedLines.resize(lines.size());

    // 500 karakter sınırına göre güvenli gruplara böl (alt satırları kesmez, satır kaymasını önler!)
    const std::string sep = " ||| ";
    size_t idx = 0;
    while (idx < lines.size()) {
        if (HttpClient::isCancelled()) {
            result.errorMsgTR = "Çeviri iptal edildi";
            result.errorMsgEN = "Translation cancelled";
            return result;
        }

        size_t batchStart = idx;
        std::string batchText;
        while (idx < lines.size()) {
            std::string item = lines[idx];
            if (item.size() > 440) item = item.substr(0, 440);
            size_t addLen = (batchText.empty() ? 0 : sep.size()) + item.size();
            if (!batchText.empty() && batchText.size() + addLen > 450) break;
            if (!batchText.empty()) batchText += sep;
            batchText += item;
            ++idx;
        }
        const size_t batchCount = idx - batchStart;

        std::string url = "https://api.mymemory.translated.net/get?q=" +
                          urlEncode(batchText) +
                          "&langpair=Autodetect|" + normLang;

        HttpResponse resp;
        for (int retry = 0; retry < 2; retry++) {
            resp = HttpClient::get(url);
            if (resp.ok() || resp.body.oom || HttpClient::isCancelled() || !isRetryableHttpStatus(resp.statusCode)) {
                break;
            }
            if (retry + 1 < 2) sleepRetryInterruptibleMs(600);
        }

        if (!resp.ok()) {
            if (resp.statusCode == 0) {
                result.errorMsgTR = "MyMemory: Bağlantı kurulamadı — " + resp.errorStr;
                result.errorMsgEN = "MyMemory: Could not connect — " + resp.errorStr;
            } else if (resp.statusCode == 429) {
                UsageTracker::markMyMemoryExhausted();
                result.errorMsgTR = "MyMemory: Günlük ücretsiz kota doldu (HTTP 429)";
                result.errorMsgEN = "MyMemory: Daily free quota reached (HTTP 429)";
            } else if (resp.statusCode == 503) {
                result.errorMsgTR = "MyMemory: Servis geçici olarak kullanılamıyor (HTTP 503)";
                result.errorMsgEN = "MyMemory: Service unavailable (HTTP 503)";
            } else {
                result.errorMsgTR = "MyMemory: HTTP " + std::to_string(resp.statusCode);
                result.errorMsgEN = "MyMemory: HTTP " + std::to_string(resp.statusCode);
            }
            return result;
        }

        std::string batchOut;
        int respStatus = 200;
        bool quotaFinished = false;
        cJSON* root = cJSON_Parse(resp.body.c_str());
        if (root) {
            cJSON* stNode = cJSON_GetObjectItem(root, "responseStatus");
            if (stNode && cJSON_IsNumber(stNode)) respStatus = stNode->valueint;
            cJSON* qfNode = cJSON_GetObjectItem(root, "quotaFinished");
            if (qfNode && cJSON_IsTrue(qfNode)) quotaFinished = true;
            cJSON* respData = cJSON_GetObjectItem(root, "responseData");
            if (respData) {
                cJSON* translated = cJSON_GetObjectItem(respData, "translatedText");
                if (translated && cJSON_IsString(translated) && translated->valuestring) {
                    batchOut = translated->valuestring;
                }
            }
            cJSON_Delete(root);
        }

        if (batchOut.empty()) {
            if (quotaFinished) UsageTracker::markMyMemoryExhausted();
            result.errorMsgTR = "MyMemory: Boş yanıt döndü — API sınırı aşıldı olabilir";
            result.errorMsgEN = "MyMemory: Empty response — API limit might be reached";
            return result;
        }
        if (quotaFinished || respStatus == 429 || respStatus == 403 ||
            batchOut.find("MYMEMORY WARNING") != std::string::npos ||
            batchOut.find("YOU USED ALL AVAILABLE") != std::string::npos) {
            UsageTracker::markMyMemoryExhausted();
            result.errorMsgTR = "MyMemory: Günlük ücretsiz kota doldu — yarın yenilenir veya DeepL/Google kullanın";
            result.errorMsgEN = "MyMemory: Daily free quota reached — resets tomorrow or use DeepL/Google";
            return result;
        }
        if (batchOut.find("QUERY LENGTH") != std::string::npos) {
            result.errorMsgTR = "MyMemory: Metin çok uzun (500 karakter sınırı)";
            result.errorMsgEN = "MyMemory: Text too long (500 char limit)";
            return result;
        }
        UsageTracker::addMyMemoryChars(countUtf8Chars(batchText));

        if (batchCount == 1) {
            result.translatedLines[batchStart] = trimEdges(batchOut);
        } else {
            // Sadece kesin ||| ayırıcısı birebir tutuyorsa toplu eşle; aksi halde satır kaymasını önlemek için tek tek çevir!
            auto parts = splitByMarker(batchOut, "|||");
            if (parts.size() == batchCount) {
                for (size_t k = 0; k < batchCount; ++k) {
                    result.translatedLines[batchStart + k] = std::move(parts[k]);
                }
            } else {
                for (size_t k = 0; k < batchCount && !HttpClient::isCancelled(); ++k) {
                    std::string single = lines[batchStart + k];
                    if (single.size() > 440) single = single.substr(0, 440);
                    std::string sUrl = "https://api.mymemory.translated.net/get?q=" +
                                       urlEncode(single) + "&langpair=Autodetect|" + normLang;
                    auto sr = HttpClient::get(sUrl);
                    std::string st;
                    if (sr.ok()) {
                        cJSON* r2 = cJSON_Parse(sr.body.c_str());
                        if (r2) {
                            cJSON* rd = cJSON_GetObjectItem(r2, "responseData");
                            cJSON* tr = rd ? cJSON_GetObjectItem(rd, "translatedText") : nullptr;
                            if (tr && cJSON_IsString(tr) && tr->valuestring) st = trimEdges(tr->valuestring);
                            cJSON_Delete(r2);
                        }
                    }
                    result.translatedLines[batchStart + k] = st.empty() ? lines[batchStart + k] : st;
                }
            }
        }
    }

    for (const auto& l : result.translatedLines) {
        result.translatedText += l + "\n";
    }
    result.success = true;
    return result;
}

TranslateResult runDeepL(const std::vector<std::string>& lines,
                            const std::string& apiKey,
                            const std::string& targetLang) {
    TranslateResult result;
    if (lines.empty() || apiKey.empty()) {
        result.errorMsgTR = "DeepL: API key girilmemiş";
        result.errorMsgEN = "DeepL: API key not provided";
        return result;
    }

    const std::string deeplUrl = isDeepLFreeKey(apiKey)
        ? "https://api-free.deepl.com/v2/translate"
        : "https://api.deepl.com/v2/translate";
    const std::string normTarget = normalizeDeepLTarget(targetLang);

    // DeepL tek istekte en fazla 50 text kabul eder -> güvenli 45'lik paketler + 1:1 indeks garantisi!
    int64_t totalSentChars = 0;
    for (size_t start = 0; start < lines.size(); start += 45) {
        const size_t end = std::min(lines.size(), start + 45);
        std::string body = "target_lang=" + normTarget;
        int64_t batchChars = 0;
        for (size_t i = start; i < end; ++i) {
            batchChars += countUtf8Chars(lines[i]);
            body += "&text=" + urlEncode(lines[i]);
        }

        HttpResponse resp;
        for (int retry = 0; retry < 2; retry++) {
            resp = HttpClient::post(
                deeplUrl,
                body,
                {
                    "Authorization: DeepL-Auth-Key " + apiKey,
                    "Content-Type: application/x-www-form-urlencoded"
                }
            );
            if (resp.ok() || resp.body.oom || HttpClient::isCancelled() || !isRetryableHttpStatus(resp.statusCode)) {
                break;
            }
            if (retry + 1 < 2) sleepRetryInterruptibleMs(600);
        }

        if (!resp.ok()) {
            if (resp.statusCode == 0) {
                result.errorMsgTR = "DeepL: Bağlantı kurulamadı — " + resp.errorStr;
                result.errorMsgEN = "DeepL: Could not connect — " + resp.errorStr;
            } else if (resp.statusCode == 400) {
                result.errorMsgTR = "DeepL: Geçersiz istek (HTTP 400) — dil kodu yanlış olabilir";
                result.errorMsgEN = "DeepL: Invalid request (HTTP 400) — language code might be wrong";
            } else if (resp.statusCode == 403) {
                result.errorMsgTR = "DeepL: Geçersiz API key (HTTP 403) — ücretsiz key mi, yoksa PRO mu?";
                result.errorMsgEN = "DeepL: Invalid API key (HTTP 403) — is it free key or PRO?";
            } else if (resp.statusCode == 413) {
                result.errorMsgTR = "DeepL: Metin çok büyük (HTTP 413) — daha az metin gönderin";
                result.errorMsgEN = "DeepL: Text too large (HTTP 413) — send less text";
            } else if (resp.statusCode == 429) {
                result.errorMsgTR = "DeepL: İstek oran sınırı aşıldı (HTTP 429) — biraz bekleyip tekrar deneyin";
                result.errorMsgEN = "DeepL: Rate limit exceeded (HTTP 429) — wait and try again";
            } else if (resp.statusCode == 456) {
                UsageTracker::markDeepLExhausted();
                result.errorMsgTR = "DeepL: Aylık karakter kotası doldu (HTTP 456) — plan yenileme tarihinizi kontrol edin";
                result.errorMsgEN = "DeepL: Monthly quota reached (HTTP 456) — check your plan renewal date";
            } else if (resp.statusCode == 500) {
                result.errorMsgTR = "DeepL: Sunucu hatası (HTTP 500) — daha sonra tekrar deneyin";
                result.errorMsgEN = "DeepL: Server error (HTTP 500) — try again later";
            } else if (resp.statusCode == 503) {
                result.errorMsgTR = "DeepL: Servis geçici olarak kullanılamıyor (HTTP 503) — daha sonra tekrar deneyin";
                result.errorMsgEN = "DeepL: Service unavailable (HTTP 503) — try again later";
            } else if (resp.statusCode == 529) {
                result.errorMsgTR = "DeepL: Sunucu aşırı yüklendi (HTTP 529) — dakika sonra tekrar deneyin";
                result.errorMsgEN = "DeepL: Server overloaded (HTTP 529) — try again in a minute";
            } else {
                result.errorMsgTR = "DeepL: HTTP " + std::to_string(resp.statusCode);
                result.errorMsgEN = "DeepL: HTTP " + std::to_string(resp.statusCode);
            }
            return result;
        }

        totalSentChars += batchChars;
        cJSON* root = cJSON_Parse(resp.body.c_str());
        if (root) {
            cJSON* translations = cJSON_GetObjectItem(root, "translations");
            if (cJSON_IsArray(translations)) {
                int count = cJSON_GetArraySize(translations);
                for (int i = 0; i < count; ++i) {
                    cJSON* tr = cJSON_GetArrayItem(translations, i);
                    cJSON* txt = cJSON_GetObjectItem(tr, "text");
                    if (txt && cJSON_IsString(txt) && txt->valuestring) {
                        result.translatedLines.push_back(txt->valuestring);
                        result.translatedText += std::string(txt->valuestring) + "\n";
                    } else {
                        result.translatedLines.push_back("");
                    }
                }
            }
            cJSON_Delete(root);
        }
    }

    if (result.translatedLines.empty()) {
        result.errorMsgTR = "DeepL: Boş yanıt döndü — API key doğru mu?";
        result.errorMsgEN = "DeepL: Empty response — check your API key";
        return result;
    }

    UsageTracker::addDeepLChars(totalSentChars);
    result.success = true;
    return result;
}


// ─── Google Cloud Translation API ─────────────────────────────────────────
TranslateResult runGoogleCloud(const std::vector<std::string>& lines, const std::string& apiKey, const std::string& targetLang) {
    TranslateResult result;
    if (apiKey.empty()) {
        result.errorMsgTR = "Google Cloud Translate: API key girilmemiş";
        result.errorMsgEN = "Google Cloud Translate: API key is missing";
        return result;
    }
    if (lines.empty()) {
        result.errorMsgTR = "Google Cloud Translate: Çevrilecek metin yok";
        result.errorMsgEN = "Google Cloud Translate: No text to translate";
        return result;
    }

    std::string url = "https://translation.googleapis.com/language/translate/v2?key=" + apiKey;
    std::string normTarget = normalizeLowerLang(targetLang);

    // Body: {"q": ["l1", "l2"], "target": "tr", "format": "text"}
    cJSON* root = cJSON_CreateObject();
    cJSON* qArr = cJSON_CreateArray();
    int64_t sentChars = 0;
    for (const auto& line : lines) {
        sentChars += countUtf8Chars(line);
        cJSON_AddItemToArray(qArr, cJSON_CreateString(line.c_str()));
    }
    cJSON_AddItemToObject(root, "q", qArr);
    cJSON_AddStringToObject(root, "target", normTarget.c_str());
    cJSON_AddStringToObject(root, "format", "text");


    char* jsonStr = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!jsonStr) {
        result.errorMsgTR = "Google Cloud Translate: RAM yetersiz (JSON)";
        result.errorMsgEN = "Google Cloud Translate: Low RAM (JSON)";
        return result;
    }

    std::vector<std::string> headers = {
        "Content-Type: application/json"
    };

    const size_t jsonLen = std::strlen(jsonStr);
    HttpResponse resp;
    for (int retry = 0; retry < 2; retry++) {
        resp = HttpClient::postRaw(url, jsonStr, jsonLen, headers);
        if (resp.ok() || resp.body.oom || HttpClient::isCancelled() || !isRetryableHttpStatus(resp.statusCode)) {
            break;
        }
        if (retry + 1 < 2) sleepRetryInterruptibleMs(600);
    }
    free(jsonStr);
    if (!resp.ok()) {
        if (resp.statusCode == 0) {
            result.errorMsgTR = "Google Cloud Translate: Bağlantı kurulamadı — " + resp.errorStr;
            result.errorMsgEN = "Google Cloud Translate: Could not connect — " + resp.errorStr;
        } else if (resp.statusCode == 400) {
            result.errorMsgTR = "Google Cloud Translate: Geçersiz istek (HTTP 400) — dil kodu yanlış olabilir";
            result.errorMsgEN = "Google Cloud Translate: Invalid request (HTTP 400) — check language code";
        } else if (resp.statusCode == 401) {
            result.errorMsgTR = "Google Cloud Translate: Kimlik doğrulama hatası (HTTP 401) — API key geçersiz";
            result.errorMsgEN = "Google Cloud Translate: Auth error (HTTP 401) — invalid API key";
        } else if (resp.statusCode == 403) {
            result.errorMsgTR = "Google Cloud Translate: Erişim reddedildi (HTTP 403) — Cloud Translation API etkinleştirilmemiş?";
            result.errorMsgEN = "Google Cloud Translate: Access denied (HTTP 403) — Cloud Translation API enabled?";
        } else if (resp.statusCode == 429) {
            UsageTracker::markGoogleExhausted();
            result.errorMsgTR = "Google Cloud Translate: İstek sınırı aşıldı (HTTP 429) — kota doldu";
            result.errorMsgEN = "Google Cloud Translate: Rate limit exceeded (HTTP 429) — quota reached";
        } else if (resp.statusCode == 500) {
            result.errorMsgTR = "Google Cloud Translate: Google sunucu hatası (HTTP 500) — daha sonra tekrar deneyin";
            result.errorMsgEN = "Google Cloud Translate: Google server error (HTTP 500) — try again later";
        } else if (resp.statusCode == 503) {
            result.errorMsgTR = "Google Cloud Translate: Servis geçici olarak kullanılamıyor (HTTP 503)";
            result.errorMsgEN = "Google Cloud Translate: Service unavailable (HTTP 503)";
        } else {
            result.errorMsgTR = "Google Cloud Translate: HTTP " + std::to_string(resp.statusCode) + " — " + resp.errorStr;
            result.errorMsgEN = "Google Cloud Translate: HTTP " + std::to_string(resp.statusCode) + " — " + resp.errorStr;
        }
        return result;
    }

    // Response: {"data": {"translations": [{"translatedText": "ceviri"}]}}
    cJSON* respObj = cJSON_Parse(resp.body.c_str());
    if (!respObj) {
        result.errorMsgTR = "Google Cloud Translate: Sunucu yanıtı işlenemedi (JSON parse hatası)";
        result.errorMsgEN = "Google Cloud Translate: Failed to parse server response (JSON error)";
        return result;
    }

    cJSON* data = cJSON_GetObjectItem(respObj, "data");
    if (data) {
        cJSON* translations = cJSON_GetObjectItem(data, "translations");
        if (cJSON_IsArray(translations)) {
            int count = cJSON_GetArraySize(translations);
            for (int i = 0; i < count; i++) {
                cJSON* item = cJSON_GetArrayItem(translations, i);
                cJSON* textNode = cJSON_GetObjectItem(item, "translatedText");
                if (textNode && cJSON_IsString(textNode) && textNode->valuestring) {
                    result.translatedLines.push_back(textNode->valuestring);
                } else {
                    result.translatedLines.push_back("");
                }
            }
        }
    }
    cJSON_Delete(respObj);

    for (const auto& l : result.translatedLines) {
        result.translatedText += l + "\n";
    }

    if (result.translatedLines.empty()) {
        result.errorMsgTR = "Google Cloud Translate: Çeviri metni alınamadı";
        result.errorMsgEN = "Google Cloud Translate: No translated text returned";
    } else {
        UsageTracker::addGoogleChars(sentChars);
        result.success = true;
    }

    return result;
}

} // namespace Translate
