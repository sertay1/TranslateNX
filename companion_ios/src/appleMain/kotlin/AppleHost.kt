@file:OptIn(ExperimentalForeignApi::class, BetaInteropApi::class, ExperimentalUnsignedTypes::class)

package com.sertay.translatenxbridge

import kotlinx.cinterop.BetaInteropApi
import kotlinx.cinterop.CPointer
import kotlinx.cinterop.ExperimentalForeignApi
import kotlinx.cinterop.ObjCObjectVar
import kotlinx.cinterop.addressOf
import kotlinx.cinterop.alloc
import kotlinx.cinterop.allocPointerTo
import kotlinx.cinterop.convert
import kotlinx.cinterop.memScoped
import kotlinx.cinterop.pointed
import kotlinx.cinterop.ptr
import kotlinx.cinterop.reinterpret
import kotlinx.cinterop.sizeOf
import kotlinx.cinterop.toKString
import kotlinx.cinterop.useContents
import kotlinx.cinterop.usePinned
import kotlinx.cinterop.value
import kotlinx.coroutines.suspendCancellableCoroutine
import kotlinx.io.IOException
import platform.CoreFoundation.CFDataCreate
import platform.CoreFoundation.CFDataCreateMutable
import platform.CoreFoundation.CFDataGetBytePtr
import platform.CoreFoundation.CFDataGetLength
import platform.CoreFoundation.CFRelease
import platform.CoreFoundation.CFStringCreateWithCString
import platform.CoreFoundation.kCFStringEncodingUTF8
import platform.CoreGraphics.CGBitmapContextCreate
import platform.CoreGraphics.CGBitmapContextCreateImage
import platform.CoreGraphics.CGColorSpaceCreateDeviceRGB
import platform.CoreGraphics.CGColorSpaceRelease
import platform.CoreGraphics.CGContextDrawImage
import platform.CoreGraphics.CGContextRelease
import platform.CoreGraphics.CGImageAlphaInfo
import platform.CoreGraphics.CGImageCreateWithImageInRect
import platform.CoreGraphics.CGImageGetHeight
import platform.CoreGraphics.CGImageGetWidth
import platform.CoreGraphics.CGImageRef
import platform.CoreGraphics.CGImageRelease
import platform.CoreGraphics.CGRectMake
import platform.CoreGraphics.kCGBitmapByteOrder32Big
import platform.Foundation.NSApplicationSupportDirectory
import platform.Foundation.NSBundle
import platform.Foundation.NSCaseInsensitiveSearch
import platform.Foundation.NSData
import platform.Foundation.NSDataWritingAtomic
import platform.Foundation.NSError
import platform.Foundation.NSFileManager
import platform.Foundation.NSHTTPURLResponse
import platform.Foundation.NSLocale
import platform.Foundation.NSMakeRange
import platform.Foundation.NSMutableURLRequest
import platform.Foundation.NSSearchPathForDirectoriesInDomains
import platform.Foundation.NSString
import platform.Foundation.NSURL
import platform.Foundation.NSURLErrorTimedOut
import platform.Foundation.NSURLRequest
import platform.Foundation.NSURLSession
import platform.Foundation.NSURLSessionConfiguration
import platform.Foundation.NSURLSessionTask
import platform.Foundation.NSURLSessionTaskDelegateProtocol
import platform.Foundation.NSUserDomainMask
import platform.Foundation.compare
import platform.Foundation.create
import platform.Foundation.dataTaskWithRequest
import platform.Foundation.preferredLanguages
import platform.Foundation.setHTTPBody
import platform.Foundation.setHTTPMethod
import platform.Foundation.setValue
import platform.Foundation.writeToFile
import platform.ImageIO.CGImageDestinationAddImage
import platform.ImageIO.CGImageDestinationCreateWithData
import platform.ImageIO.CGImageDestinationFinalize
import platform.ImageIO.CGImageSourceCreateImageAtIndex
import platform.ImageIO.CGImageSourceCreateWithData
import platform.Vision.VNImageRequestHandler
import platform.Vision.VNRecognizeTextRequest
import platform.Vision.VNRecognizedText
import platform.Vision.VNRecognizedTextObservation
import platform.Vision.VNRequestTextRecognitionLevelAccurate
import platform.darwin.NSObject
import platform.darwin.freeifaddrs
import platform.darwin.getifaddrs
import platform.darwin.ifaddrs
import platform.posix.AF_INET
import platform.posix.SOCK_DGRAM
import platform.posix.close
import platform.posix.connect
import platform.posix.memcpy
import platform.posix.sockaddr_in
import platform.posix.socket
import kotlin.coroutines.resume
import kotlin.coroutines.resumeWithException
import kotlin.experimental.ExperimentalNativeApi
import kotlin.native.ref.createCleaner
import kotlin.random.Random

