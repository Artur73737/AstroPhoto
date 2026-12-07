package com.astrophoto.settings

import androidx.compose.foundation.background
import androidx.compose.foundation.gestures.snapping.rememberSnapFlingBehavior
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyListState
import androidx.compose.foundation.lazy.LazyRow
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.hapticfeedback.HapticFeedbackType
import androidx.compose.ui.platform.LocalHapticFeedback
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import com.astrophoto.designsystem.displayName
import com.astrophoto.network.*
import com.astrophoto.protocol.*
import kotlinx.serialization.json.*
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.collectLatest
import kotlinx.coroutines.launch
import kotlin.math.abs
import kotlin.math.roundToInt

fun quickCameraParameters(state: RemoteState): List<JsonObject> {
    if (!state.authenticated || !state.snapshot.flag("connected")) return emptyList()
    val key = if (state.isZwo) "device_controls" else "properties"
    return state.snapshot.array(key).filterIsInstance<JsonObject>()
        .filter { it.text("id").isNotBlank() }
}

@Composable
fun CameraParameterStrip(
    parameters: List<JsonObject>,
    selectedId: String?,
    onScrollChanged: (Boolean) -> Unit,
    onCenteredClick: () -> Unit,
    onSelect: (String) -> Unit,
) {
    if (parameters.isEmpty()) return
    val ids = parameters.map { it.text("id") }
    val list = rememberLazyListState(ids.indexOf(selectedId).coerceAtLeast(0))
    val select by rememberUpdatedState(onSelect)
    val reportScroll by rememberUpdatedState(onScrollChanged)
    LaunchedEffect(list) {
        try {
            snapshotFlow { list.isScrollInProgress }.collect { reportScroll(it) }
        } finally {
            reportScroll(false)
        }
    }
    LaunchedEffect(list, ids) {
        snapshotFlow { list.centerIndex() }.collect { index -> index?.let(ids::getOrNull)?.let(select) }
    }
    CenteredCameraPicker(
        list, ids.size, Modifier.fillMaxWidth(0.6f).testTag("camera-parameter-strip"),
        snap = true, onCenteredClick = { onCenteredClick() },
    ) { index ->
        Text(
            parameterName(parameters[index]),
            color = if (index == list.centerIndex()) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.onSurfaceVariant,
            maxLines = 1,
            overflow = TextOverflow.Ellipsis,
            style = MaterialTheme.typography.labelSmall,
        )
    }
}

@Composable
private fun CenteredCameraPicker(
    list: LazyListState,
    count: Int,
    modifier: Modifier,
    enabled: Boolean = true,
    itemFraction: Float = 0.46f,
    snap: Boolean = false,
    onCenteredClick: (Int) -> Unit = {},
    item: @Composable (Int) -> Unit,
) {
    val scope = rememberCoroutineScope()
    Box(Modifier.fillMaxWidth(), contentAlignment = Alignment.Center) {
        BoxWithConstraints(modifier.height(36.dp)) {
            val itemWidth = maxWidth * itemFraction
            val fling = if (snap) rememberSnapFlingBehavior(list) else androidx.compose.foundation.gestures.ScrollableDefaults.flingBehavior()
            LazyRow(
                state = list,
                flingBehavior = fling,
                modifier = Modifier.fillMaxSize().padding(top = 3.dp),
                contentPadding = PaddingValues(horizontal = (maxWidth - itemWidth) / 2),
                userScrollEnabled = enabled,
            ) {
                items(count) { index ->
                    TextButton(
                        onClick = {
                            if (index == list.centerIndex()) onCenteredClick(index)
                            else scope.launch { list.animateScrollToItem(index) }
                        },
                        enabled = enabled,
                        contentPadding = PaddingValues(horizontal = 2.dp),
                        modifier = Modifier.width(itemWidth).fillParentMaxHeight(),
                    ) { item(index) }
                }
            }
            Box(
                Modifier.align(Alignment.TopCenter).size(width = 2.dp, height = 5.dp)
                    .background(MaterialTheme.colorScheme.primary, RoundedCornerShape(1.dp))
            )
        }
    }
}

private fun LazyListState.centerIndex(): Int? {
    val layout = layoutInfo
    val center = (layout.viewportStartOffset + layout.viewportEndOffset) / 2
    return layout.visibleItemsInfo.minByOrNull { abs(it.offset + it.size / 2 - center) }?.index
}

