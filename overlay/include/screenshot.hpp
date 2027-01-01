#pragma once
#include <string>
#include <cstdint>
#include <cstdlib>

// Exception-free (nothrow) ham bayt tamponu — OOM durumunda abort/2168-0001 yapmaz!
struct NothrowByteBuffer {
    uint8_t* ptr  = nullptr;
    size_t   len  = 0;
    bool     owns = true;

    NothrowByteBuffer() = default;
    ~NothrowByteBuffer() { clear(); }

    NothrowByteBuffer(const NothrowByteBuffer&) = delete;
    NothrowByteBuffer& operator=(const NothrowByteBuffer&) = delete;

    NothrowByteBuffer(NothrowByteBuffer&& o) noexcept : ptr(o.ptr), len(o.len), owns(o.owns) {
        o.ptr = nullptr; o.len = 0; o.owns = true;
    }

    NothrowByteBuffer& operator=(NothrowByteBuffer&& o) noexcept {
        if (this != &o) {
            clear();
            ptr = o.ptr; len = o.len; owns = o.owns;
            o.ptr = nullptr; o.len = 0; o.owns = true;
        }
        return *this;
    }

    void clear() {
        if (ptr && owns) { std::free(ptr); }
        ptr  = nullptr;
        len  = 0;
        owns = true;
    }

    void adopt(uint8_t* p, size_t n) {
        clear();
        ptr  = p;
        len  = n;
        owns = true;
    }

    // Sabit/kalıcı yakalama tamponunu kopyalamadan ve free etmeden ödünç al (0 malloc / 0 free!)
    void borrow(uint8_t* p, size_t n) {
        clear();
        ptr  = p;
        len  = n;
        owns = false;
    }

    uint8_t*       data()  { return ptr; }
    const uint8_t* data()  const { return ptr; }
    size_t         size()  const { return len; }
    bool           empty() const { return !ptr || len == 0; }
};

struct Screenshot {
    NothrowByteBuffer jpegData;  // JPEG ham verisi (nothrow malloc/realloc)
    int width  = 1280;
    int height = 720;
};

struct FrameSignature {
    static constexpr int GRID_W = 96;
    static constexpr int GRID_H = 54;
    static constexpr int CELLS  = GRID_W * GRID_H; // 5184 hücre (~15.5 KB)

    uint8_t stroke[CELLS]{};        // Yüksek kontrastlı harf çizgisi yoğunluğu (0..255)
    uint8_t luma[CELLS]{};          // Ortalama parlaklık (0..255)
    uint8_t shape[CELLS]{};         // 2x2 alt-hücre yerel-kontrast harf şekli (parlaklığa bağışıklı!)
    int     activeStrokeCells = 0;  // Belirgin harf pikseli taşıyan hücre sayısı
    bool    valid = false;
};

struct FrameDiff {
    int   changedStrokeCells = 0;   // Harf çizgisi değişen hücre sayısı
    int   activeStrokeUnion  = 0;   // İki karedeki toplam aktif harf hücresi
    float strokeDiffRatio    = 0.0f;// Harf değişim oranı (0..1)
    float changedBgRatio     = 0.0f;// Genel arka plan değişim oranı (0..1)
};

// Zamansal Sabitlik Maskesi (~10.4 KB): hareketli 3D sahneyi (çimen/kılıç/kamera) eleyip
// yalnızca ardışık karelerde piksel-sabit kalan yatay yazı şeritlerini izler.
struct TemporalMask {
    static constexpr int CELLS = FrameSignature::CELLS; // 5184 hücre
    uint8_t stableAge[CELLS]{};     // Hücrede keskin harf kenarının kaç ardışık kare sabit kaldığı
    uint8_t mask[CELLS]{};          // 1 = yatay yazı şeridi şartını geçen sabit harf hücresi
    int     activeCells = 0;        // Maskede işaretli toplam sabit harf hücresi
    bool    valid = false;
};

// Canlı çeviri için tek sefer ayrılıp tekrar kullanılan sıfır-parçalanma (0 malloc/free) çalışma tamponu
struct LiveCaptureScratch {
    uint8_t*       rawJpeg    = nullptr; // 512 KB CAPSSC_JPEG_BUFFER_SIZE
    size_t         rawJpegCap = 0;
    size_t         rawJpegLen = 0;
    uint16_t*      qSum       = nullptr; // CELLS * 4 (~41 KB)
    uint16_t*      qCnt       = nullptr; // CELLS * 4 (~41 KB)
    uint32_t*      strokeSums = nullptr; // CELLS (~20 KB)
    unsigned char* rowBuf     = nullptr; // 1920 B
    unsigned char* prevRowBuf = nullptr; // 1920 B

    LiveCaptureScratch() = default;
    ~LiveCaptureScratch() { release(); }

    LiveCaptureScratch(const LiveCaptureScratch&) = delete;
    LiveCaptureScratch& operator=(const LiveCaptureScratch&) = delete;

    bool allocate();
    void release();
    bool ready() const { return rawJpeg && qSum && qCnt && strokeSums && rowBuf && prevRowBuf; }
};

namespace ScreenshotCapture {
    // Ana thread'de bir kez başlat/kapat (arka plan thread'de sm IPC çakışmasını önler!)
    void init();
    void exit();

