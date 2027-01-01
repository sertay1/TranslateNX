#pragma once
#include <cstdint>
#include <cstdio>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>
#include <zlib.h>
#include "ot_shaper.hpp"
#include "rtl_shaper.hpp"

// SD karttaki unifont.bin'in sonunda duran yazı tipleri (tools/build_fonts.py ekler): Hint yazıları, Kmerce, Birmanca,
// Laoca, İbranice, Amharca, Ermenice, Gürcüce. Yalnızca ekrana gelen dilinki açılır (en büyüğü 150 KB).
// Dosya eskiyse ya da yoksa bu diller eskisi gibi unifont noktalarıyla çizilir.
namespace SdFonts {

inline const char* s_path = "sdmc:/config/translate/unifont.bin";

struct Font {
    bool                       tried = false;
    std::vector<unsigned char> data;
    OtShaper::Face             face;
    bool                       shaped = false;
};

inline std::mutex& lock() { static std::mutex m; return m; }

inline Font& loadUnsafe(int id) {
    static Font fonts[OtShaper::kScripts];
    Font& f = fonts[id];
    if (f.tried) return f;
    f.tried = true;
    std::unique_ptr<FILE, int (*)(FILE*)> file(std::fopen(s_path, "rb"), &std::fclose);
    if (!file) return f;
    constexpr long kAt = 16 + 0x10000 * 33;
    unsigned char head[8], entry[12];
    const auto u32 = [](const unsigned char* p) { return static_cast<uint32_t>(p[0]) | static_cast<uint32_t>(p[1]) << 8 | static_cast<uint32_t>(p[2]) << 16 | static_cast<uint32_t>(p[3]) << 24; };
    if (std::fseek(file.get(), kAt, SEEK_SET) != 0 || std::fread(head, 1, 8, file.get()) != 8 || std::string(head, head + 4) != "TNXF" ||
        u32(head + 4) <= static_cast<uint32_t>(id)) return f;
    if (std::fseek(file.get(), kAt + 8 + 12L * id, SEEK_SET) != 0 || std::fread(entry, 1, 12, file.get()) != 12) return f;
    const uint32_t off = u32(entry), packed = u32(entry + 4), raw = u32(entry + 8);
    if (packed == 0 || packed > 0x80000 || raw == 0 || raw > 0x80000) return f;
    std::vector<unsigned char> in(packed), out(raw);
    if (std::fseek(file.get(), static_cast<long>(off), SEEK_SET) != 0 || std::fread(in.data(), 1, packed, file.get()) != packed) return f;
    uLongf n = raw;
    if (uncompress(out.data(), &n, in.data(), packed) != Z_OK || n != raw) return f;
    f.data = std::move(out);
    f.shaped = id < OtShaper::kShaped && f.face.init(f.data.data(), f.data.size(), id);
    return f;
}

// Yazı tipinin verisi; yoksa nullptr. Program kapanana kadar bellekte kalır
inline const unsigned char* data(int id) {
    if (id < 0 || id >= OtShaper::kScripts) return nullptr;
    std::lock_guard<std::mutex> lk(lock());
    const Font& f = loadUnsafe(id);
    return f.data.empty() ? nullptr : f.data.data();
}

// Tek yazıya ait kelimeyi çizim kodlarına çevirir. Aynı kelime satır bölerken defalarca sorulur: sonuç saklanır
inline bool shape(int script, const uint32_t* cps, size_t n, std::string& out) {
    static std::unordered_map<std::string, std::string> cache;
    std::lock_guard<std::mutex> lk(lock());
    const Font& f = loadUnsafe(script);
    if (!f.shaped) return false;
    const std::string key(reinterpret_cast<const char*>(cps), n * sizeof(uint32_t));
    const auto it = cache.find(key);
    if (it != cache.end()) { out += it->second; return true; }
    if (cache.size() >= 512) cache.clear();
    std::string word;
    f.face.shape(cps, n, word);
    out += word;
    cache.emplace(key, std::move(word));
    return true;
}

} // namespace SdFonts
