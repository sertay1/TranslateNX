#include "ocr.hpp"
#include "http_client.hpp"
#include "usage_tracker.hpp"
#include <switch.h>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <cJSON.h>

// ─── Minimal JSON string ayıklaması (kaçışlı \" ve \\ güvenli!) ─────────────
static std::string jsonExtract(const char* json, size_t len, const char* key) {
    if (!json || len == 0 || !key) return {};
    std::string search = "\"";
    search += key;
    search += "\"";
    const char* end = json + len;
    const char* found = std::strstr(json, search.c_str());
    if (!found || found >= end) return {};
    const char* p = found + search.size();
    while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) ++p;
    if (p >= end || *p != ':') return {};
    ++p;
    while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) ++p;
    if (p >= end || *p != '"') return {};
    ++p;
    std::string out;
    while (p < end) {
        char c = *p++;
        if (c == '"') return out;
        if (c == '\\' && p < end) {
            char esc = *p++;
            switch (esc) {
                case '"':  out += '"';  break;
                case '\\': out += '\\'; break;
                case '/':  out += '/';  break;
                case 'n':  out += '\n'; break;
                case 'r':  out += '\r'; break;
                case 't':  out += '\t'; break;
                default:   out += esc;  break;
            }
        } else {
            out += c;
        }
    }
    return out;
}

static std::string trimWhitespace(const std::string& s) {
    size_t start = 0;
    while (start < s.size() && (s[start] == ' ' || s[start] == '\t' || s[start] == '\r' || s[start] == '\n'))
        ++start;
    size_t end = s.size();
    while (end > start && (s[end - 1] == ' ' || s[end - 1] == '\t' || s[end - 1] == '\r' || s[end - 1] == '\n'))
        --end;
    return s.substr(start, end - start);
}

static bool endsWithSentenceStop(const std::string& s) {
    if (s.empty()) return false;
    size_t i = s.size();
    while (i > 0 && (s[i - 1] == ' ' || s[i - 1] == '"' || s[i - 1] == '\'' || s[i - 1] == ')' || s[i - 1] == ']')) --i;
    if (i == 0) return false;
    char c = s[i - 1];
    if (c == '.' || c == '!' || c == '?' || c == ':') return true;
    // Japonca/Çince cümle sonu noktalama işaretleri: 。！？
    if (i >= 3) {
        const unsigned char b0 = static_cast<unsigned char>(s[i - 3]);
        const unsigned char b1 = static_cast<unsigned char>(s[i - 2]);
        const unsigned char b2 = static_cast<unsigned char>(s[i - 1]);
        if (b0 == 0xE3 && b1 == 0x80 && b2 == 0x82) return true; // 。
        if (b0 == 0xEF && b1 == 0xBC && (b2 == 0x81 || b2 == 0x9F)) return true; // ！ ？
    }
    return false;
}

static bool endsWithColon(const std::string& s) {
    size_t i = s.size();
    while (i > 0 && (s[i - 1] == ' ' || s[i - 1] == '\t')) --i;
    return (i > 0 && s[i - 1] == ':');
}

static bool startsWithNewSectionTag(const std::string& s) {
    // Örn: "CrowNews:", "CultureMag:", "Name:", "Quota:" gibi yeni başlık/haber satırları
    size_t lim = std::min<size_t>(s.size(), 16);
    for (size_t i = 2; i < lim; ++i) {
        if (s[i] == ':') return true;
        if (s[i] == ' ' && i > 10) break;
    }
    return false;
}

static bool startsWithContinuationChar(const std::string& s) {
    size_t i = 0;
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\'' || s[i] == '"' || s[i] == '(')) ++i;
    if (i >= s.size()) return false;
    unsigned char c = static_cast<unsigned char>(s[i]);
    if (c >= 'a' && c <= 'z') return true;
    if (c == ',' || c == ';' || c == ')' || c == ']') return true;
    return false;
}

static bool isLikelySpeakerName(const std::string& s) {
    if (s.empty() || s.size() > 20) return false;
    char last = s.back();
    if (last == ',' || last == '-' || last == ';') return false;
    int words = 0;
    bool inWord = false;
    for (unsigned char c : s) {
        if (c == ',' || c == ';') return false;
        if (c == ' ' || c == '\t') {
            inWord = false;
        } else if (!inWord) {
            inWord = true;
            words++;
            if (words > 2) return false;
        }
    }
    return (words >= 1 && words <= 2);
}

static bool isTranslatableOcrLine(const std::string& s) {
    int asciiLetters = 0;
    int nonAscii = 0;
    for (unsigned char c : s) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')) asciiLetters++;
        else if (c >= 0x80) nonAscii++;
    }
    // Saf sayıları/saatleri/yüzdeleri ("00", "200", "29", "0:47", "%66") ve tek harfli OCR gürültüsünü ("k") atla!
    if (nonAscii == 0 && asciiLetters == 0) return false;
    if (nonAscii == 0 && asciiLetters == 1 && s.size() <= 2) return false;
    return true;
}

