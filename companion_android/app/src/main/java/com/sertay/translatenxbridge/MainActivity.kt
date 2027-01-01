package com.sertay.translatenxbridge

import android.Manifest
import android.annotation.SuppressLint
import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.net.Uri
import android.os.Build
import android.os.Bundle
import android.os.PowerManager
import android.os.SystemClock
import android.provider.Settings
import android.widget.Toast
import androidx.activity.ComponentActivity
import androidx.activity.SystemBarStyle
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.IntrinsicSize
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.consumeWindowInsets
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.imePadding
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.statusBarsPadding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.Home
import androidx.compose.material.icons.rounded.Info
import androidx.compose.material.icons.rounded.Settings
import androidx.compose.material.icons.rounded.Warning
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.ExperimentalMaterial3ExpressiveApi
import androidx.compose.material3.Icon
import androidx.compose.material3.LargeFlexibleTopAppBar
import androidx.compose.material3.ListItemDefaults
import androidx.compose.material3.LocalContentColor
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Scaffold
import androidx.compose.material3.SegmentedListItem
import androidx.compose.material3.ShortNavigationBar
import androidx.compose.material3.ShortNavigationBarItem
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.TopAppBarDefaults
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.mutableLongStateOf
import androidx.compose.runtime.mutableStateMapOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.input.nestedscroll.nestedScroll
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalLayoutDirection
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextDirection
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.LayoutDirection
import androidx.compose.ui.unit.dp
import androidx.core.content.ContextCompat
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleEventObserver
import androidx.lifecycle.compose.LocalLifecycleOwner

private enum class BridgeTab { HOME, SETTINGS, SWITCH;

    val label: String
        get() = when (this) {
            HOME -> T("Home")
            SETTINGS -> T("Settings")
            SWITCH -> T("Switch settings")
        }
}

class MainActivity : ComponentActivity() {

    private val notifPermissionLauncher = registerForActivityResult(
        ActivityResultContracts.RequestPermission()
    ) {
        BridgeService.start(this)
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        enableEdgeToEdge(
            statusBarStyle = SystemBarStyle.dark(android.graphics.Color.TRANSPARENT),
            navigationBarStyle = SystemBarStyle.dark(android.graphics.Color.TRANSPARENT)
        )
        BridgeStore.load(applicationContext)
        if (savedInstanceState == null) AppUpdate.onAppOpened(applicationContext)

        setContent {
            val ui by BridgeStore.state.collectAsState()

            AppTheme {
                val direction = if (I18n.isRtl) LayoutDirection.Rtl else LayoutDirection.Ltr
                CompositionLocalProvider(LocalLayoutDirection provides direction) {
                    TranslateNxApp(ui) { running ->
                        if (running) BridgeService.stop(this) else startWithPermissionCheck()
                    }
                    UpdateDialog()
                }
            }
        }
    }

    private fun startWithPermissionCheck() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU &&
            ContextCompat.checkSelfPermission(this, Manifest.permission.POST_NOTIFICATIONS) != PackageManager.PERMISSION_GRANTED
        ) {
            notifPermissionLauncher.launch(Manifest.permission.POST_NOTIFICATIONS)
        } else {
            BridgeService.start(this)
        }
    }
}

@OptIn(ExperimentalMaterial3ExpressiveApi::class)
@Composable
private fun TranslateNxApp(ui: BridgeUiState, onToggleBridge: (currentlyRunning: Boolean) -> Unit) {
    var tab by rememberSaveable { mutableStateOf(BridgeTab.HOME) }

    Scaffold(
        modifier = Modifier.background(MaterialTheme.colorScheme.background).glow(),
        containerColor = Color.Transparent, contentColor = MaterialTheme.colorScheme.onBackground,
        contentWindowInsets = WindowInsets(0),
        bottomBar = {
            ShortNavigationBar {
                for (t in BridgeTab.entries) {
                    ShortNavigationBarItem(
                        selected = t == tab,
                        onClick = { tab = t },
                        icon = {
                            when (t) {
                                BridgeTab.HOME -> Icon(Icons.Rounded.Home, null)
                                BridgeTab.SETTINGS -> Icon(Icons.Rounded.Settings, null)
                                BridgeTab.SWITCH -> Icon(painterResource(R.drawable.ic_console), null)
                            }
                        },
                        label = { Text(t.label, maxLines = 1, overflow = TextOverflow.Ellipsis) }
                    )
                }
            }
        }
    ) { inner ->
        Box(Modifier.fillMaxSize().padding(inner).consumeWindowInsets(inner).imePadding(), contentAlignment = Alignment.TopCenter) {
            when (tab) {
                BridgeTab.HOME -> HomeTab(ui, onSettings = { tab = BridgeTab.SETTINGS }) { onToggleBridge(ui.running) }
                BridgeTab.SETTINGS -> SettingsTab(ui.settings)
                BridgeTab.SWITCH -> SwitchTab(ui.switchSettings)
            }
        }
    }
}

