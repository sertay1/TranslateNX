package com.sertay.translatenxbridge

import android.content.Context
import android.content.Intent
import android.net.Uri
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.ExperimentalMaterial3ExpressiveApi
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.ListItemDefaults
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.SegmentedListItem
import androidx.compose.material3.Surface
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.LifecycleResumeEffect

private fun openReleasePage(context: Context) {
    runCatching { context.startActivity(Intent(Intent.ACTION_VIEW, Uri.parse(AppUpdate.PAGE)).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)) }
}

private fun AppRelease.label() = "\u200EV$version · ${size shr 20} MB"

/** Açılışta yeni sürüm bulunduysa sorar; indirme bitince kurulum ekranını açar. */
@Composable
fun UpdateDialog() {
    val u by AppUpdate.state.collectAsState()
    val context = LocalContext.current
    LifecycleResumeEffect(u.install) {
        u.install?.let { AppUpdate.openInstaller(context, it) }
        onPauseOrDispose { }
    }
    val rel = u.release
    if (!u.ask || rel == null) return
    AlertDialog(
        onDismissRequest = AppUpdate::dismiss,
        title = { Text(T("New update available!")) },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(12.dp)) {
                Text(
                    "\u200EV${BridgeServer.BRIDGE_VERSION} → ${rel.label()}", style = MaterialTheme.typography.titleMedium,
                    fontWeight = FontWeight.SemiBold, color = MaterialTheme.colorScheme.onSurface
                )
                Text(T("Your settings and API keys are kept."))
                TextButton(onClick = { openReleasePage(context) }, contentPadding = PaddingValues(0.dp)) { Text(T("What's new")) }
            }
        },
        dismissButton = { TextButton(onClick = AppUpdate::dismiss) { Text(T("Later")) } },
        confirmButton = { Button(onClick = { AppUpdate.start(context) }) { Text(T("Update Now")) } }
    )
}

/** Bekleyen veya süren güncelleme: ana sayfada ve Ayarlar'da aynı kart. */
@Composable
fun UpdateCard(u: UpdateState) {
    val rel = u.release ?: return
    val context = LocalContext.current
    val c = MaterialTheme.colorScheme
    val type = MaterialTheme.typography
    val downloading = u.stage == UpdateState.Stage.DOWNLOADING
    Surface(shape = CardShape, color = c.surfaceContainer, modifier = Modifier.fillMaxWidth()) {
        Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(12.dp)) {
            Column(verticalArrangement = Arrangement.spacedBy(2.dp)) {
                Text(
                    if (downloading) "${T("Downloading")} · ${(u.part * 100).toInt()}%" else T("New update available!"),
                    style = type.titleMedium, fontWeight = FontWeight.SemiBold
                )
                Text(rel.label(), style = type.bodyMedium, color = c.onSurfaceVariant)
            }
            if (downloading) LinearProgressIndicator(progress = { u.part }, modifier = Modifier.fillMaxWidth(), trackColor = c.surfaceContainerHighest)
            if (u.error.isNotEmpty()) Text(u.error, style = type.bodyMedium, color = c.error)
            Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp, Alignment.End), verticalAlignment = Alignment.CenterVertically) {
                if (downloading) {
                    TextButton(onClick = AppUpdate::cancel) { Text(T("Cancel")) }
                } else {
                    TextButton(onClick = { openReleasePage(context) }) { Text(T("What's new")) }
                    Button(onClick = { AppUpdate.start(context) }, shape = MaterialTheme.shapes.medium) { Text(T("Update Now")) }
                }
            }
        }
    }
}

@OptIn(ExperimentalMaterial3ExpressiveApi::class)
@Composable
fun UpdateSettings(settings: BridgeSettings) {
    val u by AppUpdate.state.collectAsState()
    val context = LocalContext.current
    val c = MaterialTheme.colorScheme
    val toggle: (Boolean) -> Unit = { on -> BridgeStore.updateSettings(context) { it.copy(checkUpdates = on) } }
    SectionTitle(T("Updates"))
    Column(verticalArrangement = SegmentGap) {
        SegmentedListItem(
            shapes = ListItemDefaults.segmentedShapes(0, 2), colors = rowColors(),
            supportingContent = {
                when {
                    u.stage == UpdateState.Stage.CHECKING -> Text(T("Checking GitHub..."))
                    u.stage == UpdateState.Stage.LATEST -> Text(T("You are up to date!"), color = Color(0xFF4CD787))
                    u.release == null && u.error.isNotEmpty() -> Text(u.error, color = c.error)
                    else -> Text("\u200EV${BridgeServer.BRIDGE_VERSION}")
                }
            },
            trailingContent = {
                Button(
                    onClick = { AppUpdate.check() }, enabled = !u.busy, shape = MaterialTheme.shapes.medium,
                    colors = ButtonDefaults.buttonColors(containerColor = c.surfaceContainerHighest, contentColor = c.onSurface)
                ) { Text(T("Check")) }
            }
        ) { Text(T("Current Version")) }
        SegmentedListItem(
            onClick = { toggle(!settings.checkUpdates) },
            shapes = ListItemDefaults.segmentedShapes(1, 2), colors = rowColors(),
            trailingContent = { Switch(settings.checkUpdates, onCheckedChange = null) }
        ) { Text(T("Check when the app opens")) }
    }
    UpdateCard(u)
}