// Yakın dikey satırları gerçek çok-satırlı cümle/paragraf bloklarında birleştir:
// - Dar sütunlar (telefon ekranı, gazete, mektup, karakter biyografisi) tek anlamlı paragraf olur!
// - Ayrı etiketler ("Name:", "Age:", "Occupation:") ve ayrı menü butonları ("New Game" / "Continue") birleşmez!
static std::vector<OcrWord> mergeNearbyOcrLines(std::vector<OcrWord> lines) {
    std::vector<OcrWord> filtered;
    filtered.reserve(lines.size());
    for (auto& ln : lines) {
        if (isTranslatableOcrLine(ln.text)) {
            filtered.push_back(std::move(ln));
        }
    }
    lines = std::move(filtered);
    if (lines.size() <= 1) return lines;

    std::sort(lines.begin(), lines.end(), [](const OcrWord& a, const OcrWord& b) {
        if (std::abs(a.y - b.y) < 0.012f) return a.x < b.x;
        return a.y < b.y;
    });

    struct BlockMeta {
        float lastX = 0.0f;
        float lastRight = 0.0f;
        float lastBottom = 0.0f;
        float lastH = 0.015f;
    };
    std::vector<OcrWord> merged;
    std::vector<BlockMeta> metas;

    for (const auto& line : lines) {
        bool didMerge = false;
        const float lineH = std::max(line.h, 0.012f);
        const float lineRight = line.x + line.w;
        const float lineCx = line.x + line.w * 0.5f;
        const bool  lineStartsCont = startsWithContinuationChar(line.text);
        const bool  lineIsTag      = endsWithColon(line.text) || startsWithNewSectionTag(line.text);

        // En yakın dikey bloğu bul (alt satırdan yukarı doğru tara)
        for (size_t idx = merged.size(); idx > 0; --idx) {
            const size_t i = idx - 1;
            auto& blk  = merged[i];
            auto& meta = metas[i];

            if (endsWithColon(blk.text)) continue; // "Name:", "Age:", "Occupation:" etiketleri asla alt değerle birleşmez!

            const float refH = std::max(meta.lastH, 0.012f);
            const float maxH = std::max(refH, lineH);
            const float minH = std::min(refH, lineH);
            const float hRatio = maxH / minH;
            if (hRatio > 1.60f) continue; // Açıkça farklı punto -> ayrı kutu

            // Eğik/gürültülü dev OCR kutularının büyük boşlukların üzerinden alakasız satırları yutmasını engelle (maks ~30px boşluk)
            const float maxGap = std::min(maxH * 0.90f, 0.042f);
            const float vGap = line.y - meta.lastBottom;
            if (vGap < -minH * 0.45f || vGap > maxGap) continue;

            const float blkRight = blk.x + blk.w;
            const float blkCx    = blk.x + blk.w * 0.5f;
            const float lastCx   = (meta.lastX + meta.lastRight) * 0.5f;

            const bool horizOverlap = (line.x <= std::max(blkRight, meta.lastRight) + 0.020f) &&
                                      (lineRight >= std::min(blk.x, meta.lastX) - 0.020f);
            if (!horizOverlap) continue;

            const bool alignedLeft   = (std::abs(line.x - meta.lastX) <= 0.065f) || (std::abs(line.x - blk.x) <= 0.055f);
            const bool alignedCenter = (std::abs(lineCx - lastCx) <= 0.070f) || (std::abs(lineCx - blkCx) <= 0.065f);
            const bool tuckedInside  = (line.x >= blk.x - 0.025f && lineRight <= blkRight + 0.035f);
            if (!alignedLeft && !alignedCenter && !tuckedInside) continue;

            bool shouldMerge = false;
            if (lineStartsCont) {
                // Küçük harfle veya devam noktalama işaretiyle başlayan satır -> kesinlikle üst cümlenin devamı!
                shouldMerge = true;
            } else if (!endsWithSentenceStop(blk.text)) {
                // Üst satır cümle bitirmemiş! Sadece konuşmacı adı ("Freya"), yeni etiket veya ayrı kısa menü butonu değilse birleştir!
                const bool bothShortMenu = (blk.lineCount == 1 && blk.text.size() < 15 && line.text.size() < 15 &&
                                            vGap > maxH * 0.30f);
                const bool speakerAboveDialogue = (blk.lineCount == 1 && isLikelySpeakerName(blk.text) &&
                                                   (blk.w < line.w * 0.60f || line.text.size() >= 10 || vGap > maxH * 0.20f));
                if (!lineIsTag && !bothShortMenu && !speakerAboveDialogue) {
                    shouldMerge = true;
                }
            } else {
                // Üst satır '.' / '!' / '?' ile bitmiş olsa bile aynı paragraftaki sıkı devam cümlesini birleştir!
                if (!lineIsTag && vGap <= maxH * 0.55f &&
                    (blk.text.size() >= 20 || blk.lineCount >= 2) &&
                    (std::abs(line.x - meta.lastX) <= 0.050f || std::abs(line.x - blk.x) <= 0.045f)) {
                    shouldMerge = true;
                }
            }

            if (shouldMerge) {
                const float newX = std::min(blk.x, line.x);
                const float newY = std::min(blk.y, line.y);
                const float newR = std::max(blkRight, lineRight);
                const float newB = std::max(blk.y + blk.h, line.y + line.h);
                blk.x = newX;
                blk.y = newY;
                blk.w = newR - newX;
                blk.h = newB - newY;
                blk.lineCount += std::max(1, line.lineCount);
                if (!blk.text.empty() && blk.text.back() != ' ') blk.text += " ";
                blk.text += line.text;
                meta.lastX      = line.x;
                meta.lastRight  = lineRight;
                meta.lastBottom = line.y + line.h;
                meta.lastH      = lineH;
                didMerge = true;
                break;
            }
        }
        if (!didMerge) {
            merged.push_back(line);
            metas.push_back({line.x, lineRight, line.y + line.h, lineH});
        }
    }
    return merged;
}

