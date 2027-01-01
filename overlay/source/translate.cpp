#include "translate.hpp"
#include "http_client.hpp"
#include "usage_tracker.hpp"
#include "text_utils.hpp"
#include <switch.h>
#include <algorithm>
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
    // code == 0 (bağlantı hatası) burada YOK: onu http_client zaten bir kez yeniden dener
    return code == 408 || code == 500 || code == 502 || code == 503 || code == 504;
}

static void sleepRetryInterruptibleMs(u64 ms) {
    for (u64 elapsed = 0; elapsed < ms && !HttpClient::isCancelled(); elapsed += 50) {
        svcSleepThread(50'000'000ULL);
    }
}

// Beklenirse düzelebilecek hata mı? (yanlış anahtar / dolan kota gibi kalıcı hatalarda OCR'ı boşuna tekrarlamamak için)
static bool isTransientFailure(const HttpResponse& r) {
    return r.statusCode == 0 || r.statusCode == 429 || r.statusCode == 529 || isRetryableHttpStatus(r.statusCode);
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

using namespace TextUtils;

bool isDeepLFreeKey(const std::string& apiKey) {
    if (apiKey.size() < 3) return true;
    const size_t n = apiKey.size();
    return apiKey[n - 3] == ':' &&
           (apiKey[n - 2] == 'f' || apiKey[n - 2] == 'F') &&
           (apiKey[n - 1] == 'x' || apiKey[n - 1] == 'X');
}

enum class MyMemoryStatus { Ok, SameLanguage, Quota, BadLanguage, TooLong, Empty };

static MyMemoryStatus parseMyMemory(const char* json, std::string& outText) {
    outText.clear();
    int status = 200;
    bool quotaFinished = false;
    if (cJSON* root = cJSON_Parse(json)) {
        cJSON* st = cJSON_GetObjectItem(root, "responseStatus");
        if (cJSON_IsNumber(st)) status = st->valueint;
        else if (cJSON_IsString(st) && st->valuestring) status = std::atoi(st->valuestring); // hatalarda metin gelebiliyor
        quotaFinished = cJSON_IsTrue(cJSON_GetObjectItem(root, "quotaFinished"));
        cJSON* data = cJSON_GetObjectItem(root, "responseData");
        cJSON* tr = data ? cJSON_GetObjectItem(data, "translatedText") : nullptr;
        if (cJSON_IsString(tr) && tr->valuestring) outText = tr->valuestring;
        cJSON_Delete(root);
    }
    auto has = [&](const char* k) { return outText.find(k) != std::string::npos; };
    if (quotaFinished || status == 429 || has("MYMEMORY WARNING") || has("YOU USED ALL AVAILABLE")) return MyMemoryStatus::Quota;
    if (has("PLEASE SELECT TWO DISTINCT LANGUAGES")) return MyMemoryStatus::SameLanguage;
    if (has("QUERY LENGTH LIMIT")) return MyMemoryStatus::TooLong;
    if (status == 403 || has("IS AN INVALID TARGET LANGUAGE") || has("INVALID LANGUAGE PAIR")) return MyMemoryStatus::BadLanguage;
    if (outText.empty() || status >= 400) return MyMemoryStatus::Empty;
    outText = decodeHtmlEntities(trimEdges(outText));
    return MyMemoryStatus::Ok;
}

static HttpResponse requestMyMemory(const std::string& text, const std::string& lang) {
    const std::string url = "https://api.mymemory.translated.net/get?q=" + urlEncode(text) +
                            "&langpair=Autodetect|" + lang;
    HttpResponse resp = HttpClient::get(url);
    if (!resp.ok() && isRetryableHttpStatus(resp.statusCode) && !HttpClient::isCancelled()) {
        sleepRetryInterruptibleMs(600);
        resp = HttpClient::get(url);
    }
    return resp;
}

TranslateResult runMyMemory(const std::vector<std::string>& lines, const std::string& targetLang) {
    TranslateResult result;
    if (lines.empty()) {
        result.errorMsgTR = "Çeviri: OCR'dan metin gelmedi";
        result.errorMsgEN = "Translation: No text found in image";
        return result;
    }

    const std::string normLang = normalizeLowerLang(targetLang);
    result.translatedLines.resize(lines.size());

    // Satırları 440 baytlık parçalara ayır (kısa satır = tek parça), sonra parçaları isteklere grupla
    struct Piece { size_t line; std::string text; };
    std::vector<Piece> pieces;
    pieces.reserve(lines.size());
    for (size_t i = 0; i < lines.size(); ++i) {
        for (auto& t : splitForByteLimit(lines[i], 440)) pieces.push_back({i, std::move(t)});
    }

    auto appendPiece = [&](const Piece& p, const std::string& tr) {
        std::string& dst = result.translatedLines[p.line];
        if (!dst.empty() && !tr.empty()) dst += ' ';
        dst += tr;
    };
    auto quotaError = [&]() {
        UsageTracker::markMyMemoryExhausted();
        result.errorMsgTR = "MyMemory: Günlük ücretsiz kota doldu — yarın yenilenir veya DeepL/Google kullanın";
        result.errorMsgEN = "MyMemory: Daily limit reached — resets tomorrow";
    };

    const std::string sep = " ||| ";
    size_t idx = 0;
    while (idx < pieces.size()) {
        if (HttpClient::isCancelled()) {
            result.errorMsgTR = "Çeviri iptal edildi";
            result.errorMsgEN = "Translation cancelled";
            return result;
        }

        const size_t batchStart = idx;
        std::string batchText;
        while (idx < pieces.size()) {
            const std::string& item = pieces[idx].text;
            if (!batchText.empty() && batchText.size() + sep.size() + item.size() > 450) break;
            if (!batchText.empty()) batchText += sep;
            batchText += item;
            ++idx;
        }
        const size_t batchCount = idx - batchStart;

        HttpResponse resp = requestMyMemory(batchText, normLang);
        if (!resp.ok()) {
            result.transient = isTransientFailure(resp);
            if (resp.statusCode == 0) {
                result.errorMsgTR = "MyMemory: Bağlantı kurulamadı — " + resp.errorStr;
                result.errorMsgEN = "MyMemory: Could not connect — " + resp.errorStr;
            } else if (resp.statusCode == 429) {
                result.transient = false;
                quotaError();
            } else {
                result.errorMsgTR = "MyMemory: HTTP " + std::to_string(resp.statusCode);
                result.errorMsgEN = "MyMemory: HTTP " + std::to_string(resp.statusCode);
            }
            return result;
        }

        std::string batchOut;
        switch (parseMyMemory(resp.body.c_str(), batchOut)) {
            case MyMemoryStatus::Quota:
                quotaError();
                return result;
            case MyMemoryStatus::SameLanguage:
                // Metin zaten hedef dilde -> olduğu gibi bırak (kota hatası DEĞİL)
                for (size_t k = 0; k < batchCount; ++k) appendPiece(pieces[batchStart + k], pieces[batchStart + k].text);
                continue;
            case MyMemoryStatus::BadLanguage:
                result.errorMsgTR = "MyMemory: Bu dil çifti desteklenmiyor";
                result.errorMsgEN = "MyMemory: Unsupported language pair";
                return result;
            case MyMemoryStatus::TooLong:
                result.errorMsgTR = "MyMemory: Metin çok uzun (500 karakter sınırı)";
                result.errorMsgEN = "MyMemory: Text too long";
                return result;
            case MyMemoryStatus::Empty:
                result.transient = true;
                result.errorMsgTR = "MyMemory: Boş yanıt döndü";
                result.errorMsgEN = "MyMemory: Empty response";
                return result;
            case MyMemoryStatus::Ok:
                break;
        }
        UsageTracker::addMyMemoryChars(countUtf8Chars(batchText));

        if (batchCount == 1) {
            appendPiece(pieces[batchStart], batchOut);
            continue;
        }
        // Ayırıcı birebir korunduysa toplu eşle; aksi halde satır kaymasını önlemek için tek tek çevir
        auto parts = splitByMarker(batchOut, "|||");
        if (parts.size() == batchCount) {
            for (size_t k = 0; k < batchCount; ++k) appendPiece(pieces[batchStart + k], parts[k]);
            continue;
        }
        for (size_t k = 0; k < batchCount && !HttpClient::isCancelled(); ++k) {
            const Piece& p = pieces[batchStart + k];
            HttpResponse sr = requestMyMemory(p.text, normLang);
            std::string st;
            const MyMemoryStatus code = sr.ok() ? parseMyMemory(sr.body.c_str(), st) : MyMemoryStatus::Empty;
            if (code == MyMemoryStatus::Quota) { quotaError(); return result; }
            if (code == MyMemoryStatus::Ok) {
                UsageTracker::addMyMemoryChars(countUtf8Chars(p.text));
                appendPiece(p, st);
            } else if (code == MyMemoryStatus::SameLanguage) {
                appendPiece(p, p.text);
            } else {
                // Yarım/çevrilmemiş metni "çeviri" diye döndürme: önbelleğe girer ve hep öyle kalır
                result.transient = true;
                result.errorMsgTR = "MyMemory: Satır çevrilemedi, yeniden denenecek";
                result.errorMsgEN = "MyMemory: A line could not be translated — retrying";
                return result;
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
        result.errorMsgEN = "DeepL: API key missing";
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
            result.transient = isTransientFailure(resp);
            if (resp.statusCode == 0) {
                result.errorMsgTR = "DeepL: Bağlantı kurulamadı — " + resp.errorStr;
                result.errorMsgEN = "DeepL: Could not connect — " + resp.errorStr;
            } else if (resp.statusCode == 400) {
                result.errorMsgTR = "DeepL: Geçersiz istek (HTTP 400) — dil kodu yanlış olabilir";
                result.errorMsgEN = "DeepL: Invalid request (HTTP 400) — check the language";
            } else if (resp.statusCode == 403) {
                result.errorMsgTR = "DeepL: Geçersiz API key (HTTP 403) — ücretsiz key mi, yoksa PRO mu?";
                result.errorMsgEN = "DeepL: Invalid API key (HTTP 403)";
            } else if (resp.statusCode == 413) {
                result.errorMsgTR = "DeepL: Metin çok büyük (HTTP 413) — daha az metin gönderin";
                result.errorMsgEN = "DeepL: Text too long (HTTP 413)";
            } else if (resp.statusCode == 429) {
                result.errorMsgTR = "DeepL: İstek oran sınırı aşıldı (HTTP 429) — biraz bekleyip tekrar deneyin";
                result.errorMsgEN = "DeepL: Request limit exceeded (HTTP 429) — try again later";
            } else if (resp.statusCode == 456) {
                UsageTracker::markDeepLExhausted();
                result.errorMsgTR = "DeepL: Aylık karakter kotası doldu (HTTP 456) — plan yenileme tarihinizi kontrol edin";
                result.errorMsgEN = "DeepL: Monthly limit reached (HTTP 456)";
            } else if (resp.statusCode == 500) {
                result.errorMsgTR = "DeepL: Sunucu hatası (HTTP 500) — daha sonra tekrar deneyin";
                result.errorMsgEN = "DeepL: Server error (HTTP 500) — try again later";
            } else if (resp.statusCode == 503) {
                result.errorMsgTR = "DeepL: Servis geçici olarak kullanılamıyor (HTTP 503) — daha sonra tekrar deneyin";
                result.errorMsgEN = "DeepL: Service unavailable (HTTP 503) — try again later";
            } else if (resp.statusCode == 529) {
                result.errorMsgTR = "DeepL: Sunucu aşırı yüklendi (HTTP 529) — dakika sonra tekrar deneyin";
                result.errorMsgEN = "DeepL: Server error (HTTP 529) — try again later";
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
        result.translatedLines.resize(end); // eksik/bozuk paket sonraki paketin satırlarını kaydırmasın
    }

    if (std::all_of(result.translatedLines.begin(), result.translatedLines.end(),
                    [](const std::string& l) { return l.empty(); })) {
        result.errorMsgTR = "DeepL: Boş yanıt döndü — API key doğru mu?";
        result.errorMsgEN = "DeepL: Empty response";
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
        result.errorMsgEN = "Google Cloud Translate: API key missing";
        return result;
    }
    if (lines.empty()) {
        result.errorMsgTR = "Google Cloud Translate: Çevrilecek metin yok";
        result.errorMsgEN = "Google Cloud Translate: No text found in image";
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
        result.errorMsgEN = "Google Cloud Translate: Not enough memory";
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
        result.transient = isTransientFailure(resp);
        if (resp.statusCode == 0) {
            result.errorMsgTR = "Google Cloud Translate: Bağlantı kurulamadı — " + resp.errorStr;
            result.errorMsgEN = "Google Cloud Translate: Could not connect — " + resp.errorStr;
        } else if (resp.statusCode == 400) {
            result.errorMsgTR = "Google Cloud Translate: Geçersiz istek (HTTP 400) — dil kodu yanlış olabilir";
            result.errorMsgEN = "Google Cloud Translate: Invalid request (HTTP 400) — check the language";
        } else if (resp.statusCode == 401) {
            result.errorMsgTR = "Google Cloud Translate: Kimlik doğrulama hatası (HTTP 401) — API key geçersiz";
            result.errorMsgEN = "Google Cloud Translate: Invalid API key (HTTP 401)";
        } else if (resp.statusCode == 403) {
            result.errorMsgTR = "Google Cloud Translate: Erişim reddedildi (HTTP 403) — Cloud Translation API etkinleştirilmemiş?";
            result.errorMsgEN = "Google Cloud Translate: Access denied (HTTP 403) — is the API enabled?";
        } else if (resp.statusCode == 429) {
            UsageTracker::markGoogleExhausted();
            result.errorMsgTR = "Google Cloud Translate: İstek sınırı aşıldı (HTTP 429) — kota doldu";
            result.errorMsgEN = "Google Cloud Translate: Request limit exceeded (HTTP 429)";
        } else if (resp.statusCode == 500) {
            result.errorMsgTR = "Google Cloud Translate: Google sunucu hatası (HTTP 500) — daha sonra tekrar deneyin";
            result.errorMsgEN = "Google Cloud Translate: Server error (HTTP 500) — try again later";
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
        result.errorMsgEN = "Google Cloud Translate: Unexpected response";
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
        result.errorMsgEN = "Google Cloud Translate: Empty response";
    } else {
        UsageTracker::addGoogleChars(sentChars);
        result.success = true;
    }

    return result;
}

} // namespace Translate