internal fun NSData.toBytes(): ByteArray {
    val out = ByteArray(length.toInt())
    if (out.isNotEmpty()) out.usePinned { memcpy(it.addressOf(0), bytes, length) }
    return out
}

internal fun ByteArray.nsData(): NSData =
    if (isEmpty()) NSData() else usePinned { NSData.create(bytes = it.addressOf(0), length = size.convert()) }

/** Çözülmüş kare: Vision için CGImage, renk ve fark hesabı için aynı görüntünün RGBA baytları */
@OptIn(ExperimentalNativeApi::class)
internal class ApplePicture(
    val image: CGImageRef, private val rgba: ByteArray, private val stride: Int, private val x0: Int, private val y0: Int,
    override val width: Int, override val height: Int
) : Picture {
    @Suppress("unused")
    private val cleaner = createCleaner(image) { CGImageRelease(it) }

    override fun rgb(x: Int, y: Int): Int {
        val i = ((y0 + y) * stride + x0 + x) * 4
        return ((rgba[i].toInt() and 0xFF) shl 16) or ((rgba[i + 1].toInt() and 0xFF) shl 8) or (rgba[i + 2].toInt() and 0xFF)
    }

    override fun crop(x: Int, y: Int, w: Int, h: Int): Picture {
        val part = CGImageCreateWithImageInRect(image, CGRectMake(x.toDouble(), y.toDouble(), w.toDouble(), h.toDouble()))
            ?: throw IOException("Invalid area")
        return ApplePicture(part, rgba, stride, x0 + x, y0 + y, w, h)
    }

    override fun jpeg(): ByteArray {
        val type = CFStringCreateWithCString(null, "public.jpeg", kCFStringEncodingUTF8)
        val data = CFDataCreateMutable(null, 0)
        val dest = CGImageDestinationCreateWithData(data, type, 1u, null)
        try {
            if (dest == null) throw IOException("JPEG")
            CGImageDestinationAddImage(dest, image, null)
            if (!CGImageDestinationFinalize(dest)) throw IOException("JPEG")
            val out = ByteArray(CFDataGetLength(data).toInt())
            out.usePinned { memcpy(it.addressOf(0), CFDataGetBytePtr(data), out.size.convert()) }
            return out
        } finally {
            dest?.let { CFRelease(it) }
            data?.let { CFRelease(it) }
            type?.let { CFRelease(it) }
        }
    }
}

/** iPhone ve (testler için) Mac'te ortak olan kısım */
abstract class AppleHost(override val offline: OfflineTranslator) : Host {
    override val systemLanguage: String get() = NSLocale.preferredLanguages.firstOrNull()?.toString() ?: "en"

    // ─── Ağ ───

    private fun addresses(): List<Pair<String, String>> = memScoped {
        val list = allocPointerTo<ifaddrs>()
        if (getifaddrs(list.ptr) != 0) return emptyList()
        val out = ArrayList<Pair<String, String>>()
        var p: CPointer<ifaddrs>? = list.value
        while (p != null) {
            val a = p.pointed
            if (a.ifa_addr?.pointed?.sa_family?.toInt() == AF_INET) {
                val n = a.ifa_addr!!.reinterpret<sockaddr_in>().pointed.sin_addr.s_addr
                out.add(a.ifa_name!!.toKString() to (0..3).joinToString(".") { ((n shr (8 * it)) and 255u).toString() })
            }
            p = a.ifa_next
        }
        freeifaddrs(list.value)
        out
    }