/** Kaydırınca küçülen büyük başlıklı ayar sayfası. */
@OptIn(ExperimentalMaterial3Api::class, ExperimentalMaterial3ExpressiveApi::class)
@Composable
private fun Page(title: String, subtitle: String = "", content: @Composable ColumnScope.() -> Unit) {
    val scroll = TopAppBarDefaults.exitUntilCollapsedScrollBehavior()
    Scaffold(
        modifier = Modifier.nestedScroll(scroll.nestedScrollConnection),
        containerColor = Color.Transparent, contentColor = MaterialTheme.colorScheme.onBackground,
        contentWindowInsets = WindowInsets(0),
        topBar = {
            LargeFlexibleTopAppBar(
                title = { Text(title, fontWeight = FontWeight.Bold) },
                subtitle = if (subtitle.isEmpty()) null else ({ Text(subtitle, maxLines = 2, overflow = TextOverflow.Ellipsis) }),
                colors = TopAppBarDefaults.topAppBarColors(containerColor = Color.Transparent),
                scrollBehavior = scroll
            )
        }
    ) { inner ->
        Box(Modifier.fillMaxSize().padding(inner), contentAlignment = Alignment.TopCenter) {
            Column(
                Modifier.widthIn(max = 640.dp).fillMaxSize().verticalScroll(rememberScrollState()).padding(start = 16.dp, end = 16.dp, bottom = 24.dp),
                verticalArrangement = Arrangement.spacedBy(8.dp), content = content
            )
        }
    }
}

// ── Ana sayfa: bağlantı ve canlı çeviri ─────────────────────────────

@OptIn(ExperimentalMaterial3ExpressiveApi::class)
@Composable
private fun HomeTab(ui: BridgeUiState, onSettings: () -> Unit, onToggle: () -> Unit) {
    val context = LocalContext.current
    val lifecycleOwner = LocalLifecycleOwner.current
    var backgroundOk by remember { mutableStateOf(isIgnoringBatteryOptimizations(context)) }
    DisposableEffect(lifecycleOwner) {
        val observer = LifecycleEventObserver { _, event ->
            if (event == Lifecycle.Event.ON_RESUME) backgroundOk = isIgnoringBatteryOptimizations(context)
        }
        lifecycleOwner.lifecycle.addObserver(observer)
        onDispose { lifecycleOwner.lifecycle.removeObserver(observer) }
    }

    val update by AppUpdate.state.collectAsState()
    val latest = ui.logs.firstOrNull { it.isTranslation }
    val older = ui.logs.filter { it !== latest }
    LazyColumn(
        Modifier.widthIn(max = 640.dp).fillMaxSize().statusBarsPadding(),
        contentPadding = PaddingValues(start = 16.dp, end = 16.dp, top = 14.dp, bottom = 24.dp), verticalArrangement = Arrangement.spacedBy(10.dp)
    ) {
        item {
            Row(Modifier.fillMaxWidth().padding(bottom = 8.dp), verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(14.dp)) {
                Image(painterResource(R.drawable.logo), null, Modifier.width(96.dp))
                Text("TranslateNX", style = MaterialTheme.typography.headlineMedium, fontWeight = FontWeight.Bold, maxLines = 1)
            }
        }
        if (update.release != null) item { UpdateCard(update) }
        item { StatusRow(ui) }
        item { LiveCard(ui, latest, onToggle) }
        item {
            val height = ButtonDefaults.MediumContainerHeight
            val c = MaterialTheme.colorScheme
            Button(
                onClick = onToggle, shape = CardShape,
                colors = if (ui.running) ButtonDefaults.buttonColors(containerColor = c.errorContainer, contentColor = c.error)
                else ButtonDefaults.buttonColors(containerColor = c.onSurface, contentColor = c.surface),
                modifier = Modifier.fillMaxWidth().heightIn(min = height)
            ) {
                Text(if (ui.running) T("Stop") else T("Start"), style = MaterialTheme.typography.titleMedium, fontWeight = FontWeight.SemiBold)
            }
        }
        item {
            val names = mapOf("google" to T("Free"), "mlkit" to T("Offline"), "auto" to T("Auto"), "mymemory" to "MyMemory") + CloudEngines.OCR_CHOICES
            val tr = ui.settings.trEngine
            Row(Modifier.height(IntrinsicSize.Min), horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                EngineTile(
                    R.drawable.ic_globe, T("Translation"),
                    names[tr] ?: CloudEngines.TRANSLATE_CHOICES.firstOrNull { it.first == tr }?.second ?: tr, Modifier.weight(1f), onSettings
                )
                EngineTile(R.drawable.ic_eye, T("Reading"), names[ui.settings.ocrEngine] ?: T("Auto"), Modifier.weight(1f), onSettings)
            }
        }
        if (!backgroundOk) item { BackgroundItem() }
        if (ui.logs.isNotEmpty()) {
            item {
                Row(Modifier.fillMaxWidth().padding(top = 6.dp), verticalAlignment = Alignment.CenterVertically) {
                    Text(T("Live translation"), style = MaterialTheme.typography.titleLarge, fontWeight = FontWeight.SemiBold, modifier = Modifier.weight(1f))
                    TextButton(onClick = { BridgeStore.clearLogs() }) { Text(T("Clear"), color = MaterialTheme.colorScheme.onSurfaceVariant) }
                }
            }
            items(older) { LogCard(it) }
        }
    }
}

