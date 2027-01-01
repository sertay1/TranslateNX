package com.sertay.translatenxbridge

import android.annotation.SuppressLint
import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.content.Context
import android.content.Intent
import android.content.pm.ServiceInfo
import android.net.wifi.WifiManager
import android.os.Build
import android.os.IBinder
import android.os.PowerManager
import android.os.SystemClock
import androidx.core.app.NotificationCompat
import androidx.core.app.ServiceCompat
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch

class BridgeService : Service() {

    companion object {
        const val ACTION_START = "com.sertay.translatenxbridge.START"
        const val ACTION_STOP = "com.sertay.translatenxbridge.STOP"
        private const val CHANNEL_ID = "translatenx_bridge_channel"
        private const val NOTIF_ID = 8765
        private const val NOTIF_THROTTLE_MS = 1000L

        fun start(context: Context) {
            val intent = Intent(context, BridgeService::class.java).setAction(ACTION_START)
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
                context.startForegroundService(intent)
            } else {
                context.startService(intent)
            }
        }

        fun stop(context: Context) {
            val intent = Intent(context, BridgeService::class.java).setAction(ACTION_STOP)
            context.startService(intent)
        }
    }

    private var engine: OcrAndTranslator? = null
    private var server: BridgeServer? = null
    private var wakeLock: PowerManager.WakeLock? = null
    private val wifiLocks = mutableListOf<WifiManager.WifiLock>()
    private var multicastLock: WifiManager.MulticastLock? = null
    private val serviceScope = CoroutineScope(SupervisorJob() + Dispatchers.Default)
    private var notifJob: Job? = null

    override fun onBind(intent: Intent?): IBinder? = null

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        if (intent?.action == ACTION_STOP) {
            stopBridge()
            stopSelf()
            return START_NOT_STICKY
        }

        BridgeStore.load(applicationContext)
        ensureNotificationChannel()

        val ip = NetworkUtils.getLocalIpv4Address()
        val port = BridgeStore.currentSettings.port
        val initialTitle = BridgeNotificationFormatter.formatTitle(0, 0L)
        val notif = buildNotification(initialTitle, "$ip:$port")

        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
            ServiceCompat.startForeground(
                this,
                NOTIF_ID,
                notif,
                ServiceInfo.FOREGROUND_SERVICE_TYPE_CONNECTED_DEVICE
            )
        } else {
            startForeground(NOTIF_ID, notif)
        }

        if (server == null) {
            acquireLocks()
            val eng = OcrAndTranslator()
            val srv = BridgeServer(eng)
            try {
                srv.start(port)
                engine = eng
                server = srv
                BridgeStore.setRunning(true)
                val cfg = BridgeStore.currentSettings
                val ocrDesc = if (cfg.ocrEngine == "auto") "ML Kit" else cfg.ocrEngine
                BridgeStore.logInfo(T("Bridge started"), "$ip:$port • $ocrDesc + ${cfg.trEngine}")
                startNotificationObserver(initialTitle, "$ip:$port")
            } catch (e: Exception) {
                BridgeStore.setRunning(false)
                BridgeStore.logInfo(T("Could not start"), e.message ?: "", isError = true)
                eng.close()
                releaseLocks()
                stopSelf()
            }
        }
        return START_STICKY
    }

    override fun onDestroy() {
        stopBridge()
        serviceScope.cancel()
        super.onDestroy()
    }

    private fun startNotificationObserver(initialTitle: String, initialSub: String) {
        notifJob?.cancel()
        val mgr = getSystemService(Context.NOTIFICATION_SERVICE) as NotificationManager
        var lastTitle = initialTitle
        var lastSub = initialSub
        var lastUpdateMs = 0L
        var hadConnected = false

        notifJob = serviceScope.launch {
            launch {
                while (true) {
                    delay(5_000L)
                    BridgeStore.expireSwitch()
                }
            }
            BridgeStore.state.collect { st ->
                if (!st.running) return@collect
                val title = BridgeNotificationFormatter.formatTitle(st.requestCount, st.lastTotalMs)
                val sub = st.displayAddress
                if (title == lastTitle && sub == lastSub) return@collect

                val now = SystemClock.elapsedRealtime()
                val firstConnect = !hadConnected && st.requestCount > 0
                if (!firstConnect && now - lastUpdateMs < NOTIF_THROTTLE_MS) return@collect

                lastTitle = title
                lastSub = sub
                lastUpdateMs = now
                if (st.requestCount > 0) hadConnected = true
                runCatching { mgr.notify(NOTIF_ID, buildNotification(title, sub)) }
            }
        }
    }

    private fun stopBridge() {
        notifJob?.cancel()
        notifJob = null
        val wasRunning = server != null
        server?.stop()
        server = null
        engine?.close()
        engine = null
        releaseLocks()
        ServiceCompat.stopForeground(this, ServiceCompat.STOP_FOREGROUND_REMOVE)
        if (wasRunning || BridgeStore.state.value.running) {
            BridgeStore.setRunning(false)
            BridgeStore.logInfo(T("Bridge stopped"))
        }
    }

    @SuppressLint("WakelockTimeout")
    private fun acquireLocks() {
        try {
            val pm = getSystemService(Context.POWER_SERVICE) as PowerManager
            wakeLock = pm.newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "TranslateNX::BridgeWakeLock").apply {
                // Süre sınırı yok: 6 saatte sessizce kopuyordu. stopBridge() ve onDestroy() bırakır.
                acquire()
            }
        } catch (_: Exception) {}

        try {
            val wm = applicationContext.getSystemService(Context.WIFI_SERVICE) as WifiManager
            // LOW_LATENCY yalnızca ekran açık ve uygulama öndeyken etkili; ekran kapalıyken HIGH_PERF gerekir
            @Suppress("DEPRECATION")
            val modes = mutableListOf(WifiManager.WIFI_MODE_FULL_HIGH_PERF)
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) modes.add(WifiManager.WIFI_MODE_FULL_LOW_LATENCY)
            for (m in modes) {
                wifiLocks.add(wm.createWifiLock(m, "TranslateNX::WifiLock$m").apply { acquire() })
            }
            // Wi-Fi sürücüsü broadcast'i filtrelemesin (Switch UDP otomatik keşfi için)
            multicastLock = wm.createMulticastLock("TranslateNX::Discovery").apply {
                setReferenceCounted(false)
                acquire()
            }
        } catch (_: Exception) {}
    }

    private fun releaseLocks() {
        runCatching { if (wakeLock?.isHeld == true) wakeLock?.release() }
        wifiLocks.forEach { l -> runCatching { if (l.isHeld) l.release() } }
        runCatching { if (multicastLock?.isHeld == true) multicastLock?.release() }
        wakeLock = null
        wifiLocks.clear()
        multicastLock = null
    }

    private fun ensureNotificationChannel() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
            val mgr = getSystemService(NotificationManager::class.java)
            val ch = NotificationChannel(
                CHANNEL_ID,
                "TranslateNX",
                NotificationManager.IMPORTANCE_LOW
            ).apply {
                description = T("Keeps the bridge running while the screen is off.")
            }
            mgr.createNotificationChannel(ch)
        }
    }

    private fun buildNotification(title: String, subtitle: String): Notification {
        val openIntent = PendingIntent.getActivity(
            this,
            0,
            Intent(this, MainActivity::class.java).addFlags(Intent.FLAG_ACTIVITY_SINGLE_TOP),
            PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT
        )
        val stopIntent = PendingIntent.getService(
            this,
            1,
            Intent(this, BridgeService::class.java).setAction(ACTION_STOP),
            PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT
        )
        return NotificationCompat.Builder(this, CHANNEL_ID)
            .setSmallIcon(R.drawable.ic_console)
            .setContentTitle(title)
            .setContentText(subtitle)
            .setOngoing(true)
            .setOnlyAlertOnce(true)
            .setContentIntent(openIntent)
            .addAction(0, T("Stop"), stopIntent)
            .build()
    }
}
