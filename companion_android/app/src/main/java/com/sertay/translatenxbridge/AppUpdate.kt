package com.sertay.translatenxbridge

import android.content.Context
import android.content.Intent
import android.os.StatFs
import androidx.core.content.FileProvider
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.delay
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch
import org.json.JSONObject
import java.io.EOFException
import java.io.File
import java.io.FileOutputStream
import java.io.IOException
import java.net.HttpURLConnection
import java.net.ProtocolException
import java.net.SocketException
import java.net.SocketTimeoutException
import java.net.URL
import java.net.UnknownHostException
import java.security.MessageDigest
import javax.net.ssl.SSLException
import kotlin.coroutines.coroutineContext

/** GitHub sürümü; içinde APK yoksa url boştur. */
data class AppRelease(val version: String, val url: String = "", val size: Long = 0, val sha256: String = "")

data class UpdateState(
    val stage: Stage = Stage.IDLE,
    val release: AppRelease? = null,
    val part: Float = 0f,
    val error: String = "",
    val ask: Boolean = false,       // açılışta bulundu: kullanıcıya sor
    val install: File? = null       // indi: uygulama öndeyken Android'in kurulum ekranı açılır
) {
    enum class Stage { IDLE, CHECKING, LATEST, NEW, DOWNLOADING }

    val busy: Boolean get() = stage == Stage.CHECKING || stage == Stage.DOWNLOADING
}