    /** Wi-Fi (en0), yoksa iPhone'un paylaştığı ağ (bridge100) */
    override fun localIp(): String {
        val all = addresses().filter { (_, ip) -> CloudEngines.isLanAddress(ip) && !ip.startsWith("127.") }
        fun on(prefix: String) = all.firstOrNull { it.first.startsWith(prefix) && !it.second.startsWith("169.254.") }?.second
        return on("en0") ?: on("bridge") ?: on("en") ?: "127.0.0.1"
    }

    /** Yerel ağ izni Switch'e verilen ilk yanıtla sorulur; oyun başında kaçmasın diye açılışta sordurulur (Apple TN3179). */
    fun askForLocalNetwork() {
        val ip = localIp()
        if (ip.startsWith("127.")) return
        val net = ip.split('.').map { it.toUInt() }
        repeat(2) {
            val s = socket(AF_INET, SOCK_DGRAM, 0)
            if (s < 0) return
            memScoped {
                val to = alloc<sockaddr_in>()
                to.sin_len = sizeOf<sockaddr_in>().convert()
                to.sin_family = AF_INET.convert()
                to.sin_port = 0x0900u  // 9: discard
                to.sin_addr.s_addr = net[0] or (net[1] shl 8) or (net[2] shl 16) or (Random.nextInt(2, 254).toUInt() shl 24)
                connect(s, to.ptr.reinterpret(), sizeOf<sockaddr_in>().convert())
            }
            close(s)
        }
    }

    private class NoRedirects : NSObject(), NSURLSessionTaskDelegateProtocol {
        override fun URLSession(
            session: NSURLSession, task: NSURLSessionTask, willPerformHTTPRedirection: NSHTTPURLResponse,
            newRequest: NSURLRequest, completionHandler: (NSURLRequest?) -> Unit
        ) = completionHandler(null)
    }

    private val session: NSURLSession = NSURLSession.sessionWithConfiguration(
        NSURLSessionConfiguration.ephemeralSessionConfiguration, NoRedirects(), null
    )

    override suspend fun http(method: String, url: String, headers: Map<String, String>, body: ByteArray?, timeoutMs: Int): HttpReply =
        suspendCancellableCoroutine { done ->
            val address = NSURL.URLWithString(url) ?: throw IOException(T("Enter an address"))
            val req = NSMutableURLRequest(address)
            req.setHTTPMethod(method)
            req.setTimeoutInterval(timeoutMs / 1000.0)
            headers.forEach { (k, v) -> req.setValue(v, forHTTPHeaderField = k) }
            body?.let { req.setHTTPBody(it.nsData()) }
            val task = session.dataTaskWithRequest(req) { data, response, error ->
                val status = (response as? NSHTTPURLResponse)?.statusCode?.toInt()
                if (error != null || status == null) {
                    val timedOut = error?.code == NSURLErrorTimedOut
                    done.resumeWithException(IOException(T(if (timedOut) "No response" else "Could not connect")))
                } else done.resume(HttpReply(status, data?.toBytes()?.decodeToString().orEmpty()))
            }
            done.invokeOnCancellation { task.cancel() }
            task.resume()
        }

    // ─── Dosyalar ───

    private val folder: String by lazy {
        val base = NSSearchPathForDirectoriesInDomains(NSApplicationSupportDirectory, NSUserDomainMask, true).first().toString()
        "$base/TranslateNX".also { NSFileManager.defaultManager.createDirectoryAtPath(it, true, null, null) }
    }

    override fun asset(path: String): String? =
        NSBundle.mainBundle.resourcePath?.let { NSFileManager.defaultManager.contentsAtPath("$it/$path") }?.toBytes()?.decodeToString()

    override fun loadConfig(): String? = NSFileManager.defaultManager.contentsAtPath("$folder/config.json")?.toBytes()?.decodeToString()

    override fun saveConfig(json: String) {
        json.encodeToByteArray().nsData().writeToFile("$folder/config.json", NSDataWritingAtomic, null)
    }