@Composable
fun CameraParameterRegulator(
    parameter: JsonObject,
    state: RemoteState,
    repository: RemoteRepository,
    modifier: Modifier = Modifier,
) {
    val id = parameter.text("id")
    val actual = parameter.text("value").toLongOrNull() ?: return
    val enabled = state.canChangeCamera && parameter.flag("writable")
    val minimum = parameter.text("min").toLongOrNull()
    val maximum = parameter.text("max").toLongOrNull()
    val choices = parameter.array("choices").filterIsInstance<JsonObject>()
        .mapNotNull { option -> option.text("value").toLongOrNull()?.let { it to option.text("label") } }
    val numericRange = minimum != null && maximum != null && maximum > minimum
    val exposurePresets = if (choices.isEmpty() && parameter.text("unit") == "us" && minimum != null && maximum != null) {
        exposureStops.filter { it in minimum..maximum }
    } else emptyList()
    val logarithmic = parameter.flag("logarithmic")
    val label = if (parameter.text("unit") == "us") exposureValue(actual, true)
    else parameter.text("label").takeIf { it.isNotBlank() }?.let { choiceLabel(parameter, it, true) }
        ?: parameterValue(parameter, actual)
    val haptics = LocalHapticFeedback.current
    fun apply(value: Long, automatic: Boolean = false) {
        if (!enabled) return
        haptics.performHapticFeedback(HapticFeedbackType.TextHandleMove)
        if (state.isZwo) {
            val controlId = id.toIntOrNull() ?: return
            repository.command("camera_set_native_control", buildJsonObject {
                put("id", controlId)
                put("value", value)
                put("automatic", automatic)
            })
        } else {
            repository.command("camera_set_property", buildJsonObject {
                put("property", id)
                put("value", value)
            })
        }
    }

    Surface(
        modifier = modifier.fillMaxWidth(0.6f).testTag("camera-parameter-regulator"),
        shape = RoundedCornerShape(16.dp),
        color = MaterialTheme.colorScheme.surface.copy(alpha = 0.78f),
    ) {
        Column(Modifier.padding(horizontal = 12.dp, vertical = 6.dp)) {
            Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
                Text(
                    "${parameterName(parameter)} · $label",
                    Modifier.weight(1f),
                    textAlign = TextAlign.Center,
                    style = MaterialTheme.typography.labelLarge,
                    maxLines = 2,
                    overflow = TextOverflow.Ellipsis,
                )
                if (parameter.flag("auto_supported")) {
                    FilterChip(
                        selected = parameter.flag("automatic"),
                        onClick = { apply(actual, !parameter.flag("automatic")) },
                        label = { Text("Auto") },
                        enabled = enabled,
                    )
                }
            }
            when {
                choices.size > 1 || exposurePresets.isNotEmpty() || (choices.isEmpty() && numericRange) -> {
                    val lastIndex = when {
                        choices.isNotEmpty() -> choices.lastIndex
                        exposurePresets.isNotEmpty() -> exposurePresets.lastIndex
                        else -> 100
                    }
                    val actualIndex = when {
                        choices.isNotEmpty() -> choices.indexOfFirst { it.first == actual }.coerceAtLeast(0)
                        exposurePresets.isNotEmpty() -> exposurePresets.indices.minBy { abs(exposurePresets[it] - actual) }
                        else -> (nativeFraction(actual, minimum!!, maximum!!, logarithmic) * lastIndex).roundToInt()
                    }
                    fun valueAt(index: Int): Long = when {
                        choices.isNotEmpty() -> choices[index].first
                        exposurePresets.isNotEmpty() -> exposurePresets[index]
                        else -> nativeSliderValue(index.toFloat() / lastIndex, minimum!!, maximum!!, logarithmic)
                    }
                    val list = rememberLazyListState(actualIndex)
                    val commit by rememberUpdatedState<(Int) -> Unit> { index ->
                        val value = valueAt(index)
                        if (value != actual) apply(value)
                    }
                    var tappedCenter by remember { mutableIntStateOf(0) }
                    LaunchedEffect(list, actualIndex, lastIndex, enabled) {
                        if (list.centerIndex() != actualIndex) list.scrollToItem(actualIndex)
                        if (enabled) {
                            var interacted = false
                            snapshotFlow { Triple(list.isScrollInProgress, list.centerIndex(), tappedCenter) }.collectLatest { (scrolling, index, taps) ->
                                if (scrolling) interacted = true
                                if ((interacted || taps > 0) && !scrolling && index != null && index in 0..lastIndex &&
                                    (index != actualIndex || taps > 0)) {
                                    delay(1_800L)
                                    commit(index)
                                }
                            }
                        }
                    }
                    CenteredCameraPicker(
                        list, lastIndex + 1, Modifier.fillMaxWidth(), enabled, itemFraction = 0.21f,
                        onCenteredClick = { tappedCenter++ },
                    ) { index ->
                        val valueLabel = if (choices.isNotEmpty()) choiceLabel(parameter, choices[index].second, false) else {
                            val value = if (index == actualIndex && exposurePresets.isEmpty()) actual else valueAt(index)
                            parameterValue(parameter, value, includeUnit = false)
                        }
                        Text(
                            valueLabel,
                            color = if (index == list.centerIndex()) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.onSurfaceVariant,
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis,
                            style = MaterialTheme.typography.labelSmall,
                        )
                    }
                }
                enabled && choices.isEmpty() && !state.isZwo -> {
                    var input by remember(actual) { mutableStateOf(actual.toString()) }
                    val number = input.toLongOrNull()?.takeIf { it in 0L..4294967295L }
                    Row(verticalAlignment = Alignment.CenterVertically) {
                        OutlinedTextField(
                            input, { input = it }, singleLine = true,
                            keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Number),
                            modifier = Modifier.weight(1f),
                        )
                        TextButton(onClick = { number?.let { apply(it) } }, enabled = number != null && number != actual) {
                            Text("Apply")
                        }
                    }
                }
            }
        }
    }
}

