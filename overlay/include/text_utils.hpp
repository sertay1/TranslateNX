#pragma once
// Switch'e bağımlı olmayan metin yardımcıları (constexpr: tests/compile_time_tests.cpp derleyicide sınar)
#include <algorithm>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace TextUtils {

constexpr std::string trimEdges(const std::string& s) {
    size_t a = 0;
    while (a < s.size() && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
    size_t b = s.size();
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
    return s.substr(a, b - a);
}

constexpr std::vector<std::string> splitByMarker(const std::string& text, const std::string& delim) {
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

// MyMemory istek başına 500 bayt kabul eder. Uzun satırı kesip atmak yerine cümle/kelime sınırından böl.
constexpr std::vector<std::string> splitForByteLimit(const std::string& s, size_t limit) {
    std::vector<std::string> out;
    size_t pos = 0;
    while (s.size() - pos > limit) {
        size_t cut = 0;
        for (size_t i = pos + limit; i > pos + limit / 3; --i) {
            const char prev = s[i - 1];
            if (s[i] == ' ' && (prev == '.' || prev == '!' || prev == '?')) { cut = i; break; }
        }
        if (cut == 0) {
            const size_t sp = s.rfind(' ', pos + limit);
            if (sp != std::string::npos && sp > pos) cut = sp;
        }
        if (cut == 0) {
            cut = pos + limit;
            while (cut > pos + 1 && (static_cast<unsigned char>(s[cut]) & 0xC0u) == 0x80u) --cut; // UTF-8 ortasından kesme
        }
        out.push_back(trimEdges(s.substr(pos, cut - pos)));
        pos = cut;
    }
    out.push_back(trimEdges(s.substr(pos)));
    out.erase(std::remove_if(out.begin(), out.end(), [](const std::string& x) { return x.empty(); }), out.end());
    return out;
}

constexpr std::string decodeHtmlEntities(std::string s) {
    constexpr std::pair<std::string_view, std::string_view> kMap[] = {
        {"&#39;", "'"}, {"&quot;", "\""}, {"&lt;", "<"}, {"&gt;", ">"}, {"&#10;", " "}, {"&amp;", "&"}};
    for (const auto& [from, to] : kMap) {
        for (size_t p = s.find(from); p != std::string::npos; p = s.find(from, p + to.size())) {
            s.replace(p, from.size(), to);
        }
    }
    return s;
}

} // namespace TextUtils