private fun copyText(context: Context, text: String) {
    val cm = context.getSystemService(Context.CLIPBOARD_SERVICE) as ClipboardManager
    cm.setPrimaryClip(ClipData.newPlainText("TranslateNX", text))
    Toast.makeText(context, T("Copied"), Toast.LENGTH_SHORT).show()
}

/** Bağlantı durumu ve Switch'e girilecek adres. */
@Composable
private fun StatusRow(ui: BridgeUiState) {
    val context = LocalContext.current
    val c = MaterialTheme.colorScheme
    val connected = ui.running && ui.switchConnected
    val dot = if (connected) Color(0xFF17C964) else if (ui.running) Color(0xFFF5B841) else c.outline
    Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp)) {
        Box {
            Badge(R.drawable.ic_console)
            Box(
                Modifier.align(Alignment.TopEnd).offset(x = 4.dp, y = (-4).dp).size(15.dp).clip(CircleShape).background(c.background)
                    .padding(3.dp).clip(CircleShape).background(dot)
            )
        }
        Text(
            if (connected) T("Switch connected") else if (ui.running) T("Waiting for Switch") else T("Off"),
            style = MaterialTheme.typography.titleMedium, fontWeight = FontWeight.SemiBold, maxLines = 2, overflow = TextOverflow.Ellipsis,
            modifier = Modifier.weight(1f)
        )
        if (ui.running) {
            Button(
                onClick = { copyText(context, ui.localIp) }, shape = MaterialTheme.shapes.medium,
                colors = ButtonDefaults.buttonColors(containerColor = c.onSurface, contentColor = c.surface),
                contentPadding = PaddingValues(horizontal = 14.dp)
            ) {
                Text("\u200E${ui.localIp}", fontWeight = FontWeight.SemiBold)
                Icon(painterResource(R.drawable.ic_copy), null, Modifier.padding(start = 8.dp).size(16.dp))
            }
        }
    }
}

// Oyun yazısı arayüzden bağımsız yönlüdür: Arapça arayüzde İngilizce satırın noktası sona gelsin
private val ByContent = TextStyle(textDirection = TextDirection.Content)

private val LogItem.isTranslation get() = original.isNotEmpty() || translated.isNotEmpty()

