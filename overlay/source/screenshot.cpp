#include "screenshot.hpp"
#include "http_client.hpp"
#include "debug_log.hpp"
#include <switch.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <csetjmp>
#include <algorithm>
#include <cmath>
#include <mutex>
#include <jpeglib.h>

// Oyun içi oturum boyunca sabit tutulan (oturum içinde ASLA free/realloc edilmeyen) yakalama & imza havuzu.
// Tam ekran 1280x720 framebuffer açıldıktan SONRA ayrılır ve menüye dönerken serbest bırakılır ->
// hem 1280x720 FB açılışı %100 sorunsuz olur hem de 512 KB tampon oturum boyunca asla parçalanmaz!
namespace {
    uint8_t*        g_permRawJpeg    = nullptr; // 512 KB (CAPSSC_JPEG_BUFFER_SIZE); bellek parçalıysa 384/256 KB
    size_t          g_permRawCap     = 0;
    uint16_t*       g_permQSum       = nullptr; // CELLS * 4 * 2B (~41 KB)
    uint16_t*       g_permQCnt       = nullptr; // CELLS * 4 * 2B (~41 KB)
    uint32_t*       g_permStrokeSums = nullptr; // CELLS * 4B (~20 KB)
    unsigned char*  g_permRowBuf     = nullptr; // 1920 B
    unsigned char*  g_permPrevRowBuf = nullptr; // 1920 B
    FrameSignature* g_permSigs       = nullptr; // 3 * sizeof(FrameSignature) (~46 KB)
    TemporalMask*   g_permMasks      = nullptr; // 2 * sizeof(TemporalMask) (~21 KB)

    void initPermanentBuffers() {
        if (!g_permRawJpeg) {
            auto tryAlloc = [](size_t n) {
                g_permRawJpeg = static_cast<uint8_t*>(std::malloc(n));
                g_permRawCap  = g_permRawJpeg ? n : 0;
                return g_permRawJpeg != nullptr;
            };
            if (!tryAlloc(CAPSSC_JPEG_BUFFER_SIZE)) {
                HttpClient::releaseIdleMemory();
                // Oyun kareleri genelde 100-300 KB: bitişik 512 KB yoksa daha küçük tampon hiç çalışmamaktan iyidir
                if (!tryAlloc(CAPSSC_JPEG_BUFFER_SIZE) && !tryAlloc(384u * 1024u)) tryAlloc(256u * 1024u);
                DebugLog::log("RAM", "Yakalama tamponu dar bellekte ayrildi: %zuKB", g_permRawCap / 1024u);
            }
        }
        if (!g_permQSum)       g_permQSum       = static_cast<uint16_t*>(std::malloc(static_cast<size_t>(FrameSignature::CELLS) * 4u * sizeof(uint16_t)));
        if (!g_permQCnt)       g_permQCnt       = static_cast<uint16_t*>(std::malloc(static_cast<size_t>(FrameSignature::CELLS) * 4u * sizeof(uint16_t)));
        if (!g_permStrokeSums) g_permStrokeSums = static_cast<uint32_t*>(std::malloc(static_cast<size_t>(FrameSignature::CELLS) * sizeof(uint32_t)));
        if (!g_permRowBuf)     g_permRowBuf     = static_cast<unsigned char*>(std::malloc(1920));
        if (!g_permPrevRowBuf) g_permPrevRowBuf = static_cast<unsigned char*>(std::malloc(1920));
        if (!g_permSigs)       g_permSigs       = static_cast<FrameSignature*>(std::calloc(3, sizeof(FrameSignature)));
        if (!g_permMasks)      g_permMasks      = static_cast<TemporalMask*>(std::calloc(2, sizeof(TemporalMask)));
    }

    void freePermanentBuffers() {
        if (g_permRawJpeg)    { std::free(g_permRawJpeg);    g_permRawJpeg    = nullptr; g_permRawCap = 0; }
        if (g_permQSum)       { std::free(g_permQSum);       g_permQSum       = nullptr; }
        if (g_permQCnt)       { std::free(g_permQCnt);       g_permQCnt       = nullptr; }
        if (g_permStrokeSums) { std::free(g_permStrokeSums); g_permStrokeSums = nullptr; }
        if (g_permRowBuf)     { std::free(g_permRowBuf);     g_permRowBuf     = nullptr; }
        if (g_permPrevRowBuf) { std::free(g_permPrevRowBuf); g_permPrevRowBuf = nullptr; }
        if (g_permSigs)       { std::free(g_permSigs);       g_permSigs       = nullptr; }
        if (g_permMasks)      { std::free(g_permMasks);      g_permMasks      = nullptr; }
    }
}

bool LiveCaptureScratch::allocate() {
    if (ready()) return true;
    initPermanentBuffers();
    rawJpeg    = g_permRawJpeg;
    rawJpegCap = g_permRawCap;
    qSum       = g_permQSum;
    qCnt       = g_permQCnt;
    strokeSums = g_permStrokeSums;
    rowBuf     = g_permRowBuf;
    prevRowBuf = g_permPrevRowBuf;
    if (!ready()) {
        DebugLog::log("RAM", "LiveCaptureScratch::allocate basarisiz (rawJpeg=%p qSum=%p)",
                      static_cast<void*>(rawJpeg), static_cast<void*>(qSum));
        release();
        return false;
    }
    rawJpegLen = 0;
    return true;
}

void LiveCaptureScratch::release() {
    // Oturum tamponlarını burada free etme -> sadece releaseSessionBuffers() ile menüye dönerken serbest bırak!
    rawJpeg    = nullptr;
    qSum       = nullptr;
    qCnt       = nullptr;
    strokeSums = nullptr;
    rowBuf     = nullptr;
    prevRowBuf = nullptr;
    rawJpegCap = 0;
    rawJpegLen = 0;
}