/** Yeni sürümü GitHub'dan bulur ve indirir. Kurulumu Android'in kendisi, kullanıcı onaylayınca yapar. */
object AppUpdate {
    const val PAGE = "https://github.com/sertay1/TranslateNX/releases/latest"
    private const val LATEST = "https://api.github.com/repos/sertay1/TranslateNX/releases/latest"
    private const val FILES = "https://github.com/sertay1/TranslateNX/releases/download/"
    private const val CURRENT = BridgeServer.BRIDGE_VERSION

    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.IO)
    private var job: Job? = null
    private val _state = MutableStateFlow(UpdateState())
    val state: StateFlow<UpdateState> = _state.asStateFlow()

    private fun parts(version: String): List<Int> =
        Regex("(\\d+)\\.(\\d+)(?:\\.(\\d+))?").find(version)?.groupValues?.drop(1)?.map { it.toIntOrNull() ?: 0 }.orEmpty()

    fun isNewer(latest: String, current: String): Boolean {
        val a = parts(latest)
        val b = parts(current)
        if (a.isEmpty() || b.isEmpty()) return false
        for (i in 0..2) if (a[i] != b[i]) return a[i] > b[i]
        return false
    }

    fun parseRelease(body: String): AppRelease {
        val root = JSONObject(body)
        val version = parts(root.optString("tag_name")).joinToString(".")
        if (version.isEmpty()) throw IOException(T("Unexpected response"))
        val assets = root.optJSONArray("assets")
        for (i in 0 until (assets?.length() ?: 0)) {
            val a = assets!!.getJSONObject(i)
            val url = a.optString("browser_download_url")
            if (!a.optString("name").endsWith(".apk", true) || !url.startsWith(FILES)) continue
            val digest = a.optString("digest")
            return AppRelease(version, url, a.optLong("size"), if (digest.startsWith("sha256:")) digest.substring(7) else "")
        }
        return AppRelease(version)
    }

    private fun folder(context: Context) = File(context.cacheDir, "update")

    fun onAppOpened(context: Context) {
        if (_state.value.busy) return
        scope.launch {
            // Kurulmuş sürümün paketi yer kaplamasın
            folder(context).listFiles()?.forEach { if (!isNewer(it.name, CURRENT)) it.delete() }
        }
        if (BridgeStore.currentSettings.checkUpdates) check(byUser = false)
    }

    /** Açılıştaki denetim sessizdir: yalnızca yeni sürüm varsa sorar, hatayı göstermez. */
    fun check(byUser: Boolean = true) {
        if (_state.value.busy) return
        _state.value = UpdateState(UpdateState.Stage.CHECKING)
        job = scope.launch {
            _state.value = try {
                val rel = if (byUser) latest() else latestPatiently()
                when {
                    !isNewer(rel.version, CURRENT) -> UpdateState(UpdateState.Stage.LATEST)
                    rel.url.isEmpty() -> UpdateState(error = if (byUser) T("No downloadable file in the release") else "")
                    else -> UpdateState(UpdateState.Stage.NEW, rel, ask = !byUser)
                }
            } catch (e: Exception) {
                UpdateState(error = if (byUser) errorText(e) else "")
            }
        }
    }

    /** Uygulama açılırken Wi-Fi henüz bağlanıyor olabilir. */
    private suspend fun latestPatiently(): AppRelease {
        repeat(3) {
            runCatching { return latest() }
            delay(5_000)
        }
        return latest()
    }

    private fun latest(): AppRelease {
        val c = URL(LATEST).openConnection() as HttpURLConnection
        try {
            c.connectTimeout = 15_000
            c.readTimeout = 15_000
            c.setRequestProperty("User-Agent", "TranslateNX")
            c.setRequestProperty("Accept", "application/vnd.github+json")
            when (val code = c.responseCode) {
                200 -> return parseRelease(c.inputStream.bufferedReader().use { it.readText() })
                403, 429 -> throw IOException(T("Request limit exceeded"))
                else -> throw IOException("HTTP $code")
            }
        } finally {
            c.disconnect()
        }
    }

    fun dismiss() = _state.update { it.copy(ask = false) }

    fun cancel() {
        job?.cancel()
    }

    fun start(context: Context) {
        val cur = _state.value
        val rel = cur.release ?: return
        if (cur.busy) return
        _state.value = UpdateState(UpdateState.Stage.DOWNLOADING, rel)
        val app = context.applicationContext
        job = scope.launch {
            val waiting = UpdateState(UpdateState.Stage.NEW, rel)
            _state.value = try {
                waiting.copy(install = download(app, rel))
            } catch (_: CancellationException) {
                waiting
            } catch (e: Exception) {
                waiting.copy(error = "${T("Download failed")}: ${errorText(e)}")
            }
        }
    }

    private suspend fun download(context: Context, rel: AppRelease): File {
        val dir = folder(context).apply { mkdirs() }
        val apk = File(dir, "${rel.version}.apk")
        if (apk.length() == rel.size && matches(apk, rel.sha256)) return apk
        val need = rel.size * 2 + (50L shl 20)  // kurulum da bir kopya ister
        if (StatFs(dir.path).availableBytes < need) throw IOException(T("Not enough disk space ({0} MB needed)", need shr 20))
        dir.listFiles()?.forEach { if (!it.name.startsWith("${rel.version}.")) it.delete() }
        val part = File(dir, "${rel.version}.part")
        var fails = 0
        while (part.length() < rel.size) {
            val before = part.length()
            try {
                transfer(rel, part)
            } catch (e: IOException) {
                // Bağlantı koptu: kaldığı yerden sürdür, üç kez üst üste hiç ilerlemezse bırak
                fails = if (part.length() > before) 0 else fails + 1
                if (fails == 3) throw e
                delay(2_000)
            }
        }
        if (part.length() != rel.size || !matches(part, rel.sha256)) {
            part.delete()
            throw IOException(T("The downloaded file is damaged"))
        }
        if (!part.renameTo(apk)) throw IOException(T("Could not install the update"))
        return apk
    }

    private suspend fun transfer(rel: AppRelease, part: File) {
        val c = URL(rel.url).openConnection() as HttpURLConnection
        try {
            c.connectTimeout = 20_000
            c.readTimeout = 20_000
            c.setRequestProperty("User-Agent", "TranslateNX")
            if (part.length() > 0) c.setRequestProperty("Range", "bytes=${part.length()}-")
            val code = c.responseCode
            if (code != 200 && code != 206) throw IOException("HTTP $code")
            var done = if (code == 206) part.length() else 0L
            c.inputStream.use { input ->
                FileOutputStream(part, code == 206).use { out ->
                    val buf = ByteArray(1 shl 16)
                    while (done <= rel.size) {
                        coroutineContext.ensureActive()
                        val n = input.read(buf)
                        if (n < 0) break
                        out.write(buf, 0, n)
                        done += n
                        val p = (done * 200 / rel.size) / 200f
                        if (p != _state.value.part) _state.update { it.copy(part = p.coerceAtMost(1f)) }
                    }
                }
            }
            if (done < rel.size) throw EOFException()
        } finally {
            c.disconnect()
        }
    }

    private fun matches(file: File, sha256: String): Boolean {
        if (sha256.isEmpty()) return true
        val md = MessageDigest.getInstance("SHA-256")
        file.inputStream().use { input ->
            val buf = ByteArray(1 shl 16)
            while (true) {
                val n = input.read(buf)
                if (n < 0) break
                md.update(buf, 0, n)
            }
        }
        return md.digest().joinToString("") { "%02x".format(java.util.Locale.ROOT, it) } == sha256.lowercase(java.util.Locale.ROOT)
    }

    /** Android'in kurulum ekranı; izin gerekiyorsa onu da o ister. */
    fun openInstaller(context: Context, apk: File) {
        _state.update { it.copy(install = null) }
        try {
            val uri = FileProvider.getUriForFile(context, "${context.packageName}.update", apk)
            context.startActivity(
                Intent(Intent.ACTION_VIEW).setDataAndType(uri, "application/vnd.android.package-archive")
                    .addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION or Intent.FLAG_ACTIVITY_NEW_TASK)
            )
        } catch (_: Exception) {
            _state.update { it.copy(error = T("Could not install the update")) }
        }
    }

    private fun errorText(e: Exception): String = when (e) {
        is UnknownHostException, is SocketException, is SocketTimeoutException, is SSLException, is EOFException, is ProtocolException -> T("Could not connect")
        else -> e.message ?: e.javaClass.simpleName
    }
}