/** Son çeviri; henüz yoksa ne yapılacağı. */
@OptIn(ExperimentalMaterial3ExpressiveApi::class)
@Composable
private fun LiveCard(ui: BridgeUiState, latest: LogItem?, onStart: () -> Unit) {
    val context = LocalContext.current
    val type = MaterialTheme.typography
    val soft = Color.White.copy(alpha = 0.72f)
    val connected = ui.running && ui.switchConnected
    CompositionLocalProvider(LocalContentColor provides Color.White) {
        if (latest == null) {
            Column(
                Modifier.fillMaxWidth().banner().clickable(enabled = !ui.running, onClick = onStart).heightIn(min = 208.dp).padding(24.dp), horizontalAlignment = Alignment.CenterHorizontally,
                verticalArrangement = Arrangement.spacedBy(10.dp, Alignment.CenterVertically)
            ) {
                if (ui.running && !connected) CircularProgressIndicator(Modifier.size(36.dp), color = Color.White, strokeWidth = 3.dp)
                else Icon(painterResource(R.drawable.ic_console), null, Modifier.size(40.dp))
                Text(
                    if (connected) T("No translations yet") else if (ui.running) T("Use the same Wi-Fi as the Switch") else T("Tap to start"),
                    style = type.titleLarge, fontWeight = FontWeight.SemiBold, textAlign = TextAlign.Center
                )
                if (connected || !ui.running) Text(
                    if (connected) T("Translations appear here once TranslateNX is open on the Switch.") else T("Use the same Wi-Fi as the Switch"),
                    style = type.bodyMedium, textAlign = TextAlign.Center, color = soft
                )
            }
            return@CompositionLocalProvider
        }
        val text = latest.translated.ifEmpty { latest.detail }
        Column(Modifier.fillMaxWidth().banner().heightIn(min = 208.dp).padding(20.dp), verticalArrangement = Arrangement.SpaceBetween) {
            Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                Text(
                    latest.original, style = type.bodyMedium.merge(ByContent), color = soft, maxLines = 2,
                    overflow = TextOverflow.Ellipsis, modifier = Modifier.fillMaxWidth()
                )
                Text(
                    text, style = type.headlineSmall.merge(ByContent), fontWeight = FontWeight.SemiBold, maxLines = 6,
                    overflow = TextOverflow.Ellipsis, modifier = Modifier.fillMaxWidth()
                )
            }
            Row(Modifier.fillMaxWidth().padding(top = 18.dp), verticalAlignment = Alignment.Bottom, horizontalArrangement = Arrangement.spacedBy(24.dp)) {
                if (ui.lastTotalMs > 0L) {
                    Metric(ui.lastOcrMs, T("Reading"), soft)
                    Metric(ui.lastTrMs, T("Translation"), soft)
                }
                Box(Modifier.weight(1f))
                Box(
                    Modifier.size(44.dp).clip(MaterialTheme.shapes.medium).background(Color.White.copy(alpha = 0.16f)).clickable { copyText(context, text) },
                    contentAlignment = Alignment.Center
                ) { Icon(painterResource(R.drawable.ic_copy), T("Copied"), Modifier.size(20.dp)) }
            }
        }
    }
}

@Composable
private fun Metric(ms: Long, label: String, soft: Color) {
    Column {
        Text(label, style = MaterialTheme.typography.bodySmall, color = soft, maxLines = 1)
        Text("\u200E$ms ms", style = MaterialTheme.typography.titleSmall, fontWeight = FontWeight.SemiBold)
    }
}

/** Şu an ne kullanılıyor: dokununca ayarlara gider. */
@Composable
private fun EngineTile(icon: Int, title: String, value: String, modifier: Modifier, onClick: () -> Unit) {
    val c = MaterialTheme.colorScheme
    Surface(onClick = onClick, shape = CardShape, color = c.surfaceContainer, modifier = modifier.fillMaxHeight()) {
        Row(Modifier.padding(14.dp), verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp)) {
            Icon(painterResource(icon), null, Modifier.size(22.dp), tint = c.primary)
            Column(Modifier.weight(1f)) {
                Text(title, style = MaterialTheme.typography.bodySmall, color = c.onSurfaceVariant, maxLines = 1, overflow = TextOverflow.Ellipsis)
                Text(value, style = MaterialTheme.typography.titleSmall, fontWeight = FontWeight.SemiBold, maxLines = 2, overflow = TextOverflow.Ellipsis)
            }
        }
    }
}

@OptIn(ExperimentalMaterial3ExpressiveApi::class)
@Composable
private fun BackgroundItem() {
    val context = LocalContext.current
    SegmentedListItem(
        shapes = ListItemDefaults.segmentedShapes(0, 1), colors = rowColors(),
        trailingContent = {
            Button(onClick = { openBatteryOptimizationSettings(context) }, shape = MaterialTheme.shapes.medium) { Text(T("Allow")) }
        }
    ) { Text(T("Allow running in the background"), style = MaterialTheme.typography.bodyMedium) }
}