    override fun compareNames(a: String, b: String, lang: String): Int {
        val s = NSString.create(string = a)
        return s.compare(b, NSCaseInsensitiveSearch, NSMakeRange(0u, s.length), NSLocale(if (lang == "zh-tw") "zh-Hant" else lang)).toInt()
    }

    // ─── Yazı okuma (Apple Vision) ───

    override fun decode(jpeg: ByteArray): Picture? {
        val data = jpeg.asUByteArray().usePinned { CFDataCreate(null, it.addressOf(0), jpeg.size.convert()) } ?: return null
        val source = CGImageSourceCreateWithData(data, null)
        val image = source?.let { CGImageSourceCreateImageAtIndex(it, 0u, null) }
        source?.let { CFRelease(it) }
        CFRelease(data)
        if (image == null) return null
        try {
            val w = CGImageGetWidth(image).toInt()
            val h = CGImageGetHeight(image).toInt()
            if (w < 16 || h < 16 || w > 4096 || h > 4096) return null
            val rgba = ByteArray(w * h * 4)
            val space = CGColorSpaceCreateDeviceRGB()
            val plain = rgba.usePinned { pin ->
                val flags = CGImageAlphaInfo.kCGImageAlphaNoneSkipLast.value or kCGBitmapByteOrder32Big
                val ctx = CGBitmapContextCreate(pin.addressOf(0), w.convert(), h.convert(), 8u, (w * 4).convert(), space, flags)
                    ?: return@usePinned null
                CGContextDrawImage(ctx, CGRectMake(0.0, 0.0, w.toDouble(), h.toDouble()), image)
                CGBitmapContextCreateImage(ctx).also { CGContextRelease(ctx) }
            }
            CGColorSpaceRelease(space)
            return plain?.let { ApplePicture(it, rgba, w, 0, 0, w, h) }
        } finally {
            CGImageRelease(image)
        }
    }

    /** Hata iletisi; başarılıysa null */
    private fun perform(picture: ApplePicture, request: VNRecognizeTextRequest): String? = memScoped {
        val error = alloc<ObjCObjectVar<NSError?>>()
        val handler = VNImageRequestHandler(cGImage = picture.image, options = emptyMap<Any?, Any>())
        if (handler.performRequests(listOf(request), error.ptr)) null else error.value?.localizedDescription ?: T("Unexpected response")
    }

    override fun recognize(picture: Picture, script: String): List<TextBox> {
        val request = VNRecognizeTextRequest(null)
        request.recognitionLevel = VNRequestTextRecognitionLevelAccurate
        request.usesLanguageCorrection = true
        request.minimumTextHeight = 0.015f
        when (script) {
            "japanese" -> request.recognitionLanguages = listOf("ja-JP", "en-US")
            "chinese" -> request.recognitionLanguages = listOf("zh-Hans", "zh-Hant", "en-US")
            "korean" -> request.recognitionLanguages = listOf("ko-KR", "en-US")
            else -> request.automaticallyDetectsLanguage = true
        }
        if (perform(picture as ApplePicture, request) != null) {
            request.usesCPUOnly = true  // hızlandırıcı kullanılamıyor (ör. simülatör)
            perform(picture, request)?.let { throw IOException(it) }
        }
        return request.results.orEmpty().mapNotNull { r ->
            val line = r as? VNRecognizedTextObservation ?: return@mapNotNull null
            val best = line.topCandidates(1u).firstOrNull() as? VNRecognizedText
            val text = best?.string?.trim().orEmpty()
            if (text.isEmpty()) return@mapNotNull null
            line.boundingBox.useContents {  // 0..1, sol alttan
                val x = origin.x.coerceIn(0.0, 0.98)
                val y = (1.0 - origin.y - size.height).coerceIn(0.0, 0.98)
                TextBox(x, y, size.width.coerceIn(0.02, 1.0 - x), size.height.coerceIn(0.02, 1.0 - y), text, score = best?.confidence?.toDouble() ?: 1.0)
            }
        }
    }
}
