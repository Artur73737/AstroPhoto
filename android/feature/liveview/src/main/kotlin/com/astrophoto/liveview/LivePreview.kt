package com.astrophoto.liveview

import android.os.Build
import android.provider.Settings
import androidx.compose.foundation.*
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.*
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clipToBounds
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.input.PasswordVisualTransformation
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import com.astrophoto.designsystem.*


import com.astrophoto.network.*
import com.astrophoto.protocol.*

import kotlinx.coroutines.launch
import kotlinx.serialization.json.*
import java.util.Locale

@Composable fun LivePreview(state: RemoteState, repository: RemoteRepository, mode: String, showCapture: Boolean, showHistogram: Boolean, onPair: () -> Unit, modifier: Modifier = Modifier, showGrid: Boolean = true, rotation: Int = 0) {
    val captureView = showCapture && !state.isZwo
    val connected = state.snapshot.flag("connected")
    val live = state.snapshot.flag("live_view")
    val autoPoint = state.ui.flag("auto_focus_point")
    val pointAf = state.snapshot.obj("point_autofocus")
    val captureBusy = state.captureActive
    val afBusy = pointAf.flag("active") || state.snapshot.obj("autofocus").flag("active")
            Box(modifier.fillMaxWidth().padding(horizontal = 8.dp).clip(RoundedCornerShape(12.dp)).background(Color(0xFF0B1012)), contentAlignment = Alignment.Center) {
                val image = if (captureView) state.thumbnail else state.image
                if (image != null) {
                    BoxWithConstraints(Modifier.fillMaxSize().clipToBounds(), contentAlignment = Alignment.Center) {
                        val ratio = image.width.toFloat() / image.height
                        val swapped = rotation % 180 != 0
                        val availableWidth = if (swapped) maxHeight else maxWidth
                        val availableHeight = if (swapped) maxWidth else maxHeight
                        val width = minOf(availableWidth, availableHeight * ratio)
                        val height = width / ratio
                        key(captureView) {
                        Box(Modifier.requiredSize(width, height).pinchPreview(rotation).pointerInput(mode, state.authenticated, captureView, autoPoint, state.ui.flag("select_focus"), state.busy, afBusy, live, captureBusy, state.snapshot.obj("frame").text("zoom"), state.snapshot.obj("lens").text("state")) {
                            detectTapGestures { point -> if (mode == "Focus" && state.authenticated && !captureView && live && !afBusy && !captureBusy && !state.busy && (autoPoint || state.ui.flag("select_focus"))) {
                                if(autoPoint) {
                                    if(state.snapshot.obj("frame").text("zoom") == "1" && state.snapshot.obj("lens").text("state") == "ready") repository.command("point_focus_control", buildJsonObject {
                                        put("action", "start"); put("u", (point.x / size.width).coerceIn(0f, 1f)); put("v", (point.y / size.height).coerceIn(0f, 1f))
                                    })
                                } else repository.command("update_ui", buildJsonObject {
                                put("patch", buildJsonObject { put("select_focus", true); put("focus_target", buildJsonObject { put("enabled", true); put("u", (point.x / size.width).coerceIn(0f, 1f)); put("v", (point.y / size.height).coerceIn(0f, 1f)) }) })
                            }) } }
                        }) {
                            Image(image.asImageBitmap(), if (captureView) "Last photo saved on PC" else if (state.isZwo) "Camera sensor stream" else "Canon Live View", Modifier.fillMaxSize(), contentScale = ContentScale.Fit)
                            Canvas(Modifier.fillMaxSize()) {
                                if (showGrid) for (fraction in listOf(1f / 3, 2f / 3)) {
                                    drawLine(Color.White.copy(alpha = .3f), Offset(size.width * fraction, 0f), Offset(size.width * fraction, size.height), 1f)
                                    drawLine(Color.White.copy(alpha = .3f), Offset(0f, size.height * fraction), Offset(size.width, size.height * fraction), 1f)
                                }
                                if (mode == "Focus" && !captureView && (autoPoint || state.ui.flag("select_focus"))) {
                                    val target = if(autoPoint) pointAf else state.ui.obj("focus_target")
                                    val u = target.text("u", ".5").toFloatOrNull() ?: .5f; val v = target.text("v", ".5").toFloatOrNull() ?: .5f
                                    if(autoPoint) drawRect(if(pointAf.text("phase") == "complete") Color(0xFF70EEA0) else AstroCyan, Offset((u-.1f)*size.width,(v-.1f)*size.height), androidx.compose.ui.geometry.Size(size.width*.2f,size.height*.2f), style = Stroke(2.dp.toPx()))
                                    else drawCircle(AstroCyan, 28.dp.toPx(), Offset(u * size.width, v * size.height), style = Stroke(1.dp.toPx()))
                                }
                            }
                        }
                        }
                        if (mode == "Focus" && !captureView && (autoPoint || state.ui.flag("select_focus")) &&
                            (!autoPoint || pointAf.text("phase") !in listOf("complete", "failed", "cancelled"))) {
                            val reading = state.analysis.obj("focus")
                            val text = if(autoPoint) pointAf.text("detail").ifEmpty { "Tap a point for camera autofocus · 1×" } else if (reading.flag("valid")) "Point ${reading.text("score")} · Best ${reading.text("best")}\n${if (reading.flag("near_best")) "Near measured best" else "Turn the focus ring to compare"}" else "Tap a point to measure focus"
                            Text(text, style = MaterialTheme.typography.labelSmall, color = if(autoPoint && pointAf.text("phase") == "complete") Color(0xFF70EEA0) else AstroCyan, modifier = Modifier.align(Alignment.BottomStart).padding(start = 8.dp, end = 8.dp, bottom = 72.dp).background(Color.Black.copy(alpha = .7f), RoundedCornerShape(8.dp)).padding(8.dp))
                        }
                    }
                } else Column(horizontalAlignment = Alignment.CenterHorizontally, verticalArrangement = Arrangement.spacedBy(12.dp), modifier = Modifier.padding(24.dp)) {
                    Icon(Icons.Outlined.NightsStay, null, tint = AstroCyan, modifier = Modifier.size(42.dp))
                    Text(if (!state.authenticated) "Your camera, from indoors." else if (!connected) "Connect the camera on your PC" else if (state.isZwo) "Waiting for the sensor frame" else if (captureView) "Your next photo will appear here" else "Live View is stopped", style = MaterialTheme.typography.titleMedium)
                    Text(if (!state.authenticated) "Pair with AstroPhoto on the same local network." else "Photos are stored on your PC.", style = MaterialTheme.typography.bodySmall)
                    if(!state.authenticated || !connected || !state.isZwo) FilledTonalButton(onClick = { if (!state.authenticated) onPair() else if (!connected) repository.command("camera_connection", buildJsonObject { put("action", "connect") }) else repository.command("live_view", buildJsonObject { put("enabled", true) }) }) { Text(if (!state.authenticated) "Pair with PC" else if (!connected) "Connect camera" else "Start Live View") }
                }
                val sourceLabel = when {
                    captureView -> "CAPTURE · PC"
                    live -> String.format(Locale.US, "LIVE · %.1f FPS", state.fps)
                    captureBusy -> "CAPTURING"
                    !state.authenticated -> "NOT PAIRED"
                    !connected -> "CAMERA DISCONNECTED"
                    else -> "LIVE VIEW STOPPED"
                }
                Row(
                    Modifier.align(Alignment.TopCenter).fillMaxWidth().padding(horizontal = 10.dp, vertical = 6.dp),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    Box(Modifier.weight(1f), contentAlignment = Alignment.CenterStart) {
                        Text(sourceLabel, color = AstroCyan, style = MaterialTheme.typography.labelSmall,
                            maxLines = 1, overflow = androidx.compose.ui.text.style.TextOverflow.Ellipsis,
                            modifier = Modifier.testTag("live-view-status").background(Color.Black.copy(alpha = .7f), RoundedCornerShape(8.dp)).padding(6.dp))
                    }
                    val ratios = state.snapshot.obj("camera_module").array("zoom_ratios")
                    if (ratios.isNotEmpty()) {
                        Row(
                            Modifier.testTag("live-view-zoom").background(Color.Black.copy(alpha = .75f), CircleShape).padding(horizontal = 4.dp),
                            horizontalArrangement = Arrangement.spacedBy(4.dp),
                            verticalAlignment = Alignment.CenterVertically,
                        ) {
                            ratios.forEach { ratio ->
                                val value = ratio.jsonPrimitive.content
                                val selected = state.snapshot.obj("frame").text("zoom") == value
                                FilterChip(selected = selected,
                                    onClick = { repository.command("live_zoom", json("ratio" to ratio)) },
                                    enabled = live && state.canChangeCamera && (!autoPoint || value == "1"),
                                    label = { Text("${value}×") })
                            }
                        }
                    }
                    Box(Modifier.weight(1f), contentAlignment = Alignment.CenterEnd) {
                        if (showHistogram && (if (captureView) state.thumbnail != null else state.image != null)) {
                            HistogramOverlay(if (captureView) state.captureAnalysis else state.analysis,
                                Modifier.testTag("live-view-histogram").padding(start = 4.dp).widthIn(max = 112.dp).fillMaxWidth().height(48.dp))
                        }
                    }
                }
            }
}
@Composable private fun HistogramOverlay(analysis: JsonObject, modifier: Modifier) {
    val bins = analysis.obj("histogram").array("bins")
    if (bins.isEmpty()) return
    Canvas(modifier.background(Color.Black.copy(alpha = .7f), RoundedCornerShape(8.dp)).padding(6.dp)) {
        bins.take(4).forEachIndexed { channel, item ->
            val values = (item as? JsonArray)?.map { it.jsonPrimitive.doubleOrNull ?: 0.0 } ?: return@forEachIndexed
            val maximum = values.maxOrNull()?.coerceAtLeast(1.0) ?: 1.0
            val path = Path()
            values.forEachIndexed { index, count -> val x = index.toFloat() / (values.size - 1).coerceAtLeast(1) * size.width; val y = size.height * (1 - kotlin.math.ln(1 + count) / kotlin.math.ln(1 + maximum)).toFloat(); if (index == 0) path.moveTo(x, y) else path.lineTo(x, y) }
            drawPath(path, listOf(Color(0xFFFF8D93), Color(0xFFACEEBC), Color(0xFF9CCBFF), Color.White)[channel], style = Stroke(1.dp.toPx()))
        }
    }
}