    // Oyun içi oturum boyunca sabit tutulan 512 KB + imza havuzu (tam ekran FB açıldıktan sonra ayrılır, çıkışta serbest kalır!)
    bool allocateSessionBuffers();
    void releaseSessionBuffers();

    // Oturum boyunca sabit FrameSignature (0..2) ve TemporalMask (0..1) yuvaları (0 malloc!)
    FrameSignature* getPermanentSignatureSlot(int index);
    TemporalMask*   getPermanentMaskSlot(int index);

    // Sadece oyun katmanını (ApplicationForDebug) yakalar — canlı modda overlay kutularını görmez!
    Screenshot captureGameOnly();

    // Sıfır malloc/realloc/free ile doğrudan sabit scratch tamponuna oyun karesini çeker!
    // Üst üste başarısız olursa caps:sc oturumunu kendisi yeniden açar (overlay'den çıkıp girmeye gerek kalmaz).
    bool captureGameOnlyInto(LiveCaptureScratch& scratch);

    // Son yakalama hatasının kullanıcıya gösterilecek açıklaması (bellek / servis / oyun ayrımıyla)
    std::string lastCaptureError(bool english);

    // Normalize [0..1] koordinatlardaki bölgeyi satır-satır libjpeg ile kırpar (~200 KB RAM).
    // grayscale=true: canlı modda ~%40-65 daha küçük & hızlı OCR yüklemesi!
    bool cropRegion(Screenshot& shot, float& rx, float& ry, float& rw, float& rh, bool grayscale = false);

    // Sabit ham JPEG tamponundan (kırpmalı veya tam ekran) OCR'a hazır Screenshot çıkarır (sadece OCR anında 1 kez!).
    bool extractShotFromRaw(const uint8_t* jpegData, size_t jpegLen,
                            bool useRegion, float& rx, float& ry, float& rw, float& rh,
                            bool grayscale, Screenshot& outShot);

    // Scratch tamponundan kırpmalı veya sıfır-malloc yerinde devralmalı (OOM-imkansız!) Screenshot çıkarır.
    bool extractShotFromScratch(LiveCaptureScratch& scratch,
                                bool useRegion, float& rx, float& ry, float& rw, float& rh,
                                bool grayscale, Screenshot& outShot);

    // Sıfır malloc/free ile sabit scratch tamponlarını kullanarak doğrudan ham JPEG'den imza çıkarır!
    bool computeRegionSignatureFromRaw(const uint8_t* jpegData, size_t jpegLen,
                                       bool useRegion, float rx, float ry, float rw, float rh,
                                       FrameSignature& out, LiveCaptureScratch* scratch = nullptr);

    // İki kareyi sadece harf piksellerine odaklanarak karşılaştırır (3D arka plan hareketini eler!).
    FrameDiff compareFrameSignatures(const FrameSignature& a, const FrameSignature& b);

    // İki kareyi normalize [0..1] alt-dikdörtgen (aktif yazı kutuları) içinde karşılaştırır!
    FrameDiff compareFrameSignaturesRoi(const FrameSignature& a, const FrameSignature& b,
                                        float rx0, float ry0, float rx1, float ry1);

    // Tam ekranda sadece gerçekten harf bulunan dar şeridi bulur (3D boş gökyüzü/zemini keser -> 3x hızlı OCR!)
    bool computeActiveStrokeBounds(const FrameSignature& sig,
                                   float& outRx, float& outRy, float& outRw, float& outRh);

    // Zamansal Sabitlik Maskesini günceller: hareketli 3D kenarları eler, sabit yatay yazı şeritlerini işaretler.
    void updateTemporalMask(const FrameSignature& curr, const FrameSignature& prev,
                            int minAge, int minRunLen, TemporalMask& state);

    // Zorunlu (forced) OCR sonrası maskeyi anlık imzadan başlatır (ertesi karede çift OCR'ı önler).
    void seedTemporalMaskFromSignature(const FrameSignature& sig, int minRunLen, TemporalMask& state);

    // İki kareyi YALNIZCA zamansal sabitlik maskesindeki harf hücreleri üzerinden kıyaslar!
    FrameDiff compareMaskedSignatures(const FrameSignature& curr, const TemporalMask& currMask,
                                      const FrameSignature& ref,  const TemporalMask& refMask);

    // İki kareyi normalize [0..1] konuşma kutusu ROI'si içinde maskeli harf hücreleriyle kıyaslar!
    FrameDiff compareMaskedSignaturesRoi(const FrameSignature& curr, const TemporalMask& currMask,
                                         const FrameSignature& ref,  const TemporalMask& refMask,
                                         float rx0, float ry0, float rx1, float ry1);

    // Verilen normalize ROI içinde kaç sabit yazı hücresi kaldığını sayar (aksiyonda altyazı hâlâ ekranda mı?).
    int countMaskedCellsInRoi(const TemporalMask& mask, float rx0, float ry0, float rx1, float ry1);

    // Yalnızca maskelenmiş sabit yazı şeritlerinin kapsayıcı kutusunu döndürür (3D savaş arka planını kırpar!).
    bool computeMaskedBounds(const TemporalMask& mask,
                             float& outRx, float& outRy, float& outRw, float& outRh);
}
