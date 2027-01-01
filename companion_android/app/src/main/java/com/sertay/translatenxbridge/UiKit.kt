package com.sertay.translatenxbridge

import androidx.annotation.DrawableRes
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.itemsIndexed
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.foundation.selection.selectableGroup
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.Check
import androidx.compose.material.icons.rounded.KeyboardArrowDown
import androidx.compose.material.icons.rounded.Search
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.ExperimentalMaterial3ExpressiveApi
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.ListItemColors
import androidx.compose.material3.ListItemDefaults
import androidx.compose.material3.MaterialExpressiveTheme
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.ModalBottomSheet
import androidx.compose.material3.MotionScheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.RadioButton
import androidx.compose.material3.SegmentedListItem
import androidx.compose.material3.Shapes
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.darkColorScheme
import androidx.compose.material3.rememberModalBottomSheetState
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.drawBehind
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.PasswordVisualTransformation
import androidx.compose.ui.text.input.VisualTransformation
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import kotlinx.coroutines.launch

/** PC uygulamasıyla aynı renkler (ui/src/app.css): nötr koyu zemin, vurgu logonun mavisi. */
private val Scheme = darkColorScheme(
    primary = Color(0xFF0A7FD0), onPrimary = Color.White, primaryContainer = Color(0xFF10293D), onPrimaryContainer = Color.White,
    secondary = Color.White, onSecondary = Color(0xFF0E0F12), secondaryContainer = Color(0xFF0A7FD0), onSecondaryContainer = Color.White,
    tertiary = Color(0xFFFF6A62), onTertiary = Color(0xFF0E0F12), tertiaryContainer = Color(0xFF3A1A1B), onTertiaryContainer = Color.White,
    error = Color(0xFFFF7A73), onError = Color(0xFF0E0F12), errorContainer = Color(0xFF2E1719), onErrorContainer = Color(0xFFFFDAD6),
    background = Color(0xFF0E0F12), onBackground = Color(0xFFFCFCFC), surface = Color(0xFF0E0F12), onSurface = Color(0xFFFCFCFC),
    surfaceVariant = Color(0xFF2A2E34), onSurfaceVariant = Color(0xFFA3A6AD), outline = Color(0xFF6B7078), outlineVariant = Color(0xFF2B2F36),
    surfaceDim = Color(0xFF0E0F12), surfaceBright = Color(0xFF2A2E34), surfaceContainerLowest = Color(0xFF0A0B0D),
    surfaceContainerLow = Color(0xFF131518), surfaceContainer = Color(0xFF17191D), surfaceContainerHigh = Color(0xFF212429),
    surfaceContainerHighest = Color(0xFF2A2E34)
)

val CardShape = RoundedCornerShape(12.dp)
private val AppShapes = Shapes(
    small = RoundedCornerShape(8.dp), medium = RoundedCornerShape(10.dp), large = CardShape, extraLarge = RoundedCornerShape(16.dp)
)

private fun DrawScope.light(color: Color, x: Float, y: Float, radius: Float) {
    val center = Offset(size.width * x, size.height * y)
    drawRect(Brush.radialGradient(listOf(color, color.copy(alpha = 0f)), center, radius))
}

/** Logonun iki rengi, ekranın arkasında çok hafif. */
fun Modifier.glow() = drawBehind {
    light(Color(0xFFFF4038).copy(alpha = 0.13f), 0.05f, 0f, 360.dp.toPx())
    light(Color(0xFF05A5F5).copy(alpha = 0.16f), 1.05f, 0f, 380.dp.toPx())
}

/** Son çevirinin kartı: aynı iki renk, belirgin. */
fun Modifier.banner() = clip(RoundedCornerShape(16.dp)).drawBehind {
    drawRect(Color(0xFF14213A))
    light(Color(0xFF05A5F5).copy(alpha = 0.85f), 1.04f, -0.06f, size.width * 0.78f)
    light(Color(0xFFFF4038).copy(alpha = 0.62f), -0.06f, 1.1f, size.width * 0.68f)
}

// Overlay'in kendi renkleri (main.cpp: getOverlayBoxColor, getOverlayTextColor)
val BoxColors = mapOf(
    "black" to Color.Black, "navy" to Color(0xFF112244), "slate" to Color(0xFF333344),
    "purple" to Color(0xFF331144), "white" to Color.White, "green" to Color(0xFF113322)
)
val TextColors = mapOf(
    "white" to Color.White, "yellow" to Color(0xFFFFEE33), "cyan" to Color(0xFF44EEFF), "green" to Color(0xFF66FF66), "black" to Color.Black
)