namespace ScreenshotCapture {

static std::mutex g_capsscMutex;
static bool       g_capsscReady = false;

// ─── Yakalama hatasından kendiliğinden toparlanma (g_capsscMutex altında) ───
enum class CaptureFault { None, Memory, Service, Game };
static CaptureFault g_lastFault     = CaptureFault::None;
static Result       g_lastFaultRc   = 0;
static int          g_failStreak    = 0;
static u64          g_lastReopenNs  = 0;

static bool reopenCapsscLocked(const char* why) {
    const u64 nowNs = armTicksToNs(armGetSystemTick());
    if (g_lastReopenNs != 0 && nowNs - g_lastReopenNs < 1'000'000'000ULL) return g_capsscReady;
    g_lastReopenNs = nowNs;
    if (g_capsscReady) {
        capsscExit();
        g_capsscReady = false;
    }
    smInitialize(); // sayaçlıdır; açıksa yalnızca sayaç artar
    const Result rc = capsscInitialize();
    smExit();
    g_capsscReady = R_SUCCEEDED(rc);
    DebugLog::log("CAP", "caps:sc yeniden acildi (%s, %d hata): rc=0x%08X", why, g_failStreak, rc);
    if (!g_capsscReady) g_lastFaultRc = rc;
    return g_capsscReady;
}

static bool captureGameLocked(uint8_t* buf, size_t cap, u64& outSize, u64 timeoutNs) {
    outSize = 0;
    if (!buf || cap == 0) {
        g_lastFault = CaptureFault::Memory;
        return false;
    }
    if (!g_capsscReady && !reopenCapsscLocked("kapali")) {
        g_lastFault = CaptureFault::Service;
        return false;
    }
    const Result rc = capsscCaptureJpegScreenShot(&outSize, buf, cap, ViLayerStack_ApplicationForDebug,
                                                  static_cast<s64>(timeoutNs));
    if (R_SUCCEEDED(rc) && outSize > 0 && outSize <= cap) {
        if (g_failStreak >= 3) DebugLog::log("CAP", "Yakalama toparlandi (%d hatadan sonra)", g_failStreak);
        g_failStreak = 0;
        g_lastFault  = CaptureFault::None;
        return true;
    }
    outSize       = 0;
    g_lastFault   = CaptureFault::Game;
    g_lastFaultRc = rc;
    if (++g_failStreak == 1 || g_failStreak % 20 == 0) {
        DebugLog::log("CAP", "Yakalama basarisiz (%d): rc=0x%08X tampon=%zuKB", g_failStreak, rc, cap / 1024u);
    }
    if (g_failStreak >= 3) reopenCapsscLocked("ust uste hata");
    return false;
}

std::string lastCaptureError(bool english) {
    std::lock_guard<std::mutex> lk(g_capsscMutex);
    char buf[160];
    const unsigned rc = static_cast<unsigned>(g_lastFaultRc);
    if (g_lastFault == CaptureFault::Memory) {
        return english ? "Not enough memory — set Overlay Memory to 10 MB"
                       : "Ekran yakalamaya bellek yetmedi - Overlay Memory'yi 10 MB yap";
    }
    if (g_lastFault == CaptureFault::Service) {
        std::snprintf(buf, sizeof(buf), english ? "Capture service unavailable (0x%X) — retrying"
                                                : "Yakalama servisi açılamadı (0x%X), yeniden deneniyor...", rc);
    } else {
        std::snprintf(buf, sizeof(buf), english ? "The game gave no picture (0x%X) — retrying"
                                                : "Oyun görüntü vermedi (0x%X), yeniden deneniyor...", rc);
    }
    return buf;
}

void init() {
    std::lock_guard<std::mutex> lk(g_capsscMutex);
    // DİKKAT: Burada 512 KB tampon AYRILMAZ! Menü heap'i temiz kalmalı ki 1280x720 FB %100 açılabilsin!
    if (!g_capsscReady) {
        Result rc = capsscInitialize();
        if (R_SUCCEEDED(rc)) {
            g_capsscReady = true;
        } else {
            DebugLog::log("CAP", "capsscInitialize basarisiz: rc=0x%08X", rc);
        }
    }
}

void exit() {
    std::lock_guard<std::mutex> lk(g_capsscMutex);
    if (g_capsscReady) {
        capsscExit();
        g_capsscReady = false;
    }
    freePermanentBuffers();
}

bool allocateSessionBuffers() {
    std::lock_guard<std::mutex> lk(g_capsscMutex);
    initPermanentBuffers();
    return g_permRawJpeg && g_permQSum && g_permQCnt && g_permStrokeSums && g_permRowBuf && g_permPrevRowBuf && g_permSigs && g_permMasks;
}

void releaseSessionBuffers() {
    std::lock_guard<std::mutex> lk(g_capsscMutex);
    freePermanentBuffers();
}

FrameSignature* getPermanentSignatureSlot(int index) {
    initPermanentBuffers();
    if (!g_permSigs || index < 0 || index >= 3) return nullptr;
    g_permSigs[index] = FrameSignature{};
    return &g_permSigs[index];
}

TemporalMask* getPermanentMaskSlot(int index) {
    initPermanentBuffers();
    if (!g_permMasks || index < 0 || index >= 2) return nullptr;
    g_permMasks[index] = TemporalMask{};
    return &g_permMasks[index];
}

struct JpegErrMgr {
    jpeg_error_mgr pub;
    jmp_buf setjmp_buffer;
};

static void jpegErrorExit(j_common_ptr cinfo) {
    auto* myerr = reinterpret_cast<JpegErrMgr*>(cinfo->err);
    longjmp(myerr->setjmp_buffer, 1);
}

static Screenshot captureInternal(bool allowDefaultFallback) {
    Screenshot result;

    std::lock_guard<std::mutex> lk(g_capsscMutex);
    initPermanentBuffers();
    const size_t bufSize = g_permRawCap;
    uint8_t* rawBuf = g_permRawJpeg;
    u64 jpegSize = 0;
    if (!captureGameLocked(rawBuf, bufSize, jpegSize, 250'000'000ULL)) {
        if (!allowDefaultFallback || !rawBuf || !g_capsscReady) return result;
        const Result rc = capsscCaptureJpegScreenShot(&jpegSize, rawBuf, bufSize, ViLayerStack_Default, 250'000'000LL);
        if (R_FAILED(rc) || jpegSize == 0 || jpegSize > bufSize) return result;
    }

    // Kalıcı 512 KB tamponu sıfır kopya / sıfır malloc ile ödünç ver (OOM imkansız!)
    result.jpegData.borrow(rawBuf, static_cast<size_t>(jpegSize));
    result.width  = 1280;
    result.height = 720;
    return result;
}

Screenshot captureGameOnly() {
    return captureInternal(false);
}

bool captureGameOnlyInto(LiveCaptureScratch& scratch) {
    scratch.rawJpegLen = 0;
    std::lock_guard<std::mutex> lk(g_capsscMutex);
    // Üst üste hatada oyuna daha uzun süre tanı (yükleme ekranı, yoğun sahne)
    const u64 timeoutNs = (g_failStreak == 0) ? 150'000'000ULL : 300'000'000ULL;
    u64 jpegSize = 0;
    if (!captureGameLocked(scratch.rawJpeg, scratch.rawJpegCap, jpegSize, timeoutNs)) return false;
    scratch.rawJpegLen = static_cast<size_t>(jpegSize);
    return true;
}

static bool cropFromRawJpeg(const uint8_t* srcData, size_t srcLen,
                            float& rx, float& ry, float& rw, float& rh,
                            bool grayscale, Screenshot& outShot) {
    if (!srcData || srcLen == 0) return false;

    u64 freeKB = 0, totalKB = 0;
    DebugLog::getRamKB(freeKB, totalKB);
    if (freeKB > 0 && freeKB < 480) {
        HttpClient::releaseIdleMemory();
        DebugLog::getRamKB(freeKB, totalKB);
        if (freeKB > 0 && freeKB < 300) {
            DebugLog::log("CROP", "Bos heap dusuk (%llu/%lluKB) -> libjpeg kirpma atlandi",
                          static_cast<unsigned long long>(freeKB),
                          static_cast<unsigned long long>(totalKB));
            return false;
        }
    }

    // Satır-satır (streaming) libjpeg kırpma: volatile ile setjmp/longjmp sonrası %100 bellek temizliği!
    jpeg_decompress_struct dinfo{};
    jpeg_compress_struct   cinfo{};
    JpegErrMgr derr{}, cerr{};

    volatile bool decInit = false;
    volatile bool encInit = false;
    unsigned char* outBuf = nullptr;
    unsigned long  outSize = 0;
    unsigned char* volatile rowBuf = nullptr;

    auto cleanup = [&]() {
        if (encInit) { jpeg_destroy_compress(&cinfo); encInit = false; }
        if (decInit) { jpeg_destroy_decompress(&dinfo); decInit = false; }
        if (rowBuf)  { std::free(rowBuf); rowBuf = nullptr; }
        if (outBuf)  { std::free(outBuf); outBuf = nullptr; }
    };

    dinfo.err = jpeg_std_error(&derr.pub);
    derr.pub.error_exit = jpegErrorExit;
    if (setjmp(derr.setjmp_buffer)) {
        DebugLog::log("CROP", "libjpeg decompress longjmp hatasi (srcLen=%zu)", srcLen);
        cleanup();
        return false;
    }

    cinfo.err = jpeg_std_error(&cerr.pub);
    cerr.pub.error_exit = jpegErrorExit;
    if (setjmp(cerr.setjmp_buffer)) {
        DebugLog::log("CROP", "libjpeg compress longjmp/OOM hatasi (srcLen=%zu)", srcLen);
        cleanup();
        return false;
    }

    jpeg_create_decompress(&dinfo);
    decInit = true;
    jpeg_mem_src(&dinfo, srcData, static_cast<unsigned long>(srcLen));

    if (jpeg_read_header(&dinfo, TRUE) != JPEG_HEADER_OK) {
        cleanup();
        return false;
    }

    dinfo.out_color_space = grayscale ? JCS_GRAYSCALE : JCS_RGB;
    dinfo.dct_method = JDCT_IFAST;
    jpeg_start_decompress(&dinfo);

    const int width  = static_cast<int>(dinfo.output_width);
    const int height = static_cast<int>(dinfo.output_height);
    const int comps  = static_cast<int>(dinfo.output_components);
    const int expectedComps = grayscale ? 1 : 3;
    if (width < 16 || width > 1920 || height < 16 || height > 1080 || comps != expectedComps) {
        cleanup();
        return false;
    }

    float crx = std::clamp(rx, 0.0f, 0.98f);
    float cry = std::clamp(ry, 0.0f, 0.98f);
    float crw = std::clamp(rw, 0.02f, 1.0f - crx);
    float crh = std::clamp(rh, 0.02f, 1.0f - cry);

    int px = std::clamp(static_cast<int>(std::lround(crx * width)), 0, width - 16);
    int py = std::clamp(static_cast<int>(std::lround(cry * height)), 0, height - 16);
    int pw = std::clamp(static_cast<int>(std::lround(crw * width)), 16, width - px);
    int ph = std::clamp(static_cast<int>(std::lround(crh * height)), 16, height - py);

    rowBuf = static_cast<unsigned char*>(std::malloc(static_cast<size_t>(width) * static_cast<size_t>(comps)));
    if (!rowBuf) {
        cleanup();
        return false;
    }

    jpeg_create_compress(&cinfo);
    encInit = true;
    jpeg_mem_dest(&cinfo, &outBuf, &outSize);

    cinfo.image_width      = static_cast<JDIMENSION>(pw);
    cinfo.image_height     = static_cast<JDIMENSION>(ph);
    cinfo.input_components = comps;
    cinfo.in_color_space   = grayscale ? JCS_GRAYSCALE : JCS_RGB;
    jpeg_set_defaults(&cinfo);
    cinfo.dct_method = JDCT_IFAST;
    jpeg_set_quality(&cinfo, grayscale ? 60 : 78, TRUE);
    jpeg_start_compress(&cinfo, TRUE);

    const int endY = py + ph;
    while (static_cast<int>(dinfo.output_scanline) < endY) {
        const int curY = static_cast<int>(dinfo.output_scanline);
        JSAMPROW rowPtr = rowBuf;
        if (jpeg_read_scanlines(&dinfo, &rowPtr, 1) != 1) break;

        if (curY >= py) {
            JSAMPROW cropPtr = rowBuf + static_cast<size_t>(px) * static_cast<size_t>(comps);
            jpeg_write_scanlines(&cinfo, &cropPtr, 1);
        }
    }

    jpeg_finish_compress(&cinfo);
    jpeg_destroy_compress(&cinfo);
    encInit = false;

    jpeg_abort_decompress(&dinfo);
    jpeg_destroy_decompress(&dinfo);
    decInit = false;

    std::free(rowBuf);
    rowBuf = nullptr;

    if (!outBuf || outSize == 0) {
        cleanup();
        return false;
    }

    // Doğrudan outBuf sahipliğini devral (0 ekstra kopya!)
    outShot.jpegData.adopt(outBuf, static_cast<size_t>(outSize));
    outBuf = nullptr;

    outShot.width  = pw;
    outShot.height = ph;

    rx = static_cast<float>(px) / static_cast<float>(width);
    ry = static_cast<float>(py) / static_cast<float>(height);
    rw = static_cast<float>(pw) / static_cast<float>(width);
    rh = static_cast<float>(ph) / static_cast<float>(height);
    return true;
}

bool cropRegion(Screenshot& shot, float& rx, float& ry, float& rw, float& rh, bool grayscale) {
    return cropFromRawJpeg(shot.jpegData.data(), shot.jpegData.size(), rx, ry, rw, rh, grayscale, shot);
}

bool extractShotFromRaw(const uint8_t* jpegData, size_t jpegLen,
                        bool useRegion, float& rx, float& ry, float& rw, float& rh,
                        bool grayscale, Screenshot& outShot) {
    outShot = {};
    if (!jpegData || jpegLen == 0) return false;
    if (useRegion) {
        if (cropFromRawJpeg(jpegData, jpegLen, rx, ry, rw, rh, grayscale, outShot)) {
            return true;
        }
        DebugLog::log("CROP", "cropFromRawJpeg ilk deneme basarisiz -> idle TLS temizlenip tekrar deneniyor");
        HttpClient::releaseIdleMemory();
        if (cropFromRawJpeg(jpegData, jpegLen, rx, ry, rw, rh, grayscale, outShot)) {
            return true;
        }
        DebugLog::log("CROP", "cropFromRawJpeg 2. deneme basarisiz -> tam ekran ham JPEG fallback");
    }
    rx = 0.0f; ry = 0.0f; rw = 1.0f; rh = 1.0f;
    // Kalıcı g_permRawJpeg ise 0 kopya / 0 malloc ile ödünç al!
    if (jpegData == g_permRawJpeg) {
        outShot.jpegData.borrow(const_cast<uint8_t*>(jpegData), jpegLen);
        outShot.width  = 1280;
        outShot.height = 720;
        return true;
    }
    uint8_t* copy = static_cast<uint8_t*>(std::malloc(jpegLen));
    if (!copy) {
        HttpClient::releaseIdleMemory();
        copy = static_cast<uint8_t*>(std::malloc(jpegLen));
        if (!copy) return false;
    }
    std::memcpy(copy, jpegData, jpegLen);
    outShot.jpegData.adopt(copy, jpegLen);
    outShot.width  = 1280;
    outShot.height = 720;
    return true;
}

bool extractShotFromScratch(LiveCaptureScratch& scratch,
                            bool useRegion, float& rx, float& ry, float& rw, float& rh,
                            bool grayscale, Screenshot& outShot) {
    if (!scratch.rawJpeg || scratch.rawJpegLen == 0) return false;
    if (useRegion) {
        if (cropFromRawJpeg(scratch.rawJpeg, scratch.rawJpegLen, rx, ry, rw, rh, grayscale, outShot)) {
            return true;
        }
    } else if (grayscale && scratch.rawJpegLen > 90 * 1024) {
        // Ağır tam ekran renkli JPEG'i (>90 KB) gri-ton Q=60'a düşür (~250 KB -> ~55 KB, -150~350ms upload!);
        // bellek darsa veya daha küçük çıkmazsa sıfır-kopya ham JPEG'e anında düş!
        float fx = 0.0f, fy = 0.0f, fw = 1.0f, fh = 1.0f;
        Screenshot grayShot;
        if (cropFromRawJpeg(scratch.rawJpeg, scratch.rawJpegLen, fx, fy, fw, fh, true, grayShot) &&
            !grayShot.jpegData.empty() && grayShot.jpegData.size() < scratch.rawJpegLen) {
            rx = 0.0f; ry = 0.0f; rw = 1.0f; rh = 1.0f;
            outShot = std::move(grayShot);
            return true;
        }
    }
    // Tam Ekran (veya kırpma fallback): Kalıcı 512 KB tamponu ASLA free/realloc etme, 0 byte ek RAM ile doğrudan ödünç ver!
    rx = 0.0f; ry = 0.0f; rw = 1.0f; rh = 1.0f;
    outShot.jpegData.borrow(scratch.rawJpeg, scratch.rawJpegLen);
    outShot.width  = 1280;
    outShot.height = 720;
    return true;
}

bool computeRegionSignatureFromRaw(const uint8_t* jpegData, size_t jpegLen,
                                   bool useRegion, float rx, float ry, float rw, float rh,
                                   FrameSignature& out, LiveCaptureScratch* scratch) {
    out.valid = false;
    out.activeStrokeCells = 0;
    if (!jpegData || jpegLen == 0) return false;

    jpeg_decompress_struct dinfo{};
    JpegErrMgr derr{};
    bool decInit = false;
    const bool useScratch = (scratch && scratch->ready());
    unsigned char* rowBuf = nullptr;
    uint16_t* qSum        = nullptr;
    uint16_t* qCnt        = nullptr;
    uint32_t* strokeSums  = nullptr;

    auto cleanup = [&]() {
        if (decInit) { jpeg_destroy_decompress(&dinfo); decInit = false; }
        if (!useScratch) {
            if (rowBuf)     { std::free(rowBuf); rowBuf = nullptr; }
            if (qSum)       { std::free(qSum); qSum = nullptr; }
            if (qCnt)       { std::free(qCnt); qCnt = nullptr; }
            if (strokeSums) { std::free(strokeSums); strokeSums = nullptr; }
        }
    };

    dinfo.err = jpeg_std_error(&derr.pub);
    derr.pub.error_exit = jpegErrorExit;
    if (setjmp(derr.setjmp_buffer)) {
        cleanup();
        return false;
    }

    jpeg_create_decompress(&dinfo);
    decInit = true;
    jpeg_mem_src(&dinfo, jpegData, static_cast<unsigned long>(jpegLen));

    if (jpeg_read_header(&dinfo, TRUE) != JPEG_HEADER_OK) {
        cleanup();
        return false;
    }

    dinfo.out_color_space = JCS_GRAYSCALE;
    dinfo.dct_method = JDCT_IFAST;
    dinfo.scale_num = 1;
    // 1D Stroke-Width harf-darbesi dedektörü için 640x360 (1/2 ölçek -> ~6-7ms, 0 ekstra RAM):
    // harf kalınlığını (1..6 px) 3D duvar/ağaç/gölge kenarlarından net ayırır!
    if (dinfo.image_width >= 1024)     dinfo.scale_denom = 2;
    else if (dinfo.image_width >= 512) dinfo.scale_denom = 2;
    else                               dinfo.scale_denom = 1;

    jpeg_start_decompress(&dinfo);

    const int w = static_cast<int>(dinfo.output_width);
    const int h = static_cast<int>(dinfo.output_height);
    if (w <= 1 || h <= 1 || w > 1920) {
        cleanup();
        return false;
    }

    int px0 = 0, py0 = 0, pw = w, ph = h;
    if (useRegion) {
        float crx = std::clamp(rx, 0.0f, 0.98f);
        float cry = std::clamp(ry, 0.0f, 0.98f);
        float crw = std::clamp(rw, 0.02f, 1.0f - crx);
        float crh = std::clamp(rh, 0.02f, 1.0f - cry);
        px0 = std::clamp(static_cast<int>(std::lround(crx * w)), 0, w - 4);
        py0 = std::clamp(static_cast<int>(std::lround(cry * h)), 0, h - 4);
        pw  = std::clamp(static_cast<int>(std::lround(crw * w)), 4, w - px0);
        ph  = std::clamp(static_cast<int>(std::lround(crh * h)), 4, h - py0);
    }
    const int pxEnd = px0 + pw;
    const int pyEnd = py0 + ph;

    if (useScratch) {
        rowBuf     = scratch->rowBuf;
        qSum       = scratch->qSum;
        qCnt       = scratch->qCnt;
        strokeSums = scratch->strokeSums;
        std::memset(qSum,       0, static_cast<size_t>(FrameSignature::CELLS) * 4u * sizeof(uint16_t));
        std::memset(qCnt,       0, static_cast<size_t>(FrameSignature::CELLS) * 4u * sizeof(uint16_t));
        std::memset(strokeSums, 0, static_cast<size_t>(FrameSignature::CELLS) * sizeof(uint32_t));
    } else {
        rowBuf     = static_cast<unsigned char*>(std::malloc(static_cast<size_t>(w)));
        qSum       = static_cast<uint16_t*>(std::calloc(static_cast<size_t>(FrameSignature::CELLS) * 4u, sizeof(uint16_t)));
        qCnt       = static_cast<uint16_t*>(std::calloc(static_cast<size_t>(FrameSignature::CELLS) * 4u, sizeof(uint16_t)));
        strokeSums = static_cast<uint32_t*>(std::calloc(FrameSignature::CELLS, sizeof(uint32_t)));
        if (!rowBuf || !qSum || !qCnt || !strokeSums) {
            cleanup();
            return false;
        }
    }

    constexpr int SUB_W = FrameSignature::GRID_W * 2;
    constexpr int SUB_H = FrameSignature::GRID_H * 2;

    while (static_cast<int>(dinfo.output_scanline) < pyEnd) {
        const int y = static_cast<int>(dinfo.output_scanline);
        JSAMPROW rowPtr = rowBuf;
        if (jpeg_read_scanlines(&dinfo, &rowPtr, 1) != 1) break;

        if (y < py0) continue; // Bölge üstündeki satırları hiç işlemeden atla!

        const int subY    = std::min(SUB_H - 1, ((y - py0) * SUB_H) / ph);
        const int gy      = subY >> 1;
        const int qyBit   = (subY & 1) << 1;
        const int rowBase = gy * FrameSignature::GRID_W;

        // 1D Stroke-Width Letter-Comb tarayıcı:
        // Tek basamaklı kenarları (bina/ufuk/çerçeve/kılıç) eler; yalnızca 1..6px genişliğinde
        // yükseliş+düşüş (açık yazı) veya düşüş+yükseliş (koyu yazı) harf darbelerini sayar!
        int lastRiseX = -100;
        int lastFallX = -100;

        for (int x = px0; x < pxEnd; ++x) {
            const int subX  = std::min(SUB_W - 1, ((x - px0) * SUB_W) / pw);
            const int gx    = subX >> 1;
            const int cell  = rowBase + gx;
            const int qIdx  = (cell << 2) | qyBit | (subX & 1);
            const int pxVal = rowBuf[x];

            qSum[qIdx] += static_cast<uint16_t>(pxVal);
            qCnt[qIdx] += 1u;

            const int d1 = (x >= px0 + 1) ? (pxVal - static_cast<int>(rowBuf[x - 1])) : 0;
            const int d2 = (x >= px0 + 2) ? (pxVal - static_cast<int>(rowBuf[x - 2])) : 0;
            const bool isRise = (d1 >= 28 || d2 >= 40);
            const bool isFall = (d1 <= -28 || d2 <= -40);

            if (isRise) {
                const int sw = x - lastFallX;
                if (sw >= 1 && sw <= 6) {
                    const int midX  = (x + lastFallX) >> 1;
                    const int mSubX = std::min(SUB_W - 1, ((midX - px0) * SUB_W) / pw);
                    strokeSums[rowBase + (mSubX >> 1)] += 0x10000u; // üst 16-bit: koyu harf darbesi
                    lastFallX = -100;
                }
                lastRiseX = x;
            } else if (isFall) {
                const int sw = x - lastRiseX;
                if (sw >= 1 && sw <= 6) {
                    const int midX  = (x + lastRiseX) >> 1;
                    const int mSubX = std::min(SUB_W - 1, ((midX - px0) * SUB_W) / pw);
                    strokeSums[rowBase + (mSubX >> 1)] += 1u;       // alt 16-bit: açık harf darbesi
                    lastRiseX = -100;
                }
                lastFallX = x;
            }
        }
    }

    // Kalan satırları decode etmeden HEMEN iptal et -> alt/orta bölgelerde ekstra hız!
    jpeg_abort_decompress(&dinfo);

    int activeCells = 0;
    for (int i = 0; i < FrameSignature::CELLS; ++i) {
        const int base = i << 2;
        const uint32_t c0 = qCnt[base + 0], c1 = qCnt[base + 1], c2 = qCnt[base + 2], c3 = qCnt[base + 3];
        const uint32_t c  = c0 + c1 + c2 + c3;
        if (c > 0) {
            const uint32_t totalLuma = static_cast<uint32_t>(qSum[base + 0]) + qSum[base + 1] +
                                       qSum[base + 2] + qSum[base + 3];
            const int mean = static_cast<int>(totalLuma / c);
            out.luma[i] = static_cast<uint8_t>(mean);

            // Tek-kutuplu baskın harf darbesi yoğunluğu (kaotik çift-kutuplu çimen/çakıl gürültüsünü bastırır)
            const uint32_t bp  = strokeSums[i] & 0xFFFFu;
            const uint32_t dp  = (strokeSums[i] >> 16) & 0xFFFFu;
            const uint32_t dom = std::max(bp, dp);
            const uint32_t sub = std::min(bp, dp);
            const uint32_t netPairs = (dom > (sub >> 1)) ? (dom - (sub >> 1)) : 0u;
            const uint32_t normArea = std::max<uint32_t>(useRegion ? 6u : 16u, c);
            const uint32_t s = (netPairs * 320u) / normArea;
            out.stroke[i] = static_cast<uint8_t>(s > 255u ? 255u : s);
            if (out.stroke[i] >= 18) {
                activeCells++;
            }

            // 2x2 yerel-kontrast harf şekli (yarı şeffaf arka plan parlaklık değişimine bağışıklı!)
            int qa[4] = {
                c0 ? static_cast<int>(qSum[base + 0] / c0) : mean,
                c1 ? static_cast<int>(qSum[base + 1] / c1) : mean,
                c2 ? static_cast<int>(qSum[base + 2] / c2) : mean,
                c3 ? static_cast<int>(qSum[base + 3] / c3) : mean
            };
            int qMin = std::min(std::min(qa[0], qa[1]), std::min(qa[2], qa[3]));
            int qMax = std::max(std::max(qa[0], qa[1]), std::max(qa[2], qa[3]));
            uint8_t mask = 0;
            if (qMax - qMin >= 20) {
                for (int k = 0; k < 4; ++k) {
                    if (qa[k] > mean + 6) mask |= static_cast<uint8_t>(1u << k);
                    if (qa[k] < mean - 6) mask |= static_cast<uint8_t>(1u << (k + 4));
                }
            }
            out.shape[i] = mask;
        } else {
            out.luma[i]   = 0;
            out.stroke[i] = 0;
            out.shape[i]  = 0;
        }
    }

    cleanup();
    out.activeStrokeCells = activeCells;
    out.valid = true;
    return true;
}

FrameDiff compareFrameSignaturesRoi(const FrameSignature& a, const FrameSignature& b,
                                    float rx0, float ry0, float rx1, float ry1) {
    FrameDiff diff;
    if (!a.valid || !b.valid) return diff;

    const int gx0 = std::clamp(static_cast<int>(std::floor(rx0 * FrameSignature::GRID_W)) - 1, 0, FrameSignature::GRID_W - 1);
    const int gy0 = std::clamp(static_cast<int>(std::floor(ry0 * FrameSignature::GRID_H)) - 1, 0, FrameSignature::GRID_H - 1);
    const int gx1 = std::clamp(static_cast<int>(std::ceil(rx1 * FrameSignature::GRID_W)) + 1,  gx0 + 1, FrameSignature::GRID_W);
    const int gy1 = std::clamp(static_cast<int>(std::ceil(ry1 * FrameSignature::GRID_H)) + 1,  gy0 + 1, FrameSignature::GRID_H);

    int bgChanged  = 0;
    int totalCells = 0;
    for (int gy = gy0; gy < gy1; ++gy) {
        const int rowBase = gy * FrameSignature::GRID_W;
        for (int gx = gx0; gx < gx1; ++gx) {
            const int i = rowBase + gx;
            totalCells++;
            const bool aHas = (a.stroke[i] >= 18);
            const bool bHas = (b.stroke[i] >= 18);
            if (aHas || bHas) {
                diff.activeStrokeUnion++;
                const int ds = std::abs(static_cast<int>(a.stroke[i]) - static_cast<int>(b.stroke[i]));
                if (aHas != bHas) {
                    if (ds >= 14) {
                        diff.changedStrokeCells++;
                    }
                } else {
                    const uint8_t x = static_cast<uint8_t>(a.shape[i] ^ b.shape[i]);
                    if (__builtin_popcount(x) >= 2 || ds >= 42) {
                        diff.changedStrokeCells++;
                    }
                }
            }
            const int dl = std::abs(static_cast<int>(a.luma[i]) - static_cast<int>(b.luma[i]));
            if (dl >= 18) {
                bgChanged++;
            }
        }
    }

    const int minDenom = (totalCells == FrameSignature::CELLS) ? 10 : 6;
    const int denom    = std::max(minDenom, diff.activeStrokeUnion);
    diff.strokeDiffRatio = static_cast<float>(diff.changedStrokeCells) / static_cast<float>(denom);
    diff.changedBgRatio  = (totalCells > 0)
        ? (static_cast<float>(bgChanged) / static_cast<float>(totalCells))
        : 0.0f;
    return diff;
}

FrameDiff compareFrameSignatures(const FrameSignature& a, const FrameSignature& b) {
    return compareFrameSignaturesRoi(a, b, 0.0f, 0.0f, 1.0f, 1.0f);
}

bool computeActiveStrokeBounds(const FrameSignature& sig,
                               float& outRx, float& outRy, float& outRw, float& outRh) {
    if (!sig.valid || sig.activeStrokeCells < 6) return false;

    int minGx = FrameSignature::GRID_W;
    int minGy = FrameSignature::GRID_H;
    int maxGx = -1;
    int maxGy = -1;

    for (int gy = 0; gy < FrameSignature::GRID_H; ++gy) {
        const int rowBase = gy * FrameSignature::GRID_W;
        for (int gx = 0; gx < FrameSignature::GRID_W; ++gx) {
            const int i = rowBase + gx;
            if (sig.stroke[i] < 18) continue;

            // Tek hücrelik 3D parlama/gürültüyü ele: 3x3 komşulukta en az 1 harf hücresi daha olmalı!
            bool hasNeighbor = false;
            for (int dy = -1; dy <= 1 && !hasNeighbor; ++dy) {
                const int ny = gy + dy;
                if (ny < 0 || ny >= FrameSignature::GRID_H) continue;
                for (int dx = -1; dx <= 1; ++dx) {
                    if (dx == 0 && dy == 0) continue;
                    const int nx = gx + dx;
                    if (nx < 0 || nx >= FrameSignature::GRID_W) continue;
                    if (sig.stroke[ny * FrameSignature::GRID_W + nx] >= 18) {
                        hasNeighbor = true;
                        break;
                    }
                }
            }
            if (!hasNeighbor) continue;

            if (gx < minGx) minGx = gx;
            if (gy < minGy) minGy = gy;
            if (gx > maxGx) maxGx = gx;
            if (gy > maxGy) maxGy = gy;
        }
    }

    if (maxGx < minGx || maxGy < minGy) return false;

    // Harflerin kesilmemesi için geniş güvenlik payı (±4 sütun = ±53px, ±3 satır = ±40px)
    minGx = std::max(0, minGx - 4);
    minGy = std::max(0, minGy - 3);
    maxGx = std::min(FrameSignature::GRID_W - 1, maxGx + 4);
    maxGy = std::min(FrameSignature::GRID_H - 1, maxGy + 3);

    const float rx = static_cast<float>(minGx) / static_cast<float>(FrameSignature::GRID_W);
    const float ry = static_cast<float>(minGy) / static_cast<float>(FrameSignature::GRID_H);
    const float rw = static_cast<float>(maxGx - minGx + 1) / static_cast<float>(FrameSignature::GRID_W);
    const float rh = static_cast<float>(maxGy - minGy + 1) / static_cast<float>(FrameSignature::GRID_H);

    // Eğer metin ekranın %42'sinden fazlasına yayılmışsa (ör. Death and Taxes gibi çok metinli tam ekran oyunlar)
    // libjpeg kırpma yerine 0-byte borrow() ile doğrudan tam ekran donanım JPEG'ini gönder!
    if (rw * rh >= 0.42f) return false;

    outRx = std::clamp(rx, 0.0f, 0.95f);
    outRy = std::clamp(ry, 0.0f, 0.95f);
    outRw = std::clamp(rw, 0.05f, 1.0f - outRx);
    outRh = std::clamp(rh, 0.05f, 1.0f - outRy);
    return true;
}

static void rebuildHorizontalTextMask(int reqAge, int reqRun, TemporalMask& state) {
    std::memset(state.mask, 0, sizeof(state.mask));
    int active = 0;
    for (int gy = 0; gy < FrameSignature::GRID_H; ++gy) {
        const int rowBase = gy * FrameSignature::GRID_W;
        int gx = 0;
        while (gx < FrameSignature::GRID_W) {
            if (state.stableAge[rowBase + gx] < reqAge) {
                ++gx;
                continue;
            }
            const int runStart = gx;
            int lastValid = gx;
            int count = 0;
            int gap = 0;
            while (gx < FrameSignature::GRID_W) {
                if (state.stableAge[rowBase + gx] >= reqAge) {
                    lastValid = gx;
                    ++count;
                    gap = 0;
                } else {
                    ++gap;
                    if (gap > 1) break; // Kelime arası 1 hücre boşluğa izin ver
                }
                ++gx;
            }
            if (count >= reqRun) {
                for (int x = runStart; x <= lastValid; ++x) {
                    if (state.stableAge[rowBase + x] >= reqAge) {
                        state.mask[rowBase + x] = 1;
                        ++active;
                    }
                }
            }
        }
    }
    state.activeCells = active;
    state.valid = true;
}

void updateTemporalMask(const FrameSignature& curr, const FrameSignature& prev,
                        int minAge, int minRunLen, TemporalMask& state) {
    if (!curr.valid) {
        state = TemporalMask{};
        return;
    }
    const int reqAge = std::max(1, minAge);
    const int reqRun = std::max(1, minRunLen);

    for (int i = 0; i < FrameSignature::CELLS; ++i) {
        if (curr.stroke[i] < 18) {
            state.stableAge[i] = 0;
            continue;
        }
        if (prev.valid && prev.stroke[i] >= 16) {
            const int ds = std::abs(static_cast<int>(curr.stroke[i]) - static_cast<int>(prev.stroke[i]));
            const int dl = std::abs(static_cast<int>(curr.luma[i])   - static_cast<int>(prev.luma[i]));
            const uint8_t x = static_cast<uint8_t>(curr.shape[i] ^ prev.shape[i]);
            const int shapeDiff = __builtin_popcount(x);
            // Hareketli 3D sahne üstündeki kutusuz/yarı-şeffaf net altyazılarda
            // 2x2 harf şekli birebir aynıysa arka plan parlaklık oynaklığını tolere et!
            const bool exactStrongShape = (curr.shape[i] != 0 && shapeDiff == 0 && curr.stroke[i] >= 26);
            const int maxLumaDiff = exactStrongShape ? 38 : 22;
            if (ds <= 26 && shapeDiff <= 1 && dl <= maxLumaDiff) {
                if (state.stableAge[i] < 250) state.stableAge[i]++;
                continue;
            }
        }
        state.stableAge[i] = 1;
    }

    rebuildHorizontalTextMask(reqAge, reqRun, state);
}

void seedTemporalMaskFromSignature(const FrameSignature& sig, int minRunLen, TemporalMask& state) {
    if (!sig.valid) {
        state = TemporalMask{};
        return;
    }
    for (int i = 0; i < FrameSignature::CELLS; ++i) {
        state.stableAge[i] = (sig.stroke[i] >= 18) ? 2 : 0;
    }
    rebuildHorizontalTextMask(2, std::max(1, minRunLen), state);
}

FrameDiff compareMaskedSignaturesRoi(const FrameSignature& curr, const TemporalMask& currMask,
                                     const FrameSignature& ref,  const TemporalMask& refMask,
                                     float rx0, float ry0, float rx1, float ry1) {
    FrameDiff diff;
    if (!curr.valid || !currMask.valid || !ref.valid || !refMask.valid) return diff;

    const int gx0 = std::clamp(static_cast<int>(std::floor(rx0 * FrameSignature::GRID_W)) - 1, 0, FrameSignature::GRID_W - 1);
    const int gy0 = std::clamp(static_cast<int>(std::floor(ry0 * FrameSignature::GRID_H)) - 1, 0, FrameSignature::GRID_H - 1);
    const int gx1 = std::clamp(static_cast<int>(std::ceil(rx1 * FrameSignature::GRID_W)) + 1,  gx0 + 1, FrameSignature::GRID_W);
    const int gy1 = std::clamp(static_cast<int>(std::ceil(ry1 * FrameSignature::GRID_H)) + 1,  gy0 + 1, FrameSignature::GRID_H);

    int bgChanged  = 0;
    int totalCells = 0;
    for (int gy = gy0; gy < gy1; ++gy) {
        const int rowBase = gy * FrameSignature::GRID_W;
        for (int gx = gx0; gx < gx1; ++gx) {
            const int i = rowBase + gx;
            totalCells++;
            const bool aHas = (currMask.mask[i] != 0);
            const bool bHas = (refMask.mask[i]  != 0);
            if (aHas || bHas) {
                diff.activeStrokeUnion++;
                const int ds = std::abs(static_cast<int>(curr.stroke[i]) - static_cast<int>(ref.stroke[i]));
                const int shapeDiff = __builtin_popcount(static_cast<uint8_t>(curr.shape[i] ^ ref.shape[i]));
                if (aHas != bHas) {
                    // Tek karelik HUD/kenar titremesini yanlış değişim sayma
                    const bool sameEdge = (aHas ? (ref.stroke[i] >= 18) : (curr.stroke[i] >= 18)) &&
                                          ds < 18 && shapeDiff <= 1;
                    if (!sameEdge) {
                        diff.changedStrokeCells++;
                    }
                } else if (shapeDiff >= 2 || ds >= 40) {
                    diff.changedStrokeCells++;
                }
            }
            const int dl = std::abs(static_cast<int>(curr.luma[i]) - static_cast<int>(ref.luma[i]));
            if (dl >= 18) bgChanged++;
        }
    }

    const int minDenom = (totalCells == FrameSignature::CELLS) ? 8 : 5;
    const int denom    = std::max(minDenom, diff.activeStrokeUnion);
    diff.strokeDiffRatio = static_cast<float>(diff.changedStrokeCells) / static_cast<float>(denom);
    diff.changedBgRatio  = (totalCells > 0)
        ? (static_cast<float>(bgChanged) / static_cast<float>(totalCells))
        : 0.0f;
    return diff;
}

FrameDiff compareMaskedSignatures(const FrameSignature& curr, const TemporalMask& currMask,
                                  const FrameSignature& ref,  const TemporalMask& refMask) {
    return compareMaskedSignaturesRoi(curr, currMask, ref, refMask, 0.0f, 0.0f, 1.0f, 1.0f);
}

int countMaskedCellsInRoi(const TemporalMask& mask, float rx0, float ry0, float rx1, float ry1) {
    if (!mask.valid || mask.activeCells <= 0) return 0;
    const int gx0 = std::clamp(static_cast<int>(std::floor(rx0 * FrameSignature::GRID_W)) - 1, 0, FrameSignature::GRID_W - 1);
    const int gy0 = std::clamp(static_cast<int>(std::floor(ry0 * FrameSignature::GRID_H)) - 1, 0, FrameSignature::GRID_H - 1);
    const int gx1 = std::clamp(static_cast<int>(std::ceil(rx1 * FrameSignature::GRID_W)) + 1,  gx0 + 1, FrameSignature::GRID_W);
    const int gy1 = std::clamp(static_cast<int>(std::ceil(ry1 * FrameSignature::GRID_H)) + 1,  gy0 + 1, FrameSignature::GRID_H);
    int cnt = 0;
    for (int gy = gy0; gy < gy1; ++gy) {
        const int rowBase = gy * FrameSignature::GRID_W;
        for (int gx = gx0; gx < gx1; ++gx) {
            if (mask.mask[rowBase + gx] != 0) ++cnt;
        }
    }
    return cnt;
}

bool computeMaskedBounds(const TemporalMask& mask,
                         float& outRx, float& outRy, float& outRw, float& outRh) {
    if (!mask.valid || mask.activeCells < 4) return false;

    int minGx = FrameSignature::GRID_W;
    int minGy = FrameSignature::GRID_H;
    int maxGx = -1;
    int maxGy = -1;

    for (int gy = 0; gy < FrameSignature::GRID_H; ++gy) {
        const int rowBase = gy * FrameSignature::GRID_W;
        for (int gx = 0; gx < FrameSignature::GRID_W; ++gx) {
            if (mask.mask[rowBase + gx] == 0) continue;
            if (gx < minGx) minGx = gx;
            if (gy < minGy) minGy = gy;
            if (gx > maxGx) maxGx = gx;
            if (gy > maxGy) maxGy = gy;
        }
    }
    if (maxGx < minGx || maxGy < minGy) return false;

    minGx = std::max(0, minGx - 4);
    minGy = std::max(0, minGy - 3);
    maxGx = std::min(FrameSignature::GRID_W - 1, maxGx + 4);
    maxGy = std::min(FrameSignature::GRID_H - 1, maxGy + 3);

    const float rx = static_cast<float>(minGx) / static_cast<float>(FrameSignature::GRID_W);
    const float ry = static_cast<float>(minGy) / static_cast<float>(FrameSignature::GRID_H);
    const float rw = static_cast<float>(maxGx - minGx + 1) / static_cast<float>(FrameSignature::GRID_W);
    const float rh = static_cast<float>(maxGy - minGy + 1) / static_cast<float>(FrameSignature::GRID_H);

    if (rw * rh >= 0.42f) return false;

    outRx = std::clamp(rx, 0.0f, 0.95f);
    outRy = std::clamp(ry, 0.0f, 0.95f);
    outRw = std::clamp(rw, 0.05f, 1.0f - outRx);
    outRh = std::clamp(rh, 0.05f, 1.0f - outRy);
    return true;
}

} // namespace ScreenshotCapture
