@file:OptIn(ExperimentalForeignApi::class)

package com.sertay.translatenxbridge

import kotlinx.cinterop.ExperimentalForeignApi
import kotlinx.cinterop.ObjCSignatureOverride
import kotlinx.cinterop.readValue
import kotlinx.coroutines.suspendCancellableCoroutine
import kotlinx.coroutines.withTimeoutOrNull
import kotlinx.io.IOException
import platform.CoreGraphics.CGRectZero
import platform.Foundation.NSBundle
import platform.Foundation.NSData
import platform.Foundation.NSFileManager
import platform.Foundation.NSHTTPURLResponse
import platform.Foundation.NSNotificationCenter
import platform.Foundation.NSOperationQueue
import platform.Foundation.NSProcessInfo
import platform.Foundation.NSURL
import platform.Foundation.NSURLRequest
import platform.UIKit.UIApplication
import platform.UIKit.UIApplicationDidBecomeActiveNotification
import platform.UIKit.UIApplicationDidEnterBackgroundNotification
import platform.UIKit.UIBackgroundTaskIdentifier
import platform.UIKit.UIBackgroundTaskInvalid
import platform.UIKit.UIColor
import platform.UIKit.UIDevice
import platform.UIKit.UIScrollViewContentInsetAdjustmentBehavior
import platform.UIKit.UIStatusBarStyle
import platform.UIKit.UIStatusBarStyleLightContent
import platform.UIKit.UIViewController
import platform.WebKit.WKNavigation
import platform.WebKit.WKNavigationAction
import platform.WebKit.WKNavigationActionPolicy
import platform.WebKit.WKNavigationDelegateProtocol
import platform.WebKit.WKScriptMessage
import platform.WebKit.WKScriptMessageHandlerProtocol
import platform.WebKit.WKURLSchemeHandlerProtocol
import platform.WebKit.WKURLSchemeTaskProtocol
import platform.WebKit.WKUserContentController
import platform.WebKit.WKWebView
import platform.WebKit.WKWebViewConfiguration
import platform.darwin.NSObject
import platform.darwin.dispatch_async
import platform.darwin.dispatch_get_main_queue
import platform.posix.SIGPIPE
import platform.posix.SIG_IGN
import platform.posix.signal
import kotlin.coroutines.resume

interface Reply {
    fun send(lines: List<String>?)
}

/**
 * Apple'ın yalnızca Swift'ten kullanılabilen Translation kitaplığı (app/TranslateNX.swift).
 * Yanıt her iş parçacığından gelebilir; null: olmadı.
 */
interface NativeTranslator {
    /** 0: bu iOS sürümünde yok */
    fun languages(): Int
    /** Yanıt: ["2"] yüklü, ["1"] indirilebilir, ["0"] desteklenmiyor */
    fun status(src: String, dst: String, reply: Reply)
    fun translate(lines: List<String>, src: String, dst: String, reply: Reply)
    fun install(src: String, dst: String, reply: Reply)
}

private class AppleTranslator(private val native: NativeTranslator) : OfflineTranslator {
    override val languages get() = native.languages()

    private suspend fun ask(timeoutMs: Long, call: (Reply) -> Unit): List<String>? = withTimeoutOrNull(timeoutMs) {
        suspendCancellableCoroutine { c ->
            call(object : Reply {
                override fun send(lines: List<String>?) {
                    if (c.isActive) c.resume(lines)
                }
            })
        }
    }

    override suspend fun status(src: String, dst: String) =
        ask(3000) { native.status(tag(src), tag(dst), it) }?.firstOrNull()?.toIntOrNull() ?: 0

    override suspend fun translate(lines: List<String>, src: String, dst: String): List<String> =
        ask(6000) { native.translate(lines, tag(src), tag(dst), it) } ?: throw IOException(T("No response"))

    override suspend fun install(src: String, dst: String) {
        // İndirme dakikalar sürebilir; kapatılan pencerede iOS indirmeyi arkada sürdürür
        ask(30 * 60_000L) { native.install(tag(src), tag(dst), it) } ?: throw IOException(T("Download failed"))
    }

    private fun tag(code: String) = when (code) {
        "zh", "zh-cn" -> "zh-Hans"
        "zh-tw" -> "zh-Hant"
        "no" -> "nb"
        "iw" -> "he"
        "tl" -> "fil"
        "jw" -> "jv"
        else -> code
    }
}

private class PhoneHost(offline: OfflineTranslator) : AppleHost(offline) {
    override val deviceName = UIDevice.currentDevice.model  // iPhone, iPad

    override fun openUrl(url: String) = dispatch_async(dispatch_get_main_queue()) {
        NSURL.URLWithString(url)?.let { UIApplication.sharedApplication.openURL(it, emptyMap<Any?, Any>(), null) }
    }
}

/** Sayfa uygulamayla gelir: app://ui/... adresi paketteki web klasöründen okunur, internetten hiçbir şey yüklenmez. */
private class PageFiles : NSObject(), WKURLSchemeHandlerProtocol {
    private val types = mapOf(
        "html" to "text/html; charset=utf-8", "js" to "text/javascript; charset=utf-8", "css" to "text/css; charset=utf-8",
        "woff2" to "font/woff2", "png" to "image/png", "svg" to "image/svg+xml"
    )