/** Eski çeviri (dokununca kopyalanır) ya da bildirim. */
@Composable
private fun LogCard(item: LogItem) {
    val context = LocalContext.current
    val c = MaterialTheme.colorScheme
    val type = MaterialTheme.typography
    if (item.isTranslation) {
        val text = item.translated.ifEmpty { item.detail }
        Surface(onClick = { copyText(context, text) }, shape = CardShape, color = c.surfaceContainer, modifier = Modifier.fillMaxWidth()) {
            Column(Modifier.padding(14.dp), verticalArrangement = Arrangement.spacedBy(4.dp)) {
                Text(
                    text, style = type.titleSmall.merge(ByContent), fontWeight = FontWeight.SemiBold, maxLines = 4,
                    overflow = TextOverflow.Ellipsis, modifier = Modifier.fillMaxWidth()
                )
                Text(
                    item.original, style = type.bodySmall.merge(ByContent), color = c.onSurfaceVariant, maxLines = 2,
                    overflow = TextOverflow.Ellipsis, modifier = Modifier.fillMaxWidth()
                )
                Text("\u200E${item.totalMs} ms", style = type.bodySmall, color = c.onSurfaceVariant, modifier = Modifier.padding(top = 2.dp))
            }
        }
        return
    }
    Surface(shape = CardShape, color = if (item.isError) c.errorContainer else c.surfaceContainer, modifier = Modifier.fillMaxWidth()) {
        Row(Modifier.padding(14.dp), horizontalArrangement = Arrangement.spacedBy(12.dp)) {
            Icon(
                if (item.isError) Icons.Rounded.Warning else Icons.Rounded.Info, null, Modifier.size(20.dp),
                tint = if (item.isError) c.error else c.primary
            )
            Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(2.dp)) {
                Text(item.title, style = type.bodyMedium)
                if (item.detail.isNotEmpty()) {
                    Text(item.detail, style = type.bodySmall, color = c.onSurfaceVariant, maxLines = 3, overflow = TextOverflow.Ellipsis)
                }
            }
            Text(item.time, style = type.bodySmall, color = c.onSurfaceVariant)
        }
    }
}

// ── Ayarlar ─────────────────────────────────────────────────────────

@Composable
private fun SettingsTab(settings: BridgeSettings) {
    val context = LocalContext.current
    val update: ((BridgeSettings) -> BridgeSettings) -> Unit = { BridgeStore.updateSettings(context, it) }
    Page(T("Settings")) {
        PickerItem(T("App language"), I18n.LANGUAGES + ("" to T("System language")), settings.uiLang) { id ->
            update { it.copy(uiLang = id) }
        }

        SectionTitle(T("Translation"))
        val engine = settings.trEngine
        val api = CloudEngines.isApiTranslator(engine)
        Choices(
            listOf(
                Choice("google", R.drawable.ic_globe, T("Free"), "${T("{0} languages", "100+")} · ${T("needs internet")}"),
                Choice("mlkit", R.drawable.ic_offline, T("Offline"), "${T("{0} languages", 59)} · ${T("works offline")}"),
                Choice("api", R.drawable.ic_key, "API", "DeepL, Google, OpenAI, Gemini…")
            ),
            if (api) "api" else if (engine == "mlkit") "mlkit" else "google"
        ) { id -> update { it.copy(trEngine = if (id == "api") "deepl" else id) } }
        if (api) TranslatorApi(settings, update)
        Field(settings.customNames, T("Names to keep (Link, Zelda...)")) { v -> update { it.copy(customNames = v) } }

        SectionTitle("${T("Reading")} (OCR)")
        val ocrApi = CloudEngines.isApiOcr(settings.ocrEngine)
        Choices(
            listOf(
                Choice("auto", R.drawable.ic_eye, T("Auto"), "${T("works offline")} · ${T("Reads every script by itself")}"),
                Choice("api", R.drawable.ic_key, "API", "Google Vision, OCR.space, Azure Vision")
            ),
            if (ocrApi) "api" else "auto"
        ) { id ->
            update { if (id == "api") it.copy(ocrEngine = "google_vision") else it.copy(ocrEngine = "auto", ocrScript = "auto") }
        }
        if (ocrApi) OcrApi(settings, update)

        UpdateSettings(settings)

        Text(
            "V${BridgeServer.BRIDGE_VERSION} · by SertAy", color = MaterialTheme.colorScheme.onSurfaceVariant,
            style = MaterialTheme.typography.bodySmall, textAlign = TextAlign.Center, modifier = Modifier.fillMaxWidth().padding(top = 16.dp)
        )
    }
}