// OCR.space yanıtından Satırları ve Bounding Box'ları çek (büyük yatay boşluklu sütunları ayrı kutulara böl!)
static std::vector<OcrWord> ocrSpaceExtractLines(const char* jsonBody, int imgWidth, int imgHeight) {
    std::vector<OcrWord> words;
    if (!jsonBody || !*jsonBody) return words;
    cJSON* root = cJSON_Parse(jsonBody);
    if (!root) return words;

    const float denomW = (imgWidth > 0) ? static_cast<float>(imgWidth) : 1280.0f;
    const float denomH = (imgHeight > 0) ? static_cast<float>(imgHeight) : 720.0f;

    cJSON* parsedResults = cJSON_GetObjectItem(root, "ParsedResults");
    if (cJSON_IsArray(parsedResults) && cJSON_GetArraySize(parsedResults) > 0) {
        cJSON* result0 = cJSON_GetArrayItem(parsedResults, 0);
        cJSON* textOverlay = cJSON_GetObjectItem(result0, "TextOverlay");
        if (textOverlay) {
            cJSON* lines = cJSON_GetObjectItem(textOverlay, "Lines");
            if (cJSON_IsArray(lines)) {
                int lineCount = cJSON_GetArraySize(lines);
                for (int i = 0; i < lineCount; ++i) {
                    cJSON* line = cJSON_GetArrayItem(lines, i);
                    cJSON* minTop = cJSON_GetObjectItem(line, "MinTop");
                    cJSON* maxHeight = cJSON_GetObjectItem(line, "MaxHeight");
                    cJSON* wordsArr = cJSON_GetObjectItem(line, "Words");

                    if (minTop && maxHeight && cJSON_IsArray(wordsArr)) {
                        int wordCount = cJSON_GetArraySize(wordsArr);
                        if (wordCount <= 0) continue;

                        struct RawTok {
                            float l, r, t, h;
                            std::string txt;
                        };
                        std::vector<RawTok> toks;
                        toks.reserve(static_cast<size_t>(wordCount));
                        const float lineTop = static_cast<float>(minTop->valuedouble);
                        const float lineH   = std::max(8.0f, static_cast<float>(maxHeight->valuedouble));

                        for (int j = 0; j < wordCount; ++j) {
                            cJSON* wObj  = cJSON_GetArrayItem(wordsArr, j);
                            cJSON* wTxt  = cJSON_GetObjectItem(wObj, "WordText");
                            cJSON* left  = cJSON_GetObjectItem(wObj, "Left");
                            cJSON* top   = cJSON_GetObjectItem(wObj, "Top");
                            cJSON* width = cJSON_GetObjectItem(wObj, "Width");
                            cJSON* hgt   = cJSON_GetObjectItem(wObj, "Height");
                            if (wTxt && cJSON_IsString(wTxt) && left && width) {
                                std::string t = trimWhitespace(wTxt->valuestring);
                                if (t.empty()) continue;
                                float l = static_cast<float>(left->valuedouble);
                                float w = static_cast<float>(width->valuedouble);
                                float wt = top ? static_cast<float>(top->valuedouble) : lineTop;
                                float wh = (hgt && hgt->valuedouble > 2.0) ? static_cast<float>(hgt->valuedouble) : lineH;
                                toks.push_back({l, l + w, wt, wh, std::move(t)});
                            }
                        }

                        if (toks.empty()) continue;
                        std::sort(toks.begin(), toks.end(), [](const RawTok& a, const RawTok& b) {
                            return a.l < b.l;
                        });

                        // Aynı satırda iki sütun arasında geniş boşluk (> 2.2x harf yüksekliği) varsa AYRI kutu yap!
                        const float splitGap = std::max(lineH * 2.2f, 28.0f);
                        size_t segStart = 0;
                        while (segStart < toks.size()) {
                            float segL = toks[segStart].l;
                            float segR = toks[segStart].r;
                            float segT = toks[segStart].t;
                            float segB = toks[segStart].t + toks[segStart].h;
                            std::string segTxt = toks[segStart].txt;

                            size_t k = segStart + 1;
                            while (k < toks.size()) {
                                float gap = toks[k].l - segR;
                                if (gap > splitGap) break;
                                segR = std::max(segR, toks[k].r);
                                segT = std::min(segT, toks[k].t);
                                segB = std::max(segB, toks[k].t + toks[k].h);
                                segTxt += " ";
                                segTxt += toks[k].txt;
                                ++k;
                            }

                            std::string cleanSeg = trimWhitespace(segTxt);
                            if (!cleanSeg.empty()) {
                                OcrWord w;
                                w.text = std::move(cleanSeg);
                                w.x = std::clamp(segL / denomW, 0.0f, 1.0f);
                                w.y = std::clamp(segT / denomH, 0.0f, 1.0f);
                                w.w = std::clamp((segR - segL) / denomW, 0.01f, 1.0f - w.x);
                                w.h = std::clamp((segB - segT) / denomH, 0.01f, 1.0f - w.y);
                                words.push_back(std::move(w));
                            }
                            segStart = k;
                        }
                    }
                }
            }
        }
    }
    cJSON_Delete(root);
    return mergeNearbyOcrLines(std::move(words));
}

// ═══════════════════════════════════════════════════════════════════════════
// SIFIR-DOM AKISLI GOOGLE VISION JSON TARAYICI (cJSON_Parse 3-4MB OOM FIX!)
// ═══════════════════════════════════════════════════════════════════════════
struct VisionJsonCursor {
    const char* s;
    size_t len;
    size_t pos = 0;

    void skipWs() {
        while (pos < len) {
            char c = s[pos];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') ++pos;
            else break;
        }
    }

    bool consume(char ch) {
        skipWs();
        if (pos < len && s[pos] == ch) { ++pos; return true; }
        return false;
    }

    static int hexVal(char c) {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    }

    static void appendUtf8(std::string& out, uint32_t cp) {
        if (cp <= 0x7F) {
            out += static_cast<char>(cp);
        } else if (cp <= 0x7FF) {
            out += static_cast<char>(0xC0 | ((cp >> 6) & 0x1F));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        } else if (cp <= 0xFFFF) {
            out += static_cast<char>(0xE0 | ((cp >> 12) & 0x0F));
            out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        } else if (cp <= 0x10FFFF) {
            out += static_cast<char>(0xF0 | ((cp >> 18) & 0x07));
            out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
            out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        }
    }

    bool parseHex4(uint32_t& out) {
        if (pos + 4 > len) return false;
        uint32_t v = 0;
        for (int i = 0; i < 4; ++i) {
            int h = hexVal(s[pos + i]);
            if (h < 0) return false;
            v = (v << 4) | static_cast<uint32_t>(h);
        }
        pos += 4;
        out = v;
        return true;
    }