/** Overlay'deki örnek kutunun aynısı: seçilen stil, renk, saydamlık, yazı ve kutu boyutuyla. */
@Composable
fun BoxPreview(value: (String) -> String) {
    val classic = value("overlay_style") == "classic"
    val alpha = (value("overlay_opacity").toIntOrNull() ?: 85) / 100f
    val white = value("overlay_box_color") == "white"
    val box = if (classic) BoxColors[value("overlay_box_color")] ?: Color.Black else Color(0xFF001111)
    val (padX, padY) = when (value("overlay_box_pad")) {
        "compact" -> 7.dp to 5.dp
        "large" -> 19.dp to 13.dp
        else -> 13.dp to 9.dp
    }
    val shape = RoundedCornerShape(if (classic) 0.dp else 6.dp)
    Box(
        Modifier.fillMaxWidth().height(96.dp).clip(CardShape).drawBehind {
            val half = Size(size.width / 2, size.height / 2)
            drawRect(Color(0xFF225577))
            drawRect(Color(0xFF337799), size = half)
            drawRect(Color(0xFF337799), Offset(half.width, half.height), half)
        }.padding(horizontal = 12.dp),
        contentAlignment = Alignment.Center
    ) {
        val color = TextColors[value("overlay_text_color")] ?: if (classic && white) Color.Black else Color.White
        val size = when (value("overlay_font_scale")) { "small" -> 14.sp; "large" -> 22.sp; else -> 18.sp }
        Column(
            horizontalAlignment = Alignment.CenterHorizontally,
            modifier = Modifier.clip(shape).background(box.copy(alpha = alpha))
                .then(if (classic) Modifier.border(1.dp, (if (white) Color(0xFF444455) else Color(0xFF55BBFF)).copy(alpha = minOf(1f, alpha + 0.2f)), shape) else Modifier)
                .padding(padX, padY)
        ) {
            if (value("overlay_dual") == "on") {
                Text(
                    T("Original Text"), color = color.copy(alpha = 0.7f), fontSize = size * 0.85f, lineHeight = size,
                    maxLines = 1, overflow = TextOverflow.Ellipsis
                )
            }
            Text(
                if (classic) T("Custom Color Box") else T("Cinema Subtitle"),
                color = color, fontSize = size, lineHeight = size * 1.2f, maxLines = 1, overflow = TextOverflow.Ellipsis
            )
        }
    }
}

@OptIn(ExperimentalMaterial3ExpressiveApi::class)
@Composable
fun AppTheme(content: @Composable () -> Unit) =
    MaterialExpressiveTheme(colorScheme = Scheme, shapes = AppShapes, motionScheme = MotionScheme.expressive(), content = content)

@Composable
fun SectionTitle(text: String) {
    Text(
        text, style = MaterialTheme.typography.titleMedium, fontWeight = FontWeight.SemiBold,
        modifier = Modifier.padding(start = 4.dp, top = 16.dp, bottom = 4.dp)
    )
}

/** Bölümlü listenin satırları arasındaki ince boşluk. */
@OptIn(ExperimentalMaterial3ExpressiveApi::class)
val SegmentGap = Arrangement.spacedBy(ListItemDefaults.SegmentedGap)

@OptIn(ExperimentalMaterial3ExpressiveApi::class)
@Composable
fun rowColors(): ListItemColors = ListItemDefaults.segmentedColors(containerColor = MaterialTheme.colorScheme.surfaceContainer)

/** Köşeli zeminde simge. */
@Composable
fun Badge(@DrawableRes icon: Int, on: Boolean = false) {
    val c = MaterialTheme.colorScheme
    Box(Modifier.size(40.dp).clip(MaterialTheme.shapes.medium).background(if (on) c.primary else c.surfaceContainerHigh), contentAlignment = Alignment.Center) {
        Icon(painterResource(icon), null, Modifier.size(22.dp), tint = c.onSurface)
    }
}

class Choice(val id: String, @param:DrawableRes val icon: Int, val title: String, val detail: String)

@Composable
fun Choices(choices: List<Choice>, selected: String, onSelect: (String) -> Unit) {
    val scheme = MaterialTheme.colorScheme
    Column(Modifier.selectableGroup(), verticalArrangement = Arrangement.spacedBy(8.dp)) {
        for (c in choices) {
            val on = c.id == selected
            Surface(
                selected = on, onClick = { if (!on) onSelect(c.id) }, shape = CardShape,
                color = if (on) scheme.primaryContainer else scheme.surfaceContainer,
                border = if (on) BorderStroke(1.dp, scheme.primary) else null, modifier = Modifier.fillMaxWidth()
            ) {
                Row(Modifier.padding(14.dp), verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(14.dp)) {
                    Badge(c.icon, on)
                    Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(2.dp)) {
                        Text(c.title, style = MaterialTheme.typography.titleMedium, fontWeight = FontWeight.SemiBold)
                        Text(c.detail, style = MaterialTheme.typography.bodyMedium, color = scheme.onSurfaceVariant)
                    }
                    RadioButton(on, onClick = null)
                }
            }
        }
    }
}

@Composable
private fun Swatch(color: Color) {
    Box(Modifier.size(18.dp).clip(CircleShape).background(color).border(1.dp, MaterialTheme.colorScheme.outline, CircleShape))
}