private fun parameterName(parameter: JsonObject): String = parameter.text("name").ifBlank {
    when (val id = parameter.text("id")) {
        "Av" -> "Aperture"
        "Tv" -> "Shutter speed"
        "AE" -> "Exposure mode"
        "WB" -> "White balance"
        "Kelvin" -> "Color temperature"
        "PictureStyle" -> "Picture style"
        "ImageQuality" -> "Image quality"
        else -> id.displayName()
    }
}

private val numericUnit = Regex("""^(.*\d)\s*(?:ms|µs|μs|us|s|sec|K|°C|°F|%|dB|EV|fps|px|V|mV|e−|e-|"|″)$""")

private fun withoutUnit(label: String): String =
    numericUnit.matchEntire(label.trim())?.groupValues?.get(1) ?: label

private fun parameterValue(parameter: JsonObject, value: Long, includeUnit: Boolean = true): String {
    val unit = parameter.text("unit")
    if (unit == "us") return exposureValue(value, includeUnit)
    val scale = parameter.text("display_scale").toBigDecimalOrNull()
    val number = scale?.multiply(value.toBigDecimal())?.stripTrailingZeros()?.toPlainString() ?: value.toString()
    return if (includeUnit) "$number $unit".trim() else number
}


private val decimalExposure = Regex("""^(\d+(?:\.\d+)?)\s*(ms|s|sec|"|″)$""")

private fun choiceLabel(parameter: JsonObject, label: String, includeUnit: Boolean): String {
    if (parameter.text("id") == "Tv") {
        decimalExposure.matchEntire(label.trim())?.destructured?.let { (number, unit) ->
            nativeRaw(number, if (unit == "ms") 1_000 else 1_000_000)?.let {
                return exposureValue(it, includeUnit)
            }
        }
    }
    return if (includeUnit) label else withoutUnit(label)
}

private val exposureDenominators = listOf(
    16000, 12000, 8000, 6000, 4000, 3000, 2000, 1500, 1000, 750,
    500, 350, 250, 200, 125, 90, 60, 45, 30, 20, 15, 10, 8, 6, 4, 3, 2,
)

private val exposureSeconds = listOf(
    1, 2, 3, 4, 6, 8, 12, 15, 20, 30, 40, 45, 50, 60, 70, 75, 80, 90,
    105, 120, 150, 180, 210, 240, 270, 300, 450, 600, 720, 900, 1200, 1800,
)

private val exposureStops = exposureDenominators.map { (1_000_000.0 / it).roundToInt().toLong() } +
    exposureSeconds.map { it * 1_000_000L }

private fun exposureValue(micros: Long, includeUnit: Boolean): String {
    val number = when {
        micros in 1 until 1_000_000L -> {
            val preset = exposureStops.indexOf(micros)
            val denominator = exposureDenominators.getOrNull(preset)
            val reciprocal = 1_000_000.0 / micros
            val nearest = reciprocal.roundToInt()
            when {
                denominator != null -> "1/$denominator"
                abs(nearest - reciprocal) / reciprocal <= 0.03 -> "1/$nearest"
                else -> {
                    val divisor = java.math.BigInteger.valueOf(micros)
                        .gcd(java.math.BigInteger.valueOf(1_000_000)).toLong()
                    if (1_000_000 / divisor <= 100) "${micros / divisor}/${1_000_000 / divisor}"
                    else "1/${nearest.coerceAtLeast(2)}"
                }
            }
        }
        includeUnit && micros >= 120_000_000 && micros % 60_000_000 == 0L ->
            return "${micros / 60_000_000} min"
        else -> nativeDisplay((micros / 100_000.0).roundToInt().toLong(), 10)
    }
    return if (includeUnit) "$number s" else number
}