    bool parseString(std::string& out) {
        skipWs();
        if (pos >= len || s[pos] != '"') return false;
        ++pos;
        out.clear();
        while (pos < len) {
            char c = s[pos++];
            if (c == '"') return true;
            if (c == '\\' && pos < len) {
                char esc = s[pos++];
                switch (esc) {
                    case '"':  out += '"'; break;
                    case '\\': out += '\\'; break;
                    case '/':  out += '/'; break;
                    case 'b':  out += '\b'; break;
                    case 'f':  out += '\f'; break;
                    case 'n':  out += '\n'; break;
                    case 'r':  out += '\r'; break;
                    case 't':  out += '\t'; break;
                    case 'u': {
                        uint32_t cp = 0;
                        if (parseHex4(cp)) {
                            // UTF-16 surrogate pair
                            if (cp >= 0xD800 && cp <= 0xDBFF && pos + 6 <= len && s[pos] == '\\' && s[pos + 1] == 'u') {
                                pos += 2;
                                uint32_t lo = 0;
                                if (parseHex4(lo) && lo >= 0xDC00 && lo <= 0xDFFF) {
                                    cp = 0x10000 + (((cp - 0xD800) << 10) | (lo - 0xDC00));
                                }
                            }
                            appendUtf8(out, cp);
                        }
                        break;
                    }
                    default: out += esc; break;
                }
            } else {
                out += c;
            }
        }
        return false;
    }

    void skipString() {
        skipWs();
        if (pos >= len || s[pos] != '"') return;
        ++pos;
        while (pos < len) {
            char c = s[pos++];
            if (c == '"') return;
            if (c == '\\' && pos < len) ++pos;
        }
    }

    bool parseNumber(double& out) {
        skipWs();
        if (pos >= len) return false;
        char* end = nullptr;
        out = std::strtod(s + pos, &end);
        if (end == s + pos) return false;
        pos = static_cast<size_t>(end - s);
        return true;
    }