@Composable
private fun TranslatorApi(settings: BridgeSettings, update: ((BridgeSettings) -> BridgeSettings) -> Unit) {
    val engine = settings.trEngine
    PickerItem("", CloudEngines.TRANSLATE_CHOICES, engine) { id -> update { it.copy(trEngine = id) } }
    key(engine) {
        val label = T("API key")
        when (engine) {
            "deepl" -> Field(settings.deeplKey, label, secret = true) { v -> update { it.copy(deeplKey = v.trim()) } }
            "google_cloud" -> Field(settings.googleApiKey, label, secret = true) { v -> update { it.copy(googleApiKey = v.trim()) } }
            "mymemory" -> Text(
                "${T("no key needed")} · ${T("limited per day")}", color = MaterialTheme.colorScheme.onSurfaceVariant,
                style = MaterialTheme.typography.bodyMedium, modifier = Modifier.padding(horizontal = 4.dp)
            )
            else -> Field(
                settings.apiKeys[engine].orEmpty(), if (engine == "custom_ai") T("API key (leave empty for a local server)") else label, secret = true
            ) { v -> update { it.copy(apiKeys = it.apiKeys + (engine to v.trim())) } }
        }
        if (engine == "azure") {
            Field(settings.azureRegion, T("Region"), hint = "westeurope") { v -> update { it.copy(azureRegion = v.trim()) } }
        }
        if (engine == "custom_ai") {
            Field(settings.customAiUrl, T("Address"), hint = "http://192.168.1.20:11434/v1") { v -> update { it.copy(customAiUrl = v.trim()) } }
        }
        if (engine in CloudEngines.PROVIDERS) {
            Field(settings.apiModels[engine].orEmpty(), T("Model (empty: automatic)")) { v ->
                update { it.copy(apiModels = it.apiModels + (engine to v.trim())) }
            }
        }
    }
}

@Composable
private fun OcrApi(settings: BridgeSettings, update: ((BridgeSettings) -> BridgeSettings) -> Unit) {
    PickerItem("", CloudEngines.OCR_CHOICES, settings.ocrEngine) { id -> update { it.copy(ocrEngine = id) } }
    key(settings.ocrEngine) {
        val label = T("API key")
        when (settings.ocrEngine) {
            "ocrspace" -> Field(settings.ocrSpaceApiKey, label, secret = true) { v -> update { it.copy(ocrSpaceApiKey = v.trim()) } }
            "azure_vision" -> {
                Field(settings.azureVisionKey, label, secret = true) { v -> update { it.copy(azureVisionKey = v.trim()) } }
                Field(settings.azureVisionEndpoint, T("Endpoint"), hint = "https://….azure.com") { v ->
                    update { it.copy(azureVisionEndpoint = v.trim()) }
                }
            }
            else -> Field(settings.visionApiKey, label, secret = true) { v -> update { it.copy(visionApiKey = v.trim()) } }
        }
    }
}

// ── Switch ayarları ─────────────────────────────────────────────────

