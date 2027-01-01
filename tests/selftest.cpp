// TranslateNX V2.0.0 — Host self-check for real headers & critical parsers
#include "../overlay/include/rtl_shaper.hpp"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

static uint64_t hashApiKeyFnv(const std::string& key) {
    if (key.empty()) return 0;
    uint64_t h = 14695981039346656037ULL;
    for (unsigned char c : key) {
        h ^= c;
        h *= 1099511628211ULL;
    }
    return h;
}

static bool isDeepLFreeKeyTest(const std::string& apiKey) {
    if (apiKey.size() < 3) return true;
    const size_t n = apiKey.size();
    return apiKey[n - 3] == ':' &&
           (apiKey[n - 2] == 'f' || apiKey[n - 2] == 'F') &&
           (apiKey[n - 1] == 'x' || apiKey[n - 1] == 'X');
}

static bool isNewerVersionTest(const std::string& latest, const std::string& current) {
    auto parse = [](const std::string& v, int& a, int& b, int& c) {
        a = b = c = 0;
        size_t i = 0;
        while (i < v.size() && (v[i] == 'v' || v[i] == 'V' || v[i] == ' ')) ++i;
        std::sscanf(v.c_str() + i, "%d.%d.%d", &a, &b, &c);
    };
    int a1, a2, a3, b1, b2, b3;
    parse(latest, a1, a2, a3);
    parse(current, b1, b2, b3);
    if (a1 != b1) return a1 > b1;
    if (a2 != b2) return a2 > b2;
    return a3 > b3;
}

static bool isLikelySpeakerNameTest(const std::string& s) {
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

int main() {
    // 1. Real RtlShaper::shapeLineForDisplay — LTR passthrough (0 changes)
    assert(RtlShaper::shapeLineForDisplay("Ne kadar ilerledin?") == "Ne kadar ilerledin?");
    assert(RtlShaper::shapeLineForDisplay("Hello 123 (test)") == "Hello 123 (test)");

    // 2. Real RtlShaper::shapeLineForDisplay — Arabic shaping + Lam-Alef + RTL reorder + LTR digits preserved
    std::string arIn = "\xD9\x85\xD8\xB1\xD8\xAD\xD8\xA8\xD8\xA7 2026"; // "مرحبا 2026"
    std::string arOut = RtlShaper::shapeLineForDisplay(arIn);
    assert(arOut != arIn);
    assert(arOut.find("2026") != std::string::npos); // Numbers stay LTR, not "6202"!

    // Lam-Alef ligature (ل + ا -> ﻻ)
    std::string lamAlef = "\xD9\x84\xD8\xA7";
    std::string lamOut = RtlShaper::shapeLineForDisplay(lamAlef);
    assert(lamOut == "\xEF\xBB\xBB"); // U+FEFB isolated Lam-Alef

    // 3. Speaker-name guard
    assert(isLikelySpeakerNameTest("Freya") == true);
    assert(isLikelySpeakerNameTest("Officer Jorji") == true);
    assert(isLikelySpeakerNameTest("Morning, Grim.") == false);
    assert(isLikelySpeakerNameTest("But it seems like the right time") == false);

    // 4. DeepL Free vs PRO detection
    assert(isDeepLFreeKeyTest("abcd-1234:fx") == true);
    assert(isDeepLFreeKeyTest("abcd-1234:FX") == true);
    assert(isDeepLFreeKeyTest("abcd-1234-prokey") == false);

    // 5. Semver comparison
    assert(isNewerVersionTest("v2.0.1", "2.0.0") == true);
    assert(isNewerVersionTest("v2.0.0", "2.0.0") == false);
    assert(isNewerVersionTest("v1.9.9", "2.0.0") == false);
    assert(isNewerVersionTest("V2.10.0", "2.2.9") == true);

    // 6. Per-key quota reset hash sensitivity
    assert(hashApiKeyFnv("K811111111") != hashApiKeyFnv("K822222222"));
    assert(hashApiKeyFnv("") == 0);

    // 7. Downgrade detection (installed 2.0.0 vs older GitHub 1.1.0)
    assert(isNewerVersionTest("2.0.0", "1.1.0") == true);  // isOlderRelease == true
    assert(isNewerVersionTest("2.0.0", "2.0.0") == false); // same version -> reinstall OK
    assert(isNewerVersionTest("2.0.0", "2.1.0") == false); // newer available -> update OK

    std::printf("TranslateNX selftest PASSED (7/7 suites)\n");
    return 0;
}