    // İteratif değer atlama (özyineleme stack taşması sıfır, RAM kullanımı 0 byte!)
    void skipValue() {
        skipWs();
        if (pos >= len) return;
        char c = s[pos];
        if (c == '"') {
            skipString();
            return;
        }
        if (c == '{' || c == '[') {
            int depth = 0;
            while (pos < len) {
                char ch = s[pos++];
                if (ch == '"') {
                    while (pos < len) {
                        char sc = s[pos++];
                        if (sc == '"') break;
                        if (sc == '\\' && pos < len) ++pos;
                    }
                } else if (ch == '{' || ch == '[') {
                    ++depth;
                } else if (ch == '}' || ch == ']') {
                    if (--depth <= 0) return;
                }
            }
            return;
        }
        // number, true, false, null
        const size_t startPos = pos;
        while (pos < len) {
            char ch = s[pos];
            if (ch == ',' || ch == '}' || ch == ']' || ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') break;
            ++pos;
        }
        if (pos == startPos && pos < len) ++pos;
    }

    bool parseBoundingBox(float pageW, float pageH, float& ox, float& oy, float& ow, float& oh) {
        if (!consume('{')) { skipValue(); return false; }
        bool hasVerts = false;
        float minX = 1e9f, minY = 1e9f, maxX = -1e9f, maxY = -1e9f;
        std::string key;
        while (pos < len) {
            if (consume('}')) break;
            if (!parseString(key) || !consume(':')) { skipValue(); break; }
            if (key == "vertices") {
                if (consume('[')) {
                    while (pos < len) {
                        if (consume(']')) break;
                        const size_t stepPos = pos;
                        if (consume('{')) {
                            float vx = 0.0f, vy = 0.0f;
                            std::string vk;
                            while (pos < len) {
                                if (consume('}')) break;
                                if (!parseString(vk) || !consume(':')) { skipValue(); break; }
                                double num = 0.0;
                                if (vk == "x" && parseNumber(num)) vx = static_cast<float>(num);
                                else if (vk == "y" && parseNumber(num)) vy = static_cast<float>(num);
                                else skipValue();
                                consume(',');
                            }
                            if (vx < minX) minX = vx;
                            if (vy < minY) minY = vy;
                            if (vx > maxX) maxX = vx;
                            if (vy > maxY) maxY = vy;
                            hasVerts = true;
                        } else {
                            skipValue();
                        }
                        consume(',');
                        if (pos == stepPos && pos < len) ++pos;
                    }
                } else {
                    skipValue();
                }
            } else {
                skipValue();
            }
            consume(',');
        }
        if (!hasVerts || minX > maxX || minY > maxY) return false;
        ox = std::clamp(minX / pageW, 0.0f, 1.0f);
        oy = std::clamp(minY / pageH, 0.0f, 1.0f);
        ow = std::clamp((maxX - minX) / pageW, 0.01f, 1.0f - ox);
        oh = std::clamp((maxY - minY) / pageH, 0.01f, 1.0f - oy);
        return true;
    }

    struct VisionWordTok {
        std::string text;
        bool hasBox = false;
        bool addSpaceAfter = false;
        bool lineBreakAfter = false;
        float x = 0, y = 0, w = 0, h = 0;
    };

    void parseSymbol(std::string& wordText, bool& addSpaceAfter, bool& lineBreakAfter) {
        if (!consume('{')) { skipValue(); return; }
        std::string symText;
        std::string brkType;
        std::string key;
        while (pos < len) {
            if (consume('}')) break;
            if (!parseString(key) || !consume(':')) { skipValue(); break; }
            if (key == "text") {
                parseString(symText);
            } else if (key == "property") {
                if (consume('{')) {
                    std::string pk;
                    while (pos < len) {
                        if (consume('}')) break;
                        if (!parseString(pk) || !consume(':')) { skipValue(); break; }
                        if (pk == "detectedBreak" && consume('{')) {
                            std::string bk;
                            while (pos < len) {
                                if (consume('}')) break;
                                if (!parseString(bk) || !consume(':')) { skipValue(); break; }
                                if (bk == "type") parseString(brkType);
                                else skipValue();
                                consume(',');
                            }
                        } else {
                            skipValue();
                        }
                        consume(',');
                    }
                } else {
                    skipValue();
                }
            } else {
                skipValue();
            }
            consume(',');
        }
        wordText += symText;
        if (brkType == "SPACE" || brkType == "SURE_SPACE") {
            addSpaceAfter = true;
        } else if (brkType == "EOL_SURE_SPACE" || brkType == "LINE_BREAK") {
            addSpaceAfter = true;
            lineBreakAfter = true;
        }
    }

    void parseWord(float pageW, float pageH, VisionWordTok& outWord) {
        if (!consume('{')) { skipValue(); return; }
        std::string key;
        while (pos < len) {
            if (consume('}')) break;
            if (!parseString(key) || !consume(':')) { skipValue(); break; }
            if (key == "boundingBox") {
                outWord.hasBox = parseBoundingBox(pageW, pageH, outWord.x, outWord.y, outWord.w, outWord.h);
            } else if (key == "symbols" && consume('[')) {
                while (pos < len) {
                    if (consume(']')) break;
                    const size_t stepPos = pos;
                    parseSymbol(outWord.text, outWord.addSpaceAfter, outWord.lineBreakAfter);
                    consume(',');
                    if (pos == stepPos && pos < len) ++pos;
                }
            } else {
                skipValue();
            }
            consume(',');
        }
        outWord.text = trimWhitespace(outWord.text);
    }

    void parseParagraph(float pageW, float pageH,
                        bool hasBlkBox, float bx, float by, float bw, float bh,
                        std::vector<OcrWord>& out) {
        if (!consume('{')) { skipValue(); return; }
        bool hasPBox = false;
        float px = 0, py = 0, pw = 0, ph = 0;
        std::vector<VisionWordTok> pWords;
        std::string key;
        while (pos < len) {
            if (consume('}')) break;
            if (!parseString(key) || !consume(':')) { skipValue(); break; }
            if (key == "boundingBox") {
                hasPBox = parseBoundingBox(pageW, pageH, px, py, pw, ph);
            } else if (key == "words" && consume('[')) {
                while (pos < len) {
                    if (consume(']')) break;
                    const size_t stepPos = pos;
                    VisionWordTok wt;
                    parseWord(pageW, pageH, wt);
                    if (!wt.text.empty() && pWords.size() < 256) {
                        pWords.push_back(std::move(wt));
                    }
                    consume(',');
                    if (pos == stepPos && pos < len) ++pos;
                }
            } else {
                skipValue();
            }
            consume(',');
        }
        if (pWords.empty() || out.size() >= 80) return;

        // 1) Paragraf içindeki kelimeleri GERÇEK GÖRSEL SATIRLARA ayır:
        //    EOL_SURE_SPACE / LINE_BREAK veya dikey Y sıçraması olduğunda yeni satır başlat!
        size_t idx = 0;
        while (idx < pWords.size() && out.size() < 80) {
            size_t lineStart = idx;
            bool   lineHasBox = pWords[idx].hasBox;
            float  lineTop    = pWords[idx].y;
            float  lineBottom = pWords[idx].y + pWords[idx].h;
            float  lineRight  = pWords[idx].x + pWords[idx].w;
            float  refH       = std::max(0.01f, pWords[idx].h);

            size_t next = idx + 1;
            while (next < pWords.size() && !pWords[next - 1].lineBreakAfter) {
                const auto& nw = pWords[next];
                if (lineHasBox && nw.hasBox) {
                    const float curH = std::max(0.01f, std::min(refH, nw.h));
                    const bool jumpedDown = (nw.y > lineBottom - curH * 0.35f);
                    const bool wrappedLeft = (nw.x + nw.w < lineRight - curH * 0.60f) &&
                                             (nw.y > lineTop + curH * 0.35f);
                    if (jumpedDown || wrappedLeft) break;
                    lineTop    = std::min(lineTop, nw.y);
                    lineBottom = std::max(lineBottom, nw.y + nw.h);
                    lineRight  = std::max(lineRight, nw.x + nw.w);
                    refH       = std::max(refH, nw.h);
                } else if (nw.hasBox) {
                    lineHasBox = true;
                    lineTop    = nw.y;
                    lineBottom = nw.y + nw.h;
                    lineRight  = nw.x + nw.w;
                    refH       = std::max(0.01f, nw.h);
                }
                ++next;
            }

            // 2) Aynı görsel satırda iki sütun arasında geniş yatay boşluk (> 2.2x harf yüksekliği) varsa AYRI kutu yap!
            const float splitGap = std::max(refH * 2.2f, 0.025f);
            size_t segStart = lineStart;
            while (segStart < next && out.size() < 80) {
                bool  segHasBox = pWords[segStart].hasBox;
                float segL = pWords[segStart].x;
                float segR = pWords[segStart].x + pWords[segStart].w;
                float segT = pWords[segStart].y;
                float segB = pWords[segStart].y + pWords[segStart].h;
                std::string segTxt = pWords[segStart].text;

                size_t k = segStart + 1;
                while (k < next) {
                    const auto& prevW = pWords[k - 1];
                    const auto& curW  = pWords[k];
                    if (segHasBox && curW.hasBox) {
                        const float gap = curW.x - segR;
                        if (gap > splitGap) break;
                    }
                    if (prevW.addSpaceAfter && !segTxt.empty() && segTxt.back() != ' ') {
                        segTxt += ' ';
                    }
                    segTxt += curW.text;
                    if (curW.hasBox) {
                        if (!segHasBox) {
                            segHasBox = true;
                            segL = curW.x; segR = curW.x + curW.w;
                            segT = curW.y; segB = curW.y + curW.h;
                        } else {
                            segL = std::min(segL, curW.x);
                            segR = std::max(segR, curW.x + curW.w);
                            segT = std::min(segT, curW.y);
                            segB = std::max(segB, curW.y + curW.h);
                        }
                    }
                    ++k;
                }

                std::string cleanSeg = trimWhitespace(segTxt);
                if (!cleanSeg.empty()) {
                    OcrWord item;
                    item.text = std::move(cleanSeg);
                    item.lineCount = 1;
                    if (segHasBox) {
                        item.x = std::clamp(segL, 0.0f, 1.0f);
                        item.y = std::clamp(segT, 0.0f, 1.0f);
                        item.w = std::clamp(segR - segL, 0.01f, 1.0f - item.x);
                        item.h = std::clamp(segB - segT, 0.01f, 1.0f - item.y);
                    } else if (hasPBox) {
                        item.x = px; item.y = py; item.w = pw; item.h = ph;
                    } else if (hasBlkBox) {
                        item.x = bx; item.y = by; item.w = bw; item.h = bh;
                    } else {
                        item.x = 0.05f; item.y = 0.05f; item.w = 0.9f; item.h = 0.1f;
                    }
                    out.push_back(std::move(item));
                }
                segStart = k;
            }
            idx = next;
        }
    }

    void parseBlock(float pageW, float pageH, std::vector<OcrWord>& out) {
        if (!consume('{')) { skipValue(); return; }
        bool hasBBox = false;
        float bx = 0, by = 0, bw = 0, bh = 0;
        std::string key;
        while (pos < len) {
            if (consume('}')) break;
            if (!parseString(key) || !consume(':')) { skipValue(); break; }
            if (key == "boundingBox") {
                hasBBox = parseBoundingBox(pageW, pageH, bx, by, bw, bh);
            } else if (key == "paragraphs" && consume('[')) {
                while (pos < len) {
                    if (consume(']')) break;
                    const size_t stepPos = pos;
                    parseParagraph(pageW, pageH, hasBBox, bx, by, bw, bh, out);
                    consume(',');
                    if (pos == stepPos && pos < len) ++pos;
                }
            } else {
                skipValue();
            }
            consume(',');
        }
    }

    void parsePage(int imgW, int imgH, std::vector<OcrWord>& out) {
        if (!consume('{')) { skipValue(); return; }
        float pageW = (imgW > 0) ? static_cast<float>(imgW) : 1280.0f;
        float pageH = (imgH > 0) ? static_cast<float>(imgH) : 720.0f;
        std::string key;
        while (pos < len) {
            if (consume('}')) break;
            if (!parseString(key) || !consume(':')) { skipValue(); break; }
            if (key == "width") {
                double v = 0;
                if (parseNumber(v) && v > 0) pageW = static_cast<float>(v);
            } else if (key == "height") {
                double v = 0;
                if (parseNumber(v) && v > 0) pageH = static_cast<float>(v);
            } else if (key == "blocks" && consume('[')) {
                while (pos < len) {
                    if (consume(']')) break;
                    const size_t stepPos = pos;
                    parseBlock(pageW, pageH, out);
                    consume(',');
                    if (pos == stepPos && pos < len) ++pos;
                }
            } else {
                skipValue();
            }
            consume(',');
        }
    }
};

// Google Vision DOCUMENT_TEXT_DETECTION yanıtından sıfır-DOM tarayıcı ile paragrafları çek
static std::vector<OcrWord> googleVisionExtractWords(const char* jsonBody, size_t jsonLen, int imgWidth, int imgHeight) {
    std::vector<OcrWord> resultLines;
    if (!jsonBody || jsonLen == 0) return resultLines;

    // Doğrudan "fullTextAnnotation" anahtarına atla -> textAnnotations'ı hiç tarama / DOM açma!
    const char* ftaPtr = std::strstr(jsonBody, "\"fullTextAnnotation\"");
    if (ftaPtr) {
        const char* colonPtr = std::strchr(ftaPtr + 20, ':');
        if (colonPtr) {
            size_t startPos = static_cast<size_t>((colonPtr + 1) - jsonBody);
            VisionJsonCursor cur{jsonBody, jsonLen, startPos};
            if (cur.consume('{')) {
                std::string key;
                while (cur.pos < cur.len) {
                    if (cur.consume('}')) break;
                    if (!cur.parseString(key) || !cur.consume(':')) { cur.skipValue(); break; }
                    if (key == "pages" && cur.consume('[')) {
                        while (cur.pos < cur.len) {
                            if (cur.consume(']')) break;
                            cur.parsePage(imgWidth, imgHeight, resultLines);
                            cur.consume(',');
                        }
                    } else {
                        cur.skipValue();
                    }
                    cur.consume(',');
                }
            }
        }
    }

    // Fallback: fullTextAnnotation boşsa ilk "description" alanını satırlara böl
    if (resultLines.empty()) {
        const char* descPtr = std::strstr(jsonBody, "\"description\"");
        if (descPtr) {
            const char* colonPtr = std::strchr(descPtr + 13, ':');
            if (colonPtr) {
                size_t startPos = static_cast<size_t>((colonPtr + 1) - jsonBody);
                VisionJsonCursor cur{jsonBody, jsonLen, startPos};
                std::string fullText;
                if (cur.parseString(fullText) && !fullText.empty()) {
                    size_t pos = 0;
                    float dummyY = 0.05f;
                    while ((pos = fullText.find('\n')) != std::string::npos && resultLines.size() < 80) {
                        std::string lineText = trimWhitespace(fullText.substr(0, pos));
                        if (!lineText.empty()) {
                            OcrWord w;
                            w.text = std::move(lineText);
                            w.x = 0.05f; w.y = std::min(dummyY, 0.9f); w.w = 0.9f; w.h = 0.08f;
                            resultLines.push_back(std::move(w));
                            dummyY += 0.09f;
                        }
                        fullText.erase(0, pos + 1);
                    }
                    std::string tail = trimWhitespace(fullText);
                    if (!tail.empty() && resultLines.size() < 80) {
                        OcrWord w;
                        w.text = std::move(tail);
                        w.x = 0.05f; w.y = std::min(dummyY, 0.9f); w.w = 0.9f; w.h = 0.08f;
                        resultLines.push_back(std::move(w));
                    }
                }
            }
        }
    }

    // Google Vision'ın 2 ayrı paragrafa böldüğü yarım diyalog satırlarını akıllıca birleştir!
    return mergeNearbyOcrLines(std::move(resultLines));
}

static bool isRetryableHttpStatus(long code) {
    return code == 0 || code == 408 || code == 500 || code == 502 || code == 503 || code == 504;
}

static void sleepRetryInterruptibleMs(u64 ms) {
    for (u64 elapsed = 0; elapsed < ms && !HttpClient::isCancelled(); elapsed += 50) {
        svcSleepThread(50'000'000ULL);
    }
}

static std::string extractOcrSpaceError(const char* jsonBody) {
    if (!jsonBody || !*jsonBody) return {};
    cJSON* root = cJSON_Parse(jsonBody);
    if (!root) return {};
    std::string out;
    cJSON* errMsg = cJSON_GetObjectItem(root, "ErrorMessage");
    if (cJSON_IsArray(errMsg) && cJSON_GetArraySize(errMsg) > 0) {
        cJSON* first = cJSON_GetArrayItem(errMsg, 0);
        if (first && cJSON_IsString(first) && first->valuestring) {
            out = trimWhitespace(first->valuestring);
        }
    } else if (errMsg && cJSON_IsString(errMsg) && errMsg->valuestring) {
        out = trimWhitespace(errMsg->valuestring);
    }
    if (out.empty()) {
        cJSON* det = cJSON_GetObjectItem(root, "ErrorDetails");
        if (det && cJSON_IsString(det) && det->valuestring) {
            out = trimWhitespace(det->valuestring);
        }
    }
    cJSON_Delete(root);
    return out;
}

namespace Ocr {

OcrResult runOcrSpace(NothrowByteBuffer jpegData, const std::string& apiKey,
                      int imgWidth, int imgHeight) {
    OcrResult result;
    if (jpegData.empty()) {
        result.errorMsgTR = "OCR Hatası: Ekran görüntüsü boş";
        result.errorMsgEN = "OCR Error: Screenshot is empty";
        return result;
    }

    const std::string url = "https://api.ocr.space/parse/image";
    std::string ocrLang = "auto";
    std::string ocrEngine = "2";

    std::string keyToUse = apiKey.empty() ? "helloworld" : apiKey;
    HttpResponse resp;
    for (int retry = 0; retry < 2; retry++) {
        resp = HttpClient::postMultipart(
            url,
            jpegData.data(),
            jpegData.size(),
            "file",
            "screenshot.jpg",
            {
                {"apikey",        keyToUse},
                {"language",      ocrLang},
                {"isTable",       "false"},
                {"scale",         "false"}, // 720p Switch metninde 1:1 piksel koordinatı + ~1 sn daha hızlı!
                {"OCREngine",     ocrEngine},
                {"isOverlayRequired", "true"}  // Bounding box için true
            }
        );

        if (resp.ok() || resp.body.oom || HttpClient::isCancelled() || !isRetryableHttpStatus(resp.statusCode)) {
            break;
        }
        if (retry + 1 < 2) sleepRetryInterruptibleMs(600);
    }

    // JPEG belleğini JSON parse'dan önce HEMEN boşalt
    jpegData.clear();

    if (!resp.ok()) {
        if (resp.statusCode == 0) {
            result.errorMsgTR = "OCR.Space Hatası: Bağlantı kurulamadı — " + resp.errorStr;
            result.errorMsgEN = "OCR.Space Error: Could not connect — " + resp.errorStr;
        } else if (resp.statusCode == 408) {
            result.errorMsgTR = "OCR.Space Hatası: İstek zaman aşımına uğradı (HTTP 408) — görüntü çok büyük olabilir";
            result.errorMsgEN = "OCR.Space Error: Request timed out (HTTP 408) — image might be too large";
        } else if (resp.statusCode == 429) {
            UsageTracker::markOcrSpaceExhausted();
            result.errorMsgTR = "OCR.Space Hatası: Günlük istek sınırı doldu (HTTP 429) — ücretsiz plan: günde 500 istek";
            result.errorMsgEN = "OCR.Space Error: Daily limit reached (HTTP 429) — free plan: 500 requests/day";
        } else if (resp.statusCode == 500) {
            result.errorMsgTR = "OCR.Space Hatası: Sunucu hatası (HTTP 500) — daha sonra tekrar deneyin";
            result.errorMsgEN = "OCR.Space Error: Server error (HTTP 500) — try again later";
        } else if (resp.statusCode == 503) {
            result.errorMsgTR = "OCR.Space Hatası: Servis geçici olarak kullanılamıyor (HTTP 503)";
            result.errorMsgEN = "OCR.Space Error: Service unavailable (HTTP 503)";
        } else {
            result.errorMsgTR = "OCR.Space Hatası: HTTP " + std::to_string(resp.statusCode);
            result.errorMsgEN = "OCR.Space Error: HTTP " + std::to_string(resp.statusCode);
        }
        return result;
    }

    UsageTracker::addOcrSpaceRequest(1);
    result.words = ocrSpaceExtractLines(resp.body.c_str(), imgWidth, imgHeight);
    if (result.words.empty()) {
        std::string errStr = extractOcrSpaceError(resp.body.c_str());
        if (!errStr.empty()) {
            result.errorMsgTR = "OCR.Space Hatası: " + errStr;
            result.errorMsgEN = "OCR.Space Error: " + errStr;
        } else {
            std::string parsed = trimWhitespace(jsonExtract(resp.body.c_str(), resp.body.size(), "ParsedText"));
            if (!parsed.empty()) {
                OcrWord w;
                w.text = parsed;
                w.x = 0.05f; w.y = 0.1f; w.w = 0.9f; w.h = 0.8f;
                result.words.push_back(w);
                result.fullText = parsed;
                result.success = true;
                return result;
            } else {
                result.noText = true;
                result.errorMsgTR = "OCR.Space: Görüntüde metin bulunamadı";
                result.errorMsgEN = "OCR.Space: No text found in image";
            }
        }
        return result;
    }

    for (const auto& w : result.words) {
        result.fullText += w.text + "\n";
    }

    result.success = true;
    return result;
}

OcrResult runGoogleVision(NothrowByteBuffer jpegData,
                          const std::string& apiKey,
                          int imgWidth, int imgHeight) {
    OcrResult result;
    if (jpegData.empty() || apiKey.empty()) {
        result.errorMsgTR = "OCR Hatası: JPEG verisi veya Vision API key eksik";
        result.errorMsgEN = "OCR Error: JPEG data or Vision API key missing";
        return result;
    }

    static const char* prefix = "{\"requests\":[{\"image\":{\"content\":\"";
    static const char* suffix = "\"},\"features\":[{\"type\":\"DOCUMENT_TEXT_DETECTION\"}]}]}";
    // fields maskesi: kelime kutuları dahil, sembol kutularını & textAnnotations'ı kes -> satır-satır tam hiza + 10x hızlı!
    std::string url = "https://vision.googleapis.com/v1/images:annotate?key=" + apiKey +
        "&fields=responses(error,fullTextAnnotation(pages(width,height,blocks(boundingBox,paragraphs(boundingBox,words(boundingBox,symbols(text,property/detectedBreak/type)))))))";

    // Sıfır ekstra RAM kopyalı akışlı Base64 yükleme (~400 KB Base64 tamponu HİÇ ayrılmaz!)
    HttpResponse resp;
    for (int retry = 0; retry < 2; retry++) {
        resp = HttpClient::postBase64JsonStream(
            url, prefix, jpegData.data(), jpegData.size(), suffix,
            {"Content-Type: application/json"});
        if (resp.ok() || resp.body.oom || HttpClient::isCancelled() || !isRetryableHttpStatus(resp.statusCode)) {
            break;
        }
        if (retry + 1 < 2) sleepRetryInterruptibleMs(600);
    }

    // JPEG hafızasını yanıt işlenmeden HEMEN boşalt
    jpegData.clear();

    if (!resp.ok()) {
        if (resp.statusCode == 0) {
            result.errorMsgTR = "Google Vision Hatası: Bağlantı kurulamadı — " + resp.errorStr;
            result.errorMsgEN = "Google Vision Error: Could not connect — " + resp.errorStr;
        } else if (resp.statusCode == 400) {
            result.errorMsgTR = "Google Vision Hatası: Geçersiz istek (HTTP 400) — API key formatı yanlış?";
            result.errorMsgEN = "Google Vision Error: Invalid request (HTTP 400) — wrong API key format?";
        } else if (resp.statusCode == 401) {
            result.errorMsgTR = "Google Vision Hatası: Kimlik doğrulama başarısız (HTTP 401) — API key geçersiz";
            result.errorMsgEN = "Google Vision Error: Auth failed (HTTP 401) — API key invalid";
        } else if (resp.statusCode == 403) {
            result.errorMsgTR = "Google Vision Hatası: Erişim reddedildi (HTTP 403) — Vision API etkinleştirilmemiş?";
            result.errorMsgEN = "Google Vision Error: Access denied (HTTP 403) — Vision API not enabled?";
        } else if (resp.statusCode == 429) {
            UsageTracker::markVisionExhausted();
            result.errorMsgTR = "Google Vision Hatası: İstek sınırı aşıldı (HTTP 429) — kota doldu";
            result.errorMsgEN = "Google Vision Error: Request limit exceeded (HTTP 429) — quota reached";
        } else if (resp.statusCode == 500) {
            result.errorMsgTR = "Google Vision Hatası: Google sunucu hatası (HTTP 500) — daha sonra tekrar deneyin";
            result.errorMsgEN = "Google Vision Error: Google server error (HTTP 500) — try again later";
        } else if (resp.statusCode == 503) {
            result.errorMsgTR = "Google Vision Hatası: Servis geçici olarak kullanılamıyor (HTTP 503)";
            result.errorMsgEN = "Google Vision Error: Service unavailable (HTTP 503)";
        } else {
            result.errorMsgTR = "Google Vision Hatası: HTTP " + std::to_string(resp.statusCode);
            result.errorMsgEN = "Google Vision Error: HTTP " + std::to_string(resp.statusCode);
        }
        return result;
    }

    UsageTracker::addVisionRequest(1);
    result.words = googleVisionExtractWords(resp.body.c_str(), resp.body.size(), imgWidth, imgHeight);
    if (result.words.empty()) {
        std::string errorField;
        const char* errObj = std::strstr(resp.body.c_str(), "\"error\"");
        if (errObj) {
            size_t off = static_cast<size_t>(errObj - resp.body.c_str());
            errorField = jsonExtract(errObj, resp.body.size() - off, "message");
        }
        if (!errorField.empty()) {
            result.errorMsgTR = "Google Vision Hatası: " + errorField;
            result.errorMsgEN = "Google Vision Error: " + errorField;
        } else {
            result.noText = true;
            result.errorMsgTR = "Google Vision: Görüntüde metin bulunamadı";
            result.errorMsgEN = "Google Vision: No text found in image";
        }
        return result;
    }

    for (const auto& w : result.words) {
        result.fullText += w.text + "\n";
    }

    result.success = true;
    return result;
}

} // namespace Ocr