@OptIn(ExperimentalMaterial3ExpressiveApi::class)
@Composable
private fun SwitchTab(switch: SwitchSettings) {
    val context = LocalContext.current
    var now by remember { mutableLongStateOf(SystemClock.elapsedRealtime()) }
    LaunchedEffect(Unit) {
        while (true) {
            now = SystemClock.elapsedRealtime()
            kotlinx.coroutines.delay(2000)
        }
    }
    val online = switch.isOnline(now)
    Page(T("Switch settings"), if (switch.known && online) T("Switch connected") else "") {
        if (!switch.known) {
            CompositionLocalProvider(LocalContentColor provides Color.White) {
                Column(
                    Modifier.fillMaxWidth().banner().padding(24.dp), horizontalAlignment = Alignment.CenterHorizontally,
                    verticalArrangement = Arrangement.spacedBy(12.dp)
                ) {
                    CircularProgressIndicator(Modifier.size(36.dp), color = Color.White, strokeWidth = 3.dp)
                    Text(
                        T("Open the TranslateNX overlay on your Switch while this app is running; its settings will appear here."),
                        style = MaterialTheme.typography.titleMedium, textAlign = TextAlign.Center
                    )
                    Text(
                        T("Needs TranslateNX 2.5.0 or newer on the Switch."), style = MaterialTheme.typography.bodyMedium,
                        color = Color.White.copy(alpha = 0.72f), textAlign = TextAlign.Center
                    )
                }
            }
            return@Page
        }
        Text(
            if (online) T("Changes are applied on the Switch right away.")
            else T("The overlay is not connected now; changes are applied when it connects."),
            color = MaterialTheme.colorScheme.onSurfaceVariant, style = MaterialTheme.typography.bodyMedium, modifier = Modifier.padding(horizontal = 4.dp)
        )
        for ((title, items) in SwitchSettings.groups()) {
            SectionTitle(title)
            if (items.any { it.first == "overlay_style" }) BoxPreview(switch::value)
            Column(verticalArrangement = SegmentGap) {
                items.forEachIndexed { i, (key, name) ->
                    val current = switch.value(key)
                    val options = remember(key, current, I18n.code) { SwitchSettings.options(key, current) }
                    val colors = when (key) {
                        "overlay_box_color" -> BoxColors
                        "overlay_text_color" -> TextColors
                        else -> emptyMap()
                    }
                    PickerItem(name, options, current, i, items.size, colors) { v -> BridgeStore.changeSwitchSetting(context, key, v) }
                }
            }
        }
        key(switch.keys.saves) { SwitchKeyFields(switch.keys) }
    }
}

/** Switch'in köprüsüz kullandığı anahtarlar. Kayıtlı anahtar buraya gelmez; yenisi overlay'deki kodla gönderilir. */
@Composable
private fun SwitchKeyFields(keys: SwitchKeys) {
    val values = remember { mutableStateMapOf<String, String>() }
    var code by remember { mutableStateOf("") }
    val scheme = MaterialTheme.colorScheme
    val note = keys.note
    Column(Modifier.padding(horizontal = 4.dp, vertical = 8.dp), verticalArrangement = Arrangement.spacedBy(12.dp)) {
        Text(
            T("A Bridge is optional: without it, the Switch translates with your own API keys."),
            color = scheme.onSurfaceVariant, style = MaterialTheme.typography.bodyMedium
        )
        for ((id, name) in SwitchKeys.NAMES) {
            val hint = if (keys.has[id] == true) T("Saved. Type to replace it, or enter - to delete it") else ""
            Field(values[id].orEmpty(), name, secret = true, hint = hint, saved = hint.isNotEmpty()) { values[id] = it }
        }
        Field(code, T("Enter the 6-digit code shown on your Switch")) { code = it }
        Text(
            T("Code") + ": " + listOf("TranslateNX", T("Translate Source"), T("API Keys")).joinToString(" › "),
            color = if (note == SwitchKeys.Note.CLOSED) scheme.error else scheme.onSurfaceVariant, style = MaterialTheme.typography.bodyMedium
        )
        when (note) {
            SwitchKeys.Note.WRONG -> Text(T("Wrong code"), color = scheme.error)
            SwitchKeys.Note.INVALID -> Text(T("Invalid API key"), color = scheme.error)
            SwitchKeys.Note.SAVED -> Text(T("Settings Saved!"), color = Color(0xFF4CD787))
            else -> {}
        }
        Button(
            onClick = { BridgeStore.sendSwitchKeys(code, values.toMap()) }, enabled = note != SwitchKeys.Note.SENDING, modifier = Modifier.fillMaxWidth()
        ) { Text(T("Save Changes")) }
    }
}

private fun isIgnoringBatteryOptimizations(context: Context): Boolean {
    val pm = context.getSystemService(Context.POWER_SERVICE) as? PowerManager ?: return true
    return pm.isIgnoringBatteryOptimizations(context.packageName)
}

@SuppressLint("BatteryLife")
private fun openBatteryOptimizationSettings(context: Context) {
    val direct = Intent(
        Settings.ACTION_REQUEST_IGNORE_BATTERY_OPTIMIZATIONS,
        Uri.parse("package:${context.packageName}")
    )
    try {
        context.startActivity(direct)
    } catch (_: Exception) {
        runCatching {
            context.startActivity(Intent(Settings.ACTION_IGNORE_BATTERY_OPTIMIZATION_SETTINGS))
        }
    }
}
