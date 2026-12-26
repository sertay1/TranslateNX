package com.sertay.translatenxbridge

import kotlinx.io.IOException

data class Release(val version: String, val url: String = "", val size: Long = 0L)

/** GitHub'daki son sürüm. iPhone kendini güncelleyemez: yalnızca haber verilir ve sayfa açılır. */
object Updates {
    const val PAGE = "https://github.com/sertay1/TranslateNX/releases/latest"
    private const val LATEST = "https://api.github.com/repos/sertay1/TranslateNX/releases/latest"
    private const val FILES = "https://github.com/sertay1/TranslateNX/releases/download/"
    private val VERSION = Regex("(\\d+)\\.(\\d+)(?:\\.(\\d+))?")

    private fun parts(text: String): List<Int> =
        VERSION.find(text)?.groupValues?.drop(1)?.map { it.toIntOrNull() ?: 0 }.orEmpty()

    fun isNewer(latest: String, current: String): Boolean {
        val a = parts(latest)
        val b = parts(current)
        if (a.isEmpty() || b.isEmpty()) return false
        return a.zip(b).firstOrNull { it.first != it.second }?.let { it.first > it.second } ?: false
    }

    fun parse(json: String): Release {
        val o = JSONObject(json)
        val version = parts(o.optString("tag_name")).joinToString(".").ifEmpty { throw IOException(T("Unexpected response")) }
        val assets = o.optJSONArray("assets") ?: JSONArray()
        for (i in 0 until assets.length()) {
            val a = assets.optJSONObject(i) ?: continue
            val url = a.optString("browser_download_url")
            if (a.optString("name").endsWith(".ipa", ignoreCase = true) && url.startsWith(FILES)) {
                return Release(version, url, a.optDouble("size", 0.0).toLong())
            }
        }
        return Release(version)
    }

    suspend fun latest(): Release {
        val r = host.http("GET", LATEST, mapOf("User-Agent" to "TranslateNX", "Accept" to "application/vnd.github+json"), null, 15000)
        if (r.status == 403 || r.status == 429) throw IOException(T("Request limit exceeded"))
        if (r.status !in 200..299) throw IOException("HTTP ${r.status}")
        return parse(r.text)
    }
}