    @ObjCSignatureOverride
    override fun webView(webView: WKWebView, startURLSchemeTask: WKURLSchemeTaskProtocol) {
        val url = startURLSchemeTask.request.URL!!
        val path = url.path.orEmpty().ifEmpty { "/" }.let { if (it == "/") "/index.html" else it }
        val data: NSData? = if (".." in path) null else
            NSFileManager.defaultManager.contentsAtPath("${NSBundle.mainBundle.resourcePath}/web$path")
        val headers = mapOf<Any?, Any?>("Content-Type" to (types[path.substringAfterLast('.')] ?: "application/octet-stream"))
        startURLSchemeTask.didReceiveResponse(NSHTTPURLResponse(url, if (data == null) 404 else 200, "HTTP/1.1", headers))
        startURLSchemeTask.didReceiveData(data ?: NSData())
        startURLSchemeTask.didFinish()
    }

    @ObjCSignatureOverride
    override fun webView(webView: WKWebView, stopURLSchemeTask: WKURLSchemeTaskProtocol) {}
}

/** Uygulamanın tek ekranı. Sayfa ile konuşma: window.webkit.messageHandlers.bridge ve window.tnxPush */
private class MainController(translator: NativeTranslator) : UIViewController(nibName = null, bundle = null) {
    private val phone = PhoneHost(AppleTranslator(translator))
    private val app: App
    private lateinit var web: WKWebView
    private var task: UIBackgroundTaskIdentifier = UIBackgroundTaskInvalid

    init {
        signal(SIGPIPE, SIG_IGN)
        host = phone
        app = App { json -> dispatch_async(dispatch_get_main_queue()) { run("window.tnxPush && window.tnxPush($json)") } }
    }

    private fun run(js: String) {
        if (::web.isInitialized) web.evaluateJavaScript(js.replace("\u2028", "\\u2028").replace("\u2029", "\\u2029"), null)
    }

    private val messages = object : NSObject(), WKScriptMessageHandlerProtocol {
        override fun userContentController(userContentController: WKUserContentController, didReceiveScriptMessage: WKScriptMessage) {
            app.call(didReceiveScriptMessage.body.toString())
        }
    }

    private val navigation = object : NSObject(), WKNavigationDelegateProtocol {
        override fun webView(webView: WKWebView, decidePolicyForNavigationAction: WKNavigationAction, decisionHandler: (WKNavigationActionPolicy) -> Unit) {
            val own = decidePolicyForNavigationAction.request.URL?.scheme == "app"
            decisionHandler(if (own) WKNavigationActionPolicy.WKNavigationActionPolicyAllow else WKNavigationActionPolicy.WKNavigationActionPolicyCancel)
        }

        // iOS bellek açmak için sayfayı kapatabilir: boş ekran kalmasın
        override fun webViewWebContentProcessDidTerminate(webView: WKWebView) {
            load()
        }
    }

    private fun load() {
        val page = NSProcessInfo.processInfo.environment["TNX_PAGE"] ?: "live"  // yalnızca derleme denemesi başka sayfayla açar
        web.loadRequest(NSURLRequest(NSURL.URLWithString("app://ui/index.html#$page")!!))
    }

    override fun loadView() {
        val config = WKWebViewConfiguration()
        config.setURLSchemeHandler(PageFiles(), forURLScheme = "app")
        config.userContentController.addScriptMessageHandler(messages, name = "bridge")
        web = WKWebView(CGRectZero.readValue(), config)
        web.navigationDelegate = navigation
        web.opaque = false
        web.backgroundColor = UIColor(red = 14 / 255.0, green = 15 / 255.0, blue = 18 / 255.0, alpha = 1.0)
        web.scrollView.scrollEnabled = false  // kaydırma sayfanın içindeki bölümlerde
        web.scrollView.contentInsetAdjustmentBehavior = UIScrollViewContentInsetAdjustmentBehavior.UIScrollViewContentInsetAdjustmentNever
        view = web
        load()
    }

    override fun viewDidLoad() {
        super.viewDidLoad()
        val center = NSNotificationCenter.defaultCenter
        center.addObserverForName(UIApplicationDidBecomeActiveNotification, null, NSOperationQueue.mainQueue) { active() }
        center.addObserverForName(UIApplicationDidEnterBackgroundNotification, null, NSOperationQueue.mainQueue) { background() }
        active()
    }

    private var running = false

    private fun active() {
        UIApplication.sharedApplication.idleTimerDisabled = true  // ekran kapanırsa iOS köprüyü durdurur
        endTask()
        if (running) return
        running = true
        app.resume()
        phone.askForLocalNetwork()
    }

    /** iOS kısa bir süre daha izin verir; süre bitince kapılar düzgün kapatılır, dönüşte yeniden açılır. */
    private fun background() {
        if (task != UIBackgroundTaskInvalid) return
        task = UIApplication.sharedApplication.beginBackgroundTaskWithName("bridge") { pause() }
        if (task == UIBackgroundTaskInvalid) pause()
    }

    private fun pause() {
        running = false
        app.pause { dispatch_async(dispatch_get_main_queue()) { endTask() } }
    }

    private fun endTask() {
        if (task == UIBackgroundTaskInvalid) return
        UIApplication.sharedApplication.endBackgroundTask(task)
        task = UIBackgroundTaskInvalid
    }

    override fun preferredStatusBarStyle(): UIStatusBarStyle = UIStatusBarStyleLightContent
}

fun mainController(translator: NativeTranslator): UIViewController = MainController(translator)