/** Ad ve seçili değer; dokununca alttan liste açılır. */
@OptIn(ExperimentalMaterial3ExpressiveApi::class)
@Composable
fun PickerItem(
    label: String,
    options: List<Pair<String, String>>,
    selected: String,
    index: Int = 0,
    count: Int = 1,
    swatches: Map<String, Color> = emptyMap(),
    onSelect: (String) -> Unit
) {
    var open by remember { mutableStateOf(false) }
    val value = options.firstOrNull { it.first == selected }?.second ?: options[0].second
    val shown: @Composable () -> Unit = {
        Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            swatches[selected]?.let { Swatch(it) }
            Text(value, maxLines = 1, overflow = TextOverflow.Ellipsis)
        }
    }
    SegmentedListItem(
        onClick = { open = true },
        shapes = ListItemDefaults.segmentedShapes(index, count),
        colors = rowColors(),
        supportingContent = if (label.isEmpty()) null else shown,
        trailingContent = { Icon(Icons.Rounded.KeyboardArrowDown, null) }
    ) { if (label.isEmpty()) shown() else Text(label) }
    if (open) PickerSheet(label, options, selected, swatches, onClose = { open = false }, onSelect = onSelect)
}

private val MARKS = Regex("\\p{M}+")
private fun fold(s: String) = MARKS.replace(java.text.Normalizer.normalize(s.replace('ı', 'i'), java.text.Normalizer.Form.NFKD), "").lowercase()

@OptIn(ExperimentalMaterial3Api::class, ExperimentalMaterial3ExpressiveApi::class)
@Composable
private fun PickerSheet(
    title: String,
    options: List<Pair<String, String>>,
    selected: String,
    swatches: Map<String, Color>,
    onClose: () -> Unit,
    onSelect: (String) -> Unit
) {
    val sheet = rememberModalBottomSheetState(skipPartiallyExpanded = true)
    val scope = rememberCoroutineScope()
    var query by remember { mutableStateOf("") }
    val shown = remember(query, options) { fold(query.trim()).let { q -> options.filter { q in fold(it.second) || q == it.first } } }
    val list = rememberLazyListState((options.indexOfFirst { it.first == selected } - 2).coerceAtLeast(0))
    ModalBottomSheet(onDismissRequest = onClose, sheetState = sheet) {
        if (title.isNotEmpty()) {
            Text(title, style = MaterialTheme.typography.headlineSmall, modifier = Modifier.padding(start = 24.dp, end = 24.dp, bottom = 16.dp))
        }
        if (options.size > 12) {
            OutlinedTextField(
                value = query, onValueChange = { query = it }, singleLine = true, shape = CardShape,
                leadingIcon = { Icon(Icons.Rounded.Search, null) },
                modifier = Modifier.fillMaxWidth().padding(start = 16.dp, end = 16.dp, bottom = 12.dp)
            )
        }
        LazyColumn(
            state = list, verticalArrangement = SegmentGap,
            modifier = Modifier.weight(1f, fill = false).padding(start = 16.dp, end = 16.dp, bottom = 16.dp).clip(MaterialTheme.shapes.large)
        ) {
            itemsIndexed(shown, key = { _, o -> o.first }) { i, (id, name) ->
                val on = id == selected
                SegmentedListItem(
                    selected = on,
                    onClick = {
                        onSelect(id)
                        scope.launch { sheet.hide() }.invokeOnCompletion { onClose() }
                    },
                    shapes = ListItemDefaults.segmentedShapes(i, shown.size),
                    colors = ListItemDefaults.segmentedColors(containerColor = MaterialTheme.colorScheme.surfaceContainerHigh),
                    leadingContent = swatches[id]?.let { { Swatch(it) } },
                    trailingContent = if (on) ({ Icon(Icons.Rounded.Check, null) }) else null
                ) { Text(name) }
            }
        }
    }
}

@Composable
fun Field(value: String, label: String, modifier: Modifier = Modifier, secret: Boolean = false, hint: String = "", saved: Boolean = false, onChange: (String) -> Unit) {
    var show by remember { mutableStateOf(!secret) }
    OutlinedTextField(
        value = value, onValueChange = onChange, singleLine = true, shape = MaterialTheme.shapes.large,
        label = { Text(label, maxLines = 1, overflow = TextOverflow.Ellipsis) },
        placeholder = if (hint.isEmpty()) null else ({ Text(hint, maxLines = 1, overflow = TextOverflow.Ellipsis) }),
        supportingText = if (saved) ({ Text(hint) }) else null,
        visualTransformation = if (show) VisualTransformation.None else PasswordVisualTransformation(),
        trailingIcon = if (!secret) null else ({
            IconButton({ show = !show }) {
                Icon(
                    painterResource(R.drawable.ic_eye), null,
                    tint = if (show) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.onSurfaceVariant
                )
            }
        }),
        modifier = modifier.fillMaxWidth().widthIn(max = 640.dp)
    )
}
